/// @file
/// @brief Photo mode's part of the model renderer: a backdrop behind the model, a camera
///        that also moves sideways, and a picture of the view larger than its window.
/// @ingroup render
///
/// All of it acts on the current view (model_view.h) and rests in that view's state. The
/// defaults are what a view shows without it, so only a view that asks looks different.

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace castlemist::render {

/// What stands behind the model. The default is the views' own dark grey.
struct Backdrop {
    enum class Kind {
        Flat,       ///< `top` everywhere
        Gradient,   ///< `top` runs softly into `bottom`
        Checker,    ///< a grey checkerboard: how a view shows "nothing here"
    };
    Kind kind = Kind::Flat;
    float top[3] = {0.10f, 0.11f, 0.13f};
    float bottom[3] = {0.10f, 0.11f, 0.13f};
    bool operator==(const Backdrop&) const = default;
};
void set_backdrop(const Backdrop& backdrop);
Backdrop backdrop();

/// Moves the point the camera looks at, by parts of the frame's height at that point: the
/// model goes @p right and @p up. orbit_in_focus() turns the model about that point instead
/// of about its middle, so a face stays in the frame. reset_focus() looks at the middle again.
void move_view(float right, float up);
void orbit_in_focus(float yaw, float pitch);
void reset_focus();
/// The camera stands where home_view() put it: nobody turned, zoomed or moved it since.
bool at_home_view();

/// A finished picture, 8 bits a channel, top row first. With a clear background the colour is
/// not multiplied by the alpha, which is how a PNG stores it.
struct PhotoPixels {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
};

/// The frames of one picture added up (PhotoShot): RGB sums over black, and with a clear
/// background over white too.
struct PhotoSums {
    int width = 0, height = 0;
    int frames = 0;   ///< added into each of the two
    bool clear = false;
    std::vector<uint16_t> black, white;
};

/// The picture @p sums hold. Pure, and slow for a big one: made for a worker thread.
///
/// With a clear background a pixel's alpha is what the two backgrounds tell apart: what
/// covers half of the background lets half of the white through. Light that is only added
/// (a glow) hides nothing, and a PNG cannot say "add this": it gets just enough alpha to
/// carry its colour, so it is right over black and never leaves a dark rim over white.
PhotoPixels resolve_photo(const PhotoSums& sums);

/// Takes a picture of the current view at any size, a frame at a time so the window goes on
/// answering. Each frame is the view's own frame, shifted by a part of a pixel; their mean
/// has smooth edges. Time stands still from begin() on: the clip, the effects and scrolling
/// materials are as they were. The view's window, size and settings are not touched.
class PhotoShot {
public:
    static constexpr int kMaxSide = 3840;
    /// Null, with the reason in @p error, when the size is out of range or the graphics card
    /// has no room for it. @p samples: frames for each background.
    static std::unique_ptr<PhotoShot> begin(int width, int height, bool clear, int samples, std::string& error);
    ~PhotoShot();
    PhotoShot(const PhotoShot&) = delete;
    PhotoShot& operator=(const PhotoShot&) = delete;

    /// Draws the next frame (the same view must be current). False when that failed: error().
    bool step();
    bool done() const;
    float progress() const;   ///< 0..1
    const std::string& error() const { return error_; }
    /// The frames, once done().
    PhotoSums take() { return std::move(sums_); }

private:
    PhotoShot();
    struct Impl;
    std::unique_ptr<Impl> impl_;
    PhotoSums sums_;
    std::string error_;
};

} // namespace castlemist::render
