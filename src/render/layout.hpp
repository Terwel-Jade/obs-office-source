#pragma once

#include <cstdint>
#include <vector>

namespace oos {

// Auto: scroll for PDF/Word/Excel (browser-like), paged for PowerPoint.
enum class RenderMode { Auto, Paged, Scroll };
enum class SizingMode { Fit, Stretch, Full, Fill };

RenderMode render_mode_from_string(const char *s);
SizingMode sizing_mode_from_string(const char *s);

struct PixelSize {
	uint32_t width = 0;
	uint32_t height = 0;
};

// Size (in pixels) a page should be rendered at, before it is placed on the
// canvas. The page is then drawn centred and clipped to the canvas, so
// Fill and Full may be larger than the canvas.
//   Fit     - whole page visible, aspect kept (letterbox)
//   Stretch - exactly the canvas size, aspect ignored
//   Full    - native size at 96 DPI, no scaling
//   Fill    - covers the canvas, aspect kept, overflow cropped
PixelSize scaled_page_size(double page_w_pt, double page_h_pt, uint32_t canvas_w, uint32_t canvas_h, SizingMode mode);

// Visible part of a centred texture inside the canvas.
struct Placement {
	float dst_x = 0, dst_y = 0;     // top-left on canvas
	uint32_t src_x = 0, src_y = 0;  // top-left inside the texture
	uint32_t width = 0, height = 0; // visible size (1:1 pixels)
};

Placement place_centered(uint32_t tex_w, uint32_t tex_h, uint32_t canvas_w, uint32_t canvas_h, int scroll_y = 0);

// ---------------------------------------------------------------------------
// Scroll mode: pages stacked top to bottom like a browser PDF viewer, all
// scaled to one width (canvas width x zoom). Pages are rendered in tiles of
// at most the canvas width x kTileHeight, so memory stays bounded at high
// zoom. Wider-than-canvas pages are cropped symmetrically (no sideways pan).

constexpr uint32_t kTileHeight = 1024;

struct PageSizePt {
	double width = 0, height = 0;
};

struct StripLayout {
	uint32_t page_w = 0;            // width of every page, pixels
	uint32_t gap = 0;               // space between pages, pixels
	std::vector<uint32_t> heights;  // per page, pixels
	std::vector<int64_t> tops;      // y of each page's top edge
	int64_t total_h = 0;
};

StripLayout make_strip(const std::vector<PageSizePt> &pages, uint32_t canvas_w, double zoom);
int64_t strip_max_scroll(const StripLayout &s, uint32_t canvas_h);
// Page whose span (including the gap after it) contains strip row y.
int strip_page_at(const StripLayout &s, int64_t y);

// Part of the page (in page pixels) that tile `row` covers.
struct TileRect {
	uint32_t x = 0, y = 0, width = 0, height = 0;
};
TileRect strip_tile_rect(const StripLayout &s, uint32_t canvas_w, int page, int row);

struct TileDraw {
	int page = 0, row = 0;
	float dst_x = 0, dst_y = 0;     // on canvas
	uint32_t src_y = 0;             // inside the tile texture (src_x is always 0)
	uint32_t width = 0, height = 0; // visible size
};
// Tiles overlapping canvas rows [0, canvas_h) when the strip is scrolled to scroll_px.
std::vector<TileDraw> strip_visible_tiles(const StripLayout &s, uint32_t canvas_w, uint32_t canvas_h,
					  int64_t scroll_px);

} // namespace oos
