/// @file
/// @brief Which cutscene file flies the camera at which vista of a map, worked out from the archive alone.
/// @ingroup format
///
/// The game's server says it when a player uses a vista; no file of the client does. But the client's
/// files hold all it takes to find out:
///
///     7 a cutscene: +48 its file, +56 flags; the flights are the ones with kFlightFlag and nothing above it
///      `- the file: the path of the map it was made on, and the camera's way in that map's space
///     45 a map: +40 its id, +104 its map file, +176 its name in that path, +272 the folder it is in
///
/// A flight belongs to the vista its way comes nearest to on the map it names. docs/research/
/// gw2-engine-cameras.md, section 6, says how that was found and checked.

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/map_markers.h"

namespace castlemist::format {

/// The flag of a cutscene that is a flight. Those with a higher one besides are other cutscenes.
inline constexpr uint32_t kFlightFlag = 16, kFlightFlagEnd = 32;

/// What the flights need of one content pack.
struct FlightPack {
    struct Map {
        uint32_t map_id = 0, file_slot = ~0u;   ///< file_slot: place in the root's file table
        std::string name, folder;               ///< "ValleyHill", "Valley": as in the paths of the map files
    };
    uint32_t file_id = 0;
    std::vector<uint32_t> file_refs;            ///< the root pack's
    std::vector<uint32_t> flights;              ///< places in the root's file table
    std::vector<Map> maps;
};
FlightPack flight_part(const castlemist::cntc::Pack& pack);

/// The packs' parts put together.
struct FlightFiles {
    struct Map {
        uint32_t map_id = 0, map_file = 0;
        std::string name, folder;
    };
    std::vector<uint32_t> files;                ///< the flights' cutscene files, each once
    std::vector<Map> maps;
};
FlightFiles link_flights(const std::vector<FlightPack>& packs);

/// The way of one flight.
struct FlightPath {
    uint32_t file = 0;
    std::string map, folder;                    ///< of the map path it names: "ValleyHill", "Valley"
    std::vector<std::array<float, 3>> way;      ///< where the camera is, in map space, start to end
};

/// How two map names stand to each other. Kin: one is the other with something added, as the maps the
/// game changed later are ("WvWCenter", "WvWCenterWallChange10_19").
enum class MapKin : uint8_t { Same, Kin, None };
MapKin map_kin(std::string_view a, std::string_view b);

/// Guess: near, but its name does not fit, another flight or vista is about as near, or it is far away.
enum class FlightSure : uint8_t { None, Guess, Sure };

struct VistaFlight {
    uint32_t map_file = 0, vista = 0;   ///< the vista's number (its chat link's)
    uint32_t file = 0;                  ///< the cutscene; 0 when there is none
    float away = 0;                     ///< how near its way comes to the vista, in map units
    float margin = 0;                   ///< how many times farther the next flight or vista is
    FlightSure sure = FlightSure::None;
};
/// What makes a pair sure.
inline constexpr float kFlightMargin = 1.5f, kFlightNear = 5000;

struct VistaFlights {
    std::vector<VistaFlight> all;       ///< by map file, then vista; every vista of the markers is in it
    const VistaFlight* of(uint32_t map_file, uint32_t vista) const;
};
/// Gives each vista at most one flight and each flight at most one spot: the nearest pairs first, on maps
/// of the same name, then of a kin's, then what is left over in the same folder.
VistaFlights pair_flights(const MapMarkers& markers, const std::vector<FlightFiles::Map>& maps, const std::vector<FlightPath>& paths);

}  // namespace castlemist::format
