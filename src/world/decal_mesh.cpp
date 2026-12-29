/// @file
/// @brief Projecting map decals onto the terrain and props (decal_mesh.h).

#include "castlemist/world/decal_mesh.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/world/props.h"
#include "castlemist/world/terrain.h"
#include "castlemist/world/world_scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <tuple>
#include <unordered_map>

namespace castlemist::world {
namespace {

float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

void face_cross(const float* a, const float* b, const float* c, float out[3]) {
    const float e[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, f[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    out[0] = e[1] * f[2] - e[2] * f[1];
    out[1] = e[2] * f[0] - e[0] * f[2];
    out[2] = e[0] * f[1] - e[1] * f[0];
}

using P3 = std::array<float, 3>;
struct P3Hash {
    size_t operator()(const P3& p) const {
        size_t h = 0;
        for (float v : p) h = h * 1000003u ^ std::hash<float>{}(v);
        return h;
    }
};

/// Keeps the part of the polygon with sign * p[axis] <= limit.
void clip_axis(std::vector<P3>& poly, std::vector<P3>& tmp, int axis, float sign, float limit) {
    tmp.clear();
    for (size_t i = 0; i < poly.size(); ++i) {
        const P3 &a = poly[i], &b = poly[(i + 1) % poly.size()];
        const float da = limit - sign * a[axis], db = limit - sign * b[axis];
        if (da >= 0) tmp.push_back(a);
        if ((da >= 0) != (db >= 0)) {
            const float t = da / (da - db);
            P3 p;
            for (int k = 0; k < 3; ++k) p[k] = a[k] + (b[k] - a[k]) * t;
            p[axis] = sign * limit;
            tmp.push_back(p);
        }
    }
    poly.swap(tmp);
}

} // namespace

DecalSkip decal_skip(const MapDecal& d) {
    for (int k = 0; k < 3; ++k)
        if (!std::isfinite(d.position[k]) || !std::isfinite(d.rotation[k]) || !std::isfinite(d.extents[k]) || !(d.extents[k] > 0))
            return DecalSkip::BadNumbers;
    for (int k = 0; k < 2; ++k)
        if (!std::isfinite(d.uvScale0[k]) || !std::isfinite(d.uvOffset0[k]) || !std::isfinite(d.uvScale1[k]) ||
            !std::isfinite(d.uvOffset1[k]))
            return DecalSkip::BadNumbers;
    if (d.projection != 0) return DecalSkip::Projection;
    if ((d.flags & kDecalNoTerrain) && (d.flags & kDecalNoProps)) return DecalSkip::NoSurface;
    if (d.flags & kDecalStartsHidden) return DecalSkip::Hidden;
    return DecalSkip::None;
}

DecalAxes decal_axes(const MapDecal& d) {
    float w[16];
    const float zero[3] = {0, 0, 0};
    client_world_matrix(zero, d.rotation, 1.0f, w);
    DecalAxes a;
    for (int r = 0; r < 3; ++r) {
        a.u[r] = -w[r];       // the client turns (-1, 0, 0) and (0, 1, 0); the third is their cross product
        a.v[r] = w[4 + r];
        a.n[r] = -w[8 + r];
    }
    return a;
}

float decal_reach(const MapDecal& d) {
    return std::max({d.extents[0], d.extents[1], d.extents[2]}) * 1.41421354f;
}

void project_decal(const MapDecal& d, const std::vector<float>& tris, DecalMesh& out) {
    const DecalAxes ax = decal_axes(d);
    const float* axis[3] = {ax.u, ax.v, ax.n};
    const bool smooth = (d.flags & kDecalSmoothNormals) != 0;
    // One vertex per place: its picture position follows from it, and so does its normal (the box's, or
    // smooth: the area-weighted sum of its triangles').
    std::unordered_map<P3, uint32_t, P3Hash> known;
    std::vector<P3> poly, tmp, sums;
    std::vector<uint32_t> corner;
    const size_t firstVertex = out.vertices();
    for (size_t t = 0; t + 9 <= tris.size(); t += 9) {
        const float* p = &tris[t];
        poly.clear();
        for (int v = 0; v < 3; ++v) {
            const float r[3] = {p[v * 3] - d.position[0], p[v * 3 + 1] - d.position[1], p[v * 3 + 2] - d.position[2]};
            poly.push_back({dot3(r, ax.u), dot3(r, ax.v), dot3(r, ax.n)});
        }
        bool outside = false;
        for (int k = 0; k < 3 && !outside; ++k)
            outside = std::min({poly[0][k], poly[1][k], poly[2][k]}) > d.extents[k] ||
                      std::max({poly[0][k], poly[1][k], poly[2][k]}) < -d.extents[k];
        if (outside) continue;
        float n[3];
        face_cross(p, p + 3, p + 6, n);
        const float len = std::sqrt(dot3(n, n));
        if (!(len > 0) || dot3(n, ax.n) < 0) continue;
        for (int k = 0; k < 3 && poly.size() >= 3; ++k) {
            clip_axis(poly, tmp, k, 1.0f, d.extents[k]);
            if (poly.size() >= 3) clip_axis(poly, tmp, k, -1.0f, d.extents[k]);
        }
        if (poly.size() < 3) continue;
        corner.clear();
        for (const P3& q : poly) {
            P3 at;
            for (int r = 0; r < 3; ++r) at[r] = d.position[r] + axis[0][r] * q[0] + axis[1][r] * q[1] + axis[2][r] * (q[2] + 1.0f);
            const auto [it, added] = known.try_emplace(at, static_cast<uint32_t>(out.vertices()));
            if (added) {
                out.pos.insert(out.pos.end(), at.begin(), at.end());
                out.nrm.insert(out.nrm.end(), ax.n, ax.n + 3);
                out.raw.push_back(q[0] / (2 * d.extents[0]) + 0.5f);
                out.raw.push_back(q[1] / (2 * d.extents[1]) + 0.5f);
                sums.push_back({});
            }
            for (int r = 0; r < 3; ++r) sums[it->second - firstVertex][r] += n[r];
            corner.push_back(it->second);
        }
        for (size_t k = 2; k < corner.size(); ++k)
            if (corner[0] != corner[k - 1] && corner[k - 1] != corner[k] && corner[k] != corner[0])
                out.idx.insert(out.idx.end(), {corner[0], corner[k - 1], corner[k]});
    }
    if (!smooth) return;
    for (size_t v = firstVertex; v < out.vertices(); ++v) {
        const P3& s = sums[v - firstVertex];
        const float len = std::sqrt(dot3(s.data(), s.data()));
        if (len > 0)
            for (int r = 0; r < 3; ++r) out.nrm[v * 3 + r] = s[r] / len;
    }
}

void decal_terrain_triangles(const Terrain& t, const MapDecal& d, std::vector<float>& tris) {
    const float reach = decal_reach(d);
    const float lo[2] = {d.position[0] - reach, d.position[1] - reach}, hi[2] = {d.position[0] + reach, d.position[1] + reach};
    for (const TerrainChunk& c : t.chunks) {
        if (c.rect[0] > hi[0] || c.rect[2] < lo[0] || c.rect[1] > hi[1] || c.rect[3] < lo[1]) continue;
        const int n = c.samples;
        if (n < 2 || c.heights.size() != static_cast<size_t>(n) * static_cast<size_t>(n)) continue;
        const float sx = (c.rect[2] - c.rect[0]) / static_cast<float>(n - 1), sy = (c.rect[3] - c.rect[1]) / static_cast<float>(n - 1);
        if (!(sx > 0) || !(sy > 0)) continue;
        const auto tile = [n](float v) { return static_cast<int>(std::clamp(v, 0.0f, static_cast<float>(n - 2))); };
        const int i0 = tile((lo[0] - c.rect[0]) / sx), i1 = tile((hi[0] - c.rect[0]) / sx);
        const int j0 = tile((c.rect[3] - hi[1]) / sy), j1 = tile((c.rect[3] - lo[1]) / sy);
        const auto put = [&](int i, int j) {
            tris.push_back(c.rect[0] + static_cast<float>(i) * sx);
            tris.push_back(c.rect[3] - static_cast<float>(j) * sy);
            tris.push_back(c.heights[static_cast<size_t>(j) * static_cast<size_t>(n) + static_cast<size_t>(i)]);
        };
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {
                if (terrain_tile_is_hole(c, i, j)) continue;
                // terrain_grid_indices' NE-SW split, wound the other way: out of the ground is -Z.
                put(i, j), put(i + 1, j), put(i, j + 1);
                put(i + 1, j), put(i + 1, j + 1), put(i, j + 1);
            }
    }
}

void decal_model_triangles(const ModelPreview& m, const float w[16], const MapDecal& d, std::vector<float>& tris) {
    const DecalAxes ax = decal_axes(d);
    const float* axis[3] = {ax.u, ax.v, ax.n};
    const auto to_world = [w](float x, float y, float z, float o[3]) {
        for (int r = 0; r < 3; ++r) o[r] = w[r] * x + w[4 + r] * y + w[8 + r] * z + w[12 + r];
    };
    std::vector<float> at;        // map space
    std::vector<uint8_t> beyond;  // which of the box's six sides the vertex lies past
    for (const ModelMeshCPU& mesh : m.meshes) {
        const size_t nv = mesh.vertices.size();
        at.resize(nv * 3);
        beyond.assign(nv, 0);
        for (size_t v = 0; v < nv; ++v) {
            float* o = &at[v * 3];
            to_world(mesh.vertices[v].px, mesh.vertices[v].py, mesh.vertices[v].pz, o);
            const float r[3] = {o[0] - d.position[0], o[1] - d.position[1], o[2] - d.position[2]};
            for (int k = 0; k < 3; ++k) {
                const float q = dot3(r, axis[k]);
                if (!(q <= d.extents[k])) beyond[v] |= static_cast<uint8_t>(1 << (2 * k));
                if (!(q >= -d.extents[k])) beyond[v] |= static_cast<uint8_t>(2 << (2 * k));
            }
        }
        for (size_t t = 0; t + 3 <= mesh.indices.size(); t += 3) {
            const uint32_t i[3] = {mesh.indices[t], mesh.indices[t + 1], mesh.indices[t + 2]};
            if (i[0] >= nv || i[1] >= nv || i[2] >= nv || (beyond[i[0]] & beyond[i[1]] & beyond[i[2]])) continue;
            const float *a = &at[i[0] * 3], *b = &at[i[1] * 3], *c = &at[i[2] * 3];
            float n[3], vn[3] = {0, 0, 0};
            face_cross(a, b, c, n);
            for (uint32_t k : i) {
                const GVertex& g = mesh.vertices[k];
                for (int r = 0; r < 3; ++r) vn[r] += w[r] * g.nx + w[4 + r] * g.ny + w[8 + r] * g.nz;
            }
            const bool flip = dot3(n, vn) < 0;
            for (const float* p : {a, flip ? c : b, flip ? b : c}) tris.insert(tris.end(), p, p + 3);
        }
    }
}

std::vector<DecalOnProp> decal_props(const WorldScene& s) {
    std::unordered_multimap<uint64_t, uint32_t> named;   // guid -> decal
    const auto& ds = s.extras.decals.decals;
    for (uint32_t k = 0; k < ds.size(); ++k) {
        if (decal_skip(ds[k]) != DecalSkip::None || (ds[k].flags & kDecalNoProps)) continue;
        if (k >= s.extras.decalLooks.size() || !s.extras.decalLooks[k].ok) continue;
        for (uint64_t g : ds[k].propIds)
            if (g) named.emplace(g, k);
    }
    std::vector<DecalOnProp> out;
    if (named.empty()) return out;
    for (uint32_t p = 0; p < s.props.size(); ++p) {
        const auto [a, b] = named.equal_range(s.props[p].guid);
        for (auto it = a; it != b; ++it) out.push_back({s.props[p].model, p, it->second});
    }
    const auto key = [](const DecalOnProp& x) { return std::tuple(x.model, x.decal, x.prop); };
    std::sort(out.begin(), out.end(), [&](const auto& x, const auto& y) { return key(x) < key(y); });
    out.erase(std::unique(out.begin(), out.end(), [&](const auto& x, const auto& y) { return key(x) == key(y); }), out.end());
    return out;
}

void decal_uv(const MapDecal& d, int set, const float raw[2], float uv[2]) {
    const float* scale = set == 0 ? d.uvScale0 : d.uvScale1;
    const float* offset = set == 0 ? d.uvOffset0 : d.uvOffset1;
    for (int k = 0; k < 2; ++k)
        uv[k] = (set == 0 || set == 1) ? ((offset[k] < 0 ? 1.0f - raw[k] : raw[k]) + offset[k]) * scale[k] : raw[k];
}

} // namespace castlemist::world
