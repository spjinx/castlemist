/// @file
/// @brief Photo mode's picture (castlemist/render/photo.h) of a made-up model: its size, its
///        clear background over black, white and red, and a view that stays as it was.

#include "test_framework.h"

#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/photo.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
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
