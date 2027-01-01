#include "castlemist/format/dds.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <dxgiformat.h>
#include <limits>

namespace castlemist::dds {

namespace {

constexpr uint32_t FOURCC(char a, char b, char c, char d) {
    return static_cast<uint32_t>(static_cast<uint8_t>(a)) | (static_cast<uint32_t>(static_cast<uint8_t>(b)) << 8) |
           (static_cast<uint32_t>(static_cast<uint8_t>(c)) << 16) | (static_cast<uint32_t>(static_cast<uint8_t>(d)) << 24);
}

constexpr uint32_t DDS_MAGIC = FOURCC('D', 'D', 'S', ' ');
constexpr uint32_t FOURCC_DX10 = FOURCC('D', 'X', '1', '0');
constexpr uint32_t FOURCC_DXT1 = FOURCC('D', 'X', 'T', '1');
constexpr uint32_t FOURCC_DXT3 = FOURCC('D', 'X', 'T', '3');
constexpr uint32_t FOURCC_DXT5 = FOURCC('D', 'X', 'T', '5');
constexpr uint32_t FOURCC_ATI1 = FOURCC('A', 'T', 'I', '1');
constexpr uint32_t FOURCC_ATI2 = FOURCC('A', 'T', 'I', '2');

constexpr uint32_t DDPF_ALPHAPIXELS = 0x1;
constexpr uint32_t DDPF_ALPHA = 0x2;
constexpr uint32_t DDPF_FOURCC = 0x4;
constexpr uint32_t DDPF_RGB = 0x40;
constexpr uint32_t DDPF_LUMINANCE = 0x20000;
constexpr uint32_t DDSCAPS2_ALL_FACES = 0xFE00;   // a cubemap, and each of its six faces
constexpr uint32_t D3D10_RESOURCE_DIMENSION_TEXTURE2D = 3;
constexpr uint32_t D3D10_MISC_TEXTURECUBE = 0x4;

#pragma pack(push, 1)
struct DdsPixelFormat {
    uint32_t size = 32;
    uint32_t flags = 0;
    uint32_t four_cc = 0;
    uint32_t rgb_bit_count = 0;
    uint32_t r_bit_mask = 0;
    uint32_t g_bit_mask = 0;
    uint32_t b_bit_mask = 0;
    uint32_t a_bit_mask = 0;
};

struct DdsHeader {
    uint32_t size = 124;
    uint32_t flags = 0;
    uint32_t height = 0;
    uint32_t width = 0;
    uint32_t pitch_or_linear_size = 0;
    uint32_t depth = 0;
    uint32_t mip_map_count = 0;
    uint32_t reserved1[11] = {};
    DdsPixelFormat pixel_format;
    uint32_t caps = 0;
    uint32_t caps2 = 0;
    uint32_t caps3 = 0;
    uint32_t caps4 = 0;
    uint32_t reserved2 = 0;
};

struct DdsHeaderDxt10 {
    uint32_t dxgi_format = 0;
    uint32_t resource_dimension = D3D10_RESOURCE_DIMENSION_TEXTURE2D;
    uint32_t misc_flag = 0;
    uint32_t array_size = 1;
    uint32_t misc_flags2 = 0;
};
#pragma pack(pop)

// A block-compression family the DDS parser recognizes.
struct BcFormat {
    uint32_t block_bytes;
    uint32_t classic_four_cc; // 0 if this format requires the DX10 header instead
    uint32_t dxgi_format;
};

std::optional<BcFormat> bc_format_from_dxgi(uint32_t dxgi_format) {
    switch (dxgi_format) {
    case DXGI_FORMAT_BC1_UNORM:
    case DXGI_FORMAT_BC1_UNORM_SRGB:
        return BcFormat{8, FOURCC_DXT1, dxgi_format};
    case DXGI_FORMAT_BC2_UNORM:
    case DXGI_FORMAT_BC2_UNORM_SRGB:
        return BcFormat{16, FOURCC_DXT3, dxgi_format};
    case DXGI_FORMAT_BC3_UNORM:
    case DXGI_FORMAT_BC3_UNORM_SRGB:
        return BcFormat{16, FOURCC_DXT5, dxgi_format};
    case DXGI_FORMAT_BC4_UNORM:
    case DXGI_FORMAT_BC4_SNORM:
        return BcFormat{8, FOURCC_ATI1, dxgi_format};
    case DXGI_FORMAT_BC5_UNORM:
    case DXGI_FORMAT_BC5_SNORM:
        return BcFormat{16, FOURCC_ATI2, dxgi_format};
    case DXGI_FORMAT_BC6H_UF16:
    case DXGI_FORMAT_BC6H_SF16:
    case DXGI_FORMAT_BC7_UNORM:
    case DXGI_FORMAT_BC7_UNORM_SRGB:
        return BcFormat{16, 0, dxgi_format};
    default:
        return std::nullopt;
    }
}

std::optional<uint32_t> dxgi_from_classic_four_cc(uint32_t four_cc) {
    if (four_cc == FOURCC_DXT1) return DXGI_FORMAT_BC1_UNORM;
    if (four_cc == FOURCC('D', 'X', 'T', '2')) return DXGI_FORMAT_BC2_UNORM;
    if (four_cc == FOURCC_DXT3) return DXGI_FORMAT_BC2_UNORM;
    if (four_cc == FOURCC('D', 'X', 'T', '4')) return DXGI_FORMAT_BC3_UNORM;
    if (four_cc == FOURCC_DXT5) return DXGI_FORMAT_BC3_UNORM;
    if (four_cc == FOURCC_ATI1 || four_cc == FOURCC('B', 'C', '4', 'U')) return DXGI_FORMAT_BC4_UNORM;
    if (four_cc == FOURCC_ATI2 || four_cc == FOURCC('B', 'C', '5', 'U')) return DXGI_FORMAT_BC5_UNORM;
    return std::nullopt;
}

uint32_t blocks_across(uint32_t extent) { return (extent + 3) / 4; }

// Whether a legacy (no DX10 header) pixel format really carries alpha. Its alpha
// mask counts only with DDPF_ALPHAPIXELS set: an X8R8G8B8 / X8B8G8R8 file may still
// fill the mask, and its fourth byte with anything, and is opaque all the same
// (upstream castlemist 3f7674e). Aurene's Fang's 1200316 is flags 0x40 with mask
// 0xFF000000: under the old mask-only rule its fourth byte counted as alpha.
bool legacy_has_alpha(const DdsPixelFormat& pf) { return (pf.flags & DDPF_ALPHAPIXELS) && pf.a_bit_mask != 0; }

// An uncompressed (non-block) pixel layout the parser can hand straight to the
// GPU: its DXGI format + bytes per pixel (for the row pitch).
struct UncFormat {
    uint32_t dxgi_format;
    uint32_t bytes_per_pixel;
};

// Recognize the common uncompressed DDS layouts from the legacy pixel-format
// masks. GW2 ships plain 32-bit BGRA/RGBA DDS textures (no FourCC) for some
// assets; those were previously rejected. The GPU handles the B/R swizzle from
// the DXGI format, so no CPU conversion is needed.
std::optional<UncFormat> uncompressed_from_pixel_format(const DdsPixelFormat& pf) {
    const bool rgb = (pf.flags & DDPF_RGB) != 0;
    const bool lum = (pf.flags & DDPF_LUMINANCE) != 0;
    const bool alphaOnly = (pf.flags & DDPF_ALPHA) != 0;
    if (pf.rgb_bit_count == 32 && (rgb || (pf.r_bit_mask | pf.g_bit_mask | pf.b_bit_mask))) {
        // BGRA (r mask in the high bytes) vs RGBA.
        if (pf.b_bit_mask == 0x000000FFu && pf.r_bit_mask == 0x00FF0000u)
            return UncFormat{DXGI_FORMAT_B8G8R8A8_UNORM, 4};
        if (pf.r_bit_mask == 0x000000FFu && pf.b_bit_mask == 0x00FF0000u)
            return UncFormat{DXGI_FORMAT_R8G8B8A8_UNORM, 4};
        // A2B10G10R10 / A2R10G10B10 (10-bit) -> R10G10B10A2.
        if (pf.rgb_bit_count == 32 && pf.a_bit_mask == 0xC0000000u)
            return UncFormat{DXGI_FORMAT_R10G10B10A2_UNORM, 4};
        return UncFormat{DXGI_FORMAT_B8G8R8A8_UNORM, 4}; // BGRX / unknown 32bpp
    }
    if (pf.rgb_bit_count == 16 && (rgb || pf.r_bit_mask)) {
        if (pf.a_bit_mask == 0xF000u) return UncFormat{DXGI_FORMAT_B4G4R4A4_UNORM, 2}; // 4444
        if (pf.a_bit_mask == 0x8000u) return UncFormat{DXGI_FORMAT_B5G5R5A1_UNORM, 2}; // 1555
        return UncFormat{DXGI_FORMAT_B5G6R5_UNORM, 2};                                  // 565
    }
    if (pf.rgb_bit_count == 8 && (lum || alphaOnly || pf.r_bit_mask == 0xFFu || pf.a_bit_mask == 0xFFu)) {
        return UncFormat{DXGI_FORMAT_R8_UNORM, 1}; // grayscale/alpha (samples as red; acceptable preview)
    }
    return std::nullopt;
}

// Bytes per pixel for the uncompressed DXGI formats a DX10-header DDS may use.
std::optional<uint32_t> uncompressed_bpp_from_dxgi(uint32_t fmt) {
    switch (fmt) {
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8X8_UNORM:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
        return 4;
    case DXGI_FORMAT_B5G6R5_UNORM:
    case DXGI_FORMAT_B5G5R5A1_UNORM:
    case DXGI_FORMAT_B4G4R4A4_UNORM:
        return 2;
    case DXGI_FORMAT_R8_UNORM:
    case DXGI_FORMAT_A8_UNORM:
        return 1;
    default:
        return std::nullopt;
    }
}

} // namespace

std::optional<DdsInfo> parse_dds(const uint8_t* data, size_t size) {
    if (data == nullptr || size < sizeof(uint32_t) + sizeof(DdsHeader)) {
        return std::nullopt;
    }

    uint32_t magic = 0;
    std::memcpy(&magic, data, sizeof(magic));
    if (magic != DDS_MAGIC) {
        return std::nullopt;
    }

    DdsHeader header;
    std::memcpy(&header, data + sizeof(magic), sizeof(header));
    size_t offset = sizeof(magic) + sizeof(header);

    if (header.width == 0 || header.height == 0) {
        return std::nullopt;
    }

    std::optional<BcFormat> bc_format;
    std::optional<UncFormat> unc_format;
    if (header.pixel_format.four_cc == FOURCC_DX10) {
        if (size < offset + sizeof(DdsHeaderDxt10)) {
            return std::nullopt;
        }
        DdsHeaderDxt10 dxt10;
        std::memcpy(&dxt10, data + offset, sizeof(dxt10));
        offset += sizeof(dxt10);
        bc_format = bc_format_from_dxgi(dxt10.dxgi_format);
        if (!bc_format) {
            if (auto bpp = uncompressed_bpp_from_dxgi(dxt10.dxgi_format))
                unc_format = UncFormat{dxt10.dxgi_format, *bpp};
        }
    } else if (header.pixel_format.flags & DDPF_FOURCC) {
        auto dxgi_format = dxgi_from_classic_four_cc(header.pixel_format.four_cc);
        if (dxgi_format) {
            bc_format = bc_format_from_dxgi(*dxgi_format);
        }
    } else {
        // No FourCC: a legacy uncompressed layout described by the masks.
        unc_format = uncompressed_from_pixel_format(header.pixel_format);
    }

    DdsInfo info;
    info.width = header.width;
    info.height = header.height;
    info.data_offset = offset;
    if (bc_format) {
        info.dxgi_format = bc_format->dxgi_format;
        info.sys_mem_pitch = blocks_across(header.width) * bc_format->block_bytes;
        return info;
    }
    if (unc_format) {
        info.dxgi_format = unc_format->dxgi_format;
        info.sys_mem_pitch = header.width * unc_format->bytes_per_pixel;
        return info;
    }
    return std::nullopt;
}

bool decode_rgba8(const uint8_t* data, size_t size, uint32_t& width, uint32_t& height, std::vector<uint8_t>& rgba) {
    // 2026-11-05: a legacy V8U8 du/dv map (DDPF_BUMPDUDV, 16 bits, masks 0xff / 0xff00; the Tome of
    // Justice's "normalmap" 1601536). bgfx (GW2's renderer) loads it as RG8S, sampled as signed
    // [-1, 1]; kept losslessly as unsigned bytes s + 128 (u = s / 2 + 0.5 once read): a shader recovers
    // the signed value as u x 2 - 1. B = 128 (0), A = 255.
    if (size >= sizeof(uint32_t) + sizeof(DdsHeader)) {
        DdsHeader h;
        std::memcpy(&h, data + sizeof(uint32_t), sizeof(h));
        const DdsPixelFormat& pf = h.pixel_format;
        if (std::memcmp(data, "DDS ", 4) == 0 && (pf.flags & 0x80000u) && pf.rgb_bit_count == 16 &&
            pf.r_bit_mask == 0xffu && pf.g_bit_mask == 0xff00u && h.width > 0 && h.height > 0) {
            const size_t count = static_cast<size_t>(h.width) * h.height;
            const size_t off = sizeof(uint32_t) + sizeof(DdsHeader);
            if (off + count * 2 > size) return false;
            width = h.width;
            height = h.height;
            rgba.resize(count * 4);
            for (size_t i = 0; i < count; ++i) {
                const uint8_t* src = data + off + i * 2;
                uint8_t* d = &rgba[i * 4];
                d[0] = static_cast<uint8_t>(static_cast<int8_t>(src[0]) + 128);
                d[1] = static_cast<uint8_t>(static_cast<int8_t>(src[1]) + 128);
                d[2] = 128;
                d[3] = 255;
            }
            return true;
        }
        // One float a pixel (FourCC 114, D3DFMT_R32F: 43 files such as 3317433). Their values fill
        // a narrow band (0.94..0.98), so the file's own range is stretched over black to white.
        if (std::memcmp(data, "DDS ", 4) == 0 && (pf.flags & DDPF_FOURCC) && pf.four_cc == 114 &&
            h.width > 0 && h.height > 0) {
            const size_t count = static_cast<size_t>(h.width) * h.height;
            const size_t off = sizeof(uint32_t) + sizeof(DdsHeader);
            if (count > (size - off) / 4) return false;
            auto at = [&](size_t i) { float v; std::memcpy(&v, data + off + i * 4, 4); return v; };
            float lo = std::numeric_limits<float>::max(), hi = std::numeric_limits<float>::lowest();
            for (size_t i = 0; i < count; ++i)
                if (const float v = at(i); std::isfinite(v)) lo = std::min(lo, v), hi = std::max(hi, v);
            width = h.width;
            height = h.height;
            rgba.resize(count * 4);
            for (size_t i = 0; i < count; ++i) {
                const float v = at(i);
                const double k = std::isfinite(v) && hi > lo ? (double(v) - lo) / (double(hi) - lo) : 0.0;
                std::fill_n(&rgba[i * 4], 3, static_cast<uint8_t>(k * 255 + 0.5));
                rgba[i * 4 + 3] = 255;
            }
            return true;
        }
    }
    const std::optional<DdsInfo> info = parse_dds(data, size);
    if (!info) return false;
    if (info->dxgi_format == DXGI_FORMAT_R8_UNORM || info->dxgi_format == DXGI_FORMAT_B4G4R4A4_UNORM) {
        const bool grey = info->dxgi_format == DXGI_FORMAT_R8_UNORM;
        const size_t count = static_cast<size_t>(info->width) * info->height;
        if (count > (size - info->data_offset) / (grey ? 1 : 2)) return false;
        width = info->width;
        height = info->height;
        rgba.resize(count * 4);
        const uint8_t* s = data + info->data_offset;
        for (size_t i = 0; i < count; ++i) {
            uint8_t* d = &rgba[i * 4];
            if (grey) {
                d[0] = d[1] = d[2] = s[i];
                d[3] = 255;
            } else {
                d[0] = static_cast<uint8_t>((s[i * 2 + 1] & 15) * 17);
                d[1] = static_cast<uint8_t>((s[i * 2] >> 4) * 17);
                d[2] = static_cast<uint8_t>((s[i * 2] & 15) * 17);
                d[3] = static_cast<uint8_t>((s[i * 2 + 1] >> 4) * 17);
            }
        }
        return true;
    }
    bool bgra = false, opaque = false;
    switch (info->dxgi_format) {
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: bgra = true; break;
    case DXGI_FORMAT_B8G8R8X8_UNORM: bgra = opaque = true; break;
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: break;
    default: return false;
    }
    // parse_dds maps a legacy 32-bit layout to B8G8R8A8 / R8G8B8A8 by its colour
    // masks alone; an X8 layout (no alpha flag or no alpha mask) is opaque.
    DdsHeader header;
    std::memcpy(&header, data + sizeof(uint32_t), sizeof(header));
    if (header.pixel_format.four_cc != FOURCC_DX10 && !legacy_has_alpha(header.pixel_format)) opaque = true;

    const size_t count = static_cast<size_t>(info->width) * info->height;
    if (info->data_offset + count * 4 > size) return false;
    width = info->width;
    height = info->height;
    rgba.resize(count * 4);
    const uint8_t* src = data + info->data_offset;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* s = src + i * 4;
        uint8_t* d = &rgba[i * 4];
        d[0] = bgra ? s[2] : s[0];
        d[1] = s[1];
        d[2] = bgra ? s[0] : s[2];
        d[3] = opaque ? 255 : s[3];
    }
    return true;
}

// Mip-chain validation and the RGBA8 copy follow upstream castlemist 3f7674e
// (Ridwan Hidayatullah, MIT), on this file's pointer-and-size interface.
std::optional<DdsTexture2D> parse_texture_2d(const uint8_t* data, size_t size) {
    const std::optional<DdsInfo> info = parse_dds(data, size);
    if (!info || info->width > 16384 || info->height > 16384) return std::nullopt;

    DdsHeader header;
    std::memcpy(&header, data + sizeof(uint32_t), sizeof(header));
    // caps2 0x0020FE00: cube map faces and volume. depth > 1: a volume.
    if (header.size != sizeof(DdsHeader) || header.pixel_format.size != sizeof(DdsPixelFormat) ||
        (header.caps2 & 0x0020FE00u) || header.depth > 1)
        return std::nullopt;

    const bool dx10 = header.pixel_format.four_cc == FOURCC_DX10;
    if (dx10) {
        DdsHeaderDxt10 extra;
        std::memcpy(&extra, data + sizeof(uint32_t) + sizeof(DdsHeader), sizeof(extra));
        // misc_flag 0x4: TEXTURECUBE.
        if (extra.resource_dimension != D3D10_RESOURCE_DIMENSION_TEXTURE2D || extra.array_size != 1 ||
            (extra.misc_flag & 0x4u))
            return std::nullopt;
    }

    DdsTexture2D texture;
    texture.info = *info;
    if (!dx10) {
        texture.pixel_flags = header.pixel_format.flags;
        texture.alpha_mask = header.pixel_format.a_bit_mask;
    }
    const std::optional<BcFormat> bc = bc_format_from_dxgi(info->dxgi_format);
    texture.block_compressed = bc.has_value();
    switch (info->dxgi_format) {
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_BC1_UNORM_SRGB:
    case DXGI_FORMAT_BC2_UNORM_SRGB:
    case DXGI_FORMAT_BC3_UNORM_SRGB:
    case DXGI_FORMAT_BC7_UNORM_SRGB: texture.srgb = true; break;
    default: break;
    }
    if (!bc) {
        switch (info->dxgi_format) {
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8X8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: break;
        default: return std::nullopt;
        }
        texture.force_opaque = info->dxgi_format == DXGI_FORMAT_B8G8R8X8_UNORM;
        if (!dx10) {
            // parse_dds files any 32-bit mask set as B8G8R8A8; only true 8:8:8(:8) BGR / RGB is copied here.
            const DdsPixelFormat& pf = header.pixel_format;
            const bool bgra = pf.r_bit_mask == 0x00FF0000u && pf.b_bit_mask == 0x000000FFu;
            const bool rgba = pf.r_bit_mask == 0x000000FFu && pf.b_bit_mask == 0x00FF0000u;
            if (!(pf.flags & DDPF_RGB) || pf.rgb_bit_count != 32 || pf.g_bit_mask != 0x0000FF00u || (!bgra && !rgba))
                return std::nullopt;
            texture.force_opaque = !legacy_has_alpha(pf);
            if (!texture.force_opaque && pf.a_bit_mask != 0xFF000000u) return std::nullopt;
        }
    }

    uint32_t width = info->width, height = info->height;
    size_t offset = info->data_offset;
    const uint32_t count = std::max(1u, header.mip_map_count);
    for (uint32_t level = 0; level < count; ++level) {
        size_t pitch = bc ? size_t(blocks_across(width)) * bc->block_bytes : size_t(width) * 4;
        const size_t rows = bc ? blocks_across(height) : height;
        // DDSD_PITCH (0x8): the top level of an uncompressed file gives its own
        // row pitch, which may pad. Lower levels of a 32-bit layout are packed.
        if (!bc && level == 0 && (header.flags & 0x8u)) {
            if (header.pitch_or_linear_size < pitch || header.pitch_or_linear_size % 4 != 0) return std::nullopt;
            pitch = header.pitch_or_linear_size;
        }
        if (offset > size || pitch > (size - offset) / rows) return std::nullopt;
        texture.mips.push_back({width, height, offset, pitch});
        offset += pitch * rows;
        if (width == 1 && height == 1 && level + 1 < count) return std::nullopt;   // more levels than a chain has
        width = std::max(1u, width / 2);
        height = std::max(1u, height / 2);
    }
    texture.info.sys_mem_pitch = static_cast<uint32_t>(texture.mips.front().row_pitch);
    return texture;
}

std::vector<uint8_t> rgba8_mip(const uint8_t* data, size_t size, const DdsTexture2D& texture, size_t level) {
    if (texture.block_compressed || level >= texture.mips.size()) return {};
    const DdsMip& mip = texture.mips[level];
    if (mip.offset > size || mip.row_pitch * mip.height > size - mip.offset) return {};
    const bool rgba = texture.info.dxgi_format == DXGI_FORMAT_R8G8B8A8_UNORM ||
                      texture.info.dxgi_format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    std::vector<uint8_t> out(size_t(mip.width) * mip.height * 4);
    for (size_t y = 0; y < mip.height; ++y) {
        const uint8_t* src = data + mip.offset + y * mip.row_pitch;
        uint8_t* dst = out.data() + y * mip.width * 4;
        for (size_t x = 0; x < mip.width; ++x, src += 4, dst += 4) {
            dst[0] = src[rgba ? 0 : 2];
            dst[1] = src[1];
            dst[2] = src[rgba ? 2 : 0];
            dst[3] = texture.force_opaque ? 255 : src[3];
        }
    }
    return out;
}

std::optional<DdsCube> parse_cube(const uint8_t* data, size_t size) {
    const std::optional<DdsInfo> info = parse_dds(data, size);
    if (!info || info->width != info->height) return std::nullopt;
    DdsHeader header;
    std::memcpy(&header, data + sizeof(uint32_t), sizeof(header));
    bool cube = (header.caps2 & DDSCAPS2_ALL_FACES) == DDSCAPS2_ALL_FACES;
    if (header.pixel_format.four_cc == FOURCC_DX10) {
        DdsHeaderDxt10 extra;
        std::memcpy(&extra, data + sizeof(uint32_t) + sizeof(header), sizeof(extra));
        cube = (extra.misc_flag & D3D10_MISC_TEXTURECUBE) && extra.array_size <= 1;
    }
    if (!cube) return std::nullopt;

    const std::optional<BcFormat> bc = bc_format_from_dxgi(info->dxgi_format);
    const size_t texel = bc ? 0 : info->sys_mem_pitch / info->width;
    DdsCube out;
    out.dxgi_format = info->dxgi_format;
    out.size = info->width;
    out.mip_count = std::max(1u, header.mip_map_count);
    if (out.mip_count > 16 || (out.size >> (out.mip_count - 1)) == 0) return std::nullopt;
    size_t offset = info->data_offset;
    for (int face = 0; face < 6; ++face)
        for (uint32_t level = 0; level < out.mip_count; ++level) {
            const uint32_t edge = out.size >> level;
            const size_t pitch = bc ? size_t(blocks_across(edge)) * bc->block_bytes : size_t(edge) * texel;
            const size_t rows = bc ? blocks_across(edge) : edge;
            if (offset > size || pitch > (size - offset) / rows) return std::nullopt;
            out.levels.push_back({edge, edge, offset, pitch});
            offset += pitch * rows;
        }
    return out;
}

} // namespace castlemist::dds
