/// @file
/// @brief See-through surfaces in the viewer: the window shows an armor piece at once and gets them later.

#include "test_framework.h"

#include "detail/app_state.h"
#include "ripper_real_data.h"

#include "castlemist/format/content_map.h"
#include "castlemist/format/content_schema.h"

#include <chrono>
#include <memory>

namespace ui = castlemist::ui;

namespace {

size_t surfaces(const ModelPreview& m) {
    size_t n = 0;
    for (const ModelMaterialCPU& mat : m.materials) n += mat.surfaceTex >= 0;
    return n;
}

/// The dyes come from the content map: its 32 packs have consecutive file ids.
void load_dye_list(Gw2Dat& dat) {
    std::vector<MftData> entries;
    std::vector<uint32_t> ids;
    for (uint32_t i = 0; i < 32; ++i) {
        ids.push_back(castlemist::cschema::CONTENT_ROOT_FILE_ID + i);
        entries.push_back(dat.mft_data_list.at(get_by_base_id(dat, ids.back()) - 1));
    }
    castlemist::cmap::clear();
    castlemist::cmap::build(dat.file_info.file_path, entries, ids, nullptr);
    CHECK(castlemist::ripper::dye_palette() != nullptr);
}

struct Viewer {
    std::unique_ptr<ui::AppState> app = std::make_unique<ui::AppState>();
    HWND wnd = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 8, 8, HWND_MESSAGE, nullptr, nullptr, nullptr);
    Viewer() {
        app->hwnd_main = wnd;
        load_dat_file(app->data_gw2, castlemist::test_ripper::real_dat());
        app->dat_loaded = true;
        ui::bind_app_state(app.get());
    }
    ~Viewer() {
        ui::bind_app_state(nullptr);
        DestroyWindow(wnd);
    }
    /// Opens model @p file; how long the window waits for it, in ms.
    double open(uint32_t file) {
        ExtractedEntry e;
        e.kind = PreviewKind::Model;
        e.model = load_model_by_fileid(app->data_gw2, file);
        CHECK(e.model != nullptr);
        const auto t0 = std::chrono::steady_clock::now();
        ui::apply_extracted_entry(get_by_base_id(app->data_gw2, file) - 1, std::move(e));
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
    ModelPreview& model() { return *app->current_entry().model; }
    /// The next "ready" message's job, or 0 when none comes.
    uint64_t next(int ms) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        for (MSG m; std::chrono::steady_clock::now() < end; Sleep(2))
            if (PeekMessageW(&m, nullptr, ui::WM_APP_SURFACES_DONE, ui::WM_APP_SURFACES_DONE, PM_REMOVE)) return m.wParam;
        return 0;
    }
};

}  // namespace

CM_TEST(surfaces, armor_shows_first_and_gets_its_surfaces_later) {
    castlemist::test_ripper::real_dat();
    Viewer v;
    const double ms = v.open(3785484);   // gauze that reads the armor's atlas
    std::printf("    the window waited %.0f ms\n", ms);
    CHECK_EQ(surfaces(v.model()), size_t(0));
    uint64_t job = v.next(30000);
    CHECK(job != 0);
    ui::on_surfaces_done(job + 1);   // not the one asked for
    CHECK_EQ(surfaces(v.model()), size_t(0));
    ui::on_surfaces_done(job);
    CHECK_EQ(surfaces(v.model()), size_t(1));
    const auto picture = [&] {
        for (const ModelMaterialCPU& m : v.model().materials)
            if (m.surfaceTex >= 0) return v.model().textures.at(static_cast<size_t>(m.surfaceTex)).rgba;
        return std::vector<uint8_t>{};
    };
    const std::vector<uint8_t> first = picture();

    // Two dyes at once: the old surface stays until the last one's is ready, and the first one's is dropped.
    load_dye_list(v.app->data_gw2);
    CHECK(ui::rebake_armor_dyes());
    for (auto& d : v.app->armor_dyes) d.color_id = 1682;   // Abyssal Sun
    CHECK(ui::rebake_armor_dyes());
    CHECK(picture() == first);
    // An export meanwhile has the new one.
    const std::shared_ptr<ModelPreview> copy = ui::copy_shown_model();
    CHECK_EQ(surfaces(*copy), size_t(1));
    CHECK(picture() != first);
    const std::vector<uint8_t> dyed = picture();
    while (const uint64_t late = v.next(500)) ui::on_surfaces_done(late);
    CHECK(picture() == dyed);

    // Another model came before the surfaces: they are not put into it.
    v.open(3785484);
    v.open(573768);   // a solid piece
    const size_t textures = v.model().textures.size();
    while (const uint64_t late = v.next(3000)) ui::on_surfaces_done(late);
    CHECK_EQ(surfaces(v.model()), size_t(0));
    CHECK_EQ(v.model().textures.size(), textures);
    castlemist::cmap::clear();
}
