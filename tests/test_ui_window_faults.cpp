/// @file
/// @brief Tests for faults found by driving the windows in odd orders: a drag whose button-up
///        never came, a fine wheel, an export while another entry opens or the app closes, and
///        a list left narrowed by an index that is gone.

#include "test_framework.h"

#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/ui/entry_history.h"
#include "castlemist/ui/export_jobs.h"
#include "castlemist/ui/mft_listview.h"
#include "castlemist/ui/owner_listeners.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_popups.h"
#include "detail/app_state.h"
#include "detail/atlas_export.h"
#include "detail/model_view_input.h"
#include "detail/wheel_steps.h"
#include "world_export_synthetic.h"

#include <commctrl.h>
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace ui = castlemist::ui;
namespace shell = castlemist::ui::shell;
namespace mft = castlemist::mft;
namespace fs = std::filesystem;

namespace {

struct BoundApp {
    std::unique_ptr<ui::AppState> state = std::make_unique<ui::AppState>();
    BoundApp() { ui::bind_app_state(state.get()); }
    ~BoundApp() { ui::bind_app_state(nullptr); }
    ui::AppState* operator->() const { return state.get(); }
};

std::string file_text(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

/// The data after a .glb's JSON: its meshes, skins and pictures.
std::string glb_binary(const fs::path& path) {
    const std::string all = file_text(path);
    uint32_t json = 0;
    if (all.size() >= 20) std::memcpy(&json, all.data() + 12, 4);
    return json && all.size() > 20 + size_t{json} ? all.substr(20 + size_t{json}) : std::string();
}

std::string source(const char* relative) { return file_text(fs::path(CM_SOURCE_DIR) / relative); }

/// From @p head to the next line that is only a closing brace.
std::string function_text(const std::string& src, const std::string& head) {
    const size_t at = src.find(head);
    if (at == std::string::npos) return {};
    const size_t end = src.find("\n}", at);
    return src.substr(at, end == std::string::npos ? end : end - at);
}

fs::path scratch_dir(const char* name) {
    const fs::path dir = fs::temp_directory_path() / ("cm_t97_" + std::string(name) + "_" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    return dir;
}

/// Answers the save dialogs; what happens while one is open happens in @ref answer.
struct Picker {
    std::function<std::optional<fs::path>()> answer;
    int asked = 0;
    Picker() {
        ui::set_save_picker([this]() -> std::optional<std::wstring> {
            ++asked;
            const std::optional<fs::path> path = answer();
            if (!path) return std::nullopt;
            return path->wstring();
        });
    }
    ~Picker() { ui::set_save_picker({}); }
};

void show_model(BoundApp& app, std::shared_ptr<ModelPreview> model) {
    ExtractedEntry e;
    e.kind = PreviewKind::Model;
    e.model = std::move(model);
    app->set_current_entry(std::move(e));
}

/// The next glTF export's result posted to @p wnd, or null after 30 seconds.
std::unique_ptr<ui::GltfExportMsg> next_gltf(HWND wnd) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    MSG m;
    while (!PeekMessageW(&m, wnd, ui::WM_APP_GLTF_EXPORT_DONE, ui::WM_APP_GLTF_EXPORT_DONE, PM_REMOVE)) {
        if (std::chrono::steady_clock::now() >= until) return nullptr;
        Sleep(5);
    }
    CHECK_EQ(m.wParam, WPARAM(1));
    return std::unique_ptr<ui::GltfExportMsg>(reinterpret_cast<ui::GltfExportMsg*>(m.lParam));
}

} // namespace

// Save dialogs opened with an empty name.
CM_TEST(window_faults, a_save_starts_with_the_name_or_the_id_and_says_where_it_went) {
    BoundApp app;
    app->hwnd_status_label = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, nullptr, nullptr);
    app->has_loaded_entry = true;
    app->current_mft_index = 41;
    CHECK(ui::suggested_save_name(L".glb") == L"42.glb");   // no name and no file id: the base id
    app->set_loose({L"C:\\stuff\\my sword.modl", 10});
    CHECK(ui::suggested_save_name(L".glb") == L"my sword.glb");
    app->clear_loose();
    app->made_title = "Bob: the <NPC>?";
    CHECK(ui::suggested_save_name(L"") == L"Bob_ the _NPC__");
    app->made_title = std::string(300, 'x');
    CHECK_EQ(ui::suggested_save_name(L".png").size(), size_t(84));
    app->clear_loose();   // another entry: the body's name goes
    CHECK(app->made_title.empty());
    CHECK(ui::decompressed_extension({'D', 'D', 'S', ' ', 1}) == L".dds");
    CHECK(ui::decompressed_extension({'P', 'F', 5, 0}) == L".bin");
    CHECK(ui::decompressed_extension({}) == L".bin");

    ExtractedEntry e;
    e.kind = PreviewKind::Image;
    e.is_image = true;
    e.preview_dxgi_format = 28;
    e.preview_width = 2;
    e.preview_height = 1;
    e.preview_pitch = 8;
    e.preview_pixels = {255, 0, 0, 255, 0, 255, 0, 128};
    app->set_current_entry(std::move(e));
    const fs::path dir = scratch_dir("png");
    Picker picker;
    picker.answer = [&] { return std::optional<fs::path>(dir / "a.png"); };
    ui::do_export_png(nullptr);
    CHECK_EQ(picker.asked, 1);
    const auto status = [&] {
        wchar_t text[600] = L"";
        GetWindowTextW(app->hwnd_status_label, text, 600);
        return std::wstring(text);
    };
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (status().rfind(L"Saved ", 0) != 0 && std::chrono::steady_clock::now() < until) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(5);
    }
    CHECK(status() == L"Saved " + (dir / "a.png").wstring());
    CHECK_EQ(file_text(dir / "a.png").substr(1, 3), std::string("PNG"));
    DestroyWindow(app->hwnd_status_label);
    fs::remove_all(dir);
}

// "Open model" of a race-body NPC left the header of the map selected before it.
CM_TEST(window_faults, a_made_model_is_named_by_itself) {
    BoundApp app;
    app->current_mft_index = 7;
    ui::show_made_model(std::make_shared<ModelPreview>(), "xyz.abc", "NPC 1202, asuramale body, look 1 of 3");
    CHECK_EQ(shell::made_preview().title, std::string("xyz.abc"));
    CHECK_EQ(app->current_mft_index, UINT32_MAX);   // no archive row
    ui::apply_extracted_entry(7, ExtractedEntry{});
    CHECK(shell::made_preview().title.empty());
}

// Alt+Tab, a message box or a menu takes the mouse with no button-up: the picture kept
// following the cursor afterwards with no button held.
CM_TEST(window_faults, a_drag_ends_when_the_mouse_is_taken_away) {
    BoundApp app;
    app->preview_dragging = true;
    ui::PreviewWndProc(nullptr, WM_CAPTURECHANGED, 0, 0);
    CHECK_FALSE(app->preview_dragging);

    app->model_dragging = true;
    ui::ModelWndProc(nullptr, WM_CAPTURECHANGED, 0, 0);
    CHECK_FALSE(app->model_dragging);
}

// A touchpad turns the wheel by parts of a notch; each was cut to none.
CM_TEST(window_faults, a_part_of_a_wheel_notch_counts) {
    CHECK_NEAR(ui::wheel_notches(MAKEWPARAM(0, 30)), 0.25f, 1e-6);
    CHECK_NEAR(ui::wheel_notches(MAKEWPARAM(0, static_cast<WORD>(-60))), -0.5f, 1e-6);
    CHECK_NEAR(ui::wheel_notches(MAKEWPARAM(0, 240)), 2.f, 1e-6);
}

// Closing asked only for a map, sky or Unity export: a model's or a character's was cut short.
CM_TEST(window_faults, closing_asks_for_any_running_export) {
    CHECK(ui::running_export_question().empty());
    const ui::ExportJob job = ui::begin_export_job(ui::ExportOwner::Npc, "NPC export: Rytlock", false);
    CHECK(ui::running_export_question().find(L"NPC export: Rytlock is still running.") == 0);
    job->finish();
    CHECK(ui::running_export_question().empty());
}

// Both exports wrote one shared result: the second to end was told twice, or a half-written one.
CM_TEST(window_faults, two_model_exports_each_report_their_own_file) {
    const HWND wnd = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!wnd) SKIP_NO_DEVICE("no window");
    const fs::path dir = scratch_dir("glb");
    const auto model = std::make_shared<const ModelPreview>(castlemist::test_world::static_cube());
    std::set<std::string> want, got;
    for (const char* name : {"one", "two"}) {
        const std::string path = (dir / (std::string(name) + ".glb")).string();
        want.insert(std::string(name) + "|" + name);
        ui::start_gltf_export(wnd, model, path, 0, name, ui::begin_export_job(ui::ExportOwner::Main, name, false));
    }
    for (int i = 0; i < 2; ++i) {
        const auto msg = next_gltf(wnd);
        CHECK(msg && msg->result.ok);
        if (msg) got.insert(fs::path(msg->result.glbPath).stem().string() + "|" + msg->note);
    }
    DestroyWindow(wnd);
    std::error_code ec;
    fs::remove_all(dir, ec);
    CHECK(got == want);
}

// The atlas export and a plain one can run at once: each tells its own file and notes.
CM_TEST(window_faults, an_atlas_export_and_a_plain_one_each_report_their_own_file) {
    const HWND wnd = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!wnd) SKIP_NO_DEVICE("no window");
    const fs::path dir = scratch_dir("atlas");
    BoundApp app;
    std::vector<std::wstring> told;
    shell::PopupHost host;
    host.present = [](shell::Popup) {};
    host.notice = [&](const std::wstring& text, const std::wstring&, unsigned) { told.push_back(text); };
    shell::set_popup_host(std::move(host));
    app->has_loaded_entry = true;
    app->current_mft_index = 7;
    show_model(app, std::make_shared<ModelPreview>(castlemist::test_world::static_cube()));
    Picker picker;
    picker.answer = [&] { return dir / (picker.asked == 1 ? "atlas.glb" : "plain.glb"); };
    ui::do_export_gltf_model_atlas(wnd);
    shell::popup_click(shell::Popup::BakeSelect, shell::bs_ctl::kOk);
    for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) DispatchMessageW(&m);   // it answers from the loop
    ui::do_export_gltf_model(wnd);   // posts to wnd, which is asked last
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (told.empty() && std::chrono::steady_clock::now() < until) {
        MSG m;
        while (PeekMessageW(&m, nullptr, WM_TIMER, WM_TIMER, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(5);
    }
    const auto plain = next_gltf(wnd);
    CHECK_EQ(picker.asked, 2);
    CHECK_EQ(told.size(), size_t(1));
    if (!told.empty()) {   // no Game 1:1 view here, so it says that nothing was baked
        CHECK(told[0].find(L"atlas.glb") != std::wstring::npos);
        CHECK(told[0].find(L"could not be baked") != std::wstring::npos);
        CHECK(told[0].find(L"plain.glb") == std::wstring::npos);
    }
    CHECK(plain && plain->result.ok && plain->note.empty());
    if (plain) CHECK_EQ(fs::path(plain->result.glbPath).filename().string(), std::string("plain.glb"));
    CHECK(ui::wait_atlas_export(10000));
    // Both the right way round, not as a mirror image.
    const auto geometry = [&](bool unmirror) {
        castlemist::exportgltf::GltfExportOptions opts;
        opts.unmirror = unmirror;
        const fs::path glb = dir / "asked.glb";
        CHECK(castlemist::exportgltf::export_model_gltf(castlemist::test_world::static_cube(), glb.string(), opts).ok);
        return glb_binary(glb);
    };
    const std::string right = geometry(true);
    CHECK(right != geometry(false));
    CHECK(glb_binary(dir / "atlas.glb") == right);
    CHECK(glb_binary(dir / "plain.glb") == right);
    for (const auto& e : fs::directory_iterator(dir))   // no unfinished files
        CHECK(e.is_regular_file() && e.path().filename().string().find("tmp") == std::string::npos);
    shell::set_popup_host({});
    DestroyWindow(wnd);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// A far copy (the rough one the game shows at a distance) lay on top of the model in the file.
CM_TEST(window_faults, a_model_export_leaves_out_far_copies_and_says_so) {
    const HWND wnd = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!wnd) SKIP_NO_DEVICE("no window");
    if (ui::model_export_far_copies()) SKIP_NO_DEVICE("this user keeps the far copies");
    const fs::path dir = scratch_dir("far");
    BoundApp app;
    std::vector<std::wstring> told;
    shell::PopupHost host;
    host.present = [](shell::Popup) {};
    host.notice = [&](const std::wstring& text, const std::wstring&, unsigned kind) { told.push_back(std::to_wstring(kind) + text); };
    shell::set_popup_host(std::move(host));
    app->has_loaded_entry = true;
    auto model = std::make_shared<ModelPreview>(castlemist::test_world::static_cube());
    model->textures[0].rgba.assign(2 * 2 * 4, 255);
    model->meshes.push_back(ModelMeshCPU(model->meshes[0]));
    model->meshes[1].meshFlags = castlemist::extract::kMeshFlagLodProxy;
    show_model(app, model);
    Picker picker;
    picker.answer = [&] { return dir / "far.glb"; };
    ui::do_export_gltf_model(wnd);
    auto msg = next_gltf(wnd);
    CHECK(msg && msg->result.ok && msg->far_copies == 1);
    if (msg) ui::on_gltf_export_done(wnd, reinterpret_cast<LPARAM>(msg.release()));
    CHECK_EQ(told.size(), size_t(1));
    if (!told.empty()) {   // it is no warning
        CHECK(told[0].starts_with(std::to_wstring(MB_ICONINFORMATION)));
        CHECK(told[0].find(L"1 far copy was left out") != std::wstring::npos);
    }
    CHECK_EQ(model->meshes[1].indices.size(), model->meshes[0].indices.size());   // the model on show keeps it
    castlemist::exportgltf::GltfExportOptions opts;
    opts.unmirror = true;
    model->meshes.pop_back();
    CHECK(castlemist::exportgltf::export_model_gltf(*model, (dir / "one.glb").string(), opts).ok);
    CHECK(glb_binary(dir / "far.glb") == glb_binary(dir / "one.glb"));
    shell::set_popup_host({});
    DestroyWindow(wnd);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// The save dialog runs a message loop, in which an entry still loading takes the shown one's
// place, and an animation file's clips change in place: what is saved is what was asked for.
CM_TEST(window_faults, an_export_saves_the_entry_shown_before_its_dialog) {
    const HWND wnd = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!wnd) SKIP_NO_DEVICE("no window");
    const fs::path dir = scratch_dir("entry");
    BoundApp app;
    app->has_loaded_entry = true;
    Picker picker;

    ExtractedEntry bytes;
    bytes.decompressed = {1, 2, 3};
    app->set_current_entry(std::move(bytes));
    picker.answer = [&] {
        ExtractedEntry other;
        other.decompressed = {9};
        app->set_current_entry(std::move(other));
        return dir / "entry.bin";
    };
    ui::do_export(wnd, false);
    CHECK(file_text(dir / "entry.bin") == std::string("\1\2\3"));

    auto model = std::make_shared<ModelPreview>(castlemist::test_world::skinned_cube());
    model->textures[0].rgba.assign(2 * 2 * 4, 255);
    const size_t clips = model->animClips.size();
    CHECK(clips > 0);
    show_model(app, model);
    picker.answer = [&] {
        show_model(app, nullptr);
        return dir / "texture.png";
    };
    ui::do_save_model_texture(wnd, model->textures[0].fileId);
    CHECK(fs::exists(dir / "texture.png"));

    show_model(app, model);
    picker.answer = [&] {
        model->animClips.clear();
        model->animationTokens.clear();
        show_model(app, nullptr);
        return dir / "model.glb";
    };
    ui::do_export_gltf_model(wnd);
    const auto msg = next_gltf(wnd);
    CHECK(msg && msg->result.ok);
    if (msg) CHECK_EQ(msg->result.animations.size(), clips);
    DestroyWindow(wnd);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// The same for VRChat: the question about many animations names the clips from before the dialog.
CM_TEST(window_faults, a_vrchat_export_keeps_the_clips_shown_before_its_dialog) {
    BoundApp app;
    std::wstring asked;
    shell::PopupHost host;
    host.present = [](shell::Popup) {};
    host.ask = [&](const std::wstring& a, const std::wstring& b, const std::wstring& c, const std::wstring& d,
                   std::function<void(bool)>, std::function<void()>) { asked = a + b + c + d; };
    shell::set_popup_host(std::move(host));
    const auto model = std::make_shared<ModelPreview>(castlemist::test_world::skinned_cube());
    model->animClips.resize(70, model->animClips.at(0));
    model->animationTokens.resize(70, model->animationTokens.empty() ? 0 : model->animationTokens[0]);
    app->has_loaded_entry = true;
    show_model(app, model);
    Picker picker;
    picker.answer = [&] {
        model->animClips.clear();
        model->animationTokens.clear();
        return fs::path("C:/none/model");
    };
    ui::do_export_vrchat_model(nullptr);   // it asks, and nothing answers: no export starts
    shell::set_popup_host({});
    CHECK_EQ(picker.asked, 1);
    CHECK(asked.find(L"Export all 70 animations?") != std::wstring::npos);
}

// The materials to bake were chosen for one model; anim_show_host puts another under the same entry.
CM_TEST(window_faults, an_atlas_export_stops_when_its_model_is_gone) {
    BoundApp app;
    shell::PopupHost host;
    host.present = [](shell::Popup) {};
    shell::set_popup_host(std::move(host));
    app->has_loaded_entry = true;
    app->current_mft_index = 7;
    const auto model = std::make_shared<ModelPreview>(castlemist::test_world::static_cube());
    Picker picker;
    picker.answer = [] { return std::nullopt; };
    for (const bool swapped : {false, true}) {
        show_model(app, model);
        picker.asked = 0;
        ui::do_export_gltf_model_atlas(nullptr);
        CHECK(shell::popup_open(shell::Popup::BakeSelect));
        if (swapped) show_model(app, std::make_shared<ModelPreview>(*model));
        shell::popup_click(shell::Popup::BakeSelect, shell::bs_ctl::kOk);
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        CHECK_EQ(picker.asked, swapped ? 0 : 1);
    }
    shell::set_popup_host({});
}

// Those that wait for the running one take their turns; one cancelled meanwhile never starts.
CM_TEST(window_faults, a_waiting_atlas_export_can_be_cancelled) {
    const fs::path dir = scratch_dir("atlas_queue");
    std::vector<std::string> told;
    std::vector<ui::ExportJob> jobs;
    for (const char* name : {"one", "gone", "two"}) {
        ui::AtlasExportIn in;
        in.model = std::make_shared<ModelPreview>(castlemist::test_world::static_cube());
        in.path = (dir / (std::string(name) + ".glb")).wstring();
        in.job = ui::begin_export_job(ui::ExportOwner::Main, name, true);
        jobs.push_back(in.job);
        ui::begin_atlas_export(std::move(in), [&told, name](const ui::AtlasExportResult& r) {
            told.push_back(std::string(name) + (r.cancelled ? " cancelled" : r.gltf.ok ? " saved" : " failed"));
        });
    }
    CHECK(told.empty());   // each answers from the message loop
    CHECK_EQ(jobs[1]->state().text, std::string("Waiting for the export before it"));
    jobs[1]->cancel();
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (told.size() < 3 && std::chrono::steady_clock::now() < until) {
        for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) DispatchMessageW(&m);
        Sleep(5);
    }
    CHECK_EQ(told.size(), size_t(3));
    CHECK(std::set<std::string>(told.begin(), told.end()) ==
          (std::set<std::string>{"one saved", "gone cancelled", "two saved"}));
    CHECK(jobs[1]->finished());
    CHECK(fs::exists(dir / "one.glb") && fs::exists(dir / "two.glb") && !fs::exists(dir / "gone.glb"));
    CHECK(ui::wait_atlas_export(10000));
    CHECK_FALSE(ui::stop_atlas_export());
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// One slot held the waiting export: a second one within its half second took the first's place.
CM_TEST(window_faults, two_atlas_exports_in_a_row_both_save) {
    const HWND wnd = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!wnd) SKIP_NO_DEVICE("no window");
    const fs::path dir = scratch_dir("atlas");
    BoundApp app;
    shell::PopupHost host;
    host.present = [](shell::Popup) {};
    std::set<std::string> got;
    host.notice = [&](const std::wstring& text, const std::wstring&, unsigned) {
        for (const wchar_t* name : {L"one.glb", L"two.glb"})
            if (text.find(name) != std::wstring::npos) got.insert(fs::path(name).string());
    };
    shell::set_popup_host(std::move(host));
    app->has_loaded_entry = true;
    app->current_mft_index = 7;
    show_model(app, std::make_shared<ModelPreview>(castlemist::test_world::static_cube()));
    Picker picker;
    picker.answer = [&] { return dir / (picker.asked == 1 ? "one.glb" : "two.glb"); };
    for (int i = 0; i < 2; ++i) {
        ui::do_export_gltf_model_atlas(wnd);
        shell::popup_click(shell::Popup::BakeSelect, shell::bs_ctl::kOk);
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);   // it answers from the loop
    }
    CHECK_EQ(picker.asked, 2);
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (got.size() < 2 && std::chrono::steady_clock::now() < until) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            DispatchMessageW(&m);
        }
        Sleep(5);
    }
    CHECK(fs::exists(dir / "one.glb") && fs::exists(dir / "two.glb"));
    CHECK(ui::wait_atlas_export(10000));
    shell::set_popup_host({});
    DestroyWindow(wnd);
    std::error_code ec;
    fs::remove_all(dir, ec);
    CHECK(got == (std::set<std::string>{"one.glb", "two.glb"}));
}

// A map export that ended with no report said nothing, and its menu item stayed grey.
CM_TEST(window_faults, a_map_export_that_breaks_says_so) {
    BoundApp app;
    std::wstring said;
    shell::PopupHost host;
    host.present = [](shell::Popup) {};
    host.notice = [&](const std::wstring& text, const std::wstring&, unsigned) { said += text; };
    shell::set_popup_host(std::move(host));
    app->hwnd_status_label = CreateWindowExW(0, L"STATIC", L"Exporting world", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    ui::on_world_export_done(nullptr, 0);
    wchar_t status[64]{};
    GetWindowTextW(app->hwnd_status_label, status, 64);
    DestroyWindow(app->hwnd_status_label);
    shell::set_popup_host({});
    CHECK(said.find(L"The map was not exported.") == 0);
    CHECK(std::wstring(status) == L"Map export failed.");
}

// Quitting anyway ended the process's statics under a model's or character's export.
CM_TEST(window_faults, closing_waits_for_every_export) {
    CHECK(ui::wait_export_jobs(0));
    const ui::ExportJob job = ui::begin_export_job(ui::ExportOwner::Character, "Character export: Test", false);
    CHECK_FALSE(ui::wait_export_jobs(20));
    std::thread worker([job] {
        Sleep(50);
        job->finish();
    });
    CHECK(ui::wait_export_jobs(10000));
    worker.join();
}

// A touchpad's small moves were each cut to no step in the hex view and the gallery.
CM_TEST(window_faults, small_wheel_moves_add_up_to_a_step) {
    int left = 0;
    const auto turn = [&](int delta) { return ui::take_wheel_steps(left, MAKEWPARAM(0, static_cast<WORD>(delta))); };
    CHECK_EQ(turn(50), 0);
    CHECK_EQ(turn(50), 0);
    CHECK_EQ(turn(50), 1);
    CHECK_EQ(left, 30);
    CHECK_EQ(turn(-150), -1);
    CHECK_EQ(left, 0);
    CHECK_EQ(turn(240), 2);
}

// Building the index started the download of every game name. Only the menu item (which
// the Data status, Armor sets and wardrobe buttons press) and the setup window's step may.
CM_TEST(window_faults, only_a_click_downloads_all_names) {
    std::string callers;
    for (const auto& f : fs::directory_iterator(fs::path(CM_SOURCE_DIR) / "src/ui")) {
        if (f.path().extension() != ".cpp") continue;
        const std::string src = file_text(f.path());
        for (size_t at = 0; (at = src.find("download_all_names(", at)) != std::string::npos; ++at)
            callers += (callers.empty() ? "" : " ") + f.path().filename().string();
    }
    CHECK_EQ(callers, std::string("content_names.cpp content_names.cpp setup_wizard.cpp window_proc.cpp"));
    // The index build still gets the content map, which names files without a download.
    const std::string ops = source("src/ui/file_ops.cpp");
    const size_t done = ops.find("L\"Index build finished.\"");
    CHECK(done != std::string::npos && ops.find("ensure_content_map(hwnd)", done) < ops.find("case BuildOutcome::Cancelled:", done));
}

// While an entry loaded, or after it failed to, the inspector kept the last one's details.
CM_TEST(window_faults, the_last_details_go_when_the_next_entry_opens) {
    const std::string src = source("src/ui/preview.cpp");
    const size_t opened = src.find("    announce_entry_opened(mft_index);");
    const size_t cleared = src.rfind("\n    castlemist::info::show_dat_info(g_app->hwnd_info, g_app->data_gw2);", opened);
    const size_t wiped = src.rfind("show_loading(true, mft_index);", opened);
    CHECK(opened != std::string::npos && cleared != std::string::npos && wiped < cleared);
}

// hairline.brighter() is white in the light theme: check boxes and dimmed icons were not there.
CM_TEST(window_faults, no_line_is_brightened_into_the_light_theme) {
    size_t files = 0;
    for (const auto& f : fs::directory_iterator(fs::path(CM_SOURCE_DIR) / "src/shell/ui")) {
        if (f.path().extension() != ".slint") continue;
        ++files;
        if (source(("src/shell/ui/" + f.path().filename().string()).c_str()).find("Theme.hairline.brighter(") != std::string::npos)
            castlemist::test::fail(__FILE__, __LINE__, f.path().filename().string() + ": use Theme.edge()");
    }
    CHECK(files > 20);
}

// The Character Ripper, the NPC catalogue and Armor sets stayed in memory after they closed, 20 MB of the
// graphics card each time: a callback of their window held on to the window.
CM_TEST(window_faults, no_callback_of_a_window_keeps_the_window) {
    const std::regex holds(R"(\[(?:[^\[\]]*, *)?(?:ui|\w+ *= *ui)(?: *,[^\[\]]*)?\]\s*[({])");
    CHECK(std::regex_search("f([ui, surface] { });", holds) && std::regex_search("f([this, w = ui](int) { });", holds));
    CHECK(!std::regex_search("f([&ui, surface] { });", holds) && !std::regex_search("f([weak = Weak(ui)] { });", holds));
    size_t files = 0;
    for (const auto& f : fs::directory_iterator(fs::path(CM_SOURCE_DIR) / "src/shell")) {
        const std::string name = f.path().filename().string();
        if ((f.path().extension() != ".cpp" && f.path().extension() != ".h") || name.find("_tour") != std::string::npos) continue;
        ++files;
        if (std::regex_search(file_text(f.path()), holds)) castlemist::test::fail(__FILE__, __LINE__, name + ": take a slint::ComponentWeakHandle");
    }
    CHECK(files > 60);
}

// A viewer's least height (a portal manifest's) pushed the status bar out of the window.
CM_TEST(window_faults, the_preview_never_pushes_the_status_bar_out) {
    const std::string src = source("src/shell/ui/shell.slint");
    const size_t pane = src.find("preview := PreviewPane {");
    CHECK(pane != std::string::npos);
    CHECK(src.find("min-height: 0px;", pane) < src.find("has-entry: root.has-entry;", pane));
}

// The filters went back to "all" with the index, but the list kept the old one's rows.
CM_TEST(window_faults, an_index_that_goes_takes_its_filter_along) {
    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    const HWND parent = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 400, 300, nullptr, nullptr, nullptr, nullptr);
    if (!parent) SKIP_NO_DEVICE("no window");
    {
        BoundApp app;
        app->hwnd_list = mft::create(parent, GetModuleHandleW(nullptr), 1);
        app->data_gw2.mft_data_list.resize(5);
        for (uint32_t b = 1; b <= 5; ++b) app->data_gw2.mft_base_id_data_list.push_back({{b + 1000}, b});
        mft::set_source(app->hwnd_list, app->data_gw2, false);
        app->dat_loaded = true;
        app->index_loaded = true;
        app->hwnd_filter_type = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST, 0, 0, 90, 90, parent,
                                                nullptr, nullptr, nullptr);
        for (const wchar_t* item : {L"(all)", L"MODL"})
            SendMessageW(app->hwnd_filter_type, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item));
        SendMessageW(app->hwnd_filter_type, CB_SETCURSEL, 1, 0);
        mft::set_filter(app->hwnd_list, {2, 4});
        CHECK_EQ(ListView_GetItemCount(app->hwnd_list), 2);

        ui::reject_open_index();
        CHECK_EQ(SendMessageW(app->hwnd_filter_type, CB_GETCURSEL, 0, 0), LRESULT(0));
        CHECK_EQ(ListView_GetItemCount(app->hwnd_list), 5);
        DestroyWindow(parent);
    }
}

// Opening an index filtered by it before it was known to answer: the ids it did not have left the
// list empty, and nothing filtered again once it was refused.
CM_TEST(window_faults, a_refused_index_leaves_the_list_searched_without_it) {
    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    const HWND parent = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 400, 300, nullptr, nullptr, nullptr, nullptr);
    if (!parent) SKIP_NO_DEVICE("no window");
    {
        BoundApp app;
        app->hwnd_list = mft::create(parent, GetModuleHandleW(nullptr), 1);
        app->data_gw2.mft_data_list.resize(5);
        for (uint32_t b = 1; b <= 5; ++b) app->data_gw2.mft_base_id_data_list.push_back({{b + 1000}, b});
        mft::set_source(app->hwnd_list, app->data_gw2, false);
        app->dat_loaded = true;
        app->index_loaded = true;   // the index before this one
        app->hwnd_search_edit = CreateWindowExW(0, L"EDIT", L"3", WS_CHILD, 0, 0, 90, 20, parent, nullptr, nullptr, nullptr);
        app->hwnd_filter_type = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST, 0, 0, 90, 90, parent,
                                                nullptr, nullptr, nullptr);
        for (const wchar_t* item : {L"(all)", L"MODL"})
            SendMessageW(app->hwnd_filter_type, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item));
        SendMessageW(app->hwnd_filter_type, CB_SETCURSEL, 1, 0);

        ui::finish_open_index(nullptr, true);   // no index is open: refused
        CHECK_FALSE(app->index_loaded);
        CHECK_EQ(SendMessageW(app->hwnd_filter_type, CB_GETCURSEL, 0, 0), LRESULT(0));
        CHECK_EQ(ListView_GetItemCount(app->hwnd_list), 1);
        DestroyWindow(parent);
    }
}

// Back and Forward go through the entries; a step's own EntryOpened adds nothing.
CM_TEST(window_faults, the_history_steps_and_cuts) {
    shell::EntryHistory h;
    CHECK(!h.can_step(-1) && !h.can_step(1));
    CHECK_EQ(h.step(-1), 0u);
    CHECK(h.opened(10, 1) == size_t(0));
    CHECK(h.opened(20, 1) == size_t(1));
    CHECK(h.opened(30, 1) == size_t(2));
    CHECK_FALSE(h.opened(30, 1).has_value());
    for (const uint32_t want : {20u, 10u}) {
        CHECK_EQ(h.step(-1), want);
        CHECK_FALSE(h.opened(want, 1).has_value());
    }
    CHECK_EQ(h.size(), size_t(3));
    CHECK_EQ(h.step(1), 20u);
    CHECK(h.opened(40, 1) == size_t(2));   // another entry: 30 is gone
    CHECK(!h.can_step(1) && h.base(2) == 40);
    CHECK_EQ(h.step(-1), 20u);
    CHECK(h.cut_forward());
    CHECK_FALSE(h.cut_forward());
    CHECK(h.opened(20, 2) == size_t(0));   // the same id in another archive is another entry
    CHECK_EQ(h.size(), size_t(1));
    CHECK_EQ(h.archive(), uint64_t(2));
}

// Back twice, quickly: the second step came before the shell had read the first one's
// EntryOpened, which then cut the forward history. The order is the shell's own, which no test links.
CM_TEST(window_faults, the_shell_reads_what_waits_before_it_steps) {
    const std::string step = function_text(source("src/shell/shell_app.cpp"), "void App::go_history(int step) {");
    CHECK(step.find("history.step(") != std::string::npos);
    CHECK(step.find("drain_events();") < step.find("history."));
}

// A menu's pick is dropped when another entry, model or archive came on show meanwhile.
CM_TEST(window_faults, what_is_on_show_is_told_apart) {
    BoundApp app;
    app->has_loaded_entry = true;
    app->current_mft_index = 7;
    const auto model = std::make_shared<ModelPreview>();
    show_model(app, model);
    const shell::ShownEntry was = shell::shown_entry();
    CHECK(shell::shown_entry() == was);
    show_model(app, std::make_shared<ModelPreview>());
    CHECK(shell::shown_entry() != was);
    show_model(app, model);
    CHECK(shell::shown_entry() == was);
    app->current_mft_index = 8;
    CHECK(shell::shown_entry() != was);
    app->current_mft_index = 7;
    shell::next_archive_generation();
    CHECK(shell::shown_entry() != was);
}

// The keys window opened from one window and asked for again by another told only the first, and
// told one that asked twice two times.
CM_TEST(window_faults, everyone_who_asked_is_told_once) {
    ui::OwnerListeners list;
    const auto window = [](uintptr_t n) { return reinterpret_cast<HWND>(n); };
    int first = 0, old = 0, second = 0;
    list.set(window(1), [&] { ++old; });
    list.set(window(2), [&] {
        ++second;
        list.set(window(3), {});   // asks while it is told
    });
    list.set(window(1), [&] { ++first; });
    list.tell();
    CHECK(first == 1 && old == 0 && second == 1);
    list.tell();
    CHECK(first == 2 && second == 2);
    list.clear();
    list.tell();
    CHECK(first == 2 && second == 2);
}

// A damaged entry was saved like a good one.
CM_TEST(window_faults, a_damaged_file_is_not_saved_without_a_word) {
    BoundApp app;
    std::wstring said;
    shell::PopupHost host;
    host.notice = [&](const std::wstring& text, const std::wstring&, UINT) { said = text; };
    shell::set_popup_host(std::move(host));
    struct Reset { ~Reset() { shell::set_popup_host({}); } } reset;
    const fs::path dir = scratch_dir("damaged");
    Picker picker;
    picker.answer = [&] { return std::optional<fs::path>(dir / "a.bin"); };
    ExtractedEntry e;
    e.compressed = {1, 2, 3};
    e.decompressed = {4, 5};
    e.damage = "the checksum of part 1 of 1 is wrong";
    app->set_current_entry(std::move(e));
    app->has_loaded_entry = true;
    ui::do_export(nullptr, false);
    CHECK_EQ(picker.asked, 0);
    CHECK(said == L"The file was not saved: the checksum of part 1 of 1 is wrong");
    ui::do_export(nullptr, true);   // the stored bytes, as the archive holds them
    CHECK_EQ(file_text(dir / "a.bin"), std::string("\1\2\3"));
    fs::remove_all(dir);
}
