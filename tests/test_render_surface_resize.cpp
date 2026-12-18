/// @file
/// @brief Tests that the preview surfaces resize their swap chains only when the size changes
///        (castlemist/render/d3d_renderer.h, model_renderer.h on_resize).
///
/// relayout() calls on_resize on every selection and every splitter mouse-move, and used to
/// render after it each time. A same-size ResizeBuffers re-created the targets for nothing and
/// the render presented a frame (UI2 audit F3). on_resize now says whether it resized, and the
/// layout renders only when it did. Runs on a hidden window; only a machine with no D3D11
/// device (hardware or WARP) skips.

#include "test_framework.h"

#include "castlemist/render/d3d_renderer.h"
#include "castlemist/render/model_renderer.h"

#include <d3d11.h>
#include <windows.h>

namespace {

bool resize_have_device() {
    for (D3D_DRIVER_TYPE t : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        ID3D11Device* dev = nullptr;
        if (SUCCEEDED(D3D11CreateDevice(nullptr, t, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, nullptr))) {
            dev->Release();
            return true;
        }
    }
    return false;
}

HWND resize_window(int w, int h) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_surface_resize";
    RegisterClassA(&wc);   // fails harmlessly when already registered
    return CreateWindowExA(0, wc.lpszClassName, "surface resize test", WS_POPUP, 0, 0, w, h, nullptr, nullptr,
                           wc.hInstance, nullptr);
}

} // namespace

CM_TEST(surface_resize, image_preview_resizes_only_on_a_new_size) {
    if (!resize_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    HWND wnd = resize_window(320, 240);
    CHECK(wnd != nullptr);
    CHECK(castlemist::gfx::initialize(wnd));
    // The swap chain starts at the window's client size.
    CHECK(!castlemist::gfx::on_resize(320, 240));
    CHECK(castlemist::gfx::on_resize(400, 300));
    CHECK(!castlemist::gfx::on_resize(400, 300));   // relayout again, nothing moved
    CHECK(!castlemist::gfx::on_resize(400, 300));
    CHECK(!castlemist::gfx::on_resize(0, 300));     // minimised: left alone
    CHECK(castlemist::gfx::on_resize(400, 301));
    castlemist::gfx::render();                      // the targets are still there to draw to
    castlemist::gfx::shutdown();
    CHECK(!castlemist::gfx::on_resize(500, 500));   // no swap chain
    DestroyWindow(wnd);
}

CM_TEST(surface_resize, model_view_resizes_only_on_a_new_size) {
    if (!resize_have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    HWND wnd = resize_window(320, 240);
    CHECK(wnd != nullptr);
    CHECK(castlemist::render::initialize(wnd));
    CHECK(!castlemist::render::on_resize(320, 240));
    CHECK(castlemist::render::on_resize(640, 480));
    CHECK(!castlemist::render::on_resize(640, 480));
    CHECK(!castlemist::render::on_resize(640, -1));
    CHECK(castlemist::render::on_resize(639, 480));
    castlemist::render::render();
    castlemist::render::shutdown();
    CHECK(!castlemist::render::on_resize(800, 600));
    DestroyWindow(wnd);
}
