/// @file
/// @brief Making a device, and the model view's start-over after its device was taken away.

#include "castlemist/render/device_maker.h"

#include "detail/state.h"

#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"

#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <future>
#include <iterator>
#include <system_error>
#include <utility>

namespace castlemist::render {

namespace {
DeviceMaker g_maker;
std::future<Microsoft::WRL::ComPtr<ID3D11Device>> g_warm;   // prepare_device()'s, until the first make_device()
} // namespace

void set_device_maker(DeviceMaker maker) { g_maker = std::move(maker); }
const DeviceMaker& device_maker() { return g_maker; }

void prepare_device() {
    if (g_warm.valid()) return;
    try {
        g_warm = std::async(std::launch::async, [] {
            Microsoft::WRL::ComPtr<ID3D11Device> d;
            D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &d, nullptr, nullptr);
            return d;
        });
    } catch (const std::system_error&) {   // no thread to be had: the first view loads it
    }
}

bool device_prepared() {
    return !g_warm.valid() || g_warm.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

HRESULT make_device(const DXGI_SWAP_CHAIN_DESC& desc, IDXGISwapChain** swap, ID3D11Device** device,
                    ID3D11DeviceContext** context) {
    if (g_maker) return g_maker(&desc, swap, device, context);
    // Kept until the real one is made, so the driver stays loaded.
    Microsoft::WRL::ComPtr<ID3D11Device> warm;
    if (g_warm.valid()) warm = g_warm.get();
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    HRESULT hr = E_FAIL;
    for (const D3D_DRIVER_TYPE type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        D3D_FEATURE_LEVEL got{};
        hr = D3D11CreateDeviceAndSwapChain(nullptr, type, nullptr, 0, levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, &desc,
                                           swap, device, &got, context);
        if (SUCCEEDED(hr)) break;
    }
    return hr;
}

bool device_gone(ID3D11Device* device) { return device && FAILED(device->GetDeviceRemovedReason()); }

bool software_device(ID3D11Device* device) {
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC d{};
    if (!device || FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) || FAILED(dxgi->GetAdapter(&adapter)) ||
        FAILED(adapter->GetDesc(&d)))
        return false;
    return d.VendorId == 0x1414 && d.DeviceId == 0x8c;   // Microsoft Basic Render Driver, which WARP names too
}

bool card_ready() {
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    if (g_maker) return SUCCEEDED(g_maker(nullptr, nullptr, &device, &context)) && !software_device(device.Get());
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    return SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, ARRAYSIZE(levels),
                                       D3D11_SDK_VERSION, &device, nullptr, &context)) &&
           !software_device(device.Get());
}

bool device_lost() { return device_gone(g_dev.Get()); }
bool drawn_in_software() { return software_device(g_dev.Get()); }

bool recover_device(HWND window, const ModelPreview* on_show) {
    // What set_model() starts afresh and the user has set: none of it is on the device.
    const Mat4 rot = g_rot, home_rot = g_home_rot;
    const Vec3 focus{g_focus[0], g_focus[1], g_focus[2]};
    const float dist = g_dist, home_dist = g_home_dist, cutoff = g_alpha_cutoff, time = g_anim_time;
    const bool home_fitted = g_home_fitted, playing = g_anim_playing, cloth = g_cloth_enabled, side_by_side = g_lod_side_by_side;
    const int clip = g_clip_index, highlight = g_highlight_submesh, level = g_lod_level;
    const uint64_t generation = g_model_generation;
    float pos[3], turn[3], scale[3];
    std::copy(std::begin(g_obj_pos), std::end(g_obj_pos), pos);
    std::copy(std::begin(g_obj_rot), std::end(g_obj_rot), turn);
    std::copy(std::begin(g_obj_scale), std::end(g_obj_scale), scale);
    auto subs = g_subs;
    auto parts = g_parts;
    auto clips = g_clips;
    auto uvs = g_clip_uvs;
    auto consts = g_clip_consts;
    const std::vector<GVertex> verts = g_cloth_rest;   // as update_vertices left them
    const bool had_model = g_has_model;

    shutdown();
    if (!initialize(window)) {
        shutdown();   // a device without its shaders draws nothing
        return false;
    }
    if (!on_show) return true;
    set_model(*on_show);
    // A model opened while the device was gone never got in: it opens as any other does.
    if (!had_model || subs.size() != g_subs.size()) {
        home_view(static_cast<float>(g_w) / static_cast<float>(g_h));
        return true;
    }

    if (verts.size() == g_cloth_rest.size()) update_vertices(0, verts.data(), verts.size());
    g_model_generation = generation;
    g_clips = std::move(clips);
    g_clip_uvs = std::move(uvs);
    g_clip_consts = std::move(consts);
    set_animation(clip);
    g_parts = std::move(parts);
    g_subs = std::move(subs);
    set_anim_time(time);
    set_playing(playing);
    for (int i = 0; i < static_cast<int>(g_subs.size()); ++i)
        if (g_subs[static_cast<size_t>(i)].texReduced) set_submesh_tex_reduced(i, true);   // makes the half-size copies
    g_lod_level = level;
    g_lod_side_by_side = side_by_side;
    g_highlight_submesh = highlight;
    g_alpha_cutoff = cutoff;
    set_cloth_enabled(cloth);
    std::copy(std::begin(pos), std::end(pos), g_obj_pos);
    std::copy(std::begin(turn), std::end(turn), g_obj_rot);
    std::copy(std::begin(scale), std::end(scale), g_obj_scale);
    g_rot = rot;
    g_focus[0] = focus.x; g_focus[1] = focus.y; g_focus[2] = focus.z;
    g_dist = dist;
    g_home_rot = home_rot;
    g_home_dist = home_dist;
    g_home_fitted = home_fitted;
    return true;
}

} // namespace castlemist::render
