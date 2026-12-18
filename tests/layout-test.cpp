// Self-check for the scroll-mode layout maths. Build with -DOOS_BUILD_TESTS=ON
// and run layout-test; it exits non-zero on the first failed check.
#include "render/layout.hpp"

#include <cstdio>
#include <cstdlib>

using namespace oos;

#define CHECK(c)                                                              \
	do {                                                                  \
		if (!(c)) {                                                   \
			std::fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); \
			std::exit(1);                                         \
		}                                                             \
	} while (0)

int main()
{
	// Two A4 portrait pages (595 x 842 pt) on a 1920 x 1080 canvas at 100%.
	const std::vector<PageSizePt> a4(2, PageSizePt{595.0, 842.0});
	StripLayout s = make_strip(a4, 1920, 1.0);
	CHECK(s.page_w == 1920);
	CHECK(s.gap == 38);
	CHECK(s.heights[0] == 2717); // 1920 * 842 / 595
	CHECK(s.tops[1] == 2717 + 38);
	CHECK(s.total_h == 2 * 2717 + 38);
	CHECK(strip_max_scroll(s, 1080) == s.total_h - 1080);
	CHECK(strip_page_at(s, 0) == 0);
	CHECK(strip_page_at(s, 2717 + 37) == 0); // gap belongs to the page above
	CHECK(strip_page_at(s, 2717 + 38) == 1);
	CHECK(strip_page_at(s, -5) == 0);

	// Top of the document: tile row 0 of page 0 fills the whole canvas.
	auto v = strip_visible_tiles(s, 1920, 1080, 0);
	CHECK(v.size() == 2);
	CHECK(v[0].page == 0 && v[0].row == 0 && v[0].dst_y == 0 && v[0].height == 1024);
	CHECK(v[1].row == 1 && v[1].dst_y == 1024 && v[1].src_y == 0 && v[1].height == 56);

	// Straddling the page break: end of page 0, the gap, start of page 1.
	v = strip_visible_tiles(s, 1920, 1080, 2300);
	CHECK(v.front().page == 0 && v.front().row == 2 && v.front().src_y == 2300 - 2048);
	CHECK(v.back().page == 1 && v.back().row == 0 && v.back().dst_y == (float)(2755 - 2300));
	uint32_t drawn = 0;
	for (const TileDraw &t : v)
		drawn += t.height;
	CHECK(drawn == 1080 - 38); // everything except the gap

	// Last tile row of a page is shorter than a full tile.
	TileRect r = strip_tile_rect(s, 1920, 0, 2);
	CHECK(r.y == 2048 && r.height == 2717 - 2048 && r.width == 1920 && r.x == 0);
	CHECK(strip_tile_rect(s, 1920, 0, 3).height == 0);

	// 200% zoom: page is twice the canvas width, tiles crop to the centre column.
	s = make_strip(a4, 1920, 2.0);
	r = strip_tile_rect(s, 1920, 0, 0);
	CHECK(r.width == 1920 && r.x == 960);
	v = strip_visible_tiles(s, 1920, 1080, 0);
	CHECK(v[0].dst_x == 0 && v[0].width == 1920);

	// 50% zoom on 16:9 slides: 960 x 540 pages, gap 19, centred; page 1 is cut at the bottom.
	s = make_strip(std::vector<PageSizePt>(5, PageSizePt{960.0, 540.0}), 1920, 0.5);
	v = strip_visible_tiles(s, 1920, 1080, 0);
	CHECK(v.size() == 2);
	CHECK(v[0].dst_x == 480.0f && v[0].width == 960 && v[0].height == 540);
	CHECK(v[1].page == 1 && v[1].dst_y == 559.0f && v[1].height == 1080 - 559);

	// Empty document.
	CHECK(make_strip({}, 1920, 1.0).tops.empty());
	CHECK(strip_visible_tiles(StripLayout{}, 1920, 1080, 0).empty());
	CHECK(strip_page_at(StripLayout{}, 0) == -1);

	std::puts("layout-test: all checks passed");
	return 0;
}
