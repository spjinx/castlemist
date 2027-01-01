/// @file
/// @brief Large PIMG pictures read page by page (castlemist/extract/pimg_paged.h).

#include "castlemist/extract/pimg_paged.h"

#include "internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <mutex>
#include <thread>

#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2_atex.hpp"

namespace castlemist::extract {

// ------------------------------------------------------------------ layout --

int PagedImage::max_level() const {
    int level = 0;
    while (level < 12 && (std::min(page_w, page_h) >> (level + 1)) >= 4) ++level;
    return level;
}
int PagedImage::level_page_w(int level) const { return std::max(1, page_w >> std::clamp(level, 0, max_level())); }
int PagedImage::level_page_h(int level) const { return std::max(1, page_h >> std::clamp(level, 0, max_level())); }

bool PagedImage::within_limits() const {
    if (!valid() || page_w > kPagedMaxPageSide || page_h > kPagedMaxPageSide) return false;
    if (int64_t(cols) * rows > kPagedMaxCells) return false;
    const int top = max_level();
    return level_width(top) * level_height(top) <= kPagedMaxCoarsestPixels;
}

PagedImage paged_image_of(const PimgAtlas& a, bool full_atlas) {
    PagedImage out;
    const int x0 = full_atlas ? a.minX : a.cropMinX, x1 = full_atlas ? a.maxX : a.cropMaxX;
    const int y0 = full_atlas ? a.minY : a.cropMinY, y1 = full_atlas ? a.maxY : a.cropMaxY;
    if (a.pages.empty() || a.tileW <= 0 || a.tileH <= 0 || x1 < x0 || y1 < y0) return out;
    // A grid or a page no real file comes near (kPagedMaxCells, kPagedMaxPageSide):
    // refuse it before anything is allocated for it.
    if (a.tileW > kPagedMaxPageSide || a.tileH > kPagedMaxPageSide) return out;
    // Each side first: the product of two sides read from a file can overflow.
    const int64_t across = int64_t(x1) - x0 + 1, down = int64_t(y1) - y0 + 1;
    if (across > kPagedMaxCells || down > kPagedMaxCells || across * down > kPagedMaxCells) return out;
    // Layers stand side by side (PimgAtlas::isData; at most 64 of them are read).
    const int layers = a.shownLayers();
    if (across * down * layers > kPagedMaxCells) return out;
    out.page_w = a.tileW;
    out.page_h = a.tileH;
    out.cols = int(across) * layers;
    out.rows = y1 - y0 + 1;
    out.grid_x0 = x0;
    out.grid_y0 = y0;
    out.format = a.formatLabel();
    out.data = a.isData();
    out.cells.assign(size_t(out.cols) * out.rows, -1);
    // Every page of a cell, in the order composite_pimg draws them: the solid ones,
    // then the textured ones, each in file order.
    std::vector<int32_t> last(out.cells.size(), -1);
    for (int pass = 0; pass < 2; ++pass)
        for (const auto& pg : a.pages) {
            if ((pg.fileId != 0) != (pass == 1)) continue;
            if (pg.cx < x0 || pg.cx > x1 || pg.cy < y0 || pg.cy > y1) continue;
            const size_t cell = size_t(pg.cy - y0) * out.cols + size_t(across) * a.shownLayer(pg) + (pg.cx - x0);
            PagedImage::Page p;
            p.file_id = pg.fileId;
            std::memcpy(p.rgba, pg.rgba, 4);
            const int32_t index = int32_t(out.pages.size());
            out.pages.push_back(p);
            if (last[cell] < 0) {
                out.cells[cell] = index;
            } else {
                out.pages[size_t(last[cell])].next = index;
            }
            if (pass == 1 && (last[cell] < 0 || out.pages[size_t(last[cell])].file_id == 0)) ++out.textured_cells;
            last[cell] = index;
        }
    for (const auto& p : out.pages) (p.file_id ? out.textured : out.solid) += 1;
    return out;
}

bool parse_paged_image(const std::vector<uint8_t>& pimg, bool full_atlas, PagedImage& out) {
    PimgAtlas atlas;
    if (!parse_pimg(pimg, atlas)) return false;
    out = paged_image_of(atlas, full_atlas);
    return out.valid();
}

void paged_locate(PagedImage& image, Gw2Dat& dat) {
    for (auto& p : image.pages) {
        p.offset = 0;
        p.size = 0;
        p.compressed = false;
        if (p.file_id == 0) continue;
        const uint32_t base = get_by_base_id(dat, p.file_id);
        uint32_t row = 0;
        if (base == 0 || !mft_row_of_base_id(dat, base, row)) continue;
        const MftData& e = dat.mft_data_list[row];
        p.offset = e.offset;
        p.size = e.size;
        p.compressed = e.compression_flag != 0;
    }
}

bool load_paged_image(const std::string& dat_path, uint32_t base_id, bool full_atlas, PagedImage& out, std::string* why) {
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return false;
    };
    try {
        Gw2Dat dat;
        load_dat_file(dat, dat_path);
        uint32_t row = 0;
        if (!mft_row_of_base_id(dat, base_id, row)) return fail("no such entry");
        const MftData entry = dat.mft_data_list[row];
        const std::vector<uint8_t> raw = read_entry_bytes(dat_path, entry);
        if (!parse_paged_image(castlemist::cmp::decode_entry(raw, entry.compression_flag != 0), full_atlas, out))
            return fail("not a PIMG with pages");
        paged_locate(out, dat);
        return true;
    } catch (const std::exception& e) {
        if (why) *why = e.what();
        return false;
    }
}

int paged_level_for_zoom(const PagedImage& image, double zoom) {
    if (!image.valid() || !(zoom > 0.0)) return 0;
    const int top = image.max_level();
    int level = 0;
    // The next level is taken while its pages are still as large as the screen draws them.
    while (level < top && double(image.level_page_w(level + 1)) >= double(image.page_w) * zoom - 1e-6 &&
           double(image.level_page_h(level + 1)) >= double(image.page_h) * zoom - 1e-6)
        ++level;
    return level;
}

PagedSpan paged_pages_in_view(const PagedImage& image, double x, double y, double w, double h) {
    PagedSpan s;
    if (!image.valid() || !(w > 0.0) || !(h > 0.0)) return s;
    const double x1 = std::min(x + w, double(image.width())), y1 = std::min(y + h, double(image.height()));
    const double x0 = std::max(x, 0.0), y0 = std::max(y, 0.0);
    if (!(x1 > x0) || !(y1 > y0)) return s;
    s.c0 = int(std::floor(x0 / image.page_w));
    s.r0 = int(std::floor(y0 / image.page_h));
    s.c1 = std::min(image.cols, int(std::ceil(x1 / image.page_w)));
    s.r1 = std::min(image.rows, int(std::ceil(y1 / image.page_h)));
    return s;
}

int paged_tile_pages_x(const PagedImage& image, int level) {
    return std::max(1, kPagedTileSide / image.level_page_w(level));
}
int paged_tile_pages_y(const PagedImage& image, int level) {
    return std::max(1, kPagedTileSide / image.level_page_h(level));
}

PagedSpan paged_tile_span(const PagedImage& image, PagedTileId id) {
    PagedSpan s;
    if (!image.valid() || id.tx < 0 || id.ty < 0) return s;
    const int64_t px = paged_tile_pages_x(image, id.level), py = paged_tile_pages_y(image, id.level);
    const int64_t c0 = id.tx * px, r0 = id.ty * py;
    if (c0 >= image.cols || r0 >= image.rows) return s;
    s.c0 = int(c0);
    s.r0 = int(r0);
    s.c1 = int(std::min<int64_t>(image.cols, c0 + px));
    s.r1 = int(std::min<int64_t>(image.rows, r0 + py));
    return s;
}

std::vector<PagedTileId> paged_tiles_in_view(const PagedImage& image, int level, double x, double y, double w, double h) {
    std::vector<PagedTileId> out;
    const PagedSpan cells = paged_pages_in_view(image, x, y, w, h);
    if (cells.empty()) return out;
    level = std::clamp(level, 0, image.max_level());
    const int px = paged_tile_pages_x(image, level), py = paged_tile_pages_y(image, level);
    const int tx0 = cells.c0 / px, tx1 = (cells.c1 - 1) / px, ty0 = cells.r0 / py, ty1 = (cells.r1 - 1) / py;
    for (int ty = ty0; ty <= ty1; ++ty)
        for (int tx = tx0; tx <= tx1; ++tx) out.push_back({level, tx, ty});
    // The middle of the view first: that is where the user is looking.
    const double mx = (x + w / 2) / (double(px) * image.page_w) - 0.5, my = (y + h / 2) / (double(py) * image.page_h) - 0.5;
    std::stable_sort(out.begin(), out.end(), [&](const PagedTileId& a, const PagedTileId& b) {
        const double da = (a.tx - mx) * (a.tx - mx) + (a.ty - my) * (a.ty - my);
        const double db = (b.tx - mx) * (b.tx - mx) + (b.ty - my) * (b.ty - my);
        return da < db;
    });
    return out;
}

int paged_level_fitting(const PagedImage& image, int max_side) {
    const int top = image.max_level();
    for (int level = 0; level <= top; ++level)
        if (image.level_width(level) <= max_side && image.level_height(level) <= max_side) return level;
    return top;
}

// ------------------------------------------------------------------ pixels --

void paged_missing_block(int w, int h, uint8_t* rgba) {
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            // A cross from corner to corner, two pixels wide from 16 px up.
            const int a = w > 1 ? x * (h - 1) / std::max(1, w - 1) : 0;
            const int reach = std::min(w, h) >= 16 ? 1 : 0;
            const bool cross = std::abs(a - y) <= reach || std::abs(a - (h - 1 - y)) <= reach;
            uint8_t* d = rgba + (size_t(y) * w + x) * 4;
            d[0] = cross ? 0xE0 : 0x48;
            d[1] = cross ? 0x40 : 0x14;
            d[2] = cross ? 0x40 : 0x14;
            d[3] = 0xFF;
        }
}


namespace {

// @p src (sw x sh RGBA8) as dw x dh: each output pixel is the mean of the source
// pixels it covers (the nearest one when enlarging).
// With @p data the four channels are unrelated values, each averaged on its own.
void resample(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh, bool data) {
    if (sw == dw && sh == dh) {
        std::memcpy(dst, src, size_t(dw) * dh * 4);
        return;
    }
    for (int y = 0; y < dh; ++y) {
        const int y0 = int(int64_t(y) * sh / dh), y1 = std::max(y0 + 1, int(int64_t(y + 1) * sh / dh));
        for (int x = 0; x < dw; ++x) {
            const int x0 = int(int64_t(x) * sw / dw), x1 = std::max(x0 + 1, int(int64_t(x + 1) * sw / dw));
            // Colour is weighed by alpha: a clear texel's leftover colour (often flat
            // red) must not tint the edge of what is drawn beside it.
            uint64_t sum[3] = {0, 0, 0};
            uint32_t alpha = 0, n = 0;
            for (int yy = y0; yy < y1 && yy < sh; ++yy)
                for (int xx = x0; xx < x1 && xx < sw; ++xx, ++n) {
                    const uint8_t* s = src + (size_t(yy) * sw + xx) * 4;
                    const uint32_t weight = data ? 1 : s[3];
                    for (int k = 0; k < 3; ++k) sum[k] += s[k] * weight;
                    alpha += s[3];
                }
            uint8_t* d = dst + (size_t(y) * dw + x) * 4;
            const uint32_t total = data ? n : alpha;
            for (int k = 0; k < 3; ++k) d[k] = uint8_t(total ? (sum[k] + total / 2) / total : 0);
            d[3] = uint8_t(n ? (alpha + n / 2) / n : 0);
        }
    }
}

} // namespace

bool PagedSource::decode(const PagedImage::Page& page, int w, int h, uint8_t* rgba, bool data) const {
    if (page.file_id == 0 || page.size == 0 || w <= 0 || h <= 0) return false;
    try {
        MftData entry;
        entry.offset = page.offset;
        entry.size = page.size;
        entry.compression_flag = page.compressed ? 8 : 0;
        const std::vector<uint8_t> raw = read_entry_bytes(dat_path_, entry);
        std::vector<uint8_t> bytes = castlemist::cmp::decode_entry(raw, page.compressed);
        if (bytes.size() < 12) return false;
        if (bytes[0] == 'C') bytes[0] = 'A';  // CTEX: the same container
        const castlemist::atex::Texture t = castlemist::atex::parse(bytes.data(), bytes.size());
        if (t.mips.empty()) return false;
        // The smallest stored mip that is still at least the size asked for.
        int level = 0;
        while (size_t(level + 1) < t.mips.size() && t.mips[size_t(level) + 1].width >= w &&
               t.mips[size_t(level) + 1].height >= h)
            ++level;
        const castlemist::atex::Image im = castlemist::atex::decode(t, level);
        if (im.width <= 0 || im.height <= 0 || im.rgba.size() < size_t(im.width) * im.height * 4) return false;
        resample(im.rgba.data(), im.width, im.height, rgba, w, h, data);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

PagedSource::CellCount PagedSource::render_cell(const PagedImage& image, int col, int row, int w, int h, uint8_t* rgba,
                                                std::vector<uint8_t>& scratch) const {
    CellCount count;
    const size_t n = size_t(w) * h;
    std::memset(rgba, 0, n * 4);
    auto draw = [&](uint8_t* o, const uint8_t* s) { image.values() ? (void)std::memcpy(o, s, 4) : paged_blend(o, s); };
    int guard = 0;  // a damaged chain cannot loop
    for (const PagedImage::Page* p = image.at(col, row); p && guard <= int(image.pages.size()); ++guard) {
        if (p->file_id == 0) {
            for (size_t k = 0; k < n; ++k) draw(rgba + k * 4, p->rgba);
        } else {
            ++count.textured;
            scratch.resize(n * 4);
            if (decode(*p, w, h, scratch.data(), image.values())) {
                for (size_t k = 0; k < n; ++k) draw(rgba + k * 4, scratch.data() + k * 4);
            } else {
                ++count.missing;
                paged_missing_block(w, h, rgba);
                if (image.water)   // depth 0: it keeps its colour
                    for (size_t k = 0; k < n; ++k) rgba[k * 4 + 3] = 0;
            }
        }
        p = p->next >= 0 && size_t(p->next) < image.pages.size() ? &image.pages[size_t(p->next)] : nullptr;
    }
    return count;
}

bool paged_render(const PagedImage& image, const PagedSource& source, int level, PagedSpan span, PagedPixels& out,
                  int threads, const std::atomic<bool>* cancel) {
    out = {};
    if (!image.within_limits()) return false;  // a damaged file's grid: nothing is allocated for it
    span.c0 = std::max(span.c0, 0);
    span.r0 = std::max(span.r0, 0);
    span.c1 = std::min(span.c1, image.cols);
    span.r1 = std::min(span.r1, image.rows);
    if (span.empty()) return true;
    const int pw = image.level_page_w(level), ph = image.level_page_h(level);
    out.width = (span.c1 - span.c0) * pw;
    out.height = (span.r1 - span.r0) * ph;
    out.rgba.assign(size_t(out.width) * out.height * 4, 0);

    // Every cell writes its own rectangle, so the pages can be drawn in any order and
    // on any thread.
    const int across = span.c1 - span.c0;
    const int64_t total = span.count();
    std::atomic<int64_t> next{0};
    std::atomic<int> textured{0}, missing{0};
    std::atomic<bool> failed{false};
    auto draw = [&] {
        std::vector<uint8_t> page(size_t(pw) * ph * 4), scratch;
        for (;;) {
            if (failed.load(std::memory_order_relaxed) || (cancel && cancel->load(std::memory_order_relaxed))) return;
            const int64_t i = next.fetch_add(1);
            if (i >= total) return;
            const int col = span.c0 + int(i % across), row = span.r0 + int(i / across);
            if (!image.at(col, row)) continue;  // no page here: clear
            const PagedSource::CellCount count = source.render_cell(image, col, row, pw, ph, page.data(), scratch);
            textured += count.textured;
            missing += count.missing;
            uint8_t* dst = out.rgba.data() + (size_t(row - span.r0) * ph * out.width + size_t(col - span.c0) * pw) * 4;
            for (int y = 0; y < ph; ++y) std::memcpy(dst + size_t(y) * out.width * 4, &page[size_t(y) * pw * 4], size_t(pw) * 4);
        }
    };
    // Out of memory on any thread stops them all, and is thrown here once they ended.
    std::mutex error_lock;
    std::exception_ptr error;
    auto work = [&] {
        try {
            draw();
        } catch (...) {
            std::lock_guard<std::mutex> lock(error_lock);
            if (!error) error = std::current_exception();
            failed.store(true);
        }
    };
    threads = int(std::clamp<int64_t>(threads, 1, std::min<int64_t>(total, 32)));
    std::vector<std::thread> pool;
    try {
        pool.reserve(size_t(threads));
        for (int i = 1; i < threads; ++i) pool.emplace_back(work);
    } catch (const std::exception&) {  // no more threads to be had: the ones there do it
    }
    work();
    for (auto& t : pool) t.join();
    if (error) std::rethrow_exception(error);
    out.textured = textured.load();
    out.missing = missing.load();
    for (size_t i = 3; i < out.rgba.size() && !out.any_alpha && !image.water; i += 4) out.any_alpha = out.rgba[i] != 255;
    return !(cancel && cancel->load());
}

} // namespace castlemist::extract
