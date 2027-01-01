/// @file
/// @brief The kinds of favorites and where a pasted chat link opens (castlemist/ui/favorite_things.h,
///        castlemist/ui/link_places.h).

#include "test_framework.h"

#include "castlemist/format/chat_link.h"
#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/link_places.h"
#include "castlemist/ui/shell_catalog.h"
#include "detail/app_state.h"

#include <filesystem>
#include <set>
#include <string>

using namespace castlemist;
using namespace castlemist::ui::shell;

namespace {
const char* const kAll[] = {favorite::kGemItem, favorite::kGemPackage, favorite::kGemStory, favorite::kGemUpgrade, favorite::kArmorSet, favorite::kNpc,
                            favorite::kAchievement, favorite::kTitle, favorite::kMastery, favorite::kMasteryPoint, favorite::kBook, favorite::kDialog,
                            favorite::kRecipe, favorite::kMaterial, favorite::kCurrency, favorite::kGuildUpgrade, favorite::kDecoration, favorite::kStory,
                            favorite::kQuest, favorite::kTransformation, favorite::kSkill, favorite::kItem, favorite::kSkin, favorite::kMapPoint,
                            favorite::kTrait, favorite::kMusic, favorite::kSpokenLine, favorite::kVoice,
                            favorite::kJadeBot, favorite::kMailCarrier, favorite::kMagicDoor, favorite::kFishingRod, favorite::kGatheringTool, favorite::kFinisher};
}

CM_TEST(favorite_things, every_kind_has_a_window_and_the_store_takes_it) {
    std::set<std::string> seen;
    character::FavoritesStore store(std::filesystem::temp_directory_path() / "cm_favorite_kinds.json");   // never written
    std::string error;
    for (const char* kind : kAll) {
        CHECK(seen.insert(kind).second);
        const FavoriteHome home = favorite_home(kind);
        CHECK(home != FavoriteHome::Nowhere && home != FavoriteHome::Files);
        CHECK(*favorite_home_name(home) != 0);
        CHECK(!favorite_kind_word(kind).empty());
        CHECK(store.put(character::kFavoritesList, favorite_thing(kind, favorite_id(0), "Name"), error));
    }
    CHECK(favorite_home("something-new") == FavoriteHome::Nowhere);
    CHECK_EQ(favorite_kind_word("something-new"), std::string("Something new"));
    CHECK(favorite_home("mini") == FavoriteHome::Collectibles);
}

CM_TEST(favorite_things, words_and_pictures_of_a_kind) {
    CHECK_EQ(favorite_kind_word("npc"), std::string("NPC"));
    CHECK_EQ(favorite_kind_word("gem-item"), std::string("Gem Store item"));
    CHECK_EQ(favorite_kind_word("music"), std::string("Music track"));
    CHECK_EQ(favorite_kind_word("mastery-point"), std::string("Mastery point"));
    CHECK_EQ(favorite_home_name(favorite_home("quest")), std::string("Stories"));
    // Books, dialogs, music and spoken lines have no picture of their own: a category's stands for them.
    for (const char* kind : {"book", "dialog", "music", "spoken-line", "armor-set"}) CHECK(favorite_kind_icon(kind) > 0);
    CHECK(favorite_kind_icon("book") != favorite_kind_icon("music"));
    CHECK_EQ(favorite_kind_icon("recipe"), -1);
}

CM_TEST(favorite_things, numbers_and_words_as_numbers) {
    CHECK_EQ(favorite_number(favorite_id(0)), 0u);
    CHECK_EQ(favorite_number(favorite_id(12)), 12u);
    CHECK(favorite_id(0) > 0);
    CHECK_EQ(favorite_id_of_words("Draconic"), favorite_id_of_words("Draconic"));
    CHECK(favorite_id_of_words("Draconic") != favorite_id_of_words("Draconic\n2"));
    CHECK(favorite_id_of_words("") > 0);
    CHECK(!favorite_has_number("armor-set"));
    CHECK(favorite_has_number("npc"));
}

CM_TEST(favorite_things, one_asked_for_waits_once) {
    FavoriteWait wait;
    CHECK(!wait.take());
    wait.ask("book", 12);
    const auto want = wait.take();
    CHECK(want && want->first == "book" && want->second == 12);
    CHECK(!wait.take());
    CHECK_EQ(wait.gone(), std::string());
    wait.missing(*want);
    CHECK_EQ(wait.gone(), std::string("Book 12 is not in your game files any more."));
    wait.clear();
    CHECK_EQ(wait.gone(), std::string());
}

CM_TEST(favorite_things, a_pasted_link_says_what_it_is_and_where_it_opens) {
    const auto line = [](const std::string& typed, const std::string& name = {}) { return link_line(parse_link_search(typed), name); };
    const auto home = [](const std::string& typed) { return place_of_link(parse_link_search(typed))->home; };
    const std::string dot = " \xC2\xB7 ";
    const std::string recipe = chat::encode_id(chat::link_kinds()[chat::kRecipeLinks].header, 6074);
    CHECK_EQ(line(recipe, "Gift of Metal"), "Gift of Metal" + dot + "Recipe 6074" + dot + "Enter opens it in Recipes");
    CHECK_EQ(line(recipe), "Recipe 6074" + dot + "Enter opens it in Recipes");
    CHECK(home(recipe) == FavoriteHome::Recipes);
    CHECK(home(chat::encode_id(0x06, 5491)) == FavoriteHome::SkillPreview);
    CHECK(home(chat::encode_id(0x0E, 10)) == FavoriteHome::Achievements);
    CHECK(home(chat::encode_id(0x0B, 40)) == FavoriteHome::Collectibles);
    CHECK(home(chat::encode_id(0x02, 100)) == FavoriteHome::ChatLinks);
    CHECK(home("[&AQAAAAA=]") == FavoriteHome::ChatLinks);   // coins: a link without a list
    CHECK_EQ(line("[&zzz]"), std::string("This is not a chat link that can be read."));
    CHECK_EQ(line("[&DQQIOSAmNy15AHkApQGlAawBrAG1ALUA7QDtAC89FSsAAAAAAAAAAAAAAAACIwAyAAA=]"), "Build for Ranger" + dot + "Enter opens it in Builds");
    // No line while a name or a number is typed.
    for (const char* typed : {"", "dragon", "183215"}) {
        CHECK_EQ(line(typed), std::string());
        CHECK(!place_of_link(parse_link_search(typed)));
    }
}

CM_TEST(favorite_things, a_search_finds_words_with_a_soft_hyphen) {
    CHECK_EQ(ui::lower_text("April Fools! Cat\xC2\xAD" "egory"), std::string("april fools! category"));
}
