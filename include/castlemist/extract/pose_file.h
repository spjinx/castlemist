/// @file
/// @brief A pose made by hand (pose_edit.h) as a small text: bone names and turns, so that it
///        comes back as it was on the same body and as well as it can on another one.
/// @ingroup extract
///
///     Castlemist pose 1
///     name My wave
///     model Human male
///     body 1f2e3d4c5b6a7988          the rig it was made on
///     feet 0.0120                    how high the lowest foot is, in parts of the height
///     bone ElbowL 92.41 3.10 -12.00  bend, side and turn in degrees
///     free HairL01 0.1 0 0 0.99      another bone's turn, x y z w
///     move COG 0 0.01 -0.2           how far from its place, in parts of the height
///     size Head 1.2 0 0 0 1.2 0 0 0 1.2
///
/// A bone that is as at rest is left out. "free", "move" and "size" of any bone but the body's
/// centre are taken on the same rig only.

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "castlemist/extract/pose_edit.h"

namespace castlemist::extract {

struct PoseFile {
    struct Bone {
        std::string name;
        std::optional<PoseTurn> turn;
        std::optional<PoseQuat> free;
        std::optional<PoseVec> move;
        std::optional<std::array<float, 9>> size;
    };
    std::string name, model;
    uint64_t body = 0;
    float feet = 0;
    std::vector<Bone> bones;
};

/// Tells one body from another: the joints a user can bend, and where they are at rest.
uint64_t pose_body(const PoseRig& rig);

PoseFile keep_pose(const PoseEditor& pose, std::string name, std::string model);
std::string write_pose(const PoseFile& file);
/// Nothing for a text that is no pose; a line it does not know is left out.
std::optional<PoseFile> read_pose(std::string_view text);

/// Puts @p file on @p pose. How many of its bones found one here; 0: nothing was changed.
int apply_pose(PoseEditor& pose, const PoseFile& file);

} // namespace castlemist::extract
