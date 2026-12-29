#ifndef CASTLEMIST_ARMOR_SETS_H
#define CASTLEMIST_ARMOR_SETS_H

// Armor sets: the game's armor skins grouped into the sets players know ("Draconic", heavy:
// helm, shoulders, coat, gloves, legs, boots). The dat has no "armor set" object, so a set is
// found three ways and each set records which ways found it:
//   - by name: the skins' game names with the slot word taken off ("Draconic Helm" -> "Draconic")
//   - by internal name: the appearance token, which decodes to <set code>i<slot letter>
//   - by the game's own groupings: armor boxes, type-317 lists ("unlock lists") and the
//     rewards of achievements
// Everything here is pure: it works on plain facts (Inputs), with no dat, no window and no
// Slint. inputs_from_content_map() fills those facts from the loaded content map.
// How the sets are made: docs/research/gw2-armor-skins-and-dyes.md.

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "castlemist/format/composite.h"
#include "castlemist/format/content_map.h"

namespace castlemist::armor {

/// Slot and weight numbers are the dat's own (cmap::ArmorSkinFacts).
enum Slot : uint8_t { Coat = 0, Leggings = 1, Gloves = 2, Helm = 3, HelmAquatic = 4, Boots = 5, Shoulders = 6 };
enum Weight : uint8_t { Clothing = 0, Light = 1, Medium = 2, Heavy = 3 };
constexpr size_t kSlotCount = 7;
/// The six slots of a full set, in the order a set page lists them. The aquatic helm is
/// extra: it never counts toward a full set and is never worn with the land helm.
inline constexpr std::array<uint8_t, 6> kLandSlots = {Helm, Shoulders, Coat, Gloves, Leggings, Boots};

/// "Coat", "Leggings", "Gloves", "Helm", "HelmAquatic", "Boots", "Shoulders": the slot strings a
/// character manifest uses. "" for an unknown slot.
const char* slot_name(uint8_t slot);
/// "Clothing", "Light", "Medium", "Heavy"; "" for an unknown weight.
const char* weight_name(uint8_t weight);
/// The other way round, case-insensitive; 0xFF when it is not one.
uint8_t weight_from_name(std::string_view name);

/// A token as its internal name ("dragonih"); "" when it does not decode.
std::string token_code(uint64_t token);
/// What a piece's internal name says: the set code ("dragon") and whether the name ends in
/// "i" + a slot letter (b boots, c coat, g gloves, h helm, l legs, s shoulders).
struct CodeParts {
    std::string stem;
    char slot_letter = 0;
    bool ok = false;
};
CodeParts split_code(const std::string& code);

/// The ways a set was found (ArmorSet::found_by).
enum Found : uint32_t {
    FoundName = 1,          ///< one name stem covers the whole set
    FoundInternalName = 2,  ///< one internal set code covers the whole set
    FoundBox = 4,           ///< an armor box grants it (ArmorSet::boxes)
    FoundUnlockList = 8,    ///< a type-317 list names it (ArmorSet::lists)
    FoundAchievement = 16,  ///< an achievement's rewards lead to it (ArmorSet::achievements)
};
/// "Name", "Internal", "Box", "List", "Achievement" for each bit set, in that order.
std::vector<std::string> found_names(uint32_t found_by);

/// An armor box: a container item and the armor skins of the items inside it.
struct Box {
    uint32_t item = 0;
    std::vector<uint32_t> skins;
};

/// Everything the grouping reads. Names are optional: without them sets still form by
/// internal name and are shown by their code.
struct Inputs {
    std::vector<cmap::ArmorSkinFacts> skins;
    std::vector<Box> boxes;
    std::vector<cmap::SkinList> lists;
    std::vector<cmap::AchievementSkins> achievements;
    std::vector<uint32_t> outfit_skins;  ///< skins that outfits point at: left out of the sets
    std::unordered_map<uint32_t, std::string> names;  ///< skin id -> game name
};

/// The facts from the loaded content map (empty without one). `names` as read_skin_names()
/// returns them; skins it has no name for get the one in the game's own text, if any. Builds the content map's reverse index on first use.
/// Threads: this reads the content map, so call it on the UI thread, or on a worker that
/// holds the content map's reader guard (ui/content_map_service.h
/// acquire_content_map_reader) for the whole call: a rebuild must not run under it. The
/// Inputs and the Catalogue made from them are plain copies and may then go to any thread.
Inputs inputs_from_content_map(std::unordered_map<uint32_t, std::string> names = {});

/// The skin names of a content_names.tsv ("type<TAB>id<TAB>name" lines; type 66 = skin).
/// Empty when the file is missing; rows without a name are skipped.
std::unordered_map<uint32_t, std::string> read_skin_names(const std::filesystem::path& tsv);

/// A name without its slot word: "Draconic Helm" -> "Draconic", "Mantle of Koda" -> "Koda",
/// "Ancient Canthan Medium Boots" -> "Ancient Canthan", "Warden Coat (Heavy)" -> "Warden".
/// `slot_words` are the slot words in lower case (learn_slot_words()); a name that has none
/// keeps all its words.
std::string name_stem(std::string_view name, const std::vector<std::string>& slot_words);
/// The slot words of each slot: the last word of at least two of that slot's names, and the
/// first word of an "X of Y" name ("Mantle of Koda" teaches "mantle", never "koda").
std::array<std::vector<std::string>, kSlotCount> learn_slot_words(const Inputs& in);

struct Piece {
    uint32_t skin_id = 0;
    std::string name;  ///< game name, "" when unnamed
    std::string code;  ///< internal name, "" without a token
    uint64_t token = 0;                      ///< 0 = no model
    std::array<uint32_t, 4> default_dyes{};  ///< dye colour ids, 0 = none
    uint32_t sibling = 0;
    uint8_t races = 0;  ///< cmap::ArmorSkinFacts::races: the races that may wear it, 0 = all
};

/// One slot of a set: the piece shown by default and the others that fit the same slot
/// (reskins that share a look, "Bloodstained" variants, pieces a name group added).
struct SetSlot {
    uint8_t slot = 0;
    Piece primary;
    std::vector<Piece> alternates;
};

/// A set in another weight. ArmorSet::also_in: the same set there. ArmorSet::same_box: a set
/// that only shares a box or list with this one.
struct AlsoIn {
    uint8_t weight = 0;
    std::string key;
};

/// One name of a set whose pieces go by several names. The cultural sets share one internal
/// code between four races: "cultlab" is Adept (asura), Invoker's (charr), Sheepskin (norn)
/// and Snapdragon (sylvari), each with its own skins and default dyes.
struct Variant {
    std::string name;
    std::vector<uint32_t> skins;  ///< one per ArmorSet::slots entry: this name's skin there, 0 = none
    uint8_t races = 0;            ///< the race bits its pieces share (cmap::kRaceAsura..); 0 = any race
};
/// The race bit of "Norn", "NornFemale", ...; 0 when it is not a playable race.
uint8_t race_bit(std::string_view race);
/// "Asura", "Charr", ... for each bit set.
std::vector<std::string> race_bit_names(uint8_t bits);

struct ArmorSet {
    /// "<code>.<w>" (the internal code that covers the most slots), "n.<name>.<w>",
    /// "skin<id>", "box<item>.<w>", "list<guid>.<w>" or "ach<id>.<w>". It changes only when
    /// the game regroups the set's skins.
    std::string key;
    std::string display_name;  ///< the commonest name stem; "" when no piece is named (show `code`)
    std::string code;          ///< the internal set code; "" for a set with no token
    std::vector<std::string> other_names;  ///< other name stems in the set (reskins)
    uint8_t weight = 0;
    std::vector<SetSlot> slots;  ///< filled slots only, in kLandSlots order, then HelmAquatic
    uint32_t found_by = 0;
    std::vector<uint32_t> boxes;         ///< box item ids
    std::vector<std::string> lists;      ///< list GUIDs, 32 hex digits
    std::vector<uint32_t> achievements;  ///< achievement ids
    /// The names with three or more pieces, when there are two or more; the first is
    /// display_name's. Empty for a set with one name. A slot a name has no piece for takes
    /// the piece marked for the name's race when there is one.
    std::vector<Variant> variants;
    /// The same set in another weight: joined by sibling records or by the same name, and
    /// only when the other set points back.
    std::vector<AlsoIn> also_in;
    /// Sets of other weights that came in the same box or list, when that box or list holds
    /// exactly one set per weight. Leaves out the sets already in also_in.
    std::vector<AlsoIn> same_box;
    /// Set by mark_races(): the Composite races that have every piece ("HumanMale", ...).
    /// Empty before it runs.
    std::vector<std::string> races;
    bool race_limited = false;  ///< mark_races(): some race is missing a piece

    const SetSlot* slot(uint8_t slot) const;
    /// The variant with this name (case-insensitive), nullptr when there is none.
    const Variant* variant(std::string_view name) const;
    /// The variant a race gets when none is asked for: the one whose pieces are marked for
    /// that race ("Norn", "NornFemale"); nullptr when the data does not say.
    const Variant* variant_for_race(std::string_view race) const;
    int land_pieces() const;  ///< 0..6: how many of the six land slots are filled
    bool complete() const { return land_pieces() == 6; }
    /// What a list shows: the display name, else the code, else the key.
    const std::string& label() const;
};

struct Catalogue {
    std::vector<ArmorSet> sets;  ///< by label, then weight
    size_t skins = 0;            ///< armor skins read
    size_t ungrouped = 0;        ///< skins with no usable slot
    size_t outfit_skins = 0;     ///< skins left out because an outfit points at them

    const ArmorSet* find(std::string_view key) const;
    /// A set by its name or code (case-insensitive, also the other names) and weight;
    /// `weight` 0xFF = any, and then the first match by weight Heavy, Medium, Light, Clothing.
    const ArmorSet* find_named(std::string_view name, uint8_t weight = 0xFF) const;
};

/// Groups the skins into sets (milliseconds for the ~4,800 skins of the live game). Every
/// group is returned, single pieces too; filter() decides what a list shows.
Catalogue group(const Inputs& in);

/// Fills ArmorSet::races / race_limited from the Composite: a race has a piece when its
/// file data (or the race it shares armor with, variantRefRace) holds the piece's token.
void mark_races(Catalogue& cat, const composite::Composite& comp);
/// Whether `race` ("HumanMale") has a model for `token`.
bool race_has_piece(const composite::Composite& comp, const std::string& race, uint64_t token);

/// What a list shows. The default lists full sets, partial sets (3 to 5 pieces) and
/// town clothes, in every weight.
struct Filter {
    std::string text;  ///< matches the name, the other names, the code and piece names; "" = all
    uint32_t weights = 0xF;      ///< bit per Weight
    bool complete_only = false;  ///< only sets with all six land pieces
    int min_pieces = 3;          ///< fewer land pieces than this are single items, not sets
    uint32_t found_by = 0;       ///< only sets found one of these ways; 0 = any
};
std::vector<const ArmorSet*> filter(const Catalogue& cat, const Filter& f);

} // namespace castlemist::armor

#endif // CASTLEMIST_ARMOR_SETS_H
