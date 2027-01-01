/// @file
/// @brief Creatures of the real archive in a fight: Slothasor, a Polar Bear, a Fire Djinn and a Moa.
///        Skips without GW2_TEST_DAT / GW2_TEST_TEMPLATE.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/anim_docs.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/skillfx/creature_fight.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>

using namespace castlemist::skillfx;
namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;

namespace {

struct World {
    SkillBook book;
    CreatureMinds minds;
    std::vector<castlemist::model::AnimSequence> sequences;
};

const World& world() {
    static World w;
    static int state = 0;   // 0 untried, 1 read, 2 absent
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path && gw2::ensure_template()) {
            Gw2Dat dat;
            load_dat_file(dat, path);
            const auto bytes = [&](uint32_t file) {
                const uint32_t base = get_by_base_id(dat, file);
                if (base == 0 || base > dat.mft_data_list.size()) return std::vector<uint8_t>();
                const auto& row = dat.mft_data_list[base - 1];
                return castlemist::cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, row), row.compression_flag != 0);
            };
            const auto packs = read_content_packs(bytes);
            w.book = read_skill_book(packs);
            w.minds = read_creature_minds(packs);
            w.sequences = ex::read_anim_sequences(bytes(184788), *castlemist::tpl::get()).sequences;
            state = 1;
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat or struct template (set GW2_TEST_DAT and GW2_TEST_TEMPLATE)");
    return w;
}

struct Watched {
    const CreatureMind* who = nullptr;
    const Mind* mind = nullptr;
    Fight fight;
    std::vector<uint32_t> ids;
};

Watched watch(uint32_t creature, int stage = -1) {
    const World& w = world();
    Watched out;
    out.who = w.minds.find(creature);
    CHECK(out.who != nullptr);
    out.mind = w.minds.mind_of(*out.who);
    FightOrder o{.who = *out.who, .mind = out.mind ? *out.mind : Mind{}, .rank = out.who->rank, .stage = stage};
    std::vector<const BookSkill*> skills;
    if (out.mind) for (const MindSkill& s : out.mind->skills) skills.push_back(w.book.find(s.skill));
    for (const uint32_t id : out.who->weapon) skills.push_back(w.book.find(id));
    out.fight = make_fight(o, skills, [&](size_t n, float distance) {
        const BookSkill& s = *skills[n];
        TimelineOptions t;
        t.distance = distance;
        return make_timeline(s, find_sequence(w.sequences, s.sequence[s.way()], s.variant[s.way()]), {}, nullptr, t);
    });
    std::printf("  creature %u: %.0f s, distance %.0f:", creature, out.fight.show.total, out.fight.show.distance);
    for (const auto& c : out.fight.show.casts) {
        out.ids.push_back(c.line.skill);
        std::printf(" %u(%d, %.0f s)", c.line.skill, c.stage, c.begin);
    }
    std::printf("\n");
    return out;
}

bool used(const Watched& w, uint32_t id) { return std::ranges::find(w.ids, id) != w.ids.end(); }

}  // namespace

CM_TEST(creature_fight_dat, slothasor_has_a_stage_for_each_buff) {
    const Watched w = watch(16123);
    CHECK_EQ(w.who->rank, 4);
    CHECK_NEAR(w.who->size, 3.f, 0.01f);
    CHECK(w.mind != nullptr);
    CHECK(fight_stages(*w.mind, 4).size() >= 5);
    CHECK_EQ(w.ids.at(0), 34359u);   // the only one that asks for nothing
    CHECK(used(w, 34515));           // he sleeps
    CHECK(used(w, 34516));           // Halitosis
    const auto strong = strongest_first(*w.mind, 4);
    CHECK_EQ(strong.front()->skill, 34515u);
    CHECK_EQ(strong.back()->skill, 50301u);
    CHECK_EQ(w.mind->sees, 0.f);     // where he attacks is not in the files
}

CM_TEST(creature_fight_dat, polar_bear_bites_and_claws) {
    const Watched w = watch(20968);
    CHECK_EQ(w.who->rank, 0);
    CHECK(used(w, 2845) && used(w, 2843));
    // Its recharge is 12 seconds: never twice within them on the fight's own clock.
    double last = -100;
    for (const auto& c : w.fight.show.casts)
        if (c.line.skill == 2845) {
            CHECK(c.begin - last > 4);
            last = c.end;
        }
    CHECK(w.mind->can & does::kChase);
    CHECK(w.mind->can & does::kWander);
}

CM_TEST(creature_fight_dat, fire_djinn_sees_far_and_hides) {
    const Watched w = watch(19085);
    CHECK_NEAR(w.mind->sees, 1200.f, 0.1f);
    CHECK_NEAR(w.mind->chase, 1200.f, 0.1f);
    CHECK(!used(w, 41801));   // only for a target on a mount
    CHECK(used(w, 42645));    // the chop needs it close
    CHECK(w.mind->can & does::kHome);
    const World& all = world();
    const MindShow *hide = all.minds.show(w.who->hides), *appear = all.minds.show(w.who->appears);
    CHECK(hide != nullptr && appear != nullptr);
    CHECK(hide->sequence != 0 && appear->sequence != 0 && hide->sequence != appear->sequence);
    std::printf("  hide: %zu effects, appear: %zu effects\n", hide->parts.size(), appear->parts.size());
}

CM_TEST(creature_fight_dat, moa_fights_with_its_weapon) {
    const Watched w = watch(9422);
    CHECK(w.mind == nullptr || w.mind->skills.empty());
    CHECK(w.who->weapon == (std::vector<uint32_t>{2853, 6970, 2852, 6971}));
    CHECK(w.ids.size() >= 4);
    CHECK((std::vector<uint32_t>(w.ids.begin(), w.ids.begin() + 4) == w.who->weapon));
}

// Some animations hold until the server ends them: how many a fight or a page cuts.
CM_TEST(creature_fight_dat, those_that_hold) {
    const World& w = world();
    size_t held = 0, all = 0, held_shows = 0;
    const auto holds = [&](const BookSkill& s) {
        const auto* data = find_sequence(w.sequences, s.sequence[s.way()], s.variant[s.way()]);
        return data && make_timeline(s, data, {}, nullptr, {}).plan.total > kLongestCast;
    };
    std::set<uint32_t> seen;
    for (const Mind& m : w.minds.minds)
        for (const MindSkill& s : m.skills)
            if (const BookSkill* b = w.book.find(s.skill); b && seen.insert(s.skill).second) ++all, held += holds(*b);
    for (const MindShow& s : w.minds.shows) held_shows += holds(as_skill(s, 1));
    std::printf("  %zu of %zu skills hold, %zu of %zu ways to hide or appear\n", held, all, held_shows, w.minds.shows.size());
    CHECK(held < all / 10);
    CHECK(held_shows > 0);
}

// How many creatures have what the page shows.
CM_TEST(creature_fight_dat, counts) {
    const World& w = world();
    size_t lists = 0, bars = 0, hide = 0, ranks = 0, sees = 0, home = 0;
    for (const CreatureMind& c : w.minds.creatures) {
        const Mind* m = w.minds.mind_of(c);
        const bool list = m && !m->skills.empty();
        lists += list, bars += !list && !c.weapon.empty(), hide += c.hides >= 0 || c.appears >= 0;
        ranks += m && rank_matters(*m), sees += m && m->sees > 0, home += m && (m->home > 0 || m->chase > 0);
    }
    std::printf("  %zu creatures: %zu with a list, %zu with a weapon only, %zu hide or appear, %zu where the rank counts, %zu name where they attack, %zu where they go home\n",
                w.minds.creatures.size(), lists, bars, hide, ranks, sees, home);
    CHECK(lists > 4500);
    CHECK(bars > 15000);
    CHECK(ranks > 1400);
    CHECK(sees > 2700);
}
