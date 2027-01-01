/// @file
/// @brief The pixels a window draws a picture on: castlemist/ui/picture_side.h at the window's scale.
///
/// How large in points stands once, in the window's .slint (its `Drawn` global).
#pragma once

#include "castlemist/ui/picture_side.h"

#include <slint.h>

#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace castlemist::shell {

/// @p ui: a Slint window's handle.
template <class Handle> int drawn_side(const Handle& ui, float points) {
    return castlemist::ui::picture_side(points, ui->window().scale_factor());
}

/// A picture that is kept at one size, made to fit a box of @p box_w x @p box_h points of the window; never larger.
template <class Handle>
slint::Image fitted_image(const Handle& ui, float box_w, float box_h, int w, int h, std::vector<uint8_t> px) {
    if (w <= 0 || h <= 0 || px.size() < static_cast<size_t>(w) * static_cast<size_t>(h) * 4) return {};
    const auto fits = castlemist::ui::fit_picture(w, h, std::move(px), drawn_side(ui, box_w), drawn_side(ui, box_h));
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(fits.w), static_cast<uint32_t>(fits.h));
    std::memcpy(buf.begin(), fits.px.data(), static_cast<size_t>(fits.w) * static_cast<size_t>(fits.h) * 4);
    return slint::Image(buf);
}

/// The same for a box that is filled whole (`image-fit: cover`).
template <class Handle>
slint::Image covering_image(const Handle& ui, float box_w, float box_h, int w, int h, std::vector<uint8_t> px) {
    const bool wide = static_cast<float>(w) * box_h > static_cast<float>(h) * box_w;   // than the box: its sides stand over
    constexpr float kAny = 10000;
    return fitted_image(ui, wide ? kAny : box_w, wide ? box_h : kAny, w, h, std::move(px));
}

} // namespace castlemist::shell
