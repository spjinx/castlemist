/// @file
/// @brief Writes down in the background what every map is like (world/map_notes.h), once the open index is dated,
///        and tells from that what an update changed on a map.
///
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

#include "castlemist/db/whats_new.h"

struct Gw2Dat;

namespace castlemist::world { struct MapsToNote; }

namespace castlemist::ui {

/// What of the index at @p index_db the notes need, or null when they are complete for @p revision. For the worker
/// that dates the index: it keeps the file from being replaced meanwhile.
std::shared_ptr<const castlemist::world::MapsToNote> maps_to_write_down(const std::filesystem::path& index_db, const std::string& revision);

/// Runs @p read, which opens the index file, while no new index can take its place (asset_ages_ui.cpp). False: @p stop came first.
bool while_index_stays(const std::atomic<bool>& stop, const std::function<void()>& read);

/// Starts it. UI thread, as the next three. @p done runs there when all maps are written down.
void write_maps_down(const std::filesystem::path& index_db, std::shared_ptr<const castlemist::world::MapsToNote> maps, const std::string& dat_path,
                     const std::string& revision, int64_t seen_utc, std::function<void()> done);
/// Another index, or none: it stops. What it has stays, and the next start goes on with it.
void stop_map_notes();
/// The same at the end of the program, and waits for it.
void finish_map_notes();
/// What to say of it: how far it is, or that this was the first time. "": nothing.
std::string map_notes_line();

/// @brief One sentence about what the update from @p before to @p now (archive revisions) changed on the map @p n.
struct MapNews {
    std::string words;
    bool can_show = false;   ///< the Map window can show it
};
/// Reads a map or two; for a worker. @p notes: MapNoteStore::default_path of the open index.
MapNews map_news(Gw2Dat& dat, const std::filesystem::path& notes, const castlemist::db::NewsEntry& n, const std::string& before, const std::string& now);

} // namespace castlemist::ui
