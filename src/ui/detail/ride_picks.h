/// @file
/// @brief The mount skins and the glider last picked in Tools > Mounts and more, one for each mount: the Map
///        window's walker rides them. Kept from one run to the next: numbers of the game's files, nothing else.
///
/// UI thread only.
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "castlemist/ui/shell_mounts.h"
#include "castlemist/world/travel.h"

namespace castlemist::ui {

struct RideDye {
    uint32_t color = 0;      ///< 0: as the model has it
    uint32_t material = 0;
    bool operator==(const RideDye&) const = default;
};
struct RidePick {
    uint32_t skin = 0, file = 0;      ///< its number in the game, and its model file
    uint64_t bone = 0, clip = 0;      ///< a glider's: collect::HeldModel; 0: as the first glider
    std::array<RideDye, 4> dyes{};
    bool operator==(const RidePick&) const = default;
    bool dyed() const;
};
/// @brief As it is kept, and back; nullopt for anything else.
std::wstring ride_pick_text(const RidePick& pick);
std::optional<RidePick> ride_pick_from(const std::wstring& text);

/// The place of a mount's pick is its world::Ride; the glider has the one of Foot.
inline constexpr size_t kGliderPick = 0, kRidePicks = castlemist::world::kRides;
/// @brief The place of a kind of that window; nullopt for what nobody rides on a map.
std::optional<size_t> ride_pick_place(shell::MountKind kind);

/// @brief The last pick; nullopt: none yet.
std::optional<RidePick> ride_pick(size_t place);
void keep_ride_pick(size_t place, const RidePick& pick);
/// @brief Moves with every new pick.
uint64_t ride_picks_version();
/// @brief From now on nothing is read from or kept for other runs: a run without a window.
void ride_picks_of_this_run();

/// @brief Puts dyes on a model as its file has it. A slot without one stays. The content map is held by the caller.
void dye_skin(ModelPreview& model, const shell::MountTool::DyeChoices& dyes);
shell::MountTool::DyeChoices dye_choices(const RidePick& pick);

}   // namespace castlemist::ui
