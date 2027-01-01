#pragma once
/// @file
/// @brief A skill played at its real speed in the animation viewer: the attack speed, how
///        often the repeating part runs, and the playhead on the skill's own seconds
///        (extract/skill_play.h has the timing). Headless: tests/test_ui_shell_anim_skill.cpp.
/// @ingroup ui

#include "castlemist/extract/skill_play.h"
#include "castlemist/ui/shell_anim.h"

#include <memory>
#include <string>
#include <vector>

namespace castlemist::ui::shell {

/// The sequence variant on show with the clip it plays (AnimState::skill).
struct AnimSkill {
    castlemist::model::AnimSequenceData data;
    castlemist::extract::SkillClip clip;                       ///< length 0 = the model has none
    std::vector<castlemist::extract::AnimEvent> clip_events;   ///< what the clip itself keys, on its time
};

inline constexpr double kSlowestAttack = 0.5, kFastestAttack = 2.0;
inline constexpr int kMostRepeats = 20;

/// @p speed inside the slider's range, on Slow, normal or Quickness when it is close by.
double snap_attack_speed(double speed);
/// "1.50×"
std::string attack_speed_label(double speed);

class SkillPlay {
public:
    /// The skill on show, null for none. The attack speed and the repeats stay.
    void set(std::shared_ptr<const AnimSkill> skill);
    bool has() const { return skill_ != nullptr; }
    /// The playhead runs on the skill's seconds; false = the plain clip.
    bool on() const { return has() && real_; }

    // Each takes the playhead and gives it back at the same moment of the animation.
    double set_on(bool real, double now);
    double set_speed(double speed, double now);
    double set_repeats(int count, double now);   ///< 0 = hold until let_go()
    void let_go() { released_ = true; }
    /// From the start again: a held skill is held again.
    void restart();

    double speed() const { return speed_; }
    int repeats() const { return repeats_; }
    bool holding() const { return repeats_ == 0 && !released_ && plan_.repeats(); }
    int passes_held() const { return before_; }
    const castlemist::extract::SkillPlan& plan() const { return plan_; }
    double total() const { return plan_.total; }
    std::vector<castlemist::extract::AnimEvent> events() const;

    /// The playhead after @p dt seconds. A held skill goes back to the start of the
    /// repeating part, and the clip runs on.
    AnimClock advance(AnimClock clock, float dt, float view_speed, bool loop);
    /// The marks moved since the last call (another pass of a held skill).
    bool take_moved();

    double clip_time(double seconds) const;
    /// How fast the effects run: as the clip does, or at the attack speed while it holds still.
    double effect_speed(double seconds) const;

    std::string facts() const;        ///< "Length 3.34 s  ·  Cast ends at 2.10 s  ·  ..."
    std::string note() const;         ///< what to know about the clip, "" = nothing
    std::string repeat_label() const; ///< "Repeat 2 times", "Hold"

private:
    void replan();
    castlemist::extract::SkillOptions options() const;
    /// Where in the sequence @p seconds is, and back.
    struct Spot { int step = -1, pass = 0; double part = 0; };
    Spot spot(double seconds) const;
    double seconds(const Spot& at) const;

    std::shared_ptr<const AnimSkill> skill_;
    castlemist::extract::SkillPlan plan_;
    bool real_ = true;
    double speed_ = 1.0;
    int repeats_ = 1;
    bool released_ = false;
    int before_ = 0;
    bool moved_ = false;
};

} // namespace castlemist::ui::shell
