// Light on-screen text overlays: text with basic formatting drawn over the
// document output. Stored in the OBS source settings only; the document file
// is never modified.
#pragma once

#include "document/document.hpp"

#include <obs-data.h>

#include <cstdint>
#include <string>
#include <vector>

namespace oos {

struct TextOverlay {
	int page = -1; // -1: every page; otherwise 0-based page/slide
	std::string text;
	std::string font = "Arial";
	int size = 48; // pixels at a 1080-pixel-tall canvas (scales with the canvas)
	bool bold = false;
	bool italic = false;
	bool underline = false;
	uint32_t color = 0xFFFFFFFF;    // 0xAARRGGBB
	bool background = false;
	uint32_t bg_color = 0xB0000000; // 0xAARRGGBB
	double x = 0.05, y = 0.85;      // top-left, fraction of the canvas
	bool visible = true;

	bool shows_on(int index) const { return visible && !text.empty() && (page < 0 || page == index); }
};

std::vector<TextOverlay> overlays_from_settings(obs_data_t *settings);
void overlays_to_settings(obs_data_t *settings, const std::vector<TextOverlay> &overlays);

// Draws one overlay into a tightly sized premultiplied BGRA image, scaled for
// a canvas of canvas_h pixels. Uses Qt (QPainter on a QImage), which is safe
// on any thread.
bool rasterize_overlay(const TextOverlay &overlay, uint32_t canvas_h, PageImage &out);

} // namespace oos
