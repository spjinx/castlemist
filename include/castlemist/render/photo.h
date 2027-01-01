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

#include "castlemist/extract/clip_shapes.h"
#include "castlemist/extract/foot_pose.h"
#include "castlemist/extract/model_types.h"

namespace castlemist::render {
namespace soft {
struct Scene;
}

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

/// What the user has set on the model a view shows, beside the ModelPreview itself: with it a
/// second view that has the same model shows it alike. Not in it: the camera, the mode, the clip,
/// moving cloth, and what is drawn to inspect the model (skeleton, colour by, levels side by side).
struct ModelLook {
    struct Part {   ///< one a submesh, as submesh_count() counts them
        int lod = 0;
        bool reduced = false;            ///< half-size textures
        bool picked = false, shown = true;   ///< the user's own choice, over the clip's
        bool operator==(const Part&) const = default;
    };
    std::vector<Part> parts;
    int lod_level = 0;
    float alpha_cutoff = -1;
    float position[3] = {0, 0, 0}, rotation[3] = {0, 0, 0}, scale[3] = {1, 1, 1};
    bool effects = true;
    bool at_camera = false;   ///< set_look_at_camera (render/aim_view.h)
    castlemist::extract::SlopedGround ground;             ///< set_ground (render/ground_view.h)
    std::vector<castlemist::extract::HeldShape> shapes;   ///< hold_shape
    bool operator==(const ModelLook&) const = default;
};
ModelLook model_look();
/// For the same model only: the parts of another one are left alone.
void set_model_look(const ModelLook& look);

/// The light a view has beside its headlight: the game's studio light and how it is turned.
struct StudioLight {
    bool rig = true, prepass = true;   ///< set_preview_rig, set_lightprepass
    float turn = 0, height = 0;        ///< set_rig_turn
    float sun = 1;                     ///< set_sun_scale
    bool operator==(const StudioLight&) const = default;
};
StudioLight studio_light();
void set_studio_light(const StudioLight& light);

/// Which upload the model on show is, and how often it was changed since: its materials
/// (refresh_model_materials, set_game_material_constants), its clips and its vertices.
struct ModelEdits {
    uint64_t upload = 0;
    uint32_t materials = 0, clips = 0, vertices = 0;
    bool operator==(const ModelEdits&) const = default;
};
ModelEdits model_edits();
/// The model's vertices as they are now (update_vertices), at rest and without what a clip or
/// hold_shape() adds, all meshes in order.
std::vector<GVertex> model_vertices();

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

/// The same picture with parts of its light off (soft light, render/soft_light.h), as sums of
/// frames like PhotoSums. All over black but `behind`.
struct PhotoLayers {
    int width = 0, height = 0;
    int frames = 0;
    bool clear = false;
    std::vector<uint16_t> dark;     ///< no light: what shines by itself
    std::vector<uint16_t> behind;   ///< no light, over the backdrop; with a clear background over white
    std::vector<uint16_t> sky;      ///< only the light from all around
    std::vector<uint16_t> even;     ///< that light, but strong, for a photo that has hardly any. Empty: `sky` does
    std::vector<uint16_t> back;     ///< `sky` with the light on the rim. Empty: there is none
    std::vector<uint16_t> full;     ///< all of the light
};

/// The picture @p sums hold. Pure, and slow for a big one: made for a worker thread.
///
/// With a clear background a pixel's alpha is what the two backgrounds tell apart: what
/// covers half of the background lets half of the white through. Light that is only added
/// (a glow) hides nothing, and a PNG cannot say "add this": it gets just enough alpha to
/// carry its colour, so it is right over black and never leaves a dark rim over white.
PhotoPixels resolve_photo(const PhotoSums& sums);

/// Shows @p picture in the view in place of what it draws, over its backdrop, until it is null.
/// It is stretched to the view. A picture that is taken meanwhile is of the model all the same.
void set_still(const PhotoPixels* picture);
bool has_still();
/// Another number when anything a picture shows has changed: the model, its pose, its look, the
/// camera, the lights, the backdrop, the view's size. Not the time of what moves by itself.
uint64_t picture_key();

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
    /// The same picture with parts of its light off, for soft light (render/soft_light.h).
    struct Layered {
        std::shared_ptr<const ModelPreview> model;   ///< the one the view shows
        int width = 0, height = 0;    ///< of the picture that is meant, when this one only previews it; 0: this one's
        bool floor = false;           ///< its scene has a floor for shadows
        float time = -1;              ///< time() of another shot, for the same moment; less than 0: now
    };
    static std::unique_ptr<PhotoShot> begin_layers(int width, int height, bool clear, int samples, const Layered& what,
                                                   std::string& error);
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
    PhotoLayers take_layers() { return std::move(layers_); }
    /// What the layers are of; from the first frame on. Null: nothing soft light can light.
    std::shared_ptr<const soft::Scene> scene() const { return scene_; }
    float time() const;       ///< the moment it shows, for Layered::time

private:
    PhotoShot();
    static std::unique_ptr<PhotoShot> start(int width, int height, int samples, std::string& error);
    int frames() const;
    struct Impl;
    std::unique_ptr<Impl> impl_;
    PhotoSums sums_;
    PhotoLayers layers_;
    std::shared_ptr<const soft::Scene> scene_;
    std::string error_;
};

} // namespace castlemist::render
