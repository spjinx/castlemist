/// @file
/// @brief The maps' names as the app shows them (castlemist/format/map_names.h), read
///        once per archive on a worker and kept in map_names.tsv beside the exe.
/// @ingroup ui
///
/// Nothing is read at start but that small file. The first map row on screen, map list,
/// Map window, or search by name asks for the names (want_map_names); a missing or old
/// file is then made again from the archive in the background. Never online.
///
/// Every function runs on the UI thread, except where it says otherwise.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "castlemist/format/map_names.h"

namespace castlemist::ui::shell {

/// The names of the open archive's maps; empty until they are read.
const castlemist::format::MapNames& map_names();
/// Reads them in the background unless they are here, on their way, or failed for this
/// archive. NamesChanged (shell_bridge.h) says when they arrive.
void want_map_names();
/// Changes whenever map_names() does.
uint64_t map_names_serial();
/// "" when the names are here; else why not, in plain words ("Reading the map names...").
std::string map_names_status();

// ---- pure: tested in tests/test_ui_shell_map_names.cpp

/// "Queensdale (192711)"; "ValleyArchKiel (1796999)" with the marker of a developers'
/// name; "192711" when nothing is known.
std::string map_file_title(const castlemist::format::MapNames& names, uint32_t file_id);
/// What tells a file's maps apart, for the line under a preview's title:
/// "Map 15, Public (ValleyHill), and 17 more"; "" for a file no map names.
std::string map_file_note(const castlemist::format::MapNames& names, uint32_t file_id);
/// The info panel's lines: every map of the file with its id, type, name and codename,
/// at most @p limit of them.
std::string map_file_details(const castlemist::format::MapNames& names, uint32_t file_id, size_t limit = 40);

/// One line of the Map window's picker.
struct MapChoice {
    std::string name;       ///< "Queensdale"
    std::string detail;     ///< "map 15, Public"
    uint32_t file_id = 0;
    bool codename = false;  ///< the name is the developers' word, not the game's
};
/// The maps to pick from: those whose name, codename, map id or file id contains
/// @p filter (case ignored), open-world maps first, then by name. The same name on the
/// same file is listed once; the stand-in file is left out.
std::vector<MapChoice> map_choices(const castlemist::format::MapNames& names, const std::string& filter);

/// The row of @p choices for a typed number, or -1: the map file of that id, or, when
/// @p is_file says no map file has it, the map with that id (15: Queensdale).
int map_choice_of(const castlemist::format::MapNames& names, const std::vector<MapChoice>& choices, uint32_t number, bool is_file);

/// The Name cell of a map file's row: "Queensdale  (+17)"; "" for a file no map names.
std::string map_row_name(const castlemist::format::MapNames& names, const std::vector<uint32_t>& file_ids);
/// Whether these are the ids of the stand-in file, which maps without a file of their own share.
bool map_stand_in(const std::vector<uint32_t>& file_ids);
/// The map files with a map whose name or codename @p matches; the stand-in only by the name it is listed under.
std::vector<uint32_t> map_files_matching(const castlemist::format::MapNames& names,
                                         const std::function<bool(const std::string&)>& matches);

} // namespace castlemist::ui::shell
