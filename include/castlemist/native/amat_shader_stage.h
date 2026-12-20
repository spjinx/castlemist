#pragma once

#include <cstdint>
#include <span>

namespace castlemist::model {

enum class AmatShaderStage { Unknown, Vertex, Pixel };

/// The bgfx magic takes precedence over the AMAT's isPixelShader stage code.
inline AmatShaderStage amatShaderStage(std::span<const uint8_t> blob, uint32_t code) {
    if (blob.size() >= 3 && blob[1] == 'S' && blob[2] == 'H') {
        if (blob[0] == 'V') return AmatShaderStage::Vertex;
        if (blob[0] == 'F') return AmatShaderStage::Pixel;
    }
    if (code == 1) return AmatShaderStage::Vertex;
    if (code == 0x10) return AmatShaderStage::Pixel;
    return AmatShaderStage::Unknown;
}

} // namespace castlemist::model
