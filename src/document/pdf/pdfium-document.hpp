#pragma once

#include "document/document.hpp"

namespace oos {

// PDF backend using the bundled PDFium library (no external app needed).
// Built only with -DENABLE_PDFIUM=ON and third_party/pdfium populated.
class PdfiumDocument final : public Document {
public:
	PdfiumDocument();
	~PdfiumDocument() override;

	OpenResult open(const std::string &path, const std::string &password) override;
	void close() override;
	int page_count() const override;
	bool page_size(int index, double &width_pt, double &height_pt) const override;
	bool render_page(int index, uint32_t width, uint32_t height, PageImage &out) override;
	bool render_region(int index, uint32_t page_w, uint32_t page_h, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
			   PageImage &out) override;
	DocKind kind() const override { return DocKind::Pdf; }

private:
	void *doc_ = nullptr;    // FPDF_DOCUMENT
	std::vector<char> data_; // file contents; must outlive doc_
};

} // namespace oos
