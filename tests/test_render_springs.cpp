/// @file
/// @brief Bones that swing, as drawn: in the model view (the orbit leaves them alone, the Move panel does
///        not, and it comes to rest) and on placed props (wind, distance, the switch, a clock that stands).

#include "test_framework.h"
#include "render_view_device.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/spring_view.h"
#include "castlemist/render/world_view.h"
#include "world_billboards.h"

#include <windows.h>

#include <array>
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
using castlemist::model::SpringBone;
using castlemist::model::SpringValue;

namespace {

/// A thick flag that sticks out along X from a pole, on a bone that swings: at rest it hangs along +Z, down.
ModelPreview flag(float wind = 0, float drag = 8) {
    ModelPreview mp;
    mp.joints.resize(2);
    mp.joints[0].name = "root";
    mp.joints[1].name = "flag";
    mp.joints[1].parent = 0;
    mp.joints[1].localPos[0] = mp.joints[1].pos[0] = 40;
    mp.joints[1].invWorld[12] = -40;
    auto s = std::make_shared<SpringBone>();
    s->bone = castlemist::model::tokenizeBoneName(std::string("flag"));
    s->flags = castlemist::model::kSpringCone;
    (*s)[SpringValue::Gravity] = 0.05f;
    (*s)[SpringValue::Drag] = drag;
    (*s)[SpringValue::Wind] = wind;
    (*s)[SpringValue::AngleStart] = (*s)[SpringValue::AngleStop] = 4;
    mp.joints[1].spring = std::move(s);
    ModelMeshCPU m;
    m.hasSkin = true;
    for (int i = 0; i < 8; ++i) {   // a box
        GVertex v{};
        v.px = i & 1 ? 60.0f : 20.0f;
        v.py = i & 2 ? 8.0f : -8.0f;
        v.pz = i & 4 ? 8.0f : -8.0f;
        v.ny = 1;
        v.tx = 1;
        v.bidx[0] = 1;
        v.bwt[0] = 1;
        m.vertices.push_back(v);
    }
    m.indices = {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5};
    const std::vector<uint32_t> outside = m.indices;
    for (size_t i = 0; i < outside.size(); i += 3) m.indices.insert(m.indices.end(), {outside[i], outside[i + 2], outside[i + 1]});
    m.vertexCount = 8;
    mp.meshes.push_back(std::move(m));
    mp.radius = 80;
    return mp;
}

/// Where the middle of what is drawn is, parts of the picture from its top left; {-1, -1}: nothing.
std::pair<double, double> middle() {
    const auto path = std::filesystem::temp_directory_path() / ("cm_springs_" + std::to_string(GetCurrentProcessId()) + ".bmp");
    r::save_screenshot(path.string().c_str());
    std::vector<uint8_t> b;
    {
        std::ifstream in(path, std::ios::binary);
        b.assign((std::istreambuf_iterator<char>(in)), {});
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    int w = 0, h = 0;
    if (b.size() < 54) return {-1, -1};
    std::memcpy(&w, &b[18], 4);
    std::memcpy(&h, &b[22], 4);
    const size_t stride = (size_t(w) * 3 + 3) & ~size_t(3);
    if (w <= 0 || h <= 0 || b.size() < 54 + stride * size_t(h)) return {-1, -1};
    const uint8_t* bg = &b[54 + stride * size_t(h - 1)];
    double x = 0, y = 0, n = 0;
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            const uint8_t* q = &b[54 + stride * size_t(j) + size_t(i) * 3];
            if (std::abs(q[0] - bg[0]) + std::abs(q[1] - bg[1]) + std::abs(q[2] - bg[2]) < 20) continue;
            x += i, y += h - 1 - j, ++n;
        }
    return n > 20 ? std::pair{x / n / w, y / n / h} : std::pair{-1.0, -1.0};
}

/// Draws until nothing moves, @p most milliseconds at most.
bool comes_to_rest(DWORD most) {
    for (const ULONGLONG end = GetTickCount64() + most; GetTickCount64() < end; Sleep(4)) {
        r::render();
        if (!r::moves_by_itself()) return true;
    }
    return false;
}

r::WorldCamera camera_at(float x) {
    r::WorldCamera c;
    c.pos[0] = x;
    c.pos[1] = c.pos[2] = 0;
    c.fwd[0] = 1;
    c.fwd[1] = c.fwd[2] = 0;
    return c;
}

} // namespace

CM_TEST(spring_view, the_model_hangs_and_only_its_own_movement_swings_it) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_springs";
    RegisterClassA(&wc);
    HWND wnd = CreateWindowExA(0, wc.lpszClassName, "springs test", WS_POPUP, 0, 0, 240, 240, nullptr, nullptr, wc.hInstance, nullptr);
    if (!wnd) SKIP_NO_DEVICE("no window");
    r::View* view = r::create_view();
    {
        r::ViewScope scope(view);
        if (!r::initialize(wnd)) {
            DestroyWindow(wnd);
            SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
        }
        r::set_show_grid(false);
        r::set_mode(r::RenderMode::Plain);
        r::set_model(flag());
        r::home_view(1);
        CHECK(r::has_springs());
        CHECK(r::springs_swing());
        r::render();
        CHECK_FALSE(r::moves_by_itself());        // it hangs from the first picture on: nobody sees it fall
        const auto hangs = middle();
        r::set_springs_swing(false);
        r::render();
        const auto made = middle();
        CHECK_FALSE(r::moves_by_itself());
        r::set_springs_swing(true);
        r::render();
        const auto again = middle();
        std::printf("    hangs at %.2f %.2f, made at %.2f %.2f\n", hangs.first, hangs.second, made.first, made.second);
        CHECK(hangs.first >= 0 && made.first >= 0);
        CHECK(hangs.second > made.second + 0.05);
        CHECK_NEAR(again.second, hangs.second, 0.01);

        r::orbit(0.9f, 0.2f);                     // the camera goes round it
        r::render();
        CHECK_FALSE(r::moves_by_itself());

        const float to[3] = {0, 30, 0}, turn[3] = {0, 0, 0}, size[3] = {1, 1, 1};
        r::set_object_transform(to, turn, size);  // the Move panel
        r::render();
        CHECK(r::moves_by_itself());
        CHECK(comes_to_rest(8000));

        // A clip that pushes the pole aside, there and back. What is held by hand holds at once.
        ModelPreview moves = flag();
        castlemist::granny::Anim push;
        push.valid = true;
        push.name = "push";
        push.duration = 1;
        castlemist::granny::Track t;
        t.name = "root";
        t.pos.fmt = castlemist::granny::F_Constant32f;
        t.pos.degree = 1;
        t.pos.dim = 3;
        t.pos.knots = {0.0f, 0.2f, 0.4f, 1.0f};
        t.pos.controls = {0, 0, 0, 0, 60, 0, 0, 0, 0, 0, 0, 0};
        push.tracks.push_back(std::move(t));
        moves.animClips.push_back(std::move(push));
        r::set_object_transform(turn, turn, size);
        r::set_model(moves);
        r::home_view(1);
        r::set_animation(0);
        r::set_playing(true);
        for (int i = 0; i < 60; ++i, Sleep(5)) r::render();
        r::set_playing(false);
        r::render();
        CHECK(r::moves_by_itself());              // paused: it swings out
        r::set_anim_time(0.1f);
        r::render();
        CHECK_FALSE(r::moves_by_itself());        // a chosen frame
        const auto held = middle();
        r::render();
        CHECK(middle() == held);
        r::set_model(moves);
        r::home_view(1);
        r::set_animation(0);
        r::set_playing(false);
        r::set_anim_time(0.1f);
        r::render();
        CHECK(middle() == held);                  // the same however it got there
        r::set_model(ModelPreview{});
        CHECK_FALSE(r::has_springs());
    }
    r::destroy_view(view);
    DestroyWindow(wnd);
}

CM_TEST(spring_view, placed_props_swing_in_the_wind_each_for_itself) {
    r::WorldBillboards b;
    b.reset(2);
    const ModelPreview light = flag(1), heavy = flag(0);   // borrowed
    CHECK(b.set(0, light));
    CHECK(b.set(1, heavy));
    const float still[3] = {0, 0, 0}, windy[3] = {0, 600, 0};
    r::Mat4 here = r::identity(), there = r::identity();
    there.m[13] = 200;
    const auto palette = [&](uint32_t m, const r::Mat4& world) {
        std::vector<float> out;
        CHECK_EQ(b.append(m, -1, nullptr, 0, world, out), size_t{2});
        return out;
    };
    // The middle of the flag (40, 0, 0) through the second matrix.
    const auto at = [](const std::vector<float>& p) {
        const float* m = &p[16];
        return std::array{40 * m[0] + m[12], 40 * m[1] + m[13], 40 * m[2] + m[14]};
    };
    b.begin_frame(camera_at(-300), 10, still);
    const auto calm = at(palette(0, here));
    CHECK_NEAR(calm[2], 40.0f, 0.3f);
    CHECK_EQ(b.swung(), 1);
    CHECK_FALSE(b.swinging());
    b.begin_frame(camera_at(-300), 10.02, still);
    palette(0, here), palette(0, here);          // two passes of one frame
    CHECK_EQ(b.swung(), 0);
    double clock = 10;
    for (int i = 0; i < 300; ++i) {
        b.begin_frame(camera_at(-300), clock += 1.0 / 60, windy);
        palette(0, here), palette(0, there), palette(1, here);
    }
    CHECK(b.swinging());                         // this wind may change: look again
    const auto blown = at(palette(0, here));
    CHECK(blown[1] > 5);
    CHECK_NEAR(std::hypot(blown[0], blown[1], blown[2]), 40.0f, 0.1f);
    CHECK_NEAR(at(palette(1, here))[1], 0.0f, 0.1f);           // this one has no wind of its own
    b.begin_frame(camera_at(-300), clock, windy);              // Motion off: the clock stands
    const auto held = at(palette(0, here));
    CHECK_EQ(b.swung(), 0);
    for (int k = 0; k < 3; ++k) CHECK_NEAR(held[static_cast<size_t>(k)], blown[static_cast<size_t>(k)], 1e-3f);

    b.begin_frame(camera_at(-900000), clock += 1, windy);      // so far off that nobody sees it
    const auto distant = at(palette(0, here));
    CHECK_NEAR(distant[0], 40.0f, 1e-3f);
    CHECK_EQ(b.swung(), 0);
    CHECK_FALSE(b.swinging());

    r::set_springs_swing(false);
    b.begin_frame(camera_at(-300), clock += 1, windy);
    CHECK_NEAR(at(palette(0, here))[0], 40.0f, 1e-3f);
    r::set_springs_swing(true);

    const float centre[3] = {40, 0, 0};
    CHECK(r::WorldBillboards::reach(flag(), centre) >= 40 + 40);   // it can swing to the other side
}
