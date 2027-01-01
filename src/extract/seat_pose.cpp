/// @file
/// @brief The seat rule (castlemist/extract/seat_pose.h).

#include "castlemist/extract/seat_pose.h"

#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <cmath>

namespace castlemist::extract {

namespace gr = castlemist::granny;

int seat_bone(const std::vector<std::string>& names, uint64_t token) {
    if (!token) return -1;
    for (size_t i = 0; i < names.size(); ++i)
        if (castlemist::model::tokenizeBoneName(names[i]) == token) return static_cast<int>(i);
    return -1;
}

gr::PoseXform without_size(const gr::PoseXform& bone) {
    gr::PoseXform out;
    std::copy(bone.pos, bone.pos + 3, out.pos);
    // The columns are the bone's axes. The two longest are kept, the first of them exactly.
    float axis[3][3], length[3];
    for (int c = 0; c < 3; ++c) {
        for (int r = 0; r < 3; ++r) axis[c][r] = bone.lin[r * 3 + c];
        length[c] = std::sqrt(axis[c][0] * axis[c][0] + axis[c][1] * axis[c][1] + axis[c][2] * axis[c][2]);
    }
    const int least = static_cast<int>(std::min_element(length, length + 3) - length);
    const int a = (least + 1) % 3, b = (least + 2) % 3;
    if (!(length[a] > 1e-6f) || !(length[b] > 1e-6f)) return out;
    const auto cross = [](const float* p, const float* q, float* o) {
        o[0] = p[1] * q[2] - p[2] * q[1];
        o[1] = p[2] * q[0] - p[0] * q[2];
        o[2] = p[0] * q[1] - p[1] * q[0];
    };
    float x[3], y[3], z[3];
    for (int r = 0; r < 3; ++r) x[r] = axis[a][r] / length[a];
    cross(x, axis[b], z);
    const float n = std::sqrt(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
    if (!(n > 1e-6f * length[b])) return out;
    for (float& v : z) v /= n;
    cross(z, x, y);
    for (int r = 0; r < 3; ++r) {
        out.lin[r * 3 + a] = x[r];
        out.lin[r * 3 + b] = y[r];
        out.lin[r * 3 + least] = z[r];
    }
    return out;
}

gr::PoseXform then(const gr::PoseXform& a, const gr::PoseXform& b) {
    gr::PoseXform out;
    gr::detail::poseM3Mul(a.lin, b.lin, out.lin);
    gr::detail::poseM3Vec(a.lin, b.pos, out.pos);
    for (int k = 0; k < 3; ++k) out.pos[k] += a.pos[k];
    return out;
}

gr::PoseXform way_back(const gr::PoseXform& p) {
    gr::PoseXform out;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) out.lin[r * 3 + c] = p.lin[c * 3 + r];
    gr::detail::poseM3Vec(out.lin, p.pos, out.pos);
    for (float& v : out.pos) v = -v;
    return out;
}

gr::PoseXform seat_pose(const SeatPose& seat, const gr::PoseXform* host, const gr::PoseXform* rider) {
    gr::PoseXform move, turn;
    move.pos[0] = -seat.offset[0] - seat.body_offset[0];
    move.pos[1] = -seat.offset[1] - seat.body_offset[1];
    move.pos[2] = seat.offset[2] + seat.body_offset[2];
    constexpr float kRad = 3.14159265358979f / 180.0f;
    const float ax = (seat.turn[0] + seat.body_turn[0]) * kRad, ay = (seat.turn[1] + seat.body_turn[1]) * kRad,
                az = -(seat.turn[2] + seat.body_turn[2]) * kRad;
    const float cx = std::cos(ax), sx = std::sin(ax), cy = std::cos(ay), sy = std::sin(ay), cz = std::cos(az), sz = std::sin(az);
    const float rx[9] = {1, 0, 0, 0, cx, -sx, 0, sx, cx}, ry[9] = {cy, 0, sy, 0, 1, 0, -sy, 0, cy},
                rz[9] = {cz, -sz, 0, sz, cz, 0, 0, 0, 1};
    float xy[9];
    gr::detail::poseM3Mul(ry, rx, xy);
    gr::detail::poseM3Mul(rz, xy, turn.lin);
    const gr::PoseXform at = then(then(host ? without_size(*host) : gr::PoseXform{}, move), turn);
    return rider ? then(at, way_back(without_size(*rider))) : at;
}

void row_matrix(const gr::PoseXform& x, float out[16]) {
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) out[r * 4 + c] = x.lin[c * 3 + r];
        out[r * 4 + 3] = 0.0f;
        out[12 + r] = x.pos[r];
    }
    out[15] = 1.0f;
}

float RiderClock::step(int host_clip, float host_time, float host_length, bool playing, float length) {
    if (host_clip != clip_) {   // the mount does something else; the rider's clip runs on
        if (clip_ == kNone) at_ = host_time;
        clip_ = host_clip;
        last_ = host_time;
    }
    float moved = host_time - last_;
    if (playing && moved < 0.0f) moved += host_length;
    last_ = host_time;
    at_ += moved;
    if (!(length > 1e-4f)) return at_ = 0.0f;
    at_ = std::fmod(at_, length);
    if (at_ < 0.0f) at_ += length;
    return at_;
}

}  // namespace castlemist::extract
