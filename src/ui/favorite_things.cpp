/// @file
/// @brief The things of the list windows as favorites (favorite_things.h).

#include "castlemist/ui/favorite_things.h"

#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_collectibles.h"

#include <algorithm>
#include <iterator>

namespace castlemist::ui::shell {
namespace {

using Home = FavoriteHome;

struct KindRow {
    const char* kind;
    Home home;
    const char* word;   ///< nullptr: the kind's own word
    const char* icon;   ///< of a category; nullptr: none
    bool number = true;
};
constexpr KindRow kKinds[] = {
    {character::kFileKind, Home::Files, nullptr, nullptr},
    {favorite::kGemItem, Home::GemStore, "Gem Store item", nullptr},
    {favorite::kGemPackage, Home::GemStore, "Gem Store package", nullptr, false},
    {favorite::kGemStory, Home::GemStore, "Gem Store story", nullptr},
    {favorite::kGemUpgrade, Home::GemStore, "Gem Store upgrade", nullptr, false},
    {favorite::kArmorSet, Home::ArmorSets, nullptr, "Models", false},
    {favorite::kNpc, Home::Npcs, "NPC", "Models / Meshes / Models with animation"},
    {favorite::kAchievement, Home::Achievements, nullptr, nullptr},
    {favorite::kTitle, Home::Achievements, nullptr, "Texts / Strings"},
    {favorite::kMastery, Home::Achievements, nullptr, nullptr},
    {favorite::kMasteryPoint, Home::Achievements, nullptr, nullptr},
    {favorite::kBook, Home::Books, nullptr, "Texts / Text / Documentation"},
    {favorite::kDialog, Home::Dialogs, nullptr, "Texts / Strings"},
    {favorite::kRecipe, Home::Recipes, nullptr, nullptr},
    {favorite::kMaterial, Home::Recipes, "Raw material", nullptr},
    {favorite::kCurrency, Home::Recipes, nullptr, nullptr},
    {favorite::kGuildUpgrade, Home::Recipes, nullptr, nullptr},
    {favorite::kDecoration, Home::Recipes, nullptr, nullptr},
    {favorite::kStory, Home::Stories, nullptr, "Cinematics"},
    {favorite::kQuest, Home::Stories, nullptr, "Cinematics"},
    {favorite::kTransformation, Home::Transformations, nullptr, "Models"},
    {favorite::kSkill, Home::SkillPreview, nullptr, nullptr},
    {favorite::kItem, Home::ChatLinks, nullptr, nullptr},
    {favorite::kSkin, Home::ChatLinks, nullptr, nullptr},
    {favorite::kMapPoint, Home::ChatLinks, nullptr, "Maps"},
    {favorite::kTrait, Home::ChatLinks, nullptr, nullptr},
    {favorite::kMusic, Home::Music, "Music track", "Sounds / MP3"},
    {favorite::kSpokenLine, Home::SpokenLines, nullptr, "Texts / TextPack / Voices"},
    {favorite::kVoice, Home::SpokenLines, "Spoken line", "Texts / TextPack / Voices"},
    {favorite::kJadeBot, Home::Mounts, nullptr, "Models"},
    {favorite::kMailCarrier, Home::Mounts, nullptr, "Models"},
    {favorite::kMagicDoor, Home::Mounts, nullptr, "Models"},
    {favorite::kFishingRod, Home::Mounts, nullptr, "Models"},
    {favorite::kGatheringTool, Home::Mounts, nullptr, "Models"},
    {favorite::kFinisher, Home::Mounts, nullptr, "Models"},
    {favorite::kEmote, Home::Emotes, nullptr, "Models"},
};

const KindRow* find(const std::string& kind) {
    const auto* it = std::ranges::find_if(kKinds, [&](const KindRow& r) { return kind == r.kind; });
    return it == std::end(kKinds) ? nullptr : it;
}

} // namespace

const char* favorite_home_name(FavoriteHome home) {
    static constexpr const char* kNames[] = {"", "", "Collectibles", "Gem Store", "Armor sets", "NPC catalogue", "Achievements", "Books", "Dialogs",
                                             "Recipes", "Stories", "Transformations", "Skill preview", "All chat links", "Music player", "Spoken lines", "Mounts and more",
                                             "Emotes and finishers"};
    static_assert(std::size(kNames) == static_cast<size_t>(Home::Emotes) + 1);
    return kNames[static_cast<size_t>(home)];
}

FavoriteHome favorite_home(const std::string& kind) {
    if (const KindRow* r = find(kind)) return r->home;
    return collectible_of_favorite(kind) ? Home::Collectibles : Home::Nowhere;
}

std::string favorite_kind_word(const std::string& kind) {
    if (const KindRow* r = find(kind); r && r->word) return r->word;
    std::string w = kind;
    std::replace(w.begin(), w.end(), '-', ' ');
    if (!w.empty() && w[0] >= 'a' && w[0] <= 'z') w[0] = static_cast<char>(w[0] - 'a' + 'A');
    return w;
}

int favorite_kind_icon(const std::string& kind) {
    const KindRow* r = find(kind);
    return r && r->icon ? category_icon(r->icon) : -1;
}

bool favorite_has_number(const std::string& kind) {
    const KindRow* r = find(kind);
    return !r || r->number;
}

int64_t favorite_id_of_words(std::string_view words) {
    uint32_t h = 2166136261u;   // FNV-1a, to 31 bits
    for (const char c : words) h = (h ^ static_cast<uint8_t>(c)) * 16777619u;
    h = (h >> 31 ^ h) & 0x7FFFFFFFu;
    return h ? h : 1;
}

character::FavoriteThing favorite_thing(const char* kind, int64_t id, std::string name, uint32_t picture) {
    character::FavoriteThing t;
    t.kind = kind;
    t.id = id;
    t.name = std::move(name);
    t.picture = picture;
    return t;
}

void FavoriteWait::missing(const Want& want) {
    want_.reset();
    gone_ = favorite_kind_word(want.first);
    if (favorite_has_number(want.first)) gone_ += " " + std::to_string(favorite_number(want.second));
    gone_ += favorite_has_number(want.first) ? " is not in your game files any more." : ": this one is not in your game files any more.";
}

} // namespace castlemist::ui::shell
