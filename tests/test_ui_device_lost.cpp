/// @file
/// @brief The windows after the graphics device was taken away (src/ui/device_lost.cpp): what was
///        on show comes back; when it cannot, one message, no endless tries, and the next entry
///        works. On Windows' software device (removable_device.h).

#include "test_framework.h"

#include "gw2_fixture.h"
#include "removable_device.h"
#include "world_export_synthetic.h"

#include "castlemist/render/d3d_renderer.h"
#include "castlemist/render/device_maker.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_popups.h"
#include "detail/app_state.h"
#include "detail/atlas_export.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace ui = castlemist::ui;
namespace shell = castlemist::ui::shell;
namespace r = castlemist::render;
namespace gfx = castlemist::gfx;
namespace bv = castlemist::gw2bgfxview;

namespace {

struct Notices {
    std::vector<std::wstring> texts;
    Notices() {
        shell::PopupHost host;
        host.present = [](shell::Popup) {};
        host.notice = [this](const std::wstring& text, const std::wstring&, unsigned) { texts.push_back(text); };
        shell::set_popup_host(std::move(host));
    }
    ~Notices() { shell::set_popup_host({}); }
};

HWND hidden_window() {
    return CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 160, 120, nullptr, nullptr, nullptr, nullptr);
}

struct Views {
    std::unique_ptr<ui::AppState> app = std::make_unique<ui::AppState>();
    Views() {
        ui::bind_app_state(app.get());
        app->hwnd_preview = hidden_window();
        app->hwnd_model = hidden_window();
        app->hwnd_model_bgfx = hidden_window();
    }
    ~Views() {
        bv::shutdown();
        r::shutdown();
        gfx::shutdown();
        for (HWND w : {app->hwnd_preview, app->hwnd_model, app->hwnd_model_bgfx}) DestroyWindow(w);
        ui::bind_app_state(nullptr);
    }
};

void pump() {
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
}

/// An atlas export on the way, stopped between two of its steps on the window's thread, or null
/// without the game's archive. It writes into @p dir.
ui::ExportJob baking(HWND main_view, const std::filesystem::path& dir) {
    const char* env = std::getenv("GW2_TEST_DAT");
    std::error_code ec;
    if (castlemist::test::gate_data_free() || !env || !std::filesystem::exists(env, ec) || !castlemist::test::gw2::ensure_template())
        return nullptr;
    Gw2Dat dat;
    load_dat_file(dat, env);
    ui::AtlasExportIn in;
    in.dat_path = env;
    in.file_id = 2599148;   // a plant of several materials
    in.row = get_by_base_id(dat, in.file_id) - 1;
    in.model = load_model_by_fileid(dat, in.file_id);
    if (!in.model) return nullptr;
    for (const auto& m : in.model->materials) in.materials.insert(m.index);
    in.resolution = 256;
    in.path = (dir / "plant.glb").wstring();
    in.main_view = main_view;
    in.job = ui::begin_export_job(ui::ExportOwner::Main, "Atlas export: test", true);
    const ui::ExportJob job = in.job;
    ui::begin_atlas_export(std::move(in), [](const ui::AtlasExportResult& r) {
        std::printf("    the export ended: ok %d cancelled %d %s\n", r.gltf.ok, r.cancelled, r.gltf.error.c_str());
    });
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (job->state().step < 2 && std::chrono::steady_clock::now() < until) {
        pump();
        Sleep(1);
    }
    return job;
}

} // namespace

CM_TEST(device_lost, the_main_views_come_back_and_never_loop) {
    castlemist::test::RemovableDevices devices;
    Notices notices;
    Views v;
    if (!gfx::initialize(v.app->hwnd_preview) || !r::initialize(v.app->hwnd_model)) SKIP_NO_DEVICE("no software D3D12 device");
    ExtractedEntry e;
    e.kind = PreviewKind::Model;
    e.model = std::make_shared<ModelPreview>(castlemist::test_world::static_cube());
    r::set_model(*e.model);
    v.app->has_loaded_entry = true;
    v.app->set_current_entry(std::move(e));

    const int first = devices.made;
    ui::check_lost_views();
    CHECK_EQ(devices.made, first);   // nothing lost, nothing made

    devices.remove_all();
    ui::check_lost_views();
    CHECK(devices.made > first);
    CHECK_FALSE(r::device_lost());
    CHECK(r::submesh_count() > 0);
    CHECK(notices.texts.empty());

    // Again at once: one message, then quiet, however often it looks.
    devices.remove_all();
    const int second = devices.made;
    for (int i = 0; i < 5; ++i) ui::check_lost_views();
    pump();
    CHECK_EQ(devices.made, second);
    CHECK_EQ(notices.texts.size(), size_t(1));

    // The next entry has a view again.
    ui::wake_lost_views();
    CHECK(devices.made > second);
    r::set_model(castlemist::test_world::static_cube());
    CHECK(r::submesh_count() > 0);
    r::render();
    CHECK_FALSE(r::device_lost());
    CHECK_EQ(notices.texts.size(), size_t(1));
}

CM_TEST(device_lost, a_model_window_comes_back) {
    castlemist::test::RemovableDevices devices;
    Notices notices;
    const HWND parent = hidden_window();
    std::unique_ptr<ui::ModelSurface> s = ui::ModelSurface::create(parent);
    if (!s) {
        DestroyWindow(parent);
        SKIP_NO_DEVICE("no software D3D12 device");
    }
    const auto model = std::make_shared<const ModelPreview>(castlemist::test_world::skinned_cube());
    s->set_model(model);
    s->play_clip(0);
    devices.remove_all();
    const int before = devices.made;
    SendMessageW(s->window(), WM_TIMER, 2, 0);
    CHECK_EQ(devices.made, before + 1);
    CHECK_EQ(s->clip(), 0);
    CHECK(s->playing());
    devices.remove_all();
    for (int i = 0; i < 5; ++i) SendMessageW(s->window(), WM_TIMER, 2, 0);
    CHECK_EQ(devices.made, before + 1);   // twice in a row: given up
    s->set_model(model);
    CHECK_EQ(devices.made, before + 2);   // the next model has a view
    s.reset();
    DestroyWindow(parent);
}

// A driver update leaves only Windows' software device for a moment.
CM_TEST(device_lost, the_next_file_asks_for_the_card_again) {
    D3D_DRIVER_TYPE type = D3D_DRIVER_TYPE_WARP;
    int made = 0;
    struct Maker {
        ~Maker() { r::set_device_maker({}); }
    } maker;
    r::set_device_maker([&](const DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** swap, ID3D11Device** dev, ID3D11DeviceContext** ctx) {
        ++made;
        return desc ? D3D11CreateDeviceAndSwapChain(nullptr, type, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, desc, swap, dev, nullptr, ctx)
                    : D3D11CreateDevice(nullptr, type, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, dev, nullptr, ctx);
    });
    Views v;
    if (!gfx::initialize(v.app->hwnd_preview) || !r::initialize(v.app->hwnd_model)) SKIP_NO_DEVICE("no software device");
    CHECK(r::drawn_in_software());
    made = 0;
    ui::wake_lost_views();
    CHECK_EQ(made, 0);   // never lost: a PC with no card is not asked at every file

    v.app->ask_card_again = true;
    ui::wake_lost_views();
    CHECK_EQ(made, 1);   // asked; not there yet, so the views stay
    CHECK(v.app->ask_card_again);

    type = D3D_DRIVER_TYPE_HARDWARE;
    if (!r::card_ready()) SKIP_NO_DEVICE("no hardware D3D11 device");
    ui::wake_lost_views();
    CHECK_FALSE(r::drawn_in_software());
    CHECK_FALSE(v.app->views_down);
    made = 0;
    ui::wake_lost_views();
    CHECK_EQ(made, 0);
}

/// A reset takes the devices one after the other: here the picture and model views lose theirs first.
/// The game view has a plain one, since Windows' software device crashes by itself, on its own
/// threads, when it is taken away with a bake's work on it.
CM_TEST(device_lost, an_atlas_export_stops_and_says_so) {
    if (!bv::available()) SKIP_NO_DEVICE("built without bgfx");
    Notices notices;
    Views v;
    if (!bv::initialize(v.app->hwnd_model_bgfx)) SKIP_NO_DEVICE("no device for bgfx");
    castlemist::test::RemovableDevices devices;
    if (!gfx::initialize(v.app->hwnd_preview) || !r::initialize(v.app->hwnd_model)) SKIP_NO_DEVICE("no software D3D12 device");
    std::error_code ec;
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("cm_t100_lost_" + std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directories(dir);
    if (const ui::ExportJob job = baking(v.app->hwnd_model_bgfx, dir)) {
        CHECK_EQ(job->state().step, 2);
        devices.remove_all();
        ui::check_lost_views();
        CHECK(ui::wait_atlas_export(30000));
        CHECK(job->finished() && job->cancelled());
        CHECK_EQ(bv::view_count(), 0);
        CHECK_EQ(notices.texts.size(), size_t(1));
        if (!notices.texts.empty()) CHECK(notices.texts[0].find(L"atlas export stopped") != std::wstring::npos);
        CHECK(std::filesystem::is_empty(dir));
        CHECK_FALSE(gfx::device_lost() || r::device_lost());
    }
    std::filesystem::remove_all(dir, ec);
}

// Last by name: the device it leaves behind (RemovableDevices::last) is the only one this program gets.
CM_TEST(device_lost, then_the_game_view_starts_again) {
    if (!bv::available()) SKIP_NO_DEVICE("built without bgfx");
    castlemist::test::RemovableDevices devices;
    Notices notices;
    Views v;
    if (!gfx::initialize(v.app->hwnd_preview) || !r::initialize(v.app->hwnd_model)) SKIP_NO_DEVICE("no software D3D12 device");
    if (!bv::initialize(v.app->hwnd_model_bgfx)) SKIP_NO_DEVICE("bgfx does not run on the software device");
    bv::render();

    // With an archive: a model turned in Game 1:1, and a tool window that has a view of its own.
    const char* path = std::getenv("GW2_TEST_DAT");
    std::error_code ec;
    const bool archive = path && *path && std::filesystem::exists(path, ec) && castlemist::test::gw2::ensure_template();
    std::string error;
    bv::ViewTurn turned{};
    if (archive) {
        load_dat_file(v.app->data_gw2, path);
        const uint32_t row = get_by_base_id(v.app->data_gw2, 2596928);   // any model
        CHECK(row != 0);
        v.app->current_mft_index = row - 1;
        v.app->has_loaded_entry = true;
        v.app->bgfx_view_active = true;
        ExtractedEntry e;
        e.kind = PreviewKind::Model;
        e.model = std::make_shared<ModelPreview>(castlemist::test_world::static_cube());
        r::set_model(*e.model);
        v.app->set_current_entry(std::move(e));
        ui::sync_bgfx_view();
        CHECK(bv::has_model());
        bv::orbit(0.7f, 0.3f);
        bv::zoom(1.5f);
        turned = bv::view_turn();
    }
    bv::View* const tool = bv::create_view(v.app->hwnd_model, error);
    int told = 0;
    v.app->on_game_views_emptied[&told] = [&] { ++told; };

    devices.last = true;
    devices.remove_all();
    CHECK(bv::device_lost());
    bv::render();   // no crash
    ui::check_lost_views();
    CHECK_FALSE(bv::device_lost());
    CHECK_FALSE(v.app->bgfx_model_loaded);   // loads again when painted
    CHECK(bv::initialize(v.app->hwnd_model_bgfx));
    CHECK_EQ(told, tool ? 1 : 0);
    if (archive) {
        ui::sync_bgfx_view();
        CHECK(bv::has_model());
        const bv::ViewTurn now = bv::view_turn();
        for (int i = 0; i < 16; ++i) CHECK_NEAR(now.rot[i], turned.rot[i], 1e-5f);
        CHECK_NEAR(now.distance, turned.distance, 1e-3f);
        CHECK_FALSE(v.app->bgfx_turn_kept.has_value());   // once
    }
    bv::render();
    CHECK_FALSE(bv::device_lost());
    bv::destroy_view(tool);
}
