/// @file
/// @brief Data-free tests for a large map behind the shell's image viewer
///        (castlemist/ui/shell_paged.h): what a view needs, the tile cache and its
///        cap, the loader on a map with no archive, the channel buttons, and the
///        sizes a map can be saved at.
///
/// Real maps are in tests/test_pimg_paged_dat.cpp.

#include "test_framework.h"

#include "castlemist/core/write_atomic.h"
#include "castlemist/ui/shell_image.h"
#include "castlemist/ui/shell_paged.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

namespace shell = castlemist::ui::shell;
namespace ex = castlemist::extract;

namespace {

ex::PagedImage tyria() {
    ex::PagedImage im;
    im.page_w = im.page_h = 512;
    im.cols = 80;
    im.rows = 112;
    im.cells.assign(size_t(im.cols) * im.rows, -1);
    return im;
}

/// Solid pages (col, row, 7, 255) everywhere, except: no page where (col + row) % 5 == 0,
/// and a texture that cannot be read where (col + row) % 7 == 0.
std::shared_ptr<ex::PagedImage> mixed_grid(int cols, int rows, int page) {
    auto im = std::make_shared<ex::PagedImage>();
    im->page_w = im->page_h = page;
    im->cols = cols;
    im->rows = rows;
    im->cells.assign(size_t(cols) * rows, -1);
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            if ((c + r) % 5 == 0) continue;
            ex::PagedImage::Page p;
            if ((c + r) % 7 == 0) {
                p.file_id = 1000u + uint32_t(r * cols + c);
                ++im->textured;
            } else {
                p.rgba[0] = uint8_t(c);
                p.rgba[1] = uint8_t(r);
                p.rgba[2] = 7;
                p.rgba[3] = 255;
                ++im->solid;
            }
            im->cells[size_t(r) * cols + c] = int32_t(im->pages.size());
            im->pages.push_back(p);
        }
    return im;
}

std::shared_ptr<const ex::PagedPixels> tile_of(size_t bytes) {
    auto px = std::make_shared<ex::PagedPixels>();
    px->rgba.assign(bytes, 0);
    return px;
}

} // namespace

// -------------------------------------------------------------------- view --

CM_TEST(shell_paged, the_overview_of_the_tyria_map_is_2560_by_3584) {
    const ex::PagedImage im = tyria();
    CHECK_EQ(shell::paged_overview_level(im), 4);  // 32 px a page: 9.2 million pixels
    // A map of 134 x 207 pages (68,608 x 105,984): 4288 x 6624 is too large, so 16 px a page.
    ex::PagedImage wide = im;
    wide.cols = 134;
    wide.rows = 207;
    wide.cells.assign(size_t(wide.cols) * wide.rows, -1);
    CHECK_EQ(shell::paged_overview_level(wide), 5);
    // A map just over the bound keeps every pixel: its overview is the map.
    ex::PagedImage small = im;
    small.cols = 5;
    small.rows = 4;
    small.cells.assign(20, -1);
    CHECK_EQ(shell::paged_overview_level(small), 0);
}

CM_TEST(shell_paged, a_view_needs_tiles_only_past_the_overview) {
    const ex::PagedImage im = tyria();
    const int overview = shell::paged_overview_level(im);
    // Fitted in a pane, and up to 6.25 %: the overview is as sharp as the screen.
    shell::PagedPlan plan = shell::paged_plan(im, overview, {0.016, 0, 0, 40960, 57344});
    CHECK(plan.overview_only);
    CHECK(plan.tiles.empty());
    plan = shell::paged_plan(im, overview, {0.0625, 0, 0, 25600, 16000});
    CHECK(plan.overview_only);
    // 10 %: level 3, 64 px a page, 8 x 8 pages a tile.
    plan = shell::paged_plan(im, overview, {0.10, 4096, 8192, 16000, 10000});
    CHECK(!plan.overview_only);
    CHECK_EQ(plan.level, 3);
    CHECK_EQ(plan.tiles.size(), size_t(4 * 3));  // tiles 1..4 x 2..4 (of 4096 map pixels)
    // 100 %: a 1600 x 1000 pane shows 12 pages.
    plan = shell::paged_plan(im, overview, {1.0, 20000, 30000, 1600, 1000});
    CHECK_EQ(plan.level, 0);
    CHECK_EQ(plan.tiles.size(), size_t(12));
    // 800 %: still level 0, one page.
    plan = shell::paged_plan(im, overview, {8.0, 20500, 30300, 200, 125});
    CHECK_EQ(plan.level, 0);
    CHECK_EQ(plan.tiles.size(), size_t(1));
    CHECK(plan.tiles[0] == (ex::PagedTileId{0, 40, 59}));
}

// ------------------------------------------------------------------- cache --

CM_TEST(shell_paged, the_cache_keeps_to_its_cap) {
    CHECK_EQ(shell::kPagedCacheBytes, size_t(128) << 20);
    shell::PagedTileCache cache(10 << 20);  // room for ten 1 MB tiles
    CHECK_EQ(cache.cap(), size_t(10) << 20);
    for (int i = 0; i < 10; ++i) cache.put({0, i, 0}, tile_of(1 << 20));
    CHECK_EQ(cache.size(), size_t(10));
    CHECK_EQ(cache.bytes(), size_t(10) << 20);
    // One more: the oldest goes.
    cache.put({0, 10, 0}, tile_of(1 << 20));
    CHECK_EQ(cache.size(), size_t(10));
    CHECK(cache.bytes() <= cache.cap());
    CHECK(!cache.has({0, 0, 0}));
    CHECK(cache.has({0, 1, 0}));
    // A tile just used is kept over one that was not.
    CHECK(cache.get({0, 1, 0}) != nullptr);
    cache.put({0, 11, 0}, tile_of(1 << 20));
    CHECK(cache.has({0, 1, 0}));
    CHECK(!cache.has({0, 2, 0}));
    CHECK(cache.get({0, 2, 0}) == nullptr);
    // A large tile pushes out as many as it needs.
    cache.put({1, 0, 0}, tile_of(4 << 20));
    CHECK(cache.bytes() <= cache.cap());
    CHECK_EQ(cache.size(), size_t(7));
    // The same tile again replaces its copy: no double count.
    cache.put({1, 0, 0}, tile_of(2 << 20));
    CHECK_EQ(cache.bytes(), size_t(8) << 20);
    // A tile larger than the whole cap is kept alone rather than refused.
    cache.put({2, 0, 0}, tile_of(11 << 20));
    CHECK_EQ(cache.size(), size_t(1));
    CHECK(cache.has({2, 0, 0}));
    // However many tiles a long session loads, the cap holds.
    shell::PagedTileCache session;
    for (int i = 0; i < 400; ++i) {
        session.put({0, i % 80, i / 80}, tile_of(size_t(512) * 512 * 4));
        CHECK(session.bytes() <= shell::kPagedCacheBytes);
    }
    CHECK_EQ(session.size(), size_t(128));  // 128 MB of 1 MB tiles
    session.clear();
    CHECK_EQ(session.bytes(), size_t(0));
    CHECK_EQ(session.size(), size_t(0));
}

// ------------------------------------------------------------------ loader --

// A map with no archive behind it: the loader still finishes, the overview shows the
// solid pages, the pages it cannot read are marked and counted, and tiles arrive.
CM_TEST(shell_paged, the_loader_fills_the_overview_and_counts_missing_pages) {
    const auto im = mixed_grid(40, 30, 512);  // 20,480 x 15,360
    std::atomic<int> wakes{0};
    shell::PagedLoader loader(im, "", [&] { ++wakes; }, 4);
    CHECK(loader.wait_idle(20000));
    CHECK_EQ(loader.overview_level(), 3);  // 64 px a page: 2560 x 1920
    CHECK_EQ(loader.overview_width(), 2560);
    CHECK_EQ(loader.overview_height(), 1920);
    const auto p = loader.progress();
    CHECK_EQ(p.pages, im->textured);
    CHECK_EQ(p.pages_done, im->textured);
    CHECK_EQ(p.pages_missing, im->textured);  // none can be read
    CHECK(p.overview_done());
    CHECK(wakes.load() >= 1);

    uint64_t seen = 0;
    std::vector<uint8_t> ov;
    CHECK(loader.read_overview(seen, [&](const uint8_t* rgba) { ov.assign(rgba, rgba + size_t(2560) * 1920 * 4); }));
    CHECK(!loader.read_overview(seen, [&](const uint8_t*) { CHECK(false); }));  // nothing new
    auto at = [&](int col, int row) { return &ov[(size_t(row * 64 + 20) * 2560 + size_t(col * 64 + 3)) * 4]; };
    CHECK_EQ(int(at(1, 1)[0]), 1);     // solid
    CHECK_EQ(int(at(1, 1)[3]), 255);
    CHECK_EQ(int(at(3, 2)[3]), 0);     // (3 + 2) % 5 == 0: no page, clear
    CHECK_EQ(int(at(3, 4)[0]), 0x48);  // (3 + 4) % 7 == 0: missing, marked
    CHECK_EQ(int(at(39, 29)[0]), 39);  // the last cell

    // Tiles: level 0 around the middle. The overview's level and coarser are not loaded.
    loader.want({{0, 20, 15}, {0, 21, 15}, {1, 5, 5}, {3, 0, 0}, {0, 999, 0}, {0, 20, 15}});
    CHECK(loader.wait_idle(20000));
    auto tiles = loader.take();
    CHECK_EQ(tiles.size(), size_t(3));
    CHECK(loader.take().empty());
    for (const auto& t : tiles) {
        CHECK(t.pixels != nullptr);
        if (t.id.level == 0) {
            CHECK_EQ(t.pixels->width, 512);
            CHECK_EQ(t.pixels->height, 512);
        } else {
            CHECK_EQ(t.id.level, 1);
            CHECK_EQ(t.pixels->width, 512);  // 2 x 2 pages of 256
        }
    }
}

// Letting go of a map stops its loader at once, with work still waiting.
CM_TEST(shell_paged, destroying_the_loader_stops_it) {
    const auto im = mixed_grid(120, 120, 512);
    const auto t0 = std::chrono::steady_clock::now();
    {
        shell::PagedLoader loader(im, "", {}, 4);
        std::vector<ex::PagedTileId> many;
        for (int y = 0; y < 60; ++y)
            for (int x = 0; x < 60; ++x) many.push_back({1, x, y});
        loader.want(many);
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("    a loader with 3,600 tiles waiting stopped in %.0f ms\n", ms);
    CHECK(ms < 5000);
}

// ---------------------------------------------------------------- channels --

// paged_compose draws what image_compose draws, for every setting of the buttons.
CM_TEST(shell_paged, the_channel_buttons_draw_as_for_any_image) {
    const int w = 7, h = 5;
    auto px = std::make_shared<std::vector<uint8_t>>(size_t(w) * h * 4);
    for (size_t i = 0; i < px->size(); ++i) (*px)[i] = uint8_t(i * 37 + 11);
    shell::ImagePixels im;
    im.width = w;
    im.height = h;
    im.rgba = px;
    for (unsigned channels = 0; channels <= shell::kImageAll; ++channels) {
        std::vector<uint8_t> want(px->size()), got(px->size());
        shell::image_compose(im, channels, 0, want.data());
        shell::paged_compose(px->data(), size_t(w) * h, channels, got.data());
        CHECK(want == got);
    }
}

// ------------------------------------------------------------------ export --

CM_TEST(shell_paged, the_sizes_a_map_can_be_saved_at) {
    const ex::PagedImage im = tyria();
    const auto sizes = shell::paged_export_sizes(im);
    CHECK_EQ(sizes.size(), size_t(8));  // 512 px a page down to 4
    // Full size: too large for one picture, so parts of at most 4096 px, cut between pages.
    CHECK_EQ(sizes[0].width, int64_t(40960));
    CHECK_EQ(sizes[0].height, int64_t(57344));
    CHECK_EQ(sizes[0].parts_x, 10);
    CHECK_EQ(sizes[0].parts_y, 14);
    CHECK_EQ(sizes[0].label(), std::string("40,960 \xC3\x97 57,344 px in 140 pictures"));
    CHECK_EQ(sizes[1].label(), std::string("20,480 \xC3\x97 28,672 px in 35 pictures"));
    CHECK_EQ(sizes[2].label(), std::string("10,240 \xC3\x97 14,336 px in 12 pictures"));
    // 5,120 x 7,168 is 36.7 million pixels: one picture.
    CHECK_EQ(sizes[3].parts(), 1);
    CHECK_EQ(sizes[3].label(), std::string("5,120 \xC3\x97 7,168 px"));
    CHECK_EQ(sizes[7].label(), std::string("320 \xC3\x97 448 px"));
    // No size is ever smaller than it says: parts times part size covers every page.
    for (const auto& s : sizes) {
        const int across = (im.cols + s.parts_x - 1) / s.parts_x, down = (im.rows + s.parts_y - 1) / s.parts_y;
        CHECK(across * s.parts_x >= im.cols);
        CHECK(down * s.parts_y >= im.rows);
        if (s.parts() > 1) CHECK(across * im.level_page_w(s.level) <= shell::kPagedPartSide);
    }
    CHECK(shell::paged_export_part_path(L"C:\\out\\map.png", sizes[3], 0, 0) == L"C:\\out\\map.png");
    CHECK(shell::paged_export_part_path(L"C:\\out\\map.png", sizes[0], 4, 1) == L"C:\\out\\map_r02_c05.png");
    CHECK(shell::paged_export_sizes(ex::PagedImage{}).empty());
}

// ------------------------------------------- levels, edges and cancelled reads --

namespace {

std::shared_ptr<ex::PagedImage> solid_map(int cols, int rows, int page) {
    auto im = std::make_shared<ex::PagedImage>();
    im->page_w = im->page_h = page;
    im->cols = cols;
    im->rows = rows;
    im->cells.assign(size_t(cols) * rows, -1);
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            ex::PagedImage::Page p;
            p.rgba[0] = uint8_t(c);
            p.rgba[1] = uint8_t(r);
            p.rgba[3] = 255;
            im->cells[size_t(r) * cols + c] = int32_t(im->pages.size());
            im->pages.push_back(p);
            ++im->solid;
        }
    return im;
}

// The viewer's loop, as ImageHub runs it: a step, then wait for the loader's wake.
// Returns the steps it took to settle, or -1 when it did not within 30.
int settle(shell::PagedLoader& loader, shell::PagedTileCache& cache, const shell::PagedView& view, shell::PagedShow& show) {
    for (int step = 1; step <= 30; ++step) {
        show = shell::paged_refresh(loader, cache, view);
        if (show.waiting == 0) return step;
        if (!loader.wait_idle(60000)) return -1;
    }
    return -1;
}

} // namespace

// A view never needs more tiles than the cache may hold: the level is made coarser
// until its tiles fit. The two views the review named.
CM_TEST(shell_paged, a_view_larger_than_the_cache_is_drawn_coarser) {
    // 1024 px pages, a 3000 x 1900 pane at 51 %: 35 tiles of 4 MB are 140 MB.
    const auto big = solid_map(40, 30, 1024);
    const int big_overview = shell::paged_overview_level(*big);
    const shell::PagedView a{0.51, 3000, 2000, 3000 / 0.51, 1900 / 0.51};
    CHECK_EQ(shell::paged_tile_bytes(*big, 0), size_t(4) << 20);
    CHECK_EQ(ex::paged_tiles_in_view(*big, 0, a.x, a.y, a.w, a.h).size(), size_t(35));
    shell::PagedPlan plan = shell::paged_plan(*big, big_overview, a);
    CHECK_EQ(plan.sharp_level, 0);
    CHECK_EQ(plan.level, 1);
    CHECK(!plan.overview_only);
    CHECK(plan.tiles.size() * shell::paged_tile_bytes(*big, plan.level) <= shell::kPagedCacheBytes);
    // 512 px pages, a 3800 x 2000 pane at 50.1 %: 144 tiles of 1 MB.
    const auto map = solid_map(80, 112, 512);
    const int overview = shell::paged_overview_level(*map);
    const shell::PagedView b{0.501, 1000, 1000, 3800 / 0.501, 2000 / 0.501};
    CHECK_EQ(ex::paged_tiles_in_view(*map, 0, b.x, b.y, b.w, b.h).size(), size_t(144));
    plan = shell::paged_plan(*map, overview, b);
    CHECK_EQ(plan.sharp_level, 0);
    CHECK_EQ(plan.level, 1);
    CHECK(plan.tiles.size() * shell::paged_tile_bytes(*map, plan.level) <= shell::kPagedCacheBytes);
    // A view that fits is drawn at the level its zoom asks for.
    plan = shell::paged_plan(*map, overview, {1.0, 20000, 30000, 1600, 1000});
    CHECK_EQ(plan.level, 0);
    CHECK_EQ(plan.tiles.size(), size_t(12));
    // With almost no room, every level down to the overview is tried: then no tiles at all.
    plan = shell::paged_plan(*map, overview, b, size_t(1) << 20);
    CHECK(plan.overview_only);
    CHECK(plan.tiles.empty());
    // Whatever the zoom and the pane, the plan fits.
    for (double zoom : {0.03, 0.07, 0.13, 0.26, 0.5, 0.51, 0.99, 1.0, 2.0, 8.0})
        for (double pane : {800.0, 1920.0, 3840.0, 7680.0}) {
            const shell::PagedPlan p = shell::paged_plan(*map, overview, {zoom, 5000, 5000, pane / zoom, pane * 0.6 / zoom});
            CHECK(p.tiles.size() * shell::paged_tile_bytes(*map, p.level) <= shell::kPagedCacheBytes);
            const shell::PagedPlan q = shell::paged_plan(*big, big_overview, {zoom, 5000, 5000, pane / zoom, pane * 0.6 / zoom});
            CHECK(q.tiles.size() * shell::paged_tile_bytes(*big, q.level) <= shell::kPagedCacheBytes);
        }
}

// At 150 % Windows scaling a screen pixel of the view is 1.5 pixels of the monitor:
// the level is picked for those, or the picture is soft.
CM_TEST(shell_paged, the_level_counts_the_screens_own_pixels) {
    const auto map = solid_map(80, 112, 512);
    const int overview = shell::paged_overview_level(*map);
    shell::PagedView v{0.4, 20000, 30000, 4000, 2500};
    CHECK_EQ(shell::paged_plan(*map, overview, v).level, 1);  // 40 %: half size is enough
    v.scale = 1.5;                                            // 60 % of the monitor's pixels: full size
    CHECK_EQ(shell::paged_plan(*map, overview, v).level, 0);
    v.zoom = 1.0;
    CHECK_EQ(shell::paged_plan(*map, overview, v).level, 0);
    v.zoom = 0.02;  // 3 %: the overview (32 px a page, 6.25 %) is enough
    CHECK(shell::paged_plan(*map, overview, v).overview_only);
    v.zoom = 0.05;  // 7.5 % of the monitor's pixels: one level past the overview
    v.w = 32000;
    v.h = 20000;
    CHECK(!shell::paged_plan(*map, overview, v).overview_only);
    v.scale = 1.0;  // 5 % unscaled: the overview does
    CHECK(shell::paged_plan(*map, overview, v).overview_only);
}

// The tiles the view needs are never dropped, however many others arrive.
CM_TEST(shell_paged, the_tiles_in_view_are_not_dropped) {
    shell::PagedTileCache cache(4 << 20);
    std::vector<ex::PagedTileId> view;
    for (int i = 0; i < 4; ++i) view.push_back({0, i, 0});
    cache.pin(view);
    for (int i = 0; i < 4; ++i) cache.put({0, i, 0}, tile_of(1 << 20));
    for (int i = 0; i < 50; ++i) cache.put({1, i, 7}, tile_of(1 << 20));
    for (const auto& id : view) CHECK(cache.has(id));
    CHECK_EQ(cache.size(), size_t(5));  // the view's four and the tile just put
    // Pinned tiles past the cap stay too (a plan never asks for that; the cache must not loop).
    cache.put({0, 9, 9}, tile_of(1 << 20));
    for (const auto& id : view) CHECK(cache.has(id));
    // Another view: the old tiles may go again.
    cache.pin({{2, 0, 0}});
    cache.put({2, 0, 0}, tile_of(1 << 20));
    for (int i = 0; i < 8; ++i) cache.put({3, i, 0}, tile_of(1 << 20));
    CHECK(cache.has({2, 0, 0}));
    CHECK(!cache.has({0, 0, 0}));
    CHECK(cache.bytes() <= cache.cap());
}

// The viewer's loop settles for the two views the review named: every tile of the
// plan is loaded and on show, nothing is left waiting, and a further step asks for
// nothing. Before, the tiles of one such view pushed each other out for ever.
CM_TEST(shell_paged, the_refresh_settles) {
    struct Case {
        const char* name;
        int cols, rows, page;
        shell::PagedView view;
    };
    const Case cases[] = {
        {"1024 px pages, 3000 x 1900 at 51 %", 40, 30, 1024, {0.51, 3000, 2000, 3000 / 0.51, 1900 / 0.51}},
        {"512 px pages, 3800 x 2000 at 50.1 %", 80, 112, 512, {0.501, 1000, 1000, 3800 / 0.501, 2000 / 0.501}},
        {"512 px pages, 3800 x 2000 at 100 %, 150 % scaling", 80, 112, 512, {1.0, 9000, 9000, 3800, 2000, 1.5}},
    };
    for (const Case& c : cases) {
        const auto map = solid_map(c.cols, c.rows, c.page);
        shell::PagedLoader loader(map, "", {}, 4);
        shell::PagedTileCache cache;
        shell::PagedShow show;
        const int steps = settle(loader, cache, c.view, show);
        std::printf("    %s: level %d, %zu tiles, settled in %d steps, %.0f MB cached\n", c.name, show.plan.level,
                    show.plan.tiles.size(), steps, cache.bytes() / 1048576.0);
        CHECK(steps > 0 && steps <= 3);
        CHECK(!show.plan.tiles.empty());
        CHECK_EQ(show.waiting, size_t(0));
        CHECK(cache.bytes() <= shell::kPagedCacheBytes);
        for (const auto& id : show.plan.tiles) {
            CHECK(cache.has(id));
            CHECK(std::find(show.tiles.begin(), show.tiles.end(), id) != show.tiles.end());
        }
        // It stays settled: nothing more is asked of the loader.
        for (int again = 0; again < 3; ++again) {
            show = shell::paged_refresh(loader, cache, c.view);
            CHECK_EQ(show.waiting, size_t(0));
            CHECK_EQ(loader.progress().tiles_waiting, size_t(0));
        }
        // A pan across the map and back, each stop settled, the cap kept.
        for (int stop = 0; stop < 6; ++stop) {
            shell::PagedView v = c.view;
            v.x += (stop % 3) * v.w * 0.9;
            CHECK(settle(loader, cache, v, show) > 0);
            CHECK(cache.bytes() <= shell::kPagedCacheBytes);
        }
    }
    // A cache too small for any level of the view: the overview alone, at once.
    const auto map = solid_map(80, 112, 512);
    shell::PagedLoader loader(map, "", {}, 2);
    shell::PagedTileCache tiny(size_t(2) << 20);
    shell::PagedShow show;
    CHECK_EQ(settle(loader, tiny, {0.501, 1000, 1000, 3800 / 0.501, 2000 / 0.501}, show), 1);
    CHECK(show.plan.overview_only);
    CHECK(show.tiles.empty());
}

// The overview reaches its owner from a worker thread, drawn there: once at the start
// (a map of solid pages has nothing else to wake for), after changes, and again when asked.
CM_TEST(shell_paged, the_overview_is_handed_over_by_a_worker) {
    const auto im = mixed_grid(40, 30, 512);
    std::mutex m;
    std::vector<uint8_t> last;
    std::atomic<int> shots{0}, wakes{0};
    const auto main_thread = std::this_thread::get_id();
    std::atomic<bool> on_worker{true};
    {
        shell::PagedLoader loader(
            im, "", [&] { ++wakes; }, 4,
            [&](const uint8_t* rgba, int w, int h) {
                if (std::this_thread::get_id() == main_thread) on_worker.store(false);
                std::lock_guard<std::mutex> lock(m);
                last.assign(rgba, rgba + size_t(w) * h * 4);
                ++shots;
            });
        CHECK(loader.usable());
        CHECK(loader.wait_idle(20000));
        for (int i = 0; i < 200 && shots.load() == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(shots.load() >= 1);
        uint64_t seen = 0;
        std::vector<uint8_t> ov;
        loader.read_overview(seen, [&](const uint8_t* rgba) { ov.assign(rgba, rgba + size_t(2560) * 1920 * 4); });
        bool same = false;  // the last one handed over is the finished overview
        for (int i = 0; i < 200 && !same; ++i) {
            {
                std::lock_guard<std::mutex> lock(m);
                same = last == ov;
            }
            if (!same) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(same);
        const int before = shots.load(), woke = wakes.load();
        loader.request_snapshot();  // the channel buttons changed: the same pixels again
        for (int i = 0; i < 200 && shots.load() == before; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK_EQ(shots.load(), before + 1);
        for (int i = 0; i < 200 && wakes.load() == woke; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(wakes.load() > woke);
    }
    CHECK(on_worker.load());
    // Solid pages only: still one picture, with no page to read.
    const auto solid = solid_map(10, 10, 512);
    std::atomic<int> solid_shots{0};
    shell::PagedLoader loader(solid, "", {}, 2, [&](const uint8_t* rgba, int, int) {
        if (rgba[3] == 255) ++solid_shots;
    });
    for (int i = 0; i < 200 && solid_shots.load() == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK_EQ(solid_shots.load(), 1);
}

// A map past the limits (a damaged file) is not loaded: no overview, no thread, no wait.
CM_TEST(shell_paged, a_map_past_the_limits_is_not_loaded) {
    auto bad = std::make_shared<ex::PagedImage>();
    bad->page_w = bad->page_h = 1000000000;
    bad->cols = bad->rows = 2;
    bad->cells.assign(4, -1);
    shell::PagedLoader loader(bad, "", {}, 2);
    CHECK(!loader.usable());
    CHECK_EQ(loader.overview_width(), 0);
    CHECK(loader.wait_idle(1000));
    loader.want({{0, 0, 0}});
    shell::PagedTileCache cache;
    const shell::PagedShow show = shell::paged_refresh(loader, cache, {1.0, 0, 0, 800, 600});
    CHECK(show.tiles.empty());
    CHECK(shell::paged_export(*bad, "", {0, 2000000000, 2000000000, 1, 1}, L"x.png").ok == false);
    auto narrow = std::make_shared<ex::PagedImage>();
    narrow->page_w = 4;
    narrow->page_h = 2048;
    narrow->cols = 1024;
    narrow->rows = 500;
    narrow->cells.assign(size_t(1024) * 500, -1);
    CHECK(!shell::PagedLoader(narrow, "", {}, 1).usable());
}

// Saving: into a folder whose name the PC's code page cannot hold, in parts, stopped
// part way, and where the file cannot be written. Each result says what was written.
CM_TEST(shell_paged, saving_a_map) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / L"castlemist_t10_save_\u5730\u56fe";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    const auto map = solid_map(6, 4, 64);  // 384 x 256
    const auto sizes = shell::paged_export_sizes(*map);
    CHECK(!sizes.empty());
    CHECK_EQ(sizes[0].parts(), 1);
    // One picture.
    const std::wstring one = (dir / L"\u5730\u56fe.png").wstring();
    shell::PagedExportResult r = shell::paged_export(*map, "", sizes[0], one);
    CHECK(r.ok);
    CHECK_EQ(r.files, 1);
    CHECK(fs::exists(fs::path(one)));
    CHECK(fs::file_size(fs::path(one)) > 100);
    {
        std::ifstream f(fs::path(one), std::ios::binary);
        char sig[8] = {0};
        f.read(sig, 8);
        CHECK(std::memcmp(sig, "\x89PNG\r\n\x1a\n", 8) == 0);
    }
    // In parts: 3 x 2 pictures of 2 x 2 pages.
    shell::PagedExportSize parts = sizes[0];
    parts.parts_x = 3;
    parts.parts_y = 2;
    const std::wstring base = (dir / L"map.png").wstring();
    CHECK_EQ(shell::paged_export_existing(base, parts), 0);
    CHECK_EQ(shell::paged_export_existing(one, sizes[0]), 0);  // one picture: the dialog asks
    std::vector<int> told;
    r = shell::paged_export(*map, "", parts, base, [&](int done, int total) {
        CHECK_EQ(total, 6);
        told.push_back(done);
    });
    CHECK(r.ok);
    CHECK_EQ(r.files, 6);
    CHECK(told == (std::vector<int>{1, 2, 3, 4, 5, 6}));
    CHECK(!fs::exists(fs::path(base)));
    CHECK(fs::exists(dir / L"map_r01_c01.png"));
    CHECK(fs::exists(dir / L"map_r02_c03.png"));
    CHECK_EQ(shell::paged_export_existing(base, parts), 6);
    // Stopped after two parts: it says so, and the third is not written.
    const std::wstring stopped = (dir / L"stopped.png").wstring();
    std::atomic<bool> cancel{false};
    r = shell::paged_export(*map, "", parts, stopped, [&](int done, int) { if (done == 2) cancel.store(true); }, &cancel);
    CHECK(!r.ok);
    CHECK(r.cancelled);
    CHECK_EQ(r.files, 2);
    CHECK_EQ(shell::paged_export_existing(stopped, parts), 2);
    // Stopped before it began: nothing written.
    r = shell::paged_export(*map, "", sizes[0], (dir / L"never.png").wstring(), {}, &cancel);
    CHECK(r.cancelled && r.files == 0);
    CHECK(!fs::exists(dir / L"never.png"));
    // A write that fails is an error, not "saved": here the folder is a file.
    r = shell::paged_export(*map, "", sizes[0], (fs::path(one) / L"under_a_file.png").wstring());
    CHECK(!r.ok);
    CHECK(!r.cancelled);
    CHECK(!r.error.empty());
    CHECK_EQ(r.files, 0);
    // A disk that fills up at the third picture: two are saved, and it says why.
    int writes = 0;
    castlemist::core::set_write_atomic_fault_hook([&](castlemist::core::AtomicStep step, const std::string&) -> unsigned long {
        return step == castlemist::core::AtomicStep::Write && ++writes == 3 ? 112 : 0;  // ERROR_DISK_FULL
    });
    std::atomic<bool> writing{false};
    r = shell::paged_export(*map, "", parts, (dir / L"full.png").wstring(), {}, nullptr, 0, &writing);
    castlemist::core::set_write_atomic_fault_hook(nullptr);
    CHECK(!r.ok && !r.cancelled);
    CHECK_EQ(r.files, 2);
    CHECK(r.error.find("could not be written") != std::string::npos);
    CHECK(!writing.load());
    fs::remove_all(dir, ec);
}

// Sharp tiles of a see-through map are drawn alone once they are all there; the small
// picture under an opaque map stays.
CM_TEST(shell_paged, see_through_tiles_are_drawn_alone) {
    for (const int alpha : {255, 128}) {
        auto map = solid_map(80, 112, 512);
        for (auto& p : map->pages) p.rgba[3] = static_cast<uint8_t>(alpha);
        shell::PagedLoader loader(map, "", {}, 2);
        shell::PagedTileCache cache;
        const shell::PagedView near_view{1.0, 9000, 9000, 1200, 800};
        shell::PagedShow show = shell::paged_refresh(loader, cache, near_view);
        CHECK(!show.tiles_alone);  // not all there
        CHECK(settle(loader, cache, near_view, show) > 0);
        CHECK_EQ(show.tiles_alone, alpha != 255);
        if (show.tiles_alone) CHECK_EQ(show.tiles.size(), show.plan.tiles.size());
        CHECK(loader.failed_of(show.plan.tiles).empty());
    }
}

// A cell whose first page is solid and whose second is a texture is read like any
// textured cell: the loader finishes, and both pages count.
CM_TEST(shell_paged, a_solid_page_under_a_texture_is_still_loaded) {
    auto im = solid_map(8, 8, 512);
    for (int cell : {0, 9, 63}) {
        ex::PagedImage::Page over;
        over.file_id = 500u + uint32_t(cell);  // no archive: cannot be read
        im->pages[size_t(im->cells[size_t(cell)])].next = int32_t(im->pages.size());
        im->pages.push_back(over);
        ++im->textured;
        ++im->textured_cells;
    }
    // And one cell with two textures.
    ex::PagedImage::Page second;
    second.file_id = 900;
    im->pages[size_t(im->pages[size_t(im->cells[9])].next)].next = int32_t(im->pages.size());
    im->pages.push_back(second);
    ++im->textured;
    shell::PagedLoader loader(im, "", {}, 3);
    CHECK(loader.wait_idle(20000));
    const auto p = loader.progress();
    CHECK_EQ(p.pages, size_t(4));
    CHECK_EQ(p.pages_done, size_t(4));
    CHECK_EQ(p.pages_missing, size_t(4));
    CHECK(p.idle());
}
