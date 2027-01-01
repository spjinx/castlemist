/// @file
/// @brief Bones that swing: ears, tails, capes, coat flaps, plush toys on a back
///        (docs/research/gw2-engine-model-parts.md, chapter 2).
/// @ingroup extract
///
/// Pure: no clock, no renderer. A SpringRig is what a model's skeleton says about its springs and never
/// changes, so many placements of one model share it. A SpringState is where the springs of one of them are.
/// Each frame: advance() with the pose of the clip and the time that passed, then apply() on any copy of that
/// pose, as often as wanted. After the clip and the turn to the camera of a head, before the bones that turn
/// to the camera themselves (extract/billboard_pose.h): the client's order.
///
/// The rules are the client's. It takes one step a picture and pulls (gravity, wind, limits) once a step,
/// so its bones swing harder the more pictures it draws. Here they always swing as it does at 60 pictures a
/// second: a longer wait is cut into steps of that size, a shorter one pulls less.

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/spring_bone.hpp"

struct ModelPreview;

namespace castlemist::extract {

/// A clip that plays now; its tracks change the springs' numbers.
struct SpringClip {
    const castlemist::granny::Anim* clip = nullptr;
    float seconds = 0;
    float strength = 1;
};

/// The clips of a mix, for SpringFrame::clips.
std::vector<SpringClip> spring_clips(const castlemist::granny::PoseMixer& mix);

/// What a frame brings.
struct SpringFrame {
    float seconds = 0;                       ///< since the last one; more than half a second counts as that
    const float* placement = nullptr;        ///< row-vector 4x4 (p' = p M): the model on the map; null = as it is
    float wind[3] = {0, 0, 0};               ///< the map's wind, units a second, gust and all
    float fade = 0;                          ///< 1: far away, the bones follow the clip
    const SpringClip* clips = nullptr;
    size_t clip_count = 0;
};

class SpringRig;

/// Where the springs of one model on show are. Empty until the first advance().
class SpringState {
public:
    bool started() const { return !bobs_.empty(); }
    /// Not at rest: the view should go on drawing.
    bool moving() const { return started() && !resting_; }
    void clear() { *this = {}; }

private:
    friend class SpringRig;
    struct Bob {
        float at[3] = {0, 0, 0};         ///< the bone, on the map
        float tangent[3] = {0, 0, 0};    ///< which way its side points, there
        float pivot[3] = {0, 0, 0};      ///< the bone above it, for its speed
        float parent[3] = {0, 0, 0};     ///< the same, for how that one moved
        float axis[3] = {1, 0, 0};       ///< it swings about this ...
        float turn = 0;                  ///< ... by this many radians a second
        float slide[3] = {0, 0, 0};      ///< and gets longer this fast
        float side = 0;                  ///< which way it is twisted
    };
    struct Place { float lin[9]; float pos[3]; };
    std::vector<Bob> bobs_;              ///< one a spring
    std::vector<float> values_;          ///< the springs' numbers now, kSpringValues each
    std::vector<Place> given_;           ///< the pose it was made from, one a slot of the rig
    Place model_{{1, 0, 0, 0, 1, 0, 0, 0, 1}, {0, 0, 0}};
    float wind_[3] = {0, 0, 0};
    float fade_ = 0;
    float calm_ = 0;                     ///< seconds since something moved
    bool resting_ = false;
};

class SpringRig {
public:
    using Pose = std::vector<castlemist::granny::PoseXform>;

    /// One bone of the skeleton, parents first.
    struct Bone {
        uint64_t token = 0;
        int parent = -1;
        const float* local_pos = nullptr;   ///< 3: its place in its parent, as made
        const float* inv_world = nullptr;   ///< 16: model to bone, as made
        std::shared_ptr<const castlemist::model::SpringBone> spring;
    };

    SpringRig() = default;
    explicit SpringRig(const std::vector<Bone>& bones);
    /// The bones of a ModelPreview (joints) or of a model::Skeleton. @p token: a name's token64.
    template <class Bones, class Token>
    static SpringRig of(const Bones& bones, Token&& token) {
        bool any = false;
        for (const auto& b : bones) any = any || b.spring;
        if (!any) return {};
        std::vector<Bone> out;
        out.reserve(bones.size());
        for (const auto& b : bones) out.push_back({token(b.name), b.parent, b.localPos, b.invWorld, b.spring});
        return SpringRig(out);
    }

    bool any() const { return !springs_.empty(); }
    size_t size() const { return springs_.size(); }
    bool feels_wind() const { return wind_; }

    /// One frame on: @p pose is the clip's, without the springs. The first call finds them already at rest.
    /// True when something moved.
    bool advance(SpringState& state, const Pose& pose, const SpringFrame& frame) const;
    /// Lets time pass at one place until they hang still; at most @p seconds.
    void settle(SpringState& state, const Pose& pose, const SpringFrame& frame, float seconds = 20.0f) const;
    /// Moves the bones of @p pose, which is the clip's again. Nothing before the first advance().
    void apply(const SpringState& state, Pose& pose) const;
    /// Calls @p f with every bone apply() may move.
    template <class F>
    void each_moved(F&& f) const {
        for (const Slot& s : slots_)
            if (s.moves) f(static_cast<size_t>(s.bone));
    }

private:
    /// A bone that moves or that something hangs on, parents first.
    struct Slot {
        int bone = 0;
        int above = -1;       ///< its parent's slot
        bool moves = false;
    };
    struct Link {
        int at = 0;           ///< slots: the other bone ...
        int from = 0;         ///< ... and its parent, whose axes the direction is in
        float dir[3] = {0, 0, 0};
        float least = 0, most = 0;
    };
    struct Spring {
        std::shared_ptr<const castlemist::model::SpringBone> file;
        int slot = 0, above = 0;
        int turned = 0;                   ///< the slot it turns: its own, or the one above
        std::vector<int> below;           ///< what hangs on `turned`, itself left out
        float tangent[3] = {0, 0, 0};     ///< across its length, in the parent
        float rest[3] = {0, 0, 0};        ///< its place in the parent as made
        float made[3] = {0, 0, 0};        ///< its place in the model as made ...
        float made_side[3] = {0, 0, 0};   ///< ... and its tangent there
        std::vector<Link> links;
    };
    using Place = SpringState::Place;
    struct Work;

    void take(const Pose& pose, std::vector<Place>& out) const;
    void values(const SpringFrame& frame, std::vector<float>& out) const;
    void start(SpringState& state, const Place& model) const;
    /// One step of @p h seconds on the pose in @p work; 0: only puts the bones where they are.
    /// Returns how fast the fastest of them turned, in radians a second (of its length, for one that slides).
    template <bool Live>
    float step(SpringState& state, Work& work, const Place& model, const Place& before, float h) const;
    void put(const Work& work, Pose& pose) const;

    std::vector<Slot> slots_;
    std::vector<Spring> springs_;
    size_t rig_ = 0;          ///< bones of the whole rig
    bool wind_ = false;
};

/// The springs of a ModelPreview.
SpringRig spring_rig(const ModelPreview& model);
/// Whether a vertex of @p model hangs on a bone they move.
bool springs_show(const ModelPreview& model);

} // namespace castlemist::extract
