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
#include "castlemist/ui/shell_audio.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/frame.h"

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
/// A sound that is left behind is gone after so many metres, however long its own fade is.
constexpr float kFadeMetres = 30.0f;
/// ... and so many seconds after the window is hidden.
constexpr float kHiddenFade = 0.3f;
/// A loop that waited in silence and names no time comes in over so many seconds.
constexpr float kWokeFade = 0.5f;
/// Behind so much, a sound stops.
constexpr float kAllDull = 0.99f;
/// The switched decorations whose single sounds are followed: the last ones.
constexpr size_t kMaxPieces = 3;

/// The content packs' sound objects and sound areas, read once per archive and good for each of its maps.
struct SoundPacks {
    castlemist::cntc::PackSet packs;
    cw::SoundAreaTable areas;
};
struct PackCache {
    std::mutex m;
    uint64_t archive = 0;
    std::shared_ptr<const SoundPacks> packs;
};
PackCache& pack_cache() {
    static PackCache c;
    return c;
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
    std::vector<uint32_t> want;                                  ///< files that sound now or are due soon, nearest first

    bool stale() const { return mapwin_generation() != gen; }

    void run(std::shared_ptr<const cw::WorldScene> scene, std::shared_ptr<Gw2Dat> dat, std::vector<uint32_t> bases,
             uint64_t archive) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        auto stop = [this] { return stale(); };
        auto read = [&](uint32_t id) { return cw::read_file_bytes(*dat, id).value_or(std::vector<uint8_t>()); };
        auto found = std::make_shared<cw::MapSoundSet>();
        bool failed = true;
        try {
            std::shared_ptr<const SoundPacks> got;
            {
                // Held while reading: a second window that opens meanwhile waits for this one's packs.
                std::lock_guard<std::mutex> lock(pack_cache().m);
                if (pack_cache().packs && pack_cache().archive == archive) got = pack_cache().packs;
                else {
                    const unsigned threads = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 6u);
                    auto fresh = std::make_shared<SoundPacks>();
                    fresh->packs = cw::read_map_sound_packs(*dat, bases, threads, stop, &fresh->areas);
                    if (stale()) return;
                    pack_cache().packs = fresh;
                    pack_cache().archive = archive;
                    got = fresh;
                }
            }
            const castlemist::cntc::PackSet& packs = got->packs;
            cw::MapDef def;
            cw::read_map_content(packs, *scene, def);
            if (const auto tpl = castlemist::tpl::get_or_auto_load())
                *found = cw::build_map_sound_set(*scene, def, read, *tpl, cw::kAudioSettingsScript, stop,
                                                 cw::sound_areas_of(got->areas, packs, scene->mapFileId)), failed = false;
            // No pack kept anything: none could be read.
            if (std::all_of(packs.packs.begin(), packs.packs.end(), [](const auto& p) { return p.content.empty(); })) failed = true;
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

std::wstring mapwin_echo_tip(bool sounds) {
    if (!sounds) return L"Turn on Sounds first";
    return L"The sounds echo as in the place you are in. It comes near the game's echo and is not the same";
}

std::wstring mapwin_walls_tip(bool sounds) {
    if (!sounds) return L"Turn on Sounds first";
    return L"Sounds behind a wall are dull, and those on the other side of the water";
}

bool mapwin_walls_from_pref(std::optional<unsigned long> stored) { return !stored || *stored != 0; }

std::wstring mapwin_echo_status(const std::string& room, const std::optional<castlemist::audio::ReverbNumbers>& echo) {
    if (!echo) return {};
    if (!room.empty()) return L", echo: " + std::wstring(room.begin(), room.end());
    if (echo->decayTime < 0.25f) return L", no echo here";
    wchar_t b[48];
    std::swprintf(b, std::size(b), L", echo rings %.1f s", static_cast<double>(echo->decayTime));
    return b;
}

std::wstring mapwin_area_status(const cw::SoundArea& a) {
    return L", area " + (a.name.empty() ? std::to_wstring(a.dataId) : std::wstring(a.name.begin(), a.name.end()));
}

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
    water_.set(scene->water);
    path_ = dat->file_info.file_path;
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
    choice_.reset();
    walls_.clear();
    areas_.reset();
    areaText_.clear();
    heard_ = 0;
    if (on) player_.start();
    else player_.stop();
    if (!on && !pieces_.empty()) {
        pieces_.clear();
        snd::stop_voices();
    }
}

float mapwin_piece_gain(float metres) {
    if (!(metres > cw::kDefaultSoundMin)) return metres >= 0 ? 1.0f : 0.0f;
    return std::max(0.0f, 1.0f - (metres - cw::kDefaultSoundMin) / (cw::kDefaultSoundMax - cw::kDefaultSoundMin));
}

float mapwin_longest_fade(float metres, float seconds) {
    return metres > 0 && seconds > 0 ? kFadeMetres * seconds / metres : 3600.0f;
}

/// In the sea or a pool, and not in a dry room below its height. A map that has only the plane goes by that: up is -Z.
bool MapWinSounds::under_water(const float p[3]) const {
    return water_.empty() ? scene_->water.hasPlane && p[2] > scene_->water.planeZ : water_.contains(p);
}

/// What a switched piece plays once, as its clips pass it. Its loops are the map's voices (MapSoundSet::pieces).
void MapWinSounds::hear_pieces(const MapWinEar& ear, const std::vector<MapWinSwitched>& switched) {
    const size_t n = std::min(switched.size(), kMaxPieces);
    std::erase_if(pieces_, [&](const auto& p) {
        return std::none_of(switched.begin(), switched.begin() + static_cast<std::ptrdiff_t>(n), [&](const MapWinSwitched& s) { return s.prop == p.first; });
    });
    for (size_t i = 0; i < n && scene_; ++i) {
        const MapWinSwitched& s = switched[i];
        if (s.prop >= scene_->props.size() || !scene_->props[s.prop].sound) continue;
        const cw::PropInstance& p = scene_->props[s.prop];
        std::unique_ptr<ModelSounds>& sounds = pieces_[s.prop];
        if (!sounds) {
            ModelSounds::Env env;
            env.open = [path = path_] { return shell::audio_dat_source(path); };
            env.tpl = castlemist::tpl::get_or_auto_load();
            env.play = [](snd::Pcm&& pcm) { snd::play_voice(std::move(pcm)); };
            env.piece = p.scale;
            sounds = std::make_unique<ModelSounds>(std::move(env), p.sound, std::vector<uint64_t>());
        }
        const float units = std::hypot(p.world[12] - ear.pos[0], p.world[13] - ear.pos[1], p.world[14] - ear.pos[2]);
        sounds->set_volume(ear.hidden ? 0.0f : mapwin_piece_gain(units * static_cast<float>(cw::kMetresPerMapUnit)));
        sounds->follow_token(s.clip, s.seconds, s.duration, s.clip != 0, 1.0f);
    }
}

void MapWinSounds::set_shown(const cw::MapShown& shown) {
    shown_ = shown;
    all_.reset();
    lastPick_ = {};
}

void MapWinSounds::set_echo(bool on, std::shared_ptr<const cw::CollisionIndex> place) {
    if (place != place_) scan_.reset();
    place_ = std::move(place);
    if (on == echoOn_) return;
    echoOn_ = on;
    scan_.reset();
    echoText_.clear();
    if (!on) player_.set_reverb(std::nullopt);
}

void MapWinSounds::set_walls(bool on) {
    if (on == wallsOn_) return;
    wallsOn_ = on;
    walls_.clear();
}

// ---- walls -------------------------------------------------------------------

struct MapWinWalls::Impl {
    mutable std::mutex m;           ///< what is asked and answered
    std::mutex place;               ///< held while rays are cast
    std::condition_variable cv;
    std::optional<Ask> next;
    std::map<uint64_t, float> dull;
    uint64_t epoch = 0;             ///< clear() moves it on
    bool quit = false;
    std::thread thread;

    void run() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        std::optional<cw::SoundWalls> walls;
        std::shared_ptr<const cw::WorldScene> of;
        uint64_t mine = 0;
        for (;;) {
            Ask a;
            {
                std::unique_lock<std::mutex> lock(m);
                cv.wait(lock, [&] { return quit || next; });
                if (quit) return;
                a = std::move(*next);
                next.reset();
                if (mine != epoch) walls.reset(), mine = epoch;
            }
            if (!walls || of != a.scene) walls.emplace(cw::PropHulls(*a.scene)), of = a.scene;
            {
                std::lock_guard<std::mutex> lock(place);
                walls->step(a.place.get(), a.set->indoors, a.water, a.ear, a.targets, cw::kWallMs);
            }
            std::lock_guard<std::mutex> lock(m);
            if (mine == epoch) dull = walls->dull();
        }
    }
};

MapWinWalls::MapWinWalls() = default;

MapWinWalls::~MapWinWalls() {
    if (!impl_) return;
    {
        std::lock_guard<std::mutex> lock(impl_->m);
        impl_->quit = true;
    }
    impl_->cv.notify_all();
    if (impl_->thread.joinable()) impl_->thread.join();
}

void MapWinWalls::ask(Ask ask) {
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
        impl_->thread = std::thread([i = impl_.get()] { i->run(); });
    }
    {
        std::lock_guard<std::mutex> lock(impl_->m);
        impl_->next = std::move(ask);
    }
    impl_->cv.notify_all();
}

std::map<uint64_t, float> MapWinWalls::dull() const {
    if (!impl_) return {};
    std::lock_guard<std::mutex> lock(impl_->m);
    return impl_->dull;
}

void MapWinWalls::clear() {
    if (!impl_) return;
    std::lock_guard<std::mutex> lock(impl_->m);
    ++impl_->epoch;
    impl_->next.reset();
    impl_->dull.clear();
}

std::unique_lock<std::mutex> MapWinWalls::hold() {
    return impl_ ? std::unique_lock<std::mutex>(impl_->place) : std::unique_lock<std::mutex>();
}

// ---- what is heard -----------------------------------------------------------

std::vector<MapWinVoice> mapwin_voices(const cw::MapSoundSet& set, const std::vector<cw::HeardSpot>& spots, const std::vector<cw::HeardSpot>& sources,
                                       const std::vector<cw::HeardBed>& beds, const std::vector<cw::HeardBed>& areaBeds, float hour) {
    std::vector<MapWinVoice> out;
    out.reserve(spots.size() + sources.size() + beds.size() + areaBeds.size());
    const auto add_bed = [&](uint64_t list, const cw::HeardBed& b, uint32_t sound) {
        MapWinVoice v{(list << 32) | b.bed, sound};
        v.flat = set.sounds[sound].loop;
        v.at.gain = b.gain;
        const cw::MapSoundMoment here{0, 0, hour, 1};
        v.at.dull = std::clamp(set.sounds[sound].dull.at(here), 0.0f, 0.99f);
        v.at.thin = std::clamp(set.sounds[sound].thin.at(here), 0.0f, 0.99f);
        // A bed is everywhere; a call now and then comes from one side of it.
        if (!v.flat) v.at.pan = static_cast<float>(b.bed * 37 % 21) / 10.0f - 1.0f;
        out.push_back(v);
    };
    for (const cw::HeardBed& b : beds) add_bed(1, b, set.beds[b.bed].sound);
    for (const cw::HeardBed& b : areaBeds) add_bed(2, b, set.areaBeds[b.bed].bed.sound);
    for (const cw::HeardSpot& h : spots) {
        const cw::MapSoundSpot& s = set.spots[h.spot];
        out.push_back({h.joined ? (uint64_t(4) << 32) | s.sound : h.spot, s.sound, s.prop, false, h});
    }
    for (const cw::HeardSpot& h : sources) out.push_back({(uint64_t(3) << 32) | h.spot, set.sources[h.spot].sound, UINT32_MAX, false, h});
    return out;
}

snd::LoopVoice mapwin_loop_voice(const cw::MapSoundSet& set, const MapWinVoice& from, float dull, bool woke) {
    const cw::MapSoundDef& d = set.sounds[from.sound];
    snd::LoopVoice v;
    v.key = from.key;
    v.loop = d.loop;
    v.waitMin = d.waitMin;
    v.waitMax = d.waitMax;
    v.waitFromStart = d.waitFromStart;
    v.order = d.order;
    v.pitchMin = d.pitchMin;
    v.pitchMax = d.pitchMax;
    v.pitchBias = d.pitchBias;
    v.volumeMin = d.volumeLeast;
    v.volumeBias = d.volumeBias;
    v.fadeIn = woke && d.fadeIn <= 0 ? kWokeFade : d.fadeIn;
    v.fadeOut = d.fadeOut;
    v.waterGain = d.waterGain;
    v.waterDull = d.waterDull;
    v.gain = from.at.gain;
    v.pan = from.at.pan;
    v.flat = from.flat;
    v.around = from.at.around;
    v.dull = snd::join_filters(from.at.dull, dull);
    v.thin = from.at.thin;
    v.group = d.kind;
    v.groupMost = static_cast<uint32_t>(set.kinds[d.kind].most);
    v.send = cw::map_sound_echo(d, from.at.metres);
    return v;
}

/// An area or a bed whose script turns on a named echo gives that one; else the rays find what the place is like.
void MapWinSounds::hear_echo(const cw::MapSoundSet& set, const MapWinEar& ear, const std::vector<cw::HeardBed>& beds) {
    if (!echoOn_ || ear.hidden) return;
    std::optional<castlemist::audio::ReverbNumbers> echo;
    std::string room;
    const int area = areas_.room(set);
    if (const int r = area >= 0 ? area : cw::heard_room(set, beds); r >= 0) {
        echo = set.rooms[static_cast<size_t>(r)].numbers;
        room = set.rooms[static_cast<size_t>(r)].title;
    } else if (place_ && !set.rooms.empty()) {
        if (!scan_) scan_.emplace(set.surfaces, set.ground);
        // Once around takes two ticks at first, eight after that.
        scan_->step(*place_, ear.pos, scan_->whole() ? cw::kEchoRays / 8 : cw::kEchoRays / 2);
        echo = scan_->numbers();
    }
    echoText_ = mapwin_echo_status(room, echo);
    player_.set_reverb(echo);
}

MapWinSoundState MapWinSounds::state() const {
    std::lock_guard<std::mutex> lock(shared_->m);
    return shared_->state;
}

void MapWinSounds::tick(const MapWinEar& ear, const std::vector<MapWinSwitched>& switched) {
    if (!on_) return;
    hear_pieces(ear, switched);
    const auto now = Clock::now();
    if (now - lastPick_ < milliseconds(100)) return;
    const float seconds = lastPick_ == Clock::time_point{} ? 0.0f : std::chrono::duration<float>(now - lastPick_).count();
    lastPick_ = now;
    std::shared_ptr<const cw::MapSoundSet> set;
    {
        std::lock_guard<std::mutex> lock(shared_->m);
        set = shared_->set;
    }
    if (!set) return;
    if (shown_) {
        if (all_ != set) {
            there_ = std::make_shared<const cw::MapSoundSet>(cw::shown_sounds(*set, *shown_));
            all_ = set;
        }
        set = there_;
    }
    std::vector<cw::HeardSpot> spots, sources;
    std::vector<cw::HeardBed> beds, areaBeds;
    const float metres = std::hypot(ear.pos[0] - last_[0], ear.pos[1] - last_[1], ear.pos[2] - last_[2]) * static_cast<float>(cw::kMetresPerMapUnit);
    std::copy_n(ear.pos, 3, last_);
    const float longest = ear.hidden ? kHiddenFade : mapwin_longest_fade(metres, seconds);
    const bool below = under_water(ear.pos);
    player_.set_under_water(below, below ? set->waterIn : set->waterOut);
    const float hour = ear.night ? cw::kSoundNightHour : cw::kSoundDayHour;
    if (!ear.hidden) {
        std::map<uint32_t, uint64_t> states;
        for (const MapWinSwitched& s : switched) states[s.prop] = s.state;
        spots = cw::hear_spots(*set, ear.pos, ear.right, ear.ahead, hour, states);
        beds = cw::pick_heard_beds(*set, hour, below);
        // The area the camera is in: its own background sound, in place of the map's where it covers it.
        sources = cw::hear_sources(*set, ear.pos, ear.right, ear.ahead, hour, below);
        areas_.step(*set, ear.pos, below, seconds);
        areaBeds = areas_.beds(*set, hour);
        for (cw::HeardBed& b : beds) b.gain *= areas_.map();
        std::erase_if(beds, [](const cw::HeardBed& b) { return !(b.gain > 0.001f); });
        areaText_ = areas_.in() >= 0 ? mapwin_area_status(set->areas[static_cast<size_t>(areas_.in())]) : std::wstring();
    }
    // Which of them play, and what stands before those.
    const std::map<uint64_t, float> dull = wallsOn_ ? walls_.dull() : std::map<uint64_t, float>();
    const auto dull_of = [&](uint64_t key) { const auto it = dull.find(key); return it != dull.end() ? it->second : 0.0f; };
    std::vector<MapWinVoice> audible = mapwin_voices(*set, spots, sources, beds, areaBeds, hour);
    std::vector<cw::WallTarget> targets;
    const auto look_for = [&](const MapWinVoice& v) {
        const uint64_t list = v.key >> 32;
        if (v.flat || list == 1 || list == 2) return;   // a bed is everywhere
        targets.push_back({v.key, {v.at.pos[0], v.at.pos[1], v.at.pos[2]}, v.prop, !set->sounds[v.sound].passesWalls});
    };
    std::erase_if(audible, [&](const MapWinVoice& v) {
        if (dull_of(v.key) <= kAllDull) return false;
        look_for(v);   // it is looked for all the same, or it would come back at once
        return true;
    });
    std::vector<cw::SoundAsk> asks;
    for (const MapWinVoice& v : audible) asks.push_back({v.key, v.sound, v.at.gain});
    choice_.step(*set, asks, seconds);
    std::erase_if(audible, [&](const MapWinVoice& v) { return !choice_.plays(v.key); });
    if (wallsOn_ && !ear.hidden) {
        MapWinWalls::Ask ask{scene_, set, place_, &water_};
        std::copy_n(ear.pos, 3, ask.ear);
        for (const MapWinVoice& v : audible) look_for(v);
        ask.targets = std::move(targets);
        walls_.ask(std::move(ask));
    }

    std::vector<snd::LoopVoice> voices;
    // Only the files that sound or are due: a bird has a dozen, and one of them now and then.
    std::vector<uint32_t> want;
    const std::vector<uint32_t> needs = player_.needs();
    {
        std::lock_guard<std::mutex> lock(shared_->m);
        for (const MapWinVoice& n : audible) {
            snd::LoopVoice v = mapwin_loop_voice(*set, n, dull_of(n.key), choice_.woke(n.key));
            for (const cw::MapSoundDef::File& f : set->sounds[n.sound].files) {
                if (std::find(needs.begin(), needs.end(), f.fileId) != needs.end() && std::find(want.begin(), want.end(), f.fileId) == want.end())
                    want.push_back(f.fileId);
                const auto it = shared_->clips.find(f.fileId);
                if (it == shared_->clips.end()) v.takes.push_back({nullptr, f.volume, f.weight, f.fileId});   // the player asks for it in time
                else if (it->second) v.takes.push_back({it->second, f.volume, f.weight, f.fileId});           // else it does not decode
            }
            if (!v.takes.empty()) voices.push_back(std::move(v));
        }
        shared_->want = std::move(want);
        shared_->cv.notify_all();
    }
    heard_ = voices.size();
    hear_echo(*set, ear, beds);
    player_.set(std::move(voices), longest);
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
    if (heard_ == 0) return L"no sound near" + areaText_;
    return std::to_wstring(heard_) + (heard_ == 1 ? L" sound" : L" sounds") + areaText_ + echoText_;
}

} // namespace castlemist::ui
