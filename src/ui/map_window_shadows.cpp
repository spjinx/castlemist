/// @file
/// @brief The Map window's shadows (detail/map_window_shadows.h).

#include "detail/map_window_shadows.h"

#include "castlemist/format/map_shadow.h"
#include "castlemist/world/dat_read.h"
#include "detail/map_window_loader.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <thread>
#include <utility>

namespace castlemist::ui {

namespace cr = castlemist::render;
namespace fmt = castlemist::format;

std::wstring mapwin_shadow_tip(MapWinShadowState s) {
    switch (s) {
    case MapWinShadowState::None: return L"This map has no shadow file";
    case MapWinShadowState::Reading: return L"Reading the shadows\u2026";
    case MapWinShadowState::Failed: return L"The shadows could not be read";
    default: return L"The sun shadows of this map, as the game stores them. This is a trial.";
    }
}

bool mapwin_shadows_from_pref(std::optional<unsigned long> stored) { return !stored || *stored != 0; }

std::string read_shadow_map(Gw2Dat& dat, uint32_t file, cr::WorldShadowMap& out, const std::function<bool()>& stop) {
    try {
        const auto bytes = castlemist::world::read_file_bytes(dat, file);
        if (!bytes) return "file " + std::to_string(file) + " is not in the archive";
        const fmt::MapShadow shadow = fmt::read_map_shadow(bytes->data(), bytes->size());
        fmt::MapShadowDepths d = fmt::decode_map_shadow_depths(bytes->data(), bytes->size(), shadow, stop);
        if (!d.ok()) return d.error;
        out.width = d.width;
        out.height = d.height;
        out.depth = std::move(d.depth);
        std::copy_n(shadow.world_to_shadow, 16, out.world_to_shadow);
        return {};
    } catch (const std::exception& e) {
        return e.what();
    }
}

struct MapWinShadows::Shared {
    std::mutex m;
    bool done = false;
    double seconds = 0;
    std::shared_ptr<const cr::WorldShadowMap> map;   ///< null when done: it could not be read
};

MapWinShadows::MapWinShadows(uint64_t gen) : gen_(gen) {}
MapWinShadows::~MapWinShadows() = default;

void MapWinShadows::device_reset() {
    shared_.reset();   // a thread still reading keeps its own
    on_ = false;
    if (state_ != MapWinShadowState::None) state_ = MapWinShadowState::Unasked;
}

bool MapWinShadows::tick(cr::WorldView& view, bool on, const std::shared_ptr<const castlemist::world::WorldScene>& scene,
                         const std::shared_ptr<Gw2Dat>& dat) {
    if (!scene || !dat) return false;
    if (state_ == MapWinShadowState::Unasked && scene->environment.shadowFile == 0) state_ = MapWinShadowState::None;
    if (state_ == MapWinShadowState::None) return false;
    bool again = false;
    if (on != on_) {
        view.set_shadows(on);
        on_ = on;
        again = true;
    }
    if (on && state_ == MapWinShadowState::Unasked) {
        state_ = MapWinShadowState::Reading;
        shared_ = std::make_shared<Shared>();
        std::thread([s = shared_, gen = gen_, dat, file = scene->environment.shadowFile] {
            const MapWinLiveThread live;
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            const auto t0 = std::chrono::steady_clock::now();
            auto map = std::make_shared<cr::WorldShadowMap>();
            const std::string why = read_shadow_map(*dat, file, *map, [gen] { return mapwin_generation() != gen; });
            if (!why.empty() && mapwin_generation() == gen) std::fprintf(stderr, "[map] shadows: file %u: %s\n", file, why.c_str());
            std::lock_guard<std::mutex> lock(s->m);
            s->seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (why.empty()) s->map = std::move(map);
            s->done = true;
        }).detach();
    }
    if (state_ == MapWinShadowState::Reading && shared_) {
        const std::shared_ptr<Shared> s = shared_;
        std::lock_guard<std::mutex> lock(s->m);
        if (s->done) {
            seconds_ = s->seconds;
            if (s->map) view.set_shadow_map(std::move(s->map));
            else state_ = MapWinShadowState::Failed;
            shared_.reset();   // handed over once: another call would start the sending again
        }
    }
    if (on && state_ == MapWinShadowState::Reading && !shared_) {
        // On its way to the graphics card: a part goes with each frame that is drawn.
        again = true;
        const cr::WorldShadowState there = view.shadow_state();
        if (there == cr::WorldShadowState::Ready) state_ = MapWinShadowState::Ready;
        else if (there != cr::WorldShadowState::Sending) state_ = MapWinShadowState::Failed;
    }
    return again;
}

} // namespace castlemist::ui
