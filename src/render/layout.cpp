#include "render/layout.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace oos {

RenderMode render_mode_from_string(const char *s)
{
	if (s && strcmp(s, "scroll") == 0)
		return RenderMode::Scroll;
	if (s && strcmp(s, "paged") == 0)
		return RenderMode::Paged;
	return RenderMode::Auto;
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

StripLayout make_strip(const std::vector<PageSizePt> &pages, uint32_t canvas_w, double zoom)
{
	StripLayout s;
	if (pages.empty() || canvas_w == 0 || zoom <= 0)
		return s;

	s.page_w = (uint32_t)std::clamp(std::lround(canvas_w * zoom), 1L, 32768L);
	s.gap = (uint32_t)std::lround(s.page_w * 0.02);
	int64_t y = 0;
	for (const PageSizePt &p : pages) {
		const double aspect = (p.width > 0 && p.height > 0) ? p.height / p.width : 1.0;
		const uint32_t h = (uint32_t)std::max(1L, std::lround(s.page_w * aspect));
		s.tops.push_back(y);
		s.heights.push_back(h);
		y += (int64_t)h + s.gap;
	}
	s.total_h = y - s.gap;
	return s;
}

int64_t strip_max_scroll(const StripLayout &s, uint32_t canvas_h)
{
	return std::max<int64_t>(0, s.total_h - (int64_t)canvas_h);
}

int strip_page_at(const StripLayout &s, int64_t y)
{
	if (s.tops.empty())
		return -1;
	const auto it = std::upper_bound(s.tops.begin(), s.tops.end(), y);
	return std::clamp((int)(it - s.tops.begin()) - 1, 0, (int)s.tops.size() - 1);
}

TileRect strip_tile_rect(const StripLayout &s, uint32_t canvas_w, int page, int row)
{
	TileRect r;
	if (page < 0 || page >= (int)s.heights.size() || row < 0)
		return r;
	const uint64_t y = (uint64_t)row * kTileHeight;
	if (y >= s.heights[page])
		return r;
	r.width = std::min(s.page_w, canvas_w);
	r.x = (s.page_w - r.width) / 2;
	r.y = (uint32_t)y;
	r.height = (uint32_t)std::min<uint64_t>(kTileHeight, s.heights[page] - y);
	return r;
}

std::vector<TileDraw> strip_visible_tiles(const StripLayout &s, uint32_t canvas_w, uint32_t canvas_h,
					  int64_t scroll_px)
{
	std::vector<TileDraw> out;
	if (s.tops.empty() || canvas_w == 0 || canvas_h == 0)
		return out;

	const uint32_t tile_w = std::min(s.page_w, canvas_w);
	const float dst_x = s.page_w < canvas_w ? (float)(canvas_w - s.page_w) / 2.0f : 0.0f;
	const int64_t ch = canvas_h;
	const int64_t th_max = kTileHeight;

	for (int i = strip_page_at(s, std::max<int64_t>(0, scroll_px)); i < (int)s.tops.size(); ++i) {
		const int64_t top = s.tops[i] - scroll_px;
		const int64_t h = s.heights[i];
		if (top >= ch)
			break;
		if (top + h <= 0)
			continue;
		for (int64_t r = top < 0 ? -top / th_max : 0; r * th_max < h; ++r) {
			const int64_t ty = top + r * th_max;
			if (ty >= ch)
				break;
			const int64_t y0 = std::max<int64_t>(0, ty);
			const int64_t y1 = std::min<int64_t>(ch, ty + std::min(th_max, h - r * th_max));
			if (y1 <= y0)
				continue;
			out.push_back({i, (int)r, dst_x, (float)y0, (uint32_t)(y0 - ty), tile_w, (uint32_t)(y1 - y0)});
		}
	}
	return out;
}

} // namespace oos
