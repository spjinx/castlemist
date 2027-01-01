#pragma once
/// @file
/// @brief What the tests that draw a living character in both views share: a window nobody sees, its pictures, and what a
///        frame costs. With CM_WORN_SHOTS=<folder> the pictures are kept there.

#include "test_framework.h"

#include <d3d11.h>
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace castlemist::test_worn {

constexpr int kW = 900, kH = 1200;

inline const char* shots() {
    const char* keep = std::getenv("CM_WORN_SHOTS");
    return keep && *keep ? keep : nullptr;
}

struct Hidden {
    HWND wnd = nullptr;
    Hidden() {
        WNDCLASSA wc{};
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "cm_test_worn_live";
        RegisterClassA(&wc);   // fails harmlessly when already registered
        wnd = CreateWindowExA(0, wc.lpszClassName, "worn live test", WS_POPUP, 0, 0, kW, kH, nullptr, nullptr, wc.hInstance, nullptr);
    }
    ~Hidden() {
        if (wnd) DestroyWindow(wnd);
    }
};

template <class Save>
std::vector<uint8_t> frame(const std::string& name, Save&& save) {
    const std::filesystem::path path = shots() ? std::filesystem::path(shots()) / (name + ".bmp")
                                               : std::filesystem::temp_directory_path() / ("cm_worn_live_" + std::to_string(GetCurrentProcessId()) + ".bmp");
    save(path.string().c_str());
    std::vector<uint8_t> b;
    {
        std::ifstream in(path, std::ios::binary);
        b.assign(std::istreambuf_iterator<char>(in), {});
    }
    std::error_code ec;
    if (!shots()) std::filesystem::remove(path, ec);
    CHECK(b.size() > size_t(kW) * kH * 3);
    return b;
}

inline size_t differ(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    size_t n = 0;
    for (size_t i = 54; i < a.size() && i < b.size(); ++i) n += std::abs(a[i] - b[i]) > 8;
    return n;
}

/// The middle time of a frame, in milliseconds.
template <class Draw>
double cost(Draw&& draw) {
    std::vector<double> ms;
    for (int i = 0; i < 140; ++i) {
        const auto from = std::chrono::steady_clock::now();
        draw();
        if (i >= 20) ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
    }
    std::nth_element(ms.begin(), ms.begin() + ms.size() / 2, ms.end());
    return ms[ms.size() / 2];
}

inline bool have_device() {
    ID3D11Device* dev = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, nullptr))) return false;
    dev->Release();
    return true;
}

}  // namespace castlemist::test_worn
