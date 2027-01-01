/// @file
/// @brief The skill bars of the real game (skillfx/skill_bars.h) against the ones the game's public API gives
///        (/v2/professions, 2026-12-30). Needs GW2_TEST_DAT.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/skillfx/skill_bars.h"
#include "castlemist/skillfx/skill_book.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <set>

using namespace castlemist;
using namespace castlemist::skillfx;

namespace {

SkillBook g_book;

const SkillBars& bars() {
    static SkillBars b;
    static int state = 0;
    if (!state) {
        state = -1;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            Gw2Dat dat;
            load_dat_file(dat, path);
            const auto packs = read_content_packs([&](uint32_t id) -> std::vector<uint8_t> {
                const uint32_t base = get_by_base_id(dat, id);
                if (!base || base > dat.mft_data_list.size()) return {};
                const auto& row = dat.mft_data_list[base - 1];
                return cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, row), row.compression_flag != 0);
            });
            const auto t0 = std::chrono::steady_clock::now();
            b = read_skill_bars(packs);
            g_book = read_skill_book(packs);
            std::printf("  %zu bars, %zu to pick, %zu forms, %zu pets, read in %.0f ms\n", b.bars.size(), b.picks.size(), b.forms.size(), b.pets.size(),
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            state = 1;
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return b;
}

struct Real {
    uint8_t profession, spec, main, off, state, second;
    std::array<uint32_t, 5> weapon;
};
/// Weapons: 0 Sword, 1 Hammer, 2 Longbow, 4 Axe, 5 Dagger, 6 Greatsword, 8 Pistol, 10 Rifle, 11 Scepter, 12 Staff, 13 Focus,
/// 14 Torch, 15 Warhorn, 16 Shield, 19 Spear, 25 none.
constexpr Real kReal[] = {
    {1, 0, 6, 25, 0, 0, {9137, 9081, 9080, 9146, 9147}},
    {2, 0, 19, 25, 0, 0, {72958, 72897, 72959, 72992, 73009}},
    {2, 18, 4, 4, 0, 0, {14369, 14421, 14398, 14418, 14399}},   // two axes
    {3, 0, 10, 25, 0, 0, {6003, 6153, 6004, 6154, 6005}},
    {4, 0, 2, 25, 0, 0, {12510, 12509, 12573, 12511, 12469}},
    {5, 0, 5, 8, 0, 0, {13004, 13097, 13040, 13012, 13113}},    // the third is of both hands
    {5, 58, 10, 25, 0, 0, {41422, 41494, 43916, 41937, 40600}},
    {6, 0, 12, 25, 1, 0, {5491, 5548, 81423, 5680, 5501}},
    {6, 56, 0, 5, 1, 4, {39964, 45313, 46447, 5690, 5522}},     // the third is of fire and earth
    {6, 48, 5, 15, 2, 0, {15716, 5537, 5487, 30864, 30446}},
    {7, 0, 6, 25, 0, 0, {10219, 10333, 10218, 10221, 10220}},
    {7, 66, 5, 0, 0, 0, {62510, 62560, 62607, 10280, 10174}},
    {8, 0, 11, 5, 0, 0, {10698, 10532, 10709, 10705, 10706}},
    {8, 34, 6, 25, 0, 0, {29705, 30163, 30860, 29855, 29740}},
    {9, 0, 12, 25, 16, 17, {29180, 29145, 29288, 29321, 28978}},
    {9, 69, 6, 25, 21, 16, {62913, 62692, 62895, 62921, 62929}},
};

}  // namespace

CM_TEST(skill_bars_dat, weapon_skills_as_in_the_game) {
    const SkillBars& b = bars();
    for (const Real& r : kReal) {
        BarSetup s;
        s.profession = r.profession, s.spec = r.spec, s.main = r.main, s.off = r.off, s.state = r.state, s.second = r.second;
        b.settle(s);
        CHECK_EQ(int(s.main), int(r.main));
        CHECK_EQ(int(s.off), int(r.off));
        const BarView v = b.view(s);
        for (size_t i = 0; i < 5; ++i)
            if (v.weapon[i] != r.weapon[i]) std::printf("  profession %d, weapon %d and %d, place %zu: %u\n", r.profession, r.main, r.off, i + 1, v.weapon[i]);
        CHECK((v.weapon == r.weapon));
    }
}

// A thief out of sight, a guardian's tome, a necromancer's shroud and its way out.
CM_TEST(skill_bars_dat, states_and_forms) {
    const SkillBars& b = bars();
    BarSetup thief;
    thief.profession = 5, thief.main = 5, thief.off = 8, thief.buffs = {13017};
    b.settle(thief);
    CHECK_EQ(b.view(thief).weapon[0], 13005u);   // Backstab

    BarSetup guard;
    guard.profession = 1, guard.spec = 62, guard.main = 4, guard.off = 16;
    b.settle(guard);
    CHECK_EQ(b.view(guard).keys[0], 44364u);
    CHECK(b.step(guard, 44364));
    CHECK((b.view(guard).weapon == std::array<uint32_t, 5>{41258, 40635, 42449, 40015, 42898}));
    CHECK(b.step(guard, b.view(guard).keys[0]));
    CHECK_EQ(guard.form, 0u);

    BarSetup necro;
    necro.profession = 8;
    b.settle(necro);
    CHECK(b.step(necro, 10574));
    CHECK_EQ(b.view(necro).weapon[0], 10554u);
    CHECK_EQ(b.view(necro).keys[0], 10585u);

    BarSetup rage;
    rage.profession = 2, rage.spec = 18, rage.main = 4, rage.off = 4;
    b.settle(rage);
    CHECK_EQ(b.view(rage).keys[1], 30435u);
    CHECK(b.step(rage, 30435));
    CHECK_EQ(b.view(rage).keys[0], 30851u);
}

/// A setup of that specialization with nothing picked.
BarSetup setup_of(uint8_t profession, uint8_t spec, uint8_t main, uint8_t off = kNoWeapon) {
    BarSetup s;
    s.profession = profession, s.spec = spec, s.main = main, s.off = off;
    bars().settle(s);
    return s;
}
/// The same with @p trait picked, in the third line when it is the elite one's.
BarSetup with_trait(BarSetup s, uint32_t trait) {
    for (const BarSpec& spec : bars().specs)
        for (size_t i = 0; i < spec.majors.size(); ++i)
            if (spec.majors[i] == trait) {
                chat::BuildLink::Spec& line = s.lines[spec.elite ? 2 : 0];
                if (line.id != spec.id) line = {spec.id, {}};
                line.picks[i / 3] = uint8_t(i % 3 + 1);
            }
    bars().settle(s);
    return s;
}

// The three commands of a mechanist: each comes from one trait of its column.
CM_TEST(skill_bars_dat, a_mechanist_gets_three_keys) {
    const SkillBars& b = bars();
    const BarSetup none = setup_of(3, 70, 10);
    CHECK_EQ(int(none.lines[2].id), 70);
    for (size_t k = 0; k < 3; ++k) CHECK_EQ(b.view(none).keys[k], 0u);
    struct Command { uint32_t trait, skill; };
    constexpr Command kCommands[3][3] = {{{2282, 63334}, {2296, 63365}, {2279, 63188}},    // Rolling Smash, Explosive Knuckle, Spark Revolver
                                         {{2270, 63367}, {2276, 63293}, {2294, 63345}},    // Discharge Array, Crisis Zone, Core Reactor Shot
                                         {{2292, 63121}, {2281, 63141}, {2298, 63236}}};   // Jade Mortar, Barrier Burst, Sky Circus
    CHECK_EQ(b.trait_keys.size(), size_t(9));
    for (size_t row = 0; row < 3; ++row) {
        BarSetup s = none;
        for (size_t k = 0; k < 3; ++k) s = with_trait(s, kCommands[k][row].trait);
        const BarView v = b.view(s);
        for (size_t k = 0; k < 3; ++k) CHECK_EQ(v.keys[k], kCommands[k][row].skill);
    }
}

// A rule that asks for a trait, and one that asks for the boon a trait is.
CM_TEST(skill_bars_dat, traits_change_keys) {
    const SkillBars& b = bars();
    size_t all = 0, ruled = 0, change = 0;
    std::set<uint32_t> asked;
    for (const Bar& bar : b.bars)
        for (const BarSlot& s : bar.slots)
            for (const BarChoice& c : s.choices) asked.insert(c.trait);
    for (const BarSpec& spec : b.specs) {
        CHECK_EQ(spec.majors.size(), size_t(9));
        for (const uint32_t t : spec.majors) {
            ++all;
            if (!asked.contains(t) && !b.trait_buffs.contains(t) && !b.trait_keys.contains(t)) continue;
            ++ruled;
            // With any weapon, element or legend it changes something of the bar.
            bool any = false;
            BarSetup s;
            s.profession = spec.profession, s.spec = spec.elite ? spec.id : uint8_t(0);
            b.settle(s);
            const std::vector<uint8_t> none{s.state};
            for (const uint8_t state : b.states(s).empty() ? none : b.states(s))
                for (const uint8_t main : b.weapons(s, false)) {
                    BarSetup w = s;
                    w.state = state, w.main = main;
                    b.settle(w);
                    any = any || !(b.view(with_trait(w, t)) == b.view(w));
                    for (const uint32_t form : b.forms_of(w)) {
                        BarSetup in = w;
                        in.form = form;
                        any = any || !(b.view(with_trait(in, t)) == b.view(in));
                    }
                }
            change += any;
        }
    }
    std::printf("  %zu traits to pick, %zu in the rules, %zu change a key by themselves\n", all, ruled, change);
    CHECK(ruled >= 40);
    CHECK(change >= 30);

    // A mesmer's first key: the slot asks for the trait. A scourge's: it asks for the boon the trait is.
    const BarSetup mesmer = setup_of(7, 0, 0), scourge = setup_of(8, 60, 11);
    CHECK(b.view(mesmer).keys[0] != 49068u);
    CHECK_EQ(b.view(with_trait(mesmer, 721)).keys[0], 49068u);
    CHECK(b.view(scourge).keys[0] != 42297u && b.view(scourge).keys[4] != 54870u);
    const uint32_t shade = b.view(with_trait(scourge, 2112)).keys[0];
    CHECK(shade == 42297u || shade == 46473u);
    CHECK_EQ(b.view(with_trait(scourge, 2123)).keys[4], 54870u);
}

// What the hands hold and what is seen on the body, with a kit or a form on and with it off.
CM_TEST(skill_bars_dat, kits_and_forms_have_a_look) {
    const SkillBars& b = bars();
    struct Kit { uint32_t enter, model; char stance; };
    constexpr Kit kKits[] = {{5805, 1009401, 'w'}, {5812, 1009399, 'q'}, {5904, 56437, 'w'}, {5927, 62489, 'r'}, {5933, 62612, 'r'}, {30800, 1009410, 'r'},
                             {5516, 61986, 'g'}, {5540, 61985, 'w'}, {5567, 63042, 'b'},      // a conjurer's greatsword, axe and bow
                             {77073, 3670973, 0}, {62745, 2247489, 0}, {76787, 3672014, 'b'}};
    for (const Kit& k : kKits) {
        const BarForm* f = b.form(k.enter);
        CHECK(f != nullptr);
        if (!f) continue;
        CHECK(f->takes_hands());
        CHECK_EQ(f->main.model, k.model);
        CHECK_EQ(int(f->main.stance), int(k.stance));
        CHECK_EQ(f->main.left, k.stance == 'b');
    }
    CHECK_EQ(b.form(77073)->off.model, 3670971u);
    // Held, but the files name no model: the Med Kit, a tome, Photon Forge.
    for (const uint32_t enter : {5802u, 44364u, 42938u}) {
        const BarForm* f = b.form(enter);
        CHECK(f && f->main.skin && !f->main.model);
    }
    // The four shrouds: a boon on the body with something to see.
    constexpr uint32_t kShrouds[][2] = {{10574, 790}, {30792, 29446}, {62567, 59964}, {77238, 76958}};
    for (const auto& [enter, look] : kShrouds) {
        const BarForm* f = b.form(enter);
        CHECK(f && std::ranges::find(f->looks, look) != f->looks.end());
        const BookSkill* boon = g_book.find(look);
        CHECK(boon && std::ranges::any_of(boon->parts, [](const SkillPart& p) { return p.model != 0; }));
    }

    // An engineer takes a kit and puts it away again.
    BarSetup s = setup_of(3, 0, 10);
    const BarView before = b.view(s);
    s.picks[1] = 0;
    for (const BarPick& p : b.picks)
        if (p.profession == 3 && b.bar(p.bar) && std::ranges::any_of(b.bar(p.bar)->slots, [](const BarSlot& t) { return std::ranges::any_of(t.choices, [](const BarChoice& c) { return c.skill == 5927; }); })) s.picks[1] = p.bar;
    b.settle(s);
    CHECK_EQ(b.view(s).picks[1], 5927u);
    CHECK(b.step(s, 5927));
    CHECK_EQ(s.form, 5927u);
    CHECK(b.view(s).weapon != before.weapon);
    CHECK(b.step(s, 5927));
    CHECK_EQ(s.form, 0u);
    CHECK(b.view(s).weapon == before.weapon);
}

// Every profession with each of its specializations has a heal, utilities, an elite and full hands.
CM_TEST(skill_bars_dat, no_bar_is_empty) {
    const SkillBars& b = bars();
    CHECK_EQ(std::ranges::count_if(b.specs, &BarSpec::elite), 36);
    int seen = 0;
    for (uint8_t p = 1; p <= 9; ++p) {
        std::vector<uint8_t> specs{0};
        for (const BarSpec& s : b.specs)
            if (s.elite && s.profession == p) specs.push_back(s.id);
        for (const uint8_t spec : specs) {
            BarSetup s;
            s.profession = p, s.spec = spec;
            b.settle(s);
            CHECK(b.weapons(s, false).size() >= 7);
            for (const uint8_t w : b.weapons(s, false)) {
                BarSetup t = s;
                t.main = w;
                b.settle(t);
                const BarView v = b.view(t);
                CHECK(std::ranges::find(v.weapon, 0u) == v.weapon.end());
                CHECK(std::ranges::find(v.picks, 0u) == v.picks.end());
                ++seen;
            }
            CHECK(b.choices(s, bar_place::kUtility).size() >= (p == 9 ? 3u : 20u));
        }
    }
    std::printf("  %d bars\n", seen);
}
