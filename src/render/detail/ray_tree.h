/// @file
/// @brief A tree of boxes over triangles, and the walk of a ray through it (soft_light.cpp).
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include <xmmintrin.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stop_token>
#include <utility>
#include <vector>

#include "castlemist/render/soft_light.h"

namespace castlemist::render::soft {

inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator-(V3 a) { return {-a.x, -a.y, -a.z}; }
inline V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

inline constexpr float kFar = 1e30f;

struct Ray {
    V3 from, to, inverse;
    Ray(V3 f, V3 d) : from(f), to(d) {
        const auto inv = [](float v) { return std::fabs(v) < 1e-18f ? std::copysign(1e18f, v) : 1.0f / v; };
        inverse = {inv(d.x), inv(d.y), inv(d.z)};
    }
};

struct RayTree {
    struct Triangle {
        V3 a, ab, ac;
    };
    /// Its corners in a list of vertices, and what it is made of.
    struct Corners {
        uint32_t v[3] = {0, 0, 0}, material = 0;
    };
    /// count 0: a branch, its children are `first` and `first` + 1. Else triangles from `first` on.
    struct alignas(16) Node {
        float lo[3];
        uint32_t first;
        float hi[3];
        uint32_t count;
    };
    static_assert(sizeof(Node) == 32);

    std::vector<Node> nodes;
    std::vector<Triangle> triangles;   ///< fill these two, then build()
    std::vector<Corners> corners;

    /// Splits where the boxes of the two halves, times the triangles in them, are smallest (binned
    /// surface area); deep down it halves, so no way through the tree is longer than the walk's
    /// list. False when stopped. Puts the triangles in another order.
    bool build(const std::stop_token& stop);

    /// Calls @p hit(triangle, distance, b, c) for each triangle the ray meets between @p start and
    /// @p end, near boxes first; it may bring @p end nearer, and true ends the walk.
    template <class F>
    void walk(const Ray& ray, float start, float& end, F&& hit) const {
        if (nodes.empty()) return;
        alignas(16) static constexpr uint32_t kXyz[4] = {~0u, ~0u, ~0u, 0};
        const __m128 mask = _mm_load_ps(reinterpret_cast<const float*>(kXyz));
        const __m128 from = _mm_setr_ps(ray.from.x, ray.from.y, ray.from.z, 0);
        const __m128 inverse = _mm_setr_ps(ray.inverse.x, ray.inverse.y, ray.inverse.z, 0);
        const auto enters = [&](const Node& n) {   // how far away, or kFar
            const __m128 lo = _mm_mul_ps(_mm_sub_ps(_mm_and_ps(_mm_load_ps(n.lo), mask), from), inverse);
            const __m128 hi = _mm_mul_ps(_mm_sub_ps(_mm_and_ps(_mm_load_ps(n.hi), mask), from), inverse);
            __m128 in = _mm_min_ps(lo, hi), out = _mm_max_ps(lo, hi);
            in = _mm_max_ss(_mm_max_ss(in, _mm_shuffle_ps(in, in, 1)), _mm_movehl_ps(in, in));
            out = _mm_min_ss(_mm_min_ss(out, _mm_shuffle_ps(out, out, 1)), _mm_movehl_ps(out, out));
            // A hair more than the box, for what the sums round away.
            const float a = std::max(_mm_cvtss_f32(in) * 0.9999996f, start), b = std::min(_mm_cvtss_f32(out) * 1.0000004f, end);
            return a <= b ? a : kFar;
        };
        struct Later {
            uint32_t node;
            float at;
        } list[72];
        int waiting = 0;
        uint32_t now = 0;
        if (enters(nodes[0]) == kFar) return;
        for (;;) {
            const Node& n = nodes[now];
            if (n.count == 0) {
                float a = enters(nodes[n.first]), b = enters(nodes[n.first + 1]);
                uint32_t near_one = n.first, far_one = n.first + 1;
                if (b < a) {
                    std::swap(a, b);
                    std::swap(near_one, far_one);
                }
                if (a != kFar) {
                    if (b != kFar) list[waiting++] = {far_one, b};
                    now = near_one;
                    continue;
                }
            } else {
                for (uint32_t i = n.first; i < n.first + n.count; ++i) {
                    float d, b, c;
                    if (meets(triangles[i], ray, d, b, c) && d > start && d < end && hit(i, d, b, c)) return;
                }
            }
            do {
                if (waiting == 0) return;
                --waiting;
            } while (list[waiting].at > end);
            now = list[waiting].node;
        }
    }

    /// Möller and Trumbore's test, both sides. @p b and @p c: the parts of the second and third corner.
    static bool meets(const Triangle& t, const Ray& ray, float& distance, float& b, float& c) {
        const V3 p = cross(ray.to, t.ac);
        const float det = dot(t.ab, p);
        if (det == 0.0f) return false;
        const float k = 1.0f / det;
        const V3 s = ray.from - t.a;
        b = dot(s, p) * k;
        if (!(b >= 0.0f && b <= 1.0f)) return false;
        const V3 q = cross(s, t.ab);
        c = dot(ray.to, q) * k;
        if (!(c >= 0.0f && b + c <= 1.0f)) return false;
        distance = dot(t.ac, q) * k;
        return true;
    }
};

} // namespace castlemist::render::soft
