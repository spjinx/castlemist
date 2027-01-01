/// @file
/// @brief The pixels behind the shell's image viewer (castlemist/ui/shell_image.h).

#include "castlemist/ui/shell_image.h"

#include "detail/app_state.h"

#include <dxgiformat.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

#include "castlemist/extract/pimg_paged.h"
#include "castlemist/format/map_pictures.h"
#include "castlemist/ui/shell_map_pictures.h"
#include "castlemist/native/gw2_atex.hpp"

namespace castlemist::ui::shell {
namespace {

/// How image_decode() reads a DXGI format.
enum class Layout {
    None,
    Rgba,   ///< 4 bytes a pixel, red first
    Bgra,   ///< 4 bytes a pixel, blue first
    Bgrx,   ///< as Bgra, the fourth byte unused: opaque
    Block,  ///< BCn, through atex::decode_surface
};
struct Reading {
    Layout layout = Layout::None;
    int atex = 0;        ///< Block: the ATEX format enum that names the same blocks
    int block_bytes = 0;
};

Reading reading_of(uint32_t f) {
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return {Layout::Rgba, 0, 0};
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return {Layout::Bgra, 0, 0};
    case DXGI_FORMAT_B8G8R8X8_TYPELESS:
    case DXGI_FORMAT_B8G8R8X8_UNORM:
    case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB: return {Layout::Bgrx, 0, 0};
    // The ATEX enum of the same block layout (gw2_atex.hpp, decode_surface):
    // 22 DXT1, 24 DXT3, 26 DXT5, 27 one alpha plane, 31 BC5 (red first), 32 BC7.
    case DXGI_FORMAT_BC1_TYPELESS:
    case DXGI_FORMAT_BC1_UNORM:
    case DXGI_FORMAT_BC1_UNORM_SRGB: return {Layout::Block, 22, 8};
    case DXGI_FORMAT_BC2_TYPELESS:
    case DXGI_FORMAT_BC2_UNORM:
    case DXGI_FORMAT_BC2_UNORM_SRGB: return {Layout::Block, 24, 16};
    case DXGI_FORMAT_BC3_TYPELESS:
    case DXGI_FORMAT_BC3_UNORM:
    case DXGI_FORMAT_BC3_UNORM_SRGB: return {Layout::Block, 26, 16};
    case DXGI_FORMAT_BC4_TYPELESS:
    case DXGI_FORMAT_BC4_UNORM: return {Layout::Block, 27, 8};
    case DXGI_FORMAT_BC5_TYPELESS:
    case DXGI_FORMAT_BC5_UNORM: return {Layout::Block, 31, 16};
    case DXGI_FORMAT_BC7_TYPELESS:
    case DXGI_FORMAT_BC7_UNORM:
    case DXGI_FORMAT_BC7_UNORM_SRGB: return {Layout::Block, 32, 16};
    default: return {};
    }
}

/// The background choice, one number (image_background_pack).
const wchar_t kBackgroundPref[] = L"ShellImageBackground";

// The viewer's zoom ladder, ascending.
const float kLadder[] = {1.0f / 64, 1.0f / 48, 1.0f / 32, 1.0f / 24, 1.0f / 16, 1.0f / 12, 0.125f, 1.0f / 6,
                         0.25f,     1.0f / 3,  0.5f,      2.0f / 3,  1.0f,      1.5f,      2.0f,   3.0f,
                         4.0f,      6.0f,      8.0f,      12.0f,     16.0f,     24.0f,     32.0f,  48.0f,
                         64.0f};
constexpr int kLadderCount = static_cast<int>(sizeof kLadder / sizeof kLadder[0]);

} // namespace

// ------------------------------------------------------------------ pixels --

bool image_decodable(uint32_t dxgi_format) { return reading_of(dxgi_format).layout != Layout::None; }

bool image_decode(const ImageRaw& raw, ImagePixels& out, std::string& why) {
    out = {};
    const Reading rd = reading_of(raw.dxgi_format);
    if (rd.layout == Layout::None) {
        why = "this pixel format is not decoded here";
        return false;
    }
    if (raw.width <= 0 || raw.height <= 0 || static_cast<size_t>(raw.width) > (size_t{64} << 20) / static_cast<size_t>(raw.height)) {
        why = "the image has no valid size";
        return false;
    }
    const size_t w = static_cast<size_t>(raw.width), h = static_cast<size_t>(raw.height);
    auto px = std::make_shared<std::vector<uint8_t>>();
    if (rd.layout == Layout::Block) {
        // `pitch` is bytes per row of blocks (0: tight). The decoder reads tight rows,
        // so padded rows are packed first; a pitch below one row is refused.
        const size_t across = (w + 3) / 4, down = (h + 3) / 4;
        const size_t row = across * static_cast<size_t>(rd.block_bytes);
        const size_t pitch = raw.pitch == 0 ? row : raw.pitch;
        if (pitch < row) {
            why = "the image's row pitch is shorter than one row of blocks";
            return false;
        }
        if (raw.data.size() < pitch * (down - 1) + row) {
            why = "the image data is shorter than its size needs";
            return false;
        }
        std::vector<uint8_t> packed;
        const uint8_t* blocks = raw.data.data();
        size_t blocks_size = raw.data.size();
        if (pitch != row) {
            packed.resize(row * down);
            for (size_t y = 0; y < down; ++y) std::memcpy(packed.data() + y * row, raw.data.data() + y * pitch, row);
            blocks = packed.data();
            blocks_size = packed.size();
        }
        try {
            castlemist::atex::Image im =
                castlemist::atex::decode_surface(rd.atex, blocks, blocks_size, raw.width, raw.height);
            *px = std::move(im.rgba);
        } catch (const std::exception& e) {
            why = e.what();
            return false;
        }
        if (px->size() < w * h * 4) {
            why = "the image did not decode";
            return false;
        }
        // As the GPU samples them: BC4 is red alone (the decoder gave grey), BC5 red and
        // green (the decoder also rebuilt a normal's z into blue).
        if (rd.atex == 27 || rd.atex == 31) {
            uint8_t* const p = px->data();
            for (size_t i = 0, n = w * h; i < n; ++i) {
                if (rd.atex == 27) p[i * 4 + 1] = 0;
                p[i * 4 + 2] = 0;
                p[i * 4 + 3] = 255;
            }
        }
    } else {
        const size_t pitch = raw.pitch == 0 ? w * 4 : raw.pitch;
        if (pitch < w * 4) {
            why = "the image's row pitch is shorter than one row";
            return false;
        }
        if (raw.data.size() < pitch * (h - 1) + w * 4) {
            why = "the image data is shorter than its size needs";
            return false;
        }
        px->resize(w * h * 4);
        uint8_t* d = px->data();
        for (size_t y = 0; y < h; ++y) {
            const uint8_t* s = raw.data.data() + y * pitch;
            if (rd.layout == Layout::Rgba) {
                std::memcpy(d, s, w * 4);
                d += w * 4;
                continue;
            }
            for (size_t x = 0; x < w; ++x, s += 4, d += 4) {
                d[0] = s[2];
                d[1] = s[1];
                d[2] = s[0];
                d[3] = rd.layout == Layout::Bgrx ? 255 : s[3];
            }
        }
    }
    out.width = raw.width;
    out.height = raw.height;
    out.rgba = std::move(px);
    out.format = raw.format;
    out.water = raw.water;
    return true;
}

// ---------------------------------------------------------------- channels --

int image_turned_width(const ImagePixels& src, int quarter_turns) { return (quarter_turns & 1) ? src.height : src.width; }
int image_turned_height(const ImagePixels& src, int quarter_turns) { return (quarter_turns & 1) ? src.width : src.height; }

unsigned image_water_bits(bool water) { return !water ? 0u : map_game_water() ? kImageDepth | kImageGameWater : +kImageDepth; }

void image_apply_water(uint8_t* rgba, size_t pixels) {
    if (map_game_water()) return castlemist::format::paint_map_water(rgba, pixels);
    for (size_t i = 0; i < pixels; ++i) rgba[i * 4 + 3] = 255;
}

void image_compose(const ImagePixels& src, unsigned channels, int quarter_turns, uint8_t* out) {
    if (!src.valid() || !out) return;
    const int w = src.width, h = src.height;
    const int turns = ((quarter_turns % 4) + 4) % 4;
    const bool r = channels & kImageR, g = channels & kImageG, b = channels & kImageB, a = channels & kImageA;
    const int colours = int(r) + int(g) + int(b);
    // Which source byte feeds a grey pixel, or -1 for colour.
    const int grey = colours == 1 ? (r ? 0 : g ? 1 : 2) : (colours == 0 && a) ? 3 : -1;
    const bool keep_alpha = a && colours > 0 && !(channels & kImageDepth), paint = colours > 0 && (channels & kImageGameWater);
    const uint8_t mr = r ? 0xFF : 0, mg = g ? 0xFF : 0, mb = b ? 0xFF : 0;
    const int ow = (turns & 1) ? h : w;
    const uint8_t* s = src.rgba->data();
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x, s += 4) {
            // Clockwise: one turn sends (x, y) to (h - 1 - y, x).
            int ox = x, oy = y;
            if (turns == 1) {
                ox = h - 1 - y;
                oy = x;
            } else if (turns == 2) {
                ox = w - 1 - x;
                oy = h - 1 - y;
            } else if (turns == 3) {
                ox = y;
                oy = w - 1 - x;
            }
            uint8_t* d = out + (static_cast<size_t>(oy) * ow + ox) * 4;
            uint8_t from[4] = {s[0], s[1], s[2], s[3]};
            if (paint) castlemist::format::paint_map_water(from);
            if (grey >= 0) {
                d[0] = d[1] = d[2] = from[grey];
            } else {
                d[0] = from[0] & mr;
                d[1] = from[1] & mg;
                d[2] = from[2] & mb;
            }
            d[3] = keep_alpha ? s[3] : 255;
        }
    }
}

bool image_has_alpha(const ImagePixels& src) {
    if (!src.valid()) return false;
    // Indexed from the base: stepping a pointer past the last pixel would form an
    // address beyond one-past-the-end.
    const uint8_t* const p = src.rgba->data();
    for (size_t i = 0, n = static_cast<size_t>(src.width) * src.height; i < n; ++i)
        if (p[i * 4 + 3] != 255) return true;
    return false;
}

// -------------------------------------------------------------------- view --

float image_zoom_min() { return kLadder[0]; }
float image_zoom_max() { return kLadder[kLadderCount - 1]; }

float image_zoom_step(float zoom, int direction) {
    if (!(zoom > 0.0f) || direction == 0) return std::clamp(zoom > 0.0f ? zoom : 1.0f, image_zoom_min(), image_zoom_max());
    // A rung counts as "the current one" within half a percent.
    if (direction > 0) {
        for (int i = 0; i < kLadderCount; ++i)
            if (kLadder[i] > zoom * 1.005f) return kLadder[i];
        return image_zoom_max();
    }
    for (int i = kLadderCount - 1; i >= 0; --i)
        if (kLadder[i] < zoom * 0.995f) return kLadder[i];
    return image_zoom_min();
}

float image_fit_zoom(int width, int height, float view_w, float view_h) {
    if (width <= 0 || height <= 0 || !(view_w > 0.0f) || !(view_h > 0.0f)) return 1.0f;
    const float z = std::min(view_w / static_cast<float>(width), view_h / static_cast<float>(height));
    if (z >= 1.0f) return std::min(8.0f, std::floor(z));
    return std::max(z, image_zoom_min() / 16.0f);
}

std::string image_label(int width, int height, const std::string& format) {
    std::string s = std::to_string(width) + " \xC3\x97 " + std::to_string(height);
    if (!format.empty()) s += " \xC2\xB7 " + format;
    return s;
}

uint32_t image_background_pack(const ImageBackground& b) {
    return static_cast<uint32_t>(b.kind) << 24 | (b.rgb & 0xFFFFFFu);
}

ImageBackground image_background_unpack(std::optional<uint32_t> saved) {
    if (!saved || (*saved >> 24) > 3) return {};
    return {static_cast<int>(*saved >> 24), *saved & 0xFFFFFFu};
}

ImageBackground image_background_load() { return image_background_unpack(read_ui_pref_dword(kBackgroundPref)); }
void image_background_save(const ImageBackground& b) { write_ui_pref_dword(kBackgroundPref, image_background_pack(b)); }

std::vector<uint8_t> image_checker_tile(int cell, bool dark) {
    cell = std::clamp(cell, 1, 64);
    const int n = cell * 2;
    const uint8_t a = dark ? 0x2B : 0xFF, b = dark ? 0x21 : 0xD9;
    std::vector<uint8_t> px(static_cast<size_t>(n) * n * 4);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const uint8_t v = ((x / cell) ^ (y / cell)) & 1 ? b : a;
            uint8_t* d = &px[(static_cast<size_t>(y) * n + x) * 4];
            d[0] = v;
            d[1] = v;
            d[2] = static_cast<uint8_t>(dark ? v + 4 : v);
            d[3] = 255;
        }
    return px;
}

// ------------------------------------------------------------------ bridge --

bool image_entry_decodable() {
    if (!g_app || !g_app->has_loaded_entry) return false;
    const ExtractedEntry& e = g_app->current_entry();
    return e.kind == PreviewKind::Image && e.is_image && !e.preview_pixels.empty() && e.preview_width > 0 &&
           e.preview_height > 0 && image_decodable(e.preview_dxgi_format);
}

ImageEntry image_entry() {
    ImageEntry out;
    if (!g_app || !g_app->has_loaded_entry) return out;
    const ExtractedEntry& e = g_app->current_entry();
    out.is_image = e.kind == PreviewKind::Image;
    out.atlas = e.is_pimg_atlas;
    out.base = g_app->current_mft_index + 1;
    out.decodable = image_entry_decodable();
    // A paged map is drawn from its pages: its composed preview is not copied.
    if (e.pimg_paged && e.pimg_paged->paged()) {
        out.paged = e.pimg_paged;
        out.dat_path = g_app->data_gw2.file_info.file_path;
        return out;
    }
    if (!out.decodable) return out;
    out.raw.dxgi_format = e.preview_dxgi_format;
    out.raw.width = static_cast<int>(e.preview_width);
    out.raw.height = static_cast<int>(e.preview_height);
    out.raw.pitch = e.preview_pitch;
    out.raw.water = e.map_water;   // the viewer paints the stored pixels itself
    out.raw.data = e.map_water ? e.stored_pixels : e.preview_pixels;
    // "WebP (lossy)  [libwebp 1.6.0]": the decoder's name is in the inspector; the
    // corner keeps the format.
    out.raw.format = e.preview_format_label.substr(0, e.preview_format_label.find("  ["));
    return out;
}

} // namespace castlemist::ui::shell
