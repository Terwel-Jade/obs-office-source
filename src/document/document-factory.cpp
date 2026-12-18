#include "document/document.hpp"
#include "document/placeholder-document.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>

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
