// Finds video/audio embedded in (or linked from) a .pptx and extracts the
// files, with each one's position on its slide. The plugin then plays them
// itself with OBS's media source, composited over the exported slide picture,
// so no PowerPoint window is ever captured. Platform independent.
#pragma once

#include <string>
#include <vector>

namespace oos {

struct SlideMedia {
	std::string file;  // UTF-8 path of the extracted (or linked) media file
	bool video = true; // false: audio only (the icon stays as drawn on the slide)
	bool loop = false; // PowerPoint "Loop until stopped"
	// Position and size as fractions of the slide (0..1).
	double x = 0, y = 0, w = 0, h = 0;
};

struct PptxMedia {
	// One entry per exported page (hidden slides already accounted for).
	std::vector<std::vector<SlideMedia>> pages;
	bool empty() const
	{
		for (const auto &p : pages)
			if (!p.empty())
				return false;
		return true;
	}
};

// exported_pages: how many pages the Office export produced, used to tell
// whether hidden slides were included. Media is extracted into out_dir
// (created if needed; reused when already complete).
bool extract_pptx_media(const std::string &pptx_path, const std::string &out_dir, int exported_pages, PptxMedia &out,
			std::string &error);

// Folder under the system temp directory for a given file version.
std::string media_cache_dir(const std::string &pptx_path);

} // namespace oos
