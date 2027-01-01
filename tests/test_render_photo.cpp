/// @file
/// @brief Photo mode's picture (castlemist/render/photo.h) of a made-up model: its size, its
///        clear background over black, white and red, and a view that stays as it was.

#include "test_framework.h"

#include "aim_rig_fixture.h"

#include "castlemist/render/aim_view.h"
#include "castlemist/render/ground_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/photo.h"
#include "castlemist/render/soft_light.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace r = castlemist::render;

namespace {

using Rgb = std::array<int, 3>;
constexpr uint64_t kAlphaBlend = 0x6565000, kPremultipliedBlend = 0x6262000, kAddBlend = 0x2222000;

HWND photo_test_window(int w, int h) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_photo";
    RegisterClassA(&wc);
    return CreateWindowExA(0, wc.lpszClassName, "photo test", WS_POPUP, 0, 0, w, h, nullptr, nullptr, wc.hInstance, nullptr);
}

/// Adds a square, half-size 0.4, at @p x, @p y on a material of its own.
void add_square(ModelPreview& mp, float x, float y, std::array<uint8_t, 4> colour, uint64_t blend) {
    const int at = static_cast<int>(mp.materials.size());
    ModelMeshCPU m;
    const float xy[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (const auto& p : xy) {
        GVertex v{};
        v.px = x + p[0] * 0.4f;
        v.py = y + p[1] * 0.4f;
        v.nz = -1.0f;
        v.u = v.v = 0.5f;
        m.vertices.push_back(v);
    }
    m.indices = {0, 1, 2, 0, 2, 3};
    m.vertexCount = 4;
    m.materialIndex = at;
    mp.meshes.push_back(std::move(m));
    ModelTextureCPU t;
    t.width = t.height = 2;
    for (int i = 0; i < 4; ++i) t.rgba.insert(t.rgba.end(), colour.begin(), colour.end());
    mp.textures.push_back(std::move(t));
    ModelMaterialCPU mat;
    mat.index = at;
    mat.diffuseTex = at;
    if (blend) {
        mat.isEffect = mat.hasRenderState = true;
        mat.renderState = blend;
    }
    mp.materials.push_back(std::move(mat));
}

/// Cloth (solid), hair and a cape (see-through, both ways the game stores them) and a glow.
ModelPreview made_up_model() {
    ModelPreview mp;
    add_square(mp, -0.5f, -0.5f, {90, 140, 200, 255}, 0);
    add_square(mp, 0.5f, -0.5f, {200, 120, 40, 128}, kAlphaBlend);
    add_square(mp, -0.5f, 0.5f, {90, 40, 60, 128}, kPremultipliedBlend);
    add_square(mp, 0.5f, 0.5f, {40, 160, 90, 255}, kAddBlend);
    mp.radius = 1.5f;
    return mp;
}

struct PhotoView {
    HWND wnd = photo_test_window(200, 150);
    bool ok = r::initialize(wnd);
    PhotoView() {
        if (!ok) return;
        r::on_resize(200, 150);
        r::set_model(made_up_model());
        r::set_time_pin(1.0f);
    }
    ~PhotoView() {
        r::set_time_pin(-1.0f);
        r::set_backdrop({});
        r::shutdown();
        DestroyWindow(wnd);
    }
};

r::PhotoPixels take(int w, int h, bool clear, int samples = 4) {
    std::string error;
    auto shot = r::PhotoShot::begin(w, h, clear, samples, error);
    if (!shot) {
        std::printf("  no picture: %s\n", error.c_str());
        return {};
    }
    while (!shot->done())
        if (!shot->step()) {
            std::printf("  stopped: %s\n", shot->error().c_str());
            return {};
        }
    return r::resolve_photo(shot->take());
}

r::PhotoPixels take_over(Rgb colour, int w, int h) {
    r::Backdrop b;
    for (size_t i = 0; i < 3; ++i) b.top[i] = static_cast<float>(colour[i]) / 255.0f;
    r::set_backdrop(b);
    return take(w, h, false);
}

/// The view's own frame, a 24-bit BMP of 200 x 150.
std::vector<uint8_t> window_frame() {
    char path[MAX_PATH], temp[MAX_PATH];
    GetTempPathA(MAX_PATH, temp);
    std::snprintf(path, sizeof path, "%scm_test_photo_%lu.bmp", temp, GetCurrentProcessId());
    r::save_screenshot(path);
    std::vector<uint8_t> bmp(54 + 600 * 150 + 1);
    size_t got = 0;
    if (FILE* f = std::fopen(path, "rb")) {
        got = std::fread(bmp.data(), 1, bmp.size(), f);
        std::fclose(f);
    }
    DeleteFileA(path);
    bmp.resize(got);
    return bmp;
}

/// @p p over @p colour, as every program that shows a PNG does it.
Rgb laid_over(const uint8_t* p, Rgb colour) {
    Rgb out{};
    for (size_t c = 0; c < 3; ++c) out[c] = (p[c] * p[3] + colour[c] * (255 - p[3]) + 127) / 255;
    return out;
}

r::PhotoSums one_pixel(Rgb black, Rgb white) {
    r::PhotoSums s;
    s.width = s.height = s.frames = 1;
    s.clear = true;
    for (int v : black) s.black.push_back(static_cast<uint16_t>(v));
    for (int v : white) s.white.push_back(static_cast<uint16_t>(v));
    return s;
}

}  // namespace

CM_TEST(photo, alpha_is_what_two_backgrounds_tell_apart) {
    using Px = std::vector<uint8_t>;
    CHECK(r::resolve_photo(one_pixel({0, 0, 0}, {255, 255, 255})).rgba == (Px{0, 0, 0, 0}));
    CHECK(r::resolve_photo(one_pixel({10, 200, 30}, {10, 200, 30})).rgba == (Px{10, 200, 30, 255}));
    // Half of a red: its colour is the whole red, not the darkened one.
    CHECK(r::resolve_photo(one_pixel({100, 0, 0}, {255, 155, 155})).rgba == (Px{255, 0, 0, 100}));
    // Solid black hair, half there: black at half, no grey.
    CHECK(r::resolve_photo(one_pixel({0, 0, 0}, {127, 127, 127})).rgba == (Px{0, 0, 0, 128}));
    // A glow hides nothing: only as much alpha as its colour needs.
    CHECK(r::resolve_photo(one_pixel({50, 100, 0}, {255, 255, 255})).rgba == (Px{128, 255, 0, 100}));
    // Sums that do not fit their size give no picture.
    r::PhotoSums bad = one_pixel({1, 1, 1}, {1, 1, 1});
    bad.width = 2;
    CHECK(r::resolve_photo(bad).rgba.empty());
}

CM_TEST(photo, a_clear_picture_is_right_over_black_white_and_red) {
    PhotoView v;
    if (!v.ok) SKIP_NO_DEVICE("no D3D11 device");
    const int w = 480, h = 360;
    const r::PhotoPixels clear = take(w, h, true);
    CHECK(clear.rgba.size() == size_t(w) * h * 4);
    if (!(clear.rgba.size() == size_t(w) * h * 4)) return;
    CHECK_EQ(int(clear.rgba[3]), 0);   // the corner: nothing there

    // The glow is the one part a PNG cannot carry over a bright colour: it only has to be right
    // over black, and to keep its brightest channel (no dark rim) elsewhere.
    const auto glow = [&](int x, int y, const r::PhotoPixels& black) {
        const uint8_t* p = &clear.rgba[(size_t(y) * w + x) * 4];
        const uint8_t* b = &black.rgba[(size_t(y) * w + x) * 4];
        return p[3] == std::max({b[0], b[1], b[2]}) && p[3] > 0;
    };
    const r::PhotoPixels black = take_over({0, 0, 0}, w, h);
    int solid = 0, half = 0, glowing = 0;
    for (const Rgb back : {Rgb{0, 0, 0}, Rgb{255, 255, 255}, Rgb{220, 30, 30}}) {
        const r::PhotoPixels direct = take_over(back, w, h);
        CHECK(direct.rgba.size() == clear.rgba.size());
        if (!(direct.rgba.size() == clear.rgba.size())) return;
        int worst = 0, darker = 0;
        solid = half = glowing = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const uint8_t* p = &clear.rgba[(size_t(y) * w + x) * 4];
                const uint8_t* d = &direct.rgba[(size_t(y) * w + x) * 4];
                const Rgb laid = laid_over(p, back);
                solid += p[3] == 255;
                half += p[3] > 100 && p[3] < 150;
                if (back != Rgb{0, 0, 0} && glow(x, y, black)) {
                    ++glowing;
                    const int top = std::max({p[0], p[1], p[2]});
                    darker += top < 250;   // its colour is stored whole, so it cannot darken
                    continue;
                }
                for (size_t c = 0; c < 3; ++c) worst = std::max(worst, std::abs(laid[c] - d[c]));
            }
        std::printf("  over %d %d %d: worst %d, solid %d, half %d, glow %d\n", back[0], back[1], back[2], worst, solid, half, glowing);
        CHECK(worst <= 3);
        CHECK_EQ(darker, 0);
    }
    CHECK(solid > 1000);
    CHECK(half > 1000);
    CHECK(glowing > 1000);
}

CM_TEST(photo, up_to_4k_and_larger_than_the_window) {
    PhotoView v;
    if (!v.ok) SKIP_NO_DEVICE("no D3D11 device");
    const r::PhotoPixels big = take(3840, 2160, true, 1);
    CHECK_EQ(big.width, 3840);
    CHECK_EQ(big.height, 2160);
    CHECK(big.rgba.size() == size_t(3840) * 2160 * 4);
    if (!(big.rgba.size() == size_t(3840) * 2160 * 4)) return;
    // Drawn at that size, not blown up: the step from nothing to solid is a pixel wide.
    int steps = 0, soft = 0;
    for (int y = 0; y < 2160; y += 16) {
        const uint8_t* row = &big.rgba[size_t(y) * 3840 * 4];
        for (int x = 1; x < 3840; ++x) {
            if (row[x * 4 + 3] == 255 && row[(x - 1) * 4 + 3] == 0) ++steps;
            if (row[x * 4 + 3] > 200 && row[x * 4 + 3] < 255) ++soft;
        }
    }
    CHECK(steps > 20);
    CHECK_EQ(soft, 0);

    // With frames averaged the slanted edges run softly from nothing to solid.
    r::orbit(0.3f, 0.2f);
    const auto alphas = [](const r::PhotoPixels& p) {
        std::set<int> out;
        for (size_t i = 3; i < p.rgba.size(); i += 4) out.insert(p.rgba[i]);
        return out.size();
    };
    const size_t hard = alphas(take(480, 360, true, 1)), smooth = alphas(take(480, 360, true, 16));
    std::printf("  %zu alphas in one frame, %zu in sixteen\n", hard, smooth);
    CHECK(smooth >= hard + 12);

    std::string error;
    CHECK(!r::PhotoShot::begin(3841, 100, true, 1, error));
    CHECK(!error.empty());
    CHECK(!r::PhotoShot::begin(100, 0, true, 1, error));
}

// The picture is the view's own frame, and the view does not notice it.
CM_TEST(photo, looks_like_the_view_and_leaves_it_alone) {
    PhotoView v;
    if (!v.ok) SKIP_NO_DEVICE("no D3D11 device");
    r::set_show_grid(true);
    r::orbit(0.2f, 0.1f);
    r::move_view(0.1f, -0.05f);
    r::Backdrop back;
    back.kind = r::Backdrop::Kind::Gradient;
    back.top[0] = 0.8f;
    r::set_backdrop(back);
    const r::Camera before = r::camera();
    const std::vector<uint8_t> frame = window_frame();
    CHECK_EQ(frame.size(), size_t(54 + 600 * 150));

    const r::PhotoPixels a = take(640, 480, true);
    CHECK_EQ(a.width, 640);
    const r::Camera after = r::camera();
    CHECK(std::memcmp(&before, &after, sizeof before) == 0);
    CHECK(r::backdrop() == back);
    CHECK(r::show_grid());
    CHECK(window_frame() == frame);   // the grid, the gradient, the size, the clock

    // The window's own frame against a picture of its size, without what a picture leaves out.
    r::set_show_grid(false);
    r::set_gizmo_mode(r::GizmoMode::None);
    const std::vector<uint8_t> bmp = window_frame();
    CHECK(bmp != frame);
    CHECK_EQ(bmp.size(), size_t(54 + 600 * 150));
    if (bmp.size() != 54 + 600 * 150) return;
    const r::PhotoPixels same = take(200, 150, false, 1);
    CHECK(same.rgba.size() == 200u * 150 * 4);
    if (!(same.rgba.size() == 200u * 150 * 4)) return;
    int worst = 0, off = 0;
    for (int y = 0; y < 150; ++y)
        for (int x = 0; x < 200; ++x)
            for (int c = 0; c < 3; ++c) {
                const int d = std::abs(int(bmp[54 + size_t(149 - y) * 600 + x * 3 + 2 - c]) - int(same.rgba[(size_t(y) * 200 + x) * 4 + c]));
                worst = std::max(worst, d);
                if (d > 1 && ++off <= 6) std::printf("  %d,%d channel %d off by %d\n", x, y, c, d);
            }
    std::printf("  %d values off, by %d at most\n", off, worst);
    CHECK(worst <= 1);
}

// What the user set on the model goes over to a second view with the same model, and the first
// view does not change.
CM_TEST(photo, a_second_view_shows_the_model_as_the_first_does) {
    PhotoView v;
    if (!v.ok) SKIP_NO_DEVICE("no D3D11 device");
    r::set_gizmo_mode(r::GizmoMode::None);
    const ModelPreview model = made_up_model();
    const r::PhotoPixels plain = take(200, 150, true, 1);

    r::set_part_shown(1, false);
    const float at[3] = {0.1f, 0, 0}, turned[3] = {0, 0, 20}, scale[3] = {1, 0.5f, 1};
    r::set_object_transform(at, turned, scale);
    std::vector<GVertex> moved = model.meshes[0].vertices;
    for (GVertex& p : moved) p.px -= 0.3f;
    CHECK_EQ(r::model_edits().vertices, 0u);
    CHECK(r::update_vertices(0, moved.data(), moved.size()));
    CHECK_EQ(r::model_edits().vertices, 1u);
    CHECK_EQ(r::model_vertices()[0].px, moved[0].px);
    const r::ModelLook look = r::model_look();
    CHECK(look.parts.size() == 4 && look.parts[1].picked && !look.parts[1].shown && !look.parts[0].picked);
    const std::vector<GVertex> vertices = r::model_vertices();
    const r::PhotoPixels wanted = take(200, 150, true, 1);
    CHECK(wanted.rgba != plain.rgba);

    r::View* second = r::create_view();
    const HWND wnd = photo_test_window(200, 150);
    {
        r::ViewScope scope(second);
        CHECK(r::initialize(wnd));
        r::on_resize(200, 150);
        r::set_model(model);
        r::set_gizmo_mode(r::GizmoMode::None);
        r::set_time_pin(1.0f);
        CHECK(take(200, 150, true, 1).rgba == plain.rgba);
        r::set_model_look(look);
        CHECK(r::update_vertices(0, vertices.data(), vertices.size()));
        CHECK(r::model_look() == look);
        CHECK(take(200, 150, true, 1).rgba == wanted.rgba);
        r::set_part_shown(1, true);
        r::reset_object_transform();
        r::shutdown();
    }
    r::destroy_view(second);
    DestroyWindow(wnd);
    CHECK(r::model_look() == look);
    CHECK(take(200, 150, true, 1).rgba == wanted.rgba);

    r::refresh_model_materials(model);
    r::set_model_clips(model);
    CHECK(r::model_edits().materials == 1 && r::model_edits().clips == 1);
    const uint64_t upload = r::model_edits().upload;
    r::set_model(model);
    CHECK(r::model_edits() == (r::ModelEdits{upload + 1, 0, 0, 0}));
}

// Whatever its size and shape, the whole model is in the picture and fills it.
CM_TEST(photo, small_big_and_flat_models_fit) {
    PhotoView v;
    if (!v.ok) SKIP_NO_DEVICE("no D3D11 device");
    const float shapes[][3] = {{1, 1, 1}, {0.004f, 0.004f, 0.004f}, {30000, 30000, 30000}, {1000, 1000, 0.001f}, {5, 170, 5}, {9000, 90, 90}};
    for (const auto& s : shapes)
        for (const auto& [w, h] : {std::pair{640, 360}, std::pair{360, 640}, std::pair{400, 400}}) {
            ModelPreview m;
            add_square(m, 0, 0, {200, 200, 200, 255}, 0);   // its material, on a closed box
            ModelMeshCPU& box = m.meshes.back();
            box.vertices.resize(8, box.vertices[0]);
            for (int i = 0; i < 8; ++i) {
                GVertex& p = box.vertices[static_cast<size_t>(i)];
                p.px = 0.4f * s[0] * (i & 1 ? 1.0f : -1.0f);
                p.py = 0.4f * s[1] * (i & 2 ? 1.0f : -1.0f);
                p.pz = 0.4f * s[2] * (i & 4 ? 1.0f : -1.0f);
            }
            box.vertexCount = 8;
            box.indices = {0, 1, 3, 0, 3, 2, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 3, 7, 1, 7, 5};
            m.radius = 0.4f * std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
            r::set_model(m);
            r::home_view(static_cast<float>(w) / static_cast<float>(h));
            const r::PhotoPixels p = take(w, h, true, 4);
            CHECK(p.rgba.size() == size_t(w) * h * 4);
            if (p.rgba.size() != size_t(w) * h * 4) return;
            int x0 = w, x1 = -1, y0 = h, y1 = -1;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    if (p.rgba[(size_t(y) * w + x) * 4 + 3]) {
                        x0 = std::min(x0, x); x1 = std::max(x1, x);
                        y0 = std::min(y0, y); y1 = std::max(y1, y);
                    }
            const double fills = std::max(double(x1 - x0 + 1) / w, double(y1 - y0 + 1) / h);
            std::printf("  %g x %g x %g in %d x %d: %d..%d, %d..%d, fills %.2f\n", s[0], s[1], s[2], w, h, x0, x1, y0, y1, fills);
            CHECK(x0 > 0 && y0 > 0 && x1 < w - 1 && y1 < h - 1);
            CHECK(fills > 0.4);
        }
}

// A head on a body, seen from a little to its side. Looking at the camera turns the head's square, not
// the hip's; off, every pixel is as it was; a picture and a second view show what the view shows.
CM_TEST(photo, the_model_looks_at_the_camera) {
    PhotoView v;
    if (!v.ok) SKIP_NO_DEVICE("no D3D11 device");
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_show_grid(false);
    CHECK(!r::can_look_at_camera());   // the made-up model has no rig
    r::set_look_at_camera(true, true);
    CHECK_EQ(r::aim_setting(), uint64_t(0));
    r::set_look_at_camera(false);

    ModelPreview mp;
    add_square(mp, 0, 0, {200, 120, 40, 255}, 0);
    add_square(mp, 0, 0, {90, 140, 200, 255}, 0);
    for (int m = 0; m < 2; ++m)
        for (GVertex& p : mp.meshes[size_t(m)].vertices) {   // stood up, facing -Y: the hip's below, the head's above
            p.pz = p.py * 0.5f + (m ? -0.6f : 0.4f);
            p.py = m ? -0.3f : 0.0f;
            p.nz = 0;
            p.ny = -1;
            p.bidx[0] = m ? 2 : 0;
            p.bwt[0] = 1;
        }
    mp.radius = 1.5f;
    mp.meshes[0].hasSkin = mp.meshes[1].hasSkin = true;
    give_a_head(mp);
    castlemist::granny::Anim still;   // clips without a track: the pose is the rig's own
    still.valid = true;
    still.duration = 2.0f;
    still.name = "stand";
    mp.animClips = {still, still};
    mp.animClipAims = {0, castlemist::model::tokenizeBoneName("disabled")};
    r::set_model(mp);
    CHECK(r::can_look_at_camera());
    CHECK(!r::looks_at_camera());
    r::home_view(200.0f / 150.0f);   // from the front, a little to the side
    for (const r::RenderMode mode : {r::RenderMode::Full, r::RenderMode::Plain}) {
        r::set_mode(mode);
        for (const int clip : {-1, 0}) {
            r::set_animation(clip);
            const r::PhotoPixels off = take(200, 150, true, 1);
            r::set_look_at_camera(true, true);
            r::render();
            CHECK_EQ(r::aim_setting(), castlemist::model::tokenizeBoneName("idle"));
            const r::PhotoPixels on = take(200, 150, true, 1);
            int head = 0, hip = 0;
            for (size_t i = 0; i < off.rgba.size() && i < on.rgba.size(); i += 4)
                if (std::memcmp(&off.rgba[i], &on.rgba[i], 4)) ++(off.rgba[i] + on.rgba[i] > off.rgba[i + 2] + on.rgba[i + 2] ? hip : head);
            std::printf("  mode %d clip %d: %d pixels of the head changed, %d of the hip\n", int(mode), clip, head, hip);
            CHECK(head > 100 && hip < head / 10);
            r::set_look_at_camera(false, true);
            r::render();
            CHECK(take(200, 150, true, 1).rgba == off.rgba);
        }
    }
    // A clip that asks to be left alone.
    r::set_animation(1);
    const r::PhotoPixels plain = take(200, 150, true, 1);
    r::set_look_at_camera(true, true);
    r::render();
    CHECK_EQ(r::aim_setting(), uint64_t(0));
    CHECK(take(200, 150, true, 1).rgba == plain.rgba);

    // It gets there in steps, asks for frames meanwhile, and then rests.
    r::set_animation(-1);
    r::set_look_at_camera(false, true);
    r::render();
    r::set_time_pin(-1.0f);
    CHECK(!r::moves_by_itself());
    r::set_look_at_camera(true);
    r::render();
    CHECK(r::moves_by_itself());
    int frames = 0;
    for (; frames < 400 && r::moves_by_itself(); ++frames) {
        Sleep(10);
        r::render();
    }
    CHECK(frames > 10 && frames < 400);
    r::set_time_pin(1.0f);
    const r::PhotoPixels there = take(200, 150, true, 1);
    CHECK(there.rgba != plain.rgba);

    // Another view with the same look.
    const r::ModelLook look = r::model_look();
    CHECK(look.at_camera);
    const r::Camera camera = r::camera();
    r::View* second = r::create_view();
    const HWND wnd = photo_test_window(200, 150);
    {
        r::ViewScope scope(second);
        CHECK(r::initialize(wnd));
        r::on_resize(200, 150);
        r::set_model(mp);
        r::set_gizmo_mode(r::GizmoMode::None);
        r::set_show_grid(false);
        r::set_time_pin(1.0f);
        r::set_mode(r::RenderMode::Plain);
        CHECK(!r::looks_at_camera());
        r::set_model_look(look);
        r::set_camera(camera);
        r::set_animation(0);
        r::render();
        const r::PhotoPixels same = take(200, 150, true, 1);
        int off = 0;
        for (size_t i = 0; i < same.rgba.size() && i < there.rgba.size(); ++i) off += std::abs(int(same.rgba[i]) - int(there.rgba[i])) > 8;
        CHECK(same.rgba.size() == there.rgba.size() && off < 100);
        r::shutdown();
    }
    r::destroy_view(second);
    DestroyWindow(wnd);

    // The next model starts without a turn of the last one; the switch stays on.
    r::set_model(made_up_model());
    r::render();
    CHECK(r::looks_at_camera() && !r::can_look_at_camera() && !r::moves_by_itself());
    r::set_look_at_camera(false);
}

// Two squares on a pair of legs. A slope moves them; flat ground and off leave every pixel; the grid lies
// on the ground; a second view with the same look shows the same.
CM_TEST(photo, the_model_stands_on_a_slope) {
    PhotoView v;
    if (!v.ok) SKIP_NO_DEVICE("no D3D11 device");
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_show_grid(false);
    const castlemist::extract::SlopedGround flat{true, 0, 0, 0}, steep{true, 30, 180, 0.2f}, off;
    CHECK(!r::can_stand_on_ground());
    r::set_ground(steep);   // a model with no rig is as it was
    const r::PhotoPixels before = take(200, 150, true, 1);
    r::set_ground(off);
    CHECK(take(200, 150, true, 1).rgba == before.rgba);

    ModelPreview mp;
    add_square(mp, 0, 0, {200, 120, 40, 255}, 0);
    add_square(mp, 0, 0, {90, 140, 200, 255}, 0);
    give_legs(mp);
    for (int m = 0; m < 2; ++m)
        for (GVertex& p : mp.meshes[size_t(m)].vertices) {   // on the left ankle and the right one
            p.px = p.px * 0.4f + (m ? -0.3f : 0.3f);
            p.pz = p.py * 0.4f - 0.2f;
            p.py = -0.1f;
            p.nz = 0;
            p.ny = -1;
            p.bidx[0] = uint8_t(m ? 6 : 3);
            p.bwt[0] = 1;
        }
    mp.radius = 1.5f;
    mp.meshes[0].hasSkin = mp.meshes[1].hasSkin = true;
    castlemist::granny::Anim still;
    still.valid = true;
    still.duration = 2.0f;
    still.name = "stand";
    mp.animClips = {still};
    r::set_model(mp);
    CHECK(r::can_stand_on_ground());
    r::home_view(200.0f / 150.0f);
    for (const int clip : {-1, 0}) {
        r::set_animation(clip);
        r::set_ground(off);
        const r::PhotoPixels plain = take(200, 150, true, 1);
        r::set_ground(flat);
        CHECK(take(200, 150, true, 1).rgba == plain.rgba);
        r::set_ground(steep);
        r::render();
        const r::PhotoPixels on = take(200, 150, true, 1);
        int changed = 0;
        for (size_t i = 0; i < on.rgba.size() && i < plain.rgba.size(); i += 4) changed += std::memcmp(&on.rgba[i], &plain.rgba[i], 4) != 0;
        std::printf("  clip %d: %d pixels changed\n", clip, changed);
        CHECK(changed > 50);
        r::set_ground(off);
        r::render();
        CHECK(take(200, 150, true, 1).rgba == plain.rgba);
    }

    // The grid: the ground itself.
    r::set_show_grid(true);
    r::render();
    const std::vector<uint8_t> own = window_frame();
    r::set_ground(steep);
    r::render();
    CHECK(window_frame() != own);
    r::set_ground(off);
    r::render();
    CHECK(window_frame() == own);
    r::set_show_grid(false);

    // With the clock running it gets there in steps, and then rests.
    r::set_time_pin(-1.0f);
    r::set_ground(flat);
    r::render();
    CHECK(!r::moves_by_itself());
    r::set_ground(steep);
    int frames = 0;
    do {
        r::render();
        Sleep(10);
    } while (++frames < 400 && r::moves_by_itself());
    CHECK(frames > 10 && frames < 400);
    r::set_time_pin(1.0f);
    CHECK(r::model_look().ground == steep);
    r::set_ground(off);
    r::set_model(made_up_model());
    CHECK(!r::can_stand_on_ground());
}

// ---- soft light (render/soft_light.h) on a real view --------------------------------------------

namespace {

/// A box standing on a wide plate, up along -Z as the game's models do, in our own shading.
std::shared_ptr<const ModelPreview> box_on_a_plate() {
    auto mp = std::make_shared<ModelPreview>();
    const auto face = [&](std::array<float, 3> a, std::array<float, 3> u, std::array<float, 3> v, std::array<float, 3> n) {
        ModelMeshCPU& m = mp->meshes.back();
        const uint32_t base = static_cast<uint32_t>(m.vertices.size());
        for (const auto& [s, t] : {std::pair{0, 0}, {1, 0}, {1, 1}, {0, 1}}) {
            GVertex g{};
            g.px = a[0] + static_cast<float>(s) * u[0] + static_cast<float>(t) * v[0];
            g.py = a[1] + static_cast<float>(s) * u[1] + static_cast<float>(t) * v[1];
            g.pz = a[2] + static_cast<float>(s) * u[2] + static_cast<float>(t) * v[2];
            g.nx = n[0];
            g.ny = n[1];
            g.nz = n[2];
            g.u = g.v = 0.5f;
            m.vertices.push_back(g);
        }
        m.indices.insert(m.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        m.vertexCount = static_cast<uint32_t>(m.vertices.size());
    };
    mp->meshes.emplace_back();
    face({-2, -2, 0}, {4, 0, 0}, {0, 4, 0}, {0, 0, -1});
    face({-0.4f, -0.4f, -1.2f}, {0.8f, 0, 0}, {0, 0.8f, 0}, {0, 0, -1});
    face({-0.4f, -0.4f, 0}, {0.8f, 0, 0}, {0, 0, -1.2f}, {0, -1, 0});
    face({-0.4f, 0.4f, 0}, {0.8f, 0, 0}, {0, 0, -1.2f}, {0, 1, 0});
    face({-0.4f, -0.4f, 0}, {0, 0.8f, 0}, {0, 0, -1.2f}, {-1, 0, 0});
    face({0.4f, -0.4f, 0}, {0, 0.8f, 0}, {0, 0, -1.2f}, {1, 0, 0});
    ModelTextureCPU t;
    t.width = t.height = 1;
    t.rgba = {170, 170, 170, 255};
    mp->textures.push_back(t);
    ModelMaterialCPU mat;
    mat.diffuseTex = 0;
    mp->materials.push_back(mat);
    mp->center[2] = -0.6f;
    mp->radius = 2.4f;
    return mp;
}

std::unique_ptr<r::PhotoShot> layers(const std::shared_ptr<const ModelPreview>& model, int w, int h, bool clear, bool floor = false) {
    std::string error;
    r::PhotoShot::Layered what;
    what.model = model;
    what.floor = floor;
    auto shot = r::PhotoShot::begin_layers(w, h, clear, 4, what, error);
    while (shot && !shot->done())
        if (!shot->step()) return nullptr;
    if (!shot) std::printf("  no layers: %s\n", error.c_str());
    return shot;
}

} // namespace

CM_TEST(photo, layers_are_the_photo_with_parts_of_its_light_off) {
    PhotoView view;
    if (!view.ok) SKIP_NO_DEVICE("no Direct3D 11 device");
    const auto model = box_on_a_plate();
    r::set_model(*model);
    r::home_view(4.0f / 3.0f);
    r::orbit(0.5f, 0.6f);
    const uint64_t key = r::picture_key();
    const r::PhotoPixels before = take(160, 120, false);

    auto shot = layers(model, 160, 120, false);
    CHECK(shot != nullptr);
    if (!shot) return;
    const auto scene = shot->scene();
    CHECK(scene && scene->meshes.size() == 1 && scene->key.size() == 3 && scene->tonemapped);
    const r::PhotoLayers l = shot->take_layers();
    CHECK(l.even.empty() && l.back.empty());
    uint64_t dark = 0, sky = 0, full = 0;
    for (const uint16_t v : l.dark) dark += v;
    for (const uint16_t v : l.sky) sky += v;
    for (const uint16_t v : l.full) full += v;
    std::printf("  dark %.2f, sky %.1f, full %.1f of 255\n", double(dark) / double(l.dark.size() * 4), double(sky) / double(l.dark.size() * 4),
                double(full) / double(l.dark.size() * 4));
    CHECK(double(dark) / double(l.dark.size() * 4) < 1.5);
    CHECK(sky > 10 * dark && full > sky);
    // Nothing of it stays behind in the view.
    CHECK_EQ(r::picture_key(), key);
    const r::PhotoPixels after = take(160, 120, false);
    CHECK(before.rgba == after.rgba);

    // With all of the light let through it is the photo again.
    if (!scene) return;
    r::soft::SoftLight::Setup setup;
    setup.width = 80;
    setup.height = 60;
    auto light = r::soft::SoftLight::make(scene, &l, setup);
    CHECK(light && light->add(16));
    if (!light) return;
    r::soft::Maps open = light->maps();
    for (size_t i = 0; i < open.light.size(); ++i) {
        const size_t c = i % r::soft::Maps::kChannels;
        open.light[i] = c < 3 || c == 6 || c == 7 ? 1.0f : 0.0f;
    }
    const auto off = [](const r::PhotoPixels& a, const r::PhotoPixels& b) {
        int most = 0;
        for (size_t i = 0; i < a.rgba.size() && a.rgba.size() == b.rgba.size(); ++i) most = std::max(most, std::abs(int(a.rgba[i]) - b.rgba[i]));
        return a.rgba.size() == b.rgba.size() ? most : 999;
    };
    CHECK(off(r::resolve_photo(light->compose(open, r::PhotoLayers(l))), before) <= 2);

    // With its own light: the lit top of the box as it was, the plate at the box's foot darker.
    const r::PhotoPixels lit = r::resolve_photo(light->compose(light->maps(), r::PhotoLayers(l)));
    int same = 0, darker = 0, lighter = 0;
    for (size_t i = 0; i < before.rgba.size() && lit.rgba.size() == before.rgba.size(); i += 4) {
        const int d = int(lit.rgba[i + 1]) - before.rgba[i + 1];
        (std::abs(d) <= 3 ? same : d < 0 ? darker : lighter)++;
    }
    std::printf("  %d as they were, %d darker, %d lighter\n", same, darker, lighter);
    CHECK(same > 160 * 120 / 2);
    CHECK(darker > 300);
}

CM_TEST(photo, layers_of_a_dark_sky_have_a_strong_one_for_bounced_light) {
    PhotoView view;
    if (!view.ok) SKIP_NO_DEVICE("no Direct3D 11 device");
    const auto model = box_on_a_plate();
    r::set_model(*model);
    r::set_ambient(0.05f);
    auto shot = layers(model, 64, 48, true, true);
    CHECK(shot && shot->scene());
    if (!shot || !shot->scene()) return;
    const auto s = shot->scene();
    CHECK(s->floor && std::fabs(s->even[0][3] - 0.275f) < 0.001f && s->sky[0][3] < 0.02f);
    const r::PhotoLayers l = shot->take_layers();
    CHECK(l.clear && !l.even.empty());
    CHECK(*std::max_element(l.even.begin(), l.even.end()) > *std::max_element(l.sky.begin(), l.sky.end()));
    r::set_mode(r::RenderMode::Wireframe);
    std::string error;
    r::PhotoShot::Layered what;
    what.model = model;
    CHECK(r::PhotoShot::begin_layers(64, 48, false, 4, what, error) == nullptr && !error.empty());
    r::set_mode(r::RenderMode::Full);   // the next test's view starts with these
    r::set_ambient(1.0f);
}

CM_TEST(photo, a_still_is_shown_until_it_is_taken_away) {
    PhotoView view;
    if (!view.ok) SKIP_NO_DEVICE("no Direct3D 11 device");
    const std::vector<uint8_t> before = window_frame();
    const uint64_t key = r::picture_key();
    r::PhotoPixels red;
    red.width = 200;
    red.height = 150;
    for (int i = 0; i < 200 * 150; ++i) red.rgba.insert(red.rgba.end(), {200, 10, 20, static_cast<uint8_t>(i % 200 < 100 ? 255 : 0)});
    r::set_still(&red);
    CHECK(r::has_still());
    CHECK_EQ(r::picture_key(), key);
    const std::vector<uint8_t> now = window_frame();
    CHECK(now.size() > 90000 && now[54 + 600 * 75] == 20 && now[54 + 600 * 75 + 2] == 200);
    CHECK(now.size() > 90000 && std::abs(now[54 + 600 * 75 + 599] - 26) <= 1);   // the backdrop where it is clear (0.10)
    CHECK(take(200, 150, false).rgba.size() > 0 && take(200, 150, false).rgba[1] != 10);   // a picture is of the model
    CHECK(window_frame() == now);
    r::set_still(nullptr);
    CHECK(window_frame() == before);
    r::orbit(0.1f, 0);
    CHECK(r::picture_key() != key);
}
