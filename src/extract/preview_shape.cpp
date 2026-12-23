/// @file
/// @brief The material preview's sphere, box and square (castlemist/extract/preview_shape.h).

#include "castlemist/extract/preview_shape.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace castlemist::extract {
namespace {

using V3 = std::array<float, 3>;

constexpr float kPi = 3.14159265358979f;
constexpr float kBoxHalf = 0.57735f;   // 1 / sqrt(3): the corners touch the unit sphere
constexpr float kFlatHalf = 0.70710f;  // 1 / sqrt(2): so do the square's

V3 cross(const V3& a, const V3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

GVertex vertex(const V3& p, const V3& n, const V3& t, const V3& b, float u, float v) {
    GVertex g{p[0], p[1], p[2], n[0], n[1], n[2], t[0], t[1], t[2], b[0], b[1], b[2], u, v};
    for (auto& uv : g.uv1) {
        uv[0] = u;
        uv[1] = v;
    }
    return g;
}

/// A square of side 2 * half whose outward normal is n, @p out from the origin.
/// up is the way the texture's top points.
void add_square(ModelMeshCPU& m, const V3& n, const V3& up, float half, float out) {
    const V3 right = cross(n, up);  // up x forward, with forward = -n
    const V3 down{-up[0], -up[1], -up[2]};
    const auto start = static_cast<uint32_t>(m.vertices.size());
    for (int k = 0; k < 4; ++k) {
        const float u = static_cast<float>(k & 1), v = static_cast<float>(k >> 1);
        V3 p;
        for (size_t c = 0; c < 3; ++c) p[c] = n[c] * out + right[c] * (2 * u - 1) * half + down[c] * (2 * v - 1) * half;
        m.vertices.push_back(vertex(p, n, right, down, u, v));
    }
    for (const uint32_t i : {0u, 1u, 2u, 2u, 1u, 3u}) m.indices.push_back(start + i);
}

} // namespace

ModelMeshCPU preview_shape_mesh(PreviewShape shape) {
    ModelMeshCPU m;
    m.hasTangents = true;
    if (shape == PreviewShape::Flat) {
        add_square(m, {0, -1, 0}, {0, 0, 1}, kFlatHalf, 0);
        return m;
    }
    if (shape == PreviewShape::Box) {
        for (const V3& n : {V3{0, -1, 0}, V3{-1, 0, 0}, V3{0, 1, 0}, V3{1, 0, 0}}) add_square(m, n, {0, 0, 1}, kBoxHalf, kBoxHalf);
        add_square(m, {0, 0, 1}, {0, 1, 0}, kBoxHalf, kBoxHalf);    // the lid continues the front face
        add_square(m, {0, 0, -1}, {0, -1, 0}, kBoxHalf, kBoxHalf);
        return m;
    }
    constexpr int kLon = 64, kLat = 40;
    for (int j = 0; j <= kLat; ++j) {
        const float lat = kPi / 2 - kPi * j / kLat;  // from the north pole down, as v runs
        for (int i = 0; i <= kLon; ++i) {
            const float lon = -2 * kPi * i / kLon;   // this way round is left to right on screen
            const V3 n{std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat)};
            const V3 t{std::sin(lon), -std::cos(lon), 0};
            m.vertices.push_back(vertex(n, n, t, cross(n, t), static_cast<float>(i) / kLon, static_cast<float>(j) / kLat));
        }
    }
    for (int j = 0; j < kLat; ++j)
        for (int i = 0; i < kLon; ++i) {
            const auto a = static_cast<uint32_t>(j * (kLon + 1) + i), b = a + kLon + 1;
            m.indices.insert(m.indices.end(), {a, a + 1, b, b, a + 1, b + 1});
        }
    return m;
}

bool preview_shape_hit(PreviewShape shape, const std::array<float, 3>& eye, const std::array<float, 3>& dir,
                       std::array<float, 3>& normal) {
    if (shape == PreviewShape::Sphere) {
        const float a = dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2];
        const float b = eye[0] * dir[0] + eye[1] * dir[1] + eye[2] * dir[2];
        const float c = eye[0] * eye[0] + eye[1] * eye[1] + eye[2] * eye[2] - 1.0f, disc = b * b - a * c;
        if (a <= 0 || disc < 0) return false;
        const float t = (-b - std::sqrt(disc)) / a;
        if (t < 0) return false;
        for (size_t k = 0; k < 3; ++k) normal[k] = eye[k] + t * dir[k];
        return true;
    }
    if (shape == PreviewShape::Flat) {
        if (std::fabs(dir[1]) < 1e-9f) return false;
        const float t = -eye[1] / dir[1];
        if (t < 0 || std::fabs(eye[0] + t * dir[0]) > kFlatHalf || std::fabs(eye[2] + t * dir[2]) > kFlatHalf) return false;
        normal = {0, -1, 0};
        return true;
    }
    // The box: the last of the three slabs the ray enters is the face it meets.
    float near_t = -std::numeric_limits<float>::max(), far_t = std::numeric_limits<float>::max();
    size_t axis = 0;
    for (size_t k = 0; k < 3; ++k) {
        if (std::fabs(dir[k]) < 1e-9f) {
            if (std::fabs(eye[k]) > kBoxHalf) return false;
            continue;
        }
        float t0 = (-kBoxHalf - eye[k]) / dir[k], t1 = (kBoxHalf - eye[k]) / dir[k];
        if (t0 > t1) std::swap(t0, t1);
        if (t0 > near_t) {
            near_t = t0;
            axis = k;
        }
        far_t = std::min(far_t, t1);
    }
    if (near_t > far_t || near_t < 0) return false;
    normal = {0, 0, 0};
    normal[axis] = dir[axis] > 0 ? -1.0f : 1.0f;
    return true;
}

} // namespace castlemist::extract
