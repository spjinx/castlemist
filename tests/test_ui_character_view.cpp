/// @file
/// @brief Tests of a character window's camera choice (castlemist/ui/character_view.h).

#include "test_framework.h"

#include "castlemist/ui/character_view.h"

#include <cmath>

using castlemist::ui::CharacterView;
using Camera = CharacterView::Camera;

CM_TEST(character_view, only_a_character_gets_the_games_camera) {
    CharacterView v;
    CHECK(v.camera() == Camera::Preview);
    CHECK_FALSE(v.on());
    v.set_race("CharrMale");
    CHECK(v.on());
    v.set_camera(Camera::Free);
    CHECK_FALSE(v.on());
    v.drag(100, 1);
    v.wheel(1, 1);
    CHECK_FALSE(v.moving(1));
}

CM_TEST(character_view, a_drag_and_the_wheel_take_a_fifth_of_a_second) {
    CharacterView v;
    v.set_race("HumanFemale");
    const auto home = v.place(1, 10);
    CHECK_EQ(home.turn, 0.0f);
    v.drag(100, 10);   // to the right: the front goes right
    CHECK_EQ(v.place(1, 10).turn, 0.0f);
    CHECK(v.moving(10.1));
    const float half = v.place(1, 10.1).turn;
    CHECK(half < -0.15f && half > -0.3f);
    CHECK_NEAR(v.place(1, 10.2).turn, -0.3f, 0.0001f);
    CHECK_FALSE(v.moving(10.21));
    // A second one starts from where the first has come to.
    v.drag(100, 20);
    v.drag(-100, 20.1);
    const float from = v.place(1, 20.1).turn;
    CHECK(from < -0.45f && from > -0.6f);
    CHECK_NEAR(v.place(1, 20.3).turn, -0.3f, 0.0001f);

    v.wheel(2, 30);
    const auto in = v.place(1, 31);
    CHECK_NEAR(in.top - in.bottom, 0.81f * (home.top - home.bottom), 0.01f);
    for (int i = 0; i < 100; ++i) v.wheel(1, 31);
    CHECK(v.place(1, 32).top - v.place(1, 32).bottom > 3.0f);
    for (int i = 0; i < 100; ++i) v.wheel(-1, 32);
    CHECK(v.place(1, 33).top - v.place(1, 33).bottom < 2.0f * (home.top - home.bottom));

    v.reset(false, 40);
    CHECK(v.moving(40.1));
    const auto back = v.place(1, 41);
    CHECK_EQ(back.top, home.top);
    CHECK_NEAR(back.turn, 0.0f, 0.0001f);
}

CM_TEST(character_view, back_the_short_way_round) {
    CharacterView v;
    v.set_race("AsuraMale");
    v.drag(-2000, 1);   // six radians: nearly round
    CHECK_NEAR(v.place(1, 2).turn, 6.0f, 0.001f);
    v.reset(false, 2);
    CHECK(v.place(1, 2.1).turn > 6.0f);
    CHECK_NEAR(std::remainder(v.place(1, 3).turn, 6.2831853f), 0.0f, 0.001f);
}

CM_TEST(character_view, from_the_body_to_the_face_it_glides_and_another_race_starts_over) {
    CharacterView v;
    v.set_race("NornMale");
    v.drag(50, 1);
    v.set_camera(Camera::Face, 5);
    const auto way = v.place(1, 5.1), face = v.place(1, 6);
    CHECK(way.top - way.bottom > face.top - face.bottom);
    CHECK_NEAR(face.turn, 0.0f, 0.0001f);
    v.set_camera(Camera::Free, 7);
    v.set_camera(Camera::Preview, 8);
    CHECK_FALSE(v.moving(8));   // from the free camera it jumps
    v.wheel(3, 9);
    v.set_race("AsuraMale");
    CHECK_FALSE(v.moving(9));
    CHECK_EQ(v.place(1, 9).distance, 310.0f);
}
