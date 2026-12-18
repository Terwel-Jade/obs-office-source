#include "document/pdf/pdfium-document.hpp"

#include <fpdfview.h>

#include <cstring>
#include <mutex>

namespace oos {

// PDFium is not thread safe: one global lock, one library init.
static std::mutex g_pdfium_mutex;
static int g_pdfium_users = 0;

PdfiumDocument::PdfiumDocument()
{
	std::lock_guard<std::mutex> lock(g_pdfium_mutex);
	if (g_pdfium_users++ == 0) {
		FPDF_LIBRARY_CONFIG config = {};
		config.version = 2;
		FPDF_InitLibraryWithConfig(&config);
	}
}

PdfiumDocument::~PdfiumDocument()
{
	close();
	std::lock_guard<std::mutex> lock(g_pdfium_mutex);
	if (--g_pdfium_users == 0)
		FPDF_DestroyLibrary();
}

OpenResult PdfiumDocument::open(const std::string &path, const std::string &password)
{
	close();
	std::lock_guard<std::mutex> lock(g_pdfium_mutex);
	OpenResult r;
	// Path is UTF-8. The password is the user's own; standard decryption only.
	FPDF_DOCUMENT doc = FPDF_LoadDocument(path.c_str(), password.empty() ? nullptr : password.c_str());
	if (!doc) {
		unsigned long err = FPDF_GetLastError();
		if (err == FPDF_ERR_PASSWORD) {
			r.needs_password = true;
			r.error = "This PDF is password protected";
		} else {
			r.error = "PDFium could not open the file (error " + std::to_string(err) + ")";
		}
		return r;
	}
	doc_ = doc;
	r.ok = true;
	return r;
}

void PdfiumDocument::close()
{
	if (!doc_)
		return;
	std::lock_guard<std::mutex> lock(g_pdfium_mutex);
	FPDF_CloseDocument(static_cast<FPDF_DOCUMENT>(doc_));
	doc_ = nullptr;
}

int PdfiumDocument::page_count() const
{
	if (!doc_)
		return 0;
	std::lock_guard<std::mutex> lock(g_pdfium_mutex);
	return FPDF_GetPageCount(static_cast<FPDF_DOCUMENT>(doc_));
}

bool PdfiumDocument::page_size(int index, double &width_pt, double &height_pt) const
{
	if (!doc_)
		return false;
	std::lock_guard<std::mutex> lock(g_pdfium_mutex);
	FS_SIZEF size;
	if (!FPDF_GetPageSizeByIndexF(static_cast<FPDF_DOCUMENT>(doc_), index, &size))
		return false;
	width_pt = size.width;
	height_pt = size.height;
	return true;
}

bool PdfiumDocument::render_page(int index, uint32_t width, uint32_t height, PageImage &out)
{
	if (!doc_ || width == 0 || height == 0)
		return false;
	std::lock_guard<std::mutex> lock(g_pdfium_mutex);

	FPDF_PAGE page = FPDF_LoadPage(static_cast<FPDF_DOCUMENT>(doc_), index);
	if (!page)
		return false;

	out.width = width;
	out.height = height;
	out.bgra.assign((size_t)width * height * 4, 0);

	FPDF_BITMAP bmp = FPDFBitmap_CreateEx((int)width, (int)height, FPDFBitmap_BGRA, out.bgra.data(), (int)width * 4);
	bool ok = bmp != nullptr;
	if (ok) {
		FPDFBitmap_FillRect(bmp, 0, 0, (int)width, (int)height, 0xFFFFFFFF);
		FPDF_RenderPageBitmap(bmp, page, 0, 0, (int)width, (int)height, 0, FPDF_ANNOT | FPDF_LCD_TEXT);
		FPDFBitmap_Destroy(bmp);
	}
	FPDF_ClosePage(page);
	return ok;
}

} // namespace oos
