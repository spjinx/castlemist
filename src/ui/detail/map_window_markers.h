/// @file
/// @brief What the Map window's Markers button shows: the world map's own markers of the open map
///        (format/map_markers.h) as signs over the view (render/world_markers.h).
///
/// They are read on one worker thread the first time the button is on (a second or so, all content
/// packs) and kept for the archive's other maps. Every member runs on the UI thread.
///
/// @warning Not a public header -- internal to `src/ui/` (and its tests).

#pragma once

#include <windows.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/format/map_markers.h"
#include "castlemist/format/vista_flights.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/render/world_markers.h"
#include "castlemist/world/world_scene.h"
#include "castlemist/ui/wiki_thing.h"

namespace castlemist::ui {

/// One line of the marker list; the same place in MapWinMarkerSet::rows and in draw->markers.
struct MapWinMarkerRow {
    castlemist::format::MarkerKind kind{};
    uint32_t id = 0;    ///< the game's number for it
    std::string name;   ///< "Shaemoor Waypoint"; "Vista" for a kind without names; "Locked (text 1822)"
    std::string note;   ///< the area it is in, and a level: "Shaemoor Fields, level 2"
    std::string link;   ///< its chat link, "" when the game has none for the kind
    castlemist::ui::shell::WikiThing wiki;   ///< for the button to its page
    float pos[3] = {};
    float reach = 0;    ///< how far around it the fly-to looks: an area's size
    std::optional<std::array<float, 3>> look_at;   ///< a ready view: it stands at `pos` and looks here
};

struct MapWinMarkerSet {
    std::shared_ptr<const castlemist::render::WorldMarkerSet> draw;
    std::vector<MapWinMarkerRow> rows;
    std::vector<castlemist::format::MapMarker> areas;   ///< with their row in `area_rows`
    std::vector<uint32_t> area_rows;
    std::array<int, castlemist::format::kMarkerKinds> counts{};
    size_t maps = 0;    ///< how many maps use this ground
    std::string error;  ///< why there are none
};

/// @brief The markers of map file @p map_file, ready to show.
/// @param ground the ground's height (map-space z) at a point, NaN where there is none.
/// @param icon   a texture of the archive by file id.
MapWinMarkerSet build_marker_set(const castlemist::format::MapMarkers& markers, uint32_t map_file,
                                 const std::function<float(float x, float y)>& ground,
                                 const std::function<castlemist::render::WorldMarkerIcon(uint32_t file)>& icon);
/// @brief Rows for the spectator views: "View 1" and so on.
void add_views(MapWinMarkerSet& set, const std::vector<castlemist::format::MapView>& views);

/// @brief The row of the area @p eye is in: over its ground and not far above it. -1 for none.
int marker_area_of(const MapWinMarkerSet& set, const float eye[3]);

enum class MapWinMarkerState { Unasked, Reading, None, Failed, Ready };
/// @brief The Markers button's tooltip.
std::wstring mapwin_marker_tip(MapWinMarkerState state);
/// @brief The Markers toggle a new window starts with from the saved MapWindowMarkers preference: on when unset.
bool mapwin_markers_from_pref(std::optional<unsigned long> stored);
/// @brief The kinds shown, from the saved MapWindowMarkerKindsOff (a bit for each kind switched off, so
///        a kind that comes later starts shown). The routes and the views start hidden: their bits say that they are on.
uint32_t mapwin_marker_kinds_from_pref(std::optional<unsigned long> off);
unsigned long mapwin_marker_kinds_to_pref(uint32_t kinds);
/// Every kind but the routes and the spectator views.
inline constexpr uint32_t kMarkerKindsAtFirst =
    ~(1u << static_cast<int>(castlemist::format::MarkerKind::Route) | 1u << static_cast<int>(castlemist::format::MarkerKind::Spectator));

class MapWinMarkers {
public:
    MapWinMarkers(uint64_t gen, uint64_t archive, uint32_t map_file);
    ~MapWinMarkers();
    MapWinMarkers(const MapWinMarkers&) = delete;
    MapWinMarkers& operator=(const MapWinMarkers&) = delete;

    /// Every frame. @p on: the button. Reads once it is on and the world is in, and hands the view what to
    /// draw. True: the view has to draw again.
    bool tick(castlemist::render::WorldMarkers& view, bool on, std::shared_ptr<const castlemist::world::WorldScene> scene,
              std::shared_ptr<Gw2Dat> dat, const float eye[3], float scale);
    /// A new device: the view has to be told everything again.
    void device_reset() { told_ = false; }
    /// Somebody needs the places: they are read with the button off too.
    void want() { wanted_ = true; }

    MapWinMarkerState state() const;
    /// Nothing more comes: read, or it cannot be.
    bool settled() const;
    std::shared_ptr<const MapWinMarkerSet> set() const { return set_; }
    /// Which cutscene is whose flight, for every map: read after the markers are there. Null until then.
    std::shared_ptr<const castlemist::format::VistaFlights> flights() const;

    uint32_t kinds() const { return kinds_; }
    void set_kinds(uint32_t kinds);
    int chosen() const { return chosen_; }
    const MapWinMarkerRow* chosen_row() const;
    void choose(int marker);   ///< -1: none
    bool hover(int marker);    ///< true: it changed

private:
    struct Shared;
    std::shared_ptr<Shared> shared_;
    std::shared_ptr<const MapWinMarkerSet> set_;
    uint64_t gen_ = 0, archive_ = 0;
    uint32_t file_ = 0, kinds_ = kMarkerKindsAtFirst;
    int chosen_ = -1, hover_ = -1, area_ = -1;
    float scale_ = 1;
    bool started_ = false, told_ = false, look_new_ = true, on_ = false, wanted_ = false;
};

/// "Waypoint: Shaemoor Waypoint  [&BO8AAAA=]", for the status line.
std::wstring mapwin_marker_words(const MapWinMarkerRow& row);

/// The classic window's menu under @p button: the kinds with their numbers, and the chosen marker's
/// chat link. The kind clicked, kMarkerMenuCopy, or -1.
int ask_marker_kind(HWND owner, HWND button, const MapWinMarkers& markers);
inline constexpr int kMarkerMenuCopy = 100;
bool copy_marker_text(HWND owner, const std::wstring& text);

} // namespace castlemist::ui
