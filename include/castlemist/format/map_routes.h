/// @file
/// @brief The ways of the game's guide arrows, read from the archive alone: the net of points and
///        links the game looks up a path in when its map shows arrows to where you have to go.
/// @ingroup format
///
/// Only cities and the instances made of them have one. They are objects of the content packs, in map
/// space (up = -Z). docs/research/gw2-map-routes.md says how each field was found and checked. In short:
///
///     45 a map: +216 the code of its folder in the content's folder table
///      `- 307 a point (its folder is below the map's): +40 floor, +44 place, +56 what it is
///      `- 306 a link: +40 and +48 its two points, +56 the line drawn for it, +64 which way it goes
///
/// A patch can move a field, so link_routes() checks that the lines lead from one point to the other and
/// gives nothing when they do not.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/format/cntc_pack.h"

namespace castlemist::format {

/// What the game says of a point. A way with a Main or Gate end counts as shorter than it is (half for
/// each), so paths keep to main streets.
enum class RoutePointKind : uint8_t { Plain, Main, Gate };

struct RoutePoint {
    float pos[3] = {};
    uint32_t floor = 0;   ///< of the world map
    RoutePointKind kind = RoutePointKind::Plain;
};

/// Side and Main: both ways; Main has a main street at both ends. OneWay: a drop. Carried: between two
/// gates, where the game draws no arrows: a lift or a gate takes you.
enum class RouteKind : uint8_t { Side, Main, OneWay, Carried };
inline constexpr size_t kRouteKinds = 4;
/// "Main way"; @p many: "Main ways".
const char* route_kind_name(RouteKind k, bool many = false);

struct RouteLink {
    uint32_t from = 0, to = 0;   ///< places in RouteNet::points; OneWay goes from -> to
    RouteKind kind = RouteKind::Side;
    std::vector<std::array<float, 3>> line;   ///< the part the game draws, between the two points; may be empty
};

/// One net, and the maps that use it.
struct RouteNet {
    struct Map {
        uint32_t map_id = 0, map_file = 0, type = 0xff;
    };
    std::vector<Map> maps;
    std::vector<RoutePoint> points;
    std::vector<RouteLink> links;

    /// How far it is to walk, in map units: point, line, point.
    float length(const RouteLink& l) const;
};

struct MapRoutes {
    std::vector<RouteNet> nets;
    std::string error;   ///< why there are none

    const RouteNet* of_map(uint32_t map_id) const;
    /// What the maps on the ground of file @p map_file have together: the public map's own first, then of
    /// the others (a home instance, a story) the points further than kSameRoutePoint from all of those.
    RouteNet of_file(uint32_t map_file) const;
};
inline constexpr float kSameRoutePoint = 100;

/// What the routes need of one content pack.
struct RoutePack {
    struct Point {
        uint32_t begin = 0, folder = 0;
        uint32_t kind = 0;   ///< as stored
        RoutePoint at;
    };
    struct Link {
        uint32_t folder = 0, a = 0, b = 0, way = 0;   ///< a, b: where the points begin; way: 0 both, 1 a to b, 2 b to a
        std::vector<std::array<float, 3>> line;
    };
    struct Map {
        uint32_t map_id = 0, type = 0xff, file_slot = ~0u;   ///< file_slot: place in the root's file table
        std::string folder;                                  ///< its code
    };
    uint32_t file_id = 0;
    std::vector<uint32_t> file_refs;                         ///< the root pack's
    std::vector<std::pair<std::string, uint32_t>> folders;   ///< the root pack's: code, and the row it is in (~0: none)
    std::vector<Point> points;                               ///< by begin
    std::vector<Link> links;
    std::vector<Map> maps;
};
/// @param pack a parsed pack. @param bytes the same pack's file bytes: the folder table is read from them.
RoutePack route_part(const castlemist::cntc::Pack& pack, std::span<const uint8_t> bytes);

/// Puts the parts of all packs together, in any order.
MapRoutes link_routes(std::vector<RoutePack> packs);

}  // namespace castlemist::format
