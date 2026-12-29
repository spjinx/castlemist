/// @file
/// @brief The Map window's sounds (detail/map_window_sounds.h).

#include "detail/map_window_sounds.h"

#include "detail/app_state.h"
#include "detail/map_window_loader.h"

#include <windows.h>

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "castlemist/db/index_db.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2_audio.hpp"
#include "castlemist/world/dat_read.h"

namespace castlemist::ui {

namespace cw = castlemist::world;
namespace snd = castlemist::snd;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

namespace {

/// A clip is cut here (about three minutes of stereo): the longest beds are shorter.
constexpr size_t kMaxClipSamples = size_t(1) << 24;
/// Decoded clips kept for the way back; past it those not wanted now go.
constexpr size_t kMaxCacheBytes = size_t(192) * 1024 * 1024;
/// The most clips one sound picks from (its likeliest).
constexpr size_t kMaxTakes = 4;

/// The content packs' sound objects, read once per archive and good for each of its maps.
struct PackCache {
    std::mutex m;
    uint64_t archive = 0;
    std::shared_ptr<const castlemist::cntc::PackSet> packs;
};
PackCache& pack_cache() {
    static PackCache c;
    return c;
}

std::vector<cw::MapSoundDef::File> takes_of(const cw::MapSoundDef& d) {
    std::vector<cw::MapSoundDef::File> f = d.files;
    if (f.size() > kMaxTakes) {
        std::stable_sort(f.begin(), f.end(), [](const auto& a, const auto& b) { return a.weight > b.weight; });
        f.resize(kMaxTakes);
    }
    return f;
}

} // namespace

struct MapWinSounds::Shared {
    uint64_t gen = 0;
    std::mutex m;
    std::condition_variable cv;
    bool closed = false;
    MapWinSoundState state = MapWinSoundState::Unasked;
    std::shared_ptr<const cw::MapSoundSet> set;
    std::map<uint32_t, std::shared_ptr<const snd::Pcm>> clips;   ///< by audio file; null: it does not decode
    std::vector<uint32_t> want;                                  ///< files the picked sounds need, nearest first

    bool stale() const { return mapwin_generation() != gen; }

    void run(std::shared_ptr<const cw::WorldScene> scene, std::shared_ptr<Gw2Dat> dat, std::vector<uint32_t> bases,
             uint64_t archive) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        auto stop = [this] { return stale(); };
        auto read = [&](uint32_t id) { return cw::read_file_bytes(*dat, id).value_or(std::vector<uint8_t>()); };
        auto found = std::make_shared<cw::MapSoundSet>();
        bool failed = true;
        try {
            std::shared_ptr<const castlemist::cntc::PackSet> packs;
            {
                // Held while reading: a second window that opens meanwhile waits for this one's packs.
                std::lock_guard<std::mutex> lock(pack_cache().m);
                if (pack_cache().packs && pack_cache().archive == archive) packs = pack_cache().packs;
                else {
                    const unsigned threads = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 6u);
                    auto got = std::make_shared<castlemist::cntc::PackSet>(cw::read_map_sound_packs(*dat, bases, threads, stop));
                    if (stale()) return;
                    pack_cache().packs = got;
                    pack_cache().archive = archive;
                    packs = got;
                }
            }
            cw::MapDef def;
            cw::read_map_content(*packs, *scene, def);
            if (const auto tpl = castlemist::tpl::get_or_auto_load())
                *found = cw::build_map_sound_set(*scene, def, read, *tpl, cw::kAudioSettingsScript, stop), failed = false;
            // No pack kept anything: none could be read.
            if (std::all_of(packs->packs.begin(), packs->packs.end(), [](const auto& p) { return p.content.empty(); })) failed = true;
        } catch (const std::exception& e) {
            std::fprintf(stderr, "[map] sounds: %s\n", e.what());
        }
        {
            std::lock_guard<std::mutex> lock(m);
            state = mapwin_sound_result(*found, failed);
            set = found;
        }
        if (found->empty()) return;
        // Then decode what the window asks for, until it closes.
        for (;;) {
            uint32_t next = 0;
            {
                std::unique_lock<std::mutex> lock(m);
                for (;;) {
                    if (closed || stale()) return;
                    const auto it = std::find_if(want.begin(), want.end(), [&](uint32_t f) { return !clips.count(f); });
                    if (it != want.end()) { next = *it; break; }
                    cv.wait_for(lock, milliseconds(250));
                }
                trim();
            }
            auto pcm = std::make_shared<snd::Pcm>();
            bool ok = false;
            try {
                const std::vector<uint8_t> bytes = read(next);
                for (const castlemist::audio::Clip& c : castlemist::audio::extract(bytes.data(), bytes.size()))
                    if (!c.data.empty() && c.codec != castlemist::audio::CODEC_UNKNOWN) {
                        ok = snd::decode(c.data.data(), c.data.size(), *pcm, kMaxClipSamples);
                        break;
                    }
            } catch (const std::exception&) {}   // silent then
            std::lock_guard<std::mutex> lock(m);
            clips[next] = ok ? pcm : nullptr;
        }
    }

    /// Drops clips nobody wants now once they are too many (under the lock). A voice still fading keeps its own.
    void trim() {
        size_t bytes = 0;
        for (const auto& [id, p] : clips) bytes += p ? p->samples.size() * sizeof(int16_t) : 0;
        for (auto it = clips.begin(); it != clips.end() && bytes > kMaxCacheBytes;) {
            if (!it->second || std::find(want.begin(), want.end(), it->first) != want.end()) { ++it; continue; }
            bytes -= it->second->samples.size() * sizeof(int16_t);
            it = clips.erase(it);
        }
    }
};

std::wstring mapwin_sound_tip(MapWinSoundState s) {
    switch (s) {
    case MapWinSoundState::None: return L"This map has no sounds of its own";
    case MapWinSoundState::Failed: return L"This map's sounds could not be read";
    case MapWinSoundState::NoIndex: return L"Sounds need the file list. Build it first (Data status)";
    default: return L"Play the sounds of the things near you, and the map's ambience";
    }
}

bool mapwin_sound_enabled(MapWinSoundState s) {
    return s != MapWinSoundState::None && s != MapWinSoundState::NoIndex && s != MapWinSoundState::Failed;
}

MapWinSoundState mapwin_sound_result(const cw::MapSoundSet& set, bool failed) {
    if (!set.empty()) return MapWinSoundState::Ready;
    return failed || set.unread > 0 ? MapWinSoundState::Failed : MapWinSoundState::None;
}

bool mapwin_sounds_from_pref(std::optional<unsigned long> stored) { return stored && *stored != 0; }

MapWinSounds::MapWinSounds(uint64_t gen, uint64_t archive) : shared_(std::make_shared<Shared>()), archive_(archive) {
    shared_->gen = gen;
}

MapWinSounds::~MapWinSounds() {
    player_.stop();
    std::lock_guard<std::mutex> lock(shared_->m);
    shared_->closed = true;
    shared_->cv.notify_all();
}

void MapWinSounds::read(std::shared_ptr<const cw::WorldScene> scene, std::shared_ptr<Gw2Dat> dat) {
    if (started_ || !scene || !dat) return;
    const auto now = Clock::now();
    if (lastAsk_ != Clock::time_point{} && now - lastAsk_ < std::chrono::seconds(2)) return;
    lastAsk_ = now;
    std::vector<uint32_t> bases;
    if (g_app && g_app->index_loaded) bases = castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000);
    std::lock_guard<std::mutex> lock(shared_->m);
    if (bases.empty()) {
        shared_->state = MapWinSoundState::NoIndex;
        return;
    }
    started_ = true;
    scene_ = scene;
    shared_->state = MapWinSoundState::Reading;
    std::thread([s = shared_, scene, dat, bases = std::move(bases), archive = archive_] {
        const MapWinLiveThread live;
        s->run(scene, dat, bases, archive);
    }).detach();
}

void MapWinSounds::set_on(bool on) {
    if (on == on_) return;
    on_ = on;
    lastPick_ = {};
    near_.clear();
    heard_ = 0;
    if (on) player_.start();
    else player_.stop();
}

MapWinSoundState MapWinSounds::state() const {
    std::lock_guard<std::mutex> lock(shared_->m);
    return shared_->state;
}

void MapWinSounds::tick(const MapWinEar& ear) {
    if (!on_) return;
    const auto now = Clock::now();
    if (now - lastPick_ < milliseconds(100)) return;
    lastPick_ = now;
    std::shared_ptr<const cw::MapSoundSet> set;
    {
        std::lock_guard<std::mutex> lock(shared_->m);
        set = shared_->set;
    }
    if (!set) return;
    std::vector<cw::HeardSpot> spots;
    std::vector<uint32_t> beds;
    if (!ear.hidden) {
        spots = cw::pick_heard_spots(*set, ear.pos, ear.right, near_);
        // Up is -Z: below the water plane is a larger z.
        const bool below = scene_->water.hasPlane && ear.pos[2] > scene_->water.planeZ;
        beds = cw::pick_heard_beds(*set, ear.night, below);
    }
    near_.clear();
    for (const cw::HeardSpot& h : spots) near_.push_back(h.spot);
    std::sort(near_.begin(), near_.end());

    std::vector<snd::LoopVoice> voices;
    std::vector<uint32_t> want;
    {
        std::lock_guard<std::mutex> lock(shared_->m);
        auto add = [&](uint64_t key, uint32_t sound, float gain, float pan, bool flat) {
            const cw::MapSoundDef& d = set->sounds[sound];
            snd::LoopVoice v;
            bool all = true;
            for (const cw::MapSoundDef::File& f : takes_of(d)) {
                want.push_back(f.fileId);
                const auto it = shared_->clips.find(f.fileId);
                if (it == shared_->clips.end()) all = false;
                else if (it->second) v.takes.push_back({it->second, f.volume, f.weight});
            }
            if (!all || v.takes.empty()) return;   // still decoding (it fades in once it is there), or silent
            v.key = key;
            v.loop = d.loop;
            v.waitMin = d.waitMin;
            v.waitMax = d.waitMax;
            v.pitchMin = d.pitchMin;
            v.pitchMax = d.pitchMax;
            v.gain = gain;
            v.pan = pan;
            v.flat = flat;
            voices.push_back(std::move(v));
        };
        for (const uint32_t b : beds) {
            const cw::MapSoundDef& d = set->sounds[set->beds[b].sound];
            // A bed is everywhere; a call now and then comes from one side of it.
            const float side = d.loop ? 0.0f : static_cast<float>(b * 37 % 21) / 10.0f - 1.0f;
            add((uint64_t(1) << 32) | b, set->beds[b].sound, d.volume, side, d.loop);
        }
        for (const cw::HeardSpot& h : spots) add(h.spot, set->spots[h.spot].sound, h.gain, h.pan, false);
        shared_->want = std::move(want);
        shared_->cv.notify_all();
    }
    heard_ = voices.size();
    player_.set(std::move(voices));
}

std::wstring MapWinSounds::status() const {
    if (!on_) return {};
    switch (state()) {
    case MapWinSoundState::Unasked:
    case MapWinSoundState::Reading: return L"reading sounds...";
    case MapWinSoundState::NoIndex:
    case MapWinSoundState::Failed:
    case MapWinSoundState::None: return {};
    default: break;
    }
    if (player_.state() == snd::LoopPlayer::State::NoDevice) return L"no sound device";
    return heard_ == 0 ? std::wstring(L"no sound near") : std::to_wstring(heard_) + (heard_ == 1 ? L" sound" : L" sounds");
}

} // namespace castlemist::ui
