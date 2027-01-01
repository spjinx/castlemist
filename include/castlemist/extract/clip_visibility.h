/// @file
/// @brief Which parts of a model a clip shows at a time: one reading of the clips' visibility
///        keys for every view and for the particle sim.
///
/// The reading is Castlemist's own, the same as the Unity importer's (Build.Controllers.cs) and
/// the animation dock's (anim_view.cpp): a bone is visible at the start of every clip and each
/// key (clip seconds) toggles it, so a key at 0 means it starts hidden. A mesh follows the bone
/// it names (ModelMeshCPU::visBone); a bone the clip says nothing of is visible.
///
/// Clips that play together vote by their share, as in the game: a part is hidden while the clips
/// that hide it have more than half (docs/research/gw2-engine-model-parts.md, chapter 5). So in a
/// blend from one clip to another it comes or goes half way.
///
/// Parts that follow the clip, and a choice per part, are ideas from upstream (Ridwan
/// Hidayatullah, MIT): f2aa4fe and 8c6b903.

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::extract {

/// @brief One clip's visibility keys, as ModelPreview::animClipVis holds them: the bone's
///        token64 and the times it toggles at.
using ClipVisTracks = std::vector<std::pair<uint64_t, std::vector<float>>>;

/// How close to 0 a key counts as the clip's own start.
inline constexpr float kVisKeyEps = 1e-4f;

/// @brief True when a bone with toggle times @p keys is visible at @p t (clip seconds). Follows
///        from the time alone, so scrubbing back, looping and pausing need no state.
inline bool visible_at(const std::vector<float>& keys, float t) {
    size_t toggles = 0;
    for (float k : keys)
        if (k <= t + kVisKeyEps) ++toggles;
    return toggles % 2 == 0;
}

/// @brief True when bone @p bone is visible at @p t of the clip with @p tracks. Bone 0 (none)
///        and a bone without a track are.
inline bool bone_visible_at(const ClipVisTracks& tracks, uint64_t bone, float t) {
    if (bone == 0) return true;
    for (const auto& [token, keys] : tracks)
        if (token == bone) return visible_at(keys, t);
    return true;
}

/// @brief The clip whose first frame says what is visible with no clip playing: "zeropose", else
///        "zeropose04" (the intro of a "zeropose04+08" pair), as the Unity importer picks it;
///        -1 when there is neither. @p nameOf gives a clip's name by index.
template <class NameOf>
int rest_visibility_clip(size_t clips, NameOf&& nameOf) {
    int rest = -1;
    for (size_t i = 0; i < clips; ++i) {
        const std::string& name = nameOf(i);
        if (name == "zeropose") return static_cast<int>(i);
        if (rest < 0 && name == "zeropose04") rest = static_cast<int>(i);
    }
    return rest;
}

/// @brief One of the clips that play together: its place in the list, its time and its strength.
struct ClipShare {
    int clip = -1;
    float time = 0;
    float weight = 1;
    bool operator==(const ClipShare&) const = default;
};

/// @brief True when bone @p bone is visible while @p shares of @p clips play together. A clip that
///        says nothing of the bone counts as one that shows it; exactly half still shows it.
inline bool bone_visible_in(const std::vector<ClipVisTracks>& clips, const std::vector<ClipShare>& shares, uint64_t bone) {
    float all = 0, hiding = 0;
    for (const ClipShare& s : shares) {
        if (s.weight <= 0 || s.clip < 0 || static_cast<size_t>(s.clip) >= clips.size()) continue;
        all += s.weight;
        if (!bone_visible_at(clips[static_cast<size_t>(s.clip)], bone, s.time)) hiding += s.weight;
    }
    return hiding <= 0.5f * all;
}

/// @brief The shares of a mix's layers (granny::MixLayer). Additive clips move bones only: the game
///        does not ask them what is visible.
template <class Layers>
std::vector<ClipShare> clip_shares(const Layers& layers) {
    std::vector<ClipShare> out;
    for (const auto& l : layers)
        if (!l.additive) out.push_back({l.clip, l.time, l.weight});
    return out;
}

/// @brief Which of one model's parts (its meshes, in the view's own order) are shown: the clip's
///        keys at the playhead, and over them what the user picked. A view keeps one and calls
///        update() for every frame. The level of detail is the view's own business: a part is
///        drawn when both say so.
class PartVisibility {
public:
    /// @brief Adds a part. @p slot is its mesh's place in the file's own list, the same in every
    ///        view; @p visBone is ModelMeshCPU::visBone; @p standIn marks a far stand-in.
    void add(uint32_t slot, uint64_t visBone, bool standIn) {
        parts_.push_back({slot, visBone, standIn});
        ordinary_ = ordinary_ || !standIn;
        clip_ = kStale;
    }
    /// @brief The clips' keys and the clip shown at rest (rest_visibility_clip).
    void set_clips(std::vector<ClipVisTracks> clips, int restClip) {
        clips_ = std::move(clips);
        rest_ = restClip;
        clip_ = kStale;
    }
    /// @brief Clips of a list of its own play together from here on (a PoseMixer's: set_mix() says
    ///        which), whatever update() is given; null: update()'s clip again.
    void begin_mix(std::shared_ptr<const std::vector<ClipVisTracks>> clips) {
        mix_ = std::move(clips);
        together_.clear();
        touch();
    }
    /// @brief The clips of begin_mix() that play now. update() works them out.
    void set_mix(std::vector<ClipShare> shares) {
        if (!mix_ || shares == together_) return;
        together_ = std::move(shares);
        touch();
    }
    /// @brief update() for a blend: @p shares of set_clips()'s clips.
    bool update(const std::vector<ClipShare>& shares) {
        if (shares.size() < 2) return shares.empty() ? update(-1, 0) : update(shares.front().clip, shares.front().time);
        if (clip_ == kTogether && shares == together_) return false;
        together_ = shares;
        clip_ = kTogether;
        work_out(true);
        return true;
    }
    /// @brief Works out clip @p clip at @p t (-1: at rest). True when what is shown may have changed.
    bool update(int clip, float t) {
        if (mix_) {
            if (clip_ == kTogether) return false;
            clip_ = kTogether;
            work_out(!together_.empty());
            return true;
        }
        if (clip == clip_ && t == time_) return false;
        clip_ = clip;
        time_ = t;
        work_out(clip >= 0 && clip < static_cast<int>(clips_.size()));
        return true;
    }
    /// @brief Whether the clip and time of the last update() show bone @p bone: for an emitter.
    bool bone_visible(uint64_t bone) const {
        if (!together_.empty() && (mix_ || clip_ == kTogether)) return bone_visible_in(mix_ ? *mix_ : clips_, together_, bone);
        const bool playing = clip_ >= 0 && clip_ < static_cast<int>(clips_.size());
        const int use = playing ? clip_ : rest_;
        if (use < 0 || use >= static_cast<int>(clips_.size())) return true;
        return bone_visible_at(clips_[static_cast<size_t>(use)], bone, playing ? time_ : 0.0f);
    }
    /// @brief True when clip @p clip shows or hides some part after its first frame. With
    ///        @p anyBone every bone counts, not only the parts': one may carry an emitter.
    bool clip_toggles(int clip, float duration, bool anyBone = false) const {
        if (clip < 0 || clip >= static_cast<int>(clips_.size())) return false;
        for (const auto& [bone, keys] : clips_[static_cast<size_t>(clip)])
            if (bone && (anyBone || std::any_of(parts_.begin(), parts_.end(), [&](const Part& p) { return p.bone == bone; })))
                for (float k : keys)
                    if (k > kVisKeyEps && k <= duration) return true;
        return false;
    }

    size_t size() const { return parts_.size(); }
    uint32_t slot(size_t i) const { return i < parts_.size() ? parts_[i].slot : 0; }
    bool shown(size_t i) const {
        if (i >= parts_.size()) return false;
        return parts_[i].pick < 0 ? parts_[i].byClip : parts_[i].pick != 0;
    }
    bool picked(size_t i) const { return i < parts_.size() && parts_[i].pick >= 0; }
    bool ticked_on(size_t i) const { return i < parts_.size() && parts_[i].pick > 0; }
    /// @brief True for a far stand-in beside ordinary parts. The Parts list calls it a far copy
    ///        and offers it at every level. In a model of stand-ins alone they are the model.
    bool far_copy(size_t i) const { return ordinary_ && i < parts_.size() && parts_[i].standIn; }
    /// @brief The user's choice for one part, which no clip changes until clear_picks().
    void pick(size_t i, bool on) {
        if (i >= parts_.size()) return;
        parts_[i].pick = on ? 1 : 0;
        touch();
    }
    /// @brief pick() for every part made of the file's mesh @p slot.
    void pick_slot(uint32_t slot, bool on) {
        for (size_t i = 0; i < parts_.size(); ++i)
            if (parts_[i].slot == slot) pick(i, on);
    }
    void clear_picks() {
        for (Part& p : parts_) p.pick = -1;
        touch();
    }

private:
    static constexpr int kStale = -2, kTogether = -3;
    struct Part {
        uint32_t slot = 0;
        uint64_t bone = 0;
        bool standIn = false;
        bool byClip = true;
        signed char pick = -1;   ///< -1: as the clip has it
    };
    void touch() { clip_ = kStale; }
    void work_out(bool playing) {
        bool all = true, detail = false, any = false;
        for (Part& p : parts_) {
            p.byClip = bone_visible(p.bone);
            all = all && p.byClip;
            any = any || !p.standIn;
            detail = detail || (p.byClip && !p.standIn);
        }
        // A rest clip that hides every part up close is no rest pose: show the model.
        if (!playing && !all && any && !detail)
            for (Part& p : parts_) p.byClip = true;
    }

    std::vector<Part> parts_;
    bool ordinary_ = false;   ///< some part is no stand-in
    std::vector<ClipVisTracks> clips_;
    int rest_ = -1;
    int clip_ = kStale;   ///< kTogether: `together_`
    float time_ = 0;
    std::shared_ptr<const std::vector<ClipVisTracks>> mix_;   ///< begin_mix()'s; null: none
    std::vector<ClipShare> together_;                         ///< the clips that play together
};

} // namespace castlemist::extract
