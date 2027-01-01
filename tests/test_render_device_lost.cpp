/// @file
/// @brief The model and picture views after their graphics device was taken away: nothing crashes,
///        and the model is there again as it was. On Windows' software device (removable_device.h).

#include "test_framework.h"

#include "removable_device.h"
#include "world_export_synthetic.h"

#include "castlemist/extract/clip_shapes.h"
#include "castlemist/render/d3d_renderer.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/photo.h"
#include "detail/view_state.h"

#include <cstring>

namespace r = castlemist::render;
namespace gfx = castlemist::gfx;

namespace {

struct Hidden {
    HWND wnd = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 160, 120, nullptr, nullptr, nullptr, nullptr);
    ~Hidden() { DestroyWindow(wnd); }
};

struct OwnView {
    r::View* view = r::create_view();
    ~OwnView() {
        {
            r::ViewScope scope(view);
            r::shutdown();
        }
        r::destroy_view(view);
    }
};

} // namespace

CM_TEST(device_lost, the_model_is_there_again_as_it_was) {
    castlemist::test::RemovableDevices devices;
    Hidden h;
    OwnView own;
    r::ViewScope scope(own.view);
    if (!r::initialize(h.wnd)) SKIP_NO_DEVICE("no software D3D12 device");
    CHECK_FALSE(r::device_lost());
    ModelPreview model = castlemist::test_world::skinned_cube();
    auto shapes = std::make_shared<castlemist::extract::FileShapes>();
    castlemist::extract::ShapeOffset up;
    up.place[2] = 2;
    shapes->shapes = {{7, "open", {{0, up}}}};
    shapes->vertices = {1};
    model.meshes[0].fileShapes = shapes;
    r::set_model(model);
    r::orbit(0.4f, 0.2f);
    r::zoom(1.5f);
    r::set_animation(0);
    r::set_playing(false);
    r::set_anim_time(0.25f);
    r::set_part_shown(0, false);
    r::render();
    const r::Camera before = r::camera();
    const float time = r::anim_time();

    devices.remove_all();
    CHECK(r::device_lost());
    r::render();             // no crash, nothing drawn
    r::set_model(model);
    r::render();
    r::zoom(1.0f);

    CHECK(r::recover_device(h.wnd, &model));
    CHECK_FALSE(r::device_lost());
    CHECK(r::submesh_count() > 0);
    r::render();
    CHECK_FALSE(r::device_lost());

    // Lost with everything set: it all comes back.
    r::set_camera(before);
    r::set_animation(0);
    r::set_anim_time(time);
    r::set_part_shown(0, false);
    r::hold_shape("open", 0.5f);
    r::set_ground_picture(1, {255, 255, 255, 255});
    CHECK_EQ(r::shape_weight("open"), 0.5f);
    devices.remove_all();
    CHECK(r::recover_device(h.wnd, &model));
    const r::Camera after = r::camera();
    CHECK(std::memcmp(&before, &after, sizeof before) == 0);
    CHECK_EQ(r::current_animation(), 0);
    CHECK_NEAR(r::anim_time(), time, 1e-5);
    CHECK_FALSE(r::part_shown(0));
    CHECK(r::has_ground_picture());
    r::render();
    CHECK_EQ(r::shape_weight("open"), 0.5f);   // still held, and added once
    CHECK_EQ(r::model_vertices()[1].pz, model.meshes[0].vertices[1].pz);

    // No device to be had: no crash, and it can be tried again.
    devices.remove_all();
    devices.none = true;
    CHECK_FALSE(r::recover_device(h.wnd, &model));
    r::render();
    devices.none = false;
    CHECK(r::recover_device(h.wnd, &model));
    CHECK(r::submesh_count() > 0);
}

CM_TEST(device_lost, the_picture_view_starts_over) {
    castlemist::test::RemovableDevices devices;
    Hidden h;
    if (!gfx::initialize(h.wnd)) SKIP_NO_DEVICE("no software D3D12 device");
    const std::vector<uint8_t> pixels(4 * 4 * 4, 200);
    const auto put = [&] { gfx::set_texture(DXGI_FORMAT_R8G8B8A8_UNORM, 4, 4, 16, pixels.data(), pixels.size()); };
    put();
    gfx::render();
    devices.remove_all();
    CHECK(gfx::device_lost());
    gfx::render();
    put();   // no crash
    CHECK(gfx::recover_device(h.wnd));
    CHECK_FALSE(gfx::device_lost());
    put();
    gfx::render();
    gfx::shutdown();
    CHECK_FALSE(gfx::device_lost());
}
