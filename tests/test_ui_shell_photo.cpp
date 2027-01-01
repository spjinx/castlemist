/// @file
/// @brief Photo mode's controller (castlemist/ui/shell_photo.h) on a made-up model: what there
///        is to pick, the file it writes and does not write, and the view it was opened from.

#include "test_framework.h"

#include "aim_rig_fixture.h"

#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/ui/shell_photo.h"
#include "detail/app_state.h"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace shell = castlemist::ui::shell;
namespace fs = std::filesystem;
namespace r = castlemist::render;
using castlemist::ui::ModelSurface;
using Tool = shell::PhotoTool;

namespace {

struct Folder {
    fs::path path = fs::temp_directory_path() / ("cm_test_photo_" + std::to_string(GetCurrentProcessId()));
    Folder() { fs::create_directories(path); }
    ~Folder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    size_t files() const { return static_cast<size_t>(std::distance(fs::directory_iterator(path), fs::directory_iterator{})); }
};

std::string read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}
void write_file(const fs::path& p, const std::string& text) { std::ofstream(p, std::ios::binary) << text; }

uint32_t big_endian(const std::string& s, size_t at) {
    uint32_t v = 0;
    for (size_t i = 0; i < 4; ++i) v = v << 8 | static_cast<uint8_t>(s[at + i]);
    return v;
}

/// The window, a view in it with a made-up model posed and lit, and photo mode on that.
struct Photo {
    HWND top = nullptr;
    std::unique_ptr<ModelSurface> view;
    std::unique_ptr<Tool> tool;
    decltype(Tool::ask) ask = Tool::ask;

    Photo() {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"cm_test_photo_tool";
        RegisterClassW(&wc);
        top = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 480, 360, nullptr, nullptr, wc.hInstance, nullptr);
        view = ModelSurface::create(top);
        if (!view) return;
        view->set_model(model({"idle", "wave"}));
        view->set_grid(true);
        castlemist::ui::preview::Light light;
        light.turn = 40.0f;
        view->set_light(light);
        view->pose_clip(1, 0.5f);
    }
    ~Photo() {
        tool.reset();
        view.reset();
        DestroyWindow(top);
        Tool::ask = ask;
    }

    static std::shared_ptr<ModelPreview> model(const std::vector<std::string>& clips) {
        auto m = std::make_shared<ModelPreview>();
        ModelMeshCPU mesh;
        mesh.vertices.resize(3);
        mesh.vertices[1].px = mesh.vertices[2].py = 1.0f;
        mesh.indices = {0, 1, 2};
        mesh.vertexCount = 3;
        m->meshes.push_back(std::move(mesh));
        m->radius = 1.5f;
        for (const std::string& name : clips) {
            castlemist::granny::Anim a;
            a.name = name;
            a.valid = true;
            a.duration = 2.0f;
            m->animClips.push_back(a);
        }
        return m;
    }

    void open(shell::PhotoSource source = {}) {
        source.name = "Test: one";
        if (!source.look) source.follow([this] { return view.get(); });
        tool = std::make_unique<Tool>(top, std::move(source));
        tool->start();
    }
    /// Saves to @p path (none: the file window was cancelled); the tool's last words.
    std::string save(std::optional<fs::path> path) {
        Tool::ask = [path](HWND, const std::wstring&) -> std::optional<std::wstring> {
            if (!path) return std::nullopt;
            return path->wstring();
        };
        tool->save();
        CHECK(settle());
        return tool->status();
    }
    bool settle() {
        const ULONGLONG end = GetTickCount64() + 60000;
        while (GetTickCount64() < end) {
            MSG m;
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            if (tool->busy() == Tool::Busy::No) return true;
            Sleep(1);
        }
        return false;
    }
};

bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

}  // namespace

CM_TEST(shell_photo, poses_colours_and_sizes) {
    const std::vector<std::string> clips = {"zeta  walk", "thumbsup", "ugesit04", "alpha"};
    const auto all = shell::photo_poses(clips, {1, 2, 3}, "");
    CHECK_EQ(all.size(), size_t(5));
    if (all.size() == 5) {
        CHECK_EQ(all[0].clip, -1);
        CHECK_EQ(all[1].label, std::string("Sit"));
        CHECK_EQ(all[1].clip, 2);
        CHECK_EQ(all[1].seconds, 3.0f);
        CHECK_EQ(all[2].label, std::string("Thumbs Up"));
        CHECK_EQ(all[3].label, std::string("alpha"));
        CHECK_EQ(all[3].seconds, 0.0f);   // no length known
        CHECK_EQ(all[4].label, std::string("zeta_walk"));
    }
    CHECK_EQ(shell::photo_poses(clips, {}, "EMOTE").size(), size_t(2));
    CHECK_EQ(shell::photo_poses(clips, {}, "walk zeta").size(), size_t(1));
    CHECK_EQ(shell::photo_poses(clips, {}, "nothing").size(), size_t(0));

    CHECK(shell::parse_colour("#ff8000") == 0xff8000u);
    CHECK(shell::parse_colour(" 00FF10 ") == 0x00ff10u);
    CHECK(!shell::parse_colour("#ff80"));
    CHECK(!shell::parse_colour("red"));
    CHECK(!shell::parse_colour(""));

    bool four_k = false;
    for (const auto& s : shell::photo_sizes()) four_k |= s.width == 3840 && s.height == 2160;
    CHECK(four_k);
    CHECK(shell::photo_lights().size() >= 4);
}

CM_TEST(shell_photo, a_write_that_fails_keeps_the_old_file) {
    Folder dir;
    castlemist::render::PhotoPixels px;
    px.width = px.height = 2;
    px.rgba.assign(16, 128);

    const std::string gone = shell::save_photo(px, true, (dir.path / "nowhere" / "a.png").wstring());
    CHECK(has(gone, "not saved"));
    CHECK(has(gone, "folder"));

    // Held open by another program.
    const fs::path busy = dir.path / "busy.png";
    write_file(busy, "old picture");
    const HANDLE held = CreateFileW(busy.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    CHECK(has(shell::save_photo(px, true, busy.wstring()), "not saved"));
    CloseHandle(held);
    CHECK_EQ(read_file(busy), std::string("old picture"));
    CHECK_EQ(dir.files(), size_t(1));   // no half file left behind

    CHECK_EQ(shell::save_photo(px, true, busy.wstring()), std::string());
    const std::string png = read_file(busy);
    CHECK(png.size() > 33 && png.compare(1, 3, "PNG") == 0);
    if (png.size() > 33) {
        CHECK_EQ(big_endian(png, 16), 2u);
        CHECK_EQ(int(png[25]), 6);   // with an alpha channel
    }
    CHECK_EQ(shell::save_photo(px, false, busy.wstring()), std::string());
    CHECK_EQ(int(read_file(busy)[25]), 2);   // without one
    CHECK_EQ(dir.files(), size_t(1));
}

CM_TEST(shell_photo, takes_a_picture_and_leaves_the_other_view_alone) {
    Photo p;
    if (!p.view) SKIP_NO_DEVICE("no D3D11 device for the preview surface");
    Folder dir;
    const ModelSurface::Snapshot before = p.view->snapshot();
    p.open();
    Tool& t = *p.tool;

    // It starts as the view it came from.
    CHECK(t.surface()->model() == p.view->model());
    CHECK_EQ(t.pose_name(), std::string("wave"));
    CHECK_NEAR(t.surface()->clip_time(), 0.5f, 0.001f);
    CHECK_EQ(t.light().turn, 40.0f);
    CHECK_EQ(t.pose_row(), 2);

    // Everything moved.
    t.set_frame(30);
    CHECK_EQ(t.frame(), 30);
    CHECK(!t.playing());
    t.turn(30, 10);
    t.zoom(0.5f);
    t.move(0.2f, 0.1f);
    t.pick_light(3);
    CHECK_EQ(t.light_preset(), 3);
    t.set_background(Tool::Backing::Clear);
    t.set_size(1500, 700);
    CHECK_EQ(t.size_row(), -1);
    const RECT f = t.frame_in(RECT{0, 0, 300, 300});
    CHECK_EQ(f.right - f.left, 300);
    CHECK_EQ(f.bottom - f.top, 140);
    CHECK_EQ(f.top, 80);

    const std::string said = p.save(dir.path / "one.png");
    CHECK(has(said, "Saved"));
    CHECK(has(said, "1500 x 700"));
    const std::string png = read_file(dir.path / "one.png");
    CHECK(png.size() > 33);
    if (png.size() > 33) {
        CHECK_EQ(big_endian(png, 16), 1500u);
        CHECK_EQ(big_endian(png, 20), 700u);
        CHECK_EQ(int(png[25]), 6);
    }

    CHECK(has(p.save(std::nullopt), "not saved"));
    CHECK(has(p.save(dir.path / "nowhere" / "x.png"), "not saved"));
    // The file window asked about x.jpg; x.jpg.png is another file, and it is there.
    write_file(dir.path / "x.jpg.png", "old");
    CHECK(has(p.save(dir.path / "x.jpg"), "already"));
    CHECK_EQ(read_file(dir.path / "x.jpg.png"), std::string("old"));
    CHECK(has(p.save(dir.path / "y"), "Saved"));
    CHECK(fs::exists(dir.path / "y.png"));

    // Esc leaves, and the view it came from is as it was.
    bool left = false;
    t.on_leave = [&] { left = true; };
    CHECK(t.key(VK_ESCAPE, false));
    CHECK(left);
    p.tool.reset();
    const ModelSurface::Snapshot after = p.view->snapshot();
    CHECK(after.model == before.model);
    CHECK(after.light == before.light);
    CHECK(after.mode == before.mode);
    CHECK_EQ(after.clip, before.clip);
    CHECK_EQ(after.time, before.time);
    CHECK_EQ(after.playing, before.playing);
    CHECK(std::memcmp(&after.camera, &before.camera, sizeof after.camera) == 0);
    CHECK(p.view->grid());
}

CM_TEST(shell_photo, follows_the_look_and_takes_the_moves_that_come_later) {
    Photo p;
    if (!p.view) SKIP_NO_DEVICE("no D3D11 device for the preview surface");
    std::vector<shell::PhotoSource::Loaded> asked;
    int stopped = 0;
    shell::PhotoSource source;
    source.load = [&](shell::PhotoSource::Loaded done) { asked.push_back(std::move(done)); };
    source.stop_load = [&] { ++stopped; };
    p.open(std::move(source));
    Tool& t = *p.tool;
    CHECK(t.loading_poses());
    CHECK_EQ(asked.size(), size_t(1));
    t.zoom(0.5f);
    const float near_by = t.surface()->snapshot().camera.distance;

    // Another look: same view, same pose, and its moves are asked for instead of the first ones.
    p.view->set_model(Photo::model({"wave"}), true);
    t.poll();
    CHECK(t.surface()->model() == p.view->model());
    CHECK_EQ(t.pose_name(), std::string("wave"));
    CHECK_EQ(t.surface()->snapshot().camera.distance, near_by);
    CHECK_EQ(asked.size(), size_t(2));
    CHECK_EQ(stopped, 1);
    if (asked.size() != 2) return;
    asked[0](Photo::model({"old"}), "");   // too late
    CHECK(t.loading_poses());
    asked[1](Photo::model({"bow", "jump", "wave"}), "");
    CHECK(!t.loading_poses());
    CHECK_EQ(t.poses().size(), size_t(4));
    CHECK_EQ(t.pose_name(), std::string("wave"));
    CHECK_EQ(p.view->clip_count(), 1);

    // Closed while they load: nobody is called back.
    p.view->set_model(Photo::model({"wave"}), true);
    t.poll();
    CHECK_EQ(asked.size(), size_t(3));
    p.tool.reset();
    CHECK_EQ(stopped, 2);
    asked.back()(Photo::model({"bow"}), "");
}

namespace {

/// The model viewer with a made-up entry, and photo mode on it.
struct Viewer {
    std::unique_ptr<castlemist::ui::AppState> state = std::make_unique<castlemist::ui::AppState>();
    Photo photo;
    bool ok = false;

    Viewer() {
        castlemist::ui::bind_app_state(state.get());
        state->hwnd_model = CreateWindowExW(0, L"cm_test_photo_tool", L"", WS_POPUP, 0, 0, 200, 150, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        ok = photo.view && r::initialize(state->hwnd_model);
        if (ok) show(1, two_parts());
    }
    ~Viewer() {
        photo.tool.reset();
        castlemist::ui::bind_app_state(nullptr);
        r::reset_parts();
        r::clear_model();
        r::shutdown();
        DestroyWindow(state->hwnd_model);
    }
    static std::shared_ptr<ModelPreview> two_parts() {
        auto m = Photo::model({"idle", "wave"});
        ModelMeshCPU second = m->meshes[0];
        for (GVertex& v : second.vertices) v.py -= 1.0f;
        second.sourceIndex = 1;
        m->meshes.push_back(std::move(second));
        return m;
    }
    void show(uint32_t row, std::shared_ptr<ModelPreview> m) {
        r::set_model(*m);
        r::home_view(200.0f / 150.0f);
        ExtractedEntry e;
        e.kind = PreviewKind::Model;
        e.model = std::move(m);
        state->current_mft_index = row;
        state->set_current_entry(std::move(e));
        state->has_loaded_entry = true;
    }
    void drop() {
        state->set_current_entry({});
        state->has_loaded_entry = false;
        r::clear_model();
    }
    Tool& open() {
        photo.tool = std::make_unique<Tool>(photo.top, shell::viewer_photo());
        photo.tool->start();
        return *photo.tool;
    }
};

}  // namespace

CM_TEST(shell_photo, the_viewers_model_as_it_is_shown) {
    Viewer v;
    if (!v.ok) SKIP_NO_DEVICE("no D3D11 device for the model view");
    CHECK(shell::viewer_photo_ok());
    r::set_part_shown(1, false);
    r::set_animation(1);
    r::set_anim_time(0.5f);
    r::orbit(0.4f, 0.1f);
    r::set_light_follow(true);
    r::set_light_turn(35.0f);
    r::set_rig_turn(20.0f, 10.0f);
    const r::ModelLook look = r::model_look();
    const r::StudioLight studio = r::studio_light();
    const r::Camera camera = r::camera();

    Tool& t = v.open();
    CHECK_EQ(t.name(), std::string("Model 2"));
    CHECK(t.surface()->model() == v.state->current_entry().model.get());
    CHECK_EQ(t.pose_name(), std::string("wave"));
    CHECK_NEAR(t.surface()->clip_time(), 0.5f, 0.001f);
    CHECK_EQ(t.light().turn, 35.0f);
    CHECK(t.surface()->studio_light() == studio);
    const r::Camera there = t.surface()->snapshot().camera;
    CHECK(std::memcmp(&there, &camera, sizeof camera) == 0);

    // Nothing set there reaches the viewer, and the first light is the viewer's own again.
    t.pick_light(5);
    CHECK(t.surface()->studio_light().sun != studio.sun);
    t.pick_light(0);
    CHECK(t.surface()->studio_light() == studio);
    t.turn(40, 0);
    t.zoom(0.7f);
    t.set_frame(3);
    t.set_background(Tool::Backing::Clear);
    Folder dir;
    CHECK(has(v.photo.save(dir.path / "a.png"), "Saved"));
    CHECK(r::model_look() == look);
    CHECK(r::studio_light() == studio);
    CHECK(r::light_follow() && r::light_turn() == 35.0f);
    CHECK_EQ(r::anim_time(), 0.5f);
    CHECK_EQ(r::current_animation(), 1);
    CHECK(r::backdrop() == r::Backdrop{});
    const r::Camera after = r::camera();
    CHECK(std::memcmp(&after, &camera, sizeof camera) == 0);

    // The hidden part is hidden there too: shown again, there is more in the picture.
    const auto covered = [&](const char* file) {
        v.photo.save(dir.path / file);
        return read_file(dir.path / file);
    };
    const std::string hidden = covered("hidden.png");
    CHECK(hidden == covered("again.png"));
    r::set_part_shown(1, true);
    t.poll();
    CHECK(covered("shown.png") != hidden);
    r::set_light_follow(false);
    r::set_light_turn(0);
    r::set_rig_turn(0, 0);
}

CM_TEST(shell_photo, follows_the_viewer_to_another_model_and_leaves_with_the_last) {
    Viewer v;
    if (!v.ok) SKIP_NO_DEVICE("no D3D11 device for the model view");
    Tool& t = v.open();
    int left = 0;
    t.on_leave = [&] { ++left; };
    t.pick_pose(2);
    t.set_frame(10);
    t.zoom(0.5f);
    t.pick_light(3);
    t.set_size(1000, 500);
    const float near_by = t.surface()->snapshot().camera.distance;

    // The same entry made anew (another dye, another option): the same subject.
    v.show(1, Viewer::two_parts());
    t.poll();
    CHECK(t.surface()->model() == v.state->current_entry().model.get());
    CHECK_EQ(t.surface()->snapshot().camera.distance, near_by);
    CHECK_EQ(t.pose_name(), std::string("wave"));
    CHECK_EQ(t.frame(), 10);

    // Its clips swapped where it is: the pose stays when there is one of that name.
    ModelPreview& model = *v.state->current_entry().model;
    model.animClips = Photo::model({"wave", "bow", "nod"})->animClips;
    r::set_model_clips(model);
    t.poll();
    CHECK_EQ(t.poses().size(), size_t(4));
    CHECK_EQ(t.pose_name(), std::string("wave"));
    CHECK_EQ(t.frame(), 10);

    // Another row: nothing at first, while it is read; then that model, from the start.
    CHECK(v.state->preview_request.start(7));
    v.drop();
    t.poll();
    CHECK_EQ(left, 0);
    CHECK(t.surface()->has_model());
    v.state->preview_request.invalidate();
    v.show(7, Photo::model({}));
    t.poll();
    CHECK_EQ(left, 0);
    CHECK_EQ(t.name(), std::string("Model 8"));
    CHECK(t.surface()->model() == v.state->current_entry().model.get());
    CHECK_EQ(t.poses().size(), size_t(1));
    CHECK(!t.has_clip());
    CHECK(t.surface()->snapshot().home);
    CHECK_EQ(t.light_preset(), 3);
    CHECK_EQ(t.light().turn, shell::photo_lights()[3].light.turn);
    CHECK_EQ(t.width(), 1000);

    // The archive closes while a picture is taken: that one is saved, then photo mode goes.
    Folder dir;
    const fs::path file = dir.path / "last.png";
    Tool::ask = [&](HWND, const std::wstring&) -> std::optional<std::wstring> { return file.wstring(); };
    t.save();
    v.drop();
    t.poll();
    CHECK_EQ(left, 0);
    CHECK(v.photo.settle());
    CHECK(fs::exists(file));
    t.poll();
    CHECK_EQ(left, 1);
    CHECK(!shell::viewer_photo_ok());

    // A file with no model in it leaves too.
    ExtractedEntry text;
    text.kind = PreviewKind::Text;
    v.state->set_current_entry(std::move(text));
    v.state->has_loaded_entry = true;
    t.poll();
    CHECK_EQ(left, 2);
}

// A character's camera comes along: photo mode opens where the preview stood, turns freely from
// there, and Reset view goes back to the race's own place.
CM_TEST(shell_photo, starts_from_the_camera_of_the_character) {
    using View = castlemist::ui::CharacterView;
    Photo p;
    if (!p.view) SKIP_NO_DEVICE("no D3D11 device for the preview surface");
    auto camera = std::make_shared<View>();
    camera->set_race("NornFemale");
    camera->set_camera(View::Camera::Preview);
    p.view->set_character_view(camera);
    shell::PhotoSource source;
    source.character = [camera] { return *camera; };
    p.open(std::move(source));
    Tool& t = *p.tool;

    // A saved frame places the camera as a painted one does. It wants a window on show: far outside.
    SetWindowPos(p.top, nullptr, -8000, 0, 480, 360, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    p.view->place(RECT{0, 0, 200, 270});
    t.surface()->place(RECT{200, 0, 400, 270});
    Folder dir;
    const auto seen = [&dir](ModelSurface& s) {
        RECT at{};
        CHECK(s.save_frame((dir.path / "frame.bmp").string(), at));
        return s.snapshot().camera;
    };
    const r::Camera first = seen(*t.surface());
    CHECK_NEAR(first.distance, 555.0f / 1.5f, 0.01f);   // in radii of the model
    CHECK(first.fov_y > 0.1f && first.fov_y < 0.3f);
    CHECK(first.shift != 0.0f);
    t.turn(30, 10);
    t.zoom(0.5f);
    t.move(0.2f, 0.1f);
    const r::Camera moved = seen(*t.surface());
    CHECK(moved.fov_y != first.fov_y || moved.distance != first.distance);
    CHECK_NEAR(seen(*p.view).distance, first.distance, 0.01f);

    t.reset_view();
    const ULONGLONG end = GetTickCount64() + 400;   // the glide
    while (GetTickCount64() < end) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(5);
    }
    const r::Camera back = seen(*t.surface());
    CHECK_NEAR(back.distance, first.distance, 0.01f);
    CHECK_NEAR(back.fov_y, first.fov_y, 0.0001f);
    CHECK_NEAR(back.shift, first.shift, 0.0001f);
}

// "Look at the camera" is this window's own: the view it was opened from stays as it is.
CM_TEST(shell_photo, looking_at_the_camera_stays_in_photo_mode) {
    Photo p;
    if (!p.view) SKIP_NO_DEVICE("no D3D11 device");
    p.open();
    CHECK(!p.tool->at_camera_available() && !p.tool->at_camera());
    p.tool->set_at_camera(true);   // no rig: nothing to turn
    CHECK(!p.tool->at_camera());
    p.tool.reset();

    auto model = Photo::model({"idle", "wave"});
    give_a_head(*model);
    p.view->set_model(model);
    p.view->pose_clip(1, 0.5f);
    p.open();
    unsigned seen = 0;
    p.tool->on_change = [&](unsigned c) { seen |= c; };
    CHECK(p.tool->at_camera_available() && !p.tool->at_camera());
    p.tool->set_at_camera(true);
    CHECK(p.tool->at_camera() && (seen & Tool::Look));
    CHECK(!p.view->looks_at_camera());
    p.tool->pick_pose(0);
    CHECK(p.tool->at_camera());
    p.tool->set_at_camera(false);
    CHECK(!p.tool->at_camera());
}

namespace {

/// The made-up model with a side that can shade another: a wall on a plate.
std::shared_ptr<ModelPreview> corner() {
    auto m = std::make_shared<ModelPreview>();
    ModelMeshCPU mesh;
    const float at[8][3] = {{-1, 0, 0}, {1, 0, 0}, {1, 0, -1}, {-1, 0, -1}, {-1, 0, 0}, {1, 0, 0}, {1, -1, 0}, {-1, -1, 0}};
    for (int i = 0; i < 8; ++i) {
        GVertex v{};
        v.px = at[i][0];
        v.py = at[i][1];
        v.pz = at[i][2];
        (i < 4 ? v.ny : v.nz) = -1;
        mesh.vertices.push_back(v);
    }
    mesh.indices = {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7};
    mesh.vertexCount = 8;
    m->meshes.push_back(std::move(mesh));
    m->radius = 1.5f;
    castlemist::granny::Anim a;
    a.name = "idle";
    a.valid = true;
    a.duration = 2.0f;
    m->animClips.push_back(a);
    return m;
}

template <class F>
bool wait_for(F&& what, int ms = 60000) {
    const ULONGLONG end = GetTickCount64() + static_cast<ULONGLONG>(ms);
    while (GetTickCount64() < end) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        if (what()) return true;
        Sleep(1);
    }
    return false;
}

}  // namespace

CM_TEST(shell_photo, soft_light_comes_while_the_view_stands_still) {
    Photo p;
    if (!p.view) SKIP_NO_DEVICE("no Direct3D 11 device");
    Folder dir;
    p.view->set_model(corner());
    p.open();
    Tool& t = *p.tool;
    t.set_size(320, 240);
    t.surface()->place({0, 0, 160, 120});
    t.set_background(Tool::Backing::Colour);
    CHECK(has(p.save(dir.path / "plain.png"), "Saved"));

    CHECK(!t.soft() && t.soft_status().empty() && t.soft_progress() < 0);
    t.set_soft_quality(0);
    t.set_soft(true);
    CHECK(t.soft() && !t.soft_status().empty());
    CHECK(wait_for([&] { return t.surface()->has_still(); }));
    CHECK(wait_for([&] { return t.soft_progress() < 0; }));
    CHECK_EQ(t.soft_status(), std::string("The light is done."));
    CHECK(t.surface()->has_still());
    CHECK(has(p.save(dir.path / "soft.png"), "Saved soft.png (320 x 240)"));
    CHECK(read_file(dir.path / "soft.png") != read_file(dir.path / "plain.png"));
    // The same moment, the same light, the same file.
    CHECK(has(p.save(dir.path / "again.png"), "Saved"));
    CHECK(read_file(dir.path / "again.png") == read_file(dir.path / "soft.png"));

    // Anything that changes takes the still away and starts the light over.
    t.turn(20, 0);
    CHECK(wait_for([&] { return !t.surface()->has_still(); }));
    CHECK(wait_for([&] { return t.surface()->has_still(); }));
    t.set_floor_shadow(true);
    CHECK(t.floor_shadow() && !t.surface()->has_still());
    CHECK(wait_for([&] { return t.surface()->has_still(); }));

    // Not while the move plays; a picture taken then is of that moment, with its light.
    t.pick_pose(1);
    CHECK(t.playing());
    CHECK(wait_for([&] { return has(t.soft_status(), "stands still"); }));
    CHECK(!t.surface()->has_still());
    CHECK(has(p.save(dir.path / "moment.png"), "Saved"));
    CHECK(!t.playing() && t.surface()->has_still());

    // No light on wires, and none when it is off.
    t.surface()->set_mode(ModelSurface::Mode::Wireframe);
    CHECK(wait_for([&] { return !t.soft_failed().empty(); }));
    CHECK(!t.surface()->has_still());
    CHECK(has(p.save(dir.path / "wires.png"), "Saved"));
    t.surface()->set_mode(ModelSurface::Mode::Full);
    CHECK(wait_for([&] { return t.surface()->has_still(); }));
    t.set_soft(false);
    CHECK(!t.surface()->has_still() && t.soft_status().empty());
}

CM_TEST(shell_photo, soft_light_leaves_at_once_while_it_works) {
    Photo p;
    if (!p.view) SKIP_NO_DEVICE("no Direct3D 11 device");
    p.view->set_model(corner());
    p.open();
    p.tool->surface()->place({0, 0, 480, 360});
    p.tool->set_soft_quality(2);
    p.tool->set_soft(true);
    CHECK(wait_for([&] { return p.tool->surface()->has_still(); }));
    CHECK(p.tool->soft_progress() >= 0);
    const ULONGLONG start = GetTickCount64();
    p.tool.reset();
    const ULONGLONG took = GetTickCount64() - start;
    std::printf("  closed in %llu ms\n", took);
    CHECK(took < 1500);
}
