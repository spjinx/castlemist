/// @file
/// @brief Pairs effects with the skills that played them, from arcdps logs.
///
/// Most Firebrand effects are referenced by nothing in client data: the game plays them by
/// an id it receives at runtime (docs/research/gw2-skill-effects.md). An arcdps log records
/// each effect the client plays with its GUID, beside the player's casts, so an effect that
/// follows a skill's cast every time belongs to that skill.

#pragma once

#include "castlemist/skillfx/evtc.h"

#include <istream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace castlemist::skillfx {

/// @brief One skill -> effect pairing seen in the logs.
struct Pairing {
    uint32_t skill_id = 0;   ///< Cast skill, or the buff an instant skill applies.
    std::string skill_name;  ///< From the log's skill table ("" if absent).
    Guid effect{};
    uint32_t count = 0;      ///< Markers (casts) it followed.
    uint32_t on_other = 0;   ///< Of those, the uses played on another agent (statechange 62's dst: the foe).
    /// Ground uses (statechange 60, 2026-11-05): how many, their median scale (the game sizes an area
    /// effect to the skill's radius: is_shields int16 / 1000, 0 = 1) and median duration (ms, 0 =
    /// the effect's own), and the median origin from the caster in its frame (GW2 inches: right,
    /// forward, up), from the caster's last POSITION / FACING before the use.
    uint32_t ground = 0;
    float scale = 1.f;
    uint32_t duration_ms = 0;
    float offset_right = 0.f, offset_forward = 0.f, offset_up = 0.f;
};

/// @brief Markers are the player's ANIMATIONSTART (its skill) and its BUFFAPPLY whose skill is
/// in `marker_buffs` (instant skills show no cast). Each use of an effect by the player
/// (statechange 60/62, or 45/51 in older logs; repeats closer than 500 ms are one use) has as
/// candidates the markers within `window_ms` before it. It goes to the candidate skill that is a
/// candidate for that effect most often across all logs; a tie goes to a cast, then to the
/// latest marker. (A chapter's effect lands at the same millisecond as a buff it applies, and a
/// mantra charge's during the axe auto chain: only consistency over many uses tells them apart.)
/// Pairings seen fewer than `min_count` times are dropped, except a single sighting of an effect
/// that plays once in all the logs, after the only cast of a skill that was its sole candidate. Sorted by skill id, then count.
/// Limit: when two skills that share an effect are used within `window_ms` of each other, the
/// one used more often can take the other's uses. Record skills spaced further apart.
/// @param elite_spec The recording player's specialization id (62 = Firebrand).
std::vector<Pairing> pair_effects(const std::vector<EvtcLog>& logs, uint32_t elite_spec,
                                  const std::set<uint32_t>& marker_buffs, uint32_t window_ms = 3000,
                                  uint32_t min_count = 2);

/// @brief As pair_effects, recorded by any player of `profession` (arcdps prof: 1 Guardian, 2 Warrior,
/// 3 Engineer, 4 Ranger, 5 Thief, 6 Elementalist, 7 Mesmer, 8 Necromancer, 9 Revenant), whatever their spec.
std::vector<Pairing> pair_effects_for_profession(const std::vector<EvtcLog>& logs, uint32_t profession,
                                                 const std::set<uint32_t>& marker_buffs, uint32_t window_ms = 3000,
                                                 uint32_t min_count = 2);

/// @brief Elite Insights' EffectGUIDs.cs: lines `Guid Name = new("HEX32")` -> GUID bytes in order.
std::map<Guid, std::string> read_ei_guids(std::istream& cs);

}  // namespace castlemist::skillfx
