/// @file
/// @brief How the picture and model views get their Direct3D 11 device, and how a test gives
///        them one it can take away.
/// @ingroup render
///
/// A driver update, sleep or a reset takes the device away ("device removed"): every call on it
/// fails from then on, and a view has to start over on a new one (gfx::recover_device,
/// render::recover_device, gw2bgfxview::shutdown and initialize).

#pragma once

#include <d3d11.h>

#include <functional>

namespace castlemist::render {

/// Makes a device, its context and, when @p desc is not null, a swap chain.
using DeviceMaker = std::function<HRESULT(const DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** swap, ID3D11Device** device,
                                          ID3D11DeviceContext** context)>;

/// The graphics card's device, or Windows' software one (WARP) when there is none.
HRESULT make_device(const DXGI_SWAP_CHAIN_DESC& desc, IDXGISwapChain** swap, ID3D11Device** device,
                    ID3D11DeviceContext** context);

/// Loads the graphics driver on another thread, which takes some half a second in a new
/// process, so that the first make_device() finds it there. Optional; window's thread.
void prepare_device();
/// That is done (or was never asked for).
bool device_prepared();

/// Tests: devices come from @p maker, the Game 1:1 view's too. Empty puts the real ones back.
void set_device_maker(DeviceMaker maker);
const DeviceMaker& device_maker();

/// @p device was taken away. False for null.
bool device_gone(ID3D11Device* device);

/// @p device draws on the processor: WARP, or Windows' stand-in while a driver is put in. False for null.
bool software_device(ID3D11Device* device);
/// The graphics card gives a device now. Makes one and lets it go.
bool card_ready();

} // namespace castlemist::render
