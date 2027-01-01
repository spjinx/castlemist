/// @file
/// @brief Bones that turn to the camera: a flame, a glow, a halo (docs/research/gw2-engine-model-parts.md, chapter 3).
/// @ingroup extract
///
/// Pure: no clock, no renderer. A view makes one BillboardView from the camera's view direction (all such
/// bones of a picture are parallel, wherever they stand) and calls BillboardRig::turn() on the pose of a
/// frame, after the clip. A rig without such bones costs one test.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "castlemist/native/granny_pose.hpp"

struct ModelPreview;

namespace castlemist::extract {

/// The file's own numbers (`boneFlags`), so ModelJoint::billboard is one of these.
inline constexpr uint8_t kBillboardUpright = 1;   ///< turns about the up axis only, like a candle's flame
inline constexpr uint8_t kBillboardFull = 2;      ///< faces the camera fully, like a glow

/// Of a bone's flags: the kind, 0 = none. A bone with both bits is upright, as in the client.
constexpr uint8_t billboard_kind(uint32_t flags) {
    return flags & 1u ? kBillboardUpright : flags & 2u ? kBillboardFull : 0;
}

/// The two turns of a picture, for column vectors, in the space of the pose: +Y points to the viewer, X lies
/// level, Z down (upright) or as far down as it can be (full).
struct BillboardView {
    float upright[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    float full[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
};

/// @param look       where the camera looks, in the space of the map (up is -Z); any length.
/// @param screen_up  the camera's own up there. Only used when it looks straight up or down, where
///                   nothing else says what is level: the turn is then the one it comes from as the
///                   camera tilts away. (The client keeps the turn of the picture before.)
BillboardView billboard_view(const float look[3], const float screen_up[3]);

/// @p view seen from inside a placed model: @p placement is its row-vector matrix (p' = p M, 16 floats).
BillboardView billboard_in(const BillboardView& view, const float placement[16]);

class BillboardRig {
public:
    using Pose = std::vector<castlemist::granny::PoseXform>;

    BillboardRig() = default;
    /// @p kinds and @p parents by bone; a parent comes before its children.
    BillboardRig(const std::vector<uint8_t>& kinds, const std::vector<int>& parents);
    /// The bones of a ModelPreview (joints) or of anything with `billboard` and `parent`.
    template <class Joints>
    static BillboardRig of(const Joints& joints) {
        std::vector<uint8_t> kinds;
        std::vector<int> parents;
        for (const auto& j : joints) {
            kinds.push_back(j.billboard);
            parents.push_back(j.parent);
        }
        return {kinds, parents};
    }

    bool any() const { return !bones_.empty(); }

    /// Turns the bones of @p pose. Each keeps its place and its size, and what hangs on it follows.
    void turn(Pose& pose, const BillboardView& view) const;
    /// Calls @p f with every bone turn() moves.
    template <class F>
    void each_moved(F&& f) const {
        for (const Bone& b : bones_) f(static_cast<size_t>(b.bone));
    }

private:
    /// A bone that turns or hangs on one that does, parents first.
    struct Bone {
        int bone = 0;
        int above = -1;      ///< the nearest one above it that turns, as an index in `bones_`
        uint8_t kind = 0;    ///< 0: only follows
    };
    std::vector<Bone> bones_;
    size_t rig_ = 0;         ///< bones of the whole rig
};

/// Whether a vertex of @p model hangs on a bone that turns: many such bones carry only particles.
bool billboards_show(const ModelPreview& model);

} // namespace castlemist::extract
