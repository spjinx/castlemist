/// @file
/// @brief Rivers as ribbons and water surfaces as triangles (water_shape.h). The rules are the game's own, read in the
///        program (docs/research/gw2-proofs-maps.md §5, gw2-engine-map-parts.md §3); the code is ours.

#include "castlemist/world/water_shape.h"

#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/world/terrain.h"
#include "castlemist/world/world_scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>

namespace castlemist::world {
namespace {

// The keys of the bags. They are unnamed in the file; what each does was read in the program.
namespace key {
constexpr uint32_t kMaterial = 1513445702, kTexture[3] = {1406692444, 2540474339, 922324174}, kKind = 3024587102,
                   kListTexture = 3606461710, kConstant = 1217373924, kStep = 2473653175, kAcross = 3754497599,
                   kAlong = 3162354043, kTint = 3549653987, kMirror = 2319168776, kOpacity = 1105461858,
                   kTintShare = 1368853074, kPlace = 3015437252;
constexpr uint32_t kScroll[3][2] = {{932142943, 906397571}, {1080178832, 1054433460}, {1228214721, 1202469349}};
constexpr uint32_t kWidth = 3491751234, kSpeed = 3852563619, kEdge = 3561224804, kRoll = 2214885419,
                   kDepthMax = 1775279542, kPicture = 1961373807;
}  // namespace key

constexpr uint32_t kDefaultMaterial = 980466;
constexpr uint32_t kDefaultTexture[3] = {187580, 194237, 980467};
/// The materials made for the three named textures. Every other one a river uses takes a list.
constexpr uint32_t kThreeTextureMaterials[] = {980466, 3686244, 996093};

using Bag = std::vector<castlemist::model::Extractor::MapRivers::Property>;

float as_float(uint64_t v) {
    const uint32_t bits = static_cast<uint32_t>(v);
    float f;
    std::memcpy(&f, &bits, sizeof f);
    return f;
}

/// The last entry of @p k, as a later one replaces an earlier one; null when there is none.
const castlemist::model::Extractor::MapRivers::Property* find(const Bag& bag, uint32_t k) {
    const castlemist::model::Extractor::MapRivers::Property* hit = nullptr;
    for (const auto& p : bag)
        if (p.type == k) hit = &p;
    return hit;
}

void take(const Bag& bag, uint32_t k, float& to) {
    if (const auto* p = find(bag, k)) {
        const float f = as_float(p->val);
        if (std::isfinite(f)) to = f;
    }
}

struct V3 {
    float x = 0, y = 0, z = 0;
    V3 operator+(const V3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(const V3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(float f) const { return {x * f, y * f, z * f}; }
};
float dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(const V3& a, const V3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float length(const V3& a) { return std::sqrt(dot(a, a)); }
V3 unit(const V3& a) {
    const float d = dot(a, a);
    return d < 1e-12f ? V3{} : a * (1.0f / std::sqrt(d));
}
void put(const V3& v, float out[3]) { out[0] = v.x, out[1] = v.y, out[2] = v.z; }

/// One cubic piece of a spline: a + b t + c t^2 + d t^3 for t from 0 to 1.
struct Piece {
    V3 a, b, c, d;
    float len = 0;
    V3 at(float t) const { return a + (b + (c + d * t) * t) * t; }
    V3 slope(float t) const { return b + (c * 2.0f + d * (3.0f * t)) * t; }

    /// The length up to @p t, over 16 chords as the game measures the whole.
    float length_to(float t) const {
        constexpr int kSteps = 16;
        float s = 0;
        V3 p = a;
        for (int i = 1; i <= kSteps; ++i) {
            const V3 q = at(t * static_cast<float>(i) / kSteps);
            s += length(q - p);
            p = q;
        }
        return s;
    }
    /// The t at length @p s from the start: Newton, kept inside a shrinking bracket.
    float param(float s) const {
        if (len <= 0 || s <= 0) return 0;
        if (s >= len) return 1;
        float lo = 0, hi = 1, t = s / len;
        for (int i = 0; i < 32; ++i) {
            const float f = length_to(t) - s;
            if (std::fabs(f) < 0.01f) break;
            (f > 0 ? hi : lo) = t;
            const float speed = length(slope(t));
            const float n = speed > 0 ? t - f / speed : lo;
            t = n > lo && n < hi ? n : 0.5f * (lo + hi);
        }
        return t;
    }
};

/// The piece from @p p1 to @p p2 with @p p0 before and @p p3 after: a Catmull-Rom spline whose knots lie the square
/// root of the distance apart, so it makes no loops where points are close.
Piece piece(const V3& p0, const V3& p1, const V3& p2, const V3& p3) {
    auto knot = [](const V3& a, const V3& b) { return std::pow(dot(b - a, b - a), 0.25f); };
    float d1 = knot(p0, p1), d2 = knot(p1, p2), d3 = knot(p2, p3);
    constexpr float kSmall = 1e-4f;
    if (d2 < kSmall) d2 = 1;
    if (d1 < kSmall) d1 = d2;
    if (d3 < kSmall) d3 = d2;
    const V3 m1 = ((p1 - p0) * (1 / d1) - (p2 - p0) * (1 / (d1 + d2)) + (p2 - p1) * (1 / d2)) * d2;
    const V3 m2 = ((p2 - p1) * (1 / d2) - (p3 - p1) * (1 / (d2 + d3)) + (p3 - p2) * (1 / d3)) * d2;
    Piece s;
    s.a = p1;
    s.b = m1;
    s.c = (p2 - p1) * 3.0f - m1 * 2.0f - m2;
    s.d = (p1 - p2) * 2.0f + m1 + m2;
    s.len = s.length_to(1);
    return s;
}

/// A spline through @p p. Its ends run on straight for 10 units.
std::vector<Piece> spline(const std::vector<V3>& p) {
    constexpr float kEnd = 10;
    const size_t n = p.size();
    const V3 before = p[0] + unit(p[0] - p[1]) * kEnd, after = p[n - 1] + unit(p[n - 1] - p[n - 2]) * kEnd;
    std::vector<Piece> out;
    for (size_t i = 0; i + 1 < n; ++i)
        out.push_back(piece(i ? p[i - 1] : before, p[i], p[i + 1], i + 2 < n ? p[i + 2] : after));
    return out;
}

/// "Up" turned about @p axis by @p degrees: a reach on its side is a waterfall.
V3 rolled_up(const V3& axis, float degrees) {
    const float r = degrees * 3.14159265358979f / 180.0f, c = std::cos(r), s = std::sin(r);
    return V3{axis.x * axis.z * (1 - c) - axis.y * s, axis.y * axis.z * (1 - c) + axis.x * s,
              axis.z * axis.z * (1 - c) + c} * -1.0f;
}

struct ReachNumbers {
    float width = 100, speed = 1, edge = 16, roll = 0, depthMax = 10000;
    uint32_t picture = 0;
};

ReachNumbers reach_numbers(const Bag& bag) {
    ReachNumbers n;
    take(bag, key::kWidth, n.width);
    take(bag, key::kSpeed, n.speed);
    take(bag, key::kEdge, n.edge);
    take(bag, key::kRoll, n.roll);
    take(bag, key::kDepthMax, n.depthMax);
    if (const auto* p = find(bag, key::kPicture)) n.picture = p->strVal;
    if (n.speed == 0) n.speed = 1;   // it is divided by
    return n;
}

}  // namespace

const float* RiverLook::constant(const char* name) const {
    const std::string want = castlemist::model::canonicalTokenName23(name);
    for (const RiverConstant& c : constants)
        if (castlemist::model::decodeToken23(c.token) == want) return c.value;
    return nullptr;
}

RiverLook river_look(const River& r) {
    const Bag& bag = r.properties;
    RiverLook k;
    if (const auto* p = find(bag, key::kKind)) k.kind = static_cast<uint32_t>(p->val);
    if (const auto* p = find(bag, key::kMaterial); p && p->strVal) k.materialFileId = p->strVal;
    take(bag, key::kStep, k.step);
    take(bag, key::kAcross, k.across);
    take(bag, key::kAlong, k.along);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 2; ++j) take(bag, key::kScroll[i][j], k.scroll[i][j]);
    if (const auto* p = find(bag, key::kTint))
        for (int c = 0; c < 3; ++c)   // stored B, G, R
            k.tint[c] = static_cast<float>((p->val >> (8 * (2 - c))) & 0xFF) / 255.0f;
    take(bag, key::kMirror, k.mirror);
    take(bag, key::kOpacity, k.opacity);
    take(bag, key::kTintShare, k.tintShare);
    if (!(k.across > 0)) k.across = 512;
    if (!(k.along > 0)) k.along = 512;
    if (!(k.step >= 1)) k.step = 64;

    std::vector<uint32_t> list;
    std::vector<RiverConstant> constants;
    for (size_t i = 0; i < bag.size(); ++i) {
        if (bag[i].type == key::kListTexture) list.push_back(bag[i].strVal);
        if (bag[i].type != key::kConstant || i + 4 >= bag.size()) continue;
        RiverConstant c;   // this entry is the name, the next four are its numbers
        c.token = static_cast<uint32_t>(bag[i].val);
        for (size_t j = 0; j < 4; ++j) {
            const float f = as_float(bag[i + 1 + j].val);
            c.value[j] = std::isfinite(f) ? f : 0;
        }
        constants.push_back(c);
        i += 4;
    }
    const bool three = std::find(std::begin(kThreeTextureMaterials), std::end(kThreeTextureMaterials),
                                 k.materialFileId) != std::end(kThreeTextureMaterials);
    k.listGuessed = k.kind == 2 && !list.empty() && !three;
    k.ownList = k.kind == 3 || k.listGuessed;
    if (k.ownList) {
        k.textures = std::move(list);
        k.constants = std::move(constants);
        if (const auto* p = find(bag, key::kPlace)) {
            const int64_t at = static_cast<int32_t>(static_cast<uint32_t>(p->val));   // counted from 1
            if (at >= 1 && static_cast<size_t>(at) <= k.textures.size()) k.picturePlace = static_cast<int>(at - 1);
        }
    } else {
        const size_t named = k.kind == 1 ? 2 : 3;
        for (size_t i = 0; i < named; ++i) {
            const auto* p = find(bag, key::kTexture[i]);
            k.textures.push_back(p && p->strVal ? p->strVal : kDefaultTexture[i]);
        }
        k.picturePlace = static_cast<int>(named);
        k.textures.push_back(0);
    }
    k.style = k.constant("glowcol") ? RiverStyle::Glow : k.constant("dpthcol") ? RiverStyle::Glass : RiverStyle::Colour;
    return k;
}

RiverShape river_shape(const River& r, const Terrain* ground) {
    RiverShape out;
    out.look = river_look(r);
    const size_t n = r.points.size() / 3;
    if (n < 3) {   // the game makes no course from two
        out.problem = "fewer than 3 points";
        return out;
    }
    std::vector<V3> centre(n);
    for (size_t i = 0; i < n; ++i) {
        const float* p = &r.points[3 * i];
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) {
            out.problem = "a point that is no place";
            return out;
        }
        centre[i] = {p[0], p[1], p[2]};
    }
    std::vector<ReachNumbers> num(n - 1);
    for (size_t i = 0; i + 1 < n && i < r.reaches.size(); ++i) num[i] = reach_numbers(r.reaches[i]);

    // The banks: half the width to each side of every point, then a spline of their own.
    const std::vector<Piece> mid = spline(centre);
    std::vector<V3> left(n), right(n);
    V3 side{1, 0, 0};
    for (size_t i = 0; i < n; ++i) {
        const size_t at = std::min(i, n - 2);
        const V3 along = unit(i < n - 1 ? mid[i].slope(0) : mid[at].slope(1));
        const V3 s = unit(cross(along, rolled_up(unit(centre[at + 1] - centre[at]), num[at].roll)));
        if (dot(s, s) > 0) side = s;   // straight up or down without a roll has no side: the one before stays
        left[i] = centre[i] + side * (0.5f * num[at].width);
        right[i] = centre[i] - side * (0.5f * num[at].width);
    }
    const std::vector<Piece> bankL = spline(left), bankR = spline(right);

    float run = 0;   // how far the texture has come, units of the file's texture length
    V3 lastN, lastA, lastB;
    bool have = false;
    for (size_t k = 0; k + 1 < n; ++k) {
        const ReachNumbers& a = num[k];
        const ReachNumbers& b = num[std::min(k + 1, n - 2)];
        RiverReachShape shape;
        shape.width = a.width;
        shape.speed = a.speed;
        shape.edge = a.edge;
        shape.roll = a.roll;
        shape.depthMax = a.depthMax;
        shape.depthPicture = a.picture;
        constexpr float kMostSteps = 4096;   // no reach of the game comes near it: only broken numbers do
        const int steps = std::max(1, static_cast<int>(std::min(mid[k].len / out.look.step, kMostSteps)));
        for (int c = 0; c < 3; ++c) shape.lo[c] = 1e30f, shape.hi[c] = -1e30f;
        shape.vertices.reserve(static_cast<size_t>(steps) * 10);
        shape.indices.reserve(static_cast<size_t>(steps) * 24);
        const float stepLen = mid[k].len / static_cast<float>(steps);
        V3 L0 = bankL[k].at(0), R0 = bankR[k].at(0);
        float s0 = 0;
        for (int i = 0; i < steps; ++i) {
            const float part = static_cast<float>(i + 1) / static_cast<float>(steps);
            const V3 L1 = bankL[k].at(bankL[k].param(bankL[k].len * part));
            const V3 R1 = bankR[k].at(bankR[k].param(bankR[k].len * part));
            const float s1 = mid[k].param(mid[k].len * part);
            const V3 A = unit(L0 - R0), B = unit(L1 - L0), N = unit(cross(A, B));
            if (!have) lastN = N, lastA = A, lastB = B, have = true;
            const float run1 = run + stepLen * (1 / a.speed + (1 / b.speed - 1 / a.speed) * s1);
            const float edge[2] = {a.edge + (b.edge - a.edge) * s0, a.edge + (b.edge - a.edge) * s1};
            const float wide[2] = {length(L0 - R0), length(L1 - R1)};
            const uint32_t base = static_cast<uint32_t>(shape.vertices.size());
            for (int j = 0; j < 5; ++j) {
                for (int e = 0; e < 2; ++e) {
                    const float t = static_cast<float>(j) * 0.25f;
                    const V3 p = e ? L1 + (R1 - L1) * t : L0 + (R0 - L0) * t;
                    RiverVertex v;
                    put(p, v.pos);
                    put(e ? N : lastN, v.normal);
                    put(e ? A : lastA, v.side);
                    put(e ? B : lastB, v.flow);
                    v.uv[0] = (0.5f - t) * wide[e] / out.look.across;
                    v.uv[1] = (e ? run1 : run) / out.look.along;
                    if (a.picture) {
                        v.edge = static_cast<uint8_t>(std::lround(std::clamp(edge[e], 0.0f, 255.0f)));
                    } else if (j == 0 || j == 4) {
                        v.alpha = 0;
                    } else if (edge[e] > 0) {
                        const float g = ground ? terrain_height_at(*ground, p.x, p.y) : NAN;   // up is -Z
                        if (std::isfinite(g))
                            v.alpha = static_cast<uint8_t>(std::clamp((g - p.z) / edge[e], 0.0f, 1.0f) * 255.0f);
                    }
                    for (int c = 0; c < 3; ++c) {
                        shape.lo[c] = std::min(shape.lo[c], v.pos[c]);
                        shape.hi[c] = std::max(shape.hi[c], v.pos[c]);
                    }
                    shape.vertices.push_back(v);
                }
            }
            for (uint32_t j = 0; j < 4; ++j) {
                const uint32_t v = base + 2 * j;
                shape.indices.insert(shape.indices.end(), {v + 1, v + 2, v, v + 1, v + 3, v + 2});
            }
            lastN = N, lastA = A, lastB = B;
            L0 = L1, R0 = R1, s0 = s1, run = run1;
        }
        for (const RiverVertex& v : shape.vertices)
            if (!std::isfinite(v.pos[0] + v.pos[1] + v.pos[2] + v.uv[0] + v.uv[1])) {
                out.reaches.clear();
                out.problem = "numbers that give no shape";
                return out;
            }
        out.reaches.push_back(std::move(shape));
    }
    return out;
}

std::vector<uint32_t> outline_triangles(const std::vector<float>& xy) {
    std::vector<uint32_t> ring, out;
    const size_t n = xy.size() / 2;
    auto X = [&](uint32_t i) { return static_cast<double>(xy[2 * i]); };
    auto Y = [&](uint32_t i) { return static_cast<double>(xy[2 * i + 1]); };
    for (uint32_t i = 0; i < n; ++i) {
        if (!std::isfinite(xy[2 * i]) || !std::isfinite(xy[2 * i + 1])) return {};
        if (ring.empty() || X(i) != X(ring.back()) || Y(i) != Y(ring.back())) ring.push_back(i);
    }
    while (ring.size() > 1 && X(ring.front()) == X(ring.back()) && Y(ring.front()) == Y(ring.back())) ring.pop_back();
    double area = 0;
    for (size_t i = 0; i < ring.size(); ++i) {
        const uint32_t a = ring[i], b = ring[(i + 1) % ring.size()];
        area += X(a) * Y(b) - X(b) * Y(a);
    }
    if (ring.size() < 3 || area == 0) return {};
    const double way = area > 0 ? 1 : -1;
    auto turn = [&](uint32_t a, uint32_t b, uint32_t c) {
        return way * ((X(b) - X(a)) * (Y(c) - Y(a)) - (Y(b) - Y(a)) * (X(c) - X(a)));
    };
    // Cut off one corner after the other that points out and has no other corner inside.
    while (ring.size() > 3) {
        bool cut = false;
        for (size_t i = 0; i < ring.size() && !cut; ++i) {
            const uint32_t a = ring[(i + ring.size() - 1) % ring.size()], b = ring[i], c = ring[(i + 1) % ring.size()];
            const double t = turn(a, b, c);
            if (t < 0) continue;
            bool free = true;
            for (uint32_t p : ring)
                if (free && t > 0 && p != a && p != b && p != c && turn(a, b, p) >= 0 && turn(b, c, p) >= 0 && turn(c, a, p) >= 0)
                    free = (X(p) == X(a) && Y(p) == Y(a)) || (X(p) == X(b) && Y(p) == Y(b)) || (X(p) == X(c) && Y(p) == Y(c));
            if (!free) continue;
            if (t > 0) out.insert(out.end(), {a, b, c});
            ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
            cut = true;
        }
        if (!cut) return out;   // the outline crosses itself: what was cut so far stands
    }
    if (turn(ring[0], ring[1], ring[2]) > 0) out.insert(out.end(), ring.begin(), ring.end());
    return out;
}

WaterSurfaceShape water_surface_shape(const std::vector<float>& xy, float z, uint32_t flags, float cell) {
    WaterSurfaceShape s;
    s.z = z;
    s.mayMirror = (flags & 1u) != 0;
    s.softEdge = (flags & 2u) != 0;
    if (!std::isfinite(z)) {
        s.problem = "a height that is no number";
        return s;
    }
    if (xy.size() < 6) {
        s.problem = "fewer than 3 points";
        return s;
    }
    s.indices = outline_triangles(xy);
    if (s.indices.empty()) {
        s.problem = "an outline without an area";
        return s;
    }
    s.points = xy;
    s.lo[0] = s.hi[0] = xy[0], s.lo[1] = s.hi[1] = xy[1];
    for (size_t i = 0; i + 1 < xy.size(); i += 2)
        for (int c = 0; c < 2; ++c) {
            s.lo[c] = std::min(s.lo[c], xy[i + static_cast<size_t>(c)]);
            s.hi[c] = std::max(s.hi[c], xy[i + static_cast<size_t>(c)]);
        }
    if (!s.softEdge || !(cell > 0)) return s;
    // Halve the longest edge until none is longer than a cell. Both sides of an edge cut it at the same place.
    cell = std::max(cell, std::max(s.hi[0] - s.lo[0], s.hi[1] - s.lo[1]) / 160.0f);
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> middles;
    std::vector<std::array<uint32_t, 3>> todo;
    for (size_t i = 0; i + 2 < s.indices.size(); i += 3) todo.push_back({s.indices[i], s.indices[i + 1], s.indices[i + 2]});
    s.indices.clear();
    while (!todo.empty()) {
        const std::array<uint32_t, 3> t = todo.back();
        todo.pop_back();
        auto len = [&](uint32_t a, uint32_t b) {
            return std::hypot(s.points[2 * a] - s.points[2 * b], s.points[2 * a + 1] - s.points[2 * b + 1]);
        };
        int k = 0;
        for (int e = 1; e < 3; ++e)
            if (len(t[e], t[(e + 1) % 3]) > len(t[k], t[(k + 1) % 3])) k = e;
        const uint32_t a = t[k], b = t[(k + 1) % 3], c = t[(k + 2) % 3];
        if (!(len(a, b) > cell)) {
            s.indices.insert(s.indices.end(), {a, b, c});
            continue;
        }
        const auto [it, made] = middles.try_emplace({std::min(a, b), std::max(a, b)}, static_cast<uint32_t>(s.points.size() / 2));
        if (made) {
            const float mx = 0.5f * (s.points[2 * a] + s.points[2 * b]), my = 0.5f * (s.points[2 * a + 1] + s.points[2 * b + 1]);
            s.points.push_back(mx);
            s.points.push_back(my);
        }
        const uint32_t m = it->second;
        todo.push_back({a, m, c});
        todo.push_back({m, b, c});
    }
    return s;
}

void build_water_shapes(WorldScene& s) {
    Water& w = s.water;
    w.riverShapes.clear();
    w.surfaceShapes.clear();
    std::map<std::string, size_t> why;
    size_t drawn = 0, guessed = 0;
    const Terrain* ground = s.terrain.present ? &s.terrain : nullptr;
    for (size_t i = 0; i < w.rivers.size(); ++i) {
        RiverShape r = river_shape(w.rivers[i], ground);
        r.river = i;
        r.ok() ? ++drawn : ++why[r.problem];
        guessed += r.ok() && r.look.listGuessed ? 1 : 0;
        w.riverShapes.push_back(std::move(r));
    }
    if (drawn < w.rivers.size())
        s.warnings.push_back("rive: " + std::to_string(drawn) + " of " + std::to_string(w.rivers.size()) + " rivers have a shape");
    for (const auto& [reason, n] : why) s.warnings.push_back("rive: " + std::to_string(n) + " rivers not drawn: " + reason);
    if (guessed)
        s.warnings.push_back("rive: " + std::to_string(guessed) +
                             " rivers of kind 2 take their own texture list; LIKELY, not proven (gw2-engine-map-parts.md §3)");
    float cell = 96;   // the ground's own cells
    if (!s.terrain.chunks.empty() && s.terrain.chunks[0].samples > 1)
        cell = std::fabs(s.terrain.chunks[0].rect[2] - s.terrain.chunks[0].rect[0]) / static_cast<float>(s.terrain.chunks[0].samples - 1);
    why.clear();
    drawn = 0;
    for (size_t i = 0; i < w.surfaces.size(); ++i) {
        WaterSurfaceShape f = water_surface_shape(w.surfaces[i].points, w.surfaces[i].z, w.surfaces[i].flags, cell);
        f.surface = i;
        f.ok() ? ++drawn : ++why[f.problem];
        w.surfaceShapes.push_back(std::move(f));
    }
    if (drawn < w.surfaces.size())
        s.warnings.push_back("watr: " + std::to_string(drawn) + " of " + std::to_string(w.surfaces.size()) + " extra water surfaces have a shape");
    for (const auto& [reason, n] : why) s.warnings.push_back("watr: " + std::to_string(n) + " surfaces not drawn: " + reason);
}

}  // namespace castlemist::world
