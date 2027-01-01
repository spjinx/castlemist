/// @file
/// @brief The Map window's Follow me button: the player's character from the running game
///        (world/live_place.h) as a sign over the view, and the view that goes along with it.
///
/// While the button is off nothing of this exists: no shared memory, no reading, no drawing.
/// Every member runs on the UI thread.
///
/// @warning Not a public header -- internal to `src/ui/` (and its tests).

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "castlemist/format/map_names.h"
#include "castlemist/render/world_markers.h"
#include "castlemist/world/live_place.h"
#include "detail/map_window.h"

namespace castlemist::ui {

/// What the view does with the character. The numbers are saved (MapWindowFollowMode).
enum class MapWinFollow : int {
    Show = 0,     ///< only the sign
    Along = 1,    ///< the view goes along, from where it looks
    Camera = 2,   ///< the player's own camera
};
inline constexpr int kMapWinFollows = 3;
const wchar_t* mapwin_follow_name(MapWinFollow f);

/// What there is to say, in the order it is found out.
enum class MapWinLiveState {
    Refused,    ///< the shared memory could not be had
    Never,      ///< no game yet
    Quiet,      ///< the game stopped writing
    NoNames,    ///< the maps' names are not read yet, so the map is not known
    Elsewhere,  ///< on another map than the open one
    Here,
};

/// @brief The Follow me toggle a new window starts with from the saved MapWindowFollowMe: off when unset.
bool mapwin_live_from_pref(std::optional<unsigned long> stored);
/// @brief The saved MapWindowFollowMode: going along when unset or not known.
MapWinFollow mapwin_follow_from_pref(std::optional<unsigned long> stored);
/// @brief GW2_MAPWIN_FOLLOW's value (any case): "show", "along" or "camera".
std::optional<MapWinFollow> mapwin_follow_from_text(const std::string& text);

/// @brief The sign: a dot with "You" over the place, and an arrow on the ground that shows where it looks.
/// @param away how far the view is from it: the arrow grows with it, to be seen from across the map.
castlemist::render::WorldMarkerSet live_sign(const float pos[3], const float dir[3], float away);

class MapWinLive {
public:
    /// @param block the shared memory's name.
    MapWinLive(uint32_t map_file, MapWinFollow follow, std::wstring block);
    ~MapWinLive();
    MapWinLive(const MapWinLive&) = delete;
    MapWinLive& operator=(const MapWinLive&) = delete;

    struct Frame {
        double now = 0;       ///< seconds, of any clock
        bool ready = true;    ///< the map is in, so the view can go somewhere
        float scale = 1;      ///< of the screen
        const castlemist::format::MapNames* names = nullptr;
        std::string names_note;   ///< why there are none yet
        bool any_map = false;     ///< a headless picture has no names: whatever map it is, it is the open one
        /// The view for a character at @p centre that looks along @p dir, when the view is not near it.
        std::function<FlyState(const float centre[3], const float dir[3])> behind;
    };
    /// Every frame, while the button is on. Reads the game, moves @p fly when the view goes along,
    /// and hands @p view the sign. True: the view has to draw again.
    bool tick(castlemist::render::WorldMarkers& view, FlyState& fly, const Frame& f);
    /// The button is off: the sign goes, and the game's block is given back.
    void stop(castlemist::render::WorldMarkers& view);
    /// A new device: the view has to be told everything again.
    void device_reset() { told_ = false; }

    MapWinLiveState state() const { return state_; }
    /// What the view does now: Show after it was moved by hand.
    MapWinFollow follow() const { return follow_; }
    void set_follow(MapWinFollow f);
    /// It was moved in a way tick() cannot see (it walks).
    void hand();
    /// The view was moved by hand, so it stopped going along.
    bool let_go() const { return let_go_; }
    /// The field of view of the player's camera while the view shows that (radians, up and down);
    /// 0: the view has its own.
    float fov() const { return put_ && follow_ == MapWinFollow::Camera ? fov_ : 0; }
    /// The file of the map the character is on, when that is another one and it is known; else 0.
    uint32_t other_file() const { return other_file_; }
    const std::string& other_name() const { return other_name_; }
    /// One sentence for the window; no name of a character in it, ever.
    std::wstring words() const;

private:
    void where(const castlemist::format::MapNames* names, uint32_t map_id);

    uint32_t file_ = 0;
    MapWinFollow follow_;
    std::wstring block_;
    std::unique_ptr<castlemist::world::LiveLink> link_;
    castlemist::world::LiveWatch watch_;
    castlemist::world::LiveTrack track_;
    MapWinLiveState state_ = MapWinLiveState::Never;
    uint32_t map_id_ = 0, other_file_ = 0;
    std::string other_name_, names_note_;
    bool let_go_ = false;
    std::optional<FlyState> put_;   ///< where this left the view: another place means somebody moved it
    float fov_ = 0;                 ///< of the game's camera
    float offset_[3] = {};          ///< from the character to the view
    bool told_ = false;             ///< the view has the sign below
    float at_[3] = {}, to_[3] = {}, away_ = 0, scale_ = 0;
};

/// The classic window's menu under @p button. Which one was clicked, kFollowMenuOpen, or -1.
int ask_follow(HWND owner, HWND button, const MapWinLive& live);
inline constexpr int kFollowMenuOpen = 100;

} // namespace castlemist::ui
