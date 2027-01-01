/// @file
/// @brief The palettes of placed props that turn to the camera or swing (world_billboards.h).

#include "world_billboards.h"

#include <algorithm>
#include <cmath>

#include "castlemist/exportgltf/world_lods.h"
#include "castlemist/extract/aim_pose.h"
#include "castlemist/render/spring_view.h"
#include "world_camera.h"
#include "world_props.h"

namespace castlemist::render {

namespace { constexpr int kFreshAFrame = 8; }

bool WorldBillboards::set(uint32_t m, const ModelPreview& preview) {
    if (m >= models_.size()) return false;
    models_[m] = {};
    const bool turns = castlemist::extract::billboards_show(preview), swings = castlemist::extract::springs_show(preview);
    if (!turns && !swings) return false;
    Model& to = models_[m];
    if (turns) to.rig = castlemist::extract::BillboardRig::of(preview.joints);
    if (swings) {
        to.springs = castlemist::extract::spring_rig(preview);
        float at[2];
        bool fromFile[2];
        castlemist::exportgltf::model_lod_distances(preview.lodOverride, at, fromFile);
        to.far_from = at[0], to.far_to = std::max(at[1], at[0] + 1);
    }
    for (const ModelJoint& b : preview.joints)
        to.bones.push_back({b.name.c_str(), b.parent, b.localPos, b.localQuat, b.localScale, b.invWorld});
    return true;
}

float WorldBillboards::reach(const ModelPreview& preview, const float center[3]) {
    const auto apart = [](const float a[3], const float b[3]) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); };
    // By bone: the next one that turns or swings, itself or above, and how far that one's own place can be. A turn keeps
    // the distance to the bone it is about, so the way out from the topmost one adds up.
    const auto& joints = preview.joints;
    std::vector<int> turned(joints.size(), -1);
    std::vector<float> away(joints.size(), 0), longer(joints.size(), 0);
    std::vector<char> hinges(joints.size(), 0);
    for (size_t b = 0; b < joints.size(); ++b) {
        hinges[b] |= castlemist::extract::billboard_kind(joints[b].billboard) != 0;
        if (!joints[b].spring || joints[b].parent < 0 || static_cast<size_t>(joints[b].parent) >= b) continue;
        hinges[b] = hinges[static_cast<size_t>(joints[b].parent)] = 1;   // it goes round the one above
        if (joints[b].spring->flags & castlemist::model::kSpringStretch)
            longer[b] = std::max((*joints[b].spring)[castlemist::model::SpringValue::OuterStop], 0.0f);
    }
    for (size_t b = 0; b < joints.size(); ++b) {
        const int p = joints[b].parent;
        const int up = p >= 0 && p < static_cast<int>(b) ? turned[static_cast<size_t>(p)] : -1;
        turned[b] = up;
        if (!hinges[b]) continue;
        turned[b] = static_cast<int>(b);
        away[b] = up < 0 ? apart(joints[b].pos, center) : away[static_cast<size_t>(up)] + apart(joints[b].pos, joints[static_cast<size_t>(up)].pos);
        away[b] += longer[b];
    }
    float most = 0;
    for (const ModelMeshCPU& mesh : preview.meshes) {
        if (!mesh.hasSkin) continue;
        for (const GVertex& v : mesh.vertices)
            for (int k = 0; k < 4; ++k) {
                if (!(v.bwt[k] > 0) || v.bidx[k] >= joints.size() || turned[v.bidx[k]] < 0) continue;
                const auto t = static_cast<size_t>(turned[v.bidx[k]]);
                most = std::max(most, away[t] + apart(&v.px, joints[t].pos));
            }
    }
    return most;
}

void WorldBillboards::begin_frame(const WorldCamera& cam, double clock, const float wind[3]) {
    poses_.clear();
    step_ = static_cast<float>(std::clamp(clock - clock_, 0.0, 0.5));
    clock_ = clock;
    std::copy_n(wind, 3, wind_);
    std::copy_n(cam.pos, 3, eye_);
    ++frame_;
    std::erase_if(swung_, [&](const auto& s) { return s.second.frame + 120 < frame_; });
    swings_ = fresh_ = 0;
    swinging_ = false;
    Vec3 fwd, right, up;
    world_camera_basis(cam, fwd, right, up);
    view_ = castlemist::extract::billboard_view(&fwd.x, &up.x);
}

/// Swings turned_, the pose of model @p m placed by @p world.
void WorldBillboards::swing(uint32_t m, const PoseRig* rig, double seconds, const Mat4& world) {
    const Model& model = models_[m];
    if (!model.springs.any() || !springs_swing()) return;
    castlemist::extract::SpringFrame f;
    const float size = std::max(max_column_length(world.m), 1e-6f);
    const float away = std::hypot(world.m[12] - eye_[0], world.m[13] - eye_[1], world.m[14] - eye_[2]) / size;
    f.fade = std::clamp((away - model.far_from) / (model.far_to - model.far_from), 0.0f, 1.0f);
    if (f.fade >= 1) return;   // so far off that the clip alone moves it
    std::array<float, 16> place;
    std::copy_n(world.m, 16, place.begin());
    Swung& s = swung_[{m, place}];
    if (!s.state.started() && s.frame != frame_ && ++fresh_ > kFreshAFrame) {   // finding it at rest takes a while: a few a frame
        swinging_ = true;
        return;
    }
    if (s.frame != frame_) {
        s.frame = frame_;
        f.seconds = step_;
        f.placement = world.m;
        std::copy_n(wind_, 3, f.wind);
        const castlemist::extract::SpringClip clip{rig ? rig->clip : nullptr, static_cast<float>(seconds), 1.0f};
        f.clips = &clip;
        f.clip_count = clip.clip ? 1 : 0;
        swings_ += model.springs.advance(s.state, turned_, f);
        const bool blows = wind_[0] != 0 || wind_[1] != 0 || wind_[2] != 0;
        swinging_ = swinging_ || s.state.moving() || (blows && model.springs.feels_wind());
    }
    model.springs.apply(s.state, turned_);
}

size_t WorldBillboards::append(uint32_t m, int clip, const PoseRig* rig, double seconds, const Mat4& world,
                               std::vector<float>& out) {
    if (m >= models_.size() || (!models_[m].rig.any() && !models_[m].springs.any())) return 0;
    const Model& model = models_[m];
    const auto [it, fresh] = poses_.try_emplace({m, rig ? clip : -1});
    Shared& shared = it->second;
    if (fresh) {
        if (rig) pose_rig(*rig, seconds, shared.pose);
        if (shared.pose.size() != model.bones.size()) {
            shared.pose.clear();
            for (const castlemist::granny::PoseBone& b : model.bones)
                shared.pose.push_back(castlemist::extract::bind_pose(b.invWorld));
        }
        shared.palette.resize(model.bones.size() * 16);
        for (size_t b = 0; b < model.bones.size(); ++b) skin_matrix(model.bones[b], shared.pose[b], &shared.palette[b * 16]);
    }
    turned_ = shared.pose;
    swing(m, rig, seconds, world);
    model.rig.turn(turned_, castlemist::extract::billboard_in(view_, world.m));
    const size_t at = out.size();
    out.insert(out.end(), shared.palette.begin(), shared.palette.end());
    const auto put = [&](size_t b) { skin_matrix(model.bones[b], turned_[b], &out[at + b * 16]); };
    model.springs.each_moved(put);
    model.rig.each_moved(put);
    return model.bones.size();
}

} // namespace castlemist::render
