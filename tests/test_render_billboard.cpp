/// @file
/// @brief Bones that turn to the camera, as drawn: a thin card in the model view and in the Map Window.
///
/// The device tests run on hidden windows; only a machine with no D3D11 device skips them.

#include "test_framework.h"
#include "render_view_device.h"

#include "castlemist/extract/billboard_pose.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_view.h"
#include "world_billboards.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace r = castlemist::render;
namespace ex = castlemist::extract;

namespace {

struct Window {
    HWND h = nullptr;
    Window(int w, int t) {
        WNDCLASSA wc{};
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "cm_test_billboard";
        RegisterClassA(&wc);   // fails harmlessly when already registered
        h = CreateWindowExA(0, wc.lpszClassName, "billboard test", WS_POPUP, 0, 0, w, t, nullptr, nullptr, wc.hInstance, nullptr);
    }
    ~Window() { if (h) DestroyWindow(h); }
};

/// A square card without thickness in the XZ plane, seen from both sides, on bone 1 of two. Its Y is the
/// way it faces, as the game's cards are made.
ModelPreview card(uint8_t kind, float half) {
    ModelPreview mp;
    mp.joints.resize(2);
    mp.joints[0].name = "root";
    mp.joints[1].name = "card";
    mp.joints[1].parent = 0;
    mp.joints[1].billboard = kind;
    ModelMeshCPU m;
    m.hasSkin = true;
    for (const auto& [x, z] : {std::pair{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}) {
        GVertex v{};
        v.px = half * x;
        v.pz = half * z;
        v.ny = 1;
        v.tx = 1;
        v.bidx[0] = 1;
        v.bwt[0] = 1;
        m.vertices.push_back(v);
    }
    m.indices = {0, 1, 2, 0, 2, 3, 2, 1, 0, 3, 2, 0};
    m.vertexCount = 4;
    mp.meshes.push_back(std::move(m));
    mp.radius = 1.5f * half;
    return mp;
}

struct Picture { int w = 0, h = 0; std::vector<uint8_t> px; };

template <class Save>
Picture picture(Save&& save) {
    const auto path = std::filesystem::temp_directory_path() / ("cm_billboard_" + std::to_string(GetCurrentProcessId()) + ".bmp");
    save(path.string());
    Picture p;
    {
        std::ifstream in(path, std::ios::binary);
        std::vector<uint8_t> b((std::istreambuf_iterator<char>(in)), {});
        if (b.size() >= 54) {
            std::memcpy(&p.w, &b[18], 4);
            std::memcpy(&p.h, &b[22], 4);
            p.px.assign(b.begin() + 54, b.end());
        }
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return p;
}

/// Pixels of columns [@p from, @p to) (parts of the width) that differ from the picture's top left one.
int covered(const Picture& p, double from = 0, double to = 1) {
    const size_t stride = (size_t(p.w) * 3 + 3) & ~size_t(3);
    if (p.w <= 0 || p.h <= 0 || p.px.size() < stride * size_t(p.h)) return -1;
    const uint8_t* bg = &p.px[stride * size_t(p.h - 1)];
    int n = 0;
    for (int y = 0; y < p.h; ++y)
        for (int x = int(from * p.w); x < int(to * p.w); ++x) {
            const uint8_t* q = &p.px[stride * size_t(y) + size_t(x) * 3];
            if (std::abs(q[0] - bg[0]) > 6 || std::abs(q[1] - bg[1]) > 6 || std::abs(q[2] - bg[2]) > 6) ++n;
        }
    return n;
}

castlemist::world::WorldScene scene_of(const std::vector<std::pair<float, float>>& turn_and_y) {
    castlemist::world::WorldScene s;
    s.models.push_back({4321});
    for (const auto& [degrees, y] : turn_and_y) {
        castlemist::world::PropInstance p;
        p.model = 0;
        const float a = degrees * 3.14159265f / 180;
        p.world[0] = p.world[5] = std::cos(a);
        p.world[1] = std::sin(a);
        p.world[4] = -p.world[1];
        p.world[10] = p.world[15] = 1;
        p.world[13] = y;
        p.world[14] = -500;
        s.props.push_back(p);
    }
    return s;
}

/// Level, 600 away from (0, 0, -500), looking @p degrees round from +X.
r::WorldCamera level_camera(float degrees) {
    r::WorldCamera c;
    const float a = degrees * 3.14159265f / 180;
    c.pos[0] = -600 * std::cos(a);
    c.pos[1] = -600 * std::sin(a);
    c.pos[2] = -500;
    c.fwd[0] = std::cos(a);
    c.fwd[1] = std::sin(a);
    c.fwd[2] = 0;
    c.farDist = 5000;
    return c;
}

r::WorldModelLoad load_of(const ModelPreview& m) {
    auto p = std::make_shared<const ModelPreview>(m);
    auto prep = r::prepare_world_model_shared(*p, true);
    return r::WorldModelLoad(0u, std::move(p), std::move(prep));
}

} // namespace

// The card is as wide from every side in every look that needs no game shader; without the mark it is gone edge-on.
CM_TEST(billboard_view, a_card_faces_the_model_view_from_every_side) {
    Window wnd(240, 240);
    if (!wnd.h) SKIP_NO_DEVICE("no window");
    r::View* view = r::create_view();
    {
        r::ViewScope scope(view);
        if (!r::initialize(wnd.h)) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
        r::set_show_grid(false);
        const auto count = [](float yaw, float pitch) {
            r::reset_view();
            r::orbit(yaw, 0);
            r::orbit(0, pitch);
            return covered(picture([](const std::string& p) { r::save_screenshot(p.c_str()); }));
        };
        for (const r::RenderMode mode : {r::RenderMode::Full, r::RenderMode::Plain, r::RenderMode::Wireframe}) {
            r::set_mode(mode);
            r::set_model(card(ex::kBillboardFull, 1));
            const int front = count(0, 0);
            std::vector<int> seen;
            for (const auto& [yaw, pitch] : {std::pair{0.8f, 0.0f}, {1.5708f, 0.0f}, {3.0f, 0.4f}, {-1.2f, -1.1f}, {0.0f, 1.5708f}, {0.3f, 0.7f}})
                seen.push_back(count(yaw, pitch));
            std::printf("    mode %d: %d px;", int(mode), front);
            for (const int n : seen) std::printf(" %d", n);
            std::printf("\n");
            CHECK(front > 300);
            // In wire a turned line covers other pixels, and the card may roll in the picture.
            const double slack = mode == r::RenderMode::Wireframe ? 0.35 : 0.04;
            for (const int n : seen) CHECK(std::abs(n - front) <= slack * front);
        }
        r::set_mode(r::RenderMode::Plain);
        r::set_model(card(0, 1));
        int most = 0, least = 1 << 30;
        for (const float yaw : {0.0f, 0.7854f, 1.5708f})
            for (const float pitch : {0.0f, 0.7854f, 1.5708f}) {
                const int n = count(yaw, pitch);
                most = std::max(most, n);
                least = std::min(least, n);
            }
        std::printf("    without the mark: %d to %d px\n", least, most);
        CHECK(least * 10 < most);
    }
    r::destroy_view(view);
}

// Two cards of one model, each placed another way, from three sides: both face the camera, in one draw.
CM_TEST(billboard_view, placed_cards_face_the_map_camera) {
    Window wnd(320, 160);
    r::WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    int first = 0;
    for (const uint8_t kind : {ex::kBillboardFull, ex::kBillboardUpright}) {
        v.set_world(scene_of({{0, 0}, {37, 0}}));
        v.add_models({load_of(card(kind, 60))});
        for (const float side : {0.0f, 90.0f, 215.0f}) {
            r::WorldCamera cam = level_camera(side);
            const auto shot = [&] {
                v.render(cam);
                return picture([&](const std::string& p) { CHECK(v.save_screenshot(p.c_str())); });
            };
            // Both stand in one place, so what is seen is one card's square or more than it.
            const int n = covered(shot());
            CHECK(n > 400);
            CHECK_EQ(v.stats().billboards, 2);
            CHECK_EQ(v.stats().draws, 1);
            v.set_shading(r::WorldShading::Geometry);   // this one shows the model as it was made
            v.render(cam);
            CHECK_EQ(v.stats().billboards, 0);
            v.set_shading(r::WorldShading::Materials);
            std::printf("    kind %d from %.0f: %d px\n", kind, side, n);
            if (!first) first = n;
            CHECK(std::abs(n - first) <= first / 20);
        }
    }
}

// Side by side, one turned a quarter: each covers what the other does, though their skins share one draw.
CM_TEST(billboard_view, each_placed_card_has_its_own_turn) {
    Window wnd(320, 160);
    r::WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    const r::WorldCamera cam = level_camera(0);
    const auto halves = [&](uint8_t kind) {
        v.set_world(scene_of({{0, -150}, {90, 150}}));
        v.add_models({load_of(card(kind, 60))});
        v.render(cam);
        const Picture p = picture([&](const std::string& f) { CHECK(v.save_screenshot(f.c_str())); });
        return std::pair{covered(p, 0, 0.5), covered(p, 0.5, 1)};
    };
    const auto turned = halves(ex::kBillboardFull);
    CHECK_EQ(v.stats().billboards, 2);
    CHECK_EQ(v.stats().draws, 1);
    const auto plain = halves(0);
    CHECK_EQ(v.stats().billboards, 0);
    std::printf("    turned %d and %d px, without the mark %d and %d px\n", turned.first, turned.second, plain.first, plain.second);
    CHECK(turned.first > 200);
    CHECK(std::abs(turned.first - turned.second) <= turned.first / 20);
    CHECK(std::min(plain.first, plain.second) * 3 < std::max(plain.first, plain.second));   // one is all but edge-on
}

// How far the turns can carry a model: what the Map Window looks for before it leaves a prop out.
CM_TEST(billboard_view, the_reach_of_a_card) {
    const float middle[3] = {0, 0, 0}, aside[3] = {3, 0, 0};
    CHECK_EQ(r::WorldBillboards::reach(card(0, 1), middle), 0.0f);
    ModelPreview m = card(ex::kBillboardFull, 1);
    const float corner = std::sqrt(2.0f);
    CHECK_NEAR(r::WorldBillboards::reach(m, middle), corner, 1e-5f);     // about its own middle: no farther than it was
    CHECK_NEAR(r::WorldBillboards::reach(m, aside), 3 + corner, 1e-5f);
    m.joints[0].billboard = ex::kBillboardUpright;                       // turned by a bone 5 off, too
    m.joints[0].pos[0] = 5;
    CHECK_NEAR(r::WorldBillboards::reach(m, middle), 5 + 5 + corner, 1e-5f);
}

CM_TEST(billboard_view, a_model_without_the_mark_costs_nothing) {
    r::WorldBillboards b;
    b.reset(2);
    CHECK_FALSE(b.set(0, card(0, 1)));
    const ModelPreview marked = card(ex::kBillboardFull, 1);
    CHECK(b.set(1, marked));
    CHECK_FALSE(b.set(2, marked));   // past the list
    const float still[3] = {0, 0, 0};
    b.begin_frame(level_camera(0), 0, still);
    std::vector<float> out;
    const auto identity = r::identity();
    CHECK_EQ(b.append(0, 0, nullptr, 0, identity, out), size_t{0});
    CHECK(out.empty());
    CHECK_EQ(b.append(1, -1, nullptr, 0, identity, out), size_t{2});
    CHECK_EQ(b.append(1, -1, nullptr, 0, identity, out), size_t{2});
    CHECK_EQ(out.size(), size_t{64});
    CHECK(std::memcmp(&out[0], &out[32], 32 * sizeof(float)) == 0);
    for (int i = 0; i < 16; ++i) CHECK_NEAR(out[i], i % 5 == 0 ? 1.0f : 0.0f, 1e-6f);   // the root stays
    // Looking along +X the card's Y goes to -X (row vectors: the second row).
    CHECK_NEAR(out[16 + 4], -1.0f, 1e-5f);
    CHECK_NEAR(out[16 + 5], 0.0f, 1e-5f);
}
