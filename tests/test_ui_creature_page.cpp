/// @file
/// @brief The page of a creature in the Skill preview (castlemist/ui/creature_page.h) and how its fight looks on the
///        stage (detail/skill_poses.h).

#include "test_framework.h"

#include "castlemist/ui/creature_page.h"
#include "castlemist/ui/skill_stage.h"
#include "detail/skill_poses.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
namespace fx = castlemist::skillfx;

fx::BookSkill skill(uint32_t id, float range, uint32_t ms, float nearest = 0) {
    fx::BookSkill s;
    s.id = id;
    s.sequence[0] = id;
    s.range = range;
    s.min_range = nearest;
    s.recharge_ms = ms;
    return s;
}
fx::MindSkill likes(uint32_t id, float weight, uint32_t buff = 0, bool needs = false) {
    fx::MindSkill s;
    s.skill = id;
    s.weight = weight;
    s.buff = buff;
    s.needs = needs;
    return s;
}
std::string name_of(uint32_t type, uint32_t id) {
    if (type == 67) return id == 9 ? "Ogre" : "";
    return id == 1 ? "Smash" : id == 2 ? "Rock Throw" : id == 70 ? "Rage" : "";
}

struct Ogre {
    fx::SkillBook book;
    fx::CreatureMinds minds;
    Ogre() {
        book.skills = {skill(1, 130, 0), skill(2, 1200, 12500, 300), skill(3, 0, 8000), skill(4, 600, 0)};
        book.skills[2].radius = 240;
        book.skills[3].sequence[0] = 0;
        fx::Mind m;
        m.skills = {likes(1, 1), likes(2, 4), likes(3, 2, 70, true), likes(4, 0, 71, true)};
        m.can = fx::does::kChase | fx::does::kHome | fx::does::kWander;
        m.sees = 900, m.home = 2500, m.chase = 1200;
        minds.minds = {m};
        minds.shows = {fx::MindShow{.sequence = 5, .parts = {}, .dissolves = true}, fx::MindShow{}};
        fx::CreatureMind c;
        c.id = 9, c.mind = 0, c.hides = 0, c.appears = 1, c.run = 240, c.walk = 80;
        minds.creatures = {c};
    }
    CreaturePage page(int rank = 0) const { return creature_page(minds.creatures[0], minds, book, rank, name_of); }
};
} // namespace

CM_TEST(creature_page, the_strongest_first_in_plain_words) {
    const CreaturePage p = Ogre().page();
    CHECK_EQ(p.name, std::string("Ogre"));
    CHECK_EQ(p.skills.size(), size_t(4));
    CHECK_EQ(p.skills[0].name, std::string("Rock Throw"));
    CHECK_EQ(p.skills[0].about, std::string("Reaches from 300 to 1,200. Ready again after 12.5 s."));
    CHECK_EQ(p.skills[1].name, std::string("Skill 3"));
    CHECK_EQ(p.skills[1].about, std::string("Around it, 240 wide. Ready again after 8 s. Only with Rage."));
    CHECK_EQ(p.skills[2].about, std::string("Close up, reaches 130. Always ready."));
    CHECK_EQ(p.skills[3].about, std::string("Reaches 600. Always ready. Only in Phase 3. It does not pick this one by itself."));
    CHECK(!p.skills[3].playable);
    CHECK((p.stages == std::vector<std::string>{"All, one after the other", "At first", "Rage", "Phase 3"}));
    CHECK(p.ranks.empty());
    CHECK(p.hides && !p.appears);   // the way it appears has nothing to show
    CHECK(p.fights && p.order_known);
}

CM_TEST(creature_page, how_it_behaves) {
    const CreaturePage p = Ogre().page();
    CHECK((p.acts == std::vector<std::string>{"It attacks when you come within 900.", "It runs after you, up to 1,200.",
                                              "It goes home when it is more than 2,500 from its place.", "With nobody near it walks around."}));
    CHECK_NEAR(p.sees, 900, 1e-3);
    CHECK_NEAR(p.home, 2500, 1e-3);
    CHECK_EQ(p.ring_words, std::string("Red: it attacks from here. Blue: it goes home from here."));
    CHECK_EQ(behaviour_words(nullptr, 240).size(), size_t(1));
}

CM_TEST(creature_page, rank_and_weapon) {
    Ogre o;
    o.minds.minds[0].skills[1].not_ranks = 1;   // not a normal one
    CHECK_EQ(o.page(0).skills.size(), size_t(3));
    CHECK_EQ(o.page(4).skills.size(), size_t(4));
    CHECK_EQ(o.page(0).ranks.size(), size_t(5));
    o.minds.creatures[0].mind = -1;
    o.minds.creatures[0].weapon = {2, 1};
    const CreaturePage p = o.page();
    CHECK(!p.order_known && p.fights);
    CHECK_EQ(p.skills[0].skill, 2u);
    CHECK(p.ring_words.empty() && p.stages.empty());
}

namespace {
/// A body with a stand, a walk, a run and a hit, each a second long.
std::shared_ptr<ModelPreview> body() {
    auto m = std::make_shared<ModelPreview>();
    ModelJoint j;
    j.name = "head";
    j.pos[2] = -60;
    j.invWorld[14] = 60;
    m->joints.push_back(j);
    for (const char* name : {"ugmalert", "ugmwalk   f", "ugmrun    f", "hit"}) {
        castlemist::granny::Anim c;
        c.name = name;
        c.duration = 1;
        m->animClips.push_back(c);
        m->animClipTokens.push_back(castlemist::model::tokenizeBoneName(name));
    }
    return m;
}
} // namespace

CM_TEST(creature_page, the_fight_on_the_stage) {
    const Ogre o;
    fx::FightOrder order{.who = o.minds.creatures[0], .mind = o.minds.minds[0], .rank = 0, .stage = 0};
    order.mind.skills = {likes(1, 1)};   // it must go to the golem for this one
    const fx::Fight f = fx::make_fight(order, {&o.book.skills[0]}, [&](size_t, float distance) {
        fx::SkillTimeline t;
        t.skill = 1;
        t.distance = distance;
        t.plan.total = t.cast_end = t.total = 1;
        return t;
    });
    StagePlay play;
    play.caster.model = body();
    play.dummy.model = body();
    play.caster.gpu = 0;
    play.caster.scale = 3;
    play.idle = {0};
    play.gaits[0] = stage_find_clips(stage_gait_names(StageGait::Run), play.caster.model->animClipTokens);
    play.gaits[1] = stage_find_clips(stage_gait_names(StageGait::Walk), play.caster.model->animClipTokens);
    CHECK((play.gaits[0] == std::vector<int>{2}));
    CHECK((play.gaits[1] == std::vector<int>{1}));
    const size_t casts = f.show.casts.size();
    CHECK(casts > 1);
    play.clips.assign(casts, {3});
    play.blend.assign(casts, 0.1f);
    play.skills.assign(casts, &o.book.skills[0]);
    play.set_show(std::make_shared<const fx::SkillShow>(f.show));

    CHECK_EQ(play.pose(0.5).clip, 0);
    const auto run = std::ranges::find(f.show.steps, fx::SkillStep::Run, &fx::SkillStep::kind);
    CHECK(run != f.show.steps.end());
    CHECK_EQ(play.pose((run->begin + run->end) / 2).clip, 2);
    CHECK_EQ(play.pose(f.show.casts[0].begin + 0.5).clip, 3);
    CHECK_EQ(play.pose(f.show.casts[0].begin + 0.01).before, 2);   // it comes out of the run
    CHECK_EQ(play.pose(f.show.casts[0].end + 0.6).clip, 0);        // ready between two skills
    CHECK(play.rings(0.5).empty());

    // Three times as large, turned away at first, then on its way to the golem and facing it.
    const auto world = [&](double t) { return play.frame(t, false).actors.at(0).world; };
    const auto size = [](const std::array<float, 16>& m) { return std::hypot(m[0], m[1], m[2]); };
    CHECK_NEAR(size(world(0)), 3.f, 1e-3f);
    CHECK(std::abs(world(0)[1]) > 1.f);
    const auto there = world(f.show.casts[0].begin + 0.1);
    CHECK_NEAR(there[1], 0.f, 1e-3f);
    CHECK(there[13] < -100.f);
    CHECK_EQ(play.frame(0, false).actors.size(), size_t(1));   // the dummy is not loaded
    play.dummy.gpu = 1;
    CHECK_EQ(play.frame(0, false).actors.size(), size_t(2));
    play.alone = true;
    CHECK_EQ(play.frame(0, false).actors.size(), size_t(1));
    CHECK_NEAR(play.lifted(), 0.f, 1e-3f);
}

CM_TEST(creature_page, rings_round_its_place) {
    CHECK(StagePlay::home_rings(0, 0).empty());
    const auto two = StagePlay::home_rings(900, 2500);
    CHECK_EQ(two.size(), size_t(2));
    CHECK_NEAR(two[0].radius, 2500.f, 1e-3f);
    CHECK_NEAR(two[1].radius, 900.f, 1e-3f);
    const auto same = StagePlay::home_rings(1200, 1200);   // both can be seen
    CHECK(same[0].radius > same[1].radius + same[1].width);
    const StageView close = stage_view(0, 0.2f, 300, 72, 72, 1.6f), whole = stage_view_of_rings(close, 2500);
    CHECK(whole.away > close.away);
    // All of the ring is in the picture's height.
    CHECK(2500.f < whole.away * std::tan(stage_camera(0, 0.6f, whole).fovY / 2));
    CHECK_NEAR(stage_view_of_rings(close, 0).away, close.away, 1e-3f);
}
