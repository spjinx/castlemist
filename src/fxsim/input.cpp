/// @file
/// @brief SimInput from a ModelPreview (see sim.h).

#include "castlemist/fxsim/sim.h"

#include "castlemist/extract/clip_visibility.h"

#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace castlemist::fxsim {

// How much joint x transform scales lengths: the geometric mean of the three axis lengths
// (columns). A flat matrix gives 0 (no sprite); one that is not finite, 1.
float joint_scale(const float joint[9], const ParticleEmitterCPU& e) {
    float m[9];
    std::copy_n(joint, 9, m);
    if (e.hasTransform) {
        const float* t = e.transform;
        const float t3[9] = {t[0], t[1], t[2], t[4], t[5], t[6], t[8], t[9], t[10]};
        granny::detail::poseM3Mul(joint, t3, m);
    }
    double volume = 1;
    for (int k = 0; k < 3; ++k)
        volume *= std::sqrt(static_cast<double>(m[k]) * m[k] + static_cast<double>(m[3 + k]) * m[3 + k] +
                            static_cast<double>(m[6 + k]) * m[6 + k]);
    const float scale = static_cast<float>(std::cbrt(volume));
    return std::isfinite(scale) ? scale : 1.0f;
}

std::vector<int> emitter_bones(const SimInput& in, size_t boneCount, const std::function<const char*(size_t)>& boneName) {
    std::vector<uint64_t> tokens(boneCount, 0);
    for (size_t i = 0; i < boneCount; ++i) {
        const char* name = boneName(i);
        if (name && *name) tokens[i] = castlemist::model::tokenizeBoneName(name);
    }
    std::vector<int> out(in.emitters.size(), -1);
    for (size_t e = 0; e < in.emitters.size(); ++e) {
        const uint64_t want = in.emitters[e].bone;
        if (!want) continue;
        const auto it = std::find(tokens.begin(), tokens.end(), want);
        if (it != tokens.end()) out[e] = static_cast<int>(it - tokens.begin());
    }
    return out;
}

SimInput make_input(const ModelPreview& model, Bones visible) {
    SimInput in;
    in.clouds = model.clouds;
    // The bind pose of every joint, once: an emitter takes its joint's rotation and scale as
    // well as its position (docs/research/gw2-particle-system.md, 2026-12-21).
    std::vector<granny::PoseBone> bones(model.joints.size());
    for (size_t i = 0; i < model.joints.size(); ++i) {
        const ModelJoint& j = model.joints[i];
        bones[i].parent = j.parent;
        bones[i].localPos = j.localPos;
        bones[i].localQuat = j.localQuat;
        bones[i].localScale = j.localScale;
    }
    std::vector<granny::PoseXform> bind;
    granny::composePose(bones, nullptr, 0, bind);
    // The bones the rest clip hides at its first frame: "zeropose", else "zeropose04" (the
    // intro of a "zeropose04+08" pair), as the Unity importer picks it.
    std::set<uint64_t> hiddenBones;
    if (visible == Bones::AtRest) {
        const int rest = castlemist::extract::rest_visibility_clip(
            std::min(model.animClips.size(), model.animClipVis.size()), [&](size_t i) { return model.animClips[i].name; });
        if (rest >= 0) {
            in.restClip = true;
            for (const auto& [token, keys] : model.animClipVis[static_cast<size_t>(rest)])
                if (!castlemist::extract::visible_at(keys, 0.0f)) hiddenBones.insert(token);
        }
    }
    auto boneToken = [&](int j) {
        if (j < 0 || static_cast<size_t>(j) >= model.joints.size()) return uint64_t{0};
        const std::string& name = model.joints[static_cast<size_t>(j)].name;
        return name.empty() ? uint64_t{0} : castlemist::model::tokenizeBoneName(name);
    };
    auto jointPos = [&](int j, EmitterIn& out) {
        if (j < 0 || static_cast<size_t>(j) >= model.joints.size()) return false;
        const float* p = model.joints[static_cast<size_t>(j)].pos;
        out.origin = {p[0], p[1], p[2]};
        const float* lin = bind[static_cast<size_t>(j)].lin;
        if (!std::all_of(lin, lin + 9, [](float v) { return std::isfinite(v); })) return true;   // damaged: position only
        std::copy_n(lin, 9, out.joint);
        return true;
    };
    for (size_t ci = 0; ci < model.clouds.size(); ++ci) {
        const ParticleCloudCPU& c = model.clouds[ci];
        for (uint32_t ei : c.emitterIndices) {
            if (ei >= model.emitters.size()) {
                in.warnings.push_back("cloud " + std::to_string(ci) + ": emitter index " + std::to_string(ei) +
                                      " past " + std::to_string(model.emitters.size()) + " emitters");
                continue;
            }
            EmitterIn e;
            e.e = model.emitters[ei];
            e.cloud = static_cast<int>(ci);
            if (!jointPos(e.e.boneJoint, e)) jointPos(c.boneJoint, e);
            e.bone = boneToken(e.e.boneJoint >= 0 ? e.e.boneJoint : c.boneJoint);
            e.hidden = e.bone != 0 && hiddenBones.count(e.bone) != 0;
            e.undrawn = c.materialIndex < model.materials.size() && model.materials[c.materialIndex].sceneDistortion;
            e.jointScale = joint_scale(e.joint, e.e);
            in.emitters.push_back(std::move(e));
        }
    }
    return in;
}

}  // namespace castlemist::fxsim
