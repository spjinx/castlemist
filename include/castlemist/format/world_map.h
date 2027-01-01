/// @file
/// @brief The game's world map from the content packs: its floors with their pictures, names, maps,
///        building insides and markers. And its arithmetic: zoom steps, the strength of a name, the way
///        from a spot of a map to its spot on the world map and back.
/// @ingroup format
///
/// docs/research/gw2-engine-world-map.md says how each field was found and checked. In short:
///
///     275 a floor -> 276 its regions -> 277 their maps -> 45 the map
///                                        283 the map's page: where it is, its insides (286), its markers
///
/// A unit is a unit of the world map ("continent unit" in the web API): 24 units of a map's own space.
/// The world map's y goes down (south), a map's own y goes up (north).

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "castlemist/format/map_markers.h"

namespace castlemist::format {

/// The empty map that maps without a file of their own share.
inline constexpr uint32_t kDummyMapFile = 184799;

struct WorldRect {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    double width() const { return x1 - x0; }
    double height() const { return y1 - y0; }
    bool empty() const { return !(x1 > x0 && y1 > y0); }
    bool holds(double x, double y) const { return x >= x0 && x < x1 && y >= y0 && y < y1; }
    bool meets(const WorldRect& o) const { return x0 < o.x1 && o.x0 < x1 && y0 < o.y1 && o.y0 < y1; }
};

/// The set of pictures of a floor, by zoom 0 to 3 and the one under everything; file ids, 0: none.
struct WorldPictures {
    uint32_t zoom[4] = {};
    uint32_t backdrop = 0;   ///< the coarse one under everything
    bool any() const { return zoom[0] || zoom[1] || zoom[2] || zoom[3] || backdrop; }
};

struct WorldLabel {
    enum class Kind : uint8_t { World, Region, Map };
    Kind kind = Kind::Map;
    uint32_t name_text = 0;
    std::string name;
    double x = 0, y = 0;
    float seen[4] = {};    ///< how strongly it shows at zoom 0 (near), 1, 2 and 3 (far)
    int32_t place = -1;    ///< Map: its place in WorldFloor::places
};

struct WorldInside {
    uint32_t picture = 0;   ///< a paged picture with its own alpha
    int32_t floor = 0;
    float px_per_unit = 1;
    WorldRect at;           ///< on the world map
};

/// A map on a floor of the world map.
struct WorldPlace {
    uint32_t map_id = 0, map_file = 0, type = 0xff;
    uint32_t name_text = 0;
    std::string name;
    uint32_t level_min = 0, level_max = 0;   ///< 0 and 0: the game says none
    int32_t usual_floor = 1;
    std::vector<int32_t> floors;   ///< what the game's floor buttons offer there; empty: 0, 1 and 2
    WorldRect world, ground;       ///< the same rectangle on the world map and in the map's own space
    bool shown = false;            ///< the game draws it; else a story's or an instance's copy
    std::vector<uint32_t> markers;    ///< on this page: places in WorldMap::markers.all
    std::vector<uint32_t> elsewhere;  ///< points the map has on other floors only
    std::vector<WorldInside> insides;

    std::array<double, 2> to_world(double x, double y) const { return {world.x0 + (x - ground.x0) / 24, world.y0 + (ground.y1 - y) / 24}; }
    std::array<double, 2> to_ground(double x, double y) const { return {ground.x0 + (x - world.x0) * 24, ground.y1 - (y - world.y0) * 24}; }
};

struct WorldFloor {
    int32_t number = 0;          ///< not unique, not even in one world
    double width = 0, height = 0;
    uint32_t name_text = 0;
    std::string name;            ///< "Tyria (Surface)"
    WorldRect view;              ///< what the game lets you look at; the whole world when it says nothing
    WorldPictures explored, painted;   ///< painted: the picture of the land before it is explored
    uint32_t plain = 0;          ///< one small picture, repeated, that some floors have in its place
    std::vector<WorldLabel> labels;
    std::vector<WorldPlace> places;
    int shown() const;           ///< how many of its maps the game draws
};

struct WorldMap {
    std::vector<WorldFloor> floors;
    MapMarkers markers;
    size_t string_keys = 0;      ///< how many string keys were loaded when the names were read
    std::string error;           ///< why there are no floors
};

/// The part of a content pack this needs. Threads may read packs side by side.
MarkerPack world_map_part(castlemist::cntc::Pack&& pack);
/// @brief Follows the links. @p packs as for link_markers(). A map whose two rectangles do not go
///        together is left out; when that is most of them, the game has changed and there is nothing.
WorldMap link_world_map(std::vector<MarkerPack> packs, const std::vector<MarkerAnchor>& anchors = known_marker_anchors());
void name_world_map(WorldMap& map, const castlemist::cmap::TextSource& texts, const std::function<bool()>& stop = {});

// ------------------------------------------------------------ worlds and floors for a chooser --

/// A choice of floors that share one world.
struct WorldChoice {
    std::string name;             ///< "Tyria", "Mists"
    double width = 0, height = 0;
    struct Floor {
        size_t index = 0;         ///< in WorldMap::floors
        std::string name;         ///< "Ground", "+1", or "Rata Sum (floor 55)"
        std::string more;         ///< the game's own name of the floor
        bool main = false;        ///< one of the four floors that cover the whole world
        int order = 0;            ///< main floors: 0 the ground, 1 above it, -1 and -2 below
    };
    std::vector<Floor> floors;    ///< the main ones from the lowest up, then the rest by name
};
/// The largest world first; the floors without any map are left out.
std::vector<WorldChoice> world_choices(const WorldMap& map);

/// A map's place on @p floor, or on the floor it is usually shown on, or on any: {floor, place}, or -1.
struct WorldSpot { int floor = -1, place = -1; };
WorldSpot world_place_of(const WorldMap& map, uint32_t map_id, int floor = -1);
/// The same for a map file; the map players walk into first.
WorldSpot world_place_of_file(const WorldMap& map, uint32_t map_file, int floor = -1);
/// The drawn map at a spot of a floor: the smallest whose areas, or else whose rectangle, hold it; -1.
int world_place_at(const WorldMap& map, const WorldFloor& floor, double x, double y);

// ---------------------------------------------------------------- arithmetic --

/// The game's zoom steps: units for one pixel at zoom 0 to 3, straight lines between. Closer than
/// zoom 0 and farther than zoom 3 (what the game does not have) it goes on by a constant factor.
double world_scale(double zoom);
double world_zoom(double units_per_px);
/// One notch of the mouse wheel.
inline constexpr double kWorldNotch = 0.375;

/// A name's strength at a zoom: blended between two steps, as in the game. Below 0.01: not drawn.
float world_strength(const float (&seen)[4], double zoom);
/// How large the game draws a name or a marker: 1, and less once the map is so far out that it would be too big.
/// @p until: the units per pixel up to which it keeps its size (kWorldName, ...).
double world_name_size(double units_per_px, double until);
inline constexpr double kKeepsWorldName = 20, kKeepsMapName = 4, kKeepsAreaName = 1.4, kKeepsPointName = 1;
/// The size of a marker: full from zoom 1 on, @p closest of it at zoom 0.
double world_marker_size(double zoom, double closest = 0.65);

}  // namespace castlemist::format
