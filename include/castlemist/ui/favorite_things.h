/// @file
/// @brief The things of the list windows as favorites: the kinds favorites.json has for them, and
///        what a window needs to show one of them again.
///
/// A window's tool has two functions for it: picked_thing() is what its star is of, and
/// show_favorite() picks such a thing again. That one can be asked before the list is read; the
/// tool then keeps it in a FavoriteWait. Collectibles has its own kinds (shell_collectibles.h).
#pragma once

#include "castlemist/character/favorites_store.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace castlemist::ui::shell {

/// The windows a favorite opens in.
enum class FavoriteHome : uint8_t {
    Nowhere, Files, Collectibles, GemStore, ArmorSets, Npcs, Achievements, Books, Dialogs, Recipes, Stories, Transformations,
    SkillPreview, ChatLinks, Music, SpokenLines, Mounts, Emotes,
};
/// "Gem Store"; "" for Nowhere and Files.
const char* favorite_home_name(FavoriteHome home);

namespace favorite {
// Never change one: favorites.json has them.
inline constexpr char kGemItem[] = "gem-item", kGemPackage[] = "gem-package", kGemStory[] = "gem-story", kGemUpgrade[] = "gem-upgrade";
inline constexpr char kArmorSet[] = "armor-set", kNpc[] = "npc";
inline constexpr char kAchievement[] = "achievement", kTitle[] = "title", kMastery[] = "mastery", kMasteryPoint[] = "mastery-point";
inline constexpr char kBook[] = "book", kDialog[] = "dialog";
inline constexpr char kRecipe[] = "recipe", kMaterial[] = "material", kCurrency[] = "currency", kGuildUpgrade[] = "guild-upgrade", kDecoration[] = "decoration";
inline constexpr char kStory[] = "story", kQuest[] = "quest";
inline constexpr char kTransformation[] = "transformation", kSkill[] = "skill";
inline constexpr char kItem[] = "item", kSkin[] = "skin", kMapPoint[] = "map-point", kTrait[] = "trait";
inline constexpr char kMusic[] = "music", kSpokenLine[] = "spoken-line", kVoice[] = "voice";
inline constexpr char kJadeBot[] = "jade-bot", kMailCarrier[] = "mail-carrier", kMagicDoor[] = "magic-door", kFishingRod[] = "fishing-rod", kGatheringTool[] = "gathering-tool",
                      kFinisher[] = "finisher", kEmote[] = "emote";
} // namespace favorite

/// Where a kind opens; Nowhere for one this Castlemist does not know.
FavoriteHome favorite_home(const std::string& kind);
/// "Mount skin" for "mount-skin", "NPC", "Gem Store item"; "File" for a file.
std::string favorite_kind_word(const std::string& kind);
/// Which of the main list's pictures stands for a kind that has none of its own, as a place in
/// CategoryIcons.all; -1: none does.
int favorite_kind_icon(const std::string& kind);

/// The game counts some things from 0, and the store takes no 0. That one is kept as this number.
inline constexpr int64_t kFavoriteZero = 0x7FFFFFFF;
inline int64_t favorite_id(uint32_t number) { return number ? int64_t{number} : kFavoriteZero; }
inline uint32_t favorite_number(int64_t id) { return id == kFavoriteZero ? 0 : static_cast<uint32_t>(id); }
/// A number for a thing the game gives none, made of words that stay the same.
int64_t favorite_id_of_words(std::string_view words);
/// Whether the thing's number says something to a user: not one made of words.
bool favorite_has_number(const std::string& kind);

character::FavoriteThing favorite_thing(const char* kind, int64_t id, std::string name, uint32_t picture = 0);

/// A thing a window was asked to show: it waits until the list is read.
class FavoriteWait {
public:
    using Want = std::pair<std::string, int64_t>;   ///< kind, id
    void ask(std::string kind, int64_t id) { want_ = Want{std::move(kind), id}, gone_.clear(); }
    /// What was asked for, once.
    std::optional<Want> take() { return std::exchange(want_, std::nullopt); }
    /// The list is there and does not have it.
    void missing(const Want& want);
    /// "Book 12 is not in your game files any more."; "" when nothing is missing.
    const std::string& gone() const { return gone_; }
    void clear() { want_.reset(), gone_.clear(); }

private:
    std::optional<Want> want_;
    std::string gone_;
};

} // namespace castlemist::ui::shell
