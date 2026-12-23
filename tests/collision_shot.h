/// @file
/// @brief Offscreen pictures of a collision view for the tests: a hidden window, the
///        model renderer in a view of its own, and the frame read back as pixels.
///        Used by test_render_collision_view.cpp (hand-built file) and
///        test_model_collision_dat.cpp (the real archive).
#pragma once

#include "castlemist/extract/collision_preview.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"

#include <d3d11.h>
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace collision_shot {

inline bool have_device() {
    for (D3D_DRIVER_TYPE t : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        ID3D11Device* dev = nullptr;
        if (SUCCEEDED(D3D11CreateDevice(nullptr, t, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, nullptr))) {
            dev->Release();
            return true;
        }
    }
    return false;
}

inline HWND window(int w, int h) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_collision_shot";
    RegisterClassA(&wc);   // fails harmlessly when already registered
    return CreateWindowExA(0, wc.lpszClassName, "collision shot", WS_POPUP, 0, 0, w, h, nullptr, nullptr, wc.hInstance,
                           nullptr);
}

struct Frame {
    int w = 0, h = 0;
    std::vector<uint8_t> bgr;   // bottom row first, 3 bytes a pixel, rows padded to 4
    size_t stride = 0;
    const uint8_t* at(int x, int y) const { return bgr.data() + stride * static_cast<size_t>(y) + static_cast<size_t>(x) * 3; }
    bool ok() const { return w > 0 && h > 0; }
};

/// The current view's frame. Kept as <keep_dir>/<name>.bmp when @p keep_dir is not empty.
inline Frame grab(const std::string& name, const std::filesystem::path& keep_dir = {}) {
    std::error_code ec;
    const std::filesystem::path dir = keep_dir.empty() ? std::filesystem::temp_directory_path() /
                                                             ("cm_test_collision_shot_" + std::to_string(GetCurrentProcessId()))
                                                       : keep_dir;
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path path = dir / (name + ".bmp");
    castlemist::render::save_screenshot(path.string().c_str());
    std::vector<uint8_t> bmp;
    if (FILE* fp = std::fopen(path.string().c_str(), "rb")) {
        uint8_t buf[65536];
        size_t got;
        while ((got = std::fread(buf, 1, sizeof buf, fp)) > 0) bmp.insert(bmp.end(), buf, buf + got);
        std::fclose(fp);
    }
    if (keep_dir.empty()) std::filesystem::remove_all(dir, ec);
    Frame f;
    if (bmp.size() < 54) return f;
    int32_t w = 0, h = 0;
    std::memcpy(&w, bmp.data() + 18, 4);
    std::memcpy(&h, bmp.data() + 22, 4);
    const size_t stride = (static_cast<size_t>(w) * 3 + 3) & ~size_t(3);
    if (w <= 0 || h <= 0 || bmp.size() < 54 + stride * static_cast<size_t>(h)) return f;
    f.w = w;
    f.h = h;
    f.stride = stride;
    f.bgr.assign(bmp.begin() + 54, bmp.begin() + 54 + static_cast<std::ptrdiff_t>(stride * static_cast<size_t>(h)));
    return f;
}

/// Pixels that are not the background (the top-left pixel).
inline int covered(const Frame& f) {
    if (!f.ok()) return -1;
    const uint8_t* bg = f.at(0, f.h - 1);
    int n = 0;
    for (int y = 0; y < f.h; ++y)
        for (int x = 0; x < f.w; ++x) {
            const uint8_t* p = f.at(x, y);
            if (std::abs(p[0] - bg[0]) > 3 || std::abs(p[1] - bg[1]) > 3 || std::abs(p[2] - bg[2]) > 3) ++n;
        }
    return n;
}

/// Pixels whose colour is @p c under some light: the same mix of red, green and blue,
/// brighter or darker. @p tolerance is on each channel's share of the brightest one.
inline int pixels_of(const Frame& f, castlemist::extract::CollisionColor c, float tolerance = 0.09f) {
    if (!f.ok()) return -1;
    const float cm = static_cast<float>(std::max({c.r, c.g, c.b}));
    const float want[3] = {c.b / cm, c.g / cm, c.r / cm};
    const uint8_t* bg = f.at(0, f.h - 1);
    int n = 0;
    for (int y = 0; y < f.h; ++y)
        for (int x = 0; x < f.w; ++x) {
            const uint8_t* p = f.at(x, y);
            if (std::abs(p[0] - bg[0]) <= 3 && std::abs(p[1] - bg[1]) <= 3 && std::abs(p[2] - bg[2]) <= 3) continue;
            const float m = static_cast<float>(std::max({p[0], p[1], p[2]}));
            if (m < 24) continue;   // too dark to tell
            bool same = true;
            for (int k = 0; k < 3; ++k) same = same && std::abs(p[k] / m - want[k]) <= tolerance;
            if (same) ++n;
        }
    return n;
}

} // namespace collision_shot
