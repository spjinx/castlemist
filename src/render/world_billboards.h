/// @file
/// @brief Placed props with bones that turn to the camera (castlemist/extract/billboard_pose.h) or swing
///        (castlemist/extract/spring_bones.h): the skin palettes of their placements, one each, as each is
///        turned another way on the map.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

#include "castlemist/extract/billboard_pose.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/extract/spring_bones.h"
#include "castlemist/render/world_view.h"

#include "detail/math.h"
#include "world_materials.h"

namespace castlemist::render {

class WorldBillboards {
public:
    void reset(size_t models) {
        models_.assign(models, {});
        poses_.clear();
        swung_.clear();
    }
    /// Model @p m's bones; true when a vertex hangs on one that turns or swings. The bones borrow @p preview.
    bool set(uint32_t m, const ModelPreview& preview);

    /// How far from @p center a vertex of @p preview can get, whichever way its bones turn; model units.
    static float reach(const ModelPreview& preview, const float center[3]);

    /// The camera of the frame; drops the poses of the last one. @p clock is the view's, seconds: the bones
    /// swing on by what went by since the last frame. @p wind in units a second. Placements that were not
    /// drawn for a while start again at rest.
    void begin_frame(const WorldCamera& cam, double clock, const float wind[3]);
    /// Something drawn since begin_frame() has not come to rest, or never will in this wind.
    bool swinging() const { return swinging_; }
    /// Placements whose bones swung on since begin_frame().
    int swung() const { return swings_; }

    /// Appends to @p out the skin palette (pose_palette's layout, a matrix a bone) of model @p m placed by
    /// @p world. @p clip says what the placement plays, by any number that stands for it, and @p rig and
    /// @p seconds where that is now; null: nothing, the bones are where the skin was made. Placements of one
    /// model and clip share the clip's pose. Returns the bones, 0 for a model without such a bone.
    size_t append(uint32_t m, int clip, const PoseRig* rig, double seconds, const Mat4& world, std::vector<float>& out);

private:
    struct Model {
        std::vector<castlemist::granny::PoseBone> bones;
        castlemist::extract::BillboardRig rig;
        castlemist::extract::SpringRig springs;
        float far_from = 0, far_to = 0;   ///< model units: from here on the clip counts more and more, then alone
    };
    struct Swung {   ///< one placement
        castlemist::extract::SpringState state;
        uint64_t frame = 0;               ///< the last that drew it
    };
    void swing(uint32_t m, const PoseRig* rig, double seconds, const Mat4& world);
    struct Shared {   ///< before the turn
        castlemist::extract::BillboardRig::Pose pose;
        std::vector<float> palette;
    };
    std::vector<Model> models_;
    std::map<std::pair<uint32_t, int>, Shared> poses_;   ///< this frame's, by model and clip
    castlemist::extract::BillboardView view_;
    castlemist::extract::BillboardRig::Pose turned_;     ///< scratch
    /// By model and place. Two of one model at the very same place are one.
    std::map<std::pair<uint32_t, std::array<float, 16>>, Swung> swung_;
    double clock_ = 0;
    float step_ = 0;                                     ///< the frame's seconds
    float wind_[3] = {0, 0, 0};
    float eye_[3] = {0, 0, 0};
    uint64_t frame_ = 0;
    int swings_ = 0;
    int fresh_ = 0;                                      ///< placements that were found at rest this frame
    bool swinging_ = false;
};

} // namespace castlemist::render
