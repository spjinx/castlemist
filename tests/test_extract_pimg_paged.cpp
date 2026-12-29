/// @file
/// @brief Data-free tests for large PIMG pictures read page by page
///        (castlemist/extract/pimg_paged.h): the grid of pages, the level a zoom
///        needs, the pages and tiles in a view, and what a block of pages is drawn as.

#include "test_framework.h"

#include "castlemist/extract/pimg_paged.h"
#include "internal.h"

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <set>
#include <vector>

namespace ex = castlemist::extract;

namespace {

/// The Tyria map's shape (97460): 80 x 112 pages of 512 px, 40,960 x 57,344.
ex::PagedImage tyria() {
    ex::PagedImage im;
    im.page_w = im.page_h = 512;
    im.cols = 80;
    im.rows = 112;
    im.format = "DXT1";
    im.cells.assign(size_t(im.cols) * im.rows, -1);
    return im;
}

/// A @p cols x @p rows grid of @p page px pages, every cell a solid page whose colour
/// is (col, row, 7, 255).
ex::PagedImage solid_grid(int cols, int rows, int page) {
    ex::PagedImage im;
    im.page_w = im.page_h = page;
    im.cols = cols;
    im.rows = rows;
    im.cells.assign(size_t(cols) * rows, -1);
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            ex::PagedImage::Page p;
            p.rgba[0] = uint8_t(c);
            p.rgba[1] = uint8_t(r);
            p.rgba[2] = 7;
            p.rgba[3] = 255;
            im.cells[size_t(r) * cols + c] = int32_t(im.pages.size());
            im.pages.push_back(p);
            ++im.solid;
        }
    return im;
}

const uint8_t* pixel(const ex::PagedPixels& px, int x, int y) { return &px.rgba[(size_t(y) * px.width + x) * 4]; }

} // namespace

// ------------------------------------------------------------------ layout --

CM_TEST(pimg_paged, the_tyria_map_is_40960_by_57344) {
    const ex::PagedImage im = tyria();
    CHECK(im.valid());
    CHECK(im.paged());
    CHECK_EQ(im.width(), int64_t(40960));
    CHECK_EQ(im.height(), int64_t(57344));
    CHECK_EQ(im.max_level(), 7);  // 512 >> 7 = 4 px
    CHECK_EQ(im.level_page_w(0), 512);
    CHECK_EQ(im.level_page_w(4), 32);
    CHECK_EQ(im.level_page_w(99), 4);  // clamped to the coarsest
    CHECK_EQ(im.level_width(4), int64_t(2560));
    CHECK_EQ(im.level_height(4), int64_t(3584));
}

CM_TEST(pimg_paged, a_picture_up_to_2048_is_not_paged) {
    ex::PagedImage im = solid_grid(4, 4, 512);  // 2048 x 2048
    CHECK(!im.paged());
    im = solid_grid(5, 4, 512);  // 2560 wide
    CHECK(im.paged());
    im = solid_grid(2, 3, 1024);  // 3072 tall
    CHECK(im.paged());
    CHECK(!ex::PagedImage{}.paged());
}

// The grid from an atlas: the crop by default, every page with full_atlas. Every page
// of a cell is kept, in the order the composed preview draws them: the solid ones
// first, then the textured ones, each in file order.
CM_TEST(pimg_paged, the_grid_of_an_atlas) {
    ex::PimgAtlas a;
    a.tileW = a.tileH = 512;
    a.format = 0x35545844;  // 'DXT5'
    auto add = [&](int cx, int cy, uint32_t file, uint8_t grey) {
        ex::PimgAtlas::Page p{cx, cy, file, {grey, grey, grey, 255}};
        a.pages.push_back(p);
    };
    add(2, 3, 100, 0);
    add(6, 3, 101, 0);
    add(2, 5, 102, 0);
    add(4, 4, 0, 50);    // solid, inside the textured rectangle
    add(0, 0, 0, 60);    // solid, outside it
    add(9, 9, 0, 70);    // solid, outside it
    add(2, 3, 0, 80);    // a solid page in a textured cell: drawn under the texture
    add(6, 3, 201, 0);   // a second texture for a cell: drawn over the first
    a.minX = 0; a.minY = 0; a.maxX = 9; a.maxY = 9;
    a.cropMinX = 2; a.cropMaxX = 6; a.cropMinY = 3; a.cropMaxY = 5;

    const ex::PagedImage crop = ex::paged_image_of(a, false);
    CHECK(crop.valid());
    CHECK_EQ(crop.cols, 5);
    CHECK_EQ(crop.rows, 3);
    CHECK_EQ(crop.grid_x0, 2);
    CHECK_EQ(crop.grid_y0, 3);
    CHECK_EQ(crop.format, std::string("DXT5"));
    CHECK_EQ(crop.textured, size_t(4));
    CHECK_EQ(crop.solid, size_t(2));
    CHECK_EQ(crop.textured_cells, size_t(3));
    auto over = [&](const ex::PagedImage& im, const ex::PagedImage::Page* p) {
        return p && p->next >= 0 ? &im.pages[size_t(p->next)] : nullptr;
    };
    // (2, 3): the solid page, then the texture over it.
    CHECK(crop.at(0, 0) && crop.at(0, 0)->file_id == 0u && crop.at(0, 0)->rgba[0] == 80);
    CHECK(over(crop, crop.at(0, 0)) && over(crop, crop.at(0, 0))->file_id == 100u);
    CHECK(over(crop, over(crop, crop.at(0, 0))) == nullptr);
    // (6, 3): both textures, the earlier under the later.
    CHECK(crop.at(4, 0) && crop.at(4, 0)->file_id == 101u);
    CHECK(over(crop, crop.at(4, 0)) && over(crop, crop.at(4, 0))->file_id == 201u);
    CHECK(over(crop, over(crop, crop.at(4, 0))) == nullptr);
    CHECK(crop.at(0, 2) && crop.at(0, 2)->file_id == 102u && crop.at(0, 2)->next < 0);
    CHECK(crop.at(2, 1) && crop.at(2, 1)->file_id == 0u && crop.at(2, 1)->rgba[0] == 50);
    CHECK(crop.at(1, 1) == nullptr);  // no page: clear
    CHECK(crop.at(5, 0) == nullptr);  // outside
    CHECK(crop.at(-1, 0) == nullptr);

    const ex::PagedImage full = ex::paged_image_of(a, true);
    CHECK_EQ(full.cols, 10);
    CHECK_EQ(full.rows, 10);
    CHECK_EQ(full.textured, size_t(4));
    CHECK_EQ(full.solid, size_t(4));
    CHECK(full.at(0, 0) && full.at(0, 0)->rgba[0] == 60);
    CHECK(full.at(2, 3) && full.at(2, 3)->file_id == 0u && over(full, full.at(2, 3))->file_id == 100u);

    CHECK(!ex::paged_image_of(ex::PimgAtlas{}, false).valid());
}

// A PIMG with two layers is terrain data, not a picture: layer 0's channels are blend
// weights, layer 1's are colour changes. The layers stand side by side, and a page's
// values are drawn as stored: an alpha of 0 is a weight of 0, it does not clear the rest.
CM_TEST(pimg_paged, the_layers_of_a_control_image_stand_side_by_side) {
    ex::PimgAtlas a;
    a.tileW = a.tileH = 64;
    a.format = 0x35545844;  // 'DXT5'
    ex::PimgAtlas::Layer l0, l1;
    l0.format = 0x35545844;
    l1.format = 0x31545844;  // 'DXT1'
    a.layers = {l0, l1};
    a.pages = {{3, 7, 0, {10, 20, 30, 0}, 0, 1}, {4, 7, 0, {40, 50, 60, 128}, 0, 1},
               {3, 7, 0, {70, 80, 90, 255}, 1, 1}, {4, 7, 0, {1, 2, 3, 4}, 9, 1}};  // no layer 9: drawn in layer 0
    a.minX = a.cropMinX = 3; a.maxX = a.cropMaxX = 4;
    a.minY = a.cropMinY = a.maxY = a.cropMaxY = 7;
    const uint8_t want[4][4] = {{10, 20, 30, 0}, {1, 2, 3, 4}, {70, 80, 90, 255}, {0, 0, 0, 0}};

    const ex::PagedImage im = ex::paged_image_of(a, false);
    CHECK_EQ(im.cols, 4);
    CHECK_EQ(im.rows, 1);
    CHECK(im.data);
    CHECK_EQ(im.format, std::string("DXT5 + DXT1, layers side by side"));
    ex::PagedPixels px;
    CHECK(ex::paged_render(im, ex::PagedSource(""), 0, {0, 0, 4, 1}, px));
    CHECK_EQ(px.width, 256);
    if (px.width == 256)
        for (int c = 0; c < 4; ++c) CHECK(std::memcmp(&px.rgba[size_t(c * 64 + 5) * 4], want[c], 4) == 0);

    Gw2Dat none;
    ExtractedEntry e;
    ex::composite_pimg(a, none, e);
    CHECK_EQ(e.preview_width, 256u);
    CHECK_EQ(e.preview_height, 64u);
    if (e.preview_width == 256u)
        for (int c = 0; c < 4; ++c) CHECK(std::memcmp(&e.preview_pixels[size_t(c * 64 + 5) * 4], want[c], 4) == 0);
}

// The pages of one cell are drawn one over the other with the composed preview's own
// blend: an opaque page hides what is under it, a clear one changes nothing, a partly
// clear one mixes. A texture that cannot be read hides the cell with the marked block.
CM_TEST(pimg_paged, the_pages_of_a_cell_are_blended_in_order) {
    // paged_blend itself.
    uint8_t o[4] = {10, 20, 30, 255};
    const uint8_t clear[4] = {255, 0, 0, 0}, solid[4] = {1, 2, 3, 255}, half[4] = {200, 100, 0, 128};
    ex::paged_blend(o, clear);
    CHECK(o[0] == 10 && o[1] == 20 && o[2] == 30 && o[3] == 255);  // the leftover red does not show
    ex::paged_blend(o, half);
    CHECK_EQ(int(o[3]), 255);
    CHECK(std::abs(int(o[0]) - 105) <= 1 && std::abs(int(o[1]) - 60) <= 1 && std::abs(int(o[2]) - 15) <= 1);
    ex::paged_blend(o, solid);
    CHECK(o[0] == 1 && o[1] == 2 && o[2] == 3 && o[3] == 255);
    uint8_t none[4] = {0, 0, 0, 0};
    ex::paged_blend(none, half);  // over nothing: the colour itself, at its own alpha
    CHECK(none[0] == 200 && none[1] == 100 && none[2] == 0 && none[3] == 128);

    // A cell with three solid pages: red, then half-clear blue, then a clear one.
    ex::PagedImage im;
    im.page_w = im.page_h = 8;
    im.cols = 2;
    im.rows = 1;
    im.cells = {0, 3};
    ex::PagedImage::Page red, blue, nothing, lone, lost;
    red.rgba[0] = 255; red.rgba[3] = 255; red.next = 1;
    blue.rgba[2] = 255; blue.rgba[3] = 128; blue.next = 2;
    nothing.rgba[1] = 255; nothing.rgba[3] = 0;
    lone.rgba[1] = 9; lone.rgba[3] = 255; lone.next = 4;
    lost.file_id = 77;  // no archive: cannot be read
    im.pages = {red, blue, nothing, lone, lost};
    const ex::PagedSource none_source("");
    std::vector<uint8_t> px(8 * 8 * 4), scratch;
    ex::PagedSource::CellCount n = none_source.render_cell(im, 0, 0, 8, 8, px.data(), scratch);
    CHECK_EQ(n.textured, 0);
    uint8_t want[4] = {0, 0, 0, 0};
    ex::paged_blend(want, red.rgba);
    ex::paged_blend(want, blue.rgba);
    ex::paged_blend(want, nothing.rgba);
    for (size_t k = 0; k < 64; ++k) CHECK(std::memcmp(&px[k * 4], want, 4) == 0);
    CHECK(want[0] > 100 && want[2] > 100 && want[1] == 0 && want[3] == 255);  // both colours, no green
    // A page that cannot be read: the marked block, counted, over the solid page.
    n = none_source.render_cell(im, 1, 0, 8, 8, px.data(), scratch);
    CHECK_EQ(n.textured, 1);
    CHECK_EQ(n.missing, 1);
    std::vector<uint8_t> block(8 * 8 * 4);
    ex::paged_missing_block(8, 8, block.data());
    CHECK(px == block);
    // The same through paged_render.
    ex::PagedPixels out;
    CHECK(ex::paged_render(im, none_source, 0, {0, 0, 2, 1}, out));
    CHECK_EQ(out.width, 16);
    CHECK(std::memcmp(&out.rgba[0], want, 4) == 0);
    CHECK(std::memcmp(&out.rgba[8 * 4], block.data(), 4) == 0);
    CHECK_EQ(out.missing, 1);
}

// A damaged PIMG cannot ask for more than a real map does: a page or a grid past the
// limits is not paged at all, so nothing is allocated for it.
CM_TEST(pimg_paged, a_grid_past_the_limits_is_refused) {
    auto atlas = [](int tile, int far_x, int far_y) {
        ex::PimgAtlas a;
        a.tileW = a.tileH = tile;
        a.pages.push_back({0, 0, 100, {0, 0, 0, 0}});
        a.pages.push_back({far_x, far_y, 101, {0, 0, 0, 0}});
        a.minX = a.cropMinX = 0; a.minY = a.cropMinY = 0;
        a.maxX = a.cropMaxX = far_x; a.maxY = a.cropMaxY = far_y;
        return a;
    };
    // The largest real grid, 134 x 207 pages of 512 px, and 1024 px pages: fine.
    CHECK(ex::paged_image_of(atlas(512, 133, 206), false).paged());
    CHECK(ex::paged_image_of(atlas(1024, 40, 40), false).paged());
    CHECK(ex::paged_image_of(atlas(ex::kPagedMaxPageSide, 3, 3), false).paged());
    // A page of a thousand million pixels a side.
    ex::PagedImage im = ex::paged_image_of(atlas(1000000000, 1, 1), false);
    CHECK(!im.valid() && !im.paged() && im.cells.empty());
    CHECK(!ex::paged_image_of(atlas(ex::kPagedMaxPageSide + 1, 3, 3), false).valid());
    // Pages at (0, 0) and (4000, 4000): 16 million cells.
    im = ex::paged_image_of(atlas(512, 4000, 4000), false);
    CHECK(!im.valid() && im.cells.empty());
    CHECK(!ex::paged_image_of(atlas(512, 16383, 16383), false).valid());
    CHECK(!ex::paged_image_of(atlas(512, 2000000000, 3), false).valid());
    // Sides so long that their product wraps to nothing.
    for (const auto& far : {std::pair{INT_MIN, INT_MAX}, std::pair{0, INT_MAX}, std::pair{-1600000000, 1600000000}}) {
        ex::PimgAtlas a = atlas(512, far.second, far.second);
        a.pages[0] = {far.first, far.first, 0, {1, 2, 3, 255}};
        a.minX = a.minY = a.cropMinX = a.cropMinY = far.first;
        for (bool full : {false, true}) {
            im = ex::paged_image_of(a, full);
            CHECK(!im.valid() && im.cells.empty());
        }
    }
    // Built by hand past the limits: valid as a grid, but not within_limits(), so not paged.
    ex::PagedImage hand = solid_grid(2, 2, 4096);
    CHECK(hand.valid() && !hand.within_limits() && !hand.paged());
    // Narrow pages cannot be drawn small: 4 x 2048 px pages by the hundred thousand.
    hand = ex::PagedImage{};
    hand.page_w = 4;
    hand.page_h = 2048;
    hand.cols = 1024;
    hand.rows = 500;
    hand.cells.assign(size_t(1024) * 500, -1);
    CHECK(hand.valid() && hand.max_level() == 0);
    CHECK(!hand.within_limits());  // 4,096 x 1,024,000 at its coarsest
}

// ------------------------------------------------------------------- level --

CM_TEST(pimg_paged, the_level_for_a_zoom) {
    const ex::PagedImage im = tyria();
    CHECK_EQ(ex::paged_level_for_zoom(im, 8.0), 0);
    CHECK_EQ(ex::paged_level_for_zoom(im, 1.0), 0);
    CHECK_EQ(ex::paged_level_for_zoom(im, 0.51), 0);
    CHECK_EQ(ex::paged_level_for_zoom(im, 0.5), 1);   // a 256 px page is exactly as sharp as the screen
    CHECK_EQ(ex::paged_level_for_zoom(im, 0.26), 1);
    CHECK_EQ(ex::paged_level_for_zoom(im, 0.25), 2);
    CHECK_EQ(ex::paged_level_for_zoom(im, 0.125), 3);
    CHECK_EQ(ex::paged_level_for_zoom(im, 0.0626), 3);
    CHECK_EQ(ex::paged_level_for_zoom(im, 0.0625), 4);
    CHECK_EQ(ex::paged_level_for_zoom(im, 0.016), 5);  // fitted in a 900 px pane
    CHECK_EQ(ex::paged_level_for_zoom(im, 0.0001), 7); // never past the coarsest
    CHECK_EQ(ex::paged_level_for_zoom(im, 0.0), 0);
    CHECK_EQ(ex::paged_level_for_zoom(im, -1.0), 0);
    // The level never draws a page smaller than the screen shows it.
    for (double z = 0.01; z < 2.0; z *= 1.07) {
        const int level = ex::paged_level_for_zoom(im, z);
        CHECK(im.level_page_w(level) >= im.page_w * z - 1e-6 || level == 0);
        if (level < im.max_level()) CHECK(im.level_page_w(level + 1) < im.page_w * z);
    }
    // A page that is not a power of two: 100, 50, 25, 12, 6.
    ex::PagedImage odd = solid_grid(40, 40, 100);
    CHECK_EQ(odd.max_level(), 4);
    CHECK_EQ(odd.level_page_w(3), 12);
    CHECK_EQ(ex::paged_level_for_zoom(odd, 0.5), 1);
    CHECK_EQ(ex::paged_level_for_zoom(odd, 0.13), 2);  // 13 px wanted: 12 is too few
    CHECK_EQ(ex::paged_level_for_zoom(odd, 0.12), 3);
}

CM_TEST(pimg_paged, the_level_that_fits_a_side) {
    const ex::PagedImage im = tyria();
    CHECK_EQ(ex::paged_level_fitting(im, 4096), 4);   // 2560 x 3584
    CHECK_EQ(ex::paged_level_fitting(im, 2048), 5);   // 1280 x 1792
    CHECK_EQ(ex::paged_level_fitting(im, 100000), 0);
    CHECK_EQ(ex::paged_level_fitting(im, 16), 7);     // nothing fits: the coarsest
}

// -------------------------------------------------------------------- view --

CM_TEST(pimg_paged, the_pages_in_a_view) {
    const ex::PagedImage im = tyria();
    // The whole picture, and more than it.
    CHECK(ex::paged_pages_in_view(im, 0, 0, 40960, 57344) == (ex::PagedSpan{0, 0, 80, 112}));
    CHECK(ex::paged_pages_in_view(im, -5000, -5000, 90000, 90000) == (ex::PagedSpan{0, 0, 80, 112}));
    // One page exactly; a pixel more on each side takes its neighbours.
    CHECK(ex::paged_pages_in_view(im, 1024, 2048, 512, 512) == (ex::PagedSpan{2, 4, 3, 5}));
    CHECK(ex::paged_pages_in_view(im, 1023, 2047, 514, 514) == (ex::PagedSpan{1, 3, 4, 6}));
    // A 1600 x 1000 pane at 100 %, somewhere in the middle.
    const ex::PagedSpan mid = ex::paged_pages_in_view(im, 20000, 30000, 1600, 1000);
    CHECK(mid == (ex::PagedSpan{39, 58, 43, 61}));
    CHECK_EQ(mid.count(), int64_t(12));
    // The bottom right corner.
    CHECK(ex::paged_pages_in_view(im, 40900, 57300, 500, 500) == (ex::PagedSpan{79, 111, 80, 112}));
    // Outside the picture, or no view at all.
    CHECK(ex::paged_pages_in_view(im, 41000, 0, 100, 100).empty());
    CHECK(ex::paged_pages_in_view(im, -200, -200, 100, 100).empty());
    CHECK(ex::paged_pages_in_view(im, 0, 0, 0, 100).empty());
    CHECK(ex::paged_pages_in_view(ex::PagedImage{}, 0, 0, 100, 100).empty());
}

CM_TEST(pimg_paged, the_tiles_in_a_view) {
    const ex::PagedImage im = tyria();
    // A tile is one page at level 0, 2 x 2 pages at level 1, 16 x 16 at level 4.
    CHECK_EQ(ex::paged_tile_pages_x(im, 0), 1);
    CHECK_EQ(ex::paged_tile_pages_x(im, 1), 2);
    CHECK_EQ(ex::paged_tile_pages_y(im, 4), 16);
    CHECK(ex::paged_tile_span(im, {1, 3, 5}) == (ex::PagedSpan{6, 10, 8, 12}));
    // Cut at the picture's edge: 80 = 5 x 16, 112 = 7 x 16; at level 3 (8 pages) too.
    CHECK(ex::paged_tile_span(im, {4, 4, 6}) == (ex::PagedSpan{64, 96, 80, 112}));
    CHECK(ex::paged_tile_span(im, {4, 5, 0}).empty());
    CHECK(ex::paged_tile_span(im, {0, -1, 0}).empty());

    // 1600 x 1000 at 100 %: 4 x 3 pages, so 12 tiles; the middle one first.
    auto tiles = ex::paged_tiles_in_view(im, 0, 20000, 30000, 1600, 1000);
    CHECK_EQ(tiles.size(), size_t(12));
    CHECK(tiles.front() == (ex::PagedTileId{0, 40, 59}) || tiles.front() == (ex::PagedTileId{0, 41, 59}));
    std::set<ex::PagedTileId> seen(tiles.begin(), tiles.end());
    CHECK_EQ(seen.size(), size_t(12));
    for (const auto& t : tiles) CHECK(t.level == 0 && t.tx >= 39 && t.tx <= 42 && t.ty >= 58 && t.ty <= 60);

    // The same pane at 25 %: 6400 x 4000 map pixels, level 2 (4 pages a tile).
    tiles = ex::paged_tiles_in_view(im, 2, 20000, 30000, 6400, 4000);
    // pages 39..51 x 58..66 -> tiles 9..12 x 14..16
    CHECK_EQ(tiles.size(), size_t(12));
    // Every page in view is in one of the tiles.
    const ex::PagedSpan pages = ex::paged_pages_in_view(im, 20000, 30000, 6400, 4000);
    for (int r = pages.r0; r < pages.r1; ++r)
        for (int c = pages.c0; c < pages.c1; ++c) {
            bool found = false;
            for (const auto& t : tiles) {
                const ex::PagedSpan s = ex::paged_tile_span(im, t);
                found = found || (c >= s.c0 && c < s.c1 && r >= s.r0 && r < s.r1);
            }
            CHECK(found);
        }
    CHECK(ex::paged_tiles_in_view(im, 0, 50000, 0, 100, 100).empty());

    // A page larger than a tile: one page a tile.
    const ex::PagedImage big = solid_grid(3, 3, 1024);
    CHECK_EQ(ex::paged_tile_pages_x(big, 0), 1);
    CHECK_EQ(ex::paged_tile_pages_x(big, 1), 1);
    CHECK_EQ(ex::paged_tile_pages_x(big, 2), 2);
}

// ------------------------------------------------------------------ pixels --

// A block of pages with no archive: solid pages are their colour, a cell without a
// page is clear, and a textured page that cannot be read is marked and counted.
CM_TEST(pimg_paged, a_block_of_pages_is_drawn_page_by_page) {
    ex::PagedImage im = solid_grid(6, 5, 64);
    im.cells[size_t(1) * 6 + 2] = -1;  // (2, 1): no page
    ex::PagedImage::Page lost;         // (3, 1): a texture that is not in the archive
    lost.file_id = 4242;
    im.cells[size_t(1) * 6 + 3] = int32_t(im.pages.size());
    im.pages.push_back(lost);
    const ex::PagedSource none("");

    ex::PagedPixels px;
    CHECK(ex::paged_render(im, none, 0, {1, 1, 5, 3}, px));
    CHECK_EQ(px.width, 4 * 64);
    CHECK_EQ(px.height, 2 * 64);
    CHECK_EQ(px.textured, 1);
    CHECK_EQ(px.missing, 1);
    // (1, 1) solid: its colour, corner to corner.
    CHECK_EQ(int(pixel(px, 0, 0)[0]), 1);
    CHECK_EQ(int(pixel(px, 63, 63)[1]), 1);
    CHECK_EQ(int(pixel(px, 63, 63)[3]), 255);
    // (2, 1) no page: clear.
    CHECK_EQ(int(pixel(px, 64 + 10, 10)[3]), 0);
    // (3, 1) missing: the dark red block, its cross brighter.
    CHECK_EQ(int(pixel(px, 128 + 40, 5)[0]), 0x48);
    CHECK_EQ(int(pixel(px, 128 + 40, 5)[3]), 255);
    CHECK_EQ(int(pixel(px, 128, 0)[0]), 0xE0);
    // (4, 2) solid, bottom right.
    CHECK_EQ(int(pixel(px, 255, 127)[0]), 4);
    CHECK_EQ(int(pixel(px, 255, 127)[1]), 2);

    // A coarser level: the same block at 16 px a page; on several threads the same pixels.
    ex::PagedPixels small, threaded;
    CHECK(ex::paged_render(im, none, 2, {0, 0, 6, 5}, small));
    CHECK_EQ(small.width, 6 * 16);
    CHECK_EQ(small.height, 5 * 16);
    CHECK_EQ(int(pixel(small, 5 * 16 + 3, 4 * 16 + 3)[0]), 5);
    CHECK(ex::paged_render(im, none, 2, {0, 0, 6, 5}, threaded, 4));
    CHECK(small.rgba == threaded.rgba);
    CHECK_EQ(threaded.missing, 1);

    // A span past the grid is cut; an empty one draws nothing.
    CHECK(ex::paged_render(im, none, 0, {4, 3, 99, 99}, px));
    CHECK_EQ(px.width, 2 * 64);
    CHECK_EQ(px.height, 2 * 64);
    CHECK(ex::paged_render(im, none, 0, {3, 3, 3, 9}, px));
    CHECK_EQ(px.width, 0);

    // Asked to stop: no pixels promised.
    std::atomic<bool> stop{true};
    CHECK(!ex::paged_render(im, none, 0, {0, 0, 6, 5}, px, 1, &stop));
}
