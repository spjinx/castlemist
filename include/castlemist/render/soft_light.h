/// @file
/// @brief Soft, real light for photo mode: light that bounces, soft shadows, dark corners.
/// @ingroup render
///
/// The picture itself is still the renderer's own (render/photo.h): its materials, textures and
/// dyes, drawn a few times with some of its lights off (Layers). Here only the LIGHT is worked
/// out, on the processor, by following rays through the posed model: how much of the sky, of the
/// key light and of the back light reaches each point, and what the model throws back onto itself.
/// compose() puts the two together. So where nothing is in the way a pixel is exactly the normal
/// photo's, and only shadows, corners and bounced light differ.
///
/// The idea of a processor path tracer that starts from the finished picture is from upstream
/// castlemist (Ridwan Hidayatullah, MIT, 334a7d7: src/render/path_trace.cpp), and so is taking a
/// surface's look from the picture where the camera sees it. What is done here in another way:
/// the light replaces the photo's own instead of being laid over it, the lights are the photo's,
/// the model is posed, cut-out and see-through surfaces are honoured, and the noise is filtered.
///
/// Nothing here but capture_scene() and can_light() needs a graphics device. compose() may run
/// beside add() on another thread; maps() may not.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stop_token>
#include <vector>

#include "castlemist/render/photo.h"

namespace castlemist::render::soft {

struct V3 {
    float x = 0, y = 0, z = 0;
};

/// RGBA8, not copied: Scene::keep keeps it alive.
struct Texture {
    int width = 0, height = 0;
    const uint8_t* rgba = nullptr;
};

struct Material {
    enum class Kind : uint8_t {
        Solid,
        Cutout,       ///< there or not, by the texture's alpha
        SeeThrough,   ///< lets through what its alpha does not cover
        Added,        ///< only adds light: hides nothing, and has no shadow
    };
    Kind kind = Kind::Solid;
    Texture texture;                ///< none: grey
    float tint[4] = {1, 1, 1, 1};
    float cutoff = 0.25f;
    bool glow = false;              ///< the texture's bright parts shine
    bool unlit = false;             ///< its colour is light, all of it
    bool green = false;             ///< the texture is a shape in its green; the colour is the tint
};

/// A posed mesh. A picture may hold any number of models: each mesh has its own place.
struct Mesh {
    std::vector<V3> at, normal;
    std::vector<float> uv;              ///< two a vertex, of the set the material's texture is on
    std::vector<uint32_t> indices;
    uint32_t material = 0;              ///< into Scene::materials
    std::array<float, 16> place = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};   ///< to the scene, row vectors
};

/// A round light far away: `radius` is half the angle it fills.
struct Lamp {
    V3 toward;
    float colour[3] = {1, 1, 1};
    float radius = 0.2f;
    float hard = 1, wrap = 0;   ///< how much of it falls off by N.L, and how much goes round the model
};

struct Camera {
    V3 eye, right{1, 0, 0}, up{0, 1, 0}, ahead{0, 0, 1};
    float scale[2] = {1, 1};   ///< the frame's half width and height at distance 1
    float shift[2] = {0, 0};   ///< where the middle ray lies in the frame, -1..1
    float near_plane = 0;
};

struct Scene {
    std::vector<Material> materials;
    std::vector<Mesh> meshes;
    /// What falls on a surface that faces n: dot(n, xyz) + w, one row a colour. The sky that gives
    /// this is w + 1.5 dot(direction, xyz).
    float sky[3][4] = {};
    float even[3][4] = {};          ///< the same for Layers::even
    std::vector<Lamp> key;          ///< the light with shadows
    std::vector<Lamp> back;         ///< the light on the rim
    Camera camera;
    bool floor = false;             ///< a floor that is not seen but takes the model's shadow
    V3 floor_at, floor_up{0, 1, 0};
    bool tonemapped = false;        ///< the picture was drawn with our own shading's tone curve
    std::shared_ptr<const void> keep;   ///< what the textures live in
};

/// The light worked out so far, without its noise.
struct Maps {
    int width = 0, height = 0, passes = 0;
    float gain = 1;   ///< balance()
    /// A pixel: how much of the light from all around arrives (RGB, 1: as in the normal photo), the
    /// light the model throws back on itself (RGB, in parts of Scene::even), how much of the key
    /// light arrives, of the back light, and of the light on the floor.
    static constexpr int kChannels = 9;
    std::vector<float> light;
    /// A pixel: the normal, the distance (0: no model there), and how much of it is floor.
    static constexpr int kGuide = 5;
    std::vector<float> guide;
};

class SoftLight {
public:
    struct Setup {
        int width = 0, height = 0;   ///< of the light, not of the picture
        int threads = 0;             ///< 0: soft_light_threads()
        int bounces = 4;
        uint32_t seed = 1;
    };
    /// Builds the tree over the scene's triangles. @p seen (may be null): the picture's layers,
    /// from the same camera; what glows in them lights the rest. Null when stopped, or when there
    /// is nothing to light.
    static std::shared_ptr<SoftLight> make(std::shared_ptr<const Scene> scene, const PhotoLayers* seen, const Setup& setup,
                                           std::stop_token stop = {});
    ~SoftLight();
    SoftLight(const SoftLight&) = delete;
    SoftLight& operator=(const SoftLight&) = delete;

    /// @p passes more rays for every pixel. False when it was stopped half way: the next call goes
    /// on where it was, and the result is the same as without the stop, whatever the threads.
    bool add(int passes, std::stop_token stop = {});
    int passes() const;
    /// @p filter: takes the noise away. Empty when stopped.
    Maps maps(bool filter = true, std::stop_token stop = {}) const;

    /// Shadows take light away. How much stronger all of it has to be for the model to be as bright
    /// as in the normal photo, for Maps::gain. @p layers may be smaller than the picture.
    float balance(const Maps& maps, const PhotoLayers& layers) const;

    /// The finished picture: @p layers with this light. The layers are used up. Any size of
    /// picture; empty when stopped. The result goes through resolve_photo().
    PhotoSums compose(const Maps& maps, PhotoLayers&& layers, std::stop_token stop = {}) const;

    struct Hit {
        float distance = -1;      ///< along the ray; less than 0: nothing
        uint32_t triangle = 0;    ///< in the tree's own order
    };
    /// The nearest triangle, cut-outs and see-through parts taken as solid.
    Hit nearest(V3 from, V3 direction) const;
    size_t triangles() const;
    size_t bytes() const;         ///< the memory it holds
    uint64_t rays() const;        ///< followed so far
    const Scene& scene() const;

private:
    SoftLight();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// The threads soft light takes: all but two, so the PC stays usable.
int soft_light_threads();

/// The size to work the light out at for a picture of @p width x @p height: no more than
/// @p pixels, in the same shape.
void light_size(int width, int height, size_t pixels, int& w, int& h);

/// What a picture needs from the view that is current (render/model_view.h), copied out of it: the
/// model as it is drawn now, posed and with its hidden parts left out, the lights and the camera of a picture of
/// @p width x @p height. @p model is the one on show. Null when the view shows nothing to light.
std::shared_ptr<Scene> capture_scene(const std::shared_ptr<const ModelPreview>& model, int width, int height, bool floor);
/// The view's way of drawing can have soft light: a model, not as wires or in the colours of "Colour by".
bool can_light();

} // namespace castlemist::render::soft
