/// @file
/// @brief What a window has picked, as the wiki button needs to know it (wiki_pages.h).
/// @ingroup ui

#pragma once

#include <cstdint>
#include <string>

namespace castlemist::ui::shell {

enum class WikiKind : uint8_t {
    None,
    Item, Skin, Skill, Trait, Achievement, MapPoint,       ///< the wiki has their numbers
    Recipe, Outfit, Mini, MountSkin, Glider, Novelty,      ///< found by their item, or by name
    Book, Creature, Map, Quest, Story, Title, Mastery,     ///< found by name
    Emote,                                                 ///< the page of all emotes, or of all finishers
};

struct WikiThing {
    WikiKind kind = WikiKind::None;
    uint32_t number = 0;   ///< its game number; for a skill also that of an effect
    std::string name;      ///< as the game has it in English; "" when it has none, or a locked one
    /// The number of what belongs to it: the item that gives or teaches it, or that a recipe
    /// makes; for a title the achievement that gives it. 0: not known.
    uint32_t other = 0;
    bool operator==(const WikiThing&) const = default;
};

/// The kind of an object of the game's content type @p type; None for one the wiki is not asked about.
WikiKind wiki_kind_of(uint32_t type);

} // namespace castlemist::ui::shell
