/// @file
/// @brief Where a rider sits: the game's seat rule, on composed poses.
/// @ingroup extract
///
/// A seat hangs on a bone of the mount and takes that bone's place and turn, not its size (the
/// raptor's MountA is 0.76 of the bones around it and its rider is not). The seat's own offset
/// and turn follow, then those for the rider's body, then the rider's bone (almost always the
/// root) is laid on it. docs/research/gw2-engine-riding-and-gear.md has the evidence.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "castlemist/native/granny_pose.hpp"

namespace castlemist::extract {

/// One seat for one body, in the game's own numbers (offsets in units, turns in degrees).
struct SeatPose {
    uint64_t host_bone = 0, rider_bone = 0;   ///< bone tokens; 0 or not there = the root
    float offset[3] = {0, 0, 0}, turn[3] = {0, 0, 0};
    float body_offset[3] = {0, 0, 0}, body_turn[3] = {0, 0, 0};   ///< added for the rider's race and sex
};

/// The bone with this token (names count after the last ':' and without case), -1 = none.
int seat_bone(const std::vector<std::string>& names, uint64_t token);

/// @brief A bone's place and turn without its size. A bone with a side of no length keeps the
///        axes it has left, so the result is always a plain turn.
castlemist::granny::PoseXform without_size(const castlemist::granny::PoseXform& bone);

/// a after b: what b does, then a.
castlemist::granny::PoseXform then(const castlemist::granny::PoseXform& a, const castlemist::granny::PoseXform& b);
/// The way back of a plain turn and move.
castlemist::granny::PoseXform way_back(const castlemist::granny::PoseXform& plain);

/// @brief From the rider's model space to the mount's.
/// @param host   the pose of the seat's bone on the mount; null = the bone is missing: the origin.
/// @param rider  the pose of the rider's bone; null = the origin.
castlemist::granny::PoseXform seat_pose(const SeatPose& seat, const castlemist::granny::PoseXform* host,
                                        const castlemist::granny::PoseXform* rider);

/// The same as a row-major matrix for row vectors.
void row_matrix(const castlemist::granny::PoseXform& x, float out[16]);

/// @brief The rider's own clock for a clip that is not the mount's: it runs on with the mount's
///        time, over the point where the mount's clip starts again.
class RiderClock {
public:
    /// @param host_time   where the mount's clip is, seconds
    /// @param host_length its length; the time jumps back by it when it starts again
    /// @param playing     it plays; else a jump back is the user's own
    /// @return where a clip of @p length is.
    float step(int host_clip, float host_time, float host_length, bool playing, float length);

private:
    static constexpr int kNone = -1000;
    int clip_ = kNone;
    float last_ = 0.0f, at_ = 0.0f;
};

}  // namespace castlemist::extract
