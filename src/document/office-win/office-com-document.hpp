#pragma once

#include "document/document.hpp"

#include <memory>
#include <string>

namespace oos {

// Windows backend: asks the installed PowerPoint / Word / Excel (COM,
// IDispatch late binding, Office 2021 / Microsoft 365) to open the file
// read-only and export a PDF copy to a temp folder, then renders that copy
// with PDFium. Nothing is shown on screen and the original file is never
// written. Runs on the source's worker thread (a COM STA).
//
// TODO(P3): slides with embedded video/audio need a live slideshow
// (SlideShowWindow) instead of the static export.
class OfficeComDocument final : public Document {
public:
	explicit OfficeComDocument(DocKind kind);
	~OfficeComDocument() override;

	OpenResult open(const std::string &path, const std::string &password) override;
	void close() override;
	int page_count() const override;
	bool page_size(int index, double &width_pt, double &height_pt) const override;
	bool render_page(int index, uint32_t width, uint32_t height, PageImage &out) override;
	bool render_region(int index, uint32_t page_w, uint32_t page_h, uint32_t x, uint32_t y, uint32_t w,
			   uint32_t h, PageImage &out) override;
	DocKind kind() const override { return kind_; }
	const char *required_app() const override { return app_for_kind(kind_); }

	// True if the Office app's COM server is registered (i.e. installed).
	static bool app_installed(DocKind kind);

private:
	DocKind kind_;
	std::unique_ptr<Document> pdf_; // renders the exported copy
	std::wstring temp_pdf_;
};

} // namespace oos
