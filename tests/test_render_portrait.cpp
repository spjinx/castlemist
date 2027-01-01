/// @file
/// @brief The view as a portrait (castlemist/render/portrait_view.h): where things fall in the picture, how
///        it holds through sizes and copies, what ends it, and the light that goes with it.

#include "test_framework.h"

#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/photo.h"
#include "castlemist/render/portrait_view.h"
#include "detail/game_light_axes.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace r = castlemist::render;
namespace ex = castlemist::extract;

namespace {

HWND portrait_window(int w, int h) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_portrait";
    RegisterClassA(&wc);
    return CreateWindowExA(0, wc.lpszClassName, "portrait test", WS_POPUP, 0, 0, w, h, nullptr, nullptr, wc.hInstance, nullptr);
}

/// An upright square that faces -Y, half-size @p half, about @p x, @p z.
void add_card(ModelPreview& m, float x, float z, float half) {
    ModelMeshCPU mesh;
    const float xz[4][2] = {{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};
    for (const auto& p : xz) {
        GVertex v{};
        v.px = x + p[0] * half;
        v.pz = z + p[1] * half;
        v.ny = -1;
        v.u = v.v = 0.5f;
        mesh.vertices.push_back(v);
    }
    mesh.indices = {0, 1, 2, 0, 2, 3};
    mesh.vertexCount = 4;
    mesh.materialIndex = 0;
    m.meshes.push_back(std::move(mesh));
}

void add_bone(ModelPreview& m, const char* name, float x, float y, float z) {
    ModelJoint j;
    j.name = name;
    const float at[3] = {x, y, z};
    for (int k = 0; k < 3; ++k) j.pos[k] = j.localPos[k] = at[k];
    for (float& q : j.localQuat) q = 0;
    j.localQuat[3] = 1;
    for (int k = 0; k < 9; ++k) j.localScale[k] = k % 4 == 0 ? 1.0f : 0.0f;
    for (int k = 0; k < 16; ++k) j.invWorld[k] = k % 5 == 0 ? 1.0f : 0.0f;
    for (int k = 0; k < 3; ++k) j.invWorld[12 + k] = -at[k];
    m.joints.push_back(j);
}

/// A head of 10 x 10 at the top of nothing much, 60 in front of it one eye, another at its side.
ModelPreview head_and_eyes() {
    ModelPreview m;
    m.materials.emplace_back();
    add_card(m, 0, -90, 5);
    add_card(m, 0, -1, 1);
    m.center[0] = m.center[1] = 0;
    m.center[2] = -47.5f;
    m.radius = 48;
    add_bone(m, "head", 0, 0, -90);
    add_bone(m, "PortraitCamL", 0, -60, -90);
    add_bone(m, "PortraitAimL", 0, -59, -90);
    add_bone(m, "PortraitCamR", 30, -51.9615f, -90);
    add_bone(m, "PortraitAimR", 29.5f, -51.0955f, -90);
    return m;
}

struct PortraitView {
    HWND wnd = portrait_window(200, 200);
    bool ok = r::initialize(wnd);
    PortraitView() {
        if (!ok) return;
        r::on_resize(200, 200);
        r::set_model(head_and_eyes());
        r::set_gizmo_mode(r::GizmoMode::None);
        r::set_time_pin(1.0f);
    }
    ~PortraitView() {
        r::set_time_pin(-1.0f);
        r::shutdown();
        DestroyWindow(wnd);
    }
};

struct Box { int x0 = 1 << 20, y0 = 1 << 20, x1 = -1, y1 = -1; };
/// What of a picture is drawn over the clear ground.
Box drawn(int w, int h) {
    Box b;
    std::string error;
    auto shot = r::PhotoShot::begin(w, h, true, 1, error);
    CHECK(shot != nullptr);
    if (!shot) return b;
    while (!shot->done())
        if (!shot->step()) { CHECK(false); return b; }
    const r::PhotoPixels p = r::resolve_photo(shot->take());
    for (int y = 0; y < p.height; ++y)
        for (int x = 0; x < p.width; ++x)
            if (p.rgba[(static_cast<size_t>(y) * p.width + x) * 4 + 3] > 127) {
                b.x0 = std::min(b.x0, x);
                b.x1 = std::max(b.x1, x);
                b.y0 = std::min(b.y0, y);
                b.y1 = std::max(b.y1, y);
            }
    return b;
}

} // namespace

CM_TEST(portrait_view, head_falls_where_the_lens_says) {
    PortraitView v;
    if (!v.ok) SKIP_NO_DEVICE("no D3D11 device");
    CHECK_EQ(r::portrait_count(), 2);
    CHECK(!r::at_portrait());
    const auto c = r::portrait_camera(0);
    CHECK(c && c->own && std::fabs(c->distance - 60) < 1e-3f);
    if (!c) return;
    r::place_portrait(*c);
    CHECK(r::at_portrait());
    // 10 across, 60 away: this share of the picture, about its middle.
    const float side = 10 / (2 * 60 * ex::portrait_half_tan()) * 400;
    const Box square = drawn(400, 400);
    CHECK_NEAR(static_cast<float>(square.x1 - square.x0 + 1), side, 2.0f);
    CHECK_NEAR(static_cast<float>(square.y1 - square.y0 + 1), side, 2.0f);
    CHECK_NEAR((square.x0 + square.x1) * 0.5f, 199.5f, 1.0f);
    CHECK_NEAR((square.y0 + square.y1) * 0.5f, 199.5f, 1.0f);
}

CM_TEST(portrait_view, the_games_square_is_whole_in_every_frame) {
    CHECK_EQ(r::portrait_half_tan(1.0f), ex::portrait_half_tan());
    CHECK_EQ(r::portrait_half_tan(2.0f), ex::portrait_half_tan());
    CHECK_NEAR(r::portrait_half_tan(0.5f), 2 * ex::portrait_half_tan(), 1e-6f);
    PortraitView v;
    if (!v.ok) SKIP_NO_DEVICE("no D3D11 device");
    r::place_portrait(*r::portrait_camera(0));
    const float square = r::camera().fov_y;
    r::on_resize(100, 200);   // tall: the lens opens so that the width still holds it
    r::refit_home_view(0.5f);
    CHECK(r::at_portrait());
    CHECK_NEAR(std::tan(r::camera().fov_y / 2), 2 * std::tan(square / 2), 1e-5f);
    r::on_resize(300, 200);
    r::refit_home_view(1.5f);
    CHECK(r::at_portrait());
    CHECK_NEAR(r::camera().fov_y, square, 1e-6f);
}

CM_TEST(portrait_view, ends_when_turned_zoomed_or_reset) {
    PortraitView v;
    if (!v.ok) SKIP_NO_DEVICE("no D3D11 device");
    const auto c = *r::portrait_camera(1);
    r::home_view(1.0f);
    const r::Camera home = r::camera();
    CHECK_EQ(home.portrait.on, 0);
    r::place_portrait(c);
    r::orbit_in_focus(0.1f, 0);
    CHECK(!r::at_portrait());
    CHECK_EQ(r::camera().portrait.on, 1);   // the light still stands about the body
    r::place_portrait(c);
    CHECK(r::at_portrait());
    r::zoom(0.9f);
    CHECK(!r::at_portrait());
    r::place_portrait(c);
    r::home_view(1.0f);
    CHECK(!r::at_portrait());
    const r::Camera back = r::camera();
    CHECK(back.portrait == r::PortraitLight{});
    CHECK_EQ(back.distance, home.distance);
    CHECK_EQ(back.fov_y, home.fov_y);
    CHECK(std::equal(back.rotation, back.rotation + 16, home.rotation) && std::equal(back.focus, back.focus + 3, home.focus));
    r::place_portrait(c);
    r::set_model(head_and_eyes());
    CHECK(!r::at_portrait());
}

// Photo mode takes the view over with camera() and set_camera(): the lens fits its own frame.
CM_TEST(portrait_view, goes_over_to_a_second_view) {
    PortraitView v;
    if (!v.ok) SKIP_NO_DEVICE("no D3D11 device");
    r::place_portrait(*r::portrait_camera(1));
    const Box wanted = drawn(300, 300);
    const r::Camera first = r::camera();
    CHECK_EQ(first.portrait.still, 1);
    r::View* second = r::create_view();
    const HWND wnd = portrait_window(100, 200);
    {
        r::ViewScope scope(second);
        CHECK(r::initialize(wnd));
        r::on_resize(100, 200);
        r::set_model(head_and_eyes());
        r::set_camera(first);
        CHECK(r::at_portrait());
        CHECK(r::camera().fov_y > first.fov_y);
        r::on_resize(200, 200);
        r::refit_home_view(1.0f);
        const Box got = drawn(300, 300);
        CHECK(got.x0 == wanted.x0 && got.x1 == wanted.x1 && got.y0 == wanted.y0 && got.y1 == wanted.y1);
        r::shutdown();
    }
    r::destroy_view(second);
    DestroyWindow(wnd);
    CHECK(r::at_portrait());
}

CM_TEST(portrait_view, camera_follows_the_moved_model) {
    PortraitView v;
    if (!v.ok) SKIP_NO_DEVICE("no D3D11 device");
    r::place_portrait(*r::portrait_camera(0));
    const Box wanted = drawn(300, 300);
    const float by[3] = {20, 30, -5}, turned[3] = {0, 0, 40}, scale[3] = {1, 1, 1};
    r::set_object_transform(by, turned, scale);
    r::place_portrait(*r::portrait_camera(0));
    const Box got = drawn(300, 300);
    CHECK(std::abs(got.x0 - wanted.x0) <= 1 && std::abs(got.x1 - wanted.x1) <= 1 && std::abs(got.y0 - wanted.y0) <= 1 &&
          std::abs(got.y1 - wanted.y1) <= 1);
}

CM_TEST(portrait_view, a_model_without_a_head_has_none) {
    PortraitView v;
    if (!v.ok) SKIP_NO_DEVICE("no D3D11 device");
    ModelPreview m = head_and_eyes();
    m.joints.clear();
    r::set_model(m);
    CHECK_EQ(r::portrait_count(), 0);
    CHECK(!r::portrait_camera(0));
}

// The rig stands about the body; only the back light goes round with the camera.
CM_TEST(portrait_view, light_stands_about_the_body_but_for_the_back_light) {
    const float eyes[2][3] = {{0, -60, -90}, {60, 0, -90}}, head[3] = {0, 0, -90};
    const float key[4] = {-0.46890f, -0.60577f, -0.64279f, 0.25f};
    float back[2][4], sun[2][4], usual[4];
    for (int i = 0; i < 2; ++i) {
        const auto c = ex::look_from(eyes[i], head);
        CHECK(c.has_value());
        const r::PortraitLight l = r::portrait_light(*c);
        r::rig_light_to_view(l, false, key, sun[i]);
        r::rig_light_to_view(l, true, key, back[i]);
    }
    r::game_light_to_view(key, usual);
    for (int k = 0; k < 4; ++k) CHECK_NEAR(sun[0][k], usual[k], 1e-6f);   // from straight ahead: the light of every view
    CHECK_NEAR(sun[1][2], 0.46890f, 1e-5f);   // from its other side the light on the left comes from behind
    CHECK_NEAR(sun[1][1], usual[1], 1e-5f);
    const float want[3] = {0.66341f, 0.5f, 0.55667f};
    for (int i = 0; i < 2; ++i)
        for (int k = 0; k < 3; ++k) CHECK_EQ(back[i][k], want[k]);
    CHECK_NEAR(want[0] * want[0] + want[1] * want[1] + want[2] * want[2], 1.0f, 1e-4f);
    r::rig_light_to_view({}, true, key, back[0]);
    for (int k = 0; k < 4; ++k) CHECK_EQ(back[0][k], usual[k]);   // no portrait: as before
}
