/// @file
/// @brief The skill playhead of the animation viewer (castlemist/ui/shell_anim_skill.h):
///        the attack speed, the repeats and the hold, and the switch to the plain clip.

#include "test_framework.h"

#include "castlemist/ui/shell_anim_skill.h"

#include <cmath>
#include <memory>
#include <string>

namespace ex = castlemist::extract;
namespace shell = castlemist::ui::shell;

namespace {

/// 400 ms, 1000 ms that repeats at double speed, 600 ms; a clip of 10 s.
std::shared_ptr<shell::AnimSkill> skill(double clip = 10.0) {
    auto s = std::make_shared<shell::AnimSkill>();
    const auto add = [&](uint32_t ms, float speed, uint32_t flags) {
        castlemist::model::AnimSequenceStep x;
        x.hasAction = true;
        x.actionDuration = ms;
        x.animationSpeed = speed;
        x.flags = flags;
        s->data.steps.push_back(x);
    };
    add(400, 1.0f, 0);
    add(1000, 2.0f, 48);
    add(600, 1.0f, 0);
    castlemist::model::AnimSequenceTrigger end;
    end.trigger = 0;
    end.time = 1600;
    s->data.triggers.push_back(end);
    s->clip.length = clip;
    return s;
}

CM_TEST(shell_anim_skill, the_speed_changes_and_the_moment_stays) {
    shell::SkillPlay p;
    CHECK_FALSE(p.on());
    CHECK(p.events().empty());
    p.set(skill());
    CHECK(p.on());
    CHECK_NEAR(p.total(), 2.0, 1e-9);
    const double pose = p.clip_time(0.9);
    double now = p.set_speed(1.5, 0.9);
    CHECK_NEAR(now, 0.6, 1e-9);
    CHECK_NEAR(p.clip_time(now), pose, 1e-6);
    CHECK_NEAR(p.total(), 2.0 / 1.5, 1e-9);
    CHECK_NEAR(p.effect_speed(now), 3.0, 1e-6);
    CHECK(p.facts().find("Length 1.33 s") == 0);
    CHECK(p.facts().find("Cast ends at 1.07 s") != std::string::npos);
    now = p.set_speed(1.0, now);
    CHECK_NEAR(now, 0.9, 1e-9);
    // Another skill keeps the speed.
    p.set_speed(1.5, 0);
    p.set(skill());
    CHECK_NEAR(p.speed(), 1.5, 1e-9);

    CHECK_NEAR(shell::snap_attack_speed(1.49), 1.5, 1e-9);
    CHECK_NEAR(shell::snap_attack_speed(0.67), ex::kSlowSpeed, 1e-9);
    CHECK_NEAR(shell::snap_attack_speed(1.3), 1.3, 1e-9);
    CHECK_NEAR(shell::snap_attack_speed(99), shell::kFastestAttack, 1e-9);
    CHECK_NEAR(shell::snap_attack_speed(std::nan("")), 1.0, 1e-9);
    CHECK_EQ(shell::attack_speed_label(1.5), std::string("1.50\xC3\x97"));
}

CM_TEST(shell_anim_skill, a_held_skill_repeats_until_it_is_let_go) {
    shell::SkillPlay p;
    p.set(skill());
    const double now = p.set_repeats(0, 0.0);
    CHECK_NEAR(now, 0.0, 1e-9);
    CHECK(p.holding());
    shell::AnimClock c;
    c.playing = true;
    for (int i = 0; i < 100; ++i) c = p.advance(c, 0.05f, 1.0f, false);   // 5 s
    CHECK(c.playing);
    CHECK(p.holding());
    CHECK_EQ(p.passes_held(), 4);                 // 0.4 s, then 1.0 s each
    CHECK_NEAR(c.time, 1.0, 1e-3);
    CHECK_NEAR(p.clip_time(c.time), 0.4 + 2.0 * 4.6, 1e-2);  // the clip was not set back
    CHECK(p.take_moved());
    CHECK_FALSE(p.take_moved());
    p.let_go();
    CHECK_FALSE(p.holding());
    for (int i = 0; i < 40; ++i) c = p.advance(c, 0.05f, 1.0f, false);
    CHECK_FALSE(c.playing);
    CHECK_NEAR(c.time, 2.0, 1e-6);
    p.restart();
    CHECK(p.holding());
    CHECK_EQ(p.passes_held(), 0);

    // With Loop on it starts again, held again.
    p.let_go();
    c.time = 1.95f;
    c.playing = true;
    c = p.advance(c, 0.1f, 1.0f, true);
    CHECK_NEAR(c.time, 0.05, 1e-3);
    CHECK(p.holding());
}

CM_TEST(shell_anim_skill, a_number_of_repeats_and_the_playhead) {
    shell::SkillPlay p;
    p.set(skill());
    CHECK_NEAR(p.set_repeats(3, 1.7), 3.7, 1e-6);   // in the last step: still there
    CHECK_NEAR(p.total(), 4.0, 1e-9);
    CHECK_NEAR(p.set_repeats(1, 2.9), 0.9, 1e-6);   // in the third pass: now the only one
    CHECK_EQ(p.repeat_label(), std::string("Repeat 1 time"));
    p.set_repeats(999, 0);
    CHECK_EQ(p.repeats(), shell::kMostRepeats);
    // Half speed in the view: slower to watch, the same numbers.
    shell::AnimClock c;
    c.playing = true;
    c = p.advance(c, 0.1f, 0.5f, false);
    CHECK_NEAR(c.time, 0.05, 1e-6);
}

CM_TEST(shell_anim_skill, the_plain_clip_and_back) {
    shell::SkillPlay p;
    p.set(skill());
    const double clip = p.set_on(false, 0.9);
    CHECK_FALSE(p.on());
    CHECK_NEAR(clip, 1.4, 1e-6);          // 0.4 s, then 0.5 s at double speed
    CHECK_NEAR(p.set_on(true, clip), 0.9, 1e-6);
    CHECK_NEAR(p.set_on(true, 0.3), 0.3, 1e-9);
}

CM_TEST(shell_anim_skill, a_skill_without_a_clip_runs_its_times) {
    shell::SkillPlay p;
    p.set(skill(0.0));
    CHECK(p.on());
    CHECK_NEAR(p.total(), 2.0, 1e-9);
    CHECK(p.note().find("no clip") != std::string::npos);
    CHECK_EQ(p.events().size(), size_t(4));
    shell::AnimClock c;
    c.playing = true;
    c = p.advance(c, 0.5f, 1.0f, false);
    CHECK_NEAR(c.time, 0.5, 1e-6);
    CHECK_NEAR(p.clip_time(c.time), 0.0, 1e-9);
    CHECK_NEAR(p.effect_speed(c.time), 1.0, 1e-9);
    p.set(skill(0.7));   // held it starts again; let go it is over 0.2 s before the skill
    CHECK(p.note().find("holds its last pose for 0.20 s") != std::string::npos);
    p.set(skill(5.0));
    CHECK(p.note().find("longer than the skill") != std::string::npos);
    p.set(nullptr);
    CHECK(p.facts().empty());
    c = p.advance(c, 0.5f, 1.0f, true);
    CHECK_FALSE(c.playing);
}

} // namespace
