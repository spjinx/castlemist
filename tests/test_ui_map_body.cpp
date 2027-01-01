/// @file
/// @brief Who walks in the Map window: how the choice is kept, the menu's lines, and the walks of a run without a window.

#include "test_framework.h"

#include "detail/map_window.h"
#include "detail/map_window_body.h"
#include "detail/map_window_feet.h"
#include "detail/map_window_steps.h"
#include "detail/map_window_travel.h"
#include "detail/ride_picks.h"

#include "castlemist/extract/character_sound.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/ground_kinds.h"

#include <algorithm>

using namespace castlemist::ui;

CM_TEST(ui_map_body, a_choice_comes_back_as_it_was_kept) {
    WalkWho none, plain, look;
    none.kind = WalkWho::Kind::Nobody;
    plain.race = 4, plain.sex = 1;
    look.kind = WalkWho::Kind::Look;
    look.look = "3fa";
    for (const WalkWho& who : {none, plain, look}) {
        const auto back = walk_who_from(walk_who_text(who));
        CHECK(back.has_value());
        CHECK(*back == who);
    }
    // Anything else is no choice: the first run, or a value somebody wrote by hand.
    for (const wchar_t* text : {L"", L"plain", L"plain 5 0", L"plain 2 2", L"plain 2 0 ", L"look ", L"look ../x", L"nobody"}) CHECK(!walk_who_from(text));
    CHECK(walk_who_label(none) == L"No body");
    CHECK(walk_who_label(plain).find(L"female") != std::wstring::npos);
}

CM_TEST(ui_map_body, the_menu_has_nobody_the_looks_and_ten_plain_characters) {
    WalkWho now;
    now.kind = WalkWho::Kind::Look;
    now.look = "b";
    const std::vector<WhoChoice> all = who_choices(now, {{"a", L"First"}, {"b", L"Salt & Sand"}});
    CHECK_EQ(all.size(), size_t{13});
    CHECK(all[0].who.kind == WalkWho::Kind::Nobody);
    CHECK_EQ(std::ranges::count_if(all, [](const WhoChoice& c) { return c.on; }), std::ptrdiff_t{1});
    CHECK(all[2].on && all[2].text == L"Salt & Sand");
    CHECK(all[1].group && !all[2].group && all[3].group);
    // Without a saved look a line says so, and it can't be picked.
    const std::vector<WhoChoice> bare = who_choices({}, {});
    CHECK_EQ(bare.size(), size_t{12});
    CHECK(!bare[1].can);
    CHECK(std::ranges::any_of(bare, [](const WhoChoice& c) { return c.on && c.can; }));
}

CM_TEST(ui_map_body, a_picked_skin_comes_back_as_it_was_kept) {
    RidePick p;
    p.skin = 27, p.file = 1749836, p.bone = 0x8FFFFFFFFFFFFFF1ull, p.clip = 12;
    p.dyes[0] = {443, 1}, p.dyes[3] = {7, 0};
    const auto back = ride_pick_from(ride_pick_text(p));
    CHECK(back && *back == p);
    CHECK(p.dyed() && !RidePick{}.dyed());
    for (const wchar_t* text : {L"", L"skin", L"skin 1 2 3 4", L"skin 1 0 0 0 0 0 0 0 0 0 0 0", L"skin 1 2 0 0 0 0 0 0 0 0 0 0 9", L"skin 1 -2 0 0 0 0 0 0 0 0 0 0",
                                L"look 1 2 0 0 0 0 0 0 0 0 0 0", L"skin 1 2 0 0 0 0 0 0 0 0 0 x"})
        CHECK(!ride_pick_from(text));
}

CM_TEST(ui_map_body, each_mount_and_the_glider_have_a_place_for_a_skin) {
    using K = castlemist::ui::shell::MountKind;
    std::vector<size_t> places;
    for (size_t k = 0; k < castlemist::ui::shell::kMountKinds; ++k)
        if (const auto place = ride_pick_place(static_cast<K>(k))) places.push_back(*place);
    std::ranges::sort(places);
    CHECK_EQ(places.size(), kRidePicks);
    for (size_t i = 0; i < places.size(); ++i) CHECK_EQ(places[i], i);   // each once
    // The two lists have the last mounts in another order.
    CHECK_EQ(*ride_pick_place(K::Warclaw), static_cast<size_t>(castlemist::world::Ride::Warclaw));
    CHECK_EQ(*ride_pick_place(K::Skyscale), static_cast<size_t>(castlemist::world::Ride::Skyscale));
    CHECK_EQ(*ride_pick_place(K::Glider), kGliderPick);
    CHECK(!ride_pick_place(K::JadeBot) && !ride_pick_place(K::Other));
}

CM_TEST(ui_map_body, the_last_skin_of_each_mount_is_the_one_to_ride) {
    ride_picks_of_this_run();   // nothing of the user's is read or written
    RidePick a, b;
    a.file = 100, b.file = 200;
    CHECK(!ride_pick(1));
    const uint64_t before = ride_picks_version();
    keep_ride_pick(1, a);
    keep_ride_pick(2, b);
    CHECK_EQ(ride_picks_version(), before + 2);
    CHECK(ride_pick(1) == a && ride_pick(2) == b && !ride_pick(3));
    keep_ride_pick(1, a);   // the same again
    CHECK_EQ(ride_picks_version(), before + 2);
    a.dyes[0].color = 9;
    keep_ride_pick(1, a);
    CHECK(ride_picks_version() != before + 2 && ride_pick(1)->dyes[0].color == 9);
    keep_ride_pick(1, {});   // no model: no pick
    keep_ride_pick(kRidePicks, a);
    CHECK(ride_pick(1) == a && !ride_pick(kRidePicks));
}

CM_TEST(ui_map_body, the_kind_of_ground_says_what_a_step_leaves) {
    using castlemist::extract::StepGround;
    CHECK(dust_ground("sand") == StepGround::Sand);
    CHECK(dust_ground("snow") == StepGround::Snow);
    CHECK(dust_ground("grass") == StepGround::Grass);
    // They sound like dirt or grass, but the game has no dust and no print for them.
    for (const char* code : {"rock", "stone", "weeds", "leaves", "woodsolid", "branded", "none", ""}) CHECK(dust_ground(code) == StepGround::Other);
    // In water: a splash up to about a third of the body, deeper it wades.
    CHECK(wet_ground(StepGround::Sand, -3, 70) == StepGround::Sand);
    CHECK(wet_ground(StepGround::Sand, 1, 70) == StepGround::Water);
    CHECK(wet_ground(StepGround::Sand, 24, 70) == StepGround::Water);
    CHECK(wet_ground(StepGround::Sand, 25, 70) == StepGround::Wading);
    CHECK(wet_ground(StepGround::Other, 25, 40) == StepGround::Wading);
}

namespace {

namespace ex = castlemist::extract;
namespace gr = castlemist::granny;

/// Two legs of 40 that bend forward: ahead is -y, up is -z, left is +x.
struct TwoLegs {
    static constexpr float kAnkle = 3.5f;
    ex::FootPose feet;
    ex::FootPose::Pose rest{8};
    TwoLegs() {
        const float at[8][3] = {{0, 0, 0}, {0, 0, -44}, {5, 0, -42}, {5, -2, -23}, {5, 2, -kAnkle}, {-5, 0, -42}, {-5, -2, -23}, {-5, 2, -kAnkle}};
        for (size_t i = 0; i < 8; ++i) std::copy(at[i], at[i] + 3, rest[i].pos);
        for (const size_t knee : {3, 6}) {
            const float lin[9] = {0, 0, -1, 0, 1, 0, 1, 0, 0};
            std::copy(lin, lin + 9, rest[knee].lin);
        }
        std::vector<uint64_t> joints;
        for (const char* n : {"root", "pelvis", "hipl", "kneel", "anklel", "hipr", "kneer", "ankler"}) joints.push_back(castlemist::model::tokenizeBoneName(n));
        ex::RigProps props;
        props.found = props.foot_ik = true;
        feet.set_rig(props, nullptr, joints, {-1, 0, 1, 2, 3, 1, 5, 6}, rest);
    }
    /// The pose with its feet on @p hulls, and the two ankles on the map.
    ex::FootPose::Pose stand(const gr::PoseXform& at, const castlemist::world::CollisionIndex& hulls, float ankle[2][3]) {
        feet.advance(rest, ground_on_map(at, hulls), 0, true);
        ex::FootPose::Pose p = rest;
        feet.apply(p);
        for (const int s : {0, 1}) {
            gr::detail::poseM3Vec(at.lin, p[s ? 7 : 4].pos, ankle[s]);
            for (int k = 0; k < 3; ++k) ankle[s][k] += at.pos[k];
        }
        return p;
    }
};

/// A body at a place of the map, that looks to @p degrees (0 = east).
gr::PoseXform placed_at(float x, float y, float up, float degrees) {
    gr::PoseXform at;
    const float a = (degrees + 90) * 0.01745329f, lin[9] = {std::cos(a), -std::sin(a), 0, std::sin(a), std::cos(a), 0, 0, 0, 1};
    std::copy(lin, lin + 9, at.lin);
    at.pos[0] = x, at.pos[1] = y, at.pos[2] = -up;
    return at;
}
/// A floor from (x0, y0) to (x1, y1), as high as @p up says at each corner.
template <class Up>
void floor_of(std::vector<float>& out, float x0, float y0, float x1, float y1, Up&& up) {
    const float c[6][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y0}, {x1, y1}, {x0, y1}};
    for (const auto& p : c) out.insert(out.end(), {p[0], p[1], -up(p[0], p[1])});
}

} // namespace

CM_TEST(ui_map_body, both_feet_stand_on_a_hill) {
    // It climbs one in two to the east; far from the map's middle, as real places are.
    const auto hill = [](float x, float) { return (x - 9000) * 0.5f; };
    std::vector<float> tris;
    floor_of(tris, 8000, -8000, 10000, -6000, hill);
    const auto hulls = castlemist::world::CollisionIndex::from_triangles(tris, {});
    for (const float looks : {0.0f, 90.0f, 180.0f, 250.0f}) {
        TwoLegs b;
        float ankle[2][3];
        const auto pose = b.stand(placed_at(9100, -7000, hill(9100, 0), looks), hulls, ankle);
        CHECK_EQ(b.feet.legs(), size_t(2));
        for (const auto& a : ankle) CHECK_NEAR(-a[2] - hill(a[0], a[1]), TwoLegs::kAnkle, 0.6f);
        // The soles lie on it: the foot's own up axis is the hill's, which has fewer than 35 degrees.
        const auto at = placed_at(0, 0, 0, looks);
        for (const int foot : {4, 7}) {
            const float own[3] = {-pose[static_cast<size_t>(foot)].lin[2], -pose[static_cast<size_t>(foot)].lin[5], -pose[static_cast<size_t>(foot)].lin[8]};
            float up[3];
            gr::detail::poseM3Vec(at.lin, own, up);
            CHECK_NEAR(up[0], -0.4472f, 0.02f);
            CHECK_NEAR(up[2], -0.8944f, 0.02f);
        }
    }
}

CM_TEST(ui_map_body, each_foot_stands_on_its_own_stair) {
    // Stairs of 8 that go up to the north, 12 deep, and a roof over them that is none of the feet's business.
    std::vector<float> tris;
    for (int i = -4; i < 5; ++i) floor_of(tris, -100, static_cast<float>(i) * 12, 100, static_cast<float>(i + 1) * 12, [i](float, float) { return 8.0f * static_cast<float>(i); });
    floor_of(tris, -100, -100, 100, 100, [](float, float) { return 150.0f; });
    const auto hulls = castlemist::world::CollisionIndex::from_triangles(tris, {});
    // It looks along the stairs, with a foot on each of two.
    TwoLegs b;
    float ankle[2][3];
    b.stand(placed_at(0, 12, 8, 0), hulls, ankle);
    const float high = std::max(-ankle[0][2], -ankle[1][2]), low = std::min(-ankle[0][2], -ankle[1][2]);
    CHECK_NEAR(high, 8 + TwoLegs::kAnkle, 0.6f);
    CHECK_NEAR(low, 0 + TwoLegs::kAnkle, 0.6f);
    CHECK_NEAR(b.feet.hips(), -8, 0.01f);   // the hips go down for the lower foot
    // On one stair nothing bends.
    TwoLegs flat;
    const auto pose = flat.stand(placed_at(0, 6, 0, 90), hulls, ankle);
    for (size_t i = 0; i < pose.size(); ++i) CHECK_NEAR(pose[i].pos[2], flat.rest[i].pos[2], 0.2f);
    // Nothing below: the legs are as the clip has them.
    TwoLegs off;
    off.stand(placed_at(5000, 5000, 0, 0), hulls, ankle);
    CHECK(!off.feet.active());
}

CM_TEST(ui_map_body, the_camera_keeps_its_distance) {
    using castlemist::world::FollowCamera;
    FollowCamera first(nullptr), next(nullptr);
    first.wheel(-2);
    const auto kept = mapwin_camera_from_pref(mapwin_camera_pref(first.wanted()));
    CHECK(kept.has_value());
    next.set_distance(*kept);
    CHECK_NEAR(next.wanted(), first.wanted(), 0.51f);
    CHECK(!next.first_person());
    first.set_distance(0);   // the walker's own eyes
    next.set_distance(*mapwin_camera_from_pref(mapwin_camera_pref(first.wanted())));
    CHECK(first.first_person() && next.first_person());
    CHECK(!mapwin_camera_from_pref(std::nullopt) && !mapwin_camera_from_pref(0) && !mapwin_camera_from_pref(4000000000u));
}

CM_TEST(ui_map_body, the_steps_of_a_walk_are_read) {
    const std::vector<WalkStep> s = walk_steps("wj:0.5 -:1 ride:5 go:10,-20,-300 look:-20 shot ride:99 zz:1 w go:1,2 bench:30");
    CHECK_EQ(s.size(), size_t{7});
    CHECK(s[0].kind == WalkStep::Keys && s[0].keys[MW_FWD] && s[0].moves[MW_JUMP] && !s[0].keys[MW_BACK]);
    CHECK_NEAR(s[0].v[0], 0.5f, 1e-6f);
    CHECK(std::ranges::none_of(s[1].keys, [](bool k) { return k; }));
    CHECK(s[2].kind == WalkStep::Ride && s[2].v[0] == 5);
    CHECK(s[3].kind == WalkStep::Go && s[3].v[1] == -20 && s[3].v[2] == -300);
    CHECK(s[5].kind == WalkStep::Shot);
    CHECK(walk_steps("").empty());
    const std::vector<WalkStep> skin = walk_steps("skin:1,1749836,5 skin:0,958811 skin:3 skin:40,2");
    CHECK_EQ(skin.size(), size_t{2});
    CHECK(skin[0].kind == WalkStep::Skin && skin[0].v[1] == 1749836 && skin[0].v[2] == 5 && skin[1].v[2] == 0);
}

CM_TEST(ui_map_body, the_keys_line_tells_of_the_wheel_only_with_a_body) {
    using castlemist::world::Ride;
    CHECK(travel_keys_line(Ride::Foot).find(L"wheel") == std::wstring::npos);
    CHECK(travel_keys_line(Ride::Griffon, true).find(L"wheel") != std::wstring::npos);
}

CM_TEST(ui_map_body, every_kind_of_ground_has_a_step_the_game_has_too) {
    for (const auto& kind : castlemist::world::known_ground_kinds()) {
        const std::string word = step_word(kind.code);
        CHECK(std::ranges::any_of(castlemist::extract::character_grounds(), [&](const auto& g) { return word == g.first; }));
    }
    CHECK_EQ(std::string(step_word("grass")), std::string("grs"));
    CHECK_EQ(std::string(step_word("something new")), std::string("drt"));
}
