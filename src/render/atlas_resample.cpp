/// @file
/// @brief The UI atlas bake's CPU resample, dilation and normal-map frame change.
///        See detail/atlas_resample.h.

#include "detail/atlas_resample.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <unordered_map>

namespace castlemist::render::atlas_bake {

using tangent_frame::Direction;
using tangent_frame::GltfTangent;

namespace {

constexpr uint8_t kInside = 255; ///< covered: a triangle has the texel centre strictly inside

/// The covered value of a texel centre only a triangle's tolerance reaches,
/// @p distance texels from it: 254 on its edge, one less per 1/8 texel
/// farther, never below 1.
uint8_t tolerance_level(float distance) {
    return static_cast<uint8_t>(254 - std::min(253L, std::lround(distance * 8.0f)));
}

/// How far (@p px, @p py) is from the segment (@p ax, @p ay)-(@p bx, @p by).
float segment_distance(float px, float py, float ax, float ay, float bx, float by) {
    const float ex = bx - ax, ey = by - ay, len2 = ex * ex + ey * ey;
    const float s = len2 > 0 ? std::clamp(((px - ax) * ex + (py - ay) * ey) / len2, 0.0f, 1.0f) : 0.0f;
    return std::hypot(px - ax - s * ex, py - ay - s * ey);
}

/// Calls @p texel(t, ia, ib, ic, w0, w1, w2, rgba) for every dst texel
/// centre inside (within a small tolerance) each triangle, laid out by
/// @p dstUv on a dstW x dstH grid, and stores the RGBA it sets in @p dst
/// (RGBA8) if the triangle owns the texel; t is the triangle's first index
/// position (its corners are t, t + 1, t + 2) and w0..w2 are its barycentric
/// weights on ia, ib, ic.
///
/// @p covered (dstW x dstH) records who owns a texel: kInside once a
/// triangle has it strictly inside, else tolerance_level of the nearest
/// triangle whose tolerance reached it (1% of that triangle, several texels
/// on a long edge), 0 when none did. A texel strictly inside goes to the
/// last triangle that has it so, and a neighbouring chart's tolerance never
/// overwrites it. Any other texel goes to the nearest triangle, ties to the
/// greater RGBA (compared bytewise), whatever order the triangles and charts
/// come in: chart padding a bilinear read just inside a chart takes is that
/// chart's own, not whichever chart was drawn first.
template <class Texel>
void raster_triangles(const std::vector<std::array<float, 2>>& dstUv, const uint32_t* indices, uint32_t indexCount,
                      int dstW, int dstH, std::vector<uint8_t>& dst, std::vector<uint8_t>& covered, Texel&& texel) {
    for (uint32_t t = 0; t + 2 < indexCount; t += 3) {
        uint32_t ia = indices[t], ib = indices[t + 1], ic = indices[t + 2];
        if (ia >= dstUv.size() || ib >= dstUv.size() || ic >= dstUv.size()) continue;
        float ax = dstUv[ia][0] * dstW, ay = dstUv[ia][1] * dstH;
        float bx = dstUv[ib][0] * dstW, by = dstUv[ib][1] * dstH;
        float cx = dstUv[ic][0] * dstW, cy = dstUv[ic][1] * dstH;
        int x0 = std::max(0, static_cast<int>(std::floor(std::min({ax, bx, cx}))));
        int x1 = std::min(dstW - 1, static_cast<int>(std::ceil(std::max({ax, bx, cx}))));
        int y0 = std::max(0, static_cast<int>(std::floor(std::min({ay, by, cy}))));
        int y1 = std::min(dstH - 1, static_cast<int>(std::ceil(std::max({ay, by, cy}))));
        float denom = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
        if (std::fabs(denom) < 1e-8f) continue; // degenerate triangle in UV space
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                float px = x + 0.5f, py = y + 0.5f;
                float w0 = ((by - cy) * (px - cx) + (cx - bx) * (py - cy)) / denom;
                float w1 = ((cy - ay) * (px - cx) + (ax - cx) * (py - cy)) / denom;
                float w2 = 1.0f - w0 - w1;
                constexpr float kEps = -0.01f; // small tolerance so edge texels aren't missed
                if (w0 < kEps || w1 < kEps || w2 < kEps) continue;
                const size_t at = static_cast<size_t>(y) * dstW + x;
                uint8_t& c = covered[at];
                const uint8_t level = w0 >= 0 && w1 >= 0 && w2 >= 0
                    ? kInside
                    : tolerance_level(std::min({segment_distance(px, py, ax, ay, bx, by),
                                                segment_distance(px, py, bx, by, cx, cy),
                                                segment_distance(px, py, cx, cy, ax, ay)}));
                if (level < kInside && (c == kInside || level < c)) continue;
                uint8_t rgba[4];
                texel(t, ia, ib, ic, w0, w1, w2, rgba);
                if (level < kInside && level == c && std::memcmp(rgba, &dst[at * 4], 4) <= 0) continue;
                std::memcpy(&dst[at * 4], rgba, 4);
                c = level;
            }
        }
    }
}

Direction position(const GVertex& v) { return {v.px, v.py, v.pz}; }
Direction normal(const GVertex& v) { return {v.nx, v.ny, v.nz}; }
Direction operator+(Direction a, Direction b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
float length(Direction v) { return std::sqrt(tangent_frame::dot(v, v)); }

/// @p v without its component along the unit @p n, made unit; false when
/// nothing is left.
bool tangent_part(Direction v, Direction n, Direction& out) {
    out = v - n * tangent_frame::dot(n, v);
    return tangent_frame::normalize_direction(out);
}

/// Per corner (one entry per index): the corner-angle-weighted sums of its
/// triangles' unit dP/du and dP/dv, each projected onto the vertex normal
/// first (see gw2_uv_frame). Corners with identical position, normal and uv
/// share one sum while their triangles' UVs wind the same way, as MikkTSpace
/// welds them and splits them by orientation: on a mirror seam the two sides
/// keep their own gradients instead of cancelling. A triangle without UV area
/// or without geometric area (a line, even one whose UVs span an area) adds
/// nothing, its corner angles meaning nothing there; its corners take the
/// heavier of the two sums on their vertex.
struct UvGradients {
    std::vector<Direction> du, dv;
};

UvGradients uv_gradients(const std::vector<GVertex>& verts, const std::vector<std::array<float, 2>>& uv,
                         const std::vector<uint32_t>& indices) {
    const size_t n = std::min(verts.size(), uv.size());
    std::vector<size_t> group(n);
    std::map<std::array<uint32_t, 8>, size_t> weld;
    for (size_t i = 0; i < n; ++i) {
        const GVertex& v = verts[i];
        const float f[8] = {v.px, v.py, v.pz, v.nx, v.ny, v.nz, uv[i][0], uv[i][1]};
        std::array<uint32_t, 8> key;
        std::memcpy(key.data(), f, sizeof f);
        group[i] = weld.try_emplace(key, weld.size()).first->second;
    }
    // Two sums per welded vertex: 2g for triangles whose (u, v) winds
    // counter-clockwise (det > 0), 2g + 1 for the others.
    UvGradients sum{std::vector<Direction>(weld.size() * 2, Direction{0, 0, 0}),
                    std::vector<Direction>(weld.size() * 2, Direction{0, 0, 0})};
    std::vector<float> weight(weld.size() * 2, 0.0f);
    std::vector<int> side(indices.size() / 3, -1); // per triangle: 0, 1, or -1 when it adds nothing
    for (size_t t = 0; t + 2 < indices.size(); t += 3) {
        const uint32_t c[3] = {indices[t], indices[t + 1], indices[t + 2]};
        if (c[0] >= n || c[1] >= n || c[2] >= n) continue;
        const Direction e1 = position(verts[c[1]]) - position(verts[c[0]]);
        const Direction e2 = position(verts[c[2]]) - position(verts[c[0]]);
        // No geometric area (relative to its edges, so a sliver in float still counts as a line).
        if (!(length(tangent_frame::cross(e1, e2)) > 1e-6f * length(e1) * length(e2))) continue;
        const float du1 = uv[c[1]][0] - uv[c[0]][0], dv1 = uv[c[1]][1] - uv[c[0]][1];
        const float du2 = uv[c[2]][0] - uv[c[0]][0], dv2 = uv[c[2]][1] - uv[c[0]][1];
        const float det = du1 * dv2 - du2 * dv1;
        if (!std::isfinite(det) || det == 0) continue; // no UV gradient
        side[t / 3] = det > 0 ? 0 : 1;
        // dP/du and dP/dv times det; multiplying by its sign keeps the direction.
        const float s = det < 0 ? -1.0f : 1.0f;
        const Direction dPdu = (e1 * dv2 - e2 * dv1) * s;
        const Direction dPdv = (e2 * du1 - e1 * du2) * s;
        for (int k = 0; k < 3; ++k) {
            const GVertex& v = verts[c[k]];
            const Direction nrm = tangent_frame::unit_normal(normal(v));
            Direction a, b, tu, tv;
            if (!tangent_part(position(verts[c[(k + 1) % 3]]) - position(v), nrm, a) ||
                !tangent_part(position(verts[c[(k + 2) % 3]]) - position(v), nrm, b))
                continue;
            const float angle = std::acos(std::clamp(tangent_frame::dot(a, b), -1.0f, 1.0f));
            const size_t g = group[c[k]] * 2 + static_cast<size_t>(side[t / 3]);
            if (tangent_part(dPdu, nrm, tu)) sum.du[g] = sum.du[g] + tu * angle;
            if (tangent_part(dPdv, nrm, tv)) sum.dv[g] = sum.dv[g] + tv * angle;
            weight[g] += angle;
        }
    }
    UvGradients out;
    out.du.resize(indices.size(), Direction{0, 0, 0});
    out.dv.resize(indices.size(), Direction{0, 0, 0});
    for (size_t c = 0; c < indices.size(); ++c) {
        if (indices[c] >= n) continue;
        const size_t g = group[indices[c]] * 2;
        const int sd = c / 3 < side.size() ? side[c / 3] : -1;
        const size_t k = sd >= 0 ? g + static_cast<size_t>(sd) : weight[g + 1] > weight[g] ? g + 1 : g;
        out.du[c] = sum.du[k];
        out.dv[c] = sum.dv[k];
    }
    return out;
}

// ---- MikkTSpace (see uv_tangents) ---------------------------------------------------
// Names follow mikktspace.c: a face's os is its unit dP/ds, orient its
// ORIENT_PRESERVING flag, any its GROUP_WITH_ANY flag.

bool not_zero(float x) { return std::fabs(x) > FLT_MIN; }
bool not_zero(Direction v) { return not_zero(v.x) || not_zero(v.y) || not_zero(v.z); }
Direction mikk_normalize(Direction v) { return v * (1.0f / length(v)); }

struct MikkFace {
    uint32_t tri = 0;          ///< Triangle number in the index list.
    uint32_t v[3] = {};        ///< Vertex indices.
    uint32_t id[3] = {};       ///< Welded vertex ids.
    Direction os{0, 0, 0};     ///< Unit dP/ds, signed by orient; zero when it has no length.
    bool orient = false;       ///< (s, t) winds counter-clockwise: w = +1.
    bool any = true;           ///< No usable gradient: joins any group, adds nothing to its sum.
    int neighbor[3] = {-1, -1, -1}; ///< Across edge k (corner k to k + 1), consistently wound.
    int group[3] = {-1, -1, -1};
};

/// A group's faces are filled in one go, before the next group starts, so
/// they sit together in one list shared by all groups: faces [first, first +
/// count) of it.
struct MikkGroup {
    uint32_t id;               ///< The welded vertex the group sits on.
    bool orient;
    size_t first;
    size_t count;
};

/// mikktspace.c's GetEdge: which edge of @p id joins @p a and @p b, and its
/// two ends in the face's own order.
void mikk_edge(const uint32_t id[3], uint32_t a, uint32_t b, uint32_t& from, uint32_t& to, int& edge) {
    if (id[0] == a || id[0] == b) {
        if (id[1] == a || id[1] == b) { edge = 0; from = id[0]; to = id[1]; }
        else { edge = 2; from = id[2]; to = id[0]; }
    } else {
        edge = 1; from = id[1]; to = id[2];
    }
}

/// mikktspace.c's AssignRecur, from a face already in group @p g whose two
/// neighbours around the group's vertex are @p left and @p right: adds each
/// face reached to the group, then its own two neighbours, while their
/// orientation matches.
///
/// Iterative, in AssignRecur's order: depth first, a face's left neighbour
/// and everything reached through it before its right one. The chain can be
/// as long as the faces around one vertex (a fan of tens of thousands, which
/// xatlas keeps as one chart), too deep to recurse on a 2 MiB stack. @p stack
/// is scratch space. Faces are appended to @p groupFaces, group @p g being
/// the last one started.
void mikk_assign(std::vector<MikkFace>& faces, std::vector<MikkGroup>& groups, std::vector<int>& groupFaces, int g,
                 int left, int right, std::vector<int>& stack) {
    stack.clear();
    // Popped last in, first out: the left neighbour's whole chain goes before the right one.
    if (right >= 0) stack.push_back(right);
    if (left >= 0) stack.push_back(left);
    const uint32_t rep = groups[g].id;
    while (!stack.empty()) {
        const int f = stack.back();
        stack.pop_back();
        MikkFace& face = faces[f];
        const int i = face.id[0] == rep ? 0 : face.id[1] == rep ? 1 : face.id[2] == rep ? 2 : -1;
        if (i < 0 || face.group[i] != -1) continue;
        // The first group to reach a face without a gradient decides its orientation.
        if (face.any && face.group[0] == -1 && face.group[1] == -1 && face.group[2] == -1) face.orient = groups[g].orient;
        if (face.orient != groups[g].orient) continue;
        groupFaces.push_back(f);
        ++groups[g].count;
        face.group[i] = g;
        const int l = face.neighbor[i], r = face.neighbor[i > 0 ? i - 1 : 2];
        if (r >= 0) stack.push_back(r);
        if (l >= 0) stack.push_back(l);
    }
}

/// The basis (T, B, N columns) a reader decodes a texel against at barycentric
/// @p wt of a triangle with per-vertex unit normals @p n and glTF tangents
/// @p tan: MikkTSpace's own contract (mikktspace.h), the bitangent built per
/// vertex as w * (n x t) and all three interpolated without normalizing (the
/// vertex shader of Unity's standard shader builds it so: cross(normal,
/// tangent) * w, not made unit; the Khronos sample viewer may normalize B,
/// which only differs for a stored T that is not perpendicular to N). See
/// bake_normal_map for other readers.
struct Basis {
    Direction t, b, n;
};

Basis reader_basis(const Direction n[3], const GltfTangent tan[3], const float wt[3]) {
    Basis m{{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    for (int k = 0; k < 3; ++k) {
        m.n = m.n + n[k] * wt[k];
        m.t = m.t + tan[k].t * wt[k];
        m.b = m.b + tangent_frame::cross(n[k], tan[k].t) * (tan[k].w * wt[k]);
    }
    return m;
}

uint8_t encode(float c) { return static_cast<uint8_t>(std::clamp(std::lround(c * 127.5f + 127.5f), 0L, 255L)); }

/// raster_uv_transfer for a tangent-space normal map: each texel is decoded
/// against the reader basis of the source frame and re-encoded against that of
/// @p dstFrame. The source side (@p srcUv, @p srcFrame) is per corner, one
/// entry per index; the atlas side (@p normals, @p dstUv, @p dstFrame) per
/// vertex.
void raster_normal_transfer(const ModelTextureCPU& src, const std::vector<Direction>& normals,
                            const std::vector<std::array<float, 2>>& dstUv,
                            const std::vector<std::array<float, 2>>& srcUv,
                            const std::vector<GltfTangent>& srcFrame, const std::vector<GltfTangent>& dstFrame,
                            const std::vector<uint32_t>& indices, std::vector<uint8_t>& dst,
                            std::vector<uint8_t>& covered, int dstW, int dstH) {
    if (srcUv.size() < indices.size() || srcFrame.size() < indices.size() || dstFrame.size() < dstUv.size() ||
        normals.size() < dstUv.size())
        return;
    using tangent_frame::cross;
    using tangent_frame::dot;
    raster_triangles(dstUv, indices.data(), static_cast<uint32_t>(indices.size()), dstW, dstH, dst, covered,
                     [&](uint32_t t, uint32_t ia, uint32_t ib, uint32_t ic, float w0, float w1, float w2, uint8_t out[4]) {
        const float wt[3] = {w0, w1, w2};
        const Direction n[3] = {normals[ia], normals[ib], normals[ic]};
        const GltfTangent ts[3] = {srcFrame[t], srcFrame[t + 1], srcFrame[t + 2]};
        const GltfTangent ta[3] = {dstFrame[ia], dstFrame[ib], dstFrame[ic]};
        float su = 0, sv = 0;
        for (int k = 0; k < 3; ++k) {
            su += srcUv[t + k][0] * wt[k];
            sv += srcUv[t + k][1] * wt[k];
        }
        uint8_t rgba[4];
        sample_wrap(src, su, sv, rgba);
        const Basis s = reader_basis(n, ts, wt), a = reader_basis(n, ta, wt);
        const float cx = rgba[0] / 127.5f - 1.0f, cy = rgba[1] / 127.5f - 1.0f, cz = rgba[2] / 127.5f - 1.0f;
        const Direction world = s.t * cx + s.b * cy + s.n * cz;
        // Solve c.x*T + c.y*B + c.z*N = world in the atlas basis by Cramer's
        // rule; the reader normalizes the result, so only c's direction counts.
        const float det = dot(a.t, cross(a.b, a.n));
        Direction c = std::fabs(det) > 1e-6f * length(a.t) * length(a.b) * length(a.n)
            ? Direction{dot(world, cross(a.b, a.n)), dot(world, cross(a.n, a.t)), dot(world, cross(a.t, a.b))} * (1.0f / det)
            : Direction{dot(world, a.t), dot(world, a.b), dot(world, a.n)};
        if (!tangent_frame::normalize_direction(c)) c = {0, 0, 1};
        out[0] = encode(c.x);
        out[1] = encode(c.y);
        out[2] = encode(c.z);
        out[3] = rgba[3];
    });
}

} // namespace

void sample_wrap(const ModelTextureCPU& tex, float u, float v, uint8_t out[4]) {
    float fu = u - std::floor(u), fv = v - std::floor(v);
    float fx = fu * static_cast<float>(tex.width) - 0.5f, fy = fv * static_cast<float>(tex.height) - 0.5f;
    int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
    float tx = fx - static_cast<float>(x0), ty = fy - static_cast<float>(y0);
    auto wrapIdx = [](int v2, int n) { int m = v2 % n; return m < 0 ? m + n : m; };
    auto texel = [&](int xi, int yi) -> const uint8_t* {
        xi = wrapIdx(xi, tex.width);
        yi = wrapIdx(yi, tex.height);
        return &tex.rgba[(static_cast<size_t>(yi) * static_cast<size_t>(tex.width) + xi) * 4];
    };
    const uint8_t* p00 = texel(x0, y0);
    const uint8_t* p10 = texel(x0 + 1, y0);
    const uint8_t* p01 = texel(x0, y0 + 1);
    const uint8_t* p11 = texel(x0 + 1, y0 + 1);
    for (int c = 0; c < 4; ++c) {
        float top = p00[c] * (1 - tx) + p10[c] * tx;
        float bot = p01[c] * (1 - tx) + p11[c] * tx;
        out[c] = static_cast<uint8_t>(std::clamp(top * (1 - ty) + bot * ty, 0.0f, 255.0f));
    }
}

void raster_uv_transfer(const ModelTextureCPU& src, const std::vector<std::array<float, 2>>& dstUv,
                        const std::vector<std::array<float, 2>>& srcUv, const uint32_t* indices,
                        uint32_t indexCount, std::vector<uint8_t>& dst, std::vector<uint8_t>& covered,
                        int dstW, int dstH) {
    raster_triangles(dstUv, indices, indexCount, dstW, dstH, dst, covered,
                     [&](uint32_t, uint32_t ia, uint32_t ib, uint32_t ic, float w0, float w1, float w2, uint8_t out[4]) {
        float su = w0 * srcUv[ia][0] + w1 * srcUv[ib][0] + w2 * srcUv[ic][0];
        float sv = w0 * srcUv[ia][1] + w1 * srcUv[ib][1] + w2 * srcUv[ic][1];
        sample_wrap(src, su, sv, out);
    });
}

void dilate(std::vector<uint8_t>& dst, std::vector<uint8_t>& covered, int w, int h, int iterations) {
    for (int it = 0; it < iterations; ++it) {
        std::vector<uint8_t> next = covered;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                size_t idx = static_cast<size_t>(y) * w + x;
                if (covered[idx]) continue;
                static const int dxs[4] = {1, -1, 0, 0}, dys[4] = {0, 0, 1, -1};
                for (int d = 0; d < 4; ++d) {
                    int nx = x + dxs[d], ny = y + dys[d];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                    size_t nIdx = static_cast<size_t>(ny) * w + nx;
                    if (!covered[nIdx]) continue;
                    for (int c = 0; c < 4; ++c) dst[idx * 4 + c] = dst[nIdx * 4 + c];
                    next[idx] = 1;
                    break;
                }
            }
        }
        covered = std::move(next);
    }
}

std::vector<GltfTangent> uv_tangents(const std::vector<GVertex>& verts, const std::vector<std::array<float, 2>>& uv,
                                     const std::vector<uint32_t>& indices) {
    // MikkTSpace's default for a corner no group reaches (Blender's port starts every corner so).
    std::vector<GltfTangent> out(indices.size(), GltfTangent{{1, 0, 0}, -1.0f});
    const size_t n = std::min(verts.size(), uv.size());

    // MikkTSpace welds corners whose position, normal and (s, t) are equal.
    // Blender's import keeps twin vertices apart and decodes their normals to
    // different floats (see merge_identical), so there only corners of one
    // vertex weld: the welded id is the vertex.
    std::vector<uint32_t> id(n);
    for (size_t i = 0; i < n; ++i) id[i] = static_cast<uint32_t>(i);

    // Per-face derivatives (mikktspace.c's InitTriInfo). A face with two
    // corners at one position is degenerate and set aside (Blender's
    // degenPrologue).
    std::vector<MikkFace> faces;
    std::vector<uint32_t> degenerate;
    for (size_t t = 0; t + 2 < indices.size(); t += 3) {
        MikkFace f;
        f.tri = static_cast<uint32_t>(t / 3);
        bool inRange = true;
        for (int k = 0; k < 3; ++k) {
            f.v[k] = indices[t + k];
            inRange = inRange && f.v[k] < n;
        }
        if (!inRange) continue;
        for (int k = 0; k < 3; ++k) f.id[k] = id[f.v[k]];
        auto at = [&](int k) { return position(verts[f.v[k]]); };
        auto same = [](Direction a, Direction b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
        if (same(at(0), at(1)) || same(at(0), at(2)) || same(at(1), at(2))) {
            degenerate.push_back(f.tri);
            continue;
        }
        float s[3], tc[3];
        for (int k = 0; k < 3; ++k) { s[k] = uv[f.v[k]][0]; tc[k] = 1.0f - uv[f.v[k]][1]; }
        const Direction d1 = position(verts[f.v[1]]) - position(verts[f.v[0]]);
        const Direction d2 = position(verts[f.v[2]]) - position(verts[f.v[0]]);
        const float t21x = s[1] - s[0], t21y = tc[1] - tc[0], t31x = s[2] - s[0], t31y = tc[2] - tc[0];
        const float area = t21x * t31y - t21y * t31x;
        const Direction os = d1 * t31y - d2 * t21y, ot = d2 * t21x - d1 * t31x;
        f.orient = area > 0;
        if (not_zero(area)) {
            const float sign = f.orient ? 1.0f : -1.0f, lenOs = length(os), lenOt = length(ot);
            if (not_zero(lenOs)) f.os = os * (sign / lenOs);
            if (not_zero(lenOs / std::fabs(area)) && not_zero(lenOt / std::fabs(area))) f.any = false;
        }
        faces.push_back(f);
    }

    // Neighbours across consistently wound edges (BuildNeighborsFast): edges
    // sorted by their welded ends, then face, each paired with the first
    // unpaired one that runs the other way.
    struct Edge {
        uint32_t lo, hi;
        int face;
    };
    std::vector<Edge> edges;
    edges.reserve(faces.size() * 3);
    for (size_t f = 0; f < faces.size(); ++f)
        for (int k = 0; k < 3; ++k) {
            const uint32_t a = faces[f].id[k], b = faces[f].id[(k + 1) % 3];
            edges.push_back({std::min(a, b), std::max(a, b), static_cast<int>(f)});
        }
    std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) {
        return a.lo != b.lo ? a.lo < b.lo : a.hi != b.hi ? a.hi < b.hi : a.face < b.face;
    });
    // Edge @p k's number in its face, and whether the face runs it lo to hi.
    auto run_of = [&](size_t k, int& edge) {
        uint32_t from, to;
        mikk_edge(faces[edges[k].face].id, edges[k].lo, edges[k].hi, from, to, edge);
        return from == edges[k].lo;
    };
    // One run of equal ends at a time. The first unpaired edge of a direction
    // after edge i only moves forward as i does (edges only get paired), so a
    // cursor per direction finds it without rescanning the run: linear in the
    // run, however many faces share a non-manifold edge.
    for (size_t begin = 0, end = 0; begin < edges.size(); begin = end) {
        while (end < edges.size() && edges[end].lo == edges[begin].lo && edges[end].hi == edges[begin].hi) ++end;
        size_t cursor[2] = {begin, begin}; // where a lo-to-hi edge's search resumes, and a hi-to-lo one's
        for (size_t i = begin; i < end; ++i) {
            int ea;
            const bool forward = run_of(i, ea);
            if (faces[edges[i].face].neighbor[ea] != -1) continue;
            size_t& j = cursor[forward ? 0 : 1];
            int eb = -1;
            for (j = std::max(j, i + 1); j < end; ++j)
                if (run_of(j, eb) != forward && faces[edges[j].face].neighbor[eb] == -1) break;
            if (j < end) {
                faces[edges[i].face].neighbor[ea] = edges[j].face;
                faces[edges[j].face].neighbor[eb] = edges[i].face;
            }
        }
    }
    std::vector<Edge>().swap(edges); // no longer needed: free it before the groups

    // Groups: the corners around one welded vertex that are connected through
    // neighbours of one orientation, seeded from faces with a gradient.
    std::vector<MikkGroup> groups;
    std::vector<int> groupFaces, stack;
    groupFaces.reserve(faces.size() * 3);
    for (size_t f = 0; f < faces.size(); ++f) {
        for (int i = 0; i < 3; ++i) {
            if (faces[f].any || faces[f].group[i] != -1) continue;
            const int g = static_cast<int>(groups.size());
            groups.push_back({faces[f].id[i], faces[f].orient, groupFaces.size(), 1});
            groupFaces.push_back(static_cast<int>(f));
            faces[f].group[i] = g;
            mikk_assign(faces, groups, groupFaces, g, faces[f].neighbor[i], faces[f].neighbor[i > 0 ? i - 1 : 2],
                        stack);
        }
    }

    // A group's tangent (EvalTspace, at the default 180-degree threshold every
    // face of a group is one sub-group): the corner-angle-weighted sum of its
    // faces' dP/ds, each projected onto the vertex normal.
    std::vector<Direction> groupTangent(groups.size(), Direction{0, 0, 0});
    for (size_t g = 0; g < groups.size(); ++g) {
        Direction sum{0, 0, 0};
        Direction nrm{0, 0, 1};
        for (size_t k = groups[g].first; k < groups[g].first + groups[g].count; ++k) {
            const MikkFace& f = faces[groupFaces[k]];
            const int i = f.id[0] == groups[g].id ? 0 : f.id[1] == groups[g].id ? 1 : 2;
            nrm = tangent_frame::unit_normal(normal(verts[f.v[i]]));
            if (f.any) continue;
            Direction os = f.os - nrm * tangent_frame::dot(nrm, f.os);
            if (not_zero(os)) os = mikk_normalize(os);
            const Direction p = position(verts[f.v[i]]);
            Direction v1 = position(verts[f.v[i > 0 ? i - 1 : 2]]) - p, v2 = position(verts[f.v[i < 2 ? i + 1 : 0]]) - p;
            v1 = v1 - nrm * tangent_frame::dot(nrm, v1);
            v2 = v2 - nrm * tangent_frame::dot(nrm, v2);
            if (not_zero(v1)) v1 = mikk_normalize(v1);
            if (not_zero(v2)) v2 = mikk_normalize(v2);
            const float angle = std::acos(std::clamp(tangent_frame::dot(v1, v2), -1.0f, 1.0f));
            sum = sum + os * angle;
        }
        // MikkTSpace leaves a zero sum zero; glTF needs a unit vector.
        groupTangent[g] = not_zero(sum) ? mikk_normalize(sum) : tangent_frame::perpendicular(nrm);
    }

    // Welded id -> its first grouped corner, in face order; kNone for none.
    constexpr size_t kNone = SIZE_MAX;
    std::vector<size_t> firstCorner(degenerate.empty() ? 0 : n, kNone);
    for (const MikkFace& f : faces) {
        for (int i = 0; i < 3; ++i) {
            if (f.group[i] < 0) continue;
            const size_t c = static_cast<size_t>(f.tri) * 3 + i;
            out[c] = {groupTangent[f.group[i]], groups[f.group[i]].orient ? 1.0f : -1.0f};
            if (!firstCorner.empty() && firstCorner[f.id[i]] == kNone) firstCorner[f.id[i]] = c;
        }
    }
    // A degenerate face's corner copies the first grouped corner on its welded vertex (DegenEpilogue).
    for (const uint32_t tri : degenerate) {
        for (int i = 0; i < 3; ++i) {
            const size_t first = firstCorner[id[indices[static_cast<size_t>(tri) * 3 + i]]];
            if (first != kNone) out[static_cast<size_t>(tri) * 3 + i] = out[first];
        }
    }
    return out;
}

std::vector<uint32_t> merge_identical(ModelMeshCPU& mesh) {
    const size_t n = mesh.vertices.size();
    // Everything the writer exports for a vertex except its frame, as bytes in @p k.
    auto key = [&](size_t i, std::vector<uint8_t>& k) {
        GVertex g = mesh.vertices[i];
        g.tx = g.ty = g.tz = g.bx = g.by = g.bz = 0;
        for (float* f : {&g.px, &g.py, &g.pz, &g.nx, &g.ny, &g.nz, &g.u, &g.v})
            if (*f == 0) *f = 0; // -0 equals +0, as MikkTSpace compares
        k.resize(sizeof(GVertex));
        std::memcpy(k.data(), &g, sizeof g);
        for (const MorphTargetCPU& m : mesh.morphs) {
            if (m.delta.size() != n * 3) continue;
            const size_t at = k.size();
            k.resize(at + 3 * sizeof(float));
            std::memcpy(k.data() + at, &m.delta[i * 3], 3 * sizeof(float));
        }
    };
    // Keys are found by their hash and compared byte for byte, a kept vertex's
    // key rebuilt when needed rather than stored (150 bytes or more each).
    auto hash = [](const std::vector<uint8_t>& k) {
        uint64_t h = 14695981039346656037ull; // FNV-1a
        for (const uint8_t b : k) h = (h ^ b) * 1099511628211ull;
        return h;
    };
    constexpr uint32_t kNone = UINT32_MAX;
    std::unordered_map<uint64_t, uint32_t> first; // hash -> the first kept vertex with it
    std::vector<uint32_t> sameHash;               // per kept vertex: the next kept one with its hash
    std::vector<uint32_t> remap(n), origin;
    std::vector<uint8_t> k, other;
    first.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        key(i, k);
        const auto [it, added] = first.try_emplace(hash(k), static_cast<uint32_t>(origin.size()));
        uint32_t kept = it->second, last = kNone;
        if (!added) {
            for (; kept != kNone; last = kept, kept = sameHash[kept]) {
                key(origin[kept], other);
                if (other == k) break;
            }
        }
        if (kept == kNone || added) {
            kept = static_cast<uint32_t>(origin.size());
            if (last != kNone) sameHash[last] = kept;
            origin.push_back(static_cast<uint32_t>(i));
            sameHash.push_back(kNone);
        }
        remap[i] = kept;
    }
    if (origin.size() == n) return origin;
    std::vector<GVertex> kept(origin.size());
    for (size_t i = 0; i < origin.size(); ++i) kept[i] = mesh.vertices[origin[i]];
    mesh.vertices = std::move(kept);
    for (uint32_t& i : mesh.indices)
        if (i < n) i = remap[i];
    for (auto& lod : mesh.lodIndices)
        for (uint32_t& i : lod)
            if (i < n) i = remap[i];
    for (MorphTargetCPU& m : mesh.morphs) {
        if (m.delta.size() != n * 3) continue;
        std::vector<float> kept3(origin.size() * 3);
        for (size_t i = 0; i < origin.size(); ++i)
            for (int c = 0; c < 3; ++c) kept3[i * 3 + c] = m.delta[origin[i] * 3 + c];
        m.delta = std::move(kept3);
    }
    mesh.vertexCount = static_cast<uint32_t>(mesh.vertices.size());
    return origin;
}

std::vector<GltfTangent> split_by_tangent(ModelMeshCPU& mesh, const std::vector<GltfTangent>& corners,
                                          std::vector<uint32_t>& origin) {
    const size_t n = mesh.vertices.size();
    origin.resize(n);
    for (size_t i = 0; i < n; ++i) origin[i] = static_cast<uint32_t>(i);
    std::vector<GltfTangent> tangent(n);
    std::vector<uint8_t> named(n, 0); // a corner names the vertex, which then holds its tangent
    auto same = [](const GltfTangent& a, const GltfTangent& b) {
        return a.w == b.w && tangent_frame::dot(a.t, b.t) >= 1.0f - 1e-6f;
    };
    // A corner takes the first of its vertex's tangents that is the same as
    // its own: the vertex's own, else its oldest such copy's. The copies are
    // looked up in a grid of 1/32 cells on the tangent, per vertex and sign of
    // w, not scanned: a vertex where many faces meet with no edge between
    // them (the centre of a fan of separate faces) can have thousands. Two
    // unit tangents that are the same lie within 0.015 of each other in every
    // coordinate, so in the same or a neighbouring cell. A tangent whose
    // length is off unit by more than 1e-4 (none from uv_tangents) has no such
    // bound: it goes in a list of its vertex's own that every search reads,
    // and searches every copy of its vertex itself.
    constexpr uint32_t kNone = UINT32_MAX;
    constexpr uint64_t kOffUnit = 127; // cell coordinate of that list; the grid's run from 30 to 97
    auto unit = [](const Direction& t) {
        const float l = tangent_frame::dot(t, t);
        return std::isfinite(l) && std::fabs(l - 1.0f) <= 1e-4f;
    };
    auto coordinate = [](float x) { return static_cast<uint64_t>(static_cast<int>(std::floor(x * 32.0f)) + 64); };
    auto cell = [](uint32_t v, float w, uint64_t x, uint64_t y, uint64_t z) {
        return static_cast<uint64_t>(v) << 32 | static_cast<uint64_t>(w < 0) << 21 | x << 14 | y << 7 | z;
    };
    std::unordered_map<uint64_t, uint32_t> cellNewest;   // cell -> its newest copy
    std::unordered_map<uint32_t, uint32_t> vertexNewest; // vertex -> its newest copy
    std::vector<uint32_t> cellNext, vertexNext;          // per copy (index - n): the next older one
    auto oldest_same = [&](uint32_t from, const std::vector<uint32_t>& next, const GltfTangent& t, uint32_t best) {
        for (uint32_t k = from; k != kNone; k = next[k - n])
            if (k < best && same(tangent[k], t)) best = k;
        return best;
    };
    auto find_copy = [&](uint32_t v, const GltfTangent& t) {
        uint32_t best = kNone;
        if (!unit(t.t)) {
            const auto it = vertexNewest.find(v);
            return it == vertexNewest.end() ? kNone : oldest_same(it->second, vertexNext, t, best);
        }
        const uint64_t x = coordinate(t.t.x), y = coordinate(t.t.y), z = coordinate(t.t.z);
        for (uint64_t dx = x - 1; dx <= x + 1; ++dx)
            for (uint64_t dy = y - 1; dy <= y + 1; ++dy)
                for (uint64_t dz = z - 1; dz <= z + 1; ++dz) {
                    const auto it = cellNewest.find(cell(v, t.w, dx, dy, dz));
                    if (it != cellNewest.end()) best = oldest_same(it->second, cellNext, t, best);
                }
        const auto it = cellNewest.find(cell(v, t.w, kOffUnit, kOffUnit, kOffUnit));
        return it == cellNewest.end() ? best : oldest_same(it->second, cellNext, t, best);
    };
    for (size_t c = 0; c < mesh.indices.size() && c < corners.size(); ++c) {
        const uint32_t v = mesh.indices[c];
        if (v >= n) continue;
        if (!named[v]) {
            named[v] = 1;
            tangent[v] = corners[c];
            continue;
        }
        if (same(tangent[v], corners[c])) continue;
        const uint32_t match = find_copy(v, corners[c]);
        if (match != kNone) {
            mesh.indices[c] = match;
            continue;
        }
        const uint32_t copy = static_cast<uint32_t>(mesh.vertices.size());
        const GVertex g = mesh.vertices[v];
        mesh.vertices.push_back(g);
        tangent.push_back(corners[c]);
        origin.push_back(v);
        const Direction& t = corners[c].t;
        const uint64_t key = unit(t) ? cell(v, corners[c].w, coordinate(t.x), coordinate(t.y), coordinate(t.z))
                                     : cell(v, corners[c].w, kOffUnit, kOffUnit, kOffUnit);
        uint32_t& newestInCell = cellNewest.try_emplace(key, kNone).first->second;
        cellNext.push_back(newestInCell);
        newestInCell = copy;
        uint32_t& newestOfVertex = vertexNewest.try_emplace(v, kNone).first->second;
        vertexNext.push_back(newestOfVertex);
        newestOfVertex = copy;
        mesh.indices[c] = copy;
    }
    for (size_t i = 0; i < n; ++i)
        if (!named[i]) tangent[i] = {tangent_frame::perpendicular(tangent_frame::unit_normal(normal(mesh.vertices[i]))), 1.0f};
    for (MorphTargetCPU& m : mesh.morphs) {
        if (m.delta.size() != n * 3) continue;
        for (size_t i = n; i < origin.size(); ++i)
            for (int k = 0; k < 3; ++k) m.delta.push_back(m.delta[origin[i] * 3 + k]);
    }
    mesh.vertexCount = static_cast<uint32_t>(mesh.vertices.size());
    return tangent;
}

std::vector<GltfTangent> gw2_uv_frame(const std::vector<GVertex>& verts, const std::vector<std::array<float, 2>>& uv,
                                      const std::vector<uint32_t>& indices) {
    const UvGradients g = uv_gradients(verts, uv, indices);
    std::vector<GltfTangent> out(indices.size(), GltfTangent{{1, 0, 0}, 1.0f});
    for (size_t c = 0; c < indices.size(); ++c) {
        if (indices[c] >= verts.size()) continue;
        Direction t = g.du[c], b = g.dv[c];
        tangent_frame::normalize_direction(t);
        tangent_frame::normalize_direction(b);
        out[c] = tangent_frame::gltf_tangent(normal(verts[indices[c]]), t, b);
    }
    return out;
}

std::vector<std::array<float, 2>> source_uv(const ModelMeshCPU& mesh, const std::vector<std::array<float, 2>>& uv0,
                                            uint8_t set) {
    if (set == 0 || set > 7 || uv0.size() != mesh.vertices.size()) return uv0;
    std::vector<std::array<float, 2>> out(mesh.vertices.size());
    for (size_t i = 0; i < out.size(); ++i) out[i] = {mesh.vertices[i].uv1[set - 1][0], mesh.vertices[i].uv1[set - 1][1]};
    return out;
}

std::vector<uint8_t> bake_normal_map(const ModelTextureCPU* src, std::vector<ModelMeshCPU>& meshes,
                                     const std::vector<std::vector<std::array<float, 2>>>& uv0, uint8_t uvSet,
                                     int w, int h) {
    const bool haveMap = src && src->width > 0 && src->height > 0 &&
                         src->rgba.size() >= static_cast<size_t>(src->width) * src->height * 4;
    std::vector<uint8_t> dst, covered;
    if (haveMap) {
        dst.assign(static_cast<size_t>(w) * h * 4, 0);
        covered.assign(static_cast<size_t>(w) * h, 0);
    }
    for (size_t k = 0; k < meshes.size() && k < uv0.size(); ++k) {
        ModelMeshCPU& mesh = meshes[k];
        if (mesh.vertices.empty() || uv0[k].size() != mesh.vertices.size()) continue;
        // The source side, read only when there is a map to resample. It stays
        // per corner: vertices merged below can differ in it, and a rebuilt
        // frame is per corner already.
        std::vector<GltfTangent> srcFrame;
        std::vector<std::array<float, 2>> sampleUv;
        if (haveMap) {
            const std::vector<std::array<float, 2>> srcUv = source_uv(mesh, uv0[k], uvSet);
            srcFrame = mesh.hasTangents
                ? std::vector<GltfTangent>(mesh.indices.size(), GltfTangent{{1, 0, 0}, 1.0f})
                : gw2_uv_frame(mesh.vertices, srcUv, mesh.indices);
            sampleUv.assign(mesh.indices.size(), {0.0f, 0.0f});
            for (size_t c = 0; c < mesh.indices.size(); ++c) {
                if (mesh.indices[c] >= mesh.vertices.size()) continue;
                const GVertex& v = mesh.vertices[mesh.indices[c]];
                if (mesh.hasTangents)
                    srcFrame[c] = tangent_frame::gltf_tangent(normal(v), {v.tx, v.ty, v.tz}, {v.bx, v.by, v.bz});
                sampleUv[c] = srcUv[mesh.indices[c]];
            }
        }

        merge_identical(mesh);
        std::vector<std::array<float, 2>> atlasUv(mesh.vertices.size());
        for (size_t i = 0; i < atlasUv.size(); ++i) atlasUv[i] = {mesh.vertices[i].u, mesh.vertices[i].v};
        std::vector<uint32_t> origin;
        const std::vector<GltfTangent> dstFrame =
            split_by_tangent(mesh, uv_tangents(mesh.vertices, atlasUv, mesh.indices), origin);
        const size_t n = mesh.vertices.size();
        std::vector<Direction> normals(n);
        std::vector<std::array<float, 2>> dstUv(n);
        for (size_t i = 0; i < n; ++i) {
            normals[i] = tangent_frame::unit_normal(normal(mesh.vertices[i]));
            dstUv[i] = atlasUv[origin[i]];
        }
        if (haveMap)
            raster_normal_transfer(*src, normals, dstUv, sampleUv, srcFrame, dstFrame, mesh.indices, dst, covered, w, h);
        for (size_t i = 0; i < n; ++i) {
            GVertex& v = mesh.vertices[i];
            const Direction t = dstFrame[i].t, b = tangent_frame::cross(normals[i], t) * dstFrame[i].w;
            v.tx = t.x; v.ty = t.y; v.tz = t.z;
            v.bx = b.x; v.by = b.y; v.bz = b.z;
        }
        mesh.hasTangents = true;
    }
    if (haveMap) dilate(dst, covered, w, h, 4);
    return dst;
}

} // namespace castlemist::render::atlas_bake
