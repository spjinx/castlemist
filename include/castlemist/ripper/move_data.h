/// @file
/// @brief What a MoveRunner needs of the archive: a model's animation machine, its blend trees,
///        a mount's movement settings and the clips they play.
/// @ingroup ripper
///
/// Slow (content packs, banks, clips): for a worker thread. Nothing here writes.

#pragma once

#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/ride_trail.h"
#include "castlemist/native/granny_anim.hpp"
#include "castlemist/ripper/move_pad.h"
#include "castlemist/ripper/move_state.h"
#include "castlemist/world/travel.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace castlemist::ripper {

/// The blend trees and the mounts' movement packages of an archive.
struct MoveLibrary {
    std::vector<std::shared_ptr<const BlendTree>> trees;
    size_t unread = 0;   ///< trees that do not hold together
    /// By a mount skin's model: how its mount moves. The skin (type 302) names its mount (298),
    /// that its movement package (304).
    std::unordered_map<uint32_t, std::shared_ptr<const castlemist::world::MountPackage>> packages;
    size_t unreadPackages = 0;   ///< packages that do not hold together
    /// What a rider's moves on a map need: each mount's package, its energy, every modifier by name.
    std::shared_ptr<const castlemist::world::TravelKit> travel;
    /// What a mount's clips leave behind, by the name the list of models has for it (AnimMachineModelRef::listeners).
    std::map<std::array<uint8_t, 16>, std::shared_ptr<const castlemist::extract::RideMarks>> marks;
};
/// Reads every content pack once. @p stop is asked before each; null when it said so or when
/// the archive has no content.
std::shared_ptr<const MoveLibrary> read_move_library(const castlemist::extract::AnimReadFile& read,
                                                     const std::function<bool()>& stop = {});

/// A model ready to move.
struct MoveModel {
    MoveSetup setup;
    std::shared_ptr<const std::vector<castlemist::granny::Anim>> clips;   ///< by MoveSetup::clips
    std::shared_ptr<const std::vector<castlemist::extract::ClipVisTracks>> clip_parts;   ///< what each shows and hides
    int machine = -1;
    bool mount = false, player = false;
    /// Whose package a mount moves with: 0 = its own, else another model of its machine (a file id).
    uint32_t settings_of = 0;
    bool own_gaits = false;      ///< a creature's limits are from its own clips; else they are the player's
    /// The tree the Unity export builds of the same clips, for MoveSetup::stance; its clips are by
    /// MoveSetup::clips. Empty for a mount, and for a model without such clips.
    GroundTree ground;
    std::vector<char> stances;   ///< the ones to choose from: they have ground clips of their own
    std::shared_ptr<const castlemist::extract::RideMarks> marks;   ///< what a mount leaves behind; null: nothing
    std::string error;           ///< why it can't move; the rest is empty then
};

/// The machine @p model plays: bound to the file itself, or to the rig file it names. -1 = none.
int machine_of_model(const castlemist::extract::AnimGraphView& graph, uint32_t model_file, uint32_t rig_file);

/// @brief Everything for @p model_file. @p library is only asked for (by calling it) when the
///        machine has blend trees. @p stance is one of MoveModel::stances; 0 = the one it stands in
///        unarmed, else its first. @p travels: it goes over a map this way, so it also gets the clips for
///        water, gliding and the mount's own moves (castlemist/ripper/travel_figure.h).
MoveModel load_move_model(uint32_t model_file, const castlemist::extract::AnimGraphView& graph,
                          const std::function<std::shared_ptr<const MoveLibrary>()>& library, const nlohmann::json& tpl,
                          const castlemist::extract::AnimReadFile& read, const std::function<bool()>& stop = {},
                          char stance = 0, std::optional<castlemist::world::Ride> travels = {});

}  // namespace castlemist::ripper
