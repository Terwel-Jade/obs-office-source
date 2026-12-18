#include "document/pdf/pdfium-document.hpp"

#include <fpdfview.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>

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
	OpenResult r;
	// Read into memory: FPDF_LoadDocument takes an ANSI path on Windows, and
	// this way the file is not held open while the user edits it.
	{
		std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
		if (!in) {
			r.error = "Could not read the file";
			return r;
		}
		data_.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}

	std::lock_guard<std::mutex> lock(g_pdfium_mutex);
	// The password is the user's own; standard decryption only.
	FPDF_DOCUMENT doc =
		FPDF_LoadMemDocument64(data_.data(), data_.size(), password.empty() ? nullptr : password.c_str());
	if (!doc) {
		data_.clear();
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
	data_.clear(); // PDFium reads from this buffer until the document is closed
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
	return render_region(index, width, height, 0, 0, width, height, out);
}

bool PdfiumDocument::render_region(int index, uint32_t page_w, uint32_t page_h, uint32_t x, uint32_t y, uint32_t w,
				   uint32_t h, PageImage &out)
{
	if (!doc_ || w == 0 || h == 0 || x + w > page_w || y + h > page_h)
		return false;
	std::lock_guard<std::mutex> lock(g_pdfium_mutex);

	FPDF_PAGE page = FPDF_LoadPage(static_cast<FPDF_DOCUMENT>(doc_), index);
	if (!page)
		return false;

	out.width = w;
	out.height = h;
	out.bgra.assign((size_t)w * h * 4, 0);

	FPDF_BITMAP bmp = FPDFBitmap_CreateEx((int)w, (int)h, FPDFBitmap_BGRA, out.bgra.data(), (int)w * 4);
	bool ok = bmp != nullptr;
	if (ok) {
		FPDFBitmap_FillRect(bmp, 0, 0, (int)w, (int)h, 0xFFFFFFFF);
		// Offsetting the full-size page clips it to this bitmap, so only the region is rasterised.
		// No FPDF_LCD_TEXT: subpixel text fringes once OBS scales the output.
		FPDF_RenderPageBitmap(bmp, page, -(int)x, -(int)y, (int)page_w, (int)page_h, 0, FPDF_ANNOT);
		FPDFBitmap_Destroy(bmp);
	}
	FPDF_ClosePage(page);
	return ok;
}

} // namespace oos
