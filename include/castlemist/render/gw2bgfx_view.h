#ifndef CASTLEMIST_GW2BGFX_VIEW_H
#define CASTLEMIST_GW2BGFX_VIEW_H

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <windows.h>

#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2dat.h"

/// @file
/// @brief The "Game 1:1" surface -- a second, independent 3D view that draws a
///        model with Guild Wars 2's own shaders through the bgfx the client
///        itself vendors.
///
/// This does not replace castlemist::render. That renderer stays exactly as it
/// was: its own Direct3D 11 device, the map scene, instancing, picking, the
/// gizmo, particles, cloth, the skeleton, LOD selection and its GameShader mode.
/// This surface is a reference view to hold beside it -- same model, drawn the
/// way the client would draw it, so the two can be compared directly.
///
/// It owns a separate bgfx device on its own child window. bgfx is a process
/// singleton, so it is initialised once, lazily, the first time the view is
/// opened, and torn down at shutdown.
///
/// The model is loaded straight out of the archive by MFT index rather than
/// from an already-built ModelPreview, deliberately: the whole point of the view
/// is that nothing between the .dat and the draw call has been reinterpreted.
namespace castlemist::gw2bgfxview {

/// @brief Whether this build has the bgfx surface compiled in.
///
/// False when the tree was configured without external/bgfx. Callers should
/// hide the mode rather than fail: every other entry point below is safe to
/// call regardless and does nothing when this is false.
bool available();

/// @brief Creates the bgfx device against @p target_window. Idempotent.
/// @return false if bgfx could not initialise; last_error() says why.
bool initialize(HWND target_window);

void shutdown();

/// @brief Call from the surface window's WM_SIZE handler.
/// @return true when the size changed (the next render() resets the back buffer);
///         false for a same-size call or a zero size, which change nothing.
bool on_resize(int width, int height);

/// @brief Loads and frames one model.
/// @param mft_index Index into @p dat 's MFT list -- i.e. `baseId - 1`.
/// @return false and fills @p error if the entry is not a usable model, or when its
///         shaders declare more uniforms than bgfx has handles for (or one name as two
///         types); then nothing of it is loaded. `GW2_GAME11_UNIFORM_LIMIT=<n>`, read at
///         each call, lowers that budget to n handles, for testing the failure. A pass
///         whose shaders, program or buffers bgfx will not make is left out of an
///         otherwise good load, and last_status() counts it ("N passes not built").
bool set_model(Gw2Dat& dat, uint32_t mft_index, std::string& error);

/// @brief Stand-ins for the character armor atlas the game fills at runtime: a
///        material `diffuse` / `normal` slot naming fileId 0 samples these
///        instead of white. Taken by the next set_model(); nullptr clears one.
///        See ripper::build_armor_preview.
void set_atlas_textures(const ModelTextureCPU* diffuse, const ModelTextureCPU* normal);

/// @brief Uniform values, by bgfx uniform name, that win over every draw's own
///        material constants: the viewer's shader dyes (`hsmnt*`, see
///        ripper/shader_dye.h). Kept across set_model(); an empty map clears.
void set_uniform_overrides(const std::map<std::string, std::array<float, 4>>& values);

void clear_model();
bool has_model();

/// @brief Orbit deltas in radians. Pitch is unclamped: the camera basis is
///        derived from the angles, so it rolls through the poles.
void orbit(float d_yaw, float d_pitch);
/// @brief Multiplies the orbit radius (>1 pulls back).
void zoom(float factor);
void reset_view();

/// @brief Model-space orientation trim in degrees, applied before the
///        Z-up -> Y-up conversion.
///
/// The archive does not agree with itself about which way up a geoset sits:
/// props arrive upright, while a character's armour pieces are stored in a
/// bind-pose space whose root rotation lives in a skeleton this view does not
/// read, and arrive inverted. This is the manual correction -- (180,0,0) stands
/// such a model back up.
void set_rotation_trim(float x_deg, float y_deg, float z_deg);
void rotation_trim(float out_deg[3]);

/// @brief Draw every surface two-sided rather than honouring the effect's cull
///        bits. On by default.
///
/// The client suppresses culling per surface when the runtime material word has
/// bit 0x4000 set (`BgfxShader_SelectEffect` guards the cull OR with it). That
/// word is built at load time from data this view does not reconstruct, so it
/// reads zero here -- meaning no surface is ever two-sided and every effect's
/// cull applies. `shaderPassFlags` bit 0 is set on essentially every GW2 effect,
/// so that is CULL_CCW on everything, and GW2's single-sided sheet geometry
/// (capes, tabards, skirts, hair cards) disappears when viewed from its back
/// side -- most obviously when orbiting underneath a character.
///
/// Turning this off restores true 1:1 culling, with that caveat.
void set_force_two_sided(bool on);
bool force_two_sided();

/// @name Animation
///
/// The surface poses the model's rig with its own embedded Granny clips and
/// hands the result to the game's vertex shaders as `grbones` -- the engine's
/// own bone-palette uniform, `mat4[255]`, global param index 115 in
/// `GrGetGlobalParamIndex`'s table. Nothing here reimplements the skinning: the
/// game's skinned vertex shader does it, exactly as the client would.
///
/// The clip list mirrors castlemist::render's for the same model, index for
/// index, so ONE clip selection in the UI can drive both views and the two stay
/// comparable frame by frame. A model whose MODL carries no rig (armour pieces
/// bind to a skeleton the character assembly supplies at runtime, and it is not
/// referenced from the piece) reports zero clips and draws unskinned.
/// @{

/// @brief Whether the loaded model resolved a rig -- inline or via the SKEL
///        chunk's external `fileReference`. False means the animation calls
///        below are all no-ops.
bool has_skeleton();

/// @brief Bones in the resolved rig, or 0. Only meaningful for diagnostics: the
///        palette is indexed per geoset, not by this.
int skeleton_bone_count();

int animation_count();
const char* animation_name(int clip_index);
float animation_duration(int clip_index);

/// @brief Which file a clip came from: 0 for the model's own ANIM chunk, else
///        the fileId of an imported animation bank
///        (`ModelFileAnimationBank.imports`). Most rigged models keep only a
///        zeropose locally and import the rest, so this is usually non-zero.
uint32_t animation_bank_file(int clip_index);

/// @brief Clips of the loaded model whose Granny blob was malformed and so are
///        not among the animation_count() playable ones (granny_clips.hpp).
///        Each message is one line: "clip 0x<token> (bank <id>): <fault>". The
///        first is also appended to last_status().
int malformed_clip_count();
const std::string& malformed_clip_message(int index);

/// @brief Selects a clip. -1 = bind pose, which uploads an identity palette and
///        so leaves every vertex where the archive put it.
void set_animation(int clip_index);
int current_animation();

/// @brief Scrub to an absolute time in seconds. Wrapped into the clip's
///        duration at sample time, so a value past the end is not an error.
void set_anim_time(float seconds);
float anim_time();

/// @brief Advance `anim_time` from the frame clock inside render().
void set_playing(bool playing);
bool is_playing();

/// @brief Whether playback would actually change the picture.
///
/// True only when playing AND a clip is selected AND a rig resolved. Callers
/// driving a repaint timer should gate on this rather than ::is_playing: this
/// surface paints on the UI thread, so a repaint that cannot change anything
/// still costs a frame and makes the whole window feel unresponsive.
bool is_animating();

/// @brief How many of this model's draws the game would skin, i.e. carry both
///        blend weights and blend indices and resolved against the rig.
///        Zero on an unrigged model even when clips exist.
int skinned_draw_count();
/// @}

/// @brief Draws and presents one frame. Cheap no-op when no model is loaded.
void render();

/// @brief Renders until bgfx hands back the frame, and writes it to @p path as a
///        32-bit BMP. The headless check behind `GW2_GAMESHOT`.
/// @return False when the view is not initialised, no frame came back, or the file
///         could not be written in full (then it is removed).
bool save_screenshot(const char* path);

/// @brief Bakes every material of the currently loaded model (see set_model())
///        into a flat UV-space texture, using this view's own real GW2
///        shaders/programs/textures, and writes the result into `model`'s
///        matching material (correlated by `ModelMaterialCPU::index`, which
///        this view's geosets carry as the same MODL material index).
///
/// This is the one place this view touches a ModelPreview at all -- see the
/// file comment on why that is normally deliberately avoided. It exists
/// because the exporter needs GW2's real combined shader output as a portable
/// texture, and this view already draws that output correctly (verified
/// against real captures), where castlemist::render's own DXBC "Shader" mode
/// is a hand-translated reimplementation that does not always match it.
///
/// Renders each material's geometry with every position-related uniform
/// (World/View/WorldView/ViewProjection) forced to identity and each vertex's
/// own UV0 substituted for its position, so whatever the real pixel shader
/// computes lands at that UV's texel -- see material_bake.h (castlemist::render)
/// for the fuller rationale; this is the same technique, run through bgfx
/// instead of hand-built Direct3D 11 state.
///
/// Must be called on the UI thread (same constraint as every other entry
/// point here): it issues bgfx calls, including a few extra bgfx::frame()
/// calls per material to drive the (necessarily frame-delayed) texture
/// readback bgfx requires.
///
/// @param model Modified in place. Must be the SAME model currently loaded
///        here via set_model() -- the caller typically loads it into this
///        view specifically to bake it, then discards that load.
/// @return true if at least one material was baked.
bool bake_model_textures(ModelPreview& model);

/// @brief Like bake_model_textures(), but for materials whose own UVs have no
///        meaningful "flatten to one texture" reading -- a trim sheet tiled
///        far outside [0,1], reused (unwrapped once each) across many
///        unrelated parts of the mesh. bake_model_textures() rasterizes by
///        the mesh's OWN uv0, so on a trim-sheet material almost none of the
///        geometry lands inside the render target at all.
///
/// Generates a brand-new, non-overlapping UV layout per material with
/// xatlas (external/xatlas), one shared atlas texture per material combining
/// every geoset that uses it, and rasterizes the real GW2 shader output into
/// that new UV space instead -- the mesh's original uv0 is kept as a real
/// vertex attribute so the shader still samples the source trim sheet
/// correctly; only the OUTPUT position (and therefore where a texel lands in
/// the new atlas) changes. Replaces each affected ModelMeshCPU's vertices
/// (position/normal preserved, seams duplicated as xatlas requires; the
/// tangent frame rebuilt from the new UVs) and indices with the new
/// atlas-mapped geometry, each affected material's diffuseTex with the newly
/// baked texture, and its normalTex with the normal map re-expressed in that
/// new frame (render/detail/atlas_resample.h, bake_normal_map) -- unlike
/// bake_model_textures(), this changes exported topology, not just pixels.
/// Materials with no real shader available (see bake_model_textures's own
/// per-material fallback) are left completely untouched: original mesh,
/// original UVs, original texture.
///
/// @param model Modified in place, same calling convention as
///        bake_model_textures().
/// @param resolution Output atlas size in texels (one side; atlases are
///        square). A material whose unwrap does not fit -- xatlas splits into
///        more than one sub-atlas -- keeps only the first; see the .cpp.
/// @param onlyMaterials When non-null, bake only materials whose
///        ModelMaterialCPU::index is in this set -- everything else is left
///        completely untouched (original mesh, UVs, texture), exactly like a
///        material with no real shader available. Baking is a one-way trip
///        (see this function's own doc comment above), so the caller
///        (do_export_gltf_model_atlas, via show_bake_select_dialog) lets the
///        user opt specific materials out rather than forcing all-or-nothing.
///        Null (the default) bakes every material that can be.
/// @return true if at least one material was baked.
bool bake_model_atlas(ModelPreview& model, uint32_t resolution = 2048,
                      const std::set<uint32_t>* onlyMaterials = nullptr);

/// @brief Human-readable summary of the last load ("9 draws from 9 geosets"),
///        or the reason it failed. Shown in the UI's status text.
const std::string& last_status();

} // namespace castlemist::gw2bgfxview

#endif // CASTLEMIST_GW2BGFX_VIEW_H
