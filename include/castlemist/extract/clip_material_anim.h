/// @file
/// @brief Clip-driven material animation: the UV transforms (ModelAnimationData.uvAnimData)
///        and material constants (ModelAnimationData.matConstAnim) a model's clips animate,
///        evaluated for one material at one clip time.
///
/// Device-free, shared by the Shader view (render/game_material.cpp), "Game 1:1"
/// (render/gw2bgfx_view.cpp) and the CLI's `clips --material-anims` dump, which all read a
/// track through sample_clip_track. The VRChat exporter samples the same tracks
/// (exportgltf/vrchat_export.cpp) but over the whole clip without the last-knot clamp, so a
/// spline that ends before its clip extrapolates there (a known difference, not fixed here).
///
/// @par What `type` means (ModelUvAnimCPU::type)
/// The template names the field `type` and nothing else (ModelTrackTypeDataV*: type, trackGroupIndex,
/// vectorTrackIndex, initialValue; no enum). castlemist applies two values, each moving one axis of the
/// texture's UV set by the track's x (initialValue / the vector track's first component):
///   - 3: U translation. 564426 (MODL 2155705)'s SandL / SandR / WaterL / WaterR slide UV2 of the
///        tentacles' mask 0 -> 0.5 -> 1.0 along U (the mask's black / white halves split along U);
///        43819's fire perturb (+1 over 3 s) in the Unity importer.
///   - 4: V translation. Haunted door 499261's vines (0 in zeropose, -0.5 in Open / Close), the
///        Unity importer's 506718 rain and 48834 fire.
/// The offset is added to the UV the VS hands the pixel shader (TexTransform<uvIndex>A/B .z), unwrapped:
/// the sampler's own address mode decides what 1.0 means. Types 0, 1 and 2 also occur (census in
/// docs/research/gw2-clip-material-anim.md: initial values 0..5.585, 0.01..1 and 0.33..2.01, read as a
/// rotation in radians and U / V scales -- a HYPOTHESIS, the order of ModelMaterialTexTransform's
/// rotate / scale / scroll); they and any other type are left alone (identity) and counted in
/// ClipMaterialFrame::unknownTypes. How the client builds the matrix from these is UNPROVEN: the
/// mapping above is read off the data and the models it makes look right.
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "castlemist/extract/model_types.h"

namespace castlemist::model { struct AnimClip; struct Material; }
namespace castlemist::granny { struct Anim; struct Curve; }

namespace castlemist::extract {

/// @brief ModelUvAnimCPU::type values castlemist applies (see the file comment).
inline constexpr uint32_t kUvAnimTypeU = 3;
inline constexpr uint32_t kUvAnimTypeV = 4;
/// @brief UV sets a clip offset can address: TexTransform0..7 (render/detail/game_uniforms.h).
inline constexpr int kClipUvSets = 8;

/// @brief One material's clip-driven state at one instant.
struct ClipMaterialFrame {
    /// @brief One animated material constant: its token32 name (MatConstant::name) and value.
    struct Const {
        uint32_t token = 0;
        float value[4] = {0, 0, 0, 0};
        bool operator==(const Const&) const = default;
    };
    uint8_t uvDriven = 0;                     ///< Bit n: UV set n carries a clip offset.
    float uvOffset[kClipUvSets][2] = {};      ///< (U, V) added to UV set n, where uvDriven says so.
    std::vector<Const> consts;                ///< The constants the clips animate on this material.
    /// @brief UV sets whose textures carry different animated uvAnimIds. One set has one
    ///        TexTransform, so the first such texture (material texture order) drives it.
    int uvConflicts = 0;
    /// @brief uvAnim entries aimed at this material with a type other than 3 / 4: not applied.
    int unknownTypes = 0;

    void clear() { *this = ClipMaterialFrame{}; }
    bool empty() const { return uvDriven == 0 && consts.empty(); }
    bool operator==(const ClipMaterialFrame&) const = default;
};

/// @brief The uvAnimId hooks of a parsed material (ModelMaterialCPU::uvAnimBindings).
std::vector<ModelUvAnimBinding> uv_anim_bindings(const castlemist::model::Material& m);

/// @brief The uvAnims and matConstAnims of parsed clip @p src, each with its vector track out of
///        @p decoded (the clip's own decoded blob) when the track resolves: the entries
///        ModelPreview::animClipUvs / animClipConsts hold for it.
void clip_material_tracks(const castlemist::model::AnimClip& src, const castlemist::granny::Anim& decoded,
                          std::vector<ModelUvAnimCPU>& uvs, std::vector<ModelMatConstAnimCPU>& consts);

/// @brief True when any of the lists of clip @p clip aims at material @p materialId or at one of
///        @p bindings' uvAnimIds: the material has clip-driven state to evaluate.
bool material_has_clip_anims(const std::vector<std::vector<ModelUvAnimCPU>>& clipUvs,
                             const std::vector<std::vector<ModelMatConstAnimCPU>>& clipConsts,
                             uint32_t materialId, const std::vector<ModelUvAnimBinding>& bindings);

/// @brief True when clip @p clip's uvAnim / matConstAnim tracks change value over the clip.
bool clip_material_has_motion(const std::vector<ModelUvAnimCPU>& uvs, const std::vector<ModelMatConstAnimCPU>& consts);

/// @brief True when any of @p clips (parsed, imports resolved or not) lists a uvAnim or a
///        matConstAnim: decoding the clips can move material state even without a rig.
bool clips_touch_materials(const std::vector<castlemist::model::AnimClip>& clips);

/// @brief The clip the rest state reads first: the one named "zeropose" (any case), the static
///        pose a geometry MODL embeds, or -1 when there is none.
int rest_clip_index(const std::vector<castlemist::granny::Anim>& clips);

/// @brief One clip vector track's four floats at @p seconds, as both renderers and the CLI's
///        `clips --material-anims` read it: @p initial without a track (@p hasTrack false),
///        else granny::sample of @p curve with @p seconds clamped to its last knot. The sampler
///        holds before the first knot but extrapolates a spline past the last, so the clamp is
///        what makes the value hold at the end. Components past the curve's dim keep @p initial.
void sample_clip_track(bool hasTrack, const castlemist::granny::Curve& curve, const float initial[4], float seconds,
                       float out[4]);

/// @brief The entry of a clip's @p consts that moves constant @p name of material @p materialId; null: none does.
const ModelMatConstAnimCPU* clip_constant(const std::vector<ModelMatConstAnimCPU>& consts, uint32_t materialId, std::string_view name);

/// @brief What the clips animate on one material, resolved once at model load
///        (build_clip_material_plan): the rest frame and, per clip, which of its entries
///        drive which of the material's targets. eval_clip_material(plan, ...) then only
///        samples the selected clip's own entries.
struct ClipMaterialPlan {
    /// @brief One UV target (a uvAnimId + type 3 / 4) and the UV sets it moves on @p axis
    ///        (0 = U, 1 = V): bit n of @p sets is TexTransform<n>.
    struct UvTarget {
        uint32_t uvAnimId = 0, type = 0;
        int axis = 0;
        uint8_t sets = 0;
    };
    /// @brief One clip entry that reaches a target: the entry's position in its clip's list
    ///        and the target it overwrites (UvTarget / ClipMaterialFrame::consts index).
    struct Ref {
        uint32_t entry = 0, target = 0;
    };
    ClipMaterialFrame rest;                  ///< The rest state (no clip selected).
    std::vector<UvTarget> uvTargets;         ///< Only the targets that drive a UV set.
    std::vector<std::vector<Ref>> uvRefs;    ///< Per clip: its uvAnims that reach a uvTargets entry.
    std::vector<std::vector<Ref>> constRefs; ///< Per clip: its matConstAnims that reach rest.consts.
    /// @brief Anything to apply: a driven UV set or an animated constant. A material whose
    ///        clips name only unknown uvAnim types has nothing (rest.unknownTypes counts them).
    bool animated() const { return !rest.empty(); }
};

/// @brief Resolves what the clips animate on one material (@p materialId, @p bindings).
///
/// Rest: every target any clip animates (a uvAnimId + type, or a constant of
/// @p materialId) takes the `initial` of clip @p restClip (rest_clip_index) when that clip
/// lists it, else of the first clip in file order that does. `initial` is per clip -- the value
/// a clip starts from or holds (499261's vines: 0 in zeropose, -0.5 in Open / Close, the
/// clips that leave the door open) -- so the rest state is a choice; zeropose is the game's
/// static pose (owner decision 2026-12-16).
/// UV targets reach the UV sets of @p bindings whose uvAnimId matches; a set whose textures
/// name different animated ids takes the first (ClipMaterialFrame::uvConflicts).
ClipMaterialPlan build_clip_material_plan(const std::vector<std::vector<ModelUvAnimCPU>>& clipUvs,
                                          const std::vector<std::vector<ModelMatConstAnimCPU>>& clipConsts,
                                          int restClip, uint32_t materialId,
                                          const std::vector<ModelUvAnimBinding>& bindings);

/// @brief The material's state for clip @p clip at @p seconds: @p plan's rest frame, then the
///        targets clip @p clip lists overwritten with its track at @p seconds
///        (sample_clip_track) or its own `initial` without a track. @p clip outside the plan's
///        clips (< 0 included) is the rest state. @p clipUvs / @p clipConsts are the lists
///        @p plan was built from. @p out's storage is reused.
void eval_clip_material(const ClipMaterialPlan& plan, const std::vector<std::vector<ModelUvAnimCPU>>& clipUvs,
                        const std::vector<std::vector<ModelMatConstAnimCPU>>& clipConsts, int clip, float seconds,
                        ClipMaterialFrame& out);

/// @brief build_clip_material_plan then eval_clip_material in one call (tests, one-off
///        evaluations). A renderer builds the plan once per material at load instead.
void eval_clip_material(const std::vector<std::vector<ModelUvAnimCPU>>& clipUvs,
                        const std::vector<std::vector<ModelMatConstAnimCPU>>& clipConsts, int restClip, int clip,
                        float seconds, uint32_t materialId, const std::vector<ModelUvAnimBinding>& bindings,
                        ClipMaterialFrame& out);

} // namespace castlemist::extract
