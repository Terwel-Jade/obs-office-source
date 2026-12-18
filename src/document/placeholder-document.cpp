#include "document/placeholder-document.hpp"

#include <plugin-support.h>
#include <obs-module.h>

#include <algorithm>
#include <cmath>

namespace oos {

PlaceholderDocument::PlaceholderDocument(DocKind kind, std::string reason, int pages)
	: kind_(kind),
	  reason_(std::move(reason)),
	  pages_(pages)
{
}

OpenResult PlaceholderDocument::open(const std::string &path, const std::string &)
{
	obs_log(LOG_INFO, "Using placeholder pages for '%s': %s", path.c_str(), reason_.c_str());
	OpenResult r;
	r.ok = true;
	return r;
}

bool PlaceholderDocument::page_size(int index, double &width_pt, double &height_pt) const
{
	if (index < 0 || index >= pages_)
		return false;
	switch (kind_) {
	case DocKind::WordDocument:
	case DocKind::Pdf: // A4 portrait
		width_pt = 595.0;
		height_pt = 842.0;
		break;
	default: // 16:9 slide, 13.333in x 7.5in
		width_pt = 960.0;
		height_pt = 540.0;
		break;
	}
	return true;
}

static void hue_to_rgb(float h, uint8_t &r, uint8_t &g, uint8_t &b)
{
	float x = 1.0f - std::fabs(std::fmod(h * 6.0f, 2.0f) - 1.0f);
	float rf = 0, gf = 0, bf = 0;
	int seg = (int)(h * 6.0f) % 6;
	switch (seg) {
	case 0: rf = 1; gf = x; break;
	case 1: rf = x; gf = 1; break;
	case 2: gf = 1; bf = x; break;
	case 3: gf = x; bf = 1; break;
	case 4: rf = x; bf = 1; break;
	default: rf = 1; bf = x; break;
	}
	r = (uint8_t)(rf * 160 + 40);
	g = (uint8_t)(gf * 160 + 40);
	b = (uint8_t)(bf * 160 + 40);
}

bool PlaceholderDocument::render_page(int index, uint32_t width, uint32_t height, PageImage &out)
{
	if (index < 0 || index >= pages_ || width == 0 || height == 0)
		return false;

	out.width = width;
	out.height = height;
	out.bgra.assign((size_t)width * height * 4, 0);

	uint8_t r, g, b;
	hue_to_rgb((float)index / (float)std::max(pages_, 1), r, g, b);

	const uint32_t border = std::max<uint32_t>(4, width / 120);
	// One white square per page number, top-left, so pages are easy to tell apart.
	const uint32_t sq = std::max<uint32_t>(8, width / 24);
	const uint32_t gap = sq / 3;

	for (uint32_t y = 0; y < height; ++y) {
		for (uint32_t x = 0; x < width; ++x) {
			uint8_t *p = &out.bgra[((size_t)y * width + x) * 4];
			bool edge = x < border || y < border || x >= width - border || y >= height - border;
			float shade = 0.75f + 0.25f * (float)y / (float)height;
			bool marker = false;
			if (y >= border * 3 && y < border * 3 + sq && x >= border * 3) {
				uint32_t rel = x - border * 3;
				uint32_t cell = rel / (sq + gap);
				marker = cell < (uint32_t)(index + 1) && (rel % (sq + gap)) < sq;
			}
			if (edge || marker) {
				p[0] = p[1] = p[2] = 255;
			} else {
				p[0] = (uint8_t)(b * shade);
				p[1] = (uint8_t)(g * shade);
				p[2] = (uint8_t)(r * shade);
			}
			p[3] = 255;
		}
	}
	return true;
}

std::unique_ptr<Document> create_placeholder_document(DocKind kind, const std::string &reason)
{
	return std::make_unique<PlaceholderDocument>(kind, reason);
}

} // namespace oos
