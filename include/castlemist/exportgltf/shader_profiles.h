/// @file
/// @brief Per-shader (AMAT) texture conventions for the VRChat export.
///
/// GW2 packs different things into the same texture roles depending on the
/// shader: the "mask" layer is metal/gloss/sheen/glow on armor, a glow gate on
/// legacy weapons, an opacity map on effects. The table behind profile_for is
/// keyed by the AMAT fileId and comes from docs/research/gw2-material-channels.md
/// sections 4 and 5.
/// @ingroup exportgltf

#pragma once

#include "castlemist/extract/model_types.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "nlohmann/json.hpp"

namespace castlemist::extract {
struct ShaderRecipe;
}

namespace castlemist::exportgltf {

/// What the diffuse alpha channel carries.
enum class AlphaUse {
    HolesAndShine,   ///< 0-63 holes, 128-255 shine
    Shine,           ///< shine only, never holes
    ReflectionOnly,  ///< shine drives reflection strength only
    Intensity,       ///< premultiplied effect intensity
    Opacity,
    /// 44709: opacity = `saturate(2a)` (x ramp x diffade, not mapped) in the lower
    /// half, unlit self-illumination `rgb * saturate(2a-1) * 2` in the upper half.
    OpacityAndGlow,
    InteriorWeight,  ///< jade: lerp(diffuse, interior parallax, a)
    /// 43833 / 69942 (2026-10-25): opaque; self-illumination `rgb * saturate(2a-1) * 2`
    /// in the upper half (the lower half unused).
    Glow,
    Unused
};

/// A channel of a texture, or None when the profile does not read one.
enum class Channel : int8_t { None = -1, R = 0, G = 1, B = 2, A = 3 };

/// A specular layer whose alpha carries gloss or exponent (weapon-spec / legacy-spec).
enum class SpecLayer {
    None,
    GlossInAlpha,
    ExponentInAlpha,   ///< the highlight's Blinn-Phong power is 128 x the layer's alpha, at least 1
    ExponentConstant,  ///< the power is the constant speccp.w; the layer's alpha is not read
};

/// How a shader blends its `decal` layer (usually on UV1) with the diffuse (UV0).
/// docs/research/gw2-material-channels.md sections 4 (54632) and 8 (prop-decal, 57131).
enum class DecalMode {
    None,
    /// map props: `albedo = lerp(diffuse, decal, coverage)`, coverage =
    /// `saturate(2 * decal.a)` [x the decal mask channel]; the shine lerps
    /// toward `saturate(2 * decal.a - 1)` by the same coverage.
    DecalOverDiffuse,
    /// 54632 / 57131: `albedo = lerp(decal, diffuse, decal.a)`, so the decal's
    /// coverage is `1 - decal.a` (alpha 1 shows the diffuse).
    DiffuseOverDecal
};

/// Where a decal also glows.
enum class DecalGlow {
    None,
    /// 57131: emission = `decal.rgb * glowcol * 2 * (1 - decal.a)`.
    BelowHalf,
    /// 57806: adds `decal.rgb * saturate(2 * decal.a - 1)` unlit.
    AboveHalf
};

/// Which channels of a `cutout` layer make the clip value (note sections 8.2, 8.3).
enum class CutoutChannels {
    R,    ///< 53858: `cutout.R` (x `saturate(2 * diffuse.a)`, kept in BaseColor)
    RxA   ///< 511663: `cutout.R * cutout.A` (x `cutfade`)
};

/// How one shader family uses its textures.
struct ShaderProfile {
    std::string name;
    bool supported = true;  ///< false: needs its own pass, export with a warning
    bool clips = false;     ///< alpha-tested (holes below alpha 64)
    AlphaUse diffuseAlpha = AlphaUse::Shine;
    Channel maskMetal = Channel::None, maskGloss = Channel::None, maskSheen = Channel::None,
            maskGlow = Channel::None, maskGlowGate = Channel::None;
    /// The layer role the maskMetal/maskGloss/maskSheen/maskGlow/maskGlowGate channels
    /// read ("mask" on armor; 3121953 reads "metalmask").
    std::string maskRole = "mask";
    /// A maskRole channel that lerps the specular/reflection tint from `envcr` toward
    /// `0.6 * albedo + 0.2` (3121953: metalmask.G). Not mapped, warned.
    Channel maskTintsReflection = Channel::None;
    SpecLayer specLayer = SpecLayer::None;
    int opacityTexture = -1;               ///< index into textureFileIds whose R is opacity (legacy-untagged: 2)
    bool premultiplyRgbByAlpha = false;
    bool glowOnUv2MaskOnUv0 = false;       ///< weapon-spec swaps them
    bool animatedGlowLayers = false;       ///< legendary: animated glow layers, not mapped
    DecalMode decalMode = DecalMode::None;
    /// DecalOverDiffuse only: a layer whose channel multiplies the decal coverage
    /// (19910 "decalmask".R, 69887 "mask".R, 60530 "blend".G); empty when none.
    std::string decalMaskRole;
    Channel decalMaskChannel = Channel::None;
    DecalGlow decalGlow = DecalGlow::None;
    bool decalParallax = false;  ///< decal UV parallax-offset by `pardist` (54632, 57131): not mapped
    /// A `mask` channel that multiplies the specular (69887: B): not mapped, warned.
    Channel maskSpecular = Channel::None;
    /// A layer, on its own UV, whose value the shader discards below 0.5
    /// (511663, 53858: role "cutout"); empty when none. Its value ships as
    /// MaterialMaps::alphaMask; the material is alpha-tested (alpha_tested).
    std::string cutoutRole;
    CutoutChannels cutoutChannels = CutoutChannels::R;
    /// The layer role whose RGBA is the base colour; empty = the diffuse (842652:
    /// "parallax"). `diffuseAlpha` then describes that layer's alpha, and the
    /// castlemist diffuse ships raw as an extra with the hint `diffuseUse`.
    std::string baseColorRole;
    /// With baseColorRole: what the castlemist diffuse really is (842652: "uv-offset").
    std::string diffuseUse;
    /// A layer, on its own UV, whose channel multiplies the opacity (842652:
    /// "mask" R); empty when none. Ships as MaterialMaps::alphaMask with cutoff
    /// -1 (opacity). A cutout layer takes the alphaMask first.
    std::string opacityRole;
    Channel opacityChannel = Channel::None;
    /// A lookup layer sampled by view angle (1465623: "ramp" at (N.V, mask.R + voffset)),
    /// gated by `rimMaskChannel` of the maskRole layer; empty when none. Described as
    /// MaterialMaps::rim for a rim-lighting importer, never mapped as emission.
    std::string rimRampRole;
    Channel rimMaskChannel = Channel::None;
    /// The colour pass applies no lighting (fog only): not mapped, warned.
    bool unlit = false;
    /// Draw as Additive where the effect's own state word has no blend (1946706: the
    /// colour is a glow on black, alpha a constant; read right only when added).
    /// UNPROVEN: where the client gets the blend for it is not traced.
    bool assumeAdditive = false;
    /// A layer drawn as an interior seen through the surface (3036412: "decal" at its UV minus
    /// the view in tangent space x pardist), lerped with the diffuse by the mask; empty when none.
    /// Ships raw with the hint "interior-parallax" (the importer's interior block).
    std::string interiorRole;
    /// A layer blended in by world-up facing (77238 "projector": moss/snow),
    /// `w = smoothstep(prjfall.x, prjfall.y, f(N)) * saturate(2 * a)`; empty when none.
    /// Ships as MaterialMaps::projector, described for an importer, never baked.
    std::string projectorRole;
};

/// True when the material discards: on its diffuse alpha (`clips`) or on a cutout layer.
inline bool alpha_tested(const ShaderProfile& p) { return p.clips || !p.cutoutRole.empty(); }

/// Profile for a material: by AMAT fileId, else the legacy-untagged trait
/// (materialId 0, flags 0, every extra texture role empty, SrcAlpha/InvSrcAlpha
/// in `renderState`), else default_cutout_profile() when the game's shaders discard
/// (ModelMaterialCPU::shaderDiscards), else default_profile().
const ShaderProfile& profile_for(const ModelMaterialCPU& mat, uint64_t renderState);

/// Every AMAT fileId in the table, in table order, duplicates preserved (for integrity tests).
std::vector<uint32_t> all_profile_amats();

/// Name "default": Shine, no clip, nothing interpreted.
const ShaderProfile& default_profile();

/// default_profile() with `clips` (2026-10-25): an AMAT outside the table whose normal prepass
/// or colour pass discards (GW2's foliage cuts in the prepass, its colour pass draws where the
/// depth matches).
const ShaderProfile& default_cutout_profile();

// ---- material harness (WP01 declared the contract; WP04 implements it) -----------------------
//
// The derived side reads ModelMaterialCPU::recipe (castlemist/extract/shader_recipe.h). Hand-table
// rows always win: a derived profile is only ever recorded (materials.json shaderFacts.derivedProfile)
// for a material the table leaves at default, and applied to its export only when
// set_use_derived_profiles(true) and only for the gated fields (derived_gate_fields()).

/// Where a hand-table row came from.
enum class ProfileSource {
    Read,       ///< the AMAT's own shader was read by hand (research notes, census reads)
    Alias,      ///< like() / likeHoles() / census r4, r5, r6 copies and r2 twins of a read row
    Signature   ///< a signature rule (census r8's routed rows)
};

/// One hand-table row: the AMATs it covers, the profile and its provenance.
struct ProfileRow {
    std::vector<uint32_t> amats;
    ShaderProfile profile;
    ProfileSource source = ProfileSource::Read;
    uint32_t aliasOf = 0;  ///< Alias rows: the AMAT whose read row they copy (0 = none named)
};

/// The profile profile_for would return, and how it got there.
struct ProfileMatch {
    const ShaderProfile* p = nullptr;
    /// ByTwin (WP08): no row of its own, but GW2 draws it with the very pixel shader of exactly one tabled AMAT
    /// (amat_twins.json, tools/world/amat_twins.py); that AMAT's row, aliasOf names it.
    enum class How { ById, ByTrait, DefaultCutout, Default, ByTwin } how = How::Default;
    /// ById: the tier of the AMAT's first table row; ByTrait: Signature; the defaults: Read (unused).
    ProfileSource source = ProfileSource::Read;
    uint32_t aliasOf = 0;  ///< ById Alias rows: the AMAT the row copies (0 = none named)
};

/// What profile_for returns, with how it was chosen. profile_for(mat, rs) == *profile_match(mat, rs).p.
ProfileMatch profile_match(const ModelMaterialCPU& mat, uint64_t renderState);

/// The hand table as rows with provenance, in table order. An AMAT may appear in more than one
/// row (the first wins in profile_for); every id of all_profile_amats() is in some row.
std::vector<ProfileRow> profile_table_rows();

/// The tier of an AMAT's first table row; false when the AMAT is not in the table.
bool profile_source_of(uint32_t amat, ProfileSource& source, uint32_t& aliasOf);

const char* profile_source_name(ProfileSource s);   ///< "read" / "alias" / "signature"
const char* profile_how_name(ProfileMatch::How h);  ///< "id" / "trait" / "defaultCutout" / "default"

/// Agreement of one derived field with the hand-table value.
struct FieldDiff {
    enum class Kind {
        Agree,            ///< same value
        DerivedSuperset,  ///< the derived value says the same and more (HolesAndShine for a clipping Shine row, ...)
        Conflict,         ///< different values
        NotDerivable      ///< the recipe cannot settle this field (unhandled / unknown / no roles)
    };
    std::string field;    ///< ShaderProfile field name ("clips", "diffuseAlpha", "cutoutRole", ...), or "envScalar"
    Kind kind = Kind::NotDerivable;
    std::string table;    ///< the hand-table value, printed
    std::string derived;  ///< the derived value, printed ("" when not derivable)
};

const char* field_diff_kind_name(FieldDiff::Kind k);  ///< "agree" / "derivedSuperset" / "conflict" / "notDerivable"

/// A ShaderProfile derived from a material's recipe, with per-field evidence.
struct DerivedProfile {
    ShaderProfile profile;
    /// Field name -> short evidence ("colour discard t0.a sat(2a)-0.5", "envcr reads .x").
    std::vector<std::pair<std::string, std::string>> evidence;
    /// Fields the recipe settled (others keep default_profile()'s value and are not to be used).
    std::vector<std::string> known;
    /// Not a ShaderProfile field: the reflection tint reads envcr.x only (vrchat_maps' envScalar).
    bool envScalar = false;
    /// False when there is no recipe, no colour PS (psIndex -1) or the PS did not decode.
    bool derivable = false;
    bool is_known(const std::string& field) const;
};

/// Derives a profile from the material's recipe (ModelMaterialCPU::recipe; the recipe already
/// carries the prepass and blended-effect facts, so the AmatSet parameter WP01 declared is dropped).
/// No recipe: derivable = false, nothing known.
DerivedProfile derive_profile(const ModelMaterialCPU& mat);
DerivedProfile derive_profile(const castlemist::extract::ShaderRecipe& recipe);

/// Every ShaderProfile field by name, in declaration order, plus the pseudo-field "envScalar" last.
/// tests/test_exportgltf_vrchat.cpp guards it against the struct.
const std::vector<std::string>& profile_field_names();

/// A field's value printed (enums by name, channels as R/G/B/A/None, bools true/false).
std::string profile_field_value(const ShaderProfile& p, const std::string& field);

/// The table side of the envScalar pseudo-field: vrchat_maps' rule (maskTintsReflection set, or one
/// of the three ids 3576632 / 3576633 / 3121869 that read envcr.x without a row).
bool table_env_scalar(const ShaderProfile& p, uint32_t amat);

/// Field-by-field comparison of a hand row with a derived profile (every profile_field_names() entry).
std::vector<FieldDiff> diff_profiles(const ShaderProfile& table, const DerivedProfile& derived, bool tableEnvScalar);

/// The fields whose derivation the WP04 audit found to agree with the Read-tier table rows
/// (docs/superpowers/plans/wp04-audit.md: zero Read-tier conflicts, enough samples). Only these
/// may be applied to a default-profile material.
const std::vector<std::string>& derived_gate_fields();

/// Off (the default): derived profiles are only recorded. On: profile_for returns, for a material
/// the table leaves at default / default-cutout, an interned copy of that profile (still named
/// "default") with the gated derived fields applied. Process-wide; set before an export starts.
void set_use_derived_profiles(bool on);
bool use_derived_profiles();

/// default (or default-cutout) with the gated known fields of @p d applied; interned, never freed.
const ShaderProfile& gated_profile(const ShaderProfile& base, const DerivedProfile& d);

/// materials.json shaderFacts.derivedProfile: {"derivable", "fields": {name: value} (known only),
/// "evidence": {...}, "gated": [...], "differs": {field: {"used", "derived", "gated"}}}.
nlohmann::json derived_profile_json(const DerivedProfile& d, const ShaderProfile& used, bool usedEnvScalar);

}  // namespace castlemist::exportgltf
