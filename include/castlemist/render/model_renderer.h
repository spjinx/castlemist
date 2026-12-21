#ifndef GW2_MODEL_RENDERER_H
#define GW2_MODEL_RENDERER_H

#include <windows.h>

#include "castlemist/extract/entry_extractor.h" // ModelPreview

/// Direct3D 11 orbit-camera viewer for GW2 .modl models. Its own device +
/// swapchain + depth buffer, bound to a dedicated child window (a sibling of the
/// castlemist::gfx image surface). Shaders are our own runtime-compiled HLSL (ported from
/// tools/viewer/gw2viewer.cpp) -- NOT the game's DXBC blobs.
namespace castlemist::fxsim { class Sim; }

namespace castlemist::render {

enum class RenderMode {
    Full,      // albedo * lambert + normal maps + effect blending (reconstructed HLSL)
    Plain,     // untextured flat lambert (no textures, white)
    Wireframe, // wireframe, untextured
    GameShader, // the GAME's own bgfx DXBC shaders per material (from the AMAT package)
};

bool initialize(HWND target_window);
void shutdown();
/// Resizes the swap chain and its targets only when the size changed: true when it
/// did (the caller then renders), false for a same-size call, a zero size or no
/// swap chain, which leave the buffers and the frame alone.
bool on_resize(int width, int height);

/// Uploads a model (vertex/index buffers + per-material textures) and frames it.
void set_model(const ModelPreview& model);
void clear_model();

/// Re-uploads the current model's material textures (reconstruction and game
/// shader) from @p model -- the same model set_model() took, with its textures
/// or material texture choices changed (e.g. re-dyed armor). Geometry, camera,
/// gizmo and animation state are left alone.
void refresh_model_materials(const ModelPreview& model);

/// Swaps in @p mat's material constants (GameMaterial::vsConsts / psConsts) for
/// the current model's game-shader material of the same index, without
/// rebuilding anything: the constant buffers are refilled every frame. For live
/// uniform edits; false when that material has no game shader built.
bool set_game_material_constants(const GameMaterial& mat);

/// --- map / multi-model scene -----------------------------------------------
/// Map content layers (each independently toggleable).
enum SceneLayer {
    LAYER_PROP = 0, LAYER_TERRAIN = 1, LAYER_COLLISION = 2, LAYER_ZONE = 3,
    LAYER_WATER = 4, LAYER_NAVMESH = 5, LAYER_COUNT = 6
};

/// One placed model instance: which model (index into the models vector) at a
/// world position/rotation(Euler radians)/uniform scale, tagged with its layer.
struct SceneInstance {
    int model = 0;
    float pos[3] = {0, 0, 0};
    float rot[3] = {0, 0, 0};
    float scale = 1.0f;
    int layer = LAYER_PROP;
};

/// Uploads a set of unique models + a list of instances, and renders them all at
/// their world transforms (a coordinated map scene) with the orbit camera. The
/// same surface/camera controls as the single-model path apply.
void set_scene(const std::vector<ModelPreview>& models, const std::vector<SceneInstance>& instances);
/// Appends more models + instances to the current scene (for lazily-added layers
/// like zone models); instance.model is relative to the appended models list.
void add_scene_models(const std::vector<ModelPreview>& models, const std::vector<SceneInstance>& instances);
void clear_scene();
bool scene_active();

/// A loaded map and a single-model preview coexist: previewing a model no longer
/// tears the map down, it just takes the surface. These pick which one is drawn,
/// so returning to the map costs nothing (no re-extract, no re-upload).
/// Previewing a model hands the surface to the model.
void set_scene_shown(bool on);
bool scene_shown();

/// Builds the real GAME (bgfx DXBC) materials for the current map scene from a set
/// of ModelPreviews whose game shaders were extracted (want_game). `models` is
/// index-aligned with the models passed to set_scene (props/terrain/collision).
/// Call this after augmenting the map's models with game shaders to enable the map
/// "Shader" render mode. Idempotent. Zone models added via add_scene_models keep
/// the reconstruction fallback. scene_game_ready() reports whether any built.
void build_scene_game_materials(const std::vector<ModelPreview>& models);
bool scene_game_ready();

/// --- map instance picking + inset preview -----------------------------------
/// Picks the map prop under a surface pixel (screen-space nearest hit); returns the
/// scene model index or -1. set_scene_focus shows that model in a small inset panel
/// overlaid on the bottom-right of the map surface (the inset shares the scene
/// orbit). set_show_focus toggles the inset; scene_focus() is the current pick.
int pick_scene_instance(int sx, int sy);
void set_scene_focus(int model_index);   // -1 clears the pick
int scene_focus();
void set_show_focus(bool on);
bool show_focus();

/// Per-layer render visibility (default: prop + terrain on, collision + zone off).
void set_layer_visible(int layer, bool visible);
bool layer_visible(int layer);

void set_mode(RenderMode mode);

/// --- per-submesh LOD + texture-size selection (single-model path) -----------
/// GW2 meshes carry LOD0 (full detail) plus optional lower-detail LOD index sets
/// over the same verts. These let the UI pick which LOD each submesh draws and
/// whether it samples the full or half-res ("reduced") texture. `sub < 0` targets
/// every submesh (the global/overall control); a specific index overrides one.
int submesh_count();
const char* submesh_label(int i);   // e.g. "mesh 0 (mat1, 2080 tris, 3 LODs)"
/// The file's name for submesh i, whole (shown_mesh_name, model_types.h: "bike  sets m",
/// "rig  shield01"); "" when the file names no mesh there. The UI decodes it into a label.
const char* submesh_mesh_name(int i);
int submesh_lod_count(int i);       // number of LODs available for submesh i (>=1)
int max_lod_count();                // max LOD count across all submeshes
void set_submesh_lod(int sub, int lod);
int submesh_lod(int i);
void set_submesh_tex_reduced(int sub, bool reduced);
bool submesh_tex_reduced(int i);

/// Highlights one submesh in the 3D preview with a bright wireframe overlay,
/// so a submesh picked in the UI (e.g. the submesh combo) is visually
/// identifiable in the render, not just by name. -1 = no highlight. An
/// out-of-range index (e.g. left over from a previously loaded model) is
/// treated as -1 rather than left dangling. A submesh the LOD view does not draw
/// at the shown level (submesh_visible false) is not outlined.
void set_highlight_submesh(int sub);
int highlight_submesh();

/// --- colour-by debug view (single-model path, src/render/debug_view.cpp) ----
/// Draws every submesh in one flat, lightly shaded colour per submesh, per material
/// or per UV island instead of its shading, in whichever display mode is up (Full,
/// Plain, Wireframe, Shader). Where one mesh, material or UV chart ends and the next
/// begins is where seams hide; a mirrored UV half reads as its own island. Colours
/// come from the index alone (render/debug_colors.h), so they are the same on every
/// load. Off by default: off, render() takes no branch of its own and builds nothing,
/// not even its shaders (compiled the first time a mode is picked). UV islands are
/// worked out the first time they are asked for on a model (a read back of its index
/// buffer); the other modes need nothing extra. Map scenes and the "Game 1:1" surface
/// are not covered.
/// What it draws is the rest mesh skinned to the current pose by the bone palette, as
/// the reconstruction shader skins it, and nothing of the cloth: no live cloth
/// deformation, no simulated cloth proxy, and the static pieces file-driven cloth hides
/// are drawn. Around cloth, seams can sit apart from where the shaded view has them. If its shaders do not compile, or the UV islands cannot be built, the model
/// keeps its ordinary shading and the legend says the colouring is unavailable.
enum class ColorBy { Off = 0, Submesh = 1, Material = 2, UvIsland = 3 };
void set_color_by(ColorBy by);
ColorBy color_by();
/// One legend row: the colour, the index it stands for and what it is. A row without a
/// swatch is a note: "N more" at the end of a long list, or why there are no colours.
struct ColorByRow {
    uint32_t index = 0;
    uint8_t r = 0, g = 0, b = 0;
    bool swatch = true;
    /// "mesh 0 (mat1, 2080 tris)", "material 1 - meshes 0, 2", "island 4 - mesh 1, 96 tris, mirrored";
    /// with the LOD row shown, each ends in the levels it is drawn at ("- LOD 0, LOD 1").
    std::string name;
};
/// The rows the shell's legend asks for (and the GW2_COLORBY shots write).
inline constexpr size_t kColorByLegendRows = 64;
/// What the current mode colours, in index order, for what is drawn now: the shown LOD
/// level, or with the LOD row shown (set_lod_side_by_side) every copy in it, each colour
/// once with the levels it appears at. At most @p max_rows rows, then one row "N more"
/// without a swatch. Empty when off; one row without a swatch when the colouring is
/// unavailable (see above).
std::vector<ColorByRow> color_by_legend(size_t max_rows = kColorByLegendRows);
/// Changes whenever the legend may have (a mode, model, LOD level or LOD row change);
/// one constant value while the mode is off, so a caller polling it does nothing then.
uint64_t color_by_generation();
/// Pins the game shaders' Time uniform (animated materials) to @p seconds and stops clip
/// playback and the particle effects advancing; a negative value goes back to the wall
/// clock (the default). For shots that must match exactly.
void set_time_pin(float seconds);

/// --- LOD view (castlemist/extract/model_lod_view.h) -------------------------
/// The model's levels, shown one at a time: "LOD 0".."LOD n-1" draw the ordinary
/// meshes at that index set, "Far stand-in" / "Far stand-in 2" draw only the
/// model's stand-in meshes (ModelMeshDataV66.flags 0x4 / 0x1). A freshly loaded
/// model shows its first level -- LOD 0, the full-detail meshes without the
/// stand-ins -- so two levels never sit on top of each other. A model without
/// stand-ins offers the same LOD 0..n-1 the per-submesh selector always did.
int lod_level_count();              // >= 1 once a model is loaded
const char* lod_level_label(int i); // "LOD 0", "Far stand-in", ...
/// Shows level @p level alone (clamped); resets every submesh's own LOD pick to it.
void set_lod_level(int level);
int lod_level();
/// Whether submesh @p i is drawn at the shown level (false: a stand-in at LOD k, an
/// ordinary mesh at a stand-in level, or out of range).
bool submesh_visible(int i);
/// Triangles level @p i draws (0 out of range or before a model).
int lod_level_triangles(int i);
/// Whether level @p i draws exactly what level i - 1 does (false for level 0).
bool lod_level_same_as_previous(int i);
/// Two levels or more, every one drawing what the one before does: side by side would
/// show identical copies (extract::lod_view_levels_identical).
bool lod_levels_identical();
/// Side by side: draws every level at once in a row along the screen's x axis, left
/// to right in lod_level_label order (LOD 0, the most detailed, on the left), each
/// copy's width as drawn plus a quarter of it apart -- the width of the model's box
/// through the object transform and the orbit, so the row re-spaces as the model
/// turns -- with the camera fitted so the whole row is in the frame at the default
/// zoom. The skeleton overlay is drawn on every copy. Off again for every model
/// set_model loads.
void set_lod_side_by_side(bool on);
bool lod_side_by_side();

/// Toggles the reconstructed deferred light pre-pass used by GameShader mode (real
/// directional shading through the game's DXBC materials). Off = flat light-buffer
/// stand-in (the old look). Takes effect on the next render; no model reload needed.
void set_lightprepass(bool on);
bool lightprepass();

/// Overall light intensity for the Full/Plain reconstruction shading (multiplies the
/// multi-directional environment light). 1.0 = balanced default; UI "Light" slider.
void set_light_intensity(float v);
float light_intensity();

/// Camera-following "headlight" for the single-model view: when on, the key light
/// (reconstruction) and the game SH sun (Shader mode) point from a camera-relative
/// direction, so the viewer-facing side stays lit however the model is orbited.
/// The angle slider [0..1] swings it from directly behind the camera (0 = brightest
/// front) up and over the model (1 = grazing / dark front). Map scenes are
/// unaffected (they keep their real env sun).
void set_light_follow(bool on);
bool light_follow();
void set_light_angle(float v);   // 0..1
float light_angle();

/// Light a lone model/skin with GW2's OWN preview rig -- the fixed 8-light studio
/// setup its Equipment Preview and paper-doll windows use (the game does not light
/// those from the map either; it builds a private scene and forces this rig plus a
/// constant backlight). Reproduced from the client and verified against a capture
/// to 2e-5, so it is the game-accurate answer for a single model rather than a
/// tuned approximation. Feeds both the forward GameShader materials and the
/// deferred light pre-pass, so the two stay consistent.
///
/// ON by default. Only applies when no map env rig is active -- map scenes keep
/// their real `env` chunk lighting. Turn it off to fall back to the previous
/// hand-calibrated daylight stand-in.
void set_preview_rig(bool on);
bool preview_rig();

/// Environment lighting rig for the GameShader (real DXBC) path: drives the sun +
/// SH-ambient uniforms of the game's own lighting shader from a real map's `env`
/// chunk (MapEnvRig), so a model/skin is lit by e.g. Lion's Arch's actual light
/// instead of the hardcoded daylight stand-in. Setting a present rig applies it
/// immediately; clear() reverts to the default. A map scene applies its own rig
/// automatically. rig.present==false is treated as clear().
void set_environment_rig(const MapEnvRig& rig);
void clear_environment_rig();
bool environment_rig_active();

/// --- Blender-style interactive transform gizmo (single-model path) ----------
/// A draggable gizmo edits an object transform (translate / rotate / scale)
/// applied to the model on top of the orbit view. A ground grid + colored world
/// axes (X red, Y green, Z blue) give spatial reference. In Rotate mode the gizmo
/// shows tri-axis rings; Translate shows arrows; Scale shows boxed axes.
enum class GizmoMode { None = 0, Translate = 1, Rotate = 2, Scale = 3 };
void set_gizmo_mode(GizmoMode m);
GizmoMode gizmo_mode();
void set_show_grid(bool on);
bool show_grid();

/// The editable object transform (pivot = model center). Rotation is Euler degrees
/// (X,Y,Z), scale is per-axis. reset restores identity (pos 0, rot 0, scale 1).
void get_object_transform(float pos[3], float rot_deg[3], float scale[3]);
void set_object_transform(const float pos[3], const float rot_deg[3], const float scale[3]);
void reset_object_transform();

/// Mouse interaction, in model-surface client pixels. `gizmo_pick` hit-tests
/// without changing state (returns the hovered axis 0=X/1=Y/2=Z, 3=center/plane,
/// or -1). `gizmo_begin` grabs a handle if one is under the cursor (returns true
/// when grabbed, so the host suppresses orbit). `gizmo_update` applies the drag,
/// `gizmo_end` releases. `gizmo_active` is true while a handle is held.
int  gizmo_pick(int sx, int sy);
bool gizmo_begin(int sx, int sy);
void gizmo_update(int sx, int sy);
void gizmo_end();
bool gizmo_active();
void set_gizmo_hover(int axis);   // -1 = none; drives handle highlight

/// --- baked particle / light effects (MODL cloudData + lightData) -----------
/// Fire/spark/glow emitters and effect lights baked into the model. They run on
/// their own spawn timers so they animate on an idle model. When the current
/// model has effects, the host should keep pumping render() (WM_TIMER) so the
/// animation advances. Toggle hides/clears them.
void set_show_effects(bool on);
bool show_effects();
bool has_effects();   // true if the current model carries any clouds/lights
void effect_stats(int& clouds, int& emitters, int& lights, int& live); // debug counts
// Particle Browser hooks (docs/superpowers/specs/2026-10-29-particle-browser-design.md). The
// sim stays the renderer's; it keeps no stats history (the browser runs its own copy for those).
const castlemist::fxsim::Sim* effect_sim();        // nullptr without effects
uint64_t effect_generation();                      // +1 per model capture (not per restart / seek)
void restart_effects(uint32_t seed);               // from t = 0 with this seed
void set_effect_solo(const std::vector<bool>& mask); // per SimInput emitter; size mismatch = draw all
void set_effect_time(float seconds);               // exact seek (re-run at 1/60 s)
void set_effect_speed(float factor);               // playback rate, clamped 0.05..8
void set_effects_paused(bool paused);

/// --- live cloth simulation (single-model reconstruction path) ---------------
/// Runs the reverse-engineered GW2 cloth solver on the current mesh: the top band
/// (GW2 Z-up) is pinned and the rest drapes under gravity + optional wind, with
/// constraint relaxation + real index-buffer normals. Draws into a dynamic vertex
/// buffer each frame, so the host should keep pumping render() while it's on.
/// (The MODL struct template doesn't expose the real ModelClothData chunk yet, so
/// this simulates the whole mesh with an auto-pinned edge rather than the game's
/// authored cloth pieces.) No effect in GameShader/map modes.
void set_cloth_enabled(bool on);
bool cloth_enabled();
bool has_cloth();                       // true when the current model can be simulated
void set_cloth_wind(float x, float y, float z);
/// Debug/verification: how far the mesh has deformed from its rest pose. verts =
/// simulated vertex count, locked = pinned (anchor) count, maxDisp/meanDisp =
/// max/mean per-vertex displacement from rest (0 until the sim has stepped).
void cloth_stats(int& verts, int& locked, float& maxDisp, float& meanDisp);

/// Toggles the bind-pose skeleton overlay (bones drawn as lines + joint crosses,
/// on top of the mesh). No effect on models without an inline rig.
void set_show_skeleton(bool show);
bool has_skeleton();

/// --- animation / posing ---------------------------------------------------
/// The skeleton overlay can be posed from a decoded Granny clip. Clip index -1 =
/// bind pose. Setting a clip or time re-poses the rig (bones with no matching
/// animation track keep their bind local transform). Playback advances the clip
/// time on each render() when playing (wrapping at the clip duration).
int  animation_count();               // number of decoded clips on the current model
const char* animation_name(int i);    // clip name (e.g. "zeropose"); "" if out of range
float animation_duration(int i);      // clip duration in seconds
bool animation_has_motion(int i);     // true if clip i has real keyframed motion (not a static zeropose)
int  first_motion_animation();        // first clip index with real motion, or -1 if none
void set_animation(int clip_index);   // -1 = bind pose
int  current_animation();             // active clip index (-1 = bind)
void set_anim_time(float seconds);    // scrub to an absolute time
float anim_time();                    // current playback time
void set_playing(bool playing);
bool is_playing();
/// @brief Replaces the clips of the model on show by @p model's (animClips, animClipUvs,
///        animClipConsts), back to the bind pose and paused. The rig, the meshes and the
///        textures stay as set_model() loaded them: the animation viewer swaps one clip in
///        at a time this way, without a re-upload.
void set_model_clips(const ModelPreview& model);
/// Shader mode is showing a material that scrolls its UVs (texTransforms): the pane
/// needs the animation tick even with playback, cloth and effects off.
bool has_scrolling_materials();

/// Orbit / zoom, in the same feel as the reference viewer.
void orbit(float delta_yaw, float delta_pitch);
void zoom(float factor);
void reset_view();

void render();

/// Debug: save the current rendered frame to a 24-bit BMP (for headless checks).
void save_screenshot(const char* path);

} // namespace castlemist::render

#endif // GW2_MODEL_RENDERER_H
