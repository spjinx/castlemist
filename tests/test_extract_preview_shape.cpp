/// @file
/// @brief The material preview's shapes (castlemist/extract/preview_shape.h): their form,
///        their UVs as a viewer sees them, and the ray test against the mesh.

#include "test_framework.h"

#include "castlemist/extract/preview_shape.h"

#include <algorithm>
#include <cmath>

namespace ex = castlemist::extract;
using ex::PreviewShape;

namespace {

using V3 = std::array<float, 3>;
V3 cross(V3 a, V3 b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
float dot(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 pos(const GVertex& v) { return {v.px, v.py, v.pz}; }
V3 normal(const GVertex& v) { return {v.nx, v.ny, v.nz}; }
constexpr PreviewShape kAll[] = {PreviewShape::Sphere, PreviewShape::Box, PreviewShape::Flat};

} // namespace

CM_TEST(preview_shape, every_shape_is_centred_and_fits_the_unit_sphere) {
    for (const PreviewShape shape : kAll) {
        const ModelMeshCPU m = ex::preview_shape_mesh(shape);
        CHECK(!m.vertices.empty() && m.indices.size() % 3 == 0 && !m.indices.empty());
        float far = 0, lo[3] = {9, 9, 9}, hi[3] = {-9, -9, -9}, u0 = 9, u1 = -9, v0 = 9, v1 = -9;
        for (const GVertex& v : m.vertices) {
            const V3 p = pos(v), n = normal(v);
            far = std::max(far, std::sqrt(dot(p, p)));
            CHECK_NEAR(dot(n, n), 1.0, 1e-4);
            for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], p[k]); hi[k] = std::max(hi[k], p[k]); }
            u0 = std::min(u0, v.u); u1 = std::max(u1, v.u);
            v0 = std::min(v0, v.v); v1 = std::max(v1, v.v);
            CHECK(v.uv1[0][0] == v.u && v.uv1[6][1] == v.v);
            // The tangent frame is square, and the bitangent runs with v.
            const V3 t{v.tx, v.ty, v.tz}, b{v.bx, v.by, v.bz};
            CHECK_NEAR(dot(t, n), 0.0, 1e-4);
            CHECK_NEAR(dot(b, n), 0.0, 1e-4);
            CHECK_NEAR(dot(t, b), 0.0, 1e-4);
        }
        CHECK(far <= 1.0001f && far > 0.99f);
        for (int k = 0; k < 3; ++k) CHECK_NEAR(lo[k] + hi[k], 0.0, 1e-4);
        CHECK_NEAR(u0, 0.0, 1e-6);   // the whole texture, once
        CHECK_NEAR(u1, 1.0, 1e-6);
        CHECK_NEAR(v0, 0.0, 1e-6);
        CHECK_NEAR(v1, 1.0, 1e-6);
        for (const uint32_t i : m.indices) CHECK(i < m.vertices.size());
    }
}

CM_TEST(preview_shape, the_sphere_is_round_and_the_box_has_six_whole_faces) {
    for (const GVertex& v : ex::preview_shape_mesh(PreviewShape::Sphere).vertices) {
        CHECK_NEAR(dot(pos(v), pos(v)), 1.0, 1e-4);
        CHECK_NEAR(dot(pos(v), normal(v)), 1.0, 1e-4);
        CHECK_NEAR(v.v, std::acos(std::clamp(v.pz, -1.0f, 1.0f)) / 3.14159265, 1e-3);   // the top of the texture on top
    }
    const ModelMeshCPU box = ex::preview_shape_mesh(PreviewShape::Box);
    CHECK_EQ(box.vertices.size(), size_t(24));
    CHECK_EQ(box.indices.size(), size_t(36));
    V3 sum{};
    for (size_t f = 0; f < 6; ++f) {
        float area = 0;
        for (size_t k = 0; k < 4; ++k) {
            const GVertex& v = box.vertices[f * 4 + k];
            area += (v.u * 2 - 1) * (v.v * 2 - 1);   // the four corners of the square: they cancel
            CHECK(v.u == 0 || v.u == 1);
            CHECK(normal(v) == normal(box.vertices[f * 4]));
            CHECK_NEAR(dot(pos(v), normal(v)), 0.57735, 1e-4);
        }
        CHECK_NEAR(area, 0.0, 1e-6);
        for (size_t k = 0; k < 3; ++k) sum[k] += normal(box.vertices[f * 4])[k];
    }
    CHECK_NEAR(dot(sum, sum), 0.0, 1e-6);   // opposite faces
}

// Screen right = up x forward: text on the texture must read left to right from outside.
CM_TEST(preview_shape, the_texture_is_not_mirrored) {
    for (const PreviewShape shape : kAll) {
        const ModelMeshCPU m = ex::preview_shape_mesh(shape);
        for (size_t i = 0; i < m.indices.size(); i += 3) {
            const GVertex &a = m.vertices[m.indices[i]], &b = m.vertices[m.indices[i + 1]], &c = m.vertices[m.indices[i + 2]];
            const V3 n = normal(a), fwd{-n[0], -n[1], -n[2]};
            const V3 up = std::fabs(n[2]) > 0.95f ? V3{0, 1, 0} : V3{0, 0, 1};
            const V3 right = cross(up, fwd), down = cross(right, fwd);
            CHECK(dot(down, up) < 0);   // the test's own frame
            auto area = [&](auto x, auto y) {
                return (x(b) - x(a)) * (y(c) - y(a)) - (x(c) - x(a)) * (y(b) - y(a));
            };
            const float screen = area([&](const GVertex& v) { return dot(pos(v), right); }, [&](const GVertex& v) { return dot(pos(v), down); });
            const float tex = area([](const GVertex& v) { return v.u; }, [](const GVertex& v) { return v.v; });
            if (std::fabs(screen) > 1e-6f) CHECK(screen * tex > 0);
        }
    }
}

CM_TEST(preview_shape, the_ray_test_agrees_with_the_mesh) {
    for (const PreviewShape shape : kAll) {
        const ModelMeshCPU m = ex::preview_shape_mesh(shape);
        const V3 eye{0.7f, -3.0f, 1.1f};
        int hits = 0;
        for (size_t i = 0; i < m.indices.size(); i += 3) {
            const GVertex &a = m.vertices[m.indices[i]], &b = m.vertices[m.indices[i + 1]], &c = m.vertices[m.indices[i + 2]];
            V3 mid{(a.px + b.px + c.px) / 3, (a.py + b.py + c.py) / 3, (a.pz + b.pz + c.pz) / 3};
            const V3 dir{mid[0] - eye[0], mid[1] - eye[1], mid[2] - eye[2]};
            const V3 want = normal(a);
            if (dot(want, dir) > -0.4f) continue;   // turned away, or grazing
            V3 n{};
            CHECK(ex::preview_shape_hit(shape, eye, dir, n));
            CHECK(dot(n, want) > 0.98f);
            ++hits;
        }
        CHECK(hits > 0);
        V3 n{};
        CHECK_FALSE(ex::preview_shape_hit(shape, eye, {1, 0, 0}, n));
        CHECK_FALSE(ex::preview_shape_hit(shape, eye, {0, -1, 0}, n));   // behind the eye
    }
}
