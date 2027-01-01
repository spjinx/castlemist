/// @file
/// @brief ShaderRecipe: what a material's own compiled GW2 shader does, read off its
///        DXBC (native/dxbc_ir.hpp + native/dxbc_slice.hpp) at export time.
///
/// FACTS ONLY. Nothing here changes how a material exports today: the recipe rides
/// on GameMaterial / ModelMaterialCPU so that a later package (WP04) can audit it
/// against the hand table and write it into materials.json as `shaderFacts`
/// (schema: docs/research/gw2-shader-facts.md). Every field is derived from the
/// shader bytes, the AMAT sampler bindings and, where a MODL material is known, its
/// texture roles; anything the slicer cannot settle is written as
/// `unknown` / `unclassified` / `unhandled`, never guessed.
/// @ingroup extract

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/extract/sprite_law.h"

namespace castlemist::model {
struct AmatSet;
}

struct GameConstOverride;

struct ModelMaterialCPU;

namespace castlemist::extract {

/// How one channel of a sampled texture is used. `uses` vocabulary (v1):
/// "discard", "opacity" (reaches the output alpha), "lit" (inside a lit addend of
/// o0.rgb), "emission" (inside an unlit addend), "unclassified" (an addend with an
/// unknown leaf), "fog", "engine" (an addend of engine values only), "uvOffset"
/// (feeds another sample's coordinates), "lod" (another sample's lod / bias /
/// compare value); empty = unused.
struct RecipeChannelUse {
    std::vector<std::string> uses;
    std::vector<std::string> curves;  ///< affine curves on the raw channel, e.g. "sat(2a-1)", "sat(2a)-0.5", "lerp"
};

struct RecipeSampler {
    int slot = -1;           ///< t#/s# register
    int textureIndex = -1;   ///< AMAT binding: material texture index, or the engine-global role id (>= 33); -1 unbound
    std::string role;        ///< MODL texture role (token up to '_'), empty when no model supplied one
    std::string global;      ///< "" material texture, else "envCube" / "lightBuffer" / "sceneDepth" / "shadow" / "global<N>"
    std::string dim;         ///< "2d" / "cube" / "3d" / "2darray" / ...
    std::vector<int> uvSets; ///< VS TEXCOORD sets reaching the coordinates
    std::vector<std::string> uvTransforms;  ///< TexTransform# uniforms applied to them in the VS
    std::vector<int> coordOffsetBy;         ///< slots whose samples offset these coordinates
    bool coordFromPosition = false;         ///< coordinates come from position / screen data
    bool coordUnknown = false;              ///< a coordinate leaf could not be traced (no VS, unknown input)
    std::array<RecipeChannelUse, 4> channels;
};

struct RecipeUniform {
    std::string name;
    int stage = 0;               ///< 0 vertex, 1 pixel
    std::string components;      ///< components read, relative to the uniform's vec4 ("x", "xyz")
    std::string kind;            ///< "material" / "lighting" / "fog" / "fade" / "stipple" / "engine"
    bool bound = false;          ///< a MODL constant binds it (material uniforms only)
    bool relative = false;       ///< read through a register index (arrays)
    std::vector<std::string> feeds;  ///< "discard" / "opacity" / "lit" / "emission" / "uvOffset" / "coord" / ...
};

struct RecipeDiscard {
    std::string pass;            ///< "colour" / "prepass"
    int psIndex = -1;            ///< shader index in the AMAT
    std::string kind;            ///< "texture" / "stipple" / "fade" / "input" / "mixed" / "unknown"
    std::vector<std::string> parts;  ///< every kind found in the condition (mixed lists all)
    int slot = -1, textureIndex = -1, channel = -1;  ///< the texture leaf of a texture discard
    std::string role;
    std::string curve;           ///< curve of the channel in the comparison ("sat(2a)-0.5")
    bool hasThreshold = false;
    double threshold = 0;        ///< raw-channel value where the comparison flips (a < 0.25 discards)
    std::string thresholdUniform;///< the comparison is against a uniform (AlphaRef, cutoff, ...)
    std::string compare;         ///< "a<0.25" etc. (best effort)
    bool guarded = false;        ///< inside an if
    std::string expr;
};

struct RecipeEmissionSource {
    int slot = -1, textureIndex = -1;
    std::string role;
    std::string channels;        ///< "rgb", "a", ...
};

/// An unlit addend of o0.rgb (positive sign) with at least one material leaf.
struct RecipeEmission {
    std::vector<RecipeEmissionSource> sources;
    std::vector<std::string> gates;   ///< material uniforms multiplying it
    bool vertexColor = false;
    std::vector<std::string> curves;  ///< curves of texture channels inside it (sat(2a-1) = upper-half glow)
    std::string expr;
};

struct RecipeAlpha {
    /// SV_TARGET alpha: "none" / "constant" / "premultiplied" / "opacity" (computed) / "unknown"
    std::string output = "unknown";
    std::string constantUniform;      ///< constant alpha read from this uniform (StencilId, SubmodelId)
    /// The `diffuse`-role texture's alpha: "holesAndShine" / "holes" / "shine" / "opacity" /
    /// "opacityAndGlow" / "glow" / "lit" / "mixed" / "unused" / "unknown" (no diffuse role known).
    std::string diffuseAlpha = "unknown";
    std::vector<std::string> curves;
    std::string transOutput;          ///< the blended effect's PS alpha, when the AMAT has one
    /// A blended shader that writes texture x colour x opacity and leaves the texture's own alpha out of the
    /// colour: how many times that sum (2 in most of the game's particle shaders). 0: it does something else.
    float wholeColour = 0;
    /// A blended shader that takes the red of the vertex colour for the opacity and no other of it for the
    /// colour (the splash of AMAT 24297): as a colour it would paint its particles red.
    bool redIsOpacity = false;
};

struct RecipeInputs {
    bool vertexColor = false;
    std::string vertexColorChannels;
    std::vector<std::string> vertexColorFeeds;
    std::vector<int> uvSets;
    bool skinned = false;
};

struct RecipeLighting {
    bool lit = false, shRig = false, lightBuffer = false, backlight = false, localLights = false, envReflection = false,
         shadow = false, loop = false;
    int litAddends = 0, unlitAddends = 0, unclassifiedAddends = 0, fogAddends = 0, engineAddends = 0;
    bool expansionCapped = false;
};

struct RecipeEffect {
    bool tokenMatched = false;
    int quality = -1;
    uint64_t renderState = 0;
    uint32_t passFlags = 0;
    bool depthWrite = true, depthTest = true, colourWrite = true, rgbWrite = true, alphaWrite = true, decalBias = false;
    std::string cull = "unknown";
    bool hasBlendedEffect = false, blendedEffect = false, alphaIsConstant = false;
};

struct ShaderRecipe {
    int version = 1;
    std::string source = "facts";  ///< "facts" (from the shader); WP04 adds table / twin / dataflow
    uint64_t psHash = 0;           ///< FNV-1a 64 of the PS bgfx blob (= amat-census psHash)
    uint64_t psNormHash = 0;       ///< FNV-1a 64 of dxbc::normalizedListing (twin matching)
    uint64_t vsHash = 0;
    int psIndex = -1, vsIndex = -1;
    bool decoded = false;          ///< PS (and VS) decoded completely
    RecipeEffect effect;
    RecipeLighting lighting;
    RecipeInputs inputs;
    std::vector<RecipeSampler> samplers;
    std::vector<RecipeUniform> uniforms;
    RecipeAlpha alpha;
    std::vector<RecipeDiscard> discard;
    std::vector<RecipeEmission> emission;
    std::vector<std::string> unhandled;
    struct { std::string alpha = "unknown", discard = "unknown", emission = "unknown", uv = "unknown"; } confidence;
    /// The old byte-scanner answers, kept so the slice can be compared:
    /// the colour PS's dxbcHasTextureDiscard and AmatSet::prepassTextureCutout.
    bool legacyTextureDiscard = false;
    bool legacyPrepassTextureCutout = false;
};

/// Builds (or returns the cached) recipe of an AMAT's chosen colour effect.
/// @param set            the AMAT, as extractAmat returned it
/// @param vsIdx, psIdx   the shader pair actually drawn (blended switch applied)
/// @param textureRoles   MODL texture role per material texture index (may be empty)
/// @param boundConstants decoded MODL constant names (game_shader.cpp decode_token), for `bound`
/// Thread-safe; cached by the blobs, bindings, roles and flags. Never throws (a failure
/// returns a recipe with `decoded = false` and an `unhandled` entry).
std::shared_ptr<const ShaderRecipe> build_shader_recipe(const castlemist::model::AmatSet& set, int vsIdx, int psIdx,
                                                        const std::vector<std::string>& textureRoles,
                                                        const std::vector<std::string>& boundConstants,
                                                        uint64_t renderState, uint32_t passFlags, bool blendedEffect);

/// True when a pixel shader (a bgfx blob, as AmatShader::dxbc holds it) multiplies a texture
/// sample by an input (the vertex colour), and by light, opacity or a soft edge as well, and then adds
/// the result to itself (into the same register or another): it writes 2 x texture x colour, as the
/// particle shaders of AMAT 19255, 1861600 and 53182 do. Only this pattern counts;
/// anything else, or a blob that does not decode, is false. Never throws.
bool shader_doubles_texture_times_colour(const std::vector<uint8_t>& psBlob);

/// True when a pixel shader (a bgfx blob) with a sampler of AMAT texture role 35 takes it for the
/// scene's depth. The others take the same slot for a stipple's noise: those either declare
/// StippleDensity or have no ScreenDims, and every depth reader has ScreenDims, whose z and w are
/// the near and far planes it turns the texel into a distance with.
template <class Uniforms> bool reads_scene_depth(const Uniforms& psUniforms) {
    bool dims = false;
    for (const auto& u : psUniforms) {
        if (u.name == "StippleDensity") return false;
        dims = dims || u.name == "ScreenDims";
    }
    return dims;
}

/// Over how many game units a pixel shader (a bgfx blob) fades out before the scene's depth: the
/// divisor of its saturate((texel * far - near - own depth) / divisor), the game's DepthFade.
/// The divisor is a constant of the shader or one of @p psConsts. 0 when the shader does no such
/// thing, or its divisor is computed or not set. Never throws.
float shader_depth_fade(const std::vector<uint8_t>& psBlob, const std::vector<GameConstOverride>& psConsts);

/// True when ModelColor, the colour a map gives a placement, multiplies everything the drawn
/// shaders take from the material's own textures. False when it is on a part only: the glow
/// (AMAT 195330), a second texture laid over the first (88452), a masked area (81779). A vertex
/// shader that reads it hands it on as the vertex colour, which counts as the whole
/// (the foliage of AMAT 57644). Never throws.
bool placement_colours_all(const castlemist::model::AmatSet& set, int vsIdx, int psIdx);

/// True when the pixel shader draws the colour of the scene behind the surface (AMAT texture
/// role 36, the copy refracting glass and heat haze read): one of its r, g, b reaches the
/// output colour. Reading that texture only for a discard or the alpha does not count.
bool samples_scene(const ShaderRecipe& r);

/// How a particle's sprite takes its material's colour.
struct SpriteColour {
    float gain = 1;       ///< x the colour of its vertices; -1: it is not drawn as a sprite
    bool whole = false;   ///< texture x colour x opacity, without the texture's own alpha (RecipeAlpha::wholeColour)
    SpriteLaw law;        ///< the shader's own rule, instead of the gain: measured (ModelMaterialCPU::spriteLaw), else made from `whole`
};
/// Not drawn: what bends the scene behind it, and what shows nothing but a reflection (its picture is a normal map).
SpriteColour sprite_colour(const ::ModelMaterialCPU& material);

/// The materials.json `shaderFacts` v1 object for a recipe (docs/research/gw2-shader-facts.md).
/// Not written by the exporter in this package.
nlohmann::json shader_facts_json(const ShaderRecipe& r);

/// Number of recipes in the process-wide cache (tests).
size_t shader_recipe_cache_size();

}  // namespace castlemist::extract
