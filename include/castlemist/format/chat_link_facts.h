/// @file
/// @brief What the numbers in a build link and in a WvW objective link stand for, read from the
///        content packs: palette numbers, specializations, pets and objectives.
/// @ingroup format
///
/// load_link_list() (chat_link_list.h) gathers it while it reads the packs. Where each fact
/// lies in an object and how it was checked: docs/research/gw2-chat-links.md.
#pragma once

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace castlemist::chat {

/// The content types a link names that have no list of their own.
inline constexpr uint32_t kColorType = 9, kPetType = 10, kGliderType = 23, kDoorwayType = 42, kMapType = 45, kPaletteType = 65,
                          kObjectiveType = 82, kSpecializationType = 386;

/// The legends of a build link are 1 to this.
inline constexpr uint8_t kLegends = 8;
struct Legend {
    const char* name;   ///< "Legendary Dragon Stance"
    uint32_t skill;     ///< the skill that takes it up
};
const Legend* legend(uint8_t code);   ///< nullptr: none

/// Never changes once built.
struct LinkFacts {
    enum class Use : uint8_t { Elite = 0, Heal = 2, Utility = 17 };
    struct Skill {
        uint16_t palette = 0;
        uint8_t profession = 0;   ///< as in a build link; 0: any
        uint8_t legend = 0;       ///< of a revenant's skill that depends on it; 0: whatever it is
        Use use = Use::Utility;
        uint32_t skill = 0;       ///< its id
        auto operator<=>(const Skill&) const = default;
    };
    struct Specialization {
        uint32_t id = 0;
        std::array<uint32_t, 9> traits{};   ///< the ones to pick from: three columns of three, from the top
    };
    struct Text {
        uint32_t id = 0, text = 0;   ///< a pet and the number of its name's text
    };
    struct Objective {
        uint32_t id = 0;
        uint32_t map = 0;    ///< 0: it is in more than one map, or the files do not say
        uint32_t text = 0;   ///< what it is ("Tower")
        uint32_t area = 0;   ///< the name of the place; 0: none
    };

    std::vector<Skill> skills;                     ///< by palette number, profession, legend
    std::vector<Specialization> specializations;   ///< by id
    std::vector<Text> pets;                        ///< by id
    std::vector<Objective> objectives;             ///< by id
    /// By the item of an upgrade: the text it adds to the name of what holds it ("of the Berserker").
    std::unordered_map<uint32_t, uint32_t> suffixes;

    /// The entry of palette number @p palette for a build's profession and legend; nullptr: none.
    const Skill* skill(uint16_t palette, uint8_t profession, uint8_t legend = 0) const;
    /// Whether the legend decides what palette number @p palette is for this profession.
    bool by_legend(uint16_t palette, uint8_t profession) const;
    const Specialization* specialization(uint32_t id) const;
    const Text* pet(uint32_t id) const;
    const Objective* objective(uint32_t id) const;
};

} // namespace castlemist::chat
