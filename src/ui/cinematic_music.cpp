/// @file
/// @brief A cutscene's music (castlemist/ui/cinematic_music.h).
#include "castlemist/ui/cinematic_music.h"

#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/movie_subtitles.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/media/sound_deck.h"
#include "castlemist/native/gw2_audio.hpp"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/map_sound_set.h"
#include "castlemist/world/script_start.h"

#include "detail/cinematic_scene.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <thread>

namespace castlemist::ui::shell {

namespace ex = castlemist::extract;
namespace snd = castlemist::snd;
namespace cw = castlemist::world;

namespace {
/// Flags of a music list: one file again and again without a gap, and one play alone.
constexpr uint32_t kListLoops = 1, kListOnce = 4;
constexpr float kPauseFade = 0.15f;   // seconds
constexpr float kCutFor = 0.25f;      // seconds after a jump; the player looks for news every 20 ms
constexpr double kSlip = 0.3;         // seconds a film may be off its own run before the music is set right
constexpr double kRestAfter = 12.0;   // seconds of silence before the sound device is let go

float held(float v, float most, float otherwise) { return std::isfinite(v) ? std::clamp(v, 0.0f, most) : otherwise; }
} // namespace

float line_duck(float& duck, bool speaking, float seconds) {
    duck = std::clamp(duck + seconds / (speaking ? kLineDuckIn : -kLineDuckOut), 0.0f, 1.0f);
    return std::pow(10.0f, duck * kLineDuckDb / 20.0f);
}

std::optional<snd::LoopVoice> CinematicScore::voice_at(double time, float gain, uint32_t run) const {
    const auto length = [&](size_t i) { return pieces[i].pcm ? pieces[i].pcm->seconds() : 0.0; };
    const int cue = ex::cinematic_music_at(cues, time, [&](size_t i) {
        return i < pieces.size() && pieces[i].once && length(i) > 0 && time - cues[i].at - pieces[i].first >= length(i);
    });
    if (cue < 0 || static_cast<size_t>(cue) >= pieces.size()) return std::nullopt;
    const Piece& p = pieces[static_cast<size_t>(cue)];
    const double all = length(static_cast<size_t>(cue));
    double at = time - cues[static_cast<size_t>(cue)].at - p.first;
    if (!(all > 0) || at < 0) return std::nullopt;
    uint32_t round = 0;
    snd::LoopVoice v;
    if (p.loops) {
        v.loop = true;
        at = std::fmod(at, all);
    } else {
        v.loop = false;
        v.once = true;
        if (!p.once) {
            round = static_cast<uint32_t>(at / (all + p.between));
            at -= round * (all + p.between);
            if (at >= all) return std::nullopt;
        }
    }
    v.key = (uint64_t{run} << 32) | (uint64_t{static_cast<uint32_t>(cue) & 0xFFFF} << 16) | (round & 0xFFFF);
    v.takes = {{p.pcm, 1, 1, 0}};
    v.begin = static_cast<float>(at);
    v.flat = true;
    v.gain = p.volume * gain;
    v.fadeIn = p.fade_in;
    v.fadeOut = p.fade_out;
    return v;
}

struct CinematicMusic::Shared {
    std::mutex m;
    std::shared_ptr<const CinematicScore> score;
    std::atomic<bool> closed{false};

    void run(std::shared_ptr<const ex::CinematicView> view, int sequence, const std::string& dat_path) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        try {
            Gw2Dat dat;
            load_dat_file(dat, dat_path);
            const auto tpl = castlemist::tpl::get_or_auto_load();
            if (!tpl || closed) return;
            const auto read = [&](uint32_t id) { return cw::read_file_bytes(dat, id).value_or(std::vector<uint8_t>()); };
            std::map<uint32_t, ex::SoundRunSet> scripts;
            auto score = std::make_shared<CinematicScore>();
            score->cues = ex::cinematic_music(*view, sequence, [&](uint32_t id) -> const ex::SoundRunSet* {
                const auto [it, fresh] = scripts.try_emplace(id);
                if (fresh) it->second = cw::read_script_programs(read(id), read, *tpl);
                return &it->second;
            });
            if (std::none_of(score->cues.begin(), score->cues.end(), [](const auto& c) { return c.list != 0; })) return;
            const auto lists = castlemist::model::Extractor(read(cw::kAudioSettingsScript), *tpl).parseAudioSettings().playlists;
            std::map<std::pair<uint64_t, int>, CinematicScore::Piece> read_once;
            std::minstd_rand random(static_cast<uint32_t>(GetTickCount()));
            const auto load = [&](CinematicScore::Piece& p, const auto& files, int mode) {
                std::vector<double> weights;
                for (const auto& f : files) weights.push_back(f.weight);
                const int pick = snd::SoundDeck().next(weights, mode, random);
                const std::vector<uint8_t> bytes = read(files[static_cast<size_t>(std::max(pick, 0))].fileId);
                for (const auto& clip : castlemist::audio::extract(bytes.data(), bytes.size())) {
                    if (clip.data.empty() || clip.codec == castlemist::audio::CODEC_UNKNOWN) continue;
                    auto pcm = std::make_shared<snd::Pcm>();
                    if (snd::decode(clip.data.data(), clip.data.size(), *pcm)) p.pcm = std::move(pcm);
                    break;
                }
            };
            for (const ex::CinematicMusicCue& c : score->cues) {
                const auto [it, fresh] = read_once.try_emplace(c.sound < 0 ? std::pair{c.list, -1} : std::pair{uint64_t{c.script}, c.sound});
                if (c.sound >= 0) {
                    if (fresh && !closed) {
                        const ex::SoundScriptView script = ex::read_sound_script(read(c.script), *tpl);
                        if (static_cast<size_t>(c.sound) < script.sounds.size() && !script.sounds[static_cast<size_t>(c.sound)].files.empty()) {
                            const ex::ScriptSound& s = script.sounds[static_cast<size_t>(c.sound)];
                            CinematicScore::Piece& p = it->second;
                            const float own = s.volume.type == 1 ? (s.volume.lo + s.volume.hi) / 2 : s.volume.type == 0 ? s.volume.value : 1.0f;
                            p.volume = held(own * script.volume * c.volume, 1, 1);
                            p.fade_in = held(s.fadeIn, 60, 0);
                            p.fade_out = held(s.fadeOut, 60, 0);
                            p.loops = s.loopMode == 1;
                            p.once = !p.loops;
                            load(p, s.files, s.fileIterateMode);
                        }
                    }
                    score->pieces.push_back(it->second);
                    continue;
                }
                const auto list = std::find_if(lists.begin(), lists.end(), [&](const auto& l) { return c.list && l.name == c.list; });
                if (fresh && list != lists.end() && !list->files.empty() && !closed) {
                    CinematicScore::Piece& p = it->second;
                    p.volume = held(list->volume, 1, 1);
                    p.fade_in = held(list->fadeIn, 60, 0);
                    p.fade_out = held(list->fadeOut, 60, 0);
                    p.first = held((list->initialSilence[0] + list->initialSilence[1]) * 0.5f, 600, 0);
                    p.between = held((list->intervalSilence[0] + list->intervalSilence[1]) * 0.5f, 600, 0);
                    p.once = (list->flags & kListOnce) != 0;
                    p.loops = !p.once && ((list->flags & kListLoops) || p.between <= 0);
                    load(p, list->files, list->iterateMode);
                }
                score->pieces.push_back(it->second);
            }
            std::lock_guard<std::mutex> lock(m);
            this->score = std::move(score);
        } catch (const std::exception& e) {   // it stays without music
            std::fprintf(stderr, "[cinematic] music: %s\n", e.what());
        }
    }
};

CinematicMusic::CinematicMusic() = default;
CinematicMusic::~CinematicMusic() { close(); }

void CinematicMusic::open(std::shared_ptr<const ex::CinematicView> view, int sequence, const std::string& dat_path) {
    close();
    if (!view || dat_path.empty() || sequence < 0 || static_cast<size_t>(sequence) >= view->sequence.size()) return;
    const auto& groups = view->sequence[static_cast<size_t>(sequence)].trackGroup;
    if (std::none_of(groups.begin(), groups.end(), [](const auto& g) { return g.kind == ex::CinematicGroupKind::Audio; })) return;
    shared_ = std::make_shared<Shared>();
    std::thread([s = shared_, view = std::move(view), sequence, dat_path] {
        const CinematicLive live;
        s->run(view, sequence, dat_path);
    }).detach();
}

void CinematicMusic::close() {
    if (shared_) shared_->closed = true;
    shared_.reset();
    player_.stop();
    on_ = sounds_ = false;
    duck_ = cut_ = 0;
    ++run_;
}

void CinematicMusic::give(std::shared_ptr<const CinematicScore> score) {
    close();
    shared_ = std::make_shared<Shared>();
    shared_->score = std::move(score);
}

void CinematicMusic::tell(std::vector<snd::LoopVoice> voices, float longest) {
    if (heard) heard(voices, longest);
    player_.set(std::move(voices), longest);
}

void CinematicMusic::jumped() {
    ++run_;
    cut_ = kCutFor;
}

void CinematicMusic::follow(double time, bool speaking, float seconds, float volume) {
    if (!shared_) return;
    std::shared_ptr<const CinematicScore> score;
    {
        std::lock_guard<std::mutex> lock(shared_->m);
        score = shared_->score;
    }
    if (!score) return;
    const float gain = line_duck(duck_, speaking, seconds) * std::clamp(volume, 0.0f, 1.0f);
    const float longest = cut_ > 0 ? kPauseFade : 3600.0f;
    cut_ = std::max(0.0f, cut_ - seconds);
    std::vector<snd::LoopVoice> voices;
    if (auto v = score->voice_at(time, gain, run_)) voices.push_back(std::move(*v));
    if (voices.empty() && !on_) return;
    if (!voices.empty() && !sounds_ && volume > 0) {
        sounds_ = true;
        snd::clip_starts();
    }
    if (!on_) player_.start(), on_ = true;
    tell(std::move(voices), longest);
}

void CinematicMusic::pause(bool ended) {
    ++run_;
    sounds_ = false;
    cut_ = kCutFor;   // for when it goes on: that starts anew
    if (on_) tell({}, ended ? 3600.0f : kPauseFade);
}

void CinematicMusic::rest() {
    if (sounds_ || !on_) return;
    player_.stop();
    on_ = false;
}

// ------------------------------------------------------------------- films --

bool FilmScene::speaking(double time) const {
    return std::any_of(lines.begin(), lines.end(), [&](const auto& l) { return l.first <= time && time < l.second; });
}

FilmScene film_scene(const ex::CinematicView& view, const std::vector<uint32_t>& files, int sequence) {
    FilmScene out;
    for (const ex::MovieUse& use : ex::movie_uses(view, files)) {
        if (sequence >= 0 && use.sequence != sequence) continue;
        out.sequence = use.sequence;
        out.from = use.from;
        for (const ex::MovieCue& c : ex::movie_cues(view, use.sequence)) out.lines.emplace_back(c.from, c.to);
        break;
    }
    return out;
}

void FilmMusic::open(std::shared_ptr<const ex::CinematicView> view, const std::vector<uint32_t>& files, int sequence, const std::string& dat_path) {
    close();
    if (!view || !view->ok) return;
    scene_ = film_scene(*view, files, sequence);
    music_.open(std::move(view), scene_.sequence, dat_path);
}

void FilmMusic::close() {
    music_.close();
    scene_ = {};
    played_ = false;
    rest_at_ = -1;
}

void FilmMusic::step(const Now& now, double clock) {
    if (!now.playing) {
        if (std::exchange(played_, false)) {
            music_.pause(now.ended);
            rest_at_ = clock + kRestAfter;
        } else if (rest_at_ >= 0 && clock >= rest_at_) {
            music_.rest();
            rest_at_ = -1;
        }
        return;
    }
    const double at = scene_.from + now.at;
    if (!played_) ahead_ = at - clock;
    else if (std::abs(at - clock - ahead_) > kSlip) {   // a seek, the next round of a loop, or the film hung
        music_.jumped();
        ahead_ = at - clock;
    }
    static const float mix = std::pow(10.0f, kFilmMusicDb / 20.0f);
    music_.follow(at, scene_.speaking(at), played_ ? static_cast<float>(std::clamp(clock - last_, 0.0, 0.25)) : 0.0f, now.volume * mix);
    played_ = true;
    last_ = clock;
}

} // namespace castlemist::ui::shell
