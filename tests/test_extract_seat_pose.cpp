/// @file
/// @brief The seat rule (castlemist/extract/seat_pose.h) and which clip a rider plays
///        (castlemist/extract/rider_scene.h), on made-up poses.

#include "test_framework.h"

#include "castlemist/extract/rider_scene.h"
#include "castlemist/native/gw2model.hpp"

#include <cmath>

using namespace castlemist::extract;
namespace gr = castlemist::granny;

namespace {

uint64_t token(const char* name) { return castlemist::model::tokenizeBoneName(name); }

gr::PoseXform at(float x, float y, float z, float size = 1.0f, float turn_z = 0.0f) {
    gr::PoseXform p;
    const float a = turn_z * 3.14159265f / 180.0f, c = std::cos(a) * size, s = std::sin(a) * size;
    const float lin[9] = {c, -s, 0, s, c, 0, 0, 0, size};
    std::copy(lin, lin + 9, p.lin);
    p.pos[0] = x;
    p.pos[1] = y;
    p.pos[2] = z;
    return p;
}
void check_at(const gr::PoseXform& p, float x, float y, float z) {
    CHECK_NEAR(p.pos[0], x, 1e-3);
    CHECK_NEAR(p.pos[1], y, 1e-3);
    CHECK_NEAR(p.pos[2], z, 1e-3);
}

}  // namespace

CM_TEST(extract_seat_pose, a_bone_is_found_after_its_prefix_and_without_case) {
    const std::vector<std::string> names{"bone:root", "bone:Spine02", "actionpoint:MountA", "actionpoint1:mountb"};
    CHECK_EQ(seat_bone(names, token("mounta")), 2);
    CHECK_EQ(seat_bone(names, token("MountB")), 3);
    CHECK_EQ(seat_bone(names, token("mountc")), -1);
    CHECK_EQ(seat_bone(names, 0), -1);
}

CM_TEST(extract_seat_pose, the_rider_keeps_their_size) {
    // The raptor's seat at idle: its bone is 0.76 of the ones around it.
    const gr::PoseXform host = at(-1.3f, -17.3f, -89.7f, 0.76f);
    const gr::PoseXform p = seat_pose({}, &host, nullptr);
    check_at(p, -1.3f, -17.3f, -89.7f);
    for (int i = 0; i < 9; ++i) CHECK_NEAR(p.lin[i], i % 4 ? 0.0f : 1.0f, 1e-5);
}

CM_TEST(extract_seat_pose, the_seats_turn_comes_along) {
    const gr::PoseXform host = at(10, 0, 0, 2.0f, 90.0f);
    SeatPose s;
    s.offset[0] = -5;   // stored the other way round
    const gr::PoseXform p = seat_pose(s, &host, nullptr);
    check_at(p, 10, 5, 0);
    CHECK_NEAR(p.lin[3], 1.0f, 1e-5);
}

CM_TEST(extract_seat_pose, offsets_and_turns_of_the_seat_and_the_body_add_up) {
    const gr::PoseXform host = at(0, 0, -50);
    SeatPose s;
    s.offset[1] = 3;
    s.offset[2] = 2;
    s.body_offset[1] = 1;
    s.body_offset[2] = 4;
    s.turn[2] = 170;
    s.body_turn[2] = 10;
    const gr::PoseXform p = seat_pose(s, &host, nullptr);
    check_at(p, 0, -4, -44);
    CHECK_NEAR(p.lin[0], -1.0f, 1e-5);
    CHECK_NEAR(p.lin[4], -1.0f, 1e-5);
    CHECK_NEAR(p.lin[8], 1.0f, 1e-5);
}

CM_TEST(extract_seat_pose, the_riders_bone_is_laid_on_the_seat) {
    const gr::PoseXform host = at(1, 2, 3, 1.0f, 30.0f), rider = at(4, 5, 6, 0.5f, -70.0f);
    const gr::PoseXform p = seat_pose({}, &host, &rider);
    check_at(then(p, without_size(rider)), 1, 2, 3);
    const gr::PoseXform whole = then(p, without_size(rider)), seat = without_size(host);
    for (int i = 0; i < 9; ++i) CHECK_NEAR(whole.lin[i], seat.lin[i], 1e-5);
}

CM_TEST(extract_seat_pose, a_flat_or_broken_bone_still_gives_a_turn) {
    gr::PoseXform flat = at(1, 2, 3, 1.0f, 40.0f);
    for (int r = 0; r < 3; ++r) flat.lin[r * 3 + 2] = 0;
    const gr::PoseXform p = without_size(flat), want = at(1, 2, 3, 1.0f, 40.0f);
    for (int i = 0; i < 9; ++i) CHECK_NEAR(p.lin[i], want.lin[i], 1e-5);
    gr::PoseXform none;
    for (float& v : none.lin) v = 0;
    CHECK_NEAR(without_size(none).lin[0], 1.0f, 1e-6);
}

CM_TEST(extract_seat_pose, a_rider_plays_the_clip_of_the_same_name) {
    RiderScene scene;
    auto body = std::make_shared<ModelPreview>();
    for (const float seconds : {2.0f, 1.0f, 3.0f}) {
        body->animClips.emplace_back();
        body->animClips.back().duration = seconds;
    }
    scene.body = body;
    scene.clip_names = {token("ummidle"), token("ummrun   f"), token("boatsit")};
    scene.rest = 0;
    RiderPlay play;
    RiderPlay::At a = play.step(scene, {}, 0, -1, 0.0f, 0.0f, false);
    CHECK_EQ(a.clip, 0);   // the mount plays nothing: the idle's first pose
    CHECK(!a.missing);
    a = play.step(scene, {}, token("ummrun   f"), 4, 0.6f, 1.0f, true);
    CHECK_EQ(a.clip, 1);
    CHECK_NEAR(a.time, 0.6f, 1e-6);
    a = play.step(scene, {}, token("ummjump"), 5, 0.1f, 1.0f, true);
    CHECK(a.missing);   // held where it was
    CHECK_EQ(a.clip, 1);
    CHECK_NEAR(a.time, 0.6f, 1e-6);
    a = play.step(scene, {}, token("ummrun   f"), 4, 1.4f, 2.0f, true);
    CHECK_NEAR(a.time, 1.0f, 1e-6);   // shorter than the mount's: it waits at its end
}

CM_TEST(extract_seat_pose, a_seats_own_clip_runs_on_over_the_mounts_loop) {
    RiderScene scene;
    auto body = std::make_shared<ModelPreview>();
    body->animClips.emplace_back();
    body->animClips.back().duration = 3.0f;
    scene.body = body;
    scene.clip_names = {token("boatsit")};
    RiderPlace place;
    place.own_clip = 0;
    RiderPlay play;
    CHECK_NEAR(play.step(scene, place, token("ummidle"), 0, 0.5f, 1.0f, true).time, 0.5f, 1e-5);
    CHECK_NEAR(play.step(scene, place, token("ummidle"), 0, 0.9f, 1.0f, true).time, 0.9f, 1e-5);
    CHECK_NEAR(play.step(scene, place, token("ummidle"), 0, 0.2f, 1.0f, true).time, 1.2f, 1e-5);
    CHECK_NEAR(play.step(scene, place, token("ummrun   f"), 1, 0.0f, 0.5f, true).time, 1.2f, 1e-5);   // another clip
    CHECK_NEAR(play.step(scene, place, token("ummrun   f"), 1, 0.4f, 0.5f, false).time, 1.6f, 1e-5);
    CHECK_NEAR(play.step(scene, place, token("ummrun   f"), 1, 0.1f, 0.5f, false).time, 1.3f, 1e-5);   // the user went back
}

// The springer's file lists `ummidle`; inside, that clip has another name.
CM_TEST(extract_seat_pose, a_mounts_clip_goes_by_its_listed_name) {
    namespace cm = castlemist::model;
    castlemist::extract::RiderScene scene;
    const uint64_t idle = cm::tokenizeBoneName("ummidle"), other = cm::tokenizeBoneName("other");
    scene.host_names = {{other, idle}, {other, cm::tokenizeBoneName("ummjump")}};
    CHECK_EQ(castlemist::extract::host_clip_name(scene, "other", 0), idle);
    CHECK_EQ(castlemist::extract::host_clip_name(scene, "other", 1), cm::tokenizeBoneName("ummjump"));
    CHECK_EQ(castlemist::extract::host_clip_name(scene, "other"), idle);   // from a mix: the first of that name
    CHECK_EQ(castlemist::extract::host_clip_name(scene, "ummrun"), cm::tokenizeBoneName("ummrun"));
}
