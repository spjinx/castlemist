/// @file
/// @brief CPU-side model payload: geometry, materials, skeleton, effects, cloth.
/// @ingroup extract

#pragma once

#include <array>
#include <optional>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "castlemist/native/bone_offset.hpp"
#include "castlemist/native/granny_anim.hpp"
#include "castlemist/native/spring_bone.hpp"
#include "castlemist/extract/color_layers.h"
#include "castlemist/extract/effect_types.h"
#include "castlemist/extract/rig_props.h"
#include "castlemist/extract/sprite_law.h"

namespace castlemist::model { struct Material; }
namespace castlemist::extract { struct ShaderRecipe; struct AimIkDoc; struct FileShapes; struct WornLive; }

namespace castlemist::extract {

enum class MissingTextureReason { NoSource, NotInDat, DecodeFailed, WriteFailed };

/// A material's source texture slot which could not be loaded.
struct MissingTextureSlot {
    uint32_t fileId;
    std::string role;
    MissingTextureReason reason;
};

}  // namespace castlemist::extract

/// @defgroup extract extract -- MFT entry to previewable payload
/// @brief Sniffs a decompressed .dat entry and builds whatever the UI can show.
///
/// Everything in this layer is CPU-side and thread-safe to build off the UI
/// thread: the renderer uploads the result later. That split is why the types
/// below carry raw `std::vector` pixel/vertex data rather than D3D objects.
/// @{

/// @brief One vertex, laid out exactly like `gw2viewer.cpp`'s GVertex.
///
/// The layout is load-bearing: the model renderer's input layout and the game's
/// own bgfx DXBC shaders both index into it by byte offset, so the field order
/// and the 144-byte stride must not change without updating
/// `castlemist::render::game_sem_off` and the reconstruction input layout together.
///
/// @verbatim
///   0   float3 position     POSITION
///   12  float3 normal       NORMAL
///   24  float3 tangent      TANGENT
///   36  float3 bitangent    BITANGENT
///   48  float2 uv0          TEXCOORD0
///   56  float2 uv1..uv7     TEXCOORD1..7
///   112 uint4  boneIndices  BLENDINDICES
///   128 float4 boneWeights  BLENDWEIGHT
///   144 (stride)
/// @endverbatim
struct GVertex {
    float px, py, pz;      ///< Position (offset 0).
    float nx, ny, nz;      ///< Normal (offset 12).
    float tx, ty, tz;      ///< Tangent (offset 24).
    float bx, by, bz;      ///< Bitangent (offset 36).
    float u, v;            ///< UV0 / TEXCOORD0 (offset 48).

    /// @brief UV1..UV7 (TEXCOORD1..7), offset 56.
    ///
    /// Decoded by gw2model (F16/F32 handled there); absent channels copy UV0.
    /// The game's material shaders sample detail and decal layers from these --
    /// binding UV0 everywhere is what made multi-UV materials render garbled.
    float uv1[7][2] = {};

    /// @brief Bone indices, already remapped to skeleton bone indices (offset 112).
    uint32_t bidx[4] = {0, 0, 0, 0};
    /// @brief Normalized bone weights (offset 128). Unskinned meshes get bone 0, weight 1.
    float bwt[4] = {1, 0, 0, 0};
    /// @brief Vertex colour, RGBA8 (offset 144; FVF 0x10, else white). GW2's effect
    ///        shaders read it as parameters (2591650's flow: r = strength, g..b = the
    ///        alpha step, a = opacity).
    uint8_t col[4] = {255, 255, 255, 255};
};

/// @brief A decoded texture referenced by a model material, deduped by fileId.
struct ModelTextureCPU {
    uint32_t fileId = 0;         ///< Source dat fileId.
    /// @brief baseId of the MFT entry the pixels actually came from.
    ///
    /// Not simply `fileId`'s baseId: GW2 ships most textures as a full/reduced
    /// pair at consecutive file ids and `decode_texture_by_fileid` picks whichever
    /// member the resolution preference asks for, so this names the entry that was
    /// really decoded -- which is what the texture panel must show (and navigate to).
    uint32_t baseId = 0;
    int width = 0;               ///< Pixels.
    int height = 0;              ///< Pixels.
    int mipCount = 0;            ///< Mip levels present in the source container.
    std::string fmt;             ///< Source format label, e.g. "DXT5", "3DCX/BC5".
    /// @brief Which colour channels actually carry data: "R", "RG", "RGB" or "RGBA".
    ///
    /// Measured from the decoded pixels rather than assumed from @ref fmt, because
    /// the container format is an upper bound only: a DXT5 whose alpha is uniformly
    /// opaque is an RGB texture stored in an RGBA format, and every BCn decode
    /// lands in an RGBA8888 buffer regardless. See `compute_channels`.
    std::string channels;
    std::vector<uint8_t> rgba;   ///< `width * height * 4` bytes, RGBA8888.
    bool isNormal = false;       ///< Classified as a normal map (BC5/3DC/ATI2).
    /// @brief The alpha channel is a real coverage MASK, so the game's alpha-test
    ///        cutout (`discard` where alpha < 0.25) applies to this texture.
    ///
    /// GW2's opaque material shaders cut out on the diffuse alpha rather than
    /// blending with it. But we cannot run that test unconditionally: a diffuse
    /// whose alpha is uniformly 0 (alpha simply unused by that material) would be
    /// erased completely. So this is set only when the alpha channel actually
    /// partitions the texture -- a non-trivial minority of texels below the
    /// threshold and a clear majority above it. See `compute_alpha_cutout`.
    bool hasCutout = false;
};

/// @brief A texture decoded once for a capped cache: RGBA8 mip chain down to 4x4.
struct CappedTexture {
    uint32_t fileId = 0;
    uint32_t baseId = 0;                     ///< The entry decoded (the reduced member when GW2 ships one).
    int width = 0, height = 0;               ///< Mip 0.
    std::vector<std::vector<uint8_t>> mips;  ///< RGBA8; empty = decode failed.
    bool isNormal = false, hasCutout = false, looksLikeEffect = false;
    /// @brief Sum of mips[i].size().
    size_t bytes() const { size_t n = 0; for (const auto& m : mips) n += m.size(); return n; }
};

/// @brief One texture transform of a material, as stored (mirrors castlemist::model::MatTexTransform).
struct ModelTexTransformCPU {
    uint32_t flags = 0;
    uint8_t  uvIndex = 0, columns = 0, rows = 0;
    uint16_t count = 0;
    float    fps = 0;
    float    scroll[2] = {0, 0}, scrollFreq[2] = {0, 0}, scale[2] = {0, 0}, scaleFreq[2] = {0, 0};
    float    rotate = 0, rotate2 = 0;
};

/// @brief A clip whose Granny blob the decoder rejected (granny::Status::Malformed).
///        It is not decoded at all: no partial tracks reach @ref ModelPreview::animClips.
struct ModelAnimClipError {
    uint64_t token = 0;       ///< The clip's token64 (also in ModelPreview::animationTokens).
    uint32_t bankFileId = 0;  ///< Source fileId, 0 = this model's own bank.
    std::string name;         ///< Clip name from the blob header, when it could be read.
    std::string message;      ///< The decoder's first fault ("<path>: <what>").
};

/// @brief One material constant a clip animates (ModelAnimationData.matConstAnim):
///        GW2 drives effect constants this way (map 506592's vortex: texmult 0 -> 1.5
///        over its "on" clip, then held; the portal's ghosts: diffade / fadedif loops).
struct ModelMatConstAnimCPU {
    uint32_t materialId = 0;          ///< As stored: a ModelMaterialCPU::materialId, not an index.
    uint32_t constToken = 0;          ///< The constant's token32 name (MatConstant::name).
    float initial[4] = {0, 0, 0, 0};  ///< Its value before the clip runs.
    bool hasTrack = false;            ///< False: the constant holds `initial` through the clip.
    castlemist::granny::Curve curve;  ///< The vector track (curve.dim floats), when hasTrack.
};

/// @brief One UV transform a clip animates (ModelAnimationData.uvAnimData): it moves the UVs of
///        every texture whose uvAnimId matches (ModelMaterialCPU::diffuseUvAnim / normalUvAnim).
///        Haunted door 499261's vines grow in by it (type 4, V: 0 -> -0.5 over Unlurk).
struct ModelUvAnimCPU {
    uint32_t uvAnimId = 0;
    uint32_t type = 0;                ///< As stored (gw2model AnimClip::UvAnim::type).
    float initial[4] = {0, 0, 0, 0};
    bool hasTrack = false;
    castlemist::granny::Curve curve;
};

/// @brief One material texture a clip's uvAnim can move: its UV set (MatTexture::uvIndex)
///        and MatTexture::uvAnimId (nonzero).
struct ModelUvAnimBinding {
    uint8_t uvIndex = 0;
    uint8_t uvAnimId = 0;
};

namespace castlemist::extract {
/// @brief Whether a material constant of this name is a colour its surface is multiplied by
///        (ModelMaterialCPU::tint): `modxcol`, `ghotint`, `tinter`, `coltint`, `difcol`, `dcolor`,
///        `watcol`.
///        By name only; not `diffade`, `fadedif`, `opacity` (fades), `speccp` (specular colour and
///        power), `perturb`, `distort`, `step` (amounts), which the old rule also took.
inline bool is_tint_constant(const std::string& name) {
    for (const char* n : {"modxcol", "ghotint", "tinter", "coltint", "difcol", "dcolor", "watcol"})
        if (name == n) return true;
    return false;
}
}  // namespace castlemist::extract

struct GameMaterial;

/// @brief One texture a colour layer reads: which, and through which UV set.
struct ModelLayerTextureCPU {
    int texIndex = -1;    ///< Index into ModelPreview::textures.
    uint32_t fileId = 0;
    uint8_t uv = 0;       ///< 0 = GVertex.u/v, c = .uv1[c-1]
    float scale = 1;      ///< times the UV (a constant of the material)
};

/// @brief One colour layer of a material (castlemist::extract::ColorLayerRule with the model's own
///        textures): colour = lerp(what is below, texture.rgb x 2 mod.rgb ..., weight).
struct ModelColorLayerCPU {
    ModelLayerTextureCPU tex;
    struct Factor {
        ModelLayerTextureCPU tex;
        uint8_t channel = 3;   ///< 0..3 = r g b a
        castlemist::extract::LayerCurve curve = castlemist::extract::LayerCurve::Twice;
    };
    std::vector<Factor> weight;                ///< multiplied; none = 1 (the bottom layer)
    float scale = 1;                           ///< also multiplies the weight (the material's constants)
    bool facing = false;                       ///< only where the surface faces up (ColorLayerRule::facing)
    float fall[2] = {0, 1};                    ///< the material's "prjfall"
    struct Product {
        ModelLayerTextureCPU tex;
        float fade = 1;                        ///< colour x (1 + fade (2 rgb - 1))
    };
    float color[3] = {1, 1, 1};                ///< multiplies this layer (the material's constants)
    std::vector<Product> times;                ///< what multiplies this layer (dirt and light maps)
    bool modelColor = false;                   ///< a placement's colour multiplies this layer
};

/// @brief A model material as the reconstruction renderer needs it.
struct ModelMaterialCPU {
    /// How a plain coloured surface with no textures is drawn (the model collision view).
    /// Any value but None keeps `tint` in Plain and Wireframe too.
    enum class Flat : uint8_t { None, Solid, SeeThrough, OnTop };   ///< OnTop: nothing hides it.
    Flat flat = Flat::None;
    std::vector<ModelTexTransformCPU> texTransforms; ///< Copied as stored.
    uint32_t index = 0;                   ///< The model's material slot (ModelMeshCPU::materialIndex is the position in materials).
    float tint[4] = {1, 1, 1, 1};         ///< Flat colour multiplier.
    bool isEffect = false;                ///< Additive/translucent effect material.
    int kind = 0;                         ///< 0 normal, 1 terrain, 2 water (procedural shading).
    int diffuseTex = -1;                  ///< Index into ModelPreview::textures (-1 = none).
    int normalTex = -1;                   ///< Index into ModelPreview::textures (-1 = none).
    int emissiveTex = -1;                 ///< Index into ModelPreview::textures (-1 = none): a baked glow.
    /// Index into ModelPreview::textures (-1 = none): a glTF metallic-roughness
    /// map (G = roughness, B = metal), e.g. the ripper's per-piece armor masks.
    int metalRoughTex = -1;
    /// @brief Which UV channel (GVertex.u/v = 0, .uv1[c-1] = c) diffuseTex/normalTex
    ///        actually sample -- MatTexture::uvIndex (gw2model.hpp), carried through
    ///        from whichever raw texture entry was picked as each of those. Almost
    ///        always 0; a nonzero value is common on trim-sheet/detail materials
    ///        that layer more than one texture over the same geometry via different
    ///        UV sets. The glTF exporter needs this to emit each texture's
    ///        `texCoord` correctly -- binding everything to TEXCOORD_0 regardless
    ///        (the old behaviour) is what made those materials export misaligned.
    uint8_t diffuseUv = 0;
    uint8_t normalUv = 0;
    /// @brief The uvAnimId (MatTexture::uvAnimId) of the slot diffuseTex / normalTex came from:
    ///        the clips' ModelUvAnimCPU entries with this id move its UVs (0 = none).
    uint8_t diffuseUvAnim = 0;
    uint8_t normalUvAnim = 0;
    /// @brief Every texture of the material with a nonzero MatTexture::uvAnimId, in the
    ///        material's texture order, decoded or not: the UV sets a clip's uvAnim moves
    ///        (clip_material_anim.h). Unlike diffuseUvAnim / extraTextures this keeps the
    ///        slots whose texture failed to load or names fileId 0.
    std::vector<ModelUvAnimBinding> uvAnimBindings;
    /// @brief The UV channel of the material's `diffuse` / `normal` slot when that
    ///        slot names fileId 0, else -1. Character armor does this: the game
    ///        fills the slot at runtime with the character's composited armor
    ///        atlas, which the archive never stores (ripper::apply_armor_preview
    ///        builds a stand-in).
    int8_t atlasDiffuseUv = -1;
    int8_t atlasNormalUv = -1;
    /// @brief The UV channel of the material's `emblemtex` slot, where the game puts a guild's emblem
    ///        (docs/research/gw2-guild-emblems.md); -1 when it has none.
    int8_t emblemUv = -1;
    /// @brief A picture laid over another mesh (ripper/worn_emblem.h), not a surface of its own: only the
    ///        Full look and the exports draw it. The game's shaders have it in the mesh below, and a
    ///        print has no color.
    bool overlay = false;
    std::vector<uint32_t> textureFileIds; ///< Every texture the material references (for the info panel).
    std::vector<castlemist::extract::MissingTextureSlot> missingTextureSlots;
    /// @brief fileId of the material's own .amat/GRMT file (0 if none) --
    ///        Material::materialFile (gw2model.hpp). A stable, unique-per-
    ///        real-material identifier, unlike `index` (just this MODL's local
    ///        material slot number, meaningless outside the file it came
    ///        from). Used to name exported glTF materials when materialName
    ///        below is empty.
    uint32_t materialFile = 0;
    /// @brief Material::materialId (gw2model.hpp): the built-in shader selector
    ///        (0..57, 58 = custom). 0 together with materialFlags == 0 is one of
    ///        the traits of the legacy "untagged" shaders (shader_profiles.h).
    ///        A clip's ModelMatConstAnim names its material by this value
    ///        (ModelMatConstAnimCPU): on maps 506582 / 506583 it is a per-material
    ///        id (7, 15, 23 ... 158), not a shader number.
    uint32_t materialId = 0;
    /// @brief Material::materialFlags (gw2model.hpp), verbatim.
    uint32_t materialFlags = 0;
    /// @brief Material::sortLayer / sortOrder (gw2model.hpp), verbatim: the
    ///        material's draw-order hints (0 when the file has no such field).
    uint32_t sortLayer = 0;
    uint32_t sortOrder = 0;
    /// @brief ModelMeshDataV66.materialName -- an artist-authored label (e.g.
    ///        "MetalBladeMat"), read straight off whichever mesh uses this
    ///        material (model_preview.cpp; the field lives per-mesh in the
    ///        file, not per-material, but is the same string for every mesh
    ///        sharing one). The exports name the material by it
    ///        (material_export.cpp). Empty when no mesh using this material
    ///        named it; then the materialFile number is used.
    std::string materialName;

    /// @brief PBR metallic factor, read straight from the MODL's own `mtlness`
    ///        material constant when present (see model_preview.cpp) -- GW2
    ///        names it exactly that, and it's already a plain [0,1] scalar, so
    ///        no conversion is needed. 0 (fully dielectric) when absent, which
    ///        is right for the large majority of GW2 materials (cloth, wood,
    ///        most armor) that have no metalness constant at all.
    float metallic = 0.0f;
    /// @brief PBR roughness factor. GW2 does not use a roughness value at all --
    ///        it's a classic specular-power/strength model (`specpwr`/`specstr`),
    ///        not metallic-roughness -- so this is a documented APPROXIMATION
    ///        from `specstr` when present (see model_preview.cpp), not a real
    ///        decoded value. -1 means neither this nor any approximation applies;
    ///        the exporter falls back to its own default in that case.
    float roughness = -1.0f;
    /// @brief Every other named MODL material constant (glow, sss, scroll
    ///        speed, ...), decoded token -> its first float component, kept
    ///        losslessly rather than silently dropped -- see
    ///        model_preview.cpp. Exported as glTF material `extras` so the
    ///        real numbers are still there to hand-tune in Blender even where
    ///        castlemist doesn't know what to do with them itself.
    std::vector<std::pair<std::string, float>> namedConstants;
    /// @brief The same constants with all four components (namedConstants keeps
    ///        only the first): colour constants such as `speccp`/`envcr`/`envcp`
    ///        carry an RGB tint plus a scalar in w. Same order as namedConstants.
    std::vector<std::pair<std::string, std::array<float, 4>>> namedConstantVectors;

    /// @brief A material texture that isn't diffuseTex or normalTex -- a
    ///        decal/detail/mask layer the real shader samples through its own
    ///        (often nonzero) UV channel and blends in some way castlemist
    ///        doesn't reconstruct (see gw2bgfx_view.cpp's bake_model_atlas doc
    ///        comment for a real example: a multi-motif ornamental overlay
    ///        tiled across a hull panel via UV1). Exposed so the raw texture +
    ///        its real UV set survive into the export instead of being
    ///        silently unreachable, even though castlemist can't recreate the
    ///        blend itself.
    struct ExtraTexture {
        int texIndex = -1;    ///< Index into ModelPreview::textures.
        uint8_t uvIndex = 0;  ///< Which UV channel it samples (see diffuseUv's doc comment).
        uint32_t fileId = 0;  ///< Source fileId, for the extras JSON / info panel.
        /// The sampler role, decoded from the material's texture token:
        /// its name up to the first '_': "mask", "decal", "glow", "glowmask", ... (empty = unknown).
        std::string role;
        uint8_t uvAnim = 0;   ///< MatTexture::uvAnimId (0 = none): 48834's fire scrolls its perturb by it.
    };
    /// @brief Every other texture this material references. Cleared by a
    ///        successful atlas bake (gw2bgfx_view.cpp) -- baking already folds
    ///        whatever these contribute into the one output texture, so
    ///        exporting them again afterward would be redundant, stale data --
    ///        except the glow layers, which the export makes its emissive.
    std::vector<ExtraTexture> extraTextures;
    /// @brief The material's swappable textures (MatTexture::blitId != 0): (source fileId, blit name,
    ///        e.g. "propmatf"). A map placement's blitTextures[] replaces them (world props, 2026-11-10).
    std::vector<std::pair<uint32_t, std::string>> blitSlots;
    /// @brief The colour textures laid over each other, bottom first, as the material's own pixel
    ///        shader does it (extract/color_layers.h). Empty when there is one only and nothing
    ///        multiplies it, when the shader fits no known form, or on a load without shaders.
    std::vector<ModelColorLayerCPU> colorLayers;
    /// @brief The slots whose file is a plain DDS cubemap (e.g. the water 3121604's
    ///        "projection" / "reflect" 3124565), which no RGBA8 path decodes: texIndex
    ///        -1, the bytes in ModelPreview::cubeMaps under the fileId.
    std::vector<ExtraTexture> cubeTextures;

    /// @brief Real bgfx blend-state word, carried over from game-shader extraction.
    ///
    /// Lets the *reconstruction* path build the material's own blend function
    /// instead of one shared guess for every "effect" material.
    uint64_t renderState = 0;
    /// @brief False when game-shader extraction did not run (map props) or did not resolve.
    bool hasRenderState = false;
    /// @brief Every effect of its shader file has the colour write off: the game shows nothing of it, an invisible
    ///        hull (AMAT 1465535, 53360). False when game-shader extraction did not run.
    bool paintsNothing = false;
    /// @brief The same word on a load without the game's shaders (ModelLoadOptions::blendWords):
    ///        the state alone, read from the AMAT, not what the shaders do. Empty when it was
    ///        not asked for or the AMAT did not resolve. renderState stays unset then.
    std::optional<uint64_t> blendWord;
    /// @brief The picked shaders read ModelColor, the colour of a placement on a map. Known on a
    ///        load with the game's shaders or with blendWords; false otherwise.
    bool modelColor = false;
    /// @brief ... and it multiplies the whole texture, not only a glow, a mask or a layer
    ///        (extract/shader_recipe.h placement_colours_all). Known when modelColor is.
    bool modelColorAll = false;
    /// @brief That colour can tint the texture (not the glow at the edges, as in AMAT 57320).
    bool placement_tints() const { return modelColorAll && materialFile != 57320; }
    /// @brief With blendWord: no shader of the material discards by a texture, so holes in the
    ///        diffuse's alpha are not holes (house 2599212's roof tiles keep a mask there).
    bool neverCut = false;
    /// @brief How its shader bends it in the wind: 0 not at all, 1 as grass, 2 as a tree or a bush
    ///        (extract::plant_kind).
    uint8_t plant = 0;
    /// @brief With plant: how far the leaf edges and the branches swing, and how fast each does (`grvegp`).
    float plantSway[4] = {0, 0, 0, 0};
    /// @brief The game's shaders cut this material (its normal prepass or its colour pass has
    ///        a `discard` after sampling a material texture, not the stipple fade;
    ///        GameMaterial::prepassTextureCutout / colourDiscard). Only with hasRenderState.
    bool shaderDiscards = false;
    /// @brief The picked colour pixel shader writes 2 x texture x vertex colour
    ///        (GameMaterial::colourTimesTwo). Particle sprites take it. Only with hasRenderState.
    bool colourTimesTwo = false;
    /// @brief How its shader makes a particle's colour and opacity, where the model has particles and shaders.
    castlemist::extract::SpriteLaw spriteLaw;
    /// @brief Over how many game units before the solid thing behind it the material fades out
    ///        (GameMaterial::softFade); 0 = it has a hard edge there. Particle sprites take it.
    ///        Only with hasRenderState.
    float softFade = 0;
    /// @brief The picked colour pixel shader samples the scene behind the surface (AMAT texture
    ///        role 36; extract::samples_scene): a screen distortion. On a particle cloud its
    ///        vertex colour is not a colour (AMAT 2329257: x brightness, y how much of the
    ///        scene shows through, z the offset strength, w opacity), so the previews and the
    ///        export do not draw its sprites as coloured ones. Only with hasRenderState.
    bool sceneDistortion = false;
    /// @brief What the material's own compiled shaders do (GameMaterial::recipe; facts only,
    ///        shader_recipe.h). Null when game-shader extraction did not run or resolve.
    std::shared_ptr<const castlemist::extract::ShaderRecipe> recipe;
    /// @brief The picked effect's `shaderPassFlags` (GameMaterial::shaderPassFlags: write mask,
    ///        depth test / write, decal bias). Only with hasRenderState.
    uint32_t passFlags = 0;
    /// @brief A see-through material's surface as its own shaders draw it, baked to one picture
    ///        (extract/see_through.h): colour, and in the alpha how much it covers what is behind
    ///        it (SrcAlpha / InvSrcAlpha). An index into ModelPreview::textures, on UV set
    ///        surfaceUv; -1 for every solid or cut-out material. The Full look and the exports
    ///        draw this in place of diffuseTex.
    int surfaceTex = -1;
    uint8_t surfaceUv = 0;
    /// @brief The shaders surfaceTex is baked with, kept where GameMaterial lists are dropped (the
    ///        ripper). Null for a material that is not see-through.
    std::shared_ptr<const GameMaterial> seeThrough;
};

/// @name Game-shader (real bgfx DXBC) material payload
/// @brief The game's own shaders, extracted so "Shader" mode can draw with them.
///
/// Built on the background thread because it needs the dat and the struct
/// template. All CPU-side: raw DXBC plus the bgfx uniform table and resolved
/// sampler bindings; the renderer creates the D3D shaders, input layout,
/// constant buffers and SRVs on the UI thread. Mirrors the pipeline in
/// `tools/viewer/gw2gsviewer.cpp`.
/// @{

/// @brief One bgfx uniform slot inside a shader's constant buffer.
struct GameShaderUniform {
    std::string name;  ///< bgfx uniform name.
    int type = 0;      ///< bgfx UniformType low nibble (0 = sampler, skipped in cbuffers).
    int stage = 0;     ///< 0 vertex, 1/2 fragment/sampler.
    int byteOff = 0;   ///< Byte offset into the cbuffer (bgfx `reg` is a byte offset).
    int vec4s = 0;     ///< Register count; each register is one float4.
};

/// @brief A texture binding resolved to a t#/s# register.
struct GameSamplerCPU {
    int slot = 0;      ///< The t#/s# register the pixel shader binds this texture to.
    int gameTex = -1;  ///< Index into ModelPreview::textures, or -1 for a global stand-in.
    /// 0 = material texture, 1 = grey 1x1 (light buffer / other), 2 = grey env
    /// cubemap, 3 = white shadow map, 4 = far scene depth (role 35, see game_shader.cpp).
    int global = 0;
    /// 1 / 2 when this is the material's `diffuse` / `normal` slot naming fileId 0:
    /// the composited armor atlas (see ModelMaterialCPU::atlasDiffuseUv).
    int atlas = 0;
    /// The empty slot of a character's glow mask (the texture names file 0 and the blit slot `glowmask`): the game
    /// puts the skin pattern there. Black without one, so nothing glows; never grey.
    bool glowMask = false;
    /// @brief The material texture slot's role: its token up to the first '_'
    ///        ("diffuse", "normal", "mask", ...). Empty for an engine-global slot.
    std::string role;
    /// @brief The AMAT sampler's engine role (its `textureIndex` when >= 33: 33 env
    ///        cube, 34 light buffer, 35 scene depth, 36 scene colour copy, 37 shadow
    ///        map, 46 the water reflection target), else 0. Kept beside `global` so
    ///        a renderer that has the real target can bind it; `global` keeps the
    ///        stand-in for those that do not.
    int engineRole = 0;
    uint32_t fileId = 0;   ///< The material texture's file; 0 for the atlas and the engine's own.
    /// @brief What the AMAT says happens outside 0-1: the low bits of bgfx's sampler flags,
    ///        U in bits 0-1 and V in bits 2-3 (0 repeat, 1 mirror, 2 clamp, 3 border). The
    ///        client hands them to bgfx::setTexture as they are.
    uint8_t wrap = 0;
    /// @brief The pixel shader reads this register as a cube (`TextureCube`). Only a cube may
    ///        be bound there: a flat picture reads as black.
    bool isCube = false;
    /// @brief The raw "DDS " cubemap file of the material's own cube slot (fileId); null when the
    ///        file is no cubemap, and then a grey cube stands in.
    std::shared_ptr<const std::vector<uint8_t>> cube;
};

/// @brief A per-material constant written straight into the shader cbuffer.
///
/// Bound by token: the AMAT `constants[]` order pairs with the shader's
/// material uniforms, so no name hash is needed (the AMAT constant token is
/// *not* the bgfx uniform-name hash -- see the `gw2-uniform-hash` notes).
struct GameConstOverride {
    int byteOff = 0;              ///< Byte offset into the cbuffer.
    float value[4] = {0, 0, 0, 0};///< The value, as up to four floats.
};

/// @brief Everything needed to render one submesh with the game's own shaders.
struct GameMaterial {
    uint32_t index = 0;                 ///< Matches ModelMaterialCPU::index.
    bool ok = false;                    ///< False = fall back to the reconstruction shader.
    bool paintsNothing = false;         ///< Not ok, and rightly: every effect of its AMAT has the colour write off.
    std::vector<uint8_t> vsDXBC;        ///< Vertex shader bytecode.
    std::vector<uint8_t> psDXBC;        ///< Pixel shader bytecode.
    std::vector<GameShaderUniform> vsUniforms; ///< Vertex-stage uniform table.
    std::vector<GameShaderUniform> psUniforms; ///< Pixel-stage uniform table.
    uint32_t vsConstBuf = 0;            ///< bgfx constant-buffer size marker (vertex).
    uint32_t psConstBuf = 0;            ///< bgfx constant-buffer size marker (pixel).
    std::vector<GameSamplerCPU> samplers;      ///< Resolved texture bindings.
    std::vector<GameConstOverride> vsConsts;   ///< Material constants for the vertex cbuffer.
    std::vector<GameConstOverride> psConsts;   ///< Material constants for the pixel cbuffer.
    /// @brief The same effect's GPU-skinned vertex shader (AmatSet::skinVsIndex:
    ///        variant id 1, which reads the `grbones` palette), for a mesh that
    ///        carries weights and indices. Empty when the effect has none (the
    ///        client then draws such a mesh with `vsDXBC`, unskinned). Its
    ///        uniform table differs from `vsUniforms` (it declares `View` and
    ///        `grbones`), so it has its own constants.
    std::vector<uint8_t> vsSkinDXBC;
    std::vector<GameShaderUniform> vsSkinUniforms;
    uint32_t vsSkinConstBuf = 0;
    std::vector<GameConstOverride> vsSkinConsts;
    uint64_t renderState = 0;           ///< bgfx 64-bit state word (blend / depth write).
    /// @brief The picked effect's `shaderPassFlags`.
    ///
    /// Decoded from the engine's draw path (Gw2-64 `sub_140AAFDB0`): 0x4 = no
    /// colour write, 0x8 = no RGB, 0x20 = depth test off, 0x40 = depth write off,
    /// 0x4000 = no ALPHA write, 0x8000 = decal depth bias. The render-target write
    /// mask is built from these, not hardcoded.
    uint32_t shaderPassFlags = 0;
    /// @brief The material's own normal prepass contains a `discard`.
    ///
    /// Authoritative answer to "should the reconstructed normal prepass alpha-test
    /// this material", read straight off the game's prepass shader. Replaces guessing
    /// from the albedo's alpha histogram, which misfires whenever alpha holds a gloss
    /// map instead of coverage.
    bool prepassCutout = false;
    /// @brief The AMAT's own shaders for the normal pass, which write the direction with the normal map in it and the
    ///        gloss (AmatSet::normalPsIndex): only shaders, constants and samplers are filled. Null: it has none.
    std::shared_ptr<const GameMaterial> normalPass;
    /// @brief A normal prepass discards based on a material texture (AmatSet::prepassTextureCutout).
    bool prepassTextureCutout = false;
    /// @brief The picked colour pixel shader discards after a material texture sample (2026-10-25).
    bool colourDiscard = false;
    /// @brief The picked colour pixel shader doubles texture x vertex colour before it writes
    ///        it (`mul r, sample, v#` then `add r.xyz, r, r`: the particle shaders of AMAT 19255
    ///        do, 2026-12-22). Read per shader; false when the pattern is not there.
    bool colourTimesTwo = false;
    /// @brief The game's soft edge: over how many units before the scene's depth (AMAT texture
    ///        role 35) the picked colour pixel shader fades out (shader_depth_fade); 0 = it does not.
    float softFade = 0;
    /// @brief The placement colour multiplies the whole texture (shader_recipe.h placement_colours_all).
    bool modelColorAll = false;
    /// @brief The AMAT (material file id) these shaders were taken from.
    uint32_t amatFile = 0;
    /// @brief Drawn with the AMAT's blended colour effect rather than its default one.
    bool blendedEffect = false;
    /// @brief The AMAT also has a blended colour effect (see castlemist::model::AmatSet::hasTrans).
    bool hasBlendedEffect = false;
    /// @brief The MODL material this was extracted from, kept so the material
    ///        editor can rebuild it with another AMAT or effect (material_edit.h).
    std::shared_ptr<const castlemist::model::Material> source;
    /// @brief Facts read off these shaders (shader_recipe.h), shared between materials
    ///        with the same shaders, bindings and roles. Null if not built.
    std::shared_ptr<const castlemist::extract::ShaderRecipe> recipe;
};
/// @}

/// @brief A morph target (blend shape / shape key): per-vertex position deltas.
struct MorphTargetCPU {
    std::string name;          ///< Shape key name ("Jaw Width+").
    std::vector<float> delta;  ///< 3 floats per vertex, model space.
    float weight = 0;          ///< Default weight (0..1).
    uint32_t moved = 0;        ///< A shape of the game's own file: how many vertices it moves. 0 = Castlemist made it.
    uint64_t token = 0;        ///< ... and the name the game looks it up by (token64); 0 = none.
};

/// @brief What a mesh is on a character someone will edit (the ripper's combined export):
///        written as the glTF node's extras (castlemist_part, castlemist_covered_by, ...).
struct MeshPartNote {
    std::string part;             ///< "body chest", "face", "hair", ...
    std::string coveredBy;        ///< What covers it in game: armour slots ("Coat", "Helm, Coat") or "underwear"; "" = in view.
    std::string paintedMaterial;  ///< The material with the armour's paint on this skin ("" = none).
    std::array<int, 2> uvTile{};  ///< Its UV-discard tile (UV1), counted from the bottom left.
};

/// @brief One drawable submesh: vertices, LOD index sets and its material slot.
struct ModelMeshCPU {
    std::vector<GVertex> vertices;                 ///< Shared vertex buffer for every LOD.
    std::vector<uint32_t> indices;                 ///< LOD0 (full detail).
    std::vector<std::vector<uint32_t>> lodIndices; ///< LOD1..N, indexing the same vertices.
    uint32_t materialIndex = 0;                    ///< Index into ModelPreview::materials.
    uint32_t meshFlags = 0;                        ///< ModelMeshDataV66.flags (0x4, 0x1: LOD stand-ins, model_lod_view.h).
    uint32_t fvf = 0;                              ///< Source flexible-vertex-format word.
    uint32_t vertexCount = 0;                      ///< Vertex count as declared by the file.
    int stride = 0;                                ///< Decoded per-vertex byte stride (from the FVF).
    bool hasTangents = false;                      ///< Every vertex has a usable tangent/bitangent pair.
    bool hasSkin = false;                          ///< Vertices carry resolved bone indices and weights.
    bool hasColor = false;                         ///< Vertices carry a real colour (GVertex::col).
    /// @brief ModelMeshDataV66.meshName, decoded from its token64 (see
    ///        castlemist::model::detokenizeName64) -- an artist-authored
    ///        per-submesh label (e.g. "airship"), lowercase only and missing
    ///        any numeric suffix (both lossy properties of the encoding
    ///        itself, not of the decoder). Empty when the file didn't name
    ///        this mesh, which is common. Also the exported glTF node name
    ///        (mesh_node_name), so it stays the cut-off form.
    std::string meshName;
    /// @brief The same token as the engine prints it (castlemist::model::labelName64):
    ///        the whole name, a space for each lost character, and the digit
    ///        suffix ("rig  shield01" where meshName is "rig"). For display
    ///        only: show it through shown_mesh_name(). Empty when the file
    ///        didn't name this mesh, and on meshes Castlemist makes itself
    ///        (cloth, lightning, merged ripper pieces), which set only meshName.
    std::string meshLabel;
    std::optional<MeshPartNote> partNote;   ///< Only on a character export's bare-body and head meshes.
    /// @brief ModelMeshDataV34+.visBone (token64, tokenizeBoneName packing): the bone whose clip
    ///        visibility keys (animClipVis) show and hide this mesh; 0 when absent.
    uint64_t visBone = 0;
    /// @brief The token64 of the material the file gave this mesh ("skin", "hair", "eye", "armor"), by
    ///        which the client's effects pick what they colour (format/infusions.h). It stays with the
    ///        mesh when the mesh moves to another material; 0 on a mesh Castlemist made.
    uint64_t materialToken = 0;
    /// @brief The mesh's place in the file's own list (castlemist::model::Mesh::sourceIndex),
    ///        the same in every view of the file; extract::kClothPart + k for cloth piece k; -1 for a
    ///        mesh Castlemist made.
    int sourceIndex = -1;
    /// @brief Blend shapes (exported as glTF morph targets; Blender shape keys,
    ///        Unity blendshapes). Each delta has 3 floats per vertex.
    std::vector<MorphTargetCPU> morphs;
    /// @brief The file's own shapes for the model view, where a clip may move them
    ///        (extract/clip_shapes.h, ModelLoadOptions::clipShapes); null = none. Exports use `morphs`.
    std::shared_ptr<const castlemist::extract::FileShapes> fileShapes;
    /// Export GVertex::uv1[0] as TEXCOORD_1 even when no material samples it
    /// (the character ripper's VRChat export puts UV-tile-discard tiles there).
    bool exportUv1 = false;
    /// Hidden by its UV1 tile, not dropped: the bare body under worn armor in the
    /// Character Ripper's preview. The mesh is all here; the model view skips it.
    bool uvDiscarded = false;
};

/// @brief The mesh's vertices with its blend shapes on: each position plus every morph's
///        delta times its weight, as a glTF viewer shows the mesh the writer makes of it
///        (POSITION targets only: normals stay). @p weights: one per morph; null = the
///        morphs' own default weights.
inline std::vector<GVertex> shaped_vertices(const ModelMeshCPU& mesh, const std::vector<float>* weights = nullptr) {
    std::vector<GVertex> out = mesh.vertices;
    for (size_t k = 0; k < mesh.morphs.size(); ++k) {
        const MorphTargetCPU& t = mesh.morphs[k];
        const float w = !weights ? t.weight : k < weights->size() ? (*weights)[k] : 0.0f;
        if (w == 0.0f || t.delta.size() != out.size() * 3) continue;   // the writer drops a mismatch too
        const float* d = t.delta.data();
        for (GVertex& v : out) {
            v.px += w * d[0], v.py += w * d[1], v.pz += w * d[2];
            d += 3;
        }
    }
    return out;
}

/// @brief The mesh name to show a person: ModelMeshCPU::meshLabel while it is
///        still the file's name for this mesh (meshName is its cut-off form:
///        the label up to its first space, without the digit suffix), else
///        meshName. The character ripper renames meshName ("Body", "Coat")
///        and keeps the file's label, which then no longer applies.
inline const std::string& shown_mesh_name(const ModelMeshCPU& m) {
    if (m.meshLabel.empty()) return m.meshName;
    std::string cut = m.meshLabel.substr(0, m.meshLabel.find(' '));
    while (!cut.empty() && cut.back() >= '0' && cut.back() <= '9') cut.pop_back();
    return cut == m.meshName ? m.meshLabel : m.meshName;
}

/// @brief One rig joint in bind pose.
///
/// Enough for the renderer to draw the skeleton as a line list over the mesh
/// and to build a skinning palette. `invWorld` is the inverse of the joint's
/// bind world matrix, so `skin = invWorld * animatedWorld`.
struct ModelJoint {
    float pos[3] = {0, 0, 0};   ///< Bind-pose model-space origin.
    int parent = -1;            ///< Index into ModelPreview::joints; -1 for a root.
    std::string name;           ///< Joint name, when the file carries one.

    float localPos[3] = {0, 0, 0};        ///< Bind local translation.
    float localQuat[4] = {0, 0, 0, 1};    ///< Bind local rotation (xyzw).
    float localScale[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}; ///< Bind local 3x3 scale/shear.
    /// @brief Row-major model-to-bone bind matrix (`InverseWorld4x4`).
    float invWorld[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    /// @brief Turns to the camera: 1 about the up axis only, 2 fully, 0 not (extract/billboard_pose.h).
    uint8_t billboard = 0;
    /// @brief How it swings (extract/spring_bones.h); null = it does not.
    std::shared_ptr<const castlemist::model::SpringBone> spring;
};

/// @name Baked particle / effect system
/// @brief GW2 bakes fire, spark and glow emitters into the model itself.
///
/// These run on their own timers, so they animate on an idle, un-posed model.
/// The structs mirror `castlemist::model::*` so this header stays free of nlohmann/json.
/// @{

/// @brief Flipbook (sprite-sheet) animation parameters for an emitter's texture.
struct ParticleFlipbookCPU {
    bool present = false;                     ///< Emitter uses a flipbook.
    uint8_t columns = 1, rows = 1;            ///< Sheet dimensions.
    uint8_t count = 1, start = 0;             ///< Frames used and first frame.
    float fps = 0;                            ///< Playback rate.
};

/// @brief One particle emitter.
///
/// Range-valued fields are `{base, span}` pairs: the sampled value is
/// `base + rand01() * span`, matching `GrCloud.cpp`.
struct ParticleEmitterCPU {
    float spawnPeriod = 0;              ///< Seconds between spawn groups.
    float spawnProbability = 1;         ///< Chance a due spawn actually fires.
    float spawnGroupSize[2] = {1, 0};   ///< Particles per spawn `{base, span}`.
    float spawnRadius[2] = {0, 0};      ///< Spawn shape radius `{base, span}`.
    float lifetime[2] = {1, 0};         ///< Particle lifetime `{base, span}`.
    uint8_t spawnShape = 6;             ///< Spawn volume shape id.
    float velocity[4][2] = {};          ///< Initial velocity per axis `{base, span}`.
    float acceleration[4][2] = {};      ///< Acceleration per axis `{base, span}`.
    float drag = 0;                     ///< Velocity damping.
    float colorBegin[2][4] = {};        ///< Start colour {min, max} (min = max on the one-colour layout).
    float colorEnd[2][4] = {};          ///< End colour {min, max}.
    float colorPeriod = 0;              ///< Colour ping-pong period, in fractions of the particle's life.
    float offset = 0;                   ///< Sprite offset along the camera ray, world units (< 0: toward it).
    float colorFalloff[2] = {0, 0};     ///< Colour falloff `{base, span}`.
    /// With emitterFlags 0x2 (the wind) or 0x4 (its own speed) it makes spawnWindEmit[0] times its number at a speed of
    /// spawnWindSpeed[0], spawnWindEmit[1] times at spawnWindSpeed[1] (units a second; fxsim::spawn_factor).
    float spawnWindEmit[2] = {0, 0};
    float spawnWindSpeed[2] = {0, 0};
    uint8_t windInfluence = 0;          ///< How strongly wind moves live particles.
    std::vector<std::pair<float, float>> opacityCurve; ///< (t, value) keys.
    std::vector<std::pair<float, float>> scaleCurve;   ///< (t, value) keys.
    uint32_t opacityCurvePreset = 0;    ///< Built-in curve id when no keys are stored.
    uint32_t scaleCurvePreset = 0;      ///< Built-in curve id when no keys are stored.
    uint32_t emitterFlags = 0;          ///< Emitter behaviour bits.
    uint32_t flags = 0;                 ///< Additional behaviour bits.
    float transform[12] = {1,0,0,0, 0,1,0,0, 0,0,1,0}; ///< Emitter-to-model 3x4 transform.
    bool hasTransform = false;          ///< `transform` was authored.
    bool hasPlane = false;              ///< Emitter spawns on a plane.
    uint8_t alignmentType = 0;          ///< Billboard alignment mode.
    float alignmentDir[3] = {0, 0, 1};  ///< Alignment axis for directional modes.
    float rotationInitial[2] = {0, 0};  ///< Initial spin `{base, span}`.
    float rotationChange[2] = {0, 0};   ///< Spin rate `{base, span}`.
    float rotationDrag = 0;             ///< Spin damping.
    float scaleInitial[2][2] = {{1,0},{1,0}}; ///< Initial size per axis `{base, span}`.
    float scaleChange[2][2] = {};             ///< Size rate per axis `{base, span}`.
    float texCoordRect[4] = {0, 0, 1, 1};     ///< Sub-rect of the material texture.
    ParticleFlipbookCPU flipbook;       ///< Sprite-sheet animation, if any.
    bool hasMesh = false;               ///< Emitter spawns meshes rather than billboards.
    uint32_t meshFileId = 0;            ///< The mesh's fileId when hasMesh.
    ParticleEmitterExtraCPU extra;      ///< V70 fields and the whole mesh settings (effect_types.h).
    int boneJoint = -1;                 ///< Resolved joint index (-1 = model origin).
};

/// @brief A group of emitters sharing a material and a bulk motion.
struct ParticleCloudCPU {
    uint32_t materialIndex = 0;             ///< Index into ModelPreview::materials.
    uint32_t flags = 0;                     ///< Cloud behaviour bits.
    uint32_t fvf = 0;                       ///< Source vertex format word.
    float acceleration[3] = {0, 0, 0};      ///< Cloud-wide acceleration.
    float velocity[3] = {0, 0, 0};          ///< Cloud-wide velocity.
    float drag = 0;                         ///< Cloud-wide damping.
    std::vector<uint32_t> emitterIndices;   ///< Indices into ModelPreview::emitters.
    std::vector<uint32_t> obstacleIndices;  ///< Indices into ModelPreview::obstacles.
    int boneJoint = -1;                     ///< Resolved joint index (-1 = model origin).
};

/// @brief A baked point light that travels with the model.
struct EffectLightCPU {
    float color[3] = {1, 1, 1};   ///< Linear RGB.
    float intensity = 1;          ///< Scalar strength.
    float nearDistance = 0;       ///< Falloff start.
    float farDistance = 1;        ///< Falloff end.
    int boneJoint = -1;           ///< Resolved joint index (-1 = model origin).
    float pos[3] = {0, 0, 0};     ///< Resolved bind-pose model-space position.
};

/// @brief One point a bolt can run through: a random place around a joint.
struct LightningNodeCPU {
    int joint = -1;                    ///< -1 = the model origin (no bone, or one not in the skeleton).
    std::vector<uint16_t> children;    ///< Indices into LightningBoltCPU::nodes.
    uint32_t flags = 0;                ///< 0x1: never used. 0x2: bolts start here.
    float probability = 100;           ///< Percent, asked for each child.
    float radius[2] = {0, 0};          ///< {min, max} around the joint.
    uint8_t shape = 0;                 ///< 0 disc, 1 half ball (Z down), 2 ball.
    float updatePos = 0;               ///< 1: goes with its joint, 0: stays where it struck.
    uint64_t bone = 0;                 ///< The token64 of its bone: a skill's beam ties it to a body by this name.
};

/// @brief One lightning bolt (MODL lightningData), its node tree resolved to joints.
struct LightningBoltCPU {
    uint32_t materialIndex = 0;   ///< The owning system's material.
    /// Each node-tree edge as (parent joint, child joint); -1 = a node bone not in the skeleton.
    std::vector<std::pair<int, int>> edges;
    uint32_t colorBegin[3] = {0, 0, 0}, colorEnd[3] = {0, 0, 0};   ///< Packed colours, as stored.
    float lifetime[2] = {0, 0}, opacity[2] = {1, 1};
    float texOffset = 0, texRange[2] = {0, 1}, texScale = 0, texSpeed = 0;
    float thicknessRange[2] = {0, 0}, variance = 0, noise = 0;
    uint16_t numSegments = 0;
    uint8_t type = 0;                                ///< The path: 0 straight pieces, 1 Catmull-Rom.
    // how the client runs it (fxsim/lightning.h)
    int boneJoint = -1;                              ///< The bolt's own bone, else its system's.
    std::vector<LightningNodeCPU> nodes;
    uint32_t flags = 0;
    float colorPeriod = 0, colorFalloff[2] = {0, 0};
    float fps = 0, frequency = 0, probability = 0;   ///< New shapes a second, strikes a second, percent.
    uint32_t groupMin = 0, groupMax = 0;             ///< Bolts a strike.
    uint8_t opacityPreset = 0, thicknessPreset = 0, variancePreset = 0;   ///< fx::curve_preset ids.
    ParticleFlipbookCPU flipbook;                    ///< Its frames are rows of the texture.
    uint64_t system = 0;                             ///< The token64 of its system's bone, which is the system's name too.
};
/// @}

/// @brief One distance constraint of an authored cloth proxy.
struct ClothEdgeCPU {
    uint16_t a = 0;    ///< First vertex index.
    uint16_t b = 0;    ///< Second vertex index.
    uint16_t rel = 0;  ///< Relationship word (V33+ packs it beside a half-float distance).
    float rest = 0.0f; ///< Rest length.
};

/// @brief One authored cloth simulation piece (`ModelFileData.clothData`).
///
/// GW2 cloth is a mesh of its own: vertices, triangle indices and distance
/// constraints, with the first `lockCount` vertices pinned to the skeleton. The
/// game draws it with the material `materialIndex` names, beside the model's
/// other meshes. extract/cloth_mesh.h makes the mesh of it.
struct ClothPieceCPU {
    uint32_t materialIndex = 0;         ///< Index into ModelPreview::materials.
    uint64_t materialToken = 0;         ///< As ModelMeshCPU::materialToken.
    uint32_t fvf = 0;                   ///< As ModelMeshCPU::fvf.
    uint64_t visBone = 0;               ///< As ModelMeshCPU::visBone: clips show and hide a piece the same way.
    uint32_t lockCount = 0;             ///< Pinned vertices, always the leading prefix.
    float gravity = 1.0f;               ///< Gravity scale.
    float drag = 0.5f;                  ///< Velocity damping.
    float wind = 0.5f;                  ///< Wind susceptibility.
    float rigidness = 0.0f;             ///< Constraint stiffness.
    float translateWeight = 0.0f;       ///< How much rig translation drags the cloth.
    std::vector<GVertex> vertices;      ///< Its vertices, the pinned ones first.
    /// @brief The vertices carry the file's own skin weights (`ModelClothData.groups`), every bone
    ///        resolved: GVertex::bidx index ModelPreview::joints, bwt sum to 1. False: bidx/bwt are
    ///        unset and a user must find its own bones (docs/research/gw2-cloth-weights.md).
    bool hasWeights = false;
    std::vector<uint32_t> indices;      ///< Its triangle list.
    std::vector<ClothEdgeCPU> edges;    ///< `lod0Constraints`.
};

/// @brief One sound script a model uses, and the names of its sounds.
struct ModelSoundGroup {
    std::string name;                  ///< the reference's name ("rootanims"); "" for the model's own script
    uint32_t fileId = 0;
    std::vector<std::string> sounds;   ///< in the script's order; "" for a sound with no name
};

/// @brief Everything needed to render and describe one model.
///
/// Produced entirely on a background thread; the renderer uploads it on the UI
/// thread. A `ModelPreview` is also the unit of a map scene's model list.
struct ModelPreview {
    std::vector<ModelMeshCPU> meshes;         ///< Submeshes.
    std::vector<ModelMaterialCPU> materials;  ///< Materials, indexed by ModelMeshCPU::materialIndex.
    std::vector<ModelTextureCPU> textures;    ///< Deduped decoded textures.
    /// The raw "DDS " cubemap files of ModelMaterialCPU::cubeTextures, by fileId.
    std::map<uint32_t, std::vector<uint8_t>> cubeMaps;
    std::vector<ClothPieceCPU> clothPieces;   ///< Authored cloth (`ModelFileData.clothData`).
    float center[3] = {0, 0, 0};              ///< Bounding-sphere centre, model space.
    float radius = 1.0f;                      ///< Bounding-sphere radius.
    uint32_t totalVerts = 0;                  ///< Sum over all submeshes.
    uint32_t totalTris = 0;                   ///< Sum over all submeshes (LOD0).
    /// @brief `ModelFileData.lodOverride` as stored (model units; 0 = not set):
    ///        the LOD0->LOD1 and LOD1->LOD2 switch distances. See
    ///        castlemist::world::model_lod_distances for the client's rule.
    float lodOverride[2] = {0, 0};
    /// @brief `ModelFileData.soundScript`: the AMSP sound script fileId (0 = none).
    uint32_t soundScript = 0;
    /// @brief The sounds of its own script (first), then of each script that one shares
    ///        with others (script_shared_refs). Filled for the single-model preview
    ///        only; empty when the script did not read.
    std::vector<ModelSoundGroup> soundGroups;
    bool hasLodOverride = false;              ///< The MODL version has the field.
    uint32_t sourceFileId = 0;                ///< Set when the model is loaded by file ID.
    /// It has meshes, but its placements hide them all (exportgltf::keep_placed_parts).
    bool placedHidden = false;

    /// @name Skeleton (bind pose)
    /// @{
    std::vector<ModelJoint> joints;   ///< Empty when the model has no inline rig.
    /// Sockets of the body this piece of armor pushes out; empty for nearly all other models.
    std::vector<castlemist::model::BoneOffset> boneOffsets;
    float headSize = 1.0f;            ///< What a body type made the head's bones grow by (ripper/physique.h).
    int skeletonVersion = -1;         ///< `ModelFileSkeleton` chunk version (-1 = none).
    std::string skeletonType;         ///< Resolved `ModelSkeletonDataV*` template key.
    uint32_t externalSkeletonRef = 0; ///< fileId of a referenced external rig (0 = inline/none).
    castlemist::extract::RigProps rigProps;   ///< how the rig is moved: its feet, its leg chains.
    /// @}

    /// @name Animation banks
    /// @brief Curves decoded from the Granny blob into @ref animClips.
    ///
    /// Constant and identity curves decode fully; keyframe formats are
    /// best-effort. Most clips embedded in a geometry MODL are the static
    /// "zeropose": real locomotion lives in animation-only files the model names
    /// in `ModelFileAnimationBank.imports`. Those are followed by fileId and
    /// their clips merged in here, so @ref animClips is the whole set the engine
    /// would have on the model -- @ref animClipBank says where each came from.
    /// @{
    bool hasAnimation = false;             ///< An ANIM chunk was present and parsed.
    int animationVersion = -1;             ///< ANIM chunk version (selects the format variant).
    std::string animationType;             ///< Resolved `ModelFileAnimation*`/`Bank*` key.
    std::vector<uint64_t> animationTokens; ///< token64 name hash per parsed clip, imports included.
    std::vector<castlemist::granny::Anim> animClips;   ///< Decoded clips (name, duration, tracks).
    /// @brief Parallel to @ref animClips: source fileId, 0 = this model's own bank.
    std::vector<uint32_t> animClipBank;
    /// @brief Parallel to @ref animClips: the token64 of each decoded clip (animationTokens lists every clip).
    std::vector<uint64_t> animClipTokens;
    /// @brief Clips whose Granny blob is malformed. They are left out of @ref animClips (their
    ///        tokens stay in @ref animationTokens) and the info panel lists them as warnings.
    std::vector<ModelAnimClipError> animClipErrors;
    /// @brief Parallel to @ref animClips: ModelAnimationData.moveSpeed, the ground
    ///        speed the clip was authored at (GW2 units per second; 0 = in place).
    ///        The client plays a locomotion clip at movement speed / this.
    std::vector<float> animClipMoveSpeed;
    /// @brief When a foot touches the ground, by the token64 of the clip, in seconds: the marks of its file
    ///        (gw2model AnimClip::marks). Not parallel to @ref animClips; a clip without marks is not in it.
    std::unordered_map<uint64_t, std::vector<float>> clipFootDowns;
    /// @brief Parallel to @ref animClips: each clip's bone visibility tracks (bone token64, the
    ///        clip times in seconds the bone's visibility toggles at; gw2model AnimClip::visTracks).
    std::vector<std::vector<std::pair<uint64_t, std::vector<float>>>> animClipVis;
    /// @brief Parallel to @ref animClips: the aim setting each clip asks for (token64; 0 = none).
    std::vector<uint64_t> animClipAims;
    /// @brief The game's aim settings, one copy for all models (extract/aim_ik.h). Null when the
    ///        rig has no eyes to aim with, or the archive no settings.
    std::shared_ptr<const castlemist::extract::AimIkDoc> aimSettings;
    /// @brief Parallel to @ref animClips: the material constants each clip animates
    ///        (gw2model AnimClip::matConstAnims, with their granny vector tracks).
    std::vector<std::vector<ModelMatConstAnimCPU>> animClipConsts;
    /// @brief Parallel to @ref animClips: the UV transforms each clip animates.
    std::vector<std::vector<ModelUvAnimCPU>> animClipUvs;
    /// @brief fileIds of the external animation banks this model imports.
    ///
    /// Populated whether or not the load succeeded, so a UI can show an
    /// unresolved reference rather than silently dropping it.
    std::vector<uint32_t> animationImports;
    /// @brief `ModelFileAnimationBankV19..V21` only: the model an animation-only
    ///        file says it animates. 0 on the versions that dropped the field.
    uint32_t animationModelRef = 0;
    /// @}

    /// @brief Real game shaders per material, for the "Shader" render mode.
    ///
    /// Empty unless the model was extracted with game shaders (single-model
    /// preview). Indexed by GameMaterial::index.
    std::vector<GameMaterial> gameMaterials;

    std::vector<ParticleCloudCPU> clouds;        ///< Baked emitter groups (`cloudData`).
    std::vector<ParticleEmitterCPU> emitters;    ///< Baked emitters.
    std::vector<EffectLightCPU> effectLights;    ///< Baked effect lights (`lightData`).
    std::vector<LightningBoltCPU> lightning;     ///< Lightning bolts (`lightningData`), per system bolt.
    std::vector<StreakCPU> streaks;              ///< Streaks (`streakData.streaks`).
    std::vector<StreakAnchorCPU> streakAnchors;  ///< Their anchors (`streakData.anchors`).
    std::vector<ObstacleCPU> obstacles;          ///< Particle obstacles (`ModelFileData.obstacles`).
    std::vector<EffectWindCPU> effectWinds;      ///< Effect winds (`windData.effectWind`).
    /// @brief Parallel to @ref animClips: each clip's effect tracks (gw2model AnimClip::effectTracks).
    std::vector<std::vector<EffectTrackCPU>> animClipEffectTracks;

    /// @brief What of a dressed character's armor lives: bones that move by themselves, effects, glow
    ///        (extract/worn_live.h). Only a character built for a view has it (AssemblyOptions::live).
    std::shared_ptr<const castlemist::extract::WornLive> live;

    /// @brief True when the model carries any baked particle or light effect.
    bool hasEffects() const { return !clouds.empty() || !effectLights.empty() || !streaks.empty(); }
    /// @brief True when some mesh names a visibility bone (ModelMeshCPU::visBone).
    bool hasMeshVis() const {
        for (const auto& m : meshes) if (m.visBone) return true;
        return false;
    }
};

/// @}
