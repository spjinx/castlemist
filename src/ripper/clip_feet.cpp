/// @file
/// @brief The speed of a clip by its feet (castlemist/ripper/clip_feet.h).

#include "castlemist/ripper/clip_feet.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <limits>

#include <nlohmann/json.hpp>

#include "castlemist/native/gw2model.hpp"

namespace castlemist::ripper {
namespace {

constexpr int kTimes = 60;            // poses looked at in one round of the clip
// The rest by trying it on the clips that do hold a speed. Heights are parts of the rig's own.
constexpr float kLow = 0.25f;         // a bone that stays above this is no foot
constexpr float kNearGround = 0.1f;   // how much over the lowest foot another one may stand
constexpr float kLeastLift = 0.01f, kLeastSwing = 0.03f;   // a foot goes up and forth
constexpr float kStands = 0.1f;       // of its own lift: this near to its lowest it stands
constexpr int kLeastStand = 4, kMostStand = 51;            // of kTimes
constexpr float kSteady = 0.15f;      // of the speed: how much it may differ while the foot stands
constexpr float kAgree = 0.2f, kSameWay = 25.0f * 3.14159265f / 180.0f;   // two feet
constexpr int kOtherTime = 6;         // of kTimes: the two stand at different times

float middle(std::vector<float>& v) {
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end());
    return v[v.size() / 2];
}

struct Foot {
    float height = 0;   // over the lowest one
    float speed = 0, way = 0;
    int when = 0, stands = 0;   // the middle of its stand, and how long; of kTimes
};

}  // namespace

float feet_speed(const std::vector<castlemist::granny::PoseBone>& rig, const castlemist::granny::Anim& clip) {
    if (rig.empty() || !clip.valid || !(clip.duration > 0.01f)) return 0.0f;
    std::vector<std::array<std::array<float, 3>, kTimes>> path(rig.size());
    const auto tracks = castlemist::granny::trackIndexByName(clip);
    std::vector<castlemist::granny::PoseXform> pose;
    castlemist::granny::composePose(rig, nullptr, 0.0f, pose);
    float tall = 0.0f;   // up is -Z
    for (const auto& b : pose) tall = std::max(tall, -b.pos[2]);
    if (!(tall > 0.0f) || !std::isfinite(tall)) return 0.0f;
    for (int t = 0; t < kTimes; ++t) {
        castlemist::granny::composePose(rig, &clip, clip.duration * static_cast<float>(t) / kTimes, pose, &tracks);
        for (size_t b = 0; b < rig.size(); ++b) path[b][static_cast<size_t>(t)] = {pose[b].pos[0], pose[b].pos[1], -pose[b].pos[2]};
    }

    // The bones near the ground, and how high each goes.
    struct Low {
        size_t bone;
        float least, most;
    };
    std::vector<Low> low;
    float ground = std::numeric_limits<float>::max();
    for (size_t b = 0; b < rig.size(); ++b) {
        Low l{b, std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest()};
        for (const auto& p : path[b]) l.least = std::min(l.least, p[2]), l.most = std::max(l.most, p[2]);
        if (!std::isfinite(l.least) || !std::isfinite(l.most) || l.least >= kLow * tall) continue;
        ground = std::min(ground, l.least);
        low.push_back(l);
    }

    std::vector<Foot> feet;
    const float step = clip.duration / kTimes;
    for (const Low& l : low) {
        const auto& p = path[l.bone];
        const float lift = l.most - l.least;
        std::array<float, 2> from = {p[0][0], p[0][1]}, to = from;
        for (const auto& q : p)
            for (size_t k = 0; k < 2; ++k) from[k] = std::min(from[k], q[k]), to[k] = std::max(to[k], q[k]);
        if (lift < kLeastLift * tall || std::hypot(to[0] - from[0], to[1] - from[1]) < kLeastSwing * tall ||
            l.least > ground + kNearGround * tall)
            continue;
        // Its longest stand, round the loop. It does not stand all the time: it has a lift.
        const auto stands = [&](int t) { return p[static_cast<size_t>(t % kTimes)][2] < l.least + kStands * lift; };
        int start = 0;
        while (start < kTimes && stands(start)) ++start;
        int run = 0, best = 0, end = 0;
        for (int i = start; i < start + kTimes; ++i) {
            run = stands(i) ? run + 1 : 0;
            if (run > best) best = run, end = i;
        }
        if (best < kLeastStand || best > kMostStand) continue;
        std::vector<float> x, y, off;
        for (int i = end - best + 1; i <= end; ++i) {
            const auto &a = p[static_cast<size_t>((i + kTimes - 1) % kTimes)], &b = p[static_cast<size_t>((i + 1) % kTimes)];
            x.push_back((b[0] - a[0]) / (2.0f * step));
            y.push_back((b[1] - a[1]) / (2.0f * step));
        }
        std::vector<float> xs = x, ys = y;
        const float vx = middle(xs), vy = middle(ys), speed = std::hypot(vx, vy);
        if (!(speed > 0.0f) || !std::isfinite(speed)) continue;
        for (size_t i = 0; i < x.size(); ++i) off.push_back(std::hypot(x[i] - vx, y[i] - vy));
        if (middle(off) > kSteady * speed) continue;
        feet.push_back({l.least - ground, speed, std::atan2(vx, vy), (end - best / 2 + kTimes) % kTimes, best});
    }

    // The lowest two that agree.
    float out = 0.0f, lowest = std::numeric_limits<float>::max();
    for (size_t i = 0; i < feet.size(); ++i)
        for (size_t j = 0; j < i; ++j) {
            const Foot &a = feet[i], &b = feet[j];
            const int apart = std::abs(a.when - b.when);
            if (std::min(apart, kTimes - apart) < kOtherTime) continue;
            if (std::fabs(a.speed - b.speed) > kAgree * std::min(a.speed, b.speed)) continue;
            if (std::fabs(std::remainder(a.way - b.way, 2.0f * 3.14159265f)) > kSameWay) continue;
            if (a.height + b.height >= lowest) continue;
            lowest = a.height + b.height;
            out = (a.speed * static_cast<float>(a.stands) + b.speed * static_cast<float>(b.stands)) / static_cast<float>(a.stands + b.stands);
        }
    return out;
}

castlemist::model::Skeleton rig_of(const std::vector<uint8_t>& model, const nlohmann::json& tpl,
                                   const castlemist::extract::AnimReadFile& read) {
    std::vector<uint8_t> bytes = model;
    for (int hop = 0; hop < 3 && !bytes.empty(); ++hop) {   // a race's clip file names the file with its bones
        try {
            castlemist::model::Skeleton s = castlemist::model::Extractor(bytes, tpl).extractCloth().skeleton;
            if (!s.bones.empty()) return s;
            if (!s.externalRef || !read) break;
            bytes = read(s.externalRef);
        } catch (const std::exception&) {
            break;
        }
    }
    return {};
}

std::vector<castlemist::granny::PoseBone> pose_bones(const castlemist::model::Skeleton& rig) {
    std::vector<castlemist::granny::PoseBone> out;
    out.reserve(rig.bones.size());
    for (const castlemist::model::Bone& b : rig.bones)
        out.push_back({b.name.c_str(), b.parent, b.localPos, b.localQuat, b.scaleShear, b.invWorld});
    return out;
}

}  // namespace castlemist::ripper
