/// @file
/// @brief What a texture shows outside 0-1, as the game's AMAT files say it (GameSamplerCPU::wrap).
///
/// The file keeps bgfx's own sampler flags and the client gives them to bgfx::setTexture
/// unchanged: a ramp that is clamped shows its last colour past its end, not its first again.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include <cstdint>

#include <d3d11.h>

namespace castlemist::render {

/// One axis (the low two bits of @p wrap; shift by 2 for V). A border is taken as a clamp.
inline D3D11_TEXTURE_ADDRESS_MODE sampler_address(uint8_t wrap) {
    switch (wrap & 3) {
    case 0: return D3D11_TEXTURE_ADDRESS_WRAP;
    case 1: return D3D11_TEXTURE_ADDRESS_MIRROR;
    default: return D3D11_TEXTURE_ADDRESS_CLAMP;
    }
}

} // namespace castlemist::render
