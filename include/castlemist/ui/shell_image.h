/// @file
/// @brief The pixels behind the shell's image viewer (src/shell/ui/image_view.slint):
///        what an image is to it, how the channel buttons and the quarter turns
///        change what is drawn, the zoom ladder, and the entry on show as an image.
/// @ingroup ui
///
/// No Slint and no window here, so all of it is tested headless
/// (tests/test_ui_shell_image.cpp). The viewer's own half is src/shell/image_view.h
/// (ImageHub), which runs image_decode() and image_compose() on a worker and hands
/// the result to Slint.
///
/// Any image goes the same way, wherever it comes from: fill an ImagePixels (RGBA8,
/// top row first) or an ImageRaw (the payload a decoder left in another format) and
/// give it to ImageHub. Nothing here knows about the archive.

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace castlemist::extract {
struct PagedImage;  // castlemist/extract/pimg_paged.h
}

namespace castlemist::ui::shell {

// ------------------------------------------------------------------ pixels --

/// An image as the viewer takes it: RGBA8, not premultiplied, top row first.
struct ImagePixels {
    int width = 0;
    int height = 0;
    std::shared_ptr<const std::vector<uint8_t>> rgba;  ///< width * height * 4 bytes
    std::string format;  ///< "DXT5", "JPEG", "DDS BC7": shown beside the size
    bool water = false;  ///< the alpha is the depth of water (ImageRaw::water)
    bool valid() const {
        return width > 0 && height > 0 && rgba && rgba->size() >= static_cast<size_t>(width) * height * 4;
    }
};

/// A decoder's payload that is not RGBA8 yet: the top mip of a block-compressed or
/// uncompressed surface, named by its DXGI format (ExtractedEntry::preview_*).
struct ImageRaw {
    uint32_t dxgi_format = 0;
    int width = 0;
    int height = 0;
    uint32_t pitch = 0;          ///< bytes per row (per row of blocks for BCn); 0: tight
    std::vector<uint8_t> data;
    std::string format;          ///< the label, as ImagePixels::format
    bool water = false;          ///< a world map picture as stored: its alpha is the depth of water (format/map_pictures.h)
};

/// Whether image_decode() reads @p dxgi_format: RGBA8 and BGRA8 (and their sRGB and
/// X8 forms), BC1, BC2, BC3, BC4, BC5 and BC7. Not BC6H (HDR) nor the 16-bit
/// layouts: those stay with the classic Direct3D view, which samples them on the GPU.
bool image_decodable(uint32_t dxgi_format);
/// @p raw as RGBA8. BC4 comes out as the GPU samples it (red only), BC5 as red and
/// green with blue 0: the stored channels, nothing reconstructed. False, with
/// @p why, for a format image_decodable() refuses or a payload too short for its size.
bool image_decode(const ImageRaw& raw, ImagePixels& out, std::string& why);

// ---------------------------------------------------------------- channels --

/// The channel buttons, as bits. Red, green and blue pick the colour channels drawn;
/// alpha says whether the image's alpha makes it transparent.
enum ImageChannel : unsigned {
    kImageR = 1,
    kImageG = 2,
    kImageB = 4,
    kImageA = 8,
    kImageAll = 15,
    /// Not buttons, but what the image is: its alpha is the depth of water, never see-through...
    kImageDepth = 16,
    /// ...and the water is painted over the ground as the game does it.
    kImageGameWater = 32,
};
/// The two bits above for an image whose alpha is water, or 0.
unsigned image_water_bits(bool water);
/// Pixels of such an image as they are saved: painted, or solid in their stored colours
/// (map_game_water()).
void image_apply_water(uint8_t* rgba, size_t pixels);

/// What the viewer draws of @p src for the channel buttons @p channels, turned
/// @p quarter_turns times clockwise (any integer; taken modulo 4):
///   - a colour channel that is off is drawn as 0;
///   - exactly one colour channel on: it is drawn as grey (the usual way to read a
///     mask packed into one channel);
///   - no colour channel on, alpha on: alpha as grey, opaque;
///   - alpha on (with colour): the image keeps its alpha, so the background shows
///     through; alpha off: opaque;
///   - nothing on: black;
///   - with kImageDepth the image is always solid. With kImageGameWater too, the colour
///     channels are those of the painted picture; alpha alone is still the stored depth.
/// @p out receives image_turned_width() x image_turned_height() RGBA8 pixels.
void image_compose(const ImagePixels& src, unsigned channels, int quarter_turns, uint8_t* out);
int image_turned_width(const ImagePixels& src, int quarter_turns);
int image_turned_height(const ImagePixels& src, int quarter_turns);

/// True when @p src has a pixel that is not opaque (looked for once per image: an
/// opaque image draws the same with alpha on or off, and the viewer says so).
bool image_has_alpha(const ImagePixels& src);

// -------------------------------------------------------------------- view --

/// The next zoom factor from @p zoom on the viewer's ladder (..., 0.25, 0.33, 0.5,
/// 0.67, 1, 1.5, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64): up for @p direction > 0,
/// down below 0. A zoom between two rungs goes to the nearer rung in that direction.
/// Stays within [image_zoom_min(), image_zoom_max()].
float image_zoom_step(float zoom, int direction);
float image_zoom_min();
float image_zoom_max();
/// The zoom at which a @p width x @p height image fits a view of @p view_w x
/// @p view_h (same unit): the largest whole multiple up to 8 when it fits enlarged,
/// so a small icon is drawn with whole pixels, else the exact fraction. 1 for an
/// empty image or view.
float image_fit_zoom(int width, int height, float view_w, float view_h);

/// "76 × 69 · JPEG" (the format left out when empty).
std::string image_label(int width, int height, const std::string& format);

/// The tile behind a transparent image: @p cell x @p cell squares in two greys, 2 x 2
/// of them, RGBA8 (so 2 * cell pixels square). Dark greys for the dark theme.
std::vector<uint8_t> image_checker_tile(int cell, bool dark);

/// What the viewer shows behind an image. Only the view: exports never have it.
struct ImageBackground {
    int kind = 0;               ///< 0 checker, 1 black, 2 white, 3 `rgb`
    uint32_t rgb = 0x808080;    ///< the user's colour, 0xRRGGBB; kept under any kind
    bool operator==(const ImageBackground&) const = default;
};
/// As the one saved number (the kind in the top byte), and back. A missing number, or
/// one with no such kind, gives the default.
uint32_t image_background_pack(const ImageBackground& background);
ImageBackground image_background_unpack(std::optional<uint32_t> saved);
/// The choice kept between runs, with the shell's other preferences (ui_prefs.cpp).
ImageBackground image_background_load();
void image_background_save(const ImageBackground& background);

// ------------------------------------------------------------------ bridge --

/// The image entry on show in the classic pane.
struct ImageEntry {
    bool is_image = false;    ///< the entry on show previews as an image
    bool decodable = false;   ///< image_decodable() says yes: the shell's viewer shows it
    bool atlas = false;       ///< a composed PIMG atlas (the "Full atlas" switch applies)
    uint32_t base = 0;
    ImageRaw raw;             ///< a copy of the preview payload (empty unless decodable, and for a paged map)
    /// A map too large for one picture (shell_paged.h): its pages, and the archive
    /// they are read from. Null for every other image.
    std::shared_ptr<const castlemist::extract::PagedImage> paged;
    std::string dat_path;
};
/// UI thread. Copies the pixels, so ask once per applied entry.
ImageEntry image_entry();
/// The cheap half: whether the entry on show is an image the shell's viewer takes.
bool image_entry_decodable();

} // namespace castlemist::ui::shell
