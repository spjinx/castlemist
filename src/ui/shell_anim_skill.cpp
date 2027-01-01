/// @file
/// @brief A skill played at its real speed (shell_anim_skill.h).

#include "castlemist/ui/shell_anim_skill.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace castlemist::ui::shell {

namespace ex = castlemist::extract;

namespace {

const char kDot[] = "  \xC2\xB7  ";

std::string sec(double s) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f s", s);
    return b;
}

} // namespace

double snap_attack_speed(double speed) {
    if (!std::isfinite(speed)) return 1.0;
    for (double mark : {ex::kSlowSpeed, 1.0, ex::kQuicknessSpeed})
        if (std::fabs(speed - mark) < 0.025) return mark;
    return std::clamp(speed, kSlowestAttack, kFastestAttack);
}

std::string attack_speed_label(double speed) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f\xC3\x97", speed);
    return b;
}

void SkillPlay::set(std::shared_ptr<const AnimSkill> skill) {
    skill_ = std::move(skill);
    restart();
}

void SkillPlay::restart() {
    released_ = false;
    before_ = 0;
    replan();
}

ex::SkillOptions SkillPlay::options() const {
    ex::SkillOptions o;
    o.speed = speed_;
    o.repeats = std::max(1, repeats_);
    o.before = before_;
    return o;
}

void SkillPlay::replan() {
    plan_ = skill_ ? ex::plan_skill(skill_->data, skill_->clip, options()) : ex::SkillPlan();
}

SkillPlay::Spot SkillPlay::spot(double seconds) const {
    for (const ex::SkillStepRun& r : plan_.steps)
        if (seconds < r.end || &r == &plan_.steps.back())
            return {r.step, r.pass, r.end > r.begin ? std::clamp((seconds - r.begin) / (r.end - r.begin), 0.0, 1.0) : 0.0};
    return {};
}

double SkillPlay::seconds(const Spot& at) const {
    double out = 0;
    for (const ex::SkillStepRun& r : plan_.steps)
        if (r.step == at.step && r.pass <= at.pass) out = r.begin + (r.end - r.begin) * at.part;  // fewer passes now: the last
    return out;
}

double SkillPlay::set_on(bool real, double now) {
    if (real == real_ || !has()) return now;
    real_ = real;
    if (!real) return ex::skill_clip_time(plan_, now);
    restart();
    const std::vector<double> at = ex::skill_times_of_clip(plan_, now);
    return at.empty() ? 0.0 : at.front();
}

double SkillPlay::set_speed(double speed, double now) {
    const Spot at = spot(now);
    speed_ = snap_attack_speed(speed);
    replan();
    return on() ? seconds(at) : now;
}

double SkillPlay::set_repeats(int count, double now) {
    const Spot at = spot(now);
    repeats_ = std::clamp(count, 0, kMostRepeats);
    restart();
    return on() ? seconds(at) : now;
}

std::vector<ex::AnimEvent> SkillPlay::events() const {
    if (!skill_) return {};
    return ex::skill_events(skill_->data, plan_, options(), skill_->clip_events);
}

AnimClock SkillPlay::advance(AnimClock clock, float dt, float view_speed, bool loop) {
    if (plan_.total <= 1e-6) return AnimClock{0.0f, false};
    if (!clock.playing || dt <= 0.0f || view_speed <= 0.0f) return clock;
    double t = clock.time + static_cast<double>(dt) * view_speed;
    // Only a playhead that reaches the end of the part goes back: one put after it runs out.
    if (holding() && plan_.onePass > 1e-3 && clock.time < plan_.repeatEnd && t >= plan_.repeatEnd) {
        const double over = t - plan_.repeatEnd;
        before_ += 1 + static_cast<int>(over / plan_.onePass);
        t = plan_.repeatBegin + std::fmod(over, plan_.onePass);
        replan();
        moved_ = true;
    }
    if (t >= plan_.total) {
        if (loop) {
            t = std::fmod(t, plan_.total);
            if (before_ || released_) moved_ = true;
            restart();
        } else {
            t = plan_.total;
            clock.playing = false;
        }
    }
    clock.time = static_cast<float>(t);
    return clock;
}

bool SkillPlay::take_moved() {
    const bool m = moved_;
    moved_ = false;
    return m;
}

double SkillPlay::clip_time(double seconds) const { return ex::skill_clip_time(plan_, seconds); }

double SkillPlay::effect_speed(double seconds) const {
    const double rate = ex::skill_clip_rate(plan_, seconds);
    return rate > 0 ? rate : speed_;
}

std::string SkillPlay::repeat_label() const {
    if (repeats_ == 0) return "Hold";
    return "Repeat " + std::to_string(repeats_) + (repeats_ == 1 ? " time" : " times");
}

std::string SkillPlay::facts() const {
    if (!skill_) return {};
    std::string out = "Length " + sec(plan_.total);
    if (repeats_ == 0 && plan_.repeats()) out += " with one pass";
    out += kDot;
    out += plan_.castEnd >= 0 ? "Cast ends at " + sec(plan_.castEnd) : std::string("The file does not say when the cast ends");
    if (plan_.repeats()) {
        out += kDot + ("One pass " + sec(plan_.onePass));
        if (before_) out += ", " + std::to_string(before_) + " held so far";
    }
    return out;
}

std::string SkillPlay::note() const {
    if (!skill_) return {};
    if (skill_->clip.length <= 0) return "This model has no clip for the skill. Only the times run.";
    if (plan_.clipLeft > 0.05) return "The clip is " + sec(plan_.clipLeft) + " longer than the skill.";
    double still = 0;
    for (auto r = plan_.runs.rbegin(); r != plan_.runs.rend() && r->rate <= 0; ++r) still += r->end - r->begin;
    if (still > 0.05) return "The clip ends early and holds its last pose for " + sec(still) + ".";
    return {};
}

} // namespace castlemist::ui::shell
