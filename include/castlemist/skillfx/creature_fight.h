#pragma once
/// @file
/// @brief A creature against the training golem: which skill comes when, by what the files say.
///
/// The game's server decides in a fight. This picks as it likely does: each skill's weight times what the
/// creature looks at (its health, how far the target is), what is ready and what reaches. What the files do not
/// say is ours: how long it waits between two skills, how fast it turns, where the golem stands, and that a skill
/// it has just used is less likely.
/// Headless, no window, and the same each time.
/// @ingroup skillfx

#include "castlemist/skillfx/creature_mind.h"
#include "castlemist/skillfx/skill_timeline.h"

#include <functional>
#include <vector>

namespace castlemist::skillfx {

inline constexpr double kTurnRate = 3.0;        ///< radians a second a creature turns at (ours)
inline constexpr double kBetweenSkills = 0.8;   ///< seconds it stands ready between two skills (ours)
inline constexpr double kLongestCast = 12.0;    ///< some animations hold for 100 seconds, until the server ends them: cut to this
inline constexpr double kLongestWait = 3.0;     ///< a longer wait for a recharge is cut to this

/// The skills a creature uses while a buff is on it, or while none is.
struct FightStage {
    uint32_t buff = 0;                ///< 0 = the usual ones
    std::vector<uint32_t> skills;     ///< that need it
};
/// The usual skills, then one stage for each buff a skill needs, in the order of the file.
std::vector<FightStage> fight_stages(const Mind& mind, int rank);

/// The skills of the list at @p rank, each once, the strongest first.
std::vector<const MindSkill*> strongest_first(const Mind& mind, int rank);

struct FightOrder {
    CreatureMind who;
    Mind mind;                        ///< without one the skills are the weapon's, in the bar's order
    int rank = 0;
    int stage = -1;                   ///< of fight_stages(); -1 = all, one after the other
    uint32_t dice = 1;                ///< for what is left to chance
};

struct Fight {
    SkillShow show;
    std::vector<size_t> skill;        ///< by cast: which of the skills it was
};

/// How likely it picks the skill now: its weight times its factors. @p reach is from 0 (here) to 1 (as far as it reaches).
float skill_score(const MindSkill& skill, float health, float reach, float dice = 1);
/// How far a skill reaches, from the edge of the body, inches.
float skill_reach(const BookSkill& skill);

/// @param skills those that can be played; null = left out
/// @param make the timeline of skill @p n for a golem that far away
Fight make_fight(const FightOrder& order, const std::vector<const BookSkill*>& skills,
                 const std::function<SkillTimeline(size_t n, float distance)>& make);

}  // namespace castlemist::skillfx
