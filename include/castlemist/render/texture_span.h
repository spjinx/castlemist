/// @file
/// @brief How many bytes the top mip of a surface spans, checked before an upload.
/// @ingroup render
///
/// Direct3D reads `pitch * (rows - 1) + row bytes` from the pointer it is handed and
/// trusts the caller for the length. texture_span_fits() is that check, pure and
/// tested headless (test_render_texture_span.cpp); set_texture() refuses a payload
/// that fails it.

#pragma once

#include <cstddef>
#include <cstdint>

namespace castlemist::gfx {

/// The layout of one DXGI format's top mip: bytes per pixel, or per 4x4 block.
struct TextureLayout {
    uint32_t unit_bytes = 0;  ///< 0: a format this check does not know
    bool block = false;       ///< BC1..BC7: rows are rows of 4x4 blocks
};

/// The layout of @p dxgi_format: the 8-, 16-, 32-, 64- and 128-bit uncompressed
/// formats and BC1..BC7. Unknown formats give unit_bytes 0.
TextureLayout texture_layout(uint32_t dxgi_format);

/// The bytes one row (of pixels, or of blocks) of @p width needs, or 0 when the
/// format is unknown or the size overflows.
uint64_t texture_row_bytes(uint32_t dxgi_format, uint32_t width);

/// Whether @p size bytes hold a @p width x @p height top mip of @p dxgi_format laid
/// out @p pitch bytes per row: the format is known, the size is not zero, the pitch
/// covers a row, and `pitch * (rows - 1) + row bytes <= size`.
bool texture_span_fits(uint32_t dxgi_format, uint32_t width, uint32_t height, uint32_t pitch, size_t size);

} // namespace castlemist::gfx
