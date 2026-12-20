#include "document/office-mac/office-mac-document.hpp"
#include "document/office-mac/image-sequence-mac.hpp"
#include "document/ooxml-readonly.hpp"

#ifdef HAVE_PDFIUM
#include "document/pdf/pdfium-document.hpp"
#endif

#include <plugin-support.h>
#include <obs-module.h>

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include <sys/xattr.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace oos {

    namespace {

        constexpr double kScriptTimeoutSeconds = 600.0;  // big decks saved as pictures take minutes
        constexpr size_t kCacheKeep = 30;

        NSString *bundle_id_for(DocKind kind)
        {
            switch (kind) {
                case DocKind::Presentation:
                    return @"com.microsoft.Powerpoint";
                case DocKind::WordDocument:
                    return @"com.microsoft.Word";
                case DocKind::Spreadsheet:
                    return @"com.microsoft.Excel";
                default:
                    return nil;
            }
        }

        std::string to_std(NSString *s)
        {
            return s && s.UTF8String ? std::string(s.UTF8String) : std::string();
        }

        std::string lower(std::string s)
        {
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
                return (char) std::tolower(c);
            });
            return s;
        }

        bool is_encrypted_ooxml(const std::string &path)
        {
            const std::string ext = lower(fs::u8path(path).extension().u8string());
            if (ext != ".pptx" && ext != ".ppsx" && ext != ".docx" && ext != ".xlsx" && ext != ".xlsm")
                return false;
            std::ifstream f(fs::u8path(path), std::ios::binary);
            unsigned char sig[8] = {};
            f.read(reinterpret_cast<char *>(sig), sizeof(sig));
            static const unsigned char cfb[8] = {0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};
            return f.gcount() == 8 && std::equal(sig, sig + 8, cfb);
        }

        uint64_t fnv1a(const std::string &s, uint64_t h = 1469598103934665603ULL)
        {
            for (unsigned char c : s) {
                h ^= c;
                h *= 1099511628211ULL;
            }
            return h;
        }

        std::string hex(uint64_t v)
        {
            char buf[17];
            snprintf(buf, sizeof(buf), "%016llx", (unsigned long long) v);
            return buf;
        }

        // Key for one version of one file: path + size + mtime + kind.
        std::string version_key(const std::string &path, DocKind kind)
        {
            std::error_code ec;
            const fs::path p = fs::u8path(path);
            const auto size = fs::file_size(p, ec);
            const auto mtime = fs::last_write_time(p, ec).time_since_epoch().count();
            return hex(fnv1a(path + "|" + std::to_string((unsigned long long) size) + "|" +
                             std::to_string((long long) mtime) + "|" + std::to_string((int) kind)));
        }

        bool make_writable_dir(const fs::path &dir)
        {
            std::error_code ec;
            fs::create_directories(dir, ec);
            if (!fs::is_directory(dir, ec))
                return false;
            const fs::path probe = dir / ".probe";
            {
                std::ofstream f(probe);
                if (!f)
                    return false;
            }
            fs::remove(probe, ec);
            return true;
        }

        // Folder that sandboxed Office apps can read and write without a prompt.
        fs::path office_work_dir()
        {
            const fs::path home = fs::u8path(to_std(NSHomeDirectory()));
            const fs::path group = home / "Library" / "Group Containers" / "UBF8T346G9.Office" / "obs-office-source";
            if (make_writable_dir(group))
                return group;
            // Fallback: Office may then ask once for access to the file.
            const fs::path tmp = fs::u8path(to_std(NSTemporaryDirectory())) / "obs-office-source";
            make_writable_dir(tmp);
            return tmp;
        }

        fs::path cache_root()
        {
            const fs::path home = fs::u8path(to_std(NSHomeDirectory()));
            const fs::path dir = home / "Library" / "Caches" / "obs-office-source";
            return make_writable_dir(dir) ? dir : fs::path();
        }

        // Keeps the newest kCacheKeep exports (PDFs and slide-picture folders).
        void prune_cache(const fs::path &root)
        {
            std::error_code ec;
            std::vector<std::pair<fs::file_time_type, fs::path>> entries;
            for (const auto &e : fs::directory_iterator(root, ec))
                if (e.path().extension() == ".pdf" || e.is_directory(ec))
                    entries.emplace_back(fs::last_write_time(e.path(), ec), e.path());
            if (entries.size() <= kCacheKeep)
                return;
            std::sort(entries.begin(), entries.end(), [](const auto &a, const auto &b) {
                return a.first > b.first;
            });
            for (size_t i = kCacheKeep; i < entries.size(); ++i)
                fs::remove_all(entries[i].second, ec);
        }

        // page.txt in a slide-picture folder holds the slide size in points and
        // marks the folder as complete.
        bool read_page_size(const fs::path &folder, double &w, double &h)
        {
            std::ifstream f(folder / "page.txt");
            return static_cast<bool>(f >> w >> h) && w > 0 && h > 0;
        }

        void write_page_size(const fs::path &folder, double w, double h)
        {
            std::ofstream f(folder / "page.txt");
            f << w << " " << h << "\n";
        }

        // Everything PowerPoint may have written for slides_base: the folder itself
        // and siblings that start with its name.
        void remove_slide_outputs(const fs::path &slides_base)
        {
            std::error_code ec;
            const std::string name = slides_base.filename().u8string();
            for (const auto &e : fs::directory_iterator(slides_base.parent_path(), ec))
                if (e.path().filename().u8string().rfind(name, 0) == 0)
                    fs::remove_all(e.path(), ec);
        }

        // Parses "images <w> <h> | <errors>" from the PowerPoint script.
        bool parse_images_outcome(const std::string &out, double &w, double &h, std::string &note)
        {
            if (out.rfind("images ", 0) != 0)
                return false;
            w = h = 0;
            if (sscanf(out.c_str() + 7, "%lf %lf", &w, &h) != 2 || w <= 0 || h <= 0) {
                w = 960;  // 16:9 default if PowerPoint did not report the size
                h = 540;
            }
            const size_t bar = out.find('|');
            note = bar == std::string::npos ? std::string() : out.substr(bar + 1);
            return true;
        }

        struct ScriptResult {
            bool ok = false;
            bool timed_out = false;
            std::string out;
            std::string err;
        };

        // Runs an AppleScript with /usr/bin/osascript. Out of process, so it is safe
        // on any thread and a stuck Office app can't hang OBS.
        // on_tick (optional) runs about twice a second while the script runs.
        ScriptResult run_osascript(const std::string &script, const std::vector<std::string> &args,
                                   const std::function<void()> &on_tick = nullptr,
                                   double timeout_seconds = kScriptTimeoutSeconds)
        {
            ScriptResult r;
            @autoreleasepool {
                NSTask *task = [[NSTask alloc] init];
                task.executableURL = [NSURL fileURLWithPath:@"/usr/bin/osascript"];
                NSMutableArray<NSString *> *argv = [NSMutableArray array];
                [argv addObject:@"-e"];
                [argv addObject:[NSString stringWithUTF8String:script.c_str()]];
                for (const std::string &a : args)
                    [argv addObject:[NSString stringWithUTF8String:a.c_str()]];
                task.arguments = argv;
                NSPipe *outPipe = [NSPipe pipe];
                NSPipe *errPipe = [NSPipe pipe];
                task.standardOutput = outPipe;
                task.standardError = errPipe;

                NSError *error = nil;
                if (![task launchAndReturnError:&error]) {
                    r.err = "could not run osascript: " + to_std(error.localizedDescription);
                    return r;
                }
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::duration<double>(timeout_seconds);
                auto next_tick = std::chrono::steady_clock::now();
                while (task.running) {
                    if (on_tick && std::chrono::steady_clock::now() >= next_tick) {
                        on_tick();
                        next_tick = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
                    }
                    if (std::chrono::steady_clock::now() > deadline) {
                        [task terminate];
                        r.timed_out = true;
                        break;
                    }
                    [NSThread sleepForTimeInterval:0.05];
                }
                [task waitUntilExit];
                NSData *out = [outPipe.fileHandleForReading readDataToEndOfFile];
                NSData *err = [errPipe.fileHandleForReading readDataToEndOfFile];
                r.out = std::string((const char *) out.bytes, out.length);
                r.err = std::string((const char *) err.bytes, err.length);
                while (!r.err.empty() && (r.err.back() == '\n' || r.err.back() == '\r'))
                    r.err.pop_back();
                r.ok = !r.timed_out && task.terminationStatus == 0;
            }
            return r;
        }

        // PowerPoint is driven in short steps, each its own osascript with its own
        // time limit. PowerPoint for Mac opens a file asked for by Apple event
        // but may never answer that event, which stalls everything after it, so
        // the file is opened through Launch Services (like a double-click) and
        // the scripts only find, save and close the presentation.
        // Find: 1 name prefix. Returns "found <slide count>" or "".
        const char *kPptFindScript = R"AS(
on run argv
	set prefix to item 1 of argv
	set seen to ""
	tell application id "com.microsoft.Powerpoint"
		repeat with p in presentations
			set n to (name of p as text)
			if n contains prefix then return "found " & ((count of slides of p) as text)
			set seen to seen & "[" & n & "]"
		end repeat
		return "notfound " & ((count of presentations) as text) & " " & seen
	end tell
end run
)AS";

        // Close: 1 name prefix, 2 "1" = quit PowerPoint if nothing else is open.
        const char *kPptCloseScript = R"AS(
on run argv
	set prefix to item 1 of argv
	tell application id "com.microsoft.Powerpoint"
		repeat with p in presentations
			if (name of p as text) contains prefix then
				ignoring application responses
					close p saving no
				end ignoring
				exit repeat
			end if
		end repeat
		if item 2 of argv is "1" then
			delay 1
			if (count of presentations) is 0 then quit
		end if
	end tell
	return "ok"
end run
)AS";

        // Closes private copies left open by earlier loads that failed.
        const char *kPptCloseStaleScript = R"AS(
on run argv
	set closed to 0
	tell application id "com.microsoft.Powerpoint"
		repeat with p in (get presentations)
			if (name of p as text) starts with "oos-" then
				ignoring application responses
					close p saving no
				end ignoring
				set closed to closed + 1
			end if
		end repeat
	end tell
	return closed as text
end run
)AS";

        // Every script gets: 1 source copy (POSIX path), 2 output PDF (POSIX path),
        // 3 password ("" = none), 4 file name of the copy, 5 folder for slide
        // pictures and 6 progress file (PowerPoint only). The app is quit at the
        // end only if the script launched it and nothing else is open. Paths are
        // tried as POSIX first, then HFS, because Office dictionaries vary by version.
        const char *kPowerPointScript = R"AS(
on pdfWritten(p)
	try
		do shell script "test -s " & quoted form of p
		return true
	on error
		return false
	end try
end pdfWritten

-- Slide pictures PowerPoint wrote for "save as PNG/JPG". Depending on the
-- version it writes into the folder we name, or next to it with that name
-- as prefix, so look for both.
on imagesWritten(d)
	try
		set n to do shell script "find " & quoted form of d & "* -type f \\( -iname '*.png' -o -iname '*.jpg' \\) 2>/dev/null | wc -l"
		return (n as integer) > 0
	on error
		return false
	end try
end imagesWritten

-- Progress for the plugin: one line per step, read while the script runs.
on status(p, msg)
	try
		do shell script "echo " & quoted form of msg & " >> " & quoted form of p
	end try
end status

on imageCount(d)
	try
		return (do shell script "find " & quoted form of d & "* -type f \\( -iname '*.png' -o -iname '*.jpg' \\) 2>/dev/null | wc -l") as integer
	on error
		return 0
	end try
end imageCount

-- Waits until PowerPoint has written n pictures, or until nothing new has
-- appeared for a while (30 s before the first one, 60 s after).
on waitImages(d, n)
	set lastCount to 0
	set idle to 0
	repeat
		delay 1
		set c to my imageCount(d)
		if n > 0 and c >= n then
			delay 2 -- let the last file finish writing
			return
		end if
		if c > lastCount then
			set lastCount to c
			set idle to 0
		else
			set idle to idle + 1
			if lastCount is 0 and idle >= 30 then return
			if idle >= 60 then return
		end if
	end repeat
end waitImages

-- Waits until file p exists and its size has stopped changing (max 3 min).
on waitFile(p)
	set lastSize to -1
	set stable to 0
	repeat 180 times
		delay 1
		try
			set sz to (do shell script "stat -f %z " & quoted form of p) as integer
		on error
			set sz to -1
		end try
		if sz > 0 and sz = lastSize then
			set stable to stable + 1
			if stable >= 3 then return
		else
			set stable to 0
		end if
		set lastSize to sz
	end repeat
end waitFile

on addErr(acc, e)
	if acc is "" then return e as text
	return acc & " / " & (e as text)
end addErr

on run argv
	-- Save step only: the presentation is already open (see kPptFindScript).
	set pdfPath to item 2 of argv
	set copyName to item 4 of argv
	set slidesPath to item 5 of argv
	set statusPath to item 6 of argv
	-- File name without its extension ("oos-<key>-<n>"; no dots in it).
	set prefix to text 1 thru ((offset of "." in copyName) - 1) of copyName
	set saveErr to ""
	set outcome to ""
	tell application id "com.microsoft.Powerpoint"
		set pres to missing value
		repeat with p in presentations
			if (name of p as text) contains prefix then
				set pres to contents of p
				exit repeat
			end if
		end repeat
		if pres is missing value then error "OOS_NOT_VISIBLE"
		set nSlides to count of slides of pres
		my status(statusPath, "slides " & (nSlides as text))
		my status(statusPath, "pdf")
		try
			save pres in (POSIX file pdfPath) as save as PDF
		on error e1
			set saveErr to my addErr(saveErr, e1)
		end try
		if not (my pdfWritten(pdfPath)) then
			try
				save pres in pdfPath as save as PDF
			on error e2
				set saveErr to my addErr(saveErr, e2)
			end try
		end if
		if my pdfWritten(pdfPath) then
			set outcome to "pdf"
		else
			-- PDF refused (for example a font that may not be embedded): try
			-- slide pictures. Sent without waiting; judged by the files.
			my status(statusPath, "pictures")
			set sw to 0
			set sh to 0
			try
				set sw to slide width of page setup of pres
				set sh to slide height of page setup of pres
			end try
			repeat with attempt in {"png-posix", "png-text", "jpg-posix"}
				if not (my imagesWritten(slidesPath)) then
					try
						ignoring application responses
							if (attempt as text) is "png-posix" then
								save pres in (POSIX file slidesPath) as save as PNG
							else if (attempt as text) is "png-text" then
								save pres in slidesPath as save as PNG
							else
								save pres in (POSIX file slidesPath) as save as JPG
							end if
						end ignoring
					on error e3
						set saveErr to my addErr(saveErr, e3)
					end try
					my waitImages(slidesPath, nSlides)
				end if
			end repeat
			if my imagesWritten(slidesPath) then
				set outcome to "images " & ((sw as integer) as text) & " " & ((sh as integer) as text) & " | " & saveErr
			end if
		end if
	end tell
	if outcome is not "" then return outcome
	if saveErr is "" then error "PowerPoint wrote neither a PDF nor slide pictures"
	error saveErr
end run
)AS";

        const char *kWordScript = R"AS(
on run argv
	set srcPath to item 1 of argv
	set pdfPath to item 2 of argv
	set pw to item 3 of argv
	set copyName to item 4 of argv
	set wasRunning to application id "com.microsoft.Word" is running
	tell application id "com.microsoft.Word"
		if pw is "" then
			open (POSIX file srcPath)
		else
			open file name srcPath password document pw with read only
		end if
		set d to missing value
		repeat 120 times
			try
				set d to document copyName
				exit repeat
			end try
			delay 0.25
		end repeat
		if d is missing value then error "Word did not open the file (wrong password?)"
		try
			try
				save as d file name pdfPath file format format PDF
			on error
				save as d file name ((POSIX file pdfPath) as text) file format format PDF
			end try
		on error errMsg
			close d saving no
			error errMsg
		end try
		close d saving no
		if not wasRunning and (count of documents) is 0 then quit
	end tell
	return "ok"
end run
)AS";

        const char *kExcelScript = R"AS(
on run argv
	set srcPath to item 1 of argv
	set pdfPath to item 2 of argv
	set pw to item 3 of argv
	set copyName to item 4 of argv
	set wasRunning to application id "com.microsoft.Excel" is running
	tell application id "com.microsoft.Excel"
		set hfsSrc to (POSIX file srcPath) as text
		try
			if pw is "" then
				open workbook workbook file name srcPath read only true
			else
				open workbook workbook file name srcPath password pw read only true
			end if
		on error
			if pw is "" then
				open workbook workbook file name hfsSrc read only true
			else
				open workbook workbook file name hfsSrc password pw read only true
			end if
		end try
		set wb to missing value
		repeat 120 times
			try
				set wb to workbook copyName
				exit repeat
			end try
			delay 0.25
		end repeat
		if wb is missing value then error "Excel did not open the file (wrong password?)"
		try
			try
				save workbook as wb filename pdfPath file format PDF file format
			on error
				save workbook as wb filename ((POSIX file pdfPath) as text) file format PDF file format
			end try
		on error errMsg
			close wb saving no
			error errMsg
		end try
		close wb saving no
		if not wasRunning and (count of workbooks) is 0 then quit
	end tell
	return "ok"
end run
)AS";

        const char *script_for(DocKind kind)
        {
            switch (kind) {
                case DocKind::Presentation:
                    return kPowerPointScript;
                case DocKind::WordDocument:
                    return kWordScript;
                case DocKind::Spreadsheet:
                    return kExcelScript;
                default:
                    return nullptr;
            }
        }

        std::string friendly_error(DocKind kind, const ScriptResult &r)
        {
            const std::string app = std::string("Microsoft ") + app_for_kind(kind);
            if (r.timed_out)
                return app + " did not finish within " + std::to_string((int) (kScriptTimeoutSeconds / 60)) +
                       " minutes.";
            if (r.err.find("OOS_NOT_RESPONDING") != std::string::npos)
                return app +
                       " opened the file but stopped responding. It is probably showing a message or "
                       "dialog (for example Protected View, Enable Editing or a file-access prompt). Switch "
                       "to " +
                       app + ", answer it, then reload the source.";
            if (r.err.find("OOS_NO_ANSWER") != std::string::npos)
                return "macOS is holding OBS's requests to " + app +
                       " (a stale Automation permission). Quit OBS, run this in Terminal: "
                       "tccutil reset AppleEvents com.obsproject.obs-studio , reopen OBS and click Allow "
                       "when macOS asks.";
            if (r.err.find("OOS_NOT_VISIBLE") != std::string::npos)
                return app +
                       " opened the file but would not let the plugin use it, which usually means Protected "
                       "View. In " +
                       app + ", click Enable Editing, then reload the source.";
            if (r.err.find("-1743") != std::string::npos || r.err.find("Not authorized") != std::string::npos ||
                r.err.find("not allowed") != std::string::npos)
                return "OBS is not allowed to control " + app +
                       ". Allow it in System Settings > Privacy & Security > Automation, then reload the source.";
            if (r.err.empty())
                return app + (r.ok ? " finished but did not write the exported PDF."
                                   : " stopped without saying why (it may have been closed or asked a question).");
            return app + " could not export the file: " + r.err;
        }

    }  // namespace

    namespace {

        bool powerpoint_running()
        {
            @autoreleasepool {
                return
                    [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.microsoft.Powerpoint"].count >
                    0;
            }
        }

        // Opens a file in PowerPoint through Launch Services, in the background,
        // exactly like double-clicking it.
        bool launch_open_in_powerpoint(const fs::path &file, std::string &error)
        {
            @autoreleasepool {
                NSTask *task = [[NSTask alloc] init];
                task.executableURL = [NSURL fileURLWithPath:@"/usr/bin/open"];
                task.arguments = @[
                    @"-g", @"-b", @"com.microsoft.Powerpoint", [NSString stringWithUTF8String:file.u8string().c_str()]
                ];
                NSError *err = nil;
                if (![task launchAndReturnError:&err]) {
                    error = "could not run /usr/bin/open: " + to_std(err.localizedDescription);
                    return false;
                }
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
                while (task.running && std::chrono::steady_clock::now() < deadline)
                    [NSThread sleepForTimeInterval:0.05];
                if (task.running) {
                    [task terminate];
                    error = "macOS did not hand the file to PowerPoint within 30 seconds";
                    return false;
                }
                if (task.terminationStatus != 0) {
                    error = "macOS could not open the file in PowerPoint (open exited with " +
                            std::to_string(task.terminationStatus) + ")";
                    return false;
                }
                return true;
            }
        }

        // PowerPoint in steps: open (Launch Services) -> wait until scripting sees the
        // presentation -> save (PDF, or pictures) -> close. Each step has its own
        // time limit, and last_step names the step that was running.
        ScriptResult export_with_powerpoint(const fs::path &copy, const std::string &copy_name,
                                            const std::vector<std::string> &args, const std::function<void()> &on_tick,
                                            std::string &last_step)
        {
            ScriptResult r;
            const std::string prefix = copy_name.substr(0, copy_name.find('.'));  // "oos-<key>-<n>"
            const bool was_running = powerpoint_running();

            last_step = "opening";
            if (was_running) {
                const ScriptResult stale = run_osascript(kPptCloseStaleScript, {}, nullptr, 15.0);
                obs_log(LOG_INFO, "Closed leftover copies in PowerPoint: ok=%d timed_out=%d out='%s' err='%s'",
                        stale.ok ? 1 : 0, stale.timed_out ? 1 : 0, stale.out.c_str(), stale.err.c_str());
                [NSThread sleepForTimeInterval:1.0];
            }
            std::string open_error;
            obs_log(LOG_INFO, "Opening '%s' in PowerPoint (PowerPoint %s running)", copy.u8string().c_str(),
                    was_running ? "already" : "not");
            if (!launch_open_in_powerpoint(copy, open_error)) {
                r.err = open_error;
                return r;
            }

            // Wait for the presentation to show up to scripting (PowerPoint may need
            // to start first). Each check is a short osascript of its own.
            bool found = false;
            bool answered = false;  // PowerPoint replied at least once (even "not there yet")
            std::string last_err;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
            while (std::chrono::steady_clock::now() < deadline) {
                if (on_tick)
                    on_tick();
                const ScriptResult f = run_osascript(kPptFindScript, {prefix}, nullptr, 20.0);
                if (f.ok && f.out.rfind("found", 0) == 0) {
                    found = true;
                    break;
                }
                if (!f.timed_out)
                    answered = true;
                std::string out = f.out;
                while (!out.empty() && (out.back() == '\n' || out.back() == '\r'))
                    out.pop_back();
                obs_log(LOG_INFO, "PowerPoint check for '%s': ok=%d timed_out=%d out='%s' err='%s'", prefix.c_str(),
                        f.ok ? 1 : 0, f.timed_out ? 1 : 0, out.c_str(), f.err.c_str());
                if (!f.err.empty())
                    last_err = f.err;
                if (f.err.find("-1743") != std::string::npos || f.err.find("Not authorized") != std::string::npos) {
                    r.err = f.err;  // no Automation permission: retrying won't help
                    return r;
                }
                [NSThread sleepForTimeInterval:0.5];
            }
            if (!found) {
                r.err = !answered          ? "OOS_NO_ANSWER"
                        : last_err.empty() ? "OOS_NOT_VISIBLE"
                                           : "OOS_NOT_RESPONDING (" + last_err + ")";
                run_osascript(kPptCloseScript, {prefix, was_running ? "0" : "1"}, nullptr, 20.0);
                return r;
            }

            last_step = "saving";
            r = run_osascript(kPowerPointScript, args, on_tick);
            run_osascript(kPptCloseScript, {prefix, was_running ? "0" : "1"}, nullptr, 20.0);
            return r;
        }

    }  // namespace

    bool OfficeMacDocument::app_installed(DocKind kind)
    {
        NSString *bundle_id = bundle_id_for(kind);
        if (!bundle_id)
            return false;
        return [[NSWorkspace sharedWorkspace] URLForApplicationWithBundleIdentifier:bundle_id] != nil;
    }

    OpenResult OfficeMacDocument::open(const std::string &path, const std::string &password)
    {
        close();
        OpenResult r;
        if (!app_installed(kind_)) {
            r.app_missing = true;
            r.error = std::string("Microsoft ") + app_for_kind(kind_) + " is not installed";
            return r;
        }
#ifndef HAVE_PDFIUM
        (void) path;
        (void) password;
        r.not_implemented = true;
        r.error = "Office rendering needs the PDFium backend (configure with ENABLE_PDFIUM=ON)";
        return r;
#else
        const bool encrypted = is_encrypted_ooxml(path);
        if (password.empty() && encrypted) {
            r.needs_password = true;
            r.error = "This file is password protected";
            return r;
        }
        if (!password.empty() && kind_ == DocKind::Presentation) {
            // PowerPoint for Mac's scripting has no way to pass an open password.
            r.error = "PowerPoint for Mac can't open password-protected presentations for OBS. "
                      "Save a copy without the password and use that.";
            return r;
        }

        // Reuse an earlier export of this exact file version.
        const std::string key = version_key(path, kind_);
        const fs::path cache = password.empty() ? cache_root() : fs::path();
        const fs::path cached_pdf = cache.empty() ? fs::path() : cache / (key + ".pdf");
        std::error_code ec;
        if (!cached_pdf.empty() && fs::exists(cached_pdf, ec)) {
            auto doc = std::make_unique<PdfiumDocument>();
            OpenResult pr = doc->open(cached_pdf.u8string(), std::string());
            if (pr.ok) {
                fs::last_write_time(cached_pdf, fs::file_time_type::clock::now(), ec);  // keep it fresh
                obs_log(LOG_INFO, "Using cached export for '%s'", path.c_str());
                pdf_ = std::move(doc);
                r.ok = true;
                return r;
            }
            fs::remove(cached_pdf, ec);
        }
        const fs::path cached_slides = cache.empty() ? fs::path() : cache / (key + "-slides");
        if (!cached_slides.empty() && fs::is_directory(cached_slides, ec)) {
            double w = 0, h = 0;
            auto files = read_page_size(cached_slides, w, h) ? list_slide_images(cached_slides.u8string())
                                                             : std::vector<std::string>();
            if (!files.empty()) {
                fs::last_write_time(cached_slides, fs::file_time_type::clock::now(), ec);
                obs_log(LOG_INFO, "Using cached slide pictures for '%s'", path.c_str());
                pdf_ = std::make_unique<ImageSequenceMacDocument>(kind_, std::move(files), w, h, std::string(), false);
                pdf_->open(path, std::string());
                r.ok = true;
                return r;
            }
            fs::remove_all(cached_slides, ec);  // incomplete or unreadable
        }

        // Private copy in a folder the sandboxed Office app can use. The app only
        // ever sees the copy, so the original is never locked or written.
        const fs::path work = office_work_dir();
        const std::string ext = fs::u8path(path).extension().u8string();
        // Unique per attempt: PowerPoint refuses to open a second file with the
        // same name as one still open (for example left over from an earlier
        // failed load) and blocks on a dialog until someone clicks it.
        const std::string copy_name =
            "oos-" + key + "-" +
            std::to_string(std::chrono::system_clock::now().time_since_epoch().count() % 100000000) + ext;
        const fs::path copy = work / copy_name;
        const fs::path pdf = work / ("oos-" + key + ".pdf");
        const fs::path slides = work / ("oos-" + key + "-slides");
        fs::remove(pdf, ec);
        remove_slide_outputs(slides);
        ec.clear();
        report(localized("Progress.Copying"), 2);
        fs::copy_file(fs::u8path(path), copy, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            r.error = "Could not copy the file for " + std::string(app_for_kind(kind_)) + ": " + ec.message();
            return r;
        }

        // A copy of a downloaded file keeps its quarantine flag, which can make
        // Office open it in Protected View, where scripting can't reach it.
        removexattr(copy.c_str(), "com.apple.quarantine", 0);

        if (password.empty() && !encrypted) {
            // Same as clicking "Read Only" at a "password to modify" prompt, which
            // PowerPoint for Mac's scripting can't do itself.
            fs::permissions(copy, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::add, ec);
            ec.clear();
            std::string strip_error;
            if (strip_modify_protection(copy.u8string(), strip_error))
                obs_log(LOG_INFO, "File has a password to modify; opening it read-only");
            else if (!strip_error.empty())
                obs_log(LOG_WARNING, "Read-only preparation failed: %s", strip_error.c_str());
        }

        obs_log(LOG_INFO, "Exporting '%s' with Microsoft %s", path.c_str(), app_for_kind(kind_));
        const auto t0 = std::chrono::steady_clock::now();
        const fs::path status_file = work / ("oos-" + key + ".status");
        fs::remove(status_file, ec);
        const std::string app = app_for_kind(kind_);
        report(localized("Progress.Opening", {app}), 5);
        if (kind_ != DocKind::Presentation)
            report(localized("Progress.ExportPdf", {app}), -1);  // Word/Excel report no steps
        // Progress from the script's status lines and, while PowerPoint saves
        // pictures, from how many slide images exist so far.
        std::string last_phase;
        auto on_tick = [&]() {
            std::ifstream f(status_file);
            std::string line, phase;
            int slide_count = 0;
            while (std::getline(f, line)) {
                if (line.rfind("slides ", 0) == 0)
                    slide_count = std::atoi(line.c_str() + 7);
                else if (!line.empty())
                    phase = line;
            }
            if (phase == "pdf") {
                if (last_phase != phase)
                    report(localized("Progress.ExportPdf", {app}), -1);
            } else if (phase == "pictures") {
                int done = 0;
                const std::string base = slides.filename().u8string();
                for (const std::string &img : list_slide_images(work.u8string()))
                    if (img.find(base) != std::string::npos)
                        ++done;
                if (slide_count > 0)
                    report(localized("Progress.ExportPicturesCount",
                                     {std::to_string(std::min(done, slide_count)), std::to_string(slide_count)}),
                           10 + 85 * std::min(done, slide_count) / slide_count);
                else
                    report(localized("Progress.ExportPictures"), -1);
            }
            if (!phase.empty())
                last_phase = phase;
        };
        const std::vector<std::string> script_args = {copy.u8string(), pdf.u8string(),    password,
                                                      copy_name,       slides.u8string(), status_file.u8string()};
        ScriptResult sr;
        if (kind_ == DocKind::Presentation)
            sr = export_with_powerpoint(copy, copy_name, script_args, on_tick, last_phase);
        else
            sr = run_osascript(script_for(kind_), script_args, on_tick);
        on_tick();  // pick up the last step the script reached
        fs::remove(copy, ec);
        fs::remove(status_file, ec);
        report(localized("Progress.Rendering"), 97);

        double slide_w = 0, slide_h = 0;
        std::string pdf_errors;
        if (sr.ok && !fs::exists(pdf, ec) && parse_images_outcome(sr.out, slide_w, slide_h, pdf_errors)) {
            // PowerPoint would not make a PDF but saved the slides as pictures.
            obs_log(LOG_INFO, "PowerPoint saved the slides as pictures%s%s",
                    pdf_errors.empty() ? "" : "; notes: ", pdf_errors.c_str());
            fs::path folder = slides;
            bool owned = true;
            if (!cached_slides.empty()) {
                // Gather whatever PowerPoint wrote (folder or siblings) into the cache.
                fs::remove_all(cached_slides, ec);
                fs::create_directories(cached_slides, ec);
                int n = 0;
                for (const std::string &f : list_slide_images(work.u8string())) {
                    const fs::path fp = fs::u8path(f);
                    if (fp.u8string().find(slides.filename().u8string()) == std::string::npos)
                        continue;
                    char name[32];
                    snprintf(name, sizeof(name), "Slide%04d", ++n);
                    ec.clear();
                    fs::rename(fp, cached_slides / (name + fp.extension().u8string()), ec);
                    if (ec)
                        fs::copy_file(fp, cached_slides / (name + fp.extension().u8string()),
                                      fs::copy_options::overwrite_existing, ec);
                }
                remove_slide_outputs(slides);
                if (n > 0) {
                    write_page_size(cached_slides, slide_w, slide_h);
                    prune_cache(cache);
                    folder = cached_slides;
                    owned = false;
                }
            }
            std::vector<std::string> files;
            if (owned) {
                for (const std::string &f : list_slide_images(work.u8string()))
                    if (f.find(slides.filename().u8string()) != std::string::npos)
                        files.push_back(f);
            } else {
                files = list_slide_images(folder.u8string());
            }
            if (files.empty()) {
                remove_slide_outputs(slides);
                r.error = "PowerPoint saved the slides as pictures, but none could be found";
                obs_log(LOG_WARNING, "%s", r.error.c_str());
                return r;
            }
            obs_log(
                LOG_INFO, "Exported %d slide pictures in %lld ms", (int) files.size(),
                (long long) std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0)
                    .count());
            int px_w = 0, px_h = 0;
            if (image_pixel_size(files.front(), px_w, px_h))
                obs_log(LOG_INFO, "Slide pictures are %dx%d px", px_w, px_h);
            // Uncached pictures are not in one folder for sure: delete them on close
            // by owning the slides folder and clearing the siblings later.
            pdf_ = std::make_unique<ImageSequenceMacDocument>(kind_, std::move(files), slide_w, slide_h,
                                                              owned ? slides.u8string() : std::string(), owned);
            pdf_->open(path, std::string());
            r.ok = true;
            return r;
        }

        if (!sr.ok || !fs::exists(pdf, ec)) {
            fs::remove(pdf, ec);
            remove_slide_outputs(slides);
            if (encrypted || lower(sr.err).find("password") != std::string::npos)
                r.needs_password = true;  // missing or wrong password
            r.error = friendly_error(kind_, sr);
            const std::string step = last_phase == "opening"    ? "opening the file"
                                     : last_phase == "saving"   ? "saving"
                                     : last_phase == "pictures" ? "saving the slides as pictures"
                                     : last_phase == "pdf"      ? "saving a PDF"
                                                                : last_phase;
            if (!step.empty())
                r.error += " Last step: " + step + ".";
            obs_log(LOG_WARNING, "%s", r.error.c_str());
            obs_log(LOG_WARNING, "osascript ok=%d timed_out=%d stdout='%s' stderr='%s'", sr.ok ? 1 : 0,
                    sr.timed_out ? 1 : 0, sr.out.c_str(), sr.err.c_str());
            return r;
        }
        obs_log(LOG_INFO, "Export finished in %lld ms",
                (long long) std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0)
                    .count());

        fs::path final_pdf = pdf;
        if (!cached_pdf.empty()) {
            ec.clear();
            fs::rename(pdf, cached_pdf, ec);
            if (ec) {  // different volume
                ec.clear();
                fs::copy_file(pdf, cached_pdf, fs::copy_options::overwrite_existing, ec);
                if (!ec)
                    fs::remove(pdf, ec);
            }
            if (!ec) {
                final_pdf = cached_pdf;
                prune_cache(cache);
            }
        }

        pdf_ = std::make_unique<PdfiumDocument>();
        OpenResult pr = pdf_->open(final_pdf.u8string(), std::string());
        if (final_pdf == pdf)
            fs::remove(pdf, ec);  // uncached (e.g. password file): PDFium keeps it in memory
        if (!pr.ok) {
            pdf_.reset();
            r.error = "Could not read the exported PDF: " + pr.error;
            return r;
        }
        r.ok = true;
        return r;
#endif
    }

    void OfficeMacDocument::close()
    {
        if (pdf_) {
            pdf_->close();
            pdf_.reset();
        }
        if (!temp_pdf_.empty()) {
            std::error_code ec;
            fs::remove(fs::u8path(temp_pdf_), ec);
            temp_pdf_.clear();
        }
    }

    int OfficeMacDocument::page_count() const
    {
        return pdf_ ? pdf_->page_count() : 0;
    }

    bool OfficeMacDocument::page_size(int index, double &width_pt, double &height_pt) const
    {
        return pdf_ && pdf_->page_size(index, width_pt, height_pt);
    }

    bool OfficeMacDocument::render_page(int index, uint32_t width, uint32_t height, PageImage &out)
    {
        return pdf_ && pdf_->render_page(index, width, height, out);
    }

    bool OfficeMacDocument::render_region(int index, uint32_t page_w, uint32_t page_h, uint32_t x, uint32_t y,
                                          uint32_t w, uint32_t h, PageImage &out)
    {
        return pdf_ && pdf_->render_region(index, page_w, page_h, x, y, w, h, out);
    }

}  // namespace oos
