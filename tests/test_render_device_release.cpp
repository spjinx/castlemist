/// @file
/// @brief shutdown() frees everything the model renderer made on its device.
///
/// A D3D11 object holds a reference on the device that made it, so the device's count after
/// shutdown() tells how many objects are left. Data-free; skips only without a D3D11 device.

#include "test_framework.h"

#include "castlemist/render/material_preview.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "detail/view_state.h"

#include <d3d11.h>
#include <windows.h>

#include <vector>

namespace r = castlemist::render;

namespace {

ModelPreview triangle_with_effects() {
    ModelMeshCPU m;
    const float xy[3][2] = {{-1, -1}, {1, -1}, {0, 1}};
    for (const auto& p : xy) {
        GVertex v{};
        v.px = p[0];
        v.py = p[1];
        v.nz = -1.0f;
        m.vertices.push_back(v);
    }
    m.indices = {0, 1, 2};
    m.vertexCount = 3;
    ModelPreview mp;
    mp.meshes.push_back(std::move(m));
    mp.radius = 1.5f;
    ParticleEmitterCPU e;
    e.spawnPeriod = 0.05f;
    e.spawnProbability = 100;
    mp.emitters = {e};
    ParticleCloudCPU c;
    c.emitterIndices = {0};
    mp.clouds = {c};
    return mp;
}

/// Uses every part of the renderer that makes objects on the device: a model in each mode,
/// the gizmo and the skeleton lines, effects, the colour-by view, a map scene, a thumbnail.
void use_everything() {
    const ModelPreview mp = triangle_with_effects();
    r::set_show_grid(true);
    r::set_gizmo_mode(r::GizmoMode::Translate);
    r::set_model(mp);
    r::set_show_effects(true);
    r::set_effect_time(1.0f);
    for (r::RenderMode m : {r::RenderMode::Full, r::RenderMode::Plain, r::RenderMode::Wireframe, r::RenderMode::GameShader}) {
        r::set_mode(m);
        r::render();
    }
    r::set_mode(r::RenderMode::Full);
    for (r::ColorBy by : {r::ColorBy::Submesh, r::ColorBy::UvIsland}) {
        r::set_color_by(by);
        r::render();
    }
    r::set_color_by(r::ColorBy::Off);
    // No shader in it, so no picture, but the sphere and the targets are made first.
    GameMaterial mat;
    mat.ok = true;
    std::vector<uint8_t> rgba;
    r::render_material_preview(mat, mp, 32, rgba);
    r::set_scene({mp}, {r::SceneInstance{}});
    r::render();
}

} // namespace

CM_TEST(device_release, shutdown_leaves_nothing_on_the_device) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_device_release";
    RegisterClassA(&wc);   // fails harmlessly when already registered
    HWND wnd = CreateWindowExA(0, wc.lpszClassName, "device release test", WS_POPUP, 0, 0, 160, 120, nullptr, nullptr,
                               wc.hInstance, nullptr);
    CHECK(wnd != nullptr);
    r::View* view = r::create_view();
    // Twice: a second start in the same process must work and end just as clean.
    for (int round = 0; round < 2; ++round) {
        r::ViewScope scope(view);
        if (!r::initialize(wnd)) {
            DestroyWindow(wnd);
            SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
        }
        use_everything();
        ID3D11Device* dev = r::view_device();
        CHECK(dev != nullptr);
        CHECK(dev->AddRef() > 40ul);   // there was plenty to free
        r::shutdown();
        CHECK(r::view_device() == nullptr);
        CHECK_EQ(dev->Release(), 0ul);   // every object still alive would hold one
    }
    r::destroy_view(view);
    DestroyWindow(wnd);
}
