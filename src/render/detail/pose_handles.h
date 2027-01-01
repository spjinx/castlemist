/// @file
/// @brief The dots and rings of a pose made by hand: where they are on the screen, which one is
///        under the mouse, what a drag means, and their triangles. Pure, no device.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include <vector>

#include "castlemist/extract/pose_edit.h"
#include "castlemist/render/pose_view.h"
#include "detail/math.h"

namespace castlemist::render {

/// The camera as seen from the model's own space.
struct HandleCamera {
    Mat4 to_clip;
    Vec3 right, up, ahead;     ///< unit
    float focal = 1;           ///< pixels one unit is long, one unit away
    float width = 1, height = 1;
    float scale = 1;           ///< the screen's scale: 1 at 96 dpi

    HandleCamera(const Mat4& model, const Mat4& view, const Mat4& proj, float w, float h, float dpi);
    /// False behind the camera. @p per_unit: how many pixels one unit is long there.
    bool place(Vec3 p, float& x, float& y, float* per_unit = nullptr) const;
};

struct HandleHit {
    int joint = -1;
    int ring = -1;             ///< 0 bend, 1 side, 2 turn, of the picked joint
    bool operator==(const HandleHit&) const = default;
};

std::vector<int> joints_shown(const castlemist::extract::PoseRig& rig, const PoseDots& dots, int picked);
/// A ring that has nowhere to go is left out.
bool ring_shown(const castlemist::extract::PoseEditor& pose, int joint, int ring);
HandleHit hit_handles(const HandleCamera& camera, const castlemist::extract::PoseEditor& pose, const PoseDots& dots,
                      int picked, float x, float y);

/// A drag of a dot or a ring: from the pose it began with, so that going back undoes it.
class HandleDrag {
public:
    HandleDrag() = default;
    HandleDrag(const HandleCamera& camera, const castlemist::extract::PoseEditor& pose, HandleHit what, float x, float y);
    /// False while the mouse has not gone far enough to mean it, or nothing changed.
    bool move(const HandleCamera& camera, castlemist::extract::PoseEditor& pose, float x, float y);
    bool held() const { return what_.joint >= 0; }
    bool moved() const { return moved_; }
    HandleHit what() const { return what_; }

private:
    HandleHit what_;
    bool moved_ = false;
    float down_x_ = 0, down_y_ = 0, last_x_ = 0, last_y_ = 0;
    Vec3 at_{}, axis_{};
    float turned_ = 0;                          // radians so far, about axis_
    castlemist::extract::PoseTurn turn_;
    castlemist::extract::PoseState start_;
};

/// A triangle's corner: pixels from the top left, colour.
struct HandleVtx { float x, y, r, g, b, a; };
void draw_handles(const HandleCamera& camera, const castlemist::extract::PoseEditor& pose, const PoseDots& dots,
                  int picked, HandleHit under, std::vector<HandleVtx>& out);

/// A view's hand pose (state.h: g_by_hand).
struct ByHand {
    std::shared_ptr<const castlemist::extract::PoseRig> rig;   // read when first asked for
    castlemist::extract::PoseEditor now, kept;
    PoseDots dots;
    int picked = -1;
    HandleHit under;
    HandleDrag drag;
    unsigned version = 0;
};

} // namespace castlemist::render
