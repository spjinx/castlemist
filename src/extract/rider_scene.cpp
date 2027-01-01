/// @file
/// @brief Which clip a rider plays, and where in it (castlemist/extract/rider_scene.h).

#include "castlemist/extract/rider_scene.h"

#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <cmath>

namespace castlemist::extract {

uint64_t clip_name_token(const ModelPreview& model, size_t clip) {
    if (clip < model.animClipTokens.size() && model.animClipTokens[clip]) return model.animClipTokens[clip];
    return clip < model.animClips.size() ? castlemist::model::tokenizeBoneName(model.animClips[clip].name) : 0;
}

std::vector<HostClipName> host_clip_names(const ModelPreview& mount) {
    std::vector<HostClipName> out;
    for (size_t i = 0; i < mount.animClips.size(); ++i)
        out.push_back({castlemist::model::tokenizeBoneName(mount.animClips[i].name), clip_name_token(mount, i)});
    return out;
}

uint64_t host_clip_name(const RiderScene& scene, const std::string& name, int clip) {
    const uint64_t inside = castlemist::model::tokenizeBoneName(name);
    if (clip >= 0 && static_cast<size_t>(clip) < scene.host_names.size() && scene.host_names[static_cast<size_t>(clip)].inside == inside)
        return scene.host_names[static_cast<size_t>(clip)].listed;
    for (const HostClipName& n : scene.host_names)
        if (n.inside == inside) return n.listed;
    return inside;
}

RiderPlay::At RiderPlay::step(const RiderScene& scene, const RiderPlace& place, uint64_t host_name, int host_clip,
                              float host_time, float host_length, bool playing) {
    At at;
    if (!scene.body) return at;
    const auto& clips = scene.body->animClips;
    const auto length = [&](int c) { return clips[static_cast<size_t>(c)].duration; };
    const int count = static_cast<int>(clips.size());
    if (place.own_clip >= 0 && place.own_clip < count) {
        at.clip = place.own_clip;
        at.time = clock_.step(host_clip, host_time, host_length, playing, length(at.clip));
        return at;
    }
    const auto same = host_name ? std::find(scene.clip_names.begin(), scene.clip_names.end(), host_name) : scene.clip_names.end();
    if (same != scene.clip_names.end() && same - scene.clip_names.begin() < count) {
        clip_ = static_cast<int>(same - scene.clip_names.begin());
        // A clip that is shorter than the mount's waits at its end.
        time_ = std::clamp(host_time, 0.0f, std::max(0.0f, length(clip_)));
    } else {
        at.missing = host_name != 0;
        if (!at.missing || clip_ < 0 || clip_ >= count) {
            clip_ = scene.rest < count ? scene.rest : -1;
            time_ = 0.0f;
        }
    }
    at.clip = clip_;
    at.time = time_;
    return at;
}

namespace {

namespace gr = castlemist::granny;

/// The bone of @p bones with this token, -1 = none.
int find_bone(const std::vector<gr::PoseBone>& bones, uint64_t token) {
    if (!token) return -1;
    for (size_t i = 0; i < bones.size(); ++i)
        if (castlemist::model::tokenizeBoneName(bones[i].name) == token) return static_cast<int>(i);
    return -1;
}

}  // namespace

RiderStage::RiderStage(std::shared_ptr<const RiderScene> scene) : scene_(std::move(scene)) {
    for (const ModelJoint& j : scene_->body->joints)
        bones_.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
    seats_.resize(scene_->places.size());
    riders_.resize(scene_->places.size());
    for (size_t i = 0; i < seats_.size(); ++i) seats_[i].rider_bone = find_bone(bones_, scene_->places[i].seat.rider_bone);
}

void RiderStage::step(const RiderHost& host) {
    missing_ = alone_ = false;
    if (!host.bones || !host.pose || host.pose->size() != host.bones->size() || bones_.empty()) return;
    const auto& clips = scene_->body->animClips;
    const std::shared_ptr<const std::vector<gr::Anim>> shared(scene_->body, &clips);
    const bool mixed = host.mix && host.mix->on();
    const bool on = !mixed && host.clips && host.clip >= 0 && host.clip < static_cast<int>(host.clips->size());
    for (size_t i = 0; i < seats_.size(); ++i) {
        const RiderPlace& place = scene_->places[i];
        Seat& seat = seats_[i];
        Rider& rider = riders_[i];
        const bool own = place.own_clip >= 0;
        if (mixed && !own) {
            std::vector<gr::MixLayer> layers;
            for (const gr::MixLayer& l : host.mix->layers()) {
                const auto& theirs = host.mix->clips();
                if (l.weight <= 0.0f || l.clip < 0 || static_cast<size_t>(l.clip) >= theirs.size()) continue;
                const uint64_t name = host_clip_name(*scene_, theirs[static_cast<size_t>(l.clip)].name);
                const auto same = std::find(scene_->clip_names.begin(), scene_->clip_names.end(), name);
                if (same == scene_->clip_names.end()) {
                    if (!l.additive) missing_ = true;
                    continue;
                }
                gr::MixLayer mine = l;
                mine.clip = static_cast<int>(same - scene_->clip_names.begin());
                mine.time = std::clamp(l.time, 0.0f, std::max(0.0f, clips[static_cast<size_t>(mine.clip)].duration));
                layers.push_back(mine);
            }
            const bool stands = std::any_of(layers.begin(), layers.end(), [](const gr::MixLayer& l) { return !l.additive; });
            if (stands) seat.layers = std::move(layers);
            if (seat.layers.empty() && scene_->rest >= 0) seat.layers = {{scene_->rest, 0.0f, 1.0f, false}};
            if (!seat.mixer.on()) seat.mixer.begin(shared);
            seat.mixer.update(bones_, seat.layers, 0.0f, 0.0f);
            rider.pose = seat.mixer.pose();
            rider.play = {};
        } else {
            if (on) {
                const gr::Anim& c = (*host.clips)[static_cast<size_t>(host.clip)];
                rider.play = seat.play.step(*scene_, place, host_clip_name(*scene_, c.name, host.clip), host.clip, host.time, c.duration, host.playing);
            } else {
                rider.play = seat.play.step(*scene_, place, 0, -1, static_cast<float>(host.seconds), 0.0f, true);
                alone_ = alone_ || own;
            }
            missing_ = missing_ || rider.play.missing;
            const gr::Anim* clip = rider.play.clip >= 0 ? &clips[static_cast<size_t>(rider.play.clip)] : nullptr;
            gr::composePose(bones_, clip, rider.play.time, rider.pose);
        }
        const int at = find_bone(*host.bones, place.seat.host_bone);
        const int bone = seat.rider_bone;
        rider.at = seat_pose(place.seat, at >= 0 ? &(*host.pose)[static_cast<size_t>(at)] : nullptr,
                             bone >= 0 ? &rider.pose[static_cast<size_t>(bone)] : nullptr);
    }
}

}  // namespace castlemist::extract
