// Character Creation's wardrobe: which slot a skin goes in, what fits a race, the search and the
// icon cache's limit. On the real archive: test_ui_char_editor_dat.cpp.
#include "test_framework.h"

#include "castlemist/ui/char_wardrobe.h"

using namespace castlemist::ui::char_editor;
using castlemist::cmap::SkinFacts;

namespace {

uint32_t bit(Slot s) { return 1u << static_cast<int>(s); }

WardrobeSkin skin(uint32_t id, const char* name, uint8_t type, uint8_t part, uint64_t token = 0) {
    return {id, name, {type, part, type == SkinFacts::kArmor ? uint8_t{3} : SkinFacts::kUnknown}, token, {id * 10, id * 10 + 1}};
}

// The names found, in order.
std::vector<std::string> names(const std::vector<WardrobeRow>& rows, Slot slot, const char* query) {
    std::vector<std::string> out;
    for (uint32_t i : find_in_wardrobe(rows, slot, query)) out.push_back(wardrobe_name(rows[i]) + (rows[i].fits ? "" : " -"));
    return out;
}

using Names = std::vector<std::string>;

} // namespace

CM_TEST(char_wardrobe, a_skin_goes_in_the_slots_its_record_says) {
    const auto armor = [](uint8_t part) { return wardrobe_slots({SkinFacts::kArmor, part, 1}); };
    const auto weapon = [](uint8_t part) { return wardrobe_slots({SkinFacts::kWeapon, part}); };
    CHECK_EQ(armor(0), bit(Slot::Chest));
    CHECK_EQ(armor(1), bit(Slot::Legs));
    CHECK_EQ(armor(2), bit(Slot::Gloves));
    CHECK_EQ(armor(3), bit(Slot::Head));
    CHECK_EQ(armor(4), bit(Slot::Head));   // a breather
    CHECK_EQ(armor(5), bit(Slot::Boots));
    CHECK_EQ(armor(6), bit(Slot::Shoulders));
    CHECK_EQ(armor(7), 0u);
    CHECK_EQ(wardrobe_slots({SkinFacts::kBack}), bit(Slot::Back));
    CHECK_EQ(weapon(0), bit(Slot::MainHand) | bit(Slot::OffHand));   // sword
    CHECK_EQ(weapon(6), bit(Slot::MainHand));                        // greatsword
    CHECK_EQ(weapon(13), bit(Slot::OffHand));                        // focus
    CHECK_EQ(weapon(16), bit(Slot::Shield));
    CHECK_EQ(weapon(17), bit(Slot::MainHand));                       // bundles
    CHECK_EQ(weapon(18), bit(Slot::MainHand));
    CHECK_EQ(weapon(22), 0u);                                        // no name in the API
    CHECK_EQ(wardrobe_slots({SkinFacts::kTool, 0}), 0u);
    CHECK_EQ(wardrobe_slots({}), 0u);
}

CM_TEST(char_wardrobe, only_what_the_race_has_a_piece_for_fits) {
    const int chest = static_cast<int>(Slot::Chest), legs = static_cast<int>(Slot::Legs);
    const WardrobePieces pieces = {{{0xA, chest}, {0xB, legs}}, {0xA, 0xB, 0xC}};
    const std::vector<WardrobeRow> rows = match_wardrobe(
        {skin(1, "Dragon Coat", SkinFacts::kArmor, 0, 0xA), skin(2, "Antler Coat", SkinFacts::kArmor, 0, 0xC),
         skin(3, "Wrong Slot Coat", SkinFacts::kArmor, 0, 0xB), skin(4, "No Look Coat", SkinFacts::kArmor, 0),
         skin(5, "Dragon Sword", SkinFacts::kWeapon, 0), skin(6, "", SkinFacts::kArmor, 0, 0xA),
         skin(7, "Fishing Rod", SkinFacts::kTool, 0), skin(8, "Nobody's Coat", SkinFacts::kArmor, 0, 0xE)},
        pieces);
    CHECK_EQ(rows.size(), size_t{7});   // no tool
    CHECK(rows.back().name.empty());
    CHECK(names(rows, Slot::Chest, "") == Names{"Dragon Coat"});
    // Looked for by name, the rest is there too, after what fits.
    CHECK(names(rows, Slot::Chest, "coat") == (Names{"Dragon Coat", "Antler Coat -", "No Look Coat -", "Nobody's Coat -",
                                                       "Wrong Slot Coat -"}));
    CHECK(names(rows, Slot::OffHand, "") == Names{"Dragon Sword"});
    CHECK(names(rows, Slot::Legs, "").empty());
    CHECK(names(rows, Slot::Count, "").empty());
    for (const WardrobeRow& r : rows) {
        if (r.skin == 1) CHECK_EQ(wardrobe_detail(r, "Charr Male"), std::string("Heavy"));
        if (r.skin == 2) CHECK_EQ(wardrobe_detail(r, "Charr Male"), std::string("Not made for Charr Male"));
        if (r.skin == 4 || r.skin == 8) CHECK_EQ(wardrobe_detail(r, "Charr Male"), std::string("No piece for any race"));
        if (r.skin == 5) CHECK_EQ(wardrobe_detail(r, "Charr Male"), std::string("Sword"));
        if (r.skin == 1) CHECK_EQ(r.icons.front(), 11u);   // the second file: the first is the model
    }
}

CM_TEST(char_wardrobe, bundles_come_last_and_what_has_no_model_is_said) {
    std::vector<WardrobeSkin> skins = {skin(1, "Bone Pile", SkinFacts::kWeapon, 17), skin(2, "Zealot Axe", SkinFacts::kWeapon, 4),
                                       skin(3, "Anvil", SkinFacts::kWeapon, 18), skin(4, "Icon Axe", SkinFacts::kWeapon, 4),
                                       skin(5, "Air Bundle", SkinFacts::kWeapon, 18), skin(6, "", SkinFacts::kWeapon, 17),
                                       skin(7, "", SkinFacts::kWeapon, 4)};
    skins[3].model = skins[4].model = false;
    const std::vector<WardrobeRow> rows = match_wardrobe(skins, {});
    CHECK(names(rows, Slot::MainHand, "") == (Names{"Zealot Axe", "Anvil", "Bone Pile", "Skin 6"}));
    CHECK(names(rows, Slot::MainHand, "bundle") == (Names{"Anvil", "Bone Pile", "Skin 6", "Air Bundle -"}));
    CHECK(names(rows, Slot::MainHand, "a") == (Names{"Zealot Axe", "Icon Axe -", "Anvil", "Air Bundle -"}));
    CHECK(names(rows, Slot::MainHand, "bone") == Names{"Bone Pile"});
    CHECK(names(rows, Slot::OffHand, "") == Names{"Zealot Axe"});   // no bundle in the off hand
    for (const WardrobeRow& r : rows) {
        if (r.skin == 1) CHECK_EQ(wardrobe_detail(r, "Charr Male"), std::string("Bundle"));
        if (r.skin == 4) CHECK_EQ(wardrobe_detail(r, "Charr Male"), std::string("No model found"));
    }
}

CM_TEST(char_wardrobe, the_search_takes_words_in_any_case_or_the_exact_number) {
    const std::vector<WardrobeRow> rows =
        match_wardrobe({skin(12, "Bolt", SkinFacts::kWeapon, 0), skin(120, "The Dragon's Fang", SkinFacts::kWeapon, 0),
                        skin(121, "Epée 12", SkinFacts::kWeapon, 0), skin(122, "", SkinFacts::kWeapon, 0)},
                       {});
    CHECK(names(rows, Slot::MainHand, "FANG dragon") == Names{"The Dragon's Fang"});
    CHECK(names(rows, Slot::MainHand, "  ") == (Names{"Bolt", "Epée 12", "The Dragon's Fang"}));
    CHECK(names(rows, Slot::MainHand, "12") == (Names{"Bolt", "Epée 12"}));   // its number, and a name with it
    CHECK(names(rows, Slot::MainHand, "EPÉE") == Names{"Epée 12"});
    CHECK(names(rows, Slot::MainHand, "122") == Names{"Skin 122"});
    CHECK(names(rows, Slot::MainHand, "wolf").empty());
    // Names never downloaded: all of them, by number.
    const std::vector<WardrobeRow> bare = match_wardrobe({skin(8, "", SkinFacts::kBack, 0), skin(3, "", SkinFacts::kBack, 0)}, {});
    CHECK(names(bare, Slot::Back, "") == (Names{"Skin 3", "Skin 8"}));
    CHECK(names(bare, Slot::Back, "8") == Names{"Skin 8"});
    CHECK(names(bare, Slot::Back, "wings").empty());
}

CM_TEST(char_wardrobe, an_outfit_has_its_own_slot_and_fits_with_its_coat) {
    WardrobeSkin ninja{8, "Ninja", {}, 0xA, {500}, true}, other{9, "Other Look", {}, 0xF, {501}, true}, bare{137, "", {}, 0xA, {502}, true};
    const std::vector<WardrobeRow> rows = match_wardrobe({ninja, other, bare, skin(8, "Ninja Coat", SkinFacts::kArmor, 0, 0xA)},
                                                         {{{0xA, static_cast<int>(Slot::Chest)}}, {0xA, 0xF}});
    CHECK(names(rows, Slot::Outfit, "") == Names{"Ninja"});
    CHECK(names(rows, Slot::Outfit, "look") == Names{"Other Look -"});
    CHECK(names(rows, Slot::Outfit, "137") == Names{"Outfit 137"});   // no name known: by number
    CHECK(names(rows, Slot::Chest, "") == Names{"Ninja Coat"});
    for (const WardrobeRow& r : rows) {
        if (r.outfit) CHECK_EQ(wardrobe_detail(r, "Norn Male"), std::string(r.fits ? "Outfit" : "Not made for Norn Male"));
        if (r.name == "Ninja") CHECK(r.icon_key() != 8u && r.icons == std::vector<uint32_t>{500});
        if (r.name == "Ninja Coat") CHECK_EQ(r.icon_key(), 8u);
    }
}

CM_TEST(char_wardrobe, the_icon_cache_keeps_the_last_used) {
    RecentCache<int> cache(3);
    for (int i = 1; i <= 3; ++i) cache.put(static_cast<uint32_t>(i), i * 10);
    CHECK(cache.find(1) && *cache.find(1) == 10);   // used: 2 is the oldest now
    cache.put(4, 40);
    CHECK_EQ(cache.size(), size_t{3});
    CHECK(cache.find(2) == nullptr);
    CHECK(cache.find(1) != nullptr);
    cache.put(1, 11);   // replaced, not added
    CHECK_EQ(*cache.find(1), 11);
    CHECK_EQ(cache.size(), size_t{3});
    for (uint32_t i = 100; i < 1000; ++i) cache.put(i, 0);
    CHECK_EQ(cache.size(), size_t{3});
}
