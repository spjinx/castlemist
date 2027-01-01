/// @file
/// @brief Character Creation's random picks (ui/char_random.h), without an archive: the same seed picks the
///        same, only what fits is picked, weapons go together, a look stays inside what the race has.

#include "test_framework.h"

#include "castlemist/ui/char_random.h"

#include <algorithm>
#include <cmath>
#include <set>

using namespace castlemist::ui::char_editor;
using castlemist::cmap::SkinFacts;

namespace {

WardrobeRow row(uint32_t id, uint8_t type, uint8_t part, uint8_t weight = SkinFacts::kUnknown, bool fits = true, const std::string& name = "x") {
    WardrobeRow r;
    r.skin = id;
    r.facts.type = type;
    r.facts.part = part;
    r.facts.weight = weight;
    r.slots = wardrobe_slots(r.facts);
    r.fits = fits;
    r.name = r.key = name;
    return r;
}

// Twenty of each kind of armor in each weight, twenty of each weapon, back items, outfits. An odd id does not fit.
std::vector<WardrobeRow> wardrobe() {
    std::vector<WardrobeRow> rows;
    uint32_t id = 1000;
    for (uint8_t part = 0; part < 7; ++part)
        for (uint8_t weight = 0; weight < 4; ++weight)
            for (int i = 0; i < 20; ++i, ++id) rows.push_back(row(id, SkinFacts::kArmor, part, weight, id % 2 == 0));
    for (uint8_t part = 0; part <= 24; ++part)
        for (int i = 0; i < 20; ++i, ++id) rows.push_back(row(id, SkinFacts::kWeapon, part, SkinFacts::kUnknown, id % 2 == 0));
    for (int i = 0; i < 20; ++i, ++id) rows.push_back(row(id, SkinFacts::kBack, 0, SkinFacts::kUnknown, id % 2 == 0));
    for (int i = 0; i < 20; ++i, ++id) {
        WardrobeRow r = row(id, SkinFacts::kUnknown, SkinFacts::kUnknown, SkinFacts::kUnknown, id % 2 == 0);
        r.outfit = true;
        r.slots = 1u << static_cast<int>(Slot::Outfit);
        rows.push_back(r);
    }
    rows.push_back(row(2, SkinFacts::kArmor, 0, 3, true, ""));   // no name: the wardrobe does not list it either
    return rows;
}

const WardrobeRow& of(const std::vector<WardrobeRow>& rows, uint32_t skin) {
    return *std::find_if(rows.begin(), rows.end(), [&](const WardrobeRow& r) { return r.skin == skin; });
}

LookChoices choices() {
    LookChoices c;
    c.faces = {0, 2, 5};
    c.hairs = {1, 3, 4};
    c.ears = {0, 1};
    c.beards = {0, 1, 2};
    c.patterns = {0, 1};
    c.physiques = {0, 1, 2, 3};
    c.skin = {10, 11};
    c.hair = {20, 21};
    c.hair2 = {25, 26};
    c.eyes = {30};
    c.pattern_colors = {40, 41};
    c.glow = {50};
    c.sliders = {"Jaw Width", "Nose Tip Angle", "Eye Size"};
    return c;
}

} // namespace

CM_TEST(char_random, the_same_seed_picks_the_same) {
    const std::vector<WardrobeRow> rows = wardrobe();
    for (uint64_t seed = 0; seed < 50; ++seed) {
        Dice a(seed), b(seed);
        const RandomSkins one = random_armor(rows, a), two = random_armor(rows, b);
        CHECK(one.slots == two.slots);
        CHECK(random_weapons(rows, a).slots == random_weapons(rows, b).slots);
        CHECK(random_look(choices(), a) == random_look(choices(), b));
        CHECK(random_outfits(rows, 0, a) == random_outfits(rows, 0, b));
    }
    // The numbers themselves: another compiler gives the same ones.
    Dice d(1);
    const size_t first[] = {d.below(1000), d.below(1000), d.below(1000)};
    Dice again(1);
    for (const size_t n : first) CHECK_EQ(again.below(1000), n);
    CHECK_EQ(d.below(0), size_t{0});
    // And other seeds pick others.
    std::set<uint32_t> coats;
    for (uint64_t seed = 0; seed < 100; ++seed) {
        Dice dice(seed);
        coats.insert(random_armor(rows, dice).slots.at(Slot::Chest).front());
    }
    CHECK(coats.size() > 20);
}

CM_TEST(char_random, armor_is_a_whole_set_of_one_weight_that_fits) {
    const std::vector<WardrobeRow> rows = wardrobe();
    std::set<int> weights;
    for (uint64_t seed = 0; seed < 300; ++seed) {
        Dice dice(seed);
        const RandomSkins set = random_armor(rows, dice);
        weights.insert(set.weight);
        CHECK_EQ(set.slots.size(), size_t{7});
        for (const auto& [slot, skins] : set.slots) {
            CHECK_EQ(skins.size(), kRandomTries);
            CHECK_EQ(std::set<uint32_t>(skins.begin(), skins.end()).size(), skins.size());
            for (const uint32_t skin : skins) {
                const WardrobeRow& r = of(rows, skin);
                CHECK(r.fits);
                CHECK(r.slots & (1u << static_cast<int>(slot)));
                CHECK_FALSE(r.key.empty());
                if (slot == Slot::Back) continue;
                CHECK_EQ(int(r.facts.weight), int(set.weight));
                CHECK(r.facts.part != 4);   // a breather
            }
        }
    }
    CHECK(weights == (std::set<int>{1, 2, 3}));
    // A slot with nothing of that weight takes another, and one with nothing at all is left alone.
    const std::vector<WardrobeRow> few = {row(2, SkinFacts::kArmor, 0, 3), row(4, SkinFacts::kArmor, 5, 1), row(5, SkinFacts::kArmor, 3, 1, false)};
    Dice dice(3);
    const RandomSkins set = random_armor(few, dice);
    CHECK(set.slots.at(Slot::Chest) == std::vector<uint32_t>{2});
    CHECK(set.slots.at(Slot::Boots) == std::vector<uint32_t>{4});
    CHECK_EQ(set.slots.size(), size_t{2});
    CHECK(random_armor({}, dice).slots.empty());
}

CM_TEST(char_random, an_outfit_is_another_one_that_fits) {
    const std::vector<WardrobeRow> rows = wardrobe();
    uint32_t worn = 0;
    for (uint64_t seed = 0; seed < 100; ++seed) {
        Dice dice(seed);
        const std::vector<uint32_t> ids = random_outfits(rows, worn, dice);
        CHECK_EQ(ids.size(), kRandomTries);
        for (const uint32_t id : ids) {
            CHECK(of(rows, id).outfit);
            CHECK(of(rows, id).fits);
            CHECK(id != worn);
        }
        worn = ids.front();
    }
}

CM_TEST(char_random, weapons_go_together) {
    const std::vector<WardrobeRow> rows = wardrobe();
    std::set<int> alone;
    std::set<std::pair<int, int>> pairs;
    for (uint64_t seed = 0; seed < 3000; ++seed) {
        Dice dice(seed);
        const RandomSkins set = random_weapons(rows, dice);
        CHECK_EQ(set.slots.size(), size_t{3});   // what is not held is taken off
        const std::vector<uint32_t>&main = set.slots.at(Slot::MainHand), &off = set.slots.at(Slot::OffHand), &shield = set.slots.at(Slot::Shield);
        CHECK_FALSE(main.empty());
        CHECK(off.empty() || shield.empty());
        const std::vector<uint32_t>& second = off.empty() ? shield : off;
        const int part = of(rows, main.front()).facts.part;
        for (const uint32_t skin : main) CHECK_EQ(int(of(rows, skin).facts.part), part);
        for (const std::vector<uint32_t>* list : {&main, &off, &shield})
            for (const uint32_t skin : *list) {
                CHECK(of(rows, skin).fits);
                CHECK_FALSE(is_bundle(of(rows, skin).facts));
            }
        if (second.empty()) {
            CHECK(two_handed(static_cast<uint8_t>(part)));
            alone.insert(part);
        } else {
            const int other = of(rows, second.front()).facts.part;
            for (const uint32_t skin : second) CHECK_EQ(int(of(rows, skin).facts.part), other);
            CHECK_FALSE(two_handed(static_cast<uint8_t>(part)));
            CHECK(weapons_pair(static_cast<uint8_t>(part), static_cast<uint8_t>(other)));
            CHECK_EQ(other == 16, !shield.empty());
            pairs.emplace(part, other);
        }
    }
    CHECK_EQ(alone.size(), size_t{7});
    // Every pair the table allows comes up, and no other.
    size_t legal = 0;
    for (uint8_t a = 0; a < 25; ++a)
        for (uint8_t b = 0; b < 25; ++b) legal += weapons_pair(a, b);
    CHECK_EQ(pairs.size(), legal);
    // Nothing for the hands: nothing is taken off either.
    Dice dice(1);
    CHECK(random_weapons({row(2, SkinFacts::kWeapon, 17), row(4, SkinFacts::kWeapon, 20)}, dice).slots.empty());
}

CM_TEST(char_random, the_table_of_pairs_is_the_games) {
    CHECK(weapons_pair(0, 0));      // two swords
    CHECK(weapons_pair(5, 13));     // dagger and focus: an elementalist
    CHECK(weapons_pair(11, 16));    // scepter and shield: a guardian
    CHECK(weapons_pair(8, 8));      // two pistols
    CHECK(weapons_pair(4, 15));     // axe and warhorn
    CHECK(weapons_pair(0, 14));     // sword and torch
    CHECK_FALSE(weapons_pair(0, 11));    // a scepter is for the main hand
    CHECK_FALSE(weapons_pair(13, 0));    // and a focus for the off hand
    CHECK_FALSE(weapons_pair(6, 16));    // a greatsword takes both
    CHECK_FALSE(weapons_pair(8, 4));     // no profession has a pistol there and an axe here
    CHECK(two_handed(19));               // the spear, on land
    CHECK_FALSE(two_handed(20));         // the harpoon gun
    CHECK_FALSE(two_handed(21));         // the trident
}

CM_TEST(char_random, a_look_stays_inside_what_the_race_has) {
    const LookChoices c = choices();
    const auto among = [](const auto& list, auto v) { return std::find(list.begin(), list.end(), v) != list.end(); };
    int beards = 0, patterns = 0;
    std::set<int> faces, hairs;
    float furthest = 0;
    for (uint64_t seed = 0; seed < 1000; ++seed) {
        Dice dice(seed);
        const castlemist::character::CharacterLook look = random_look(c, dice);
        faces.insert(look.face), hairs.insert(look.hair);
        CHECK(among(c.faces, look.face) && among(c.hairs, look.hair) && among(c.ears, look.ears) && among(c.physiques, look.physique));
        CHECK(look.beard == -1 || among(c.beards, look.beard));
        CHECK(look.pattern == -1 || among(c.patterns, look.pattern));
        beards += look.beard >= 0, patterns += look.pattern >= 0;
        CHECK(among(c.skin, look.skin_color) && among(c.hair, look.hair_color) && among(c.hair2, look.hair_color2) &&
              among(c.eyes, look.eye_color));
        CHECK(among(c.pattern_colors, look.pattern_color) && (!look.glow_color || (look.pattern >= 0 && among(c.glow, look.glow_color))));
        CHECK(look.glow_intensity >= 0.4f && look.glow_intensity <= 1.0f);
        for (const auto& [name, at] : look.sliders) {
            CHECK(among(c.sliders, name));
            furthest = std::max(furthest, std::fabs(at - 0.5f));
        }
    }
    CHECK_EQ(faces.size(), c.faces.size());
    CHECK_EQ(hairs.size(), c.hairs.size());
    CHECK(beards > 500 && beards < 700);
    CHECK(patterns > 600 && patterns < 800);
    CHECK(furthest <= kSliderReach + 1e-4f);
    CHECK(furthest > 0.12f);
    // A race without beards, patterns and glow has none.
    LookChoices bare;
    bare.faces = {0};
    Dice dice(1);
    const castlemist::character::CharacterLook look = random_look(bare, dice);
    CHECK(look.beard == -1 && look.pattern == -1 && look.physique == -1 && !look.glow_color && look.sliders.empty());
}

CM_TEST(char_random, dyes_are_of_the_palette) {
    castlemist::cmap::Palette palette;
    for (uint32_t id : {1u, 7u, 8u, 9u, 10u}) palette.colors.push_back({id, std::vector<castlemist::cmap::ColorShift>(4)});
    palette.colors.push_back({11, {}});   // no shift known
    std::set<uint32_t> seen;
    for (uint64_t seed = 0; seed < 200; ++seed) {
        Dice dice(seed);
        for (const uint32_t id : random_dyes(&palette, dice)) seen.insert(id);
    }
    CHECK(seen == (std::set<uint32_t>{7, 8, 9, 10}));   // not Dye Remover
    Dice dice(1);
    CHECK(random_dyes(nullptr, dice) == (std::array<uint32_t, 4>{}));
}
