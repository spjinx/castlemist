/// @file
/// @brief The Map window's markers for the shell (castlemist/ui/shell_map_markers.h).

#include "castlemist/ui/shell_map_markers.h"

#include "detail/map_window.h"
#include "detail/map_window_markers.h"

#include <algorithm>
#include <cctype>

namespace castlemist::ui::shell {
namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

/// The open window's markers once they are in.
std::shared_ptr<const MapWinMarkerSet> ready() {
    const MapWinMarkers* m = mapwin_markers();
    return m && m->set() && !m->set()->rows.empty() ? m->set() : nullptr;
}

} // namespace

// ------------------------------------------------------------------ tree --

void MapMarkerTree::set(std::vector<MapMarkerItem> items) {
    items_ = std::move(items);
    std::stable_sort(items_.begin(), items_.end(), [](const MapMarkerItem& a, const MapMarkerItem& b) {
        if (a.kind != b.kind) return a.kind < b.kind;
        if (a.kind == MapMarkerKind::Spectator) return a.marker < b.marker;   // View 2 before View 10
        const std::string x = lower(a.name), y = lower(b.name);
        return x != y ? x < y : lower(a.note) < lower(b.note);
    });
    build();
}

void MapMarkerTree::set_filter(const std::string& text) {
    words_.clear();
    std::string word;
    for (const char c : lower(text) + " ") {
        if (c != ' ') word += c;
        else if (!word.empty()) words_.push_back(std::exchange(word, {}));
    }
    build();
}

void MapMarkerTree::toggle(MapMarkerKind kind) {
    if (!words_.empty()) return;
    closed_[static_cast<size_t>(kind)] = !closed_[static_cast<size_t>(kind)];
    build();
}

int MapMarkerTree::reveal(int marker) {
    for (const MapMarkerItem& i : items_)
        if (i.marker == marker && closed_[static_cast<size_t>(i.kind)] && words_.empty()) toggle(i.kind);
    return row_of(marker);
}

int MapMarkerTree::row_of(int marker) const {
    for (size_t r = 0; r < rows_.size(); ++r)
        if (rows_[r].item >= 0 && items_[static_cast<size_t>(rows_[r].item)].marker == marker) return static_cast<int>(r);
    return -1;
}

void MapMarkerTree::build() {
    rows_.clear();
    matches_ = 0;
    size_t head = 0;
    for (size_t i = 0; i < items_.size(); ++i) {
        const MapMarkerItem& m = items_[i];
        const std::string all = lower(m.name + "\n" + m.note + "\n" + castlemist::format::marker_kind_name(m.kind, true));
        if (!std::all_of(words_.begin(), words_.end(), [&](const std::string& w) { return all.find(w) != std::string::npos; })) continue;
        ++matches_;
        if (rows_.empty() || rows_[head].kind != m.kind) {
            head = rows_.size();
            rows_.push_back({true, m.kind, -1, !words_.empty() || !closed_[static_cast<size_t>(m.kind)], 0});
        }
        ++rows_[head].count;
        if (rows_[head].open) rows_.push_back({false, m.kind, static_cast<int>(i), false, 0});
    }
}

// ---------------------------------------------------------- the open window --

uint64_t map_markers_stamp() {
    MapWinPropSource s;
    return ready() && mapwin_prop_source(s) ? s.gen : 0;
}

MapMarkerData map_markers_data() {
    MapMarkerData out;
    out.kind_icons.fill(-1);
    const auto set = ready();
    if (!set) return out;
    out.icons = set->draw->icons;
    out.counts = set->counts;
    out.maps = set->maps;
    for (size_t i = 0; i < set->rows.size(); ++i) {
        const MapWinMarkerRow& r = set->rows[i];
        if (r.kind == MapMarkerKind::Route) continue;   // hundreds, and none has a name to look for
        const int icon = set->draw->markers[i].icon;
        out.items.push_back({static_cast<int>(i), r.kind, icon, r.name, r.note});
        int& kind = out.kind_icons[static_cast<size_t>(r.kind)];
        if (kind < 0 && icon >= 0 && !out.icons[static_cast<size_t>(icon)].rgba.empty()) kind = icon;
    }
    return out;
}

std::string map_markers_note() {
    const MapWinMarkers* m = mapwin_markers();
    switch (m ? m->state() : MapWinMarkerState::Unasked) {
    case MapWinMarkerState::None: return "The world map has no markers for this map.";
    case MapWinMarkerState::Failed: return m->set() && !m->set()->error.empty() ? "The markers could not be read: " + m->set()->error : "The markers could not be read.";
    default: return "The list fills in once the markers are read.";
    }
}

uint32_t map_marker_kinds() {
    const MapWinMarkers* m = mapwin_markers();
    return m ? m->kinds() : 0;
}

void map_marker_kind_click(MapMarkerKind kind) { mapwin_set_marker_kinds(map_marker_kinds() ^ (1u << static_cast<int>(kind))); }

MapMarkerChoice map_marker_choice() {
    MapMarkerChoice out;
    const MapWinMarkers* m = mapwin_markers();
    const MapWinMarkerRow* r = m ? m->chosen_row() : nullptr;
    if (!r) return out;
    const std::string kind = castlemist::format::marker_kind_name(r->kind);
    out.marker = m->chosen();
    out.title = r->name == kind ? kind + (r->note.empty() ? "" : ", " + r->note) : kind + ": " + r->name;
    out.link = r->link;
    out.wiki = r->wiki;
    return out;
}

void map_marker_show(int marker) { mapwin_show_marker(marker); }
void map_marker_clear() {
    if (MapWinMarkers* m = mapwin_markers()) m->choose(-1);
}
bool map_marker_copy_link() { return mapwin_copy_marker_link(); }

} // namespace castlemist::ui::shell
