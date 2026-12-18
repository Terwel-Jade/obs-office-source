#include "document/office-win/office-com-document.hpp"

#include <plugin-support.h>
#include <obs-module.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>

namespace oos {

static const wchar_t *prog_id_for(DocKind kind)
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
	(void)password;
	OpenResult r;
	if (!app_installed(kind_)) {
		r.app_missing = true;
		r.error = std::string("Microsoft ") + app_for_kind(kind_) + " is not installed";
		return r;
	}

	// TODO(P2): CoCreateInstance(app), open the file read-only and without
	// adding it to recent files (PowerPoint: Presentations.Open(path,
	// ReadOnly=msoTrue, Untitled=msoFalse, WithWindow=msoFalse)); for an
	// encrypted file pass the user's password; export pages to images or
	// render via SlideShowWindow offscreen for slides with media.
	obs_log(LOG_INFO, "COM backend for %s found, rendering not implemented yet: %s", app_for_kind(kind_),
		path.c_str());
	r.not_implemented = true;
	r.error = "Office COM rendering not implemented yet (phase P2)";
	return r;
}

void OfficeComDocument::close()
{
	page_count_ = 0;
}

bool OfficeComDocument::page_size(int, double &, double &) const
{
	return false;
}

bool OfficeComDocument::render_page(int, uint32_t, uint32_t, PageImage &)
{
	return false;
}

} // namespace oos
