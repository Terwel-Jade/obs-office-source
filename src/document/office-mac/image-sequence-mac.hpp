#pragma once

#include "document/document.hpp"

#include <string>
#include <vector>

namespace oos {

// macOS twin of the Windows ImageSequenceDocument: pages backed by one image
// file each (PNG/JPEG), decoded and scaled with ImageIO + Core Graphics.
// Used when PowerPoint for Mac cannot save a deck as PDF (for example a font
// that may not be embedded) but can still save the slides as pictures.
class ImageSequenceMacDocument final : public Document {
public:
	// owns_folder: delete folder_to_remove (and the images in it) on close.
	// Cached exports are not owned.
	ImageSequenceMacDocument(DocKind kind, std::vector<std::string> files, double page_w_pt, double page_h_pt,
				 std::string folder_to_remove, bool owns_folder);
	~ImageSequenceMacDocument() override;

	OpenResult open(const std::string &, const std::string &) override;
	void close() override;
	int page_count() const override { return (int)files_.size(); }
	bool page_size(int index, double &width_pt, double &height_pt) const override;
	bool render_page(int index, uint32_t width, uint32_t height, PageImage &out) override;
	DocKind kind() const override { return kind_; }

private:
	DocKind kind_;
	std::vector<std::string> files_;
	double w_pt_, h_pt_;
	std::string folder_;
	bool owns_ = false;
};

// Slide images under dir (recursively), in slide order by the trailing number
// of the file name ("Slide12.png"; the base name is localised).
std::vector<std::string> list_slide_images(const std::string &dir);

// Pixel size of an image file, for the log.
bool image_pixel_size(const std::string &path, int &width, int &height);

} // namespace oos
