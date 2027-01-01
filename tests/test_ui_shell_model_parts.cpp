/// @file
/// @brief The Inspect panel's Parts list (castlemist/ui/shell_model_info.h, "parts") over the two
///        3D views: what it lists, and that a choice reaches both and is not lost between them.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/clip_shapes.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/photo.h"
#include "castlemist/ui/shell_model_info.h"
#include "detail/app_state.h"

#include <d3d11.h>
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

namespace ui = castlemist::ui;
namespace shell = castlemist::ui::shell;
namespace r = castlemist::render;
namespace gv = castlemist::gw2bgfxview;

namespace {

constexpr uint32_t kDoorFileId = 499261;   // base 123745: eleven parts "Unlurk" shows and hides

Gw2Dat& parts_dat() {
    static Gw2Dat dat;
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    if (dat.mft_data_list.empty()) load_dat_file(dat, path);
    return dat;
}

bool hardware_device() {
    ID3D11Device* dev = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev,
                                 nullptr, nullptr)))
        return false;
    dev->Release();
    return true;
}

HWND test_window() {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_model_parts";
    RegisterClassA(&wc);   // fails harmlessly when already registered
    return CreateWindowExA(0, wc.lpszClassName, "parts test", WS_POPUP, 0, 0, 160, 120, nullptr, nullptr, wc.hInstance, nullptr);
}

/// Both views on windows of their own, and an app with one entry; all gone after the test.
struct PartsApp {
    std::unique_ptr<ui::AppState> state = std::make_unique<ui::AppState>();
    HWND model = test_window(), game = nullptr;
    bool ready = false;
    PartsApp() { ui::bind_app_state(state.get()); }
    ~PartsApp() {
        ui::bind_app_state(nullptr);
        r::shutdown();   // the next test starts on a device of its own
        if (game) {
            gv::shutdown();
            DestroyWindow(game);
        }
        DestroyWindow(model);
    }
    void show(std::shared_ptr<ModelPreview> m) {
        if (!ready) CHECK(r::initialize(model));   // once: a second device under the first one's textures is lost
        ready = true;
        r::set_model(*m);
        ExtractedEntry e;
        e.kind = PreviewKind::Model;
        e.model = std::move(m);
        state->set_current_entry(std::move(e));
        state->has_loaded_entry = true;
    }
};

ModelMeshCPU triangle(int source, const char* name) {
    ModelMeshCPU m;
    m.vertices.resize(3);
    m.vertices[1].px = m.vertices[2].py = 1.0f;
    m.indices = {0, 1, 2};
    m.vertexCount = 3;
    m.sourceIndex = source;
    m.meshName = name;
    return m;
}

std::string shown(const std::vector<shell::ModelPart>& parts) {
    std::string s;
    for (const shell::ModelPart& p : parts) s += p.picked ? (p.shown ? 'Y' : 'N') : (p.shown ? '1' : '0');
    return s;
}

} // namespace

CM_TEST(shell_model_parts, lists_the_parts_and_takes_the_choices) {
    CHECK(shell::model_parts().empty());   // no app at all
    if (!hardware_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    PartsApp app;
    CHECK(shell::model_parts().empty());   // no entry
    auto m = std::make_shared<ModelPreview>();
    m->meshes = {triangle(0, "oven"), triangle(3, ""), triangle(4, "")};
    m->meshes[2].visBone = 9;
    m->meshes[0].vertices.resize(5);   // four corners in use, three at LOD 1
    m->meshes[0].vertexCount = 5;
    m->meshes[0].indices = {0, 1, 2, 1, 2, 3};
    m->meshes[0].lodIndices = {{0, 1, 2}};
    castlemist::granny::Anim clip;
    clip.name = "open";
    clip.valid = true;
    clip.duration = 2.0f;
    m->animClips = {clip};
    m->animClipVis = {{{9, {1.0f}}}};
    app.show(m);

    std::vector<shell::ModelPart> parts = shell::model_parts();
    CHECK_EQ(shown(parts), std::string("111"));
    CHECK(!parts[0].name.empty() && parts[0].mesh == L"mesh 0");
    CHECK(parts[1].name == L"Mesh 1" && parts[1].mesh.empty());
    CHECK_EQ(parts[0].vertices, 4);
    CHECK_EQ(parts[1].vertices, 3);
    r::set_lod_level(1);
    CHECK_EQ(shell::model_parts()[0].vertices, 3);
    r::set_lod_level(0);
    CHECK_EQ(r::submesh_vertices(0, 2), 0);
    CHECK_EQ(r::submesh_vertices(-1, 0), 0);

    r::set_animation(0);
    r::set_anim_time(1.5f);
    CHECK_EQ(shown(shell::model_parts()), std::string("110"));   // the clip hides the third
    shell::show_model_part(2, true);
    shell::show_model_part(0, false);
    shell::show_model_part(7, false);    // no such part
    shell::show_model_part(-1, false);
    CHECK_EQ(shown(shell::model_parts()), std::string("N1Y"));
    CHECK_EQ(shell::model_facts().triangles, 2ll);
    shell::hide_model_parts();
    CHECK_EQ(shown(shell::model_parts()), std::string("NNN"));
    shell::reset_model_parts();
    CHECK_EQ(shown(shell::model_parts()), std::string("110"));

    // Another model: its own parts, no choices left over.
    shell::show_model_part(1, false);
    auto other = std::make_shared<ModelPreview>();
    other->meshes = {triangle(0, ""), triangle(1, "")};
    app.show(other);
    CHECK_EQ(shown(shell::model_parts()), std::string("11"));
}

// A far copy is off up close but stays in the list, and can be ticked on: one the file marks and
// one known by its name.
CM_TEST(shell_model_parts, a_far_copy_can_be_ticked_on) {
    if (!hardware_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    namespace ex = castlemist::extract;
    PartsApp app;
    auto m = std::make_shared<ModelPreview>();
    m->meshes = {triangle(1, "lod"), triangle(0, "body"), triangle(2, "lod")};
    m->meshes[0].meshFlags = ex::kMeshFlagLodProxy;
    m->meshes[2].meshFlags = ex::kMeshFlagLodProxy | ex::kMeshFlagLodByName;
    app.show(m);
    std::vector<shell::ModelPart> parts = shell::model_parts();
    CHECK_EQ(shown(parts), std::string("100"));   // the parts first, then the far copies
    CHECK(parts[0].index == 1 && !parts[0].far_copy);
    CHECK(parts[1].index == 0 && parts[1].far_copy && parts[1].mesh == L"far copy" && parts[1].vertices == 3);
    CHECK(parts[2].index == 2 && parts[2].far_copy);
    CHECK_EQ(shell::model_parts_title(parts), std::string("Parts: 1 of 1 shown, 2 far copies"));
    CHECK_EQ(shell::model_facts().triangles, 1ll);
    shell::show_model_part(0, true);
    CHECK_EQ(shown(shell::model_parts()), std::string("1Y0"));
    CHECK_EQ(shell::model_facts().triangles, 2ll);
    shell::show_model_part(0, false);
    CHECK_EQ(shown(shell::model_parts()), std::string("1N0"));
    CHECK_EQ(shell::model_facts().triangles, 1ll);
    shell::reset_model_parts();

    // "Hide all" leaves a copy that is off alone: the far level still has it.
    shell::hide_model_parts();
    CHECK_EQ(shown(shell::model_parts()), std::string("N00"));
    r::set_lod_level(1);
    CHECK_EQ(shown(shell::model_parts()), std::string("11"));
    CHECK_EQ(shell::model_parts_title(shell::model_parts()), std::string("Parts: 2 of 2 shown"));
    r::set_lod_level(0);
    shell::show_model_part(0, true);
    shell::hide_model_parts();
    CHECK_EQ(shown(shell::model_parts()), std::string("NN0"));
    shell::reset_model_parts();

    // Side by side: ticked on, it stands in every copy of the row.
    r::set_lod_side_by_side(true);
    CHECK_EQ(shell::model_facts().triangles, 3ll);
    shell::show_model_part(0, true);
    CHECK_EQ(shell::model_facts().triangles, 4ll);
    r::set_lod_side_by_side(false);
}

// A model of far copies alone: they are its parts, listed at their level as before.
CM_TEST(shell_model_parts, far_copies_alone_are_plain_parts) {
    if (!hardware_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    namespace ex = castlemist::extract;
    PartsApp app;
    auto m = std::make_shared<ModelPreview>();
    m->meshes = {triangle(0, "lod"), triangle(1, "lod")};
    m->meshes[0].meshFlags = ex::kMeshFlagLodProxy;
    m->meshes[1].meshFlags = ex::kMeshFlagLodProxy2;
    app.show(m);
    const std::vector<shell::ModelPart> parts = shell::model_parts();
    CHECK_EQ(shown(parts), std::string("1"));
    CHECK(!parts[0].far_copy && parts[0].mesh == L"mesh 0");
    CHECK_EQ(shell::model_parts_title(parts), std::string("Parts: 1 of 1 shown"));
}

// The same on real ones, in both views: a chimney whose copy only its name gives away (81039) and
// a prop whose copy the file marks (908978).
void real_far_copy(uint32_t file) {
    Gw2Dat& dat = parts_dat();
    if (!gv::available() || !hardware_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    PartsApp app;
    const uint32_t row = FIXTURE_ROW(dat, file, "MODL");
    const std::shared_ptr<ModelPreview> model = load_model_by_fileid(dat, file);
    CHECK(model != nullptr);
    app.show(model);
    CHECK_EQ(shown(shell::model_parts()), std::string("10"));
    app.game = test_window();
    CHECK(gv::initialize(app.game));
    std::string error;
    CHECK(gv::set_model(dat, row, error));
    app.state->bgfx_view_active = true;
    CHECK_EQ(shown(shell::model_parts()), std::string("10"));
    CHECK_EQ(gv::part_state(r::part_slot(1)), 0);
    shell::show_model_part(1, true);
    CHECK_EQ(shown(shell::model_parts()), std::string("1Y"));
    CHECK_EQ(gv::part_state(r::part_slot(1)), 1);
    app.state->bgfx_view_active = false;
    CHECK_EQ(shown(shell::model_parts()), std::string("1Y"));
    shell::reset_model_parts();
    CHECK_EQ(gv::part_state(r::part_slot(1)), 0);
}
CM_TEST(shell_model_parts, a_real_far_copy_known_by_name_is_off_in_both_views_until_ticked) { real_far_copy(81039); }
CM_TEST(shell_model_parts, a_real_marked_far_copy_is_off_in_both_views_until_ticked) { real_far_copy(908978); }

// A winged mount (2245424) whose cloth was in neither view: a part like the others, in both.
CM_TEST(shell_model_parts, cloth_is_a_part_in_both_views) {
    Gw2Dat& dat = parts_dat();
    if (!hardware_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    PartsApp app;
    const uint32_t row = FIXTURE_ROW(dat, 2245424, "MODL");
    const std::shared_ptr<ModelPreview> cape = extract_entry(dat, row).model;
    CHECK(cape != nullptr);
    app.show(cape);
    std::vector<shell::ModelPart> parts = shell::model_parts();
    CHECK_EQ(parts.size(), cape->meshes.size());
    CHECK_EQ(cape->clothPieces.size(), size_t(3));
    const size_t big = parts.size() - 3;
    CHECK(parts[big].name.find(L"cloth") != std::wstring::npos);
    CHECK_EQ(parts[big].vertices, 13320);
    CHECK(parts[big].shown);
    const uint32_t slot = r::part_slot(static_cast<int>(big));

    app.game = test_window();
    CHECK(gv::initialize(app.game));
    std::string error;
    CHECK(gv::set_model(dat, row, error));
    for (size_t i = big; i < parts.size(); ++i) CHECK_EQ(gv::part_state(r::part_slot(static_cast<int>(i))), 1);
    app.state->bgfx_view_active = true;
    shell::show_model_part(static_cast<int>(big), false);
    CHECK_EQ(gv::part_state(slot), 0);
    CHECK(!r::part_shown(static_cast<int>(big)));
    shell::reset_model_parts();
    CHECK_EQ(gv::part_state(slot), 1);
}

CM_TEST(shell_model_shapes, lists_the_files_shapes_and_moves_only_the_picture) {
    CHECK(shell::model_blend_shapes().empty());   // no app at all
    if (!hardware_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    PartsApp app;
    auto m = std::make_shared<ModelPreview>();
    m->meshes = {triangle(0, "face"), triangle(1, "eye"), triangle(2, "")};
    m->meshes[0].morphs = {{"blink", {0, 0, 5, 0, 0, 0, 0, 0, 0}, 0.0f, 1}, {"Jaw Width+", std::vector<float>(9, 1.0f), 0.0f}};
    m->meshes[1].morphs = {{"blink", {0, 0, 0, 0, 0, 7, 0, 0, 7}, 0.0f, 2}, {"wide", {1, 0, 0, 0, 0, 0, 0, 0, 0}, 0.0f, 1}};
    app.show(m);
    const auto weights = [] {
        std::string s;
        for (const shell::BlendShape& b : shell::model_blend_shapes()) s += b.name + "=" + std::to_string(int(b.weight * 100)) + " ";
        return s;
    };
    CHECK_EQ(weights(), std::string("blink=0 wide=0 "));   // a key Castlemist made is not the file's
    const std::vector<shell::BlendShape> shapes = shell::model_blend_shapes();
    CHECK_EQ(shell::blend_shape_reach(shapes[0]), std::string("3 vertices \xC2\xB7 2 meshes"));
    CHECK_EQ(shell::blend_shape_reach(shapes[1]), std::string("1 vertex \xC2\xB7 mesh 1"));
    CHECK(shell::blend_shapes_move());

    shell::set_blend_shape("blink", 0.5f);
    shell::set_blend_shape("wide", 4.0f);
    shell::set_blend_shape("no such", 1.0f);
    shell::set_blend_shape("wide", std::nanf(""));
    CHECK_EQ(weights(), std::string("blink=50 wide=100 "));
    CHECK_EQ(m->meshes[0].morphs[0].weight, 0.0f);   // the model, which an export writes, is as it was
    CHECK_EQ(m->meshes[0].vertices[0].pz, 0.0f);
    shell::reset_blend_shapes();
    CHECK_EQ(weights(), std::string("blink=0 wide=0 "));

    // The same model drawn anew starts at rest, and so does the list.
    shell::set_blend_shape("blink", 1.0f);
    r::set_model(*m);
    CHECK_EQ(weights(), std::string("blink=0 wide=0 "));
    app.state->bgfx_view_active = true;
    CHECK(!shell::blend_shapes_move());
}

// A boat whose sail rolls up (2977646): the slider changes the picture, and 0 gives the first one back.
CM_TEST(shell_model_shapes, a_sail_rolls_up_and_down) {
    Gw2Dat& dat = parts_dat();
    if (!hardware_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    PartsApp app;
    (void)FIXTURE_ROW(dat, 2977646, "MODL");
    ModelLoadOptions o;
    o.wantGame = false;
    o.blendShapes = true;
    app.show(load_model_by_fileid(dat, 2977646, o));
    const auto picture = [] {
        const std::filesystem::path file = std::filesystem::temp_directory_path() / "cm_test_blend_shape.bmp";
        r::save_screenshot(file.string().c_str());
        std::ifstream in(file, std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        std::filesystem::remove(file);
        return bytes;
    };
    const auto different = [](const std::string& a, const std::string& b) {
        size_t n = 0;
        for (size_t i = 0; i < a.size() && i < b.size(); ++i) n += a[i] != b[i];
        return a.size() == b.size() ? n : a.size() + b.size();
    };
    const std::string rest = picture();
    CHECK(rest.size() > 1000);
    CHECK_EQ(different(rest, picture()), size_t(0));
    shell::set_blend_shape("sailup", 1.0f);
    const size_t moved = different(rest, picture());
    std::printf("    %zu of %zu bytes changed\n", moved, rest.size());
    CHECK(moved > rest.size() / 100);
    shell::reset_blend_shapes();
    CHECK_EQ(different(rest, picture()), size_t(0));
}

// A clip moves the shapes, a slider holds one against it, and Reset gives it back to the clip.
CM_TEST(shell_model_shapes, the_clip_moves_them_and_a_hand_holds_them) {
    if (!hardware_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    namespace ex = castlemist::extract;
    PartsApp app;
    auto m = std::make_shared<ModelPreview>();
    m->meshes = {triangle(0, "body"), triangle(1, "face")};
    m->meshes[1].morphs = {{"open", {0, 0, 0, 0, 0, 3, 0, 0, 0}, 0.0f, 1}, {"wide", {0, 0, 0, 0, 0, 0, 1, 0, 0}, 0.0f, 1}};
    auto shapes = std::make_shared<ex::FileShapes>();
    ex::ShapeOffset up, side;
    up.place[2] = 3;
    side.place[0] = 1;
    shapes->shapes = {{11, "open", {{0, up}}}, {22, "wide", {{1, side}}}};
    shapes->vertices = {1, 2};
    m->meshes[1].fileShapes = shapes;
    castlemist::granny::Anim talk, still;
    talk.name = "talk";
    still.name = "still";
    talk.valid = still.valid = true;
    talk.duration = still.duration = 2.0f;
    castlemist::granny::VectorTrack t;
    t.curve.fmt = castlemist::granny::F_K32fC32f;
    t.curve.degree = t.curve.dim = 1;
    t.curve.knots = {0.0f, 2.0f};
    t.curve.controls = {0.0f, 3.0f};
    talk.vectorTracks = {t};
    talk.shapeTracks = {{11, 0}};
    m->animClips = {talk, still};
    app.show(m);
    const auto weights = [] {
        r::render();
        std::string s;
        for (const shell::BlendShape& b : shell::model_blend_shapes())
            s += b.name + "=" + std::to_string(int(std::lround(b.weight * 100))) + (b.held ? "! " : " ");
        return s;
    };
    CHECK_EQ(weights(), std::string("open=0 wide=0 "));
    CHECK(r::animation_has_motion(0) && !r::animation_has_motion(1));
    r::set_animation(0);
    r::set_anim_time(0.5f);
    CHECK_EQ(weights(), std::string("open=75 wide=0 "));
    r::set_anim_time(2.0f);
    CHECK_EQ(weights(), std::string("open=300 wide=0 "));
    CHECK_EQ(r::model_vertices()[4].pz, 0.0f);   // the vertices at rest are still told as they were
    CHECK_EQ(r::model_edits().vertices, 0u);     // and nobody edited them

    shell::set_blend_shape("open", 0.5f);
    CHECK_EQ(weights(), std::string("open=50! wide=0 "));
    r::set_anim_time(1.0f);
    CHECK_EQ(weights(), std::string("open=50! wide=0 "));
    r::set_animation(1);
    CHECK_EQ(weights(), std::string("open=50! wide=0 "));
    CHECK(r::model_look().shapes == (std::vector<ex::HeldShape>{{"open", 0.5f}}));   // photo mode takes it along
    shell::reset_blend_shapes();
    CHECK_EQ(weights(), std::string("open=0 wide=0 "));   // this clip has no such track
    r::set_animation(0);
    r::set_anim_time(1.0f);
    CHECK_EQ(weights(), std::string("open=150 wide=0 "));

    // New vertices from outside are the new rest, with the shape still on them.
    std::vector<GVertex> moved = m->meshes[1].vertices;
    moved[1].pz = 5;
    CHECK(r::update_vertices(3, moved.data(), moved.size()));
    CHECK_EQ(weights(), std::string("open=150 wide=0 "));
    CHECK_EQ(r::model_vertices()[4].pz, 5.0f);
    r::set_animation(-1);
    CHECK_EQ(weights(), std::string("open=0 wide=0 "));

    // Another model has none of it.
    auto other = std::make_shared<ModelPreview>();
    other->meshes = {triangle(0, "")};
    other->animClips = {talk};
    app.show(other);
    CHECK(!r::has_clip_shapes() && !r::animation_has_motion(0));
    r::set_animation(0);
    r::render();
    CHECK_EQ(r::shape_weight("open"), 0.0f);
}

// The boat (2977646) sails in both views: its clips fill and roll up the sail alike.
CM_TEST(shell_model_shapes, a_real_clip_moves_the_sail_in_both_views) {
    Gw2Dat& dat = parts_dat();
    if (!gv::available() || !hardware_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    PartsApp app;
    const uint32_t row = FIXTURE_ROW(dat, 2977646, "MODL");
    const std::shared_ptr<ModelPreview> boat = extract_entry(dat, row).model;
    CHECK(boat != nullptr);
    app.show(boat);
    CHECK(r::has_clip_shapes());
    app.game = test_window();
    CHECK(gv::initialize(app.game));
    std::string error;
    CHECK(gv::set_model(dat, row, error));
    CHECK(gv::has_clip_shapes());
    CHECK_EQ(gv::animation_count(), r::animation_count());
    int with_shapes = 0;
    float most = 0;
    for (int c = 0; c < r::animation_count(); ++c) {
        with_shapes += !boat->animClips[static_cast<size_t>(c)].shapeTracks.empty();
        r::set_animation(c);
        gv::set_animation(c);
        for (const float part : {0.0f, 0.3f, 0.7f, 1.0f}) {
            const float at = part * r::animation_duration(c);
            r::set_anim_time(at);
            gv::set_anim_time(at);
            r::render();
            gv::render();
            for (const char* name : {"blow", "blow 2", "blow 3", "sailup"}) {
                CHECK_NEAR(gv::shape_weight(name), r::shape_weight(name), 0.002f);
                most = std::max(most, std::fabs(r::shape_weight(name)));
            }
        }
    }
    std::printf("    %d of %d clips have shape tracks, the largest weight %.3f\n", with_shapes, r::animation_count(), most);
    CHECK(with_shapes >= 24);
    CHECK(most > 0.5f);

    // A slider holds in Game 1:1 too, and goes over to it with the model.
    app.state->bgfx_view_active = true;
    CHECK(shell::blend_shapes_move());
    shell::set_blend_shape("sailup", 0.25f);
    gv::render();
    CHECK_EQ(gv::shape_weight("sailup"), 0.25f);
    CHECK(gv::set_model(dat, row, error));
    shell::carry_parts_to_game_view();
    gv::render();
    CHECK_EQ(gv::shape_weight("sailup"), 0.25f);
    shell::reset_blend_shapes();
    gv::set_animation(-1);
    gv::render();
    CHECK_EQ(gv::shape_weight("sailup"), 0.0f);
}

// The main window's repaint timer: on only while the view on screen has something that moves.
CM_TEST(shell_model_parts, the_repaint_timer_runs_only_while_something_moves) {
    if (!hardware_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    PartsApp app;
    auto m = std::make_shared<ModelPreview>();
    m->meshes = {triangle(0, "")};
    m->meshes[0].visBone = 9;
    castlemist::granny::Anim still, blink;
    still.valid = blink.valid = true;
    still.duration = blink.duration = 2.0f;
    m->animClips = {still, blink};
    m->animClipVis = {{}, {{9, {1.0f}}}};
    app.show(m);
    app.state->hwnd_main = app.state->hwnd_model = app.model;
    const auto timer = [&] {
        ui::sync_anim_timer();
        return ui::anim_timer_on();
    };
    CHECK(!timer());
    r::set_animation(0);
    r::set_playing(true);
    CHECK(!timer());             // Play is on, but this clip holds still
    r::set_animation(1);
    CHECK(timer());
    app.state->bgfx_view_active = true;
    CHECK(!timer());             // Game 1:1 is on screen, and nothing plays there
    app.state->bgfx_view_active = false;
    CHECK(timer());
    r::set_playing(false);
    CHECK(!timer());
}

CM_TEST(shell_model_parts, a_choice_holds_in_both_views) {
    Gw2Dat& dat = parts_dat();
    if (!gv::available() || !hardware_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    PartsApp app;
    const uint32_t row = FIXTURE_ROW(dat, kDoorFileId, "MODL");
    const std::shared_ptr<ModelPreview> door = load_model_by_fileid(dat, kDoorFileId);
    CHECK(door != nullptr);
    app.show(door);
    const size_t all = shell::model_parts().size();
    CHECK(all >= 8);
    shell::show_model_part(2, false);

    // Game 1:1 opens later and loads the model itself: the choice goes along.
    app.game = test_window();
    CHECK(gv::initialize(app.game));
    std::string error;
    CHECK(gv::set_model(dat, row, error));
    CHECK_EQ(gv::part_state(r::part_slot(2)), 1);
    ui::carry_anim_to_bgfx();
    CHECK_EQ(gv::part_state(r::part_slot(2)), 0);
    app.state->bgfx_view_active = true;
    std::vector<shell::ModelPart> parts = shell::model_parts();
    CHECK_EQ(parts.size(), all);
    CHECK(parts[2].picked && !parts[2].shown);

    // A choice made there is kept when the other view is back.
    shell::show_model_part(4, false);
    app.state->bgfx_view_active = false;
    parts = shell::model_parts();
    CHECK(parts[4].picked && !parts[4].shown);
    shell::reset_model_parts();
    CHECK_EQ(gv::part_state(r::part_slot(2)), 1);
    CHECK_EQ(gv::part_state(r::part_slot(4)), 1);
}
