/// @file
/// @brief The Map window's layer "What changed" for the shell: the open map against what it was before a game
///        update, as a list and painted over the map (src/ui/detail/map_window_changes.h). All of it runs on the
///        UI thread.
/// @ingroup ui

#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::ui::shell {

struct MapChangesView {
    bool ready = false;                  ///< the map's world is in
    bool working = false;                ///< still comparing
    std::vector<std::string> versions;   ///< what it can be compared with, the newest first
    int version = -1;
    std::string note;                    ///< why there is no list: nothing to compare with, or what went wrong
    std::string summary;                 ///< "41 props new, 3 gone"
    std::string rest;                    ///< what is not in the list, "" for nothing
    size_t count = 0;                    ///< rows
    int chosen = -1;
    bool can_show_before = false;        ///< the old map itself is there
    bool before_shown = false;           ///< and on show
};
struct MapChangeRow {
    std::string name;       ///< "Oak tree", "Ground"
    std::string words;      ///< "Moved 12 m"
    uint32_t color = 0;     ///< 0xRRGGBB, as on the map
};
/// Another number after each change of map_changes_view(); 0 without an open map.
uint64_t map_changes_stamp();
MapChangesView map_changes_view();
/// The biggest change first.
MapChangeRow map_change_row(size_t row);

/// The layer is on while its list is open. Off, the map is drawn as without it.
void map_changes_show(bool on);
void map_changes_version(int version);
/// Another Gw2.dat to compare with: that one, or the one the user picks.
void map_changes_dat(const std::string& path);
void map_changes_pick_dat(HWND owner);
/// Flies to that change.
void map_change_go(int row);
/// Opens the same map again as it was before, or as it is now. The camera and the list's choice of version stay.
/// Not from inside a click: the window's view is made anew.
void map_changes_before(bool before);

/// Shows map @p file in the Map window with its list, compared with the game version @p revision. Opens it when needed.
void map_changes_open(uint32_t file, const std::string& revision);
/// Whether map_changes_open() was called since the last time: the list has to open.
bool map_changes_asked();

} // namespace castlemist::ui::shell
