/// @file
/// @brief A map's baked sun shadow, read and decoded (format/map_shadow.h,
///        docs/research/gw2-map-shadows.md).

#include "castlemist/format/map_shadow.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <span>
#include <utility>

#include "castlemist/native/cmp_decompress_method0.hpp"

namespace castlemist::format {

namespace {

/// The file's bytes with every read checked against its size.
struct In {
    const uint8_t* p = nullptr;
    size_t n = 0;

    bool has(size_t at, size_t count) const { return at <= n && count <= n - at; }
    uint32_t u16(size_t at) const { return static_cast<uint32_t>(p[at]) | static_cast<uint32_t>(p[at + 1]) << 8; }
    uint32_t u32(size_t at) const { return u16(at) | u16(at + 2) << 16; }
    float f32(size_t at) const {
        float f;
        std::memcpy(&f, p + at, 4);
        return f;
    }
    /// The target of the self-relative pointer of @p width bytes at @p at; false for a
    /// null pointer or one that leaves the file.
    bool follow(size_t at, int width, size_t& target) const {
        int64_t rel = 0;
        if (width == 8) {
            std::memcpy(&rel, p + at, 8);
        } else {
            int32_t r32;
            std::memcpy(&r32, p + at, 4);
            rel = r32;
        }
        if (rel == 0) return false;
        if (rel > 0 ? static_cast<uint64_t>(rel) > n - at : uint64_t{0} - static_cast<uint64_t>(rel) > at) return false;
        target = static_cast<size_t>(static_cast<int64_t>(at) + rel);
        return true;
    }
};

constexpr uint32_t kMaxSide = 65536;       // pixels; the largest retail picture is 8192 x 5760
constexpr uint32_t kMaxTileSide = 1024;    // every retail tile is 64 x 64
constexpr uint32_t kMaxTiles = 1u << 20;
constexpr uint64_t kMaxPackedPixels = 1ull << 28;   // the largest retail file has 47 million in all

constexpr uint32_t kModeFlat = 0, kModePacked = 2;
constexpr unsigned kCodeOpen = 65534, kCodeOutside = 65535;

MapShadow fail(std::string why) {
    MapShadow out;
    out.error = std::move(why);
    return out;
}

/// The built-in shadow fileId -> map fileId list, sorted by shadow fileId.
struct Owner {
    uint32_t shadow, map;
};
constexpr Owner kOwners[] = {
#include "map_shadow_owners.inc"
};
static_assert(std::is_sorted(std::begin(kOwners), std::end(kOwners),
                             [](const Owner& a, const Owner& b) { return a.shadow < b.shadow; }));

} // namespace

MapShadow read_map_shadow(const uint8_t* data, size_t size) {
    const In in{data, size};
    if (!data || size == 0) return fail("the file is empty");
    if (size < 12 || data[0] != 'P' || data[1] != 'F') return fail("not a PF packfile");
    const int ptr = (in.u16(2) & 4) ? 8 : 4;

    // Walk the chunks to `shad`. A chunk is {fourcc, u32 size after these 8 bytes,
    // u16 version, u16 header size, u32 descriptor offset}, then its data.
    size_t at = in.u16(6);
    size_t root = 0, chunk_end = 0;
    uint16_t version = 0;
    for (int guard = 0; guard < 4096 && in.has(at, 16); ++guard) {
        const uint32_t chunk_size = in.u32(at + 4);
        if (!in.has(at + 8, chunk_size)) {
            if (std::memcmp(data + at, "shad", 4) == 0) return fail("the file is cut off: the shad chunk is longer than the file");
            break;
        }
        if (std::memcmp(data + at, "shad", 4) == 0) {
            const size_t header = in.u16(at + 10);
            if (header < 16 || header > 8 + static_cast<size_t>(chunk_size)) return fail("the shad chunk header is damaged");
            version = static_cast<uint16_t>(in.u16(at + 8));
            root = at + header;
            chunk_end = at + 8 + chunk_size;
            break;
        }
        at += 8 + static_cast<size_t>(chunk_size);
    }
    if (root == 0) return fail("the file has no shad chunk");
    if (version > 1) return fail("shad version " + std::to_string(version) + " is not known (this reader knows 0 and 1)");

    // PackMapShadowV0/V1: dword2 shadowDims, dword2 tileDims, array_ptr tiles,
    // float[16] worldToShadow, float2 s, t, u; V1 adds float3 eye, dir, up.
    const size_t fixed = 16 + 4 + static_cast<size_t>(ptr) + 64 + 24 + (version >= 1 ? 36 : 0);
    if (root > chunk_end || fixed > chunk_end - root) return fail("the file is cut off: the shad header is not all there");

    MapShadow out;
    out.version = version;
    out.pointer_size = ptr;
    out.width = in.u32(root);
    out.height = in.u32(root + 4);
    out.tile_width = in.u32(root + 8);
    out.tile_height = in.u32(root + 12);
    const uint32_t count = in.u32(root + 16);
    size_t f = root + 20 + static_cast<size_t>(ptr);
    for (int i = 0; i < 16; ++i) out.world_to_shadow[i] = in.f32(f + i * 4);
    f += 64;
    for (int i = 0; i < 2; ++i) {
        out.s[i] = in.f32(f + i * 4);
        out.t[i] = in.f32(f + 8 + i * 4);
        out.u[i] = in.f32(f + 16 + i * 4);
    }
    f += 24;
    if (version >= 1) {
        out.has_light = true;
        for (int i = 0; i < 3; ++i) {
            out.eye[i] = in.f32(f + i * 4);
            out.dir[i] = in.f32(f + 12 + i * 4);
            out.up[i] = in.f32(f + 24 + i * 4);
        }
    }

    if (out.width == 0 || out.height == 0 || count == 0) return out;   // reads, but empty()
    if (out.width > kMaxSide || out.height > kMaxSide)
        return fail("the picture size " + std::to_string(out.width) + " x " + std::to_string(out.height) + " is too large to be real");
    if (out.tile_width == 0 || out.tile_height == 0 || out.tile_width > kMaxTileSide || out.tile_height > kMaxTileSide)
        return fail("the tile size " + std::to_string(out.tile_width) + " x " + std::to_string(out.tile_height) + " is not valid");
    out.columns = (out.width + out.tile_width - 1) / out.tile_width;
    out.rows = (out.height + out.tile_height - 1) / out.tile_height;
    if (count > kMaxTiles || static_cast<uint64_t>(out.columns) * out.rows != count)
        return fail("the file lists " + std::to_string(count) + " tiles, but its size needs " +
                    std::to_string(static_cast<uint64_t>(out.columns) * out.rows));

    // The tile table: {u32 compressionMode, u32 count, ptr bytes} each.
    size_t first = 0;
    const size_t record = 8 + static_cast<size_t>(ptr);
    if (!in.follow(root + 20, ptr, first) || !in.has(first, static_cast<size_t>(count) * record))
        return fail("the file is cut off: the tile list is not all there");
    out.tiles.resize(count);
    for (uint32_t i = 0; i < count; ++i) {
        const size_t rec = first + static_cast<size_t>(i) * record;
        MapShadowTile& t = out.tiles[i];
        t.mode = in.u32(rec);
        t.size = in.u32(rec + 4);
        if (t.size == 0 || !in.follow(rec + 8, ptr, t.offset) || !in.has(t.offset, t.size))
            return fail("the file is cut off: tile " + std::to_string(i) + " of " + std::to_string(count) + " is not all there");
        if (t.mode == kModeFlat) {
            if (t.size < 4) return fail("tile " + std::to_string(i) + " is damaged: a flat tile needs 4 bytes");
            ++out.flat_tiles;
        } else if (t.mode == kModePacked) {
            ++out.packed_tiles;
        }
        // Any other mode is left for decode_map_shadow to name: the header still reads.
    }
    if (static_cast<uint64_t>(out.packed_tiles) * out.tile_width * out.tile_height > kMaxPackedPixels)
        return fail("the file lists more packed tiles than a real one could");
    return out;
}

int map_shadow_step(const MapShadow& shadow, size_t max_pixels) {
    if (max_pixels == 0) max_pixels = 1;
    int step = 1;
    while (step < 1024) {
        const uint64_t w = (shadow.width + step - 1) / step, h = (shadow.height + step - 1) / step;
        if (w * h <= max_pixels) break;
        step *= 2;
    }
    return step;
}

MapShadowImage decode_map_shadow(const uint8_t* data, size_t size, const MapShadow& shadow, int step) {
    MapShadowImage out;
    if (!shadow.ok()) {
        out.error = shadow.error;
        return out;
    }
    if (shadow.empty()) {
        out.error = "the file holds no picture";
        return out;
    }
    const uint64_t grid = static_cast<uint64_t>(shadow.columns) * shadow.rows;
    if (!data || shadow.width > kMaxSide || shadow.height > kMaxSide || shadow.tile_width == 0 ||
        shadow.tile_height == 0 || shadow.tile_width > kMaxTileSide || shadow.tile_height > kMaxTileSide ||
        shadow.columns == 0 || shadow.rows == 0 || grid != shadow.tiles.size() ||
        static_cast<uint64_t>(shadow.columns) * shadow.tile_width < shadow.width ||
        static_cast<uint64_t>(shadow.rows) * shadow.tile_height < shadow.height) {
        out.error = "the shadow header does not hold together";
        return out;
    }
    step = std::clamp(step, 1, 1024);
    const uint32_t st = static_cast<uint32_t>(step);
    const uint32_t ow = (shadow.width + st - 1) / st, oh = (shadow.height + st - 1) / st;
    out.step = step;
    out.width = static_cast<int>(ow);
    out.height = static_cast<int>(oh);
    try {
        out.depth.assign(static_cast<size_t>(ow) * oh, 1.0f);
        out.kind.assign(static_cast<size_t>(ow) * oh, static_cast<uint8_t>(kShadowOutside));
    } catch (const std::exception&) {
        out = {};
        out.error = "not enough memory for a picture this large";
        return out;
    }

    const uint32_t tw = shadow.tile_width, th = shadow.tile_height;
    const size_t pixels = static_cast<size_t>(tw) * th;
    const size_t packed_size = 8 + pixels * 2;
    float lo_all = 0, hi_all = 0;
    bool any = false;
    auto put = [&](uint32_t x, uint32_t y, float depth, uint8_t kind) {
        const size_t at = static_cast<size_t>(y / st) * ow + x / st;
        out.depth[at] = depth;
        out.kind[at] = kind;
        if (kind == kShadowDepth) {
            if (!any || depth < lo_all) lo_all = depth;
            if (!any || depth > hi_all) hi_all = depth;
            any = true;
        }
    };
    auto tile_fail = [&](size_t i, const std::string& why) {
        out = {};
        out.error = "tile " + std::to_string(i) + " of " + std::to_string(shadow.tiles.size()) + " " + why;
        return out;
    };

    for (size_t i = 0; i < shadow.tiles.size(); ++i) {
        const MapShadowTile& t = shadow.tiles[i];
        if (t.offset > size || t.size > size - t.offset) return tile_fail(i, "lies outside the file");
        const uint32_t x0 = static_cast<uint32_t>(i % shadow.columns) * tw, y0 = static_cast<uint32_t>(i / shadow.columns) * th;
        // The first kept pixel of this tile on each axis.
        const uint32_t fx = (x0 + st - 1) / st * st, fy = (y0 + st - 1) / st * st;
        const uint32_t x1 = std::min(x0 + tw, shadow.width), y1 = std::min(y0 + th, shadow.height);
        if (t.mode == kModeFlat) {
            if (t.size < 4) return tile_fail(i, "is damaged: a flat tile needs 4 bytes");
            float v;
            std::memcpy(&v, data + t.offset, 4);
            if (!std::isfinite(v)) return tile_fail(i, "is damaged: its depth is not a number");
            // A whole tile of exactly 0.0 is a hole, not ground at the sun (five retail files; see the doc).
            const uint8_t kind = v >= 1.0f ? kShadowOpen : v == 0.0f ? kShadowNoData : kShadowDepth;
            v = kind == kShadowNoData ? 1.0f : std::clamp(v, 0.0f, 1.0f);
            for (uint32_t y = fy; y < y1; y += st)
                for (uint32_t x = fx; x < x1; x += st) put(x, y, v, kind);
            continue;
        }
        if (t.mode != kModePacked)
            return tile_fail(i, "is stored in a way this reader does not know (mode " + std::to_string(t.mode) + ")");
        std::vector<uint8_t> raw;
        try {
            raw = castlemist::cmp::decompress_method0(std::span<const uint8_t>(data + t.offset, t.size), packed_size);
        } catch (const std::exception& e) {
            return tile_fail(i, std::string("is damaged: ") + e.what());
        }
        if (raw.size() != packed_size) return tile_fail(i, "is damaged: it unpacks to the wrong size");
        float lo, hi;
        std::memcpy(&lo, raw.data(), 4);
        std::memcpy(&hi, raw.data() + 4, 4);
        if (!std::isfinite(lo) || !std::isfinite(hi)) return tile_fail(i, "is damaged: its depth range is not a number");
        const float scale = (hi - lo) / 65535.0f;
        // The codes are a running sum over the whole tile, row after row, modulo 65536.
        unsigned code = 0;
        const uint8_t* d = raw.data() + 8;
        for (uint32_t ty = 0; ty < th; ++ty) {
            const uint32_t y = y0 + ty;
            const bool keep_row = y < y1 && y % st == 0;
            for (uint32_t tx = 0; tx < tw; ++tx, d += 2) {
                code = (code + (static_cast<unsigned>(d[0]) | static_cast<unsigned>(d[1]) << 8)) & 0xFFFFu;
                const uint32_t x = x0 + tx;
                if (!keep_row || x >= x1 || x % st != 0) continue;
                if (code == kCodeOutside) put(x, y, 1.0f, kShadowOutside);
                else if (code == kCodeOpen) put(x, y, 1.0f, kShadowOpen);
                else put(x, y, std::clamp(lo + static_cast<float>(code) * scale, 0.0f, 1.0f), kShadowDepth);
            }
        }
    }
    for (uint8_t k : out.kind) ++out.counts[k];
    out.depth_min = any ? lo_all : 0.0f;
    out.depth_max = any ? hi_all : 0.0f;
    return out;
}

std::vector<uint8_t> map_shadow_rgba(const MapShadowImage& image) {
    std::vector<uint8_t> rgba;
    if (!image.ok() || image.width <= 0 || image.height <= 0) return rgba;
    const size_t n = static_cast<size_t>(image.width) * image.height;
    if (image.depth.size() < n || image.kind.size() < n) return rgba;
    rgba.resize(n * 4);
    const float span = image.depth_max - image.depth_min;
    const float k = span > 0.0f ? 255.0f / span : 0.0f;
    for (size_t i = 0; i < n; ++i) {
        uint8_t* p = &rgba[i * 4];
        if (image.kind[i] != kShadowDepth) {
            p[0] = p[1] = p[2] = 255;
            p[3] = 0;
            continue;
        }
        const float g = std::clamp((image.depth[i] - image.depth_min) * k, 0.0f, 255.0f);
        p[0] = p[1] = p[2] = static_cast<uint8_t>(g + 0.5f);
        p[3] = 255;
    }
    return rgba;
}

uint32_t map_shadow_owner(uint32_t shadow_file_id) {
    const Owner* end = std::end(kOwners);
    const Owner* it = std::lower_bound(std::begin(kOwners), end, shadow_file_id,
                                       [](const Owner& o, uint32_t id) { return o.shadow < id; });
    return it != end && it->shadow == shadow_file_id ? it->map : 0;
}

} // namespace castlemist::format
