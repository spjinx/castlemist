/// @file
/// @brief The Map window's Tools for the shell: the collision by kind of ground, the walls you can not see,
///        the measuring tape, and the search for a place to fly to.
/// @ingroup ui
///
/// The search (map_place_search, map_point_of) knows no window (tests/test_ui_shell_map_tools.cpp). The rest
/// talks to the open Map window (src/ui/detail/map_window_tools.h). All of it runs on the UI thread.

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/format/map_markers.h"

namespace castlemist::ui::shell {

// ---- the ground and the tape ----

enum class MapGroundLook { Off, Plain, Kinds };   ///< the Collision layer: hidden, one colour, or by kind

struct MapGroundRow {
    int kind = 0;               ///< what map_ground_only takes
    std::string name, note;     ///< "Sliding ice"; "You slide on it. ..."
    uint32_t color = 0;         ///< 0xRRGGBB
    uint64_t triangles = 0;
    bool stands_out = false;
    bool operator==(const MapGroundRow&) const = default;
};

struct MapToolsView {
    bool ready = false;                 ///< the map's world is in
    MapGroundLook look = MapGroundLook::Off;
    int only = -1;                      ///< the one kind on show, -1: all
    std::vector<MapGroundRow> kinds;    ///< those this map has, what stands out first, then the most triangles
    uint64_t triangles = 0;             ///< of all of them
    std::string under;                  ///< the ground under the pointer: "Stone, 12° steep"; "": none
    bool walls = false;
    uint32_t wall_count = 0;            ///< the walls you can not see
    bool measuring = false;
    std::vector<std::array<float, 3>> points;   ///< map space
    std::vector<std::pair<std::string, std::string>> measure;   ///< "Straight", "1,234 (31.3 m)"
};
/// Another number after each change of map_tools_view(); 0 without an open map.
uint64_t map_tools_stamp();
MapToolsView map_tools_view();
void map_ground_look(MapGroundLook look);
/// Shows only that kind; again, or -1: all kinds.
void map_ground_only(int kind);
void map_walls(bool on);
/// Whether a panel shows the kinds and what is under the pointer. Off, nothing of it is worked out.
void map_ground_watch(bool on);
/// On: a click in the view sets a point. Off (or Esc in the view): the points go.
void map_measure(bool on);
void map_measure_clear();   ///< starts anew
bool map_measure_copy();

// ---- places by name ----

struct MapPlace {
    int marker = 0;             ///< what map_place_go takes
    castlemist::format::MarkerKind kind{};
    std::string name;           ///< "Shaemoor Waypoint"; "Vista 3" for one the game gives no name
    std::string note;           ///< "Waypoint, Shaemoor Fields, level 2"
};
/// Every place on the open map with a number of its own, by kind. Empty until map_markers_stamp() is not 0.
std::vector<MapPlace> map_places();
/// The places the words of @p text find, by their place in @p all: names that start so first, then names with a
/// word that starts so, then the others. An empty text finds all.
std::vector<uint32_t> map_place_search(const std::vector<MapPlace>& all, const std::string& text);
/// Three numbers ("100, -200, 30"), as the window's own "pos" shows a place.
std::optional<std::array<float, 3>> map_point_of(const std::string& text);
/// Has the places read, also with the Markers button off.
void map_places_want();
/// Why there are none (yet).
std::string map_places_note();
/// Flies there. False when it can not.
bool map_place_go(int marker);
/// Flies to a point. "" when it did, else why not ("That is not on this map...").
std::string map_point_go(const std::array<float, 3>& at);
/// Takes the sign of the place flown to off.
void map_place_clear();

} // namespace castlemist::ui::shell
