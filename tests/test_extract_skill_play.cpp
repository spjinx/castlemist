/// @file
/// @brief A skill's sequence in real time (castlemist/extract/skill_play.h): the clip's
///        time both ways, the attack speed, the repeating part and what stands still.

#include "test_framework.h"

#include "castlemist/extract/skill_play.h"

#include <string>
#include <vector>

namespace ex = castlemist::extract;
namespace cm = castlemist::model;

namespace {

cm::AnimSequenceStep step(uint32_t ms, float speed, uint32_t flags = 0, bool move = false) {
    cm::AnimSequenceStep s;
    s.type = move ? 1 : 0;
    s.hasAction = !move;
    s.hasMove = move;
    (move ? s.moveDuration : s.actionDuration) = ms;
    s.animationSpeed = speed;
    s.flags = flags;
    return s;
}
cm::AnimSequenceTrigger trigger(int number, uint32_t ms) {
    cm::AnimSequenceTrigger t;
    t.trigger = static_cast<decltype(t.trigger)>(number);
    t.time = ms;
    return t;
}
ex::SkillClip clip(double length) {
    ex::SkillClip c;
    c.length = length;
    return c;
}
ex::SkillOptions with(double speed, int repeats = 1, int before = 0) {
    ex::SkillOptions o;
    o.speed = speed;
    o.repeats = repeats;
    o.before = before;
    return o;
}
/// 500 ms at speed 1, 1000 ms at speed 2, 500 ms at half speed: 2.75 s of the clip.
cm::AnimSequenceData three_steps() {
    cm::AnimSequenceData d;
    d.steps = {step(500, 1.0f), step(1000, 2.0f, 0, true), step(500, 0.5f)};
    d.triggers = {trigger(3, 750), trigger(0, 1500)};
    return d;
}
/// 400 ms, then 1000 ms that repeats (two steps), then 600 ms.
cm::AnimSequenceData repeating() {
    cm::AnimSequenceData d;
    d.steps = {step(400, 1.0f), step(600, 1.0f, 16), step(400, 1.0f, 32), step(600, 1.0f)};
    d.triggers = {trigger(4, 700), trigger(5, 1400), trigger(0, 1700)};
    return d;
}

CM_TEST(extract_skill_play, the_clip_follows_each_step_both_ways) {
    const cm::AnimSequenceData d = three_steps();
    for (double speed : {0.5, ex::kSlowSpeed, 1.0, ex::kQuicknessSpeed, 2.0}) {
        const ex::SkillPlan p = ex::plan_skill(d, clip(2.75), with(speed));
        CHECK_NEAR(p.total, 2.0 / speed, 1e-9);
        CHECK_NEAR(p.castEnd, 1.5 / speed, 1e-9);
        for (double ms = 0; ms <= 2000; ms += 125) {
            // The same moment of the skill shows the same pose at every speed.
            const double t = ms / 1000.0 / speed, want = ex::sequence_clip_time(d, ms);
            CHECK_NEAR(ex::skill_clip_time(p, t), want, 1e-9);
            const std::vector<double> back = ex::skill_times_of_clip(p, want);
            CHECK_EQ(back.size(), size_t(1));
            if (!back.empty()) CHECK_NEAR(back[0], t, 1e-6);
        }
        CHECK_NEAR(ex::skill_clip_rate(p, 0.1 / speed), speed, 1e-6);
        CHECK_NEAR(ex::skill_clip_rate(p, 1.0 / speed), 2.0 * speed, 1e-6);
        CHECK_NEAR(ex::skill_clip_rate(p, 1.9 / speed), 0.5 * speed, 1e-6);
    }
    // The numbers ArenaNet gave for a ten second cast with Quickness and with Slow.
    cm::AnimSequenceData ten;
    ten.steps = {step(10000, 1.0f)};
    CHECK_NEAR(ex::plan_skill(ten, clip(10), with(ex::kQuicknessSpeed)).total, 6.6667, 1e-3);
    CHECK_NEAR(ex::plan_skill(ten, clip(10), with(ex::kSlowSpeed)).total, 15.0, 1e-9);
}

CM_TEST(extract_skill_play, a_step_of_speed_0_holds_the_clip_still) {
    cm::AnimSequenceData d;
    d.steps = {step(500, 1.0f), step(1000, 0.0f), step(500, 1.0f)};
    const ex::SkillPlan p = ex::plan_skill(d, clip(1.0), with(2.0));
    CHECK_NEAR(p.total, 1.0, 1e-9);
    CHECK_NEAR(ex::skill_clip_time(p, 0.25), 0.5, 1e-9);
    CHECK_NEAR(ex::skill_clip_time(p, 0.6), 0.5, 1e-9);
    CHECK_NEAR(ex::skill_clip_rate(p, 0.6), 0.0, 1e-9);
    CHECK_NEAR(ex::skill_clip_time(p, 1.0), 1.0, 1e-9);
    // Something the clip keys there comes once, when the clip gets there.
    const std::vector<double> at = ex::skill_times_of_clip(p, 0.5);
    CHECK(!at.empty());
    if (!at.empty()) CHECK_NEAR(at[0], 0.25, 1e-6);
}

CM_TEST(extract_skill_play, a_clip_of_another_length_than_the_steps) {
    const cm::AnimSequenceData d = three_steps();
    const ex::SkillPlan early = ex::plan_skill(d, clip(1.5), with(1.0));   // over at 1.0 s
    CHECK_NEAR(ex::skill_clip_time(early, 1.8), 1.5, 1e-9);
    CHECK_NEAR(ex::skill_clip_rate(early, 1.8), 0.0, 1e-9);
    CHECK_NEAR(early.clipLeft, 0.0, 1e-9);
    CHECK_NEAR(early.total, 2.0, 1e-9);
    CHECK_EQ(ex::skill_times_of_clip(early, 1.5).size(), size_t(1));       // its last moment counts
    const ex::SkillPlan late = ex::plan_skill(d, clip(4.0), with(1.0));
    CHECK_NEAR(ex::skill_clip_time(late, 2.0), 2.75, 1e-9);
    CHECK_NEAR(late.clipLeft, 1.25, 1e-9);
    CHECK(ex::skill_times_of_clip(late, 3.5).empty());

    const ex::SkillPlan none = ex::plan_skill(d, clip(0), with(1.0));      // no clip: the times still run
    CHECK_NEAR(none.total, 2.0, 1e-9);
    CHECK(none.runs.empty());
    CHECK_NEAR(ex::skill_clip_time(none, 1.0), 0.0, 1e-9);
    CHECK_EQ(ex::skill_events(d, none, with(1.0), {}).size(), size_t(5));
    CHECK_NEAR(ex::plan_skill({}, clip(1), with(1.0)).total, 0.0, 1e-9);
}

CM_TEST(extract_skill_play, the_repeating_part_runs_as_often_as_asked) {
    const cm::AnimSequenceData d = repeating();
    const ex::SkillPlan p = ex::plan_skill(d, clip(5.0), with(2.0, 3));
    CHECK_NEAR(p.repeatBegin, 0.2, 1e-9);
    CHECK_NEAR(p.onePass, 0.5, 1e-9);
    CHECK_NEAR(p.repeatEnd, 1.7, 1e-9);
    CHECK_NEAR(p.total, 2.0, 1e-9);
    CHECK_NEAR(p.castEnd, 1.85, 1e-9);
    CHECK_EQ(p.steps.size(), size_t(8));
    CHECK_NEAR(ex::skill_clip_time(p, 1.7), 3.4, 1e-9);  // the clip runs on, it is not set back
    int fours = 0, fives = 0, ends = 0, steps = 0;
    for (const ex::AnimEvent& e : ex::skill_events(d, p, with(2.0, 3), {})) {
        if (e.name == "trigger 4") {
            CHECK_NEAR(e.time, 0.35 + 0.5 * fours, 1e-5);  // once on every pass
            CHECK(e.payload.find("pass " + std::to_string(fours + 1)) != std::string::npos);
            CHECK(e.payload.find("probably a hit") != std::string::npos);
            CHECK_FALSE(e.proven);
            ++fours;
        } else if (e.name == "trigger 5") {
            CHECK_NEAR(e.time, 1.7, 1e-5);                 // on the border: the step after the repeat has it
            ++fives;
        } else if (e.name == "trigger 0") {
            CHECK(e.proven);
            ++ends;
        } else {
            ++steps;
        }
    }
    CHECK_EQ(fours, 3);
    CHECK_EQ(fives, 1);
    CHECK_EQ(ends, 1);
    CHECK_EQ(steps, 8);
}

CM_TEST(extract_skill_play, a_held_clip_repeats_its_loop_part_and_then_ends) {
    const cm::AnimSequenceData d = repeating();
    ex::SkillClip c = clip(2.0);   // 0.4 s start, 1.0 s loop, 0.6 s end
    c.start = 0.4;
    c.loop = 1.0;
    c.end = 0.6;
    const ex::SkillPlan p = ex::plan_skill(d, c, with(1.0, 3));
    CHECK_NEAR(ex::skill_clip_time(p, 1.9), 0.9, 1e-6);   // the second pass
    CHECK_NEAR(ex::skill_clip_time(p, 3.5), 1.5, 1e-6);   // the end part, 0.1 s in
    CHECK_NEAR(ex::skill_clip_time(p, 4.0), 2.0, 1e-6);
    // A sound in the loop part comes on every pass, one in the end part once.
    CHECK_EQ(ex::skill_times_of_clip(p, 0.9).size(), size_t(3));
    CHECK_EQ(ex::skill_times_of_clip(p, 1.7).size(), size_t(1));
    ex::AnimEvent sound;
    sound.kind = ex::AnimEventKind::Sound;
    sound.time = 0.9f;
    int sounds = 0;
    for (const ex::AnimEvent& e : ex::skill_events(d, p, with(1.0, 3), {sound})) sounds += e.kind == ex::AnimEventKind::Sound;
    CHECK_EQ(sounds, 3);

    // The step after the repeat cuts a loop part that is not over yet.
    c.loop = 1.3;
    c.length = 2.3;
    const ex::SkillPlan cut = ex::plan_skill(d, c, with(1.0));
    CHECK_NEAR(ex::skill_clip_time(cut, 1.39), 1.39, 1e-6);
    CHECK_NEAR(ex::skill_clip_time(cut, 1.5), 1.8, 1e-6);

    // Without parts the whole clip starts again while it is held, and runs out after.
    const ex::SkillPlan whole = ex::plan_skill(d, clip(1.0), with(1.0, 2));
    CHECK_NEAR(ex::skill_clip_time(whole, 1.25), 0.25, 1e-6);
    CHECK_NEAR(ex::skill_clip_time(whole, 2.4), 0.4, 1e-6);
    CHECK_NEAR(ex::skill_clip_time(whole, 2.9), 0.9, 1e-6);
    CHECK_NEAR(ex::skill_clip_time(whole, 3.0), 1.0, 1e-6);

    // Passes that ran before: the plan is one pass long, the clip is where they left it.
    const ex::SkillPlan held = ex::plan_skill(d, clip(1.7), with(1.0, 1, 2));
    const ex::SkillPlan three = ex::plan_skill(d, clip(1.7), with(1.0, 3));
    CHECK_NEAR(held.total, 2.0, 1e-9);
    for (double t = 0.45; t < 1.35; t += 0.1) CHECK_NEAR(ex::skill_clip_time(held, t), ex::skill_clip_time(three, t + 2.0), 1e-6);
}

} // namespace
