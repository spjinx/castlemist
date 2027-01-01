/// @file
/// @brief Making a device for a view, and asking what it is (castlemist/render/device_maker.h).

#include "castlemist/render/device_maker.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <chrono>
#include <future>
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

} // namespace castlemist::render
