/// @file
/// @brief The model toolbar's Portrait button (castlemist/ui/shell_model_info.h, portrait_state): when it is
///        there, what a press does, and what Reset view takes back.

#include "test_framework.h"

#include "castlemist/render/model_renderer.h"
#include "castlemist/render/portrait_view.h"
#include "castlemist/ui/shell_model_info.h"
#include "detail/app_state.h"

#include <windows.h>

#include <memory>
#include <string>
#include <utility>

namespace ui = castlemist::ui;
namespace shell = castlemist::ui::shell;
namespace r = castlemist::render;

namespace {

HWND test_window(const char* cls, DWORD style) {
    return CreateWindowExA(0, cls, "portrait button test", style, 0, 0, 160, 120, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
}

struct PortraitApp {
    std::unique_ptr<ui::AppState> state = std::make_unique<ui::AppState>();
    HWND model = test_window("STATIC", WS_POPUP), combo = test_window("COMBOBOX", WS_POPUP | CBS_DROPDOWNLIST);
    bool ok = r::initialize(model);
    PortraitApp() {
        state->hwnd_model = model;
        state->hwnd_anim_combo = combo;
        ui::bind_app_state(state.get());
        if (ok) r::on_resize(160, 120);
    }
    ~PortraitApp() {
        ui::bind_app_state(nullptr);
        if (ok) r::shutdown();
        DestroyWindow(combo);
        DestroyWindow(model);
    }
    void show(std::shared_ptr<ModelPreview> m) {
        r::set_model(*m);
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        for (size_t i = 0; i <= m->animClips.size(); ++i) SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"clip"));
        ExtractedEntry e;
        e.kind = PreviewKind::Model;
        e.model = std::move(m);
        state->set_current_entry(std::move(e));
        state->has_loaded_entry = true;
    }
};

void add_bone(ModelPreview& m, const char* name, float x, float y, float z) {
    ModelJoint j;
    j.name = name;
    const float at[3] = {x, y, z};
    for (int k = 0; k < 3; ++k) j.pos[k] = j.localPos[k] = at[k];
    for (float& q : j.localQuat) q = 0;
    j.localQuat[3] = 1;
    for (int k = 0; k < 9; ++k) j.localScale[k] = k % 4 == 0 ? 1.0f : 0.0f;
    for (int k = 0; k < 16; ++k) j.invWorld[k] = k % 5 == 0 ? 1.0f : 0.0f;
    for (int k = 0; k < 3; ++k) j.invWorld[12 + k] = -at[k];
    m.joints.push_back(j);
}

std::shared_ptr<ModelPreview> somebody(bool points, bool head) {
    auto m = std::make_shared<ModelPreview>();
    ModelMeshCPU body;
    body.vertices.resize(3);
    body.vertices[1].px = 20;
    body.vertices[2].pz = -100;
    body.indices = {0, 1, 2};
    body.vertexCount = 3;
    m->meshes = {body};
    m->center[2] = -50;
    m->radius = 52;
    if (head) add_bone(*m, "head", 0, 0, -90);
    if (points) {
        add_bone(*m, "PortraitCamL", -25, -55, -92);
        add_bone(*m, "PortraitAimL", -24.6f, -54.1f, -92);
        add_bone(*m, "PortraitCamR", 25, -55, -92);
        add_bone(*m, "PortraitAimR", 24.6f, -54.1f, -92);
    }
    for (const char* name : {"run", "ugmidle", "zeropose"}) {
        castlemist::granny::Anim clip;
        clip.name = name;
        clip.valid = true;
        clip.duration = 2.0f;
        m->animClips.push_back(clip);
    }
    return m;
}

} // namespace

CM_TEST(shell_portrait, is_offered_for_models_with_points_or_a_head) {
    CHECK(!shell::portrait_state().shown);   // no app at all
    PortraitApp app;
    if (!app.ok) SKIP_NO_DEVICE("no D3D11 device");
    CHECK(!shell::portrait_state().shown);   // no entry
    shell::next_portrait();
    shell::end_portrait();
    app.show(somebody(false, false));
    CHECK(!shell::portrait_state().shown);
    app.show(somebody(false, true));
    const shell::ModelPortrait p = shell::portrait_state();
    CHECK(p.shown && p.ok && p.more && !p.on);
    app.show(somebody(true, false));
    CHECK(shell::portrait_state().shown);
}

CM_TEST(shell_portrait, a_second_press_takes_the_other_side_and_reset_goes_back) {
    PortraitApp app;
    if (!app.ok) SKIP_NO_DEVICE("no D3D11 device");
    app.show(somebody(true, true));
    ui::home_main_view();
    const r::Camera home = r::camera();
    shell::next_portrait();
    CHECK(shell::portrait_state().on);
    CHECK_EQ(r::current_animation(), 1);   // stands as in the game's portraits
    CHECK(!r::is_playing());
    const r::Camera left = r::camera();
    shell::next_portrait();
    CHECK(shell::portrait_state().on);
    const r::Camera right = r::camera();
    CHECK(left.rotation[2] == -right.rotation[2] && left.rotation[2] != 0.0f);
    shell::next_portrait();
    CHECK_EQ(r::camera().rotation[2], left.rotation[2]);
    // Turned away: the next press goes back to the side it was on.
    r::orbit(0.3f, 0);
    CHECK(!shell::portrait_state().on);
    shell::next_portrait();
    CHECK_EQ(r::camera().rotation[2], left.rotation[2]);

    ui::reset_model_view();
    CHECK(!shell::portrait_state().on);
    CHECK_EQ(r::current_animation(), -1);
    CHECK(r::camera().rotation[2] == home.rotation[2] && r::camera().distance == home.distance);
}

CM_TEST(shell_portrait, a_pose_the_user_picked_stays) {
    PortraitApp app;
    if (!app.ok) SKIP_NO_DEVICE("no D3D11 device");
    app.show(somebody(true, true));
    r::set_animation(0);
    shell::next_portrait();
    CHECK(shell::portrait_state().on);
    CHECK_EQ(r::current_animation(), 0);
    ui::reset_model_view();
    CHECK_EQ(r::current_animation(), 0);

    app.show(somebody(true, true));   // a dressed one takes the pose the game keeps for those
    app.state->made_title = "Somebody dressed";
    shell::next_portrait();
    CHECK_EQ(r::current_animation(), 2);
}
