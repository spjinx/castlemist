/// @file
/// @brief The maps' names, read from the archive alone: map id -> map file, type and name.
/// @ingroup format
///
/// Each map object of the content database (content_map_guids.h) carries the text id of
/// its name. Almost all of those texts are stored as plain UTF-16, so no key is needed
/// (docs/research/gw2-map-names.md has the counts and how the field was checked). The
/// text manifest (txtm) says which strs file holds a text id, per language.
///
/// A name is only ever what the game's text says. A map without one keeps its codename,
/// the developers' own word for it ("ValleyArchKiel"), which is shown marked as such.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "castlemist/format/content_map_guids.h"

namespace castlemist::format {

/// The text manifest's file id.
inline constexpr uint32_t kTextManifestFile = 110865;

struct TextManifest {
    uint32_t per_file = 0;                         ///< texts per strs file; 0: it did not read
    std::vector<std::vector<uint32_t>> languages;  ///< per language (core::language_name): its strs file ids
    /// The strs file that holds @p text_id in @p language, or 0.
    uint32_t file_of(uint32_t text_id, uint32_t language) const;
};
TextManifest read_text_manifest(const std::vector<uint8_t>& bytes);

/// A stored name as a map list can show it: the game fills in "%str1%" (a team's name)
/// at run time, so it is left out; "((1203710))" and "[null]" stand for "no text yet"
/// and give "". Grammar marks of the other languages ("[F]Punition") are left out.
std::string clean_map_name(const std::string& stored);

struct MapName {
    uint32_t map_id = 0;    ///< the id the game and its web API use
    uint32_t file_id = 0;   ///< its map file; 0 when it did not resolve
    uint32_t type = 0xff;   ///< map_type_name(); 0xff when absent
    std::string name;       ///< "" when the archive holds none
    std::string codename;   ///< "ValleyHill"
};

class MapNames {
public:
    MapNames() = default;
    explicit MapNames(std::vector<MapName> maps);

    /// Every map, by id.
    const std::vector<MapName>& maps() const { return maps_; }
    bool empty() const { return maps_.empty(); }
    const MapName* by_id(uint32_t map_id) const;
    /// The maps that use @p file_id. The first is the one the file is called after: a
    /// named one, an open-world map before cities' instances and story steps, then the
    /// lowest id. Empty for a file no map names.
    const std::vector<const MapName*>& by_file(uint32_t file_id) const;
    /// "Divinity's Reach"; "" when no map of the file has a name. The stand-in file that
    /// maps without a file of their own share is not called after any of them.
    const std::string& file_name(uint32_t file_id) const;
    /// The name as a list shows it: "Queensdale", or "Fractals of the Mists · map 1177"
    /// where another file has the same name. The stand-in file gets the name of its first named
    /// map: whoever shows it says how many more there are (by_file()).
    std::string file_label(uint32_t file_id) const;
    /// The developers' word for the file ("ValleyHill"), of the map file_name() names.
    const std::string& file_codename(uint32_t file_id) const;
    /// The map files, by id.
    const std::vector<uint32_t>& files() const { return files_; }

    /// How many string keys (strs_keys.h) were loaded when these were read: about 20 names
    /// are locked without them, so a reader with more keys reads again.
    size_t string_keys = 0;

    MapNames(const MapNames&) = delete;
    MapNames& operator=(const MapNames&) = delete;
    MapNames(MapNames&&) = default;              // the rows' addresses move with the vector
    MapNames& operator=(MapNames&&) = default;

private:
    std::vector<MapName> maps_;
    std::vector<uint32_t> files_;
    std::unordered_map<uint32_t, std::vector<const MapName*>> by_file_;
    std::unordered_map<std::string, size_t> files_called_;   ///< file_name() -> how many files
};

/// Which of a file's maps it is called after: 0 for the places players walk into first,
/// up to 6 for the rest.
int map_type_rank(uint32_t type);

/// "map 15, Public"; "map 40, type 0".
std::string map_id_and_type(const MapName& m);

/// The default name of a map's export folder: "map_192711_Queensdale", letters and
/// digits only after the id; "map_192711" without a name.
std::string map_folder_name(const MapNames& names, uint32_t file_id);

/// Names the maps of @p directory from the strs files @p text_file reads (by file id;
/// empty when it cannot). Uses the string keys that are loaded (strs_keys.h) for the few
/// names that are encrypted. @p error says why when the result is empty: a map record
/// whose name field moved (a game patch) gives no names, never wrong ones.
MapNames name_maps(const ContentMapDirectory& directory, const TextManifest& texts, uint32_t language,
                   const std::function<std::vector<uint8_t>(uint32_t file_id)>& text_file, std::string* error = nullptr);

/// The names as a small text file, for the archive @p revision (db::ArchiveIdentity).
std::string map_names_text(const MapNames& names, const std::string& revision);
/// Reads it back; empty when @p text is of another revision, another version or damaged.
MapNames parse_map_names(const std::string& text, const std::string& revision);

} // namespace castlemist::format
