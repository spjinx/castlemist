#ifndef GW2_MODEL_RENDERER_H
#define GW2_MODEL_RENDERER_H

#include <windows.h>

#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/entry_extractor.h" // ModelPreview
#include "castlemist/extract/skeleton_nodes.h"
#include "castlemist/native/granny_pose.hpp"  // MixLayer, PoseMixer
#include "castlemist/render/clip_run.h"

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
/// Starts compiling the shaders of this view and the picture view on other threads, so that
/// initialize() on the window's thread finds them ready. Optional; call it as early as possible.
void prepare_shaders();
void shutdown();

/// The graphics device was taken away (driver update, sleep, reset): nothing is drawn until
/// recover_device().
bool device_lost();
/// The device is Windows' software one, not the graphics card's.
bool drawn_in_software();
/// Starts over on a new device: @p on_show (null: no model) is put up again with the clip, camera
/// and every setting as they were. A map scene (set_scene) is not. False when there is no new
/// device; the view then draws nothing, and this may be called again later.
bool recover_device(HWND window, const ModelPreview* on_show);
/// Resizes the swap chain and its targets only when the size changed: true when it
/// did (the caller then renders), false for a same-size call, a zero size or no
/// swap chain, which leave the buffers and the frame alone.
bool on_resize(int width, int height);

/// Uploads a model (vertex/index buffers + per-material textures) and frames it.
///
/// A mesh with blend shapes (ModelMeshCPU::morphs) is drawn with them on, at their default
/// weights, as the glTF writer gives them to a viewer.
void set_model(const ModelPreview& model);
/// The same file with another of its sets of materials: puts @p model up in place of the one on show,
/// and the camera, the clip, the pose and what the user picked stay as they are.
void swap_model(const ModelPreview& model);
/// Replaces @p count of the shown model's vertices from vertex @p first on (counted over its
/// meshes in order), in every display mode, posed or not: another blend of its blend shapes.
/// The camera, the clip and the materials stay. False when the model has no such vertices.
bool update_vertices(size_t first, const GVertex* vertices, size_t count);
/// Goes up with every set_model(): update_vertices() changes made before it are gone.
uint64_t model_generation();
/// Lays a square picture (RGBA) on the ground under the model on show, in the classic view: a capture point's
/// ring. Its size is ours. Side 0 takes it away; so does the next model.
void set_ground_picture(int side, std::vector<uint8_t> rgba);
bool has_ground_picture();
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
int submesh_vertices(int i, int lod);   // vertices submesh i draws at `lod`; 0 for a LOD it does not have
int max_lod_count();                // max LOD count across all submeshes
void set_submesh_lod(int sub, int lod);
int submesh_lod(int i);
void set_submesh_tex_reduced(int sub, bool reduced);
bool submesh_tex_reduced(int i);

/// --- parts (src/render/part_view.cpp) ---------------------------------------
/// A part is a submesh. The selected clip shows and hides parts at the playhead (with none, as
/// the "zeropose" clip starts); a part the user picked stays as picked until reset_parts() or
/// another model. A hidden part is left out of every mode's draw. The view only: exports take
/// nothing from here. The LOD view decides on its own, and a part is drawn when both agree.
/// part_slot is the mesh's place in the file's list: the same number names it in Game 1:1.
uint32_t part_slot(int sub);
bool part_shown(int sub);
/// 1 = the part is drawn now, 0 = listed but not drawn (the clip or the user hides it, or it is a
/// far copy, which the user can tick on), -1 = not at the shown level.
int part_state(int sub);
bool part_far_copy(int sub);   ///< a far stand-in of a model that has ordinary parts too
bool part_picked(int sub);
void set_part_shown(int sub, bool on);
void reset_parts();

/// --- blend shapes (src/render/shape_view.cpp) -------------------------------
/// The selected clip (or the mix) moves the shapes of the file on show, in every display mode.
/// A shape held by hand keeps its weight, whatever the clip says, until release_shapes() or
/// another model. `name` as FileShapes::Shape::name (extract/clip_shapes.h).
bool has_clip_shapes();   ///< the model on show has some
void hold_shape(const std::string& name, float weight);
void release_shapes();
float shape_weight(const std::string& name);   ///< as last drawn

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
/// the reconstruction shader skins it, with the cloth at rest also while it moves in the
/// shaded view. If its shaders do not compile, or the UV islands cannot be built, the model
/// keeps its ordinary shading and the legend says the colouring is unavailable.
///
/// NormalMap and WorldNormal show normals instead. NormalMap: each material's normal map as its
/// own game shader reads it (same UVs, scrolling and cutout), or at the first UV set when it has
/// no game shader; a surface without a normal map is grey. WorldNormal: the direction each pixel
/// faces with that map applied, in the model's own axes, so the colours stay put while the view
/// turns: red +X, green +Y, blue up.
enum class ColorBy { Off = 0, Submesh = 1, Material = 2, UvIsland = 3, NormalMap = 4, WorldNormal = 5 };
inline constexpr int kColorByCount = 6;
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
/// --- alpha cutoff (Shader mode, single model; src/render/normal_view.cpp) ----
/// A cutout material leaves out every pixel whose texture alpha is below its cutoff (0.25 in
/// nearly all of them). set_alpha_cutoff(0..1) moves that number for every material whose own
/// shader has such a test, in this view only: the model, its textures and every export keep
/// theirs. A negative value gives each material its own back, which is also what a newly loaded
/// model starts with.
enum class CutoffState {
    Ok,          ///< at least one material's cutoff can be moved
    NoShaders,   ///< no material of the model has a game shader
    NoCutout,    ///< no material of the model uses cutout
    Fixed,       ///< cutouts there are, but none is a plain alpha test
};
CutoffState alpha_cutoff_state();
void set_alpha_cutoff(float value);
float alpha_cutoff();       ///< what was set, or -1
float alpha_cutoff_own();   ///< the first cutout material's own cutoff; 0.25 without one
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

/// What the view draws of the model now: the shown LOD level with each submesh's own pick,
/// or with the LOD row on every copy in it.
struct ShownNumbers {
    long long vertices = 0;   ///< the vertices the drawn triangles use, each once per mesh
    long long triangles = 0;
    int uvSets = 0;           ///< the most UV sets a drawn mesh stores
};
ShownNumbers shown_numbers();
/// From the camera to the point it looks at (the model's centre), in game units; 0 before a model.
float camera_distance();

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
/// Swings the followed light left or right about the model's up axis, degrees
/// (-180..180, 0 = from the camera). Only while light_follow() is on.
void set_light_turn(float degrees);
float light_turn();
/// Shader mode: turns the whole studio rig (set_preview_rig) about the vertical (-180..180
/// degrees) and raises or lowers it (-90..90). 0 and 0 is the game's own light. Not while
/// light_follow() is on. gw2bgfxview::set_rig_turn is the same for Game 1:1.
void set_rig_turn(float turn, float height);
/// Ambient scale (0..3, 1 = as built): the Full/Plain ambient and the Shader mode SH
/// ambient. The tool previews' light controls; the main view keeps 1.
void set_ambient(float v);
float ambient();
/// The sun's strength in Shader mode (0..4, 1 = as the rig builds it).
void set_sun_scale(float v);
float sun_scale();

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
/// Moves the model's own cloth (ModelPreview::clothPieces, already among its meshes at
/// rest: extract/cloth_mesh.h) with the reverse-engineered GW2 cloth solver: pinned as
/// the file says, under gravity + optional wind. Only those meshes move, each still a part
/// of its own; off puts them back at rest. A model with no cloth gets a demo: its whole
/// mesh hangs from its top band. Draws into a dynamic vertex buffer each frame, so the host
/// should keep pumping render() while it's on. No effect in GameShader/map modes: at rest there.
void set_cloth_enabled(bool on);
bool cloth_enabled();
bool has_cloth();                       // true when the current model can be simulated
void set_cloth_wind(float x, float y, float z);
/// Debug/verification: how far the mesh has deformed from its rest pose. verts =
/// simulated vertex count, locked = pinned (anchor) count, maxDisp/meanDisp =
/// max/mean per-vertex displacement from rest (0 until the sim has stepped).
void cloth_stats(int& verts, int& locked, float& maxDisp, float& meanDisp);

/// Toggles the bind-pose skeleton overlay (bones drawn as green lines + joint crosses,
/// attach points as orange crosses, on top of the mesh). No effect on models without an inline rig.
void set_show_skeleton(bool show);
bool has_skeleton();
/// Also draws the nodes that are neither a bone nor an attach point (extract/skeleton_nodes.h),
/// in grey. Off at first; kept from model to model.
void set_show_skeleton_helpers(bool show);
bool show_skeleton_helpers();
/// How many of the current model's joints are of each kind; zeros without a rig.
castlemist::extract::RigNodeCounts skeleton_nodes();

/// --- animation / posing ---------------------------------------------------
/// The skeleton overlay can be posed from a decoded Granny clip. Clip index -1 =
/// bind pose. Setting a clip or time re-poses the rig (bones with no matching
/// animation track keep their bind local transform). Playback advances the clip
/// time on each render() when playing (wrapping at the clip duration).
int  animation_count();               // number of decoded clips on the current model
const char* animation_name(int i);    // clip name (e.g. "zeropose"); "" if out of range
float animation_duration(int i);      // clip duration in seconds
bool animation_has_motion(int i);     // true if clip i has real keyframed motion (not a static zeropose)
/// The clip Play starts with: the first with real motion, -1 when none has. Of the first
/// @p own clips (the model's own; the ones borrowed from shared banks follow them) one that
/// moves bones goes before one that only fades or hides the model.
int  first_motion_animation(int own = 0);
void set_animation(int clip_index);   // -1 = bind pose
int  current_animation();             // active clip index (-1 = bind)
/// Plays the run's clips in a row, from the first one's start. current_animation() goes along;
/// after a run that does not repeat, playback is off and the last pose stays. set_animation(),
/// new clips and another model end it.
void play_clip_run(const ClipRun& run);
/// What is left of it, the clip on show first; empty when none plays.
const ClipRun& clip_run();
void set_anim_time(float seconds);    // scrub to an absolute time
/// Several clips at once (granny::composeMix): from begin to end the mix poses the rig, whatever
/// clip is selected. The caller owns the clock and says after each step what plays, how strong
/// and how far. Another model ends it.
using ClipParts = std::shared_ptr<const std::vector<castlemist::extract::ClipVisTracks>>;   ///< by clip: what it shows and hides
void begin_pose_mix(castlemist::granny::PoseMixer::Clips clips, ClipParts parts = {});
void set_pose_mix(const std::vector<castlemist::granny::MixLayer>& layers, float yaw_radians, float pitch_radians,
                  float roll_radians = 0.0f);
void end_pose_mix();
/// Whether a mix poses the model on show: false after its end, and once another model is up.
bool pose_mixing();
float anim_time();                    // current playback time
void set_playing(bool playing);
/// How fast this view plays: its clip and its effects alike, on top of set_effect_speed's own
/// factor for the effects. 1 = as authored; clamped 0.05..8. set_model() leaves it alone.
void set_playback_speed(float factor);
float playback_speed();
/// The selected clip plays and has something to move or to show and hide.
bool is_animating();
/// The next frame can differ from this one with nobody touching anything: a clip that moves,
/// cloth, effects that spawn or still live, a scrolling material. False: no repaint is needed.
bool moves_by_itself();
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
