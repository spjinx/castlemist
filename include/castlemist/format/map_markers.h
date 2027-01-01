/// @file
/// @brief The markers of the game's world map, read from the archive alone: waypoints, vistas,
///        landmarks, special places, hearts, hero points, mastery points, adventures and named areas.
/// @ingroup format
///
/// They are objects of the content packs, in map space (up = -Z), and not in the map file.
/// docs/research/gw2-map-markers.md says how each field was found and checked. In short:
///
///     283 a map's page on one floor of the world map -> 277 -> 45 the map
///      |- 288 a point   -> 52 its chat link id, kind and name
///      |- 287 a heart   -> 72 its id, level and text, with its outline
///      |- 290 a hero point, 292 a mastery point -> 76, 285 an adventure, each -> 63 its area
///      `- 289 an outline -> 279 -> 63 the area's id, name and level
///
/// Of each pack only the few objects this needs are kept (marker_part).
/// A patch can move a field, so link_markers() looks for markers it knows and leaves out a kind
/// it does not find where it was, rather than show wrong places.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/map_views.h"

namespace castlemist::cmap { struct TextSource; }   // castlemist/format/content_text_names.h

namespace castlemist::format {

/// Special: what the world map shows once a player has unlocked it, such as the way into a dungeon, a raid or a mount's place.
/// Route: never in MapMarkers::all; what the Map window calls the ways of map_routes.h beside these.
/// Spectator: likewise, the MapMarkers::views.
enum class MarkerKind : uint8_t { Waypoint, Vista, Landmark, Special, Heart, HeroPoint, MasteryPoint, Adventure, Area, Route, Spectator };
inline constexpr size_t kMarkerKinds = 11;

/// "Waypoint"; @p many: "Waypoints".
const char* marker_kind_name(MarkerKind k, bool many = false);
/// The game's own icon for the kind on the world map: a texture's file id; 0 for areas, routes and views.
uint32_t marker_kind_icon(MarkerKind k);

struct MapMarker {
    MarkerKind kind = MarkerKind::Landmark;
    uint32_t id = 0;         ///< points: the chat link's id; heart, mastery point, area: their own id; else 0
    float pos[3] = {};       ///< map space; an area's is the middle of its outline and has no height (0)
    uint32_t name_text = 0;  ///< text id, 0 when it has no name (vistas, hero points, ...)
    std::string name;        ///< "" when it has none or its text is locked
    bool locked = false;     ///< it has a text, and that text is encrypted and its key not known
    uint32_t level = 0;      ///< hearts and areas; 0 when the game says none
    uint32_t area = 0;       ///< hero points, mastery points, adventures: the id of the area the game files them under
    uint32_t icon = 0;       ///< its own icon where it has one (special places, mastery points), else 0
    static constexpr int32_t kAnyFloor = INT32_MIN;
    int32_t floor = kAnyFloor;          ///< points: the floor of the world map they are on; others: no floor of their own
    float seen[4] = {1, 1, 1, 1};       ///< how strongly the world map shows it at zoom 0 (near), 1, 2 and 3 (far)
    float shift[2] = {};                ///< areas and landmarks: their name stands this far right and down, in world map units
    std::vector<std::array<float, 2>> outline;   ///< hearts and areas: corners in map space, not closed
};

/// Whether the game gives points of the kind a chat link ([&BKgCAAA=]).
bool marker_has_link(MarkerKind k);
/// The chat link's code, or "" for a kind without one.
std::string marker_chat_link(const MapMarker& m);

/// One map id and what is on it.
struct MarkerMap {
    uint32_t map_id = 0;
    uint32_t map_file = 0;    ///< its map file; 0 when it did not resolve
    uint32_t type = 0xff;     ///< the map type (map_metadata.h)
    uint32_t name_text = 0;
    std::vector<uint32_t> markers;   ///< places in MapMarkers::all: by kind, then id
};

struct MapMarkers {
    std::vector<MapMarker> all;    ///< each object once; maps that share it share the place here
    std::vector<MarkerMap> maps;   ///< by map id; maps without any marker are left out
    std::vector<MapView> views;    ///< where the spectators of PvP matches look from, by map id
    std::string error;             ///< why there are none

    /// The maps of one map file: the one players walk into first, first.
    std::vector<const MarkerMap*> of_file(uint32_t map_file) const;
};

/// What markers need of one content pack: a small part of it.
struct MarkerPack {
    struct Object {
        uint32_t type = 0, begin = 0;                      ///< as in the pack
        std::vector<uint8_t> bytes;
        std::vector<castlemist::cntc::Ref> refs;           ///< by field; targets as in the pack
        std::vector<std::pair<uint32_t, uint32_t>> files;  ///< {field, place in the file table}, by field
    };
    uint32_t file_id = 0;
    std::vector<uint32_t> file_refs;   ///< the root pack's table
    std::vector<Object> objects;       ///< by begin
};
/// The part of @p pack to keep. Threads may read packs side by side and hand these on.
MarkerPack marker_part(castlemist::cntc::Pack&& pack);

/// Follows the links between the packs' parts. @p packs: every pack of the archive, in any
/// order; one that could not be read is in it with its file id alone, since links count packs.
/// @p anchors: known markers that must be where they were (known_marker_anchors()). A kind of which
/// none is there is left out; with most of them gone, everything is.
struct MarkerAnchor {
    uint32_t map_id = 0;
    MarkerKind kind = MarkerKind::Waypoint;
    uint32_t id = 0, name_text = 0;
    float x = 0, y = 0;
};
const std::vector<MarkerAnchor>& known_marker_anchors();
MapMarkers link_markers(std::vector<MarkerPack> packs, const std::vector<MarkerAnchor>& anchors = known_marker_anchors());

/// Reads the names. @p stop is asked before each text file.
void name_markers(MapMarkers& markers, const castlemist::cmap::TextSource& texts, const std::function<bool()>& stop = {});

/// What the markers of map file @p map_file are, as places in MapMarkers::all: the first map's own
/// (of_file), then what the other maps on the same ground have besides. An instance or another
/// team's border map often marks the same spot again (same kind, within kSameSpot): it is left out.
std::vector<uint32_t> markers_of_file(const MapMarkers& markers, uint32_t map_file);
inline constexpr float kSameSpot = 600;

/// The spectator views of map file @p map_file, in their order.
std::vector<MapView> views_of_file(const MapMarkers& markers, uint32_t map_file);

/// The area of @p of (places in @p all) that (x, y) is in: the smallest whose outline holds it; -1 for none.
int marker_area_at(const std::vector<MapMarker>& all, const std::vector<uint32_t>& of, float x, float y);
/// Whether (x, y) is inside the outline (even-odd rule).
bool inside_outline(const std::vector<std::array<float, 2>>& outline, float x, float y);

}  // namespace castlemist::format
