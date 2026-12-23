/// @file
/// @brief Armor sets (castlemist::armor): the name rules and the grouping on synthetic facts,
///        and, with GW2_TEST_DAT + GW2_TEST_INDEX_DB, the live game's sets (the numbers of
///        docs/research/gw2-armor-skins-and-dyes.md, measured 2026-12-21).

#include "test_framework.h"

#include "armor_real_data.h"

#include "castlemist/armor/sets.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace ar = castlemist::armor;
namespace cmap = castlemist::cmap;

namespace {

/// A token whose internal name is `code` ("dragonih"): 5 bits a letter, first letter lowest.
uint64_t token_of(const std::string& code) {
    uint64_t t = 0;
    for (size_t i = 0; i < code.size(); ++i) t |= static_cast<uint64_t>(code[i] - 'a' + 1) << (5 * i);
    return t;
}

const char kSlotLetter[] = {'c', 'l', 'g', 'h', 'h', 'b', 's'};

/// Adds a skin: `code` is the internal set code ("" = no token), `name` "" = unnamed.
void add(ar::Inputs& in, uint32_t id, uint8_t slot, uint8_t weight, const std::string& code, const std::string& name,
         uint32_t sibling = 0) {
    cmap::ArmorSkinFacts f;
    f.skin_id = id;
    f.slot = slot;
    f.weight = weight;
    f.sibling = sibling;
    if (!code.empty()) f.token = token_of(code + "i" + kSlotLetter[slot]);
    in.skins.push_back(f);
    if (!name.empty()) in.names[id] = name;
}

/// A full six-piece set: ids first..first+5 in kLandSlots order, named "<name> <slot word>".
void add_set(ar::Inputs& in, uint32_t first, uint8_t weight, const std::string& code, const std::string& name,
             uint32_t sibling_base = 0) {
    static const char* const words[] = {"Helm", "Pauldrons", "Coat", "Gauntlets", "Legs", "Boots"};
    for (size_t i = 0; i < 6; ++i)
        add(in, first + static_cast<uint32_t>(i), ar::kLandSlots[i], weight, code,
            name.empty() ? std::string() : name + " " + words[i],
            sibling_base ? sibling_base + static_cast<uint32_t>(i) : 0);
}

std::vector<uint32_t> ids(uint32_t first, uint32_t count) {
    std::vector<uint32_t> v;
    for (uint32_t i = 0; i < count; ++i) v.push_back(first + i);
    return v;
}

}  // namespace

CM_TEST(armor_sets, tokens_decode_to_set_code_and_slot_letter) {
    CHECK_EQ(ar::token_code(0x425CF38644ull), std::string("dragonih"));  // Draconic Helm, skin 152
    const ar::CodeParts p = ar::split_code("dragonih");
    CHECK(p.ok);
    CHECK_EQ(p.stem, std::string("dragon"));
    CHECK_EQ(p.slot_letter, 'h');
    CHECK_FALSE(ar::split_code("underwear").ok);
    CHECK_FALSE(ar::split_code("ih").ok);
    CHECK_EQ(ar::token_code(token_of("sspearfmib")), std::string("sspearfmib"));
}

CM_TEST(armor_sets, name_stems_drop_the_slot_word_the_note_and_the_weight) {
    const std::vector<std::string> w = {"helm", "mantle", "boots", "coat"};
    CHECK_EQ(ar::name_stem("Draconic Helm", w), std::string("Draconic"));
    CHECK_EQ(ar::name_stem("Mantle of Koda", w), std::string("Koda"));
    CHECK_EQ(ar::name_stem("Mantle of the Lich", w), std::string("Lich"));
    CHECK_EQ(ar::name_stem("Warden Coat (Heavy)", w), std::string("Warden"));
    CHECK_EQ(ar::name_stem("Ancient Canthan Medium Boots", w), std::string("Ancient Canthan"));
    CHECK_EQ(ar::name_stem("Light Special Ops Helm", w), std::string("Special Ops"));
    CHECK_EQ(ar::name_stem("Wreath of Cooperation", w), std::string("Wreath of Cooperation"));  // no slot word
    CHECK_EQ(ar::name_stem("Helm", w), std::string("Helm"));
}

CM_TEST(armor_sets, slot_words_are_the_last_words_seen_twice) {
    ar::Inputs in;
    add(in, 1, ar::Helm, ar::Heavy, "a", "Red Helm");
    add(in, 2, ar::Helm, ar::Heavy, "b", "Blue Helm");
    add(in, 3, ar::Helm, ar::Heavy, "c", "Green Visor");
    const auto words = ar::learn_slot_words(in);
    CHECK(words[ar::Helm] == std::vector<std::string>{"helm"});
    CHECK(words[ar::Coat].empty());
}

CM_TEST(armor_sets, x_of_y_names_teach_x_and_keep_the_sets_name) {
    // Review 2026-12-21: "Body of Koda" was cut to "Body of" because "koda", the last word of
    // every piece, was learned as a slot word.
    ar::Inputs in;
    add_set(in, 100, ar::Light, "plain", "Plain");
    add_set(in, 400, ar::Medium, "other", "Other");  // the usual slot words, seen twice
    const char* const koda[] = {"Head of Koda", "Burden of Koda", "Brawn of Koda", "Claws of Koda", "Body of Koda", "Paws of Koda"};
    for (uint32_t i = 0; i < 6; ++i) add(in, 200 + i, ar::kLandSlots[i], ar::Heavy, "kodanh", koda[i]);
    add(in, 300, ar::Helm, ar::Medium, "whisper", "Order of Whispers Helm");  // ends in a usual slot word
    const auto words = ar::learn_slot_words(in);
    for (const auto& slot : words) CHECK(std::find(slot.begin(), slot.end(), "koda") == slot.end());
    CHECK(std::find(words[ar::Leggings].begin(), words[ar::Leggings].end(), "body") != words[ar::Leggings].end());
    CHECK(std::find(words[ar::Helm].begin(), words[ar::Helm].end(), "order") == words[ar::Helm].end());
    CHECK_EQ(ar::name_stem("Body of Koda", words[ar::Leggings]), std::string("Koda"));
    CHECK_EQ(ar::name_stem("Order of Whispers Helm", words[ar::Helm]), std::string("Order of Whispers"));

    const ar::Catalogue cat = ar::group(in);
    const ar::ArmorSet* s = cat.find("kodanh.h");
    CHECK(s != nullptr);
    if (!s) return;
    CHECK_EQ(s->display_name, std::string("Koda"));
    CHECK(s->other_names.empty());
    CHECK_EQ(s->found_by, uint32_t{ar::FoundName | ar::FoundInternalName});
}

CM_TEST(armor_sets, a_full_set_is_found_by_name_and_by_internal_name) {
    ar::Inputs in;
    add_set(in, 100, ar::Heavy, "dragon", "Draconic");
    add_set(in, 200, ar::Light, "tbird", "Feathered");  // teaches the slot words a second time
    const ar::Catalogue cat = ar::group(in);
    const ar::ArmorSet* s = cat.find("dragon.h");
    CHECK(s != nullptr);
    if (!s) return;
    CHECK_EQ(s->display_name, std::string("Draconic"));
    CHECK_EQ(s->code, std::string("dragon"));
    CHECK(s->complete());
    CHECK_EQ(s->found_by, uint32_t{ar::FoundName | ar::FoundInternalName});
    CHECK_EQ(s->slots.size(), size_t{6});
    CHECK_EQ(int{s->slots[0].slot}, int{ar::Helm});  // kLandSlots order
    CHECK_EQ(s->slots[0].primary.skin_id, 100u);
    CHECK_EQ(s->slots[0].primary.code, std::string("dragonih"));
    CHECK(ar::found_names(s->found_by) == (std::vector<std::string>{"Name", "Internal"}));
    CHECK(cat.find_named("draconic") == s);
    CHECK(cat.find_named("Draconic", ar::Light) == nullptr);
    CHECK(cat.find("nope.h") == nullptr);
}

CM_TEST(armor_sets, sets_form_without_any_game_names) {
    ar::Inputs in;
    add_set(in, 100, ar::Medium, "emblemtest", "");
    const ar::Catalogue cat = ar::group(in);
    CHECK_EQ(cat.sets.size(), size_t{1});
    if (cat.sets.empty()) return;
    const ar::ArmorSet& s = cat.sets[0];
    CHECK(s.display_name.empty());
    CHECK_EQ(s.label(), std::string("emblemtest"));
    CHECK_EQ(s.key, std::string("emblemtest.m"));
    CHECK_EQ(s.found_by, uint32_t{ar::FoundInternalName});
    CHECK(s.complete());
}

CM_TEST(armor_sets, a_name_joins_internal_codes_unless_both_are_full_sets) {
    ar::Inputs in;
    add_set(in, 100, ar::Heavy, "base", "Plain");  // slot words
    // "Canthan": five pieces under one code, the coat under another.
    add(in, 1, ar::Helm, ar::Medium, "canm", "Canthan Helm");
    add(in, 2, ar::Shoulders, ar::Medium, "canm", "Canthan Pauldrons");
    add(in, 3, ar::Gloves, ar::Medium, "canm", "Canthan Gauntlets");
    add(in, 4, ar::Leggings, ar::Medium, "canm", "Canthan Legs");
    add(in, 5, ar::Boots, ar::Medium, "canm", "Canthan Boots");
    add(in, 6, ar::Coat, ar::Medium, "canjacket", "Canthan Coat");
    // "Seaside" (as Seaside Scholar's): five pieces under one code, three under another, and
    // both have a helm. One set of six; the second helm is an alternate.
    add(in, 11, ar::Helm, ar::Light, "seasage", "Seaside Helm");
    add(in, 12, ar::Shoulders, ar::Light, "seasage", "Seaside Pauldrons");
    add(in, 13, ar::Coat, ar::Light, "seasage", "Seaside Coat");
    add(in, 14, ar::Gloves, ar::Light, "seasage", "Seaside Gauntlets");
    add(in, 15, ar::Boots, ar::Light, "seasage", "Seaside Boots");
    add(in, 16, ar::Helm, ar::Light, "seasagea", "Seaside Helm");
    add(in, 17, ar::Leggings, ar::Light, "seasagea", "Seaside Legs");
    // "Scale": two full sets with one name stay two sets.
    add_set(in, 300, ar::Heavy, "scale", "Scale");
    add_set(in, 400, ar::Heavy, "scalemed", "Heavy Scale");
    const ar::Catalogue cat = ar::group(in);

    const ar::ArmorSet* can = cat.find_named("Canthan", ar::Medium);
    CHECK(can != nullptr);
    if (can) {
        CHECK(can->complete());
        CHECK_EQ(can->found_by, uint32_t{ar::FoundName});  // no single code covers it
        CHECK_EQ(can->key, std::string("canm.m"));          // the code with the most slots names it
        CHECK(cat.find("canjacket.m") == nullptr);
    }
    const ar::ArmorSet* sea = cat.find("seasage.l");
    CHECK(sea != nullptr);
    CHECK(cat.find("seasagea.l") == nullptr);
    if (sea) {
        CHECK(sea->complete());
        CHECK_EQ(sea->found_by, uint32_t{ar::FoundName});
        const ar::SetSlot* helm = sea->slot(ar::Helm);
        CHECK(helm && helm->primary.skin_id == 11 && helm->alternates.size() == 1);
        if (helm && helm->alternates.size() == 1) CHECK_EQ(helm->alternates[0].skin_id, 16u);
    }
    const ar::ArmorSet* a = cat.find("scale.h");
    const ar::ArmorSet* b = cat.find("scalemed.h");
    CHECK(a && b);
    if (a && b) {
        CHECK(a->complete() && b->complete());
        CHECK_EQ(a->display_name, std::string("Scale"));
        CHECK_EQ(b->display_name, std::string("Scale"));
        CHECK(a->slot(ar::Helm)->alternates.empty());
    }
}

CM_TEST(armor_sets, a_set_with_several_names_lists_each_as_a_variant) {
    // The cultural sets: one internal code, one name and one set of skins per race.
    ar::Inputs in;
    add_set(in, 100, ar::Light, "cultlab", "Adept");
    for (size_t i = in.skins.size() - 6; i < in.skins.size(); ++i) {
        in.skins[i].races = cmap::kRaceAsura;
        in.skins[i].default_dyes = {1, 1, 1, 1};
    }
    add_set(in, 200, ar::Light, "cultlab", "Sheepskin");
    for (size_t i = in.skins.size() - 6; i < in.skins.size(); ++i) {
        in.skins[i].races = cmap::kRaceNorn;
        in.skins[i].default_dyes = {19, 19, 107, 1};
    }
    add(in, 300, ar::Boots, ar::Light, "cultlab", "");  // an unnamed reskin: in no variant
    add_set(in, 400, ar::Heavy, "plain", "Plain");
    const ar::Catalogue cat = ar::group(in);
    const ar::ArmorSet* s = cat.find("cultlab.l");
    CHECK(s != nullptr);
    if (!s) return;
    CHECK(s->complete());
    CHECK_EQ(s->display_name, std::string("Adept"));
    CHECK_EQ(s->variants.size(), size_t{2});
    if (s->variants.size() != 2) return;
    CHECK_EQ(s->variants[0].name, std::string("Adept"));  // the display name's variant is first
    CHECK_EQ(s->variants[1].name, std::string("Sheepskin"));
    CHECK(s->variants[0].skins == (std::vector<uint32_t>{100, 101, 102, 103, 104, 105}));
    CHECK(s->variants[1].skins == (std::vector<uint32_t>{200, 201, 202, 203, 204, 205}));
    CHECK_EQ(int{s->variants[0].races}, int{cmap::kRaceAsura});
    CHECK_EQ(int{s->variants[1].races}, int{cmap::kRaceNorn});
    CHECK(s->variant("sheepskin") == &s->variants[1]);
    CHECK(s->variant("Snapdragon") == nullptr);
    CHECK(s->variant_for_race("NornFemale") == &s->variants[1]);
    CHECK(s->variant_for_race("Asura") == &s->variants[0]);
    CHECK(s->variant_for_race("Human") == nullptr);  // the data names no human variant
    CHECK(cat.find_named("Sheepskin") == s);
    CHECK(ar::race_bit_names(cmap::kRaceNorn | cmap::kRaceCharr) == (std::vector<std::string>{"Charr", "Norn"}));
    CHECK_EQ(int{s->slot(ar::Helm)->primary.races}, int{cmap::kRaceAsura});
    const ar::ArmorSet* plain = cat.find("plain.h");
    CHECK(plain && plain->variants.empty());
}

CM_TEST(armor_sets, every_name_of_three_slots_takes_its_odd_pieces) {
    // Review 2026-12-22. One cultural code, two names: "Magus Shroud" is Magus's helm and
    // "Glorious Hero's Plate Helm" is Glorious Hero's, not a name of its own.
    ar::Inputs in;
    add_set(in, 100, ar::Light, "cultlad", "Dryad");
    for (size_t i = in.skins.size() - 6; i < in.skins.size(); ++i) in.skins[i].races = cmap::kRaceSylvari;
    add_set(in, 200, ar::Light, "cultlad", "Magus");
    for (size_t i = in.skins.size() - 6; i < in.skins.size(); ++i) in.skins[i].races = cmap::kRaceCharr;
    in.names[200] = "Magus Shroud";  // "shroud" is no learned slot word
    add_set(in, 300, ar::Heavy, "olympusf", "Ardent Glorious");
    add_set(in, 400, ar::Heavy, "olympusf", "Glorious Hero's");
    in.names[300] = "Ardent Glorious Plate Helm";
    in.names[400] = "Glorious Hero's Plate Helm";
    // No name for the charr boots at all: the race mark still finds them.
    add_set(in, 500, ar::Medium, "cultmab", "Drover");
    for (size_t i = in.skins.size() - 6; i < in.skins.size(); ++i) in.skins[i].races = cmap::kRaceCharr;
    add_set(in, 600, ar::Medium, "cultmab", "Scout's");
    for (size_t i = in.skins.size() - 6; i < in.skins.size(); ++i) in.skins[i].races = cmap::kRaceHuman;
    in.names.erase(505);
    const ar::Catalogue cat = ar::group(in);

    const ar::ArmorSet* lad = cat.find("cultlad.l");
    CHECK(lad != nullptr);
    if (lad) {
        CHECK(lad->other_names == std::vector<std::string>{"Magus"});
        CHECK_EQ(lad->variants.size(), size_t{2});
        if (lad->variants.size() == 2)
            CHECK(lad->variants[1].skins == (std::vector<uint32_t>{200, 201, 202, 203, 204, 205}));
    }
    const ar::ArmorSet* oly = cat.find("olympusf.h");
    CHECK(oly != nullptr);
    if (oly) {
        CHECK(oly->other_names == std::vector<std::string>{"Glorious Hero's"});
        CHECK_EQ(oly->variants.size(), size_t{2});
        if (oly->variants.size() == 2) {
            CHECK_EQ(oly->variants[0].skins[0], 300u);
            CHECK_EQ(oly->variants[1].skins[0], 400u);
        }
    }
    const ar::ArmorSet* mab = cat.find("cultmab.m");
    CHECK(mab != nullptr);
    if (mab && mab->variant("Drover") && mab->variant("Scout's")) {
        CHECK_EQ(mab->variant("Drover")->skins[5], 505u);  // unnamed, but marked for charr
        CHECK_EQ(mab->variant("Scout's")->skins[5], 605u);
    } else {
        CHECK(mab && mab->variants.size() == 2);
    }
    for (const ar::ArmorSet& s : cat.sets)
        for (const ar::Variant& v : s.variants)
            CHECK(std::find(v.skins.begin(), v.skins.end(), 0u) == v.skins.end());
}

CM_TEST(armor_sets, an_aquatic_helm_with_another_name_keeps_the_name_badge) {
    // Review 2026-12-22: "Heavy Plate" lost "Name" to its "Black Earth Aquabreather".
    ar::Inputs in;
    add_set(in, 100, ar::Heavy, "defense", "Heavy Plate");
    add_set(in, 200, ar::Light, "other", "Other");
    add(in, 150, ar::HelmAquatic, ar::Heavy, "defense", "Black Earth Aquabreather");
    add(in, 300, ar::HelmAquatic, ar::Medium, "lonely", "Lonely Aquabreather");  // only an aquatic helm
    const ar::Catalogue cat = ar::group(in);
    const ar::ArmorSet* s = cat.find("defense.h");
    CHECK(s != nullptr);
    if (s) {
        CHECK_EQ(s->display_name, std::string("Plate"));
        CHECK_EQ(s->found_by, uint32_t{ar::FoundName | ar::FoundInternalName});
        CHECK(s->slot(ar::HelmAquatic) != nullptr);
    }
    const ar::ArmorSet* lone = cat.find("lonely.m");
    CHECK(lone && (lone->found_by & ar::FoundName));
}

CM_TEST(armor_sets, skins_that_outfits_point_at_are_left_out) {
    ar::Inputs in;
    add_set(in, 100, ar::Heavy, "fullh", "Full");
    for (uint32_t i = 0; i < 6; ++i) add(in, 200 + i, ar::kLandSlots[i], ar::Clothing, "witch", "");
    in.outfit_skins = {205, 200, 201, 202, 203, 204};  // any order
    const ar::Catalogue cat = ar::group(in);
    CHECK_EQ(cat.skins, size_t{12});
    CHECK_EQ(cat.outfit_skins, size_t{6});
    CHECK_EQ(cat.sets.size(), size_t{1});
    CHECK(cat.find("witch.c") == nullptr);
}

CM_TEST(armor_sets, a_second_piece_for_a_slot_is_an_alternate) {
    ar::Inputs in;
    add_set(in, 100, ar::Light, "noble", "Lunatic Noble");
    add_set(in, 200, ar::Heavy, "other", "Other");
    add(in, 150, ar::Coat, ar::Light, "noble", "Bloodstained Lunatic Noble Coat");  // same code: a reskin
    add(in, 151, ar::Coat, ar::Light, "noble", "");                                  // unnamed twin
    const ar::Catalogue cat = ar::group(in);
    const ar::ArmorSet* s = cat.find("noble.l");
    CHECK(s != nullptr);
    if (!s) return;
    CHECK(s->complete());
    const ar::SetSlot* coat = s->slot(ar::Coat);
    CHECK(coat != nullptr);
    if (!coat) return;
    CHECK_EQ(coat->primary.skin_id, 102u);  // the piece named after the set
    CHECK_EQ(coat->alternates.size(), size_t{2});
    if (coat->alternates.size() == 2) {
        CHECK_EQ(coat->alternates[0].skin_id, 150u);  // named before unnamed
        CHECK_EQ(coat->alternates[1].skin_id, 151u);
    }
    CHECK(s->other_names == std::vector<std::string>{"Bloodstained Lunatic Noble"});
    CHECK_EQ(s->found_by, uint32_t{ar::FoundName | ar::FoundInternalName});
}

CM_TEST(armor_sets, a_rare_slot_word_takes_the_sets_name_inside_one_code) {
    ar::Inputs in;
    add_set(in, 100, ar::Medium, "ascendedm", "Illustrious");
    add_set(in, 200, ar::Heavy, "other", "Other");
    in.names[103] = "Illustrious Grips";  // "grips" is seen once: not a learned slot word
    in.names[102] = "Body of Illustrious";
    const ar::Catalogue cat = ar::group(in);
    const ar::ArmorSet* s = cat.find("ascendedm.m");
    CHECK(s != nullptr);
    if (!s) return;
    CHECK(s->other_names.empty());
    CHECK(s->found_by & ar::FoundName);
}

CM_TEST(armor_sets, boxes_lists_and_achievements_badge_the_sets_they_cover) {
    ar::Inputs in;
    add_set(in, 100, ar::Light, "warl", "Warbeast");
    add_set(in, 200, ar::Medium, "warm", "Warbeast");
    add_set(in, 300, ar::Heavy, "warh", "Warbeast");
    std::vector<uint32_t> all = ids(100, 6);
    for (uint32_t id : ids(200, 6)) all.push_back(id);
    for (uint32_t id : ids(300, 6)) all.push_back(id);
    in.boxes.push_back({83365, all});          // a choose-a-weight box
    in.boxes.push_back({5, ids(100, 2)});      // two pieces: says nothing
    cmap::SkinList list;
    list.guid[0] = 0xA2;
    list.guid[15] = 0x36;
    list.skins = ids(300, 6);
    in.lists.push_back(list);
    in.achievements.push_back({3635, ids(200, 6)});
    in.achievements.push_back({9, ids(200, 4)});  // part of a set: no badge
    const ar::Catalogue cat = ar::group(in);
    CHECK_EQ(cat.sets.size(), size_t{3});
    const ar::ArmorSet* l = cat.find("warl.l");
    const ar::ArmorSet* m = cat.find("warm.m");
    const ar::ArmorSet* h = cat.find("warh.h");
    CHECK(l && m && h);
    if (!l || !m || !h) return;
    CHECK_EQ(l->found_by, uint32_t{ar::FoundName | ar::FoundInternalName | ar::FoundBox});
    CHECK(l->boxes == std::vector<uint32_t>{83365});
    CHECK_EQ(m->found_by, uint32_t{ar::FoundName | ar::FoundInternalName | ar::FoundBox | ar::FoundAchievement});
    CHECK(m->achievements == std::vector<uint32_t>{3635});
    CHECK(h->found_by & ar::FoundUnlockList);
    CHECK_EQ(h->lists.size(), size_t{1});
    if (!h->lists.empty()) CHECK_EQ(h->lists[0], std::string("a2000000000000000000000000000036"));
    // No sibling records here: the shared name links the weights, both ways.
    CHECK_EQ(l->also_in.size(), size_t{2});
    if (l->also_in.size() == 2) {
        CHECK_EQ(l->also_in[0].key, std::string("warm.m"));
        CHECK_EQ(l->also_in[1].key, std::string("warh.h"));
    }
    CHECK_EQ(h->also_in.size(), size_t{2});
    CHECK(l->same_box.empty());  // the box partners are already "also in"
}

CM_TEST(armor_sets, also_in_is_the_same_set_and_same_box_only_a_shared_box) {
    ar::Inputs in;
    // Box 83000 holds one set per weight, with three different names (as Draconic's box does).
    add_set(in, 100, ar::Light, "tbird", "Feathered");
    add_set(in, 200, ar::Medium, "reptile", "Viper's");
    add_set(in, 300, ar::Heavy, "dragon", "Draconic");
    std::vector<uint32_t> clean = ids(100, 6);
    for (uint32_t id : ids(200, 6)) clean.push_back(id);
    for (uint32_t id : ids(300, 6)) clean.push_back(id);
    in.boxes.push_back({83000, clean});
    // Box 84000 is mixed: two heavy sets and one light set.
    add_set(in, 400, ar::Heavy, "reda", "Red");
    add_set(in, 500, ar::Heavy, "blueb", "Blue");
    add_set(in, 600, ar::Light, "greenc", "Green");
    std::vector<uint32_t> mixed = ids(400, 6);
    for (uint32_t id : ids(500, 6)) mixed.push_back(id);
    for (uint32_t id : ids(600, 6)) mixed.push_back(id);
    in.boxes.push_back({84000, mixed});
    const ar::Catalogue cat = ar::group(in);

    const ar::ArmorSet* dragon = cat.find("dragon.h");
    CHECK(dragon != nullptr);
    if (dragon) {
        CHECK(dragon->found_by & ar::FoundBox);
        CHECK(dragon->also_in.empty());  // a shared box does not make them the same set
        CHECK_EQ(dragon->same_box.size(), size_t{2});
        if (dragon->same_box.size() == 2) {
            CHECK_EQ(int{dragon->same_box[0].weight}, int{ar::Light});
            CHECK_EQ(dragon->same_box[0].key, std::string("tbird.l"));
            CHECK_EQ(dragon->same_box[1].key, std::string("reptile.m"));
        }
    }
    for (const char* key : {"reda.h", "blueb.h", "greenc.l"}) {
        const ar::ArmorSet* s = cat.find(key);
        CHECK(s != nullptr);
        if (!s) continue;
        CHECK(s->found_by & ar::FoundBox);  // the box still badges each set it covers
        CHECK(s->also_in.empty());
        CHECK(s->same_box.empty());  // two heavy sets in it: not one set per weight
    }
}

CM_TEST(armor_sets, a_choice_of_pieces_is_not_a_set_of_its_own) {
    // Review 2026-12-21: item 82450 holds four slots with up to four skins each, from six
    // sets; it made a false "Seven Reapers" row in every weight.
    ar::Inputs in;
    add_set(in, 100, ar::Heavy, "reda", "Red");
    add_set(in, 200, ar::Heavy, "blueb", "Blue");
    add_set(in, 300, ar::Heavy, "greenc", "Green");
    in.boxes.push_back({82450, {100, 200, 300, 101, 201, 103, 203, 303, 105}});  // helm, shoulders, gloves, boots
    in.boxes.push_back({82451, {100, 101, 102, 203, 204, 205, 300}});            // six slots, two helms
    cmap::SkinList list;
    list.guid[0] = 0x11;
    list.skins = {100, 101, 202, 203};  // four slots
    in.lists.push_back(list);
    const ar::Catalogue cat = ar::group(in);
    CHECK_EQ(cat.sets.size(), size_t{3});
    for (const ar::ArmorSet& s : cat.sets) CHECK_EQ(s.found_by, uint32_t{ar::FoundName | ar::FoundInternalName});
}

CM_TEST(armor_sets, a_box_that_mixes_sets_is_a_set_of_its_own) {
    ar::Inputs in;
    add_set(in, 100, ar::Heavy, "reda", "Red");
    add_set(in, 200, ar::Heavy, "blueb", "Blue");
    // Helm, shoulders, coat of Red with gloves, legs, boots of Blue.
    in.boxes.push_back({777, {100, 101, 102, 203, 204, 205}});
    in.achievements.push_back({42, {100, 101, 203}});  // a mixed achievement that is not a full set: ignored
    const ar::Catalogue cat = ar::group(in);
    CHECK_EQ(cat.sets.size(), size_t{3});
    const ar::ArmorSet* box = cat.find("box777.h");
    CHECK(box != nullptr);
    if (!box) return;
    CHECK(box->complete());
    CHECK_EQ(box->found_by, uint32_t{ar::FoundBox});
    CHECK(box->boxes == std::vector<uint32_t>{777});
    const ar::ArmorSet* red = cat.find("reda.h");
    CHECK(red && !(red->found_by & ar::FoundBox));
}

CM_TEST(armor_sets, sibling_records_link_the_same_set_in_other_weights) {
    ar::Inputs in;
    add_set(in, 100, ar::Light, "corl", "Light Corsair", 500);
    add_set(in, 200, ar::Medium, "corm", "Medium Corsair", 500);
    add_set(in, 300, ar::Heavy, "plainh", "Plain");
    const ar::Catalogue cat = ar::group(in);
    const ar::ArmorSet* l = cat.find("corl.l");
    CHECK(l != nullptr);
    if (!l) return;
    CHECK_EQ(l->display_name, std::string("Corsair"));  // the weight word is not part of the name
    CHECK_EQ(l->also_in.size(), size_t{1});
    if (!l->also_in.empty()) {
        CHECK_EQ(int{l->also_in[0].weight}, int{ar::Medium});
        CHECK_EQ(l->also_in[0].key, std::string("corm.m"));
    }
    const ar::ArmorSet* h = cat.find("plainh.h");
    CHECK(h && h->also_in.empty());
}

CM_TEST(armor_sets, the_default_list_has_full_and_partial_sets_and_town_clothes) {
    ar::Inputs in;
    add_set(in, 100, ar::Heavy, "fullh", "Full");
    add_set(in, 200, ar::Light, "fulll", "Full");
    add(in, 1, ar::Coat, ar::Clothing, "towna", "Town Coat");
    add(in, 2, ar::Leggings, ar::Clothing, "towna", "Town Legs");
    add(in, 3, ar::Boots, ar::Clothing, "towna", "Town Boots");
    add(in, 4, ar::Helm, ar::Medium, "hat", "Lone Helm");          // a single piece
    add(in, 5, ar::HelmAquatic, ar::Heavy, "fullh", "Full Helm");  // the breather: extra, not a seventh piece
    add(in, 6, ar::Helm, ar::Heavy, "", "");                       // no token, no name
    cmap::ArmorSkinFacts unknown;
    unknown.skin_id = 7;
    in.skins.push_back(unknown);  // no slot: counted, not grouped
    const ar::Catalogue cat = ar::group(in);
    CHECK_EQ(cat.skins, size_t{19});
    CHECK_EQ(cat.ungrouped, size_t{1});
    CHECK_EQ(cat.sets.size(), size_t{5});

    CHECK_EQ(ar::filter(cat, {}).size(), size_t{3});  // two full sets and the town clothes
    ar::Filter f;
    f.complete_only = true;
    CHECK_EQ(ar::filter(cat, f).size(), size_t{2});
    f = {};
    f.weights = 1u << ar::Clothing;
    CHECK_EQ(ar::filter(cat, f).size(), size_t{1});
    f = {};
    f.min_pieces = 1;
    CHECK_EQ(ar::filter(cat, f).size(), size_t{5});
    f = {};
    f.text = "town b";  // a piece's name
    CHECK_EQ(ar::filter(cat, f).size(), size_t{1});
    f = {};
    f.found_by = ar::FoundBox;
    CHECK(ar::filter(cat, f).empty());

    const ar::ArmorSet* full = cat.find("fullh.h");
    CHECK(full != nullptr);
    if (!full) return;
    CHECK_EQ(full->land_pieces(), 6);
    CHECK_EQ(full->slots.size(), size_t{7});
    CHECK_EQ(int{full->slots.back().slot}, int{ar::HelmAquatic});
    const ar::ArmorSet* lone = cat.find("skin6");
    CHECK(lone && lone->slots.size() == 1 && lone->slots[0].primary.token == 0);
}

CM_TEST(armor_sets, a_named_skin_without_a_token_joins_its_names_set) {
    ar::Inputs in;
    add_set(in, 100, ar::Heavy, "fullh", "Full");
    add_set(in, 200, ar::Light, "fulll", "Other");
    add(in, 1, ar::Helm, ar::Heavy, "", "Full Helm");  // no model
    add(in, 2, ar::Helm, ar::Medium, "", "Ghost Helm");
    add(in, 3, ar::Coat, ar::Medium, "", "Ghost Coat");
    const ar::Catalogue cat = ar::group(in);
    const ar::ArmorSet* full = cat.find("fullh.h");
    CHECK(full != nullptr);
    if (full) {
        const ar::SetSlot* helm = full->slot(ar::Helm);
        CHECK(helm && helm->primary.skin_id == 100 && helm->alternates.size() == 1);
    }
    const ar::ArmorSet* ghost = cat.find("n.ghost.m");
    CHECK(ghost != nullptr);
    if (ghost) {
        CHECK_EQ(ghost->land_pieces(), 2);
        CHECK(ghost->code.empty());
        CHECK_EQ(ghost->found_by, uint32_t{ar::FoundName});
    }
}

CM_TEST(armor_sets, races_come_from_the_composite) {
    namespace cp = castlemist::composite;
    ar::Inputs in;
    add_set(in, 100, ar::Heavy, "stag", "Stag");
    add_set(in, 200, ar::Light, "plain", "Plain");
    cp::Composite comp;
    auto race = [&](const char* name, std::initializer_list<uint32_t> first_ids) {
        cp::CompositeRace r;
        r.name = name;
        for (const cmap::ArmorSkinFacts& f : in.skins)
            for (uint32_t first : first_ids)
                if (f.skin_id >= first && f.skin_id < first + 6) r.file_data[f.token].token = f.token;
        comp.races.push_back(std::move(r));
    };
    race("NornMale", {100, 200});
    race("HumanMale", {200});
    race("CharrMale", {200});
    race("CharrFemale", {});  // shares CharrMale's armor
    comp.races.back().variant_ref_race = token_of("charrmale");
    ar::Catalogue cat = ar::group(in);
    ar::mark_races(cat, comp);
    const ar::ArmorSet* stag = cat.find("stag.h");
    const ar::ArmorSet* plain = cat.find("plain.l");
    CHECK(stag && plain);
    if (!stag || !plain) return;
    CHECK(stag->race_limited);
    CHECK(stag->races == std::vector<std::string>{"NornMale"});
    CHECK_FALSE(plain->race_limited);
    CHECK_EQ(plain->races.size(), size_t{4});
    CHECK(ar::race_has_piece(comp, "CharrFemale", plain->slots[0].primary.token));
    CHECK_FALSE(ar::race_has_piece(comp, "CharrFemale", stag->slots[0].primary.token));
    CHECK_FALSE(ar::race_has_piece(comp, "Tengu", plain->slots[0].primary.token));
}

CM_TEST(armor_sets, skin_names_are_read_from_the_names_file) {
    const std::filesystem::path p = std::filesystem::temp_directory_path() / "cm_test_armor_names.tsv";
    {
        std::ofstream f(p, std::ios::binary);
        f << "35\t152\tAn item\n66\t152\tDraconic Helm\r\n66\t153\t\n66\tx\tBad\n66\t154\tName with\ttab\n";
    }
    const auto names = ar::read_skin_names(p);
    CHECK_EQ(names.size(), size_t{2});
    CHECK(names.count(152) && names.at(152) == "Draconic Helm");
    CHECK(names.count(154) && names.at(154) == "Name with\ttab");
    std::filesystem::remove(p);
    CHECK(ar::read_skin_names(p).empty());
}

// ---- the live game ----

CM_TEST(armor_sets_dat, the_live_game_has_the_sets_the_design_measured) {
    castlemist::test_armor::RealData& rd = castlemist::test_armor::real_data();
    const ar::Catalogue& cat = rd.catalogue;
    std::printf("\n  content map: %.1f s; grouping: %.1f ms; %zu armor skins, %zu groups\n", rd.content_map_s,
                rd.grouping_ms, cat.skins, cat.sets.size());
    CHECK(cat.skins >= 4700);
    size_t tokens = 0;
    for (const cmap::ArmorSkinFacts& f : cmap::armor_skins()) tokens += f.token != 0;
    CHECK(tokens >= 4700);

    ar::Filter full;
    full.complete_only = true;
    const size_t complete = ar::filter(cat, full).size();
    std::printf("  full sets: %zu; listed by default: %zu\n", complete, ar::filter(cat, {}).size());
    CHECK(complete >= 300);

    // Draconic, heavy: the six skins, found by internal name (and by name when names are given).
    const ar::ArmorSet* draconic = cat.find("dragon.h");
    CHECK(draconic != nullptr);
    if (draconic) {
        std::vector<uint32_t> got;
        for (const ar::SetSlot& s : draconic->slots) got.push_back(s.primary.skin_id);
        CHECK(got == (std::vector<uint32_t>{152, 138, 131, 246, 132, 140}));
        CHECK(draconic->found_by & ar::FoundInternalName);
        if (rd.names) {
            CHECK(draconic->found_by & ar::FoundName);
            CHECK_EQ(draconic->display_name, std::string("Draconic"));
        }
    }
    // Box 83365 (Warbeast Armor Box) grants one full set in each weight.
    int warbeast = 0;
    for (const ar::ArmorSet& s : cat.sets)
        if (s.complete() && std::find(s.boxes.begin(), s.boxes.end(), 83365u) != s.boxes.end())
            warbeast |= 1 << s.weight;
    CHECK_EQ(warbeast, (1 << ar::Light) | (1 << ar::Medium) | (1 << ar::Heavy));
    // The Special Ops list names 18 skins: three full sets.
    const std::string guid = "a286e8f64f41d347b1e3be36bbe4ed36";
    size_t listed = 0;
    for (const cmap::SkinList& l : cmap::skin_lists())
        if (l.guid[0] == 0xa2 && l.guid[1] == 0x86 && l.guid[15] == 0x36) listed = l.skins.size();
    CHECK_EQ(listed, size_t{18});
    int special = 0;
    for (const ar::ArmorSet& s : cat.sets)
        if (s.complete() && std::find(s.lists.begin(), s.lists.end(), guid) != s.lists.end()) special |= 1 << s.weight;
    CHECK_EQ(special, (1 << ar::Light) | (1 << ar::Medium) | (1 << ar::Heavy));
    // Achievement 3635 (Dress Rehearsal) rewards Spearmarshal's in three weights.
    int rewarded = 0;
    for (const ar::ArmorSet& s : cat.sets)
        if (s.complete() && std::find(s.achievements.begin(), s.achievements.end(), 3635u) != s.achievements.end())
            rewarded |= 1 << s.weight;
    CHECK_EQ(rewarded, (1 << ar::Light) | (1 << ar::Medium) | (1 << ar::Heavy));
    // Review 2026-12-21. Boxes are no longer cut at 64 skins; outfit pieces are left out; a
    // choice of pieces (item 82450) is not a set; one name is one set unless both are full.
    std::printf("  box 95080: %zu skins, box 95087: %zu; outfit skins left out: %zu\n", cmap::item_links(95080).size(),
                cmap::item_links(95087).size(), cat.outfit_skins);
    CHECK(cmap::item_links(95080).size() > 100);
    CHECK(cmap::item_links(95087).size() > 64);
    CHECK(cat.outfit_skins > 200);
    for (const ar::ArmorSet& s : cat.sets) {
        CHECK(!s.key.starts_with("box8") && !s.key.starts_with("box9"));
        for (const ar::AlsoIn& a : s.also_in) {  // "also in" runs both ways
            const ar::ArmorSet* other = cat.find(a.key);
            CHECK(other != nullptr);
            if (!other) continue;
            bool back = false;
            for (const ar::AlsoIn& b : other->also_in) back = back || b.key == s.key;
            CHECK(back);
        }
    }
    if (draconic) {  // its box also holds a light and a medium set with other names
        CHECK(draconic->also_in.empty());
        CHECK_EQ(draconic->same_box.size(), size_t{2});
    }
    if (rd.names) {
        const ar::ArmorSet* koda = cat.find("kodanh.h");
        CHECK(koda && koda->display_name == "Koda" && koda->other_names.empty());
        for (const char* key : {"seasagel.l", "seasagem.m", "seasageh.h"}) {
            const ar::ArmorSet* sea = cat.find(key);
            CHECK(sea && sea->complete() && sea->display_name == "Seaside Scholar's");
        }
        CHECK(cat.find("seasageal.l") == nullptr);
        const ar::ArmorSet* scale = cat.find("scale.h");
        const ar::ArmorSet* scalemed = cat.find("scalemed.h");
        CHECK(scale && scalemed && scale->complete() && scalemed->complete());
        size_t with_names = 0;
        for (const ar::ArmorSet& s : cat.sets) with_names += s.key.starts_with("cult") && s.variants.size() >= 3;
        CHECK_EQ(with_names, size_t{9});  // the nine shared cultural codes
        // Review 2026-12-22: no name misses a slot that has a piece for it, and an aquatic
        // helm does not cost a set its Name badge.
        for (const ar::ArmorSet& s : cat.sets)
            for (const ar::Variant& v : s.variants)
                for (size_t i = 0; i < v.skins.size(); ++i) {
                    if (v.skins[i]) continue;
                    bool fits = false;  // a piece marked for the name's race, in no other name
                    for (const ar::Piece& p : s.slots[i].alternates) fits = fits || (v.races && (p.races & v.races));
                    if (fits) std::printf("  %s: %s has no %s\n", s.key.c_str(), v.name.c_str(), ar::slot_name(s.slots[i].slot));
                    CHECK_FALSE(fits);
                }
        const ar::ArmorSet* magus = cat.find("cultlad.l");
        CHECK(magus && magus->variant("Magus") && magus->variant("Magus")->skins[0] == 340);
        const ar::ArmorSet* hero = cat.find("olympusfh.h");
        CHECK(hero && hero->variant("Glorious Hero's") && hero->variant("Glorious Hero's")->skins[0] == 5603);
        for (const char* key : {"defense.h", "urban.m", "angel.l"}) {
            const ar::ArmorSet* s = cat.find(key);
            CHECK(s && (s->found_by & ar::FoundName));
        }
    }
    // Warden Coat 517: its default dyes and its sibling record.
    const cmap::ArmorSkinFacts* warden = cmap::armor_skin(517);
    CHECK(warden != nullptr);
    if (warden) {
        CHECK_EQ(warden->token, 0x00000348C28A32A3ull);
        CHECK(warden->default_dyes == (std::array<uint32_t, 4>{67, 19, 18, 1}));
        CHECK_EQ(int{warden->slot}, int{ar::Coat});
        CHECK_EQ(int{warden->weight}, int{ar::Heavy});
        CHECK(warden->sibling != 0);
        CHECK_EQ(int{warden->races}, int{cmap::kRaceSylvari});
    }
}
