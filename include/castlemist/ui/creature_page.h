/// @file
/// @brief The page of a creature in the Skill preview: its skills, how it acts, and what can be shown of it, in plain
///        words. No window and no archive, so the tests can ask it.
/// @ingroup ui
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "castlemist/skillfx/creature_fight.h"

namespace castlemist::ui::shell {

/// What the preview plays that is not a skill of the game has a number from here on.
inline constexpr uint32_t kFightShow = 0xF0000000, kHideShow = 0xF0000001, kAppearShow = 0xF0000002;
inline bool is_own_show(uint32_t skill) { return skill >= kFightShow; }   ///< kFiveShow and kStandShow of bar_page.h too

struct CreaturePageRow {
    uint32_t skill = 0;
    std::string name, about;   ///< "Reaches 600. Ready again after 8 s."
    bool playable = false;     ///< it has an animation or an effect
    bool in_fight = false;     ///< "Watch it fight" can come to it
};

struct CreaturePage {
    uint32_t creature = 0;     ///< 0 = there is no page
    std::string name;
    std::vector<CreaturePageRow> skills;   ///< the strongest first; a weapon's in the bar's order
    bool order_known = true;   ///< false: the files do not say which it likes
    std::vector<std::string> stages;       ///< "All, one after the other", "At first", then a name for each; empty = one only
    std::vector<std::string> ranks;        ///< empty = its rank changes nothing
    int rank = 0;
    std::vector<std::string> acts;         ///< how it behaves, a line each
    float sees = 0, home = 0;  ///< for the rings; 0 = not known
    std::string ring_words;    ///< what the rings are; "" = there are none
    bool hides = false, appears = false;   ///< there is something to show of it
    bool fights = false;

    explicit operator bool() const { return creature != 0; }
};

/// @param name of a skill, or of a creature (type 64, 67); "" = none known
CreaturePage creature_page(const castlemist::skillfx::CreatureMind& who, const castlemist::skillfx::CreatureMinds& minds,
                           const castlemist::skillfx::SkillBook& book, int rank,
                           const std::function<std::string(uint32_t type, uint32_t id)>& name);

/// "Reaches 600. Ready again after 8 s."
std::string reach_words(const castlemist::skillfx::BookSkill& skill);
/// How a creature with this mind behaves; @p speed 0: it cannot walk.
std::vector<std::string> behaviour_words(const castlemist::skillfx::Mind* mind, float speed);

} // namespace castlemist::ui::shell
