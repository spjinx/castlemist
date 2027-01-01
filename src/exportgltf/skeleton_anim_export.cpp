/// @file
/// @brief ModelJoint hierarchy -> glTF nodes + skin, and granny::Anim clips
///        -> glTF animations. No Euler conversion anywhere: glTF rotation is
///        already a plain quaternion, so GW2's own quaternions (bind pose and
///        every sampled keyframe) are copied straight through.

#include "internal.h"

#include "castlemist/exportgltf/png_cache.h"
#include "castlemist/native/granny_anim.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

namespace castlemist::exportgltf {

using nlohmann::json;

namespace {

constexpr int kFloat = 5126;

} // namespace

std::vector<JointExportInfo> write_skeleton(GltfWriter& w, const ModelPreview& model,
                                            const std::string& namePrefix) {
    std::vector<JointExportInfo> out(model.joints.size());

    // Pass 1: create every joint's node (translation/rotation/scale copied
    // straight from GW2's own bind values, no conversion).
    for (size_t i = 0; i < model.joints.size(); ++i) {
        const ModelJoint& j = model.joints[i];
        std::string name = sanitize_name(j.name.empty() ? (namePrefix + "_joint" + std::to_string(i)) : j.name);
        json node{
            {"name", name},
            {"translation", {j.localPos[0], j.localPos[1], j.localPos[2]}},
            {"rotation", {j.localQuat[0], j.localQuat[1], j.localQuat[2], j.localQuat[3]}},
            {"scale", {j.localScale[0], j.localScale[4], j.localScale[8]}},
        };
        out[i].nodeIndex = w.add_node(std::move(node));
    }

    // Pass 2: wire up parent/child links now that every joint's node index is
    // known (works regardless of whether parents precede children in the array).
    for (size_t i = 0; i < model.joints.size(); ++i) {
        int parent = model.joints[i].parent;
        if (parent >= 0) w.add_child(out[static_cast<size_t>(parent)].nodeIndex, out[i].nodeIndex);
    }

    return out;
}

int write_skin(GltfWriter& w, const ModelPreview& model, const std::vector<JointExportInfo>& joints) {
    std::vector<int> jointNodes;
    std::vector<float> inverseBind;
    jointNodes.reserve(model.joints.size());
    inverseBind.reserve(model.joints.size() * 16);

    for (size_t i = 0; i < model.joints.size(); ++i) {
        jointNodes.push_back(joints[i].nodeIndex);
        // glTF wants the inverse bind matrix directly -- GW2's ModelJoint::invWorld
        // already *is* exactly that (the documented model->bone bind matrix the
        // renderer itself uses to skin), so no inversion is needed here at all.
        Mat4 invW;
        for (int k = 0; k < 16; ++k) invW.m[k] = model.joints[i].invWorld[k];
        std::array<float, 16> flat = flatten_column_major(invW);
        inverseBind.insert(inverseBind.end(), flat.begin(), flat.end());
    }

    int ibmAcc = w.add_accessor(inverseBind.data(), inverseBind.size() * sizeof(float), kFloat, "MAT4",
                                model.joints.size(), 0);

    json skin{{"joints", jointNodes}, {"inverseBindMatrices", ibmAcc}};
    return w.add_skin(std::move(skin));
}

bool clip_emits_animation(const ModelPreview& model, size_t clip) {
    if (!model.hasAnimation || model.joints.empty() || clip >= model.animClips.size()) return false;
    const castlemist::granny::Anim& c = model.animClips[clip];
    if (!c.valid || c.duration <= 0.0f) return false;
    for (const ModelJoint& j : model.joints)
        for (const castlemist::granny::Track& t : c.tracks)
            if (t.name == j.name) return true;
    return false;
}

static_assert(kMaxExportFrames >= static_cast<size_t>(castlemist::granny::kMaxClipDuration) * kMaxExportFps + 2,
              "every clip the decoder accepts exports at up to kMaxExportFps");

size_t export_frame_count(double ceiled) {
    if (!(ceiled > -1.0) || ceiled > static_cast<double>(kMaxExportFrames - 1)) return 0;   // NaN fails both
    return static_cast<size_t>(ceiled < 0.0 ? 0.0 : ceiled) + 1;
}

std::vector<float> animation_sample_times(float duration, int fps) {
    if (fps < 1) fps = 30;
    if (!(duration > 0.0f) || !std::isfinite(duration)) return {0.0f};
    // Frames at `fps`, and always a last sample at the exact duration: a GW2 loop returns to
    // its first pose there, and an animation that stops a fraction of a frame early makes
    // every cycle skip that bit -- a visible hitch at each loop. The count is bounded
    // before it is converted or allocated (a decoded clip is at most kMaxClipDuration).
    const size_t frames = export_frame_count(std::ceil(static_cast<double>(duration) * fps - 1e-4));
    if (frames == 0) return {0.0f};
    const int frameCount = std::max(1, static_cast<int>(frames));
    // The frame grid (that count, so a duration a hair past a frame does not add one), kept
    // strictly increasing and strictly before the duration, from 0: a duration a float rounding
    // past a whole frame count must not repeat it (glTF wants strictly increasing input), and one
    // shorter than the epsilon still starts at 0. For every other clip this is the old grid.
    std::vector<float> sampleTimes;
    sampleTimes.reserve(static_cast<size_t>(frameCount));
    sampleTimes.push_back(0.0f);
    for (int f = 1; f + 1 < frameCount; ++f) {
        const float t = static_cast<float>(f) / static_cast<float>(fps);
        if (t > sampleTimes.back() && t < duration) sampleTimes.push_back(t);
    }
    sampleTimes.push_back(duration);
    return sampleTimes;
}

namespace {

/// One clip's keys as the file holds them: for each joint with a track, its values at every time.
struct SampledClip {
    struct Joint {
        size_t joint;
        std::vector<float> t, r, s;
    };
    std::vector<float> times;
    std::vector<Joint> joints;
};

bool plays(const castlemist::granny::Anim& clip) { return clip.valid && clip.duration > 0.0f; }

SampledClip sample_clip(const ModelPreview& model, const castlemist::granny::Anim& clip, int fps) {
    SampledClip out;
    std::unordered_map<std::string, size_t> trackByName;
    for (size_t i = 0; i < clip.tracks.size(); ++i) trackByName[clip.tracks[i].name] = i;
    out.times = animation_sample_times(clip.duration, fps);
    const size_t frames = out.times.size();
    for (size_t ji = 0; ji < model.joints.size(); ++ji) {
        const ModelJoint& j = model.joints[ji];
        auto found = trackByName.find(j.name);
        if (found == trackByName.end()) continue; // no track: node keeps its static bind-pose T/R/S
        const castlemist::granny::Track& track = clip.tracks[found->second];

        SampledClip::Joint& o = out.joints.emplace_back();
        o.joint = ji;
        o.t.reserve(frames * 3);
        o.r.reserve(frames * 4);
        o.s.reserve(frames * 3);
        for (const float time : out.times) {
            float pos[3] = {j.localPos[0], j.localPos[1], j.localPos[2]};
            float quat[4] = {j.localQuat[0], j.localQuat[1], j.localQuat[2], j.localQuat[3]};
            float ss[9]; std::memcpy(ss, j.localScale, sizeof(ss));
            castlemist::granny::sample(track.pos, time, pos, 3);
            castlemist::granny::sample(track.ori, time, quat, 4);
            castlemist::granny::sample(track.sca, time, ss, 9);
            o.t.insert(o.t.end(), pos, pos + 3);
            o.r.insert(o.r.end(), quat, quat + 4);
            o.s.insert(o.s.end(), {ss[0], ss[4], ss[8]});
        }
    }
    return out;
}

} // namespace

std::vector<GltfEmittedAnimation> write_animations(GltfWriter& w, const ModelPreview& model,
                                                   const std::vector<JointExportInfo>& joints, int fps, bool parallel,
                                                   const std::atomic<bool>* cancel) {
    std::vector<GltfEmittedAnimation> written;
    if (!model.hasAnimation || model.animClips.empty() || joints.empty()) return written;
    if (fps < 1) fps = 30;

    // Sampled some clips ahead, on all cores; written in order.
    constexpr size_t kAhead = 64;
    std::vector<SampledClip> ahead;
    size_t aheadFirst = 0;

    for (size_t clipIdx = 0; clipIdx < model.animClips.size(); ++clipIdx) {
        const castlemist::granny::Anim& clip = model.animClips[clipIdx];
        if (clipIdx >= aheadFirst + ahead.size()) {
            aheadFirst = clipIdx;
            ahead.clear();
            ahead.resize(parallel ? std::min(kAhead, model.animClips.size() - clipIdx) : 1);
            const auto one = [&](size_t i) {
                const castlemist::granny::Anim& c = model.animClips[aheadFirst + i];
                if (plays(c)) ahead[i] = sample_clip(model, c, fps);
            };
            if (parallel) parallel_for(ahead.size(), one, {}, cancel);
            else one(0);
            if (cancel && cancel->load()) return written;
        }
        if (!plays(clip)) continue;
        const SampledClip sampled = std::move(ahead[clipIdx - aheadFirst]);
        // Decided up front by the shared predicate; the times accessor below is still written
        // for a clip that animates no joint, as it always was (the bytes must not change).
        const bool emits = clip_emits_animation(model, clipIdx);

        const size_t frameCount = sampled.times.size();
        // glTF asks for the first and the last time of every clip; strict readers refuse a file without them.
        const nlohmann::json first = {sampled.times.front()}, last = {sampled.times.back()};
        int timesAcc = w.add_accessor(sampled.times.data(), frameCount * sizeof(float), kFloat, "SCALAR", frameCount, 0, &first, &last);

        std::string channels, samplers;   // the items of the two JSON lists
        int samplerCount = 0;

        for (const SampledClip::Joint& j : sampled.joints) {
            auto add_channel = [&](const char* path, const std::vector<float>& values, const char* type) {
                int valAcc = w.add_accessor(values.data(), values.size() * sizeof(float), kFloat, type, frameCount, 0);
                const char* comma = samplerCount ? "," : "";
                samplers += comma + (R"({"input":)" + std::to_string(timesAcc)) + R"(,"interpolation":"LINEAR","output":)" +
                            std::to_string(valAcc) + '}';
                channels += comma + (R"({"sampler":)" + std::to_string(samplerCount++)) + R"(,"target":{"node":)" +
                            std::to_string(joints[j.joint].nodeIndex) + R"(,"path":")" + path + "\"}}";
            };
            add_channel("translation", j.t, "VEC3");
            add_channel("rotation", j.r, "VEC4");
            add_channel("scale", j.s, "VEC3");
        }

        if (emits != !channels.empty()) std::abort();  // the predicate and the channels must agree
        if (emits) {
            std::string clipName = sanitize_name(clip.name.empty() ? ("Clip_" + std::to_string(clipIdx)) : clip.name);
            written.push_back({clipIdx, clipName});
            w.add_animation(clipName, channels, samplers);
        }
    }
    return written;
}

} // namespace castlemist::exportgltf
