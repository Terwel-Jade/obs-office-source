#pragma once

#include "document/document.hpp"

namespace oos {

// Draws numbered coloured test pages. Lets the texture, layout, transition
// and dock code be exercised before the real backends exist.
class PlaceholderDocument final : public Document {
public:
	PlaceholderDocument(DocKind kind, std::string reason, int pages = 5);

	OpenResult open(const std::string &path, const std::string &password) override;
	void close() override {}
	int page_count() const override { return pages_; }
	bool page_size(int index, double &width_pt, double &height_pt) const override;
	bool render_page(int index, uint32_t width, uint32_t height, PageImage &out) override;
	DocKind kind() const override { return kind_; }

private:
	DocKind kind_;
	std::string reason_;
	int pages_;
};

} // namespace oos
