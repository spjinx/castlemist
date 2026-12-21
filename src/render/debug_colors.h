#pragma once
/// @file
/// @brief The model viewer's "colour by" debug view: one flat colour per submesh,
///        material or UV island (castlemist/render/model_renderer.h, set_color_by).
///
/// ArenaNet's engine has a false-colour view like this; it shows at a glance where
/// one mesh, material or UV chart ends and the next begins, which is where seams
/// hide (the worm's mirrored normal map, MODL 24471, was one).
///
/// debug_color() turns an index into a colour from a hash of it alone, so the same
/// submesh, material or island always gets the same colour, in every view and on
/// every load, and neighbouring indices get far-apart hues. uv_islands() labels each
/// triangle of a triangle list with its UV island.
///
/// Pure (no Direct3D): tests/test_render_debug_colors.cpp checks both.
///
/// @warning Not a public header -- internal to `src/render/`.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <unordered_map>
#include <vector>

namespace castlemist::render::debug_colors {

/// An RGB colour, 0..255 a channel.
struct Rgb {
    uint8_t r = 0, g = 0, b = 0;
};

/// Fibonacci hashing: the fractional part of @p index times the golden ratio, in
/// [0, 1). Consecutive indices land far apart, and the values of any first n
/// indices spread evenly over the interval (no two of them closer than about 1/n).
inline double golden_hash(uint32_t index) {
    constexpr double kGolden = 0.6180339887498949;
    const double step = static_cast<double>(index) * kGolden;   // in double: float loses it past a few thousand
    return step - std::floor(step);
}

/// HSV (each 0..1) to 8-bit RGB.
inline Rgb hsv_to_rgb(float h, float s, float v) {
    h = h - std::floor(h);
    const float h6 = h * 6.0f;
    const int sector = static_cast<int>(h6) % 6;
    const float f = h6 - std::floor(h6);
    const float p = v * (1.0f - s), q = v * (1.0f - s * f), t = v * (1.0f - s * (1.0f - f));
    float r = v, g = t, b = p;
    switch (sector) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
    }
    auto byte = [](float c) { return static_cast<uint8_t>(std::lround(std::clamp(c, 0.0f, 1.0f) * 255.0f)); };
    return {byte(r), byte(g), byte(b)};
}

/// The colour of index @p index. Its hue is golden_hash(index), so neighbouring
/// indices get far-apart hues. The indices whose hues do come close are the ones a
/// Fibonacci number apart (13, 21, 34, ...), and none of those is a multiple of four,
/// so the index modulo four picks one of four saturation/value bands and such a pair
/// differs in brightness or saturation instead. The bands were picked by search for
/// the largest smallest difference over the first 64 indices (tests/test_render_debug_colors.cpp).
/// Value stays at 0.78 or more, so no colour reads as the viewer's dark background.
inline Rgb debug_color(uint32_t index) {
    static constexpr float kSat[4] = {1.00f, 1.00f, 0.70f, 0.80f};
    static constexpr float kVal[4] = {0.78f, 1.00f, 0.85f, 1.00f};
    const float hue = 0.07f + static_cast<float>(golden_hash(index));   // index 0: a warm orange
    const uint32_t band = index % 4u;
    return hsv_to_rgb(hue, kSat[band], kVal[band]);
}

/// debug_color() packed as 0xAABBGGRR (alpha 0xFF), the layout the island shader unpacks.
inline uint32_t debug_color_packed(uint32_t index) {
    const Rgb c = debug_color(index);
    return 0xFF000000u | (uint32_t(c.b) << 16) | (uint32_t(c.g) << 8) | uint32_t(c.r);
}

/// One corner as uv_islands() reads it: its position and its UV.
struct Corner {
    float px = 0, py = 0, pz = 0;
    float u = 0, v = 0;
};

/// One UV island of a triangle range.
struct Island {
    uint32_t first_triangle = 0;   ///< its lowest triangle, relative to the range
    uint32_t triangles = 0;
    bool clockwise = false;        ///< its UVs wind clockwise (a negative UV area): one side of a mirror
};

/// The UV islands of a range.
struct Islands {
    std::vector<uint32_t> of_triangle;   ///< per triangle: its island, an index into `islands`
    std::vector<Island> islands;         ///< in order of their first triangle
};

/// Labels each triangle of @p indices (a triangle list into @p corners; a trailing
/// partial triangle is ignored) with its UV island.
///
/// Two triangles are in one island when they share an edge whose two ends have the
/// same position and the same UV on both sides, and their UVs wind the same way. The
/// first rule welds the split vertices a mesh carries for its normals or tangents
/// (same position, same UV) but not a UV seam (same position, another UV). The second
/// keeps a mirrored half apart from the half it mirrors: at a mirror line the corners
/// agree in position and UV, but the UVs of one side wind clockwise and the other's
/// anticlockwise -- the seam a tangent-space normal map has to handle. It also keeps a
/// double-sided mesh's reversed copy of a triangle out of its front's island.
///
/// Islands are numbered by their first triangle, so the labelling depends only on
/// the range.
inline Islands uv_islands(const std::vector<Corner>& corners, const uint32_t* indices, size_t index_count) {
    Islands out;
    const size_t tris = index_count / 3;
    out.of_triangle.assign(tris, 0);
    if (tris == 0) return out;

    // Weld corners by exact position and UV bits (-0 and +0 taken as one).
    auto bits = [](float f) {
        if (f == 0.0f) f = 0.0f;
        uint32_t b;
        std::memcpy(&b, &f, sizeof b);
        return b;
    };
    struct Key {
        uint32_t b[5];
        bool operator==(const Key& o) const { return std::memcmp(b, o.b, sizeof b) == 0; }
    };
    struct KeyHash {
        size_t operator()(const Key& k) const {
            uint64_t h = 1469598103934665603ull;
            for (uint32_t x : k.b) h = (h ^ x) * 1099511628211ull;
            return static_cast<size_t>(h);
        }
    };
    std::unordered_map<Key, uint32_t, KeyHash> weld;
    std::unordered_map<uint32_t, uint32_t> welded_of;   // corner index -> welded id
    auto welded = [&](uint32_t i) -> uint32_t {
        if (auto it = welded_of.find(i); it != welded_of.end()) return it->second;
        Corner c = i < corners.size() ? corners[i] : Corner{};
        const Key k{{bits(c.px), bits(c.py), bits(c.pz), bits(c.u), bits(c.v)}};
        const uint32_t id = weld.emplace(k, static_cast<uint32_t>(weld.size())).first->second;
        welded_of.emplace(i, id);
        return id;
    };

    // UV winding of each triangle: the sign of its UV area (a zero area counts as positive).
    std::vector<bool> flipped(tris, false);
    for (size_t t = 0; t < tris; ++t) {
        const uint32_t* tri = indices + t * 3;
        auto uv = [&](uint32_t i) { return i < corners.size() ? corners[i] : Corner{}; };
        const Corner a = uv(tri[0]), b = uv(tri[1]), c = uv(tri[2]);
        const double area = (double(b.u) - a.u) * (double(c.v) - a.v) - (double(c.u) - a.u) * (double(b.v) - a.v);
        flipped[t] = area < 0.0;
    }

    // Union-find over triangles, joined across shared welded edges of the same winding.
    std::vector<uint32_t> parent(tris);
    std::iota(parent.begin(), parent.end(), 0u);
    auto find = [&](uint32_t x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };
    auto unite = [&](uint32_t a, uint32_t b) {
        a = find(a);
        b = find(b);
        if (a != b) parent[std::max(a, b)] = std::min(a, b);
    };
    // Edge (unordered welded pair) + winding -> the first triangle seen on it.
    std::unordered_map<uint64_t, uint32_t> edge_owner[2];
    for (size_t t = 0; t < tris; ++t) {
        const uint32_t* tri = indices + t * 3;
        const uint32_t w[3] = {welded(tri[0]), welded(tri[1]), welded(tri[2])};
        auto& owners = edge_owner[flipped[t] ? 1 : 0];
        for (int e = 0; e < 3; ++e) {
            const uint32_t a = w[e], b = w[(e + 1) % 3];
            if (a == b) continue;   // a degenerate edge joins nothing
            const uint64_t key = (uint64_t(std::min(a, b)) << 32) | std::max(a, b);
            auto [it, fresh] = owners.emplace(key, static_cast<uint32_t>(t));
            if (!fresh) unite(it->second, static_cast<uint32_t>(t));
        }
    }

    // Number the islands by their first triangle.
    std::unordered_map<uint32_t, uint32_t> island_of_root;
    for (size_t t = 0; t < tris; ++t) {
        const uint32_t root = find(static_cast<uint32_t>(t));
        auto [it, fresh] = island_of_root.emplace(root, static_cast<uint32_t>(out.islands.size()));
        if (fresh) out.islands.push_back({static_cast<uint32_t>(t), 0, flipped[t]});
        out.of_triangle[t] = it->second;
        ++out.islands[it->second].triangles;
    }
    return out;
}

} // namespace castlemist::render::debug_colors
