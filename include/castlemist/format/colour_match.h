#ifndef CASTLEMIST_FORMAT_COLOUR_MATCH_H
#define CASTLEMIST_FORMAT_COLOUR_MATCH_H
/// @file colour_match.h
/// @brief How far two colours are apart to the eye, and the few main colours of a picture.
///
/// CIE L*a*b* (D65) and the CIEDE2000 difference: about 1 is the smallest step a person sees, 100 is black to white.
/// Plain functions, the same result on every machine.

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::colour {

/// sRGB, 0..255 per channel.
using Rgb8 = std::array<uint8_t, 3>;

/// Lightness 0..100, a: green to red, b: blue to yellow.
struct Lab {
    double l = 0, a = 0, b = 0;
};
Lab to_lab(Rgb8 rgb);
/// The nearest colour a screen can show: what it cannot is brought in by taking away chroma, so lightness and hue stay.
Rgb8 to_rgb(const Lab& lab);

/// CIEDE2000, with all weights 1.
double difference(const Lab& x, const Lab& y);

/// "#A0522D", "a0522d" or "#abc", spaces around it allowed; nullopt for anything else.
std::optional<Rgb8> parse_hex(std::string_view text);
std::string to_hex(Rgb8 rgb);   ///< "#A0522D"

struct MainColour {
    Rgb8 rgb{};
    float share = 0;   ///< of the picture, 0..1
};
/// The main colours of @p w x @p h RGBA8 pixels, the one that counts most first, at most @p most. See-through pixels
/// do not count. A strong colour counts for more than its area: the eye goes there. Two that look alike are one.
std::vector<MainColour> main_colours(const uint8_t* rgba, int w, int h, size_t most);

} // namespace castlemist::colour

#endif // CASTLEMIST_FORMAT_COLOUR_MATCH_H
