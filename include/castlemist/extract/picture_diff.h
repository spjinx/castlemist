/// @file
/// @brief How far two textures are from each other, pixel by pixel.
/// @ingroup extract
///
/// Pictures of two sizes are compared at the smaller one's size. Pure; tested in
/// tests/test_extract_compare_files.cpp.

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace castlemist::extract {

/// A decoded texture.
struct ComparePicture {
    int width = 0, height = 0, mips = 0;
    std::string format;   ///< "DXT5"
    std::shared_ptr<const std::vector<uint8_t>> rgba;   ///< width * height * 4
};

struct PictureDiff {
    int width = 0, height = 0;   ///< the size both were compared at
    bool resized = false;        ///< one of them was made smaller for it
    std::shared_ptr<const std::vector<uint8_t>> left, right;   ///< at that size
    uint64_t pixels = 0, differ = 0;   ///< of them: not the very same
    double mean = 0;             ///< average difference of red, green, blue and alpha, 0 to 255
    int most = 0;                ///< the largest
    bool same_colours = false, same_alpha = false;
};
/// Empty (width 0) when one of them has no pixels.
PictureDiff compare_pictures(const ComparePicture& left, const ComparePicture& right);

/// "Same picture, other format".
std::string picture_words(const ComparePicture& left, const ComparePicture& right, const PictureDiff& d);

/// @p rgba made smaller: each new pixel is the average of those it covers.
std::vector<uint8_t> shrink(const std::vector<uint8_t>& rgba, int width, int height, int to_width, int to_height);

} // namespace castlemist::extract
