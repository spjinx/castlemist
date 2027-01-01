/// @file
/// @brief The Map window's paths for the shell: creatures that walk through points you click on the ground
///        (src/ui/detail/map_window_paths.h). All of it runs on the UI thread.
/// @ingroup ui

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/npc/catalogue.h"

namespace castlemist::ui::shell {

/// Who walks the next path.
struct MapPathWho {
    uint32_t file = 24958;   ///< the model's file; 0: dressed from `npc`
    std::string name = "Wolf";
    std::shared_ptr<const npc::NpcRecord> npc;   ///< from the NPC catalogue; null: the model alone
    float walk = 0, run = 0;  ///< inches a second; 0: what most creatures walk and run at
    float size = 1;
};

struct MapPathRow {
    std::string name;         ///< "1. Wolf"
    std::string words;        ///< "3 points, 41 m, it walks there and back.", or what is wrong
    bool trouble = false;
    bool operator==(const MapPathRow&) const = default;
};
struct MapPathsView {
    bool ready = false;       ///< a path can be drawn
    std::string who;          ///< who walks the next one
    bool drawing = false;
    size_t points = 0;        ///< of the one that is drawn
    bool full = false;        ///< there is no room for another
    std::vector<MapPathRow> rows;
    int chosen = -1;
    bool run = false, round = false;   ///< of the chosen one
};

/// Another number after each change of map_paths_view(); 0 without an open map.
uint64_t map_paths_stamp();
MapPathsView map_paths_view();
bool map_path_drawing();
/// The lines and points show while the list is open; closing it ends the drawing. The creatures walk on.
void map_paths_show(bool on);
void map_path_who(const MapPathWho& who);
/// Starts a new path, or ends the one that is drawn.
void map_path_draw(bool on);
void map_path_take_back();    ///< the last point of the one that is drawn
void map_path_choose(int path);
void map_path_go(int path);   ///< chooses it and flies there
void map_path_run(bool on);   ///< of the chosen one
void map_path_round(bool on);
void map_path_remove();
void map_paths_clear();

} // namespace castlemist::ui::shell
