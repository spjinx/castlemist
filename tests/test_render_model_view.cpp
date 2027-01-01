/// @file
/// @brief Tests of model views (castlemist/render/model_view.h): a second view of the model
///        renderer has its own state, the main view is untouched by it, and the list of
///        that state (detail/view_state.h) names every variable of detail/state.h.
///
/// The device tests run on hidden windows; only a machine with no D3D11 device (hardware
/// or WARP) skips them.

#include "test_framework.h"

#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "detail/view_state.h"

#include <d3d11.h>
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace r = castlemist::render;

namespace {

bool view_have_device() {
    for (D3D_DRIVER_TYPE t : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        ID3D11Device* dev = nullptr;
        if (SUCCEEDED(D3D11CreateDevice(nullptr, t, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, nullptr))) {
            dev->Release();
            return true;
        }
    }
    return false;
}

HWND view_window(int w, int h) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_model_view";
    RegisterClassA(&wc);   // fails harmlessly when already registered
    return CreateWindowExA(0, wc.lpszClassName, "model view test", WS_POPUP, 0, 0, w, h, nullptr, nullptr, wc.hInstance,
                           nullptr);
}

/// A square facing the camera, half-size @p half, centred on the origin.
ModelPreview square_model(float half) {
    ModelMeshCPU m;
    const float xy[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (const auto& p : xy) {
        GVertex v{};
        v.px = p[0] * half;
        v.py = p[1] * half;
        v.nz = -1.0f;
        m.vertices.push_back(v);
    }
    m.indices = {0, 1, 2, 0, 2, 3};
    m.vertexCount = 4;
    ModelPreview mp;
    mp.meshes.push_back(std::move(m));
    mp.radius = 1.5f;   // the same framing for every size, so a bigger square covers more pixels
    return mp;
}

/// How many pixels of the current view's frame differ from its top-left (background) pixel.
int covered_pixels() {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("cm_test_model_view_" + std::to_string(GetCurrentProcessId()));
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path path = dir / "frame.bmp";
    r::save_screenshot(path.string().c_str());
    std::vector<uint8_t> bmp;
    if (FILE* fp = std::fopen(path.string().c_str(), "rb")) {
        uint8_t buf[4096];
        size_t got;
        while ((got = std::fread(buf, 1, sizeof buf, fp)) > 0) bmp.insert(bmp.end(), buf, buf + got);
        std::fclose(fp);
    }
    std::filesystem::remove_all(dir, ec);
    if (bmp.size() < 54) return -1;
    int32_t w = 0, h = 0;
    std::memcpy(&w, bmp.data() + 18, 4);
    std::memcpy(&h, bmp.data() + 22, 4);
    const size_t stride = (size_t(w) * 3 + 3) & ~size_t(3);
    if (w <= 0 || h <= 0 || bmp.size() < 54 + stride * size_t(h)) return -1;
    const uint8_t* bg = bmp.data() + 54 + stride * size_t(h - 1);   // the top row is the last one stored
    int n = 0;
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = bmp.data() + 54 + stride * size_t(y);
        for (int x = 0; x < w; ++x)
            if (std::abs(row[x * 3] - bg[0]) > 3 || std::abs(row[x * 3 + 1] - bg[1]) > 3 || std::abs(row[x * 3 + 2] - bg[2]) > 3)
                ++n;
    }
    return n;
}

/// The names state.h declares as `inline` variables that are not constexpr.
std::set<std::string> state_h_variables() {
    std::set<std::string> out;
    std::ifstream in(std::filesystem::path(CM_TEST_DATA_DIR) / ".." / ".." / "src" / "render" / "detail" / "state.h");
    const std::regex function(R"(^inline\s+[\w:<>\*, ]+\s+\w+\s*\()");
    const std::regex declarator(R"(\b(g_\w+)\s*(\[[^\]]*\])?\s*(=|;|,|\{))");
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("inline ", 0) != 0) continue;
        const std::string code = line.substr(0, line.find("//"));
        if (code.substr(0, code.find('=')).find("constexpr") != std::string::npos) continue;
        if (std::regex_search(code, function)) continue;
        for (std::sregex_iterator it(code.begin(), code.end(), declarator), end; it != end; ++it) out.insert((*it)[1]);
    }
    return out;
}

} // namespace

// A variable of the renderer's state that the list leaves out would be shared by every view:
// a preview's model, camera or device handle showing up in the main view.
CM_TEST(model_view, the_list_names_every_state_variable) {
    const std::set<std::string> declared = state_h_variables();
    CHECK(declared.size() > 100);   // the file was found and read
    size_t n = 0;
    const char* const* names = r::view_state_names(n);
    std::set<std::string> listed(names, names + n);
    CHECK_EQ(listed.size(), n);   // no name twice
    for (const std::string& v : declared)
        if (!listed.count(v)) {
            std::fprintf(stderr, "detail/state.h declares %s, which detail/view_state.h does not list\n", v.c_str());
            CHECK(listed.count(v) == 1);
        }
    for (const std::string& v : listed)
        if (!declared.count(v)) {
            std::fprintf(stderr, "detail/view_state.h lists %s, which detail/state.h does not declare\n", v.c_str());
            CHECK(declared.count(v) == 1);
        }
}

// What opens a quarter turn further: hand-held things stored end-on or edge-on, nothing else.
CM_TEST(model_view, side_on_start_is_for_weapons_and_shields) {
    CHECK(r::opens_on_its_side(6.0f, 60.0f, 12.0f));             // a sword along Y
    CHECK(r::opens_on_its_side(8.0f, 40.0f, 45.0f));             // a shield flat in X
    CHECK_FALSE(r::opens_on_its_side(100.0f, 100.0f, 2.0f));     // a rug
    CHECK_FALSE(r::opens_on_its_side(40.0f, 20.0f, 75.0f));      // a character
    CHECK_FALSE(r::opens_on_its_side(20.0f, 900.0f, 60.0f));     // a wall
    CHECK_FALSE(r::opens_on_its_side(0.0f, 0.0f, 0.0f));
    CHECK(r::home_look_down(100.0f, 100.0f, 2.0f) > 0.0f);       // the rug is seen from above
    CHECK_EQ(r::home_look_down(40.0f, 20.0f, 75.0f), 0.0f);
}

// A view's camera is read and put back: set_model() resets it, and a preview that shows
// the same subject composed anew keeps the orbit and the zoom the user left.
CM_TEST(model_view, a_camera_is_read_and_put_back) {
    const r::Camera main_before = r::camera();
    r::View* view = r::create_view();
    {
        r::ViewScope scope(view);
        const r::Camera home = r::camera();
        r::orbit(0.5f, -0.25f);
        r::zoom(1.5f);
        const r::Camera turned = r::camera();
        CHECK(std::memcmp(&home, &turned, sizeof home) != 0);
        CHECK_NEAR(turned.distance, home.distance * 1.5f, 1e-5f);
        r::reset_view();
        const r::Camera reset = r::camera();
        CHECK(std::memcmp(&home, &reset, sizeof home) == 0);
        r::set_camera(turned);
        const r::Camera back = r::camera();
        CHECK(std::memcmp(&back, &turned, sizeof back) == 0);
    }
    const r::Camera main_after = r::camera();
    CHECK(std::memcmp(&main_before, &main_after, sizeof main_before) == 0);   // the main view's own
    CHECK(r::camera_fov_y() > 0.1f && r::camera_fov_y() < 3.0f);
    r::destroy_view(view);
}

// A model loaded before its view has a size is framed again when it gets one, but only while the
// camera is where the home view left it.
CM_TEST(model_view, the_home_view_follows_the_window_until_it_is_turned) {
    if (!view_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    HWND wnd = view_window(300, 300);
    r::View* view = r::create_view();
    {
        r::ViewScope scope(view);
        CHECK(r::initialize(wnd));
        CHECK_FALSE(r::refit_home_view(1.0f));   // no home view yet
        r::set_model(square_model(1.0f));
        r::home_view(2.0f);
        const float wide = r::camera().distance;
        CHECK(r::refit_home_view(0.4f));
        const float narrow = r::camera().distance;
        CHECK(narrow > 1.3f * wide);
        CHECK(r::refit_home_view(2.0f));
        CHECK_NEAR(r::camera().distance, wide, 1e-5f);
        // The model drawn again with the camera kept (a collision file's picks): it goes on following.
        const r::Camera kept = r::camera();
        r::set_model(square_model(1.0f));
        r::home_view(2.0f);
        r::set_camera(kept);
        CHECK(r::refit_home_view(0.4f));
        CHECK_NEAR(r::camera().distance, narrow, 1e-5f);
        r::home_view(2.0f);
        r::zoom(0.5f);
        CHECK_FALSE(r::refit_home_view(0.4f));
        CHECK_NEAR(r::camera().distance, 0.5f * wide, 1e-5f);
        r::home_view(2.0f);
        r::orbit(0.3f, 0.0f);
        CHECK_FALSE(r::refit_home_view(0.4f));
        r::reset_view();   // not a home view: a map, a scene
        CHECK_FALSE(r::refit_home_view(0.4f));
    }
    r::destroy_view(view);
    DestroyWindow(wnd);
}

// Settings: a new view starts from the renderer's defaults whatever the main view was set
// to, keeps its own between scopes, and leaves the main view's as they were.
CM_TEST(model_view, settings_belong_to_their_view) {
    CHECK(r::current_view() == nullptr);
    const float main_light = r::light_intensity();
    const bool main_grid = r::show_grid();
    r::set_light_intensity(2.5f);
    r::set_show_grid(false);
    r::set_mode(r::RenderMode::Plain);

    r::View* a = r::create_view();
    r::View* b = r::create_view();
    {
        r::ViewScope scope(a);
        CHECK(r::current_view() == a);
        CHECK_NEAR(r::light_intensity(), 1.0f, 1e-6f);   // the defaults, not the main view's
        CHECK(r::show_grid());
        CHECK(r::lightprepass());
        CHECK(r::preview_rig());
        r::set_light_intensity(0.25f);
        r::set_show_skeleton(true);
        CHECK(!r::grid_under_feet());
        r::set_grid_under_feet(true);   // this view's floor only
        {
            r::ViewScope inner(b);   // scopes nest
            CHECK(r::current_view() == b);
            CHECK_NEAR(r::light_intensity(), 1.0f, 1e-6f);
            CHECK(!r::grid_under_feet());
            r::set_light_intensity(4.0f);
            {
                r::ViewScope main_again(nullptr);
                CHECK(r::current_view() == nullptr);
                CHECK_NEAR(r::light_intensity(), 2.5f, 1e-6f);
            }
            CHECK(r::current_view() == b);
            CHECK_NEAR(r::light_intensity(), 4.0f, 1e-6f);
        }
        CHECK(r::current_view() == a);
        CHECK_NEAR(r::light_intensity(), 0.25f, 1e-6f);
        r::ViewScope same(a);   // the current view again: nothing changes
        CHECK_NEAR(r::light_intensity(), 0.25f, 1e-6f);
    }
    CHECK(r::current_view() == nullptr);
    CHECK_NEAR(r::light_intensity(), 2.5f, 1e-6f);
    CHECK(!r::show_grid());
    CHECK(!r::grid_under_feet());
    {
        r::ViewScope scope(a);
        CHECK_NEAR(r::light_intensity(), 0.25f, 1e-6f);   // kept between scopes
        CHECK(r::grid_under_feet());
    }
    r::destroy_view(a);
    r::destroy_view(b);
    r::destroy_view(nullptr);
    CHECK(r::current_view() == nullptr);
    CHECK_NEAR(r::light_intensity(), 2.5f, 1e-6f);

    r::set_light_intensity(main_light);
    r::set_show_grid(main_grid);
    r::set_mode(r::RenderMode::Full);
}

// Parts: a mesh follows the bone it names through the clip and at rest, a picked part stays as
// picked, and what is hidden is in no draw mode. The playback speed is one view's own.
CM_TEST(model_view, parts_follow_the_clip_and_the_picks) {
    if (!view_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    HWND wnd = view_window(200, 200);
    r::View* view = r::create_view();
    {
        r::ViewScope scope(view);
        CHECK(r::initialize(wnd));
        r::set_show_grid(false);
        r::set_gizmo_mode(r::GizmoMode::None);
        ModelPreview mp = square_model(0.4f);                // small, always there
        mp.meshes.push_back(square_model(1.0f).meshes[0]);   // big, on bone 7
        mp.meshes[0].sourceIndex = 0;
        mp.meshes[1].sourceIndex = 4;
        mp.meshes[1].visBone = 7;
        castlemist::granny::Anim rest, swap;
        rest.name = "zeropose";
        swap.name = "swap";
        rest.valid = swap.valid = true;
        rest.duration = 0.1f;
        swap.duration = 2.0f;
        mp.animClips = {rest, swap};
        mp.animClipVis = {{{7, {0.0f}}}, {{7, {1.0f}}}};   // hidden at rest; gone after 1 s of "swap"
        r::set_model(mp);
        for (r::RenderMode mode : {r::RenderMode::Full, r::RenderMode::Plain, r::RenderMode::Wireframe}) {
            r::set_mode(mode);
            r::set_animation(-1);
            const int small = covered_pixels();
            r::set_animation(1);
            const int big = covered_pixels();
            CHECK(small > 0);
            CHECK(big > small * 3 / 2);
            r::set_anim_time(1.5f);
            CHECK_EQ(covered_pixels(), small);
            r::set_part_shown(1, true);
            CHECK_EQ(covered_pixels(), big);
            CHECK(r::part_picked(1) && !r::part_picked(0));
            r::reset_parts();
            CHECK_EQ(covered_pixels(), small);
            r::set_anim_time(0.5f);   // scrubbed back
            CHECK_EQ(covered_pixels(), big);
        }
        // Two clips at once, "Move" and its kind: the stronger one's word.
        {
            const auto clips = std::make_shared<std::vector<castlemist::granny::Anim>>(mp.animClips);
            const auto parts = std::make_shared<std::vector<castlemist::extract::ClipVisTracks>>(mp.animClipVis);
            r::set_animation(-1);
            r::begin_pose_mix(clips, parts);
            r::set_pose_mix({{0, 0, 0.6f, false}, {1, 0.5f, 0.4f, false}}, 0, 0);
            CHECK(!r::part_shown(1));
            r::set_pose_mix({{0, 0, 0.4f, false}, {1, 0.5f, 0.6f, false}}, 0, 0);
            CHECK(r::part_shown(1));
            r::set_pose_mix({{0, 0, 0.4f, false}, {1, 1.5f, 0.6f, false}}, 0, 0);
            CHECK(!r::part_shown(1));
            r::end_pose_mix();
            r::set_animation(1);
            r::set_anim_time(0.5f);
        }
        CHECK_EQ(r::part_slot(1), 4u);
        CHECK(r::part_shown(1));
        CHECK_EQ(r::shown_numbers().triangles, 4ll);
        r::set_part_shown(1, false);
        CHECK_EQ(r::shown_numbers().triangles, 2ll);
        CHECK(r::submesh_visible(1));   // that is the LOD view's word
        CHECK(r::animation_has_motion(1));
        CHECK(!r::animation_has_motion(0));
        CHECK_EQ(r::first_motion_animation(), 1);
        // Play starts with an own clip that moves bones, not with one that only fades the model.
        castlemist::granny::Anim fade = swap, walk = swap;
        walk.tracks.emplace_back().pos.dim = 3;
        walk.tracks[0].pos.fmt = castlemist::granny::F_K32fC32f;
        walk.tracks[0].pos.degree = 1;
        walk.tracks[0].pos.knots = {0.0f, 1.0f};
        walk.tracks[0].pos.controls = {0, 0, 0, 1, 0, 0};
        fade.tracks = walk.tracks;   // moves too little to see, as 118599's "Invis"
        fade.tracks[0].pos.controls = {0, 0, 0, 0.05f, 0, 0};
        ModelMatConstAnimCPU out;
        out.hasTrack = true;
        out.curve.dim = 1;
        out.curve.knots = {0.0f, 1.0f};
        out.curve.controls = {1, 0};
        mp.animClips = {rest, fade, walk, walk};
        mp.animClipVis.clear();
        mp.animClipConsts = {{}, {out}, {}, {}};
        r::set_model(mp);
        CHECK_EQ(r::first_motion_animation(), 1);
        CHECK_EQ(r::first_motion_animation(3), 2);
        CHECK_EQ(r::first_motion_animation(2), 1);   // a borrowed clip never goes before an own one
        r::set_playback_speed(2.0f);
        CHECK_NEAR(r::playback_speed(), 2.0f, 1e-6f);
    }
    CHECK_NEAR(r::playback_speed(), 1.0f, 1e-6f);   // the main view's
    r::destroy_view(view);
    DestroyWindow(wnd);
}

// Twice the speed is twice the way in the same time, once and not twice over, in that view only.
CM_TEST(model_view, playback_speed_is_the_views_own) {
    if (!view_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    HWND wa = view_window(64, 64), wb = view_window(64, 64);
    r::View *a = r::create_view(), *b = r::create_view();
    ModelPreview mp = square_model(1.0f);
    mp.meshes[0].visBone = 7;
    castlemist::granny::Anim clip;
    clip.valid = true;
    clip.duration = 60.0f;
    mp.animClips = {clip};
    mp.animClipVis = {{{7, {30.0f}}}};
    const auto start = [&](r::View* v, HWND w, float speed) {
        r::ViewScope scope(v);
        CHECK(r::initialize(w));
        r::set_model(mp);
        r::set_animation(0);
        r::set_playback_speed(speed);
        r::set_playing(true);
    };
    const auto time = [](r::View* v) {
        r::ViewScope scope(v);
        r::render();
        return r::anim_time();
    };
    start(a, wa, 1.0f);
    start(b, wb, 2.0f);
    // The first picture is not timed: the driver may still be compiling the shaders for it.
    (void)time(a);
    (void)time(b);
    const float a0 = time(a), b0 = time(b);
    for (int i = 0; i < 10; ++i) {
        Sleep(30);
        (void)time(a);
        (void)time(b);
    }
    const float da = time(a) - a0, db = time(b) - b0;
    std::printf("  %.3f s at 1x, %.3f s at 2x\n", da, db);
    CHECK(da > 0.25f);
    CHECK_NEAR(db / da, 2.0f, 0.2f);
    for (r::View* v : {a, b}) r::destroy_view(v);
    DestroyWindow(wa);
    DestroyWindow(wb);
}

// Two views, two windows, two models: each draws its own model with its own camera, and
// neither's frame changes when the other loads, turns or drops a model.
CM_TEST(model_view, each_view_draws_its_own_model) {
    if (!view_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    HWND main_wnd = view_window(320, 240);
    HWND tool_wnd = view_window(200, 200);
    CHECK(main_wnd != nullptr);
    CHECK(tool_wnd != nullptr);

    const bool main_grid = r::show_grid();
    const r::GizmoMode main_gizmo = r::gizmo_mode();
    CHECK(r::initialize(main_wnd));
    r::set_show_grid(false);
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_mode(r::RenderMode::Plain);
    r::set_model(square_model(1.0f));
    const int main_before = covered_pixels();
    CHECK(main_before > 1000);

    r::View* view = r::create_view();
    int tool_small = 0, tool_zoomed = 0;
    {
        r::ViewScope scope(view);
        CHECK(r::initialize(tool_wnd));   // its own device and swap chain
        CHECK_EQ(r::submesh_count(), 0);  // no model yet: the main view's is not here
        r::set_show_grid(false);
        r::set_gizmo_mode(r::GizmoMode::None);
        r::set_mode(r::RenderMode::Plain);
        r::set_model(square_model(0.25f));
        CHECK_EQ(r::submesh_count(), 1);
        tool_small = covered_pixels();
        CHECK(tool_small > 20);
        r::zoom(0.5f);   // closer
        tool_zoomed = covered_pixels();
        CHECK(tool_zoomed > tool_small * 2);
    }
    // The main view: its model, its camera and its frame are as they were.
    CHECK_EQ(r::submesh_count(), 1);
    CHECK_EQ(covered_pixels(), main_before);
    CHECK(!r::on_resize(320, 240));   // still its own swap chain, at its own size

    // The main view moves on; the tool view keeps what it had.
    r::clear_model();
    CHECK_EQ(covered_pixels(), 0);
    {
        r::ViewScope scope(view);
        CHECK_EQ(r::submesh_count(), 1);
        CHECK_EQ(covered_pixels(), tool_zoomed);
        r::reset_view();
        CHECK_EQ(covered_pixels(), tool_small);
        CHECK(r::on_resize(240, 240));
        r::render();
    }
    r::destroy_view(view);
    CHECK(r::current_view() == nullptr);

    r::set_model(square_model(1.0f));   // the main view still draws after the other is gone
    CHECK_EQ(covered_pixels(), main_before);
    r::clear_model();
    r::set_mode(r::RenderMode::Full);
    r::set_show_grid(main_grid);
    r::set_gizmo_mode(main_gizmo);
    r::shutdown();
    DestroyWindow(tool_wnd);
    DestroyWindow(main_wnd);
}

// A picture on the ground: seen from above, not in another view, and gone with its model.
CM_TEST(model_view, a_picture_lies_on_the_ground) {
    if (!view_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    HWND wnd = view_window(200, 200);
    r::View* view = r::create_view();
    {
        r::ViewScope scope(view);
        CHECK(r::initialize(wnd));
        r::set_show_grid(false);
        r::set_gizmo_mode(r::GizmoMode::None);
        r::set_ground_picture(1, {255, 0, 0, 255});
        CHECK(!r::has_ground_picture());   // no model, no ground
        const ModelPreview mp = square_model(0.1f);
        std::vector<uint8_t> middle(4 * 4 * 4, 0);   // white, with a clear edge: the corner stays background
        for (const size_t i : {5, 6, 9, 10}) std::fill_n(middle.begin() + static_cast<std::ptrdiff_t>(i * 4), 4, uint8_t{255});
        for (r::RenderMode mode : {r::RenderMode::Full, r::RenderMode::GameShader}) {
            r::set_model(mp);
            r::set_mode(mode);
            const int alone = covered_pixels();
            r::set_ground_picture(4, middle);
            CHECK(r::has_ground_picture());
            CHECK(covered_pixels() > alone + 2000);
            r::set_ground_picture(3, {1, 2, 3});   // no picture
            CHECK(!r::has_ground_picture());
            CHECK_EQ(covered_pixels(), alone);
            r::set_ground_picture(4, middle);
            r::set_model(mp);
            CHECK(!r::has_ground_picture());
        }
        r::set_mode(r::RenderMode::Full);
    }
    r::destroy_view(view);
    DestroyWindow(wnd);
}
