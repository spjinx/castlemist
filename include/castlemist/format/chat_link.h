#ifndef CHAT_LINK_H
#define CHAT_LINK_H

/// @file
/// @brief Guild Wars 2 chat links: reads every kind the game's program knows and writes those
///        that make sense outside of it.
/// @ingroup format
///
/// A chat link is "[&" + base64(payload) + "]" (the wrapper is optional on input). The payload's
/// first byte is the kind, 0x00 to 0x10; what follows is little endian and depends on the kind.
/// docs/research/gw2-chat-links.md has each layout, how it was found and what is proven.
///
/// Nothing here needs the archive: the ids stay ids. chat_link_words.h puts them into words.
///
/// Some links carry the keys of locked texts. Their values stay in Decoded for
/// chat_link_texts.h alone: no field, report or written link has them.

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::chat {

/// The kinds, by first byte.
enum Header : uint8_t {
    kChannelLink = 0x00, kCoinLink = 0x01, kItemLink = 0x02, kTextLink = 0x03, kPointLink = 0x04, kPvpGameLink = 0x05,
    kSkillLink = 0x06, kTraitLink = 0x07, kUserLink = 0x08, kRecipeLink = 0x09, kSkinLink = 0x0A, kOutfitLink = 0x0B,
    kObjectiveLink = 0x0C, kBuildLink = 0x0D, kAchievementLink = 0x0E, kWardrobeLink = 0x0F, kTravelLink = 0x10,
};
inline constexpr uint8_t kHeaders = 0x11;   ///< the game refuses this first byte and those after it
/// "Coin", "Build template"; "" for a first byte the game does not know.
const char* header_name(uint8_t header);

/// One decoded field: a human label and its numeric value. `is_id` marks values
/// that are meaningful ids the user might want to look up (item/skill/skin/...).
struct Field {
    std::string label;
    uint64_t value = 0;
    bool is_id = false;
};

/// A piece of a text link: a text by its number, words that stand in the link, or a number.
struct TextPiece {
    enum class Kind : uint8_t { Text, Words, Number };
    Kind kind = Kind::Text;
    uint8_t depth = 0;        ///< 0: shown itself; 1: fills a place in the text before it
    uint32_t text = 0;        ///< Text: its number in the game's texts
    uint64_t key = 0;         ///< Text: its key, 0 for none. Never shown.
    uint64_t number = 0;      ///< Number
    std::u16string words;     ///< Words
};

struct BuildLink {
    struct Spec {
        uint8_t id = 0;                      ///< 0: none
        std::array<uint8_t, 3> picks{};      ///< by column: 0 none, 1 top, 2 middle, 3 bottom
        bool operator==(const Spec&) const = default;
    };
    uint8_t profession = 0;                  ///< 1 to 9 (profession_name)
    std::array<Spec, 3> specs{};
    /// Palette numbers: heal, three utilities, elite; each on land, then under water.
    std::array<uint16_t, 10> skills{};
    /// A ranger's pets and a revenant's legends, with the skills of the legends not in use.
    std::array<uint8_t, 16> own{};
    std::vector<uint16_t> weapons;           ///< weapon_name
    std::vector<uint32_t> variants;          ///< skills picked in the place of a weapon's own
    /// False: a link from before June 2023, which ends before the two lists. It is written the same
    /// way again as long as both are empty.
    bool lists = true;
    bool operator==(const BuildLink&) const = default;

    static constexpr uint8_t kRanger = 4, kRevenant = 9;
    static constexpr size_t kMostWeapons = 8, kMostVariants = 64;
    /// Pet or legend @p i: two on land, two under water.
    uint8_t companion(size_t i) const { return own[i]; }
    /// A palette number: three on land, three under water. A revenant's.
    uint16_t inactive(size_t i) const { return static_cast<uint16_t>(own[4 + 2 * i] | own[5 + 2 * i] << 8); }
    void set_inactive(size_t i, uint16_t palette);
};

/// A wardrobe or travel template: skins with their dyes.
struct LookLink {
    static constexpr uint16_t kNoDye = 1;    ///< Dye Remover
    struct Slot {
        uint16_t skin = 0;                   ///< 0: none
        std::array<uint16_t, 4> dyes{kNoDye, kNoDye, kNoDye, kNoDye};
        bool operator==(const Slot&) const = default;
    };
    uint8_t header = kWardrobeLink;          ///< or kTravelLink
    std::vector<Slot> slots;                 ///< as many as look_slots(header)
    uint16_t shown = 0;                      ///< bit i: slot i is shown
    bool operator==(const LookLink&) const = default;
};
struct LookSlot {
    const char* name;
    uint32_t type;   ///< the content type of its skin
    bool dyes;       ///< the link has four dyes for it
};
/// The slots in the order of a link: 15 of a wardrobe template, 12 of a travel template.
std::span<const LookSlot> look_slots(uint8_t header);

struct UserLink {
    std::array<uint8_t, 16> guid{};          ///< as the link has it
    std::u16string name;
};

/// The texts an item link can carry a key for, in the order of the link.
enum class ItemText : uint8_t { Name, Description, Suffix, Upgrade1, Upgrade2 };
inline constexpr size_t kItemTexts = 5;
const char* item_text_name(ItemText text);   ///< "the item's name"

/// @brief A decoded chat link: its type, its field breakdown, and the id worth searching.
struct Decoded {
    bool ok = false;
    std::string error;

    uint8_t header = 0;
    std::string type;                 // "Item", "Skill", "Build template", ...
    std::vector<Field> fields;        // the numbers of a link that is not a template
    std::vector<uint8_t> raw;         // the base64-decoded payload bytes
    /// Why the game would not take the link, though it reads here ("It is too short."); "".
    std::string refused;

    /// The single id most worth searching (0 = none/not applicable), plus a
    /// label for it. For item links this is the item id, for skill/trait/map/
    /// recipe/skin/outfit/achievement it is that entity id.
    uint32_t primary_id = 0;
    std::string primary_label;

    std::vector<TextPiece> texts;      ///< of a text link
    std::optional<BuildLink> build;
    std::optional<LookLink> look;
    std::optional<UserLink> user;
    std::array<uint8_t, 16> game{};    ///< of a PvP game link
    uint8_t item_keys = 0;             ///< bit i: the link says it has a key for ItemText i
    std::vector<uint64_t> key_values;  ///< of item_keys, in order. Never shown.
    std::vector<std::pair<uint32_t, uint32_t>> secret;   ///< where raw has keys: from, to

    /// Whether the link carries a text's key.
    bool has_keys() const { return !secret.empty(); }
};

/// Standard base64 decode (ignores whitespace, tolerates missing '=' padding).
std::vector<uint8_t> base64_decode(const std::string& in);

/// Decode a chat link. Accepts "[&....]", "&....", or a bare "....".
Decoded decode(const std::string& text);

/// The chat link for one game id, e.g. encode_id(0x02, 46762) = "[&AgGqtgAA]".
/// An item link (0x02) carries quantity 1 and no skin/upgrades; the other
/// single-id links (PoI, skill, trait, recipe, skin, outfit, achievement) carry
/// the id as a u32; a text link (0x03) the text's number in units. Empty for
/// any other header -- coin, user, WvW and template links are not one id.
std::string encode_id(uint8_t header, uint32_t id);

/// An item link's parts: how many, and what the item looks like and holds. 0: not given.
struct ItemLink {
    uint32_t item = 0;
    uint8_t quantity = 1;
    uint32_t skin = 0;
    uint32_t upgrade1 = 0, upgrade2 = 0;   ///< item ids
    bool operator==(const ItemLink&) const = default;
};

/// The link of an item with its parts. Empty when an id does not fit in the three bytes a link has for it.
std::string encode_item(const ItemLink& item);
/// The parts of a decoded item link; nullopt for any other link.
std::optional<ItemLink> item_of(const Decoded& d);

std::string encode_coin(uint32_t copper);
/// The payload of a text link: the number, and the key when it is not 0.
std::vector<uint8_t> text_payload(uint32_t text, uint64_t key = 0);
std::string encode_objective(uint32_t objective, uint32_t map);
std::string encode_channel(uint8_t channel);
/// Empty for too many weapons or skills.
std::string encode_build(const BuildLink& build);
/// Empty when it has not as many slots as its kind.
std::string encode_look(const LookLink& look);
/// Any payload as a link.
std::string wrap_link(std::span<const uint8_t> payload);
/// The same link without keys; "" for one that does not read.
std::string without_keys(const Decoded& d);

const char* profession_name(uint8_t code);   ///< by a build's number: 1 "Guardian"; nullptr
const char* weapon_name(uint16_t type);      ///< by a build's number: 5 "Axe"; nullptr
std::span<const uint16_t> weapon_types();    ///< those with a name
/// The chat channel a channel link shows ("Guild 1"); nullptr for a number the game refuses.
const char* channel_name(uint8_t channel);
/// "10 gold 2 silver 3 copper".
std::string coin_words(uint32_t copper);
/// The 16 bytes as the web API writes them.
std::string guid_text(const std::array<uint8_t, 16>& guid);
/// The kinds whose links the game no longer shows, as the wiki reports.
bool no_longer_shown(uint8_t header);

/// Multi-line human-readable report (CRLF terminated lines) for a text control: the numbers,
/// and the bytes with those of a key left out.
std::string to_report(const Decoded& d);

} // namespace castlemist::chat

#endif // CHAT_LINK_H
