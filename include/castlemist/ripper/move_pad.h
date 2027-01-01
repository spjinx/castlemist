/// @file
/// @brief The ground tree of the Unity export, worked out and played: where each walk, run and
///        sprint clip lies by its direction and speed, and how much of each plays at a velocity.
/// @ingroup ripper
///
/// The export builds one tree per weapon stance: a 2D tree over the speed to the right and the
/// speed ahead, in metres a second (docs/research/gw2-anim-blend-trees.md). The clips, the turns
/// and the speeds come from the export's own plan (plan_animator, clip_ground_speed). The tree
/// itself is built inside Unity, by Tree() of tools/unity/CastlemistAvatar/Editor/GW2Animator.cs:
/// ground_tree() goes by the same rules, and a test holds the two together.
///
/// The shares are those of Unity's "2D Freeform Directional" tree, by the method its author
/// published: R. S. Johansen, "Automated Semi-Procedural Animation for Character Locomotion",
/// 2009, section 6.3.1, equations 6.6, 6.7, 6.14 and 6.15.
///
/// The game itself does not blend like this: it plays one state at a time (move_state.h).
/// No window, no archive, no clock.

#pragma once

#include "castlemist/ripper/animator.h"
#include "castlemist/ripper/move_tree.h"

#include <string>
#include <vector>

namespace castlemist::ripper {

/// Where a clip goes that holds no speed and whose feet do not tell one, metres a second.
constexpr float kNoClipSpeed = 5.0f;

/// One clip of the tree.
struct MovePlace {
    std::string state;        ///< "Ground Run Forward Left"
    int clip = -1;            ///< index into the clips the tree was made for
    float right = 0, ahead = 0;   ///< metres a second; 0, 0 is the middle: standing
    float yaw = 0;            ///< degrees its clip is turned, left is positive
    bool ownSpeed = true;     ///< false: the file holds no speed for it
    bool byFeet = false;      ///< then: measured (clip_feet.h); else kNoClipSpeed stands in
    ClipFrom from = ClipFrom::None;

    float speed() const;
};

struct GroundTree {
    char stance = 'u';
    std::vector<MovePlace> places;   ///< the middle first, when the stance has a standing clip

    /// It holds a clip that goes somewhere.
    bool moves() const;
};

/// The tree of @p plan's stance. @p speeds is by the plan's clip indices, inches a second (0 = none).
/// @p feet, the same way, stands in where @p speeds has none.
GroundTree ground_tree(const AnimatorPlan& plan, const std::vector<float>& speeds, const std::vector<float>& feet = {});

/// Is this one of the states a ground tree is made of (its two standing ones too)?
bool is_ground_tree_state(const std::string& name);

/// The stances (a-z) whose tree has a clip of its own among @p tokens, unarmed first.
std::vector<char> ground_tree_stances(const castlemist::model::AnimMachine& machine, const std::vector<uint64_t>& tokens);

/// How much of each place plays at a velocity, 0..1; they add up to 1. Two clips in the same place
/// share it: ours, Unity leaves that open.
std::vector<float> place_shares(const std::vector<MovePlace>& places, float right, float ahead);

/// A speed that has a name: "Walk" 2.0. By the clip that goes ahead, else by the gait's first one.
struct MoveRing {
    std::string name;
    float speed = 0;
};
/// Slowest first. Gaits with the same speed are one ring ("Walk, run").
std::vector<MoveRing> ground_rings(const GroundTree& tree);

/// Plays a ground tree. All its clips go round together, as in Unity: each at the same part of its
/// length, in a time that is the mix of theirs.
class MovePad {
public:
    /// @p clips are the ones GroundTree::places name. Copies what it needs of them.
    MovePad(GroundTree tree, const std::vector<MoveClip>& clips);

    /// Where the dot goes, metres a second. Kept within reach().
    void ask(float right, float ahead);
    float asked_right() const { return asked_[0]; }
    float asked_ahead() const { return asked_[1]; }
    /// How far out the dot can go: a little over the fastest clip.
    float reach() const { return reach_; }

    /// The velocity follows the dot within a tenth of a second or so, so a jump of the dot is no
    /// jump of the pose. That is ours: in Unity your own controller does this.
    void step(float dt);
    float right() const { return now_[0]; }
    float ahead() const { return now_[1]; }
    float speed() const;

    const GroundTree& tree() const { return tree_; }
    /// By place.
    const std::vector<float>& shares() const { return shares_; }
    const std::vector<MoveLayer>& layers() const { return layers_; }

private:
    void mix(float dt);

    GroundTree tree_;
    std::vector<float> lengths_;   ///< seconds, by place
    float asked_[2] = {0, 0}, now_[2] = {0, 0};
    float reach_ = 1.0f, phase_ = 0.0f;
    std::vector<float> shares_;
    std::vector<MoveLayer> layers_;
};

}  // namespace castlemist::ripper
