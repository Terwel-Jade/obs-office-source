#pragma once

#include "document/document.hpp"

#include <string>
#include <vector>

namespace oos {

// Pages backed by one image file each (PNG/JPEG...), decoded and scaled with
// Windows Imaging Component. Used when PowerPoint cannot export a deck to
// PDF (for example a font that may not be embedded) but can still export the
// slides as pictures. Owns the files and deletes them on close.
class ImageSequenceDocument final : public Document {
public:
	// owns_files: delete the images (and folder_to_remove) on close. Cached
	// exports are not owned.
	ImageSequenceDocument(DocKind kind, std::vector<std::wstring> files, double page_w_pt, double page_h_pt,
			      std::wstring folder_to_remove, bool owns_files = true);
	~ImageSequenceDocument() override;

	OpenResult open(const std::string &, const std::string &) override;
	void close() override;
	int page_count() const override { return (int)files_.size(); }
	bool page_size(int index, double &width_pt, double &height_pt) const override;
	bool render_page(int index, uint32_t width, uint32_t height, PageImage &out) override;
	DocKind kind() const override { return kind_; }

private:
	DocKind kind_;
	std::vector<std::wstring> files_;
	double w_pt_, h_pt_;
	std::wstring folder_;
	bool owns_ = true;
	void *factory_ = nullptr; // IWICImagingFactory
};

} // namespace oos
