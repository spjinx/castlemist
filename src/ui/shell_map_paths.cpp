/// @file
/// @brief The Map window's paths for the shell (castlemist/ui/shell_map_paths.h).

#include "castlemist/ui/shell_map_paths.h"

#include "detail/map_window.h"
#include "detail/map_window_paths.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace castlemist::ui::shell {
namespace {

PathCreature& next_one() {
    static PathCreature who;
    return who;
}

} // namespace

uint64_t map_paths_stamp() {
    MapWinParts parts;
    if (!mapwin_parts(parts)) return 0;
    const MapWinPaths* p = mapwin_has_paths() ? mapwin_paths() : nullptr;
    return (p ? p->stamp() : 0) * 2 + (parts.worldLoaded ? 1u : 0u) + 1;
}

MapPathsView map_paths_view() {
    MapPathsView v;
    v.who = next_one().name;
    MapWinParts parts;
    const MapWinPaths* p = mapwin_paths();
    if (!p || !mapwin_parts(parts)) return v;
    v.ready = parts.worldLoaded;
    v.full = p->count() >= MapWinPaths::kMost;
    v.drawing = p->drawing() >= 0;
    if (v.drawing) v.points = p->points(p->drawing());
    for (int i = 0; static_cast<size_t>(i) < p->count(); ++i) {
        const MapWinPaths::Row r = p->row(i);
        v.rows.push_back({std::to_string(i + 1) + ". " + r.name, r.words, r.trouble});
        if (i == p->chosen()) v.run = r.run, v.round = r.round;
    }
    v.chosen = p->chosen();
    return v;
}

bool map_path_drawing() { return mapwin_has_paths() && mapwin_paths()->drawing() >= 0; }

void map_paths_show(bool on) {
    MapWinParts parts;
    if (!mapwin_parts(parts)) return;
    if (MapWinPaths* p = on || mapwin_has_paths() ? mapwin_paths() : nullptr) p->show_lines(on);
}

void map_path_who(const MapPathWho& who) {
    PathCreature c;
    const PathCreature usual;
    c.file = who.file, c.name = who.name, c.npc = who.npc;
    c.walk = who.walk > 1 ? who.walk : usual.walk;
    c.run = who.run > 1 ? who.run : std::max(usual.run, c.walk);
    c.size = who.size > 0.01f ? who.size : 1.0f;
    next_one() = std::move(c);
}

void map_path_draw(bool on) {
    MapWinPaths* p = mapwin_paths();
    if (!p) return;
    if (on) mapwin_measure(false);
    p->draw(on ? std::optional(next_one()) : std::nullopt);
}

void map_path_take_back() {
    if (MapWinPaths* p = mapwin_paths()) p->take_back();
}
void map_path_choose(int path) {
    if (MapWinPaths* p = mapwin_paths()) p->choose(path);
}
void map_path_go(int path) {
    MapWinPaths* p = mapwin_paths();
    float at[3], reach = 0;
    if (!p) return;
    p->choose(path);
    if (p->place(path, at, reach)) mapwin_fly_to(at, reach);
}
void map_path_run(bool on) {
    if (MapWinPaths* p = mapwin_paths()) p->set_run(p->chosen(), on);
}
void map_path_round(bool on) {
    if (MapWinPaths* p = mapwin_paths()) p->set_round(p->chosen(), on);
}
void map_path_remove() {
    if (MapWinPaths* p = mapwin_paths()) p->remove(p->chosen());
}
void map_paths_clear() {
    if (MapWinPaths* p = mapwin_paths()) p->clear();
}

} // namespace castlemist::ui::shell
