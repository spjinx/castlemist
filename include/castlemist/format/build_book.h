/// @file
/// @brief What a player's build is made of, read from the content packs, and the rules a build link
///        follows: which specializations, traits, skills, pets, legends and weapons go together.
/// @ingroup format
///
/// read_build_book() reads the packs once. The functions below it change a chat::BuildLink the way
/// the game's own build window does, so that what comes out is a link the game could have made.
/// Where each fact lies in an object and how it was checked: docs/research/gw2-chat-links.md.
#pragma once

#include "castlemist/format/chat_link.h"
#include "castlemist/format/chat_link_facts.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/content_object_store.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace castlemist::build {

using chat::BuildLink;
using Use = chat::LinkFacts::Use;

struct Spec {
    uint8_t id = 0;
    uint8_t profession = 0;              ///< as in a build link: 1 Guardian ... 9 Revenant
    bool elite = false;
    uint32_t name_text = 0, about_text = 0;
    uint32_t icon = 0, background = 0;   ///< picture files
    std::array<uint32_t, 3> minors{};    ///< traits that come by themselves, from the left
    std::array<uint32_t, 9> majors{};    ///< three columns of three, each from the top
};

/// A heal, utility or elite skill a player of the profession can put on the bar.
struct Skill {
    uint16_t palette = 0;     ///< the number a build link has for it
    uint8_t profession = 0;
    uint8_t legend = 0;       ///< a revenant's: the legend that gives it
    uint8_t spec = 0;         ///< the elite specialization it needs; 0: none
    Use use = Use::Utility;
    bool race = false;        ///< from the character's race, not the profession
    bool water = false;       ///< it works under water
    uint32_t skill = 0;       ///< its id
};

struct Pet {
    uint8_t id = 0;
    uint32_t name_text = 0, about_text = 0;
    uint32_t icon = 0;
    bool land = false, water = false;
};

/// One skill of a weapon's five for one profession.
struct WeaponSkill {
    uint8_t profession = 0;
    uint8_t slot = 0;         ///< 1 to 5
    uint8_t element = 0;      ///< an elementalist's: 1 fire, 2 water, 3 air, 4 earth; 0: any
    uint8_t spec = 0;         ///< only with this specialization; 0: any
    uint8_t other = 0xFF;     ///< only with this weapon type in the other hand; 0xFF: any
    bool nothing = false;     ///< only with nothing in the other hand
    bool land = true, water = true;
    uint32_t skill = 0;
};
/// A weapon as a build link names it: by the number of its skill bar, a palette like the others.
struct Weapon {
    uint16_t palette = 0;
    uint8_t type = 0;                    ///< the weapon skin's type number (0 sword, 1 hammer, ...)
    std::vector<WeaponSkill> skills;     ///< in the order of the files
};

/// Where a skill or trait is in the packs, for its tooltip, and what names it.
struct Source {
    cschema::ContentObjectId at;
    uint32_t name_text = 0, about_text = 0;
    uint32_t icon = 0;                   ///< picture file
};

/// Never changes once read.
struct Book {
    std::vector<Spec> specs;       ///< by profession, in the order of the game's window
    std::vector<Skill> skills;     ///< by palette number, profession, legend
    std::vector<Pet> pets;         ///< by id
    std::vector<Weapon> weapons;   ///< those chat::weapon_name() knows, by palette number
    std::unordered_map<uint32_t, Source> skill_at, trait_at;   ///< the skills and traits named above, by id

    bool empty() const { return specs.empty() || skills.empty(); }
    const Spec* spec(uint8_t id) const;
    /// The skill a palette number stands for; @p legend for a revenant.
    const Skill* skill(uint16_t palette, uint8_t profession, uint8_t legend = 0) const;
    const Pet* pet(uint8_t id) const;
    const Weapon* weapon(uint16_t palette) const;
    /// Whether the profession has skills for the weapon.
    bool can_hold(uint8_t profession, uint16_t palette) const;
};
/// @p packs: tooltip::read_packs(). Their order is what their pointers count by.
Book read_build_book(std::span<const std::shared_ptr<const cntc::Pack>> packs);

/// The places of a build link's skills: 0 heal, 1 to 3 utility, 4 elite.
inline constexpr size_t kSlots = 5;
Use slot_use(size_t slot);
const char* slot_name(size_t slot);   ///< "Heal", "Utility 1"
/// The elite specialization a legend needs; 0: none.
uint8_t legend_spec(const Book& book, uint8_t legend);
/// "Fire" for 1 to 4.
const char* element_name(uint8_t element);

/// The skill on the bar; null for an empty place or a number the files do not have.
const Skill* skill_in(const Book& book, const BuildLink& b, size_t slot, bool water);
bool has_spec(const BuildLink& b, uint8_t spec);

/// A weapon's five skills in this build, a row for each element of an elementalist, else one row.
/// 0: the weapon has none there. @p water: under water.
struct WeaponRow {
    uint8_t element = 0;
    std::array<uint32_t, 5> skills{};
};
std::vector<WeaponRow> weapon_rows(const Book& book, const BuildLink& b, uint16_t weapon, bool water = false);

// ---- what can go where

/// What fits in the third of a build's lines (@p line 2) or in the others, in the game's order.
std::vector<uint8_t> specs_for(const Book& book, const BuildLink& b, size_t line);
/// The skills for a place. None for a revenant's: a legend brings its own, only their order changes.
std::vector<const Skill*> skills_for(const Book& book, const BuildLink& b, size_t slot, bool water);
std::vector<const Pet*> pets_for(const Book& book, bool water);
std::vector<uint8_t> legends_for(const Book& book, const BuildLink& b);
std::vector<uint16_t> weapons_for(const Book& book, uint8_t profession);

// ---- changes, as the game's build window makes them. Each gives a whole build again: what no longer
// fits goes. One that is not allowed changes nothing.

/// An empty build; a revenant starts with two legends, as every one has them.
BuildLink new_build(const Book& book, uint8_t profession);
/// @p spec 0 empties the line. One that is in another line changes places with this one.
BuildLink with_spec(const Book& book, BuildLink b, size_t line, uint8_t spec);
/// @p row 0 to 2 from the top. The one picked already is taken out.
BuildLink with_trait(BuildLink b, size_t line, size_t column, size_t row);
/// @p palette 0 empties the place. One that is in another place changes places with this one.
BuildLink with_skill(const Book& book, BuildLink b, size_t slot, bool water, uint16_t palette);
/// @p place as BuildLink::companion.
BuildLink with_pet(const Book& book, BuildLink b, size_t place, uint8_t pet);
BuildLink with_legend(const Book& book, BuildLink b, size_t place, uint8_t legend);
/// Adds the weapon, or takes it out.
BuildLink with_weapon(const Book& book, BuildLink b, uint16_t weapon);

/// What does not fit together in a build, a plain sentence each; none for a good one. A few links in the
/// world have such a thing: a legend of the elite specialization the build had before.
std::vector<std::string> problems(const Book& book, const BuildLink& b);

/// What was pasted: a build, or one plain sentence why it is none. Needs no archive.
struct Pasted {
    std::optional<BuildLink> build;
    std::string wrong;   ///< "" for a build, and for nothing at all
};
Pasted read_pasted(const std::string& text);
/// Whether the text is a whole build link and nothing else.
bool is_build_link(const std::string& text);

} // namespace castlemist::build
