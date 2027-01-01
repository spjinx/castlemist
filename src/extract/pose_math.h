/// @file
/// @brief Vectors, turns and 3x3 matrices of the pose editor (pose_edit.cpp, pose_rig.cpp,
///        pose_file.cpp). Matrices are for column vectors, as granny::PoseXform::lin is.

#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "castlemist/extract/pose_edit.h"

namespace castlemist::extract::pose_math {

using V3 = PoseVec;
using Q = PoseQuat;
using M3 = std::array<float, 9>;

inline constexpr float kPi = 3.14159265358979f;
inline constexpr float kDegree = kPi / 180.0f;

inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator-(V3 a) { return {-a.x, -a.y, -a.z}; }
inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 unit(V3 a, V3 otherwise = {0, 0, 1}) {
    const float l = length(a);
    return l > 1e-7f && std::isfinite(l) ? a * (1.0f / l) : otherwise;
}
inline bool finite(V3 a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }
inline V3 at(const castlemist::granny::PoseXform& x) { return {x.pos[0], x.pos[1], x.pos[2]}; }

/// Of length one, and of the two that mean the same turn the shorter way round.
inline Q unit(Q q) {
    const float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (!(l > 1e-9f) || !std::isfinite(l)) return {};
    const float s = (q.w < 0 ? -1.0f : 1.0f) / l;
    return {q.x * s, q.y * s, q.z * s, q.w * s};
}
inline Q conj(Q q) { return {-q.x, -q.y, -q.z, q.w}; }
/// First @p b, then @p a.
inline Q operator*(Q a, Q b) {
    return {a.w * b.x + b.w * a.x + a.y * b.z - a.z * b.y, a.w * b.y + b.w * a.y + a.z * b.x - a.x * b.z,
            a.w * b.z + b.w * a.z + a.x * b.y - a.y * b.x, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline V3 turned(Q q, V3 v) {
    const V3 u{q.x, q.y, q.z};
    const V3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}
inline Q about(V3 axis, float radians) {
    const float s = std::sin(radians * 0.5f);
    return {axis.x * s, axis.y * s, axis.z * s, std::cos(radians * 0.5f)};
}
/// The shortest turn from @p a to @p b, @p share of it.
inline Q between(V3 a, V3 b, float share = 1.0f) {
    a = unit(a);
    b = unit(b);
    V3 axis = cross(a, b);
    const float s = length(axis), angle = std::atan2(s, dot(a, b));
    if (angle < 1e-6f) return {};
    if (s < 1e-6f) axis = std::fabs(a.x) < 0.9f ? cross(a, V3{1, 0, 0}) : cross(a, V3{0, 1, 0});   // straight back
    return about(unit(axis), angle * share);
}
/// 0 for the same turn; the angle between two small ones is sqrt(8 * this) radians.
inline float differs(Q a, Q b) { return 1.0f - std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w); }
/// As seen in a mirror that swaps left and right.
inline Q mirrored(Q q) { return {q.x, -q.y, -q.z, q.w}; }
inline V3 mirrored(V3 v) { return {-v.x, v.y, v.z}; }

inline M3 matrix(Q q) {
    const float x = q.x, y = q.y, z = q.z, w = q.w;
    return {1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y),
            2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x),
            2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)};
}
inline M3 mul(const float* a, const float* b) {
    M3 o{};
    for (size_t r = 0; r < 3; ++r)
        for (size_t c = 0; c < 3; ++c) o[r * 3 + c] = a[r * 3] * b[c] + a[r * 3 + 1] * b[3 + c] + a[r * 3 + 2] * b[6 + c];
    return o;
}
inline float det(const float* m) {
    return m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
}
/// False for a matrix that flattens.
inline bool inverse(const float* m, M3& o) {
    float size = 0;
    for (int i = 0; i < 9; ++i) size = std::max(size, std::fabs(m[i]));
    const float d = det(m);
    if (!std::isfinite(d) || size < 1e-9f || !(std::fabs(d) > 1e-9f * size * size * size)) return false;
    const float s = 1 / d;
    o = {(m[4] * m[8] - m[5] * m[7]) * s, (m[2] * m[7] - m[1] * m[8]) * s, (m[1] * m[5] - m[2] * m[4]) * s,
         (m[5] * m[6] - m[3] * m[8]) * s, (m[0] * m[8] - m[2] * m[6]) * s, (m[2] * m[3] - m[0] * m[5]) * s,
         (m[3] * m[7] - m[4] * m[6]) * s, (m[1] * m[6] - m[0] * m[7]) * s, (m[0] * m[4] - m[1] * m[3]) * s};
    return true;
}
inline Q quat(const M3& m) {
    const float t = m[0] + m[4] + m[8];
    Q q;
    if (t > 0) {
        const float s = std::sqrt(t + 1) * 2;
        q = {(m[7] - m[5]) / s, (m[2] - m[6]) / s, (m[3] - m[1]) / s, s / 4};
    } else if (m[0] > m[4] && m[0] > m[8]) {
        const float s = std::sqrt(1 + m[0] - m[4] - m[8]) * 2;
        q = {s / 4, (m[1] + m[3]) / s, (m[2] + m[6]) / s, (m[7] - m[5]) / s};
    } else if (m[4] > m[8]) {
        const float s = std::sqrt(1 + m[4] - m[0] - m[8]) * 2;
        q = {(m[1] + m[3]) / s, s / 4, (m[5] + m[7]) / s, (m[2] - m[6]) / s};
    } else {
        const float s = std::sqrt(1 + m[8] - m[0] - m[4]) * 2;
        q = {(m[2] + m[6]) / s, (m[5] + m[7]) / s, s / 4, (m[3] - m[1]) / s};
    }
    return unit(q);
}
/// The turn in @p m without its stretch. False for a bone that is shrunk to nothing or turned
/// inside out: it has none.
inline bool turn_in(M3 m, Q& out) {
    float size = 0;
    for (const float v : m) size = std::max(size, std::fabs(v));
    const float d = det(m.data());
    if (!std::isfinite(size) || size < 1e-6f || !(d > 1e-7f * size * size * size)) return false;
    for (float& v : m) v /= std::cbrt(d);
    for (int i = 0; i < 24; ++i) {   // the mean of a matrix and its inverse's transpose goes to the turn
        M3 inv;
        if (!inverse(m.data(), inv)) return false;
        float change = 0;
        M3 next;
        for (size_t r = 0; r < 3; ++r)
            for (size_t c = 0; c < 3; ++c) {
                next[r * 3 + c] = 0.5f * (m[r * 3 + c] + inv[c * 3 + r]);
                change = std::max(change, std::fabs(next[r * 3 + c] - m[r * 3 + c]));
            }
        m = next;
        if (change < 1e-6f) break;
    }
    out = quat(m);
    return true;
}

} // namespace castlemist::extract::pose_math
