#pragma once
/// @file
/// @brief The skill bar of the game: which skill sits in which place for a profession, its
///        specialization, its traits, its weapons, its element or legend and the boons it has.
///
/// The game keeps a bar as a list of choices for every place, and the first choice whose rules
/// all hold is the skill. This file reads those lists into a small table and picks from it. The
/// fields: docs/research/gw2-skill-effects.md, "The skill bar". No window, no game files here.
/// @ingroup skillfx

#include "castlemist/format/chat_link.h"
#include "castlemist/format/cntc_pack.h"

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace castlemist::skillfx {

inline constexpr uint8_t kAnyState = 23, kAnyWeapon = 24, kNoWeapon = 25;

/// Where on the bar, as the game counts.
namespace bar_place {
inline constexpr uint8_t kElite = 0, kHeal = 2, kWeapon = 3, kPet = 8, kKey = 9, kUtility = 17;
/// The heal of a body that is not the own one (a tornado); its three utilities and its elite follow.
inline constexpr uint8_t kFormHeal = 18;
}  // namespace bar_place

/// The states the rules of a bar name by number.
namespace bar_state {
inline constexpr uint8_t kNone = 0, kFire = 1, kWater = 2, kAir = 3, kEarth = 4, kShroud = 7;
inline constexpr uint8_t kAdrenaline = 9;            ///< one bar full; two and three follow
inline constexpr uint8_t kForceReady = 12, kAvatar = 13;
inline constexpr uint8_t kLegend = 15;               ///< Dragon, Assassin, Dwarf, Demon, Renegade, Centaur, Alliance, Entity
inline constexpr uint8_t kLegends = 8;
}  // namespace bar_state

/// One skill a place can show, and when.
struct BarChoice {
    uint32_t skill = 0;
    uint32_t buff = 0;    ///< only while this boon or the like is on
    uint32_t after = 0;   ///< only as the next step of this skill's chain
    uint32_t trait = 0;
    uint8_t state = kAnyState, second = kAnyState;   ///< a weaver's two elements hold either way round
    uint8_t main = kAnyWeapon, off = kAnyWeapon;     ///< the weapon in the hand
    uint8_t spec = 0;
};
struct BarSlot {
    uint8_t profession = 0;   ///< 0 for everybody
    uint8_t place = 0;
    std::vector<BarChoice> choices;
};
struct Bar {
    uint32_t id = 0;
    uint8_t kind = 0, weapon = kAnyWeapon;
    std::vector<BarSlot> slots;
    const BarSlot* slot(uint8_t profession, uint8_t place) const;
};

struct BarSpec {
    uint8_t id = 0, profession = 0;
    bool elite = false;
    uint32_t name = 0;               ///< a text id
    std::vector<uint32_t> minors;    ///< the traits that come with it
    std::vector<uint32_t> majors;    ///< those to pick from: three columns of three, each from the top
};
/// Something to put into the heal, a utility or the elite place.
struct BarPick {
    uint32_t bar = 0;
    uint8_t profession = 0, place = 0;
    bool race = false;   ///< a skill of a people, not of the profession
};
/// What a hand holds in a kit or a form.
struct BarHeld {
    uint32_t skin = 0;
    uint32_t model = 0;                ///< a file; 0: the files name a skin without a model
    uint8_t weapon = kAnyWeapon;       ///< its weapon type; 17 and 18 are bundles
    char stance = 0;                   ///< the letter of its animations, 0 = the weapon type's
    bool left = false;                 ///< the left hand holds it
    bool operator==(const BarHeld&) const = default;
};
/// A kit, a shroud, a tome: a skill that changes the bar until it is left again.
struct BarForm {
    uint32_t enter = 0;                ///< the skill that starts it
    std::vector<uint32_t> buffs;       ///< on as long as it lasts
    uint8_t state = bar_state::kNone;  ///< the state it sets
    uint32_t bar = 0;                  ///< the skills in it; 0 when only the rules' answers change
    BarHeld main, off;
    uint32_t creature = 0;             ///< another body instead of the own one
    float size = 0;                    ///< how large that stands, 0 = as the creature does
    bool times_own = false;            ///< @c size is times the creature's own
    std::vector<uint32_t> looks;       ///< the boons whose effects are seen on the body meanwhile
    /// The own weapons are away.
    bool takes_hands() const { return bar || state || creature || main.skin || off.skin; }
};
struct BarPet {
    uint32_t id = 0, name = 0;         ///< @c name is a text id
    uint32_t bar = 0, merged = 0;      ///< its own skill, and those of a ranger at one with it
};
/// The key an engineer gets for a skill: the skill itself, or a bar to pick it from.
struct BarBelt {
    uint32_t skill = 0, bar = 0;
};

/// What the player chose.
struct BarSetup {
    uint8_t profession = 1, spec = 0;
    /// The trait lines, as in a build link. The third one is @c spec's whenever there is one.
    std::array<chat::BuildLink::Spec, 3> lines{};
    bool in_water = false;
    uint8_t main = kNoWeapon, off = kNoWeapon;
    uint8_t state = bar_state::kNone, second = bar_state::kNone;   ///< @c second: a weaver's other element, a revenant's other legend
    std::vector<uint32_t> buffs;
    uint32_t form = 0;                 ///< the @c enter of a BarForm, 0 for none
    uint32_t pet = 0;
    std::array<uint32_t, 5> picks{};   ///< bars: heal, three utilities, elite
    bool operator==(const BarSetup&) const = default;
};
/// The bar as it shows; 0 is an empty place.
struct BarView {
    std::array<uint32_t, 5> weapon{}, picks{}, keys{};
    bool operator==(const BarView&) const = default;
};

struct SkillBars {
    std::vector<Bar> bars;                    ///< by id
    std::vector<BarSpec> specs;               ///< by profession, as the game lists them
    std::vector<BarPick> picks;
    std::vector<BarForm> forms;
    std::vector<BarPet> pets;
    std::map<uint32_t, BarBelt> belts;
    std::map<uint8_t, uint32_t> weapon_bars;  ///< by weapon type
    std::array<uint32_t, 10> key_bars{};      ///< by profession; a revenant has one for each legend
    std::set<uint32_t> spec_traits;           ///< any other trait is a training everybody has
    std::map<uint32_t, uint32_t> trait_buffs; ///< by trait: the boon it is on the character, when a rule asks for that
    std::map<uint32_t, uint32_t> trait_keys;  ///< by trait: the skill it puts on the locked key of its column
    std::set<uint32_t> on_land, in_water;     ///< where a skill can be used
    std::map<uint32_t, uint32_t> boon_names;  ///< text ids, of the boons the rules ask for

    bool empty() const { return bars.empty(); }
    const Bar* bar(uint32_t id) const;
    const BarSpec* spec(uint8_t id) const;
    const BarForm* form(uint32_t enter) const;
    /// The traits that are on: those picked, and those that come with a line.
    std::vector<uint32_t> traits(const BarSetup& s) const;

    /// The skill of a place on one bar, 0 for none.
    uint32_t pick(uint32_t bar, uint8_t place, const BarSetup& s) const;
    BarView view(const BarSetup& s) const;

    /// The weapon types a hand can hold. In water there is only one for both hands.
    std::vector<uint8_t> weapons(const BarSetup& s, bool off_hand) const;
    /// What can go to the heal, a utility or the elite place: the bar and the skill it shows now.
    std::vector<std::pair<uint32_t, uint32_t>> choices(const BarSetup& s, uint8_t place) const;
    /// The states this bar has (elements, adrenaline, legends), none when it has no such thing.
    std::vector<uint8_t> states(const BarSetup& s) const;
    /// The skill that brings an element or a legend, 0 for any other state.
    uint32_t state_skill(const BarSetup& s, uint8_t state) const;
    /// The boons and the like that change a skill of this bar, those that are on among them.
    std::vector<uint32_t> buffs(const BarSetup& s) const;
    /// The kits and forms the skills of this bar start, by the skill.
    std::vector<uint32_t> forms_of(const BarSetup& s) const;

    /// Makes a setup whole: trait lines and weapons it can have, picks that exist, a state of its own.
    void settle(BarSetup& s) const;
    /// What playing @p skill from the bar changes: a kit in or out, an element, a legend. False for nothing.
    bool step(BarSetup& s, uint32_t skill) const;
};

/// A weapon type that takes both hands.
bool two_handed(uint8_t weapon);

SkillBars read_skill_bars(const cntc::PackSet& packs);

}  // namespace castlemist::skillfx
