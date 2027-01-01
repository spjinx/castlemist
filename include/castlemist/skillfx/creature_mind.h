#pragma once
/// @file
/// @brief What the files say of how each creature fights: how much it likes each skill and when, how far
///        it sees, how far from home it goes, how it hides and appears.
///
/// Read once from the content packs, next to the skill book (skill_book.h). The game's server decides in a
/// fight; this is what it decides by. The fields and how sure each is: docs/research/gw2-creature-skills.md.
/// Headless, no window.
/// @ingroup skillfx

#include "castlemist/skillfx/skill_book.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace castlemist::skillfx {

/// A creature's rank, as the skill lists count them.
inline constexpr int kFightRanks = 5;   ///< normal, veteran, elite, champion, legendary

/// What a factor of a skill looks at. The file has only its label, in the makers' own words.
enum class Asks : uint8_t {
    Nothing,    ///< nothing a fight of one against one changes
    Health,     ///< its own health: 0 dead, 1 whole
    Distance,   ///< to the target: 0 here, 1 as far as the skill reaches
    Crowd,      ///< how many stand around: only one does
    Elsewhere,  ///< somebody behind it or beside it: nobody is
    Never,      ///< a target on a mount or on the floor: the golem is neither
    Chance,     ///< a roll of the dice
};
Asks what_it_asks(std::string_view label);

/// One of the numbers between 0 and 1 a skill's weight is multiplied with.
struct MindFactor {
    Asks asks = Asks::Nothing;
    uint8_t curve = 0;   ///< 0 a line, 1 a step with soft edges, 3 a power; of others only the ends are known
    float c = 0, b = 0, m = 0, k = 1;
    float at(float x) const;
};

/// A skill in the list of a creature.
struct MindSkill {
    uint32_t skill = 0;
    uint32_t buff = 0;            ///< it asks for this one on itself (likely); 0 = none
    bool needs = false;           ///< the buff must be there; else it must not
    uint8_t not_ranks = 0;        ///< a bit per rank that does not use it
    bool for_friends = false;     ///< aimed at its own side
    float weight = 1;             ///< the higher, the sooner it is done
    std::vector<MindFactor> factors;   ///< those that ask something

    bool at_rank(int rank) const { return !(not_ranks >> rank & 1); }
};

/// What it can do beside its skills (a bit each).
namespace does {
inline constexpr uint32_t kChase = 1, kPick = 2, kPatrol = 4, kHome = 8, kFace = 16, kWander = 32, kGiveUp = 64, kEmote = 128, kFlee = 256,
                          kFollow = 512, kEvade = 1024, kFleeHurt = 2048;
}

/// Many creatures share one.
struct Mind {
    std::vector<MindSkill> skills;     ///< as in the file
    uint32_t can = 0;                  ///< bits of does::
    // Inches; 0 = the file does not say.
    float sees = 0;                    ///< from here on it attacks by itself
    float home = 0;                    ///< farther from its place it goes home
    float chase = 0;                   ///< so far it runs after somebody
    float wanders = 0;                 ///< so far from its place it walks about
    float owner = 0;                   ///< farther from its owner it goes back
};

/// How a creature hides or appears.
struct MindShow {
    uint64_t sequence = 0;             ///< the animation, as BookSkill::sequence
    std::vector<SkillPart> parts;      ///< its effects, all from the start on
    bool dissolves = false;            ///< the body is also drawn with other materials, which nothing here shows
};

struct CreatureMind {
    uint32_t id = 0;
    int rank = 0;                      ///< of kFightRanks; an ambient creature is normal
    float size = 1;                    ///< it is drawn so many times as large
    float radius = 0;                  ///< of the place it takes, inches
    float walk = 0, run = 0;           ///< inches a second
    int mind = -1;                     ///< in CreatureMinds::minds
    int hides = -1, appears = -1;      ///< in CreatureMinds::shows
    std::vector<uint32_t> weapon;      ///< the skills of its weapon's bar, in the bar's order
};

struct CreatureMinds {
    std::vector<CreatureMind> creatures;   ///< by id: those with skills or a way to hide or appear
    std::vector<Mind> minds;
    std::vector<MindShow> shows;

    const CreatureMind* find(uint32_t id) const;
    const Mind* mind_of(const CreatureMind& c) const { return c.mind >= 0 ? &minds[size_t(c.mind)] : nullptr; }
    const MindShow* show(int n) const { return n >= 0 ? &shows[size_t(n)] : nullptr; }
};

CreatureMinds read_creature_minds(const cntc::PackSet& packs);

/// Whether some rank has other skills than another.
bool rank_matters(const Mind& mind);

/// A hide or an appearance as a skill, so that what plays skills plays it too.
BookSkill as_skill(const MindShow& show, uint32_t id);

}  // namespace castlemist::skillfx
