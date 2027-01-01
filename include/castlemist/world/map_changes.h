/// @file
/// @brief What is another between two states of a map (map_note.h): props that are new, gone, moved, turned or of
///        another size, ground that went up or down, zones, plants, water and markers.
/// @ingroup world
#pragma once

#include "castlemist/world/map_note.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace castlemist::world {

struct MapChange {
    enum class What : uint8_t { Prop, Ground, Plants, Zone, Water, Marker };
    /// Swapped: a prop of another model at the same place. Changed: anything else about it.
    enum class How : uint8_t { New, Gone, Moved, Turned, Resized, Swapped, Raised, Lowered, Changed };
    What what = What::Prop;
    How how = How::New;
    std::array<float, 3> at{};      ///< where it is; one that is gone: where it was
    std::array<float, 3> from{};    ///< Moved: where it was
    float reach = 0;                ///< how far it goes from there, about
    float weight = 0;               ///< how big the change is, to sort by
    NotedProp before, after;        ///< What::Prop: its two sides; a new one has no `before`, one that is gone no `after`
    uint8_t kind = 0;               ///< What::Water: NotedPart::Kind; What::Marker: format::MarkerKind
    std::string name;               ///< of a zone, a river, a marker; "" for none
    std::vector<uint32_t> squares;  ///< What::Ground: places in MapChanges::ground
    float up = 0, down = 0;         ///< What::Ground: how much higher and lower at most, in map units
    size_t count = 1;               ///< What::Plants: the squares of plants in it
};
inline constexpr size_t kMapChangeWhats = 6, kMapChangeHows = 9;

struct MapChanges {
    std::vector<MapChange> all;     ///< the biggest first
    /// The squares of the ground: how much higher it is now, kNone where there was or is none. Empty without ground.
    NotedGround ground;
    size_t props_before = 0, props_now = 0;
    size_t same_shape = 0;          ///< props that have another model of the very same shape now; they are not in `all`
    bool markers_compared = false;  ///< both sides knew their markers
    size_t count(MapChange::What w) const;
    size_t count(MapChange::What w, MapChange::How h) const;
};

/// How far apart two props may be and still count as one that did not move, and as one that did.
inline constexpr float kSamePropPlace = 3, kFarthestMove = 1600;
/// A square of the ground counts when its height is this much another.
inline constexpr float kGroundStep = 6;

/// @brief Compares. The numbers of the props do not count, nor does what rounding does to a place, a turn or a size.
MapChanges compare_maps(const MapNote& before, const MapNote& now);

/// @brief "41 props new, 3 gone, 2 moved, ground changed in 2 places, 1 zone new"; "Nothing you can see changed".
std::string changes_summary(const MapChanges& changes);
/// @brief What happened, without what it is: "New", "Moved 12 m", "Turned 35°", "Up to 3.2 m higher".
std::string change_words(const MapChange& change);
/// @brief What it is when it has no name of its own: "Zone", "River", "Waypoint", "Ground"; a prop: "Model 123456".
std::string change_thing(const MapChange& change);

/// @brief For the command line. @p name gives a model's name by its file id, "" for none.
nlohmann::json changes_json(const MapChanges& changes, const std::function<std::string(uint32_t)>& name = {});

} // namespace castlemist::world
