/// @file
/// @brief Tests of the game's cameras before a character (castlemist/render/character_camera.h).

#include "test_framework.h"

#include "castlemist/render/character_camera.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"

#include <cmath>
#include <string>

namespace r = castlemist::render;

namespace {

const char* const kBodies[] = {"AsuraMale", "AsuraFemale", "CharrMale", "CharrFemale", "HumanMale",
                               "HumanFemale", "NornMale", "NornFemale", "SylvariMale", "SylvariFemale"};

} // namespace

// The client's own table: distance, how far up the window the eye's level is, and the body's offset.
CM_TEST(character_camera, the_games_numbers_by_race) {
    struct Row { const char* race; float distance, anchor, offset; };
    for (const Row& row : {Row{"Asura", 310, 0.52f, 37}, Row{"Charr", 580, 0.54f, 73}, Row{"Human", 435, 0.69f, 70},
                           Row{"Norn", 555, 0.73f, 96}, Row{"Sylvari", 435, 0.62f, 64}})
        for (const char* sex : {"", "Male", "Female"}) {
            const std::string body = std::string(row.race) + sex;
            const r::PreviewFraming& f = r::preview_framing(body);
            CHECK_EQ(f.distance, row.distance);
            CHECK_EQ(f.anchor, row.anchor);
            CHECK_EQ(f.offset, row.offset);
            const r::CharacterPlace p = r::character_place(r::CharacterCamera::Preview, body);
            CHECK_EQ(p.distance, row.distance);
            CHECK_NEAR(p.level, 0.85f * row.offset, 0.001f);
            CHECK_NEAR((p.level - p.bottom) / (p.top - p.bottom), row.anchor, 0.0001f);
            // 0.3 radians from corner to corner of the game's window.
            const float half_h = p.half_tan(), half_w = half_h * r::kPreviewAspect;
            CHECK_NEAR(2.0f * std::atan(std::sqrt(half_h * half_h + half_w * half_w)), 0.3f, 0.0001f);
        }
    CHECK_EQ(r::preview_framing("").distance, 435.0f);
    CHECK_EQ(r::preview_framing("Quaggan").distance, 435.0f);
}

CM_TEST(character_camera, feet_and_head_are_in_and_the_face_fills_its_picture) {
    for (const char* body : kBodies) {
        const r::HeadFraming head = r::head_framing(body);
        const r::CharacterPlace whole = r::character_place(r::CharacterCamera::Preview, body);
        const r::CharacterPlace face = r::character_place(r::CharacterCamera::Face, body);
        CHECK(whole.bottom < -4.0f);
        CHECK(whole.top > head.middle + 0.5f * head.height);
        CHECK_NEAR(0.5f * (face.bottom + face.top), head.middle, 0.001f);
        CHECK_NEAR(face.top - face.bottom, head.height, 0.001f);
        CHECK_EQ(face.distance, whole.distance);   // the same eye: a face keeps its shape
        CHECK_EQ(face.level, whole.level);
    }
}

// The wheel narrows the lens towards the face, and stops.
CM_TEST(character_camera, zoom_keeps_the_eye_and_goes_to_the_face) {
    for (const char* body : kBodies)
        for (const r::CharacterCamera camera : {r::CharacterCamera::Preview, r::CharacterCamera::Face}) {
            float nearest = 0, farthest = 0;
            r::zoom_range(camera, body, nearest, farthest);
            CHECK(nearest > 0.0f && nearest < 1.0f && farthest > 1.0f);
            const r::CharacterPlace home = r::character_place(camera, body), in = r::character_place(camera, body, nearest);
            CHECK_EQ(in.distance, home.distance);
            CHECK_EQ(in.level, home.level);
            const float middle = r::head_framing(body).middle;
            CHECK(in.bottom < middle && in.top > middle);
            CHECK(in.top - in.bottom < r::head_framing(body).height);
        }
}

// A window as wide as the game's or wider shows its height; a narrower one keeps its width.
CM_TEST(character_camera, any_window_shape_keeps_the_body_in) {
    const r::CharacterPlace p = r::character_place(r::CharacterCamera::Preview, "NornMale");
    for (const float aspect : {0.3f, 0.5f, r::kPreviewAspect, 1.0f, 1.78f, 3.0f}) {
        const r::CharacterPlace f = r::fitted(p, aspect);
        CHECK(f.bottom <= p.bottom + 0.001f && f.top >= p.top - 0.001f);
        CHECK((f.top - f.bottom) * aspect >= (p.top - p.bottom) * r::kPreviewAspect - 0.01f);
        CHECK_NEAR(f.bottom + f.top, p.bottom + p.top, 0.01f);
    }
    const r::CharacterPlace half = r::between(p, r::character_place(r::CharacterCamera::Face, "NornMale", 1.0f, 1.0f), 0.5f);
    CHECK_NEAR(half.turn, 0.5f, 0.0001f);
    CHECK_EQ(half.distance, p.distance);
}

// The model renderer's side: the lens is the view's own, zoom() narrows it, the home view ends it.
CM_TEST(character_camera, the_renderers_view_takes_it_and_gives_it_back) {
    r::View* view = r::create_view();
    {
        r::ViewScope scope(view);
        r::home_view(1.0f);
        const r::Camera own = r::camera();
        const r::CharacterPlace p = r::character_place(r::CharacterCamera::Preview, "HumanMale");
        r::place_character(p);
        const r::Camera placed = r::camera();
        CHECK_NEAR(placed.fov_y, p.fov_y(), 0.0001f);
        CHECK_NEAR(placed.shift, 2.0f * 0.69f - 1.0f, 0.0001f);
        CHECK_NEAR(placed.distance, 435.0f, 0.01f);        // a view without a model has a radius of 1 about the origin
        CHECK_NEAR(placed.focus[1], 0.85f * 70.0f, 0.01f);
        CHECK_NEAR(placed.focus[0], 0.0f, 0.001f);
        r::zoom(0.5f);
        CHECK_EQ(r::camera().distance, placed.distance);
        CHECK_NEAR(std::tan(0.5f * r::camera().fov_y), 0.5f * std::tan(0.5f * placed.fov_y), 0.0001f);
        const r::Camera zoomed = r::camera();
        r::home_view(1.0f);
        CHECK_EQ(r::camera().fov_y, own.fov_y);
        CHECK_EQ(r::camera().shift, 0.0f);
        r::set_camera(zoomed);
        CHECK_EQ(r::camera().fov_y, zoomed.fov_y);
        CHECK_EQ(r::camera().distance, zoomed.distance);
        r::set_camera(own);
        CHECK_EQ(r::camera().fov_y, own.fov_y);
    }
    r::destroy_view(view);
}
