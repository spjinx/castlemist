/// @file
/// @brief How large a list reads its pictures: as many pixels as they are drawn on.
///
/// Slint's software renderer leaves out lines when it makes a picture smaller, so one that is read larger than
/// it is drawn looks grainy.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "castlemist/ripper/atlas.h"

namespace castlemist::ui {

/// The pixels under @p points of a window on a screen of @p scale (1.5 is 150 %).
inline int picture_side(float points, float scale) { return std::max(1, static_cast<int>(std::lround(points * scale))); }

/// One key for a cache that keeps a file's picture at several sizes.
constexpr uint64_t sized_key(uint32_t file, int side) { return static_cast<uint64_t>(static_cast<uint32_t>(side)) << 32 | file; }
constexpr uint32_t file_of_key(uint64_t key) { return static_cast<uint32_t>(key); }
constexpr int side_of_key(uint64_t key) { return static_cast<int>(key >> 32); }

/// A picture (4 bytes a pixel) made to fit a box of @p box_w x @p box_h pixels; one that fits stays as it is. For those that
/// are drawn once and shown at several sizes.
ripper::ImageRgba fit_picture(int w, int h, std::vector<uint8_t> px, int box_w, int box_h);

} // namespace castlemist::ui
