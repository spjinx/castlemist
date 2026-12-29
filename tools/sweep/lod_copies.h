/// @file
/// @brief Meshes of a model that look like a low-detail copy of its other meshes, in the
///        same place, and how the file marks its levels of detail (gw2sweep's last column).
///
/// A measurement only: nothing the viewer or an export draws depends on it. The marked
/// stand-ins (kMeshFlagLodProxy, kMeshFlagLodProxy2) go through the same test, so their hit
/// rate says how far the test can be trusted.

#pragma once

#include "castlemist/extract/model_lod_view.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace castlemist::sweep {

/// A mesh with at most this share of the vertices and of the triangles is "far fewer".
inline constexpr double kCopyShare = 0.5;
/// Two boxes match when each side differs by at most this part of the larger diagonal.
inline constexpr float kCopyBox = 0.05f;
/// A point lies on the other surface when it is nearer than this part of the diagonal.
inline constexpr float kCopyNear = 0.02f;
/// The same for a tight fit: what a second layer a little above the first does not have.
inline constexpr float kCopyTight = 0.004f;
/// The part of the points that must lie on the other surface, both ways.
inline constexpr double kCopyCover = 0.9;

struct LodCopy {
    size_t low = 0;           ///< the mesh with few vertices
    int of = -1;              ///< the mesh it copies; -1: all the other ordinary meshes together
    double lowOn = 0, fullOn = 0;   ///< part of the low mesh's points on the full one, and back
    double lowTight = 0;            ///< lowOn at kCopyTight
    size_t lowPlaces = 0, fullPlaces = 0;   ///< different vertex positions: seams and a second side do not count
    bool anyState = false;          ///< of == -1 only with meshes that other visibility bones switch
};

struct LodSurface {
    std::vector<const ModelMeshCPU*> meshes;
    size_t verts = 0, tris = 0;
    float lo[3] = {INFINITY, INFINITY, INFINITY}, hi[3] = {-INFINITY, -INFINITY, -INFINITY};
    double area = 0;
    void add(const ModelMeshCPU& m) {
        meshes.push_back(&m);
        verts += m.vertices.size(), tris += m.indices.size() / 3;
        for (const GVertex& v : m.vertices)
            for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], (&v.px)[k]), hi[k] = std::max(hi[k], (&v.px)[k]);
        each([&](const float* a, const float* b, const float* c) { area += size(a, b, c); return true; }, meshes.size() - 1);
    }
    float diagonal() const { return std::hypot(hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]); }
    static double size(const float* a, const float* b, const float* c) {
        const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        return 0.5 * std::hypot(double(u[1] * v[2] - u[2] * v[1]), double(u[2] * v[0] - u[0] * v[2]), double(u[0] * v[1] - u[1] * v[0]));
    }
    /// Calls @p f with the corners of every triangle until it returns false.
    template <class F> void each(F f, size_t first = 0) const {
        for (size_t i = first; i < meshes.size(); ++i) {
            const auto& v = meshes[i]->vertices;
            const auto& x = meshes[i]->indices;
            for (size_t t = 0; t + 2 < x.size(); t += 3)
                if (x[t] < v.size() && x[t + 1] < v.size() && x[t + 2] < v.size() &&
                    !f(&v[x[t]].px, &v[x[t + 1]].px, &v[x[t + 2]].px))
                    return;
        }
    }
};

/// The number of different vertex positions. A two-sided layer has every one twice.
inline size_t lod_places(const LodSurface& s) {
    std::set<std::array<float, 3>> seen;
    for (const ModelMeshCPU* m : s.meshes)
        for (const GVertex& v : m->vertices) seen.insert({v.px, v.py, v.pz});
    return seen.size();
}

/// The squared distance from @p p to the triangle a b c (Ericson, Real-Time Collision Detection 5.1.5).
inline float triangle_distance2(const float* p, const float* a, const float* b, const float* c) {
    auto dot = [](const float* u, const float* v) { return u[0] * v[0] + u[1] * v[1] + u[2] * v[2]; };
    auto to = [&](float s, float t) {
        float d2 = 0;
        for (int k = 0; k < 3; ++k) {
            const float d = p[k] - (a[k] + s * (b[k] - a[k]) + t * (c[k] - a[k]));
            d2 += d * d;
        }
        return d2;
    };
    const float ab[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, ac[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    const float ap[3] = {p[0] - a[0], p[1] - a[1], p[2] - a[2]};
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return to(0, 0);
    const float bp[3] = {p[0] - b[0], p[1] - b[1], p[2] - b[2]};
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return to(1, 0);
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return to(d1 - d3 > 0 ? d1 / (d1 - d3) : 0, 0);
    const float cp[3] = {p[0] - c[0], p[1] - c[1], p[2] - c[2]};
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return to(0, 1);
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return to(0, d2 - d6 > 0 ? d2 / (d2 - d6) : 0);
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) {
        const float all = d4 - d3 + (d5 - d6), w = all > 0 ? (d4 - d3) / all : 0;
        return to(1 - w, w);
    }
    const float all = va + vb + vc;
    return all > 0 ? to(vb / all, vc / all) : to(0, 0);
}

/// The part of @p from's surface that lies within @p near of @p on, from up to 200 points
/// spread evenly over the area. Gives up and returns 0 once fewer than @p enough can lie there.
inline double lod_surface_on(const LodSurface& from, const LodSurface& on, float near, double enough = kCopyCover) {
    constexpr int kPoints = 200;
    if (!(from.area > 0) || !(on.area > 0)) return 0;
    std::vector<std::array<float, 3>> points;
    double seen = 0, next = from.area / kPoints / 2;
    from.each([&](const float* a, const float* b, const float* c) {
        const double end = seen + LodSurface::size(a, b, c);
        for (; next < end && points.size() < kPoints; next += from.area / kPoints) {
            // A fixed scatter inside the triangle, so that a big one is not asked at one point only.
            float s = std::fmod(float(points.size()) * 0.7548777f + 0.5f, 1.0f), t = std::fmod(float(points.size()) * 0.5698403f + 0.5f, 1.0f);
            if (s + t > 1) s = 1 - s, t = 1 - t;
            points.push_back({a[0] + s * (b[0] - a[0]) + t * (c[0] - a[0]), a[1] + s * (b[1] - a[1]) + t * (c[1] - a[1]),
                              a[2] + s * (b[2] - a[2]) + t * (c[2] - a[2])});
        }
        seen = end;
        return points.size() < kPoints;
    });
    if (points.empty()) return 0;
    size_t miss = 0;
    const size_t allowed = size_t(double(points.size()) * (1 - enough) + 1e-6);
    for (size_t i = 0; i < points.size() && miss <= allowed; ++i) {
        const float* p = points[i * 7 % points.size()].data();   // 200 and 7 share no factor
        bool hit = false;
        on.each([&](const float* a, const float* b, const float* c) {
            for (int k = 0; k < 3; ++k)
                if (p[k] < std::min({a[k], b[k], c[k]}) - near || p[k] > std::max({a[k], b[k], c[k]}) + near) return true;
            hit = triangle_distance2(p, a, b, c) <= near * near;
            return !hit;
        });
        miss += !hit;
    }
    return miss > allowed ? 0 : 1 - double(miss) / double(points.size());
}

/// The low-detail copies among @p m's meshes, marked stand-ins included. Each mesh is asked
/// against every ordinary mesh with far more vertices, then against all ordinary ones together.
inline std::vector<LodCopy> find_lod_copies(const ModelPreview& m) {
    std::vector<LodSurface> one(m.meshes.size());
    for (size_t i = 0; i < one.size(); ++i)
        if (!m.meshes[i].indices.empty()) one[i].add(m.meshes[i]);
    auto ordinary = [&](size_t i) { return one[i].tris && !castlemist::extract::mesh_is_lod_proxy(m.meshes[i]); };
    auto matches = [&](const LodSurface& low, const LodSurface& full, LodCopy& c) {
        if (double(low.verts) > kCopyShare * double(full.verts) || double(low.tris) > kCopyShare * double(full.tris)) return false;
        const float d = full.diagonal();
        if (!std::isfinite(d) || !(d > 0)) return false;
        for (int k = 0; k < 3; ++k)
            if (std::fabs(low.lo[k] - full.lo[k]) > kCopyBox * d || std::fabs(low.hi[k] - full.hi[k]) > kCopyBox * d) return false;
        c.lowOn = lod_surface_on(low, full, kCopyNear * d);
        if (c.lowOn < kCopyCover) return false;
        c.fullOn = lod_surface_on(full, low, kCopyNear * d);
        if (c.fullOn < kCopyCover) return false;
        c.lowPlaces = lod_places(low), c.fullPlaces = lod_places(full);
        c.lowTight = lod_surface_on(low, full, kCopyTight * d, 0);
        return true;
    };
    std::vector<LodCopy> out;
    for (size_t i = 0; i < one.size(); ++i) {
        if (!one[i].tris) continue;
        LodCopy c;
        c.low = i;
        bool found = false;
        size_t others = 0;
        for (size_t k = 0; k < one.size() && !found; ++k) {
            if (k == i || !ordinary(k)) continue;
            ++others;
            if ((found = matches(one[i], one[k], c))) c.of = int(k);
        }
        for (const bool any : {false, true}) {
            if (found || others < 2) break;
            // First what is on show together with it, then every state of the model.
            LodSurface rest;
            for (size_t k = 0; k < one.size(); ++k)
                if (k != i && ordinary(k) && (any || !m.meshes[k].visBone || m.meshes[k].visBone == m.meshes[i].visBone)) rest.add(m.meshes[k]);
            if (rest.tris) found = matches(one[i], rest, c), c.anyState = any;
        }
        if (found) out.push_back(c);
    }
    return out;
}

} // namespace castlemist::sweep
