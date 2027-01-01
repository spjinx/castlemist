/// @file
/// @brief The Variants of the model on show (castlemist/ui/shell_variants.h): the rows, and putting a look
///        on in both views.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/ui/shell_model_info.h"
#include "castlemist/ui/shell_variants.h"
#include "detail/app_state.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace ui = castlemist::ui;
namespace shell = castlemist::ui::shell;
namespace ex = castlemist::extract;
namespace r = castlemist::render;
namespace gv = castlemist::gw2bgfxview;

namespace {

/// "As it is*|Red", the chosen ones with a star.
std::string text(const std::vector<shell::LookRow>& rows) {
    std::string s;
    for (const auto& v : rows) s += (s.empty() ? "" : "|") + v.name + (v.chosen ? "*" : "");
    return s;
}

int row_of(const shell::VariantFollower& f, const char* name) {
    for (size_t i = 0; i < f.rows().size(); ++i)
        if (f.rows()[i].name == name) return static_cast<int>(i);
    return -1;
}

/// How many parts the main view draws.
int shown_parts() {
    int n = 0;
    for (int i = 0; i < r::submesh_count(); ++i) n += r::part_shown(i);
    return n;
}

/// The window's messages until the materials are there.
void settle(shell::VariantFollower& f) {
    const ULONGLONG t0 = GetTickCount64();
    while (f.busy() && GetTickCount64() - t0 < 60000) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(5);
    }
    f.refresh();
}

struct Viewer {
    std::unique_ptr<ui::AppState> app = std::make_unique<ui::AppState>();
    HWND model = window(), game = window();
    static HWND window() { return CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 160, 120, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr); }
    explicit Viewer(const char* path) {
        ui::bind_app_state(app.get());
        load_dat_file(app->data_gw2, path);
        app->dat_loaded = true;
        app->hwnd_model = model;
        app->hwnd_model_bgfx = game;
        CHECK(r::initialize(model));
    }
    ~Viewer() {
        ui::stop_anim_timer();
        ui::bind_app_state(nullptr);
        r::shutdown();
        gv::shutdown();
        DestroyWindow(game);
        DestroyWindow(model);
    }
    void open(uint32_t file) {
        const uint32_t base = get_by_base_id(app->data_gw2, file);
        CHECK(base != 0);
        ExtractedEntry e = extract_entry(app->data_gw2, base - 1);
        CHECK(e.model != nullptr);
        ui::apply_extracted_entry(base - 1, std::move(e));
    }
    const ModelPreview& now() const { return *app->current_entry().model; }
};

const char* data() {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    return path;
}

} // namespace

CM_TEST(shell_variants, the_rows_and_which_is_on) {
    ex::PartLooks parts;
    parts.looks = {{"Green", "drawnb", 3, {2, 3}}, {"Off", "off", 4, {4}}};
    parts.rest = {0, 1};
    const std::vector<ex::MaterialSet> sets = {{77, "Winter", "winter", false}};
    CHECK(shell::look_rows({}, {}, -1, 0).empty());
    CHECK_EQ(text(shell::look_rows(parts, {}, -1, 0)), std::string("As it is*|Green|Off"));
    CHECK_EQ(text(shell::look_rows(parts, sets, 2, 0)), std::string("As it is|Green*|Off|Winter"));
    CHECK_EQ(text(shell::look_rows(parts, sets, 1, 77)), std::string("As it is|Green|Off|Winter*"));
    CHECK_EQ(text(shell::look_rows(parts, sets, 4, 77)), std::string("As it is|Green|Off*|Winter*"));   // both kinds at once
    CHECK_EQ(text(shell::look_rows(parts, sets, 9, 5)), std::string("As it is*|Green|Off|Winter"));     // a clip that is no look
    // A gadget's States are the same clips.
    CHECK_EQ(text(shell::look_rows(parts, sets, 4, 0, false)), std::string("As it is*|Winter"));
    CHECK(shell::look_rows(parts, {}, 4, 0, false).empty());
    const auto rows = shell::look_rows(parts, {}, -1, 0);
    CHECK_EQ(rows[1].detail, std::string("drawnb"));
    CHECK_EQ(rows[2].detail, std::string());   // "Off" says it
}

CM_TEST(shell_variants, nothing_is_on_show) {
    shell::VariantFollower f;
    CHECK(!f.refresh());
    f.pick(0);
    CHECK(f.rows().empty() && !f.busy());
}

CM_TEST(shell_variants_dat, a_pistol_changes_its_colour) {
    const char* path = data();
    Viewer v(path);
    v.open(1964084);
    shell::VariantFollower f;
    CHECK(f.refresh());
    std::printf("    %s\n", text(f.rows()).c_str());
    CHECK_EQ(f.rows().size(), size_t(4));
    CHECK(f.rows()[0].chosen);
    CHECK(!f.refresh());   // nothing new
    const int rest = shown_parts();
    f.pick(1);
    CHECK(f.refresh() || f.rows()[1].chosen);
    CHECK(f.rows()[1].chosen && !f.rows()[0].chosen);
    CHECK(r::current_animation() >= 0);
    std::vector<bool> first;
    for (int i = 0; i < r::submesh_count(); ++i) first.push_back(r::part_shown(i));
    f.pick(2);
    f.refresh();
    CHECK(f.rows()[2].chosen && !f.rows()[1].chosen);
    bool other = false;
    for (int i = 0; i < r::submesh_count(); ++i) other = other || r::part_shown(i) != first[static_cast<size_t>(i)];
    CHECK(other);
    f.pick(0);   // one click back
    f.refresh();
    CHECK(f.rows()[0].chosen && r::current_animation() == -1 && !r::is_playing());
    CHECK_EQ(shown_parts(), rest);
    f.pick(1);
    f.refresh();
    f.pick(1);   // the same one again
    f.refresh();
    CHECK(f.rows()[0].chosen && r::current_animation() == -1);
    // Another model: the list goes with the one it was of.
    v.open(60010);
    f.refresh(false);
    CHECK(f.rows().empty());
}

CM_TEST(shell_variants_dat, another_set_of_materials_keeps_the_rest) {
    const char* path = data();
    Viewer v(path);
    v.open(1023893);   // a person as a worker, caster, soldier or wanderer
    shell::VariantFollower f;
    CHECK(f.refresh());
    std::printf("    %s\n", text(f.rows()).c_str());
    const int soldier = row_of(f, "Soldier");
    CHECK(soldier > 0);
    const int parts = shown_parts();
    // The others' helmets have no material now: no view draws them, and the list of parts leaves them out.
    const auto helmet = [](const char* name) {
        for (int i = 0; i < r::submesh_count(); ++i)
            if (std::string(r::submesh_mesh_name(i)) == name) return r::part_state(i);
        return -2;
    };
    CHECK_EQ(helmet("hsoldier"), -1);
    r::set_part_shown(0, false);   // the user's own choice
    r::Camera c = r::camera();
    c.distance *= 0.5f;
    r::set_camera(c);
    const std::weak_ptr<const ModelPreview> before = v.app->current_entry().model;
    const size_t materials = v.now().materials.size();
    f.pick(soldier);
    CHECK(f.busy());
    settle(f);
    CHECK(!f.busy() && f.trouble().empty());
    CHECK(f.rows()[static_cast<size_t>(soldier)].chosen && !f.rows()[0].chosen);
    CHECK(before.lock() != v.app->current_entry().model);   // whoever held the one before still has it whole
    CHECK_NEAR(r::camera().distance, c.distance, 1e-3f);
    CHECK(!r::part_shown(0) && r::part_picked(0));
    CHECK_EQ(helmet("hsoldier"), 1);
    CHECK_EQ(helmet("hcaster"), -1);
    CHECK(ui::copy_shown_model()->materials.size() == v.now().materials.size());   // exports take what is on show
    std::printf("    %zu and %zu materials, %d parts\n", materials, v.now().materials.size(), parts);

    if (gv::available() && gv::initialize(v.game)) {   // Game 1:1 reads the file itself, with the same set
        std::string error;
        const uint32_t row = v.app->current_mft_index;
        CHECK(gv::set_model(v.app->data_gw2, row, error, nullptr, v.app->material_set));
        const int with = gv::draw_count();
        CHECK(gv::set_model(v.app->data_gw2, row, error));
        std::printf("    Game 1:1 draws %d with it, %d without\n", with, gv::draw_count());
    }
    f.pick(0);
    settle(f);
    CHECK(f.rows()[0].chosen && v.app->material_set == 0);
    CHECK_EQ(v.now().materials.size(), materials);
    // Picked, and another model opened before it came: it is dropped.
    f.pick(soldier);
    v.open(60010);
    f.refresh();
    CHECK(!f.busy() && f.rows().empty());
    const auto door = v.app->current_entry().model;
    for (int i = 0; i < 100; ++i) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(20);
    }
    CHECK(v.app->current_entry().model == door && v.app->material_set == 0);
}
