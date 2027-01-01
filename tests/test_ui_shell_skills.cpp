/// @file
/// @brief Tools > Skill preview (castlemist/ui/shell_skills.h): its list, search and hands, its clock and its sounds,
///        and where the stage puts the caster's effects (detail/skill_poses.h).

#include "test_framework.h"

#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/ui/shell_skills.h"
#include "detail/skill_poses.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
namespace fx = castlemist::skillfx;

bool pump_until(const std::function<bool()>& done, int budget_ms = 10000) {
    const auto start = std::chrono::steady_clock::now();
    while (!done()) {
        if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(budget_ms)) return false;
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        Sleep(2);
    }
    return true;
}

fx::BookSkill skill(uint32_t id, std::vector<uint32_t> next = {}) {
    fx::BookSkill s;
    s.id = id;
    s.sequence[0] = id;
    s.next = std::move(next);
    return s;
}

/// A Guardian's greatsword chain 1-2-3, a Thief's off-hand dagger 4, an elite 5, a creature's bite 6, a boon 7, a
/// locked 8, one with nothing 9.
fx::SkillBook book() {
    fx::SkillBook b;
    b.skills = {skill(1, {2}), skill(2, {3}), skill(3), skill(4), skill(5), skill(6), skill(7), skill(8), skill(9)};
    b.skills[6].buff = true;
    b.skills[6].sequence[0] = 0;
    b.skills[8].sequence[0] = 0;
    b.slots = {{5, 5, 4, 0, 4}, {6, 1, 1, 0, 1}, {6, 2, 1, 0, 1}, {6, 1, 1, 0, 2}};
    b.creatures = {{50, {6}}, {51, {6}}};
    return b;
}
std::string name_of(uint32_t type, uint32_t id) {
    static const std::map<uint32_t, std::string> skills{{1, "Strike"}, {2, "Vengeful Strike"}, {3, "Wrathful Strike"}, {4, "Cloak and Dagger"},
                                                        {5, "Renewed Focus"}, {6, "Bite"}, {7, "Might"}, {9, "Nothing"}};
    if (type == kCreatureType) return id == 50 ? "Drake" : "";
    const auto at = skills.find(id);
    return type == kSkillType && at != skills.end() ? at->second : "";
}
SkillList list() {
    return list_skills(book(), name_of, [](uint32_t id) { return uint16_t(id == 5 ? 1 : 0); });
}
std::string found(SkillQuery q, uint32_t* id = nullptr) {
    const SkillList l = list();
    std::string s;
    for (const uint32_t i : find_skills(l, q, id)) s += (s.empty() ? "" : " ") + std::to_string(l.entries[i].skill);
    return s;
}
const SkillEntry& entry(const SkillList& l, uint32_t skill) { return *std::ranges::find(l.entries, skill, &SkillEntry::skill); }

fx::SkillPart look(uint32_t moments, uint32_t where) {
    fx::SkillPart p;
    p.moment = moments;
    p.place = where;
    p.kind = 6;
    p.model = 100;
    return p;
}
/// A body of one joint named "head", 60 up, whose clip moves nothing.
std::shared_ptr<ModelPreview> body() {
    auto m = std::make_shared<ModelPreview>();
    ModelJoint j;
    j.name = "actionpoint:head";
    j.pos[2] = -60;
    j.invWorld[14] = 60;
    m->joints.push_back(j);
    return m;
}
}  // namespace

CM_TEST(shell_skills, the_list_says_where_a_skill_sits) {
    const SkillList l = list();
    CHECK_EQ(l.entries.size(), size_t(6));   // no boon, no locked name, nothing that shows nothing
    CHECK_EQ(l.entries.front().name, std::string("Bite"));
    CHECK_EQ(l.entries.front().about, std::string("Drake"));
    CHECK_EQ(l.entries.front().creature, 50u);
    CHECK_EQ(entry(l, 1).about, std::string("Guardian, Warrior, greatsword 1"));
    CHECK_EQ(entry(l, 3).about, std::string("Guardian, Warrior, greatsword 1, hit 3"));
    CHECK_EQ(entry(l, 4).about, std::string("Thief, dagger 4"));
    CHECK_EQ(entry(l, 5).about, std::string("Guardian"));
}

CM_TEST(shell_skills, search) {
    CHECK_EQ(found({}), std::string("4 5 1 2 3"));
    SkillQuery q;
    q.who = 1;
    CHECK_EQ(found(q), std::string("5 1 2 3"));
    q.weapon = SkillQuery::kNoWeapon;
    CHECK_EQ(found(q), std::string("5"));
    for (size_t i = 0; i < skill_weapons().size(); ++i)
        if (skill_weapons()[i].type == 6) q.weapon = SkillQuery::kNoWeapon + 1 + static_cast<int>(i);
    CHECK_EQ(found(q), std::string("1 2 3"));
    q = {};
    q.typed = "guardian strike";
    CHECK_EQ(found(q), std::string("1 2 3"));
    q.typed = "bite";
    CHECK_EQ(found(q), std::string());
    q.who = SkillQuery::Creatures;
    CHECK_EQ(found(q), std::string("6"));
    // An id finds it whatever the boxes say, a link too, also when the list does not have it.
    uint32_t id = 0;
    q.typed = "4";
    CHECK_EQ(found(q, &id), std::string("4"));
    CHECK_EQ(id, 4u);
    q.typed = "[&BggAAAA=]";
    CHECK_EQ(found(q, &id), std::string());
    CHECK_EQ(id, 8u);
    q.typed = "[&AgEEAAAA]";   // an item
    CHECK_EQ(found(q, &id), std::string());
    CHECK_EQ(id, 0u);
}

CM_TEST(shell_skills, words_match_names_or_facts_but_filters_are_exact) {
    auto l = list();
    auto facts = std::make_shared<skills::Table>();
    l.facts = facts;
    tooltip::Tooltip t;
    tooltip::Line field;
    field.kind = tooltip::kField;
    field.attribute = 9;
    t.lines.push_back(field);
    (*facts)[1] = skills::describe(t);
    SkillQuery q;
    q.typed = "Water field Guardian";
    auto hits = find_skills(l, q);
    CHECK(hits.size() == 1 && l.entries[hits.front()].skill == 1);
    q.typed = "strike";
    CHECK_EQ(find_skills(l, q).size(), size_t(3));
    q.filters = {"Water field"};
    CHECK_EQ(find_skills(l, q).size(), size_t(1));
    q.filters.push_back("Might");
    CHECK(find_skills(l, q).empty());
    q.typed = "[&BgQAAAA=]";
    hits = find_skills(l, q);
    CHECK(hits.size() == 1 && l.entries[hits.front()].skill == 4);
}

// The packs take over a second to read: a window that opens again takes what the last one read.
CM_TEST(shell_skills, a_second_opening_reads_nothing_again) {
    uint64_t archive = 3;
    int asked = 0;
    SkillTool::Host h;
    h.archive = [&] { return archive; };
    h.source = [&]() -> std::unique_ptr<ContentTreeSource> { return ++asked, nullptr; };
    h.prepare = [](HWND) {};
    h.map_ready = [] { return false; };
    h.names_epoch = [] { return uint64_t(0); };
    h.name = [](uint32_t, uint32_t id) { return "Skill of " + std::to_string(id); };
    h.characters = [] { return std::vector<SkillTool::Who>(); };
    h.kept = std::make_shared<SkillTool::Kept>();
    h.kept->archive = archive;
    h.kept->book = std::make_shared<fx::SkillBook>(book());
    h.kept->facts = std::make_shared<skills::Table>();
    const auto rows = [&](size_t least) {
        SkillTool t(h);
        t.start();
        return pump_until([&] { return t.row_count() >= least; }, least ? 5000 : 300) && (least || !t.row_count());
    };
    CHECK(rows(1));
    CHECK_EQ(asked, 0);
    archive = 4;   // of another archive nothing is kept
    CHECK(rows(0));
    CHECK_EQ(asked, 1);
}

CM_TEST(shell_skills, a_picture_of_the_bar_is_read_as_large_as_it_is_drawn) {
    SkillTool::Host h;
    h.dat_path = [] { return std::string("none"); };
    h.archive = [] { return uint64_t(3); };
    h.source = [] { return std::unique_ptr<ContentTreeSource>(); };
    h.prepare = [](HWND) {};
    h.map_ready = [] { return false; };
    h.names_epoch = [] { return uint64_t(0); };
    h.name = [](uint32_t, uint32_t) { return std::string(); };
    h.characters = [] { return std::vector<SkillTool::Who>(); };
    struct Drawn {
        std::mutex lock;
        std::vector<int> sides;
    };
    const auto drawn = std::make_shared<Drawn>();   // the worker that draws may outlast this test
    h.build_picture = [drawn](Gw2Dat*, uint32_t, int side) {
        Sleep(20);   // it is asked for again meanwhile
        const std::lock_guard hold(drawn->lock);
        drawn->sides.push_back(side);
        return SkillTool::Icon{1, 1, {1, 2, 3, 255}};
    };
    SkillTool t(h);
    t.start();
    for (const int side : {30, 45}) {
        CHECK(!t.picture_of(SkillTool::kFilePicture, 500, side));
        CHECK(pump_until([&] { return t.picture_of(SkillTool::kFilePicture, 500, side) != nullptr; }));
    }
    const auto read = [&] {
        const std::lock_guard hold(drawn->lock);
        return drawn->sides;
    };
    CHECK(read() == (std::vector<int>{30, 45}));   // each once
    // The background of a trait line has its own size.
    CHECK(pump_until([&] { return t.picture_of(SkillTool::kBackPicture, 501, 30) != nullptr; }));
    Sleep(60);
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    CHECK(read() == (std::vector<int>{30, 45, BuildTool::kBackground}));
}

CM_TEST(shell_skills, what_goes_in_the_hands) {
    const fx::SkillBook b = book();
    const SkillHands chain = hands_for(b, 2, 0);
    CHECK_EQ(chain.main, 6);
    CHECK_EQ(chain.off, -1);
    CHECK_EQ(chain.stance, 'g');
    const SkillHands dagger = hands_for(b, 4, 0);
    CHECK_EQ(dagger.main, -1);
    CHECK_EQ(dagger.off, 5);
    CHECK_EQ(dagger.stance, 'w');
    const SkillHands none = hands_for(b, 5, 1);
    CHECK_EQ(none.main, -1);
    CHECK_EQ(none.off, -1);
    CHECK_EQ(none.stance, 'u');
}

CM_TEST(shell_skills, the_clock) {
    SkillClock c;
    CHECK_FALSE(c.step(1));
    c.total = 2, c.playing = true, c.speed = 0.5f;
    CHECK_FALSE(c.step(1));
    CHECK_NEAR(c.at, 0.5, 1e-9);
    CHECK_FALSE(c.step(3.1));   // past the end: it rests a little
    CHECK(c.step(0.4));
    CHECK_NEAR(c.at, 0, 1e-9);
    c.loop = false;
    CHECK_FALSE(c.step(100));
    CHECK_NEAR(c.at, 2, 1e-9);
    CHECK_FALSE(c.playing);
}

CM_TEST(shell_skills, clip_names_and_their_stand_ins) {
    const uint64_t own = model::tokenizeBoneName("ggattack"), other = model::tokenizeBoneName("ugattack");
    const std::vector<uint64_t> names = stage_clip_names(own, 'g', {{own, {other}}});
    CHECK_EQ(names.size(), size_t(8));
    CHECK_EQ(names[3], own);
    CHECK_EQ(names[7], other);
    CHECK(stage_find_clips(names, {other, own}) == std::vector<int>{1});
    CHECK(stage_find_clips(names, {other}) == std::vector<int>{0});
    CHECK(stage_find_clips(names, {5}).empty());
    // In parts: start, middle, end.
    CHECK((stage_find_clips(names, {own | 12ull << 60, own, own | 4ull << 60, own | 8ull << 60}) == std::vector<int>{2, 3, 0}));
    CHECK(stage_clip_names(0, 'g', {}).empty());
}

CM_TEST(shell_skills, sounds_by_time) {
    fx::SkillShow show;
    show.casts.resize(2);
    show.casts[1].begin = 1;
    fx::SkillPart whole, cued;
    whole.sound = 10;
    cued.sound = 11;
    cued.cues = {{7, 0.5f}, {8, 0.0f}};
    for (auto& c : show.casts) {
        c.line.parts = {whole, cued};
        c.line.items.resize(2);
        c.line.items[1].part = 1;
        c.line.items[1].begin = 0.25;
    }
    const std::vector<SkillCue> cues = skill_cues(show);
    CHECK_EQ(cues.size(), size_t(6));
    CHECK((cues[0] == SkillCue{0, 10, 0}));
    CHECK((cues[1] == SkillCue{0.25, 11, 8}));
    CHECK((cues[2] == SkillCue{0.75, 11, 7}));
    CHECK((skill_cues_passed(cues, -1, 0.25) == std::vector<size_t>{0, 1}));
    CHECK((skill_cues_passed(cues, 0.25, 0.75) == std::vector<size_t>{2}));
}

// What an effect's clip starts comes to what the effect starts. What both start is heard once.
CM_TEST(shell_skills, sounds_of_the_effects_clips) {
    const std::vector<BodyClip> clips = effect_body_clips({{1.5, 7, 0.8, 2.0, 339}});
    CHECK_EQ(clips.size(), size_t(1));
    CHECK(clips.at(0) == (BodyClip{1.5, 7, 0.8, 339, 2.0}));

    const std::vector<SkillCue> own{{0, 10, 0}, {0.5, 11, 7}};
    const std::vector<SkillCue> marks{{0.2, 10, 3}, {0.55, 11, 7}, {0.9, 11, 7}, {0.9, 11, 7}, {0.5, 12, 7}, {0.95, 11, 7}};
    const std::vector<SkillCue> all = with_clip_marks(own, marks);
    CHECK((all == std::vector<SkillCue>{{0, 10, 0}, {0.2, 10, 3}, {0.5, 11, 7}, {0.5, 12, 7}, {0.9, 11, 7}, {0.95, 11, 7}}));
    CHECK(with_clip_marks(own, {}) == own);
}

CM_TEST(shell_skills, a_sound_does_not_add_up_with_itself) {
    // One that the effect and its clip both start, a loop of two seconds that a short clip starts at every round, and
    // another sound of the same script in between.
    const std::vector<SoundStart> starts{{0, 0, 0, 1, 0}, {0.01, 0, 0, 1, 0}, {0.02, 0, 0, 2, 2}, {0.06, 0, 0, 2, 2}, {0.06, 0, 0, 3, 0},
                                         {0.12, 0, 0, 1, 0}, {1.9, 0, 0, 2, 2}, {2.02, 0, 0, 2, 2}, {2.03, 1, 0, 2, 2}};
    CHECK((sounds_heard(starts) == std::vector<bool>{true, false, true, false, true, true, false, true, true}));
}

// A body that does an emote again and again: what its effects start comes with every round, but one that is held starts
// once, and the steps and claps of the body itself are not played a second time.
CM_TEST(shell_skills, sounds_of_an_emote_on_a_body) {
    namespace ex = castlemist::extract;
    ex::WornSound clap, hum, slow;
    clap.script = 10, clap.cues = {{7, 0.25f}};
    hum.script = 11, hum.held = true, hum.clips = {21}, hum.lengths = {4};
    slow.cues = {{8, 0}}, slow.pause = 5, slow.delay = 1;   // in the body's own script
    const ToHear h = emote_to_hear({clap, hum, slow}, 0x99, 3, 12);
    CHECK_EQ(h.total, 12.0);
    CHECK((h.cues == std::vector<SkillCue>{{0, 11, 0, true}, {0.25, 10, 7}, {1, 0, 8}, {3.25, 10, 7}, {6.25, 10, 7}, {7, 0, 8}, {9.25, 10, 7}}));
    size_t body = 0, model = 0;
    for (const BodyClip& c : h.clips) {
        ++(c.elsewhere ? body : model);
        CHECK(c.elsewhere ? c.clip == 0x99 && !c.script : c.clip == 21 && c.script == 11);
    }
    CHECK_EQ(body, size_t(4));
    CHECK_EQ(model, size_t(3));
    CHECK(emote_to_hear({}, 0x99, 3).cues.empty());
    CHECK(emote_to_hear({clap}, 0x99, 0).cues.empty());   // a still pose
}

CM_TEST(shell_skills, the_rounds_of_a_clip_as_one_clock) {
    RoundClock c;
    CHECK_EQ(c.at(0, 3, 6), 0.0);
    CHECK_EQ(c.at(2, 3, 6), 2.0);
    CHECK_EQ(c.at(0.5, 3, 6), 3.5);
    CHECK_EQ(c.at(0.25, 3, 6), 0.25);   // the end: from the start again
    c.reset();
    c.at(0.5, 0.5, 6.5, 0.5);
    c.next(0.5);
    CHECK_EQ(c.at(0, 3, 6.5, 0.5), 0.5);
    CHECK_EQ(c.at(2.5, 3, 6.5, 0.5), 3.0);
    CHECK_EQ(c.at(0, 3, 6.5, 0.5), 3.5);
    CHECK_EQ(c.at(1, 3, 6.5, 0.5), 4.5);
    CHECK_EQ(c.at(0, 3, 6.5, 0.5), 0.5);   // the beginning does not come again
}

CM_TEST(shell_skills, matrices) {
    StageMat m = stage_move(3, 4, 5);
    m[0] = 0, m[1] = 2, m[4] = -2, m[5] = 0, m[10] = 2;   // a quarter turn, twice as large
    const StageMat one = stage_mul(m, stage_inverse(m));
    for (size_t i = 0; i < 16; ++i) CHECK_NEAR(one[i], i % 5 == 0 ? 1.f : 0.f, 1e-5f);
}

namespace {
/// A stage with one skill that has no animation.
struct OneSkill {
    fx::BookSkill s;
    StagePlay play;
    std::shared_ptr<fx::SkillShow> show;

    explicit OneSkill(std::vector<fx::SkillPart> parts) {
        s.id = 1;
        s.range = 300;
        s.parts = std::move(parts);
        play.caster.model = body();
        play.dummy.model = body();
        play.skills = {&s};
        play.clips = {{}};
        play.blend = {0.1f};
    }
    void start() {
        show = std::make_shared<fx::SkillShow>(fx::make_show(1, [&](size_t, float d) {
            fx::TimelineOptions o;
            o.distance = d;
            return fx::make_timeline(s, nullptr, {}, nullptr, o);
        }));
        play.set_show(show);
    }
    fx::SkillItem item(int part) const { return *std::ranges::find(show->casts[0].line.items, part, &fx::SkillItem::part); }
    StageMat at(int part, double seconds = 0) const { return play.item_at(0, item(part), seconds); }
};
} // namespace

CM_TEST(shell_skills, an_effect_sits_on_its_bone_and_at_the_target) {
    fx::SkillPart on_head = look(fx::moment::kCast, fx::place::kBody);
    on_head.bone = model::tokenizeBoneName("head");
    on_head.scale = 2;
    fx::SkillPart hit = look(fx::moment::kHitTarget, fx::place::kUpright);
    // The flash of a hit on the attacker's weapon. Without one in the hand it is on the body, at the point it names.
    fx::SkillPart flash = look(fx::moment::kHitWeapon, fx::place::kOwnEdge);
    flash.bone = on_head.bone;
    // Upright, but on its point all the same.
    fx::SkillPart upright = look(fx::moment::kCast, fx::place::kUpright);
    upright.bone = on_head.bone;
    OneSkill one({on_head, hit, flash, upright});
    one.start();
    const StageMat head = one.at(0);
    CHECK_NEAR(head[14], -60.f, 0.01f);
    CHECK_NEAR(head[13], 0.f, 0.01f);
    CHECK_NEAR(head[0], 2.f, 0.01f);
    CHECK_NEAR(one.at(1)[13], -one.show->distance, 0.5f);
    CHECK_NEAR(one.at(2)[14], -60.f, 0.01f);
    CHECK_NEAR(one.at(3)[14], -60.f, 0.01f);
    CHECK_EQ(one.play.pose(0).clip, -1);
    CHECK(one.play.frame(0, true).actors.empty());   // nothing was given to the graphics card
}

// Its size: its own, between its limits, and the body's when it grows with that. What moves it is in plain inches.
CM_TEST(shell_skills, how_large_an_effect_is) {
    fx::SkillPart own = look(fx::moment::kCast, fx::place::kBody);
    own.scale = 2;
    own.shift = {10, 0, 0};
    fx::SkillPart capped = own;
    capped.largest = 1.2f;
    fx::SkillPart same = own;
    same.same_size = true;
    fx::SkillPart bone = own;
    bone.place = fx::place::kBone;
    fx::SkillPart far_off = same;
    far_off.by_distance = true;
    fx::SkillPart put_down = own;
    put_down.stays = true;
    OneSkill one({own, capped, same, bone, far_off, put_down});
    one.play.caster.effects = 1.5f;   // a norn
    one.start();
    CHECK_NEAR(one.at(0)[0], 3.f, 1e-4f);
    CHECK_NEAR(one.at(0)[12], 10.f, 1e-3f);
    CHECK_NEAR(one.at(1)[0], 1.2f * 1.2f, 1e-4f);
    CHECK_NEAR(one.at(2)[0], 2.f, 1e-4f);
    CHECK_NEAR(one.at(3)[0], 2.f, 1e-4f);
    CHECK_NEAR(one.at(4)[0], 2.f, 1e-4f);   // nobody looks yet
    one.play.look_from({10, 0, 525});
    CHECK_NEAR(one.at(4)[0], 3.f, 1e-3f);
    one.play.look_from({10, 0, 5000});
    CHECK_NEAR(one.at(4)[0], 4.f, 1e-3f);
    CHECK_NEAR(one.at(5)[12], 0.f, 1e-4f);
}

// The edges are half way up the body they are at, and look at the other one.
CM_TEST(shell_skills, an_effect_at_the_edge_of_a_body) {
    OneSkill one({look(fx::moment::kHitTarget, fx::place::kOwnEdge), look(fx::moment::kCast, fx::place::kOtherEdge), look(fx::moment::kCast, fx::place::kOwnEdge)});
    one.play.caster.height = 80;
    one.play.dummy.height = 100;
    one.start();
    const float edge = fx::kBodyRadius - 12;
    for (const int part : {0, 1}) {
        CHECK_NEAR(one.at(part)[13], -one.show->distance + edge, 0.01f);
        CHECK_NEAR(one.at(part)[14], -50.f, 0.01f);
        CHECK_NEAR(one.at(part)[5], -1.f, 1e-4f);   // turned round
    }
    CHECK_NEAR(one.at(2)[13], -edge, 0.01f);
    CHECK_NEAR(one.at(2)[14], -40.f, 0.01f);
    CHECK_NEAR(one.at(2)[5], 1.f, 1e-4f);
}

// The clips of an effect's model, for the sounds of its script; and how one goes that fades as it is stopped.
CM_TEST(shell_skills, an_effects_clip_is_heard_and_fades) {
    fx::SkillPart part = look(fx::moment::kCast, fx::place::kBody);
    part.model = 100;
    part.clip = 7;
    part.sound = 339;
    part.speed = 2;
    fx::SkillPart mute = part;
    mute.sound = 0;
    OneSkill one({part, mute});
    const auto cup = std::make_shared<ModelPreview>();
    cup->animClips.resize(1);
    cup->animClips[0].duration = 3;
    cup->animClipTokens = {7};
    cup->meshes.resize(1);
    one.play.add_effect(100, cup);
    one.start();
    one.show->casts[0].begin = 1;
    const auto clips = one.play.clips_heard(*one.show);
    CHECK_EQ(clips.size(), size_t(1));
    if (clips.size() != 1) return;
    CHECK_NEAR(clips[0].at, 1 + one.item(0).begin, 1e-6);
    CHECK_NEAR(clips[0].seconds, 3, 1e-6);
    CHECK_NEAR(clips[0].speed, 2, 1e-6);
    CHECK(clips[0].name == 7 && clips[0].script == 339);

    // Told to stop after 2 s it goes on to the end of its round, or fades away in half a second.
    fx::SkillItem held = one.item(0);
    held.end = held.begin + 2;
    held.stopped = true;
    CHECK_NEAR(one.play.after_of(part, held), 1.0 + 0.5, 1e-6);
    held.fades = true;
    CHECK_NEAR(one.play.after_of(part, held), 0.5, 1e-6);
}

// The edge of an area is a ball that is seen only where it cuts the ground.
CM_TEST(shell_skills, the_edge_of_an_area_is_a_ring) {
    fx::SkillPart edge = look(fx::moment::kByServer, 0);
    edge.border = true;
    edge.scale = 0.5f;
    OneSkill one({edge});
    one.s.flags = 0x1000;
    auto ball = std::make_shared<ModelPreview>();
    ball->materials.resize(1);
    ball->materials[0].diffuseTex = 0;
    ball->textures.resize(1);
    ball->textures[0].fileId = 9;
    ModelMeshCPU mesh;
    for (int i = 0; i < 200; ++i) {
        const float a = float(i) * 0.7f, z = -1 + float(i) / 100;
        GVertex v{};
        v.px = 240 * std::sqrt(1 - z * z) * std::cos(a), v.py = 240 * std::sqrt(1 - z * z) * std::sin(a), v.pz = 240 * z;
        mesh.vertices.push_back(v);
    }
    ball->meshes.push_back(mesh);
    one.play.add_effect(100, ball);
    one.play.colour_balls(100, [](uint32_t file) { return file == 9 ? std::array{0.8f, 0.2f, 0.f} : std::array{0.f, 0.f, 1.f}; });
    one.start();
    one.play.for_bodies([&](StageBody& b) { if (b.model == ball) b.gpu = 0; });
    const auto f = one.play.frame(0.1, true);
    CHECK_EQ(f.rings.size(), size_t(1));
    CHECK_NEAR(f.rings.at(0).radius, 120.f, 0.1f);
    CHECK_NEAR(f.rings.at(0).at[1], -one.show->distance, 0.1f);
    CHECK_NEAR(f.rings.at(0).colour[0], 1.f, 1e-3f);
    CHECK_NEAR(f.rings.at(0).colour[1], 0.25f, 1e-3f);
    CHECK_EQ(f.actors.at(0).hidden.size(), size_t(1));   // the ball itself is not drawn
    CHECK(one.play.frame(0.1, false).rings.empty());
}

// The circle is where the skill lands, and the reach round the one who does it.
CM_TEST(shell_skills, the_circles_you_aim_with) {
    OneSkill one({look(fx::moment::kCast, fx::place::kBody)});
    one.s.flags = 0x1000;
    one.s.radius = 180, one.s.range = 1200, one.s.ring = 77;
    one.start();
    auto rings = one.play.rings(0.1);
    CHECK_EQ(rings.size(), size_t(2));
    CHECK_NEAR(rings[0].radius, 1200.f, 1e-3f);
    CHECK_NEAR(rings[0].at[1], 0.f, 1e-3f);
    CHECK_NEAR(rings[1].radius, 180.f, 1e-3f);
    CHECK_NEAR(rings[1].at[1], -one.show->distance, 1e-3f);
    CHECK_EQ(rings[1].picture, 77u);
    one.play.no_ring = {77};
    CHECK_EQ(one.play.rings(0.1)[1].picture, 0u);
    one.s.flags = 0;
    one.start();
    CHECK(one.play.rings(0.1).empty());
}

// A clip that names no size for a joint has it at size 1, not at its size at rest: a fireball is a dot at rest.
CM_TEST(shell_skills, an_effect_without_a_size_is_whole) {
    fx::BookSkill s;
    s.id = 1;
    s.parts = {look(fx::moment::kCast, fx::place::kUpright)};
    auto ball = std::make_shared<ModelPreview>();
    ModelJoint j;
    j.name = "ball";
    for (const int k : {0, 4, 8}) j.localScale[k] = 0.05f;
    for (const int k : {0, 5, 10}) j.invWorld[k] = 20;
    ball->joints.push_back(j);
    ball->animClips.resize(1);
    ball->animClips[0].name = "fly";
    ball->animClips[0].duration = 1;
    ball->animClips[0].tracks.resize(1);
    ball->animClips[0].tracks[0].name = "ball";
    StagePlay play;
    play.caster.model = body();
    play.skills = {&s};
    play.clips = {{}};
    play.blend = {0.1f};
    play.add_effect(100, ball);
    play.set_show(std::make_shared<fx::SkillShow>(fx::make_show(1, [&](size_t, float d) {
        fx::TimelineOptions o;
        o.distance = d;
        return fx::make_timeline(s, nullptr, {}, nullptr, o);
    })));
    play.for_bodies([&](StageBody& b) { if (b.model == ball) b.gpu = 0; });
    const auto f = play.frame(0.1, true);
    CHECK_EQ(f.actors.size(), size_t(1));
    CHECK(!f.actors.empty() && f.actors[0].palette.size() >= 16);
    if (!f.actors.empty() && f.actors[0].palette.size() >= 16) CHECK_NEAR(f.actors[0].palette[0], 20.f, 0.01f);
}

CM_TEST(shell_skills, the_camera_sees_both) {
    const auto side = stage_camera(0, 0.2f, stage_view(0, 0.2f, 300, 72, 72, 1.6f));
    CHECK(side.pos[0] < -100);
    CHECK_NEAR(side.pos[1], -150.f, 1.f);
    CHECK(side.pos[2] < 0);
    CHECK(side.fwd[0] > 0);
    CHECK(stage_view(0, 0.2f, 900, 72, 72, 1.6f).away > stage_view(0, 0.2f, 100, 72, 72, 1.6f).away);
    // A long body needs more room than a person of the same height.
    CHECK(stage_view(0, 0.2f, 300, 72, 72, 1.6f, 400).away > stage_view(0, 0.2f, 300, 72, 72, 1.6f).away + 100);
    // From every side both are whole in the picture.
    for (const float yaw : {0.f, 0.4f, 0.85f, 2.5f})
        for (const float distance : {70.f, 600.f})
            for (const float aspect : {0.8f, 1.8f}) {
                const auto c = stage_camera(yaw, 0.2f, stage_view(yaw, 0.2f, distance, 72, 100, aspect));
                const float rx = c.fwd[1] * c.up[2], ry = -c.fwd[0] * c.up[2], len = std::hypot(rx, ry);
                for (const auto& p : {std::array{0.f, 0.f, 0.f}, std::array{0.f, 0.f, -72.f}, std::array{0.f, -distance, 0.f}, std::array{0.f, -distance, -100.f}}) {
                    const float d[3] = {p[0] - c.pos[0], p[1] - c.pos[1], p[2] - c.pos[2]};
                    const float z = d[0] * c.fwd[0] + d[1] * c.fwd[1] + d[2] * c.fwd[2];
                    const float x = (d[0] * rx + d[1] * ry) / len;
                    const float y2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] - z * z - x * x;
                    CHECK(z > 0);
                    CHECK(std::abs(x) < z * std::tan(c.fovY / 2) * aspect);
                    CHECK(std::sqrt(std::max(y2, 0.f)) < z * std::tan(c.fovY / 2));
                }
            }
}

namespace {
/// An effect's model: one joint, no clip, a beam between two nodes of its system 5.
std::shared_ptr<ModelPreview> beam() {
    auto m = std::make_shared<ModelPreview>();
    m->materials.resize(1);
    ModelJoint j;
    j.name = "root";
    m->joints.push_back(j);
    LightningBoltCPU l;
    l.system = 5;
    l.nodes.resize(2);
    l.nodes[0].children = {1};
    l.nodes[1].bone = 22;
    m->lightning = {l};
    return m;
}
} // namespace

// The far end of a beam is on the other body's point, one that stays with the owner on the owner's.
CM_TEST(shell_skills, a_beam_reaches_the_other_body) {
    fx::SkillPart to_other = look(fx::moment::kCast, fx::place::kBody);
    to_other.kind = 4;
    to_other.to = 2;
    to_other.ties = {{5, 22, model::tokenizeBoneName("head")}};
    fx::SkillPart back = to_other;   // from the target to the one who does it
    back.moment = fx::moment::kHitTarget;
    fx::SkillPart named = to_other;
    named.ties[0].point = 77;
    named.to_bone = model::tokenizeBoneName("head");   // the entry's own name is for the joint `obstacle`, not for the nodes
    fx::SkillPart none = to_other;
    none.to = 0;
    fx::SkillPart far_model = look(fx::moment::kCast, fx::place::kBody);
    far_model.to = 2, far_model.to_bone = named.to_bone;
    fx::SkillPart no_such = far_model;
    no_such.to_bone = 78;
    OneSkill one({to_other, back, named, none, far_model, no_such});
    one.play.add_effect(100, beam());
    one.start();
    const float distance = one.show->distance;
    const auto f = one.play.frame(0.1, true);
    CHECK_EQ(f.effects.size(), size_t(6));
    const auto of = [&](int part) -> const castlemist::render::StageFxDraw& {
        const auto& items = one.show->casts[0].line.items;
        return *std::ranges::find(f.effects, uint64_t(std::ranges::find(items, part, &fx::SkillItem::part) - items.begin()) + 1, &castlemist::render::StageFxDraw::run);
    };
    const auto end = [&](int part) {
        const auto& d = of(part);
        return stage_mul(d.at(0.1), d.points(0.1).at(0));
    };
    CHECK_EQ(of(0).ties.size(), size_t(1));
    CHECK(of(0).ties[0].system == 5 && of(0).ties[0].node == 22 && of(0).ties[0].point == 0);
    CHECK_NEAR(end(0)[13], -distance, 0.01f);
    CHECK_NEAR(end(0)[14], -60.f, 0.01f);
    CHECK_NEAR(end(1)[13], 0.f, 0.01f);
    CHECK_NEAR(end(1)[14], -60.f, 0.01f);
    CHECK(of(2).obstacle == 1 && of(2).points(0.1).size() == 2);
    CHECK_NEAR(stage_mul(of(2).at(0.1), of(2).points(0.1)[1])[14], -60.f, 0.01f);
    CHECK_EQ(of(0).obstacle, -1);
    CHECK(of(3).ties.empty() && !of(3).points);
    CHECK_EQ(of(4).obstacle, 0);
    CHECK_NEAR(end(4)[13], -distance, 0.01f);
    CHECK_EQ(of(5).obstacle, -1);   // the other body has no such point
}

// A streak goes with the blade whole, its size too; a picture lies on the ground for its time.
CM_TEST(shell_skills, streaks_and_pictures) {
    fx::SkillPart streak = look(fx::moment::kStreakMain, fx::place::kBody);
    streak.kind = 10;
    streak.bone = model::tokenizeBoneName("root");
    fx::SkillPart picture = look(fx::moment::kCast, fx::place::kBody);
    picture.kind = 2;
    picture.model = 0, picture.picture = 900, picture.picture_material = 901;
    picture.stays = true;
    picture.size = {260, 130, 50};
    picture.last_ms = 1500;
    fx::SkillPart fire = streak;   // a streak has a clip's marks; this one without a clip fires at once
    fire.moment = 0x20;
    OneSkill one({picture, fire});
    one.play.add_effect(100, beam());
    WeaponPoints hand;
    hand.hand = 0;
    hand.origin = stage_move(0, 0, -5);
    hand.origin[0] = hand.origin[5] = hand.origin[10] = 1.5f;
    one.play.points[0] = hand;
    one.play.mixes = {{901, 0x3939000}};
    one.start();
    CHECK_NEAR(one.at(1)[0], 1.5f, 1e-4f);
    CHECK_NEAR(one.at(1)[14], -65.f, 1e-3f);
    const auto f = one.play.frame(0.5, true);
    CHECK_EQ(f.rings.size(), size_t(1));
    CHECK_EQ(f.rings.at(0).picture, 900u);
    CHECK_EQ(f.rings[0].blend, uint64_t(0x3939000));
    CHECK_NEAR(f.rings[0].radius, 130.f, 1e-3f);
    CHECK_NEAR(f.rings[0].length, 65.f, 1e-3f);
    CHECK(f.rings[0].at[2] <= 0 && f.rings[0].at[2] > -1);
    CHECK(one.play.frame(1.6, true).rings.empty());
    CHECK(one.play.frame(0.5, false).rings.empty());
    one.play.no_ring = {900};   // it did not read
    CHECK(one.play.frame(0.5, true).rings.empty());
}

// The more important glow shows, on the body it is for; one of the weapon alone is not put on the whole body.
CM_TEST(shell_skills, glows_on_the_bodies) {
    fx::BodyGlow g;
    g.color = {1, 0, 0, 1};
    fx::SkillPart red = look(fx::moment::kHitTarget, fx::place::kBody);
    red.kind = 5, red.model = 0, red.last_ms = 500;
    fx::SkillPart blue = red;
    red.glow = std::make_shared<const fx::BodyGlow>(g);
    g.color = {0, 0, 1, 1}, g.priority = 3;
    blue.glow = std::make_shared<const fx::BodyGlow>(g);
    fx::SkillPart weapon = blue;
    weapon.moment = fx::moment::kHitWeapon;
    OneSkill one({blue, red, weapon});
    one.start();
    one.play.for_bodies([](StageBody& b) { b.gpu = 0; });
    const double hit = one.item(0).begin;
    const auto f = one.play.frame(hit + 0.1, true);
    CHECK_EQ(f.actors.size(), size_t(2));
    using enum castlemist::render::ActorGlow::Way;
    CHECK(f.actors.at(0).glow.way == None);
    CHECK(f.actors.at(1).glow.way == Add);
    CHECK_NEAR(f.actors[1].glow.color[2], 1.f, 1e-4f);
    CHECK_NEAR(f.actors[1].glow.color[0], 0.f, 1e-4f);
    CHECK(one.play.frame(hit + 0.6, true).actors.at(1).glow.way == None);
}

// The camera shakes for the one who does it, and for an enemy only when it is for everybody near.
CM_TEST(shell_skills, the_camera_shakes) {
    fx::CameraShake s;
    s.reach = 100, s.peak = s.level = 30;
    s.rise_ms = 10, s.hold_ms = 1000, s.out_ms = 100;
    fx::SkillPart own = look(fx::moment::kCast, fx::place::kBody);
    own.kind = 8, own.model = 0, own.last_ms = 1010;
    own.shake = std::make_shared<const fx::CameraShake>(s);
    const auto most = [](const OneSkill& one, float away) {
        float m = 0;
        for (int i = 6; i < 60; ++i)
            for (const float v : one.play.shake(i / 60.0, away)) m = std::max(m, std::abs(v));
        return m;
    };
    OneSkill one({own});
    one.start();
    CHECK(most(one, 600) > 10);
    CHECK(most(one, 600) <= 18.1f);
    CHECK_NEAR(most(one, 300), most(one, 600) / 2, 0.01f);
    one.play.foe = true;
    CHECK_EQ(most(one, 600), 0.f);
    s.everybody = true;
    own.shake = std::make_shared<const fx::CameraShake>(s);
    OneSkill all({own});
    all.start();
    all.play.foe = true;
    CHECK_EQ(most(all, 600), 0.f);   // the enemy stands too far away
    CHECK(all.show->distance > 100);
    // The eye moves and still looks at the same point.
    const auto c = stage_camera(0.3f, 0.2f, stage_view(0.3f, 0.2f, 300, 72, 72, 1.6f));
    const auto moved = stage_shaken(c, {6, -4}, 400);
    float way = 0, to = 0;
    for (int k = 0; k < 3; ++k) {
        way += (moved.pos[k] - c.pos[k]) * (moved.pos[k] - c.pos[k]);
        const float length = std::sqrt(400.f * 400 + 52);
        to += std::abs(c.pos[k] + c.fwd[k] * 400 - (moved.pos[k] + moved.fwd[k] * length));
    }
    CHECK_NEAR(std::sqrt(way), std::sqrt(52.f), 0.01f);
    CHECK(to < 0.05f);
}
