/// @file
/// @brief Tests for the skill book (skillfx/skill_book.h) and the skill time line
///        (skillfx/skill_timeline.h) on made-up packs, sequences and skills.

#include "content_maker.h"
#include "test_framework.h"

#include "castlemist/skillfx/effects.h"
#include "castlemist/skillfx/skill_book.h"
#include "castlemist/skillfx/skill_timeline.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <initializer_list>

using namespace castlemist;
using namespace castlemist::skillfx;
using castlemist::test::Maker;
namespace cm = castlemist::model;

namespace {

/// A model effect (kind 6).
uint32_t model_effect(Maker& m, uint32_t model, uint32_t sound) {
    const uint32_t e = m.object(183, 272, 6);
    m.num64(e + 96, 11);
    m.file(e + 104, sound);
    m.file(e + 120, model);
    m.real(e + 128, 2.f);
    m.num64(e + 136, 22);
    m.real(e + 152, 0.5f), m.real(e + 156, 1.5f);
    m.num(e + 160, 0x10);
    m.real(e + 164, 0.5f);
    m.num(e + 168, 250);
    return e;
}

SkillPart look(uint32_t moments, uint32_t where = place::kBody) {
    SkillPart p;
    p.moment = moments;
    p.place = where;
    p.kind = 6;
    p.model = 100;
    return p;
}

cm::AnimSequenceData sequence(std::initializer_list<uint32_t> steps, std::initializer_list<cm::AnimSequenceTrigger> triggers) {
    cm::AnimSequenceData d;
    for (const uint32_t ms : steps) {
        cm::AnimSequenceStep s;
        s.animationSpeed = 1.f;
        s.hasAction = true;
        s.actionDuration = ms;
        d.steps.push_back(s);
    }
    d.triggers = triggers;
    return d;
}

bool has_note(const SkillTimeline& t, SkillNote n) { return std::ranges::find(t.notes, n) != t.notes.end(); }

}  // namespace

// A skill's animation, its effects with moment and place, and its chain.
CM_TEST(skill_book, reads_a_skill) {
    Maker m;
    const uint32_t leaf = model_effect(m, 500, 600);
    const uint32_t cue = m.object(107, 56, 0);
    m.num64(cue + 40, 77), m.real(cue + 48, 0.75f);
    const uint32_t audio = m.object(183, 160, 0);
    m.file(audio + 112, 601);
    m.ptr(audio + 120, audio + 144), m.num(audio + 128, 1);
    m.ptr(audio + 144, cue);
    const uint32_t group = m.object(183, 144, 1);   // both of them in one
    m.ptr(group + 96, group + 112), m.num(group + 104, 2);
    m.ptr(group + 112, leaf), m.ptr(group + 120, audio);
    const uint32_t zone = model_effect(m, 501, 602);   // the server starts this one

    const uint32_t second = m.object(64, 400, 9138);
    const uint32_t first = m.object(64, 1100, 9137);
    m.num(first + 56, 0x1200);
    m.ptr(first + 64, first + 600), m.num(first + 72, 1);
    m.ptr(first + 600, group);
    m.num64(first + 616, 33), m.num(first + 608, 2), m.num(first + 624, place::kUpright), m.num(first + 628, moment::kCast);
    const uint32_t part = first + 120;
    m.ptr(first + 96, part);
    m.num64(part + 0, 1001), m.num64(part + 8, 1002), m.num64(part + 16, 1), m.num64(part + 24, 2);
    m.ptr(part + 56, first + 640), m.num(part + 64, 1);
    m.ptr(first + 640, second);
    m.real(part + 88, 240.f), m.num(part + 144, 8000), m.real(part + 164, 900.f);
    m.num(first + 664, 183), m.ptr(first + 672, zone);
    m.ptr(part + 0x78, first + 1000), m.num64(first + 1000, 44), m.num(first + 1008, 1);
    const auto named = [&](uint32_t at, const char* name, uint32_t type, uint32_t value) {
        m.owner(first).strings.emplace_back(at, name);
        m.num(first + at + 16, type), m.num(first + at + 24, value);
    };
    named(700, "Missile Velocity", 439, std::bit_cast<uint32_t>(900.f));
    named(764, "MissileType", 434, 4);
    named(828, "TimeBetweenLaunches", 439, std::bit_cast<uint32_t>(0.25f));
    named(892, "Damage Type", 434, 2);

    const SkillBook b = read_skill_book(m.set());
    CHECK(b.skills.size() == 2);
    const BookSkill* s = b.find(9137);
    CHECK(s != nullptr);
    CHECK(s->sequence[0] == 1001);
    CHECK(s->sequence[1] == 1002);
    CHECK(s->variant[0] == 2);
    CHECK(s->variant[1] == 1);
    CHECK(s->range == 900.f);
    CHECK(s->radius == 240.f);
    CHECK(s->recharge_ms == 8000);
    CHECK(s->ground_aimed());
    CHECK(s->keeps_effects());
    CHECK(s->launch_bone == 44);
    CHECK(s->launch_from == 1);
    CHECK(s->shot_speed == 900.f);
    CHECK(s->shot_path == 4);
    CHECK(s->shots_gap_ms == 250);
    CHECK(s->damage == 2);
    CHECK(s->parts.size() == 3);
    const SkillPart& p = s->parts[0];
    CHECK(p.moment == moment::kCast);
    CHECK(p.place == place::kUpright);
    CHECK(p.to == 2);
    CHECK(p.to_bone == 33);      // the far end's point, on the other body
    CHECK(p.model == 500);
    CHECK(p.sound == 600);
    CHECK(p.bone == 11);         // the effect's own point is where it sits
    CHECK(p.clip == 22);
    CHECK(p.scale == 2.f);       // 2 x the middle of 0.5 to 1.5
    CHECK(p.speed == 0.5f);
    CHECK(p.delay_ms == 250);
    CHECK(p.offset == leaf);
    CHECK(p.side == (kFriends | kFoes));
    CHECK(s->parts[1].sound == 601);
    CHECK(s->parts[1].cues.size() == 1);
    CHECK(s->parts[1].cues[0].first == 77);
    CHECK(s->parts[1].cues[0].second == 0.75f);
    CHECK(s->parts[2].moment == moment::kByServer);
    CHECK(s->parts[2].model == 501);
    CHECK((b.chain_of(9138) == std::vector<uint32_t>{9137, 9138}));
    CHECK(b.find(1) == nullptr);

    // Every hit is in the weapon's slot, and the last one may lead to the first.
    SkillBook c;
    c.skills.resize(4);
    for (uint32_t i = 0; i < 4; ++i) c.skills[i].id = i + 1;
    c.skills[0].next = {2}, c.skills[1].next = {3}, c.skills[3].next = {1};
    c.slots = {{6, 1, 1, 0, 1}, {6, 1, 1, 0, 2}, {6, 1, 1, 0, 3}};
    const std::vector<uint32_t> all{1, 2, 3};
    for (const uint32_t id : all) CHECK(c.chain_of(id) == all);   // not from 4, which is in no slot
    c.skills[2].next = {1};
    for (const uint32_t id : all) CHECK(c.chain_of(id) == all);
}

// An area has one look for friends and one for foes, and a part only the one who does it sees.
CM_TEST(skill_book, friends_and_foes) {
    Maker m;
    const uint32_t green = model_effect(m, 500, 0), red = model_effect(m, 501, 0), own = model_effect(m, 502, 0);
    m.num(own + 56, 0x800 | 0x10 | 0x8000 | 0x2), m.num(own + 84, 1500), m.num(own + 160, 0x2);
    const uint32_t both = m.object(183, 200, 11);
    m.ptr(both + 96, both + 160), m.num(both + 104, 2), m.ptr(both + 160, green), m.ptr(both + 168, own);
    m.ptr(both + 112, both + 184), m.num(both + 120, 1), m.ptr(both + 184, red);
    const uint32_t foes_only = m.object(183, 200, 11);
    m.ptr(foes_only + 112, foes_only + 160), m.num(foes_only + 120, 1), m.ptr(foes_only + 160, red);
    const uint32_t skill = m.object(64, 400, 1);
    m.ptr(skill + 96, skill + 120);
    m.file(skill + 120 + 0x60, 900), m.file(skill + 120 + 0x68, 901);
    m.num(skill + 56, 0x1000);
    m.ptr(skill + 64, skill + 320), m.num(skill + 72, 2);
    m.ptr(skill + 320, both), m.num64(skill + 336, 33), m.num(skill + 344, 1), m.num(skill + 348, moment::kCast);
    m.ptr(skill + 352, foes_only), m.num(skill + 376, 1), m.num(skill + 380, moment::kFire);

    const SkillBook b = read_skill_book(m.set());
    const BookSkill* s = b.find(1);
    CHECK(s != nullptr);
    CHECK(s->parts.size() == 4);
    CHECK(s->parts[0].side == kFriends);
    CHECK(s->parts[1].side == kFriends);
    CHECK(s->parts[2].side == kFoes);
    CHECK(s->parts[2].model == 501);
    CHECK(s->parts[3].side == kFoes);
    CHECK(s->parts[3].entry == 1);
    CHECK(s->parts[0].to_bone == 0);   // no second body: that name does nothing
    const SkillPart& p = s->parts[1];
    CHECK(p.own_only);
    CHECK(p.same_size);
    CHECK(p.real_time);
    CHECK(p.stays);
    CHECK(p.by_distance);
    CHECK(p.pause_ms == 1500);
    CHECK(s->ring == 900);
    CHECK(s->ring_bad == 901);
    CHECK(s->has_ring() == false);     // no radius

    TimelineOptions o;
    SkillTimeline t = make_timeline(*s, nullptr, {}, nullptr, o);
    CHECK(t.two_sides);
    CHECK(t.parts.size() == 2);
    CHECK(t.parts[0].model == 500);
    o.foe = true;
    t = make_timeline(*s, nullptr, {}, nullptr, o);
    CHECK(t.parts.size() == 2);
    CHECK(t.parts[0].model == 501);
    CHECK(t.parts[1].model == 501);
}

// The effects without a model of their own: a beam's far points, a picture on the ground, a glow, a shake and a push.
CM_TEST(skill_book, beams_pictures_glows_and_shakes) {
    Maker m;
    const uint32_t beam = m.object(183, 220, 4);
    m.ptr(beam + 96, beam + 150 + 2), m.num(beam + 104, 1);          // one row, for one system
    m.ptr(beam + 152, beam + 184), m.num(beam + 160, 1), m.num64(beam + 168, 5);
    m.num64(beam + 184, 21), m.num64(beam + 192, 22);                 // the far body's point, the beam's node
    m.file(beam + 120, 700);
    const uint32_t picture = m.object(183, 200, 2);
    m.ptr(picture + 96, picture + 180), m.file(picture + 180, 701), m.file(picture + 128, 702);
    m.real(picture + 112, 260.f), m.real(picture + 116, 130.f), m.num(picture + 152, 40), m.num(picture + 160, 1500);
    const uint32_t glow = m.object(183, 200, 5);
    m.num(glow + 96, 10), m.num(glow + 104, 200), m.num(glow + 120, 50), m.num(glow + 132, 3), m.num(glow + 144, 0x80ff4000), m.num(glow + 148, 7);
    m.real(glow + 184, 1.f);
    const uint32_t skin = m.object(183, 200, 5);                       // another material: not a glow
    m.num(skin + 132, 2);
    const uint32_t shake = m.object(183, 160, 8);
    m.num(shake + 96, 1), m.num(shake + 100, 900), m.real(shake + 104, 20.f), m.real(shake + 108, 5.f);
    m.num(shake + 120, 100), m.num(shake + 128, 200), m.num(shake + 136, 300), m.num(shake + 144, 400);
    const uint32_t push = m.object(183, 160, 9);
    m.real(push + 96, 10.f), m.real(push + 100, 0.f), m.real(push + 104, 1.f), m.num(push + 108, 2), m.real(push + 112, 200.f), m.real(push + 116, 800.f), m.real(push + 120, 200.f);
    const uint32_t skill = m.object(64, 700, 1);
    m.ptr(skill + 96, skill + 120);
    m.ptr(skill + 64, skill + 420), m.num(skill + 72, 6);
    uint32_t row = skill + 420;
    for (const uint32_t e : {beam, picture, glow, skin, shake, push}) m.ptr(row, e), m.num(row + 8, 2), m.num(row + 24, 1), m.num(row + 28, 0x8), row += 32;

    const SkillBook b = read_skill_book(m.set());
    const auto& p = b.find(1)->parts;
    CHECK_EQ(p.size(), size_t(6));
    CHECK_EQ(p[0].model, 700u);
    CHECK_EQ(p[0].ties.size(), size_t(1));
    CHECK(p[0].ties.at(0).system == 5 && p[0].ties[0].node == 22 && p[0].ties[0].point == 21);
    CHECK(p[1].picture == 701 && p[1].picture_material == 702 && p[1].stays && p[1].delay_ms == 40 && p[1].last_ms == 1500);
    CHECK(p[1].size[0] == 260.f && p[1].size[1] == 130.f);
    CHECK(p[2].glow != nullptr);
    CHECK(p[2].glow->way == GlowWay::Twice && p[2].glow->priority == 7 && p[2].glow->out_ms == 200 && p[2].last_ms == 50);
    CHECK_NEAR(p[2].glow->color[0], 1.f, 1e-4f);
    CHECK_NEAR(p[2].glow->color[1], 0x40 / 255.f, 1e-4f);
    CHECK(p[3].glow == nullptr);
    CHECK(p[4].shake != nullptr);
    CHECK(!p[4].shake->push && p[4].shake->everybody && p[4].shake->reach == 900 && p[4].shake->peak == 20 && p[4].last_ms == 600);
    CHECK(p[5].shake != nullptr);
    CHECK(p[5].shake->push && p[5].shake->weaker && p[5].last_ms > 100 && p[5].last_ms < 3000);
    CHECK(b.bytes() > sizeof(BodyGlow) + 2 * sizeof(CameraShake));

    const SkillTimeline t = make_timeline(*b.find(1), nullptr, {}, nullptr, {});
    CHECK_EQ(t.items.size(), size_t(5));
    CHECK(has_note(t, SkillNote::BodyEffects));   // the other skin
}

// A glow comes, holds and goes; the picture's own light is not changed when it is over.
CM_TEST(skill_book, a_glow_over_time) {
    BodyGlow g;
    g.in_ms = 100, g.out_ms = 200;
    CHECK_NEAR(glow_strength(g, 0.05, 0.5), 0.5f, 1e-4f);
    CHECK_NEAR(glow_strength(g, 0.3, 0.5), 1.f, 1e-4f);
    CHECK_NEAR(glow_strength(g, 0.6, 0.5), 0.5f, 1e-4f);
    CHECK_EQ(glow_strength(g, 0.8, 0.5), 0.f);
    CHECK_EQ(glow_strength(g, -0.1, 0.5), 0.f);
    CHECK_NEAR(glow_strength(g, 60, -1), 1.f, 1e-4f);
    g.in_ms = g.out_ms = 0;   // the flash of a hit
    CHECK_NEAR(glow_strength(g, 0, 0.05), 1.f, 1e-4f);
    CHECK_EQ(glow_strength(g, 0.051, 0.05), 0.f);
    g.from = 0.5f;            // it never starts from nothing
    g.in_ms = 100;
    CHECK_NEAR(glow_strength(g, 0, 1), 0.5f, 1e-4f);
    g.color = {1, 0.5f, 0, 0.8f};
    g.way = GlowWay::Twice;
    CHECK_NEAR(glow_color(g, 0)[0], 0.5f, 1e-4f);   // twice a half: as it was
    CHECK_NEAR(glow_color(g, 1)[0], 1.f, 1e-4f);
    g.way = GlowWay::Add;
    CHECK_NEAR(glow_color(g, 0.5f)[0], 0.5f, 1e-4f);
    g.way = GlowWay::Blend;
    CHECK_NEAR(glow_color(g, 0.5f)[3], 0.4f, 1e-4f);
    CHECK_NEAR(glow_color(g, 0.5f)[0], 1.f, 1e-4f);
}

// The camera: a rattle grows, holds and dies out; a push swings back; neither is there from too far away.
CM_TEST(skill_book, a_shake_over_time) {
    CameraShake s;
    s.reach = 500, s.peak = 20, s.level = 8;
    s.rise_ms = 100, s.fall_ms = 200, s.hold_ms = 1000, s.out_ms = 200;
    CHECK_EQ(rattle_strength(s, -1), 0.f);
    CHECK(rattle_strength(s, 0.1) > 8);
    CHECK(rattle_strength(s, 0.1) <= 20);
    CHECK_NEAR(rattle_strength(s, 1.2), 8.f, 0.5f);
    CHECK(rattle_strength(s, 1.45) < 5);
    CHECK_EQ(rattle_strength(s, 4), 0.f);
    CHECK_EQ(rattle_strength(s, 2.0, 0.3), 0.f);   // told to stop before that
    float most = 0;
    for (int i = 0; i < 200; ++i)
        for (const float v : rattle_offset(10, i / 60.0)) most = std::max(most, std::abs(v));
    CHECK(most > 3 && most <= 5);                  // half of it to each side
    CHECK(rattle_offset(10, 1) == rattle_offset(10, 1));
    CHECK_EQ(rattle_offset(0, 1)[0], 0.f);
    CHECK_NEAR(shake_share(300), 0.6f, 1e-4f);
    CHECK_NEAR(shake_share(5000), 1.2f, 1e-4f);

    CameraShake p;
    p.push = p.weaker = true;
    p.reach = 500, p.speed = 200, p.damping = 10, p.stiffness = 200, p.way = {0, 2};
    const double length = push_length(p);
    CHECK(length > 0.1 && length < 3);
    CHECK(push_offset(p, 0.05, 0, 1)[1] > 3);
    CHECK_EQ(push_offset(p, 0.05, 0, 1)[0], 0.f);
    CHECK(push_offset(p, 0.05, 400, 1)[1] < push_offset(p, 0.05, 0, 1)[1]);
    CHECK_EQ(push_offset(p, 0.05, 501, 1)[1], 0.f);
    CHECK_EQ(push_offset(p, length + 0.1, 0, 1)[1], 0.f);
}

// What sits on a weapon, and in which hand.
CM_TEST(skill_book, whose_hand) {
    for (const uint32_t m : {0x20u, 0x40u, 0x400u, 0x8000u, 0x10000u, 0x100000u, 0x200000u}) CHECK(weapon_of(m) == 0);
    for (const uint32_t m : {0x80u, 0x20000u, 0x40000u, 0x400000u}) CHECK(weapon_of(m) == 1);
    for (const uint32_t m : {0x1u, 0x4u, 0x8u, 0x10u, 0x100u, 0x2000u, 0x80000u}) CHECK(weapon_of(m) == -1);
}

// The skills of a weapon by profession and slot, and a creature's.
CM_TEST(skill_book, weapon_slots_and_creatures) {
    Maker m;
    const uint32_t skill = m.object(64, 400, 5491);
    const uint32_t bar = m.object(65, 400, 89);
    m.ptr(bar + 48, bar + 100), m.num(bar + 56, 1);
    m.num(bar + 100, 6), m.num(bar + 104, 3), m.ptr(bar + 108, bar + 160), m.num(bar + 116, 1);
    m.ptr(bar + 160, skill), m.num(bar + 160 + 36, 1);
    const uint32_t skin = m.object(66, 260, 12);
    m.num(skin + 128, 24), m.ptr(skin + 136, skin + 160), m.num(skin + 160 + 72, 12);
    const uint32_t item = m.object(35, 280, 30);
    m.ptr(item + 200, skin), m.ptr(item + 264, bar);
    const uint32_t list = m.object(236, 200, 1);
    m.ptr(list + 40, list + 80), m.num(list + 48, 1), m.ptr(list + 80, skill);
    const uint32_t mind = m.object(235, 100, 2);
    m.ptr(mind + 80, list);
    const uint32_t creature = m.object(67, 440, 700);
    m.ptr(creature + 424, mind);

    const SkillBook b = read_skill_book(m.set());
    CHECK(b.slots.size() == 1);
    CHECK(b.slots[0].weapon == 12);
    CHECK(b.slots[0].profession == 6);
    CHECK(b.slots[0].slot == 1);
    CHECK(b.slots[0].element == 1);
    CHECK(b.slots_of(5491).size() == 1);
    CHECK(b.creatures.size() == 1);
    CHECK(b.creatures[0].skills == std::vector<uint32_t>{5491});
}

// A weapon skin's effects take the place of the skill's at the same moment.
CM_TEST(skill_book, a_skins_own_effects) {
    BookSkill s;
    s.parts = {look(moment::kProjectile), look(moment::kCast)};
    BookSkin k;
    k.parts = {look(moment::kProjectile), look(moment::kHitTarget)};
    k.parts[0].model = 7;
    std::vector<SkillPart> p = parts_with_skin(s, &k);
    CHECK(p.size() == 2);   // the skin's hit has nothing to take the place of
    CHECK(p[0].moment == moment::kCast);
    CHECK(p[1].model == 7);
    s.flags = 0x200;
    CHECK(parts_with_skin(s, &k)[0].model == 100);
    CHECK(parts_with_skin(s, nullptr).size() == 2);
}

// A swing fires, hits and stops its streak where the animation says.
CM_TEST(skill_timeline, a_swing) {
    BookSkill s;
    s.sequence[0] = 1;
    s.range = 130.f;
    s.parts = {look(moment::kCast), look(moment::kFire), look(moment::kStreakMain), look(moment::kHitTarget, place::kOwnEdge),
               look(moment::kHitWeapon)};
    s.parts[1].moment = 0x8;
    const cm::AnimSequenceData d = sequence({1000}, {{1, 200, 0}, {7, 300, 0}, {3, 400, 0}, {9, 500, 0}, {0, 800, 0}});
    TimelineOptions o;
    o.length = [](const SkillPart&) { return 0.5; };
    SkillTimeline t = make_timeline(s, &d, {1.0}, nullptr, o);
    CHECK(t.items.size() == 5);
    CHECK(t.items[0].begin == 0.0);
    CHECK(t.items[0].stopped);
    CHECK_NEAR(t.items[0].end, 0.8, 1e-6);   // with the cast
    CHECK_NEAR(t.items[1].begin, 0.2, 1e-6);
    CHECK_NEAR(t.items[1].end, 0.7, 1e-6);
    CHECK_NEAR(t.items[2].begin, 0.3, 1e-6);
    CHECK_NEAR(t.items[2].end, 0.5, 1e-6);
    CHECK(t.items[3].on == On::Target);
    CHECK_NEAR(t.items[3].begin, 0.4, 1e-6);
    CHECK_NEAR(t.cast_end, 0.8, 1e-6);
    CHECK(t.flights.empty());
    CHECK(how_much_shown(t) == Shown::Fully);
    const ItemSpot hit = item_spot(t, t.items[3], 0.4);
    CHECK_NEAR(hit.along, t.distance - kBodyRadius + 12.f, 1e-3);
    CHECK(hit.half_up);
    CHECK(hit.by_target);
    CHECK_NEAR(hit.turn, 3.14159f, 1e-4);   // it looks at the one who hit
    // Quickness makes all of it faster; a skill that ignores it stays.
    o.speed = 2;
    CHECK_NEAR(make_timeline(s, &d, {1.0}, nullptr, o).items[3].begin, 0.2, 1e-6);
    s.fixed_speed = true;
    CHECK_NEAR(make_timeline(s, &d, {1.0}, nullptr, o).items[3].begin, 0.4, 1e-6);
}

// A flurry hits once in each streak and at the end; what is marked before a streak or outside is no hit.
CM_TEST(skill_timeline, a_flurry) {
    BookSkill s;
    s.sequence[0] = 1;
    s.parts = {look(moment::kHitTarget)};
    const cm::AnimSequenceData d = sequence({1000}, {{4, 0, 0}, {7, 100, 0}, {4, 105, 0}, {4, 200, 0}, {9, 250, 0}, {5, 300, 0},
                                                     {7, 400, 0}, {4, 500, 0}, {9, 550, 0}, {4, 600, 0}, {3, 800, 0}});
    const SkillTimeline t = make_timeline(s, &d, {}, nullptr, {});
    CHECK(t.items.size() == 3);
    CHECK_NEAR(t.items[0].begin, 0.2, 1e-6);
    CHECK_NEAR(t.items[1].begin, 0.5, 1e-6);
    CHECK_NEAR(t.items[2].begin, 0.8, 1e-6);
    // Five shots: each leaves as the skill fires.
    s.parts = {look(moment::kProjectile)};
    const cm::AnimSequenceData shots = sequence({1000}, {{1, 100, 0}, {4, 100, 0}, {1, 300, 0}, {4, 300, 0}, {3, 900, 0}});
    CHECK(make_timeline(s, &shots, {}, nullptr, {}).flights.size() == 2);
}

// A well works on a spot, and nothing says how it looks.
CM_TEST(skill_timeline, a_spot_without_a_look) {
    BookSkill s;
    s.sequence[0] = 1;
    s.flags = 0x1000;
    s.parts = {look(moment::kCast)};
    const cm::AnimSequenceData d = sequence({1000}, {{1, 500, 0}});
    CHECK(has_note(make_timeline(s, &d, {}, nullptr, {}), SkillNote::Spot));
    s.parts.push_back(look(moment::kProjectile));
    CHECK(!has_note(make_timeline(s, &d, {}, nullptr, {}), SkillNote::Spot));
}

// An arrow flies to the dummy, and the hit waits for it.
CM_TEST(skill_timeline, an_arrow) {
    BookSkill s;
    s.sequence[0] = 1;
    s.range = 1200.f;
    s.parts = {look(moment::kProjectile), look(moment::kProjectileEnd), look(moment::kHitTarget)};
    const cm::AnimSequenceData d = sequence({1000}, {{1, 500, 0}});
    s.shot_speed = 555;
    SkillTimeline t = make_timeline(s, &d, {}, nullptr, {});
    CHECK(t.distance == 600.f);
    CHECK(t.flights.size() == 1);
    CHECK_NEAR(t.flights[0].begin, 0.5, 1e-6);
    CHECK_NEAR(t.flights[0].end, 1.5, 1e-6);
    CHECK(t.items.size() == 3);
    CHECK(t.items[0].on == On::Projectile);
    CHECK_NEAR(item_spot(t, t.items[0], 1.0).along, 277.5f, 1e-2);
    for (int i : {1, 2}) CHECK_NEAR(t.items[size_t(i)].begin, 1.5, 1e-6);
    CHECK(!has_note(t, SkillNote::ProjectileSpeed));
    s.shot_speed = 0;
    s.launch_from = 1;
    s.shots = 3, s.shots_gap_ms = 100;
    t = make_timeline(s, &d, {}, nullptr, {});
    CHECK(has_note(t, SkillNote::ProjectileSpeed));
    CHECK(t.flights.size() == 3);
    CHECK_NEAR(t.flights[2].begin, 0.7, 1e-6);
    CHECK_NEAR(t.flights[0].end - t.flights[0].begin, 555.0 / 1500, 1e-6);
}

// An arc rises and falls, a straight shot does not, and both stop before the middle of the target.
CM_TEST(skill_timeline, the_path_of_a_shot) {
    const std::array<float, 3> from{0, 0, 40}, aim{645, 0, 40};
    SkillFlight f{1.0, 2.0, 1};
    CHECK_NEAR(flight_spot(f, from, aim, 1.5).at[2], 40 + 48.225, 1e-2);   // 48.2 x the time squared
    CHECK_NEAR(flight_spot(f, from, aim, 1.5).at[0], 300.f, 1e-2);
    CHECK(flight_spot(f, from, aim, 1.1).way[2] > 0.f);
    CHECK(flight_spot(f, from, aim, 1.9).way[2] < 0.f);
    CHECK_NEAR(flight_spot(f, from, aim, 9.0).at[0], 600.f, 1e-2);
    f.path = 4;
    CHECK_NEAR(flight_spot(f, from, aim, 1.5).at[2], 40.f, 1e-3);
    CHECK_NEAR(flight_spot(f, from, aim, 1.5).way[0], 1.f, 1e-3);
    f.path = 8;
    CHECK_NEAR(flight_spot(f, from, aim, 1.5).at[2], 24.f, 1e-3);
}

// The game's common hit stands in for a skill that has none.
CM_TEST(skill_timeline, a_hit_without_a_look) {
    BookSkill s;
    s.sequence[0] = 1;
    s.damage = 2;
    const cm::AnimSequenceData d = sequence({1000}, {{3, 500, 0}});
    const SkillTimeline t = make_timeline(s, &d, {}, nullptr, {});
    CHECK(t.items.size() == 1);
    CHECK(t.parts[0].model == 52719);
    CHECK(t.items[0].on == On::Target);
    CHECK(has_note(t, SkillNote::PlainHit));
}

// What the files do not say is said in a note.
CM_TEST(skill_timeline, says_what_is_missing) {
    BookSkill s;
    s.sequence[0] = 0;
    SkillTimeline t = make_timeline(s, nullptr, {}, nullptr, {});
    CHECK(has_note(t, SkillNote::NothingToSee));
    CHECK(how_much_shown(t) == Shown::Nothing);
    s.parts = {look(moment::kCast), look(moment::kByServer)};
    s.parts[0].model = 0;
    t = make_timeline(s, nullptr, {}, nullptr, {});
    CHECK(has_note(t, SkillNote::NoAnimation));
    CHECK(has_note(t, SkillNote::ServerMoment));
    CHECK(has_note(t, SkillNote::BodyEffects));
    CHECK(how_much_shown(t) == Shown::Partly);
    s.sequence[0] = 5;
    CHECK(has_note(make_timeline(s, nullptr, {}, nullptr, {}), SkillNote::NoSequence));
    for (int n = 0; n <= int(SkillNote::Last); ++n) CHECK(std::strlen(skill_note_text(SkillNote(n))) > 10);
}

// A leap goes to the dummy and its look goes along.
CM_TEST(skill_timeline, a_leap) {
    BookSkill s;
    s.sequence[0] = 1;
    s.range = 600.f;
    s.parts = {look(moment::kCast), look(moment::kFire, place::kUpright), look(moment::kCast, 0)};
    cm::AnimSequenceData d = sequence({200, 500, 300}, {{1, 700, 0}});
    d.steps[1].hasMove = true;
    d.steps[1].moveDuration = 500;
    d.steps[1].velocity[0] = 400.f;
    const SkillTimeline t = make_timeline(s, &d, {}, nullptr, {});
    CHECK(t.travelled(0.1) == 0.f);
    CHECK_NEAR(t.travelled(0.45), 100.f, 0.1f);
    CHECK_NEAR(t.travelled(2.0), 200.f, 0.1f);
    CHECK_NEAR(item_spot(t, t.items[0], 0.45).along, 100.f, 0.1f);
    CHECK_NEAR(item_spot(t, t.items[2], 5.0).along, 200.f, 0.1f);
    CHECK(item_spot(t, t.items[1], 0.45).along == 0.f);   // no place named: it stays where the skill began
    CHECK(has_note(t, SkillNote::Distance));
}

// Where each place is: the edges are fixed and face the other one, all others go along with their point.
CM_TEST(skill_timeline, the_places) {
    constexpr float kPi = 3.14159265f, kEdge = kBodyRadius - 12.f;
    BookSkill s;
    s.sequence[0] = 1;
    s.range = 600.f;
    const cm::AnimSequenceData d = sequence({1000}, {{1, 200, 0}, {3, 400, 0}});
    const auto spot = [&](uint32_t moments, uint32_t where, bool no_turn = false) {
        s.parts = {look(moments, where)};
        s.parts[0].no_turn = no_turn;
        const SkillTimeline t = make_timeline(s, &d, {}, nullptr, {});
        const auto i = std::ranges::find(t.items, 0, &SkillItem::part);
        return std::pair(item_spot(t, *i, 0.5), t.distance);
    };
    // On the caster.
    auto [at, far_off] = spot(moment::kFire & 0x8, place::kOwnEdge);
    CHECK_NEAR(at.along, kEdge, 1e-3);
    CHECK(at.turn == 0.f);
    CHECK(at.half_up);
    CHECK(!at.by_target);
    CHECK(!at.on_bone);
    at = spot(0x8, place::kOtherEdge).first;   // on the other one, looking back
    CHECK_NEAR(at.along, far_off - kEdge, 1e-3);
    CHECK_NEAR(at.turn, kPi, 1e-4);
    CHECK(at.by_target);
    // On the target: its own edge, and the edge of the one who hit it.
    at = spot(moment::kHitTarget, place::kOwnEdge).first;
    CHECK_NEAR(at.along, far_off - kEdge, 1e-3);
    CHECK_NEAR(at.turn, kPi, 1e-4);
    at = spot(moment::kHitTarget, place::kOtherEdge).first;
    CHECK_NEAR(at.along, kEdge, 1e-3);
    CHECK(at.turn == 0.f);
    // The others are on their point; only these three turn with it.
    for (const uint32_t where : {place::kBody, place::kBone, place::kUpright, place::kFaceOther, place::kSlope, place::kSlopeSame, place::kAnyWay}) {
        const bool turns = where == place::kBody || where == place::kBone;
        CHECK(spot(0x8, where).first.on_bone);
        CHECK(spot(0x8, where).first.turns == turns);
        CHECK(!spot(0x8, where, true).first.turns);
    }
    // A weapon's moment is on the weapon, whatever the entry says.
    CHECK(spot(0x20, place::kOwnEdge).first.on_bone);
    CHECK(part_place(look(0x20, place::kOwnEdge)) == place::kBody);
    // Bigger on a bigger body, but for these.
    for (const uint32_t where : {place::kBody, place::kOtherEdge, place::kUpright, place::kFaceOther, place::kSlope, place::kAnyWay})
        CHECK(part_grows(look(0x8, where)));
    for (const uint32_t where : {place::kBone, place::kOwnEdge, place::kSlopeSame}) CHECK(!part_grows(look(0x8, where)));
    SkillPart same = look(0x8);
    same.same_size = true;
    CHECK(!part_grows(same));
}

// A streak's start begins both hands' first effect, the second streak's its own.
CM_TEST(skill_timeline, streaks) {
    BookSkill s;
    s.sequence[0] = 1;
    s.parts = {look(moment::kStreakMain), look(moment::kStreakMain), look(moment::kStreakOff), look(moment::kStreakMain2), look(moment::kStreakOff2)};
    for (size_t i = 0; i < s.parts.size(); ++i) s.parts[i].entry = uint16_t(i), s.parts[i].model = uint32_t(100 + i);
    const cm::AnimSequenceData d = sequence({1000}, {{7, 100, 0}, {9, 300, 0}, {8, 500, 0}, {10, 700, 0}});
    const SkillTimeline t = make_timeline(s, &d, {}, nullptr, {});
    CHECK(t.items.size() == 4);
    for (const SkillItem& i : t.items) {
        const uint32_t model = t.parts[size_t(i.part)].model;
        CHECK(model != 101);   // one place shows one effect
        const bool second = model >= 103;
        CHECK_NEAR(i.begin, second ? 0.5 : 0.1, 1e-6);
        CHECK_NEAR(i.end, second ? 0.7 : 0.3, 1e-6);
        CHECK(i.stopped);
    }
}

// What the hit does on the weapon waits for the shot, as the look of the hit does.
CM_TEST(skill_timeline, the_flash_on_the_weapon_waits_for_the_shot) {
    BookSkill s;
    s.sequence[0] = 1;
    s.range = 600.f;
    s.shot_speed = 500;
    s.parts = {look(moment::kProjectile), look(moment::kHitWeapon), look(moment::kHitTarget)};
    const cm::AnimSequenceData d = sequence({1000}, {{1, 100, 0}, {3, 100, 0}});
    const SkillTimeline t = make_timeline(s, &d, {}, nullptr, {});
    for (const SkillItem& i : t.items) CHECK_NEAR(i.begin, i.on == On::Projectile ? t.flights[0].begin : t.flights[0].end, 1e-6);
}

// Delay, speed, a pause of its own, a clip its model does not have, and the time its last sparks need.
CM_TEST(skill_timeline, delay_speed_and_end) {
    BookSkill s;
    s.sequence[0] = 1;
    s.parts = {look(0x8), look(0x8), look(0x8)};
    s.parts[0].delay_ms = 200, s.parts[0].speed = 2;
    s.parts[1].delay_ms = 200, s.parts[1].speed = 2, s.parts[1].real_time = true;
    s.parts[2].pause_ms = 500, s.parts[2].model = 7;
    const cm::AnimSequenceData d = sequence({1000}, {{1, 100, 0}, {1, 300, 0}});
    TimelineOptions o;
    o.speed = 2;
    o.length = [](const SkillPart& p) { return p.model == 7 ? 0.0 : 1.0; };
    o.after = [](const SkillPart&, const SkillItem&) { return 0.25; };
    const SkillTimeline t = make_timeline(s, &d, {}, nullptr, o);
    const auto first = [&](int part) { return *std::ranges::find(t.items, part, &SkillItem::part); };
    CHECK_NEAR(first(0).begin, 0.05 + 0.1, 1e-6);   // faster with the skill
    CHECK_NEAR(first(0).end - first(0).begin, 0.25, 1e-6);
    CHECK_NEAR(first(1).begin, 0.05 + 0.2, 1e-6);   // this one is not
    CHECK_NEAR(first(1).end - first(1).begin, 0.5, 1e-6);
    CHECK(first(0).rate == 2.0);
    CHECK(first(1).rate == 1.0);
    CHECK(std::ranges::count(t.items, 2, &SkillItem::part) == 1);   // the second time is too soon
    CHECK(first(2).end == first(2).begin);
    double last = 0;
    for (const SkillItem& i : t.items) last = std::max(last, i.end);
    CHECK_NEAR(t.total, last + 0.25, 1e-6);
}

// What the server keeps going stays for a while; what runs out by itself does not.
CM_TEST(skill_timeline, a_field_on_the_ground_stays) {
    BookSkill s;
    s.sequence[0] = 1;
    s.flags = 0x1000;
    s.parts = {look(moment::kByServer), look(moment::kByServer)};
    s.parts[1].model = 7;
    const cm::AnimSequenceData d = sequence({1000}, {{1, 500, 0}});
    TimelineOptions o;
    o.length = [](const SkillPart&) { return 0.3; };
    o.loops = [](const SkillPart& p) { return p.model == 7; };
    const SkillTimeline t = make_timeline(s, &d, {}, nullptr, o);
    CHECK(t.items.size() == 2);
    for (const SkillItem& i : t.items) {
        const bool stays = t.parts[size_t(i.part)].model == 7;
        CHECK(i.on == On::Ground);
        CHECK(i.stopped == stays);
        CHECK_NEAR(i.end - i.begin, stays ? kServerHolds : 0.3, 1e-6);
    }
}

// The circle has the skill's own radius and ranges.
CM_TEST(skill_timeline, the_circle_you_aim_with) {
    BookSkill s;
    s.sequence[0] = 1;
    s.flags = 0x1000;
    s.radius = 240, s.min_range = 100, s.range = 900, s.ring = 77;
    s.parts = {look(moment::kCast)};
    const cm::AnimSequenceData d = sequence({1000}, {{1, 500, 0}});
    SkillTimeline t = make_timeline(s, &d, {}, nullptr, {});
    CHECK(t.aim.any);
    CHECK(t.aim.radius == 240.f);
    CHECK(t.aim.nearest == 100.f);
    CHECK(t.aim.farthest == 900.f);
    CHECK(t.aim.picture == 77);
    s.aims_with_model = true;
    t = make_timeline(s, &d, {}, nullptr, {});
    CHECK(!t.aim.any);
    CHECK(has_note(t, SkillNote::AimModel));
    s.aims_with_model = false, s.flags = 0;
    CHECK(!make_timeline(s, &d, {}, nullptr, {}).aim.any);
}

// What counts as shown as the game does it.
CM_TEST(skill_timeline, how_right_a_part_is) {
    BookSkill s;
    s.sequence[0] = 1;
    s.range = 600;
    s.parts = {look(0x8), look(0x800), look(moment::kHitCritical), look(moment::kByServer), look(moment::kProjectile), look(0x8), look(0x8), look(0x8)};
    s.parts[5].kind = 10;
    s.parts[6].to = 2;
    s.parts[7].model = 0;
    const cm::AnimSequenceData d = sequence({1000}, {{1, 100, 0}});
    const SkillTimeline t = make_timeline(s, &d, {}, nullptr, {});
    const auto is = [&](size_t part, PartShown how, SkillNote why) {
        const PartVerdict v = judge_part(t, t.parts[part]);
        return v.how == how && (how == PartShown::Right || how == PartShown::Elsewhere || (v.why == why && has_note(t, why)));
    };
    CHECK(is(0, PartShown::Right, {}));
    CHECK(is(1, PartShown::Not, SkillNote::UnknownMoment));
    CHECK(is(2, PartShown::Elsewhere, {}));
    CHECK(is(3, PartShown::Partly, SkillNote::ServerMoment));
    CHECK(is(4, PartShown::Partly, SkillNote::ProjectileSpeed));
    CHECK(is(5, PartShown::Right, {}));
    CHECK(is(6, PartShown::Right, {}));
    CHECK(is(7, PartShown::Not, SkillNote::BodyEffects));
}

// The variant a skill names, else the plain one.
CM_TEST(skill_timeline, picks_the_variant) {
    std::vector<cm::AnimSequence> v(1);
    v[0].sequence = 9;
    v[0].animationData.resize(3);
    v[0].animationData[0].token = 4, v[0].animationData[1].token = 0, v[0].animationData[2].token = 6;
    CHECK(find_sequence(v, 9, 6) == &v[0].animationData[2]);
    CHECK(find_sequence(v, 9, 5) == &v[0].animationData[1]);
    CHECK(find_sequence(v, 8, 0) == nullptr);
    CHECK(find_sequence(v, 0, 0) == nullptr);
}

// The hits of a chain follow each other, each from where the last one left the caster.
CM_TEST(skill_timeline, a_chain) {
    BookSkill s;
    s.sequence[0] = 1;
    s.range = 130.f;
    s.parts = {look(moment::kCast)};
    cm::AnimSequenceData d = sequence({500, 500}, {{3, 300, 0}, {0, 800, 0}});
    d.steps[0].hasMove = true;
    d.steps[0].moveDuration = 500;
    d.steps[0].velocity[0] = 40.f;
    const SkillShow show = make_show(3, [&](size_t, float distance) {
        TimelineOptions o;
        o.distance = distance;
        return make_timeline(s, &d, {}, nullptr, o);
    });
    CHECK(show.casts.size() == 3);
    CHECK_NEAR(show.casts[1].begin, 0.8, 1e-6);
    CHECK_NEAR(show.casts[2].begin, 1.6, 1e-6);
    CHECK_NEAR(show.casts[2].end, 2.6, 1e-6);
    CHECK_NEAR(show.casts[1].from, 20.f, 0.01f);
    CHECK_NEAR(show.casts[1].line.distance, show.distance - 20.f, 0.01f);
    CHECK_NEAR(show.travelled(1.6), 40.f, 0.01f);
    CHECK_NEAR(show.travelled(9.0), 60.f, 0.01f);
    CHECK(show.cast_at(0.79) == 0);
    CHECK(show.cast_at(0.81) == 1);
    CHECK(show.cast_at(99.0) == 2);
    CHECK(std::ranges::count(show.marks, MarkKind::CastEnd, &SkillMark::kind) == 3);
    CHECK(std::ranges::count(show.notes, SkillNote::Distance) == 1);
    CHECK(make_show(0, {}).cast_at(1.0) == -1);
}

// Skills that are no chain: a long one is cut, and one without any animation is on show for a moment.
CM_TEST(skill_timeline, a_row_of_skills_does_not_wait) {
    const SkillShow show = make_show(3, [](size_t n, float) {
        SkillTimeline t;
        t.skill = uint32_t(n + 1);
        t.total = t.cast_end = t.plan.total = n == 0 ? 60.0 : n == 1 ? 0.0 : 2.0;
        t.marks = {{MarkKind::CastEnd, t.cast_end}};
        return t;
    }, 4.0);
    CHECK_NEAR(show.casts[1].begin, 4.0, 1e-6);
    CHECK_NEAR(show.casts[2].begin, 4.0 + kShortestTurn, 1e-6);
    CHECK_NEAR(show.total, 6.0 + kShortestTurn, 1e-6);
    CHECK(show.marks.size() == 2);   // the first never comes to its end
}

// A critical hit has its own look; with the switch on it is the one that plays, and the normal one waits.
CM_TEST(skill_timeline, a_critical_hit) {
    BookSkill s;
    s.sequence[0] = 1;
    s.damage = 2;
    s.parts = {look(moment::kHitTarget), look(moment::kHitCritical)};
    s.parts[1].model = 200;
    const cm::AnimSequenceData d = sequence({1000}, {{3, 500, 0}});
    TimelineOptions crit;
    crit.critical = true;
    const SkillTimeline plain = make_timeline(s, &d, {}, nullptr, {}), hard = make_timeline(s, &d, {}, nullptr, crit);
    const auto model = [](const SkillTimeline& t) { return t.items.size() == 1 ? t.parts[size_t(t.items[0].part)].model : 0u; };
    CHECK_EQ(model(plain), 100u);
    CHECK_EQ(model(hard), 200u);
    CHECK_EQ(hard.items[0].begin, plain.items[0].begin);
    CHECK(plain.two_hits && hard.two_hits);
    CHECK(judge_part(hard, hard.parts[1]).how == PartShown::Right);
    CHECK(judge_part(hard, hard.parts[0]).how == PartShown::Elsewhere);
    CHECK(judge_part(plain, plain.parts[1]).how == PartShown::Elsewhere);

    // No look of its own: the game's common one, as for a normal hit.
    s.parts.pop_back();
    const SkillTimeline common = make_timeline(s, &d, {}, nullptr, crit);
    CHECK_EQ(model(common), 52719u);
    CHECK(common.two_hits);
    // Both the same: no switch to show.
    s.parts[0].moment = moment::kHitTarget | moment::kHitCritical;
    CHECK(!make_timeline(s, &d, {}, nullptr, {}).two_hits);
    s.parts.clear();
    CHECK(!make_timeline(s, &d, {}, nullptr, {}).two_hits);
}

// One rule for how large an effect is: its own size, the dice, its limits and the body it is on.
CM_TEST(skill_book, how_large) {
    SkillPart p = look(moment::kCast);
    p.scale = 2, p.dice = {1, 3};
    CHECK_NEAR(effect_size(p).at(), 2.f, 1e-5f);
    CHECK_NEAR(effect_size(p).at(1.5f), 3.f, 1e-5f);
    CHECK_EQ(effect_size(p).text(), std::string("1 to 3"));
    p.largest = 1.2f;                      // it holds the effect's own size, and then the body's
    CHECK_NEAR(effect_size(p).at(1.5f), 1.44f, 1e-5f);
    CHECK_EQ(effect_size(p).text(), std::string("1 to 1.2"));
    p.same_size = true;
    CHECK_NEAR(effect_size(p).at(1.5f), 1.2f, 1e-5f);
    p = look(moment::kCast);
    p.kind = 10;                           // a streak is a part of what it sits on
    CHECK_NEAR(effect_size(p).at(1.5f), 1.f, 1e-5f);
    p = look(moment::kCast);
    CHECK_NEAR(part_size(p).at(1.5f), 1.5f, 1e-5f);
    p.place = place::kBone;                // and where it sits can say no as well
    CHECK_NEAR(part_size(p).at(1.5f), 1.f, 1e-5f);
    CHECK_EQ(effect_size(p).text(), std::string("1"));
    CHECK_EQ(size_by_distance(350), 1.f);
    CHECK_EQ(size_by_distance(10), 0.5f);
    CHECK_EQ(size_by_distance(9000), 2.f);
}

// The effect list and the export say the size the preview draws, and a group plays its first model.
CM_TEST(skill_book, the_effect_list_has_the_same_sizes) {
    Maker m;
    const uint32_t one = model_effect(m, 501, 601);
    const uint32_t picture = m.object(183, 200, 2);
    m.real(picture + 112, 260.f), m.real(picture + 116, 130.f), m.real(picture + 120, 40.f);
    const uint32_t shake = m.object(183, 160, 8);
    m.num(shake + 100, 900), m.real(shake + 104, 20.f), m.num(shake + 136, 300);
    const uint32_t bare = m.object(183, 272, 6);   // no size at all
    m.file(bare + 120, 503);
    m.real(bare + 128, 1.f);
    const cntc::PackSet set = m.set();
    const std::vector<EffectRow> rows = effect_rows(set, [](uint32_t f) { return f < 600 ? "MODL" : "AMSP"; });
    CHECK_EQ(rows.size(), size_t(4));
    const Effect e = read_effect(set, 0, *set.packs[0].object_at(one), [](uint32_t) { return "MODL"; });
    CHECK_NEAR(rows[0].size.at(), 2.f, 1e-5f);       // 2 x the middle of 0.5 and 1.5
    CHECK_EQ(size_text(rows[0]), std::string("1 to 3"));
    CHECK_EQ(rows[0].plays, 501u);
    CHECK_NEAR(e.size.at(), rows[0].size.at(), 0.f);
    CHECK_NEAR(e.speed, 0.5f, 1e-5f);
    CHECK_EQ(e.delay_ms, 250u);
    CHECK_EQ(size_text(rows[1]), std::string("260 x 130"));
    CHECK_EQ(size_text(rows[2]), std::string());
    CHECK_EQ(rows[2].shakes.size(), size_t(1));
    CHECK_EQ(rows[2].plays, 0u);
    CHECK(rows[0].shakes.empty());
    CHECK_EQ(size_text(rows[3]), std::string("1"));
}
