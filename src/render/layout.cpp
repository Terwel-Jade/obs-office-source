#include "render/layout.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace oos {

RenderMode render_mode_from_string(const char *s)
{
	return (s && strcmp(s, "scroll") == 0) ? RenderMode::Scroll : RenderMode::Paged;
}

SizingMode sizing_mode_from_string(const char *s)
{
	if (!s)
		return SizingMode::Fit;
	if (strcmp(s, "stretch") == 0)
		return SizingMode::Stretch;
	if (strcmp(s, "full") == 0)
		return SizingMode::Full;
	if (strcmp(s, "fill") == 0)
		return SizingMode::Fill;
	return SizingMode::Fit;
}

PixelSize scaled_page_size(double page_w_pt, double page_h_pt, uint32_t canvas_w, uint32_t canvas_h, SizingMode mode)
{
	PixelSize out;
	if (page_w_pt <= 0 || page_h_pt <= 0 || canvas_w == 0 || canvas_h == 0)
		return out;

	const double sx = (double)canvas_w / page_w_pt;
	const double sy = (double)canvas_h / page_h_pt;
	double w = 0, h = 0;

	switch (mode) {
	case SizingMode::Stretch:
		w = canvas_w;
		h = canvas_h;
		break;
	case SizingMode::Full:
		w = page_w_pt * 96.0 / 72.0;
		h = page_h_pt * 96.0 / 72.0;
		break;
	case SizingMode::Fill: {
		double s = std::max(sx, sy);
		w = page_w_pt * s;
		h = page_h_pt * s;
		break;
	}
	case SizingMode::Fit:
	default: {
		double s = std::min(sx, sy);
		w = page_w_pt * s;
		h = page_h_pt * s;
		break;
	}
	}

	// Keep textures within a sane GPU limit.
	const double max_dim = 8192.0;
	if (w > max_dim || h > max_dim) {
		double s = max_dim / std::max(w, h);
		w *= s;
		h *= s;
	}
	out.width = (uint32_t)std::max(1.0, std::round(w));
	out.height = (uint32_t)std::max(1.0, std::round(h));
	return out;
}

Placement place_centered(uint32_t tex_w, uint32_t tex_h, uint32_t canvas_w, uint32_t canvas_h, int scroll_y)
{
	Placement p;
	// Horizontal: centre; crop symmetrically if wider than the canvas.
	if (tex_w <= canvas_w) {
		p.dst_x = (float)(canvas_w - tex_w) / 2.0f;
		p.src_x = 0;
		p.width = tex_w;
	} else {
		p.dst_x = 0;
		p.src_x = (tex_w - canvas_w) / 2;
		p.width = canvas_w;
	}

	// Vertical: centre when it fits; otherwise crop, offset by scroll_y.
	if (tex_h <= canvas_h) {
		p.dst_y = (float)(canvas_h - tex_h) / 2.0f;
		p.src_y = 0;
		p.height = tex_h;
	} else {
		int max_off = (int)(tex_h - canvas_h);
		int centre = max_off / 2;
		int off = std::clamp(centre + scroll_y, 0, max_off);
		p.dst_y = 0;
		p.src_y = (uint32_t)off;
		p.height = canvas_h;
	}
	return p;
}

} // namespace oos
