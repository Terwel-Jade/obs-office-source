#include "document/office-mac/office-mac-document.hpp"
#include "document/ooxml-readonly.hpp"

#ifdef HAVE_PDFIUM
#include "document/pdf/pdfium-document.hpp"
#endif

#include <plugin-support.h>
#include <obs-module.h>

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace oos {

namespace {

constexpr double kScriptTimeoutSeconds = 180.0;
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
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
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
	snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)v);
	return buf;
}

// Key for one version of one file: path + size + mtime + kind.
std::string version_key(const std::string &path, DocKind kind)
{
	std::error_code ec;
	const fs::path p = fs::u8path(path);
	const auto size = fs::file_size(p, ec);
	const auto mtime = fs::last_write_time(p, ec).time_since_epoch().count();
	return hex(fnv1a(path + "|" + std::to_string((unsigned long long)size) + "|" +
			 std::to_string((long long)mtime) + "|" + std::to_string((int)kind)));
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

void prune_cache(const fs::path &root)
{
	std::error_code ec;
	std::vector<std::pair<fs::file_time_type, fs::path>> pdfs;
	for (const auto &e : fs::directory_iterator(root, ec))
		if (e.path().extension() == ".pdf")
			pdfs.emplace_back(fs::last_write_time(e.path(), ec), e.path());
	if (pdfs.size() <= kCacheKeep)
		return;
	std::sort(pdfs.begin(), pdfs.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
	for (size_t i = kCacheKeep; i < pdfs.size(); ++i)
		fs::remove(pdfs[i].second, ec);
}

struct ScriptResult {
	bool ok = false;
	bool timed_out = false;
	std::string out;
	std::string err;
};

// Runs an AppleScript with /usr/bin/osascript. Out of process, so it is safe
// on any thread and a stuck Office app can't hang OBS.
ScriptResult run_osascript(const std::string &script, const std::vector<std::string> &args)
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
		const auto deadline =
			std::chrono::steady_clock::now() + std::chrono::duration<double>(kScriptTimeoutSeconds);
		while (task.running) {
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
		r.out = std::string((const char *)out.bytes, out.length);
		r.err = std::string((const char *)err.bytes, err.length);
		while (!r.err.empty() && (r.err.back() == '\n' || r.err.back() == '\r'))
			r.err.pop_back();
		r.ok = !r.timed_out && task.terminationStatus == 0;
	}
	return r;
}

// Every script gets: 1 source copy (POSIX path), 2 output PDF (POSIX path),
// 3 password ("" = none), 4 file name of the copy. The app is quit at the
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

on run argv
	set srcPath to item 1 of argv
	set pdfPath to item 2 of argv
	set copyName to item 4 of argv
	-- "oos-" + 16 hex digits: unique, and still matches if PowerPoint
	-- decorates the window name (e.g. "[Read-Only]").
	set prefix to text 1 thru 20 of copyName
	set wasRunning to application id "com.microsoft.Powerpoint" is running
	set saveErr to ""
	with timeout of 600 seconds
		tell application id "com.microsoft.Powerpoint"
			open (POSIX file srcPath)
			set pres to missing value
			repeat 120 times
				try
					repeat with p in presentations
						if (name of p as text) contains prefix then
							set pres to contents of p
							exit repeat
						end if
					end repeat
				end try
				if pres is not missing value then exit repeat
				delay 0.25
			end repeat
			if pres is missing value then error "PowerPoint did not open the file"
			try
				save pres in (POSIX file pdfPath) as save as PDF
			on error e1
				set saveErr to e1
			end try
			if not (my pdfWritten(pdfPath)) then
				try
					save pres in pdfPath as save as PDF
					set saveErr to ""
				on error e2
					if saveErr is "" then
						set saveErr to e2
					else
						set saveErr to saveErr & " / " & e2
					end if
				end try
			end if
			try
				close pres saving no
			end try
			if not wasRunning and (count of presentations) is 0 then quit
		end tell
	end timeout
	if my pdfWritten(pdfPath) then return "ok"
	if saveErr is "" then error "PowerPoint finished but did not write the PDF"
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
		return app + " did not finish exporting within 3 minutes.";
	if (r.err.find("-1743") != std::string::npos || r.err.find("Not authorized") != std::string::npos ||
	    r.err.find("not allowed") != std::string::npos)
		return "OBS is not allowed to control " + app +
		       ". Allow it in System Settings > Privacy & Security > Automation, then reload the source.";
	if (r.err.empty())
		return app + (r.ok ? " finished but did not write the exported PDF."
				   : " stopped without saying why (it may have been closed or asked a question).");
	return app + " could not export the file: " + r.err;
}

} // namespace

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
	(void)path;
	(void)password;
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
			fs::last_write_time(cached_pdf, fs::file_time_type::clock::now(), ec); // keep it fresh
			obs_log(LOG_INFO, "Using cached export for '%s'", path.c_str());
			pdf_ = std::move(doc);
			r.ok = true;
			return r;
		}
		fs::remove(cached_pdf, ec);
	}

	// Private copy in a folder the sandboxed Office app can use. The app only
	// ever sees the copy, so the original is never locked or written.
	const fs::path work = office_work_dir();
	const std::string ext = fs::u8path(path).extension().u8string();
	const std::string copy_name = "oos-" + key + ext;
	const fs::path copy = work / copy_name;
	const fs::path pdf = work / ("oos-" + key + ".pdf");
	fs::remove(pdf, ec);
	ec.clear();
	fs::copy_file(fs::u8path(path), copy, fs::copy_options::overwrite_existing, ec);
	if (ec) {
		r.error = "Could not copy the file for " + std::string(app_for_kind(kind_)) + ": " + ec.message();
		return r;
	}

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
	const ScriptResult sr =
		run_osascript(script_for(kind_), {copy.u8string(), pdf.u8string(), password, copy_name});
	fs::remove(copy, ec);

	if (!sr.ok || !fs::exists(pdf, ec)) {
		fs::remove(pdf, ec);
		if (encrypted || lower(sr.err).find("password") != std::string::npos)
			r.needs_password = true; // missing or wrong password
		r.error = friendly_error(kind_, sr);
		obs_log(LOG_WARNING, "%s", r.error.c_str());
		obs_log(LOG_WARNING, "osascript ok=%d timed_out=%d stdout='%s' stderr='%s'", sr.ok ? 1 : 0,
			sr.timed_out ? 1 : 0, sr.out.c_str(), sr.err.c_str());
		return r;
	}
	obs_log(LOG_INFO, "Export finished in %lld ms",
		(long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0)
			.count());

	fs::path final_pdf = pdf;
	if (!cached_pdf.empty()) {
		ec.clear();
		fs::rename(pdf, cached_pdf, ec);
		if (ec) { // different volume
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
		fs::remove(pdf, ec); // uncached (e.g. password file): PDFium keeps it in memory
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

bool OfficeMacDocument::render_region(int index, uint32_t page_w, uint32_t page_h, uint32_t x, uint32_t y, uint32_t w,
				      uint32_t h, PageImage &out)
{
	return pdf_ && pdf_->render_region(index, page_w, page_h, x, y, w, h, out);
}

} // namespace oos
