/// @file
/// @brief Where a model stands on a map: its places, read from the map's own file alone.
///
/// The index knows how often a model stands on each map (db/index_db.h, maps_placing()), not where.
/// Only the prop list of the map file is read here, no ground and no models: about a second for the
/// largest map. Plants strewn over the ground are not in that list.
/// @ingroup world
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

struct Gw2Dat;

namespace castlemist::world {

struct WorldScene;

/// @brief One place of a model.
struct PropPlace {
    uint32_t prop = 0;                   ///< in the map's prop list; the same number as in WorldScene::props
    uint32_t file_id = 0;                ///< the model
    std::array<float, 3> pos{};          ///< +X east, +Y north, up = -Z
    std::array<float, 3> turn{};         ///< radians, as stored
    float size = 1;
    std::string state;                   ///< when it is there: "Halloween"; "" = always, or not known
    std::string clip;                    ///< the clip it was told to play, "" for none
};

struct PropPlaces {
    std::vector<PropPlace> places;       ///< in the order of the map file
    size_t props = 0;                    ///< all props of the map
};

/// When a prop is on the map, in words, one for each of WorldScene::props ("" = always). The scene it
/// gets has the props' names (guid, own, group) and the layers and lights, and nothing else.
using PropStateWords = std::function<std::vector<std::string>(Gw2Dat& dat, const WorldScene& scene)>;

/// @brief Every place on map file @p map of the models @p files (one model can have several file ids).
/// None: @p stop said so. Throws std::runtime_error when the file is not there or is not a map.
std::optional<PropPlaces> read_prop_places(Gw2Dat& dat, const nlohmann::json& struct_template, uint32_t map,
                                           std::span<const uint32_t> files, const PropStateWords& words = {},
                                           const std::atomic<bool>* stop = nullptr);

/// @brief A turn in whole degrees, 0 to 359, clockwise seen from above; "135°, tilted" for one that does not
///        stand upright.
std::string turn_text(const std::array<float, 3>& turn);

/// @brief One line of the table of places.
struct PropPlaceRow {
    uint32_t map_file = 0;
    std::string map_ids, map_name;       ///< "15" or "15, 1177"
    PropPlace place;
};
/// @brief The table for a spreadsheet: a line of titles, then a line for each place. UTF-8 with its mark.
std::string prop_places_csv(std::span<const PropPlaceRow> rows);

} // namespace castlemist::world
