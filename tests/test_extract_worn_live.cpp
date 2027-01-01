/// @file
/// @brief How the armor that lives plays (castlemist/extract/worn_live.h): which clip of a piece runs at rest and in a
///        fight, when an effect starts and ends, and where a piece's own bones go on the body.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/worn_live.h"
#include "castlemist/native/gw2model.hpp"

#include <cmath>
#include <numbers>

using namespace castlemist::extract;
namespace gr = castlemist::granny;

namespace {

uint64_t name(const char* n) { return castlemist::model::tokenizeBoneName(n); }

gr::Anim clip(float seconds) {
    gr::Anim a;
    a.duration = seconds;
    return a;
}

/// Gloves with a rest of two seconds and a fight of 1 + 2 + 0.5.
WornMotion gloves() {
    WornMotion m;
    m.piece = "gloves";
    m.file = 7;
    m.bones = {"plate", "tip"};
    for (const float s : {2.0f, 1.0f, 2.0f, 0.5f}) m.clips.push_back(clip(s));
    m.tokens = {name("idle"), name("combat04"), name("combat08"), name("combat12")};
    return m;
}

WornEffect spark(uint8_t when) {
    WornEffect e;
    e.piece = "chest";
    e.file = 9;
    e.at = name("cog");
    e.clip = name("hitt");
    e.when = when;
    e.lengths = {1.0};
    e.tail = 0.5;
    return e;
}

std::shared_ptr<const WornLive> live(std::vector<WornMotion> motions, std::vector<WornEffect> effects = {}) {
    auto l = std::make_shared<WornLive>();
    l->motions = std::move(motions);
    l->effects = std::move(effects);
    return l;
}

/// A turn about Z that reaches @p degrees at the end of the clip.
gr::Track turning(const char* bone, float seconds, float degrees) {
    gr::Track t;
    t.name = bone;
    const float half = degrees * std::numbers::pi_v<float> / 360;
    t.ori.fmt = gr::F_K32fC32f;
    t.ori.dim = 4;
    t.ori.degree = 1;
    t.ori.knots = {0, seconds};
    t.ori.controls = {0, 0, 0, 1, 0, 0, std::sin(half), std::cos(half)};
    return t;
}

}  // namespace

CM_TEST(worn_live, the_parts_of_a_clip) {
    CHECK_EQ(name("combat04"), name("combat") | kClipStart);
    CHECK_EQ(name("combat08"), name("combat") | kClipLoop);
    CHECK_EQ(name("combat12"), name("combat") | kClipEnd);
    const std::vector<uint64_t> tokens = gloves().tokens;
    CHECK(clip_parts(tokens, name("combat")) == (std::vector<int>{1, 2, 3}));
    CHECK(clip_parts(tokens, name("idle")) == (std::vector<int>{0}));
    CHECK(clip_parts(tokens, name("spin")).empty());
    CHECK(clip_parts({name("combat")}, name("combat")) == (std::vector<int>{0}));
}

CM_TEST(worn_live, a_piece_opens_in_a_fight_and_closes_after) {
    WornPlay p;
    p.set(live({gloves()}));
    p.step(0, 0, 0, false);
    CHECK_EQ(p.motion(0).clip, 0);
    p.step(2.5, 2.5, 0, false);
    CHECK_EQ(p.motion(0).clip, 0);
    CHECK_NEAR(p.motion(0).time, 0.5, 1e-5);
    p.step(0.1, 0.1, 0, true);
    CHECK_EQ(p.motion(0).clip, 1);
    CHECK_NEAR(p.motion(0).time, 0, 1e-5);
    p.step(4.5, 4.5, 0, true);   // the start took 1 of them, one round 2
    CHECK_EQ(p.motion(0).clip, 2);
    CHECK_NEAR(p.motion(0).time, 1.5, 1e-5);
    p.step(0.1, 0.1, 0, false);
    CHECK_EQ(p.motion(0).clip, 3);
    p.step(0.6, 0.6, 0, false);
    CHECK_EQ(p.motion(0).clip, 0);
    CHECK_NEAR(p.motion(0).time, 0.1, 1e-5);
    CHECK(p.moving());
}

CM_TEST(worn_live, a_piece_stands_while_the_body_is_held) {
    WornPlay p;
    p.set(live({gloves()}, {spark(0)}));
    p.step(0.4, 0.4, 0, false);
    const float at = p.motion(0).time;
    p.step(0.3, 0, 0, false);
    CHECK_NEAR(p.motion(0).time, at, 1e-6);
    CHECK_NEAR(p.effect(0).age, 0.3, 1e-9);   // its first step started it
    p.step(0, 0, 0, true);   // the switch works all the same
    p.step(1.5, 0, 0, true);
    p.step(1.5, 0, 0, true);
    CHECK_EQ(p.motion(0).clip, 2);
    CHECK_NEAR(p.motion(0).time, 0.5, 1e-5);   // open, and still again
    p.step(0, 0, 0, false);
    p.step(0.6, 0, 0, false);
    CHECK_EQ(p.motion(0).clip, 0);
}

CM_TEST(worn_live, a_piece_goes_along_with_a_clip_of_the_body_of_the_same_name) {
    WornMotion m = gloves();
    m.tokens.push_back(name("jump"));
    m.clips.push_back(clip(3));
    WornPlay p;
    p.set(live({m}));
    p.step(1, 1, name("walk"), false);
    CHECK_EQ(p.motion(0).clip, 0);
    p.step(1, 1, name("jump"), false);
    CHECK_EQ(p.motion(0).clip, 4);
    CHECK_NEAR(p.motion(0).time, 0, 1e-6);
    p.step(1, 1, name("jump"), false);
    CHECK_NEAR(p.motion(0).time, 1, 1e-6);
}

CM_TEST(worn_live, effects_of_a_fight_and_of_a_rest) {
    WornPlay p;
    p.set(live({}, {spark(0), spark(1), spark(2), spark(1 | 4)}));
    p.step(0, 0, 0, false);
    CHECK(p.effect(0).on);
    CHECK_FALSE(p.effect(1).on);
    CHECK(p.effect(2).on);
    CHECK_FALSE(p.effect(3).on);
    p.step(1, 1, 0, true);
    CHECK(p.effect(0).on);
    CHECK_NEAR(p.effect(0).stop, -1, 1e-9);
    CHECK(p.effect(1).on);
    CHECK(p.effect(2).on);   // dying out
    CHECK_NEAR(p.effect(2).stop, 1, 1e-9);
    CHECK(p.effect(3).on);
    p.step(1.6, 1.6, 0, true);   // past what plays once, and past the last of the one told to stop
    CHECK(p.effect(1).on);
    CHECK_FALSE(p.effect(2).on);
    CHECK_FALSE(p.effect(3).on);
    p.step(1, 1, 0, false);
    p.step(1, 1, 0, true);   // into the next fight: once more
    CHECK(p.effect(3).on);
}

CM_TEST(worn_live, a_character_built_anew_keeps_what_plays) {
    WornPlay p;
    p.set(live({gloves()}, {spark(0)}));
    p.step(0, 0, 0, true);
    p.step(1.5, 1.5, 0, true);
    const uint64_t id = p.effect(0).id;
    WornMotion helm = gloves();
    helm.file = 8;
    p.set(live({helm, gloves()}, {spark(1), spark(0)}));
    p.step(0, 0, 0, true);
    CHECK_EQ(p.motion(0).clip, 1);   // new: it opens now
    CHECK_EQ(p.motion(1).clip, 2);
    CHECK_NEAR(p.motion(1).time, 0.5, 1e-5);
    CHECK_EQ(p.effect(1).id, id);
    CHECK_NEAR(p.effect(1).age, 1.5, 1e-9);
}

CM_TEST(worn_live, what_a_fight_changes) {
    WornMotion halo = gloves();
    halo.tokens = {name("idle")};
    halo.clips.resize(1);
    CHECK_FALSE(live({gloves()})->fights());   // the clips are there, and all the same
    WornMotion open = gloves();
    open.clips[1].tracks.push_back(turning("plate", 1, 90));
    CHECK(live({open})->fights());
    CHECK_FALSE(live({halo}, {spark(0)})->fights());
    CHECK(live({halo}, {spark(2)})->fights());
    WornLive l;
    CHECK(l.empty());
    l.glows.push_back({"chest", {1, 1, 1, 0}, {1, 1, 1, 0}, {}});
    CHECK_FALSE(l.empty());
    CHECK_FALSE(l.fights());
    l.glows[0].fight[0] = 2;
    CHECK(l.fights());
}

CM_TEST(worn_live, own_bones_move_on_the_posed_body) {
    // hand -> plate -> tip, each one along X. Only the plate has a track.
    const float one[3] = {1, 0, 0}, flat[4] = {0, 0, 0, 1};
    const std::vector<gr::PoseBone> rig{{"hand", -1, nullptr, flat, nullptr, nullptr}, {"plate", 0, one, flat, nullptr, nullptr}, {"tip", 1, one, flat, nullptr, nullptr}};
    WornMotion m = gloves();
    m.clips[0].tracks.push_back(turning("plate", 2, 90));
    const auto l = live({m}, {spark(0)});
    WornPlay p;
    p.set(l);
    const WornPoser poser(*l, rig);
    CHECK(poser.any());
    CHECK_EQ(poser.bone_of(0), -1);
    p.step(0, 0, 0, false);
    p.step(1.999999, 1.999999, 0, false);
    std::vector<gr::PoseXform> pose(3);
    pose[0].pos[1] = 10;   // the body lifted its hand
    poser.apply(p, rig, pose);
    CHECK_NEAR(pose[1].pos[0], 1, 1e-4);
    CHECK_NEAR(pose[1].pos[1], 10, 1e-4);
    CHECK_NEAR(pose[2].pos[0], 1, 1e-3);   // turned a quarter: the tip is above the plate
    CHECK_NEAR(pose[2].pos[1], 11, 1e-3);
    CHECK_NEAR(pose[0].pos[1], 10, 1e-6);
}

CM_TEST(worn_live, the_bone_an_effect_hangs_on) {
    const std::vector<std::string> names{"Human:Root", "Human:Aura", "Human:Wrist_L"};
    CHECK_EQ(effect_bone(names, name("aura")), 1);
    CHECK_EQ(effect_bone(names, name("eyel")), -1);
    CHECK_EQ(effect_bone(names, 0), -1);
}

CM_TEST(worn_live, an_emote_and_steps_are_read_when_they_are_needed) {
    int emotes = 0, steps = 0;
    auto of_emote = std::make_shared<WornLive>(), of_steps = std::make_shared<WornLive>();
    of_emote->effects.resize(2);
    of_steps->effects.resize(1);
    of_steps->prints = std::make_shared<WornPrints>();
    auto more = std::make_shared<WornMore>();
    more->emote = [&](uint64_t clip) { return ++emotes, clip == 7 ? of_emote : nullptr; };
    more->steps = [&] { return ++steps, of_steps; };
    auto worn = std::make_shared<WornLive>();
    worn->effects.resize(1);
    worn->more = more;

    WornBeside beside;
    CHECK_FALSE(beside.follow(more, 0, false));
    CHECK_FALSE(beside.follow(more, 5, false));
    CHECK(beside.with(worn) == worn);
    CHECK_EQ(emotes, 1);
    CHECK_FALSE(beside.follow(more, 5, false));   // asked once
    CHECK_EQ(emotes, 1);
    CHECK_EQ(steps, 0);
    CHECK(beside.follow(more, 7 | kClipStart, false));   // one part of it is it
    CHECK_FALSE(beside.follow(more, 7 | kClipLoop, false));
    CHECK_EQ(beside.with(worn)->effects.size(), size_t(3));
    CHECK(beside.follow(more, 5, true));
    CHECK_FALSE(beside.follow(more, 5, true));
    CHECK_EQ(steps, 1);
    const auto all = beside.with(worn);
    CHECK_EQ(all->effects.size(), size_t(4));   // the emote's end by themselves
    CHECK(all->prints == of_steps->prints);
    CHECK_EQ(worn->effects.size(), size_t(1));
    CHECK(beside.follow(nullptr, 5, true));   // another character
    CHECK(beside.with(worn) == worn);
}
