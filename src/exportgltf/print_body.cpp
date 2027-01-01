/// @file
/// @brief One closed body out of a model's open triangles (make_print).
///
/// All of it happens in a sparse grid of voxels (print_internal.h):
///   1. How far each voxel near a triangle is from the nearest one.
///   2. The outside: what a walk from the edge of the grid reaches without coming nearer than
///      kSeal to a triangle. So gaps up to twice kSeal are shut. Behind the skin of a body the
///      walk does not go even through a big hole (an open neck, a statue without a floor): the
///      winding number (Jacobson et al. 2013, Barill et al. 2018) says what is behind it. Only
///      triangles the game draws from one side count there: a cape has no inside.
///   3. A voxel is outside when it lies in an empty ball round a voxel of that walk. The
///      distance with that sign is the body as it is: thick parts keep their exact surface,
///      sheets have no thickness yet.
///   4. From points all over the triangles, how thick the body is there; where that is less than
///      the wall asked for, the triangle is grown by half of what is missing. Thin spots still left
///      then get a ball as wide as the wall.
///   5. The stand, the loose pieces, and what is hollow is filled.
///   6. The surface (print_surface.cpp), in millimetres, measured by check_print().
///
/// See-through and glowing parts go the same way: what their picture shows is cut out as a sheet, which
/// gets thicker where the picture shows more. For a file of their own they are made by themselves,
/// in the same grid, and then cut back to the gap from the finished first body.

#include <chrono>
#include <cstdio>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <stdexcept>

#include "print_internal.h"

namespace castlemist::exportgltf {
namespace {

using namespace print;

constexpr float kSeal = 1.75f;     // voxels: a gap up to twice this is shut
constexpr float kBand = 3.5f;      // how far from a triangle distances are known
constexpr float kMostVoxels = 1500;   // along the longest side
constexpr float kRise = 0.5f;      // walls: how far the picture of a see-through or glowing part stands out, to each side
constexpr float kTip = 0.75f;      // walls: what sticks out less than this from a full one is a tip
constexpr double kLeastWall = 2.2;    // voxels: a thinner wall would get holes

// ------------------------------------------------------------------- triangles --

/// A triangle in voxels, and how far the body reaches beyond it at each corner.
struct Piece {
    V3 p[3];
    float grow[3] = {0, 0, 0};   ///< before thicken(): how much its picture shows there, 0..1
    PrintKind kind = PrintKind::Body;
};

/// Barycentric weights of the point of the triangle nearest to @p p (Ericson, Real-Time Collision Detection 5.1.5).
V3 nearest_weights(V3 p, V3 a, V3 b, V3 c) {
    const V3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return {1, 0, 0};
    const V3 bp = p - b;
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return {0, 1, 0};
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        const float v = d1 - d3 > 0 ? d1 / (d1 - d3) : 0;
        return {1 - v, v, 0};
    }
    const V3 cp = p - c;
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return {0, 0, 1};
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        const float w = d2 - d6 > 0 ? d2 / (d2 - d6) : 0;
        return {1 - w, 0, w};
    }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) {
        const float w = (d4 - d3) + (d5 - d6) > 0 ? (d4 - d3) / ((d4 - d3) + (d5 - d6)) : 0;
        return {0, 1 - w, w};
    }
    const float sum = va + vb + vc;
    if (!(sum > 0)) return {1, 0, 0};
    return {va / sum, vb / sum, vc / sum};
}

/// How splat() draws.
struct Splat {
    float band = kBand;
    bool grown = false;                       ///< take the pieces' growth into account
    bool only_there = false;                  ///< no new blocks
    std::vector<uint8_t>* kind = nullptr;     ///< notes the kind of the piece whose distance counts
};
/// field = min(field, distance to the piece - its growth), up to the band beyond the growth. A
/// block no piece came near before is made, with kBand times its far sign in it.
void splat(Grid& grid, const std::vector<Piece>& pieces, const Splat& how, std::vector<float>& field, const Crew& crew) {
    const float band = how.band;
    const size_t cells = grid.index.size();
    std::vector<std::atomic<uint32_t>> count(cells + 1);
    const auto each_block = [&](const Piece& q, const auto& fn) {
        const float reach = band + (how.grown ? std::max({q.grow[0], q.grow[1], q.grow[2]}) : 0.0f);
        const V3 lo{std::min({q.p[0].x, q.p[1].x, q.p[2].x}), std::min({q.p[0].y, q.p[1].y, q.p[2].y}), std::min({q.p[0].z, q.p[1].z, q.p[2].z})};
        const V3 hi{std::max({q.p[0].x, q.p[1].x, q.p[2].x}), std::max({q.p[0].y, q.p[1].y, q.p[2].y}), std::max({q.p[0].z, q.p[1].z, q.p[2].z})};
        int from[3], to[3];
        for (int k = 0; k < 3; ++k) {
            from[k] = std::max(0, static_cast<int>(std::floor((lo[k] - reach) / kB)));
            to[k] = std::min(grid.blocks[static_cast<size_t>(k)] - 1, static_cast<int>(std::floor((hi[k] + reach) / kB)));
        }
        const V3 n = cross(q.p[1] - q.p[0], q.p[2] - q.p[0]);
        const float len = length(n), half = (kB - 1) * 0.5f;
        for (int z = from[2]; z <= to[2]; ++z)
            for (int y = from[1]; y <= to[1]; ++y)
                for (int x = from[0]; x <= to[0]; ++x) {
                    if (how.only_there && grid.index[grid.cell(x, y, z)] < 0) continue;
                    const V3 middle{static_cast<float>(x * kB) + half, static_cast<float>(y * kB) + half, static_cast<float>(z * kB) + half};
                    if (std::abs(dot(n, middle - q.p[0])) > (reach + (std::abs(n.x) + std::abs(n.y) + std::abs(n.z)) / std::max(len, 1e-20f) * half) * len) continue;
                    fn(grid.cell(x, y, z), reach);
                }
    };
    crew.run(pieces.size(), 512, [&](size_t first, size_t last) {
        for (size_t i = first; i < last; ++i)
            each_block(pieces[i], [&](size_t c, float) { count[c].fetch_add(1, std::memory_order_relaxed); });
    });
    std::vector<uint32_t> touched;
    std::vector<uint64_t> start{0};
    for (size_t c = 0; c < cells; ++c) {
        const uint32_t n = count[c].load(std::memory_order_relaxed);
        if (!n) continue;
        const size_t had = grid.at.size();
        const auto w = grid.where(c);
        grid.add(w[0], w[1], w[2]);
        if (grid.at.size() != had) field.resize(grid.at.size() * kBlock, kBand * static_cast<float>(grid.far[c]));
        count[c].store(static_cast<uint32_t>(touched.size()), std::memory_order_relaxed);   // from now on: which one it is
        touched.push_back(static_cast<uint32_t>(c));
        start.push_back(start.back() + n);
    }
    std::vector<uint32_t> list(start.back());
    {
        std::vector<std::atomic<uint32_t>> at(touched.size());
        crew.run(pieces.size(), 512, [&](size_t first, size_t last) {
            for (size_t i = first; i < last; ++i)
                each_block(pieces[i], [&](size_t c, float) {
                    const uint32_t t = count[c].load(std::memory_order_relaxed);
                    list[start[t] + at[t].fetch_add(1, std::memory_order_relaxed)] = static_cast<uint32_t>(i);
                });
        });
    }
    if (how.kind) how.kind->resize(field.size(), 0);
    crew.run(touched.size(), 16, [&](size_t first, size_t last) {
        for (size_t t = first; t < last; ++t) {
            const auto w = grid.where(touched[t]);
            float* const out = &field[static_cast<size_t>(grid.index[touched[t]]) * kBlock];
            uint8_t* const kind = how.kind ? &(*how.kind)[static_cast<size_t>(grid.index[touched[t]]) * kBlock] : nullptr;
            const int o[3] = {w[0] * kB, w[1] * kB, w[2] * kB};
            for (uint64_t i = start[t]; i < start[t + 1]; ++i) {
                const Piece& q = pieces[list[i]];
                const float grow[3] = {how.grown ? q.grow[0] : 0, how.grown ? q.grow[1] : 0, how.grown ? q.grow[2] : 0};
                const float reach = band + std::max({grow[0], grow[1], grow[2]});
                const V3 n = cross(q.p[1] - q.p[0], q.p[2] - q.p[0]);
                const float plane = length(n) * reach;
                int from[3], to[3];
                for (int k = 0; k < 3; ++k) {
                    const float lo = std::min({q.p[0][k], q.p[1][k], q.p[2][k]}) - reach, hi = std::max({q.p[0][k], q.p[1][k], q.p[2][k]}) + reach;
                    from[k] = std::max(0, static_cast<int>(std::ceil(lo)) - o[k]);
                    to[k] = std::min(kB - 1, static_cast<int>(std::floor(hi)) - o[k]);
                }
                for (int z = from[2]; z <= to[2]; ++z)
                    for (int y = from[1]; y <= to[1]; ++y)
                        for (int x = from[0]; x <= to[0]; ++x) {
                            const V3 p{static_cast<float>(o[0] + x), static_cast<float>(o[1] + y), static_cast<float>(o[2] + z)};
                            if (std::abs(dot(n, p - q.p[0])) > plane) continue;
                            const V3 b = nearest_weights(p, q.p[0], q.p[1], q.p[2]);
                            const V3 at = q.p[0] * b.x + q.p[1] * b.y + q.p[2] * b.z;
                            const float d = length(p - at);
                            if (d > reach) continue;
                            const int v = x + kB * (y + kB * z);
                            const float f = d - (grow[0] * b.x + grow[1] * b.y + grow[2] * b.z);
                            if (f >= out[v]) continue;
                            out[v] = f;
                            if (kind) kind[v] = static_cast<uint8_t>(q.kind);
                        }
            }
        }
    });
}

// ---------------------------------------------------------------- cut-out textures --

/// A mask and its smaller copies: how much of a texel is there, 0..255.
struct MaskLevels {
    std::vector<PrintSoup::Mask> level;
    explicit MaskLevels(const PrintSoup::Mask& m) {
        level.push_back(m);
        while (level.back().width > 1 || level.back().height > 1) {
            const PrintSoup::Mask& a = level.back();
            PrintSoup::Mask b;
            b.width = std::max(1, a.width / 2), b.height = std::max(1, a.height / 2);
            b.cover.resize(static_cast<size_t>(b.width) * static_cast<size_t>(b.height));
            for (int y = 0; y < b.height; ++y)
                for (int x = 0; x < b.width; ++x) {
                    int sum = 0;
                    for (int k = 0; k < 4; ++k) {
                        const int sx = std::min(a.width - 1, 2 * x + (k & 1)), sy = std::min(a.height - 1, 2 * y + (k >> 1));
                        sum += a.cover[static_cast<size_t>(sy) * static_cast<size_t>(a.width) + static_cast<size_t>(sx)];
                    }
                    b.cover[static_cast<size_t>(y) * static_cast<size_t>(b.width) + static_cast<size_t>(x)] = static_cast<uint8_t>((sum + 2) / 4);
                }
            level.push_back(std::move(b));
        }
    }
    float at(size_t l, float u, float v, const Tile& tile) const { return picture_at(level[std::min(l, level.size() - 1)], u, v, tile); }
};

/// The parts of the triangle its texture leaves: where it shows @p from or more.
void cut(const V3 (&p)[3], const std::array<std::array<float, 2>, 3>& uv, const MaskLevels& mask, int from, PrintKind kind, std::vector<Piece>& out) {
    const float longest = std::max({length(p[1] - p[0]), length(p[2] - p[1]), length(p[0] - p[2])});
    if (!std::isfinite(uv[0][0] + uv[0][1] + uv[1][0] + uv[1][1] + uv[2][0] + uv[2][1])) return out.push_back({{p[0], p[1], p[2]}, {}, kind});
    const PrintSoup::Mask& picture = mask.level[0];
    const bool soft = picture.soft();
    // Points a voxel apart, and in squares of four by four of them as few triangles as show the same.
    const int fine = std::clamp(static_cast<int>(std::ceil(longest)), 1, 1024), square = fine > 2 ? 4 : fine, n = (fine + square - 1) / square * square;
    // About how many texels lie in a voxel: the copy to read is the one with one.
    const float area = length(cross(p[1] - p[0], p[2] - p[0]));
    const float texels = std::abs((uv[1][0] - uv[0][0]) * (uv[2][1] - uv[0][1]) - (uv[2][0] - uv[0][0]) * (uv[1][1] - uv[0][1])) *
                         static_cast<float>(mask.level[0].width) * static_cast<float>(mask.level[0].height);
    const size_t level = area > 0 && texels > area ? static_cast<size_t>(0.5f * std::log2(texels / area)) : 0;

    const Tile tile = tile_of(uv);
    struct Corner { V3 p; float there, much; };
    const auto corner = [&](V3 at, float u, float v) {
        const float value = mask.at(level, u, v, tile);
        const float much = soft ? (value - static_cast<float>(picture.low)) / static_cast<float>(picture.full - picture.low) : 0.0f;
        return Corner{at, value - static_cast<float>(from), std::clamp(much, 0.0f, 1.0f)};
    };
    std::array<std::vector<Corner>, 5> rows;
    const auto fill = [&](int j, std::vector<Corner>& r) {   // j steps from corner 0 towards the side 1-2
        r.clear();
        for (int i = 0; i <= j; ++i) {
            const float a = 1 - static_cast<float>(j) / static_cast<float>(n), c = static_cast<float>(i) / static_cast<float>(n), b = 1 - a - c;
            r.push_back(corner(p[0] * a + p[1] * b + p[2] * c, uv[0][0] * a + uv[1][0] * b + uv[2][0] * c, uv[0][1] * a + uv[1][1] * b + uv[2][1] * c));
        }
    };
    const size_t had = out.size();
    bool whole = true;
    const auto put = [&](const Corner& a, const Corner& b, const Corner& c) { out.push_back({{a.p, b.p, c.p}, {a.much, b.much, c.much}, kind}); };
    const auto part = [&](const Corner& a, const Corner& b, const Corner& c) {
        const Corner* k[3] = {&a, &b, &c};
        const int there = (a.there >= 0) + (b.there >= 0) + (c.there >= 0);
        if (there == 3) return put(a, b, c);
        whole = false;
        if (there == 0) return;
        int odd = 0;   // the corner that is alone
        while ((k[odd]->there >= 0) != (there == 1)) ++odd;
        const Corner &o = *k[odd], &q = *k[(odd + 1) % 3], &s = *k[(odd + 2) % 3];
        const auto edge = [&](const Corner& to) {
            const float f = o.there / (o.there - to.there);
            return Corner{o.p + (to.p - o.p) * f, 0, o.much + (to.much - o.much) * f};
        };
        const Corner oq = edge(q), os = edge(s);
        if (there == 1) return put(o, oq, os);
        put(oq, q, s);
        put(oq, s, os);
    };
    // The triangle of @p size steps with its point at row j, step i, and one the other way up below it.
    const std::function<void(int, int, int, bool)> split = [&](int j, int i, int size, bool up) {
        const auto at = [&](int down, int along) -> const Corner& { return rows[static_cast<size_t>((j + down) % 5)][static_cast<size_t>(i + along)]; };
        const Corner &a = at(0, 0), &b = up ? at(size, 0) : at(size, size), &c = up ? at(size, size) : at(0, size);
        if (size == 1) return part(a, b, c);
        int there = 0, all = 0;
        bool even = true;
        for (int y = 0; y <= size; ++y)
            for (int x = up ? 0 : y; x <= (up ? y : size); ++x) {
                const Corner& q = at(y, x);
                const float down = static_cast<float>(y) / static_cast<float>(size), along = static_cast<float>(x) / static_cast<float>(size);
                const float flat = up ? a.much + (b.much - a.much) * down + (c.much - b.much) * along : a.much + (c.much - a.much) * along + (b.much - c.much) * down;
                there += q.there >= 0, ++all;
                even = even && std::abs(q.much - flat) < 0.06f;
            }
        if (there == 0) {
            whole = false;
            return;
        }
        if (there == all && even) return put(a, b, c);
        const int h = size / 2;
        split(j, i, h, up);
        split(j + h, i + h, h, up);
        split(up ? j + h : j, up ? i : i + h, h, up);
        split(up ? j + h : j, up ? i : i + h, h, !up);
    };
    fill(0, rows[0]);
    for (int j = 0; j < n; j += square) {
        for (int k = 1; k <= square; ++k) fill(j + k, rows[static_cast<size_t>((j + k) % 5)]);
        for (int i = 0; i <= j; i += square) {
            split(j, i, square, true);
            if (i < j) split(j, i, square, false);
        }
    }
    if (whole && !soft) {
        out.resize(had);
        out.push_back({{p[0], p[1], p[2]}, {}, kind});
    }
}

// ------------------------------------------------------------------ winding number --

/// How often the triangles go round a point: about 1 inside a body whose triangles face out, also
/// when it has holes. Far groups of triangles count as one (Barill et al. 2018, first order).
class Winding {
public:
    explicit Winding(std::vector<std::array<V3, 3>> triangles) : tri_(std::move(triangles)) {
        if (tri_.empty()) return;
        node_.reserve(tri_.size() / 2 + 8);
        build(0, tri_.size());
    }
    bool empty() const { return tri_.empty(); }
    float at(V3 p) const {
        if (tri_.empty()) return 0;
        double sum = 0;
        uint32_t stack[96];
        int n = 0;
        stack[n++] = 0;
        while (n) {
            const Node& k = node_[stack[--n]];
            const V3 d = k.centre - p;
            const float dd = dot(d, d);
            if (dd > 6.25f * k.radius * k.radius) {
                sum += static_cast<double>(dot(k.area, d)) / (static_cast<double>(dd) * std::sqrt(static_cast<double>(dd)));
            } else if (k.count) {
                for (uint32_t i = k.first; i < k.first + k.count; ++i) sum += angle(p, tri_[i]);
            } else {
                stack[n++] = k.first;
                stack[n++] = k.second;
            }
        }
        return static_cast<float>(sum / (4 * 3.14159265358979323846));
    }

private:
    struct Node {
        V3 centre, area;
        float radius = 0;
        uint32_t first = 0, second = 0, count = 0;   ///< a leaf's triangles, or two nodes
    };
    static double angle(V3 p, const std::array<V3, 3>& t) {   // van Oosterom and Strackee 1983
        const V3 a = t[0] - p, b = t[1] - p, c = t[2] - p;
        const double la = length(a), lb = length(b), lc = length(c);
        const double under = la * lb * lc + dot(a, b) * lc + dot(b, c) * la + dot(c, a) * lb;
        return 2 * std::atan2(static_cast<double>(dot(a, cross(b, c))), under);
    }
    uint32_t build(size_t first, size_t last) {
        const auto me = static_cast<uint32_t>(node_.size());
        node_.emplace_back();
        V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f}, sum, area;
        float weight = 0;
        for (size_t i = first; i < last; ++i) {
            const auto& t = tri_[i];
            const V3 n = cross(t[1] - t[0], t[2] - t[0]) * 0.5f, m = (t[0] + t[1] + t[2]) * (1.0f / 3);
            const float a = length(n);
            area = area + n, sum = sum + m * a, weight += a;
            lo = {std::min(lo.x, m.x), std::min(lo.y, m.y), std::min(lo.z, m.z)};
            hi = {std::max(hi.x, m.x), std::max(hi.y, m.y), std::max(hi.z, m.z)};
        }
        const V3 centre = weight > 0 ? sum * (1 / weight) : (lo + hi) * 0.5f;
        float radius = 0;
        for (size_t i = first; i < last; ++i)
            for (const V3 v : tri_[i]) radius = std::max(radius, length(v - centre));
        node_[me].centre = centre, node_[me].area = area, node_[me].radius = radius;
        if (last - first <= 6) {
            node_[me].first = static_cast<uint32_t>(first), node_[me].count = static_cast<uint32_t>(last - first);
            return me;
        }
        const V3 size = hi - lo;
        const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
        const size_t mid = (first + last) / 2;
        const auto key = [axis](const std::array<V3, 3>& t) { return t[0][axis] + t[1][axis] + t[2][axis]; };
        std::nth_element(tri_.begin() + static_cast<std::ptrdiff_t>(first), tri_.begin() + static_cast<std::ptrdiff_t>(mid),
                         tri_.begin() + static_cast<std::ptrdiff_t>(last), [&](const auto& a, const auto& b) { return key(a) < key(b); });
        const uint32_t l = build(first, mid), r = build(mid, last);
        node_[me].first = l, node_[me].second = r;
        return me;
    }
    std::vector<std::array<V3, 3>> tri_;
    std::vector<Node> node_;
};

// ------------------------------------------------------------------------- the body --

enum State : uint8_t { kWall, kFree, kBehind, kReached };

/// A finished body that another one must not touch.
struct Finished {
    Grid grid;                          ///< its blocks
    std::vector<uint64_t> inside;       ///< 8 a block: a bit a voxel
    std::vector<Piece> surface;
    float gap = 0;                      ///< voxels

    bool holds(size_t cell, size_t voxel) const {
        const int32_t b = grid.index[cell];
        return b < 0 ? grid.far[cell] < 0 : (inside[static_cast<size_t>(b) * 8 + (voxel >> 6)] >> (voxel & 63) & 1) != 0;
    }
    bool empty(size_t cell) const {
        const int32_t b = grid.index[cell];
        if (b < 0) return grid.far[cell] > 0;
        for (size_t k = 0; k < 8; ++k)
            if (inside[static_cast<size_t>(b) * 8 + k]) return false;
        return true;
    }
};

struct Maker {
    const PrintSoup& soup;
    const PrintOptions& opt;
    core::JobProgress* job;
    Crew crew;
    PrintResult& out;

    double unit = 1;          ///< millimetres a voxel
    float wall = 1;           ///< in voxels
    V3 middle;                ///< of the model, in its own units
    double scale = 1;         ///< voxels a model unit
    V3 origin;                ///< where the model's middle at its lowest point is, in voxels
    Grid grid;
    std::vector<float> phi;   ///< distance to the body's surface, below zero inside
    std::vector<uint8_t> state;       ///< per voxel
    std::vector<uint8_t> far_state;   ///< per block of the box, for those without voxels
    std::vector<uint8_t> kind;        ///< per voxel: the PrintKind of what is nearest. Empty: all Body
    std::vector<int> cuts;            ///< per triangle of the soup: from which level up it is there, -1 = not in this body
    const Finished* beside = nullptr; ///< the body this one is made for
    std::vector<float> away;          ///< per voxel with `beside`: how far from it, below zero inside
    std::vector<Piece> pieces;        ///< all triangles, cut
    std::vector<std::array<V3, 3>> skins;

    void step(const char* text) {
        crew.check();
        if (job) job->next(text);
    }
    void count(size_t done, size_t total) {
        if (job) job->count(done, total, "%");
    }
    void weigh() {
        const size_t now = grid.index.capacity() * 5 + (phi.capacity() + away.capacity()) * sizeof(float) + state.capacity() + kind.capacity() +
                           pieces.capacity() * sizeof(Piece) + extra + kept;
        out.peak_bytes = std::max(out.peak_bytes, now);
    }
    size_t extra = 0, kept = 0;

    float at(int x, int y, int z) const { return at(x, y, z, phi); }
    float at(int x, int y, int z, const std::vector<float>& field) const {
        const int bx = x >> 3, by = y >> 3, bz = z >> 3;
        if (!grid.holds(bx, by, bz)) return kBand;
        const size_t c = grid.cell(bx, by, bz);
        const int32_t i = grid.index[c];
        return i < 0 ? kBand * static_cast<float>(grid.far[c]) : field[static_cast<size_t>(i) * kBlock + static_cast<size_t>(Grid::in_block(x, y, z))];
    }
    float sample(V3 p) const { return sample(p, phi); }
    float sample(V3 p, const std::vector<float>& field) const {
        const float fx = std::floor(p.x), fy = std::floor(p.y), fz = std::floor(p.z);
        const int x = static_cast<int>(fx), y = static_cast<int>(fy), z = static_cast<int>(fz);
        const float u = p.x - fx, v = p.y - fy, w = p.z - fz;
        float c[8];
        if ((x & 7) < 7 && (y & 7) < 7 && (z & 7) < 7) {
            if (!grid.holds(x >> 3, y >> 3, z >> 3)) return kBand;
            const size_t cell = grid.cell(x >> 3, y >> 3, z >> 3);
            const int32_t i = grid.index[cell];
            if (i < 0) return kBand * static_cast<float>(grid.far[cell]);
            const float* f = &field[static_cast<size_t>(i) * kBlock + static_cast<size_t>(Grid::in_block(x, y, z))];
            for (int k = 0; k < 8; ++k) c[k] = f[(k & 1) + kB * (k >> 1 & 1) + kB * kB * (k >> 2)];
        } else {
            for (int k = 0; k < 8; ++k) c[k] = at(x + (k & 1), y + (k >> 1 & 1), z + (k >> 2), field);
        }
        const float a = (c[0] * (1 - u) + c[1] * u) * (1 - v) + (c[2] * (1 - u) + c[3] * u) * v;
        const float b = (c[4] * (1 - u) + c[5] * u) * (1 - v) + (c[6] * (1 - u) + c[7] * u) * v;
        return a * (1 - w) + b * w;
    }

    V3 place(const std::array<float, 3>& p) const {
        return {static_cast<float>((p[0] - middle.x) * scale) + origin.x, static_cast<float>((p[1] - middle.y) * scale) + origin.y,
                static_cast<float>((p[2] - middle.z) * scale) + origin.z};
    }

    void run(const Bounds& box);
    std::vector<int> cuts_of(bool main) const;
    Mesh body(const std::string& what);
    void colour(PrintMesh& mesh, const Mesh& in_voxels, PrintKind other) const;
    void triangles();
    void beside_it(float band);
    void trim();
    Finished finished(const Mesh& mesh);
    void closed();
    void behind();
    void walk();
    void signs();
    void thicken();
    float thickness(V3 p, V3 n) const;
    float beyond(V3 p, V3 n) const;
    float full_wall_near(V3 p, V3 n) const;
    V3 out_of(V3 p) const;
    void mend();
    void fill_hollows();
    void stand();
    size_t label(std::vector<uint16_t>& of, std::vector<uint64_t>& voxels, std::vector<uint8_t>& far_label);
    void loose(bool first);
    void pin(V3 a, V3 b, float radius);
    void border();
    void measure(const Mesh& mesh);
    float stand_bottom = -1;   ///< voxels; -1 = none
};

void Maker::triangles() {
    std::vector<std::optional<MaskLevels>> masks(soup.masks.size());
    crew.run(masks.size(), 1, [&](size_t first, size_t last) {
        for (size_t i = first; i < last; ++i) masks[i].emplace(soup.masks[i]);
    });
    constexpr size_t kPart = 256;
    std::vector<std::vector<Piece>> parts((soup.triangles.size() + kPart - 1) / kPart);
    crew.run(parts.size(), 1, [&](size_t first, size_t last) {
        for (size_t part = first; part < last; ++part)
            for (size_t i = part * kPart; i < std::min(soup.triangles.size(), (part + 1) * kPart); ++i) {
                const PrintSoup::Triangle& t = soup.triangles[i];
                if (cuts[i] < 0) continue;
                const V3 p[3] = {place(soup.points[t.point[0]]), place(soup.points[t.point[1]]), place(soup.points[t.point[2]])};
                if (t.mask >= 0) cut(p, t.uv, *masks[static_cast<size_t>(t.mask)], cuts[i], t.kind, parts[part]);
                else parts[part].push_back({{p[0], p[1], p[2]}, {}, t.kind});
            }
    });
    size_t n = 0;
    for (const auto& p : parts) n += p.size();
    pieces.reserve(n);
    for (auto& p : parts) pieces.insert(pieces.end(), p.begin(), p.end()), std::vector<Piece>().swap(p);
    skins.clear();
    for (size_t i = 0; i < soup.triangles.size(); ++i)
        if (const PrintSoup::Triangle& t = soup.triangles[i]; cuts[i] >= 0 && t.mask < 0 && !t.both_sides && t.kind == PrintKind::Body)
            skins.push_back({place(soup.points[t.point[0]]), place(soup.points[t.point[1]]), place(soup.points[t.point[2]])});
}

/// Marks the free voxels and blocks that lie behind a skin (kBehind), and gives those near the
/// place where the winding number says "half" a phi that puts the surface there.
void Maker::behind() {
    const Winding wind(std::move(skins));
    if (wind.empty()) return;
    const std::array<int, 3> n{grid.blocks[0] + 1, grid.blocks[1] + 1, grid.blocks[2] + 1};
    const auto corner = [&](int x, int y, int z) {
        return static_cast<size_t>(x) + static_cast<size_t>(n[0]) * (static_cast<size_t>(y) + static_cast<size_t>(n[1]) * static_cast<size_t>(z));
    };
    std::vector<float> at_corner(static_cast<size_t>(n[0]) * static_cast<size_t>(n[1]) * static_cast<size_t>(n[2]));
    crew.run(static_cast<size_t>(n[2]), 1, [&](size_t first, size_t last) {
        for (int z = static_cast<int>(first); z < static_cast<int>(last); ++z)
            for (int y = 0; y < n[1]; ++y)
                for (int x = 0; x < n[0]; ++x)
                    at_corner[corner(x, y, z)] = wind.at({static_cast<float>(x * kB) - 0.5f, static_cast<float>(y * kB) - 0.5f, static_cast<float>(z * kB) - 0.5f});
    });
    const size_t with_walls = grid.at.size();
    for (size_t c = 0; c < grid.index.size(); ++c) {
        if (grid.index[c] >= 0) continue;
        const auto [bx, by, bz] = grid.where(c);
        float lo = 9, hi = -9;
        for (int k = 0; k < 8; ++k) {
            const float w = at_corner[corner(bx + (k & 1), by + (k >> 1 & 1), bz + (k >> 2))];
            lo = std::min(lo, w), hi = std::max(hi, w);
        }
        if (hi < 0.45f) continue;
        if (lo > 0.55f) far_state[c] = kBehind;
        else grid.add(bx, by, bz);   // the surface may pass through
    }
    phi.resize(grid.at.size() * kBlock, kBand);
    state.resize(grid.at.size() * kBlock, kFree);
    crew.run(grid.at.size(), 32, [&](size_t first, size_t last) {
        for (size_t b = first; b < last; ++b) {
            const auto [bx, by, bz] = grid.at[b];
            uint8_t* const s = &state[b * kBlock];
            float* const f = &phi[b * kBlock];
            const auto wind_at = [&](int v) {
                return wind.at({static_cast<float>(bx * kB + (v & 7)), static_cast<float>(by * kB + (v >> 3 & 7)), static_cast<float>(bz * kB + (v >> 6))});
            };
            const auto exact = [&](int v) {
                const float over = 0.5f - wind_at(v);
                if (over < 0) s[v] = kBehind;
                f[v] = std::clamp(over * 20, -kBand, kBand);
                if (over < 0) f[v] = std::min(f[v], -0.01f);
            };
            if (b >= with_walls) {
                for (int v = 0; v < kBlock; ++v) exact(v);
                continue;
            }
            // The number changes slowly within a free part of the block: a few voxels speak for all.
            std::array<uint8_t, kBlock> seen{};
            std::array<int16_t, kBlock> part;
            for (int v0 = 0; v0 < kBlock; ++v0) {
                if (seen[static_cast<size_t>(v0)] || s[v0] != kFree) continue;
                int size = 0;
                part[static_cast<size_t>(size++)] = static_cast<int16_t>(v0);
                seen[static_cast<size_t>(v0)] = 1;
                for (int i = 0; i < size; ++i) {
                    const int v = part[static_cast<size_t>(i)], x = v & 7, y = v >> 3 & 7, z = v >> 6;
                    const auto go = [&](bool ok, int to) {
                        if (!ok || seen[static_cast<size_t>(to)] || s[to] != kFree) return;
                        seen[static_cast<size_t>(to)] = 1;
                        part[static_cast<size_t>(size++)] = static_cast<int16_t>(to);
                    };
                    go(x > 0, v - 1), go(x < 7, v + 1), go(y > 0, v - 8), go(y < 7, v + 8), go(z > 0, v - 64), go(z < 7, v + 64);
                }
                float lo = 9, hi = -9;
                const int tries = std::min(size, 6);
                for (int i = 0; i < tries; ++i) {
                    const float w = wind_at(part[static_cast<size_t>(tries < 2 ? 0 : i * (size - 1) / (tries - 1))]);
                    lo = std::min(lo, w), hi = std::max(hi, w);
                }
                if (hi < 0.4f) continue;
                for (int i = 0; i < size; ++i) {
                    const int v = part[static_cast<size_t>(i)];
                    if (lo > 0.6f) s[v] = kBehind, f[v] = -kBand;
                    else exact(v);
                }
            }
        }
    });
    extra = at_corner.size() * sizeof(float);
    weigh();
    extra = 0;
}

/// Turns every free voxel and block that a walk from the edge of the grid reaches into kReached.
void Maker::walk() {
    struct Stop { int32_t block; int16_t voxel; };   // voxel -1: the whole block, by its cell
    std::vector<Stop> todo;
    const auto reach_block = [&](size_t c) {
        if (far_state[c] != kFree) return;
        far_state[c] = kReached;
        todo.push_back({static_cast<int32_t>(c), -1});
    };
    const auto reach_voxel = [&](int32_t b, int v) {
        uint8_t& s = state[static_cast<size_t>(b) * kBlock + static_cast<size_t>(v)];
        if (s != kFree) return;
        s = kReached;
        todo.push_back({b, static_cast<int16_t>(v)});
    };
    // The outermost blocks never hold a voxel of the model.
    for (size_t c = 0; c < grid.index.size(); ++c) {
        const auto w = grid.where(c);
        bool edge = false;
        for (size_t k = 0; k < 3; ++k) edge = edge || w[k] == 0 || w[k] == grid.blocks[k] - 1;
        if (!edge) continue;
        if (grid.index[c] < 0) reach_block(c);
        else
            for (int v = 0; v < kBlock; ++v) reach_voxel(grid.index[c], v);
    }
    static constexpr int kStep[6][3] = {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
    size_t turns = 0;
    while (!todo.empty()) {
        if ((++turns & 0xfffff) == 0) crew.check();
        const Stop s = todo.back();
        todo.pop_back();
        if (s.voxel < 0) {
            const auto [bx, by, bz] = grid.where(static_cast<size_t>(s.block));
            for (const auto& d : kStep) {
                const int nx = bx + d[0], ny = by + d[1], nz = bz + d[2];
                if (!grid.holds(nx, ny, nz)) continue;
                const size_t c = grid.cell(nx, ny, nz);
                if (grid.index[c] < 0) {
                    reach_block(c);
                    continue;
                }
                for (int i = 0; i < kB; ++i)
                    for (int j = 0; j < kB; ++j) {
                        const int x = d[0] ? (d[0] > 0 ? 0 : 7) : i, y = d[1] ? (d[1] > 0 ? 0 : 7) : d[0] ? i : j, z = d[2] ? (d[2] > 0 ? 0 : 7) : j;
                        reach_voxel(grid.index[c], Grid::in_block(x, y, z));
                    }
            }
            continue;
        }
        const auto [bx, by, bz] = grid.at[static_cast<size_t>(s.block)];
        const int x = s.voxel & 7, y = s.voxel >> 3 & 7, z = s.voxel >> 6;
        for (const auto& d : kStep) {
            const int nx = x + d[0], ny = y + d[1], nz = z + d[2];
            if (((nx | ny | nz) & ~7) == 0) {
                reach_voxel(s.block, nx + kB * (ny + kB * nz));
                continue;
            }
            const int cx = bx + (nx >> 3), cy = by + (ny >> 3), cz = bz + (nz >> 3);
            if (!grid.holds(cx, cy, cz)) continue;
            const size_t c = grid.cell(cx, cy, cz);
            if (grid.index[c] < 0) reach_block(c);
            else reach_voxel(grid.index[c], Grid::in_block(nx, ny, nz));
        }
    }
}

/// phi holds the distance to the nearest triangle: gives it its sign.
void Maker::signs() {
    struct Offset { int x, y, z; float length; };
    std::vector<Offset> offsets;
    constexpr int kPad = 4;
    for (int z = -kPad; z <= kPad; ++z)
        for (int y = -kPad; y <= kPad; ++y)
            for (int x = -kPad; x <= kPad; ++x)
                if (const float l = std::sqrt(static_cast<float>(x * x + y * y + z * z)); l < kBand + 0.1f) offsets.push_back({x, y, z, l});
    std::sort(offsets.begin(), offsets.end(), [](const Offset& a, const Offset& b) { return a.length < b.length; });
    // Only phi of kWall voxels is written, only phi of the others is read.
    crew.run(grid.at.size(), 32, [&](size_t first, size_t last) {
        constexpr int kN = kB + 2 * kPad;
        std::vector<float> ball(static_cast<size_t>(kN * kN * kN));   // the empty ball round a reached voxel, 0 = not reached
        std::vector<float> away(ball.size());                         // how far each is from the nearest triangle
        for (size_t b = first; b < last; ++b) {
            const auto [bx, by, bz] = grid.at[b];
            uint8_t* const s = &state[b * kBlock];
            float* const f = &phi[b * kBlock];
            bool any = false;
            for (int nz = -1; nz <= 1; ++nz)
                for (int ny = -1; ny <= 1; ++ny)
                    for (int nx = -1; nx <= 1; ++nx) {
                        const bool in = grid.holds(bx + nx, by + ny, bz + nz);
                        const size_t c = in ? grid.cell(bx + nx, by + ny, bz + nz) : 0;
                        const int32_t from = in ? grid.index[c] : -1;
                        const bool reached = !in || far_state[c] == kReached;
                        const auto lo = [](int k) { return k < 0 ? -kPad : k == 0 ? 0 : kB; };
                        const auto hi = [](int k) { return k < 0 ? 0 : k == 0 ? kB : kB + kPad; };
                        for (int z = lo(nz); z < hi(nz); ++z)
                            for (int y = lo(ny); y < hi(ny); ++y)
                                for (int x = lo(nx); x < hi(nx); ++x) {
                                    float r = 0, d = kBand;
                                    if (from < 0) r = reached ? kBand : 0;
                                    else {
                                        const size_t v = static_cast<size_t>(from) * kBlock + static_cast<size_t>(Grid::in_block(x, y, z));
                                        d = std::max(std::abs(std::atomic_ref<float>(phi[v]).load(std::memory_order_relaxed)), 1e-3f);   // another thread may be turning its sign
                                        if (state[v] == kReached) r = d;
                                    }
                                    any = any || r > 0;
                                    const auto at = static_cast<size_t>(x + kPad + kN * (y + kPad + kN * (z + kPad)));
                                    ball[at] = r, away[at] = d;
                                }
                    }
            for (int v = 0; v < kBlock; ++v) {
                if (s[v] != kWall) {
                    if (s[v] == kFree) std::atomic_ref<float>(f[v]).store(-kBand, std::memory_order_relaxed);   // shut in
                    continue;
                }
                bool out_ = false;
                if (any) {
                    const int at = (v & 7) + kPad + kN * ((v >> 3 & 7) + kPad + kN * ((v >> 6) + kPad));
                    for (const Offset& o : offsets) {
                        const int q = at + o.x + kN * (o.y + kN * o.z);
                        const float r = ball[static_cast<size_t>(q)];
                        if (r <= 0 || o.length >= r + 0.15f) continue;
                        out_ = o.length < r - 0.02f;
                        if (!out_) {   // right at the surface, which the ball touches: on which side of its plane?
                            const auto d = [&](int step) { return away[static_cast<size_t>(q + step)] - away[static_cast<size_t>(q - step)]; };
                            const V3 g{d(1), d(kN), d(kN * kN)};
                            const float len = length(g);
                            out_ = len > 1 && r * len > g.x * static_cast<float>(o.x) + g.y * static_cast<float>(o.y) + g.z * static_cast<float>(o.z);
                        }
                        if (out_) break;
                    }
                }
                if (!out_) std::atomic_ref<float>(f[v]).store(-std::max(f[v], 1e-3f), std::memory_order_relaxed);
            }
        }
    });
    for (size_t c = 0; c < grid.index.size(); ++c) grid.far[c] = far_state[c] == kReached ? 1 : -1;
}

void Maker::closed() {
    phi.clear();
    kind.clear();
    Splat how;
    if (std::any_of(pieces.begin(), pieces.end(), [](const Piece& p) { return p.kind != PrintKind::Body; })) how.kind = &kind;
    splat(grid, pieces, how, phi, crew);
    state.assign(phi.size(), kFree);
    far_state.assign(grid.index.size(), kFree);
    crew.run(grid.at.size(), 256, [&](size_t first, size_t last) {
        for (size_t v = first * kBlock; v < last * kBlock; ++v) state[v] = phi[v] <= kSeal ? kWall : kFree;
    });
    weigh();
    behind();
    walk();
    signs();
}

/// How thick the body is at a point of its surface, @p n square to it, in voxels, up to a little
/// above the wall: the way straight through.
float Maker::thickness(V3 p, V3 n) const {
    const float enough = wall + 0.5f;
    float best = 0;
    for (const V3 d : {n, n * -1}) {
        float before = 0, s = 0.6f, was = -0.1f;
        for (; s < enough; before = s, s += 0.5f) {
            const float f = sample(p + d * s);
            if (f >= 0) {
                s = before > 0 ? before + (s - before) * was / (was - f) : 0;
                break;
            }
            was = f;
        }
        best = std::max(best, s);
    }
    return std::min(best, enough);
}

/// With a finished body beside it: how far a sheet at @p p must reach so that a whole wall of it is
/// left beyond the gap. A sheet that goes into that body more or less straight needs nothing.
float Maker::beyond(V3 p, V3 n) const {
    const float d = sample(p, away);
    if (d >= beside->gap + wall / 2 || d < -wall) return 0;
    const V3 g{sample(p + V3{1, 0, 0}, away) - sample(p - V3{1, 0, 0}, away), sample(p + V3{0, 1, 0}, away) - sample(p - V3{0, 1, 0}, away),
               sample(p + V3{0, 0, 1}, away) - sample(p - V3{0, 0, 1}, away)};
    const float len = length(g), along = len > 0.1f ? std::abs(dot(g, n)) / len : 1;
    return (beside->gap + wall - d) * std::clamp((along - 0.5f) / 0.3f, 0.0f, 1.0f);
}

void Maker::thicken() {
    constexpr size_t kPart = 512;
    std::vector<std::vector<Piece>> parts((pieces.size() + kPart - 1) / kPart);
    std::vector<std::array<double, 2>> area(parts.size(), {0, 0});
    std::atomic<size_t> done{0};
    crew.run(parts.size(), 1, [&](size_t first, size_t last) {
        std::vector<V3> p;
        std::vector<float> grow;
        for (size_t part = first; part < last; ++part) {
            for (size_t i = part * kPart; i < std::min(pieces.size(), (part + 1) * kPart); ++i) {
                const Piece& q = pieces[i];
                V3 n = cross(q.p[1] - q.p[0], q.p[2] - q.p[0]);
                const float len = length(n);
                if (len < 1e-9f) n = {0, 0, 1};
                else n = n * (1 / len);
                const float longest = std::max({length(q.p[1] - q.p[0]), length(q.p[2] - q.p[1]), length(q.p[0] - q.p[2])});
                const int m = std::clamp(static_cast<int>(std::ceil(longest / 3)), 1, 1024);
                const V3 centre = (q.p[0] + q.p[1] + q.p[2]) * (1.0f / 3);
                // What is missing, and how far such a point of this triangle gets from a full wall.
                float far_off = 0;
                const auto missing_at = [&](V3 at) {
                    const float missing = wall - thickness(at, n);
                    if (missing <= 0.1f) return 0.0f;
                    if (far_off <= kTip * wall) far_off = std::max(far_off, std::min(full_wall_near(at, n), full_wall_near(at, n * -1)));
                    return missing;
                };
                p.clear(), grow.clear();
                const float one = longest < 1.5f ? missing_at(centre) : -1;   // a cut-out's crumbs: one answer does for all of it
                for (int j = 0; j <= m; ++j)
                    for (int k = 0; k <= j; ++k) {
                        const float a = 1 - static_cast<float>(j) / static_cast<float>(m), c = static_cast<float>(k) / static_cast<float>(m);
                        p.push_back(q.p[0] * a + q.p[1] * (1 - a - c) + q.p[2] * c);
                        // Asked a little way in: at an edge of a box there is no way in at all.
                        const V3 in = centre - p.back();
                        grow.push_back(one >= 0 ? one : missing_at(p.back() + in * std::min(1.0f, 1.0f / std::max(length(in), 1e-6f))));
                    }
                // A sharp edge of something thick stays: growth begins when half a wall sticks out and is
                // whole at kTip. The triangle grows as one, so a thorn gets no neck where it leaves the body.
                // A little more than what is missing: rounding edges and corners off takes some away.
                const float limit = std::max(0.0f, 2 * far_off - wall);
                float most = 0;
                size_t at = 0;
                for (int j = 0; j <= m; ++j)
                    for (int k = 0; k <= j; ++k, ++at) {
                        float& g = grow[at];
                        g = std::min(limit, (g + std::min(g, 0.6f)) / 2);
                        if (q.kind != PrintKind::Body) {   // what its picture shows more of stands out more
                            const float a = 1 - static_cast<float>(j) / static_cast<float>(m), c = static_cast<float>(k) / static_cast<float>(m);
                            g += kRise * wall * (q.grow[0] * a + q.grow[1] * (1 - a - c) + q.grow[2] * c);
                        }
                        if (beside) g = std::max(g, beyond(p[at], n));
                        most = std::max(most, g);
                    }
                const double each = static_cast<double>(len) / 2 / (static_cast<double>(m) * m);
                area[part][0] += static_cast<double>(len) / 2;
                if (most == 0) continue;
                const auto id = [](int j, int k) { return static_cast<size_t>(j * (j + 1) / 2 + k); };
                const auto put = [&](size_t a, size_t b, size_t c) {
                    if (grow[a] + grow[b] + grow[c] == 0) return;
                    parts[part].push_back({{p[a], p[b], p[c]}, {grow[a], grow[b], grow[c]}, q.kind});
                    area[part][1] += each;
                };
                for (int j = 0; j < m; ++j)
                    for (int k = 0; k <= j; ++k) {
                        put(id(j, k), id(j + 1, k), id(j + 1, k + 1));
                        if (k < j) put(id(j, k), id(j + 1, k + 1), id(j, k + 1));
                    }
            }
            count(done.fetch_add(1) * 60 / parts.size(), 100);
        }
    });
    double all = 0, thin = 0;
    for (const auto& a : area) all += a[0], thin += a[1];
    out.thickened = all > 0 ? thin / all : 0;
    pieces.clear();
    for (auto& p : parts) pieces.insert(pieces.end(), p.begin(), p.end()), std::vector<Piece>().swap(p);
    count(60, 100);
    Splat how;
    how.band = 2;
    how.grown = true;
    how.kind = kind.empty() ? nullptr : &kind;
    splat(grid, pieces, how, phi, crew);
    weigh();
    std::vector<Piece>().swap(pieces);
}

/// Whatever is not body and cannot be reached from outside becomes body: no hollows inside.
void Maker::fill_hollows() {
    state.assign(phi.size(), kFree);
    crew.run(grid.at.size(), 256, [&](size_t first, size_t last) {
        for (size_t v = first * kBlock; v < last * kBlock; ++v)
            if (phi[v] < 0) state[v] = kWall;
    });
    for (size_t c = 0; c < far_state.size(); ++c) far_state[c] = grid.far[c] < 0 ? kWall : kFree;
    walk();
    crew.run(grid.at.size(), 256, [&](size_t first, size_t last) {
        for (size_t v = first * kBlock; v < last * kBlock; ++v)
            if (state[v] == kFree) phi[v] = -0.5f;
    });
    for (size_t c = 0; c < far_state.size(); ++c)
        if (far_state[c] == kFree) grid.far[c] = -1;
}

constexpr uint16_t kNoLabel = 0, kLastLabel = 0xffff;

/// Numbers the pieces of the body from 1: @p of per voxel, @p voxels their sizes, by number
/// ([0] unused). The blocks without voxels inside the body are never a piece of their own: one is
/// always next to a voxel of its piece.
size_t Maker::label(std::vector<uint16_t>& of, std::vector<uint64_t>& voxels, std::vector<uint8_t>& far_done) {
    of.assign(phi.size(), kNoLabel);
    far_done.assign(grid.index.size(), 0);
    voxels.assign(1, 0);
    struct Stop { int32_t block; int16_t voxel; };
    std::vector<Stop> todo;
    static constexpr int kStep[6][3] = {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
    for (size_t start = 0; start < phi.size(); ++start) {
        if (phi[start] >= 0 || of[start] != kNoLabel) continue;
        const auto name = static_cast<uint16_t>(std::min<size_t>(voxels.size(), kLastLabel));
        if (voxels.size() <= kLastLabel) voxels.push_back(0);
        uint64_t size = 0;
        const auto voxel = [&](int32_t b, int v) {
            const size_t i = static_cast<size_t>(b) * kBlock + static_cast<size_t>(v);
            if (phi[i] >= 0 || of[i] != kNoLabel) return;
            of[i] = name;
            ++size;
            todo.push_back({b, static_cast<int16_t>(v)});
        };
        const auto block = [&](size_t c) {
            if (grid.far[c] > 0 || far_done[c]) return;
            far_done[c] = 1;
            size += kBlock;
            todo.push_back({static_cast<int32_t>(c), -1});
        };
        voxel(static_cast<int32_t>(start / kBlock), static_cast<int>(start % kBlock));
        while (!todo.empty()) {
            const Stop s = todo.back();
            todo.pop_back();
            const auto w = s.voxel < 0 ? grid.where(static_cast<size_t>(s.block)) : grid.at[static_cast<size_t>(s.block)];
            for (const auto& d : kStep) {
                if (s.voxel < 0) {
                    const int nx = w[0] + d[0], ny = w[1] + d[1], nz = w[2] + d[2];
                    if (!grid.holds(nx, ny, nz)) continue;
                    const size_t c = grid.cell(nx, ny, nz);
                    if (grid.index[c] < 0) {
                        block(c);
                        continue;
                    }
                    for (int i = 0; i < kB; ++i)
                        for (int j = 0; j < kB; ++j) {
                            const int x = d[0] ? (d[0] > 0 ? 0 : 7) : i, y = d[1] ? (d[1] > 0 ? 0 : 7) : d[0] ? i : j, z = d[2] ? (d[2] > 0 ? 0 : 7) : j;
                            voxel(grid.index[c], Grid::in_block(x, y, z));
                        }
                    continue;
                }
                const int nx = (s.voxel & 7) + d[0], ny = (s.voxel >> 3 & 7) + d[1], nz = (s.voxel >> 6) + d[2];
                if (((nx | ny | nz) & ~7) == 0) {
                    voxel(s.block, nx + kB * (ny + kB * nz));
                    continue;
                }
                const int cx = w[0] + (nx >> 3), cy = w[1] + (ny >> 3), cz = w[2] + (nz >> 3);
                if (!grid.holds(cx, cy, cz)) continue;
                const size_t c = grid.cell(cx, cy, cz);
                if (grid.index[c] < 0) block(c);
                else voxel(grid.index[c], Grid::in_block(nx, ny, nz));
            }
        }
        voxels[name] += size;
    }
    return voxels.size() - 1;
}

void Maker::pin(V3 a, V3 b, float radius) {
    const float reach = radius + 2;
    const V3 lo{std::min(a.x, b.x) - reach, std::min(a.y, b.y) - reach, std::min(a.z, b.z) - reach};
    const V3 hi{std::max(a.x, b.x) + reach, std::max(a.y, b.y) + reach, std::max(a.z, b.z) + reach};
    const V3 d = b - a;
    const float dd = std::max(dot(d, d), 1e-6f);
    for (int bz = static_cast<int>(lo.z) >> 3; bz <= static_cast<int>(hi.z) >> 3; ++bz)
        for (int by = static_cast<int>(lo.y) >> 3; by <= static_cast<int>(hi.y) >> 3; ++by)
            for (int bx = static_cast<int>(lo.x) >> 3; bx <= static_cast<int>(hi.x) >> 3; ++bx) {
                if (!grid.holds(bx, by, bz)) continue;
                const size_t c = grid.cell(bx, by, bz);
                if (grid.index[c] < 0 && grid.far[c] < 0) continue;
                std::array<float, kBlock> f;
                bool near = false;
                for (int v = 0; v < kBlock; ++v) {
                    const V3 p{static_cast<float>(bx * kB + (v & 7)), static_cast<float>(by * kB + (v >> 3 & 7)), static_cast<float>(bz * kB + (v >> 6))};
                    const float t = std::clamp(dot(p - a, d) / dd, 0.0f, 1.0f);
                    f[static_cast<size_t>(v)] = length(p - (a + d * t)) - radius;
                    near = near || f[static_cast<size_t>(v)] < 2;
                }
                if (!near) continue;
                const auto i = static_cast<size_t>(grid.add(bx, by, bz));
                phi.resize(grid.at.size() * kBlock, kBand);
                for (size_t v = 0; v < static_cast<size_t>(kBlock); ++v) phi[i * kBlock + v] = std::min(phi[i * kBlock + v], f[v]);
            }
}

/// Specks go; pieces that touch nothing are joined, dropped or kept. @p first: only the specks,
/// before the stand is made for what is left.
void Maker::loose(bool first) {
    std::vector<uint16_t> of;
    std::vector<uint64_t> voxels;
    std::vector<uint8_t> far_done;
    const size_t n = label(of, voxels, far_done);
    extra = of.capacity() * sizeof(uint16_t);
    weigh();
    if (n == 0) {
        extra = 0;
        if (beside) return;   // no second file then
        throw std::runtime_error("nothing of the model is left at this size");
    }
    const auto largest = static_cast<size_t>(std::max_element(voxels.begin(), voxels.end()) - voxels.begin());
    std::vector<uint8_t> gone(n + 1, 0);
    size_t going = 0;
    const auto remove = [&] {
        if (!going) return;
        crew.run(grid.at.size(), 256, [&](size_t from, size_t to) {
            for (size_t v = from * kBlock; v < to * kBlock; ++v)
                if (of[v] != kNoLabel && gone[of[v]]) phi[v] = kBand;
        });
        // A block without voxels inside a piece that goes: pieces that small have none, others are asked.
        for (size_t c = 0; c < grid.index.size(); ++c) {
            if (grid.index[c] >= 0 || grid.far[c] > 0) continue;
            for (size_t at = c;; at = at % static_cast<size_t>(grid.blocks[0]) ? at - 1 : c) {   // along the row to a voxel
                if (grid.index[at] >= 0) {
                    const uint16_t l = of[static_cast<size_t>(grid.index[at]) * kBlock + 7];
                    if (l != kNoLabel && gone[l]) grid.far[c] = 1;
                    break;
                }
                if (at % static_cast<size_t>(grid.blocks[0]) == 0) break;
            }
        }
    };
    if (first) {
        // A ball as wide as twice the wall is the least that is worth printing.
        const double least = 4.19 * wall * wall * wall;
        for (size_t i = 1; i <= n; ++i)
            if ((i != largest || beside) && (static_cast<double>(voxels[i]) < least || i == kLastLabel)) gone[i] = 1, ++going, ++out.crumbs;
        remove();
        extra = 0;
        return;
    }
    if (n == 1 || opt.loose == PrintLoose::Keep) {
        extra = 0;
        return;
    }
    size_t main = largest;
    if (stand_bottom >= 0)   // what stands on the stand is one piece with it
        for (size_t v = 0; v < of.size(); ++v)
            if (of[v] != kNoLabel && grid.at[v / kBlock][2] * kB + static_cast<int>(v % kBlock >> 6) == static_cast<int>(stand_bottom) + 1) {
                main = of[v];
                break;
            }
    if (opt.loose == PrintLoose::Drop) {
        for (size_t i = 1; i <= n; ++i)
            if (i != main) gone[i] = 1, ++going, ++out.dropped;
        remove();
        extra = 0;
        return;
    }
    // The gaps between them: from every piece at once through a coarser grid (half blocks), each
    // cell keeping where it came from. Where two pieces' cells meet is a way across.
    const std::array<int, 3> m{grid.blocks[0] * 2, grid.blocks[1] * 2, grid.blocks[2] * 2};
    const auto cell = [&](int x, int y, int z) {
        return static_cast<size_t>(x) + static_cast<size_t>(m[0]) * (static_cast<size_t>(y) + static_cast<size_t>(m[1]) * static_cast<size_t>(z));
    };
    const size_t cells = static_cast<size_t>(m[0]) * static_cast<size_t>(m[1]) * static_cast<size_t>(m[2]);
    std::vector<uint32_t> from(cells, 0xffffffffu);   // the cell of a piece it is nearest to
    std::vector<uint16_t> owner(cells, kNoLabel);
    for (size_t b = 0; b < grid.at.size(); ++b)
        for (int v = 0; v < kBlock; ++v)
            if (const uint16_t l = of[b * kBlock + static_cast<size_t>(v)]; l != kNoLabel) {
                const size_t c = cell(grid.at[b][0] * 2 + ((v & 7) >> 2), grid.at[b][1] * 2 + ((v >> 3 & 7) >> 2), grid.at[b][2] * 2 + (v >> 8));
                if (owner[c] == kNoLabel || voxels[l] < voxels[owner[c]]) owner[c] = l;   // a small piece is not hidden by a big one
                from[c] = static_cast<uint32_t>(c);
            }
    extra += cells * 6;
    weigh();
    const auto spot = [&](uint32_t c) {
        const size_t w = static_cast<size_t>(m[0]), h = static_cast<size_t>(m[1]);
        return V3{static_cast<float>(c % w), static_cast<float>(c / w % h), static_cast<float>(c / w / h)};
    };
    std::vector<uint32_t> front, next;
    for (size_t c = 0; c < cells; ++c)
        if (owner[c] != kNoLabel) front.push_back(static_cast<uint32_t>(c));
    struct Way { float length; uint32_t a, b; };
    std::map<std::pair<uint16_t, uint16_t>, Way> ways;
    const float most = std::min(0.25f * static_cast<float>(opt.height_mm / unit) / 4, 80.0f);   // no pin longer than this
    while (!front.empty()) {
        crew.check();
        next.clear();
        for (const uint32_t c : front) {
            const V3 p = spot(c);
            const uint32_t src = from[c];
            for (int k = 0; k < 27; ++k) {
                const int x = static_cast<int>(p.x) + k % 3 - 1, y = static_cast<int>(p.y) + k / 3 % 3 - 1, z = static_cast<int>(p.z) + k / 9 - 1;
                if (k == 13 || x < 0 || y < 0 || z < 0 || x >= m[0] || y >= m[1] || z >= m[2]) continue;
                const size_t q = cell(x, y, z);
                const float d = length(V3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)} - spot(src));
                if (owner[q] != kNoLabel && owner[q] != owner[c]) {
                    const uint16_t a = owner[c], b = owner[q];
                    const float gap = length(spot(src) - spot(from[q]));
                    const auto key = std::minmax(a, b);
                    const auto it = ways.find(key);
                    if (it == ways.end() || gap < it->second.length)
                        ways[key] = a == key.first ? Way{gap, src, from[q]} : Way{gap, from[q], src};
                }
                if (d > most / 2 + 1) continue;
                if (owner[q] == kNoLabel || (owner[q] == owner[c] && from[q] != q && d + 0.01f < length(V3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)} - spot(from[q])))) {
                    owner[q] = owner[c];
                    from[q] = src;
                    next.push_back(static_cast<uint32_t>(q));
                }
            }
        }
        std::swap(front, next);
    }
    // The shortest ways first, until all hang together.
    std::vector<size_t> group(n + 1);
    std::iota(group.begin(), group.end(), size_t{0});
    const std::function<size_t(size_t)> root = [&](size_t i) { return group[i] == i ? i : group[i] = root(group[i]); };
    std::vector<std::pair<std::pair<uint16_t, uint16_t>, Way>> order(ways.begin(), ways.end());
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second.length < b.second.length; });
    struct Pin { V3 a, b; size_t i, j; };
    std::vector<Pin> pins;
    // The voxel of piece l in the cell c that is nearest to p.
    const auto voxel_near = [&](uint32_t c, uint16_t l, V3 p) {
        const V3 s = spot(c);
        V3 best = s * 4;
        float d = 1e30f;
        for (int k = 0; k < 64; ++k) {
            const int x = static_cast<int>(s.x) * 4 + (k & 3), y = static_cast<int>(s.y) * 4 + (k >> 2 & 3), z = static_cast<int>(s.z) * 4 + (k >> 4);
            const int32_t b = grid.index[grid.cell(x >> 3, y >> 3, z >> 3)];
            if (b < 0 || of[static_cast<size_t>(b) * kBlock + static_cast<size_t>(Grid::in_block(x, y, z))] != l) continue;
            const V3 q{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
            if (const float e = length(q - p); e < d) d = e, best = q;
        }
        return best;
    };
    for (const auto& [who, way] : order) {
        if (way.length > most || root(who.first) == root(who.second)) continue;
        group[root(who.first)] = root(who.second);
        V3 a = spot(way.a) * 4, b = spot(way.b) * 4;
        for (int k = 0; k < 2; ++k) a = voxel_near(way.a, who.first, b), b = voxel_near(way.b, who.second, a);
        pins.push_back({a, b, who.first, who.second});
    }
    for (size_t i = 1; i <= n; ++i) {
        if (i == main) continue;
        if (root(i) == root(main)) ++out.pins;
        else gone[i] = 1, ++going, ++out.dropped;
    }
    remove();
    const float radius = std::max(wall * 0.75f, static_cast<float>(0.6 / unit));
    for (const Pin& p : pins)
        if (!gone[p.i]) pin(p.a, p.b, radius);
    extra = 0;
}

void Maker::stand() {
    if (opt.stand == PrintStand::None) return;
    // The lowest point, and what is near it.
    float lowest = 1e30f;
    double sum[3] = {0, 0, 0}, all = 0;
    for (size_t b = 0; b < grid.at.size(); ++b)
        for (int v = 0; v < kBlock; ++v) {
            const float f = phi[b * kBlock + static_cast<size_t>(v)];
            if (f >= 0) continue;
            const int x = grid.at[b][0] * kB + (v & 7), y = grid.at[b][1] * kB + (v >> 3 & 7), z = grid.at[b][2] * kB + (v >> 6);
            sum[0] += x, sum[1] += y, sum[2] += z, ++all;
            if (static_cast<float>(z) - 1 >= lowest) continue;
            if (const float under = at(x, y, z - 1); under >= 0) lowest = std::min(lowest, static_cast<float>(z) + f / (under - f));
        }
    for (size_t c = 0; c < grid.index.size(); ++c)
        if (grid.index[c] < 0 && grid.far[c] < 0) {
            const auto w = grid.where(c);
            sum[0] += (w[0] * 8.0 + 3.5) * kBlock, sum[1] += (w[1] * 8.0 + 3.5) * kBlock, sum[2] += (w[2] * 8.0 + 3.5) * kBlock, all += kBlock;
        }
    const double mm = 1 / unit;   // voxels a millimetre
    const float tall = static_cast<float>(opt.height_mm * mm);
    const float high = std::max(3.0f, std::round(static_cast<float>(opt.stand_height_mm * mm)));
    // The body goes a little way into the stand: until enough of it does to hold. Feet do at once, the
    // point of a sword goes in almost all the way.
    const auto in_layer = [&](int z, const auto& fn) {
        for (size_t b = 0; b < grid.at.size(); ++b)
            if (grid.at[b][2] == z >> 3)
                for (int v = (z & 7) * 64; v < (z & 7) * 64 + 64; ++v)
                    if (phi[b * kBlock + static_cast<size_t>(v)] < 0) fn(grid.at[b][0] * kB + (v & 7), grid.at[b][1] * kB + (v >> 3 & 7));
    };
    const int first = static_cast<int>(std::ceil(lowest)) + 1;
    const int last = std::max(first, static_cast<int>(lowest + 0.8f * high));
    const double enough = std::max(9.0 * wall * wall, 0.002 * tall * tall);
    int top = first;
    double contact = 0;
    for (top = first;; ++top) {
        contact = 0;
        in_layer(top, [&](int, int) { ++contact; });
        if (contact >= enough || top >= last) break;
    }
    out.contact_mm2 = contact * unit * unit;
    const float surface = static_cast<float>(top) + 0.5f;

    // Under all that is near the ground.
    float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
    std::vector<std::array<float, 2>> ground;
    for (int z = first; z <= top + static_cast<int>(0.05f * tall); z += std::max(1, static_cast<int>(0.01f * tall)))
        in_layer(z, [&](int x, int y) {
            ground.push_back({static_cast<float>(x), static_cast<float>(y)});
            x0 = std::min(x0, static_cast<float>(x)), x1 = std::max(x1, static_cast<float>(x));
            y0 = std::min(y0, static_cast<float>(y)), y1 = std::max(y1, static_cast<float>(y));
        });
    const float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
    const auto far_from = [&](float x, float y) {
        return opt.stand == PrintStand::Round ? std::hypot(x - cx, y - cy) : std::max(std::abs(x - cx), std::abs(y - cy));
    };
    const float weight = far_from(static_cast<float>(sum[0] / all), static_cast<float>(sum[1] / all));
    float half = static_cast<float>(opt.stand_size_mm * mm / 2);
    if (opt.stand_size_mm <= 0) {
        for (const auto& g : ground) half = std::max(half, far_from(g[0], g[1]));
        half = std::max({half + static_cast<float>(2 * mm), weight * 1.25f, 0.1f * tall});
    }
    if (weight > half) out.notes.push_back("It may fall over: its weight is not above the stand. A wider stand helps.");
    if (contact < enough / 4) out.notes.push_back("It touches the stand in a very small spot and may break off there.");

    const float bottom = surface - high;
    stand_bottom = bottom;
    const auto distance = [&](float x, float y, float z) { return std::max(far_from(x, y) - half, std::abs(z - (surface - high / 2)) - high / 2); };
    const auto block = [](float v) { return static_cast<int>(std::floor(v / kB)); };
    for (int bz = block(bottom - 2); bz <= block(surface + 2); ++bz)
        for (int by = block(cy - half - 2); by <= block(cy + half + 2); ++by)
            for (int bx = block(cx - half - 2); bx <= block(cx + half + 2); ++bx) {
                if (!grid.holds(bx, by, bz)) continue;
                const size_t c = grid.cell(bx, by, bz);
                std::array<float, kBlock> f;
                float lo = 1e30f, hi = -1e30f;
                for (int v = 0; v < kBlock; ++v) {
                    const float d = distance(static_cast<float>(bx * kB + (v & 7)), static_cast<float>(by * kB + (v >> 3 & 7)), static_cast<float>(bz * kB + (v >> 6)));
                    f[static_cast<size_t>(v)] = std::clamp(d, -kBand, kBand);
                    lo = std::min(lo, d), hi = std::max(hi, d);
                }
                if (lo > 2) continue;
                if (grid.index[c] < 0) {
                    if (grid.far[c] < 0) continue;
                    if (hi < -2) {
                        grid.far[c] = -1;
                        continue;
                    }
                }
                const auto i = static_cast<size_t>(grid.add(bx, by, bz));
                phi.resize(grid.at.size() * kBlock, kBand);
                for (size_t v = 0; v < static_cast<size_t>(kBlock); ++v) phi[i * kBlock + v] = std::min(phi[i * kBlock + v], f[v]);
            }
}

/// Gives voxels to blocks without any that lie against the other side, so that the surface lies
/// among voxels everywhere.
void Maker::border() {
    std::vector<size_t> more;
    crew.check();
    for (size_t c = 0; c < grid.index.size(); ++c) {
        if (grid.index[c] >= 0) continue;
        const auto w = grid.where(c);
        const bool body = grid.far[c] < 0;
        bool other = false;
        for (int k = 0; k < 27 && !other; ++k) {
            const int d[3] = {k % 3 - 1, k / 3 % 3 - 1, k / 9 - 1};
            const int bx = w[0] + d[0], by = w[1] + d[1], bz = w[2] + d[2];
            if (!grid.holds(bx, by, bz)) {
                other = other || body;
                continue;
            }
            const size_t q = grid.cell(bx, by, bz);
            if (grid.index[q] < 0) {
                other = other || (grid.far[q] < 0) != body;
                continue;
            }
            const float* f = &phi[static_cast<size_t>(grid.index[q]) * kBlock];
            const auto lo = [](int s) { return s > 0 ? 0 : s < 0 ? 7 : 0; };
            const auto hi = [](int s) { return s > 0 ? 0 : 7; };
            for (int z = lo(d[2]); z <= hi(d[2]) && !other; ++z)
                for (int y = lo(d[1]); y <= hi(d[1]) && !other; ++y)
                    for (int x = lo(d[0]); x <= hi(d[0]) && !other; ++x) other = (f[x + kB * (y + kB * z)] < 0) != body;
        }
        if (other) more.push_back(c);
    }
    for (const size_t c : more) {
        const auto w = grid.where(c);
        grid.add(w[0], w[1], w[2]);
        phi.resize(grid.at.size() * kBlock, kBand * static_cast<float>(grid.far[c]));
    }
}

/// How far the point @p p of the surface (@p n out) is from a ball as wide as the wall that fits into
/// the body, in voxels: up to kTip walls it is on an edge or a tip, not on a thin wall. 1e9 = further.
float Maker::full_wall_near(V3 p, V3 n) const {
    const float radius = wall * 0.47f, most = radius + kTip * wall;
    static const std::array<V3, 26> kRound = [] {
        std::array<V3, 26> r;
        for (int k = 0; k < 26; ++k) {
            const int j = k < 13 ? k : k + 1;
            const V3 d{static_cast<float>(j % 3 - 1), static_cast<float>(j / 3 % 3 - 1), static_cast<float>(j / 9 - 1)};
            r[static_cast<size_t>(k)] = d * (1 / length(d));
        }
        return r;
    }();
    const V3 a = std::abs(n.x) < 0.7f ? V3{1, 0, 0} : V3{0, 1, 0};
    V3 u = cross(n, a);
    u = u * (1 / length(u));
    const V3 v = cross(n, u);
    float nearest = 1e9f;
    // A ball put straight in, or leaning by 55 degrees, and pushed away from where it sticks out.
    for (int k = 0; k < 9 && nearest > wall / 2; ++k) {
        const float lean = k == 0 ? 0.0f : 0.96f, turn = static_cast<float>(k) * 0.78539816f;
        V3 q = p + (n * -std::cos(lean) + (u * std::cos(turn) + v * std::sin(turn)) * std::sin(lean)) * radius;
        float before = 1e9f;
        for (int i = 0; i < 12; ++i) {
            const V3 way = q - p;
            if (length(way) > most + 0.05f) break;
            V3 push;
            float worst = 0;
            for (const V3& d : kRound)
                if (const float f = sample(q + d * radius); f > 0) push = push - d * f, worst = std::max(worst, f);
            if (worst < 0.05f) {
                // All the way there through the body: not another part beside it.
                if (sample(p + way * 0.35f) < 0 && sample(p + way * 0.7f) < 0 && sample(q) < 0) nearest = std::min(nearest, std::max(0.0f, length(way) - radius));
                break;
            }
            const float len = length(push);
            if (len < 0.01f || worst > 0.8f * before) break;   // held from both sides
            before = worst;
            q = q + push * (1.2f * worst / len);
        }
    }
    return nearest;
}

/// Which way is out at a point of the surface, or 0 on a ridge.
V3 Maker::out_of(V3 p) const {
    const V3 n{sample(p + V3{0.5f, 0, 0}) - sample(p - V3{0.5f, 0, 0}), sample(p + V3{0, 0.5f, 0}) - sample(p - V3{0, 0.5f, 0}),
               sample(p + V3{0, 0, 0.5f}) - sample(p - V3{0, 0, 0.5f})};
    const float len = length(n);
    return len < 0.3f ? V3{} : n * (1 / len);
}

/// Where the grown triangles still left a thin spot (a narrow fold, the rim of a flap): a ball as
/// wide as the wall round its middle.
void Maker::mend() {
    std::vector<std::vector<V3>> found((grid.at.size() + 31) / 32);
    crew.run(found.size(), 1, [&](size_t first, size_t last) {
        for (size_t part = first; part < last; ++part)
            for (size_t v = part * 32 * kBlock; v < std::min(grid.at.size(), (part + 1) * 32) * kBlock; ++v) {
                if (phi[v] >= 0 || phi[v] < -1) continue;
                const auto& b = grid.at[v / kBlock];
                const int i = static_cast<int>(v % kBlock);
                const V3 q{static_cast<float>(b[0] * kB + (i & 7)), static_cast<float>(b[1] * kB + (i >> 3 & 7)), static_cast<float>(b[2] * kB + (i >> 6))};
                const V3 n = out_of(q);
                if (dot(n, n) == 0) continue;
                const V3 p = q - n * phi[v];
                const float t = thickness(p, n);
                if (t < 0.95f * wall && full_wall_near(p, n) > kTip * wall) found[part].push_back(p - n * (t / 2));
            }
    });
    if (beside)   // clear of the other body, or the gap would cut it down again. All before the first ball: that makes blocks `away` does not know
        for (auto& part : found)
            for (V3& c : part)
                for (int i = 0; i < 2; ++i) {
                    const float d = sample(c, away), want = beside->gap + wall / 2;
                    const V3 g{sample(c + V3{1, 0, 0}, away) - sample(c - V3{1, 0, 0}, away), sample(c + V3{0, 1, 0}, away) - sample(c - V3{0, 1, 0}, away),
                               sample(c + V3{0, 0, 1}, away) - sample(c - V3{0, 0, 1}, away)};
                    if (const float len = length(g); d < want && len > 0.2f) c = c + g * ((want - d) / len);
                }
    std::set<std::array<int, 3>> done;   // one ball a voxel will do
    for (const auto& part : found)
        for (const V3 c : part)
            if (done.insert({static_cast<int>(c.x), static_cast<int>(c.y), static_cast<int>(c.z)}).second) pin(c, c, wall / 2);
}

/// The smallest wall of the finished body, from points all over its surface.
void Maker::measure(const Mesh& mesh) {
    const size_t skip = std::max<size_t>(1, mesh.points.size() / 300000);
    std::vector<float> found((mesh.points.size() + skip - 1) / skip, 1e30f);
    crew.run(found.size(), 1024, [&](size_t first, size_t last) {
        for (size_t i = first; i < last; ++i) {
            const V3 p = mesh.points[i * skip];
            const V3 n = out_of(p);
            if (dot(n, n) == 0) continue;
            found[i] = std::min(thickness(p, n), wall);
            if (found[i] < 0.97f * wall && full_wall_near(p, n) <= kTip * wall) found[i] = wall;
        }
    });
    std::sort(found.begin(), found.end());
    // One point in a thousand may be the tip of something sharp.
    out.smallest_wall_mm = std::min(static_cast<double>(found[found.size() / 1000]), static_cast<double>(wall)) * unit;
}

/// How far every voxel is from the body beside this one, as far as @p band.
void Maker::beside_it(float band) {
    away.assign(phi.size(), band);
    Splat how;
    how.band = band;
    how.only_there = true;
    splat(grid, beside->surface, how, away, crew);
    crew.run(grid.at.size(), 256, [&](size_t first, size_t last) {
        for (size_t b = first; b < last; ++b) {
            const size_t c = grid.cell(grid.at[b][0], grid.at[b][1], grid.at[b][2]);
            for (size_t v = 0; v < static_cast<size_t>(kBlock); ++v)
                if (beside->holds(c, v)) away[b * kBlock + v] *= -1;
        }
    });
    weigh();
}

/// Takes away what is nearer than the gap to the body beside this one, and what is inside it.
void Maker::trim() {
    std::vector<size_t> more;   // blocks inside this body where the other one is
    for (size_t c = 0; c < grid.index.size(); ++c) {
        if (grid.index[c] >= 0 || grid.far[c] > 0) continue;
        const auto w = grid.where(c);
        for (int k = 0; k < 27; ++k) {
            const int x = w[0] + k % 3 - 1, y = w[1] + k / 3 % 3 - 1, z = w[2] + k / 9 - 1;
            if (!grid.holds(x, y, z) || beside->empty(grid.cell(x, y, z))) continue;
            more.push_back(c);
            break;
        }
    }
    for (const size_t c : more) {
        const auto w = grid.where(c);
        grid.add(w[0], w[1], w[2]);
    }
    phi.resize(grid.at.size() * kBlock, -kBand);
    beside_it(beside->gap + 2);
    crew.run(grid.at.size(), 256, [&](size_t first, size_t last) {
        for (size_t v = first * kBlock; v < last * kBlock; ++v) phi[v] = std::max(phi[v], std::min(beside->gap - away[v], kBand));
    });
}

/// What the next body needs to know of this one. Takes the grid.
Finished Maker::finished(const Mesh& mesh) {
    Finished f;
    f.inside.assign(grid.at.size() * 8, 0);
    crew.run(grid.at.size(), 256, [&](size_t first, size_t last) {
        for (size_t v = first * kBlock; v < last * kBlock; ++v)
            if (phi[v] < 0) f.inside[v >> 6] |= uint64_t{1} << (v & 63);
    });
    f.grid = std::move(grid);
    f.surface.reserve(mesh.triangles.size());
    for (const auto& t : mesh.triangles) f.surface.push_back({{mesh.points[t[0]], mesh.points[t[1]], mesh.points[t[2]]}, {}, PrintKind::Body});
    f.gap = static_cast<float>(out.gap_mm / unit);
    return f;
}

/// Which triangles the main body has, or the one beside it.
std::vector<int> Maker::cuts_of(bool main) const {
    std::vector<int> level(soup.triangles.size(), -1);
    for (size_t i = 0; i < level.size(); ++i) {
        const PrintSoup::Triangle& t = soup.triangles[i];
        if ((print_choice(t, opt) == PrintExtra::Separate) != main) level[i] = print_cut(soup, t, opt);
    }
    return level;
}

/// The body of the triangles in `cuts`. Its grid and phi stay. @p what: before the steps' names.
Mesh Maker::body(const std::string& what) {
    const auto say = [&](const char* text) { step((what + text).c_str()); };
    say("Closing the shape");
    triangles();
    if (pieces.empty()) {
        if (beside) return {};
        throw std::runtime_error("nothing of the model is left at this size");
    }
    closed();
    say("Making thin parts thicker");
    if (beside) beside_it(beside->gap + wall + 2);
    thicken();
    fill_hollows();
    if (beside) trim();
    say("Looking for loose pieces");
    loose(true);
    mend();
    if (beside) {
        trim();
        loose(true);   // what the gap cut off
        std::vector<float>().swap(away);
    } else {
        stand();
        loose(false);
        fill_hollows();   // a pin or the stand may have shut something in
    }
    std::vector<uint8_t>().swap(state);
    say("Making the surface");
    border();
    Mesh mesh = surface_of(grid, phi, kBand, crew);
    if (mesh.triangles.empty()) return mesh;
    extra = mesh.points.size() * sizeof(V3) + mesh.triangles.size() * 12;
    weigh();
    measure(mesh);
    simplify(mesh, 0.15f, crew, [&](double f) { count(static_cast<size_t>(f * 100), 100); });
    extra = 0;
    return mesh;
}

/// Which kind each triangle is, by the voxel next to its middle. @p other: what is of none, such as a pin.
void Maker::colour(PrintMesh& mesh, const Mesh& in, PrintKind other) const {
    if (kind.empty()) return;
    mesh.kind.assign(in.triangles.size(), other);
    crew.run(in.triangles.size(), 4096, [&](size_t first, size_t last) {
        for (size_t i = first; i < last; ++i) {
            const auto& t = in.triangles[i];
            const V3 p = (in.points[t[0]] + in.points[t[1]] + in.points[t[2]]) * (1.0f / 3);
            const int x = static_cast<int>(std::lround(p.x)), y = static_cast<int>(std::lround(p.y)), z = static_cast<int>(std::lround(p.z));
            if (!grid.holds(x >> 3, y >> 3, z >> 3)) continue;
            const int32_t b = grid.index[grid.cell(x >> 3, y >> 3, z >> 3)];
            if (b < 0) continue;
            const size_t v = static_cast<size_t>(b) * kBlock + static_cast<size_t>(Grid::in_block(x, y, z));
            if (v < kind.size() && kind[v]) mesh.kind[i] = static_cast<PrintKind>(kind[v]);
        }
    });
}

void Maker::run(const Bounds& box) {
    const std::array<double, 3> size = box.size();
    unit = print_detail(opt, size);
    out.detail_mm = unit;
    wall = static_cast<float>(opt.wall_mm / unit);
    scale = opt.height_mm / size[2] / unit;
    middle = {static_cast<float>((box.lo[0] + box.hi[0]) / 2), static_cast<float>((box.lo[1] + box.hi[1]) / 2), static_cast<float>(box.lo[2])};

    // Room all round: the walls, the outermost blocks stay empty, and the stand.
    const double room = std::ceil(wall * 2 + kBand + box.rough * scale) + 1 + kB;
    double wide[3] = {size[0] * scale, size[1] * scale, size[2] * scale}, below = 0;
    if (opt.stand != PrintStand::None) {
        // Its middle is somewhere under the model.
        const double most = std::max(opt.stand_size_mm / unit, std::hypot(wide[0], wide[1]) + 6 / unit + 0.3 * wide[2]);
        wide[0] += most, wide[1] += most;
        below = opt.stand_height_mm / unit + 4;
    }
    std::array<int, 3> blocks;
    for (size_t k = 0; k < 3; ++k) blocks[k] = static_cast<int>((wide[k] + 2 * room + (k == 2 ? below : 0)) / kB) + 2;
    if (static_cast<double>(blocks[0]) * blocks[1] * blocks[2] > 6e7) throw std::length_error("it is too wide for its height");
    origin = {static_cast<float>(blocks[0] * kB) / 2 + 0.37f, static_cast<float>(blocks[1] * kB) / 2 + 0.41f, static_cast<float>(room + below) + 0.23f};
    grid.reset(blocks);

    const auto any = [](const std::vector<int>& c) { return std::any_of(c.begin(), c.end(), [](int v) { return v >= 0; }); };
    std::vector<int> second = cuts_of(false);
    cuts = cuts_of(true);
    if (!any(cuts)) {
        std::swap(cuts, second);
        out.notes.push_back("Nothing of it is solid, so all of it is in one file.");
    }
    const bool two = any(second);
    if (job) job->plan(two ? 9 : 5);
    Mesh mesh = body("");
    colour(out.mesh, mesh, PrintKind::Body);
    Mesh other;
    if (two) {
        // Nearer than this, two outlines run into each other where they are a little rough.
        out.gap_mm = std::max(opt.gap_mm, 0.6 * unit);
        const Finished first = finished(mesh);
        const double smallest = out.smallest_wall_mm, thickened = out.thickened;
        kept = first.surface.size() * sizeof(Piece) + first.grid.index.size() * 5 + first.inside.size() * 8;
        std::vector<float>().swap(phi);
        grid = Grid{};
        grid.reset(blocks);
        beside = &first;
        cuts = std::move(second);
        other = body("The separate file: ");
        beside = nullptr;
        out.thickened = thickened;
        if (other.triangles.empty()) {
            out.smallest_wall_mm = smallest;
            out.gap_mm = 0;
            out.notes.push_back("Too little is left of the see-through and glowing parts for a file of their own.");
        } else {
            if (out.smallest_wall_mm < 0.85 * opt.wall_mm) {
                char text[112];
                std::snprintf(text, sizeof text, "In narrow places next to the main file the separate one is only %.1f mm thick.", out.smallest_wall_mm);
                out.notes.push_back(text);
            }
            out.smallest_wall_mm = std::min(out.smallest_wall_mm, smallest);
            colour(out.extra, other, opt.glow == PrintExtra::Separate && soup.glow ? PrintKind::Glow : PrintKind::SeeThrough);
        }
    }
    std::vector<float>().swap(phi);
    grid = Grid{};

    step("Checking the result");
    float low[3] = {1e30f, 1e30f, 1e30f}, high[3] = {-1e30f, -1e30f, -1e30f};
    for (const Mesh* m : {&mesh, &other})
        for (const V3& p : m->points)
            for (int k = 0; k < 3; ++k) low[k] = std::min(low[k], p[k]), high[k] = std::max(high[k], p[k]);
    const double at0[3] = {(low[0] + high[0]) / 2.0, (low[1] + high[1]) / 2.0, low[2]};
    const auto finish = [&](Mesh& from, PrintMesh& to, PrintCheck& c) {
        to.points.reserve(from.points.size());
        for (const V3& p : from.points)
            to.points.push_back({static_cast<float>((p.x - at0[0]) * unit), static_cast<float>((p.y - at0[1]) * unit), static_cast<float>((p.z - at0[2]) * unit)});
        to.triangles = std::move(from.triangles);
        c = check_print(to);
        if (&from == &other) {   // a room for a part of the first body: its surface faces into the room
            c.rooms = c.inside_out;
            c.pieces -= c.inside_out;
            c.inside_out = 0;
        }
        if (!c.closed())
            throw std::runtime_error("the finished surface is not closed (" + std::to_string(c.bad_edges) + " bad edges, " + std::to_string(c.turned_edges) +
                                     " turned, " + std::to_string(c.flat_triangles) + " flat triangles, " + std::to_string(c.inside_out) + " of " +
                                     std::to_string(c.pieces) + " pieces inside out)");
    };
    finish(mesh, out.mesh, out.check);
    if (!other.triangles.empty()) finish(other, out.extra, out.extra_check);
}

std::string pieces_text(int n) { return n == 1 ? "1 loose piece" : std::to_string(n) + " loose pieces"; }

} // namespace

double print_detail(const PrintOptions& o, const std::array<double, 3>& size) {
    const double longest = size[2] > 0 ? std::max({size[0], size[1], size[2]}) / size[2] * o.height_mm : o.height_mm;
    const double wanted = o.detail_mm > 0 ? o.detail_mm : std::clamp(o.wall_mm / 5, 0.05, 0.4);
    return std::max(wanted, longest / static_cast<double>(kMostVoxels));
}

double print_start_height(const std::array<double, 3>& size) {
    const double longest = std::max({size[0], size[1], size[2]});
    if (!(longest > 0) || !(size[2] > 0)) return 150;
    const double height = 150 * size[2] / longest;
    return height >= 10 ? std::round(height) : std::max(0.1, std::round(height * 10) / 10);
}

std::string print_options_error(const PrintOptions& o, const std::array<double, 3>& size, bool separates) {
    const auto text = [](double v) {
        char b[32];
        std::snprintf(b, sizeof b, "%.1f", v);
        return std::string(b);
    };
    if (!(size[2] > 0) || !(std::max(size[0], size[1]) > 0)) return "The model is flat: there is no height to print.";
    if (!(o.height_mm > 0 && o.height_mm < 1e6)) return "The height must be more than 0 mm.";
    const double longest = std::max({size[0], size[1], size[2]}) / size[2] * o.height_mm;
    if (longest < kPrintMinSide * 0.999) return "That is only " + text(longest) + " mm on its longest side. It needs 10 mm.";
    if (longest > kPrintMaxSide * 1.001) return "That is " + text(longest) + " mm on its longest side. 1000 mm is the most.";
    if (!(o.wall_mm >= 0.2 && o.wall_mm <= 10)) return "The smallest wall goes from 0.2 to 10 mm.";
    if (o.wall_mm > longest / 5) return "The walls are too thick for this size.";
    if ((separates || o.see_through == PrintExtra::Separate || o.glow == PrintExtra::Separate) && !(o.gap_mm >= 0.05 && o.gap_mm <= 2)) return "The gap goes from 0.05 to 2 mm.";
    if (o.stand != PrintStand::None) {
        if (!(o.stand_height_mm >= 0.5 && o.stand_height_mm <= 50)) return "The stand's height goes from 0.5 to 50 mm.";
        if (o.stand_size_mm != 0 && !(o.stand_size_mm >= 5 && o.stand_size_mm <= 1000)) return "The stand's width goes from 5 to 1000 mm.";
    }
    if (const double unit = print_detail(o, size); o.wall_mm < kLeastWall * unit)
        return "At this size the smallest wall is " + text(std::ceil(kLeastWall * unit * 10 - 1e-6) / 10) + " mm. Use that or more, or print it smaller.";
    return {};
}

PrintMesh print_outline(const PrintSoup& soup, const PrintOptions& o) {
    PrintMesh out;
    const Bounds box = box_of(soup, [&](const PrintSoup::Triangle& t) { return print_cut(soup, t, o); });
    const std::array<double, 3> size = box.size();
    if (!(size[2] > 0) || !(o.height_mm > 0)) return out;
    const double voxels = 300 / std::max({size[0], size[1], size[2]}), unit = o.height_mm / size[2] / voxels;
    std::vector<std::unique_ptr<MaskLevels>> masks(soup.masks.size());
    std::vector<Piece> pieces;
    for (const PrintSoup::Triangle& t : soup.triangles) {
        const int from = print_cut(soup, t, o);
        if (from < 0) continue;
        V3 p[3];
        for (size_t k = 0; k < 3; ++k) {
            const auto& q = soup.points[t.point[k]];
            p[k] = {static_cast<float>((q[0] - (box.lo[0] + box.hi[0]) / 2) * voxels), static_cast<float>((q[1] - (box.lo[1] + box.hi[1]) / 2) * voxels),
                    static_cast<float>((q[2] - box.lo[2]) * voxels)};
        }
        pieces.clear();
        if (t.mask < 0 || from == 0) {
            pieces.push_back({{p[0], p[1], p[2]}, {}, t.kind});
        } else {
            auto& m = masks[static_cast<size_t>(t.mask)];
            if (!m) {
                PrintSoup::Mask hard = soup.masks[static_cast<size_t>(t.mask)];
                hard.low = hard.full = 0;
                m = std::make_unique<MaskLevels>(hard);
            }
            cut(p, t.uv, *m, from, t.kind, pieces);
        }
        for (const Piece& q : pieces) {
            const auto first = static_cast<uint32_t>(out.points.size());
            for (const V3 v : q.p) out.points.push_back({static_cast<float>(v.x * unit), static_cast<float>(v.y * unit), static_cast<float>(v.z * unit)});
            out.triangles.push_back({first, first + 1, first + 2});
            out.kind.push_back(t.kind);
        }
    }
    return out;
}

PrintResult make_print(const PrintSoup& soup, const PrintOptions& options, core::JobProgress* progress) {
    const auto start = std::chrono::steady_clock::now();
    PrintResult out;
    const Bounds box = box_of(soup, [&](const PrintSoup::Triangle& t) { return print_cut(soup, t, options); });
    if (box.lo[0] > box.hi[0]) {
        out.error = soup.empty() ? "There is nothing to print: no part of the model has a shape."
                                 : "Nothing of it is solid. Choose Make solid for its see-through or glowing parts.";
        return out;
    }
    if (out.error = print_options_error(options, box.size(), print_separates(soup, options)); !out.error.empty()) return out;
    const int most = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    Crew crew{options.threads > 0 ? std::min(options.threads, 64) : std::clamp(most - 2, 1, 24), progress ? progress->cancel_flag() : nullptr};
    try {
        Maker maker{soup, options, progress, crew, out};
        maker.run(box);
        if (out.pins) out.notes.push_back(pieces_text(out.pins) + " touched nothing and got a pin to the rest.");
        if (out.dropped) out.notes.push_back(pieces_text(out.dropped) + " touched nothing and " + (out.dropped == 1 ? "was" : "were") + " left out.");
        // Loose pieces that were left out can be most of what was seen.
        if (const double tall = std::max(out.check.size_mm[2], out.extra_check.size_mm[2]); out.dropped && tall < 0.8 * options.height_mm) {
            char text[96];
            std::snprintf(text, sizeof text, "Without them it is only %.0f mm high, not %.0f mm.", tall, options.height_mm);
            out.notes.push_back(text);
        }
        if (out.extra_check.pieces > 1) out.notes.push_back("The separate file is " + std::to_string(out.extra_check.pieces) + " separate pieces.");
        if (out.check.pieces > 1) out.notes.push_back("It is " + std::to_string(out.check.pieces) + " separate pieces.");
        out.ok = true;
    } catch (const Stopped&) {
        out = {};
    } catch (const std::bad_alloc&) {
        out = {};
        out.error = "There is not enough memory. Choose a smaller size or thicker walls.";
    } catch (const std::exception& e) {
        out = {};
        out.error = std::string("No body could be made: ") + e.what() + ".";
    }
    out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return out;
}

} // namespace castlemist::exportgltf
