/// @file
/// @brief Photo mode's controller (castlemist/ui/shell_photo.h) on a made-up model: what there
///        is to pick, the file it writes and does not write, and the view it was opened from.

#include "test_framework.h"

#include "castlemist/ui/shell_photo.h"

#include <windows.h>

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
        source.view = [this] { return view.get(); };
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
