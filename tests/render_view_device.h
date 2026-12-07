/// @file
/// @brief How the render tests create a WorldView: only a missing device is a device skip.
///
/// WorldView::create() makes the D3D11 device and then the renderer's own resources. A
/// machine with no D3D11 device (not even WARP) is a prerequisite the gate can waive
/// (SKIP_NO_DEVICE, -AllowDeviceSkips). A renderer that fails to initialise on a device
/// that was created is a product failure and must never look like a missing device, so
/// it fails the test, and so does any create() after one that already succeeded in the
/// same test (device recovery).

#pragma once

#include "test_framework.h"

#include "castlemist/render/world_view.h"

#include <cstdio>
#include <string>

namespace castlemist::test::render_device {

inline std::string describe(const castlemist::render::WorldView& v) {
    using castlemist::render::WorldView;
    const WorldView::CreateFailure f = v.create_failure();
    char hr[16];
    std::snprintf(hr, sizeof hr, "0x%08lX", static_cast<unsigned long>(f.hr));
    return std::string("stage ") + WorldView::stage_name(f.stage) + ", hr " + hr;
}

/// The first create() of a test.
inline void create_or_skip(castlemist::render::WorldView& v, HWND wnd, const char* file, int line) {
    using castlemist::render::WorldView;
    if (!wnd) SKIP_NO_DEVICE("no window");
    if (v.create(wnd)) return;
    if (v.create_failure().stage == WorldView::CreateStage::Device)
        SKIP_NO_DEVICE("no D3D11 device (hardware or WARP): " + describe(v));
    fail(file, line, "WorldView::create failed after its D3D11 device was created (" + describe(v) +
                         "): the renderer did not initialise; that is not a missing device");
}

/// A further create() in a test whose first one succeeded: any failure fails.
inline void recreate(castlemist::render::WorldView& v, HWND wnd, const char* file, int line) {
    if (!wnd) fail(file, line, "a second window could not be created after the first one was");
    if (!v.create(wnd)) fail(file, line, "WorldView::create failed again on a machine where it had succeeded (" +
                                             describe(v) + ")");
}

} // namespace castlemist::test::render_device

/// The first WorldView::create() of a test (a null @p wnd is a "no window" device skip).
#define CREATE_VIEW_OR_SKIP(v, wnd) ::castlemist::test::render_device::create_or_skip((v), (wnd), __FILE__, __LINE__)
/// Any later WorldView::create() in the same test, after one succeeded.
#define RECREATE_VIEW(v, wnd) ::castlemist::test::render_device::recreate((v), (wnd), __FILE__, __LINE__)
