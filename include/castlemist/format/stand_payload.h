/// @file
/// @brief What a homestead decoration carries besides its place: the text of its `<payload>`.
///
/// A sign has its words there, an armor stand the figure on it (its look, skins, dyes and pose), a
/// weapon display one weapon skin. The game writes them into a layout it exports, and reads them
/// back. docs/research/gw2-saved-looks.md says what is known of the format and from where.
/// @ingroup format
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "castlemist/format/saved_look.h"

namespace castlemist::look {

enum class StandKind : uint8_t {
    None,      ///< no payload
    Text,      ///< a sign's words
    Armor,     ///< a figure
    Weapon,    ///< a weapon
    Unknown    ///< a kind or version this Castlemist does not know, or one that does not read
};

/// The slots of a figure's skins and dyes, in the payload's order, by the manifest's names.
inline constexpr std::array<const char*, 7> kStandSlots = {"Coat", "Boots", "Gloves", "Helm", "Leggings", "Shoulders", "Backpack"};
/// The dye that is no colour of its own ("Dye Remover"); 0 is none picked. Both show the skin's own.
inline constexpr uint16_t kDyeRemover = 1;

/// The largest text the reader looks at. The game's own hold under 400 letters.
inline constexpr size_t kStandPayloadMaxText = 4096;

struct StandPayload {
    StandKind kind = StandKind::None;
    SavedLook look;                                     ///< Armor
    std::array<uint32_t, 7> skins{};                    ///< Armor: skin ids by kStandSlots, 0 = nothing there
    std::array<std::array<uint16_t, 4>, 7> dyes{};      ///< Armor: dye ids by slot and channel
    std::string pose;                                   ///< Armor: "statuesalute"; "" for the game's first one
    uint32_t weapon = 0;                                ///< Weapon: its skin id, 0 = an empty display
    std::string problem;                                ///< Unknown: why, a plain sentence
    /// There is something to put on the stand.
    bool shows() const { return kind == StandKind::Armor || (kind == StandKind::Weapon && weapon != 0); }
};

/// Reads a payload of kind @p type (`pt`) and version @p version (`v`). Any text is safe: what does
/// not read is Unknown.
StandPayload read_stand_payload(int type, int version, std::string_view text);

/// How a figure stands, by its pose's name.
struct StandPose {
    const char* name;           ///< for people: "Salute"
    const char* clip;           ///< the clip in the race's animations: "StatueSalute"
    std::array<float, 3> at;    ///< from the stand's own middle, in game units (up is -Z)
    bool known;                 ///< the game knows this name
};
StandPose stand_pose(std::string_view pose);

} // namespace castlemist::look
