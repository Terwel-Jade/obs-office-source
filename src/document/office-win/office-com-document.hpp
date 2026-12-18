#pragma once

#include "document/document.hpp"

namespace oos {

// Windows backend: drives the installed PowerPoint / Word / Excel through COM
// (IDispatch late binding, so it works with Office 2021 and Microsoft 365
// without importing type libraries). Pages are exported offscreen; no window
// capture. The worker thread that owns this object is a COM STA.
//
// Phase P2 fills in open/render. The scaffold only checks the app exists.
class OfficeComDocument final : public Document {
public:
	explicit OfficeComDocument(DocKind kind) : kind_(kind) {}
	~OfficeComDocument() override { close(); }

	OpenResult open(const std::string &path, const std::string &password) override;
	void close() override;
	int page_count() const override { return page_count_; }
	bool page_size(int index, double &width_pt, double &height_pt) const override;
	bool render_page(int index, uint32_t width, uint32_t height, PageImage &out) override;
	DocKind kind() const override { return kind_; }
	const char *required_app() const override { return app_for_kind(kind_); }

	// True if the Office app's COM server is registered (i.e. installed).
	static bool app_installed(DocKind kind);

private:
	DocKind kind_;
	int page_count_ = 0;
};

} // namespace oos
