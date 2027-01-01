#pragma once
/// @file
/// @brief A skill's sequence (`seqn`) played in real time: which part of the clip shows at
///        which second, at an attack speed and with the repeating part run some times.
///
/// Read from the game's program (docs/research/gw2-proofs-movement.md, "Skill speed"):
///  - a step lasts its milliseconds divided by the attack speed, and the clip runs at the
///    step's speed times the attack speed while it does;
///  - a trigger belongs to the step whose time holds it (one on the border: the next
///    step), so a trigger in the repeating part fires again on every pass;
///  - from the start until the repeating part is left the clip is held: its loop part, or
///    the whole clip when it has no parts, starts again at its end. It is not set back
///    between two passes. After that a clip with parts goes to its end part at once, and
///    one without runs to its end.

#include "castlemist/extract/anim_view.h"

#include <vector>

namespace castlemist::extract {

/// Attack speed 1 is a character without effects. Quickness takes a third off every time
/// and Slow adds a half (the game's content database, checked against ArenaNet's numbers).
inline constexpr double kQuicknessSpeed = 1.5;
inline constexpr double kSlowSpeed = 1.0 / 1.5;

/// The clip a sequence plays. One in three parts plays its start, its loop and its end.
struct SkillClip {
    double length = 0;                 ///< seconds; 0 = the model has no clip for the skill
    double start = 0, loop = 0, end = 0;  ///< the parts' seconds, loop 0 = no parts
};

struct SkillOptions {
    double speed = 1;    ///< the attack speed
    int repeats = 1;     ///< how often the repeating part runs, 1 or more
    int before = 0;      ///< passes that ran already and are not in the plan (a held skill)
};

/// A stretch of real time in which the clip moves evenly.
struct SkillRun {
    double begin = 0, end = 0;   ///< seconds from the skill's start
    double clip = 0;             ///< the clip's time at `begin`
    double rate = 0;             ///< clip seconds per second; 0 = it holds still
};
/// One pass of a step.
struct SkillStepRun {
    int step = 0, pass = 0;
    double begin = 0, end = 0;
};

struct SkillPlan {
    double total = 0;                       ///< seconds
    double castEnd = -1;                    ///< when the cast ends (the last trigger 0), -1 = none
    double repeatBegin = -1, repeatEnd = -1;  ///< the repeating part, every pass; -1 = none
    double onePass = 0;                     ///< seconds of one pass
    double clipLeft = 0;                    ///< seconds of the clip the steps leave out
    std::vector<SkillStepRun> steps;
    std::vector<SkillRun> runs;             ///< none without a clip
    bool repeats() const { return repeatEnd > repeatBegin; }
};
SkillPlan plan_skill(const castlemist::model::AnimSequenceData& data, const SkillClip& clip, const SkillOptions& options);

/// The clip's time at @p seconds of the skill; 0 without a clip.
double skill_clip_time(const SkillPlan& plan, double seconds);
/// How fast the clip runs there, 0 while it holds still.
double skill_clip_rate(const SkillPlan& plan, double seconds);
/// The other way: every second of the skill at which the clip passes @p clipSeconds.
std::vector<double> skill_times_of_clip(const SkillPlan& plan, double clipSeconds);

/// Everything the skill keys, on its own seconds and sorted: the steps and the triggers
/// once per pass, the charge stages, and @p clipEvents (sounds, triggers of the clip)
/// each time the clip passes them.
std::vector<AnimEvent> skill_events(const castlemist::model::AnimSequenceData& data, const SkillPlan& plan,
                                    const SkillOptions& options, const std::vector<AnimEvent>& clipEvents);

} // namespace castlemist::extract
