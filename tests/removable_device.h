/// @file
/// @brief A Direct3D 11 device a test can take away, as a driver update or a reset does.
///
/// It is Windows' software device behind D3D11On12: ID3D12Device5::RemoveDevice() takes that one
/// device, and nothing else on the PC is touched. The views get theirs here
/// (castlemist/render/device_maker.h) while a RemovableDevices lives. Direct3D 12 gives one device
/// per adapter: a new one is there only when every view has let go of the one taken away.

#pragma once

#include "castlemist/render/device_maker.h"

#include <initializer_list>

#include <windows.h>
#include <d3d11.h>
#include <d3d11on12.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <vector>

namespace castlemist::test {

class RemovableDevices {
public:
    int made = 0;          ///< devices given out so far
    bool none = false;     ///< there is no new device to be had
    /// The device taken next is never freed, and those made after it cannot be taken away. For
    /// bgfx, which draws one last frame on a lost device: Windows' software one crashes on its own
    /// thread when it is freed after that.
    bool last = false;

    RemovableDevices() {
        castlemist::render::set_device_maker([this](const DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** swap, ID3D11Device** dev,
                                                    ID3D11DeviceContext** ctx) { return make(desc, swap, dev, ctx); });
    }
    ~RemovableDevices() { castlemist::render::set_device_maker({}); }
    RemovableDevices(const RemovableDevices&) = delete;
    RemovableDevices& operator=(const RemovableDevices&) = delete;

    /// Takes every device given out so far, once its drawing is done: Windows' software device
    /// itself crashes when it is taken in the middle of a frame.
    void remove_all() {
        for (Given& g : given_) {
            g.context->Flush();
            Com<ID3D12Fence> fence;
            if (SUCCEEDED(g.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))) &&
                SUCCEEDED(g.queue->Signal(fence.Get(), 1)))
                fence->SetEventOnCompletion(1, nullptr);   // waits
            if (last) {
                ID3D11Device* kept = nullptr;
                g.context->GetDevice(&kept);   // never released
                (void)g.context.Detach();
            }
            g.context.Reset();
            g.device->RemoveDevice();
            if (last) (void)g.device.Detach();
        }
        given_.clear();
    }

private:
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct Given {
        Com<ID3D12Device5> device;
        Com<ID3D12CommandQueue> queue;
        Com<ID3D11DeviceContext> context;
    };
    std::vector<Given> given_;

    HRESULT make(const DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** swap, ID3D11Device** dev, ID3D11DeviceContext** ctx) {
        if (none) return DXGI_ERROR_UNSUPPORTED;
        if (last && given_.empty() && made > 0) {
            ++made;
            if (desc) return D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
                                                           D3D11_SDK_VERSION, desc, swap, dev, nullptr, ctx);
            return D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, dev, nullptr, ctx);
        }
        const HMODULE d12 = LoadLibraryW(L"d3d12.dll"), d11 = LoadLibraryW(L"d3d11.dll");
        if (!d12 || !d11) return E_NOTIMPL;
        const auto create = reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(reinterpret_cast<void*>(GetProcAddress(d12, "D3D12CreateDevice")));
        const auto on12 = reinterpret_cast<PFN_D3D11ON12_CREATE_DEVICE>(
            reinterpret_cast<void*>(GetProcAddress(d11, "D3D11On12CreateDevice")));
        if (!create || !on12) return E_NOTIMPL;
        Com<IDXGIFactory4> factory;
        Com<IDXGIAdapter> warp;
        Com<ID3D12Device5> device;
        Com<ID3D12CommandQueue> queue;
        const D3D12_COMMAND_QUEUE_DESC qd{};
        HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        if (SUCCEEDED(hr)) hr = factory->EnumWarpAdapter(IID_PPV_ARGS(&warp));
        if (SUCCEEDED(hr)) hr = create(warp.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device));
        if (SUCCEEDED(hr)) hr = device->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue));
        if (FAILED(hr)) return hr;
        IUnknown* queues[] = {queue.Get()};
        hr = on12(device.Get(), 0, nullptr, 0, queues, 1, 0, dev, ctx, nullptr);
        if (SUCCEEDED(hr) && desc) {
            DXGI_SWAP_CHAIN_DESC d = *desc;
            hr = factory->CreateSwapChain(*dev, &d, swap);
        }
        if (FAILED(hr)) return hr;
        given_.push_back({device, queue, *ctx});
        ++made;
        return S_OK;
    }
};

} // namespace castlemist::test
