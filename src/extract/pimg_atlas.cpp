/// @file
/// @brief PIMG paged-image atlases composited into one preview image.

#include "internal.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <map>

#include <dxgiformat.h>

#include "castlemist/core/packfile.h"

namespace castlemist::extract {

// ---- PIMG (paged image atlas) --------------------------------------------
// A PIMG packfile (chunk PGTB) is not pixels: it's a grid of tiles, each an
// EXTERNAL texture referenced by fileId at a (cx,cy) coordinate, or one solid colour.
// We composite the tiles into a single downscaled preview image.
// Decode a GW2 "filename" field at position p -> fileId. The field is a self-relative
// pointer to a {uint16 lo, uint16 hi, ...} record; fileId = 0xFF00*hi + lo - 0xFF00FF
// (mirrors castlemist::model::decodeFilenameAt).
uint32_t decode_pimg_fileref(const std::vector<uint8_t>& d, size_t p) {
    auto rd32 = [&](size_t q) -> uint32_t {
        return (q + 4 <= d.size()) ? (d[q] | (d[q + 1] << 8) | (d[q + 2] << 16) | ((uint32_t)d[q + 3] << 24)) : 0;
    };
    auto rd16 = [&](size_t q) -> uint32_t { return (q + 2 <= d.size()) ? (uint32_t)(d[q] | (d[q + 1] << 8)) : 0; };
    uint32_t v = rd32(p);
    if (v == 0) return 0;
    size_t t = p + v;
    uint32_t lo = rd16(t), hi = rd16(t + 2);
    if (lo < 0x100 || hi < 0x100) return 0;
    return (uint32_t)(0xFF00L * hi + lo - 0xFF00FF);
}

// Parse the PGTB v3 chunk (layers[0] gives tile size/format; strippedPages gives the
// tile list). Returns false for other versions / malformed data.
bool parse_pimg(const std::vector<uint8_t>& d, PimgAtlas& out) {
    if (d.size() < 12 || d[0] != 'P' || d[1] != 'F' || std::memcmp(d.data() + 8, "PIMG", 4) != 0) return false;
    auto rd16 = [&](size_t p) -> uint32_t { return (p + 2 <= d.size()) ? (d[p] | (d[p + 1] << 8)) : 0; };
    auto rd32 = [&](size_t p) -> uint32_t {
        return (p + 4 <= d.size()) ? (d[p] | (d[p + 1] << 8) | (d[p + 2] << 16) | ((uint32_t)d[p + 3] << 24)) : 0;
    };
    // Locate the PGTB chunk.
    size_t pos = rd16(6);
    while (pos + 16 <= d.size() && std::memcmp(d.data() + pos, "PGTB", 4) != 0) {
        uint32_t csz = rd32(pos + 4); size_t next = pos + 8 + csz;
        if (next <= pos) return false;
        pos = next;
    }
    if (pos + 16 > d.size() || std::memcmp(d.data() + pos, "PGTB", 4) != 0) return false;
    if (rd16(pos + 8) != 3) return false;            // only the V3 layout is implemented
    size_t fb = pos + rd16(pos + 10);                // field base (chunk header size)
    // layers[0]: strippedDims @+8 (tile w,h), strippedFormat @+20.
    uint32_t layerCount = rd32(fb);
    size_t layer0 = (fb + 4) + rd32(fb + 4);         // self-relative array_ptr
    if (layerCount >= 1 && layer0 + 24 <= d.size()) {
        out.tileW = (int)rd32(layer0 + 8);
        out.tileH = (int)rd32(layer0 + 12);
        out.format = rd32(layer0 + 20);
    }
    // Every layer (28 bytes each: rawDims, strippedDims, rawFormat, strippedFormat, diskFormat).
    for (uint32_t i = 0; i < layerCount && i < 64 && layer0 + (size_t)(i + 1) * 28 <= d.size(); ++i) {
        const size_t lp = layer0 + (size_t)i * 28;
        out.layers.push_back({(int)rd32(lp), (int)rd32(lp + 4), (int)rd32(lp + 8), (int)rd32(lp + 12),
                              rd32(lp + 16), rd32(lp + 20), rd32(lp + 24)});
    }
    out.rawPageCount = rd32(fb + 8);
    // strippedPages: array of PagedImagePageDataV3 (24 bytes: layer, coord(cx,cy), fileId, flags, solidColor).
    // A page with no texture (fileId 0; flags 1 on every such page in the 2026-12
    // archive) is one solid colour: solidColor, stored B, G, R, A. The order is
    // measured, not assumed: next to a textured page, the colour read as BGRA matches
    // that texture's facing edge in all 109 such pairs with B != R, and as RGBA in none
    // (docs/research/gw2-world-frame.md section 4.2).
    uint32_t pageCount = rd32(fb + 16);
    size_t pages0 = (fb + 20) + rd32(fb + 20);
    if (pageCount == 0 || pageCount > 500000) return false;
    out.minX = out.minY = 1 << 30; out.maxX = out.maxY = -(1 << 30);
    for (uint32_t i = 0; i < pageCount; ++i) {
        size_t pp = pages0 + (size_t)i * 24;
        if (pp + 24 > d.size()) break;
        PimgAtlas::Page pg{ (int)rd32(pp + 4), (int)rd32(pp + 8), decode_pimg_fileref(d, pp + 12),
                            { d[pp + 22], d[pp + 21], d[pp + 20], d[pp + 23] },
                            (int)rd32(pp), rd32(pp + 16) };
        if (pg.fileId != 0) std::memset(pg.rgba, 0, sizeof pg.rgba);
        out.pages.push_back(pg);
    }
    // Two extents. The grid's is every page's, solid ones included: the full atlas. The
    // crop is the textured pages' rectangle, which the preview shows by default: in 183
    // of the 428 atlases with solid pages, 7,490 solid pages lie outside it (2026-12-16)
    // -- a uniform border in five colours (128,128,128,128; opaque black; clear;
    // 129,128,129 at alpha 255 or 128) that would otherwise shrink the textured part,
    // the Super Adventure Box overworld's map to 40% of its preview's width. An atlas
    // of solid pages only crops to all of them.
    const bool anyTextured = std::any_of(out.pages.begin(), out.pages.end(),
                                         [](const PimgAtlas::Page& pg) { return pg.fileId != 0; });
    out.cropMinX = out.cropMinY = 1 << 30; out.cropMaxX = out.cropMaxY = -(1 << 30);
    for (const auto& pg : out.pages) {
        out.minX = std::min(out.minX, pg.cx); out.maxX = std::max(out.maxX, pg.cx);
        out.minY = std::min(out.minY, pg.cy); out.maxY = std::max(out.maxY, pg.cy);
        if (anyTextured && pg.fileId == 0) continue;
        out.cropMinX = std::min(out.cropMinX, pg.cx); out.cropMaxX = std::max(out.cropMaxX, pg.cx);
        out.cropMinY = std::min(out.cropMinY, pg.cy); out.cropMaxY = std::max(out.cropMaxY, pg.cy);
    }
    return !out.pages.empty() && out.tileW > 0 && out.tileH > 0;
}

namespace {
// Whether extract_entry previews every page of an atlas (set_pimg_full_atlas).
std::atomic<bool> g_pimg_full_atlas{false};

std::string fourcc_text(uint32_t code) {
    char s[5] = {0};
    std::memcpy(s, &code, 4);
    for (int i = 0; i < 4; ++i) if (s[i] < 32) s[i] = '?';
    return s;
}

bool outside_crop(const PimgAtlas& a, const PimgAtlas::Page& pg) {
    return pg.cx < a.cropMinX || pg.cx > a.cropMaxX || pg.cy < a.cropMinY || pg.cy > a.cropMaxY;
}
} // namespace

std::string PimgAtlas::formatLabel() const {
    if (!isData()) return fourcc_text(format);
    std::string s;
    for (const auto& l : layers) s += (s.empty() ? "" : " + ") + fourcc_text(l.format);
    return s + ", layers side by side";
}

std::vector<PimgOuterSolid> pimg_outer_solid_pages(const PimgAtlas& a) {
    std::map<uint32_t, size_t> byColour;  // key: R, G, B, A from the high byte down
    for (const auto& pg : a.pages) {
        if (!outside_crop(a, pg)) continue;
        ++byColour[(uint32_t(pg.rgba[0]) << 24) | (uint32_t(pg.rgba[1]) << 16) | (uint32_t(pg.rgba[2]) << 8) |
                   pg.rgba[3]];
    }
    std::vector<PimgOuterSolid> out;
    for (const auto& [key, n] : byColour)
        out.push_back({{uint8_t(key >> 24), uint8_t(key >> 16), uint8_t(key >> 8), uint8_t(key)}, n});
    std::stable_sort(out.begin(), out.end(),
                     [](const PimgOuterSolid& l, const PimgOuterSolid& r) { return l.count > r.count; });
    return out;
}

std::wstring describe_outer_solid_pages(const std::vector<PimgOuterSolid>& outer, bool shown) {
    size_t total = 0;
    for (const auto& o : outer) total += o.count;
    if (total == 0) return {};
    std::wstring s = std::to_wstring(total) + (total == 1 ? L" outer solid page " : L" outer solid pages ") +
                     (shown ? L"shown (" : L"not shown (");
    for (size_t i = 0; i < outer.size(); ++i) {
        const uint8_t* c = outer[i].rgba;
        wchar_t name[48];
        if (c[0] == 0 && c[1] == 0 && c[2] == 0 && c[3] == 0) std::swprintf(name, 48, L"clear");
        else if (c[0] == 0 && c[1] == 0 && c[2] == 0 && c[3] == 255) std::swprintf(name, 48, L"opaque black");
        else std::swprintf(name, 48, L"RGBA %u,%u,%u,%u", c[0], c[1], c[2], c[3]);
        s += (i ? L", " : L"");
        s += name;
        s += L" \u00D7" + std::to_wstring(outer[i].count);
    }
    return s + L")";
}

// Composite an atlas into a single RGBA preview (downscaled to fit kMaxDim, tiles
// capped so huge map atlases still preview quickly). Fills result.preview_* + returns
// a summary line. `dat` must be loaded.
std::string composite_pimg(const PimgAtlas& a, Gw2Dat& dat, ExtractedEntry& result, bool full_atlas, bool water) {
    const int kMaxDim = 2048;   // max preview dimension
    const int kMaxTiles = 300;  // cap on tiles actually decoded (subsample beyond) -- keeps
                                // giant map atlases (1000+ tiles) previewing in reasonable time.
                                // Only an atlas of at most 2048 px reaches the subsampling now
                                // (none in the 2026-12 archive has that many pages); a larger
                                // one is paged, below.

    // The canvas: the textured pages' rectangle, or with full_atlas every page's.
    const int x0 = full_atlas ? a.minX : a.cropMinX, x1 = full_atlas ? a.maxX : a.cropMaxX;
    const int y0 = full_atlas ? a.minY : a.cropMinY, y1 = full_atlas ? a.maxY : a.cropMaxY;
    // Layers stand side by side, each as wide as the grid (PimgAtlas::isData).
    const long long layerW = (long long)x1 - x0 + 1;
    long long gridW = layerW * a.shownLayers(), gridH = (long long)y1 - y0 + 1;
    long long fullW = gridW * a.tileW, fullH = gridH * a.tileH;
    double scale = std::min(1.0, (double)kMaxDim / std::max(fullW, fullH));
    int outW = std::max(1, (int)(fullW * scale)), outH = std::max(1, (int)(fullH * scale));
    result.preview_pixels.assign((size_t)outW * outH * 4, 0);
    uint8_t* dst = result.preview_pixels.data();

    // Alpha-aware src-over compositing of one source pixel. A plain RGBA overwrite
    // would stamp a transparent tile's don't-care colour (often flat red) over
    // whatever is beneath and destroy the alpha; blending keeps transparent regions
    // transparent so the checkerboard shows and overlapping tiles combine correctly.
    // The paged viewer draws a cell's pages with the same function (paged_blend,
    // castlemist/extract/pimg_paged.h), so both show the same picture.
    // Data layers are copied: their alpha is one more value, not an opacity.
    // So is a world map's, whose alpha is the depth of its water (PagedImage::water).
    const bool data = a.isData() || water;
    auto blend = [data](uint8_t* o, const uint8_t* s) { data ? (void)std::memcpy(o, s, 4) : paged_blend(o, s); };
    // Destination rectangle of a page in the downscaled canvas, from its own edge to
    // the next page's, so neighbours meet without the one-pixel seams a rounded-down
    // common tile size leaves between them.
    int dw = 0, dh = 0;
    auto origin = [&](const PimgAtlas::Page& pg, int& dx0, int& dy0) {
        const long long col = (long long)pg.cx - x0 + layerW * a.shownLayer(pg);
        dx0 = (int)((col * a.tileW) * scale);
        dy0 = (int)(((long long)(pg.cy - y0) * a.tileH) * scale);
        dw = std::max(1, (int)(((col + 1) * a.tileW) * scale) - dx0);
        dh = std::max(1, (int)(((long long)(pg.cy - y0 + 1) * a.tileH) * scale) - dy0);
    };

    // Solid-colour pages first, every one on the canvas: they cost no decode, and a
    // later textured page at the same coordinate (another layer's) then still shows.
    size_t solid = 0, textured = 0;
    for (const auto& pg : a.pages) {
        if (pg.fileId != 0) { ++textured; continue; }
        ++solid;
        if (pg.cx < x0 || pg.cx > x1 || pg.cy < y0 || pg.cy > y1) continue;  // outside the crop
        int dx0, dy0; origin(pg, dx0, dy0);
        for (int y = 0; y < dh; ++y) {
            int oy = dy0 + y; if (oy < 0 || oy >= outH) continue;
            for (int x = 0; x < dw; ++x) {
                int ox = dx0 + x; if (ox < 0 || ox >= outW) continue;
                blend(&dst[((size_t)oy * outW + ox) * 4], pg.rgba);
            }
        }
    }

    // A picture too large to show whole is handed on as a grid of pages, each located
    // in the archive, for a viewer that loads them as it needs them (pimg_paged.h).
    PagedImage grid = paged_image_of(a, full_atlas);
    grid.water = water;
    const bool paged = grid.paged();
    if (paged) {
        paged_locate(grid, dat);
        result.pimg_paged = std::make_shared<const PagedImage>(std::move(grid));
    }
    // Textured pages. Fewer than kMaxTiles are all decoded here. A paged picture
    // with more is left to that viewer: decoding every stride-th page, as this did
    // before, drew a world map as scattered dots (97460, 2026-12-21).
    size_t stride = 1 + textured / (size_t)kMaxTiles;
    const bool deferred = paged && stride > 1;
    result.pimg_pages_deferred = deferred;
    size_t nth = 0;
    int loaded = 0;
    for (const auto& pg : a.pages) {
        if (deferred) break;
        if (pg.fileId == 0 || nth++ % stride != 0) continue;
        ModelTextureCPU tex;
        if (!decode_texture_by_fileid(dat, pg.fileId, tex) || tex.rgba.empty()) continue;
        ++loaded;
        int dx0, dy0; origin(pg, dx0, dy0);
        for (int y = 0; y < dh; ++y) {
            int oy = dy0 + y; if (oy < 0 || oy >= outH) continue;
            int sy = (int)((long long)y * tex.height / dh); if (sy >= tex.height) sy = tex.height - 1;
            for (int x = 0; x < dw; ++x) {
                int ox = dx0 + x; if (ox < 0 || ox >= outW) continue;
                int sx = (int)((long long)x * tex.width / dw); if (sx >= tex.width) sx = tex.width - 1;
                blend(&dst[((size_t)oy * outW + ox) * 4], &tex.rgba[((size_t)sy * tex.width + sx) * 4]);
            }
        }
    }
    result.preview_dxgi_format = DXGI_FORMAT_R8G8B8A8_UNORM;
    result.preview_width = outW;
    result.preview_height = outH;
    result.preview_pitch = outW * 4;
    if (water) paint_preview_water(result);
    const std::string format = a.formatLabel();
    result.preview_format_label = "PIMG atlas " + format;
    result.is_pimg_atlas = true;
    result.pimg_full_extent = full_atlas;
    result.preview_note = describe_outer_solid_pages(pimg_outer_solid_pages(a), full_atlas);
    char buf[320];
    if (deferred)
        std::snprintf(buf, sizeof buf,
                      "PIMG paged-image atlas: %zu tiles (%zu solid-colour; %lldx%lld grid, %dx%d px each, %s), "
                      "%lldx%lld px in all. Too large for one picture: the map view loads its pages as you zoom.",
                      a.pages.size(), solid, gridW, gridH, a.tileW, a.tileH, format.c_str(), fullW, fullH);
    else
        std::snprintf(buf, sizeof buf,
                      "PIMG paged-image atlas: %zu tiles (%zu solid-colour; %lldx%lld grid, %dx%d px each, %s), "
                      "%d textured tiles loaded into a %dx%d preview.",
                      a.pages.size(), solid, gridW, gridH, a.tileW, a.tileH, format.c_str(), loaded, outW, outH);
    return buf;
}

} // namespace castlemist::extract

// ---- public API (declared in castlemist/extract/entry_extractor.h) ----

void set_pimg_full_atlas(bool full) { castlemist::extract::g_pimg_full_atlas.store(full); }
bool pimg_full_atlas() { return castlemist::extract::g_pimg_full_atlas.load(); }
