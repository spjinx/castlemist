/// @file
/// @brief The camera of Tools > Mounts and more (detail/mount_view.h).

#include "detail/mount_view.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>

#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/gw2model_types.hpp"

namespace castlemist::ui::shell {
namespace {

constexpr size_t kPointsOfPose = 1500;
constexpr int kMoments = 8;          // of a move
constexpr float kPerson = 80.0f;     // tall: a letter that goes this far is still followed whole
constexpr float kRoom = 1.08f;       // a little air around it
constexpr float kOutside = 0.04f;    // of the points: a tail's tip may leave the picture

std::vector<granny::PoseBone> bones_of(const ModelPreview& m) {
    std::vector<granny::PoseBone> out;
    out.reserve(m.joints.size());
    for (const ModelJoint& j : m.joints) out.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
    return out;
}

/// Some of the model's vertices in @p pose, then moved by @p at.
void add_posed(const ModelPreview& m, const std::vector<granny::PoseXform>& pose, const granny::PoseXform* at, std::vector<ViewPoint>& out) {
    size_t all = 0;
    for (const ModelMeshCPU& mesh : m.meshes) all += mesh.vertices.size();
    const size_t step = std::max<size_t>(1, all / kPointsOfPose);
    for (const ModelMeshCPU& mesh : m.meshes)
        for (size_t i = 0; i < mesh.vertices.size(); i += step) {
            const GVertex& v = mesh.vertices[i];
            const float x[3] = {v.px, v.py, v.pz};
            float p[3] = {0, 0, 0}, total = 0;
            for (int k = 0; mesh.hasSkin && k < 4; ++k) {
                const size_t bone = v.bidx[k];
                if (v.bwt[k] <= 0 || bone >= pose.size() || bone >= m.joints.size()) continue;
                const float* inv = m.joints[bone].invWorld;
                float local[3], moved[3];
                for (int c = 0; c < 3; ++c) local[c] = x[0] * inv[c] + x[1] * inv[4 + c] + x[2] * inv[8 + c] + inv[12 + c];
                granny::detail::poseM3Vec(pose[bone].lin, local, moved);
                for (int c = 0; c < 3; ++c) p[c] += v.bwt[k] * (moved[c] + pose[bone].pos[c]);
                total += v.bwt[k];
            }
            ViewPoint w;
            for (size_t c = 0; c < 3; ++c) w[c] = total > 0 ? p[c] / total : x[c];
            if (at) {
                float moved[3];
                granny::detail::poseM3Vec(at->lin, w.data(), moved);
                for (size_t c = 0; c < 3; ++c) w[c] = moved[c] + at->pos[c];
            }
            if (std::isfinite(w[0]) && std::isfinite(w[1]) && std::isfinite(w[2])) out.push_back(w);
        }
}

struct Box {
    ViewPoint lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    void add(const ViewPoint& p) {
        for (size_t c = 0; c < 3; ++c) lo[c] = std::min(lo[c], p[c]), hi[c] = std::max(hi[c], p[c]);
    }
    ViewPoint middle() const { return {0.5f * (lo[0] + hi[0]), 0.5f * (lo[1] + hi[1]), 0.5f * (lo[2] + hi[2])}; }
    float size() const { return std::hypot(hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]); }
};
Box box_of(std::span<const ViewPoint> points) {
    Box b;
    for (const ViewPoint& p : points) b.add(p);
    return b;
}

ViewPoint seen(const ViewPoint& p, const ViewPoint& middle, const ViewTurn& t) {
    const float d[3] = {p[0] - middle[0], p[1] - middle[1], p[2] - middle[2]};
    ViewPoint out;
    for (size_t c = 0; c < 3; ++c) out[c] = d[0] * t[c] + d[1] * t[3 + c] + d[2] * t[6 + c];
    return out;
}

} // namespace

std::vector<ViewPoint> move_points(const ModelPreview& model, std::span<const int> clips, const std::shared_ptr<const extract::RiderScene>& riders) {
    const std::vector<granny::PoseBone> bones = bones_of(model);
    std::optional<extract::RiderStage> stage;
    if (riders && riders->body) stage.emplace(riders);
    std::vector<std::vector<ViewPoint>> moments;
    const auto add = [&](int clip, float at) {
        const granny::Anim* a = clip >= 0 && static_cast<size_t>(clip) < model.animClips.size() ? &model.animClips[static_cast<size_t>(clip)] : nullptr;
        const float time = a ? at * a->duration : 0;
        std::vector<granny::PoseXform> pose;
        granny::composePose(bones, a, time, pose);
        std::vector<ViewPoint> points;
        add_posed(model, pose, nullptr, points);
        if (stage) {
            extract::RiderHost host;
            host.bones = &bones, host.pose = &pose, host.clips = &model.animClips;
            host.clip = a ? clip : -1, host.time = time;
            stage->step(host);
            for (const extract::RiderStage::Rider& r : stage->riders()) add_posed(*riders->body, r.pose, &r.at, points);
        }
        if (!points.empty()) moments.push_back(std::move(points));
    };
    const int each = clips.empty() ? 0 : std::max(2, kMoments / static_cast<int>(clips.size()));
    for (const int clip : clips)
        for (int i = 0; i < each; ++i) add(clip, (static_cast<float>(i) + 0.5f) / static_cast<float>(each));
    if (moments.empty()) add(-1, 0);
    if (moments.empty()) return {};

    std::vector<Box> boxes;
    float size = 0;
    for (const auto& m : moments) boxes.push_back(box_of(m)), size = std::max(size, boxes.back().size());
    const float reach = std::max(size, kPerson);
    const auto close_by = [&](size_t a, size_t b) {
        const ViewPoint p = boxes[a].middle(), q = boxes[b].middle();
        return std::hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]) <= reach;
    };
    // Where it is most of the time. A thing that is folded away to nothing says little of its place.
    size_t most = 0, stays = 0;
    for (size_t i = 0; i < boxes.size(); ++i) {
        if (boxes[i].size() < 0.5f * size) continue;
        size_t n = 0;
        for (size_t k = 0; k < boxes.size(); ++k) n += close_by(i, k) && boxes[k].size() >= 0.5f * size;
        if (n > most) most = n, stays = i;
    }
    std::vector<ViewPoint> out;
    for (size_t i = 0; i < moments.size(); ++i)
        if (close_by(i, stays)) std::ranges::copy(moments[i], std::back_inserter(out));
    return out;
}

ViewTurn glider_turn(uint64_t bone) {
    static const uint64_t back = model::tokenizeBoneName("cholsterback");
    // On a gliding body the bone's x axis points up and forward, its z axis to the side: 22 degrees on
    // an asura, 50 on a human. This is between them. The other bones are used by few gliders.
    if (bone == back) return {0, 0.643f, -0.766f, 0, 0.766f, 0.643f, 1, 0, 0};
    return {1, 0, 0, 0, 1, 0, 0, 0, 1};
}

ViewFit fit_points(std::span<const ViewPoint> points, const ViewTurn& turn, float slope, float aspect) {
    ViewFit out;
    if (points.empty()) return out;
    const ViewPoint first = box_of(points).middle();
    Box b;
    for (const ViewPoint& p : points) b.add(seen(p, first, turn));
    const ViewPoint off = b.middle();   // in the picture's axes
    for (size_t c = 0; c < 3; ++c) out.middle[c] = first[c] + off[0] * turn[c * 3] + off[1] * turn[c * 3 + 1] + off[2] * turn[c * 3 + 2];
    const float wide = slope * std::max(aspect, 0.1f);
    float radius = 0, distance = 0;
    for (const ViewPoint& p : points) {
        const ViewPoint q = seen(p, out.middle, turn);
        radius = std::max(radius, std::hypot(q[0], q[1], q[2]));
        distance = std::max(distance, kRoom * std::max(std::fabs(q[1]) / slope, std::fabs(q[0]) / wide) - q[2]);
    }
    out.radius = std::max(radius, 1e-3f);
    out.distance = std::max(distance, 0.3f * out.radius);
    return out;
}

bool points_in_view(std::span<const ViewPoint> points, const ViewTurn& turn, const ViewFit& fit, float slope, float aspect) {
    size_t out = 0;
    for (const ViewPoint& p : points) {
        const ViewPoint q = seen(p, fit.middle, turn);
        const float deep = fit.distance + q[2];
        out += deep <= 0 || std::fabs(q[1]) > slope * deep || std::fabs(q[0]) > slope * aspect * deep;
    }
    return static_cast<float>(out) <= kOutside * static_cast<float>(points.size());
}

} // namespace castlemist::ui::shell
