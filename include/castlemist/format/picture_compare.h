/// @file
/// @brief Two pictures of one place against each other: the difference, the mean colour of a box, how
///        far one lies beside the other, both side by side. Pure; nothing here knows where they are from.
/// @ingroup format
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace castlemist::img {

/// @brief Whether @p file is a whole JPEG, PNG or BMP: its end is there. False for a file that is still being
///        written, and for other formats.
bool picture_finished(std::span<const uint8_t> file);

/// @brief RGBA pixels that belong to someone else.
struct PictureView {
    int width = 0, height = 0;
    const uint8_t* rgba = nullptr;
};

/// @brief How far the two are apart at each pixel, times @p boost: black where they are the same. Both of
///        one size. RGBA.
std::vector<uint8_t> difference_picture(const PictureView& a, const PictureView& b, int boost);

/// @brief A box of a picture on average.
struct BoxColour {
    double r = 0, g = 0, b = 0;   ///< the stored numbers, 0 to 255
    double light = 0;             ///< the light they stand for: 0 black, 1 white
    double brightness = 0;        ///< as the eye sees it, 0 to 100 (CIE L* of the light)
    int64_t pixels = 0;
};
/// @brief The box from (@p x0, @p y0) to (@p x1, @p y1), in parts of the picture (0 to 1), any corner first.
BoxColour box_colour(const PictureView& p, double x0, double y0, double x1, double y1);

/// @brief Where the things of the second picture lie, against the first.
struct LineUp {
    bool known = false;    ///< enough of the two agrees to say
    double right = 0, down = 0;   ///< pixels, in the middle of the picture
    double bigger = 0;     ///< percent
    double turned = 0;     ///< degrees, clockwise
    double worst = 0;      ///< pixels: the largest shift in a corner by the four numbers above
    int used = 0, of = 0;  ///< the parts of the picture that agree with them, of all
};
/// @brief Compares the edges in the two pictures, part by part, and takes the shift, size and turn most parts
///        agree on. Colours and brightness may differ. A second or so for a large picture: call it on a worker.
LineUp line_up(const PictureView& a, const PictureView& b);

/// @brief Both in one picture, @p gap black pixels between them. RGB, three bytes each.
std::vector<uint8_t> side_by_side(const PictureView& a, const PictureView& b, int gap);

} // namespace castlemist::img
