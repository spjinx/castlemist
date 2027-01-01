/// @file
/// @brief Riders in the model viewer (castlemist/ui/shell_riders.h) on both 3D views, from the archive:
///        they come and go beside the model and leave its lists alone.
///
/// CM_RIDER_SHOTS=<dir> also writes pictures to look at; CM_RIDER_SET picks one set of them:
/// mounts (ten mounts with ten bodies), chairs, or full (every seat of the skiff and the turtle).

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/riders.h"
#include "castlemist/ripper/riders.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_photo.h"
#include "castlemist/ui/shell_riders.h"
#include "detail/app_state.h"

#include <d3d11.h>
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace ui = castlemist::ui;
namespace shell = castlemist::ui::shell;
namespace r = castlemist::render;
namespace gv = castlemist::gw2bgfxview;
namespace rp = castlemist::ripper;
namespace ex = castlemist::extract;
namespace fs = std::filesystem;

namespace {

struct Seated {
    uint32_t file;
    const char* name;
};
constexpr Seated kMounts[] = {{1768278, "jackal"},  {1818803, "griffon"}, {1750673, "springer"}, {1750290, "skimmer"},
                              {1749836, "raptor"},  {1996517, "beetle"},  {2109104, "warclaw"},  {2135476, "skyscale"},
                              {2577407, "skiff"},   {2563852, "turtle"}};
constexpr Seated kChairs[] = {{57856, "chair57856"}, {70005, "chair70005"}, {80393, "chair80393"}, {1891833, "throne"},
                              {2027728, "chair2027728"}, {2039626, "chair2039626"}, {2051375, "chair2051375"}};
constexpr int kSize = 800;

Gw2Dat& riders_dat() {
    static Gw2Dat dat;
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    if (dat.mft_data_list.empty()) load_dat_file(dat, path);
    return dat;
}

bool hardware_device() {
    ID3D11Device* dev = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, nullptr)))
        return false;
    dev->Release();
    return true;
}

HWND riders_window() {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_riders";
    RegisterClassA(&wc);   // fails harmlessly when already registered
    return CreateWindowExA(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, "riders test", WS_POPUP, 0, 0, kSize, kSize, nullptr, nullptr, wc.hInstance, nullptr);
}

const ModelPreview* on_show = nullptr;   ///< the last one RidersApp::show() put there

/// Both views on windows that never show, and an app with one entry; all gone after the test.
struct RidersApp {
    std::unique_ptr<ui::AppState> state = std::make_unique<ui::AppState>();
    HWND model = riders_window(), game = riders_window();
    fs::path dir;
    RidersApp() {
        ui::bind_app_state(state.get());
        state->hwnd_model = model;
        state->hwnd_model_bgfx = game;
        dir = fs::temp_directory_path() / ("cm_test_riders_" + std::to_string(GetCurrentProcessId()));
        fs::create_directories(dir);
        CHECK(r::initialize(model));
        CHECK(gv::initialize(game));
    }
    ~RidersApp() {
        ui::bind_app_state(nullptr);
        r::shutdown();
        gv::shutdown();
        DestroyWindow(game);
        DestroyWindow(model);
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    /// As the viewer has it; false when the archive does not have the model.
    bool show(Gw2Dat& dat, uint32_t file) {
        const uint32_t base = get_by_base_id(dat, file);   // fileId -> baseId
        const std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, file);
        if (!base || !m) return false;
        r::set_model(*m);
        r::home_view(1.0f);
        std::string error;
        if (!gv::set_model(dat, base - 1, error)) std::printf("    Game 1:1: %s\n", error.c_str());
        ExtractedEntry e;
        e.kind = PreviewKind::Model;
        e.model = m;
        on_show = m.get();
        state->set_current_entry(std::move(e));
        state->current_mft_index = base - 1;
        state->has_loaded_entry = true;
        state->bgfx_model_loaded = true;
        return true;
    }
    std::string picture(bool of_game) {
        const std::string path = (dir / "view.bmp").string();
        if (of_game) gv::save_screenshot(path.c_str());
        else r::save_screenshot(path.c_str());
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }
};

size_t bytes_apart(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return a.size() + b.size();
    size_t n = 0;
    for (size_t i = 0; i < a.size(); ++i) n += a[i] != b[i];
    return n;
}

/// Lets the worker's results in.
bool wait_for(const std::function<bool()>& done, DWORD budget_ms = 120000) {
    const DWORD start = GetTickCount();
    while (!done()) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        if (GetTickCount() - start > budget_ms) return false;
        Sleep(10);
    }
    return true;
}

/// The archive pads a clip's direction out: "ummrun   f". Here the name is without the spaces.
int clip_named(const std::string& name) {
    for (int i = 0; i < r::animation_count(); ++i) {
        std::string s = castlemist::model::labelName64(ex::clip_name_token(*on_show, static_cast<size_t>(i)));
        std::erase(s, ' ');
        if (s == name) return i;
    }
    return -1;
}

}  // namespace

CM_TEST(ui_riders, come_and_go_beside_the_mount_in_both_views) {
    Gw2Dat& dat = riders_dat();
    if (!gv::available() || !hardware_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    RidersApp app;
    load_dat_file(app.state->data_gw2, std::getenv("GW2_TEST_DAT"));   // the bridge asks the app's archive
    app.state->dat_loaded = true;
    CHECK(app.show(dat, 1749836));
    shell::RiderSession session(std::getenv("GW2_TEST_DAT"));
    int idle = -1;
    const auto refresh = [&] {
        session.refresh([&idle](int clip) { idle = clip; });
        return session.settled();
    };
    refresh();
    CHECK(session.state().offered);
    CHECK_EQ(session.state().who, 0);
    CHECK(!session.state().busy);   // nothing is read until someone is picked
    const int clips = r::animation_count(), run = clip_named("ummrunf");
    for (int i = 0; run < 0 && i < clips; ++i) std::printf(" [%s]", r::animation_name(i));
    CHECK(run >= 0);
    app.state->bgfx_view_active = true;
    const auto pose = [&](int clip, float time) {
        r::set_animation(clip);
        r::set_anim_time(time);
        gv::set_animation(clip);
        gv::set_anim_time(time);
    };
    pose(run, 0.2f);
    const std::string bare = app.picture(false), bare_game = app.picture(true);
    pose(-1, 0.0f);

    session.pick(static_cast<int>(shell::RiderWho::First) + 3 * 2 + 1);   // a norn woman
    CHECK(wait_for(refresh));
    std::printf("  %s; %d meshes on show\n", session.state().note.c_str(), static_cast<int>(app.state->current_entry().model->meshes.size()));
    CHECK_EQ(session.state().seats, size_t(1));
    CHECK_EQ(session.state().note, std::string());
    CHECK_EQ(idle, clip_named("ummidle"));
    CHECK(r::riders() != nullptr);
    CHECK(gv::has_riders());
    CHECK_EQ(r::animation_count(), clips);
    pose(run, 0.2f);
    const std::string ridden = app.picture(false), ridden_game = app.picture(true);
    CHECK(bytes_apart(bare, ridden) > 3000);
    CHECK(bytes_apart(bare_game, ridden_game) > 3000);

    // The Movement player hands the views a mix of the mount's clips: the rider mixes theirs. One clip at
    // full weight is the same picture as that clip.
    {
        const std::shared_ptr<const ModelPreview> mount = app.state->current_entry().model;
        const std::shared_ptr<const std::vector<castlemist::granny::Anim>> clips_of(mount, &mount->animClips);
        pose(-1, 0.0f);
        r::begin_pose_mix(clips_of);
        gv::begin_pose_mix(clips_of);
        r::set_pose_mix({{run, 0.2f, 1.0f, false}}, 0.0f, 0.0f);
        gv::set_pose_mix({{run, 0.2f, 1.0f, false}}, 0.0f, 0.0f);
        const size_t off = bytes_apart(ridden, app.picture(false)), off_game = bytes_apart(ridden_game, app.picture(true));
        std::printf("  mixed: %zu and %zu bytes off, %zu and %zu without a rider\n", off, off_game, bytes_apart(bare, ridden), bytes_apart(bare_game, ridden_game));
        CHECK(off < bytes_apart(bare, ridden) / 4);
        CHECK(off_game < bytes_apart(bare_game, ridden_game) / 4);
        r::end_pose_mix();
        gv::end_pose_mix();
        pose(run, 0.2f);
    }

    // Photo mode takes the riders along, in a view of its own.
    const auto photo = shell::viewer_photo();
    CHECK(photo.look != nullptr);
    const auto taken = photo.look().view;
    CHECK(taken.riders == r::riders());
    const uint64_t seen = photo.version();
    CHECK_EQ(photo.version(), seen);
    {
        // It draws only in a window that is up: far off the screens, and never the active one.
        SetWindowPos(app.model, nullptr, -20000, -20000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        const auto surface = ui::ModelSurface::create(app.model);
        CHECK(surface != nullptr);
        surface->place({0, 0, 300, 300});
        const auto frame = [&](const ui::ModelSurface::Snapshot& what) {
            surface->show(what);
            RECT where{};
            const std::string file = (app.dir / "photo.bmp").string();
            CHECK(surface->save_frame(file, where));
            std::ifstream in(file, std::ios::binary);
            return std::string{std::istreambuf_iterator<char>(in), {}};
        };
        const std::string with = frame(taken);
        ui::ModelSurface::Snapshot without = taken;
        without.riders = nullptr;
        CHECK(bytes_apart(with, frame(without)) > 1000);
    }

    // A dye or another way to draw it takes the model anew: the rider is back with the next look.
    r::set_model(*app.state->current_entry().model);
    r::home_view(1.0f);
    CHECK(r::riders() == nullptr);
    refresh();
    CHECK(r::riders() != nullptr);

    session.pick(0);
    refresh();
    CHECK(r::riders() == nullptr);
    CHECK(!gv::has_riders());
    CHECK(photo.version() != seen);
    pose(run, 0.2f);
    CHECK_EQ(bytes_apart(bare, app.picture(false)), size_t(0));
    CHECK(bytes_apart(bare_game, app.picture(true)) < bytes_apart(bare_game, ridden_game) / 3);   // its materials move

    // Nobody offers a character: it says so. Then one does.
    session.pick(static_cast<int>(shell::RiderWho::Mine));
    refresh();
    CHECK(session.state().note.find("Character Creation") != std::string::npos);
    shell::offer_rider(&app, [&dat](auto& who, auto& look) {
        const rp::RiderWish w = rp::plain_rider(dat, 0, 0);
        who = w.manifest;
        look = w.look;
        return true;
    });
    session.pick(static_cast<int>(shell::RiderWho::Mine));
    shell::offer_rider(&app, nullptr);
    CHECK(wait_for(refresh));
    CHECK(r::riders() != nullptr);
    // The next model has no seat: nobody follows, and nobody is forgotten.
    app.state->bgfx_view_active = false;
    CHECK(app.show(dat, 81039));
    refresh();
    CHECK(!session.state().offered);
    CHECK(r::riders() == nullptr);
    CHECK_EQ(session.state().who, 1);
    // A stool lower than its guest: they sit down at once, and the view goes back for the head.
    CHECK(app.show(dat, 70005));
    const float near_by = r::camera().distance;
    CHECK(wait_for(refresh));
    CHECK(r::riders() != nullptr);
    CHECK_EQ(session.state().note, std::string());
    CHECK(r::riders()->places.front().own_clip >= 0);
    app.picture(false);   // the first picture seats them, and says that they move
    CHECK(r::riders_move_alone());
    CHECK(r::camera().distance > near_by * 1.5f);
    app.state->bgfx_view_active = true;
    CHECK(wait_for(refresh));
    CHECK(gv::has_riders());
    if (const char* out = std::getenv("CM_RIDER_SHOTS"); out && *out) {
        r::save_screenshot((fs::path(out) / "stool-full.bmp").string().c_str());
        gv::save_screenshot((fs::path(out) / "stool-game.bmp").string().c_str());
    }
}

CM_TEST(ui_riders, pictures_to_look_at) {
    const char* out = std::getenv("CM_RIDER_SHOTS");
    if (!out || !*out) SKIP_OPT_IN("no folder for pictures (set CM_RIDER_SHOTS)");
    Gw2Dat& dat = riders_dat();
    if (!gv::available() || !hardware_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    const char* set_name = std::getenv("CM_RIDER_SET");
    const std::string set = set_name ? set_name : "";
    const char* only_name = std::getenv("CM_RIDER_ONLY");
    const std::string only = only_name ? only_name : "";
    const char* path = std::getenv("GW2_TEST_DAT");
    const auto library = rp::read_rider_library(ex::anim_file_reader(dat));
    CHECK(library != nullptr);
    RidersApp app;
    r::set_show_grid(false);
    r::set_gizmo_mode(r::GizmoMode::None);
    std::ofstream log(fs::path(out) / ("riders-" + (set.empty() ? std::string("all") : set) + ".txt"));
    const auto shoot = [&](const std::string& name, int clip, float time) {
        r::set_animation(clip);
        r::set_anim_time(time);
        gv::set_animation(clip);
        gv::set_anim_time(time);
        r::save_screenshot((fs::path(out) / (name + "-full.bmp")).string().c_str());
        gv::save_screenshot((fs::path(out) / (name + "-game.bmp")).string().c_str());
    };
    // From the front left, near.
    const auto look = [](float turn, float closer) {
        r::orbit(turn, 0.1f);
        r::zoom(closer);
        gv::orbit(turn + 0.5f, 0.1f);   // its home view stands further round
        gv::zoom(closer * 0.8f);
    };
    const auto put = [&](const rp::RiderMount& mount, const std::vector<size_t>& seats, int race, int sex) {
        std::string error;
        const auto scene = rp::make_rider_scene(mount, seats, rp::plain_rider(dat, race, sex), path, error, nullptr, ex::host_clip_names(*app.state->current_entry().model));
        if (!scene) log << "  no rider: " << error << "\n";
        r::set_riders(scene);
        if (!gv::set_riders(dat, scene, error)) log << "  Game 1:1: " << error << "\n";
        return scene;
    };
    for (const Seated& m : kMounts) {
        if (set == "chairs" || (!only.empty() && only != m.name)) continue;
        const bool boat = std::string(m.name) == "skiff" || std::string(m.name) == "turtle";
        if (set == "full" && !boat) continue;
        const rp::RiderMount* mount = library->of(m.file);
        if (!mount || !app.show(dat, m.file)) {
            log << m.name << ": not there\n";
            continue;
        }
        look(0.7f, 0.75f);
        const int idle = clip_named("ummidle");
        int run = -1;
        for (const char* n : {"ummrunf", "ummsprintf"})
            if (run < 0) run = clip_named(n);
        log << m.name << ": idle " << idle << ", run " << run << " " << (run >= 0 ? r::animation_name(run) : "") << "; clips:";
        for (int i = 0; run < 0 && i < r::animation_count(); ++i) log << ' ' << r::animation_name(i);
        log << "\n";
        for (int race = 0; race < rp::kRiderRaces; ++race)
            for (int sex = 0; sex < 2; ++sex) {
                if (set == "full" && race * 2 + sex != 2 && race * 2 + sex != 5 && race * 2 + sex != 0) continue;
                const std::vector<size_t> seats = set == "full" ? mount->people() : std::vector<size_t>{mount->people().front()};
                put(*mount, seats, race, sex);
                const std::string name = (set == "full" ? "full-" : "mounts-") + std::string(m.name) + "-" + std::to_string(race * 2 + sex);
                if (idle >= 0) shoot(name + "-idle", idle, r::animation_duration(idle) * 0.5f);
                if (set == "mounts" && race == 2 && std::string(m.name) == "raptor")
                    for (const auto& [mode, word] : {std::pair{r::RenderMode::Plain, "plain"}, {r::RenderMode::Wireframe, "wire"}, {r::RenderMode::GameShader, "shader"}}) {
                        r::set_mode(mode);
                        r::save_screenshot((fs::path(out) / ("modes-" + std::to_string(sex) + "-" + word + ".bmp")).string().c_str());
                        r::set_mode(r::RenderMode::Full);
                    }
                if (run >= 0) shoot(name + "-run", run, r::animation_duration(run) * 0.5f);
            }
    }
    for (const Seated& c : kChairs) {
        if ((!set.empty() && set != "chairs") || (!only.empty() && only != c.name)) continue;
        const rp::RiderMount* mount = library->of(c.file);
        if (!mount || mount->people().empty() || !app.show(dat, c.file)) {
            log << c.name << ": not there\n";
            continue;
        }
        look(0.5f, 1.2f);
        const rp::RiderSeat& s = mount->seats[mount->people().front()];
        log << c.name << ": " << mount->people().size() << " seats, clip " << castlemist::model::labelName64(s.clip) << ", chair "
            << castlemist::model::labelName64(s.host_clip) << ", turn " << s.turn[0] << ' ' << s.turn[1] << ' ' << s.turn[2] << ", clips";
        for (int i = 0; i < r::animation_count(); ++i) log << ' ' << r::animation_name(i);
        log << "\n";
        std::string idle = castlemist::model::labelName64(s.host_clip);
        std::erase(idle, ' ');
        const int clip = clip_named(idle);
        for (int race = 0; race < rp::kRiderRaces; ++race) {
            const auto scene = put(*mount, mount->people(), race, race % 2);
            if (scene) log << "  own clip " << scene->places.front().own_clip << "\n";
            shoot("chairs-" + std::string(c.name) + "-" + std::to_string(race * 2 + race % 2) + "-idle", clip, 0.5f);
        }
    }
}
