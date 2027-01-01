/// @file
/// @brief Tests for what a creature thinks of its skills (skillfx/creature_mind.h) and the fight made of it
///        (skillfx/creature_fight.h), on made-up creatures.

#include "content_maker.h"
#include "test_framework.h"

#include "castlemist/skillfx/creature_fight.h"

#include <algorithm>
#include <cmath>
#include <set>

using namespace castlemist;
using namespace castlemist::skillfx;
using castlemist::test::Maker;

namespace {

BookSkill skill(uint32_t id, float range, uint32_t recharge_ms, float nearest = 0) {
    BookSkill s;
    s.id = id;
    s.range = range;
    s.min_range = nearest;
    s.recharge_ms = recharge_ms;
    return s;
}

/// Skills that take a second each and do not move the body.
struct Arena {
    std::vector<BookSkill> skills;
    FightOrder order;
    double seconds = 1;
    float leap = 0;
    double effect = 0;   ///< seconds its effects last, when longer

    Fight run() const {
        std::vector<const BookSkill*> list;
        for (const BookSkill& s : skills) list.push_back(&s);
        return make_fight(order, list, [&](size_t n, float distance) {
            SkillTimeline t;
            t.skill = skills[n].id;
            t.distance = distance;
            t.plan.total = t.cast_end = seconds;
            t.total = std::max(seconds, effect);
            if (leap > 0) t.path = {{0.0, 0.f}, {seconds, leap}};
            return t;
        });
    }
    static std::vector<uint32_t> ids(const Fight& f) {
        std::vector<uint32_t> out;
        for (const auto& c : f.show.casts) out.push_back(c.line.skill);
        return out;
    }
};

MindSkill likes(uint32_t id, float weight) {
    MindSkill s;
    s.skill = id;
    s.weight = weight;
    return s;
}

size_t first_of(const std::vector<uint32_t>& ids, uint32_t id) { return size_t(std::ranges::find(ids, id) - ids.begin()); }

}  // namespace

CM_TEST(creature_fight, reads_what_the_makers_wrote) {
    CHECK(what_it_asks("Not when I'm badly wounded") == Asks::Health);
    CHECK(what_it_asks("Only Below 66%") == Asks::Health);
    CHECK(what_it_asks("Not as much on almost dead targets") == Asks::Nothing);
    CHECK(what_it_asks("Prioritize closer targets") == Asks::Distance);
    CHECK(what_it_asks("Not when I'm too close") == Asks::Distance);
    CHECK(what_it_asks("Prioritize closer allies") == Asks::Nothing);
    CHECK(what_it_asks("Not if enough allies around target") == Asks::Crowd);
    CHECK(what_it_asks("Do more when enemies are behind and close") == Asks::Elsewhere);
    CHECK(what_it_asks("Not if mounted") == Asks::Never);
    CHECK(what_it_asks("Light randomness") == Asks::Chance);
    CHECK(what_it_asks("Do not abort orders") == Asks::Nothing);
    CHECK(what_it_asks("") == Asks::Nothing);
}

CM_TEST(creature_fight, curves) {
    const MindFactor under75{Asks::Health, 1, 0.25f, 1.f, -1.f, 2.3f};
    CHECK(under75.at(1.f) < 0.01f);
    CHECK(under75.at(0.3f) > 0.99f);
    const MindFactor middle{Asks::Distance, 3, 0.5f, 1.f, -16.f, 4.f};
    CHECK_NEAR(middle.at(0.5f), 1.f, 1e-5f);
    CHECK_NEAR(middle.at(0.f), 0.f, 1e-5f);
    CHECK_NEAR(middle.at(1.f), 0.f, 1e-5f);
    const MindFactor line{Asks::Distance, 0, 0.f, 1.f, -0.2f, 1.f};
    CHECK_NEAR(line.at(1.f), 0.8f, 1e-5f);
    CHECK_NEAR((MindFactor{Asks::Health, 5, 0.f, 0.f, 0.f, 1.f}.at(0.f)), 1.f, 1e-5f);
}

CM_TEST(creature_fight, reads_a_creature) {
    Maker m;
    const auto put = [&](uint32_t type, uint32_t size, uint32_t id) { return m.object(type, size, id); };
    const uint32_t bite = put(64, 200, 501), roar = put(64, 200, 502), rage = put(64, 200, 503);
    const uint32_t rule = put(171, 160, 1);
    m.ptr(rule + 40, rule + 100), m.num(rule + 48, 1), m.real(rule + 56, 2.5f);
    m.num(rule + 100, 3), m.real(rule + 104, 0.f), m.real(rule + 108, 1.f), m.real(rule + 112, -1.f), m.real(rule + 116, 8.f);
    m.text(rule + 124, "Use more when injured");
    const uint32_t list = put(236, 200, 2);
    m.ptr(list + 40, list + 80), m.num(list + 48, 2);
    m.ptr(list + 80, bite), m.ptr(list + 88, rule), m.num(list + 128, 7);
    m.ptr(list + 136, roar), m.ptr(list + 144, rule), m.num(list + 168, 1), m.ptr(list + 176, rage);
    const uint32_t home = put(170, 160, 3), package = put(169, 80, 4);
    m.num(home + 56, 46);
    m.ptr(package + 40, package + 64), m.num(package + 48, 1), m.ptr(package + 64, home);
    const uint32_t brain = put(235, 280, 5);
    m.ptr(brain + 40, package), m.ptr(brain + 80, list), m.ptr(brain + 112, brain + 120), m.ptr(brain + 120, brain + 136), m.num(brain + 128, 2);
    m.text(brain + 136, "AggroRadius"), m.num(brain + 152, 439), m.real(brain + 160, 900.f);
    m.text(brain + 200, "LeashRange"), m.num(brain + 216, 439), m.real(brain + 224, 2000.f);
    const uint32_t hide = put(259, 100, 6);
    m.num64(hide + 40, 77);
    for (const uint32_t id : {9u, 8u}) {   // two creatures of one mind
        const uint32_t c = put(67, 440, id);
        m.num(c + 256, id == 9 ? 1u << 11 : 0u), m.real(c + 356, 3.f), m.real(c + 296, 60.f), m.real(c + 364, 240.f), m.real(c + 372, 80.f);
        m.ptr(c + 424, brain), m.ptr(c + 176, hide);
    }
    const CreatureMinds all = read_creature_minds(m.set());
    CHECK_EQ(all.minds.size(), size_t(1));
    CHECK_EQ(all.shows.size(), size_t(1));
    const CreatureMind* c = all.find(9);
    CHECK(c != nullptr);
    CHECK_EQ(c->rank, 4);
    CHECK_EQ(all.find(8)->rank, 0);
    CHECK_NEAR(c->run, 240.f, 1e-4f);
    CHECK_NEAR(c->radius, 60.f, 1e-4f);
    CHECK_EQ(c->appears, -1);
    CHECK_EQ(all.show(c->hides)->sequence, uint64_t(77));
    const Mind* mind = all.mind_of(*c);
    CHECK(mind != nullptr);
    CHECK_NEAR(mind->sees, 900.f, 1e-4f);
    CHECK_NEAR(mind->home, 2000.f, 1e-4f);
    CHECK_EQ(mind->can, does::kHome);
    CHECK(mind->skills.size() == 2);
    CHECK_EQ(mind->skills[0].skill, 501u);
    CHECK_NEAR(mind->skills[0].weight, 2.5f, 1e-5f);
    CHECK_EQ(int(mind->skills[0].not_ranks), 7);
    CHECK_EQ(mind->skills[1].buff, 503u);
    CHECK(mind->skills[1].needs);
    CHECK(mind->skills[0].factors.size() == 1);
    CHECK(mind->skills[0].factors[0].asks == Asks::Health);
    CHECK(rank_matters(*mind));
}

CM_TEST(creature_fight, the_strongest_first_then_what_is_ready) {
    Arena a;
    a.skills = {skill(1, 2000, 0), skill(2, 2000, 20000), skill(3, 2000, 6000)};
    a.order.mind.skills = {likes(1, 1), likes(2, 9), likes(3, 4)};
    const Fight f = a.run();
    const auto ids = Arena::ids(f);
    CHECK(ids.size() >= 4);
    CHECK_EQ(ids[0], 2u);
    CHECK_EQ(ids[1], 3u);
    CHECK_EQ(ids[2], 1u);
    CHECK_EQ(std::ranges::count(ids, 2u), std::ptrdiff_t(1));   // it is not ready again so soon
    CHECK_EQ(strongest_first(a.order.mind, 0).front()->skill, 2u);
    // The same each time.
    CHECK(Arena::ids(a.run()) == ids);
}

CM_TEST(creature_fight, time_has_no_holes) {
    Arena a;
    a.skills = {skill(1, 130, 1000), skill(2, 900, 5000)};
    a.order.mind.skills = {likes(1, 3), likes(2, 3)};
    a.order.who.run = 240, a.order.who.walk = 80;
    const SkillShow s = a.run().show;
    CHECK(!s.casts.empty());
    std::vector<std::pair<double, double>> pieces;
    for (const auto& c : s.casts) pieces.emplace_back(c.begin, c.end);
    for (const auto& x : s.steps) pieces.emplace_back(x.begin, x.end);
    std::ranges::sort(pieces);
    CHECK_NEAR(pieces.front().first, 0.0, 1e-9);
    for (size_t i = 1; i < pieces.size(); ++i) CHECK_NEAR(pieces[i].first, pieces[i - 1].second, 1e-9);
    CHECK_NEAR(pieces.back().second, s.total, 1e-9);
    for (const auto& c : s.casts) CHECK(s.step_at((c.begin + c.end) / 2) == nullptr);
    CHECK_EQ(s.cast_at(0.1), -1);
    // It does not jump: neither when it walks nor when it turns.
    for (double t = 0; t < s.total; t += 0.02) {
        CHECK(std::abs(s.travelled(t + 0.02) - s.travelled(t)) <= 240 * 0.02 + 0.1);
        CHECK(std::abs(s.turned(t + 0.02) - s.turned(t)) <= kTurnRate * 0.02 + 1e-3);
    }
    CHECK(s.turned(0) > 1);
    CHECK_NEAR(s.turned(s.casts.front().begin), 0.f, 1e-5f);
}

CM_TEST(creature_fight, it_lasts_a_while_and_waits_for_no_effect) {
    Arena a;
    a.skills = {skill(1, 2000, 0), skill(2, 2000, 0), skill(3, 2000, 0)};
    a.order.mind.skills = {likes(1, 1), likes(2, 1), likes(3, 1)};
    a.effect = 30;
    const SkillShow s = a.run().show;
    CHECK(s.casts.size() >= 9);
    CHECK(s.total < s.casts.back().end + 2);
}

CM_TEST(creature_fight, one_that_holds_is_cut) {
    Arena a;
    a.seconds = 100;
    a.skills = {skill(1, 2000, 0)};
    a.order.mind.skills = {likes(1, 1)};
    const SkillShow s = a.run().show;
    CHECK(s.casts.size() >= 2);
    for (const auto& c : s.casts) CHECK_NEAR(c.end - c.begin, kLongestCast, 1e-9);
}

CM_TEST(creature_fight, it_goes_nearer_for_a_short_skill_only) {
    Arena a;
    a.order.who.run = 240;
    a.order.who.radius = 50;
    a.skills = {skill(1, 100, 0)};
    a.order.mind.skills = {likes(1, 1)};
    const Fight near = a.run();
    const float gap = near.show.distance - near.show.casts.front().from - 50 - kBodyRadius;
    CHECK(gap <= 100.f);
    CHECK(std::ranges::any_of(near.show.steps, [](const SkillStep& s) { return s.kind == SkillStep::Run; }));
    a.skills = {skill(1, 1500, 0)};
    const Fight far = a.run();
    CHECK_NEAR(far.show.casts.front().from, 0.f, 1e-4f);
    // One that cannot walk has the golem in its reach.
    a.order.who.run = 0;
    a.skills = {skill(1, 100, 0)};
    const Fight rooted = a.run();
    CHECK(!rooted.show.casts.empty());
    CHECK_NEAR(rooted.show.casts.back().from, 0.f, 1e-4f);
}

CM_TEST(creature_fight, it_does_not_walk_into_the_golem) {
    Arena a;
    a.order.who.run = 240;
    a.order.who.radius = 40;
    a.leap = 500;
    a.skills = {skill(1, 130, 0)};
    a.order.mind.skills = {likes(1, 1)};
    const SkillShow s = a.run().show;
    CHECK(s.travelled(s.total) <= s.distance - (40 + kBodyRadius) * 0.9f + 0.1f);
}

CM_TEST(creature_fight, a_stage_for_each_buff) {
    Arena a;
    a.skills = {skill(1, 2000, 1000), skill(2, 2000, 0), skill(3, 2000, 9000), skill(4, 2000, 0)};
    a.order.mind.skills = {likes(1, 5), likes(2, 5), likes(3, 5), likes(4, 5)};
    a.order.mind.skills[1].buff = 70, a.order.mind.skills[1].needs = true;
    a.order.mind.skills[2].buff = 80, a.order.mind.skills[2].needs = true;
    a.order.mind.skills[3].buff = 80;   // not while 80 is on it
    const auto stages = fight_stages(a.order.mind, 0);
    CHECK(stages.size() == 3);
    CHECK_EQ(stages[0].buff, 0u);
    CHECK_EQ(stages[1].buff, 70u);
    CHECK_EQ(stages[2].buff, 80u);
    const Fight f = a.run();
    const auto ids = Arena::ids(f);
    CHECK(first_of(ids, 1) < first_of(ids, 2));
    CHECK(first_of(ids, 2) < first_of(ids, 3));
    for (const auto& c : f.show.casts) {
        if (c.line.skill == 2) CHECK_EQ(c.stage, 1);
        if (c.line.skill == 3) CHECK_EQ(c.stage, 2);
        if (c.line.skill == 4) CHECK(c.stage != 2);
    }
    a.order.stage = 2;
    const auto one = a.run();
    CHECK(std::ranges::all_of(one.show.casts, [](const auto& c) { return c.stage == 2; }));
    CHECK(first_of(Arena::ids(one), 3) < one.show.casts.size());
    a.order.stage = 9;
    CHECK(a.run().show.casts.empty());
}

CM_TEST(creature_fight, health_rank_and_friends) {
    Arena a;
    a.skills = {skill(1, 2000, 0), skill(2, 2000, 0), skill(3, 2000, 0), skill(4, 2000, 0)};
    a.order.mind.skills = {likes(1, 1), likes(2, 90), likes(3, 90), likes(4, 90)};
    a.order.mind.skills[1].factors = {{Asks::Health, 1, 0.f, 1.f, -1.f, 2.3f}};   // under half its health
    a.order.mind.skills[2].not_ranks = 1;
    a.order.mind.skills[3].for_friends = true;
    const auto ids = Arena::ids(a.run());
    CHECK_EQ(ids.front(), 1u);
    CHECK(std::ranges::find(ids, 2u) != ids.end());
    CHECK(std::ranges::find(ids, 3u) == ids.end());
    CHECK(std::ranges::find(ids, 4u) == ids.end());
    a.order.rank = 1;
    CHECK_EQ(Arena::ids(a.run()).front(), 3u);
}

CM_TEST(creature_fight, a_long_wait_is_cut) {
    Arena a;
    a.skills = {skill(1, 2000, 40000)};
    a.order.mind.skills = {likes(1, 1)};
    const SkillShow s = a.run().show;
    CHECK(s.casts.size() >= 2);
    for (const SkillStep& x : s.steps) CHECK(x.end - x.begin <= kLongestWait + 1e-9);
}

CM_TEST(creature_fight, a_weapons_skills_in_the_bars_order) {
    Arena a;
    a.skills = {skill(7, 2000, 0), skill(5, 2000, 0), skill(6, 2000, 0)};
    a.order.who.weapon = {5, 6, 7};
    const auto ids = Arena::ids(a.run());
    CHECK(ids.size() >= 3);
    CHECK_EQ(ids[0], 5u);
    CHECK_EQ(ids[1], 6u);
    CHECK_EQ(ids[2], 7u);
    // Also when the first is a short one: it runs there instead of starting with what reaches.
    a.order.who.run = 240;
    a.skills[1].range = 100;
    const auto shorter = Arena::ids(a.run());
    CHECK(shorter.size() >= 3);
    CHECK_EQ(shorter[0], 5u);
    CHECK_EQ(shorter[1], 6u);
    CHECK(Arena{}.run().show.casts.empty());
}
