/// @file
/// @brief The sounds of a model's clips (castlemist/ui/model_sounds.h).

#include "castlemist/ui/model_sounds.h"

#include "detail/app_state.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <utility>

#include "castlemist/format/struct_template.h"
#include "castlemist/media/audio_tune.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"

namespace castlemist::ui {

namespace ex = castlemist::extract;
namespace snd = castlemist::snd;

namespace {
constexpr size_t kMaxFilesPerClip = 64;
constexpr double kMaxSeconds = 20.0;        // of one sound: a clip's sound, not its music
constexpr float kLongestStep = 0.25f;       // seconds between two frames; more is a jump
} // namespace

std::vector<std::vector<ClipCue>> clip_cues(const std::vector<uint64_t>& clipTokens, const SoundScripts& scripts) {
    std::vector<std::vector<ClipCue>> out(clipTokens.size());
    const auto name_of = [&](const ClipCue& c) {
        return scripts[static_cast<size_t>(c.script)]->sounds[static_cast<size_t>(c.sound)].name;
    };
    for (size_t s = 0; s < scripts.size(); ++s)
        for (const ex::ScriptTrigger& t : scripts[s]->triggers) {
            if (t.name == 0) continue;
            for (const ex::ScriptMarker& m : t.markers) {
                if (!std::isfinite(m.time) || m.time < 0.0f || m.cue == 0) continue;
                ClipCue c{m.time, static_cast<int>(s), m.sound};
                for (size_t k = 0; c.sound < 0 && k < scripts.size(); ++k) {
                    const auto& sounds = scripts[k]->sounds;
                    const auto it = std::find_if(sounds.begin(), sounds.end(), [&](const auto& x) { return x.name == m.cue; });
                    if (it == sounds.end()) continue;
                    c.script = static_cast<int>(k);
                    c.sound = static_cast<int>(it - sounds.begin());
                }
                if (c.sound < 0) continue;
                for (size_t clip = 0; clip < clipTokens.size(); ++clip) {
                    if (clipTokens[clip] != t.name) continue;
                    const bool twice = std::any_of(out[clip].begin(), out[clip].end(), [&](const ClipCue& o) {
                        return o.time == c.time && name_of(o) == name_of(c);
                    });
                    if (!twice) out[clip].push_back(c);
                }
            }
        }
    for (auto& cues : out)
        std::stable_sort(cues.begin(), cues.end(), [](const ClipCue& a, const ClipCue& b) { return a.time < b.time; });
    return out;
}

std::vector<int> cues_passed(const std::vector<ClipCue>& cues, float from, float to, float duration, float longest) {
    std::vector<int> out;
    const auto add = [&](float after, float until) {
        for (size_t i = 0; i < cues.size(); ++i)
            if (cues[i].time > after && cues[i].time <= until) out.push_back(static_cast<int>(i));
    };
    if (from < 0.0f) {
        if (to <= longest) add(-1.0f, to);
    } else if (to >= from) {
        if (to - from <= longest) add(from, to);
    } else if (duration > 0.0f && duration - from + to <= longest) {   // round the end
        add(from, duration);
        add(-1.0f, to);
    }
    return out;
}

ModelSounds::ModelSounds(Env env, uint32_t script, std::vector<uint64_t> clipTokens)
    : env_(std::move(env)), script_(script), tokens_(std::move(clipTokens)), worker_([this] { work(); }) {}

ModelSounds::~ModelSounds() {
    {
        const std::lock_guard<std::mutex> lock(m_);
        quit_ = true;
    }
    cv_.notify_all();
    worker_.join();
    if (sounding_ && env_.stop) env_.stop();
}

ModelSounds::State ModelSounds::state() const {
    const std::lock_guard<std::mutex> lock(m_);
    return state_;
}

size_t ModelSounds::cues(int clip) const {
    const std::lock_guard<std::mutex> lock(m_);
    return clip >= 0 && static_cast<size_t>(clip) < cues_.size() ? cues_[static_cast<size_t>(clip)].size() : 0;
}

bool ModelSounds::clip_ready(int clip) const {
    const std::lock_guard<std::mutex> lock(m_);
    return clip >= 0 && static_cast<size_t>(clip) < clips_.size() && clips_[static_cast<size_t>(clip)].ready;
}

void ModelSounds::work() {
    try {
        read_script();
    } catch (const std::exception&) {
        const std::lock_guard<std::mutex> lock(m_);
        state_ = State::NoScript;
    }
    for (;;) {
        int clip = -1;
        {
            std::unique_lock<std::mutex> lock(m_);
            cv_.wait(lock, [this] { return quit_ || !asked_.empty(); });
            if (quit_) return;
            clip = asked_.back();   // the clip on show now, before those left behind
            asked_.pop_back();
        }
        try {
            read_clip(clip);
        } catch (const std::exception&) {
            // Out of memory on a file: the clip plays what was read.
        }
        const std::lock_guard<std::mutex> lock(m_);
        clips_[static_cast<size_t>(clip)].ready = true;
    }
}

void ModelSounds::read_script() {
    const auto done = [this](State s) {
        const std::lock_guard<std::mutex> lock(m_);
        state_ = s;
    };
    if (!env_.open || !env_.tpl || !(source_ = env_.open())) return done(State::NoScript);
    const auto read = [this](uint32_t file) { return quit_ ? std::vector<uint8_t>() : source_->read_file(file); };
    const std::vector<uint8_t> bytes = read(script_);
    auto own = std::make_shared<ex::SoundScriptView>(ex::read_sound_script(bytes, *env_.tpl));
    if (!own->ok) return done(State::NoScript);
    SoundScripts scripts{own};
    for (ex::SharedSoundScript& s : ex::read_shared_scripts(*own, bytes, read, *env_.tpl))
        scripts.push_back(std::make_shared<ex::SoundScriptView>(std::move(s.view)));
    std::vector<std::vector<ClipCue>> cues = clip_cues(tokens_, scripts);
    const std::lock_guard<std::mutex> lock(m_);
    scripts_ = std::move(scripts);
    clips_.assign(cues.size(), {});
    cues_ = std::move(cues);
    state_ = State::Ready;
}

void ModelSounds::read_clip(int clip) {
    std::vector<uint32_t> files;
    {
        const std::lock_guard<std::mutex> lock(m_);
        for (const ClipCue& c : cues_[static_cast<size_t>(clip)])
            for (const ex::ScriptFile& f : scripts_[static_cast<size_t>(c.script)]->sounds[static_cast<size_t>(c.sound)].files)
                if (f.fileId && !files_.count(f.fileId) && std::find(files.begin(), files.end(), f.fileId) == files.end())
                    files.push_back(f.fileId);
    }
    if (files.size() > kMaxFilesPerClip) files.resize(kMaxFilesPerClip);
    for (const uint32_t file : files) {
        if (quit_) return;
        std::shared_ptr<snd::Pcm> pcm;
        std::vector<uint8_t> audio;
        const std::vector<uint8_t> bytes = source_->read_file(file);
        if (!bytes.empty() && ex::read_sound_file(bytes.data(), bytes.size(), &audio).found) {
            pcm = std::make_shared<snd::Pcm>();
            // Stereo at 48 kHz is the most the game stores; a longer sound is cut.
            if (!snd::decode(audio.data(), audio.size(), *pcm, static_cast<size_t>(kMaxSeconds * 48000 * 2))) pcm.reset();
        }
        const std::lock_guard<std::mutex> lock(m_);
        files_[file] = std::move(pcm);
    }
}

void ModelSounds::follow(int clip, float time, float duration, bool playing, float speed) {
    if (!playing || clip != clip_) {
        if (sounding_ && env_.stop) env_.stop();
        sounding_ = false;
        // Paused, the playhead stays where it is; a clip just picked begins.
        last_ = !playing && clip == clip_ ? time : -1.0f;
        clip_ = clip;
    }
    std::vector<ClipCue> passed;
    {
        const std::lock_guard<std::mutex> lock(m_);
        if (clip < 0 || static_cast<size_t>(clip) >= cues_.size()) {
            if (playing) last_ = time;
            return;
        }
        Clip& c = clips_[static_cast<size_t>(clip)];
        const std::vector<ClipCue>& cues = cues_[static_cast<size_t>(clip)];
        if (!c.asked && !cues.empty()) {
            c.asked = true;
            asked_.push_back(clip);
            cv_.notify_all();
        }
        if (!playing) return;
        if (c.ready)
            for (const int i : cues_passed(cues, last_, time, duration, kLongestStep * std::max(1.0f, speed)))
                passed.push_back(cues[static_cast<size_t>(i)]);
    }
    last_ = time;
    for (const ClipCue& c : passed) fire(c);
}

void ModelSounds::fire(const ClipCue& cue) {
    snd::Pcm pcm;
    {
        const std::lock_guard<std::mutex> lock(m_);
        const ex::SoundScriptView& script = *scripts_[static_cast<size_t>(cue.script)];
        const ex::ScriptSound& sound = script.sounds[static_cast<size_t>(cue.sound)];
        // One of its files by weight, of those that read. With several languages, the ones for
        // every language or English.
        std::vector<const ex::ScriptFile*> files;
        std::vector<double> weights;
        for (const bool any : {false, true}) {
            for (const ex::ScriptFile& f : sound.files) {
                const auto it = files_.find(f.fileId);
                if (it == files_.end() || !it->second) continue;
                if (!any && f.language != 0 && f.languageLabel.rfind("en", 0) != 0) continue;
                files.push_back(&f);
                weights.push_back(std::isfinite(f.weight) && f.weight > 0.0f ? f.weight : 1e-3);
            }
            if (!files.empty()) break;
        }
        if (files.empty()) return;
        const ex::ScriptFile& file = *files[std::discrete_distribution<size_t>(weights.begin(), weights.end())(random_)];
        pcm = *files_[file.fileId];
        shell::AudioTuning tuning = shell::sound_tuning(script, cue.sound);
        // A random range is drawn anew for each play, as the script asks.
        const auto draw = [&](const ex::ScriptParam& p, float middle) {
            if (p.type != 1 || !std::isfinite(p.lo) || !std::isfinite(p.hi) || !(p.hi > p.lo) || !(p.lo > 0.0f)) return middle;
            return std::uniform_real_distribution<float>(p.lo, p.hi)(random_);
        };
        tuning.volume = draw(sound.volume, tuning.volume);
        tuning.pitch = draw(sound.pitch, tuning.pitch);
        if (tuning.pitch != 1.0f && !snd::resample_pitch(pcm, tuning.pitch)) return;
        snd::apply_fades(pcm, tuning.fadeIn, 0.0);
        snd::apply_gain(pcm, shell::tune_file_gain(script, cue.sound, file.fileId, tuning.volume) * volume_);
    }
    ++played_;
    sounding_ = true;
    if (env_.play) env_.play(std::move(pcm));
}

// ---- the model on show --------------------------------------------------------

namespace {

struct Shown {
    bool on = false;
    int volume = 50;
    std::weak_ptr<const ModelPreview> model;
    std::unique_ptr<ModelSounds> sounds;
};
Shown g_sounds;

std::shared_ptr<const ModelPreview> sound_model() {
    if (!g_app || !g_app->has_loaded_entry || castlemist::render::scene_shown()) return nullptr;
    const ExtractedEntry& e = g_app->current_entry();
    if (e.kind != PreviewKind::Model || !e.model || !e.model->soundScript || e.model->animClips.empty()) return nullptr;
    return e.model;
}

bool playing_now() {
    return g_app->bgfx_view_active ? castlemist::gw2bgfxview::is_playing() : castlemist::render::is_playing();
}

} // namespace

void stop_model_sounds() {
    g_sounds.sounds.reset();
    g_sounds.model.reset();
}

bool model_sounds_need_the_clock() {
    return g_sounds.on && g_sounds.sounds && playing_now() && sound_model() == g_sounds.model.lock() &&
           (g_sounds.sounds->state() == ModelSounds::State::Reading ||
            g_sounds.sounds->cues(castlemist::render::current_animation()) > 0);
}

void follow_model_sounds() {
    if (!g_sounds.on) return;
    const std::shared_ptr<const ModelPreview> model = sound_model();
    if (!model) return stop_model_sounds();
    if (!g_sounds.sounds || g_sounds.model.lock() != model) {
        stop_model_sounds();
        ModelSounds::Env env;
        env.open = [path = g_app->data_gw2.file_info.file_path] { return shell::audio_dat_source(path); };
        env.tpl = castlemist::tpl::get_or_auto_load();
        env.play = [](snd::Pcm&& pcm) { snd::play_voice(std::move(pcm)); };
        env.stop = [] { snd::stop_voices(); };
        g_sounds.sounds = std::make_unique<ModelSounds>(std::move(env), model->soundScript, model->animClipTokens);
        g_sounds.model = model;
    }
    namespace r = castlemist::render;
    namespace gv = castlemist::gw2bgfxview;
    const bool game = g_app->bgfx_view_active;
    const int clip = r::current_animation();
    g_sounds.sounds->set_volume(static_cast<float>(g_sounds.volume) / 100.0f);
    g_sounds.sounds->follow(clip, game ? gv::anim_time() : r::anim_time(), clip >= 0 ? r::animation_duration(clip) : 0.0f,
                            playing_now(), game ? gv::playback_speed() : r::playback_speed());
}

namespace shell {

ModelSoundState model_sound_state() {
    ModelSoundState s;
    s.available = sound_model() != nullptr;
    s.on = g_sounds.on;
    s.volume = g_sounds.volume;
    if (!s.available || !s.on || !g_sounds.sounds) return s;
    const int clip = castlemist::render::current_animation();
    const ModelSounds& m = *g_sounds.sounds;
    if (m.state() == ModelSounds::State::Reading) s.note = "Reading the sounds";
    else if (m.state() == ModelSounds::State::NoScript) s.note = "Could not read the sounds";
    else if (clip < 0) s.note = "Pick a clip";
    else if (const size_t n = m.cues(clip); n == 0) s.note = "No sounds in this clip";
    else s.note = std::to_string(n) + (n == 1 ? " sound in this clip" : " sounds in this clip");
    return s;
}

void set_model_sounds(bool on) {
    g_sounds.on = on;
    if (!on) stop_model_sounds();
    else sync_anim_timer();
}

void set_model_sound_volume(int volume) { g_sounds.volume = std::clamp(volume, 0, 100); }

} // namespace shell
} // namespace castlemist::ui
