#pragma once

#include "document/document.hpp"

#include <memory>
#include <string>

namespace oos {

// macOS backend: asks the installed PowerPoint / Word / Excel (Microsoft 365
// or Office 2021 for Mac) to export a PDF copy of the file, using Apple
// events (osascript, run out of process so it is safe on the worker
// thread), then renders that copy with PDFium. The original file is never
// opened for writing: the app works on a private copy.
//
// Office for Mac is sandboxed, so the copy and the export live in the
// shared Office group container (~/Library/Group Containers/UBF8T346G9.Office),
// which every Office app may read and write without a file-access prompt.
// macOS asks once for permission to control each Office app (Privacy &
// Security > Automation).
class OfficeMacDocument final : public Document {
public:
	explicit OfficeMacDocument(DocKind kind) : kind_(kind) {}
	~OfficeMacDocument() override { close(); }

	OpenResult open(const std::string &path, const std::string &password) override;
	void close() override;
	int page_count() const override;
	bool page_size(int index, double &width_pt, double &height_pt) const override;
	bool render_page(int index, uint32_t width, uint32_t height, PageImage &out) override;
	bool render_region(int index, uint32_t page_w, uint32_t page_h, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
			   PageImage &out) override;
	DocKind kind() const override { return kind_; }
	const char *required_app() const override { return app_for_kind(kind_); }

	// True if the app bundle (com.microsoft.Powerpoint etc.) is installed.
	static bool app_installed(DocKind kind);

private:
	DocKind kind_;
	std::unique_ptr<Document> pdf_; // renders the exported copy
	std::string temp_pdf_;          // deleted on close (uncached exports)
};

} // namespace oos
