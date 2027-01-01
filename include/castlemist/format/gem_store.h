/// @file
/// @brief What the content packs know about the Gem Store: every item, package, story episode and
///        account upgrade it can sell, with the shop's own words and what is inside.
///
/// Prices and what is on sale come from the game's server; nothing here says them.
/// docs/research/gw2-gem-store.md says where each field was found and how it was checked.
/// Reads no window and no archive: the packs come through a callback, on several threads.
#pragma once

#include "castlemist/format/collectibles.h"
#include "castlemist/format/content_object_store.h"
#include "castlemist/format/content_text_names.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace castlemist::gems {

/// No place in a list.
inline constexpr uint32_t kNone = 0xFFFFFFFF;

/// What an offer is, found from the kind of its item and what that unlocks. The names are ours.
enum class Group : uint8_t {
    Outfits, Armor, Backs, Weapons, OtherLooks, Gliders, Mounts, Minis, Toys, Emotes, Tools, Finishers, MailCarriers, JadeAndDoorways, Dyes,
    Home, Boosts, Services, Upgrades, Supplies, Stories, Packages,
};
inline constexpr size_t kGroups = 22;
const char* group_name(Group group);   ///< "Gliders"
const char* group_key(Group group);    ///< for a command line: "gliders"

/// So many of something: a place in GemStore::things, or in GemStore::offers for a package's parts.
struct Many {
    uint32_t at = kNone;
    uint32_t count = 1;
    bool operator==(const Many&) const = default;
};
struct Section {
    uint32_t title_text = 0;    ///< a text number; 0: none
    std::vector<Many> things;
};

/// An item, or what an item unlocks.
struct Thing {
    enum class Kind : uint8_t { Item, Skin, MountSkin, Glider, Outfit, Mini, Novelty, Finisher, MailCarrier, JadeBotSkin, Doorway };
    Kind kind = Kind::Item;
    uint32_t id = 0;                    ///< the web API's id too
    cschema::ContentObjectId place;
    uint32_t name_text = 0;             ///< text numbers; 0: none
    uint32_t about_text = 0;
    uint32_t icon = 0;                  ///< file
    // A skin's.
    uint32_t model = 0;                 ///< file
    uint32_t skin_type = 0;             ///< as an item's type: 0 armor, 2 back, 9 tool, 24 weapon
    uint32_t armor_slot = 0, armor_weight = 0;   ///< cschema::ArmorSlot, cschema::ArmorWeightClass
    // An item's.
    uint32_t rarity = 0;                ///< cschema::ItemRarity
    uint32_t opens = kNone;             ///< the thing it unlocks or looks like
    uint32_t offer = kNone;             ///< the offer that sells it
    std::vector<Section> inside;        ///< what is in it
    bool some = false;                  ///< only some of `inside` comes out: chosen, or by chance

    /// Its chat link; "" for a kind without one.
    std::string link() const;
};
const char* thing_word(Thing::Kind kind);
uint32_t content_type(Thing::Kind kind);

/// The shops an offer is in, as bits. The second is likely that of the Chinese game.
enum Shop : uint8_t { kMainShop = 1, kOtherShop = 2 };

/// One thing the shop can sell. The game stores it once for each shop; here it is one.
struct Offer {
    enum class Kind : uint8_t { Item, Package, Story, Upgrade };
    Kind kind = Kind::Item;
    Group group = Group::Supplies;
    uint32_t id = 0;                    ///< the item's or the story's; 0: it has none
    cschema::ContentObjectId place;     ///< the shop's own object
    uint32_t thing = kNone;             ///< of an item
    uint32_t name_text = 0;             ///< of the rest
    uint32_t headline_text = 0;         ///< "Raven Helm skin is now available!"
    uint32_t about_text = 0;
    uint32_t needs_text = 0;            ///< the game or story it needs
    uint32_t icon = 0;                  ///< file; a package's is that of its first part that has one
    uint8_t shops = 0;                  ///< Shop
    std::vector<Many> parts;            ///< of a package: offers
    std::vector<uint32_t> packages;     ///< the packages it is in
};

struct GemStore {
    std::vector<Offer> offers;          ///< items by id, then packages, stories and upgrades
    std::vector<Thing> things;
    size_t entries = 0;                 ///< the shop's objects they were made of
    std::string error;                  ///< why the list is empty
    bool stopped = false;
    /// The offer of an item; kNone for none.
    uint32_t find_item(uint32_t item) const;
    /// The skins to put on to see it worn, one a slot and all of one weight: its own, or those in
    /// a box or a package. Places in `things`.
    std::vector<uint32_t> worn_skins(const Offer& offer) const;
    /// The outfit an offer gives; kNone for none.
    uint32_t outfit(const Offer& offer) const;
};

/// Reads it all. @p read_pack is called on up to eight threads at once. @p progress gets the
/// number of packs done, on any of them; @p stop is asked before each pack.
GemStore load_gem_store(const cschema::ReadContentPack& read_pack, const std::function<void(size_t)>& progress = {},
                        const std::function<bool()>& stop = {});

using collect::Name;
using collect::shown_name;
struct Names {
    std::vector<Name> offers, things;   ///< each in the order of its list
};
/// The name the program knows already (@p known, by content type and id), else the game's own text.
Names name_gem_store(const GemStore& all, const cmap::TextSource& texts,
                     const std::function<std::string(uint32_t type, uint32_t id)>& known = {}, const std::function<bool()>& stop = {});

/// Whether a text only holds the place of one that is not written yet: "[[1123203]]".
bool is_placeholder(const std::string& text);

} // namespace castlemist::gems
