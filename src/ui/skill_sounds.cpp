/// @file
/// @brief The sounds of a skill in the Skill preview (castlemist/ui/skill_sounds.h).

#include "castlemist/ui/skill_sounds.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <set>
#include <tuple>

#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/sound_code.h"
#include "castlemist/ui/shell_audio.h"
#include "castlemist/render/stage_fx.h"
#include "castlemist/ui/sound_programs.h"

#include "detail/skill_poses.h"
#include "detail/sound_voice.h"

namespace castlemist::ui::shell {

namespace ex = castlemist::extract;
namespace fx = castlemist::skillfx;
namespace snd = castlemist::snd;

namespace {
constexpr size_t kMostFiles = 160;       // of one show
constexpr float kMostRunSeconds = 15.0f; // how long after its cue a script may still start a sound
constexpr size_t kMostKept = 400;        // sound files kept from one skill to the next
constexpr double kSameMoment = 0.1;      // seconds between an effect's cue and the same one of its clip, at most
constexpr double kLongestStep = 0.25;    // seconds from one look at a clock to the next; more was by hand
constexpr double kShortestRound = 0.05;  // of a body's clip; a shorter one is a still pose
}  // namespace

std::vector<SkillCue> skill_cues(const fx::SkillShow& show) {
    std::vector<SkillCue> out;
    for (const fx::SkillShow::Cast& cast : show.casts)
        for (const fx::SkillItem& i : cast.line.items) {
            const fx::SkillPart& p = cast.line.parts[static_cast<size_t>(i.part)];
            const double at = cast.begin + i.begin;
            if (p.cues.empty() && p.sound) out.push_back({at, p.sound, 0});
            for (const auto& [name, delay] : p.cues) out.push_back({at + std::max(0.0f, delay), p.sound, name});
        }
    std::stable_sort(out.begin(), out.end(), [](const SkillCue& a, const SkillCue& b) { return a.at < b.at; });
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<BodyClip> effect_body_clips(const std::vector<fx::EffectClip>& clips) {
    std::vector<BodyClip> out;
    for (const fx::EffectClip& e : clips) out.push_back({e.at, e.name, e.seconds, e.script, e.speed});
    return out;
}

std::vector<SkillCue> with_clip_marks(std::vector<SkillCue> cues, const std::vector<SkillCue>& marks) {
    const size_t own = cues.size();
    for (const SkillCue& m : marks) {
        bool there = false;
        for (size_t i = 0; i < cues.size() && !there; ++i)
            there = cues[i].script == m.script && cues[i].cue == m.cue && std::abs(cues[i].at - m.at) <= (i < own ? kSameMoment : 1e-3);
        if (!there) cues.push_back(m);
    }
    std::ranges::stable_sort(cues, {}, &SkillCue::at);
    return cues;
}

ToHear emote_to_hear(const std::vector<ex::WornSound>& sounds, uint64_t clip, double round, double seconds) {
    ToHear out;
    if (sounds.empty() || round < kShortestRound) return out;
    const int rounds = static_cast<int>(std::ceil(seconds / round - 1e-6));
    out.total = rounds * round;
    for (int n = 0; clip && n < rounds; ++n) out.clips.push_back({.at = n * round, .clip = clip, .seconds = round, .elsewhere = true});
    for (const ex::WornSound& s : sounds) {
        double free = 0;   // when it may start again
        for (int n = 0; n < (s.held ? 1 : rounds); ++n) {
            const double begin = n * round;
            if (begin < free - 1e-6) continue;
            free = begin + s.pause;
            const double at = begin + s.delay;
            if (s.cues.empty() && s.script) out.cues.push_back({at, s.script, 0, s.held});
            for (const auto& [name, delay] : s.cues) out.cues.push_back({at + std::max(0.0f, delay), s.script, name, s.held});
            if (!s.script) continue;
            const bool loop = s.held || s.length > 0;
            const double stop = s.held ? out.total - at : s.length;
            const double over = castlemist::render::stage_clip_end(s.lengths, loop, loop ? stop * s.speed : -1.0);
            for (const fx::EffectClip& e : clips_of_run(s.clips, s.lengths, at, s.speed, loop, over, s.script))
                out.clips.push_back({e.at, e.name, e.seconds, e.script, e.speed});
        }
    }
    std::ranges::stable_sort(out.cues, {}, &SkillCue::at);
    out.cues.erase(std::unique(out.cues.begin(), out.cues.end()), out.cues.end());
    return out;
}

double RoundClock::at(double time, double round, double total, double again) {
    if (time < last_) begin_ += round;
    last_ = time;
    if (begin_ >= total - 1e-6) begin_ = again;
    return begin_ + time;
}

std::vector<bool> sounds_heard(const std::vector<SoundStart>& starts) {
    std::vector<bool> out;
    std::map<std::tuple<int, int, int>, double> free;   // when it may start again
    for (const SoundStart& s : starts) {
        const auto [at, first] = free.try_emplace({s.set, s.script, s.sound}, 0.0);
        const bool heard = first || s.at >= at->second - 1e-6;
        if (heard) at->second = s.at + std::max(s.pause, kSameMoment);
        out.push_back(heard);
    }
    return out;
}

std::vector<size_t> skill_cues_passed(const std::vector<SkillCue>& cues, double from, double to) {
    std::vector<size_t> out;
    for (size_t i = 0; i < cues.size(); ++i)
        if (cues[i].at > from && cues[i].at <= to) out.push_back(i);
    return out;
}

SkillSounds::SkillSounds(Env env) : env_(std::move(env)), worker_([this] { work(); }) {}

SkillSounds::~SkillSounds() {
    {
        const std::lock_guard<std::mutex> lock(m_);
        quit_ = true;
        ++generation_;
    }
    cv_.notify_all();
    worker_.join();
    stop();
}

void SkillSounds::set_show(std::shared_ptr<const fx::SkillShow> show, uint32_t body_script, std::vector<BodyClip> clips) {
    set({show ? skill_cues(*show) : std::vector<SkillCue>(), std::move(clips), 0}, body_script);
}

void SkillSounds::set(ToHear what, uint32_t body_script) {
    stop();
    at_ = -1;
    cues_ = std::move(what.cues);
    auto batch = std::make_shared<Batch>();
    batch->cues = cues_;
    batch->body = body_script;
    batch->total = what.total;
    batch->clips = std::move(what.clips);
    {
        const std::lock_guard<std::mutex> lock(m_);
        batch->generation = ++generation_;
        now_ = todo_ = batch;
    }
    cv_.notify_all();
}

bool SkillSounds::ready() const {
    const std::lock_guard<std::mutex> lock(m_);
    return now_ && now_->ready;
}

size_t SkillSounds::found() const {
    const std::lock_guard<std::mutex> lock(m_);
    return now_ && now_->ready ? now_->sounds.size() : 0;
}

size_t SkillSounds::found_until(double seconds) const {
    const std::lock_guard<std::mutex> lock(m_);
    if (!now_ || !now_->ready) return 0;
    return static_cast<size_t>(std::ranges::count_if(now_->sounds, [&](const Sound& s) { return s.at < seconds; }));
}

size_t SkillSounds::silent() const {
    const std::lock_guard<std::mutex> lock(m_);
    return now_ && now_->ready ? now_->silent : 0;
}

std::vector<SkillSounds::Heard> SkillSounds::heard() const {
    const std::lock_guard<std::mutex> lock(m_);
    std::vector<Heard> out;
    if (now_ && now_->ready)
        for (const Sound& s : now_->sounds) out.push_back({s.at, s.file, s.play.sound, s.loops});
    return out;
}

void SkillSounds::stop() {
    if (sounding_ && env_.stop) env_.stop();
    sounding_ = false;
    late_ = true;
}

void SkillSounds::follow(double at, bool playing, float speed) {
    const double before = at_;
    at_ = at;
    if (!playing) return stop();
    double from = before < 0 || (before == 0 && late_) ? -1 : before;
    const double moved = at - std::max(before, 0.0);
    if (moved < 0 || moved > kLongestStep * std::max(1.0f, speed)) {
        stop();
        from = moved < 0 && at < kLongestStep ? -1 : at;   // it begins anew
    }
    if (!ready()) return;
    if (late_) play_those([&](const Sound& s) { return s.at <= from && s.at + s.loops > from; });
    late_ = false;
    passed(from, at);
}

void SkillSounds::passed(double from, double to) {
    play_those([&](const Sound& s) { return s.at > from && s.at <= to; });
}

template <class Wanted> void SkillSounds::play_those(const Wanted& wanted) {
    std::vector<snd::Pcm> voices;
    {
        const std::lock_guard<std::mutex> lock(m_);
        if (!now_ || !now_->ready) return;
        for (const Sound& s : now_->sounds)
            if (wanted(s))
                if (auto voice = voice_of(s.play, now_->scripts[static_cast<size_t>(s.set)], files_, picker_, s.set, volume_))
                    voices.push_back(std::move(voice->pcm));
    }
    for (snd::Pcm& pcm : voices) {
        ++played_;
        sounding_ = true;
        if (env_.play) env_.play(std::move(pcm));
    }
}

bool SkillSounds::stale(const Batch& b) const {
    const std::lock_guard<std::mutex> lock(m_);
    return quit_ || b.generation != generation_;
}

void SkillSounds::work() {
    if (env_.open && env_.tpl) source_ = env_.open();
    for (;;) {
        std::shared_ptr<Batch> batch;
        {
            std::unique_lock<std::mutex> lock(m_);
            cv_.wait(lock, [this] { return quit_ || todo_; });
            if (quit_) return;
            batch = std::exchange(todo_, nullptr);
        }
        try {
            if (source_) read(batch);
        } catch (const std::exception&) {   // what was read plays
        }
        const std::lock_guard<std::mutex> lock(m_);
        if (batch->generation == generation_) batch->ready = true;
    }
}

void SkillSounds::read(const std::shared_ptr<Batch>& batch) {
    // The batch is this thread's until it is ready.
    std::map<uint32_t, int> sets;
    std::vector<ex::SoundRunSet> programs;
    std::vector<std::vector<uint32_t>> scripts_of;   // by set: the files of its scripts
    const auto set_of = [&](uint32_t file) {
        if (const auto it = sets.find(file); it != sets.end()) return it->second;
        int& at = sets[file];
        at = -1;
        const auto read = [&](uint32_t f) { return stale(*batch) ? std::vector<uint8_t>() : source_->read_file(f); };
        const std::vector<uint8_t> bytes = read(file);
        auto own = std::make_shared<ex::SoundScriptView>(ex::read_sound_script(bytes, *env_.tpl));
        if (!own->ok) return at;
        SoundScripts scripts{own};
        std::vector<uint32_t> files{file};
        std::vector<std::pair<uint32_t, const ex::SoundScriptView*>> others;
        for (ex::SharedSoundScript& s : ex::read_shared_scripts(*own, bytes, read, *env_.tpl, true)) {
            const auto view = std::make_shared<ex::SoundScriptView>(std::move(s.view));
            scripts.push_back(view);
            others.emplace_back(s.from.fileId, view.get());
            files.push_back(s.from.fileId);
        }
        scripts_of.push_back(std::move(files));
        programs.push_back(ex::sound_run_set(*own, others));
        batch->scripts.push_back(std::move(scripts));
        return at = static_cast<int>(programs.size()) - 1;
    };
    ex::SoundRunOptions run;
    std::vector<SkillCue> all = batch->cues, marked, elsewhere;
    for (SkillCue& c : all)
        if (!c.script) c.script = batch->body;
    std::vector<ex::SoundRunSetting> body;   // what the game sets for a character
    std::map<int, std::unordered_map<uint64_t, std::vector<ClipMark>>> marks;   // by set
    for (const BodyClip& c : batch->clips) {
        const uint32_t file = c.script ? c.script : batch->body;
        const int set = file ? set_of(file) : -1;
        if (set < 0 || c.speed <= 0) continue;
        if (!marks.contains(set)) marks[set] = clip_marks(batch->scripts[static_cast<size_t>(set)]);
        if (const auto at = marks[set].find(c.clip); at != marks[set].end())
            for (const ClipMark& m : at->second)
                if (m.time <= c.seconds + 1e-3) (c.elsewhere ? elsewhere : marked).push_back({c.at + m.time / c.speed, file, m.cue});
    }
    if (!batch->clips.empty()) {
        for (const ex::CharacterBody& b : ex::character_bodies())
            if (b.script == batch->body) body = ex::character_sound_settings(b, {}, "", "");
        all = with_clip_marks(std::move(all), marked);
    }
    const auto together = [](double a, double b) { return std::abs(a - b) <= kSameMoment; };
    std::erase_if(all, [&](const SkillCue& c) {
        return std::ranges::any_of(elsewhere, [&](const SkillCue& o) { return o.script == c.script && o.cue == c.cue && together(o.at, c.at); });
    });
    const auto starts_of = [&](const SkillCue& c) {
        std::vector<Sound> out;
        const uint32_t file = c.script;
        const int set = file ? set_of(file) : -1;
        if (set < 0) return out;
        const ex::SoundRunSet& program = programs[static_cast<size_t>(set)];
        run.properties = ex::sound_run_defaults(program);
        if (file == batch->body) run.properties = ex::merge_sound_settings(run.properties, body);
        run.maxSeconds = c.held ? std::max(kMostRunSeconds, static_cast<float>(batch->total - c.at)) : kMostRunSeconds;
        ++run.seed;
        const ex::SoundRunResult r = c.cue ? ex::run_sound_cue(program, c.cue, run) : ex::run_sound_script(program, run);
        for (const ex::SoundRunPlay& p : r.plays)
            if (p.script >= 0 && p.sound >= 0) out.push_back({c.at + p.delay, set, scripts_of[static_cast<size_t>(set)][static_cast<size_t>(p.script)], c.held, 0, p});
        return out;
    };
    for (const SkillCue& c : all) {
        if (stale(*batch)) return;
        const std::vector<Sound> starts = starts_of(c);
        batch->silent += starts.empty();
        batch->sounds.insert(batch->sounds.end(), starts.begin(), starts.end());
    }
    // Two scripts can share a third one, and start the same sound of it.
    std::set<uint32_t> ours;
    for (const Sound& s : batch->sounds) ours.insert(s.file);
    for (const SkillCue& c : elsewhere) {
        if (stale(*batch)) return;
        const int set = set_of(c.script);
        if (set < 0 || std::ranges::none_of(scripts_of[static_cast<size_t>(set)], [&](uint32_t f) { return ours.contains(f); })) continue;
        for (const Sound& o : starts_of(c))
            std::erase_if(batch->sounds, [&](const Sound& s) { return s.play.sound == o.play.sound && s.file == o.file && together(s.at, o.at); });
    }
    std::stable_sort(batch->sounds.begin(), batch->sounds.end(), [](const Sound& a, const Sound& b) { return a.at < b.at; });
    size_t files = 0;
    {
        const std::lock_guard<std::mutex> lock(m_);
        if (files_.size() > kMostKept) files_.clear();
    }
    std::vector<SoundStart> starts;
    for (Sound& s : batch->sounds) {
        const SoundScripts& scripts = batch->scripts[static_cast<size_t>(s.set)];
        const ex::ScriptSound& sound = scripts[static_cast<size_t>(s.play.script)]->sounds[static_cast<size_t>(s.play.sound)];
        double plays = 0;
        for (const uint32_t f : voice_files(s.play, scripts)) {
            std::shared_ptr<const snd::Pcm> pcm;
            bool there = false;
            {
                const std::lock_guard<std::mutex> lock(m_);
                if (const auto at = files_.find(f); at != files_.end()) pcm = at->second, there = true;
            }
            if (!there) {
                if (stale(*batch)) return;
                if (files >= kMostFiles) continue;
                ++files;
                pcm = read_voice_file(*source_, f);
                const std::lock_guard<std::mutex> lock(m_);
                files_[f] = pcm;
            }
            if (pcm) plays = std::max(plays, pcm->seconds());
        }
        s.loops = sound.loopMode == 1 ? plays : 0.0;
    }
    std::vector<Sound> again;
    for (const Sound& s : batch->sounds)
        if (s.held && s.loops >= kSameMoment)
            for (double at = s.at + s.loops; at < batch->total; at += s.loops) again.push_back(s), again.back().at = at;
    batch->sounds.insert(batch->sounds.end(), again.begin(), again.end());
    std::ranges::stable_sort(batch->sounds, {}, &Sound::at);
    for (const Sound& s : batch->sounds) {
        const ex::ScriptSound& sound = batch->scripts[static_cast<size_t>(s.set)][static_cast<size_t>(s.play.script)]->sounds[static_cast<size_t>(s.play.sound)];
        starts.push_back({s.at, s.set, s.play.script, s.play.sound, std::max<double>(sound.replayDelay.lo, s.loops)});
    }
    const std::vector<bool> heard = sounds_heard(starts);
    size_t kept = 0;
    for (size_t i = 0; i < heard.size(); ++i)
        if (heard[i]) batch->sounds[kept++] = batch->sounds[i];
    batch->sounds.resize(kept);
}

} // namespace castlemist::ui::shell
