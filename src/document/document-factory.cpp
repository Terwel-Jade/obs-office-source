#include "document/document.hpp"
#include "document/placeholder-document.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>

#include <obs-module.h>

#if defined(_WIN32)
#include "document/office-win/office-com-document.hpp"
#elif defined(__APPLE__)
#include "document/office-mac/office-mac-document.hpp"
#endif

#ifdef HAVE_PDFIUM
#include "document/pdf/pdfium-document.hpp"
#endif

namespace oos {

DocKind kind_from_path(const std::string &path)
{
	std::string ext = std::filesystem::u8path(path).extension().u8string();
	std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });

	if (ext == ".pptx" || ext == ".ppt" || ext == ".ppsx" || ext == ".pps")
		return DocKind::Presentation;
	if (ext == ".docx" || ext == ".doc")
		return DocKind::WordDocument;
	if (ext == ".xlsx" || ext == ".xls" || ext == ".xlsm")
		return DocKind::Spreadsheet;
	if (ext == ".pdf")
		return DocKind::Pdf;
	return DocKind::Unknown;
}

std::string localized(const char *key, const std::vector<std::string> &args)
{
	std::string text = obs_module_text(key);
	for (size_t i = 0; i < args.size(); ++i) {
		const std::string token = "%" + std::to_string(i + 1);
		size_t pos = text.find(token);
		while (pos != std::string::npos) {
			text.replace(pos, token.size(), args[i]);
			pos = text.find(token, pos + args[i].size());
		}
	}
	return text;
}

const char *app_for_kind(DocKind kind)
{
	switch (kind) {
	case DocKind::Presentation:
		return "PowerPoint";
	case DocKind::WordDocument:
		return "Word";
	case DocKind::Spreadsheet:
		return "Excel";
	default:
		return nullptr;
	}
}

bool Document::render_region(int index, uint32_t page_w, uint32_t page_h, uint32_t x, uint32_t y, uint32_t w,
			     uint32_t h, PageImage &out)
{
	if (w == 0 || h == 0 || x + w > page_w || y + h > page_h)
		return false;
	PageImage full;
	if (!render_page(index, page_w, page_h, full) || full.width != page_w || full.height != page_h)
		return false;
	out.width = w;
	out.height = h;
	out.bgra.resize((size_t)w * h * 4);
	for (uint32_t row = 0; row < h; ++row)
		std::memcpy(&out.bgra[(size_t)row * w * 4], &full.bgra[((size_t)(y + row) * page_w + x) * 4],
			    (size_t)w * 4);
	return true;
}

std::unique_ptr<Document> create_document(const std::string &path)
{
	DocKind kind = kind_from_path(path);

	switch (kind) {
	case DocKind::Pdf:
#ifdef HAVE_PDFIUM
		return std::make_unique<PdfiumDocument>();
#else
		return create_placeholder_document(kind, "PDFium backend not built yet (phase P1)");
#endif
	case DocKind::Presentation:
	case DocKind::WordDocument:
	case DocKind::Spreadsheet:
#if defined(_WIN32)
		return std::make_unique<OfficeComDocument>(kind);
#elif defined(__APPLE__)
		return std::make_unique<OfficeMacDocument>(kind);
#else
		return create_placeholder_document(kind, "unsupported platform");
#endif
	default:
		return nullptr;
	}
}

} // namespace oos
