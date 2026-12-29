// The baked UV atlas export's job (src/ui/detail/atlas_export.h): the same file as a bake on the
// window's thread, and nothing left behind by a cancelled one.
#include "detail/atlas_export.h"

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"

#include <d3d11.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

using namespace castlemist::ui;
namespace bv = castlemist::gw2bgfxview;
namespace fs = std::filesystem;

namespace {

constexpr uint32_t kModel = 2599148;   // a plant of several materials
constexpr uint32_t kSize = 512;

struct Fixture {
    Gw2Dat dat;
    std::string dat_path;
    uint32_t row = 0;
    std::shared_ptr<ModelPreview> model;
    HWND wnd = nullptr;
    bool up = false;
    fs::path dir;

    Fixture() {
        if (!bv::available()) SKIP_NO_DEVICE("no Game 1:1 view in this build");
        const char* env = std::getenv("GW2_TEST_DAT");
        std::error_code ec;
        if (castlemist::test::gate_data_free() || !env || !fs::exists(env, ec)) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
        if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
        ID3D11Device* dev = nullptr;
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, nullptr)))
            SKIP_NO_DEVICE("no hardware D3D11 device");
        dev->Release();
        dat_path = env;
        load_dat_file(dat, dat_path);
        row = FIXTURE_ROW(dat, kModel, "MODL");
        model = extract_entry(dat, row).model;
        CHECK(model != nullptr);
        wnd = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        _putenv_s("GW2_GAME11_TIME", "12.5");
        up = bv::initialize(wnd);
        _putenv_s("GW2_GAME11_TIME", "");
        CHECK(up);
        dir = fs::temp_directory_path() / ("cm_test_atlas_export_" + std::to_string(GetCurrentProcessId()));
        fs::create_directories(dir);
    }
    ~Fixture() {
        stop_atlas_export();
        wait_atlas_export(60000);
        if (up) bv::shutdown();
        if (wnd) DestroyWindow(wnd);
        std::error_code ec;
        if (!dir.empty()) fs::remove_all(dir, ec);
    }
    AtlasExportIn input() const {
        AtlasExportIn in;
        in.model = std::make_shared<ModelPreview>(*model);
        in.dat_path = dat_path;
        in.row = row;
        in.file_id = kModel;
        for (const auto& m : model->materials) in.materials.insert(m.index);
        in.game_light = true;
        in.resolution = kSize;
        in.path = (dir / "plant.glb").wstring();
        in.main_view = wnd;
        in.job = begin_export_job(ExportOwner::Main, "Atlas export: test", true);
        return in;
    }
    size_t files() const { return static_cast<size_t>(std::distance(fs::directory_iterator(dir), fs::directory_iterator())); }
};

/// Runs the window's messages until @p until holds. False after two minutes.
bool pump(const std::function<bool()>& until) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::minutes(2);
    while (!until()) {
        if (std::chrono::steady_clock::now() > end) return false;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
        for (MSG msg; PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE);) DispatchMessageW(&msg);
    }
    return true;
}

std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

} // namespace

CM_TEST(atlas_export, ingame_real_same_file_as_a_bake_on_the_window_thread) {
    Fixture f;
    // The main view shows it turned, with its lights turned: the job's own view follows.
    std::string error;
    CHECK(bv::set_model(f.dat, f.row, error));
    bv::set_rig_turn(40.0f, 10.0f);
    bv::orbit(0.6f, 0.2f);

    AtlasExportIn in = f.input();
    in.turn = bv::view_turn();
    ModelPreview expected = *f.model;
    CHECK(bv::bake_model_atlas(expected, kSize, &in.materials, bv::BakeLight::Game));
    castlemist::exportgltf::GltfExportOptions opts;
    opts.modelFileId = kModel;
    opts.writeTextureLog = true;
    opts.unmirror = true;   // not a mirror image, as every model export for people
    fs::create_directories(f.dir / "sync");
    CHECK(castlemist::exportgltf::export_model_gltf(expected, (f.dir / "sync" / "plant.glb").string(), opts).ok);
    const std::string want = read(f.dir / "sync" / "plant.glb");
    fs::remove_all(f.dir / "sync");

    const bv::ViewTurn before = bv::view_turn();
    std::optional<AtlasExportResult> got;
    const ExportJob job = in.job;
    begin_atlas_export(std::move(in), [&](const AtlasExportResult& r) { got = r; });
    CHECK(pump([&] { return got.has_value(); }));
    CHECK(wait_atlas_export(5000));
    CHECK_EQ(got->gltf.error, std::string());
    CHECK(got->gltf.ok);
    CHECK_FALSE(got->cancelled);
    CHECK(got->note.empty());
    CHECK(job->finished());
    CHECK(want == read(f.dir / "plant.glb"));
    CHECK_EQ(got->gltf.glbPath, (f.dir / "plant.glb").string());
    // The main view is as it was, and the job's own is gone.
    CHECK_EQ(bv::view_count(), 0);
    CHECK(bv::has_model());
    CHECK_EQ(bv::view_turn().distance, before.distance);
    bv::set_rig_turn(0.0f, 0.0f);
}

CM_TEST(atlas_export, ingame_real_cancelled_leaves_the_old_file_and_nothing_else) {
    Fixture f;
    std::ofstream(f.dir / "plant.glb", std::ios::binary) << "the old file";
    // Cancelled in each step in turn.
    for (int step = 0; step <= 3; ++step) {
        AtlasExportIn in = f.input();
        const ExportJob job = in.job;
        std::optional<AtlasExportResult> got;
        begin_atlas_export(std::move(in), [&](const AtlasExportResult& r) { got = r; });
        CHECK(pump([&] { return got || job->state().step >= step; }));
        job->cancel();
        CHECK(pump([&] { return got.has_value(); }));
        CHECK(wait_atlas_export(5000));
        if (step == 3 && got->gltf.ok) {   // the save was done before the click: the file is whole and stays
            CHECK_FALSE(got->cancelled);
            CHECK(read(f.dir / "plant.glb").starts_with("glTF"));
            break;
        }
        CHECK(got->cancelled);
        CHECK_EQ(f.files(), size_t(1));
        CHECK_EQ(read(f.dir / "plant.glb"), std::string("the old file"));
    }
}

// The app closes in the middle: the view goes at once, the thread soon after, and no files stay.
CM_TEST(atlas_export, ingame_real_stops_with_the_app) {
    Fixture f;
    AtlasExportIn in = f.input();
    const ExportJob job = in.job;
    bool done = false;
    begin_atlas_export(std::move(in), [&](const AtlasExportResult&) { done = true; });
    AtlasExportIn next = f.input();
    const ExportJob waiting = next.job;
    begin_atlas_export(std::move(next), [&](const AtlasExportResult&) { done = true; });
    CHECK(pump([&] { return job->state().step >= 2; }));
    CHECK(stop_atlas_export());
    CHECK_FALSE(stop_atlas_export());
    CHECK(waiting->finished());
    CHECK_EQ(bv::view_count(), 0);
    CHECK(wait_atlas_export(60000));
    CHECK_FALSE(done);
    CHECK_FALSE(atlas_export_running());
    CHECK_EQ(f.files(), size_t(0));
}
