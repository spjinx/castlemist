/// @file
/// @brief Tests for the skill bars (skillfx/skill_bars.h) on made-up packs and tables.

#include "content_maker.h"
#include "test_framework.h"

#include "castlemist/skillfx/skill_bars.h"

#include <algorithm>
#include <initializer_list>

using namespace castlemist;
using namespace castlemist::skillfx;
using castlemist::test::Maker;

namespace {

struct Entry {
    uint32_t skill, buff = 0, mode = 3, state = kAnyState, main = kAnyWeapon, off = kAnyWeapon, spec = 0, how = 0;
};
/// A bar with one place.
uint32_t bar(Maker& m, uint32_t id, uint32_t kind, uint32_t weapon, uint32_t profession, uint32_t place, std::initializer_list<Entry> all) {
    const uint32_t at = m.object(65, 100 + 24 + uint32_t(all.size()) * 112, id);
    m.num(at + 64, kind), m.num(at + 68, weapon);
    m.ptr(at + 48, at + 100), m.num(at + 56, 1);
    m.num(at + 100, profession), m.num(at + 104, place);
    m.ptr(at + 108, at + 124), m.num(at + 116, uint32_t(all.size()));
    uint32_t e = at + 124;
    for (const Entry& x : all) {
        m.ptr(e, x.skill);
        if (x.buff) m.ptr(e + 8, x.buff);
        m.num(e + 20, x.mode), m.num(e + 24, 2);
        m.num(e + 36, x.state), m.num(e + 40, kAnyState);
        m.num(e + 72, x.main), m.num(e + 76, x.off);
        if (x.spec) m.ptr(e + 80, x.spec);
        m.num(e + 96, x.how);
        e += 112;
    }
    return at;
}
uint32_t skill(Maker& m, uint32_t id, uint32_t flags = 1u << 26) {
    const uint32_t at = m.object(64, 160, id);
    m.num(at + 56, flags);
    return at;
}

BarChoice one(uint32_t skill) {
    BarChoice c;
    c.skill = skill;
    return c;
}

/// A guardian with a sword, a focus and a hammer, a tome, and two heals.
SkillBars table() {
    SkillBars b;
    const auto slot = [](uint8_t place, std::vector<BarChoice> c, uint8_t profession = 1) { return BarSlot{profession, place, std::move(c)}; };
    BarChoice stealth = one(11), elite = one(12);
    stealth.buff = 900, elite.spec = 62;
    b.bars.push_back({1, 2, 0, {slot(3, {stealth, elite, one(10)}), slot(4, {one(13)})}});
    b.bars.push_back({2, 2, 13, {slot(6, {one(20)}), slot(7, {one(21)})}});
    b.bars.push_back({3, 2, 1, {slot(3, {one(30)}), slot(6, {one(31)})}});
    b.bars.push_back({4, 0, kAnyWeapon, {slot(3, {one(40)})}});   // in the tome
    BarChoice away = one(51);
    away.buff = 901;
    b.bars.push_back({5, 0, kAnyWeapon, {slot(9, {away, one(50)}), slot(10, {one(10586)})}});   // the keys; the second is locked
    b.bars.push_back({6, 0, kAnyWeapon, {slot(2, {one(60)})}});
    b.bars.push_back({7, 0, kAnyWeapon, {slot(2, {one(61)})}});
    b.weapon_bars = {{0, 1}, {13, 2}, {1, 3}};
    b.key_bars[1] = 5;
    b.specs.push_back({62, 1, true, 700, {}});
    b.picks = {{6, 1, 2, false}, {7, 1, 2, true}};
    b.forms.push_back({50, {901}, 0, 4});
    for (uint32_t s : {10, 11, 12, 13, 20, 21, 30, 31, 40, 50, 51, 60, 61}) b.on_land.insert(s);
    return b;
}

}  // namespace

// The choices with their rules, and that the arena's own are left out.
CM_TEST(skill_bars, reads_a_bar) {
    Maker m;
    const uint32_t plain = skill(m, 10), hidden = skill(m, 11), arena = skill(m, 12), water = skill(m, 13, 1u << 28);
    const uint32_t stealth = m.object(64, 160, 900), spec = m.object(386, 120, 62);
    m.num(stealth + 88, 1), m.num(stealth + 52, 4711);
    m.num(spec + 44, 700), m.num(spec + 56, 1);
    bar(m, 7, 2, 0, 1, 3, {{arena, 0, 1}, {hidden, stealth}, {plain, 0, 3, 2, kAnyWeapon, 13, spec, 1}, {water, 0, 3, kAnyState, kAnyWeapon, kAnyWeapon, spec, 2}});
    const uint32_t guardian = m.object(315, 260, 1);
    m.num(guardian + 168, 1), m.ptr(guardian + 184, guardian + 210), m.num(guardian + 192, 1);
    m.ptr(guardian + 210, spec);

    const SkillBars b = read_skill_bars(m.set());
    CHECK_EQ(b.bars.size(), size_t(1));
    const Bar* at = b.bar(7);
    CHECK(at != nullptr);
    CHECK_EQ(int(at->weapon), 0);
    const BarSlot* s = at->slot(1, bar_place::kWeapon);
    CHECK(s != nullptr);
    CHECK_EQ(s->choices.size(), size_t(3));
    CHECK_EQ(s->choices[0].skill, 11u);
    CHECK_EQ(s->choices[0].buff, 900u);
    CHECK_EQ(int(s->choices[1].state), 2);
    CHECK_EQ(int(s->choices[1].off), 13);
    CHECK_EQ(int(s->choices[1].spec), 62);
    CHECK_EQ(int(s->choices[2].spec), 0);   // "one of the two": the training counts as done
    CHECK_EQ(b.weapon_bars.at(0), 7u);
    CHECK(b.on_land.contains(10) && !b.on_land.contains(13) && b.in_water.contains(13));
    CHECK_EQ(b.specs.size(), size_t(1));
    CHECK_EQ(int(b.specs[0].profession), 1);
    CHECK_EQ(b.boon_names.at(900), 4711u);
}

CM_TEST(skill_bars, the_first_choice_that_fits) {
    const SkillBars b = table();
    BarSetup s;
    s.main = 0, s.off = 13;
    b.settle(s);
    CHECK((b.view(s).weapon == std::array<uint32_t, 5>{10, 13, 0, 20, 21}));
    CHECK_EQ(b.view(s).keys[0], 50u);
    CHECK_EQ(b.view(s).keys[1], 0u);   // locked
    CHECK_EQ(b.view(s).picks[0], 60u);   // the profession's own before one of a people
    s.spec = 62;
    CHECK_EQ(b.view(s).weapon[0], 12u);
    CHECK((b.buffs(s) == std::vector<uint32_t>{900}));
    s.buffs = {900};
    CHECK_EQ(b.view(s).weapon[0], 11u);
    s.in_water = true;
    CHECK_EQ(b.view(s).weapon[0], 0u);
}

CM_TEST(skill_bars, a_setup_is_made_whole) {
    const SkillBars b = table();
    BarSetup s;
    s.main = 5, s.off = 5, s.spec = 18, s.buffs = {4};
    s.picks = {99, 0, 0, 0, 0};
    b.settle(s);
    CHECK_EQ(int(s.main), 0);
    CHECK_EQ(int(s.off), 13);
    CHECK_EQ(int(s.spec), 0);
    CHECK(s.buffs.empty());
    CHECK_EQ(s.picks[0], 6u);
    s.main = 1;   // a hammer takes both hands
    b.settle(s);
    CHECK_EQ(int(s.off), int(kNoWeapon));
    CHECK_EQ(b.view(s).weapon[3], 31u);
    CHECK((b.choices(s, bar_place::kHeal) == std::vector<std::pair<uint32_t, uint32_t>>{{6, 60}, {7, 61}}));
}

CM_TEST(skill_bars, a_kit_goes_in_and_out) {
    const SkillBars b = table();
    BarSetup s;
    b.settle(s);
    CHECK((b.forms_of(s) == std::vector<uint32_t>{50}));
    CHECK(!b.step(s, 10));
    CHECK(b.step(s, 50));
    CHECK_EQ(s.form, 50u);
    CHECK_EQ(b.view(s).weapon[0], 40u);
    CHECK_EQ(b.view(s).keys[0], 51u);   // now it is the way out
    CHECK(b.step(s, 51));
    CHECK_EQ(s.form, 0u);
    CHECK_EQ(b.view(s).weapon[0], 10u);
}

// An elementalist's element, and the one before it of a weaver.
CM_TEST(skill_bars, elements) {
    SkillBars b;
    const auto of = [](uint32_t skill, uint8_t state, uint8_t second = kAnyState) {
        BarChoice c = one(skill);
        c.state = state, c.second = second;
        return c;
    };
    b.bars.push_back({1, 2, 0, {{6, 3, {of(100, 1), of(101, 2)}}, {6, 5, {of(110, 1, 2), of(100, 1), of(101, 2)}}}});
    b.weapon_bars = {{0, 1}};
    b.specs.push_back({56, 6, true, 0, {}});
    for (uint32_t s : {100, 101, 110}) b.on_land.insert(s);
    BarSetup s;
    s.profession = 6;
    b.settle(s);
    CHECK_EQ(int(s.state), 1);
    CHECK_EQ(b.states(s).size(), size_t(4));
    CHECK_EQ(b.state_skill(s, 2), 5493u);
    CHECK(b.step(s, 5493));
    CHECK_EQ(int(s.state), 2);
    CHECK_EQ(b.view(s).weapon[0], 101u);
    s.spec = 56, s.second = 1;
    CHECK_EQ(b.view(s).weapon[2], 110u);   // either way round
    CHECK(b.step(s, 5492));
    CHECK_EQ(int(s.state), 1);
    CHECK_EQ(int(s.second), 2);
}


// The trait lines: a rule asks for a trait, for the boon a trait is, and a locked key waits for one.
CM_TEST(skill_bars, traits_change_the_bar) {
    SkillBars b = table();
    BarChoice ruled = one(14), booned = one(15);
    ruled.trait = 2002, booned.buff = 955;
    auto& weapon = b.bars[0].slots;
    weapon[0].choices.insert(weapon[0].choices.begin(), ruled);
    weapon[1].choices.insert(weapon[1].choices.begin(), booned);
    for (uint32_t s : {14, 15, 70}) b.on_land.insert(s);
    b.specs[0].minors = {2100};
    b.specs[0].majors = {2101, 2102, 2103, 2104, 2105, 2106, 2107, 2108, 2109};
    b.specs.push_back({42, 1, false, 701, {2000}, {2001, 2002, 2003, 2004, 2005, 2006, 2007, 2008, 2009}});
    for (const BarSpec& s : b.specs) {
        b.spec_traits.insert(s.minors.begin(), s.minors.end());
        b.spec_traits.insert(s.majors.begin(), s.majors.end());
    }
    b.trait_buffs = {{2006, 955}};
    b.trait_keys = {{2105, 70}};

    BarSetup s;
    s.main = 0, s.off = 13;
    b.settle(s);
    CHECK_EQ(b.view(s).weapon[0], 10u);
    CHECK(b.traits(s).empty());
    s.lines[0] = {42, {2, 0, 0}};
    b.settle(s);
    CHECK((b.traits(s) == std::vector<uint32_t>{2000, 2002}));
    CHECK_EQ(b.view(s).weapon[0], 14u);
    CHECK_EQ(b.view(s).weapon[1], 13u);
    CHECK((b.buffs(s) == std::vector<uint32_t>{955}));
    s.lines[0].picks[1] = 3;
    CHECK_EQ(b.view(s).weapon[1], 15u);
    CHECK(b.buffs(s).empty());               // the trait does it: no tick for it
    CHECK_EQ(b.view(s).keys[1], 0u);
    s.spec = 62;
    b.settle(s);
    CHECK_EQ(int(s.lines[2].id), 62);        // the elite one's line is the third
    s.lines[2].picks[1] = 2;
    CHECK_EQ(b.view(s).keys[1], 70u);
    CHECK((b.traits(s) == std::vector<uint32_t>{2100, 2000, 2002, 2006, 2105}));

    // Lines that cannot be: twice the same, an elite one without its specialization, a number nobody has.
    s.spec = 0;
    s.lines = {{{42, {1, 9, 0}}, {42, {1, 1, 1}}, {62, {1, 1, 1}}}};
    b.settle(s);
    CHECK_EQ(int(s.lines[0].picks[1]), 0);
    CHECK_EQ(int(s.lines[1].id) + s.lines[2].id, 0);
    s.lines[1] = {99, {1, 1, 1}};
    b.settle(s);
    CHECK_EQ(int(s.lines[1].id), 0);
}
