/// @file
/// @brief The Map window's Tools for the shell (castlemist/ui/shell_map_tools.h).

#include "castlemist/ui/shell_map_tools.h"

#include "detail/app_state.h"
#include "detail/map_window.h"
#include "detail/map_window_markers.h"
#include "detail/map_window_tools.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace castlemist::ui::shell {
namespace {

using castlemist::format::MarkerKind;

std::vector<std::string> words_of(const std::string& text) {
    std::vector<std::string> out;
    std::string word;
    for (const char c : text + " ") {
        if (c != ' ') word += c;
        else if (!word.empty()) out.push_back(std::exchange(word, {}));
    }
    return out;
}

bool word_starts(const std::string& in, const std::string& with) {
    for (size_t at = in.find(with); at != std::string::npos; at = in.find(with, at + 1))
        if (at == 0 || !(std::isalnum(static_cast<unsigned char>(in[at - 1])) || in[at - 1] & 0x80)) return true;
    return false;
}

} // namespace

uint64_t map_tools_stamp() {
    const MapWinTools* t = mapwin_tools();
    MapWinParts parts;
    if (!t || !mapwin_parts(parts)) return 0;
    const bool layer = SendMessageW(parts.collision, BM_GETCHECK, 0, 0) == BST_CHECKED;   // the toolbar has it too
    return t->stamp() * 4 + (parts.worldLoaded ? 2u : 0u) + (layer ? 1u : 0u);
}

MapToolsView map_tools_view() {
    MapToolsView v;
    const MapWinTools* t = mapwin_tools();
    MapWinParts parts;
    if (!t || !mapwin_parts(parts)) return v;
    v.ready = parts.worldLoaded;
    const bool layer = SendMessageW(parts.collision, BM_GETCHECK, 0, 0) == BST_CHECKED;
    v.look = !layer ? MapGroundLook::Off : t->by_kind ? MapGroundLook::Kinds : MapGroundLook::Plain;
    v.only = t->only;
    v.under = t->under();
    v.walls = t->walls;
    v.wall_count = t->unseen().walls;
    v.measuring = t->measuring;
    v.points = t->points();
    v.measure = measure_rows(t->points());
    const auto& kinds = t->kinds().kinds;
    for (size_t k = 0; k < kinds.size() && k < t->counts().size(); ++k) {
        const uint64_t n = t->counts()[k];
        v.triangles += n;
        if (n) v.kinds.push_back({static_cast<int>(k), kinds[k].name, kinds[k].note, kinds[k].color, n, kinds[k].stands_out});
    }
    std::stable_sort(v.kinds.begin(), v.kinds.end(), [](const MapGroundRow& a, const MapGroundRow& b) {
        return a.stands_out != b.stands_out ? a.stands_out : a.triangles > b.triangles;
    });
    return v;
}

void map_ground_look(MapGroundLook look) { mapwin_ground_look(look != MapGroundLook::Off, look == MapGroundLook::Kinds); }

void map_ground_only(int kind) {
    if (MapWinTools* t = mapwin_tools()) {
        t->only = t->only == kind ? -1 : kind;
        t->changed();
    }
}

void map_walls(bool on) {
    MapWinTools* t = mapwin_tools();
    if (!t || t->walls == on) return;
    t->walls = on;
    t->changed();
}

void map_ground_watch(bool on) {
    if (MapWinTools* t = mapwin_tools()) t->watch = on;
}

void map_measure(bool on) { mapwin_measure(on); }
void map_measure_clear() {
    if (MapWinTools* t = mapwin_tools()) t->clear_points();
}
bool map_measure_copy() { return mapwin_measure_copy(); }

// ------------------------------------------------------------------ places --

std::vector<MapPlace> map_places() {
    std::vector<MapPlace> out;
    const MapWinMarkers* m = mapwin_markers();
    if (!m || !m->set()) return out;
    std::array<int, castlemist::format::kMarkerKinds> unnamed{};
    const auto& rows = m->set()->rows;
    for (size_t i = 0; i < rows.size(); ++i) {
        const MapWinMarkerRow& r = rows[i];
        if (r.kind == MarkerKind::Route) continue;   // ways, not places
        const std::string kind = castlemist::format::marker_kind_name(r.kind);
        MapPlace p{static_cast<int>(i), r.kind, r.name, kind};
        if (r.name == kind) p.name += " " + std::to_string(++unnamed[static_cast<size_t>(r.kind)]);
        if (!r.note.empty()) p.note += ", " + r.note;
        out.push_back(std::move(p));
    }
    std::stable_sort(out.begin(), out.end(), [](const MapPlace& a, const MapPlace& b) { return a.kind < b.kind; });
    return out;
}

std::vector<uint32_t> map_place_search(const std::vector<MapPlace>& all, const std::string& text) {
    const std::string want = lower_text(text);
    const std::vector<std::string> words = words_of(want);
    std::vector<std::pair<int, uint32_t>> hits;
    for (uint32_t i = 0; i < all.size(); ++i) {
        const std::string name = lower_text(all[i].name), both = name + "\n" + lower_text(all[i].note);
        int rank = 0;
        for (const std::string& w : words) {
            const int r = name.rfind(w, 0) == 0 ? 0 : word_starts(name, w) ? 1 : name.find(w) != std::string::npos ? 2 : both.find(w) != std::string::npos ? 3 : 9;
            // Of several words, one at the start is enough; the worst of the others counts.
            rank = &w == &words.front() ? r : std::max(rank, r <= 1 ? 0 : r);
        }
        if (rank < 9) hits.push_back({rank, i});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<uint32_t> out;
    for (const auto& h : hits) out.push_back(h.second);
    return out;
}

std::optional<std::array<float, 3>> map_point_of(const std::string& text) {
    std::string s = lower_text(text);
    for (char& c : s)
        if (c == ',' || c == ';' || c == '\t' || c == '(' || c == ')' || c == '[' || c == ']') c = ' ';
    std::vector<std::string> words = words_of(s);
    if (!words.empty() && words.front() == "pos") words.erase(words.begin());
    if (words.size() != 3) return std::nullopt;
    std::array<float, 3> out{};
    for (size_t k = 0; k < 3; ++k) {
        char* end = nullptr;
        out[k] = std::strtof(words[k].c_str(), &end);
        const char c = words[k][0];
        if (*end || !(std::isdigit(static_cast<unsigned char>(c)) || c == '-' || c == '+' || c == '.') || !std::isfinite(out[k])) return std::nullopt;
    }
    return out;
}

void map_places_want() {
    if (MapWinMarkers* m = mapwin_markers()) m->want();
}

std::string map_places_note() {
    const MapWinMarkers* m = mapwin_markers();
    switch (m ? m->state() : MapWinMarkerState::Unasked) {
    case MapWinMarkerState::None: return "The world map has no places on this map. You can still type three numbers.";
    case MapWinMarkerState::Failed: return "The places could not be read. You can still type three numbers.";
    default: return "The list fills in once the places are read.";
    }
}

bool map_place_go(int marker) { return mapwin_show_marker(marker); }
std::string map_point_go(const std::array<float, 3>& at) { return mapwin_go_to(at.data()); }
void map_place_clear() {
    if (MapWinTools* t = mapwin_tools()) t->set_goal(std::nullopt);
}

} // namespace castlemist::ui::shell
