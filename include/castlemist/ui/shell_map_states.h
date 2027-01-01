/// @file
/// @brief "What is on the map" for the shell: a normal day, everything, a festival, a version of the keeps.
/// @ingroup ui
///
/// The rows are world::MapChoices of the open Map window, put in words. map_state_rows knows no window
/// (tests/test_ui_shell_map_states.cpp); the other functions talk to the open one. All of it runs on the UI
/// thread. Nothing is saved: the next map starts with a normal day.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "castlemist/world/map_states.h"

namespace castlemist::ui::shell {

/// One line of the list: a heading, or a row with its states.
struct MapStateRow {
    int row = -1;                      ///< what map_state_pick takes; headings: -1
    std::string name;                  ///< "Festivals", "Halloween"
    std::string note;                  ///< "2,204 props, 12 lamps"
    std::string hint;                  ///< the code
    std::vector<std::string> states;   ///< "Off", "On"
    int state = -1;                    ///< the one that is on; -1: all of them at once
    bool operator==(const MapStateRow&) const = default;
};

struct MapStateList {
    std::vector<MapStateRow> rows;
    bool normal_day = false, everything = false;
    std::string summary;               ///< "14,802 of 17,331 props are there"
};

/// The list for @p choices with @p shown on the map of @p props props.
MapStateList map_state_rows(const castlemist::world::MapChoices& choices, const castlemist::world::MapShown& shown);

/// Another number for another map and after every change; 0 while there is nothing to pick.
uint64_t map_states_stamp();
/// The open map's list; empty without one.
MapStateList map_states_now();
/// Puts row @p row on state @p state.
void map_state_pick(int row, int state);
void map_state_normal_day();
void map_state_everything();
/// Flies to where the things of row @p row stand.
void map_state_show(int row);

/// Whether placement @p prop is on the map now.
bool map_prop_there(uint32_t prop);

} // namespace castlemist::ui::shell
