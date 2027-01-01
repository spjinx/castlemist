/// @file
/// @brief The Map window's markers for the shell: the switches of the kinds, the marker list and the
///        chosen marker's chat link.
/// @ingroup ui
///
/// MapMarkerTree, the list's rows, knows no window (tests/test_ui_shell_map_markers.cpp). The functions
/// talk to the open Map window (src/ui/map_window_markers.cpp), which reads and draws the markers. All of
/// it runs on the UI thread.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/format/map_markers.h"
#include "castlemist/render/world_markers.h"
#include "castlemist/ui/wiki_thing.h"

namespace castlemist::ui::shell {

using MapMarkerKind = castlemist::format::MarkerKind;
inline constexpr size_t kMapMarkerKinds = castlemist::format::kMarkerKinds;

struct MapMarkerItem {
    int marker = 0;       ///< what map_marker_show takes
    MapMarkerKind kind{};
    int icon = -1;        ///< place in MapMarkerData::icons, -1 for areas
    std::string name;     ///< "Shaemoor Waypoint"
    std::string note;     ///< "Shaemoor Fields", "level 2"
};

struct MapMarkerData {
    std::vector<MapMarkerItem> items;
    std::vector<castlemist::render::WorldMarkerIcon> icons;
    std::array<int, kMapMarkerKinds> counts{};
    std::array<int, kMapMarkerKinds> kind_icons{};   ///< a picture for each kind's switch, -1: none
    size_t maps = 0;                                 ///< how many maps use this ground
};

/// The list: a heading for each kind there is, and under it the markers by name.
class MapMarkerTree {
public:
    struct Row {
        bool head = false;
        MapMarkerKind kind{};
        int item = -1;       ///< place in items(); headings: -1
        bool open = false;   ///< headings
        int count = 0;       ///< headings: how many are under it
    };
    void set(std::vector<MapMarkerItem> items);
    /// Only markers whose name, note or kind holds every word of @p text (upper or lower case).
    void set_filter(const std::string& text);
    /// Folds a kind up, or opens it. While a filter is set every kind is open.
    void toggle(MapMarkerKind kind);
    /// Opens what hides marker @p marker; the row it is in then, -1 when the filter leaves it out.
    int reveal(int marker);
    const std::vector<Row>& rows() const { return rows_; }
    const std::vector<MapMarkerItem>& items() const { return items_; }
    size_t matches() const { return matches_; }
    int row_of(int marker) const;

private:
    void build();
    std::vector<MapMarkerItem> items_;
    std::vector<std::string> words_;
    std::array<bool, kMapMarkerKinds> closed_{};
    std::vector<Row> rows_;
    size_t matches_ = 0;
};

/// Another number for each map window whose markers are in; 0: none, or not read yet.
uint64_t map_markers_stamp();
MapMarkerData map_markers_data();
/// Why the list is empty while map_markers_stamp() is 0.
std::string map_markers_note();
/// Bit k: kind k is shown.
uint32_t map_marker_kinds();
void map_marker_kind_click(MapMarkerKind kind);
/// The chosen marker, or marker -1.
struct MapMarkerChoice {
    int marker = -1;
    std::string title;   ///< "Waypoint: Shaemoor Waypoint"
    std::string link;    ///< "[&BO8AAAA=]" or ""
    WikiThing wiki;      ///< for the button to its page
};
MapMarkerChoice map_marker_choice();
/// Chooses it and flies there.
void map_marker_show(int marker);
void map_marker_clear();
bool map_marker_copy_link();

} // namespace castlemist::ui::shell
