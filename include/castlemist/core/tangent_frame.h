#pragma once

#include <algorithm>
#include <cmath>

namespace castlemist::tangent_frame {

struct Direction { float x, y, z; };

inline Direction operator-(Direction a, Direction b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

inline Direction operator*(Direction v, float s) { return {v.x * s, v.y * s, v.z * s}; }

inline float dot(Direction a, Direction b) { return a.x*b.x + a.y*b.y + a.z*b.z; }

inline Direction cross(Direction a, Direction b) {
    return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
}

inline bool normalize(Direction& v) {
    const float length = std::hypot(v.x, v.y, v.z);
    if (!std::isfinite(length) || length <= 1e-6f) return false;
    v = v * (1.0f / length);
    return true;
}

/// For a vector whose length means nothing, such as a derivative numerator:
/// divided by its largest component first, so only a zero or non-finite vector
/// fails. normalize()'s absolute floor stays for stored directions.
inline bool normalize_direction(Direction& v) {
    const float m = std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)});
    if (!std::isfinite(m) || m == 0) return false;
    v = {v.x / m, v.y / m, v.z / m};
    return normalize(v);
}

inline Direction unit_normal(Direction n) {
    return normalize(n) ? n : Direction{0, 0, 1};
}

inline Direction perpendicular(Direction unitNormal) {
    const Direction axis = std::abs(unitNormal.x) < 0.9f ? Direction{1, 0, 0}
                                                         : Direction{0, 1, 0};
    Direction t = axis - unitNormal * dot(axis, unitNormal);
    normalize(t);
    return t;
}

} // namespace castlemist::tangent_frame
