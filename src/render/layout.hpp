#pragma once

#include <cstdint>

namespace oos {

enum class RenderMode { Paged, Scroll };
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

} // namespace oos
