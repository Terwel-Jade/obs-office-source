#include "document/office-win/office-com-document.hpp"
#include "document/office-win/com-helpers.hpp"
#include "document/office-win/image-sequence-document.hpp"
#include "document/ooxml-readonly.hpp"

#ifdef HAVE_PDFIUM
#include "document/pdf/pdfium-document.hpp"
#endif

#include <plugin-support.h>
#include <obs-module.h>

#include <algorithm>
#include <atomic>
#include <cwctype>
#include <cwchar>
#include <filesystem>
#include <vector>
#include <fstream>

namespace oos {

using namespace com;

namespace {

// Office constants (late binding, so no type libraries).
constexpr long msoTrue = -1;
constexpr long msoFalse = 0;
constexpr long msoAutomationSecurityForceDisable = 3; // never run macros
constexpr long ppSaveAsPDF = 32;
constexpr long wdAlertsNone = 0;
constexpr long wdExportFormatPDF = 17;
constexpr long wdExportOptimizeForPrint = 0;
constexpr long wdDoNotSaveChanges = 0;
constexpr long xlTypePDF = 0;
constexpr long xlQualityStandard = 0;

// Passed when the user gave no password: a wrong password makes Word/Excel
// fail instead of opening a password dialog in a hidden window. Ignored for
// files that are not encrypted.
const wchar_t *const kNoPassword = L"obs-office-source-no-password";

const wchar_t *prog_id_for(DocKind kind)
{
	switch (kind) {
	case DocKind::Presentation:
		return L"PowerPoint.Application";
	case DocKind::WordDocument:
		return L"Word.Application";
	case DocKind::Spreadsheet:
		return L"Excel.Application";
	default:
		return nullptr;
	}
}

// An encrypted .pptx/.docx/.xlsx is an OLE compound file instead of a zip.
bool is_encrypted_ooxml(const std::wstring &path)
{
	std::wstring ext = path.substr(path.find_last_of(L'.') + 1);
	std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
	if (ext != L"pptx" && ext != L"ppsx" && ext != L"docx" && ext != L"xlsx" && ext != L"xlsm")
		return false;
	std::ifstream f(std::filesystem::path(path), std::ios::binary);
	unsigned char sig[8] = {};
	f.read(reinterpret_cast<char *>(sig), sizeof(sig));
	static const unsigned char cfb[8] = {0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};
	return f.gcount() == 8 && std::equal(sig, sig + 8, cfb);
}

bool mentions_password(const Result &r)
{
	std::wstring e = r.error;
	std::transform(e.begin(), e.end(), e.begin(), ::towlower);
	return e.find(L"password") != std::wstring::npos;
}

// Unique path in %TEMP%\obs-office-source with the given extension.
std::wstring make_temp_path(const wchar_t *prefix, const std::wstring &ext)
{
	static std::atomic<unsigned> counter{0};
	wchar_t tmp[MAX_PATH + 1];
	DWORD n = GetTempPathW(MAX_PATH, tmp);
	std::wstring dir = std::wstring(tmp, n) + L"obs-office-source\\";
	CreateDirectoryW(dir.c_str(), nullptr);
	wchar_t name[128];
	swprintf(name, 128, L"%ls-%lu-%llu-%u", prefix, GetCurrentProcessId(), (unsigned long long)GetTickCount64(),
		 counter++);
	return dir + name + ext;
}

std::wstring full_path(const std::wstring &p)
{
	wchar_t buf[32768];
	DWORD n = GetFullPathNameW(p.c_str(), 32768, buf, nullptr);
	return (n > 0 && n < 32768) ? std::wstring(buf, n) : p;
}

// Starts (or attaches to) the Office app. PowerPoint is single-instance, so
// this may be the user's own running PowerPoint.
Disp create_app(DocKind kind, Result &r)
{
	CLSID clsid;
	r.hr = CLSIDFromProgID(prog_id_for(kind), &clsid);
	if (FAILED(r.hr))
		return Disp();
	IDispatch *app = nullptr;
	r.hr = CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER, IID_IDispatch, reinterpret_cast<void **>(&app));
	if (FAILED(r.hr))
		r.error = L"Could not start the Office app";
	return Disp(app);
}

// Quits the app only if it is our hidden instance with nothing else open,
// so a PowerPoint/Word/Excel the user is working in is never closed.
void quit_if_ours(IDispatch *app, const wchar_t *collection)
{
	Var visible, count;
	get(app, L"Visible", visible);
	Disp coll = get_object(app, collection);
	if (coll)
		get(coll.get(), L"Count", count);
	if (!visible.as_bool() && count.as_long() == 0)
		call(app, L"Quit");
}

// Filled when PowerPoint cannot write a PDF but can export slide pictures.
struct SlideImages {
	std::vector<std::wstring> files; // in slide order
	std::wstring folder;
	double w_pt = 0, h_pt = 0;
};

// Trailing number of "Slide12.PNG" (the base name is localised: "Dia12", "Folie12"...).
long trailing_number(const std::wstring &name)
{
	size_t end = name.find_last_of(L'.');
	if (end == std::wstring::npos)
		end = name.size();
	size_t start = end;
	while (start > 0 && iswdigit(name[start - 1]))
		--start;
	return start < end ? std::wcstol(name.substr(start, end - start).c_str(), nullptr, 10) : 0;
}

// Fallback: Presentation.Export writes one PNG per slide into a folder.
Result export_slide_images(IDispatch *pres, const std::wstring &folder, SlideImages &images)
{
	Result r;
	Disp setup = get_object(pres, L"PageSetup", &r);
	Var w, h;
	if (setup) {
		get(setup.get(), L"SlideWidth", w);
		get(setup.get(), L"SlideHeight", h);
	}
	double w_pt = 0, h_pt = 0;
	{
		VARIANT tmp;
		VariantInit(&tmp);
		if (SUCCEEDED(VariantChangeType(&tmp, const_cast<VARIANT *>(&w.ref()), 0, VT_R8)))
			w_pt = tmp.dblVal;
		VariantClear(&tmp);
		if (SUCCEEDED(VariantChangeType(&tmp, const_cast<VARIANT *>(&h.ref()), 0, VT_R8)))
			h_pt = tmp.dblVal;
		VariantClear(&tmp);
	}
	if (w_pt <= 0 || h_pt <= 0) {
		w_pt = 960;
		h_pt = 540;
	}

	// 2560 px wide covers a 1440p canvas at full sharpness.
	const long px_w = 2560;
	const long px_h = (long)(px_w * h_pt / w_pt + 0.5);
	CreateDirectoryW(folder.c_str(), nullptr);

	NamedArgs args;
	args.emplace_back(L"Path", Var::str(folder));
	args.emplace_back(L"FilterName", Var::str(L"PNG"));
	args.emplace_back(L"ScaleWidth", Var::i4(px_w));
	args.emplace_back(L"ScaleHeight", Var::i4(px_h));
	r = call(pres, L"Export", std::move(args));

	std::vector<std::pair<long, std::wstring>> found;
	WIN32_FIND_DATAW fd;
	HANDLE hf = FindFirstFileW((folder + L"\\*.png").c_str(), &fd);
	if (hf != INVALID_HANDLE_VALUE) {
		do {
			found.emplace_back(trailing_number(fd.cFileName), folder + L"\\" + fd.cFileName);
		} while (FindNextFileW(hf, &fd));
		FindClose(hf);
	}
	std::sort(found.begin(), found.end());
	for (auto &f : found)
		images.files.push_back(std::move(f.second));
	images.folder = folder;
	images.w_pt = w_pt;
	images.h_pt = h_pt;
	if (r.ok() && images.files.empty()) {
		r.hr = E_FAIL;
		r.error = L"PowerPoint exported no slide images";
	}
	return r;
}

Result export_powerpoint(const std::wstring &src, const std::wstring &password, const std::wstring &pdf,
			 const std::wstring &slides_folder, SlideImages &images)
{
	Result r;
	Disp app = create_app(DocKind::Presentation, r);
	if (!app)
		return r;

	// Disable macros for our open, then put the user's setting back.
	Var old_security;
	get(app.get(), L"AutomationSecurity", old_security);
	put(app.get(), L"AutomationSecurity", Var::i4(msoAutomationSecurityForceDisable));

	Disp presentations = get_object(app.get(), L"Presentations", &r);
	Var pres_v;
	if (presentations) {
		// PowerPoint takes an open password as "file::password::".
		std::wstring name = password.empty() ? src : src + L"::" + password + L"::";
		NamedArgs args;
		args.emplace_back(L"FileName", Var::str(name));
		args.emplace_back(L"ReadOnly", Var::i4(msoTrue));
		args.emplace_back(L"Untitled", Var::i4(msoFalse));
		args.emplace_back(L"WithWindow", Var::i4(msoFalse));
		r = call(presentations.get(), L"Open", std::move(args), &pres_v);
	}
	if (old_security.ref().vt != VT_EMPTY)
		put(app.get(), L"AutomationSecurity", Var::i4(old_security.as_long()));

	if (r.ok() && pres_v.dispatch()) {
		NamedArgs args;
		args.emplace_back(L"FileName", Var::str(pdf));
		args.emplace_back(L"FileFormat", Var::i4(ppSaveAsPDF));
		r = call(pres_v.dispatch(), L"SaveAs", std::move(args));
		if (!r.ok()) {
			// Some decks cannot become a PDF (e.g. a font that may not be
			// embedded) but still export as pictures.
			obs_log(LOG_WARNING, "PowerPoint PDF export failed (%s); exporting slide images instead",
				r.message().c_str());
			r = export_slide_images(pres_v.dispatch(), slides_folder, images);
		}
		call(pres_v.dispatch(), L"Close");
	}
	quit_if_ours(app.get(), L"Presentations");
	return r;
}

Result export_word(const std::wstring &src, const std::wstring &password, const std::wstring &pdf)
{
	Result r;
	Disp app = create_app(DocKind::WordDocument, r);
	if (!app)
		return r;
	put(app.get(), L"DisplayAlerts", Var::i4(wdAlertsNone));
	put(app.get(), L"AutomationSecurity", Var::i4(msoAutomationSecurityForceDisable));

	Disp documents = get_object(app.get(), L"Documents", &r);
	Var doc_v;
	if (documents) {
		NamedArgs args;
		args.emplace_back(L"FileName", Var::str(src));
		args.emplace_back(L"ConfirmConversions", Var::boolean(false));
		args.emplace_back(L"ReadOnly", Var::boolean(true));
		args.emplace_back(L"AddToRecentFiles", Var::boolean(false));
		args.emplace_back(L"PasswordDocument", Var::str(password.empty() ? kNoPassword : password));
		args.emplace_back(L"Visible", Var::boolean(false));
		args.emplace_back(L"NoEncodingDialog", Var::boolean(true));
		r = call(documents.get(), L"Open", std::move(args), &doc_v);
	}
	if (r.ok() && doc_v.dispatch()) {
		NamedArgs args;
		args.emplace_back(L"OutputFileName", Var::str(pdf));
		args.emplace_back(L"ExportFormat", Var::i4(wdExportFormatPDF));
		args.emplace_back(L"OpenAfterExport", Var::boolean(false));
		args.emplace_back(L"OptimizeFor", Var::i4(wdExportOptimizeForPrint));
		r = call(doc_v.dispatch(), L"ExportAsFixedFormat", std::move(args));
		NamedArgs close_args;
		close_args.emplace_back(L"SaveChanges", Var::i4(wdDoNotSaveChanges));
		call(doc_v.dispatch(), L"Close", std::move(close_args));
	}
	quit_if_ours(app.get(), L"Documents");
	return r;
}

Result export_excel(const std::wstring &src, const std::wstring &password, const std::wstring &pdf)
{
	Result r;
	Disp app = create_app(DocKind::Spreadsheet, r);
	if (!app)
		return r;
	put(app.get(), L"DisplayAlerts", Var::boolean(false));
	put(app.get(), L"ScreenUpdating", Var::boolean(false));
	put(app.get(), L"AskToUpdateLinks", Var::boolean(false));
	put(app.get(), L"AutomationSecurity", Var::i4(msoAutomationSecurityForceDisable));

	Disp workbooks = get_object(app.get(), L"Workbooks", &r);
	Var wb_v;
	if (workbooks) {
		NamedArgs args;
		args.emplace_back(L"Filename", Var::str(src));
		args.emplace_back(L"UpdateLinks", Var::i4(0));
		args.emplace_back(L"ReadOnly", Var::boolean(true));
		args.emplace_back(L"Password", Var::str(password.empty() ? kNoPassword : password));
		args.emplace_back(L"IgnoreReadOnlyRecommended", Var::boolean(true));
		args.emplace_back(L"Notify", Var::boolean(false));
		args.emplace_back(L"AddToMru", Var::boolean(false));
		r = call(workbooks.get(), L"Open", std::move(args), &wb_v);
	}
	if (r.ok() && wb_v.dispatch()) {
		NamedArgs args;
		args.emplace_back(L"Type", Var::i4(xlTypePDF));
		args.emplace_back(L"Filename", Var::str(pdf));
		args.emplace_back(L"Quality", Var::i4(xlQualityStandard));
		args.emplace_back(L"IncludeDocProperties", Var::boolean(false));
		args.emplace_back(L"IgnorePrintAreas", Var::boolean(false));
		args.emplace_back(L"OpenAfterPublish", Var::boolean(false));
		r = call(wb_v.dispatch(), L"ExportAsFixedFormat", std::move(args));
		NamedArgs close_args;
		close_args.emplace_back(L"SaveChanges", Var::boolean(false));
		call(wb_v.dispatch(), L"Close", std::move(close_args));
	}
	quit_if_ours(app.get(), L"Workbooks");
	return r;
}

// ---------------------------------------------------------------------------
// Export cache: %LOCALAPPDATA%\obs-office-source\cache, keyed by the file's
// path, size and modification time, so reopening an unchanged file (OBS
// restart, scene switch) skips Office entirely. Never used for files opened
// with a password, so no decrypted copy is kept on disk.

std::wstring cache_root()
{
	wchar_t buf[MAX_PATH];
	DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
	if (n == 0 || n >= MAX_PATH)
		return {};
	std::wstring root = std::wstring(buf, n) + L"\\obs-office-source";
	CreateDirectoryW(root.c_str(), nullptr);
	root += L"\\cache";
	CreateDirectoryW(root.c_str(), nullptr);
	return root + L"\\";
}

std::wstring cache_key(const std::wstring &src, DocKind kind)
{
	WIN32_FILE_ATTRIBUTE_DATA fa;
	if (!GetFileAttributesExW(src.c_str(), GetFileExInfoStandard, &fa))
		return {};
	std::wstring id = src;
	std::transform(id.begin(), id.end(), id.begin(), ::towlower);
	uint64_t h = 1469598103934665603ULL; // FNV-1a
	auto mix = [&h](const void *data, size_t len) {
		const auto *b = static_cast<const unsigned char *>(data);
		for (size_t i = 0; i < len; ++i) {
			h ^= b[i];
			h *= 1099511628211ULL;
		}
	};
	mix(id.data(), id.size() * sizeof(wchar_t));
	mix(&fa.nFileSizeHigh, sizeof(fa.nFileSizeHigh));
	mix(&fa.nFileSizeLow, sizeof(fa.nFileSizeLow));
	mix(&fa.ftLastWriteTime, sizeof(fa.ftLastWriteTime));
	const int k = (int)kind;
	mix(&k, sizeof(k));
	wchar_t out[24];
	swprintf(out, 24, L"%016llx", (unsigned long long)h);
	return out;
}

bool file_exists(const std::wstring &p)
{
	return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::vector<std::wstring> list_pngs_sorted(const std::wstring &folder)
{
	std::vector<std::pair<long, std::wstring>> found;
	WIN32_FIND_DATAW fd;
	HANDLE hf = FindFirstFileW((folder + L"\\*.png").c_str(), &fd);
	if (hf != INVALID_HANDLE_VALUE) {
		do {
			found.emplace_back(trailing_number(fd.cFileName), folder + L"\\" + fd.cFileName);
		} while (FindNextFileW(hf, &fd));
		FindClose(hf);
	}
	std::sort(found.begin(), found.end());
	std::vector<std::wstring> out;
	for (auto &f : found)
		out.push_back(std::move(f.second));
	return out;
}

void remove_folder_flat(const std::wstring &folder)
{
	WIN32_FIND_DATAW fd;
	HANDLE hf = FindFirstFileW((folder + L"\\*").c_str(), &fd);
	if (hf != INVALID_HANDLE_VALUE) {
		do {
			if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
				DeleteFileW((folder + L"\\" + fd.cFileName).c_str());
		} while (FindNextFileW(hf, &fd));
		FindClose(hf);
	}
	RemoveDirectoryW(folder.c_str());
}

// Keep the newest kMaxCacheEntries exports.
void prune_cache(const std::wstring &root)
{
	constexpr size_t kMaxCacheEntries = 30;
	struct Entry {
		ULONGLONG time;
		std::wstring path;
		bool dir;
	};
	std::vector<Entry> entries;
	WIN32_FIND_DATAW fd;
	HANDLE hf = FindFirstFileW((root + L"*").c_str(), &fd);
	if (hf == INVALID_HANDLE_VALUE)
		return;
	do {
		std::wstring name = fd.cFileName;
		if (name == L"." || name == L"..")
			continue;
		ULONGLONG t = ((ULONGLONG)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
		entries.push_back({t, root + name, (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
	} while (FindNextFileW(hf, &fd));
	FindClose(hf);
	if (entries.size() <= kMaxCacheEntries)
		return;
	std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) { return a.time > b.time; });
	for (size_t i = kMaxCacheEntries; i < entries.size(); ++i) {
		if (entries[i].dir)
			remove_folder_flat(entries[i].path);
		else
			DeleteFileW(entries[i].path.c_str());
	}
}

void touch(const std::wstring &p)
{
	HANDLE h = CreateFileW(p.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			       nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	if (h == INVALID_HANDLE_VALUE)
		return;
	FILETIME now;
	GetSystemTimeAsFileTime(&now);
	SetFileTime(h, nullptr, nullptr, &now);
	CloseHandle(h);
}

bool read_page_size(const std::wstring &folder, double &w, double &h)
{
	std::ifstream f(std::filesystem::path(folder + L"\\page.txt"));
	return static_cast<bool>(f >> w >> h) && w > 0 && h > 0;
}

void write_page_size(const std::wstring &folder, double w, double h)
{
	std::ofstream f(std::filesystem::path(folder + L"\\page.txt"));
	f << w << " " << h << "\n";
}

} // namespace

OfficeComDocument::OfficeComDocument(DocKind kind) : kind_(kind) {}

OfficeComDocument::~OfficeComDocument()
{
	close();
}

bool OfficeComDocument::app_installed(DocKind kind)
{
	const wchar_t *prog_id = prog_id_for(kind);
	if (!prog_id)
		return false;
	CLSID clsid;
	return SUCCEEDED(CLSIDFromProgID(prog_id, &clsid));
}

OpenResult OfficeComDocument::open(const std::string &path, const std::string &password)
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
	const std::wstring src = full_path(widen(path));
	const std::wstring pw = widen(password);

	if (password.empty() && is_encrypted_ooxml(src)) {
		r.needs_password = true;
		r.error = "This file is password protected";
		return r;
	}

	// Reuse an earlier export of this exact file version.
	const bool use_cache = password.empty();
	const std::wstring root = use_cache ? cache_root() : std::wstring();
	const std::wstring key = root.empty() ? std::wstring() : cache_key(src, kind_);
	const std::wstring cached_pdf = key.empty() ? std::wstring() : root + key + L".pdf";
	const std::wstring cached_slides = key.empty() ? std::wstring() : root + key + L"-slides";
	if (!key.empty()) {
		if (file_exists(cached_pdf)) {
			auto doc = std::make_unique<PdfiumDocument>();
			if (doc->open(narrow(cached_pdf), std::string()).ok) {
				touch(cached_pdf);
				obs_log(LOG_INFO, "Using cached export for '%s'", path.c_str());
				pdf_ = std::move(doc);
				r.ok = true;
				return r;
			}
			DeleteFileW(cached_pdf.c_str());
		}
		double w = 0, h = 0;
		if (read_page_size(cached_slides, w, h)) {
			auto files = list_pngs_sorted(cached_slides);
			if (!files.empty()) {
				auto doc = std::make_unique<ImageSequenceDocument>(kind_, std::move(files), w, h,
										   std::wstring(), false);
				if (doc->open(path, std::string()).ok) {
					touch(cached_slides);
					obs_log(LOG_INFO, "Using cached slide images for '%s'", path.c_str());
					pdf_ = std::move(doc);
					r.ok = true;
					return r;
				}
			}
		}
		remove_folder_flat(cached_slides); // incomplete or unreadable
	}

	ScopedMessageFilter filter;
	const std::wstring pdf = make_temp_path(L"export", L".pdf");
	const std::wstring slides_folder = key.empty() ? make_temp_path(L"slides", L"") : cached_slides;

	// Office opens a private copy: the original is never locked or written,
	// and a copy the user has open in PowerPoint is never touched or closed.
	const size_t dot = src.find_last_of(L'.');
	const std::wstring copy = make_temp_path(L"source", dot == std::wstring::npos ? L"" : src.substr(dot));
	report(localized("Progress.Copying"), 2);
	const bool copied = CopyFileW(src.c_str(), copy.c_str(), FALSE) != 0;
	if (!copied)
		obs_log(LOG_WARNING,
			"Could not copy the file to the temp folder (error %lu); opening it read-only in place",
			GetLastError());
	if (copied && pw.empty()) {
		// Same as clicking "Read Only" at a "password to modify" prompt.
		SetFileAttributesW(copy.c_str(), FILE_ATTRIBUTE_NORMAL);
		std::string strip_error;
		if (strip_modify_protection(narrow(copy), strip_error))
			obs_log(LOG_INFO, "File has a password to modify; opening it read-only");
		else if (!strip_error.empty())
			obs_log(LOG_WARNING, "Read-only preparation failed: %s", strip_error.c_str());
	}
	const std::wstring open_path = copied ? copy : src;
	obs_log(LOG_INFO, "Exporting '%s' with Microsoft %s", path.c_str(), app_for_kind(kind_));
	const ULONGLONG t0 = GetTickCount64();

	report(localized("Progress.ExportPdf", {app_for_kind(kind_)}), -1);

	Result res;
	SlideImages slide_images;
	switch (kind_) {
	case DocKind::Presentation:
		res = export_powerpoint(open_path, pw, pdf, slides_folder, slide_images);
		break;
	case DocKind::WordDocument:
		res = export_word(open_path, pw, pdf);
		break;
	case DocKind::Spreadsheet:
		res = export_excel(open_path, pw, pdf);
		break;
	default:
		res.hr = E_INVALIDARG;
		res.error = L"Not an Office file";
		break;
	}
	if (copied) {
		SetFileAttributesW(copy.c_str(), FILE_ATTRIBUTE_NORMAL);
		DeleteFileW(copy.c_str());
	}
	report(localized("Progress.Rendering"), 97);

	if (res.ok() && !slide_images.files.empty()) {
		DeleteFileW(pdf.c_str());
		obs_log(LOG_INFO, "Exported %d slide images in %llu ms", (int)slide_images.files.size(),
			(unsigned long long)(GetTickCount64() - t0));
		const bool cached = !key.empty();
		if (cached) {
			write_page_size(slides_folder, slide_images.w_pt,
					slide_images.h_pt); // marks the entry complete
			prune_cache(root);
		}
		pdf_ = std::make_unique<ImageSequenceDocument>(kind_, std::move(slide_images.files), slide_images.w_pt,
							       slide_images.h_pt,
							       cached ? std::wstring() : slides_folder, !cached);
		OpenResult ir = pdf_->open(path, std::string());
		if (!ir.ok) {
			pdf_.reset();
			r.error = ir.error;
			return r;
		}
		r.ok = true;
		return r;
	}
	if (!slide_images.folder.empty())
		remove_folder_flat(slide_images.folder); // fallback failed too

	if (!res.ok() || !file_exists(pdf)) {
		DeleteFileW(pdf.c_str());
		if (mentions_password(res) || is_encrypted_ooxml(src)) // missing or wrong password
			r.needs_password = true;
		r.error =
			std::string("Microsoft ") + app_for_kind(kind_) + " could not open the file: " + res.message();
		obs_log(LOG_WARNING, "%s", r.error.c_str());
		return r;
	}
	obs_log(LOG_INFO, "Export finished in %llu ms", (unsigned long long)(GetTickCount64() - t0));

	std::wstring final_pdf = pdf;
	if (!cached_pdf.empty() &&
	    MoveFileExW(pdf.c_str(), cached_pdf.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
		final_pdf = cached_pdf;
		prune_cache(root);
	} else {
		temp_pdf_ = pdf; // not cached: delete on close
	}
	pdf_ = std::make_unique<PdfiumDocument>();
	OpenResult pr = pdf_->open(narrow(final_pdf), std::string());
	if (!pr.ok) {
		close();
		r.error = "Could not read the exported pages: " + pr.error;
		return r;
	}
	r.ok = true;
	return r;
#endif
}

void OfficeComDocument::close()
{
	if (pdf_) {
		pdf_->close();
		pdf_.reset();
	}
	if (!temp_pdf_.empty()) {
		DeleteFileW(temp_pdf_.c_str());
		temp_pdf_.clear();
	}
}

int OfficeComDocument::page_count() const
{
	return pdf_ ? pdf_->page_count() : 0;
}

bool OfficeComDocument::page_size(int index, double &width_pt, double &height_pt) const
{
	return pdf_ && pdf_->page_size(index, width_pt, height_pt);
}

bool OfficeComDocument::render_page(int index, uint32_t width, uint32_t height, PageImage &out)
{
	return pdf_ && pdf_->render_page(index, width, height, out);
}

bool OfficeComDocument::render_region(int index, uint32_t page_w, uint32_t page_h, uint32_t x, uint32_t y, uint32_t w,
				      uint32_t h, PageImage &out)
{
	return pdf_ && pdf_->render_region(index, page_w, page_h, x, y, w, h, out);
}

} // namespace oos
