/// @file
/// @brief The Map window's ways to travel (detail/map_window_travel.h).

#include "detail/map_window_travel.h"

#include "detail/map_window_loader.h"

#include "castlemist/extract/anim_view.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/move_data.h"
#include "castlemist/world/world_scene.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <thread>

namespace castlemist::ui {

using castlemist::world::Doing;
using castlemist::world::kRides;
using castlemist::world::Ride;
using castlemist::world::TravelKit;
using castlemist::world::TravelNow;

namespace {

/// Our guess: how much higher than on foot a rider's eye is. The game never looks through a rider's eyes.
constexpr float kSaddle = 36.0f;

std::wstring wide(const char* s) { return {s, s + std::char_traits<char>::length(s)}; }

/// What the keys do on this mount, or on foot.
const wchar_t* own_keys(Ride ride) {
    switch (ride) {
    case Ride::Raptor: return L"Space while you run: long leap (hold it to go farther)";
    case Ride::Springer: return L"hold Space, then let go: high jump (V while you run)";
    case Ride::Skimmer: return L"hold Space: float higher, C on water: dive";
    case Ride::Jackal: return L"Space jump, V blink";
    case Ride::Griffon: return L"Space: jump, in the air flap, hold C: dive, then look up to climb";
    case Ride::Beetle: return L"Space while you run: boost, C in a turn: drift";
    case Ride::Warclaw: return L"Space jump, in the air pounce, V dodge";
    case Ride::Skyscale: return L"hold Space: rise, C sink, V dash, fly at a wall: hold on to it";
    case Ride::Turtle: return L"hold Space: long hop";
    case Ride::Skiff: return L"Space boost, V next gear";
    default: return L"Space jump, in the air: glider, in water Space up and C down, Shift fast";
    }
}

}   // namespace

// ------------------------------------------------------------- keys, words --

int map_win_move_key(unsigned vk) {
    switch (vk) {
    case VK_SPACE: return MW_JUMP;
    case 'C': return MW_DIVE;
    case 'V': return MW_MOVE;
    default: return -1;
    }
}

std::optional<Ride> map_win_ride_key(unsigned vk) {
    if (vk == 'X') return Ride::Foot;
    if (vk == '0') return Ride::Skiff;
    if (vk >= '1' && vk <= '9') return static_cast<Ride>(vk - '0');
    return std::nullopt;
}

std::wstring ride_key_name(Ride ride) {
    if (ride == Ride::Foot) return L"X";
    return std::to_wstring(static_cast<int>(ride) % 10);
}

std::wstring ride_label(Ride ride) { return wide(castlemist::world::ride_name(ride)); }

std::wstring travel_keys_line(Ride ride, bool body) {
    std::wstring s = own_keys(ride);
    s += L", WASD move, Ctrl slow, right-drag look, 1-9 and 0 mounts, ";
    if (body) s += L"wheel camera near or far, ";
    if (ride != Ride::Foot) s += L"X on foot, ";
    return s + L"Tab fly, click a prop to open it, F frame";
}

std::wstring travel_status(const TravelNow& now, const bool keys[8], float fastSpeed) {
    const bool foot = now.ride == Ride::Foot;
    if (foot && (now.doing == Doing::Standing || now.doing == Doing::Moving || now.doing == Doing::Jumping))
        return walk_status(keys, fastSpeed);
    std::wstring s = L"  |  " + (foot ? std::wstring() : ride_label(now.ride) + L" ") + wide(castlemist::world::doing_name(now.doing));
    s += L"  speed " + std::to_wstring(std::lround(now.speed));
    if (!now.grounded && std::fabs(now.up) >= 1.0f) s += (now.up > 0 ? L"  up " : L"  down ") + std::to_wstring(std::lround(std::fabs(now.up)));
    if (now.bar[0] >= 0) s += L"  energy " + std::to_wstring(std::lround(now.bar[0] * 100)) + L"%";
    if (now.bar[1] >= 0) s += L"  height left " + std::to_wstring(std::lround(now.bar[1] * 100)) + L"%";
    return s;
}

castlemist::world::TravelInput travel_input(const FlyState& s, const bool keys[8], const bool moves[MW_MOVE_COUNT], float fastSpeed) {
    castlemist::world::TravelInput in;
    in.foot = walk_input(s, keys, fastSpeed);
    in.walk = keys[MW_SLOW] && !keys[MW_FAST];
    in.pitch = -std::asin(std::clamp(s.fwd[2], -1.0f, 1.0f)) * 57.29578f;   // the map's z grows downward
    in.jump = moves[MW_JUMP];
    in.down = moves[MW_DIVE];
    in.move = moves[MW_MOVE];
    return in;
}

DWORD mapwin_camera_pref(float distance) { return static_cast<DWORD>(std::lround(std::clamp(distance, castlemist::world::FollowCamera::kFirstPerson, 5000.0f))); }

std::optional<float> mapwin_camera_from_pref(std::optional<DWORD> stored) {
    if (!stored || *stored < static_cast<DWORD>(castlemist::world::FollowCamera::kFirstPerson) || *stored > 5000) return std::nullopt;
    return static_cast<float>(*stored);
}

float travel_eye_height(Ride ride) {
    return walk_eye_height(castlemist::world::BodySize{}.height) + (ride == Ride::Foot ? 0.0f : kSaddle);
}

// -------------------------------------------------------------- the mounts --

namespace {
/// The last archive's, for the next map of it and for the walker's body.
struct Library {
    std::mutex reading;   ///< held by who reads it
    uint64_t archive = 0;
    std::shared_ptr<const castlemist::ripper::MoveLibrary> last;
};
Library& library() {
    static Library l;
    return l;
}
}   // namespace

std::shared_ptr<const castlemist::ripper::MoveLibrary> travel_library(const std::shared_ptr<Gw2Dat>& dat, uint64_t archive,
                                                                      const std::function<bool()>& stop) {
    Library& l = library();
    std::lock_guard<std::mutex> lock(l.reading);
    if (l.last && l.archive == archive) return l.last;
    l.last = castlemist::ripper::read_move_library(castlemist::extract::anim_file_reader(*dat), stop);
    l.archive = archive;
    return l.last;
}

void MapWinMounts::want(std::shared_ptr<Gw2Dat> dat, uint64_t archive, uint64_t gen) {
    if (reading_ || !dat) return;
    // Another map of the same archive has the same mounts.
    static uint64_t of = 0;
    static std::shared_ptr<Reading> last;
    if (last && of == archive && last->done && last->kit) {
        reading_ = last;
        return;
    }
    reading_ = std::make_shared<Reading>();
    of = archive;
    last = reading_;
    std::thread([dat = std::move(dat), archive, gen, to = reading_] {
        MapWinLiveThread live;
        try {
            if (const auto all = travel_library(dat, archive, [gen] { return mapwin_generation() != gen; })) to->kit = all->travel;
        } catch (...) {
        }
        to->done = true;
    }).detach();
}

std::shared_ptr<const TravelKit> MapWinMounts::take() {
    if (taken_ || !reading_ || !reading_->done) return nullptr;
    taken_ = true;
    return reading_->kit;
}

// -------------------------------------------------------------- the walker --

MapWinTravel::MapWinTravel(std::shared_ptr<const castlemist::world::CollisionIndex> index, const castlemist::world::WorldScene* map)
    : index_(std::move(index)), traveler_(index_.get(), &water_), behind_(index_.get(), &water_) {
    if (!map) return;
    water_.set(map->water);
    traveler_.updrafts(castlemist::world::updrafts_of(*map));
    if (map->hasBounds) traveler_.border(map->bounds, map->bounds + 2);
}

std::optional<Ride> ask_ride(HWND owner, HWND button, Ride now, const TravelKit* kit, bool& shake) {
    const HMENU menu = CreatePopupMenu();
    for (int k = 0; k < kRides; ++k) {
        const auto r = static_cast<Ride>(k);
        AppendMenuW(menu, MF_STRING | (r == now ? MF_CHECKED : 0) | (kit && !kit->has(r) ? MF_GRAYED : 0), static_cast<UINT_PTR>(k + 1),
                    (ride_label(r) + L"\t" + ride_key_name(r)).c_str());
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (shake ? MF_CHECKED : 0) | (kit && !kit->has(Ride::Turtle) ? MF_GRAYED : 0), static_cast<UINT_PTR>(kRides + 1), kShakeLabel);
    RECT r{};
    GetWindowRect(button, &r);
    const int got = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, r.left, r.bottom, 0, owner, nullptr);
    DestroyMenu(menu);
    if (got == kRides + 1) shake = !shake;
    if (got <= 0 || got > kRides) return std::nullopt;
    return static_cast<Ride>(got - 1);
}

}   // namespace castlemist::ui
