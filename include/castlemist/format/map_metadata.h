/// @file
/// @brief The mMet map list: every map id the game knows, with its map type.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::format {

struct MapMetadataEntry {
    uint16_t map_id = 0;   ///< The id the game and its web API use (15 is Queensdale).
    uint8_t type = 0;      ///< The game's map type number (map_type_name).
};

struct MapMetadata {
    bool ok = false;
    std::string error;                  ///< Why it did not read, in plain words.
    std::vector<MapMetadataEntry> maps; ///< In file order (the game keeps them sorted by id).
};

/// A map id is 16 bits, so a file can never list more.
inline constexpr size_t kMaxMapMetadataEntries = 65536;

/// Reads the "Main" v0 chunk of a decompressed mMet packfile: a count and a pointer to
/// packed 3-byte records {u16 map id, u8 type} (docs/research/gw2-map-metadata.md).
/// Every offset is checked against the chunk; a cut-off or damaged file sets `error`
/// and returns no maps.
MapMetadata read_map_metadata(const std::vector<uint8_t>& bytes);

/// The name of a map type number, or "" when it is not known. Only the numbers checked
/// against the game's public web API have one (docs/research/gw2-map-metadata.md).
const char* map_type_name(uint8_t type);

} // namespace castlemist::format
