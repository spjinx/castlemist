/// @file
/// @brief CollisionIndex: XY grid over map-space triangles, DDA ray cast.

#include "castlemist/world/collision.h"
#include "castlemist/world/terrain.h"
#include "castlemist/world/walk.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace castlemist::world {

namespace {

/// Moller-Trumbore, both faces. Returns t or a negative value on a miss.
float intersect(const float* o, const float* d, const float* tri) {
    const float* a = tri;
    const float e1[3] = {tri[3] - a[0], tri[4] - a[1], tri[5] - a[2]};
    const float e2[3] = {tri[6] - a[0], tri[7] - a[1], tri[8] - a[2]};
    const float p[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
    const float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
    if (std::fabs(det) < 1e-12f) return -1;
    const float inv = 1.0f / det;
    const float s[3] = {o[0] - a[0], o[1] - a[1], o[2] - a[2]};
    const float u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * inv;
    if (u < 0 || u > 1) return -1;
    const float q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
    const float v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
    if (v < 0 || u + v > 1) return -1;
    return (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
}

void add_terrain(const WorldScene& scene, std::vector<float>& out, std::vector<uint32_t>& things) {
    uint32_t thing = static_cast<uint32_t>(scene.collision.instances.size());
    for (const TerrainChunk& c : scene.terrain.chunks) {
        things.resize(out.size() / 9, thing++);
        const int n = c.samples;
        if (n < 2 || c.heights.size() < (size_t)n * (size_t)n) continue;
        const float dx = (c.rect[2] - c.rect[0]) / (n - 1), dy = (c.rect[3] - c.rect[1]) / (n - 1);
        auto at = [&](int i, int j, float* p) {
            p[0] = c.rect[0] + i * dx;
            p[1] = c.rect[3] - j * dy;
            p[2] = c.heights[(size_t)j * n + i];
        };
        for (int j = 0; j + 1 < n; ++j) {
            for (int i = 0; i + 1 < n; ++i) {
                // a hole tile is not drawn (world_view.cpp) nor exported (world_cell.cpp): no ground. The
                // same predicate decides all three (terrain_tile_is_hole).
                if (terrain_tile_is_hole(c, i, j)) continue;
                float p00[3], p10[3], p01[3], p11[3];
                at(i, j, p00); at(i + 1, j, p10); at(i, j + 1, p01); at(i + 1, j + 1, p11);
                // NE-SW, the client's ground query (zone_scatter.cpp Ground::height:
                // 4535 / 4535 collider z; final review I2). The export and the Map
                // Window split the same way.
                for (const float* v : {p00, p10, p01, p10, p11, p01}) out.insert(out.end(), v, v + 3);
            }
        }
    }
    things.resize(out.size() / 9, thing);
}

} // namespace

CollisionIndex CollisionIndex::build(const WorldScene& scene, bool includeTerrain) {
    CollisionIndex idx;
    for (size_t i = 0; i < scene.collision.instances.size(); ++i) {
        collision_instance_triangles(scene, i, idx.tris_, &idx.surfaces_);
        idx.things_.resize(idx.tris_.size() / 9, static_cast<uint32_t>(i));
    }
    idx.collisionCount_ = idx.tris_.size() / 9;
    if (includeTerrain) add_terrain(scene, idx.tris_, idx.things_);
    idx.finish();
    return idx;
}

CollisionIndex CollisionIndex::from_triangles(const std::vector<float>& collisionTris,
                                              const std::vector<float>& terrainTris,
                                              const std::vector<uint32_t>& things) {
    CollisionIndex idx;
    idx.tris_.assign(collisionTris.begin(), collisionTris.begin() + collisionTris.size() / 9 * 9);
    idx.collisionCount_ = idx.tris_.size() / 9;
    idx.tris_.insert(idx.tris_.end(), terrainTris.begin(), terrainTris.begin() + terrainTris.size() / 9 * 9);
    idx.things_ = things;
    idx.finish();
    return idx;
}

void CollisionIndex::finish() {
    const size_t n = tris_.size() / 9;
    if (n == 0) return;
    for (int a = 0; a < 3; ++a) { lo_[a] = std::numeric_limits<float>::max(); hi_[a] = std::numeric_limits<float>::lowest(); }
    for (size_t k = 0; k < tris_.size(); k += 3)
        for (int a = 0; a < 3; ++a) { lo_[a] = std::min(lo_[a], tris_[k + a]); hi_[a] = std::max(hi_[a], tris_[k + a]); }

    const float ex = hi_[0] - lo_[0], ey = hi_[1] - lo_[1];
    const float div = std::clamp(std::sqrt((float)n / 4.0f), 1.0f, 1024.0f);
    cell_ = std::max(ex, ey) / div;
    if (!(cell_ > 0)) cell_ = 1;
    nx_ = std::max(1, (int)std::floor(ex / cell_) + 1);
    ny_ = std::max(1, (int)std::floor(ey / cell_) + 1);

    auto range = [&](size_t t, int& x0, int& x1, int& y0, int& y1) {
        const float* v = &tris_[t * 9];
        const float mnx = std::min({v[0], v[3], v[6]}), mxx = std::max({v[0], v[3], v[6]});
        const float mny = std::min({v[1], v[4], v[7]}), mxy = std::max({v[1], v[4], v[7]});
        x0 = std::clamp((int)std::floor((mnx - lo_[0]) / cell_), 0, nx_ - 1);
        x1 = std::clamp((int)std::floor((mxx - lo_[0]) / cell_), 0, nx_ - 1);
        y0 = std::clamp((int)std::floor((mny - lo_[1]) / cell_), 0, ny_ - 1);
        y1 = std::clamp((int)std::floor((mxy - lo_[1]) / cell_), 0, ny_ - 1);
    };

    // Two passes: count, then fill (CSR layout).
    cellStart_.assign((size_t)nx_ * ny_ + 1, 0);
    for (size_t t = 0; t < n; ++t) {
        int x0, x1, y0, y1;
        range(t, x0, x1, y0, y1);
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) ++cellStart_[(size_t)y * nx_ + x + 1];
    }
    for (size_t c = 1; c < cellStart_.size(); ++c) cellStart_[c] += cellStart_[c - 1];
    cellTris_.resize(cellStart_.back());
    std::vector<uint32_t> fill(cellStart_.begin(), cellStart_.end() - 1);
    for (size_t t = 0; t < n; ++t) {
        int x0, x1, y0, y1;
        range(t, x0, x1, y0, y1);
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) cellTris_[fill[(size_t)y * nx_ + x]++] = (uint32_t)t;
    }
}

size_t CollisionIndex::triangle_count(uint8_t mask) const {
    const size_t total = tris_.size() / 9;
    size_t n = 0;
    if (mask & kHitCollision) n += collisionCount_;
    if (mask & kHitTerrain) n += total - collisionCount_;
    return n;
}

void CollisionIndex::bounds(float lo[3], float hi[3]) const {
    for (int a = 0; a < 3; ++a) { lo[a] = lo_[a]; hi[a] = hi_[a]; }
}

void CollisionIndex::triangles_in(const float lo[3], const float hi[3], std::vector<uint32_t>& out) const {
    out.clear();
    if (tris_.empty()) return;
    int from[2], to[2];
    const int cells[2] = {nx_, ny_};
    for (int a = 0; a < 2; ++a) {
        from[a] = std::max(0, static_cast<int>(std::floor((lo[a] - lo_[a]) / cell_)));
        to[a] = std::min(cells[a] - 1, static_cast<int>(std::floor((hi[a] - lo_[a]) / cell_)));
    }
    for (int y = from[1]; y <= to[1]; ++y)
        for (int x = from[0]; x <= to[0]; ++x) {
            const size_t c = static_cast<size_t>(y) * nx_ + x;
            for (uint32_t k = cellStart_[c]; k < cellStart_[c + 1]; ++k) {
                const float* v = triangle(cellTris_[k]);
                bool meets = true;
                for (int a = 0; a < 3 && meets; ++a)
                    meets = std::min({v[a], v[a + 3], v[a + 6]}) <= hi[a] && std::max({v[a], v[a + 3], v[a + 6]}) >= lo[a];
                if (meets && !away(cellTris_[k])) out.push_back(cellTris_[k]);
            }
        }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
}

std::optional<RayHit> CollisionIndex::raycast(const float origin[3], const float dir[3], float maxT,
                                              uint8_t mask, const std::vector<uint8_t>* through) const {
    if (tris_.empty() || !(maxT > 0)) return std::nullopt;
    const float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (!(len > 0)) return std::nullopt;
    const float d[3] = {dir[0] / len, dir[1] / len, dir[2] / len};

    float bestT = maxT;
    int bestTri = -1;
    auto test_cell = [&](int cx, int cy) {
        const size_t c = (size_t)cy * nx_ + cx;
        for (uint32_t k = cellStart_[c]; k < cellStart_[c + 1]; ++k) {
            const uint32_t t = cellTris_[k];
            const bool isColl = t < collisionCount_;
            if (!(mask & (isColl ? kHitCollision : kHitTerrain)) || away(t)) continue;
            if (through && thing(t) < through->size() && (*through)[thing(t)]) continue;
            const float h = intersect(origin, d, &tris_[(size_t)t * 9]);
            if (h >= 0 && h <= bestT) { bestT = h; bestTri = (int)t; }
        }
    };

    // Clip the ray's XY projection to the grid, giving the entry t.
    float tEnter = 0, tExit = maxT;
    for (int a = 0; a < 2; ++a) {
        const float extent = (a == 0 ? nx_ : ny_) * cell_;
        if (std::fabs(d[a]) < 1e-12f) {
            if (origin[a] < lo_[a] || origin[a] > lo_[a] + extent) return std::nullopt;
        } else {
            float t0 = (lo_[a] - origin[a]) / d[a], t1 = (lo_[a] + extent - origin[a]) / d[a];
            if (t0 > t1) std::swap(t0, t1);
            tEnter = std::max(tEnter, t0);
            tExit = std::min(tExit, t1);
        }
    }
    if (tEnter > tExit) return std::nullopt;

    const bool vertical = std::fabs(d[0]) < 1e-12f && std::fabs(d[1]) < 1e-12f;
    if (vertical) {
        test_cell(std::clamp((int)std::floor((origin[0] - lo_[0]) / cell_), 0, nx_ - 1),
                  std::clamp((int)std::floor((origin[1] - lo_[1]) / cell_), 0, ny_ - 1));
    } else {
        const float sx = origin[0] + d[0] * tEnter, sy = origin[1] + d[1] * tEnter;
        int cx = std::clamp((int)std::floor((sx - lo_[0]) / cell_), 0, nx_ - 1);
        int cy = std::clamp((int)std::floor((sy - lo_[1]) / cell_), 0, ny_ - 1);
        const float inf = std::numeric_limits<float>::infinity();
        const int stepX = d[0] > 0 ? 1 : -1, stepY = d[1] > 0 ? 1 : -1;
        float tMaxX = inf, tMaxY = inf, tDeltaX = inf, tDeltaY = inf;
        if (std::fabs(d[0]) >= 1e-12f) {
            tDeltaX = cell_ / std::fabs(d[0]);
            tMaxX = (lo_[0] + (cx + (stepX > 0 ? 1 : 0)) * cell_ - origin[0]) / d[0];
        }
        if (std::fabs(d[1]) >= 1e-12f) {
            tDeltaY = cell_ / std::fabs(d[1]);
            tMaxY = (lo_[1] + (cy + (stepY > 0 ? 1 : 0)) * cell_ - origin[1]) / d[1];
        }
        float entry = tEnter;
        while (entry <= bestT) {
            test_cell(cx, cy);
            if (tMaxX < tMaxY) { entry = tMaxX; cx += stepX; tMaxX += tDeltaX; }
            else               { entry = tMaxY; cy += stepY; tMaxY += tDeltaY; }
            if (cx < 0 || cx >= nx_ || cy < 0 || cy >= ny_) break;
        }
    }

    if (bestTri < 0) return std::nullopt;
    RayHit hit;
    hit.t = bestT;
    for (int a = 0; a < 3; ++a) hit.point[a] = origin[a] + d[a] * bestT;
    hit.source = (size_t)bestTri < collisionCount_ ? HitSource::Collision : HitSource::Terrain;
    hit.thing = thing((uint32_t)bestTri);
    if ((size_t)bestTri < surfaces_.size()) hit.surface = surfaces_[(size_t)bestTri];
    const float* v = &tris_[(size_t)bestTri * 9];
    const float e1[3] = {v[3] - v[0], v[4] - v[1], v[5] - v[2]}, e2[3] = {v[6] - v[0], v[7] - v[1], v[8] - v[2]};
    float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (nl > 0) for (float& c : n) c /= nl;
    if (n[0] * d[0] + n[1] * d[1] + n[2] * d[2] > 0) for (float& c : n) c = -c;
    for (int a = 0; a < 3; ++a) hit.normal[a] = n[a];
    return hit;
}

} // namespace castlemist::world
