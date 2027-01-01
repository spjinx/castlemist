/// @file
/// @brief The rules of a build link (castlemist/format/build_book.h) on a small book made here, and
///        what is said about a text that is no build link. The game's own files: test_build_book_dat.cpp.

#include "build_links.h"
#include "test_framework.h"

#include "castlemist/format/build_book.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace castlemist::build;
namespace chat = castlemist::chat;

namespace {

constexpr uint8_t kRanger = 4, kElementalist = 6, kRevenant = 9;

/// Two plain specializations and an elite one for the ranger, three legends for the revenant.
Book small_book() {
    Book b;
    const auto spec = [&](uint8_t id, uint8_t profession, bool elite) {
        Spec s;
        s.id = id, s.profession = profession, s.elite = elite;
        b.specs.push_back(s);
    };
    spec(8, kRanger, false), spec(30, kRanger, false), spec(5, kRanger, true), spec(55, kRanger, true);
    spec(3, kRevenant, false), spec(52, kRevenant, true);
    const auto skill = [&](uint16_t palette, uint8_t profession, uint8_t legend, uint8_t needs, Use use, bool water, uint32_t id) {
        b.skills.push_back({palette, profession, legend, needs, use, false, water, id});
    };
    skill(100, kRanger, 0, 0, Use::Heal, true, 1000);
    skill(101, kRanger, 0, 0, Use::Utility, true, 1001);
    skill(102, kRanger, 0, 0, Use::Utility, false, 1002);
    skill(103, kRanger, 0, 5, Use::Utility, true, 1003);
    skill(104, kRanger, 0, 0, Use::Elite, true, 1004);
    uint16_t palette = 200;
    for (const Use use : {Use::Heal, Use::Utility, Use::Utility, Use::Utility, Use::Elite}) {
        for (uint8_t legend = 1; legend <= chat::kLegends; ++legend)
            skill(palette, kRevenant, legend, legend == 1 ? 52 : legend > 4 ? 77 : 0, use, true, palette * 10u + legend);
        ++palette;
    }
    b.pets = {{1, 0, 0, 0, true, false}, {2, 0, 0, 0, true, true}, {3, 0, 0, 0, false, true}};
    Weapon axe{5, 5, {}};
    axe.skills.push_back({.profession = kRanger, .slot = 1, .skill = 1});
    axe.skills.push_back({.profession = kRanger, .slot = 1, .spec = 5, .skill = 2});
    axe.skills.push_back({.profession = kElementalist, .slot = 1, .element = 1, .skill = 11});
    axe.skills.push_back({.profession = kElementalist, .slot = 1, .element = 4, .skill = 14});
    axe.skills.push_back({.profession = kRanger, .slot = 3, .nothing = true, .skill = 3});
    axe.skills.push_back({.profession = kRanger, .slot = 3, .other = 9, .skill = 4});
    b.weapons = {axe};
    return b;
}
const Book& book() {
    static const Book b = small_book();
    return b;
}
bool says(const std::string& all, const char* part) { return all.find(part) != std::string::npos; }

} // namespace

CM_TEST(build_book, a_specialization_is_there_once_and_an_elite_one_only_last) {
    BuildLink b = new_build(book(), kRanger);
    b = with_spec(book(), b, 0, 5);
    CHECK_EQ(int(b.specs[0].id), 0);
    b = with_spec(book(), b, 0, 3);   // a revenant's
    CHECK_EQ(int(b.specs[0].id), 0);
    b = with_spec(book(), b, 0, 8);
    b = with_trait(b, 0, 1, 2);
    b = with_spec(book(), b, 1, 30);
    b = with_spec(book(), b, 1, 8);   // the two change places, traits and all
    CHECK(b.specs[0].id == 30 && b.specs[1].id == 8 && b.specs[1].picks[1] == 3);
    b = with_spec(book(), b, 2, 5);
    b = with_spec(book(), b, 2, 8);   // the elite one cannot go to the second line
    CHECK(b.specs[2].id == 8 && b.specs[2].picks[1] == 3 && b.specs[1].id == 0);
    CHECK_EQ(specs_for(book(), b, 0).size(), size_t(2));
    CHECK_EQ(specs_for(book(), b, 2).size(), size_t(4));
    CHECK(problems(book(), b).empty());
}

CM_TEST(build_book, a_second_click_takes_a_trait_out) {
    BuildLink b = with_spec(book(), new_build(book(), kRanger), 0, 8);
    CHECK(with_trait(b, 1, 0, 0) == b);   // nothing in that line
    b = with_trait(b, 0, 0, 0);
    CHECK_EQ(int(b.specs[0].picks[0]), 1);
    b = with_trait(b, 0, 0, 0);
    CHECK_EQ(int(b.specs[0].picks[0]), 0);
}

CM_TEST(build_book, skills_go_where_they_fit) {
    BuildLink b = new_build(book(), kRanger);
    CHECK(with_skill(book(), b, 0, false, 101) == b);   // no heal skill
    CHECK(with_skill(book(), b, 1, true, 102) == b);    // not under water
    CHECK(with_skill(book(), b, 1, false, 103) == b);   // without its specialization
    CHECK(with_skill(book(), b, 1, false, 200) == b);   // a revenant's
    b = with_skill(book(), b, 1, false, 101);
    b = with_skill(book(), b, 2, false, 102);
    b = with_skill(book(), b, 3, false, 101);   // it moves, it is not there twice
    CHECK(b.skills[2] == 0 && b.skills[4] == 102 && b.skills[6] == 101);
    b = with_spec(book(), b, 2, 5);
    CHECK_EQ(skills_for(book(), b, 1, false).size(), size_t(3));
    CHECK_EQ(skills_for(book(), b, 1, false).front()->spec, uint8_t(5));
    b = with_skill(book(), b, 1, true, 103);
    CHECK_EQ(int(b.skills[3]), 103);
    b = with_spec(book(), b, 2, 55);   // and goes with its specialization
    CHECK_EQ(int(b.skills[3]), 0);
    CHECK(problems(book(), b).empty());
    b.skills[3] = 102;
    CHECK_EQ(problems(book(), b).size(), size_t(1));
}

CM_TEST(build_book, pets_stay_in_their_element) {
    BuildLink b = new_build(book(), kRanger);
    CHECK(with_pet(book(), b, 0, 3) == b && with_pet(book(), b, 2, 1) == b);
    b = with_pet(book(), b, 0, 1);
    b = with_pet(book(), b, 1, 2);
    b = with_pet(book(), b, 0, 2);
    CHECK(b.own[0] == 2 && b.own[1] == 1);
    CHECK(pets_for(book(), false).size() == 2 && pets_for(book(), true).size() == 2);
}

CM_TEST(build_book, a_revenant_has_two_legends_and_their_skills) {
    BuildLink b = new_build(book(), kRevenant);
    CHECK(b.own[0] && b.own[1] && b.own[0] != b.own[1] && !b.own[2]);
    CHECK(b.skills[0] == 200 && b.skills[2] == 201 && b.skills[8] == 204 && b.inactive(0) == 201 && b.inactive(3) == 0);
    CHECK_EQ(skill_in(book(), b, 0, false)->skill, 2000u + b.own[0]);
    CHECK(with_legend(book(), b, 0, 1) == b);   // it needs its specialization
    b = with_skill(book(), b, 1, false, 203);
    CHECK(b.skills[2] == 203 && b.skills[6] == 201);
    const BuildLink turned = with_legend(book(), b, 0, b.own[1]);
    CHECK(turned.own[0] == b.own[1] && turned.skills[2] == 201 && turned.inactive(0) == 203);
    CHECK(with_legend(book(), turned, 0, turned.own[1]) == b);
    b = with_spec(book(), b, 2, 52);
    b = with_legend(book(), b, 2, 1);
    CHECK(b.own[2] == 1 && b.own[3] && b.skills[1] == 200);
    b = with_spec(book(), b, 2, 3);
    CHECK(b.own[2] != 1 && b.own[2] != b.own[3]);
    CHECK(problems(book(), b).empty());
}

CM_TEST(build_book, weapons_and_their_skills) {
    BuildLink b = new_build(book(), kRanger);
    b.lists = false;
    CHECK(with_weapon(book(), b, 6) == b);
    b = with_weapon(book(), b, 5);
    CHECK(b.lists && b.weapons.size() == 1);
    CHECK_EQ(weapon_rows(book(), b, 5).at(0).skills[0], 1u);
    CHECK_EQ(weapon_rows(book(), b, 5).at(0).skills[2], 3u);
    b = with_spec(book(), b, 2, 5);
    CHECK_EQ(weapon_rows(book(), b, 5).at(0).skills[0], 2u);
    CHECK(with_weapon(book(), b, 5).weapons.empty());
    const auto rows = weapon_rows(book(), new_build(book(), kElementalist), 5);
    CHECK(rows.size() == 2 && rows[0].element == 1 && rows[1].skills[0] == 14);
}

CM_TEST(build_book, published_links_are_written_again_byte_for_byte) {
    size_t shorts = 0;
    for (const char* link : kKnownBuildLinks) {
        const Pasted p = read_pasted(link);
        CHECK(p.build && p.wrong.empty());
        CHECK_EQ(chat::encode_build(*p.build), std::string(link));
        CHECK(is_build_link(link));
        shorts += !p.build->lists;
    }
    CHECK(shorts > 10 && shorts < std::size(kKnownBuildLinks) - 10);
}

CM_TEST(build_book, a_wrong_text_gets_one_plain_sentence) {
    const std::string good = kKnownBuildLinks[0];
    CHECK(read_pasted("").wrong.empty() && !read_pasted(" \r\n").build);
    CHECK(read_pasted("  " + good + "\n").build.has_value());
    CHECK(read_pasted("My build: " + good + " and [&AgGqtgAA]").build.has_value());
    CHECK(read_pasted("[&AgGqtgAA] with " + good).build.has_value());
    CHECK(read_pasted("[&DAYAAAAmAAAA] with " + good).build.has_value());   // a WvW link starts with a D too
    CHECK(says(read_pasted("hello").wrong, "no build link"));
    CHECK(says(read_pasted("[&AgGqtgAA]").wrong, "another kind: Item"));
    CHECK(says(read_pasted(good.substr(0, 20)).wrong, "end of the link is missing"));
    CHECK(says(read_pasted(good.substr(0, 22) + "]").wrong, "cut short"));
    CHECK(says(read_pasted("[&DQ==]").wrong, "cut short"));
    for (const std::string text : {std::string("hello"), std::string("[&"), std::string("[&]"), good.substr(0, 30), std::string("[&DQ]"), std::string(5000, 'D')}) {
        const Pasted p = read_pasted(text);
        CHECK(!p.build && !p.wrong.empty() && p.wrong.back() == '.');
        CHECK(p.wrong.find('\n') == std::string::npos && p.wrong.size() < 160);
    }
    CHECK(!is_build_link("My build: " + good) && !is_build_link("[&AgGqtgAA]") && !is_build_link(good + good));
}
