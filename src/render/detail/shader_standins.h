/// @file
/// @brief What the pictures of the program's shaders are made with (castlemist/render/shader_picture.h):
///        the shapes, the textures and the values that stand in for the game's. No device here.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "castlemist/extract/exe_shaders.h"
#include "castlemist/native/dxbc_ir.hpp"
#include "castlemist/render/shader_picture.h"

#include "game_uniforms.h"
#include "math.h"

namespace castlemist::render {

// ----------------------------------------------------------------- shapes --

/// The shapes stand in game units and in the game's own axes: up is -Z, the front is +Y.
inline constexpr float kStandInRadius = 48.0f;
/// Where the middle of the shape is in the world: some of the shaders fade what is near z = 0.
inline constexpr Vec3 kStandInPlace{0.0f, 0.0f, -600.0f};

struct StandInVertex {
    Vec3 pos, normal, tangent, bitangent;
    float u = 0, v = 0;
    float height = 0;   ///< 0 at the foot, 1 at the top
};
/// A list of triangles, three vertices each. @p detail: 1 for a picture, less for visible edges.
std::vector<StandInVertex> standin_mesh(StandInShape shape, float detail = 1.0f);

struct StandInCamera {
    Vec3 eye{}, at{};
    Mat4 view{}, proj{}, both{};
    float near_z = 1, far_z = 100;
};
StandInCamera standin_camera(StandInShape shape);
/// Toward the light, in the world.
Vec3 standin_sun();
/// The light's own view: a point of the world to (u, v, depth), each 0 to 1 around the shape.
Mat4 standin_shadow_view();

// --------------------------------------------------------------- textures --

/// What a texture slot gets.
enum class StandInTexture : int {
    Picture, PictureAlpha, Mask, Wipe, Normal, Noise, Gobo, Ramp, White, Black, Luma, Cr, Cb, Remap, Layers,   // made once
    Cube, Lut3D, Curve1D,
    Scene, SceneMarked, SceneBlurred, SceneDepth, SceneLinearDepth, SceneNormal, SceneLight, SceneRadiance, SceneAlbedo,   // drawn for each camera
    Shadow, ShadowCompare,
};
bool of_the_scene(StandInTexture t);
/// @p dimension: the one the shader declares (dxbc: 2 1D, 3 2D, 5 3D, 6 cube). @p name: what the
/// material calls the slot; @p sampler: what the shader calls it; @p engine: ExeShaderSlot::engine.
StandInTexture standin_texture_for(const std::string& name, const std::string& sampler, int engine, uint32_t dimension,
                                   bool device_depth, bool compares);

struct StandInPixels {
    int width = 0, height = 0, depth = 1;      ///< a cube: six squares one after the other
    std::vector<float> rgba;                   ///< 0 to 1, four floats a texel
};
/// The pixels of one that is made once; empty for those of the scene.
StandInPixels standin_pixels(StandInTexture t);

/// What there is to see in the scene's textures.
enum class StandInView : int {
    Behind,   ///< the ground and the sky behind the shape: what a glass or water shader looks through
    Shape,    ///< the shape itself with that behind it: the light that falls on it
    Whole,    ///< a ball and a box on the ground: what a full-screen step works on
};
/// The scene a camera sees, worked out ray by ray.
class StandInScene {
public:
    StandInScene(const StandInCamera& camera, StandInShape shape, StandInView what, int size);
    StandInPixels pixels(StandInTexture t) const;

private:
    struct One {
        bool sky = true;
        Vec3 normal{}, color{}, ray{};
        float view_z = 0, gloss = 0, sun = 1;
    };
    int size_ = 0;
    StandInCamera camera_;
    std::vector<One> seen_;
};

// ----------------------------------------------------------------- values --

/// One set of made-up values. Which one shows a shader best is found by trying.
struct StandInLook {
    std::array<float, 4> effect{1, 1, 1, 1};   ///< fxclr: a tint for some, how visible it is for others
    float unknown = 0.5f;                      ///< for a value nobody knows
    std::array<float, 4> control{0.5f, 0.5f, 0.5f, 0.5f};
    float fog = 0;
    bool alpha_picture = false;                ///< textures with see-through parts
};
const std::vector<StandInLook>& standin_looks();

struct StandInFacts {
    StandInCamera camera;
    int size = 128;
    double seconds = 0;
    bool tiles = false;        ///< the screen is taken apart into 4 x 4 pictures
    bool placed = true;        ///< the vertices are around 0 and World puts them in their place
};
/// A value for every name in @p uniforms.
GameVals standin_values(const std::vector<extract::AmatViewUniform>& uniforms, const StandInFacts& facts, const StandInLook& look);

// --------------------------------------------------------- reading the code --

/// It reads a clock.
bool reads_clock(const std::vector<extract::AmatViewUniform>& uniforms);
/// The depth it reads is the depth buffer's own, not the distance.
bool reads_device_depth(const std::vector<extract::AmatViewUniform>& uniforms);
/// A pixel shader whose colour cannot differ from pixel to pixel: nothing it reads from a
/// texture or from the shape reaches an output (it may still cut holes).
bool paints_one_color(const dxbc::Program& pixel);
/// The vertex shader unpacks input register @p reg from 0..1 to -1..1, taking x, y and z from
/// these components.
bool unpacks_input(const dxbc::Program& vertex, uint32_t reg, std::array<uint8_t, 3>& from);

// ----------------------------------------------------------- the pictures --

struct RawPicture {
    int size = 0;
    std::vector<std::vector<float>> outputs;   ///< each target's RGBA
    std::vector<float> depth;
    std::vector<uint8_t> drawn;                ///< 1 where the shader drew
};
/// The names of what can be looked at. "On screen" only where the pass writes colour.
std::vector<std::string> raw_views(const RawPicture& raw, uint32_t pass_flags);
struct Developed {
    std::vector<uint8_t> rgba;
    size_t varied = 0, drawn = 0;
    float contrast = 0;        ///< how much there is to see, 0 to 1
    bool scaled = false;       ///< the values did not fit 0..1 and were scaled
};
/// One of raw_views() as a picture. @p state and @p pass_flags: the pass's blending.
Developed develop(const RawPicture& raw, const std::string& view, uint64_t state, uint32_t pass_flags,
                  const std::array<float, 3>& background);
/// Counts what differs from the most common colour among the drawn pixels, and the contrast.
void measure(Developed& d, const std::vector<uint8_t>& drawn);

} // namespace castlemist::render
