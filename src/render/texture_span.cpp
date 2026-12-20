/// @file
/// @brief Top-mip byte span of a surface (texture_span.h).

#include "castlemist/render/texture_span.h"

namespace castlemist::gfx {

TextureLayout texture_layout(uint32_t f) {
    // DXGI_FORMAT values (dxgiformat.h), by size.
    switch (f) {
    case 2: case 3: case 4:                         // R32G32B32A32 float/uint/sint
        return {16, false};
    case 6: case 7: case 8:                         // R32G32B32 float/uint/sint
        return {12, false};
    case 10: case 11: case 12: case 13: case 14:    // R16G16B16A16
    case 16: case 17: case 18:                      // R32G32
        return {8, false};
    case 24: case 25: case 26:                      // R10G10B10A2, R11G11B10
    case 27: case 28: case 29: case 30: case 31: case 32:  // R8G8B8A8
    case 33: case 34: case 35: case 36: case 37: case 38:  // R16G16
    case 41: case 42: case 43:                      // R32
    case 67:                                        // R9G9B9E5
    case 87: case 88: case 89: case 90: case 91: case 92: case 93:  // B8G8R8A8/X8
        return {4, false};
    case 48: case 49: case 50: case 51: case 52:    // R8G8
    case 54: case 56: case 57: case 58: case 59:    // R16
    case 85: case 86: case 115:                     // B5G6R5, B5G5R5A1, B4G4R4A4
        return {2, false};
    case 60: case 61: case 62: case 63: case 64: case 65:  // R8, A8
        return {1, false};
    case 70: case 71: case 72:                      // BC1
    case 79: case 80: case 81:                      // BC4
        return {8, true};
    case 73: case 74: case 75:                      // BC2
    case 76: case 77: case 78:                      // BC3
    case 82: case 83: case 84:                      // BC5
    case 94: case 95: case 96:                      // BC6H
    case 97: case 98: case 99:                      // BC7
        return {16, true};
    default:
        return {};
    }
}

uint64_t texture_row_bytes(uint32_t f, uint32_t width) {
    const TextureLayout l = texture_layout(f);
    if (l.unit_bytes == 0 || width == 0) return 0;
    const uint64_t units = l.block ? (static_cast<uint64_t>(width) + 3) / 4 : width;
    return units * l.unit_bytes;
}

bool texture_span_fits(uint32_t f, uint32_t width, uint32_t height, uint32_t pitch, size_t size) {
    const TextureLayout l = texture_layout(f);
    const uint64_t row = texture_row_bytes(f, width);
    if (row == 0 || height == 0 || pitch < row) return false;
    const uint64_t rows = l.block ? (static_cast<uint64_t>(height) + 3) / 4 : height;
    const uint64_t need = static_cast<uint64_t>(pitch) * (rows - 1) + row;
    return need <= size;
}

} // namespace castlemist::gfx
