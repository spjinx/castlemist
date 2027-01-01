/// @file
/// @brief How the walker of the Map window gets around: its feet, its glider or a mount
///        (castlemist/world/travel.h), with the keys and the words for them.
///
/// The moves themselves are the world layer's; here are the keys, the reader of the archive's
/// mounts (a thread of its own, started when walking starts for the first time) and the texts.
///
/// @warning Not a public header -- internal to `src/ui/`.

#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "map_window.h"

#include "castlemist/world/follow_camera.h"
#include "castlemist/world/travel.h"
#include "castlemist/world/walk.h"
#include "castlemist/world/water_body.h"

namespace castlemist::ripper {
struct MoveLibrary;   // castlemist/ripper/move_data.h
}

namespace castlemist::ui {

/// @brief The keys of the moves, held or pressed, beside those of MapWinKey.
enum MapWinMove { MW_JUMP = 0, MW_DIVE, MW_MOVE, MW_MOVE_COUNT };

/// @brief Space jumps (or makes a mount's first move), C dives, V makes its second move; else -1.
int map_win_move_key(unsigned vk);
/// @brief 1 to 9 and 0: a mount; X: back on foot; any other key: none.
std::optional<castlemist::world::Ride> map_win_ride_key(unsigned vk);
/// @brief The key of map_win_ride_key for @p ride: "1", "X".
std::wstring ride_key_name(castlemist::world::Ride ride);

/// @brief "On foot", "Raptor".
std::wstring ride_label(castlemist::world::Ride ride);
/// @brief The keys line while walking: what this way to travel can do, then the keys all share. @p body: one is on
///        show, and the wheel moves the camera.
std::wstring travel_keys_line(castlemist::world::Ride ride, bool body = false);
/// @brief The status line's words: walk_status() for one who walks, else for example
///        "  |  Raptor leaping  speed 1560  energy 45%".
std::wstring travel_status(const castlemist::world::TravelNow& now, const bool keys[8], float fastSpeed);

/// @brief What the keys that are down and the camera ask for.
castlemist::world::TravelInput travel_input(const FlyState& s, const bool keys[8], const bool moves[MW_MOVE_COUNT], float fastSpeed);

/// @brief How far the camera stands behind the body (FollowCamera::wanted), kept from one window to the next: in whole
///        inches. None for a value that is not a distance.
DWORD mapwin_camera_pref(float distance);
std::optional<float> mapwin_camera_from_pref(std::optional<DWORD> stored);

/// @brief How high over the feet the eye is: a rider's is higher.
float travel_eye_height(castlemist::world::Ride ride);

/// @brief All that is read for the mounts of archive @p archive: waits for a reader that is at it, or reads it here.
///        Not for the UI thread. Null when there is none, or @p stop said so.
std::shared_ptr<const castlemist::ripper::MoveLibrary> travel_library(const std::shared_ptr<Gw2Dat>& dat, uint64_t archive,
                                                                      const std::function<bool()>& stop);

/// @brief The mounts of the open archive, read once.
class MapWinMounts {
public:
    /// Starts to read them, or takes what an earlier window has read of archive @p archive.
    void want(std::shared_ptr<Gw2Dat> dat, uint64_t archive, uint64_t gen);
    /// Once, when they are there.
    std::shared_ptr<const castlemist::world::TravelKit> take();
    /// Asked for, and not there yet.
    bool reading() const { return reading_ && !reading_->done; }

private:
    struct Reading {
        std::atomic<bool> done{false};   ///< `kit` is only read once this is set
        std::shared_ptr<const castlemist::world::TravelKit> kit;
    };
    std::shared_ptr<Reading> reading_;
    bool taken_ = false;
};

/// @brief The walker of one Map window.
class MapWinTravel {
public:
    /// @p map: for its water and its border; it may be null.
    MapWinTravel(std::shared_ptr<const castlemist::world::CollisionIndex> index, const castlemist::world::WorldScene* map);
    MapWinTravel(const MapWinTravel&) = delete;
    MapWinTravel& operator=(const MapWinTravel&) = delete;

    castlemist::world::Traveler& traveler() { return traveler_; }
    const castlemist::world::Traveler& traveler() const { return traveler_; }
    /// The camera behind its body.
    castlemist::world::FollowCamera& behind() { return behind_; }
    const castlemist::world::FollowCamera& behind() const { return behind_; }

private:
    std::shared_ptr<const castlemist::world::CollisionIndex> index_;
    castlemist::world::WaterBody water_;
    castlemist::world::Traveler traveler_;
    castlemist::world::FollowCamera behind_;
};

/// @brief The words of the switch below the ways to travel.
inline constexpr wchar_t kShakeLabel[] = L"Shake the view with the siege turtle";
/// @brief The ways to travel as a menu under @p button; the pick, or nothing. @p kit: null while the mounts are read.
///        @p shake: its last item, a switch.
std::optional<castlemist::world::Ride> ask_ride(HWND owner, HWND button, castlemist::world::Ride now,
                                                const castlemist::world::TravelKit* kit, bool& shake);

}   // namespace castlemist::ui
