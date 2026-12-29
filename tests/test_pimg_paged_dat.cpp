/// @file
/// @brief Real-data checks for large PIMG pictures (world maps) read page by page:
///        a survey of every PIMG, the Tyria map (fileId 97460) through the loader the
///        shell's viewer uses, a second large map, and small atlases whose composed
///        preview must stay what it was.
///
/// Needs Gw2.dat; the survey needs GW2_TEST_INDEX_DB as well. Exact counts are
/// checked only against the archive revision they were measured on (2026-12-21).
/// The Tyria test writes five pictures (the first picture, the map zoomed out, at
/// 25 %, at 100 % and at 400 %) into the system's temporary folder and prints where.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/pimg_paged.h"
#include "castlemist/native/gw2_atex.hpp"
#include "castlemist/ui/shell_paged.h"
#include "extract/internal.h"

#include <windows.h>

#include <psapi.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace db = castlemist::db;
namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;
namespace shell = castlemist::ui::shell;

namespace {

/// The archive the exact counts below were measured on.
constexpr const char* kMeasuredRevision =
    "cmrev1:823656:1129292:38e3a3ad91429d8f813903aff156363bf9be686a9c3ed30a38adb61f44b54ef0";

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static int state = 0;  // 0 untried, 1 open, 2 absent
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                if (!dat.mft_data_list.empty()) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

bool measured(Gw2Dat& dat) {
    static int state = 0;  // 0 untried, 1 the measured archive, 2 another
    if (state == 0) {
        const std::string id = db::archive_identity_of(dat).to_string();
        state = id == kMeasuredRevision ? 1 : 2;
        if (state == 2) std::printf("    another archive (%s): the exact counts and hashes are not checked\n", id.c_str());
    }
    return state == 1;
}

std::string cc(uint32_t f) {
    char b[5] = {0};
    std::memcpy(b, &f, 4);
    for (int i = 0; i < 4; ++i)
        if (b[i] < 32 || b[i] > 126) b[i] = '?';
    return b;
}

double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

uint64_t fnv(const std::vector<uint8_t>& bytes) {
    uint64_t h = 1469598103934665603ull;
    for (uint8_t b : bytes) {
        h ^= b;
        h *= 1099511628211ull;
    }
    return h;
}

double peak_mb() {
    PROCESS_MEMORY_COUNTERS pmc{};
    pmc.cb = sizeof pmc;
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)) return 0;
    return double(pmc.PeakWorkingSetSize) / 1048576.0;
}
double now_mb() {
    PROCESS_MEMORY_COUNTERS pmc{};
    pmc.cb = sizeof pmc;
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)) return 0;
    return double(pmc.WorkingSetSize) / 1048576.0;
}

std::filesystem::path out_dir() {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "castlemist_t10_pimg_paged";
    std::filesystem::create_directories(dir);
    return dir;
}

bool save_png(const std::filesystem::path& path, int w, int h, std::vector<uint8_t> rgba) {
    ModelTextureCPU tex;
    tex.width = w;
    tex.height = h;
    tex.rgba = std::move(rgba);
    return castlemist::exportgltf::save_texture_png(tex, path.string()).ok;
}

/// A PNG file's size, from its header.
bool png_size(const std::filesystem::path& path, int& w, int& h) {
    std::ifstream f(path, std::ios::binary);
    unsigned char b[24] = {0};
    static const unsigned char magic[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (!f.read(reinterpret_cast<char*>(b), 24) || std::memcmp(b, magic, 8) != 0) return false;
    w = (b[16] << 24) | (b[17] << 16) | (b[18] << 8) | b[19];
    h = (b[20] << 24) | (b[21] << 16) | (b[22] << 8) | b[23];
    return true;
}

/// What the viewer draws for a view, as pixels: the overview stretched over the map,
/// with every loaded tile of the view's level over it (image_view.slint does the same
/// with Slint images). @p out_w x @p out_h is the pane; the view is the map rectangle
/// x, y, out_w / zoom, out_h / zoom. Waits for the tiles the view needs.
std::vector<uint8_t> view_picture(shell::PagedLoader& loader, shell::PagedTileCache& cache, double zoom, double x, double y,
                                  int out_w, int out_h, size_t* tiles_used = nullptr, double* tiles_ms = nullptr) {
    const ex::PagedImage& map = loader.image();
    const shell::PagedView view{zoom, x, y, out_w / zoom, out_h / zoom};
    const shell::PagedPlan plan = shell::paged_plan(map, loader.overview_level(), view);
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<ex::PagedTileId> wanted;
    for (const auto& id : plan.tiles)
        if (!cache.has(id)) wanted.push_back(id);
    loader.want(wanted);
    CHECK(loader.wait_idle(600000));
    for (auto& t : loader.take()) cache.put(t.id, std::move(t.pixels));
    if (tiles_ms) *tiles_ms = ms_since(t0);
    if (tiles_used) *tiles_used = plan.tiles.size();

    std::vector<uint8_t> ov;
    uint64_t seen = 0;
    const int ow = loader.overview_width(), oh = loader.overview_height();
    loader.read_overview(seen, [&](const uint8_t* rgba) { ov.assign(rgba, rgba + size_t(ow) * oh * 4); });
    std::vector<uint8_t> out(size_t(out_w) * out_h * 4, 0);
    const double ov_scale = double(ow) / double(map.width());
    const int level = plan.level;
    const int tpx = ex::paged_tile_pages_x(map, level), tpy = ex::paged_tile_pages_y(map, level);
    const int lpw = map.level_page_w(level), lph = map.level_page_h(level);
    for (int py = 0; py < out_h; ++py)
        for (int px = 0; px < out_w; ++px) {
            const double mx = x + (px + 0.5) / zoom, my = y + (py + 0.5) / zoom;  // map pixel
            uint8_t* d = &out[(size_t(py) * out_w + px) * 4];
            if (mx < 0 || my < 0 || mx >= double(map.width()) || my >= double(map.height())) continue;
            const uint8_t* src = nullptr;
            std::shared_ptr<const ex::PagedPixels> tile;
            if (!plan.overview_only) {
                const int col = int(mx) / map.page_w, row = int(my) / map.page_h;
                const ex::PagedTileId id{level, col / tpx, row / tpy};
                tile = cache.get(id);
                if (tile) {
                    const int tx = (col - id.tx * tpx) * lpw + int((mx - double(col) * map.page_w) * lpw / map.page_w);
                    const int ty = (row - id.ty * tpy) * lph + int((my - double(row) * map.page_h) * lph / map.page_h);
                    if (tx < tile->width && ty < tile->height) src = &tile->rgba[(size_t(ty) * tile->width + tx) * 4];
                }
            }
            if (!src) {
                const int sx = std::min(ow - 1, int(mx * ov_scale)), sy = std::min(oh - 1, int(my * ov_scale));
                src = &ov[(size_t(sy) * ow + sx) * 4];
            }
            std::memcpy(d, src, 4);
        }
    return out;
}

/// @p src scaled down to fit @p max_side, by averaging.
std::vector<uint8_t> shrink(const std::vector<uint8_t>& src, int w, int h, int max_side, int& ow, int& oh) {
    const double s = std::min(1.0, double(max_side) / std::max(w, h));
    ow = std::max(1, int(w * s));
    oh = std::max(1, int(h * s));
    std::vector<uint8_t> out(size_t(ow) * oh * 4);
    for (int y = 0; y < oh; ++y)
        for (int x = 0; x < ow; ++x) {
            const int x0 = x * w / ow, x1 = std::max(x0 + 1, (x + 1) * w / ow), y0 = y * h / oh, y1 = std::max(y0 + 1, (y + 1) * h / oh);
            uint32_t sum[4] = {0, 0, 0, 0}, n = 0;
            for (int yy = y0; yy < y1; ++yy)
                for (int xx = x0; xx < x1; ++xx, ++n)
                    for (int k = 0; k < 4; ++k) sum[k] += src[(size_t(yy) * w + xx) * 4 + k];
            for (int k = 0; k < 4; ++k) out[(size_t(y) * ow + x) * 4 + k] = uint8_t(sum[k] / n);
        }
    return out;
}

} // namespace

// ---- survey

// Every PIMG in the archive (2026-12-21, 3,313 files, 3,298 with pages):
//   - layers[]: 3,009 atlases have one layer and 289 two. A layer is another picture
//     on the same grid (512 px DXT5 + 512 px DXT1 in 274, BC7 + BC7 in 15), never a
//     smaller copy: both layers of an atlas have the same page size. rawDims and
//     rawFormat are 0 and no file has rawPages.
//   - page sizes: 512 x 512 in every layer but 636 atlases of 1024 x 1024 (DXT5).
//   - 609 atlases are larger than 2048 px on a side, 298 larger than 8192 and 197
//     larger than 16,384. Most are sparse: only 20 have 300 or more textured pages
//     (the composed preview's limit). No atlas of at most 2048 px has that many.
//   - the page textures of those 20 store one size only: no smaller mip in any of
//     the pages sampled, and every one is as large as the page.
//   - the Tyria map is 763745 (fileId 97460): 80 x 112 pages, 40,960 x 57,344. The
//     same 5 : 7 shape exists at 40 x 56 pages (744933) and 20 x 28 (763729), and
//     five small files are 5 x 7: other files, not layers of this one.
CM_TEST(pimg_paged_dat, survey_of_every_atlas) {
    Gw2Dat& dat = shared_dat();
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
    std::string err;
    const std::string s(idx);
    if (!db::open(std::wstring(s.begin(), s.end()), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
    db::bind_archive(db::archive_identity_of(dat).to_string());
    const auto bases = db::query_base_ids("", "PIMG", 0, false, false, 1 << 30);
    db::close();
    db::bind_archive("");

    std::map<size_t, size_t> layer_counts;
    std::map<std::string, size_t> layer_sets;
    std::map<int, size_t> pages_by_layer;
    size_t atlases = 0, with_raw = 0, raw_dims = 0, mixed_page_size = 0, bad_layer = 0;
    size_t large = 0, over8k = 0, over16k = 0, large_two_layers = 0, deferred = 0, small_with_many = 0;
    size_t sampled = 0, with_mips = 0, not_page_sized = 0, unread = 0;
    std::vector<std::string> shaped_5_7;
    for (uint32_t base : bases) {
        uint32_t row = 0;
        if (!mft_row_of_base_id(dat, base, row)) continue;
        ex::PimgAtlas a;
        if (!ex::parse_pimg(gw2::row_bytes(dat, row), a)) continue;
        ++atlases;
        ++layer_counts[a.layers.size()];
        std::string set;
        for (const auto& l : a.layers) {
            set += std::to_string(l.tileW) + "x" + std::to_string(l.tileH) + " " + cc(l.format) + "  ";
            raw_dims += l.rawW != 0 || l.rawH != 0 || l.rawFormat != 0;
            mixed_page_size += l.tileW != a.tileW || l.tileH != a.tileH;
        }
        ++layer_sets[set];
        with_raw += a.rawPageCount > 0;
        size_t textured = 0;
        for (const auto& p : a.pages) {
            ++pages_by_layer[p.layer];
            bad_layer += p.layer < 0 || size_t(p.layer) >= a.layers.size();
            textured += p.fileId != 0;
        }
        const int cols = a.cropMaxX - a.cropMinX + 1, rows = a.cropMaxY - a.cropMinY + 1;
        const long long w = (long long)cols * a.tileW, h = (long long)rows * a.tileH;
        const bool is_large = std::max(w, h) > ex::kPagedMinSide;
        const bool many = textured >= 300;
        large += is_large;
        over8k += std::max(w, h) > 8192;
        over16k += std::max(w, h) > 16384;
        large_two_layers += is_large && a.layers.size() > 1;
        deferred += is_large && many;
        small_with_many += !is_large && many;
        if (a.layers.size() == 1 && cols * 7 == rows * 5) {
            char b[160];
            std::snprintf(b, sizeof b, "base %u: %d x %d pages of %d px, %zu textured", base, cols, rows, a.tileW, textured);
            shaped_5_7.push_back(b);
        }
        if (!(is_large && many)) continue;
        std::printf("    large, %zu textured pages: base %u, %d x %d pages of %d px (%lld x %lld)\n", textured, base, cols, rows,
                    a.tileW, w, h);
        // Its page textures: do they store smaller mips?
        const size_t step = std::max<size_t>(1, a.pages.size() / 40);
        for (size_t k = 0; k < a.pages.size(); k += step) {
            const auto& p = a.pages[k];
            if (!p.fileId) continue;
            ++sampled;
            const uint32_t b = get_by_base_id(dat, p.fileId);
            uint32_t prow = 0;
            if (!b || !mft_row_of_base_id(dat, b, prow)) {
                ++unread;
                continue;
            }
            try {
                std::vector<uint8_t> bytes = gw2::row_bytes(dat, prow);
                if (bytes.size() >= 4 && bytes[0] == 'C') bytes[0] = 'A';
                const auto t = castlemist::atex::parse(bytes.data(), bytes.size());
                with_mips += t.mips.size() > 1;
                not_page_sized += t.width != a.tileW || t.height != a.tileH;
            } catch (const std::exception&) {
                ++unread;
            }
        }
    }
    std::printf("    %zu atlases with pages\n", atlases);
    for (const auto& [k, v] : layer_counts) std::printf("    %zu layers: %zu atlases\n", k, v);
    for (const auto& [k, v] : layer_sets) std::printf("      %zu x  %s\n", v, k.c_str());
    for (const auto& [k, v] : pages_by_layer) std::printf("    pages of layer %d: %zu\n", k, v);
    std::printf("    %zu atlases with rawPages, %zu layers with rawDims, %zu layers of another page size, %zu bad layer indices\n",
                with_raw, raw_dims, mixed_page_size, bad_layer);
    std::printf("    larger than 2048: %zu (two layers: %zu); than 8192: %zu; than 16384: %zu\n", large, large_two_layers, over8k,
                over16k);
    std::printf("    large with 300 or more textured pages: %zu; small with that many: %zu\n", deferred, small_with_many);
    std::printf("    their page textures: %zu sampled, %zu with more than one mip, %zu not page-sized, %zu unread\n", sampled,
                with_mips, not_page_sized, unread);
    for (const auto& line : shaped_5_7) std::printf("    5 : 7, one layer: %s\n", line.c_str());

    CHECK(atlases > 0);
    CHECK_EQ(bad_layer, size_t(0));
    CHECK_EQ(mixed_page_size, size_t(0));   // a layer is never a smaller level
    CHECK_EQ(small_with_many, size_t(0));   // the composed preview never subsamples a small atlas
    if (measured(dat)) {
        CHECK_EQ(atlases, size_t(3298));
        CHECK_EQ(layer_counts[1], size_t(3009));
        CHECK_EQ(layer_counts[2], size_t(289));
        CHECK_EQ(with_raw, size_t(0));
        CHECK_EQ(raw_dims, size_t(0));
        CHECK_EQ(large, size_t(609));
        CHECK_EQ(large_two_layers, size_t(156));
        CHECK_EQ(over8k, size_t(298));
        CHECK_EQ(over16k, size_t(197));
        CHECK_EQ(deferred, size_t(20));
        CHECK_EQ(with_mips, size_t(0));
        CHECK_EQ(not_page_sized, size_t(0));
        CHECK_EQ(unread, size_t(0));
    }
}

// ---- the Tyria map

// File 97460 (base 763745): 80 x 112 pages of 512 px, DXT1, 8,958 textured and 2
// solid. The composed preview no longer decodes every 30th page (scattered dots); it
// hands the grid to the viewer, whose loader is run here as the shell runs it.
CM_TEST(pimg_paged_dat, the_tyria_map_97460) {
    constexpr uint32_t kTyria = 97460;
    Gw2Dat& dat = shared_dat();
    const uint32_t row = FIXTURE_ROW(dat, kTyria, "PIMG");
    const double mb0 = now_mb();

    auto t0 = std::chrono::steady_clock::now();
    const ExtractedEntry e = extract_entry(dat, row);
    const double extract_ms = ms_since(t0);
    CHECK(e.is_image);
    CHECK(e.is_pimg_atlas);
    CHECK(e.pimg_paged != nullptr);
    CHECK(e.pimg_pages_deferred);
    const ex::PagedImage& map = *e.pimg_paged;
    CHECK(map.paged());
    CHECK_EQ(map.cols, 80);
    CHECK_EQ(map.rows, 112);
    CHECK_EQ(map.page_w, 512);
    CHECK_EQ(map.width(), int64_t(40960));
    CHECK_EQ(map.height(), int64_t(57344));
    CHECK_EQ(map.format, std::string("DXT1"));
    if (measured(dat)) {
        CHECK_EQ(map.textured, size_t(8958));
        CHECK_EQ(map.solid, size_t(2));
    }
    size_t located = 0;
    for (const auto& p : map.pages) located += p.file_id != 0 && p.size != 0;
    CHECK_EQ(located, map.textured);  // every page found in the archive
    // The stand-in preview keeps its size (the classic pane and the info panel use it).
    CHECK_EQ(e.preview_width, 1462u);
    CHECK_EQ(e.preview_height, 2048u);

    // The loader, as ImageHub::set_paged starts it.
    const std::string dat_path = dat.file_info.file_path;
    t0 = std::chrono::steady_clock::now();
    shell::PagedLoader loader(e.pimg_paged, dat_path);
    CHECK_EQ(loader.overview_level(), 4);
    CHECK_EQ(loader.overview_width(), 2560);
    CHECK_EQ(loader.overview_height(), 3584);
    // The first picture: the whole map covered coarsely (every 8th page each way read,
    // the rest standing in with a neighbour's mean colour). The viewer shows it then.
    double first_ms = 0;
    for (;;) {
        const auto p = loader.progress();
        if (p.pages_done * 64 >= p.pages) {
            first_ms = ms_since(t0);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    std::vector<uint8_t> first;
    uint64_t seen = 0;
    loader.read_overview(seen, [&](const uint8_t* rgba) { first.assign(rgba, rgba + size_t(2560) * 3584 * 4); });
    size_t first_clear = 0;
    for (size_t i = 3; i < first.size(); i += 4) first_clear += first[i] == 0;
    CHECK(loader.wait_idle(600000));
    const double full_ms = ms_since(t0);
    const auto progress = loader.progress();
    CHECK_EQ(progress.pages, map.textured);
    CHECK_EQ(progress.pages_done, map.textured);
    CHECK_EQ(progress.pages_missing, size_t(0));

    std::vector<uint8_t> ov;
    seen = 0;
    CHECK(loader.read_overview(seen, [&](const uint8_t* rgba) { ov.assign(rgba, rgba + size_t(2560) * 3584 * 4); }));
    size_t clear = 0;
    for (size_t i = 3; i < ov.size(); i += 4) clear += ov[i] == 0;
    CHECK_EQ(clear, size_t(0));  // every page in its place: no gap anywhere
    std::printf("    extract %.0f ms; first whole picture %.0f ms after that (%zu of %zu pixels still clear in it); "
                "every page in %.0f ms\n",
                extract_ms, first_ms, first_clear, first.size() / 4, full_ms);

    // A level 0 tile is the page's own texture, pixel for pixel.
    shell::PagedTileCache cache;
    const ex::PagedTileId one{0, 45, 50};
    loader.want({one});
    CHECK(loader.wait_idle(600000));
    for (auto& t : loader.take()) cache.put(t.id, std::move(t.pixels));
    CHECK(cache.has(one));
    {
        const auto tile = cache.get(one);
        CHECK_EQ(tile->width, 512);
        CHECK_EQ(tile->height, 512);
        CHECK_EQ(tile->missing, 0);
        ModelTextureCPU tex;
        CHECK(ex::decode_texture_exact(dat, map.at(45, 50)->file_id, tex));
        CHECK_EQ(tex.width, 512);
        CHECK(tex.rgba == tile->rgba);
        // The overview's cell for that page is the same texture averaged down to 32 px.
        long long diff = 0;
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                for (int k = 0; k < 3; ++k) {
                    int sum = 0;
                    for (int yy = 0; yy < 16; ++yy)
                        for (int xx = 0; xx < 16; ++xx) sum += tex.rgba[(size_t(y * 16 + yy) * 512 + x * 16 + xx) * 4 + k];
                    diff += std::abs((sum + 128) / 256 - int(ov[(size_t(50 * 32 + y) * 2560 + 45 * 32 + x) * 4 + k]));
                }
        CHECK_EQ(diff, 0LL);
    }

    // Pictures of what the viewer shows, in a 1600 x 1000 pane.
    const std::filesystem::path dir = out_dir();
    int sw = 0, sh = 0;
    std::vector<uint8_t> small = shrink(ov, 2560, 3584, 1000, sw, sh);
    CHECK(save_png(dir / "t10-1-zoomed-out.png", sw, sh, std::move(small)));
    small = shrink(first, 2560, 3584, 1000, sw, sh);
    CHECK(save_png(dir / "t10-0-first-picture.png", sw, sh, std::move(small)));
    struct Shot {
        const char* name;
        double zoom, cx, cy;  // the view's middle, as a fraction of the map
    };
    for (const Shot& shot : {Shot{"t10-2-zoom-25.png", 0.25, 0.42, 0.25}, Shot{"t10-3-zoom-100.png", 1.0, 0.42, 0.25},
                             Shot{"t10-4-zoom-400.png", 4.0, 0.42, 0.25}}) {
        const double vw = 1600 / shot.zoom, vh = 1000 / shot.zoom;
        size_t tiles = 0;
        double tiles_ms = 0;
        const auto px = view_picture(loader, cache, shot.zoom, map.width() * shot.cx - vw / 2, map.height() * shot.cy - vh / 2,
                                     1600, 1000, &tiles, &tiles_ms);
        size_t gaps = 0;
        for (size_t i = 3; i < px.size(); i += 4) gaps += px[i] == 0;
        CHECK_EQ(gaps, size_t(0));
        CHECK(save_png(dir / shot.name, 1600, 1000, px));
        std::printf("    %s: zoom %.0f %%, %zu tiles in %.0f ms\n", shot.name, shot.zoom * 100, tiles, tiles_ms);
    }
    // A long pan at 100 %: the cache never passes its cap.
    for (int step = 0; step < 40; ++step) {
        view_picture(loader, cache, 1.0, 2000.0 + step * 900.0, 20000.0 + step * 300.0, 1600, 1000);
        CHECK(cache.bytes() <= shell::kPagedCacheBytes);
    }
    std::printf("    after a 40-step pan: %zu tiles cached, %.0f MB of %.0f MB\n", cache.size(), cache.bytes() / 1048576.0,
                shell::kPagedCacheBytes / 1048576.0);
    std::printf("    memory: %.0f MB before, %.0f MB now, %.0f MB peak (this test program, the archive's file table included)\n",
                mb0, now_mb(), peak_mb());
    std::printf("    pictures in %s\n", dir.string().c_str());
}

// ---- another large map

// Base 820861 (fileId 100271): 134 x 207 pages of 512 px, 68,608 x 105,984, of which
// only a fifth exist. Its overview is 16 px a page (2144 x 3312); the rest is clear.
// Saved at its smallest size, the PNG is exactly the size the menu names.
CM_TEST(pimg_paged_dat, a_second_large_map_and_its_export) {
    constexpr uint32_t kMap = 100271;
    Gw2Dat& dat = shared_dat();
    const uint32_t row = FIXTURE_ROW(dat, kMap, "PIMG");
    const ExtractedEntry e = extract_entry(dat, row);
    CHECK(e.pimg_paged != nullptr);
    CHECK(e.pimg_pages_deferred);
    const ex::PagedImage& map = *e.pimg_paged;
    CHECK_EQ(map.cols, 134);
    CHECK_EQ(map.rows, 207);
    CHECK_EQ(map.width(), int64_t(68608));
    CHECK_EQ(map.height(), int64_t(105984));
    const auto t0 = std::chrono::steady_clock::now();
    shell::PagedLoader loader(e.pimg_paged, dat.file_info.file_path);
    CHECK_EQ(loader.overview_level(), 5);
    CHECK_EQ(loader.overview_width(), 2144);
    CHECK_EQ(loader.overview_height(), 3312);
    CHECK(loader.wait_idle(600000));
    const auto p = loader.progress();
    CHECK_EQ(p.pages_done, map.textured);
    std::printf("    %zu textured pages of %d cells in %.0f ms, %zu could not be read\n", map.textured, map.cols * map.rows,
                ms_since(t0), p.pages_missing);
    CHECK_EQ(p.pages_missing, size_t(0));
    if (measured(dat)) CHECK_EQ(map.textured, size_t(5411));

    const auto sizes = shell::paged_export_sizes(map);
    CHECK_EQ(sizes.size(), size_t(8));
    CHECK_EQ(sizes.front().label(), std::string("68,608 \xC3\x97 105,984 px in 442 pictures"));
    const shell::PagedExportSize smallest = sizes.back();  // 4 px a page
    CHECK_EQ(smallest.parts(), 1);
    const std::filesystem::path file = out_dir() / "t10-second-map-smallest.png";
    std::filesystem::remove(file);
    const auto r = shell::paged_export(map, dat.file_info.file_path, smallest, file.wstring());
    CHECK(r.ok);
    CHECK_EQ(r.files, 1);
    CHECK_EQ(r.pages_missing, size_t(0));
    int w = 0, h = 0;
    CHECK(png_size(file, w, h));
    CHECK_EQ(int64_t(w), smallest.width);
    CHECK_EQ(int64_t(h), smallest.height);
    CHECK_EQ(w, 536);
    CHECK_EQ(h, 828);
    // Asked to stop before it starts: nothing is written, and the result says so.
    const shell::PagedExportSize parts = sizes[3];
    CHECK(parts.parts() > 1);
    const std::filesystem::path part_file = out_dir() / "t10-second-map-parts.png";
    std::atomic<bool> stop{true};
    const auto stopped = shell::paged_export(map, dat.file_info.file_path, parts, part_file.wstring(), {}, &stop);
    CHECK(!stopped.ok);
    CHECK(stopped.cancelled);
    CHECK_EQ(stopped.files, 0);
}

// ---- small atlases stay as they were

// The composed preview of an atlas that is not paged, and of a large one with fewer
// than 300 textured pages, is what it was before the paged viewer: the hashes below
// were taken on 2026-12-21 from a build without it (2633465), with
// the same archive. Only a large atlas of 300 or more pages changed: its preview no
// longer holds every 30th page. 166390, 243152 and 224031 have two layers of terrain data:
// their size and hash are from 2026-12-29, when the layers were put side by side.
CM_TEST(pimg_paged_dat, small_atlases_are_composed_as_before) {
    Gw2Dat& dat = shared_dat();
    if (!measured(dat)) SKIP_NO_DATA("the hashes are for the 2026-12-21 archive");
    struct Want {
        uint32_t base;
        uint32_t w, h;
        uint64_t hash;
        bool paged;
    };
    const Want wants[] = {
        {300322, 512, 512, 0x22edee3f7f409016ull, false},   {448883, 1024, 1024, 0xf748eed8b69d0383ull, false},
        {378739, 1024, 1024, 0x43418a5c1feca418ull, false}, {710431, 1024, 512, 0xd648875812e94345ull, false},
        {378795, 2048, 1024, 0x07c80ad9083633fbull, false}, {166390, 2048, 1024, 0x89daa60a42a314eeull, true},
        {412966, 2048, 2048, 0x8e068c517f9d0383ull, true},  // larger than 2048 px: its old preview was shrunk
        // Larger than 2048 px, fewer than 300 pages: paged in the viewer, the preview composed as before.
        {558218, 2048, 1137, 0xc853b555bc668383ull, true},  {243152, 2048, 1280, 0xbdf4c41f58a9617cull, true},
        {224031, 2048, 819, 0xbe2350202111e7b5ull, true},  {542633, 2048, 1303, 0xb10d10ef12da8db2ull, true},
        {376862, 1462, 2048, 0x252127ed9b7700d0ull, true},
    };
    for (const Want& want : wants) {
        uint32_t row = 0;
        CHECK(mft_row_of_base_id(dat, want.base, row));
        const ExtractedEntry e = extract_entry(dat, row);
        CHECK(e.is_pimg_atlas);
        CHECK_EQ(e.preview_width, want.w);
        CHECK_EQ(e.preview_height, want.h);
        if (fnv(e.preview_pixels) != want.hash)
            castlemist::test::fail(__FILE__, __LINE__, "the preview of base " + std::to_string(want.base) + " changed");
        if ((e.pimg_paged != nullptr) != want.paged)
            castlemist::test::fail(__FILE__, __LINE__, "base " + std::to_string(want.base) + " is paged: " + (want.paged ? "no" : "yes"));
        CHECK(!e.pimg_pages_deferred);
    }
}

// ---- cells with more than one page

namespace {

// Mean premultiplied colour and alpha of a rectangle of an RGBA8 picture.
void mean_of(const std::vector<uint8_t>& px, int w, int x0, int y0, int x1, int y1, double out[4]) {
    double sum[4] = {0, 0, 0, 0};
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x, ++n) {
            const uint8_t* p = &px[(size_t(y) * w + x) * 4];
            for (int k = 0; k < 3; ++k) sum[k] += p[k] * p[3] / 255.0;
            sum[3] += p[3];
        }
    for (int k = 0; k < 4; ++k) out[k] = n ? sum[k] / n : 0;
}

struct Differ {
    size_t blocks = 0, strong = 0;
    double share() const { return blocks ? 100.0 * double(strong) / double(blocks) : 0; }
};

// Compares picture @p a (aw wide, the cell at ax0..ax1, ay0..ay1) with picture @p b in
// @p n x @p n blocks; a block differs strongly when a channel's mean is off by more than 40.
void compare_cell(const std::vector<uint8_t>& a, int aw, int ax0, int ay0, int ax1, int ay1, const std::vector<uint8_t>& b,
                  int bw, int bx0, int by0, int bx1, int by1, int n, Differ& d) {
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            double ma[4], mb[4];
            mean_of(a, aw, ax0 + (ax1 - ax0) * i / n, ay0 + (ay1 - ay0) * j / n, ax0 + (ax1 - ax0) * (i + 1) / n,
                    ay0 + (ay1 - ay0) * (j + 1) / n, ma);
            mean_of(b, bw, bx0 + (bx1 - bx0) * i / n, by0 + (by1 - by0) * j / n, bx0 + (bx1 - bx0) * (i + 1) / n,
                    by0 + (by1 - by0) * (j + 1) / n, mb);
            ++d.blocks;
            for (int k = 0; k < 4; ++k)
                if (std::abs(ma[k] - mb[k]) > 40) {
                    ++d.strong;
                    break;
                }
        }
}

} // namespace

// Where two pages share a cell (two layers, or a solid page under a texture), the map
// view draws both, one over the other, exactly as the composed preview does. Before,
// it kept one page a cell: base 224420 lost its alpha in half the picture, 767069 its
// layer 0 (2026-12-21). Those three have two layers of terrain data: since 2026-12-29 the
// layers stand side by side as stored (PimgAtlas::isData), and any cell with a texture is
// checked. Three checks for each atlas:
//   - the overview against the composed preview, block by block;
//   - full-size tiles of cells with two textures against the composed preview;
//   - those tiles, pixel for pixel, against the cell's textures blended here.
CM_TEST(pimg_paged_dat, cells_with_two_pages_are_drawn_as_the_composed_preview) {
    Gw2Dat& dat = shared_dat();
    const std::string dat_path = std::getenv("GW2_TEST_DAT");
    for (const uint32_t base : {224420u, 767069u, 225776u, 558218u}) {
        uint32_t row = 0;
        if (!mft_row_of_base_id(dat, base, row)) {
            std::printf("    base %u is not in this archive\n", base);
            continue;
        }
        const ExtractedEntry e = extract_entry(dat, row);
        CHECK(e.is_pimg_atlas);
        CHECK(e.pimg_paged != nullptr);
        if (!e.pimg_paged) continue;
        const ex::PagedImage& map = *e.pimg_paged;
        CHECK(!e.pimg_pages_deferred);  // the composed preview holds every page
        const int cw = int(e.preview_width), ch = int(e.preview_height);
        const double sx = double(cw) / double(map.width()), sy = double(ch) / double(map.height());
        auto preview_cell = [&](int col, int r, int& x0, int& y0, int& x1, int& y1) {
            x0 = int(double(int64_t(col) * map.page_w) * sx);
            y0 = int(double(int64_t(r) * map.page_h) * sy);
            x1 = std::min(cw, int(double(int64_t(col + 1) * map.page_w) * sx));
            y1 = std::min(ch, int(double(int64_t(r + 1) * map.page_h) * sy));
        };

        // The overview.
        shell::PagedLoader loader(e.pimg_paged, dat_path);
        CHECK(loader.wait_idle(600000));
        CHECK_EQ(loader.progress().pages_missing, size_t(0));
        CHECK_EQ(loader.progress().pages_done, map.textured);
        const int ow = loader.overview_width(), oh = loader.overview_height();
        const int opw = ow / map.cols, oph = oh / map.rows;
        std::vector<uint8_t> ov;
        uint64_t seen = 0;
        loader.read_overview(seen, [&](const uint8_t* rgba) { ov.assign(rgba, rgba + size_t(ow) * oh * 4); });
        if (base != 558218u) {
            // For a person to look at: the map view's picture beside the composed one.
            CHECK(save_png(out_dir() / ("t10-6-base-" + std::to_string(base) + "-map-view.png"), ow, oh, ov));
            CHECK(save_png(out_dir() / ("t10-6-base-" + std::to_string(base) + "-composed.png"), cw, ch, e.preview_pixels));
        }
        Differ overview;
        std::vector<std::pair<int, int>> doubles;
        for (int r = 0; r < map.rows; ++r)
            for (int c = 0; c < map.cols; ++c) {
                int textured = 0;
                for (const ex::PagedImage::Page* p = map.at(c, r); p; p = p->next >= 0 ? &map.pages[size_t(p->next)] : nullptr)
                    textured += p->file_id != 0;
                if (textured >= (map.data ? 1 : 2)) doubles.push_back({c, r});
                if (map.data) CHECK(textured < 2);  // the layers are apart
                int x0, y0, x1, y1;
                preview_cell(c, r, x0, y0, x1, y1);
                const int n = std::min({4, x1 - x0, y1 - y0, opw, oph});
                if (n < 1) continue;
                compare_cell(e.preview_pixels, cw, x0, y0, x1, y1, ov, ow, c * opw, r * oph, (c + 1) * opw, (r + 1) * oph, n,
                             overview);
            }

        // Full-size tiles of cells with two textures (up to 12, spread over the list).
        Differ tiles;
        size_t exact = 0, checked = 0;
        const ex::PagedSource source(dat_path);
        const size_t step = std::max<size_t>(1, doubles.size() / 12);
        for (size_t i = 0; i < doubles.size(); i += step) {
            const int c = doubles[i].first, r = doubles[i].second;
            ex::PagedPixels tile;
            CHECK(ex::paged_render(map, source, 0, {c, r, c + 1, r + 1}, tile));
            CHECK_EQ(tile.width, map.page_w);
            CHECK_EQ(tile.missing, 0);
            int x0, y0, x1, y1;
            preview_cell(c, r, x0, y0, x1, y1);
            const int n = std::min({4, x1 - x0, y1 - y0});
            if (n >= 1) compare_cell(e.preview_pixels, cw, x0, y0, x1, y1, tile.rgba, tile.width, 0, 0, tile.width, tile.height, n, tiles);
            // The same cell blended here from its textures, in the file's order.
            std::vector<uint8_t> want(size_t(map.page_w) * map.page_h * 4, 0);
            bool ok = true;
            for (const ex::PagedImage::Page* p = map.at(c, r); p; p = p->next >= 0 ? &map.pages[size_t(p->next)] : nullptr) {
                if (p->file_id == 0) {
                    for (size_t k = 0; k < want.size(); k += 4) ex::paged_blend(&want[k], p->rgba);
                    continue;
                }
                ModelTextureCPU tex;
                ok = ok && ex::decode_texture_exact(dat, p->file_id, tex) && tex.width == map.page_w && tex.height == map.page_h;
                if (!ok) break;
                if (map.data)
                    want = tex.rgba;  // as stored
                else
                    for (size_t k = 0; k < want.size(); k += 4) ex::paged_blend(&want[k], &tex.rgba[k]);
            }
            ++checked;
            exact += ok && want == tile.rgba;
        }
        std::printf("    base %u: %d x %d pages, %zu textured in %zu cells, %zu cells to check; overview differs "
                    "strongly from the preview in %.2f %% of %zu blocks; %zu full tiles in %.2f %% of %zu, %zu of %zu exact\n",
                    base, map.cols, map.rows, map.textured, map.textured_cells, doubles.size(), overview.share(), overview.blocks,
                    checked, tiles.share(), tiles.blocks, exact, checked);
        // The old one-page-a-cell view differed in a third to a half of these atlases.
        CHECK(overview.share() < 1.0);
        CHECK(tiles.share() < 1.0);
        CHECK_EQ(exact, checked);
        if (measured(dat) && base != 558218u) CHECK(!doubles.empty());
    }
}
