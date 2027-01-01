#ifndef GW2_DDS_H
#define GW2_DDS_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace castlemist::dds {

/// Just enough info to hand a decoded block off to Direct3D 11: the texture
/// dimensions actually used by the GPU, the DXGI format, the byte offset of
/// pixel data inside the buffer, and the D3D11 SysMemPitch (bytes per row of
/// blocks -- NOT the same as a DDS file's dwPitchOrLinearSize field, which for
/// block-compressed textures holds the *total* mip size instead).
struct DdsInfo {
    uint32_t dxgi_format = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t sys_mem_pitch = 0;
    size_t data_offset = 0;
};

/// Parses a standalone "DDS " file buffer (a real DDS stored directly in the
/// archive) into a DdsInfo, so its native BCn blocks can be uploaded straight
/// to the GPU. Returns std::nullopt if the buffer isn't a recognized BC1-BC7 DDS.
std::optional<DdsInfo> parse_dds(const uint8_t* data, size_t size);

/// Decodes the top mip of an uncompressed 32-bit DDS (B8G8R8A8, R8G8B8A8 or
/// their X8 forms, legacy masks or DX10 header) into RGBA8, row 0 = the first
/// stored row. A legacy layout without DDPF_ALPHAPIXELS or without an alpha mask
/// comes out opaque. Returns false
/// for block-compressed or other formats and for a file too short for its
/// pixels. Used for GW2's plain-DDS star atlas (docs/research/gw2-sky.md §8.2),
/// which the ATEX decoder does not read.
bool decode_rgba8(const uint8_t* data, size_t size, uint32_t& width, uint32_t& height, std::vector<uint8_t>& rgba);

/// One stored mip of a DdsTexture2D: its size and where its rows start in the file.
struct DdsMip {
    uint32_t width = 0;
    uint32_t height = 0;
    size_t offset = 0;     ///< byte offset of the first row (or row of blocks) in the file
    size_t row_pitch = 0;  ///< bytes from one row (row of blocks) to the next
};

/// The stored mip chain of a single 2D DDS texture, every level bounds-checked
/// against the buffer. From parse_texture_2d.
struct DdsTexture2D {
    DdsInfo info;
    std::vector<DdsMip> mips;
    bool block_compressed = false;
    /// A 32-bit layout with no alpha channel (X8R8G8B8 / X8B8G8R8, or DXGI
    /// B8G8R8X8): its fourth byte is padding, not alpha, and must sample as 255.
    bool force_opaque = false;
    /// A DX10 header naming an *_SRGB format.
    bool srgb = false;
    /// The legacy pixel-format flags and alpha mask, as stored (0 under a DX10 header).
    uint32_t pixel_flags = 0;
    uint32_t alpha_mask = 0;
};

/// Validates the stored mip chain of a single 2D texture that is either block
/// compressed (BC1-BC7) or 32-bit 8:8:8:8 (BGRA / RGBA, with or without alpha):
/// header sizes, every level's rows against @p size, and the explicit pitch of
/// the top level of an uncompressed file. Cube maps, volumes, arrays and other
/// formats return std::nullopt -- those stay with bgfx's own DDS loader.
std::optional<DdsTexture2D> parse_texture_2d(const uint8_t* data, size_t size);

/// Copies level @p level of a texture parse_texture_2d accepted (and that is
/// not block compressed) to tightly packed RGBA8, row 0 = the first stored row.
/// A force_opaque texture comes out with alpha 255. Empty for a block-compressed
/// texture or a level past the stored chain.
std::vector<uint8_t> rgba8_mip(const uint8_t* data, size_t size, const DdsTexture2D& texture, size_t level);

/// The stored levels of a cubemap: face after face (+X, -X, +Y, -Y, +Z, -Z), each with its
/// whole mip chain, the order Direct3D 11 numbers its subresources in.
struct DdsCube {
    uint32_t dxgi_format = 0;
    uint32_t size = 0;            ///< texels along an edge of the first level
    uint32_t mip_count = 0;
    std::vector<DdsMip> levels;   ///< 6 x mip_count, every one inside the file
};

/// Validates a "DDS " cubemap with all six faces, in any format parse_dds knows.
/// std::nullopt for a flat texture, a missing face or a file too short for its levels.
std::optional<DdsCube> parse_cube(const uint8_t* data, size_t size);

} // namespace castlemist::dds

#endif // GW2_DDS_H
