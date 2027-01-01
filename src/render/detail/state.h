/// @file
/// @brief The model renderer's shared Direct3D state and GPU-side structures.
///
/// The renderer is one logical object -- a device, a pipeline, one model or one
/// scene, and the passes that draw them -- split across several translation
/// units purely for readability. That shared state lives here as C++17 `inline`
/// variables: one definition across the whole layer, declared next to the
/// comments that explain it, with no separate definitions file to keep in sync.
///
/// A second model view (castlemist/render/model_view.h) is the same renderer with
/// another copy of this state swapped in. Every variable here that is not
/// `constexpr` must therefore be named in detail/view_state.h, or two views would
/// share it; tests/test_render_model_view.cpp reads this file and fails on one
/// that is missing.
///
/// @warning Not a public header -- internal to `src/render/`. Anything outside
///          the layer must go through `castlemist/render/model_renderer.h`.

#pragma once

#include <d3d11.h>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <wrl/client.h>

#include "castlemist/extract/aim_pose.h"
#include "castlemist/extract/billboard_pose.h"
#include "castlemist/extract/spring_bones.h"
#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/clip_shapes.h"
#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/ground_pass.h"
#include "castlemist/extract/grounded_rig.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/portrait_camera.h"
#include "castlemist/extract/skeleton_nodes.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/photo.h"
#include "castlemist/sim/cloth_sim.h"
#include "castlemist/fxsim/sim.h"

#include "debug_colors.h"
#include "dxbc_patch.h"
#include "detail/game_light_axes.h"
#include "detail/effect_alpha.h"
#include "detail/game_uniforms.h"
#include "detail/math.h"
#include "detail/particle_sprites.h"
#include "detail/pose_handles.h"

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

// ---- reconstruction constant buffer (register b0, shared by every pipeline) ----
struct CB {
    Mat4 mvp;
    Mat4 model;
    float lx, ly, lz, hasTex;
    float tintR, tintG, tintB, tintA;
    float hasNormal, isEffect, hasSkin, matKind;
    // cutout: 1 => run GW2's alpha test (discard where diffuse alpha < 0.25).
    float exposure = 0, lightMode = 0, cutout = 0, cbpad2 = 0;  // exposure; lightMode 1=headlight
};

struct LineVtx {
    float x, y, z;
    float r, g, b;
};

struct ColVtx {
    float x, y, z;
    float r, g, b, a;
};

/// Where a glass material's opacity comes from (GlassCB::opacity).
/// Gate is no glass: a coloured glow made of two textures (build_gate). Nor is Window: a solid surface that
/// shows its own cube texture (build_cube_window), nor Layer: a second picture over a solid surface (build_layer).
enum class GlassOpacity { Full = 0, Mask = 1, Cover = 2, Rim = 3, Gate = 4, Window = 5, Layer = 6 };

/// kGlass's own constant buffer (register b1). The eye is filled per draw, the rest by build_glass.
struct GlassCB {
    float eye[3] = {0, 0, 0}, shine = 0;
    float tint[3] = {1, 1, 1}, maskTint = 0;
    float spec[4] = {0, 0, 0, 1};
    float maskSel[4] = {0, 0, 0, 0};
    float opacity = 0, cover = 0, glow = 0, pane = 0;
    uint32_t coverUv = 0, maskUv = 0, paneUv = 0, pad1 = 0;
    float gateHi[3] = {0, 0, 0}, gateMult = 1;
    float gateLo[3] = {0, 0, 0}, pad2 = 0;
    /// Layer: how much of the picture covers the surface, by[0] + by[1] x its alpha + by[2] x the mask's green. Its light
    /// is `tint` x the picture, x that cover when by[3] is set, else x the mask when there is one.
    float layerBy[4] = {0, 0, 0, 0};
};
static_assert(sizeof(GlassCB) == 144);

/// A material whose own shader draws a tinted copy of the scene: glass, water, heat haze
/// (glass_material.cpp). Full draws it see-through.
struct GlassGPU {
    bool on = false;
    bool blended = false;   // the game blends it too: drawn among the sorted effects, no depth
    bool depth = true;      // it hides what is drawn after it behind it; heat haze does not (effect flag 0x40)
    GlassCB cb;
    ComPtr<ID3D11ShaderResourceView> cover, mask, glow, pane, cube;
    bool see_through() const { return on && !cube; }
};

// A material whose constants a clip animates: what update_clip_materials works its look out from.
struct WatchedMaterial {
    ModelMaterialCPU material;
    castlemist::extract::ClipMaterialPlan plan;
};

struct MaterialGPU {
    GlassGPU glass;
    GlassGPU layer;   ///< a second picture, drawn over the solid surface (build_layer)
    ComPtr<ID3D11ShaderResourceView> srv;              // diffuse (full res)
    ComPtr<ID3D11ShaderResourceView> srvNormal;        // normal map (full res)
    ComPtr<ID3D11ShaderResourceView> srvReduced;       // diffuse, half res ("reduced sibling"); made when first shown
    ComPtr<ID3D11ShaderResourceView> srvNormalReduced; // normal map, half res
    float tint[4] = {1, 1, 1, 1};
    bool isEffect = false;
    ModelMaterialCPU::Flat flat{};   // the CPU material's; set: never an effect, glass or hidden
    float effectMode = 1;   // the effect pass's alpha rule (detail/effect_alpha.h)
    int uvSet = 0;          // the UV set srv is on: other than 0 only for a baked see-through surface
    // Full does not draw it now: it draws nothing in the game (material_draws_nothing), or
    // its colours are black at the playhead (effect_look; update_clip_materials). Glass is
    // still drawn unless `gateBlack`.
    bool hidden = false;
    bool gateBlack = false;   // colhi and collow are both black now: not even glass is drawn
    // Set when a clip animates one of its constants: its look is worked out again when the
    // playhead moves.
    std::shared_ptr<const WatchedMaterial> watched;
    int watchClip = -2;              // -2: not read yet
    float watchTime = 0;
    bool cutout = false; // diffuse alpha is a coverage mask -> run the game's alpha test
    int kind = 0; // 0 normal, 1 terrain, 2 water, 3 collision, 4 navmesh
    // Real per-material blend state decoded from the AMAT's bgfx render state
    // (via make_blend_state_from_bgfx), when the game-shader extraction
    // resolved one for this material. Null => caller falls back to the single
    // shared g_blendAlpha (SrcAlpha/InvSrcAlpha) for the effect pass.
    ComPtr<ID3D11BlendState> blend;
    // Particle sprites on this material: the blend's source factor is SrcAlpha (so the pixel
    // shader must not multiply by alpha too), and the game's shader writes 2 x texture x colour.
    bool partStraight = false;
    SpriteInk partInk;    // particle sprites: how they are coloured
    float partSoft = 0;   // particle sprites: fade out over so many units before a solid part (softFade)
    uint8_t plant = 0;    // ModelMaterialCPU::plant and plantSway; never of a flat colour
    float sway[4] = {0, 0, 0, 0};
};
bool overlays_shown();   ///< the look draws ModelMaterialCPU::overlay: Full alone (geometry.cpp)
struct SubMesh {
    UINT indexStart = 0, indexCount = 0;   // ACTIVE range (the currently selected LOD)
    // Per-LOD index ranges into the shared index buffer: lodRanges[0] = LOD0 (full
    // detail), lodRanges[k] = LOD k. `lod` selects which one is active; changing it
    // just copies the range into indexStart/indexCount so every draw loop follows.
    std::vector<std::pair<UINT, UINT>> lodRanges;
    // Per lodRanges entry: how many of its indices are reversed pairs, which come first in
    // g_ibTwins (reversed_twins.h). Empty when the model has none.
    std::vector<UINT> lodPaired;
    int lod = 0;                 // selected LOD index (clamped to lodRanges)
    // Drawn at the LOD view's level (lod_view.cpp). False hides the submesh from every
    // draw loop, the selection highlight included: a stand-in mesh at LOD 0, an ordinary
    // one at the stand-in level. Its index in g_subs never changes.
    bool visible = true;
    bool discarded = false;      // never visible, whatever the level: ModelMeshCPU::uvDiscarded, or no material
    // Shown by the clip and the user's picks (part_view.cpp).
    bool partShown = true;
    // The moving cloth lies on this very mesh (set_cloth_enabled): not drawn beside it.
    bool underCloth = false;
    // A far copy known by its name only, ticked on in the Parts list: drawn at every level.
    bool tickedOn = false;
    bool overlay = false;        // its material is one (ModelMaterialCPU::overlay)
    bool drawn() const { return (visible || (tickedOn && !discarded)) && partShown && (!overlay || overlays_shown()); }
    // What the LOD view knows of it: its index-set count and ModelMeshDataV66.flags.
    castlemist::extract::LodViewMesh view;
    bool texReduced = false;     // per-submesh: bind the half-res ("reduced") texture
    uint32_t matIndex = 0;
    bool hasSkin = false;
    float center[3] = {0, 0, 0}; // submesh centroid (model space), for game-shader transparent sort
    std::string label;           // "mesh k (matN, T tris)" for the UI submesh list
    std::vector<int> lodVerts;   // vertices each lodRanges set draws (a set may leave some out)
    int uvSets = 0;              // UV sets the file stores for this mesh
    uint32_t firstVertex = 0;    // where its vertices start in the shared buffer
    int ordinal = 0;             // k in the label: the file's mesh number (empty meshes count, so
                                 // it can run ahead of the index in g_subs); every mode of the
                                 // colour-by legend names a mesh by it
    std::string meshName;        // the file's name for it (shown_mesh_name), "" when unnamed
};

// ---- game-shader (real bgfx DXBC) GPU material ----------------------------
// Per material, built from ModelPreview::gameMaterials at set_model: the game's
// own VS+PS created straight from the DXBC blobs, an input layout from the VS
// reflection, DYNAMIC cbuffers refilled from a shared uniform map each frame,
// and one SRV per PS sampler slot. Mirrors gw2gsviewer.cpp::MatGPU.
struct GameMatGPU {
    uint32_t index = 0;   // GameMaterial::index, the file's own number (the lists hold these by position)
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> vcb, pcb;
    ComPtr<ID3D11ShaderResourceView> srv[16];
    ComPtr<ID3D11SamplerState> samp[16];   // a slot the file does not tile (GameSamplerCPU::wrap); else null: g_samp
    std::vector<GameShaderUniform> vsU, psU;
    std::vector<GameConstOverride> vsConsts, psConsts; // per-material MatConstant values
    float heldBlint = 0.0f;   // the file's `blint` when nothing masks the back light (hold_blint), else 0
    // The material's MODL texTransforms (UV scroll per UV set), and reused scratch for
    // the per-frame constants that scroll them (game_update_mat_cbs).
    std::vector<ModelTexTransformCPU> texTransforms;
    std::vector<GameConstOverride> vsFrame, psFrame;
    // What the model's clips animate on this material (clip_material_anim.h), resolved at
    // load: the rest frame and per-clip bindings (clipPlan), and the cbuffer slots of the
    // constants they animate. clipAnimated: there is something to apply. clipFrame is the
    // state at (clipFrameClip, clipFrameTime), re-evaluated only when the playhead moves.
    castlemist::extract::ClipMaterialPlan clipPlan;
    std::vector<GameClipConstSlot> clipConstSlots;
    bool clipAnimated = false;
    castlemist::extract::ClipMaterialFrame clipFrame;
    int clipFrameClip = -2;   // -2: not evaluated yet
    float clipFrameTime = 0.0f;
    uint32_t vsCB = 0, psCB = 0;
    uint64_t renderState = 0;
    uint32_t passFlags = 0;         // effect's shaderPassFlags (write mask / depth bits)
    ComPtr<ID3D11BlendState> blend; // non-null => translucent (drawn in pass 2)
    // Blend state for the OPAQUE draw: blending disabled, but carrying this
    // effect's own render-target write mask (game_write_mask). The engine's own
    // opaque draws are not uniformly mask 15 -- a real frame's material pass shows
    // "One/Zero mask15" x156, "One/Zero mask7" x6 and "One/Zero mask8" x7 -- because
    // an effect whose shader writes no alpha (or only alpha) masks the channels it
    // does not own. Using one shared all-channel state instead let those shaders
    // stamp an undefined alpha over the target.
    ComPtr<ID3D11BlendState> opaqueBlend;
    bool depthWrite = true;         // false when shaderPassFlags & 0x40
    bool cutout = false; // albedo (ss0) alpha is a coverage mask -> alpha-test in the prepass
    // Bitmask of PS texture slots that are the deferred light-accumulation buffer
    // (gSs14, sampler global==1). When the light pre-pass is on, render_game binds
    // our reconstructed light buffer (g_lightSRV) at these slots instead of the
    // flat grey stand-in, giving the game's albedo*light term real directional shading.
    uint16_t lightSlots = 0;
    // The slots that read the scene behind the surface (AMAT role 36: glass, water, heat haze).
    // render_game draws these materials after the solid ones and binds a copy of the picture so
    // far. The light buffer used to be bound here too, and the glass came out solid white.
    uint16_t sceneSlots = 0;
    // The slots that read the scene's depth for a soft edge (AMAT role 35, reads_scene_depth):
    // render_game binds the depth of the solid parts. Not a stipple's.
    uint16_t depthSlots = 0;
    // The slots that read how far two eyes are apart (AMAT role 38): nothing, on a ground (ground_shown).
    uint16_t eyeSlots = 0;
    bool ok = false;
    // The Shader view's debug tools (normal_view.cpp), for the single model only.
    // psBytes: the game's pixel shader, which they edit. cutBytes: the same shader with its
    // alpha test reading g_cutCB (dxbc_patch::with_cutoff), empty when it has none that can be
    // moved. The Direct3D objects are made the first time each is drawn with.
    std::vector<uint8_t> psBytes, cutBytes;
    dxbc_patch::Cutout cut;
    float cutOwn = 0.25f;      // the material's own cutoff
    bool hasCutout = false;    // its shader cuts by a texture at all, movable or not
    int normalSlot = -1;       // the pixel slot of its normal map, or -1
    ComPtr<ID3D11PixelShader> cutPs;
    ComPtr<ID3D11PixelShader> normalPs[2];   // [1]: with the moved cutoff
    bool cutTried = false, normalTried[2] = {false, false};
};

// Overall light intensity for the reconstruction (Full/Plain) shading. Multiplies
// the multi-directional envLight; adjustable from the UI "Light" slider. Seeded
// from GW2_LIGHT if set. 1.0 = default balanced look.
inline float g_light_intensity = 1.0f;

// Camera-following "headlight": when on, the reconstruction key light + the game
// SH sun point from a camera-relative direction so the viewer-facing side stays
// lit under any orbit. g_light_angle (UI slider, 0..1) tilts it from directly
// behind the camera (0 = brightest front) up and over the model (1 = grazing).
//
// OFF by default: a headlight is a viewer convenience, not what GW2 does. The game
// lights everything from ONE fixed world-space environment rig -- the map's env
// chunk sun plus its SH ambient -- so a surface's shading depends on where it faces
// in the world, not on where the camera happens to be. Following the camera flattens
// exactly the directional shading the real rig produces. Still available from the UI
// toggle for inspecting a dark side of a model.
inline bool  g_light_follow = false;
inline float g_light_angle  = 0.22f;
// Headlight turn, degrees (-180..180): swings the followed light around the
// model's up axis, left and right. 0 = from the camera, as before.
inline float g_light_turn   = 0.0f;
// The user's turn of the whole studio rig in Shader mode, without the headlight.
inline RigTurn g_rig_turn;
// Ambient scale for the lone-model view (0..3, 1 = as built): the Full/Plain
// hemisphere ambient and, in Shader mode, the SH ambient of the rig.
inline float g_ambient      = 1.0f;
// The sun's strength in Shader mode (0..4, 1 = as the rig builds it). Only a
// tool preview sets it; the main view keeps 1.
inline float g_sun_scale    = 1.0f;

// Single-model (skin) view: light it with GW2's OWN preview rig -- the fixed
// 8-light studio table the client's Equipment Preview / paper-doll windows use --
// instead of a hand-calibrated stand-in. See detail/preview_rig.h.
//
// ON by default: it is what the game actually does for exactly this case (a lone
// character/skin on a neutral backdrop), and it is verified byte-for-byte against
// a capture, so it is strictly better grounded than any value we could pick.
// Only applies when no map env rig is in force -- map scenes keep their real env
// chunk lighting, which is equally what the game does for them.
inline bool g_preview_rig = true;

// Whether that rig lights the model now: then the lights of g_game_vals are in the camera's
// axes (up is +Y), not the game's (detail/game_light_axes.h).
bool preview_rig_lights();

// "Toward-light" unit vector (world) for the headlight. The camera looks along
// +Z (eye on -Z), so angle 0 = (0,0,-1) straight at the front; increasing the
// angle lifts the light up and over so the front falls into shadow.
inline Vec3 headlight_toward() {
    float a = 0.14f + std::clamp(g_light_angle, 0.0f, 1.0f) * 1.70f; // ~8deg .. ~105deg
    const float t = std::clamp(g_light_turn, -180.0f, 180.0f) * 0.017453293f;
    // Turned about the vertical: x = z sin(turn), z = z cos(turn), z = -cos(a).
    return norm({-std::cos(a) * std::sin(t), std::sin(a), -std::cos(a) * std::cos(t)});
}
// Reconstruction uLightDir (light *travel* direction = -toward): the headlight
// when following, else the fixed world key the scene/map paths have always used.
inline Vec3 recon_light_dir() {
    if (g_light_follow) { Vec3 t = headlight_toward(); return {-t.x, -t.y, -t.z}; }
    return norm({-0.4f, -0.8f, -0.4f});
}
// The ambient scale as the model shader's CB carries it (_cbpad): never 0, which
// the shader reads as "unset" (1).
inline float ambient_cb() { return std::max(std::clamp(g_ambient, 0.0f, 3.0f), 1e-4f); }

inline HWND g_hwnd = nullptr;
inline ComPtr<ID3D11Device> g_dev;
inline ComPtr<ID3D11DeviceContext> g_ctx;
inline ComPtr<IDXGISwapChain> g_swap;
inline ComPtr<ID3D11RenderTargetView> g_rtv;
inline ComPtr<ID3D11DepthStencilView> g_dsv;
// Offscreen HDR scene target + post-process (GameShader relighting). The game's
// bgfx material shaders assume a real deferred light buffer we can't run offline,
// so their output is correct-but-dark; we render them into g_sceneTex then apply
// an exposure/ambient-lift/gamma pass to the backbuffer.
inline ComPtr<ID3D11Texture2D> g_sceneTex;
inline ComPtr<ID3D11RenderTargetView> g_sceneRTV;
inline ComPtr<ID3D11ShaderResourceView> g_sceneSRV;
// The scene behind a refracting surface, made when a model first has one (GameMatGPU::sceneSlots).
inline ComPtr<ID3D11Texture2D> g_behindTex;
inline ComPtr<ID3D11RenderTargetView> g_behindRTV;
inline ComPtr<ID3D11ShaderResourceView> g_behindSRV;
inline ComPtr<ID3D11PixelShader> g_behindPS, g_standsPS;   // PSBehind, PSStands
inline ComPtr<ID3D11BlendState> g_blendAlphaOnly;          // writes nothing but the alpha: for g_standsPS
inline ComPtr<ID3D11DepthStencilState> g_dssBehind;        // what is farther than the picture has it, no write
// The depth of the solid parts as the game's shaders read it, made when a model first needs it
// (GameMatGPU::depthSlots), and the sampler for it: no blending of a near texel with a far one.
inline ComPtr<ID3D11Texture2D> g_sceneDepthTex;
inline ComPtr<ID3D11RenderTargetView> g_sceneDepthRTV;
inline ComPtr<ID3D11ShaderResourceView> g_sceneDepthSRV;
inline ComPtr<ID3D11PixelShader> g_sceneDepthPS;
inline ComPtr<ID3D11SamplerState> g_sampPoint;
inline ComPtr<ID3D11VertexShader> g_postVS;
inline ComPtr<ID3D11PixelShader> g_postPS;
inline ComPtr<ID3D11Buffer> g_postCB;
// GW2 does NOT use a float HDR pipeline. Verified across all four sample
// captures: the only float colour surface in a frame is the R32_FLOAT linear
// depth buffer; every colour target is 8-bit UNORM. Its dynamic range comes from
// RANGE COMPRESSION of the light buffer instead -- one shared engine constant
// vector, cb0[0] = (0.25, 4.0, 1/128, 128), is bound to both ends:
//
//   encode  light-buffer PS : light * cb0[0].x  (* 0.25)  -> 8-bit UNORM
//   decode  every material  : sample * cb0[0].y (* 4.0 )
//
// so a 0..4 lighting range rides inside 0..1. Measured on the real light buffer
// in sample1: median decodes to 0.98, max 1.28, nothing clipped -- i.e. a fully
// lit surface sits at ~1.0 and `albedo * light` is already display-referred.
// That is why the game's final composite is a plain `colour * 1.0` copy with NO
// tonemap operator at all.
// We deliberately do NOT reproduce the 0.25/4.0 storage encoding, and it is worth
// recording why, because copying it looks obviously right and is wrong here.
// `LightBuffer` exists in only 87 of the 2244 shaders in the exe blob pool: the
// other consumers of the light buffer get their scale from a constant we cannot
// supply per shader. Storing an encoded buffer therefore leaves every shader that
// lacks the uniform reading a value 4x too small -- measured: material output
// median collapsed from 0.77 (flat stand-in) to 0.078 with an encoded buffer.
//
// So the buffer here is DISPLAY-REFERRED: it stores light directly (~1.0 lit), and
// the decode uniform is 1.0. Buffer x decode lands on the same physical light value
// as the game's 0.245 x 4.0, so shaders that read the uniform and shaders that do
// not are both correct. What actually matters for matching the game is reproduced
// in full: display-referred lighting, no tonemap operator, and material output
// clamped on write.
inline constexpr float kLightBufferDecode = 1.0f;   // the "LightBuffer" uniform
inline constexpr float kLightBufferEncode = 1.0f;   // light-pass output scale
/// Scene depth where nothing solid is drawn, and the role-35 stand-in's: far enough that `d *
/// ScreenDims.w - ScreenDims.z` clears any model's own depth, so soft-particle fades read 1.
inline constexpr float kFarSceneDepth = 1.0e6f;
/// Where the game parks its Equipment Preview model in world space (gw2-preview-
/// render.md): 10 000 units down Z, clear of the map and of sea level at z = 0.
inline constexpr Vec3 kPreviewPark = {0.0f, 0.0f, -10000.0f};

inline bool  g_post_ready = false;
// The final composite is now a PLAIN COPY, exactly like the game's: its own last
// pass is three instructions (sample, `mul r0, r0, cb0[0].x` with cb0[0].x =
// 0.999985, move out) with no tonemap operator at all -- measured at eid 6379 of
// sample1.
//
// These used to default to 1.9 exposure / 0.03 ambient lift / 1.18 gamma plus a
// soft-knee. That whole stack was compensation for drawing with the WRONG SHADER:
// the AMAT effect picker was selecting each material's deferred normal-prepass
// (see gw2model.hpp::classifyShader), which outputs an encoded normal and carries
// no lighting, so the image came out dark and flat and had to be dragged back up
// in post. With the real forward-lit material shaders selected, the lighting is
// computed correctly inside them and any post gain on top only blows out
// highlights. Neutral by default; the env knobs stay for eyeballing.
inline float g_post_exp = 1.0f;    // exposure multiply (env GW2_POSTEXP)
inline float g_post_amb = 0.0f;    // ambient shadow lift (env GW2_POSTAMB)
inline float g_post_gamma = 1.0f;  // >1 brightens midtones (env GW2_POSTGAMMA)
inline constexpr float kPostExpMax = 1.0f; // neutral = what the game does
inline bool g_post_exp_env = false;    // GW2_POSTEXP forced a fixed exposure
// ---- light pre-pass (Option 2): reconstruct the screen-space light-accumulation
// buffer GW2's DEFERRED materials sample (gSs14). A world-normal G-buffer feeds a
// fullscreen lighting pass (ambient + sun*N.L); its output is bound at each
// material's light-buffer slot so `albedo * light` gets real directional shading
// instead of a flat constant. Env GW2_LIGHTPREPASS=0 falls back to the flat stand-in.
inline ComPtr<ID3D11Texture2D> g_nrmTex;              // world-normal G-buffer (RGBA8, *0.5+0.5)
inline ComPtr<ID3D11RenderTargetView> g_nrmRTV;
inline ComPtr<ID3D11ShaderResourceView> g_nrmSRV;
inline ComPtr<ID3D11Texture2D> g_lightTex;           // screen-space light buffer (RGBA16F)
inline ComPtr<ID3D11RenderTargetView> g_lightRTV;
inline ComPtr<ID3D11ShaderResourceView> g_lightSRV;
inline ComPtr<ID3D11VertexShader> g_nrmVs;
inline ComPtr<ID3D11PixelShader> g_nrmPs;
inline ComPtr<ID3D11VertexShader> g_lightVs;
inline ComPtr<ID3D11PixelShader> g_lightPs;
inline ComPtr<ID3D11Buffer> g_lightCB;               // SH rig: shRed/shGreen/shBlue/shSun/shSunColor (5x float4)
inline bool g_lightprepass_on = true;
inline ComPtr<ID3D11VertexShader> g_vs;
inline ComPtr<ID3D11PixelShader> g_ps;
inline ComPtr<ID3D11InputLayout> g_il;
struct UvLayouts { ComPtr<ID3D11InputLayout> set[7]; };
inline UvLayouts g_ilUv;   // g_il with UV set 1 to 7 as the UV (MaterialGPU::uvSet)
// Glass in the Full view (glass_material.cpp, shaders::kGlass): its shaders, a dual-source blend,
// a blend that writes no colour (the depth laid first) and a depth test that passes on equal.
inline ComPtr<ID3D11VertexShader> g_glassVs;
inline ComPtr<ID3D11PixelShader> g_glassPs;
inline ComPtr<ID3D11InputLayout> g_glassIl;
inline ComPtr<ID3D11Buffer> g_glassCb;
inline ComPtr<ID3D11BlendState> g_blendGlass, g_blendPane, g_blendNoColour;
inline ComPtr<ID3D11DepthStencilState> g_dssEqual;
// "Which submesh is selected" wireframe overlay. Shares g_il: kHighlight's
// input signature is deliberately identical to kModel's, so no second input
// layout is needed. -1 = no submesh highlighted.
inline ComPtr<ID3D11VertexShader> g_hiVs;
inline ComPtr<ID3D11PixelShader> g_hiPs;
inline int g_highlight_submesh = -1;
// "Colour by" debug view (debug_view.cpp; castlemist/render/model_renderer.h, set_color_by).
// Its own VS/PS (shaders::kColorBy), whose VSIn matches kModel's so g_il serves it too.
// UV islands are built on first use per model: one packed colour per triangle of every
// index range a submesh can draw (each LOD set), in g_island_buf, read by the PS at
// triBase + SV_PrimitiveID. Off, none of it is touched.
// The shaders are compiled the first time a mode is picked, not at device setup.
inline ComPtr<ID3D11VertexShader> g_cbyVs;
inline ComPtr<ID3D11PixelShader> g_cbyPs;
inline bool g_cby_tried = false;         // compiled, or failed, on this device
inline ColorBy g_color_by = ColorBy::Off;
inline uint64_t g_color_by_serial = 0;   // +1 per model, mode change, shader or island build
struct IslandRange {
    int sub = 0;                        // its submesh
    UINT start = 0, count = 0;          // the index range (a SubMesh lodRanges entry)
    uint32_t triBase = 0;               // its first triangle's slot in g_island_buf
    uint32_t islandBase = 0;            // its first island's global number (the colour index)
    std::vector<debug_colors::Island> islands;
};
inline std::vector<IslandRange> g_island_ranges;
// g_island_lookup[sub][set]: the g_island_ranges entry of submesh sub's index set (its
// lodRanges entry), or -1 for a range too short to have a triangle.
inline std::vector<std::vector<int>> g_island_lookup;
inline bool g_islands_tried = false;    // built, or failed, for this model
inline ComPtr<ID3D11ShaderResourceView> g_island_srv;
// The normal views and the movable alpha cutoff (normal_view.cpp). g_nv*: this renderer's own
// shaders for both, compiled on first use; g_nvDepth: a copy of the depth buffer (copy_depth), which
// tells the world-normal pass what was cut away and the soft edges where the solid parts are. g_alpha_cutoff < 0: every
// material's own.
inline ComPtr<ID3D11VertexShader> g_nvVs;
inline ComPtr<ID3D11PixelShader> g_nvMapPs, g_nvWorldPs;
inline bool g_nv_tried = false;
inline ComPtr<ID3D11Texture2D> g_nvDepth;
inline ComPtr<ID3D11ShaderResourceView> g_nvDepthSRV;
inline ComPtr<ID3D11Buffer> g_cutCB;
inline float g_alpha_cutoff = -1.0f;
inline ComPtr<ID3D11Buffer> g_cb;
inline ComPtr<ID3D11SamplerState> g_samp;
inline ComPtr<ID3D11RasterizerState> g_rsSolid;
inline ComPtr<ID3D11RasterizerState> g_rsWire;
// Single-sided variants for the two-pass transparency draw (back faces first, then
// front): a translucent mesh drawn CULL_NONE composites its front and back facets
// in arbitrary buffer order, so you can't tell the near side from the far side --
// they smear into one flat blob. Drawing the far (back) facets, then the near
// (front) facets on top gives correct front-over-back layering per mesh.
inline ComPtr<ID3D11RasterizerState> g_rsCullFront; // shows BACK faces (far side)
inline ComPtr<ID3D11RasterizerState> g_rsCullBack;  // shows FRONT faces (near side)
inline ComPtr<ID3D11DepthStencilState> g_dss;
inline ComPtr<ID3D11DepthStencilState> g_dssNoWrite;
inline ComPtr<ID3D11BlendState> g_blendOpaque;
inline ComPtr<ID3D11BlendState> g_blendAlpha;

inline ComPtr<ID3D11Buffer> g_vb;
inline ComPtr<ID3D11Buffer> g_ib;
// g_ib with every range's reversed pairs moved to its front (SubMesh::lodPaired), for the
// game-shader draws; null when the model has none. g_ib keeps the file's triangle order.
inline ComPtr<ID3D11Buffer> g_ibTwins;
// GW2's material (game) vertex shaders take ALREADY-skinned vertices (they have
// no blend inputs / bone uniform -- the engine skins in a prior pass). So for the
// game-shader path we CPU-skin into this DYNAMIC buffer each posed frame. g_cpu_verts
// is the rest-pose source (kept only for skinned models).
inline std::vector<GVertex> g_cpu_verts;
inline ComPtr<ID3D11Buffer> g_vb_skinned;
inline LARGE_INTEGER g_qpc_start{}; // wall clock origin for the game shaders' Time uniform
inline float g_time_pin = -1.0f;    // set_time_pin: >= 0 replaces the wall clock in that uniform
                                    // and stops clip playback and the particles advancing

// --- live cloth simulation (reconstruction path, single model) --------------
// The RE'd GW2 cloth solver run on the current mesh: the top band is pinned and
// the sheet drapes under gravity + wind. Uses a DYNAMIC vertex buffer refreshed
// each frame (like g_vb_skinned). g_cloth_rest/g_cloth_lod0 are the immutable
// source geometry (all submeshes concatenated, LOD0 triangles only).
inline castlemist::cloth::ClothSim    g_cloth;
inline bool                  g_cloth_enabled = false;
inline std::vector<GVertex>  g_cloth_rest;      // rest verts (concat of all submeshes)
inline std::vector<uint32_t> g_cloth_lod0;      // LOD0-only global index buffer
inline std::vector<GVertex>  g_cloth_work;      // per-frame deformed verts
inline ComPtr<ID3D11Buffer>  g_vb_cloth;        // DYNAMIC vb the sim writes into
inline float                 g_cloth_wind[3] = {0, 0, 0};
inline LONGLONG              g_cloth_last = 0;   // QPC of the frame before
// File-driven cloth (authored ModelClothData pieces): each piece is a submesh of
// the model already, at rest (extract/cloth_mesh.h). The sim moves those submeshes'
// own vertices in g_vb_cloth, so all else about them (material, part, clip) stays.
inline std::vector<ClothPieceCPU> g_cloth_pieces;
inline bool                  g_cloth_file_active = false;
inline std::vector<MaterialGPU> g_mats;
inline std::vector<SubMesh> g_subs;
inline bool g_has_model = false;

// ---- LOD view (lod_view.cpp, castlemist/extract/model_lod_view.h) ----------
// The loaded model's levels ("LOD 0".., "Far stand-in"..), the one shown, and the
// side-by-side toggle that draws every level in a row instead. A level never draws
// together with another on the same spot: stand-in meshes are copies of the whole
// model, so drawing them with the full meshes put two models on top of each other.
inline std::vector<castlemist::extract::LodViewLevel> g_lod_levels;
inline int g_lod_level = 0;
inline uint64_t g_model_generation = 0;   // set_model() calls (model_generation)
inline bool g_lod_side_by_side = false;   // off for every model set_model loads
// Each level's triangle count and whether it draws what the level before does
// (extract::lod_view_level_stats), for the side-by-side summary; one per g_lod_levels entry.
inline std::vector<castlemist::extract::LodViewLevelStats> g_lod_stats;
// World x offset of the copy being drawn (side by side); 0 otherwise. model_matrix()
// applies it after the orbit, so the row stays across the screen however the model turns.
inline float g_copy_offset_x = 0.0f;
// What each submesh draws at each level, worked out once at load (init_lod_view) so neither
// a level change nor a side-by-side frame redoes the selection: the index set (-1 = not
// drawn at that level) and its range. Level-major, g_lod_levels.size() x g_subs.size().
struct LodCell {
    int set = -1;
    UINT start = 0, count = 0;
};
inline std::vector<LodCell> g_lod_cells;
// Side by side: each submesh's own pick while the row is drawn, put back afterwards. Its
// capacity is reserved at load, so a frame does not allocate.
struct LodSaved {
    int lod;
    bool visible;
    UINT start, count;
};
inline std::vector<LodSaved> g_lod_saved;
// One part per g_subs entry, in its order: what the clip and the user show (part_view.cpp).
inline castlemist::extract::PartVisibility g_parts;
// What lies on the ground under the model (ground_picture.cpp); gone with the model.
struct GroundPicture {
    int side = 0;
    std::vector<uint8_t> rgba;   // for a new device
    ComPtr<ID3D11ShaderResourceView> srv;
};
inline GroundPicture g_ground_picture;
void draw_ground_picture(const Mat4& mvp);
// The model's blend shapes as the clip moves them (shape_view.cpp); empty for a model without.
struct ShapeView {
    struct Mesh {
        size_t first = 0;            // its first vertex among the model's
        std::vector<GVertex> rest;   // one per FileShapes::vertices, without a shape
    };
    castlemist::extract::ModelShapes model;
    std::vector<Mesh> meshes;
    castlemist::extract::ClipShapeWeights weights;
};
inline ShapeView g_shapes;
// How fast this view plays its clip and its effects; 1 = as authored.
inline float g_playback_speed = 1.0f;

// Game-shader (real DXBC) materials, indexed by material.index, + a shared
// uniform environment (camera refilled each frame, lighting rig static).
// Reuses g_samp (wrap linear), g_dss (depth write on) and g_dssNoWrite
// (transparent, depth read-only) from the reconstruction pipeline.
inline std::vector<GameMatGPU> g_game_mats;
inline std::map<std::string, std::vector<float>> g_game_vals;
inline bool g_game_scrolls = false;
inline bool g_scene_game_scrolls = false;  // a built map-scene game material scrolls its UVs    // a built material scrolls its UVs (needs a repaint tick)
inline bool g_game_any_ok = false;      // at least one material built with game shaders
inline bool g_game_uniforms_ready = false;
// Active environment light rig for the GameShader lighting uniforms. Holds the
// baked default (its in-class defaults = the verified GW2 daylight rig) until a
// real map's env chunk (or the UI) supplies one via set_environment_rig().
inline MapEnvRig g_env_rig;
inline bool g_env_rig_active = false;   // true when a real (map/UI) rig is in force

// Bone matrix palette as a DYNAMIC StructuredBuffer (VS register t2), sized to
// the model's bone count -- rigs of any size, no fixed cap.
inline ComPtr<ID3D11Buffer> g_bonePalette;
inline ComPtr<ID3D11ShaderResourceView> g_bonePaletteSRV;
inline UINT g_bone_cap = 0;      // capacity (bones) of the current palette buffer
inline bool g_skin_ok = false;   // model has an inline rig (any size)

// Skeleton overlay resources.
inline ComPtr<ID3D11VertexShader> g_lineVs;
inline ComPtr<ID3D11PixelShader> g_linePs;
inline ComPtr<ID3D11InputLayout> g_lineIl;
inline ComPtr<ID3D11DepthStencilState> g_dssNoDepth; // draw skeleton over the mesh
inline ComPtr<ID3D11Buffer> g_skelVb;
inline UINT g_skel_vert_count = 0;
inline UINT g_skel_vert_cap = 0;      // capacity of the dynamic line buffer
inline bool g_has_skeleton = false;
inline bool g_show_skeleton = false;
inline std::vector<castlemist::extract::RigNodeKind> g_joint_kinds;   // one per g_joints entry
inline bool g_show_skel_helpers = false;   // the overlay's nodes that are neither bone nor attach point

// The model looks at the camera (castlemist/render/aim_view.h, aim_view.cpp).
inline castlemist::extract::AimPose g_aim;
inline std::vector<uint64_t> g_clip_aims;   // the setting each clip asks for, one per g_clips entry
inline LARGE_INTEGER g_aim_last{};          // the last frame that turned it; 0: none
inline bool g_aim_at_once = false;          // the next frame shows it turned all the way
inline castlemist::extract::GroundedRig g_stand;                 // the feet on a sloping ground (castlemist/render/ground_view.h)
inline LARGE_INTEGER g_stand_last{};        // the last frame that moved them; 0: none
inline castlemist::extract::BillboardRig g_billboards;   // the bones that turn to the camera (billboard_view.cpp)
// The bones that swing (castlemist/render/spring_view.h, spring_view.cpp).
inline castlemist::extract::SpringRig g_springs;
inline castlemist::extract::SpringState g_spring_state;
inline LARGE_INTEGER g_spring_last{};       // the last frame that swung them; 0: none

// Plants in a light wind (castlemist/render/plant_view.h, plant_view.cpp).
struct PlantClock { double seconds = 0; LONGLONG last = 0; };   // last: the last frame that moved them; 0: none
struct PlantPipe {
    ComPtr<ID3D11VertexShader> vs[3];        // by PlantPass (world_plants.h)
    ComPtr<ID3D11InputLayout> layout[8];     // by MaterialGPU::uvSet
    ComPtr<ID3D11Buffer> cb;                 // PlantCB; null: they stand still
    bool tried = false;
};
inline PlantClock g_plant_clock;
inline PlantPipe g_plant_pipe;               // made when the first plant is drawn

inline ByHand g_by_hand;                    // bent by the user (castlemist/render/pose_view.h, pose_view.cpp)

// --- interactive gizmo (colored line pipeline + object transform) ----------
inline ComPtr<ID3D11VertexShader> g_gizVs;
inline ComPtr<ID3D11PixelShader> g_gizPs;
inline ComPtr<ID3D11InputLayout> g_gizIl;
inline ComPtr<ID3D11Buffer> g_gizVb;      // dynamic, rebuilt each frame
inline UINT g_giz_vert_cap = 0;

inline GizmoMode g_gizmo_mode = GizmoMode::Translate;
inline bool g_show_grid = true;
// The grid as the floor of a model stood upright (model_view.h, set_grid_under_feet): the
// XY plane at the model's largest z, instead of the XZ plane a radius under its centre.
inline bool g_grid_under_feet = false;
inline float g_ground_offset[2] = {0.0f, 0.0f};   // set_ground_offset
inline castlemist::extract::GroundPass g_ground_pass;   // the same and what a clip alone adds, for what effects leave behind
void pass_ground_by_clip(double seconds);         // skeleton.cpp: the clip on show plays on
void drift_worn(float x, float y);                // worn_view.cpp
inline int  g_gizmo_hover = -1;     // hovered axis for highlight (-1 none)
inline int  g_gizmo_axis = -1;      // axis being dragged (-1 idle)
inline bool g_gizmo_dragging = false;

// What changed of the uploaded model since set_model() (photo.h, model_edits).
inline uint32_t g_edited_materials = 0;
inline uint32_t g_edited_clips = 0;
inline uint32_t g_edited_vertices = 0;

// Editable object transform (pivot = model center). Euler degrees.
inline float g_obj_pos[3] = {0, 0, 0};
inline float g_obj_rot[3] = {0, 0, 0};   // degrees
inline float g_obj_scale[3] = {1, 1, 1};

// Drag anchors (captured on gizmo_begin).
inline POINT g_giz_down{};
inline float g_giz_start_pos[3] = {0, 0, 0};
inline float g_giz_start_rot[3] = {0, 0, 0};
inline float g_giz_start_scale[3] = {1, 1, 1};
inline float g_giz_start_angle = 0.0f;   // rotate mode: screen angle at grab
inline float g_giz_start_dist = 1.0f;    // scale mode: screen distance from pivot at grab

// Skeleton + decoded animation clips (owned copies, for runtime posing).
inline std::vector<ModelJoint> g_joints;
inline std::vector<castlemist::granny::Anim> g_clips;
// Parallel to g_clips: what each clip animates on the materials (ModelPreview::animClipUvs /
// animClipConsts), read through each material's ClipMaterialPlan when the playhead moves
// (render_game_copy; clip_material_anim.h).
inline std::vector<std::vector<ModelUvAnimCPU>> g_clip_uvs;
inline std::vector<std::vector<ModelMatConstAnimCPU>> g_clip_consts;
inline int g_clip_index = -1;         // -1 = bind pose
inline float g_anim_time = 0.0f;
inline bool g_anim_playing = false;
inline ClipRun g_clip_run;           // clips in a row (play_clip_run); empty = g_clip_index goes round
// Several clips at once in place of g_clip_index (begin_pose_mix); its pose is the rig's while on.
inline castlemist::granny::PoseMixer g_mix;
inline LARGE_INTEGER g_qpc_freq{}, g_qpc_last{};

// --- map scene (multiple models placed at world transforms) ---
struct SceneModelGPU {
    ComPtr<ID3D11Buffer> vb, ib;
    std::vector<MaterialGPU> mats;
    std::vector<SubMesh> subs;
    bool ok = false;
    // Real game (bgfx DXBC) materials for the map "Shader" mode. Built lazily the
    // first time GameShader is selected on a map (see build_scene_game_materials);
    // empty until then. gameOk = at least one material compiled -> this model can
    // draw with game shaders; otherwise render_scene_game falls back to the
    // reconstruction materials for it.
    std::vector<GameMatGPU> gameMats;
    bool gameOk = false;
    bool gameTried = false;
    // Model-space bounds (for map instance picking + inset preview framing).
    float center[3] = {0, 0, 0};
    float radius = 1.0f;
};
struct SceneInstGPU {
    int model = 0;
    Mat4 world; // model->world (row-major, row-vector)
    int layer = 0;
};
inline std::vector<SceneModelGPU> g_scene_models;
inline std::vector<SceneInstGPU> g_scene_insts;
inline bool g_scene_mode = false;
// A map scene and a single-model preview can now be loaded at the same time
// (clear_model no longer drops the scene). This picks which one the surface
// draws: set when a map loads, cleared when a model preview takes the surface,
// and flipped by the UI's "Map" toggle so returning to the map costs nothing.
inline bool g_scene_shown = false;
inline Vec3 g_scene_center{0, 0, 0};
inline float g_scene_radius = 1.0f;
// FULL scene bounds, terrain included. g_scene_center/g_scene_radius deliberately
// track the PROP-only box so the orbit camera does not get dragged out by a map-
// sized terrain plane -- but that makes them useless for placing a free camera,
// which has to start above the actual ground. Kept separately for the fly view.
inline Vec3 g_scene_lo{0, 0, 0};
inline Vec3 g_scene_hi{0, 0, 0};
// prop+terrain+water on; collision+zone+navmesh off
inline bool g_layer_visible[LAYER_COUNT] = {true, true, false, false, true, false};
// Map "focus" model: a prop the user picked from the map, shown in a small inset
// preview overlaid on the scene surface (-1 = none). The inset shares the scene
// orbit (g_rot), so dragging the map turns the picked model too.
inline int g_focus_model = -1;
inline bool g_show_focus = true;

inline int g_w = 1, g_h = 1;
inline Vec3 g_center{0, 0, 0};
inline float g_radius = 1.0f;
// Half-extents of the model's box about g_center (every vertex of every mesh, as g_radius
// is measured), per model axis; (g_radius, g_radius, g_radius) without a mesh. Side by side
// spaces the copies by it (lod_copy_half_extents, lod_copy_spacing).
inline float g_half_extent[3] = {1.0f, 1.0f, 1.0f};
inline Mat4 g_rot = identity(); // accumulated free-trackball model rotation
inline constexpr float kDefaultViewDist = 1.7f;   // g_dist after reset_view
inline float g_dist = kDefaultViewDist;   // camera distance in bounding-radius units (zoom)
inline float g_home_dist = kDefaultViewDist;   // g_dist where the view starts: a zoom of 1 for the LOD row
inline Mat4 g_home_rot = identity();   // g_rot as home_view() left it
inline bool g_home_fitted = false;     // home_view() stood the model up; reset_view() alone did not
inline RenderMode g_mode = RenderMode::Full;

// THE single-model camera. Every pass that shares the depth buffer must project
// with the same matrices or their depth values are not comparable, and the whole
// point of a shared depth buffer is that they are: the light pre-pass writes the
// normals the material pass reads at the same pixel, and the ground grid has to be
// occluded by the geometry drawn before it.
//
// This used to be open-coded three times with TWO different near/far ranges -- the
// material and pre-pass used a tight bracket around the model, the grid/gizmo used
// 0.02r..40r -- so grid depth and model depth meant different things. That was
// invisible only because the grid was drawn with the depth test switched off, which
// is exactly what made a solid model look see-through: the grid painted straight
// over it.
//
// The bracket is tight on purpose (a 1:2000 near:far ratio starves 24-bit depth and
// coplanar surfaces z-fight), but the far plane must still clear the ground grid,
// which reaches ~4.3r from the centre diagonally -- hence 6r rather than 3r.
//
// Side by side fits the camera to the row of levels instead (lod_row_camera,
// extract::lod_view_row_camera): every copy's transformed bounding sphere inside the
// horizontal and vertical frustum planes at the default zoom, scaled by the zoom like the
// single view, with the near and far planes around the row.
bool lod_row_camera(float aspect, float halfFovY, float& camDist, float& zn, float& zf);

// Photo mode (castlemist/render/photo.h, photo.cpp); at their defaults everywhere else.
inline Backdrop g_backdrop{};                  // behind the model
inline ComPtr<ID3D11PixelShader> g_backPS;     // its gradient and checkerboard, made when first asked for
inline ComPtr<ID3D11Buffer> g_backCB;
inline float g_focus[3] = {0, 0, 0};           // where the camera looks, off g_center: screen axes, in radii
inline float g_jitter[2] = {0, 0};             // the frame shifted by a part of a pixel, in clip space
inline PortraitLight g_portrait{};             // place_portrait() put the view there (portrait_view.cpp)
inline Camera g_portrait_at{};                 // and this is where
bool refit_portrait(float aspect);             // the lens for a frame of a new shape, while the view is still there
bool draw_still();                             // photo_still.cpp; false: there is none
void clear_to_backdrop(ID3D11RenderTargetView* target);   // leaves target bound, without depth

// The people on the model (castlemist/render/riders.h, riders.cpp). While one of them is drawn its
// model stands in for the view's: where it is, how it is posed, and whether the view's own materials
// ask for the near plane of soft edges (one depth for all).
struct RiderGuest;
inline std::shared_ptr<RiderGuest> g_riders;
// The armor that lives on the character (castlemist/render/worn_view.h, worn_view.cpp), and whether it fights.
struct WornView;
inline std::shared_ptr<WornView> g_worn;
inline bool g_in_combat = false;
inline const Mat4* g_guest_place = nullptr;
inline const std::vector<castlemist::granny::PoseXform>* g_guest_pose = nullptr;
inline bool g_guest_soft = false;

inline constexpr float kMainFovY = 0.9f;   // vertical field of view of main_camera, radians
// The lens on show: another one, and off the middle, only where place_character() put the view.
inline float g_fov_y = kMainFovY;
inline ComPtr<ID3D11ShaderResourceView> g_stillSRV;   // set_still (photo.h): shown in place of the model
inline ComPtr<ID3D11PixelShader> g_stillPS;
inline float g_shift_y = 0.0f;   // where the point looked at lies in the frame, in clip space

/// @param planes when given, its near and far planes.
inline void main_camera(Vec3& eye, Mat4& view, Mat4& proj, float* planes = nullptr) {
    const float aspect = static_cast<float>(g_w) / static_cast<float>(std::max(1, g_h));
    float camDist = g_radius * g_dist;
    float zn = std::max(camDist - g_radius * 1.5f, g_radius * 0.05f);
    float zf = camDist + g_radius * 6.0f;
    lod_row_camera(aspect, 0.5f * kMainFovY, camDist, zn, zf);   // side by side: the row's
    const float ahead = g_focus[2] * g_radius;   // the camera follows the point it looks at
    zn = std::max(zn - ahead, g_radius * 0.05f);
    zf -= ahead;
    // A soft edge is measured in clip z, which runs far / (far - near) faster than the distance:
    // the game's near plane is close by, so its edges are as wide as their materials say.
    if (g_mode == RenderMode::GameShader && (g_guest_soft ||
        std::any_of(g_game_mats.begin(), g_game_mats.end(), [](const GameMatGPU& g) { return g.ok && g.depthSlots; })))
        zn = std::min(zn, zf * 0.02f);
    if (g_portrait.on) zn = std::min(zn, castlemist::extract::kPortraitNear);
    if (planes) { planes[0] = zn; planes[1] = zf; }
    const Vec3 at{g_center.x + g_focus[0] * g_radius, g_center.y + g_focus[1] * g_radius, g_center.z + ahead};
    eye = Vec3{at.x, at.y, at.z - camDist};
    view = lookAt(eye, at, {0, 1, 0});
    proj = perspective(g_fov_y, aspect, zn, zf);
    proj.m[8] += g_jitter[0];
    proj.m[9] += g_jitter[1] + g_shift_y;
}

// Baked effects: the model's clouds/emitters/lights, and the reference sim that runs them
// (castlemist::fxsim; docs/superpowers/specs/2026-10-28-reference-sim-design.md).
inline std::vector<ParticleCloudCPU>   g_fxClouds;
inline std::vector<ParticleEmitterCPU> g_fxEmitters;   // in the sim's emitter order (SimInput::emitters)
inline std::vector<EffectLightCPU>     g_fxLights;
inline std::unique_ptr<castlemist::fxsim::Sim> g_fxSim;
inline bool                            g_show_effects = true;
inline float                           g_fxIntensity = kSpriteIntensity; // additive moderation (GW2_FXINTENSITY)
inline Vec3                            g_fxWindDir{0.94f, 0.33f, 0.10f}; // GW2_WINDDIR; not used until fxsim models wind
inline float                           g_fxWindGust = 1.0f;   // GW2_WIND; likewise
inline LARGE_INTEGER                   g_fx_qpc_last{};
inline bool                            g_fx_qpc_init = false;
// The effects' playback state (particles.cpp; the Particle Browser drives it).
inline uint64_t                        g_fxGeneration = 0;   // +1 per capture_effects (the browser keys its inspector on it)
inline uint32_t                        g_fxSeed = 1;
inline float                           g_fxSpeed = 1.0f;
inline bool                            g_fxPaused = false;
inline std::vector<bool>               g_fxSolo;   // per SimInput emitter; empty or mismatched = all drawn
inline std::vector<int>                g_fxBones;  // per SimInput emitter: its bone in g_joints, -1 none (by token, once per model)
inline bool                            g_fxPosed = false;   // a clip has moved the emitters off their bind-pose joints
inline bool                            g_fxLate = true;     // the simulation stood still while the bones went on
inline castlemist::fxsim::ClipWay      g_clip_way;
inline castlemist::fxsim::Came         g_came = castlemist::fxsim::Came::Put;   // how the bones came to where this frame has them

inline ComPtr<ID3D11VertexShader>      g_partVs;
inline ComPtr<ID3D11PixelShader>       g_partPs;
inline ComPtr<ID3D11PixelShader>       g_partPsStraight;   // SrcAlpha source blends (shaders.h)
inline ComPtr<ID3D11InputLayout>       g_partIl;
inline ComPtr<ID3D11Buffer>            g_partVb;          // dynamic, rebuilt each frame
inline ComPtr<ID3D11Buffer>            g_partCb;          // mvp, soft edge
inline UINT                            g_partVbCap = 0;   // capacity in vertices
inline ComPtr<ID3D11BlendState>        g_blendAdd;        // additive (glow)
inline ComPtr<ID3D11ShaderResourceView> g_softDisc;       // procedural soft radial sprite

ComPtr<ID3D11ShaderResourceView> make_srv(const std::vector<uint8_t>& px, int w, int h); // fwd

// ---------------------------------------------------------------------------
// Cross-file entry points. Each is defined in the .cpp named beside it.
// ---------------------------------------------------------------------------

// device.cpp
bool create_device(HWND hwnd);
void create_targets();
void create_frame_targets();   // every target of g_w x g_h but the window's own (photo.cpp makes a second set)
bool init_pipeline();
ComPtr<ID3D11ShaderResourceView> make_srv(const std::vector<uint8_t>& px, int w, int h);
ComPtr<ID3D11ShaderResourceView> make_srv_half(ID3D11ShaderResourceView* full);
ComPtr<ID3D11ShaderResourceView> make_solid(uint8_t r, uint8_t g, uint8_t b, uint8_t a);
ComPtr<ID3D11ShaderResourceView> make_solid_cube(uint8_t level);
/// The cubemap of a "DDS " file (GameSamplerCPU::cube) on @p dev; null when it is none.
ComPtr<ID3D11ShaderResourceView> make_cube(ID3D11Device* dev, const std::vector<uint8_t>& dds);
ComPtr<ID3D11ShaderResourceView> make_solid_float(float v);
LONGLONG now_qpc();

// glass_material.cpp
/// Compiles kGlass and makes its states. On failure g_glassPs stays null and no material is glass.
void init_glass_pipeline();
void release_glass_pipeline();
/// The glass of @p m, or one with `on` false when its shader does not draw the scene.
GlassGPU build_glass(const GameMaterial& m, const ModelPreview& model);
/// A solid surface that is a window onto its own cube texture (kCubeWindowShader), drawn by the glass pass; off for
/// any other shader.
GlassGPU build_cube_window(const GameMaterial& m, const ModelPreview& model);

/// The second picture of a solid material that has one (kGlowShader and the four beside it): it goes over the surface
/// drawn as always. Off for any other shader.
GlassGPU build_layer(const GameMaterial& m, const ModelPreview& model);
/// Draws it on the pixels of @p s that show.
void draw_layer(const SubMesh& s, const MaterialGPU& mat, Vec3 eye);

/// A two-texture coloured glow (kGateShader), drawn by the glass pass; off for any other shader.
GlassGPU build_gate(const GameMaterial& m, const ModelMaterialCPU& mat, const ModelPreview& model);
/// Its colours at rest, or with the constants a clip sets (@p now). Nothing on real glass.
void set_gate_colours(GlassCB& cb, const ModelMaterialCPU& m, const LiveConstants* now);
/// Draws @p s with @p mat's glass over what is on the target, then binds the Full pipeline back.
/// g_cb, the vertex and index buffers must already be set for @p s.
void draw_glass(const SubMesh& s, const MaterialGPU& mat, Vec3 eye);
/// Only the depth of a solid pane.
void draw_glass_depth(const SubMesh& s, const MaterialGPU& mat, Vec3 eye);

// game_material.cpp
UINT8 game_write_mask(uint32_t passFlags);
ComPtr<ID3D11BlendState> make_blend_state_from_bgfx(uint64_t state, uint32_t passFlags = 0x4000u);
ComPtr<ID3D11BlendState> make_opaque_blend_state(uint32_t passFlags);
/// How much of the effect that is drawn now is there, 1: all. for_each_worn() sets it.
inline float g_guest_strength = 1;
/// Sets the blend state @p own of something solid, or one that mixes it with what is behind it by g_guest_strength.
void set_solid_blend(ID3D11BlendState* own);
UINT game_cb_size(const std::vector<GameShaderUniform>& u, uint32_t constBuf);
void game_fill_cb(std::vector<uint8_t>& buf, const std::vector<GameShaderUniform>& u,
                  uint32_t constBuf, const std::map<std::string, std::vector<float>>& vals,
                  const std::vector<GameConstOverride>& consts);
ComPtr<ID3D11Buffer> game_build_cb(const std::vector<GameShaderUniform>& u, uint32_t constBuf,
                                   const std::map<std::string, std::vector<float>>& vals,
                                   const std::vector<GameConstOverride>& consts);
void game_update_cb(ID3D11Buffer* b, const std::vector<GameShaderUniform>& u, uint32_t constBuf,
                    const std::map<std::string, std::vector<float>>& vals,
                    const std::vector<GameConstOverride>& consts);
/// Refills both of @p g's cbuffers from @p vals and its constants, scrolling its UV
/// sets by its texTransforms at @p seconds (game_tex_transform_consts). @p seconds is
/// the caller's double clock: the float `Time` uniform steps by 62.5 ms after ~6 days.
/// @p clip (may be null): the material's clip-driven state this frame (eval_clip_material),
/// its UV offsets added to the scroll and its constants written over the material's.
void game_update_mat_cbs(GameMatGPU& g, const std::map<std::string, std::vector<float>>& vals, double seconds,
                         const castlemist::extract::ClipMaterialFrame* clip = nullptr);
/// True when @p g scrolls a UV set its shaders transform (it needs repainting to move).
bool game_mat_scrolls(const GameMatGPU& g);
UINT game_sem_off(const char* semantic, UINT index);
/// The samplers @p g reads its textures with, on slots 0-15; the shared one everywhere for null.
void bind_game_samplers(const GameMatGPU* g);
bool build_one_game_mat(const GameMaterial& c, const ModelPreview& model, GameMatGPU& g,
                        const std::vector<ComPtr<ID3D11ShaderResourceView>>& srvs);
/// As above with the material's own textures; albLumSum/albWSum (may be null) accumulate albedo luminance.
/// `uploaded` (may be null; one entry per model texture) keeps each texture's upload for the next material.
bool build_one_game_mat(const GameMaterial& c, const ModelPreview& model, GameMatGPU& g, double* albLumSum,
                        double* albWSum, std::vector<ComPtr<ID3D11ShaderResourceView>>* uploaded = nullptr);
/// @p uploaded: the model's textures already on the GPU, by position (empty where not).
std::vector<ComPtr<ID3D11ShaderResourceView>> build_materials(const ModelPreview& model);
void build_game_materials(const ModelPreview& model, std::vector<ComPtr<ID3D11ShaderResourceView>> uploaded);
void setup_game_uniforms();
void apply_env_uniforms();

// part_view.cpp
void init_parts(const ModelPreview& model);   ///< one part per g_subs entry; needs their `ordinal`
void set_part_clips(const ModelPreview& model);
void update_parts();                          ///< SubMesh::partShown for the selected clip and playhead

// shape_view.cpp
void init_shapes(const ModelPreview& model);
void update_shapes();   ///< the vertices for the selected clip (or the mix) at the playhead
/// g_cloth_rest got new vertices from outside: they are the shapes' new rest.
void shapes_given_vertices(size_t first, size_t count);
/// g_cloth_rest without what the shapes add.
std::vector<GVertex> vertices_without_shapes();

// geometry.cpp
/// Copies @p count vertices of g_cloth_rest from @p first on to every buffer that has them.
bool upload_vertices(size_t first, size_t count);

// material_preview.cpp
/// Frees the thumbnail targets and sphere when they were made on the current view's device.
void release_material_preview();

// geometry.cpp
bool upload_scene_model(const ModelPreview& model, SceneModelGPU& out);

// skeleton.cpp
void build_skeleton(const ModelPreview& model);
void rebuild_skel_lines();
void compute_clip_world(std::vector<castlemist::granny::PoseXform>& out);   // the clip's pose, without the turn to the camera
void compute_world(std::vector<castlemist::granny::PoseXform>& out);        // the pose as drawn
std::vector<GVertex> posed_vertices();          // the shared buffer's vertices as they are drawn now
bool rig_posed();                               // a clip, a mix, the user or a turn to the camera moves the skin
void turn_billboards(std::vector<castlemist::granny::PoseXform>& pose);     // billboard_view.cpp: last of all
void set_aim_rig(const ModelPreview& model);
void set_stand_rig(const ModelPreview& model);  // ground_view.cpp
void step_stand();                              // once a frame, before step_aim()
void set_spring_rig(const ModelPreview& model); // spring_view.cpp
void springs_beside_cloth();                    // the same, after the cloth was turned on or off
bool springs_shown();                           // the model has swinging bones, and they are on
void step_springs();                            // once a frame, after step_aim
void step_aim();                                // once a frame, after the clip's time moved on
void update_bone_palette();
bool cpu_skin_into(ID3D11Buffer* dst);
/// What cpu_skin_into() does to vertex @p i, when one bone alone moves it; else nothing (skeleton.cpp).
Mat4 posed_by_bone(size_t i);

// plant_view.cpp
struct PlantCB;
enum class PlantPass : int;
bool plants_sway();                             // the picture being drawn has plants in the wind
bool plants_moving();                           // and one of them is on show, with nothing paused
void step_plants();                             // once a frame
PlantCB plant_now();                            // the wind of this moment, in the space the model is drawn in
/// Binds the shader, corners and values that draw a part of @p material in the wind; false, with nothing bound:
/// it stands still. The caller binds its own again after the draw.
bool bind_plant(PlantPass pass, size_t material);

// pose_view.cpp
bool by_hand(std::vector<castlemist::granny::PoseXform>& out);   // the pose the user made; false: none is on show
void forget_hand_pose();                        // another model
void draw_pose_handles();                       // the dots and rings, over the finished frame

// model_renderer.cpp: draws s with the bound shaders as the client does: a triangle with a
// reversed copy is culled by its material (passFlags), or both copies tie on depth and the
// inward one shows in patches; the rest stay two-sided. Leaves g_ib and g_rsSolid bound.
void draw_game_geometry(const SubMesh& s, uint32_t passFlags);

// lighting.cpp
void post_process_relight();
void render_light_prepass(ID3D11Buffer* vbUse);
void debug_dump_light_buffer();
void render_scene_light_prepass(const Mat4& sceneRot, const Mat4& VP);

// debug_view.cpp
/// The colour-by draw (g_color_by != Off): every visible submesh of every LOD copy in
/// its debug colour, straight to the bound target; @p wire draws it as a wireframe.
void render_color_by(const Mat4& view, const Mat4& proj, const Vec3& lightDir, bool wire);
void clear_color_by_model();   // drops this model's islands (clear_model)
/// The colour-by draw can replace the mesh draw this frame: its shaders compiled (on the
/// first call) and, colouring by UV island, the model's islands built. False falls back to
/// the ordinary draw, and the legend says the colouring is unavailable.
bool color_by_drawable();

// normal_view.cpp
inline bool normal_mode(ColorBy by) { return by == ColorBy::NormalMap || by == ColorBy::WorldNormal; }
/// Reads off @p c what the normal views and the cutoff slider need of @p g (single model only).
void prepare_debug_shaders(const GameMaterial& c, GameMatGPU& g);
/// The pixel shader to shade @p g with: its own, or with the cutoff moved the edited one.
ID3D11PixelShader* game_ps(GameMatGPU& g);
/// Whether @p g is drawn with a moved cutoff now.
bool cutoff_moved(const GameMatGPU& g);
/// Binds the moved cutoff's value at dxbc_patch::kCutoffRegister. Nothing while it is not moved.
void bind_cutoff();
/// lighting.cpp: the picture so far into g_behindSRV, for GameMatGPU::sceneSlots.
bool copy_scene_behind();
/// lighting.cpp: the depth of what is drawn so far into g_sceneDepthSRV, for GameMatGPU::depthSlots.
bool capture_scene_depth(float near_plane, float far_plane);
/// worn_view.cpp: the ground under the character as PSDepth wants it. False: there is none, @p out is zero.
bool ground_shown(float out[4]);
/// normal_view.cpp: the depth buffer (g_dsv) into g_nvDepth, which shaders can read.
bool copy_depth();
/// The depth buffer as copy_depth() found it.
void restore_depth();
bool normal_view_drawable();
void render_normal_view(const Mat4& view, const Mat4& proj);
/// One copy's normal maps, called by render_game_copy with every game constant set.
void draw_normal_maps(ID3D11Buffer* vbUse, const Mat4& model, const Mat4& mvp);
std::vector<ColorByRow> normal_view_legend(size_t max_rows);

// model_renderer.cpp
/// render_game's draw with the normal maps in place of the shading.
void render_game_normals(ID3D11Buffer* vbUse);

// particles.cpp
void capture_effects(const ModelPreview& model);
void clear_effects();
void update_particles(float dt);
void render_particles(const Mat4& mvp);
/// Sprites with the materials of the model on show. @p solid: something solid may be behind them (soft edges).
void draw_sprites(const SpriteSet& sprites, const Mat4& mvp, bool solid);
bool effects_present();

// lod_view.cpp
/// Builds g_lod_levels and g_lod_cells from g_subs (set_model), marks the stand-in
/// submeshes' labels and shows the default level (the first).
void init_lod_view();
/// Shows level @p level of g_lod_levels alone: every submesh's visibility and index set
/// (from g_lod_cells).
void apply_lod_level(int level);
/// Side by side: the copy the overlays that belong to one copy (particles, file-driven cloth)
/// are drawn on -- the middle one (extract::lod_view_primary_copy); 0 otherwise.
int lod_primary_copy();
/// Side by side: the x offset of that copy (lod_primary_copy); 0 otherwise.
float lod_primary_offset();
/// Side by side: the radius of one copy as drawn -- g_radius through the object (gizmo)
/// transform and the orbit (extract::lod_view_scaled_radius) -- which places the row
/// camera's near and far planes.
float lod_copy_radius();
/// Side by side: the half-extents along the view axes of one copy as drawn -- the model's
/// box (g_half_extent) through the object transform and the orbit
/// (extract::lod_view_drawn_half_extents).
void lod_copy_half_extents(float out[3]);
/// Side by side: the half-width the row spaces its copies by -- lod_copy_half_extents' x
/// widened by its depth for main_camera's frustum (extract::lod_view_row_half_width), so
/// neighbours keep a gap on screen, not just in the world.
float lod_copy_spacing();

/// @brief Calls @p fn(copy) once per copy of the model to draw this frame, with
///        g_copy_offset_x and the submeshes set for it. Side by side (with two levels or
///        more): once per level, left to right, each from g_lod_cells; every submesh's own
///        pick (index set, visibility, range) is put back afterwards, and g_lod_level is
///        never touched. Otherwise once, with the selection as it is. Allocates nothing.
template <class F>
void for_each_lod_copy(F&& fn) {
    const size_t n = g_lod_levels.size(), m = g_subs.size();
    if (!g_lod_side_by_side || n < 2 || g_lod_cells.size() != n * m) {
        fn(0);
        return;
    }
    g_lod_saved.clear();   // capacity m, reserved by init_lod_view
    for (const SubMesh& s : g_subs) g_lod_saved.push_back({s.lod, s.visible, s.indexStart, s.indexCount});
    const float spacing = lod_copy_spacing();
    for (size_t i = 0; i < n; ++i) {
        const LodCell* row = g_lod_cells.data() + i * m;
        for (size_t k = 0; k < m; ++k) {
            SubMesh& s = g_subs[k];
            s.visible = row[k].set >= 0 && !s.discarded;
            if (!s.visible) continue;
            s.lod = row[k].set;
            s.indexStart = row[k].start;
            s.indexCount = row[k].count;
        }
        g_copy_offset_x = castlemist::extract::lod_view_offset(static_cast<int>(i), static_cast<int>(n), spacing);
        fn(static_cast<int>(i));
    }
    g_copy_offset_x = 0.0f;
    for (size_t k = 0; k < m; ++k) {
        SubMesh& s = g_subs[k];
        const LodSaved& v = g_lod_saved[k];
        s.lod = v.lod;
        s.visible = v.visible;
        s.indexStart = v.start;
        s.indexCount = v.count;
    }
}

// cloth_bridge.cpp
ID3D11Buffer* cloth_step_and_upload();

// gizmo.cpp
Mat4 object_matrix();
bool gizmo_identity();
Mat4 giz_view_transform();
/// The single model's world matrix: the object (gizmo) transform, the orbit, then the
/// side-by-side offset of the copy being drawn (g_copy_offset_x).
Mat4 model_matrix();
Mat4 compute_giz_mvp();
void build_gizmo_verts(std::vector<ColVtx>& v, size_t* gridVerts = nullptr);
void draw_gizmo(const Mat4& gizMVP);
int  gizmo_hit(int mx, int my);

// scene.cpp
void render_scene();
int  scene_pick(int sx, int sy);
void render_focus_inset();
void render_scene_game();

// model_renderer.cpp
void render_game(ID3D11Buffer* vbUse);

// riders.cpp
/// Poses the riders for this frame, after the model's own clip has moved on.
void step_riders();
/// Runs @p draw once per rider, whose model stands in for the view's meanwhile. It is given the
/// posed vertices the game's shaders take.
void for_each_rider(const std::function<void(ID3D11Buffer*)>& draw);

// worn_view.cpp
/// Takes on ModelPreview::live after the model's rig is up. What ran on the last model and is on this one too goes on.
void set_worn(const ModelPreview& model);
/// The last model is gone: nothing of it stays on the device.
void drop_worn_model();
void step_worn();                               // once a frame, before the body is posed
void place_worn();                              // and after: the effects go where its bones are
bool worn_moves_bones();                        // pieces with bones that move by themselves are on show
bool worn_moving();
void pose_worn(std::vector<castlemist::granny::PoseXform>& pose);
/// Runs @p draw once per effect with meshes, after the model: what they are made of is see-through.
void for_each_worn(const std::function<void(ID3D11Buffer*)>& draw);
bool worn_has_sprites();
void draw_worn_sprites(const Mat4& mvp);

} // namespace castlemist::render
