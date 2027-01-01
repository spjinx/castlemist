/// @file
/// @brief Writes the state of every map down beside the index (db/map_note_store.h), and reads it back.
///
/// After a game update only the maps whose files changed are read again.
/// @ingroup world
#pragma once

#include "castlemist/db/map_note_store.h"
#include "castlemist/world/map_changes.h"
#include "castlemist/world/map_note.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json_fwd.hpp>

struct Gw2Dat;

namespace castlemist::world {

/// All notes together stay under this.
inline constexpr uint64_t kMostNoteBytes = 60u * 1000 * 1000;

/// The two kinds of notes: made with an index that knows the shapes of the models, and without.
inline constexpr int kNoteWithShapes = kNoteVersion * 2 + 1, kNoteWithoutShapes = kNoteVersion * 2;

/// @brief What the notes need of the index.
struct MapsToNote {
    std::vector<db::MapFile> maps;                      ///< db::maps_of_index
    std::unordered_map<uint32_t, NotedModel> models;    ///< by base id, without their file ids; empty for an older index
};
/// @brief Reads them from the index of revision @p revision; about a second. No maps and @p error when that fails.
MapsToNote maps_to_note(const std::filesystem::path& index_db, const std::string& revision, std::string& error);
/// @brief What a note knows about the model with file id @p file_id.
NotedModel noted_model(Gw2Dat& dat, uint32_t file_id, const std::unordered_map<uint32_t, NotedModel>& models);

struct NoteMapsOptions {
    unsigned threads = 2;
    bool quiet = false;   ///< gives way to everything else
    const std::atomic<bool>* stop = nullptr;
    std::function<void(size_t done, size_t all)> progress;   ///< of the maps to read; from any of the threads
    int64_t seen_utc = 0;
    uint64_t most_bytes = kMostNoteBytes;
};
struct NoteMapsResult {
    bool done = false;          ///< every map is noted; false: stopped, or `error`
    bool first = false;         ///< there were no notes before
    size_t maps = 0;            ///< in the game
    size_t read = 0;            ///< new or changed since the last notes, so read now
    size_t unreadable = 0;
    uint64_t bytes = 0;         ///< of all notes
    std::string error;
};

/// @brief Notes the maps of archive revision @p revision, which @p dat has to be.
/// Does nothing when that is done already. What was stopped goes on the next time.
NoteMapsResult note_maps(Gw2Dat& dat, const nlohmann::json& struct_template, db::MapNoteStore& store, const MapsToNote& index,
                         const std::string& revision, const NoteMapsOptions& options = {});

/// @brief What map @p map (the lowest file id of it, lowest_file_id) was like at that version, with its markers. None: nobody noted it.
std::optional<MapNote> noted_map(const db::MapNoteStore& store, const std::string& revision, uint32_t map);

/// @brief What map @p file is like in @p dat now, without its markers. @p exact: finer ground than a note has. Throws when
///        it can not be read.
MapNote map_as_it_is(Gw2Dat& dat, const nlohmann::json& struct_template, uint32_t file, const std::unordered_map<uint32_t, NotedModel>& models,
                     bool exact);

/// @brief Compares, and looks up the size and the shape of the models of what is another where the index did not say them.
/// So a piece that was only saved under a new number is told from another piece.
/// @p was_dat: the archive that has the models of then; null: @p now_dat, as far as it still has them.
MapChanges compare_with_models(MapNote& was, Gw2Dat* was_dat, MapNote& now, Gw2Dat& now_dat, const nlohmann::json& struct_template,
                               const std::function<bool()>& stop = {});

/// @brief A note as the file has it, and back.
std::vector<uint8_t> squeezed_note(const MapNote& note);
std::optional<MapNote> unsqueezed_note(const std::vector<uint8_t>& bytes);

} // namespace castlemist::world
