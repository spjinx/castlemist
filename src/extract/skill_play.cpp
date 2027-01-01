/// @file
/// @brief A skill's sequence in real time (skill_play.h).

#include "castlemist/extract/skill_play.h"

#include "castlemist/extract/anim_docs.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace castlemist::extract {

namespace cm = castlemist::model;

namespace {

constexpr double kEps = 1e-6;
constexpr double kShortestLoop = 1e-3;  // a shorter one would only flicker
constexpr size_t kMostRuns = 20000;
constexpr uint32_t kRepeatStarts = 0x10, kRepeatEnds = 0x20;

double step_rate(const cm::AnimSequenceStep& s) {
    return std::isfinite(s.animationSpeed) ? std::max(0.0f, s.animationSpeed) : 1.0f;
}

double attack_speed(const SkillOptions& o) { return std::isfinite(o.speed) && o.speed > 0.01 ? o.speed : 0.01; }

/// The repeating part's first step and the one after its last, as the game finds them.
struct Repeat {
    int first = 0, after = 0;
    bool set() const { return after > first; }
};
Repeat repeat_of(const cm::AnimSequenceData& data) {
    Repeat r;
    bool open = false;
    for (size_t i = 0; i < data.steps.size(); ++i) {
        const int at = static_cast<int>(i);
        if (data.steps[i].flags & kRepeatStarts) {
            r.first = at;
            open = true;
        }
        if (open && (data.steps[i].flags & kRepeatEnds)) r.after = at + 1;
    }
    return r;
}

/// Moves a clip along and writes down the even stretches.
struct ClipHead {
    SkillPlan& plan;
    const SkillClip& clip;
    double pos = 0;
    bool held = false;
    double lo = 0, hi = 0;  // what starts again while the clip is held

    void hold() {
        held = true;
        lo = clip.loop > 0 ? clip.start : 0;
        hi = clip.loop > 0 ? clip.start + clip.loop : clip.length;
        if (hi - lo < kShortestLoop) held = false;
    }
    void let_go() {
        if (!held) return;
        held = false;
        if (clip.loop > 0) pos = clip.start + clip.loop;
    }
    void skip(double seconds) {  // of the clip, while it is held
        pos += seconds;
        if (held && pos >= hi) pos = lo + std::fmod(pos - lo, hi - lo);
        pos = std::min(pos, clip.length);
    }
    void run(double from, double to, double rate) {
        if (clip.length <= 0) return;
        while (to - from > kEps && plan.runs.size() < kMostRuns) {
            const double limit = held ? hi : clip.length;
            if (rate > 0 && held && pos >= limit - kEps) pos = lo;
            if (rate <= 0 || pos >= limit - kEps) {
                plan.runs.push_back({from, to, pos, 0});
                return;
            }
            const double take = std::min(to - from, (limit - pos) / rate);
            plan.runs.push_back({from, from + take, pos, rate});
            from += take;
            pos += take * rate;
        }
    }
};

/// The step that owns a moment of the file's own milliseconds: one on the border belongs
/// to the next step, one past the end to the last. -1 without steps.
int step_at(const cm::AnimSequenceData& data, double ms, double* start) {
    double at = 0;
    for (size_t i = 0; i < data.steps.size(); ++i) {
        const double dur = sequence_step_ms(data.steps[i]);
        *start = at;
        if (ms < at + dur || i + 1 == data.steps.size()) return static_cast<int>(i);
        at += dur;
    }
    *start = 0;
    return -1;
}

struct Moment {
    double seconds = 0;
    int pass = 0;
};
/// Every second at which the skill passes the file's millisecond @p ms, one per pass.
std::vector<Moment> moments(const cm::AnimSequenceData& data, const SkillPlan& plan, double speed, double ms) {
    std::vector<Moment> out;
    double start = 0;
    const int step = step_at(data, ms, &start);
    if (step < 0) return {{ms / 1000.0 / speed, 0}};
    for (const SkillStepRun& r : plan.steps)
        if (r.step == step) out.push_back({r.begin + (ms - start) / 1000.0 / speed, r.pass});
    return out;
}

const SkillRun* run_at(const SkillPlan& plan, double seconds) {
    const auto it = std::upper_bound(plan.runs.begin(), plan.runs.end(), seconds,
                                     [](double t, const SkillRun& r) { return t < r.begin; });
    return it == plan.runs.begin() ? (plan.runs.empty() ? nullptr : &plan.runs.front()) : &*(it - 1);
}

} // namespace

SkillPlan plan_skill(const cm::AnimSequenceData& data, const SkillClip& clip, const SkillOptions& options) {
    SkillPlan plan;
    const double speed = attack_speed(options);
    const Repeat rep = repeat_of(data);
    const int passes = rep.set() ? std::max(1, options.repeats) : 1;
    ClipHead head{plan, clip};
    if (rep.set()) head.hold();
    double at = 0;
    const auto play = [&](int i, int pass) {
        const cm::AnimSequenceStep& s = data.steps[static_cast<size_t>(i)];
        const double end = at + sequence_step_ms(s) / 1000.0 / speed;
        plan.steps.push_back({i, pass, at, end});
        head.run(at, end, step_rate(s) * speed);
        at = end;
    };
    const int count = static_cast<int>(data.steps.size());
    for (int i = 0; i < (rep.set() ? rep.first : count); ++i) play(i, 0);
    if (rep.set()) {
        plan.repeatBegin = at;
        double pass_clip = 0;
        for (int i = rep.first; i < rep.after; ++i) {
            const cm::AnimSequenceStep& s = data.steps[static_cast<size_t>(i)];
            plan.onePass += sequence_step_ms(s) / 1000.0 / speed;
            pass_clip += sequence_step_ms(s) / 1000.0 * step_rate(s);
        }
        head.skip(pass_clip * std::max(0, options.before));
        for (int pass = 0; pass < passes; ++pass)
            for (int i = rep.first; i < rep.after; ++i) play(i, pass);
        plan.repeatEnd = at;
        if (rep.after < count) head.let_go();
        for (int i = rep.after; i < count; ++i) play(i, 0);
    }
    plan.total = at;
    if (!head.held) plan.clipLeft = std::max(0.0, clip.length - head.pos);
    for (const cm::AnimSequenceTrigger& t : data.triggers)
        if (t.trigger == 0)
            for (const Moment& m : moments(data, plan, speed, t.time)) plan.castEnd = std::max(plan.castEnd, m.seconds);
    return plan;
}

double skill_clip_time(const SkillPlan& plan, double seconds) {
    const SkillRun* r = run_at(plan, seconds);
    return r ? r->clip + (std::clamp(seconds, r->begin, r->end) - r->begin) * r->rate : 0.0;
}

double skill_clip_rate(const SkillPlan& plan, double seconds) {
    const SkillRun* r = run_at(plan, seconds);
    return r && seconds < r->end ? r->rate : 0.0;
}

std::vector<double> skill_times_of_clip(const SkillPlan& plan, double clipSeconds) {
    std::vector<double> out;
    for (size_t i = 0; i < plan.runs.size(); ++i) {
        const SkillRun& r = plan.runs[i];
        if (r.rate <= 0) continue;
        const double end = r.clip + (r.end - r.begin) * r.rate;
        // The run's last moment is the next run's first, unless the clip jumps or stops there.
        const bool closed = i + 1 == plan.runs.size() || plan.runs[i + 1].rate <= 0 || std::fabs(plan.runs[i + 1].clip - end) > 1e-5;
        if (clipSeconds < r.clip - kEps || clipSeconds > end + kEps || (!closed && clipSeconds > end - kEps)) continue;
        out.push_back(std::clamp(r.begin + (clipSeconds - r.clip) / r.rate, r.begin, r.end));
    }
    return out;
}

std::vector<AnimEvent> skill_events(const cm::AnimSequenceData& data, const SkillPlan& plan, const SkillOptions& options,
                                    const std::vector<AnimEvent>& clipEvents) {
    std::vector<AnimEvent> out;
    const double speed = attack_speed(options);
    const auto pass_text = [&](int pass) {
        return options.repeats > 1 && plan.repeats() ? ", pass " + std::to_string(pass + 1) : std::string();
    };
    int step = 0;
    for (const AnimEvent& e : sequence_events_plain(data)) {
        if (e.kind == AnimEventKind::Step) {
            for (const SkillStepRun& r : plan.steps) {
                if (r.step != step) continue;
                AnimEvent x = e;
                x.time = static_cast<float>(r.begin);
                x.length = static_cast<float>(r.end - r.begin);
                if (plan.repeats() && r.begin >= plan.repeatBegin - kEps && r.end <= plan.repeatEnd + kEps) x.payload += pass_text(r.pass);
                out.push_back(std::move(x));
            }
            ++step;
            continue;
        }
        const std::vector<Moment> at = moments(data, plan, speed, std::round(e.time * 1000.0));
        if (e.kind == AnimEventKind::ChargeStage) {
            AnimEvent x = e;
            x.time = static_cast<float>(at.front().seconds);
            x.length = static_cast<float>(e.length / speed);
            out.push_back(std::move(x));
            continue;
        }
        for (const Moment& m : at) {
            AnimEvent x = e;
            x.time = static_cast<float>(m.seconds);
            if (at.size() > 1) x.payload += pass_text(m.pass);
            out.push_back(std::move(x));
        }
    }
    for (const AnimEvent& e : clipEvents)
        for (double t : skill_times_of_clip(plan, e.time)) {
            AnimEvent x = e;
            x.time = static_cast<float>(t);
            const double rate = skill_clip_rate(plan, t);
            if (e.length > 0 && rate > 0) x.length = static_cast<float>(e.length / rate);
            out.push_back(std::move(x));
        }
    std::stable_sort(out.begin(), out.end(), [](const AnimEvent& a, const AnimEvent& b) { return a.time < b.time; });
    return out;
}

} // namespace castlemist::extract
