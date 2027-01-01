/// @file
/// @brief castlemist/extract/billboard_pose.h: the client's two turns, and a pose turned by them.

#include "castlemist/extract/billboard_pose.h"

#include <cmath>
#include <cstring>

#include "castlemist/extract/model_types.h"

namespace castlemist::extract {
namespace {

using castlemist::granny::PoseXform;
using castlemist::granny::detail::poseM3Mul;
using castlemist::granny::detail::poseM3Vec;

/// The turn in @p m: its columns at length 1. A column of no length (a flat bone) is made from the others.
void turn_of(const float m[9], float r[9]) {
    float c[3][3];
    bool has[3];
    for (int k = 0; k < 3; ++k) {
        const float len = std::hypot(m[k], m[3 + k], m[6 + k]);
        has[k] = len > 1e-12f && std::isfinite(len);
        for (int i = 0; i < 3; ++i) c[k][i] = has[k] ? m[i * 3 + k] / len : 0.0f;
    }
    for (int k = 0; k < 3; ++k) {
        const int a = (k + 1) % 3, b = (k + 2) % 3;
        if (has[k] || !has[a] || !has[b]) continue;
        for (int i = 0; i < 3; ++i) c[k][i] = c[a][(i + 1) % 3] * c[b][(i + 2) % 3] - c[a][(i + 2) % 3] * c[b][(i + 1) % 3];
        has[k] = true;
    }
    for (int k = 0; k < 3; ++k)
        for (int i = 0; i < 3; ++i) r[i * 3 + k] = c[k][i];
}

void transposed(const float m[9], float t[9]) {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) t[r * 3 + c] = m[c * 3 + r];
}

} // namespace

// The client's 0x140d037a0, which keeps both as 3x4 matrices for column vectors.
BillboardView billboard_view(const float look[3], const float screen_up[3]) {
    BillboardView out;
    const float len = std::hypot(look[0], look[1], look[2]);
    if (!(len > 1e-12f) || !std::isfinite(len)) return out;
    const float v[3] = {-look[0] / len, -look[1] / len, -look[2] / len};   // to the viewer
    float x = v[0], y = v[1];
    if (std::hypot(x, y) < 1e-5f) {
        // Looking down, the picture's top is ahead; looking up, it is behind.
        const float ahead = look[2] > 0 ? 1.0f : -1.0f;
        x = -screen_up[0] * ahead;
        y = -screen_up[1] * ahead;
    }
    const float flat = std::hypot(x, y);
    if (!(flat > 1e-12f) || !std::isfinite(flat)) return out;
    const float rx = y / flat, ry = -x / flat;   // level, across the view
    const float upright[9] = {rx, -ry, 0, ry, rx, 0, 0, 0, 1};
    const float full[9] = {rx, v[0], v[2] * ry, ry, v[1], -v[2] * rx, 0, v[2], rx * v[1] - ry * v[0]};
    std::memcpy(out.upright, upright, sizeof upright);
    std::memcpy(out.full, full, sizeof full);
    return out;
}

BillboardView billboard_in(const BillboardView& view, const float m[16]) {
    // The rows of a row-vector matrix are where the model's axes go: at length 1, the way back.
    const float axes[9] = {m[0], m[4], m[8], m[1], m[5], m[9], m[2], m[6], m[10]};
    float there[9], back[9];
    turn_of(axes, there);
    transposed(there, back);
    BillboardView out;
    poseM3Mul(back, view.upright, out.upright);
    poseM3Mul(back, view.full, out.full);
    return out;
}

BillboardRig::BillboardRig(const std::vector<uint8_t>& kinds, const std::vector<int>& parents) : rig_(kinds.size()) {
    std::vector<int> at(kinds.size(), -1);   // by bone: its place in bones_
    for (size_t i = 0; i < kinds.size() && i < parents.size(); ++i) {
        const int p = parents[i];
        const int up = p >= 0 && p < static_cast<int>(i) ? at[static_cast<size_t>(p)] : -1;
        const uint8_t kind = billboard_kind(kinds[i]);
        if (up < 0 && !kind) continue;
        // One that only follows hangs on the same bone as its parent does.
        const int above = up < 0 ? -1 : bones_[static_cast<size_t>(up)].kind ? up : bones_[static_cast<size_t>(up)].above;
        at[i] = static_cast<int>(bones_.size());
        bones_.push_back({static_cast<int>(i), above, kind});
    }
}

void BillboardRig::turn(Pose& pose, const BillboardView& view) const {
    if (bones_.empty() || pose.size() != rig_) return;
    // Of each bone that turns: the change from its clip's pose, about its place there, and its place now.
    struct Change { float by[9], from[3], to[3]; };
    static thread_local std::vector<Change> changes;
    changes.resize(bones_.size());
    for (size_t k = 0; k < bones_.size(); ++k) {
        const Bone& b = bones_[k];
        PoseXform& x = pose[static_cast<size_t>(b.bone)];
        const PoseXform was = x;
        if (b.above >= 0) {
            const Change& c = changes[static_cast<size_t>(b.above)];
            const float arm[3] = {was.pos[0] - c.from[0], was.pos[1] - c.from[1], was.pos[2] - c.from[2]};
            float moved[3];
            poseM3Vec(c.by, arm, moved);
            for (int i = 0; i < 3; ++i) x.pos[i] = c.to[i] + moved[i];
            if (!b.kind) poseM3Mul(c.by, was.lin, x.lin);
        }
        if (!b.kind) continue;
        // The client puts the turn on the bone's scale; with the turn taken off its matrix, that is what is left.
        float own[9], back[9];
        turn_of(was.lin, own);
        transposed(own, back);
        Change& c = changes[k];
        poseM3Mul(b.kind == kBillboardUpright ? view.upright : view.full, back, c.by);
        std::memcpy(c.from, was.pos, sizeof c.from);
        std::memcpy(c.to, x.pos, sizeof c.to);
        poseM3Mul(c.by, was.lin, x.lin);
    }
}

bool billboards_show(const ModelPreview& model) {
    const BillboardRig rig = BillboardRig::of(model.joints);
    if (!rig.any()) return false;
    std::vector<char> moved(model.joints.size(), 0);
    rig.each_moved([&](size_t b) { moved[b] = 1; });
    for (const ModelMeshCPU& mesh : model.meshes) {
        if (!mesh.hasSkin) continue;
        for (const GVertex& v : mesh.vertices)
            for (int k = 0; k < 4; ++k)
                if (v.bwt[k] > 0 && v.bidx[k] < moved.size() && moved[v.bidx[k]]) return true;
    }
    return false;
}

} // namespace castlemist::extract
