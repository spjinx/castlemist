/// @file
/// @brief The sounds of a model's clips (castlemist/ui/model_sounds.h).

#include "castlemist/ui/model_sounds.h"

#include "detail/app_state.h"
#include "detail/decoration_list.h"
#include "detail/sound_voice.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <functional>
#include <iterator>
#include <optional>
#include <random>
#include <utility>

#include "castlemist/extract/creature_steps.h"
#include "castlemist/extract/trail.h"
#include "castlemist/extract/worn_live.h"
#include "castlemist/extract/weapon_sound.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/ripper/move_pad.h"
#include "castlemist/ripper/move_state.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/skill_sounds.h"
#include "castlemist/ui/sound_programs.h"

namespace castlemist::ui {

namespace ex = castlemist::extract;
namespace snd = castlemist::snd;

namespace {
constexpr size_t kMaxFilesPerClip = 160;
constexpr size_t kMaxBytesPerClip = size_t{48} << 20;
constexpr size_t kMaxBytes = size_t{256} << 20;   // of all clips; above it the reading begins anew
constexpr float kMaxRunSeconds = 10.0f;     // how long after its cue a handler may still start a sound
constexpr float kLongestStep = 0.25f;       // seconds between two frames; more is a jump
constexpr float kFirstStep = 2.0f;          // the same for a decoration's clip whose sounds were still being read
constexpr double kLongestLoop = 180.0;      // seconds of a decoration's lasting sound (some are music)
constexpr uint32_t kTries = 8;              // runs of a clip's handlers, to know which sounds may come
constexpr float kWeaponDrawn = 0.2f;        // seconds from drawing a weapon to having it in the hand: about its own clip's length
constexpr uint32_t kSeedStep = 2654435761u; // the runs' dice: small seeds all begin alike

using Marks = std::vector<ClipMark>;
using Settings = std::vector<ex::SoundRunSetting>;

// The sound a cue without a handler names: the marker's own, else the first script's that has it.
ClipCue plain_cue(const SoundScripts& scripts, const ClipMark& m) {
    ClipCue c{m.time, m.script, m.sound};
    for (size_t k = 0; c.sound < 0 && k < scripts.size(); ++k) {
        const auto& sounds = scripts[k]->sounds;
        const auto it = std::find_if(sounds.begin(), sounds.end(), [&](const auto& x) { return x.name == m.cue; });
        if (it == sounds.end()) continue;
        c.script = static_cast<int>(k);
        c.sound = static_cast<int>(it - sounds.begin());
    }
    return c;
}

// What the markers start, by time after the clip's begin; a sound two of them start at once is there once.
// @p steps: the settings of the steps that are ours.
std::vector<std::pair<float, ex::SoundRunPlay>> plays_of(const Marks& marks, const SoundScripts& scripts, const ex::SoundRunSet* programs,
                                                         const Settings& settings, const std::function<uint32_t()>& seed,
                                                         const Settings* steps = nullptr) {
    std::vector<std::pair<float, ex::SoundRunPlay>> out;
    const auto add = [&](float at, const ex::SoundRunPlay& p) {
        if (std::none_of(out.begin(), out.end(), [&](const auto& o) { return o.first == at && o.second.name == p.name; })) out.emplace_back(at, p);
    };
    ex::SoundRunOptions start;
    start.maxSeconds = kMaxRunSeconds;
    for (const ClipMark& m : marks) {
        if (programs) {
            start.script = m.script;
            start.seed = seed();   // another draw for each marker
            start.properties = m.step && steps ? *steps : settings;
            const ex::SoundRunResult run = ex::run_sound_cue(*programs, m.cue, start);
            for (ex::SoundRunPlay p : run.plays) {
                if (m.step) p.volumeDb -= ex::kStepsQuieter;
                if (p.sound >= 0) add(m.time + p.delay, p);
            }
            if (run.found) continue;
        }
        const ClipCue c = plain_cue(scripts, m);
        if (c.sound < 0 || m.step) continue;
        ex::SoundRunPlay p;
        p.script = c.script;
        p.sound = c.sound;
        p.name = scripts[static_cast<size_t>(c.script)]->sounds[static_cast<size_t>(c.sound)].name;
        add(m.time, p);
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return out;
}

std::function<uint32_t()> dice(uint32_t first) {
    return [n = first]() mutable { return n += kSeedStep; };
}

// The indexes of @p items with a time the playhead passed (cues_passed()).
template <class T>
std::vector<int> passed_of(const std::vector<T>& items, float from, float to, float duration, float longest) {
    std::vector<int> out;
    const auto add = [&](float after, float until) {
        for (size_t i = 0; i < items.size(); ++i)
            if (items[i].time > after && items[i].time <= until) out.push_back(static_cast<int>(i));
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
} // namespace

std::unordered_map<uint64_t, std::vector<ClipMark>> clip_marks(const SoundScripts& scripts, size_t triggers) {
    std::unordered_map<uint64_t, std::vector<ClipMark>> out;
    if (triggers == 0 || triggers > scripts.size()) triggers = scripts.size();
    for (size_t s = 0; s < triggers; ++s)
        for (const ex::ScriptTrigger& t : scripts[s]->triggers) {
            if (t.name == 0) continue;
            std::vector<ClipMark>& marks = out[t.name];
            for (const ex::ScriptMarker& m : t.markers) {
                if (!std::isfinite(m.time) || m.time < 0.0f || m.cue == 0) continue;
                if (std::none_of(marks.begin(), marks.end(), [&](const ClipMark& o) { return o.time == m.time && o.cue == m.cue; }))
                    marks.push_back({m.time, static_cast<int>(s), m.cue, m.sound});
            }
        }
    for (auto& [token, marks] : out)
        std::stable_sort(marks.begin(), marks.end(), [](const ClipMark& a, const ClipMark& b) { return a.time < b.time; });
    return out;
}

std::vector<std::vector<ClipCue>> clip_cues(const std::vector<uint64_t>& clipTokens, const SoundScripts& scripts,
                                            const ex::SoundRunSet* programs, size_t triggers, const Settings& settings) {
    std::vector<std::vector<ClipCue>> out(clipTokens.size());
    const auto marks = clip_marks(scripts, triggers);
    const Settings all = programs ? ex::merge_sound_settings(ex::sound_run_defaults(*programs), settings) : settings;
    const auto seed = dice(1);
    for (size_t clip = 0; clip < clipTokens.size(); ++clip) {
        const auto it = clipTokens[clip] ? marks.find(clipTokens[clip]) : marks.end();
        if (it == marks.end()) continue;
        for (const auto& [at, p] : plays_of(it->second, scripts, programs, all, seed))
            out[clip].push_back({at, p.script, p.sound, p.volumeDb, p.pitch});
    }
    return out;
}

std::vector<int> cues_passed(const std::vector<ClipCue>& cues, float from, float to, float duration, float longest) {
    return passed_of(cues, from, to, duration, longest);
}

SoundWearer sound_wearer(const std::string& composite_race) {
    SoundWearer who;
    for (const ex::CharacterBody& b : ex::character_bodies()) {
        std::string name = std::string(b.race) + b.sex;
        if (name.size() == composite_race.size() &&
            std::equal(name.begin(), name.end(), composite_race.begin(), [](char a, char c) { return a == (c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c); }))
            who.body = &b;
    }
    return who;
}

std::string weapon_word_of_skin(uint32_t skin) {
    namespace cmap = castlemist::cmap;
    const auto it = skin ? cmap::skin_facts().find(skin) : cmap::skin_facts().end();
    return it == cmap::skin_facts().end() || it->second.type != cmap::SkinFacts::kWeapon ? std::string() : ex::weapon_sound_word(it->second.part);
}

std::string weapon_word_of_model(uint32_t file) {
    if (!file) return {};
    for (const castlemist::cmap::ContentRef& r : castlemist::cmap::users_of(file))
        if (r.type == castlemist::cmap::CONTENT_TYPE_SKIN)
            if (std::string word = weapon_word_of_skin(r.id); !word.empty()) return word;
    return {};
}

uint32_t weapon_sound_of_model(uint32_t file) {
    const castlemist::cmap::ModelSound s = castlemist::cmap::sound_of_model(file);
    return s.content_type == castlemist::cmap::CONTENT_TYPE_SKIN ? s.script : 0;
}

// ---- the sounds of one model --------------------------------------------------

ModelSounds::ModelSounds(Env env, uint32_t script, std::vector<uint64_t> clipTokens, SoundWearer who, std::string ground)
    : env_(std::move(env)), script_(script), body_(who.body), tokens_(std::move(clipTokens)), picker_(std::random_device{}()), who_(std::move(who)),
      ground_(std::move(ground)), asked_(env_.gear ? std::vector<uint64_t>{kGearCues} : std::vector<uint64_t>{}), worker_([this] { work(); }) {}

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

size_t ModelSounds::cues_of(uint64_t token) const {
    const std::lock_guard<std::mutex> lock(m_);
    if (const auto it = counts_.find(token); it != counts_.end()) return it->second;
    const auto it = marks_.find(token);
    return it == marks_.end() ? 0 : it->second.size();
}

size_t ModelSounds::cues(int clip) const {
    return clip >= 0 && static_cast<size_t>(clip) < tokens_.size() ? cues_of(tokens_[static_cast<size_t>(clip)]) : 0;
}

bool ModelSounds::clip_ready_of(uint64_t token) const {
    const std::lock_guard<std::mutex> lock(m_);
    const auto it = clips_.find(token);
    return it != clips_.end() && it->second.read == change_;
}

bool ModelSounds::clip_ready(int clip) const {
    return clip >= 0 && static_cast<size_t>(clip) < tokens_.size() && clip_ready_of(tokens_[static_cast<size_t>(clip)]);
}

bool ModelSounds::silent_feet() const {
    const std::lock_guard<std::mutex> lock(m_);
    return state_ == State::Ready && !own_steps_;
}

ex::CharacterFeet ModelSounds::feet() const {
    const std::lock_guard<std::mutex> lock(m_);
    return feet_;
}

void ModelSounds::set_ground(const std::string& word) {
    const std::lock_guard<std::mutex> lock(m_);
    if (word == ground_) return;
    ground_ = word;
    ++change_;
}

void ModelSounds::set_wearer(const SoundWearer& who) {
    const std::lock_guard<std::mutex> lock(m_);
    if (who == who_) return;
    who_ = who;
    wearer_asked_ = true;
    cv_.notify_all();
}

ModelSounds::Settings ModelSounds::settings() const {
    Settings own;
    if (body_) own = ex::character_sound_settings(*body_, feet_, who_.mainHand, who_.offHand);
    if (body_ || ground_ != "drt") own.push_back({"terraintype", ground_, 0.0f});   // dirt is in base_
    return ex::merge_sound_settings(base_, own);
}

void ModelSounds::work() {
    bool ok = false;
    try {
        ok = read_script();
        if (ok && body_) {
            SoundWearer who;
            {
                const std::lock_guard<std::mutex> lock(m_);
                who = who_;
                wearer_asked_ = false;
            }
            const ex::CharacterFeet feet = read_feet(who);
            const std::lock_guard<std::mutex> lock(m_);
            feet_ = feet;
        }
    } catch (const std::exception&) {
        ok = false;
    }
    {
        const std::lock_guard<std::mutex> lock(m_);
        state_ = ok ? State::Ready : State::NoScript;
    }
    if (!ok) return;
    for (;;) {
        uint64_t clip = 0;
        bool dress = false;
        SoundWearer who;
        std::vector<uint32_t> files;
        {
            std::unique_lock<std::mutex> lock(m_);
            cv_.wait(lock, [this] { return quit_ || wearer_asked_ || !asked_files_.empty() || !asked_.empty(); });
            if (quit_) return;
            if (wearer_asked_) {
                dress = true;
                who = who_;
                wearer_asked_ = false;
            } else if (!asked_files_.empty()) {
                files.swap(asked_files_);
            } else {
                clip = asked_.back();   // the clip on show now, before those left behind
                asked_.pop_back();
            }
        }
        try {
            if (dress) {
                const ex::CharacterFeet feet = read_feet(who);
                const std::lock_guard<std::mutex> lock(m_);
                feet_ = feet;
                ++change_;
            } else if (clip) {
                read_clip(clip);
            } else {
                read_files(files);
            }
        } catch (const std::exception&) {
            // Out of memory on a file: the clip plays what was read.
        }
    }
}

ex::CharacterFeet ModelSounds::read_feet(const SoundWearer& who) {
    const auto words = [this](uint32_t file) {
        return file && !quit_ ? ex::read_model_words(source_->read_file(file)) : std::vector<ex::ModelWord>();
    };
    return ex::character_feet(body_ ? body_->race : "", words(who.chest), words(who.legs), words(who.boots));
}

bool ModelSounds::read_script() {
    if (!env_.open || !env_.tpl || !(source_ = env_.open())) return false;
    const auto read = [this](uint32_t file) { return quit_ ? std::vector<uint8_t>() : source_->read_file(file); };
    const uint32_t first = script_ || !env_.steps ? script_ : ex::kStepScript;
    const std::vector<uint8_t> bytes = read(first);
    auto own = std::make_shared<ex::SoundScriptView>(ex::read_sound_script(bytes, *env_.tpl));
    if (!own->ok) return false;
    SoundScripts scripts{own};
    // The shared scripts, whose triggers count too, then the others its handlers can reach.
    std::vector<std::pair<uint32_t, const ex::SoundScriptView*>> others;
    size_t withTriggers = 1;
    for (const bool all : {false, true}) {
        for (ex::SharedSoundScript& s : ex::read_shared_scripts(*own, bytes, read, *env_.tpl, all)) {
            if (std::any_of(others.begin(), others.end(), [&](const auto& o) { return o.first == s.from.fileId; })) continue;
            const auto view = std::make_shared<ex::SoundScriptView>(std::move(s.view));
            scripts.push_back(view);
            others.emplace_back(s.from.fileId, view.get());
        }
        if (!all) withTriggers = scripts.size();
    }
    auto marks = clip_marks(scripts, withTriggers);
    // Steps of ours only when not one marker of its own is a step.
    const bool own_steps = std::any_of(marks.begin(), marks.end(), [](const auto& clip) {
        return std::any_of(clip.second.begin(), clip.second.end(), [](const ClipMark& m) { return ex::is_step_word(ex::script_token_label(m.cue)); });
    });
    int steps = -1;
    if (env_.steps && !own_steps) {
        for (size_t i = 0; i < others.size() && steps < 0; ++i)
            if (others[i].first == ex::kStepScript) steps = static_cast<int>(i) + 1;
        if (steps < 0 && first == ex::kStepScript) steps = 0;
        if (steps < 0) {
            const auto view = std::make_shared<ex::SoundScriptView>(ex::read_sound_script(read(ex::kStepScript), *env_.tpl));
            if (view->ok) {
                steps = static_cast<int>(scripts.size());
                scripts.push_back(view);
                others.emplace_back(ex::kStepScript, view.get());
            }
        }
    }
    auto programs = std::make_shared<const ex::SoundRunSet>(ex::sound_run_set(*own, others));
    // In the game a weapon that is drawn or put away also sends its script a cue of its own.
    if (env_.gear)
        for (const char* state : ex::kWeaponStates) {
            const uint64_t cue = castlemist::model::tokenizeBoneName(std::string("on") + state);
            if (std::none_of(scripts.begin(), scripts.end(), [&](const auto& s) {
                    return std::any_of(s->handlers.begin(), s->handlers.end(), [&](const ex::ScriptHandler& h) { return h.name == cue; });
                }))
                continue;
            for (char letter = 'a'; letter <= 'f'; ++letter)
                for (const char* part : {"", "04"}) {   // the whole clip, or the first of its three parts
                    Marks& at = marks[castlemist::model::tokenizeBoneName(std::string(state) + letter + part)];
                    if (std::none_of(at.begin(), at.end(), [&](const ClipMark& m) { return m.cue == cue; })) at.insert(at.begin(), {0.0f, 0, cue, -1});
                }
        }
    const std::lock_guard<std::mutex> lock(m_);
    base_ = ex::sound_run_defaults(*programs);
    if (env_.piece) {
        base_ = ex::merge_sound_settings(base_, ex::sound_run_piece(*programs, *env_.piece));
        piece_ = castlemist::world::piece_sounds(*own, *programs, *env_.piece);
    }
    scripts_ = std::move(scripts);
    programs_ = std::move(programs);
    marks_ = std::move(marks);
    own_steps_ = own_steps;
    step_script_ = steps;
    place_foot_downs();
    return true;
}

void ModelSounds::add_foot_downs(const std::unordered_map<uint64_t, std::vector<float>>& downs) {
    const std::lock_guard<std::mutex> lock(m_);
    if (!env_.steps) return;
    for (const auto& [clip, times] : downs) downs_.try_emplace(clip, times);
    if (state_ == State::Ready) place_foot_downs();
}

void ModelSounds::place_foot_downs() {
    if (step_script_ >= 0)
        for (const auto& [clip, times] : downs_) {
            Marks& at = marks_[clip];
            if (std::any_of(at.begin(), at.end(), [](const ClipMark& m) { return m.step; })) continue;
            for (const float t : ex::step_times(times))
                at.push_back({t, step_script_, castlemist::model::tokenizeBoneName(ex::step_cue(0.0f)), -1, true});
            std::stable_sort(at.begin(), at.end(), [](const ClipMark& a, const ClipMark& b) { return a.time < b.time; });
        }
    downs_.clear();
}

ModelSounds::Settings ModelSounds::step_settings(const Settings& with) const {
    return env_.steps ? ex::merge_sound_settings(with, {{"sizetype", ex::step_weight(*env_.steps), 0.0f}}) : with;
}

// What the skin's script does when the weapon goes to the hand and stays there, or goes away: the markers of its
// own clips and the cues the game sends.
std::vector<ClipMark> ModelSounds::weapon_marks(bool draw) const {
    Marks out;
    const auto state = [&](const char* name, float at) {
        for (const char* part : {"a", "a04", "a08"}) {
            const auto it = marks_.find(castlemist::model::tokenizeBoneName(std::string(name) + part));
            if (it == marks_.end()) continue;
            for (ClipMark m : it->second) {
                m.time += at;
                if (std::none_of(out.begin(), out.end(), [&](const ClipMark& o) { return o.cue == m.cue && o.time >= at; })) out.push_back(m);
            }
        }
    };
    state(ex::kWeaponStates[draw ? 0 : 2], 0.0f);
    state(ex::kWeaponStates[draw ? 1 : 3], out.empty() ? 0.0f : kWeaponDrawn);
    return out;
}

void ModelSounds::draw_weapon(bool draw) {
    Marks marks;
    Settings with;
    {
        const std::lock_guard<std::mutex> lock(m_);
        if (state_ != State::Ready) return;
        marks = weapon_marks(draw);
        with = settings();
    }
    if (!draw && sounding_) {   // what it hums in the hand ends
        if (env_.stop) env_.stop();
        until_.clear();
        sounding_ = false;
    }
    for (const auto& [after, play] : plays_of(marks, scripts_, programs_.get(), with, [this] { return picker_.seed(); })) fire(play, after);
}

// Which sounds may come is a matter of dice and of the speed, so the handlers run a few times.
void ModelSounds::read_clip(uint64_t token) {
    Settings with;
    Marks marks;
    unsigned change = 0;
    {
        const std::lock_guard<std::mutex> lock(m_);
        with = settings();
        change = change_;
        if (token == kAirCues)
            for (const char* cue : {"onjump", "onfall", "onland"}) marks.push_back({0.0f, 0, castlemist::model::tokenizeBoneName(cue), -1});
        else if (token == kGearCues)
            for (const bool draw : {true, false}) std::ranges::copy(weapon_marks(draw), std::back_inserter(marks));
        else if (const auto it = marks_.find(token); it != marks_.end())
            marks = it->second;
        if (bytes_ > kMaxBytes) {
            files_.clear();
            long_files_.clear();
            clips_.clear();
            bytes_ = 0;
        }
    }
    std::vector<uint32_t> files;
    size_t count = 0;
    for (uint32_t i = 0; i < kTries && !quit_; ++i) {
        Settings now = with;
        if (body_) {
            const float speed = i < 5 ? 1.0f : i < 7 ? 0.0f : 0.5f;
            now = ex::merge_sound_settings(now, {{"speed", "", speed}, {"smoothspeed", "", speed}});
        }
        if (token == kAirCues) now = ex::merge_sound_settings(now, {{"falltime", "", static_cast<float>(i) * 0.36f}});
        for (ClipMark& m : marks)
            if (m.step) m.cue = castlemist::model::tokenizeBoneName(ex::step_cue(i % 2 ? 1.0f : 0.0f));   // either may come
        const Settings steps = step_settings(now);
        auto plays = plays_of(marks, scripts_, programs_.get(), now, dice(i), &steps);
        std::erase_if(plays, [&](const auto& p) { return lasts(token, p.second); });
        if (i == 0) count = plays.size() + (env_.piece ? piece_.of(token).size() : 0);
        for (const auto& [at, p] : plays)
            for (const ex::ScriptFile& f : scripts_[static_cast<size_t>(p.script)]->sounds[static_cast<size_t>(p.sound)].files)
                if (f.fileId && std::find(files.begin(), files.end(), f.fileId) == files.end()) files.push_back(f.fileId);
    }
    if (files.size() > kMaxFilesPerClip) files.resize(kMaxFilesPerClip);
    {
        const std::lock_guard<std::mutex> lock(m_);
        counts_[token] = count;
    }
    read_files(files);
    const std::lock_guard<std::mutex> lock(m_);
    Clip& c = clips_[token];
    c.asked = std::max(c.asked, change);
    c.read = change;
}

void ModelSounds::read_files(const std::vector<uint32_t>& files) {
    size_t bytes = 0;
    for (const uint32_t file : files) {
        if (quit_) return;
        bool whole = false;
        {
            const std::lock_guard<std::mutex> lock(m_);
            whole = long_files_.count(file) != 0;
            if (files_.count(file) || (!whole && bytes > kMaxBytesPerClip)) continue;
        }
        auto pcm = whole ? read_voice_file(*source_, file, kLongestLoop) : read_voice_file(*source_, file);
        const size_t size = pcm ? pcm->samples.size() * sizeof(int16_t) : 0;
        bytes += size;
        const std::lock_guard<std::mutex> lock(m_);
        bytes_ += size;
        files_[file] = std::move(pcm);
    }
}

bool ModelSounds::lasts(uint64_t clip, const ex::SoundRunPlay& play) const {
    if (!env_.piece || play.script != 0 || play.sound < 0) return false;
    const auto& of = piece_.of(clip);
    return std::any_of(of.begin(), of.end(), [&](const auto& p) { return p.sound == static_cast<size_t>(play.sound); });
}

bool ModelSounds::lasting_ready(const std::vector<uint32_t>& needs) const {
    const std::lock_guard<std::mutex> lock(m_);
    if (state_ != State::Ready) return state_ == State::NoScript;
    return std::all_of(needs.begin(), needs.end(), [&](uint32_t file) { return files_.count(file) != 0; });
}

size_t ModelSounds::lasting_count(uint64_t clip) const {
    const std::lock_guard<std::mutex> lock(m_);
    return state_ == State::Ready && env_.piece ? piece_.of(clip).size() : 0;
}

std::vector<snd::LoopVoice> ModelSounds::lasting(uint64_t clip, const std::vector<uint32_t>& needs) {
    std::vector<snd::LoopVoice> out;
    const std::lock_guard<std::mutex> lock(m_);
    if (state_ != State::Ready || !env_.piece) return out;
    const ex::SoundScriptView& script = *scripts_.front();
    for (const auto& p : piece_.of(clip)) {
        const ex::ScriptSound& s = script.sounds[p.sound];
        const shell::AudioTuning tuning = shell::sound_tuning(script, static_cast<int>(p.sound));
        snd::LoopVoice v;
        v.key = p.sound + 1;   // the same sound goes on from one clip to the next
        const auto gone = [&](uint32_t file) {
            const auto it = files_.find(file);
            return it != files_.end() && !it->second;
        };
        for (const ex::ScriptFile* f : pickable_files(s, gone)) {
            const auto it = files_.find(f->fileId);
            v.takes.push_back({it != files_.end() ? it->second : nullptr, shell::tune_file_gain(script, static_cast<int>(p.sound), f->fileId, 1.0f),
                               std::max(f->weight, 0.0f), f->fileId});
            if (it != files_.end() || std::find(needs.begin(), needs.end(), f->fileId) == needs.end() || !long_files_.insert(f->fileId).second) continue;
            asked_files_.push_back(f->fileId);
            cv_.notify_all();
        }
        if (v.takes.empty()) continue;
        v.order = s.fileIterateMode;
        v.loop = s.loopMode == 1 && !(p.waitMax > 0);
        v.waitMin = p.waitMax > 0 ? p.waitMin : std::max(s.repeatTime.lo, 0.0f);
        v.waitMax = p.waitMax > 0 ? p.waitMax : std::max(s.repeatTime.hi, v.waitMin);
        v.waitFromStart = p.waitMax > 0 || s.repeatTimeFrom == 0;
        // A random range is drawn anew for each play, as the script asks.
        const auto random = [](const ex::ScriptParam& of) { return of.type == 1 && of.hi > of.lo && of.lo > 0.0f; };
        v.pitchMin = random(s.pitch) ? s.pitch.lo : tuning.pitch;
        v.pitchMax = random(s.pitch) ? s.pitch.hi : tuning.pitch;
        v.pitchBias = s.pitch.bias;
        v.volumeMin = random(s.volume) ? s.volume.lo / s.volume.hi : 1.0f;
        v.volumeBias = s.volume.bias;
        v.fadeIn = s.fadeIn;
        v.fadeOut = s.fadeOut;
        v.gain = std::clamp((random(s.volume) ? s.volume.hi : tuning.volume) * p.gain * volume_, 0.0f, 1.0f);
        v.flat = true;   // in the viewer it is all around
        out.push_back(std::move(v));
    }
    return out;
}

void ModelSounds::want(uint64_t token) {
    if (token != kAirCues && !marks_.count(token)) return;
    Clip& c = clips_[token];
    if (c.asked == change_) return;
    c.asked = change_;
    asked_.push_back(token);
    cv_.notify_all();
}

void ModelSounds::follow(int clip, float time, float duration, bool playing, float speed) {
    const bool known = clip >= 0 && static_cast<size_t>(clip) < tokens_.size();
    follow_one(known ? static_cast<uint64_t>(clip) + 2 : 0, known ? tokens_[static_cast<size_t>(clip)] : 0, time, duration, playing, speed);
}

void ModelSounds::follow_token(uint64_t clip, float time, float duration, bool playing, float speed) {
    follow_one(clip, clip, time, duration, playing, speed);
}

// @p id tells the clips of a model apart: two may share a token.
void ModelSounds::follow_one(uint64_t id, uint64_t token, float time, float duration, bool playing, float speed) {
    if (!playing || id != clip_) {
        if (!paused_ || id != clip_) {   // a sound that began while it rests goes on
            if (sounding_ && env_.stop) env_.stop();
            sounding_ = false;
            until_.clear();
            due_.clear();
        }
        // Paused, the playhead stays where it is; a clip just picked begins.
        last_ = !playing && id == clip_ ? time : -1.0f;
        clip_ = id;
    }
    paused_ = !playing;
    float longest = kLongestStep * std::max(1.0f, speed);
    if (env_.piece && playing && last_ < 0.0f && token) {   // its first sounds wait for their files
        const std::lock_guard<std::mutex> lock(m_);
        if (state_ == State::Reading) return;
        if (state_ == State::Ready && marks_.count(token)) {
            want(token);
            if (const auto it = clips_.find(token); it == clips_.end() || !it->second.read) return;
            longest = kFirstStep * std::max(1.0f, speed);
        }
    }
    // How far it went, in the seconds one hears.
    float moved = last_ < 0.0f ? time : time >= last_ ? time - last_ : duration - last_ + time;
    if (!playing || !(speed > 0.0f)) {
        moved = 0.0f;
    } else if (moved > longest || moved < 0.0f) {   // the user moved it
        moved = 0.0f;
        due_.clear();
    }
    clock_ += moved > 0.0f ? moved / speed : 0.0f;
    track(token, time, duration, playing, longest);
}

void ModelSounds::follow_mix(uint64_t clip, float time, float duration, float dt) {
    if (clip != clip_) last_ = std::max(0.0f, time - dt) > 0.0f ? time - dt : -1.0f;
    clip_ = clip;
    paused_ = false;
    clock_ += std::max(0.0f, dt);
    {
        const std::lock_guard<std::mutex> lock(m_);
        if (state_ == State::Ready) want(kAirCues);
    }
    track(clip, time, duration, true, kLongestStep);
}

void ModelSounds::track(uint64_t token, float time, float duration, bool playing, float longest) {
    const float from = last_;
    if (playing) last_ = time;
    Marks passed;
    Settings with;
    std::vector<std::pair<bool, int>> weapons;   // drawn or put away, which hand
    {
        const std::lock_guard<std::mutex> lock(m_);
        if (state_ != State::Ready) return;
        if (token) want(token);
        if (!playing) return;
        const auto marks = marks_.find(token);
        const auto clip = clips_.find(token);
        if (marks != marks_.end() && clip != clips_.end() && clip->second.read)
            for (const int i : passed_of(marks->second, from, time, duration, longest)) passed.push_back(marks->second[static_cast<size_t>(i)]);
        if (!passed.empty()) with = settings();
        static const uint64_t kDraw = castlemist::model::tokenizeBoneName("hwpndraw"), kStow = castlemist::model::tokenizeBoneName("hwpnstow");
        for (const ClipMark& m : passed) {
            if (!env_.weapon || (m.cue != kDraw && m.cue != kStow)) continue;
            int before = 0, all = 0;   // a clip for two weapons has a mark for each
            for (const ClipMark& o : marks->second)
                if (o.cue == m.cue) ++all, before += o.time < m.time;
            weapons.emplace_back(m.cue == kDraw, all == 1 ? -1 : std::min(before, 1));
        }
    }
    for (const auto& [draw, hand] : weapons) env_.weapon(draw, hand);
    if (!passed.empty()) run(passed, with);
    if (env_.piece) std::erase_if(due_, [&](const Due& d) { return lasts(token, d.play); });
    advance(0.0);
}

void ModelSounds::cue(const std::string& name, const Settings& with) {
    Settings all;
    {
        const std::lock_guard<std::mutex> lock(m_);
        if (state_ != State::Ready) return;
        all = ex::merge_sound_settings(settings(), with);
    }
    run({{0.0f, 0, castlemist::model::tokenizeBoneName(name), -1}}, all);
    advance(0.0);
}

// The handlers run now, with the values of this moment. scripts_ and programs_ do not change any more.
void ModelSounds::run(const std::vector<ClipMark>& marks, const Settings& with) {
    Settings now = with;
    if (body_) now = ex::merge_sound_settings(now, {{"speed", "", speed_}, {"smoothspeed", "", smooth_}});
    Marks at_once = marks;
    for (ClipMark& m : at_once) {
        m.time = 0.0f;
        if (m.step) m.cue = castlemist::model::tokenizeBoneName(ex::step_cue(speed_));
    }
    const Settings steps = step_settings(now);
    for (const auto& [after, play] : plays_of(at_once, scripts_, programs_.get(), now, [this] { return picker_.seed(); }, &steps))
        due_.push_back({clock_ + static_cast<double>(after), play});
}

void ModelSounds::advance(double seconds) {
    clock_ += seconds;
    std::vector<Due> now;
    std::erase_if(due_, [&](const Due& d) {
        if (d.at > clock_ + 1e-6) return false;
        now.push_back(d);
        return true;
    });
    for (const Due& d : now) fire(d.play);
}

// @p after: seconds of silence before it, for a sound no clip's clock calls.
void ModelSounds::fire(const ex::SoundRunPlay& play, float after) {
    const auto now = std::chrono::steady_clock::now();
    if (env_.gear)
        if (const auto it = until_.find({play.script, play.sound}); it != until_.end() && now < it->second) return;
    std::optional<Voice> voice;
    {
        const std::lock_guard<std::mutex> lock(m_);
        uint32_t unread = 0;
        voice = voice_of(play, scripts_, files_, picker_, 0, volume_, &unread);
        if (unread) {   // it comes next time
            asked_files_.push_back(unread);
            cv_.notify_all();
        }
        if (voice && env_.heard)
            env_.heard({scripts_[static_cast<size_t>(play.script)]->sounds[static_cast<size_t>(play.sound)].label, voice->file, voice->gain});
    }
    if (!voice) return;
    if (after > 0.0f) {
        const size_t frames = static_cast<size_t>(static_cast<double>(after) * voice->pcm.sampleRate);
        voice->pcm.samples.insert(voice->pcm.samples.begin(), frames * voice->pcm.channels, int16_t{0});
    }
    if (env_.gear) until_[{play.script, play.sound}] = now + std::chrono::milliseconds(static_cast<int64_t>(voice->pcm.seconds() * 1000.0));
    ++played_;
    sounding_ = true;
    if (env_.play) env_.play(std::move(voice->pcm));
}

// ---- the model on show --------------------------------------------------------

namespace {

struct Source {
    std::shared_ptr<const ModelPreview> model;   // null: nothing to hear
    uint32_t script = 0;
    const ex::CharacterBody* body = nullptr;     // of a playable race, which names no script itself
    bool borrowed = false;                       // the model is not a race's, but has its bones
    bool piece = false;                          // a homestead's or guild hall's decoration
    bool weapon = false;                         // a weapon skin's own sounds
};
struct Shown {
    bool on = false;
    bool steps = false;                          // for creatures without any
    int volume = 50;
    std::string ground = "drt";
    std::weak_ptr<const ModelPreview> model;
    std::unique_ptr<ModelSounds> sounds;
    shell::MoveHearing move;
    std::weak_ptr<const ModelPreview> asked;     // whose body this is
    uint32_t asked_row = 0;
    const ex::CharacterBody* body = nullptr;
    bool borrowed = false;
    castlemist::cmap::ModelSound named;          // by its skin's or its creature's record
    bool named_read = false;                     // the content map was there to ask
    std::weak_ptr<const ModelPreview> sought;    // an animation viewer drives this one
    uint32_t script = 0;                         // of `sounds`
    std::unique_ptr<snd::LoopPlayer> lasting;    // what a decoration keeps sounding like
    bool lasting_ready = true;                   // its files are read
    bool lasting_seen = true;                    // the 3D view is on screen
    UINT_PTR lasting_watch = 0;                  // the timer that looks whether it still is
};
Shown g_sounds;

Source sound_source() {
    if (!g_app || !g_app->has_loaded_entry || castlemist::render::scene_shown()) return {};
    const ExtractedEntry& e = g_app->current_entry();
    if (e.kind != PreviewKind::Model || !e.model) return {};
    // A decoration's sounds are its gadget's; the model itself seldom names a script.
    if (g_app->loose_path.empty())
        if (const uint32_t script = decoration_sound_of_entry(g_app->current_mft_index)) return {.model = e.model, .script = script, .piece = true};
    const uint32_t row = g_app->anim_host_base ? g_app->anim_host_base - 1 : g_app->current_mft_index;
    if (g_sounds.asked.lock() != e.model || g_sounds.asked_row != row) {
        g_sounds.asked = e.model;
        g_sounds.asked_row = row;
        g_sounds.body = nullptr;
        g_sounds.named = {};
        g_sounds.named_read = false;
        for (const uint32_t of : {row, g_app->current_mft_index})   // what it plays on, then the race's own file
            if (of != UINT32_MAX && g_app->loose_path.empty() && !g_sounds.body)
                for (const uint32_t file : shell::file_ids_of_base(of + 1))
                    if (!g_sounds.body) g_sounds.body = ex::character_body(file);
        g_sounds.borrowed = false;
        if (!g_sounds.body) {
            std::vector<std::string> bones;
            for (const auto& j : e.model->joints) bones.push_back(j.name);
            g_sounds.body = ex::character_body_of_bones(bones);
            g_sounds.borrowed = g_sounds.body != nullptr;
        }
    }
    if (!g_sounds.named_read && castlemist::cmap::built()) {
        g_sounds.named_read = true;
        for (const uint32_t of : {row, g_app->current_mft_index})
            if (of != UINT32_MAX && g_app->loose_path.empty())
                for (const uint32_t file : shell::file_ids_of_base(of + 1))
                    if (!g_sounds.named.script) g_sounds.named = castlemist::cmap::sound_of_model(file);
    }
    const bool moves = !e.model->animClips.empty() || g_sounds.sought.lock() == e.model;
    // As in the game: what the creature's or the skin's record names, then the model file's own.
    if (g_sounds.named.script && (!g_sounds.body || g_sounds.borrowed)) {
        const bool weapon = g_sounds.named.content_type == castlemist::cmap::CONTENT_TYPE_SKIN;
        if (weapon || moves) return {.model = e.model, .script = g_sounds.named.script, .weapon = weapon};
    }
    if (!moves) return {};
    if (e.model->soundScript) return {e.model, e.model->soundScript, nullptr};
    if (g_sounds.body) return {e.model, g_sounds.body->script, g_sounds.body, g_sounds.borrowed};
    if (!e.model->clipFootDowns.empty()) return {.model = e.model};   // at most steps of ours
    return {};
}

// It may walk in silence: only its script, which is read later, tells whether it does.
bool may_get_steps(const Source& from) {
    return from.model && !from.piece && !from.weapon && !from.body && !from.model->clipFootDowns.empty();
}

bool playing_now() {
    return g_app->bgfx_view_active ? castlemist::gw2bgfxview::is_playing() : castlemist::render::is_playing();
}

ModelSounds::Env sound_env() {
    ModelSounds::Env env;
    env.open = [path = g_app->data_gw2.file_info.file_path] { return shell::audio_dat_source(path); };
    env.tpl = castlemist::tpl::get_or_auto_load();
    env.play = [](snd::Pcm&& pcm) { snd::play_voice(std::move(pcm)); };
    env.stop = [] { snd::stop_voices(); };
    return env;
}

float volume_share() { return static_cast<float>(g_sounds.volume) / 100.0f; }

void CALLBACK watch_lasting(HWND, UINT, UINT_PTR, DWORD);

// The sounds of what is on show, made when it is new; null while off or with nothing to hear.
ModelSounds* sounds_on_show() {
    if (!g_sounds.on) return nullptr;
    const Source from = sound_source();
    if (!from.model || (!from.script && !g_sounds.steps)) {
        stop_model_sounds();
        return nullptr;
    }
    if (!g_sounds.sounds || g_sounds.model.lock() != from.model || g_sounds.script != from.script) {
        stop_model_sounds();
        ModelSounds::Env env = sound_env();
        if (from.piece) env.piece = 1.0f;
        env.gear = from.weapon;
        if (g_sounds.steps && may_get_steps(from)) env.steps = from.model->radius;
        g_sounds.sounds = std::make_unique<ModelSounds>(std::move(env), from.script, from.model->animClipTokens,
                                                        SoundWearer{.body = from.body}, g_sounds.ground);
        g_sounds.sounds->add_foot_downs(from.model->clipFootDowns);
        g_sounds.model = from.model;
        g_sounds.script = from.script;
        if (from.piece) {
            g_sounds.lasting = std::make_unique<snd::LoopPlayer>();
            g_sounds.lasting->start();
            g_sounds.lasting_ready = false;
            g_sounds.lasting_watch = SetTimer(nullptr, 0, 250, watch_lasting);
        }
        g_sounds.move = {};
    }
    g_sounds.sounds->set_volume(volume_share());
    g_sounds.sounds->set_ground(g_sounds.ground);
    return g_sounds.sounds.get();
}

// @p whose: "human " for a model that has a human's.
std::string count_note(size_t n, const std::string& whose = {}, const char* where = "in this clip") {
    return n == 0 ? std::string("No sounds ") + where : std::to_string(n) + " " + whose + (n == 1 ? "sound " : "sounds ") + where;
}

// The clips can change on the model: an animation viewer loads one at a time.
uint64_t token_of(const ModelPreview& m, int clip) {
    return clip >= 0 && static_cast<size_t>(clip) < m.animClipTokens.size() ? m.animClipTokens[static_cast<size_t>(clip)] : 0;
}

// The loops and calls of a decoration: at rest, and while its clip plays. A clip that was stopped is silent.
void play_lasting(ModelSounds& sounds, uint64_t clip, bool playing) {
    if (!g_sounds.lasting) return;
    const bool heard = g_sounds.lasting_seen && (clip == 0 || playing);
    const std::vector<uint32_t> needs = g_sounds.lasting->needs();
    g_sounds.lasting->set(heard ? sounds.lasting(clip, needs) : std::vector<snd::LoopVoice>());
    g_sounds.lasting_ready = !heard || sounds.lasting_ready(needs);
}

// A lasting sound needs no frame to go on, so nothing else says that the user went to another page.
void CALLBACK watch_lasting(HWND, UINT, UINT_PTR, DWORD) {
    if (!g_app || !g_sounds.lasting) return;
    const HWND view = g_app->bgfx_view_active ? g_app->hwnd_model_bgfx : g_app->hwnd_model;
    const bool seen = view && IsWindowVisible(view) && !IsIconic(GetAncestor(view, GA_ROOT));
    if (seen == g_sounds.lasting_seen) {   // the next file of a sound falls due while nothing moves
        if (seen && g_sounds.sounds && !g_sounds.sounds->lasting_ready(g_sounds.lasting->needs())) follow_model_sounds();
        return;
    }
    g_sounds.lasting_seen = seen;
    if (seen) follow_model_sounds();
    else g_sounds.lasting->set({});
}
float move_of(const ModelPreview& m, int clip) {
    return ex::sound_speed(clip >= 0 && static_cast<size_t>(clip) < m.animClipMoveSpeed.size() ? m.animClipMoveSpeed[static_cast<size_t>(clip)] : 0.0f);
}

} // namespace

void stop_model_sounds() {
    if (g_sounds.lasting_watch) KillTimer(nullptr, g_sounds.lasting_watch);
    g_sounds.lasting_watch = 0;
    g_sounds.lasting.reset();
    g_sounds.lasting_ready = g_sounds.lasting_seen = true;
    g_sounds.sounds.reset();
    g_sounds.model.reset();
}

bool model_sounds_need_the_clock() {
    if (g_sounds.on && g_sounds.sounds && !g_sounds.lasting_ready && sound_source().model == g_sounds.model.lock()) return true;
    return g_sounds.on && g_sounds.sounds && playing_now() && sound_source().model == g_sounds.model.lock() &&
           (g_sounds.sounds->state() == ModelSounds::State::Reading ||
            g_sounds.sounds->cues(castlemist::render::current_animation()) > 0);
}

void follow_model_sounds() {
    ModelSounds* const sounds = sounds_on_show();
    if (!sounds || castlemist::render::pose_mixing()) return;   // the "Move" panel's mix: move_sounds()
    const std::shared_ptr<const ModelPreview> model = g_app->current_entry().model;
    if (g_sounds.sought.lock() == model) return;                // follow_sought_sounds()
    namespace r = castlemist::render;
    namespace gv = castlemist::gw2bgfxview;
    const bool game = g_app->bgfx_view_active;
    const int clip = r::current_animation();
    const float speed = move_of(*model, clip);
    sounds->set_speed(speed, speed);
    sounds->follow(clip, game ? gv::anim_time() : r::anim_time(), clip >= 0 ? r::animation_duration(clip) : 0.0f, playing_now(),
                   game ? gv::playback_speed() : r::playback_speed());
    play_lasting(*sounds, token_of(*model, clip), playing_now());
}

// ---- a character in a window of its own ----------------------------------------

CharacterSounds::CharacterSounds() : emote_clock_(std::make_unique<shell::RoundClock>()) {}
CharacterSounds::~CharacterSounds() = default;

void CharacterSounds::begin_emote(uint64_t clip, float duration, const std::shared_ptr<const ex::WornMore>& more) {
    if (clip == emote_clip_ && more == more_ && std::abs(duration - emote_round_) < 1e-4f) return;
    emote_clip_ = clip, more_ = more, emote_round_ = duration;
    emote_.reset();
    emote_clock_->reset();
    // The view asks for the same: it is read once.
    const auto shows = clip && more && more->emote ? more->emote(clip & ~ex::kClipEnd) : nullptr;
    if (!shows || shows->sounds.empty()) return;
    shell::ToHear hear = shell::emote_to_hear(shows->sounds, clip, duration);
    if (hear.cues.empty() && hear.clips.empty()) return;
    emote_total_ = hear.total;
    emote_ = std::make_unique<shell::SkillSounds>(sound_env());
    emote_->set(std::move(hear), body_ ? body_->script : 0);
}

bool CharacterSounds::ready(const SoundWearer& who, const SoundGear& gear) {
    if (!g_sounds.on || !g_app || !who.body) return stop(), false;
    if (!sounds_ || body_ != who.body) {
        ModelSounds::Env env = sound_env();
        env.weapon = [this](bool draw, int hand) {
            for (int i = 0; i < 2; ++i)
                if (hands_[i] && (hand < 0 || hand == i)) hands_[i]->draw_weapon(draw);
        };
        sounds_ = std::make_unique<ModelSounds>(std::move(env), who.body->script, std::vector<uint64_t>{}, who, g_sounds.ground);
        body_ = who.body;
        gear_.reset();
    }
    for (int i = 0; i < 2; ++i) {
        if (gear.script[i] && (!hands_[i] || !gear_ || gear.script[i] != gear_->script[i])) {
            ModelSounds::Env env = sound_env();
            env.gear = true;
            hands_[i] = std::make_unique<ModelSounds>(std::move(env), gear.script[i], std::vector<uint64_t>{});
        }
        if (!gear.script[i]) hands_[i].reset();
        if (hands_[i]) hands_[i]->set_volume(volume_share());
    }
    sounds_->set_wearer(who);
    sounds_->set_volume(volume_share());
    sounds_->set_ground(g_sounds.ground);
    return true;
}

// The same two sounds as in a clip that draws it or puts it away.
void CharacterSounds::by_hand(const SoundWearer& who, const SoundGear& gear) {
    for (int i = 0; i < 2 && gear_; ++i) {
        const bool weapon = !(i ? who.offHand : who.mainHand).empty();
        if (!weapon || gear.stowed[i] == gear_->stowed[i] || gear.script[i] != gear_->script[i]) continue;
        if (hands_[i]) hands_[i]->draw_weapon(!gear.stowed[i]);
        sounds_->cue(gear.stowed[i] ? "hwpnstow" : "hwpndraw");
    }
    gear_ = gear;
}

void CharacterSounds::follow_mix(const SoundWearer& who, const SoundGear& gear, uint64_t clip, float time, float duration, float speed, float smooth,
                                 float dt) {
    if (!ready(who, gear)) return;
    begin_emote(0, 0, nullptr);
    sounds_->set_speed(speed, smooth);
    sounds_->follow_mix(clip, time, duration, dt);
    clip_ = clip;
    by_hand(who, gear);
}

void CharacterSounds::follow(const SoundWearer& who, const SoundGear& gear, uint64_t clip, float time, float duration, bool playing,
                             float speed, float move, const std::shared_ptr<const ex::WornMore>& more) {
    if (!ready(who, gear)) return;
    begin_emote(clip, duration, more);   // first: the last one's sounds stop before the body starts its own
    const float share = ex::sound_speed(move);
    sounds_->set_speed(share, share);
    sounds_->follow_token(clip, time, duration, playing, speed);
    clip_ = clip;
    by_hand(who, gear);
    if (!emote_) return;
    emote_->set_volume(volume_share());
    emote_->follow(emote_clock_->at(time, duration, emote_total_), playing, speed);
}

void CharacterSounds::stop() {
    sounds_.reset();
    begin_emote(0, 0, nullptr);
    for (auto& hand : hands_) hand.reset();
    gear_.reset();
    body_ = nullptr;
    clip_ = 0;
}

bool CharacterSounds::wanted() const { return g_sounds.on && sounds_ && clip_; }

std::string CharacterSounds::note() const {
    if (!g_sounds.on || !sounds_) return {};
    if (sounds_->state() == ModelSounds::State::NoScript) return "Could not read the sounds";
    if (sounds_->state() == ModelSounds::State::Reading) return "Reading the sounds";
    return (clip_ ? count_note(sounds_->cues_of(clip_) + (emote_ ? emote_->found_until(emote_round_) : 0)) : std::string("Pick a clip")) + ". " + ex::character_feet_note(sounds_->feet());
}

namespace shell {

ModelSoundState sound_switches() {
    ModelSoundState s;
    s.on = g_sounds.on;
    s.volume = g_sounds.volume;
    s.ground = g_sounds.ground;
    s.steps_on = g_sounds.steps;
    return s;
}

ModelSoundState model_sound_state() {
    ModelSoundState s = sound_switches();
    const Source from = sound_source();
    s.available = from.model != nullptr;
    s.weapon = from.weapon;
    s.steps = may_get_steps(from) && (!from.script || (g_sounds.sounds && g_sounds.sounds->silent_feet()));
    if (s.available && s.on && !from.script && !g_sounds.steps) {
        s.note = "No sounds of its own";
        return s;
    }
    if (s.available && s.on && !g_sounds.sounds) sync_anim_timer();   // the lists of decorations were read since
    if (!s.available || !s.on || !g_sounds.sounds) return s;
    const int clip = castlemist::render::current_animation();
    const ModelSounds& m = *g_sounds.sounds;
    if (m.state() == ModelSounds::State::Reading) s.note = "Reading the sounds";
    else if (m.state() == ModelSounds::State::NoScript) s.note = "Could not read the sounds";
    else if (castlemist::render::pose_mixing()) s.note = "Sounds of the move";
    else if (clip < 0 && from.piece) s.note = count_note(m.lasting_count(0), {}, "at rest");
    else if (clip < 0) s.note = from.weapon ? "" : "Pick a clip";
    else s.note = count_note(m.cues_of(token_of(*from.model, clip)), from.borrowed ? std::string(from.body->race) + " " : std::string());
    return s;
}

void set_model_sounds(bool on) {
    g_sounds.on = on;
    if (!on) stop_model_sounds();
    else sync_anim_timer();
}

void set_model_sound_volume(int volume) {
    g_sounds.volume = std::clamp(volume, 0, 100);
    if (g_sounds.lasting) follow_model_sounds();   // it sounds without a frame that would tell it
}

void set_model_sound_ground(const std::string& word) {
    if (sound_ground_row(word) < 0) return;
    g_sounds.ground = word;
    ex::set_step_ground(word);   // the dust and the prints
}

void set_creature_steps(bool on) {
    if (on == g_sounds.steps) return;
    g_sounds.steps = on;
    stop_model_sounds();   // made anew with them, or without
    if (g_sounds.on) sync_anim_timer();
}

void draw_shown_weapon(bool draw) {
    ModelSounds* const sounds = sounds_on_show();
    if (sounds && sound_source().weapon) sounds->draw_weapon(draw);
}

std::vector<std::string> sound_ground_labels() {
    std::vector<std::string> out;
    for (const auto& [word, name] : ex::character_grounds()) out.push_back(name);
    return out;
}

int sound_ground_row(const std::string& word) {
    const auto grounds = ex::character_grounds();
    for (size_t i = 0; i < grounds.size(); ++i)
        if (word == grounds[i].first) return static_cast<int>(i);
    return -1;
}

void follow_sought_sounds(bool playing, float speed) {
    namespace r = castlemist::render;
    if (!g_app || !g_app->has_loaded_entry || g_app->current_entry().kind != PreviewKind::Model) return;
    const std::shared_ptr<const ModelPreview> model = g_app->current_entry().model;
    g_sounds.sought = model;
    ModelSounds* const sounds = model ? sounds_on_show() : nullptr;
    if (!sounds) return;
    const int clip = r::current_animation();
    const uint64_t token = token_of(*model, clip);
    const float move = move_of(*model, clip);
    if (const auto it = model->clipFootDowns.find(token); it != model->clipFootDowns.end()) sounds->add_foot_downs({*it});
    sounds->set_speed(move, move);
    sounds->follow_token(token, r::anim_time(), clip >= 0 ? r::animation_duration(clip) : 0.0f, playing && token, speed);
}

// ---- the "Move" panel -----------------------------------------------------------

void MoveHearing::follow(Heard& h, const std::vector<castlemist::ripper::MoveLayer>& layers,
                         const std::vector<castlemist::ripper::MoveClip>& clips) {
    namespace rp = castlemist::ripper;
    constexpr float kKeep = 0.9f;   // the clip followed stays until another counts clearly more: no step twice
    const rp::MoveLayer* most = nullptr;
    const rp::MoveLayer* same = nullptr;
    for (const rp::MoveLayer& l : layers) {
        if (l.additive || l.clip < 0 || static_cast<size_t>(l.clip) >= clips.size()) continue;
        if (!most || l.weight > most->weight) most = &l;
        if (l.clip == layer_ && (!same || l.weight > same->weight)) same = &l;
    }
    if (same && same->weight >= kKeep * most->weight) most = same;
    layer_ = most ? most->clip : -1;
    if (most) {
        const rp::MoveLayer part = rp::clip_part(clips, *most);
        if (part.clip >= 0 && static_cast<size_t>(part.clip) < clips.size()) {
            const rp::MoveClip& c = clips[static_cast<size_t>(part.clip)];
            h.clip = c.token;
            h.time = part.time;
            h.duration = c.duration;
        }
    }
}

void MoveHearing::at_speed(Heard& h, float speed, float dt) {
    smooth_ += std::clamp(speed - smooth_, -dt, dt);   // about a second from standing to running
    h.speed = speed;
    h.smooth = smooth_;
}

MoveHearing::Heard MoveHearing::step(const castlemist::ripper::MovePad& pad, const std::vector<castlemist::ripper::MoveClip>& clips,
                                     float dt) {
    Heard h;
    follow(h, pad.layers(), clips);
    at_speed(h, ex::sound_speed(pad.speed() / 0.0254f, false), dt);
    air_ = falling_ = false;
    return h;
}

MoveHearing::Heard MoveHearing::step(const castlemist::ripper::MoveRunner& runner, float dt) {
    Heard h;
    follow(h, runner.layers(), runner.setup().clips);
    const float speed = runner.mount() ? (runner.input.moving() ? runner.input.throttle : 0.0f)
                                       : ex::sound_speed(runner.status().speed, runner.input.alert);
    at_speed(h, speed, dt);

    const bool air = runner.in_air(), falling = runner.falling();
    if (air && !air_ && !falling) h.cues.push_back("onjump");
    if (falling && !falling_) {
        h.cues.push_back("onfall");
        fall_ = 0.0f;
    }
    if (falling) fall_ += dt;
    if (!air && air_) {
        h.cues.push_back("onland");
        h.fall = fall_;
    }
    air_ = air;
    falling_ = falling;
    return h;
}

void move_sounds(const castlemist::ripper::MoveRunner& runner, float dt) {
    ModelSounds* const sounds = sounds_on_show();
    if (!sounds) return;
    const MoveHearing::Heard h = g_sounds.move.step(runner, dt);
    sounds->set_speed(h.speed, h.smooth);
    for (const char* cue : h.cues) sounds->cue(cue, {{"falltime", "", h.fall}});
    sounds->follow_mix(h.clip, h.time, h.duration, dt);
}

void move_sounds(const castlemist::ripper::MovePad& pad, const std::vector<castlemist::ripper::MoveClip>& clips, float dt) {
    ModelSounds* const sounds = sounds_on_show();
    if (!sounds) return;
    const MoveHearing::Heard h = g_sounds.move.step(pad, clips, dt);
    sounds->set_speed(h.speed, h.smooth);
    sounds->follow_mix(h.clip, h.time, h.duration, dt);
}

} // namespace shell
} // namespace castlemist::ui
