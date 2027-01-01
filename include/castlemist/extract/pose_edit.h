/// @file
/// @brief Bends a rig by hand: which joints to offer, how far each one goes, reaching with a hand
///        or a foot, the mirror, undo, and ready hand shapes.
/// @ingroup extract
///
/// Pure: no window, no renderer. A pose starts from the bones of one moment (a clip's, or the
/// rest pose) and gives back the bones as they stand after every change.
///
/// All turns are kept as "how far from the rest pose, seen from the joint above", in the model's
/// own axes (it looks along -Y, up is -Z, its left is +X). The same turn then means the same thing
/// on every rig, whatever the axes its bones were made with.

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/skeleton_nodes.h"
#include "castlemist/native/granny_pose.hpp"

namespace castlemist::extract {

using RigPose = std::vector<castlemist::granny::PoseXform>;

struct PoseVec { float x = 0, y = 0, z = 0; };
struct PoseQuat { float x = 0, y = 0, z = 0, w = 1; };

enum class PoseRole : uint8_t {
    Other, Body, Hips, Spine, Neck, Head, Jaw, Collar, Shoulder, Elbow, Wrist, Thumb, Finger,
    Hip, Knee, Ankle, Toes, Leg, Tail, Wing, Ear, Claw, Tongue
};
/// Which group of dots a joint belongs to.
enum class PosePart : uint8_t { Body, Hands, More };
enum class PoseSide : uint8_t { Middle, Left, Right };

/// The three numbers of a joint, in degrees from the rest pose. Bend closes an elbow, a knee or a
/// finger and leans a back forward; side goes away from the body; turn is around the bone itself.
/// Both sides of the body have the same signs.
struct PoseTurn { float bend = 0, side = 0, turn = 0; };

struct PoseJoint {
    std::string name;            ///< without what stands before the last ':'
    std::string label;           ///< plain words: "Left elbow"
    int parent = -1;             ///< the joint it hangs on (for a flat rig, the one it ought to)
    int partner = -1;            ///< the same joint of the other side
    int next = -1;               ///< where the bone goes to
    PoseRole role = PoseRole::Other;
    PosePart part = PosePart::More;
    PoseSide side = PoseSide::Middle;
    int number = 0;              ///< 2 of "Spine02"; 0: none
    int finger = -1;             ///< 0 thumb .. 4 little finger
    int twist_of = -1;           ///< a helper that takes a part of this wrist's turn
    bool handle = false;         ///< offered to the user
    PoseVec axes[3];             ///< bend, side, turn; right-handed, model space, rest pose
    float low[3] = {-180, -180, -180}, high[3] = {180, 180, 180};
    castlemist::granny::PoseXform rest;
    PoseVec offset;              ///< from the parent's place to its own, at rest
};

/// The joints of one model, read for posing.
struct PoseRig {
    std::vector<PoseJoint> joints;   ///< one for each of the model's, in its order
    std::vector<int> order;          ///< parents before children
    float height = 0;                ///< from the lowest to the highest joint, at rest
    bool flat = false;               ///< the file hangs all bones on one: the chains are guessed by name

    int find(std::string_view name) const;
    int first(PoseRole role, PoseSide side = PoseSide::Middle) const;
    bool usable() const;             ///< at least one joint to offer
};
PoseRig pose_rig(const std::vector<ModelJoint>& joints, const std::vector<RigNodeKind>& kinds);
RigPose rest_pose(const PoseRig& rig);

/// What a bone's name (without what stands before the last ':') says.
struct PoseName {
    PoseRole role = PoseRole::Other;
    PoseSide side = PoseSide::Middle;
    int number = 0, finger = -1;
};
PoseName pose_name(const std::string& bone);

/// @name The three numbers of a turn, and back
/// @{
PoseTurn turn_of(const PoseJoint& joint, PoseQuat q);
PoseQuat quat_of(const PoseJoint& joint, PoseTurn t);
/// @}

enum class HandShape : uint8_t { Relaxed, Fist, Point, Open, Holding };
inline constexpr int kHandShapes = 5;
/// The turn of each finger's joints: [thumb .. little finger][joint].
struct HandTurns { std::array<std::array<PoseTurn, 3>, 5> of{}; };
/// The shape as numbers read off the game's human clips, for a rig without such a clip.
HandTurns usual_hand(HandShape shape);

/// What an edit changes; two of them are all that undo needs.
struct PoseState {
    std::vector<PoseQuat> turn;      ///< from the rest pose, seen from the parent
    std::vector<PoseVec> offset;     ///< from the parent's place, as if the parent stood at rest
};

class PoseEditor {
public:
    PoseEditor() = default;
    PoseEditor(std::shared_ptr<const PoseRig> rig, const RigPose& start);

    bool on() const { return rig_ && !world_.empty(); }
    const PoseRig& rig() const { return *rig_; }
    const RigPose& world() const { return world_; }
    /// The pose it began with, or the one last loaded: where "reset" goes back to.
    void start_from(const RigPose& pose);

    bool limits() const { return limits_; }
    void set_limits(bool on) { limits_ = on; }
    /// Moving the whole body leaves the feet where they stand, as far as the legs reach.
    bool feet_stay() const { return feet_stay_; }
    void set_feet_stay(bool on) { feet_stay_ = on; }

    PoseTurn turn(int joint) const;
    /// The range of @p axis (0 bend, 1 side, 2 turn) in use for @p joint, degrees.
    void range(int joint, int axis, float& low, float& high) const;
    bool set_turn(int joint, PoseTurn turn);
    /// The axis a ring of @p joint goes around now, model space.
    PoseVec axis(int joint, int axis) const;
    /// Pulls a joint to a place in model space: a hand or a foot with its whole limb, a head with
    /// the neck, a tail or a wing with the bones before it, the body as a whole.
    bool pull(int joint, PoseVec to);
    bool move_body(PoseVec by);
    /// How high the lowest foot is over where it stands at rest, in parts of the figure's height.
    float feet_gap() const;
    /// Moves the whole figure up or down until that is @p gap.
    void stand(float gap);

    bool reset(int joint);
    bool reset_all();
    /// One side's joints get the other side's pose.
    bool copy_side(PoseSide from);
    /// The whole pose as in a mirror.
    bool flip();
    bool set_hand(PoseSide side, const HandTurns& hand);
    HandTurns hand(PoseSide side) const;

    /// Call before a change that undo should take back in one go.
    void begin_step();
    bool undo();
    bool redo();
    bool can_undo() const;
    bool can_redo() const { return !redo_.empty(); }
    /// Something differs from the pose it began with.
    bool changed() const;

    const PoseState& state() const { return now_; }
    /// Takes a whole pose; @p shape (3x3 a joint: the bone's own stretch) may be empty.
    bool set_state(PoseState s, std::vector<std::array<float, 9>> shape = {});
    const std::vector<std::array<float, 9>>& shape() const { return shape_; }

private:
    void solve();
    void set_relative(int joint, PoseQuat q);
    void face(int joint, PoseQuat world_turn);
    void aim(int joint, PoseVec from, PoseVec to, float share);
    void reach(int top, int middle, int end, PoseVec to);
    void pull_chain(const std::vector<int>& chain, int end, PoseVec to);
    bool pull_limb(int joint, PoseVec to);
    PoseTurn within(int joint, PoseTurn t) const;
    std::vector<int> chain_to(int joint) const;
    std::vector<int> feet() const;
    int body() const;

    std::shared_ptr<const PoseRig> rig_;
    PoseState now_, start_;
    std::vector<std::array<float, 9>> shape_, start_shape_;
    std::vector<PoseQuat> facing_;       // each joint's turn from rest in model space
    RigPose world_;
    struct Step { PoseState state; std::vector<std::array<float, 9>> shape; };
    std::vector<Step> undo_, redo_;
    bool limits_ = true, feet_stay_ = true;
};

/// The shape out of the model's own clips: a clip known to show it, at the moment that shows it
/// best. False when the model has none of them, or the clip leaves the fingers alone.
bool hand_from_clips(const PoseRig& rig, const std::vector<ModelJoint>& joints,
                     const std::vector<castlemist::granny::Anim>& clips, HandShape shape, HandTurns& out);

} // namespace castlemist::extract
