/// @file
/// @brief The little vector arithmetic the pose solvers share (aim_pose.cpp, foot_pose.cpp).
///
/// Model space of the archive: ahead is -Y, up is -Z, the left hand is at +X.

#pragma once

#include <cmath>

#include "castlemist/native/granny_pose.hpp"

namespace castlemist::extract::solver_math {

using castlemist::granny::PoseXform;

struct V3 { float x = 0, y = 0, z = 0; };
inline V3 at(const PoseXform& b) { return {b.pos[0], b.pos[1], b.pos[2]}; }
inline void put(PoseXform& b, V3 v) { b.pos[0] = v.x; b.pos[1] = v.y; b.pos[2] = v.z; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(V3 a) { return std::sqrt(dot(a, a)); }
inline bool finite(V3 a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }
inline bool unit(V3& a) {
    const float l = length(a);
    if (!(l > 1e-6f) || !std::isfinite(l)) return false;
    a = a * (1.0f / l);
    return true;
}

/// The axis and the angle from @p a to @p b; false when there is nothing to turn.
inline bool turn_between(V3 a, V3 b, V3& axis, float& angle) {
    axis = cross(a, b);
    angle = std::atan2(length(axis), dot(a, b));
    return angle > 1e-6f && unit(axis);
}

inline V3 turned(V3 v, V3 axis, float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return v * c + cross(axis, v) * s + axis * (dot(axis, v) * (1 - c));
}

/// One of the bone's axes: column @p c of its matrix.
inline V3 column(const PoseXform& b, int c) { return {b.lin[c], b.lin[3 + c], b.lin[6 + c]}; }
inline void put_column(PoseXform& b, int c, V3 v) { b.lin[c] = v.x; b.lin[3 + c] = v.y; b.lin[6 + c] = v.z; }

} // namespace castlemist::extract::solver_math
