/// @file
/// @brief The people on a mount or a chair, ready to show beside its model: one body with the clips
///        it needs, and the seats it is on (castlemist/ripper/riders.h builds it).
/// @ingroup extract
///
/// The mount's own model stays as it is: a view draws the body beside it, once per seat, posed by
/// the clip with the name of the one the mount plays. Both 3D views follow the same rules here.

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/seat_pose.h"

namespace castlemist::extract {

struct RiderPlace {
    SeatPose seat;
    /// The body's clip on this seat whatever the mount plays; -1 = the one with the mount's name.
    int own_clip = -1;
};
/// A clip of the mount: its name as the views know it (from inside the clip) and as the file lists it.
/// They can differ (the springer's `ummidle`), and the riders go by the second.
struct HostClipName {
    uint64_t inside = 0, listed = 0;
};
struct RiderScene {
    std::shared_ptr<const ModelPreview> body;
    std::vector<RiderPlace> places;
    int rest = -1;                       ///< the clip of a body on a mount that plays none (its idle)
    std::vector<uint64_t> clip_names;    ///< by the body's clip: its name's token
    std::vector<HostClipName> host_names;  ///< the mount's, by its clip
    float glow[4] = {0, 0, 0, 0};        ///< the game shaders' "sylglow" (ripper::shader_glow)
};

/// The name token of a clip: what a mount's clip and its rider's have in common.
uint64_t clip_name_token(const ModelPreview& model, size_t clip);

std::vector<HostClipName> host_clip_names(const ModelPreview& mount);
/// The listed name of the mount's clip called @p name; @p clip is its number, -1 = not known.
uint64_t host_clip_name(const RiderScene& scene, const std::string& name, int clip = -1);

/// One seat's clip and time as the mount's clip runs on.
class RiderPlay {
public:
    struct At {
        int clip = -1;
        float time = 0.0f;
        bool missing = false;   ///< the body has no clip of that name: it holds the pose it was in
    };
    /// @param host_name  the mount's clip as a name token, 0 = it plays none
    /// @param host_clip  its number; a seat's own clip runs on when the mount changes its
    At step(const RiderScene& scene, const RiderPlace& place, uint64_t host_name, int host_clip, float host_time,
            float host_length, bool playing);

private:
    RiderClock clock_;
    int clip_ = -1;
    float time_ = 0.0f;
};

/// What a view shows of the mount in this frame.
struct RiderHost {
    const std::vector<castlemist::granny::PoseBone>* bones = nullptr;
    const std::vector<castlemist::granny::PoseXform>* pose = nullptr;   ///< by bone, model space
    const std::vector<castlemist::granny::Anim>* clips = nullptr;
    int clip = -1;                      ///< the one on show, -1 = none
    float time = 0.0f;
    bool playing = false;
    const castlemist::granny::PoseMixer* mix = nullptr;   ///< several clips at once: the riders mix theirs
    double seconds = 0.0;               ///< a clock that runs on: for a seat's own clip on a still mount
};

/// @brief The riders of one view: each frame a pose and a place per seat, from the mount's.
class RiderStage {
public:
    explicit RiderStage(std::shared_ptr<const RiderScene> scene);
    struct Rider {
        std::vector<castlemist::granny::PoseXform> pose;   ///< by the body's joint, its own space
        castlemist::granny::PoseXform at;                  ///< from there to the mount's model space
        RiderPlay::At play;                                ///< the clip (none in a mix)
    };
    void step(const RiderHost& host);
    const RiderScene& scene() const { return *scene_; }
    const std::shared_ptr<const RiderScene>& shared() const { return scene_; }
    const std::vector<Rider>& riders() const { return riders_; }
    /// A rider has no clip for what the mount does and holds a pose.
    bool missing() const { return missing_; }
    /// A rider moves although the mount plays nothing.
    bool moves_alone() const { return alone_; }

private:
    struct Seat {
        RiderPlay play;
        castlemist::granny::PoseMixer mixer;
        int rider_bone = -1;
        std::vector<castlemist::granny::MixLayer> layers;
    };
    std::shared_ptr<const RiderScene> scene_;
    std::vector<castlemist::granny::PoseBone> bones_;
    std::vector<Seat> seats_;
    std::vector<Rider> riders_;
    bool missing_ = false, alone_ = false;
};

}  // namespace castlemist::extract
