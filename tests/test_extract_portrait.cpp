/// @file
/// @brief The camera of a model's portrait (castlemist/extract/portrait_camera.h) on made-up rigs.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/portrait_camera.h"

#include <cmath>
#include <string>
#include <vector>

namespace {

namespace ex = castlemist::extract;
using castlemist::granny::PoseXform;

PoseXform at(float x, float y, float z) {
    PoseXform p{};
    p.pos[0] = x;
    p.pos[1] = y;
    p.pos[2] = z;
    return p;
}

float dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

/// Where a point falls in the square picture: -1..1 from left to right and from bottom to top.
struct Spot { float x, y; };
Spot seen(const ex::PortraitCamera& c, const float p[3]) {
    const float d[3] = {p[0] - c.eye[0], p[1] - c.eye[1], p[2] - c.eye[2]};
    const float away = dot(d, c.look) * ex::portrait_half_tan();
    return {dot(d, c.right) / away, dot(d, c.up) / away};
}

void check_axes(const ex::PortraitCamera& c) {
    CHECK_NEAR(dot(c.right, c.right), 1.0f, 1e-5f);
    CHECK_NEAR(dot(c.up, c.up), 1.0f, 1e-5f);
    CHECK_NEAR(dot(c.look, c.look), 1.0f, 1e-5f);
    CHECK_NEAR(dot(c.right, c.up), 0.0f, 1e-5f);
    CHECK_NEAR(dot(c.right, c.look), 0.0f, 1e-5f);
    CHECK_NEAR(dot(c.up, c.look), 0.0f, 1e-5f);
    CHECK(c.up[2] < 0);   // up is -Z
    CHECK_NEAR(c.right[2], 0.0f, 1e-6f);   // level
}

} // namespace

CM_TEST(portrait, lens_is_28_and_a_half_degrees_from_corner_to_corner) {
    const float h = ex::portrait_half_tan();
    CHECK_NEAR(2 * std::atan(std::hypot(h, h)) * 57.29578f, 28.5f, 1e-2f);
    CHECK_NEAR(2 * std::atan(h) * 57.29578f, 20.4f, 0.05f);
}

CM_TEST(portrait, points_are_found_by_their_names) {
    const auto both = ex::portrait_bones(std::vector<std::string>{"root", "PortraitAimR", "PortraitCamR", "Head", "PortraitCamL", "PortraitAimL"});
    CHECK_EQ(both.head, 3);
    CHECK(both.spots == (std::vector<ex::PortraitSpot>{{4, 5, 'L', 0}, {2, 1, 'R', 0}}));
    CHECK_EQ(both.count(), 2);

    // One without a letter counts only when its set has no other.
    const auto plain = ex::portrait_bones(std::vector<std::string>{"portraitcam", "portraitaim"});
    CHECK(plain.spots == (std::vector<ex::PortraitSpot>{{0, 1, 0, 0}}));
    CHECK_EQ(plain.count(), 1);
    const auto mixed = ex::portrait_bones(std::vector<std::string>{"PortraitCam", "PortraitAim", "PortraitCamL", "PortraitAimL"});
    CHECK(mixed.spots == (std::vector<ex::PortraitSpot>{{2, 3, 'L', 0}}));

    // Files with several looks number the sets, the letter first or last.
    const auto sets = ex::portrait_bones(std::vector<std::string>{"PortraitCamR02", "PortraitAimR02", "PortraitCam01L", "PortraitAim01L",
                                                                  "PortraitCamR01", "PortraitAimR01", "PortraitCamL", "PortraitAimL"});
    CHECK(sets.spots == (std::vector<ex::PortraitSpot>{{6, 7, 'L', 0}, {2, 3, 'L', 1}, {4, 5, 'R', 1}, {0, 1, 'R', 2}}));
}

// As the files have them, and as in a scene of two bodies.
CM_TEST(portrait, what_stands_before_a_name_does_not_count) {
    const auto b = ex::portrait_bones(std::vector<std::string>{"Head", "bone:Head", "actionpoint:PortraitAimL", "actionpoint:PortraitCamL", "actionpoint:HeadGear"});
    CHECK_EQ(b.head, 1);
    CHECK(b.spots == (std::vector<ex::PortraitSpot>{{3, 2, 'L', 0}}));
    const auto two = ex::portrait_bones(std::vector<std::string>{"A:bone:Head", "A:actionpoint:PortraitCamR", "A:actionpoint:PortraitAimR", "B:bone:Head",
                                                                 "B:actionpoint:PortraitCamR", "B:actionpoint:PortraitAimR"});
    CHECK_EQ(two.head, 0);
    CHECK(two.spots == (std::vector<ex::PortraitSpot>{{1, 2, 'R', 0}}));
}

CM_TEST(portrait, half_a_pair_or_another_name_is_no_portrait) {
    const auto none = ex::portrait_bones(std::vector<std::string>{"PortraitCamL", "PortraitAimR", "PortraitCamera", "bone:HeadTop", "bone:AHead"});
    CHECK(none.spots.empty());
    CHECK_EQ(none.head, -1);
    CHECK_EQ(none.count(), 0);
    CHECK(!ex::portrait_camera(none, 0, {at(0, 0, 0)}, 90, at(0, 0, 0).pos));
    CHECK_EQ(ex::portrait_bones(std::vector<std::string>{"head"}).count(), 2);   // made up from the head: from either side
}

// The numbers of file 2014472, the skeleton of a human woman: her head is about in the middle of both pictures.
CM_TEST(portrait, a_womans_points_put_her_head_in_the_middle) {
    const auto b = ex::portrait_bones(std::vector<std::string>{"head", "PortraitCamL", "PortraitAimL", "PortraitCamR", "PortraitAimR"});
    const std::vector<PoseXform> pose = {at(0, 2.2883f, -89.6077f), at(-35.0284f, -50.6514f, -96.2850f), at(-34.4491f, -49.8422f, -96.1874f),
                                         at(35.0279f, -50.6516f, -96.2847f), at(34.4486f, -49.8423f, -96.1871f)};
    const float middle[3] = {0, 0, -45};
    float eye_x[2];
    for (int i = 0; i < 2; ++i) {
        const auto c = ex::portrait_camera(b, i, pose, 98, middle);
        CHECK(c && c->own);
        if (!c) return;
        check_axes(*c);
        const Spot head = seen(*c, pose[0].pos);
        CHECK(std::fabs(head.x) < 0.25f && std::fabs(head.y) < 0.25f);
        CHECK_NEAR(c->distance, 63.5f, 1.5f);
        CHECK_NEAR(2 * c->distance * ex::portrait_half_tan(), 23, 1);   // as wide as the picture is at the head
        eye_x[i] = c->eye[0];
        CHECK_NEAR(dot(c->right, pose[0].pos) - dot(c->right, c->eye), head.x * c->distance * ex::portrait_half_tan(), 1e-2f);
    }
    CHECK_EQ(eye_x[0], -35.0284f);
    CHECK_EQ(eye_x[1], 35.0279f);
    CHECK(!ex::portrait_camera(b, 2, pose, 98, middle));
    CHECK(!ex::portrait_camera(b, -1, pose, 98, middle));
}

CM_TEST(portrait, camera_goes_where_the_pose_takes_the_points) {
    const auto b = ex::portrait_bones(std::vector<std::string>{"head", "PortraitCamL", "PortraitAimL"});
    const float middle[3] = {0, 0, 0};
    const auto one = ex::portrait_camera(b, 0, {at(0, 0, -90), at(0, -60, -90), at(0, 0, -90)}, 98, middle);
    const auto two = ex::portrait_camera(b, 0, {at(0, 0, -50), at(60, 0, -50), at(0, 0, -50)}, 98, middle);
    CHECK(one && two);
    if (!one || !two) return;
    CHECK_NEAR(one->look[1], 1.0f, 1e-6f);
    CHECK_NEAR(one->right[0], 1.0f, 1e-6f);   // seen from the front, its left hand is on the picture's right
    CHECK_NEAR(two->look[0], -1.0f, 1e-6f);
    CHECK_EQ(two->eye[2], -50.0f);
    // No head: the point to turn about is taken from the middle of the body.
    const auto bare = ex::portrait_bones(std::vector<std::string>{"PortraitCam", "PortraitAim"});
    const auto c = ex::portrait_camera(bare, 0, {at(0, -100, 0), at(0, -90, 0)}, 98, middle);
    CHECK(c && std::fabs(c->distance - 100) < 1e-3f);
}

CM_TEST(portrait, points_without_a_direction_give_none) {
    const auto b = ex::portrait_bones(std::vector<std::string>{"PortraitCam", "PortraitAim"});
    const float middle[3] = {0, 0, 0};
    CHECK(!ex::portrait_camera(b, 0, {at(1, 2, 3), at(1, 2, 3)}, 98, middle));
    CHECK(!ex::portrait_camera(b, 0, {at(1, 2, 3), at(1, 2, 9)}, 98, middle));   // straight down
    CHECK(!ex::portrait_camera(b, 0, {at(1, 2, 3)}, 98, middle));                // the pose has fewer bones
    CHECK(!ex::portrait_camera(b, 0, {at(NAN, 2, 3), at(1, 2, 9)}, 98, middle));
}

CM_TEST(portrait, a_model_with_only_a_head_is_seen_from_either_side_of_it) {
    const auto b = ex::portrait_bones(std::vector<std::string>{"hips", "Head"});
    const std::vector<PoseXform> pose = {at(0, 0, -40), at(1, 2, -90)};
    for (int i = 0; i < 2; ++i) {
        const auto c = ex::portrait_camera(b, i, pose, 100, pose[0].pos);
        CHECK(c && !c->own);
        if (!c) return;
        check_axes(*c);
        const Spot head = seen(*c, pose[1].pos);
        CHECK_NEAR(head.x, 0.0f, 1e-5f);
        CHECK_NEAR(head.y, 0.0f, 1e-5f);
        CHECK_NEAR(2 * c->distance * ex::portrait_half_tan(), 32.0f, 1e-3f);   // 0.32 of its height
        CHECK_NEAR(std::atan2(c->eye[0] - 1, -(c->eye[1] - 2)) * 57.29578f, i ? 24.0f : -24.0f, 1e-3f);
        CHECK_EQ(c->eye[2], -90.0f);   // level
    }
    CHECK(!ex::portrait_camera(b, 0, pose, 0, pose[0].pos));
}

CM_TEST(portrait, pose_is_zeropose_for_the_dressed_and_ugmidle_for_the_rest) {
    const std::vector<std::string> all = {"run", "Idle_look", "UGMIdle", "ZeroPose"};
    CHECK_EQ(ex::portrait_clip(all, true), 3);
    CHECK_EQ(ex::portrait_clip(all, false), 2);
    CHECK_EQ(ex::portrait_clip(std::vector<std::string>{"run", "combat_idle", "idle"}, true), 1);
    CHECK_EQ(ex::portrait_clip(std::vector<std::string>{"run"}, false), -1);
    CHECK_EQ(ex::portrait_clip(std::vector<std::string>{}, true), -1);
}

CM_TEST(portrait, height_comes_from_the_vertices) {
    ModelPreview m;
    CHECK_EQ(ex::body_height(m), 0.0f);
    m.meshes.resize(2);
    m.meshes[0].vertices.resize(1);
    m.meshes[1].vertices.resize(1);
    m.meshes[0].vertices[0].pz = -98;
    m.meshes[1].vertices[0].pz = 2;
    CHECK_EQ(ex::body_height(m), 100.0f);
}
