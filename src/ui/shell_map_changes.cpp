/// @file
/// @brief The Map window's layer "What changed" for the shell (castlemist/ui/shell_map_changes.h).

#include "castlemist/ui/shell_map_changes.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_map_window.h"
#include "detail/app_state.h"
#include "detail/map_window.h"
#include "detail/map_window_changes.h"

#include <commdlg.h>

#include <utility>

namespace castlemist::ui::shell {
namespace {

namespace cw = castlemist::world;

bool g_asked = false;

std::string name_of(const cw::MapChange& c) {
    if (!c.name.empty()) return c.name;
    if (c.what == cw::MapChange::What::Prop)
        if (std::string name = viewer_name_of_file(c.how == cw::MapChange::How::Gone ? c.before.file_id : c.after.file_id); !name.empty()) return name;
    return cw::change_thing(c);
}

} // namespace

uint64_t map_changes_stamp() {
    const MapWinChanges* c = mapwin_changes();
    MapWinParts parts;
    if (!c || !mapwin_parts(parts)) return 0;
    return c->stamp() * 8 + (parts.worldLoaded ? 2u : 0u) + (c->working() ? 1u : 0u) + 1;
}

MapChangesView map_changes_view() {
    MapChangesView v;
    const MapWinChanges* c = mapwin_changes();
    MapWinParts parts;
    if (!c || !mapwin_parts(parts)) return v;
    v.ready = parts.worldLoaded;
    v.working = c->working();
    for (const MapWinChanges::Choice& one : c->choices()) v.versions.push_back(one.name);
    v.version = c->choice();
    v.note = c->note();
    v.can_show_before = c->can_show_before();
    v.before_shown = c->before_shown();
    v.chosen = c->chosen();
    if (const cw::MapChanges* all = c->changes()) {
        v.summary = cw::changes_summary(*all);
        v.count = all->all.size();
        if (all->same_shape)
            v.rest = std::to_string(all->same_shape) +
                     (all->same_shape == 1 ? " prop has a new file but looks the same. It is not in the list."
                                           : " props have new files but look the same. They are not in the list.");
    }
    return v;
}

MapChangeRow map_change_row(size_t row) {
    const MapWinChanges* c = mapwin_changes();
    const cw::MapChanges* all = c ? c->changes() : nullptr;
    if (!all || row >= all->all.size()) return {};
    const cw::MapChange& one = all->all[row];
    return {name_of(one), cw::change_words(one), change_color(one)};
}

void map_changes_show(bool on) {
    if (MapWinChanges* c = mapwin_changes()) c->show(on);
}

void map_changes_version(int version) {
    if (MapWinChanges* c = mapwin_changes()) c->pick(version);
}

void map_changes_dat(const std::string& path) {
    if (MapWinChanges* c = mapwin_changes()) c->pick(MapBefore{"", path, 0});
}

void map_changes_pick_dat(HWND owner) {
    wchar_t path[MAX_PATH * 4] = L"";
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o;
    o.hwndOwner = owner;
    o.lpstrFilter = L"Gw2.dat\0*.dat\0All files\0*.*\0";
    o.lpstrFile = path;
    o.nMaxFile = MAX_PATH * 4;
    o.lpstrTitle = L"Compare with an older Gw2.dat";
    o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
    if (GetOpenFileNameW(&o)) map_changes_dat(wide_to_utf8(path));   // the window may have closed meanwhile
}

void map_change_go(int row) {
    MapWinChanges* c = mapwin_changes();
    const cw::MapChanges* all = c ? c->changes() : nullptr;
    if (!all || row < 0 || static_cast<size_t>(row) >= all->all.size()) return;
    c->choose(row);
    const cw::MapChange& one = all->all[static_cast<size_t>(row)];
    mapwin_fly_to(one.at.data(), one.reach);
}

void map_changes_before(bool before) {
    const MapWinChanges* c = mapwin_changes();
    MapWinParts parts;
    if (!c || !mapwin_parts(parts) || c->before_shown() == before || (before && !c->can_show_before())) return;
    start_map_changes({parts.mapFileId, c->before(), before, before ? c->old_entry() : std::nullopt});
    mapwin_keep_look(true);
    open_map_window_at(g_app ? g_app->hwnd_main : nullptr, parts.mapFileId);
}

void map_changes_open(uint32_t file, const std::string& revision) {
    MapBefore before{revision, "", 0};
    MapWinParts parts;
    MapWinChanges* c = mapwin_changes();
    g_asked = true;
    if (c && mapwin_parts(parts) && parts.mapFileId == file && !c->before_shown()) {
        c->pick(before);
        return map_focus_view();
    }
    start_map_changes({file, std::move(before), false, std::nullopt});
    open_map_window_at(g_app ? g_app->hwnd_main : nullptr, file);
}

bool map_changes_asked() { return std::exchange(g_asked, false); }

} // namespace castlemist::ui::shell
