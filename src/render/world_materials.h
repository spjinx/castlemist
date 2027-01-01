/// @file
/// @brief WorldView's texture cache: one GPU texture per dat fileId, uploaded
///        from a worker-decoded CappedTexture.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "castlemist/native/granny_pose.hpp"
#include "castlemist/world/surface_rules.h"

struct CappedTexture;      // castlemist/extract/model_types.h
struct ModelMaterialCPU;   // castlemist/extract/model_types.h
struct ModelTexTransformCPU;   // castlemist/extract/model_types.h
struct ModelPreview;       // castlemist/extract/model_types.h

namespace castlemist::render {

struct WorldMaterialSettings;   // castlemist/render/world_prep.h

/// @brief How a prop material draws in the material pass (spec PropMaterialPass).
///        Opaque and Clip in pass 1; the blended modes in pass 2, depth writes
///        off, each with its preset's exact factors (ruling P7). Unmapped (a
///        blend no mode reproduces exactly) draws in the AO look and is counted.
enum class WorldAlpha : uint8_t {
    Opaque,          ///< no blend
    Clip,            ///< discard below diffuse alpha 0.25
    Blend,           ///< SrcAlpha / InvSrcAlpha (Fade, TransClipping)
    Additive,        ///< SrcAlpha / One
    AdditiveOne,     ///< One / One
    Premultiplied,   ///< One / InvSrcAlpha (Transparent)
    Multiply,        ///< DstColor / Zero (Multiplicative)
    Multiply2x,      ///< DstColor / SrcColor (Multiplicative2x)
    Unmapped,        ///< Custom or SoftAdditive: no exact factors, drawn in the AO look
    Relief,          ///< DstColor / SrcColor of a normal map: light and shade on what is behind it (AMAT 157432)
    Count
};

/// @brief True when every texel of @p rgba (RGBA8) that survives the clip
///        (alpha >= 64) is black (each channel <= 16), and at least one
///        survives: a darkening decal's coverage mask, not a colour.
using castlemist::world::dark_coverage;   // moved to world/surface_rules.h

/// @brief Whether the RGBA picture @p rgba holds directions (a normal map) and no colours: blue all over, with red and
///        green in the middle on average.
bool holds_directions(const std::vector<uint8_t>& rgba);

/// @brief The alpha mode of @p mat whose diffuse texture has
///        CappedTexture::hasCutout = @p diffuseHasCutout and
///        looksLikeEffect = @p diffuseLooksLikeEffect, decided as the glTF
///        export does (exportgltf: profile_for, alpha_tested, decode_blend).
///
/// isEffect = mat.isEffect, or with no render state the texture's
/// looksLikeEffect (model_preview.cpp's rule for decoded textures, which a
/// header-only load cannot apply). Without a render state: cutout -> Clip,
/// else effect -> Additive, else Opaque (material_export.cpp's order). With
/// one, decode_blend's preset: Opaque -> Opaque, Cutout
/// -> Clip, Fade / TransClipping -> Blend, Additive -> Additive (SrcAlpha / One)
/// or AdditiveOne (One / One), Transparent -> Premultiplied, Multiplicative ->
/// Multiply, Multiplicative2x -> Multiply2x, Custom and SoftAdditive ->
/// Unmapped (ruling P7: no guessed factors). Without a render state, a cutout
/// whose diffuse is @p diffuseDarkCoverage (dark_coverage) blends instead of
/// clipping: clipped, a black decal is a solid black splat (ruling P7).
/// Without a render state but with ModelMaterialCPU::blendWord (the Map window's
/// load): a word that only adds light (destination One, or One / InvSrcColor) is
/// Additive, weighted by the diffuse's alpha since no shader does it here; a word
/// with no blend is never Additive; one that fades (SrcAlpha or One / InvSrcAlpha) blends
/// a cutout on its alpha (Blend or Premultiplied); any other word leaves the rules above.
WorldAlpha world_alpha_mode(const ModelMaterialCPU& mat, bool diffuseHasCutout, bool diffuseLooksLikeEffect,
                            bool diffuseDarkCoverage = false);

/// @brief ModelMaterialCPU::blendWord blends: a see-through layer or a glow, never a solid surface.
bool word_blends(const ModelMaterialCPU& mat);

/// @brief One prop material's diffuse, as the material pass samples it.
struct PropMaterial {
    uint32_t diffuseFileId = 0;   ///< ModelPreview::textures[diffuseTex].fileId
    uint8_t uvSet = 0;            ///< 0 = MatVtx uv0, 1 = uv1
    bool textured = false;        ///< has a diffuse on UV0 or UV1
    int scroll = -1;              ///< the texTransforms entry that scrolls it (first with uvIndex == uvSet that moves)
    ModelTexTransformCPU motion;  ///< that entry
};

using castlemist::world::tex_transform_animates;   // world/surface_rules.h
using castlemist::world::tex_transform_moves;
using castlemist::world::tex_transform_rows;

/// @brief The UV offset of scroll entry @p t at @p seconds:
///        frac(scroll * seconds / unitSeconds), frac(x) = x - floor(x), in
///        double (the unit is a second, gw2-proofs-maps.md section 3). A unitSeconds <= 0 gives (0, 0).
void uv_scroll_offset(const ModelTexTransformCPU& t, double seconds, float unitSeconds, float out[2]);

/// @brief One PropMaterial per ModelPreview::materials entry (same index):
///        textured when diffuseTex names a texture of @p m and diffuseUv <= 1
///        (MatVtx carries two UV sets; a UV2+ diffuse draws untextured).
std::vector<PropMaterial> prop_materials(const ModelPreview& m);

/// @brief Draw order for pass 2: indices of @p nearestDistance, farthest
///        first; equal distances keep index order.
std::vector<size_t> blend_back_to_front(const std::vector<float>& nearestDistance);

/// @brief One (model, clip) pose source (spec SkinnedPropPass), built in
///        WorldView::add_models from the kept preview: the bones view
///        {name, parent, localPos, localQuat, localScale, invWorld} of each
///        ModelJoint (as skeleton.cpp's pose_bones), the clip and its tracks
///        by name. The pointers borrow the preview, which the view keeps.
struct PoseRig {
    std::vector<castlemist::granny::PoseBone> bones;
    const castlemist::granny::Anim* clip = nullptr;
    std::unordered_map<std::string, int> trackByName;
};

/// @brief @p seconds wrapped into [0, @p duration) (fmod, negatives wrapped
///        up), as gw2bgfx_view.cpp loops a clip. A duration <= 1e-6 or a
///        non-finite input gives 0. Every instance starts at t = 0
///        (gw2-proofs-maps.md section 3).
double clip_time(double seconds, float duration);

/// @brief The skin palette of @p rig at @p seconds (clip_time of the clip's
///        duration): 16 floats per bone, granny::skinMatrix (row-major,
///        row-vector, translation in the last row). A bone whose matrix is
///        not finite gets identity, so the palette is always finite.
void pose_palette(const PoseRig& rig, double seconds, std::vector<float>& palette);
/// Its two halves: where the bones are, and the matrix of one of them.
void pose_rig(const PoseRig& rig, double seconds, std::vector<castlemist::granny::PoseXform>& world);
void skin_matrix(const castlemist::granny::PoseBone& bone, const castlemist::granny::PoseXform& world, float out[16]);

/// @brief A water preset's stored colour (surfaceShallowColor,
///        surfaceDeepColor) as linear-unscaled 0..1: bytes 0, 1, 2 as R, G, B
///        divided by 255. Byte 3 is ignored. The light and haze colours are
///        B, G, R in the client (parseMapEnv), so this order may be wrong
///        too, but the water import is not checked yet. The order is UNPROVEN for
///        water (docs/research/gw2-world-materials.md §6: the game shader's
///        wtrclrs/wtrclrd are filled by the client, not stored).
using castlemist::world::water_colour;   // moved to world/surface_rules.h

/// @brief One bump sample's UV at map position (@p x, @p y), as the game
///        makes it (gw2-proofs-maps.md §1): the texture repeats @p tile times
///        per @p tileUnit map units and moves 32 @p speed units a second
///        toward @p angle (radians); it is not turned.
///        uv = ((x, y) + 32 speed seconds (cos, sin)) tile / tileUnit.
///        A tileUnit <= 0 gives (0, 0).
void water_bump_uv(float x, float y, float tile, float speed, float angle, double seconds, float tileUnit,
                   float uv[2]);

/// @brief A stored bumpAngle0/1 in radians: degrees * pi / 180 when
///        @p degrees (WorldMaterialSettings::waterBumpAngleDegrees), else as
///        stored. The game reads degrees (gw2-proofs-maps.md §1).
float water_bump_angle(float stored, bool degrees);

/// @brief The bump normal's xy gain: @p bumpAmount * @p scale
///        (WorldMaterialSettings::waterBumpStrengthScale, castlemist's
///        choice, note §6). Negative or non-finite gives 0.
float water_bump_strength(float bumpAmount, float scale);

/// @brief How deep the water is, 0 shallow .. 1 deep: saturate((terrainZ -
///        planeZ) / depthAttenuation) (up is -Z, so terrain below the plane
///        has the larger z); 0 when depthAttenuation <= 0 or not finite.
using castlemist::world::water_depth_mix;   // moved to world/surface_rules.h

/// @brief One line per setting of @p s: its name and value, "UNPROVEN" or
///        "castlemist's choice", and the note section
///        (docs/research/gw2-world-materials.md); then fixed lines for the
///        UNPROVEN rules that are not settings (§5 clip start).
std::vector<std::string> material_setting_warnings(const WorldMaterialSettings& s);

/// @brief fileId -> texture (spec "render/world_materials"). Each texture is
///        R8G8B8A8_TYPELESS with every mip of the CappedTexture and two views:
///        UNORM (normal maps, pages, masks) and UNORM_SRGB (colour textures).
///        A fileId is taken once: later adds of it are ignored, but for a larger picture of one
///        that is ready. Lives on the device's thread.
class TextureCache {
public:
    enum class State { Unknown, Ready, Failed };

    /// @brief Uploads @p t on @p dev, once per fileId, and again when it is larger than before. Empty mips (the decode
    ///        failed), mip sizes that do not halve from width x height, or a
    ///        failed texture creation mark the fileId Failed. Nothing happens
    ///        with a null device or fileId 0.
    void add(ID3D11Device* dev, const CappedTexture& t);
    /// @brief The view of @p fileId (UNORM_SRGB when @p srgb), or null unless Ready.
    ID3D11ShaderResourceView* srv(uint32_t fileId, bool srgb) const;
    State state(uint32_t fileId) const;
    /// @brief Another number after every change of any cache: what srv() gave before may be out of date.
    uint64_t changed() const { return changed_; }
    /// @brief The CappedTexture's coverage flags, kept with the texture (the
    ///        prop pass resolves its alpha mode from them); all false unless Ready.
    struct Info {
        bool hasCutout = false, looksLikeEffect = false;
        bool darkCoverage = false;   ///< dark_coverage(mip 0), measured on upload
        bool solidWhite = false;     ///< solid_white_mask(mip 0), measured on upload (detail/backlight_hold.h)
        bool directions = false;     ///< holds_directions(mip 0), measured on upload
    };
    Info info(uint32_t fileId) const;
    int ready() const { return ready_; }
    int failed() const { return failed_; }
    /// @brief GPU bytes of the Ready textures: the sum over their mips of w*h*4.
    size_t bytes() const { return bytes_; }
    /// @brief Full-size textures near the camera, over the small ones add() took. plan_sharp: the ids of
    ///        @p want (nearest first) to decode at full size, as many as fit @p budget bytes; those no
    ///        longer wanted go back to the small one when room is needed. add_sharp takes the decoded
    ///        one (a texture that is no larger, or failed, is not asked for again).
    std::vector<uint32_t> plan_sharp(const std::vector<uint32_t>& want, size_t budget);
    ///        One that would pass @p budget is left out, its size kept for the next plan_sharp.
    void add_sharp(ID3D11Device* dev, const CappedTexture& t, size_t budget);
    int sharp() const { return sharp_; }
    size_t sharp_bytes() const { return sharpBytes_; }
    /// @brief Releases the textures with an id from @p from up to, not including, @p to.
    void drop(uint32_t from, uint32_t to);
    /// @brief Releases every texture; all counts back to 0.
    void clear();

private:
    struct Tex {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> unorm, srgb;
        size_t bytes = 0;
        bool make(ID3D11Device* dev, const CappedTexture& t);
    };
    struct Entry {
        State state = State::Unknown;
        Tex base, sharp;         ///< sharp.tex null: base is drawn
        size_t sharpBytes = 0;   ///< what the full-size one takes, once seen
        int size = 0;            ///< base's longer side
        bool finest = false;     ///< there is none larger
        Info info;
    };
    std::unordered_map<uint32_t, Entry> map_;
    int ready_ = 0, failed_ = 0;
    size_t bytes_ = 0;
    int sharp_ = 0;
    size_t sharpBytes_ = 0;
    void touch();
    uint64_t changed_ = 0;
};

} // namespace castlemist::render
