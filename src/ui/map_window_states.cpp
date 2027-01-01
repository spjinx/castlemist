/// @file
/// @brief What is on the open Map window's map: the shell's list (castlemist/ui/shell_map_states.h) and the
///        classic window's menu.

#include "castlemist/ui/shell_map_states.h"

#include "detail/app_state.h"
#include "detail/map_window.h"

#include <algorithm>
#include <utility>

namespace castlemist::ui {

namespace cw = castlemist::world;

namespace {

/// 18332 -> "18,332".
std::string grouped(size_t n) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
    return s;
}

std::string counted(size_t n, const char* one, const char* more) { return grouped(n) + " " + (n == 1 ? one : more); }

const char* heading(cw::MapChoice::Kind k) {
    switch (k) {
    case cw::MapChoice::Kind::Festival: return "Festivals";
    case cw::MapChoice::Kind::Version: return "Versions";
    case cw::MapChoice::Kind::OnOff: return "On and off";
    case cw::MapChoice::Kind::Light: return "Lights";
    case cw::MapChoice::Kind::Clip: return "Moving things";
    }
    return "";
}

} // namespace

void ask_state(HWND owner, HWND button, const cw::MapChoices& choices, const cw::MapShown& shown) {
    const shell::MapStateList list = shell::map_state_rows(choices, shown);
    constexpr UINT_PTR kDay = 1, kAll = 2, kFirst = 10;
    const HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (list.normal_day ? MF_CHECKED : 0), kDay, L"Normal day");
    AppendMenuW(menu, MF_STRING | (list.everything ? MF_CHECKED : 0), kAll, L"Everything");
    std::vector<std::pair<int, int>> picks;   // row, state
    for (const shell::MapStateRow& r : list.rows) {
        if (r.row < 0) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            continue;
        }
        const HMENU states = CreatePopupMenu();
        for (size_t s = 0; s < r.states.size(); ++s) {
            AppendMenuW(states, MF_STRING | (r.state == static_cast<int>(s) ? MF_CHECKED : 0), kFirst + picks.size(), utf8_to_wide(r.states[s]).c_str());
            picks.emplace_back(r.row, static_cast<int>(s));
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(states), utf8_to_wide(r.name + "\t" + r.note).c_str());
    }
    RECT r{};
    GetWindowRect(button, &r);
    const auto got = static_cast<UINT_PTR>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, r.left, r.bottom, 0, owner, nullptr));
    DestroyMenu(menu);
    if (got == kDay) mapwin_pick_state(kMapWinNormalDay);
    else if (got == kAll) mapwin_pick_state(kMapWinEverything);
    else if (got >= kFirst && got - kFirst < picks.size()) mapwin_pick_state(picks[got - kFirst].first, picks[got - kFirst].second);
}

} // namespace castlemist::ui

namespace castlemist::ui::shell {

MapStateList map_state_rows(const cw::MapChoices& c, const cw::MapShown& shown) {
    MapStateList out;
    out.normal_day = out.everything = true;
    for (size_t i = 0; i < c.rows.size(); ++i) {
        const cw::MapChoice& r = c.rows[i];
        if (i == 0 || r.kind != c.rows[i - 1].kind) {
            MapStateRow head;
            head.name = heading(r.kind);
            out.rows.push_back(std::move(head));
        }
        MapStateRow row;
        row.row = static_cast<int>(i);
        row.name = r.name;
        if (r.props) row.note = counted(r.props, "prop", "props");
        if (r.lamps) row.note += (row.note.empty() ? "" : ", ") + counted(r.lamps, "lamp group", "lamp groups");
        row.hint = r.hint;
        for (const cw::MapChoice::State& s : r.states) row.states.push_back(s.name);
        row.state = i < shown.picked.size() ? shown.picked[i] : -1;
        if (r.members.empty()) {
            out.normal_day = out.normal_day && row.state == r.start;
            out.everything = out.everything && row.state < 0;
        }
        out.rows.push_back(std::move(row));
    }
    const auto there = static_cast<size_t>(std::count_if(shown.prop.begin(), shown.prop.end(), [](uint8_t p) { return p != 0; }));
    out.summary = there == shown.prop.size() ? "All " + counted(there, "prop is", "props are") + " there"
                                             : grouped(there) + " of " + counted(shown.prop.size(), "prop is", "props are") + " there";
    return out;
}

uint64_t map_states_stamp() { return mapwin_shown_stamp(); }

MapStateList map_states_now() {
    const cw::MapChoices* c = mapwin_choices();
    return c ? map_state_rows(*c, *mapwin_shown()) : MapStateList{};
}

void map_state_pick(int row, int state) {
    if (row >= 0) mapwin_pick_state(row, state);
}
void map_state_normal_day() { mapwin_pick_state(kMapWinNormalDay); }
void map_state_everything() { mapwin_pick_state(kMapWinEverything); }
void map_state_show(int row) { mapwin_show_choice(row); }

bool map_prop_there(uint32_t prop) {
    const cw::MapShown* s = mapwin_shown();
    return !s || s->shows(prop);
}

} // namespace castlemist::ui::shell
