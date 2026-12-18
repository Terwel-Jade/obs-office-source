#pragma once

#include "document/document.hpp"

namespace oos {

// macOS backend: drives the installed PowerPoint / Word / Excel through
// Apple events (ScriptingBridge), exporting pages offscreen. Phase P5.
class OfficeMacDocument final : public Document {
public:
	explicit OfficeMacDocument(DocKind kind) : kind_(kind) {}
	~OfficeMacDocument() override { close(); }

	OpenResult open(const std::string &path, const std::string &password) override;
	void close() override;
	int page_count() const override { return page_count_; }
	bool page_size(int index, double &width_pt, double &height_pt) const override;
	bool render_page(int index, uint32_t width, uint32_t height, PageImage &out) override;
	DocKind kind() const override { return kind_; }
	const char *required_app() const override { return app_for_kind(kind_); }

	// True if the app bundle (com.microsoft.Powerpoint etc.) is installed.
	static bool app_installed(DocKind kind);

private:
	DocKind kind_;
	int page_count_ = 0;
};

} // namespace oos
