/// @file
/// @brief The game's items and skins in the history beside the index
///        (castlemist/db/asset_age.h): when they are written down, so that the next game
///        update has something to compare with.
///
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

#include <filesystem>
#include <string>

namespace castlemist::ui {

/// The history of the open index; empty when none is open for the open archive. UI thread.
std::filesystem::path open_index_history();

/// Records the content map in memory. Does nothing without a map, or when @p history does
/// not exist yet (the release-dating job makes it). For a worker that keeps the map from
/// changing: a reader, or the build itself. What fails is left for the next time.
void note_content(const std::filesystem::path& history);

/// Before a content map is built: when @p history has no items and skins yet, the ones of
/// the map cache @p old_cache (of the game before the update) are its start. Loads that map
/// and lets go of it again, so only the build's thread may call it.
void note_old_content(const std::filesystem::path& history, const std::wstring& old_cache);

} // namespace castlemist::ui
