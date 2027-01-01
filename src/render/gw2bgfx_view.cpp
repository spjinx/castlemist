/// @file
/// @brief The "Game 1:1" surface: GW2's own shaders, geometry and state, on a
///        bgfx device of its own, inside one of the app's child windows.
///
/// The drawing logic here is the same as tools/viewer/gw2bgfx/viewer.cpp -- the
/// AMAT shader blobs go to bgfx::createShader as stored, the effect's
/// renderState goes into the state word the client would have built, vertex
/// buffers upload without repacking, and the layout is what
/// GrFvf_BuildVertexLayout produces. What is new is the lifetime: the tool owns
/// a process, this owns a window, so resources are created and destroyed per
/// model rather than leaked until exit.
///
/// castlemist::render is untouched by this file.

#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/character_camera.h"
#include "castlemist/render/portrait_view.h"

#ifndef CASTLEMIST_HAVE_BGFX

// Configured without external/bgfx. Everything still links; the UI asks
// available() and hides the mode.
namespace castlemist::gw2bgfxview {
static const std::string kUnavailable = "built without bgfx (external/bgfx missing)";
bool available() { return false; }
bool initialize(HWND) { return false; }
bool device_lost() { return false; }
void shutdown() {}
bool on_resize(int, int) { return false; }
bool set_model(Gw2Dat&, uint32_t, std::string& error, DecodedTextures*, uint64_t) { error = kUnavailable; return false; }
std::shared_ptr<DecodedTextures> decode_model_textures(Gw2Dat&, uint32_t, const std::atomic<bool>*, uint64_t) { return nullptr; }
bool upload_decoded(DecodedTextures&) { return false; }
void drop_decoded(DecodedTextures&) {}
void set_atlas_textures(const ModelTextureCPU*, const ModelTextureCPU*) {}
void set_uniform_overrides(const std::map<std::string, std::array<float, 4>>&) {}
void clear_model() {}
bool has_model() { return false; }
void orbit(float, float) {}
void zoom(float) {}
void reset_view() {}
ViewTurn view_turn() { return {}; }
void set_view_turn(const ViewTurn&) {}
void place_portrait(const castlemist::extract::PortraitCamera&) {}
bool at_portrait() { return false; }
std::optional<PortraitNow> portrait() { return std::nullopt; }
void place_character(const castlemist::render::CharacterPlace&) {}
void copy_main_look() {}
void set_rig_turn(float, float) {}
void set_rotation_trim(float, float, float) {}
void rotation_trim(float out[3]) { out[0] = out[1] = out[2] = 0.0f; }
void set_force_two_sided(bool) {}
bool force_two_sided() { return false; }
bool has_skeleton() { return false; }
bool is_animating() { return false; }
int skeleton_bone_count() { return 0; }
int animation_count() { return 0; }
const char* animation_name(int) { return ""; }
float animation_duration(int) { return 0.0f; }
uint64_t animation_token(int) { return 0; }
float animation_move_speed(int) { return 0.0f; }
uint32_t animation_bank_file(int) { return 0; }
int malformed_clip_count() { return 0; }
const std::string& malformed_clip_message(int) { return kUnavailable; }
void set_animation(int) {}
void play_clip_run(const castlemist::render::ClipRun&) {}
const castlemist::render::ClipRun& clip_run() {
    static const castlemist::render::ClipRun none;
    return none;
}
int current_animation() { return -1; }
void set_anim_time(float) {}
void begin_pose_mix(castlemist::granny::PoseMixer::Clips, std::shared_ptr<const std::vector<castlemist::extract::ClipVisTracks>>) {}
void set_pose_mix(const std::vector<castlemist::granny::MixLayer>&, float, float, float) {}
void end_pose_mix() {}
void set_ground_offset(float, float) {}
void set_hand_pose(std::vector<castlemist::granny::PoseXform>) {}
bool set_riders(Gw2Dat&, std::shared_ptr<const castlemist::extract::RiderScene>, std::string& error) { error = kUnavailable; return false; }
bool has_riders() { return false; }
bool rider_holds_pose() { return false; }
float anim_time() { return 0.0f; }
void set_playing(bool) {}
bool is_playing() { return false; }
void set_playback_speed(float) {}
float playback_speed() { return 1.0f; }
void set_part_shown(uint32_t, bool) {}
void reset_parts() {}
bool has_clip_shapes() { return false; }
void hold_shape(const std::string&, float) {}
void release_shapes() {}
float shape_weight(const std::string&) { return 0.0f; }
bool set_effects(const ModelPreview&) { return false; }
void set_show_effects(bool) {}
size_t effect_sprites() { return 0; }
void set_ground(const castlemist::extract::SlopedGround&) {}
bool can_stand_on_ground() { return false; }
bool effect_origin(size_t, float[3]) { return false; }
bool moves_by_itself() { return false; }
int part_state(uint32_t) { return -1; }
int skinned_draw_count() { return 0; }
void render() {}
bool save_screenshot(const char*) { return false; }
bool bake_model_textures(ModelPreview&) { return false; }
bool bake_model_atlas(ModelPreview&, uint32_t, const std::set<uint32_t>*, BakeLight, const BakeHost&) { return false; }
bool load_character_rig(Gw2Dat&, uint32_t, std::string& error) { error = kUnavailable; return false; }
struct CharacterRig {};
std::shared_ptr<CharacterRig> read_character_rig(Gw2Dat&, uint32_t, std::string& error) { error = kUnavailable; return nullptr; }
bool load_character_rig(Gw2Dat&, CharacterRig&, std::string& error) { error = kUnavailable; return false; }
bool character_mode() { return false; }
void set_character_shape(const std::vector<BoneShape>&) {}
void set_character_morphs(const std::vector<std::pair<uint64_t, float>>&) {}
bool character_has_morph(uint64_t) { return false; }
void set_character_bounds(const float[3], float) {}
bool equip(Gw2Dat&, const EquipItem&, std::string& error) { error = kUnavailable; return false; }
void unequip(int) {}
void set_in_combat(bool) {}
bool in_combat() { return false; }
bool has_combat_look() { return false; }
void advance_worn(double) {}
void set_worn_more(Gw2Dat&, std::shared_ptr<const castlemist::extract::WornMore>) {}
bool set_part_atlas(int, const ModelTextureCPU*, const ModelTextureCPU*) { return false; }
void set_part_atlases(const std::vector<int>&, const ModelTextureCPU*, const ModelTextureCPU*) {}
void set_character_glow(const ModelTextureCPU*) {}
void set_character_emblem(std::shared_ptr<const std::vector<uint8_t>>) {}
void set_character_uniform(const std::string&, const std::array<float, 4>&) {}
std::vector<PartInfo> equipped_parts() { return {}; }
std::vector<std::string> character_bone_names() { return {}; }
std::vector<std::string> part_bone_names(int) { return {}; }
int draw_count() { return 0; }
std::string draw_label(int) { return {}; }
int draw_slot(int) { return -1; }
int draw_mesh(int) { return -1; }
int draw_material(int) { return -1; }
bool draw_user_hidden(int) { return false; }
void set_draw_user_hidden(int, bool) {}
void set_speed(float) {}
float speed() { return 1.0f; }
const std::string& last_status() { return kUnavailable; }
struct View {};
View* create_view(HWND, std::string& error) { error = kUnavailable; return nullptr; }
void destroy_view(View* view) { delete view; }
ViewScope::ViewScope(View*) : previous_(nullptr), switched_(false) {}
ViewScope::~ViewScope() {}
View* current_view() { return nullptr; }
int view_count() { return 0; }
} // namespace castlemist::gw2bgfxview

#else

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <bgfx/bgfx.h>
#include <bgfx/platform.h>
#include <bx/math.h>

#include <xatlas.h>

#include <d3d11.h>
#include <wrl/client.h>

#include "castlemist/extract/aim_pose.h"
#include "castlemist/extract/billboard_pose.h"
#include "castlemist/extract/ground_pass.h"
#include "castlemist/extract/grounded_rig.h"
#include "castlemist/extract/spring_bones.h"
#include "castlemist/render/spring_view.h"
#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/back_item.h"
#include "castlemist/extract/clip_shapes.h"
#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/cloth_mesh.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/material_edit.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/exportgltf/png_cache.h"
#include "castlemist/format/infusions.h"
#include "castlemist/format/dds.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/render/device_maker.h"
#include "castlemist/native/granny_clips.hpp"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/gw2_atex.hpp"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/model_view.h"
#include "castlemist/render/plant_view.h"
#include "castlemist/extract/rider_scene.h"
#include "castlemist/render/character_rig.h"
#include "castlemist/extract/weapon_place.h"
#include "castlemist/world/surface_rules.h"

#include "amat_load.h"
#include "detail/atlas_resample.h"
#include "detail/backlight_hold.h"
#include "detail/time_use.h"
#include "detail/game_light_axes.h"
#include "detail/game_uniforms.h"
#include "detail/mesh_bake.h"
#include "detail/shaders.h"
#include "bgfx_draw.h"
#include "gr_fvf.h"
#include "gr_token.h"
#include "castlemist/extract/trail.h"
#include "castlemist/extract/worn_live.h"
#include "gw2bgfx_effects.h"
#include "detail/trail_sprites.h"
#include "stage_fx_run.h"
#include "world_plants.h"
#include "gw2bgfx_own_shader.h"
#include "gw2bgfx_order.h"
#include "gw2bgfx_trace.h"
#include "gw2bgfx_uniforms.h"
#include "reversed_twins.h"

using namespace gw2bgfx;
namespace mdl = castlemist::model;
namespace atlas_bake = castlemist::render::atlas_bake;

namespace castlemist::gw2bgfxview {
namespace {

/// Milliseconds for playback. Not GetTickCount64: that moves in steps of 15.6 ms, so at 60 frames a
/// second some frames stood still and others took two steps.
double clockMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Vec4 {
    float v[4];
};

/// Reset flags for the surface. Deliberately NOT `BGFX_RESET_VSYNC`.
///
/// This view lives in a child window and is painted from `WM_PAINT` on the UI
/// thread, so `bgfx::frame()` runs there too. With vsync on, every frame blocks
/// that thread until the next vblank -- about 16 ms.
///
/// That was survivable while the surface only painted on demand: one blocked
/// frame per mouse-drag step is invisible. It stopped being survivable once
/// animation playback started driving a repaint per screen refresh,
/// because then the UI thread is inside `frame()` essentially all the time. The
/// whole window goes treacly: dragging to rotate stutters or appears to stop
/// outright, and clicking a different entry in the list feels dead.
///
/// A thread of its own waits for the screen (castlemist/ui/frame_pacer.h), so vsync
/// only adds a blocking wait on top of a cadence that exists anyway. Dropping it
/// gives the message loop its thread back. Tearing is not a concern for a
/// composited child window presenting at the screen's rate.
///
/// `BGFX_RESET_MAXANISOTROPY`: without it bgfx's D3D11 backend builds every sampler with
/// MaxAnisotropy 1, so the `BGFX_SAMPLER_*_ANISOTROPIC` flags on the asset textures did
/// nothing and surfaces seen at a shallow angle smeared. From upstream castlemist 5028893
/// (Ridwan Hidayatullah, MIT).
constexpr uint32_t kResetFlags = BGFX_RESET_MAXANISOTROPY;

/// @name bgfx views
/// The model is view 0. The bakes' offscreen passes have their own, untouched by it, and so
/// does the copy of the opaque scene that glass and soft edges read, which has to be drawn before
/// the model: initialize() orders it first, then the pass that turns its depth buffer into what
/// the game's shaders read (bgfx runs views by number otherwise). The create_view()
/// surfaces come after them; each renders in frames of its own, so they share these two.
/// @{
constexpr bgfx::ViewId kBakeView = 1;
constexpr bgfx::ViewId kBakeBlitView = 2;
constexpr bgfx::ViewId kSceneCopyView = 3;
constexpr bgfx::ViewId kSceneDepthView = 4;
constexpr bgfx::ViewId kFirstViewId = 5;   ///< of create_view()
constexpr int kMaxViews = 8;
/// @}

/// AMAT texture role 36: the scene behind the surface, which refracting glass samples.
constexpr uint32_t kRoleSceneColour = 36;
/// AMAT texture role 35: how far the scene behind it is, for a soft edge, or a stipple's noise
/// (shader_recipe.h reads_scene_depth).
constexpr uint32_t kRoleSceneDepth = 35;
/// "stereoparams", for a picture of two eyes.
constexpr uint32_t kRoleTwoEyes = 38;
/// That distance where nothing solid is drawn (game_shader.cpp kRoleSceneDepth).
constexpr float kFarSceneDepth = 1.0e6f;
/// The background, as setViewClear takes it. The scene copy clears to the same colour with
/// alpha 0 (State::sceneTex).
constexpr uint32_t kClearColour = 0x20242bff;

/// The paper-doll studio rig, evaluated -- the values the engine supplies that
/// do not come out of the archive. Measured from the client; see
/// docs/research/gw2-engine-uniform-values.md.
/// The light directions are in GAME axes; engineUniforms() turns them to this view's.
const std::map<std::string, Vec4> kEngineUniforms = {
    {"shRed",   {{0.19360f, 0.08209f, 0.13942f, 0.66239f}}},
    {"shGreen", {{0.22712f, 0.09183f, 0.18630f, 0.65143f}}},
    {"shBlue",  {{0.29937f, 0.11538f, 0.25859f, 0.69094f}}},
    {"shSun",       {{-0.46890f, -0.60577f, -0.64279f, 0.0f}}},
    {"shSunColor",  {{0.95120f, 0.99645f, 1.05000f, 1.05f}}},
    {"shSunData",   {{-0.46890f, -0.60577f, -0.64279f, -1.0f}}},
    {"BacklightColor",     {{1.5f, 1.5f, 1.5f, 1.5f}}},
    {"BacklightDirection", {{0.66341f, 0.38302f, -0.64279f, 0.0f}}},
    // The engine's per-model colour. 0.5 is the neutral value the shaders are written around
    // (AMAT 57606: (ModelColor - 0.5) * k + 0.5; foliage: albedo * ModelColor * 2, rgb or w),
    // and map placements store 0x80 for it. What the client binds here is not read. The D3D
    // world view uses the same value (world_view.cpp).
    {"ModelColor", {{0.5f, 0.5f, 0.5f, 0.5f}}},
    // What the skin and hair shaders make of the light at 0, 0.5 and 1 (render/detail/game_uniforms.h).
    // Left at zero it takes the base colour away: grey skin.
    {"CharLightCurve", {{castlemist::render::kCharLightCurve[0], castlemist::render::kCharLightCurve[1],
                         castlemist::render::kCharLightCurve[2], castlemist::render::kCharLightCurve[3]}}},
    // Shadowing off: zero here plus a white gSs15 collapses the chain to
    // "fully lit", the right answer with no shadow-caster pass.
    {"WorldToShadowA", {{0, 0, 0, 0}}},
    {"WorldToShadowB", {{0, 0, 0, 0}}},
    {"WorldToShadowC", {{0, 0, 0, 0}}},
    {"WorldToShadowD", {{0, 0, 0, 0}}},
    {"LightCount",            {{0, 0, 0, 0}}},
    {"LightPointAndSpotData", {{0, 0, 0, 0}}},
    // A VECTOR; broadcasting one value wrecks the specular exponent.
    {"LightBuffer",  {{0.25f, 4.0f, 1.0f / 128.0f, 128.0f}}},
    {"TexelOffset",  {{0, 0, 0, 0}}},
    {"AlphaRef",     {{0.25f, 0.25f, 0.25f, 0.25f}}},
    // fxclr defaults to 0 = "fully faded out", and the stipple-discard shaders
    // then discard every pixel.
    {"fxclr",          {{1, 1, 1, 1}}},
    {"StippleDensity", {{0, 0, 0, 0}}},
    {"StencilId",      {{0, 0, 0, 0}}},
    {"FogColorNearMinusFar", {{0, 0, 0, 0}}},
    {"FogColorFar",          {{0, 0, 0, 0}}},
    {"FogColorHeight",       {{0, 0, 0, 0}}},
    {"FogDepthCue",          {{0, 0, 0, 0}}},
    {"FogParam0",            {{0, 0, 0, 0}}},
    {"TexTransform0A", {{1, 0, 0, 0}}}, {"TexTransform0B", {{0, 1, 0, 0}}},
    {"TexTransform1A", {{1, 0, 0, 0}}}, {"TexTransform1B", {{0, 1, 0, 0}}},
    {"TexTransform2A", {{1, 0, 0, 0}}}, {"TexTransform2B", {{0, 1, 0, 0}}},
    {"TexTransform3A", {{1, 0, 0, 0}}}, {"TexTransform3B", {{0, 1, 0, 0}}},
    {"TexTransform4A", {{1, 0, 0, 0}}}, {"TexTransform4B", {{0, 1, 0, 0}}},
};

/// Routes bgfx's diagnostics somewhere visible. Without this bgfx logs through
/// bx::debugPrintf, i.e. OutputDebugString, and a failed init says nothing at
/// all. Note BX_TRACE is compiled out unless bgfx was built with
/// BX_CONFIG_DEBUG=1, so in a release build only fatal() ever fires.
struct Callback : public bgfx::CallbackI {
    virtual ~Callback() {}
    void fatal(const char* path, uint16_t line, bgfx::Fatal::Enum code, const char* str) override {
        std::fprintf(stderr, "[gw2bgfx FATAL %d] %s:%u: %s\n", (int)code, path, line, str);
    }
    void traceVargs(const char* path, uint16_t line, const char* fmt, va_list ap) override {
        std::fprintf(stderr, "[gw2bgfx] %s:%u: ", path, line);
        std::vfprintf(stderr, fmt, ap);
    }
    void profilerBegin(const char*, uint32_t, const char*, uint16_t) override {}
    void profilerBeginLiteral(const char*, uint32_t, const char*, uint16_t) override {}
    void profilerEnd() override {}
    uint32_t cacheReadSize(uint64_t) override { return 0; }
    bool cacheRead(uint64_t, void*, uint32_t) override { return false; }
    void cacheWrite(uint64_t, const void*, uint32_t) override {}
    /// Writes the BGRA backbuffer bgfx hands back as a 32-bit BMP. Only ever
    /// requested by save_screenshot(), the headless GW2_GAMESHOT hook. Marks the shot
    /// done only once the file is written and closed (shotOk: whether that worked); a
    /// file it could not finish is removed, so nothing reads half a frame as a whole one.
    void screenShot(const char* path, uint32_t w, uint32_t h, uint32_t pitch, const void* data, uint32_t,
                    bool yflip) override {
        shotOk = writeBmp(path, w, h, pitch, static_cast<const uint8_t*>(data), yflip);
        if (!shotOk) std::remove(path);
        shotDone = true;
    }
    static bool writeBmp(const char* path, uint32_t w, uint32_t h, uint32_t pitch, const uint8_t* px, bool yflip) {
        FILE* f = std::fopen(path, "wb");
        if (!f) return false;
        const uint32_t row = w * 4, img = row * h;
        uint8_t hdr[54] = {'B', 'M'};
        auto put32 = [&](int at, uint32_t v) { for (int i = 0; i < 4; ++i) hdr[at + i] = uint8_t(v >> (8 * i)); };
        put32(2, 54 + img); put32(10, 54); put32(14, 40); put32(18, w);
        put32(22, uint32_t(-int32_t(h)));  // negative height: rows top-down
        hdr[26] = 1; hdr[28] = 32; put32(34, img);
        bool ok = std::fwrite(hdr, 1, sizeof hdr, f) == sizeof hdr;
        for (uint32_t y = 0; ok && y < h; ++y)
            ok = std::fwrite(px + size_t(yflip ? h - 1 - y : y) * pitch, 1, row, f) == row;
        return std::fclose(f) == 0 && ok;
    }
    bool shotDone = false;
    bool shotOk = false;
    void captureBegin(uint32_t, uint32_t, uint32_t, bgfx::TextureFormat::Enum, bool) override {}
    void captureEnd() override {}
    void captureFrame(const void*, uint32_t) override {}
};
Callback g_callback;

/// One drawable submesh, fully resolved.
struct Draw {
    bgfx::VertexBufferHandle vb = BGFX_INVALID_HANDLE;
    bgfx::IndexBufferHandle ib = BGFX_INVALID_HANDLE;
    bgfx::ProgramHandle program = BGFX_INVALID_HANDLE;
    std::vector<BgfxBlobUniform> vsU, psU;
    std::vector<std::pair<uint8_t, bgfx::TextureHandle>> textures;
    /// bgfx sampler flags by register: what the AMAT says a texture shows outside 0-1 (clamped,
    /// mirrored). UINT32_MAX: the texture's own flags, which repeat.
    std::array<uint32_t, 16> samplerFlags = [] { std::array<uint32_t, 16> a; a.fill(UINT32_MAX); return a; }();
    /// The register that samples role 36 (kRoleSceneColour), -1 for none. `textures` holds a
    /// grey stand-in for it, which the bakes read and render() swaps for the scene copy.
    int sceneSlot = -1;
    /// Draws of a geoset that samples the scene stay out of the copy: the glass must not see itself.
    bool inSceneCopy = true;
    /// The register that reads the scene's depth (kRoleSceneDepth), -1 for none or a stipple.
    /// `textures` holds the far stand-in for it, which render() swaps for the depth of the copy.
    int depthSlot = -1;
    /// The register that reads how far two eyes are apart (kRoleTwoEyes), -1 for none: nothing, on a ground.
    int eyeSlot = -1;
    /// Leaves its depth in the copy. Not the solid pass of a geoset that itself reads the depth: a
    /// glow lies on its own mesh and would fade out all over.
    bool laysDepth = true;
    std::map<std::string, Vec4> matConsts;
    /// Its shaders, followed for `Time` (detail/time_use.h); null when neither declares it.
    /// Shared by the draws of one shader pair.
    std::shared_ptr<const castlemist::render::TimeUse> timeUse;
    /// How fast the material moves each UV set by itself, in turns a second (MODL texTransforms):
    /// what TexTransform<n>A and B add over time. `scrolls`: some set its shaders read moves.
    std::array<std::array<float, 2>, castlemist::render::kGameTexTransforms> scroll{};
    bool scrolls = false;
    /// The clock alone changes what it draws (refreshTimeMoves).
    bool movesByTime = false;
    /// The model's own part of a plant: its VegPara, what the wind does to it. Without wind it is drawn as if it had none.
    std::optional<Vec4> sway;
    /// @name Clip-driven material state (clip_material_anim.h)
    /// @{
    /// clipMat: this draw's entry in State::clipMats (its MODL material's plan and current
    /// frame, shared by every draw of that material), -1 when no clip animates it.
    /// vsClip / psClip, parallel to vsU / psU and resolved at load: what of that frame each
    /// uniform takes -- -1 nothing, n / 8 + n TexTransform<n>A / B of a driven UV set n,
    /// 16 + k the frame's k-th animated constant.
    int clipMat = -1;
    std::vector<int16_t> vsClip, psClip;
    /// @}

    /// The geoset this draw came from (its index in the MODL's geoset list), for
    /// the CASTLEMIST_BGFX_TRACE dump.
    uint32_t meshIndex = 0;
    /// This geoset's MODL material index -- the same numbering
    /// ModelMaterialCPU::index uses, so bake_model_textures() can group draws
    /// by material and write results back into the right exporter slot.
    uint32_t materialIndex = 0;
    /// The geoset's vertex format; with `skinned`, it decides the vertex shader variant.
    uint32_t fvf = 0;
    /// The AMAT pass this draw is: 0 for most, 1+ for a material that also
    /// paints in a later pass (see the load loop). The bakes read pass 0 only.
    uint32_t passIndex = 0;
    /// A CPU-side copy of this geoset's raw vertex bytes (in `layout`'s
    /// format), kept only so bake_model_textures() can build a UV-remapped
    /// copy later -- render() itself only ever touches `vb`. Discarded nowhere
    /// else, so this roughly doubles a loaded model's vertex memory; models are
    /// small enough (single-digit MB) that this is not worth avoiding.
    std::vector<uint8_t> vertexBytes;
    bgfx::VertexLayout layout;
    /// The mesh's own shapes (an equipped part's; null = none), for set_character_morphs.
    std::shared_ptr<const std::vector<mdl::MorphTargetRaw>> morphs;
    bool morphed = false;   ///< `vb` has some on
    /// The vertex shader unpacks a byte tangent frame, 2 * v.zyx - 1 (variants 1 and 2 on
    /// a GR_FVF_TANGENT_FRAME geoset): vertices built for it must be packed that way.
    bool packedFrame = false;
    /// The geoset's ModelMeshDataV66.flags (GeosetRaw::flags): 0x4 / 0x1 mark a LOD
    /// stand-in (extract/model_lod_view.h).
    uint32_t meshFlags = 0;
    /// Not drawn: not at the model view's default level among the draws that BUILT
    /// (extract::lod_view_default_shown) -- a stand-in beside full-detail draws, which
    /// it would sit on top of. Still in the draw list, in order, so the bakes see it.
    bool hidden = false;
    /// The Character Creation editor's hide list (set_draw_user_hidden): not drawn,
    /// whatever its level. Cleared with the model.
    bool userHidden = false;
    /// Which State::parts entry this draw belongs to: 0 for set_model()'s model or the
    /// character rig, then one per equipped slot (equip()).
    int part = 0;
    /// The state the client would compose for a single-sided surface -- the
    /// effect's cull bits included.
    uint64_t state = 0;
    /// The same state composed with the engine's two-sided bit set, i.e. with
    /// the cull OR skipped. See State::forceTwoSided.
    uint64_t stateTwoSided = 0;
    uint32_t indexCount = 0;
    /// How many indices belong to triangles with a reversed twin -- GW2's own
    /// double-sided geometry (reversed_twins.h). Under forceTwoSided they still draw
    /// with `state`, so the material's cull picks the copy facing the camera as the
    /// client does; only the rest take `stateTwoSided`. 0 when `state` culls nothing.
    uint32_t pairedIndexCount = 0;
    /// The same triangles as `ib` with the paired ones first, so each half of the
    /// forced-two-sided draw is one slice. Only made when the draw mixes paired and
    /// lone triangles; `ib` keeps the mesh's own order for the normal draw and the
    /// UV bake, where triangle order can decide which fragment wins.
    bgfx::IndexBufferHandle ibSplit = BGFX_INVALID_HANDLE;

    /// @brief Skeleton bone index per BONE-BINDING SLOT; -1 where unresolved.
    ///
    /// This indirection is the whole trick of GW2 skinning and it is easy to get
    /// wrong. A vertex's `GR_FVF_GROUP` component is four RAW uint8s that index
    /// this geoset's own `boneBindings` table -- NOT the skeleton. Each binding
    /// is a token64 that names a bone, matched through
    /// `castlemist::model::tokenizeBoneName`. So `grbones` is uploaded per draw,
    /// indexed by binding slot, and holds only the bones this geoset actually
    /// touches (2..55 on real models) rather than the whole 294/302-bone rig.
    ///
    /// The engine agrees: `GrFvf.cpp` drops `GR_FVF_GROUP` entirely for geosets
    /// with more than 255 bone bindings, which is exactly the point at which a
    /// uint8 slot index would stop addressing a 255-entry `mat4[255]` palette.
    std::vector<int> boneSlots;
    /// A back item on the body with a pose of its own (Part::onBody, and Part::hasClip or springs): the bone of Part::rig
    /// behind each binding slot, or -1. It poses there first, then moves with the body's bone in boneSlots.
    std::vector<int> ownSlots;

    /// True when the game would skin this draw: the FVF carries both weights and
    /// indices, a rig resolved, and the slot count fits the palette. Drives the
    /// vertex-shader variant, so it is decided at load, not per frame.
    bool skinned = false;

    /// @brief Rig bone this WHOLE geoset hangs off, for a rigid attach; -1 if none.
    ///
    /// A geoset with bone bindings but NO per-vertex weights/indices is GW2's
    /// rigid attach -- a weapon blade, a shoulder pad, a helmet, a belt buckle.
    /// It is the majority case on armour: on model 291977, four of nine geosets
    /// are rigid and only five carry a vertex skin feed.
    ///
    /// The client draws these with a rigid vertex-shader variant (0 or 2), which declares no
    /// `grbones` at all (BgfxDraw_MeshDrawLoop @ 0x140AB2CA0 picks variant 1
    /// only when the mesh flags carry BOTH 0x2 and 0x4). It still animates them,
    /// because every surface carries its OWN transform -- the draw context takes
    /// `surface->transform` from surface+8 -- and for a rigid piece the engine
    /// puts the attach bone's animated world matrix there.
    ///
    /// So the bone folds into this draw's `World`/`WorldView` instead of into a
    /// palette. Without it the piece stays at bind pose while the smooth-skinned
    /// geosets around it animate: the sword hangs in the air, the pauldron slides
    /// off the shoulder. That is the "only part of the model animates" failure.
    int rigidBone = -1;
};

/// The uniform side of bgfx, for the host's uniform table (render/gw2bgfx_uniforms.h).
struct BgfxUniforms {
    using Handle = bgfx::UniformHandle;
    using Type = bgfx::UniformType::Enum;
    static Handle invalid() { return BGFX_INVALID_HANDLE; }
    static bool valid(Handle h) { return bgfx::isValid(h); }
    static const char* typeName(Type t) {
        switch (t) {
            case bgfx::UniformType::Sampler: return "Sampler";
            case bgfx::UniformType::Mat3:    return "Mat3";
            case bgfx::UniformType::Mat4:    return "Mat4";
            default:                         return "Vec4";
        }
    }
    uint32_t inUse() { return bgfx::getStats()->numUniforms; }
    void flush();
    Handle create(const std::string& name, Type type, uint16_t num) { return bgfx::createUniform(name.c_str(), type, num); }
    void destroy(Handle h) { bgfx::destroy(h); }
};

/// One model in the draw list: set_model()'s model (or, in character mode, the race
/// rig) as part 0, then one per equipped slot. Its draws carry its index (Draw::part).
struct Part {
    int slot = -1;           ///< render::character::Slot, -1 for part 0
    uint32_t fileId = 0;     ///< the model's fileId (0 when unknown)
    /// @name Attachment, for an item hung from one character bone (a socket slot)
    /// @{
    int socket = -1;         ///< bone in State::skel, -1 = skinned to the character's rig
    int grip = -1;           ///< bone in `rig`, -1 = the item's origin
    /// A cape's own bones, by token -> the bone of State::skel each moves with (bonesOnBody).
    std::unordered_map<uint64_t, int> onBody;
    /// Turns and moves a cape so that its file's back holster is where this body's is (alignToHolster), before
    /// any bone moves it.
    std::optional<std::array<float, 16>> align;
    std::string how;         ///< pair_bones' answer: "auto", "socket only", "manual"
    /// The item's own rig, when it has one (weapons often do): its draws skin and
    /// attach to this, and it is posed by `clip` (its Drawn / Stowed pose) or bind.
    mdl::Skeleton rig;
    std::vector<castlemist::granny::PoseBone> poseBones;
    std::vector<castlemist::granny::PoseXform> pose;
    castlemist::extract::BillboardRig billboards;   ///< of `rig`; turned when it hangs from a socket
    castlemist::extract::SpringRig springs;         ///< of `rig`, the same; of a cape on the body, the bones only it has
    int springBone = -1;                            ///< that cape's: the body's bone it hangs on
    std::vector<mdl::SpringBone> springOverrides;   ///< a piece on the body: its own say on the body's
    castlemist::extract::SpringState springState;
    castlemist::granny::Anim clip;
    bool hasClip = false;
    std::unordered_map<std::string, int> trackByName;
    int hidden = 0;          ///< PartInfo::hidden
    std::vector<castlemist::extract::ItemVersion> versions;   ///< PartInfo::versions
    std::vector<mdl::BoneOffset> pushes;   ///< worn armor: the character's sockets it moves
    /// A piece whose own bones move by themselves: its place in WornSet::play (-1: none), and by clip of it the track of
    /// each bone. It is posed by that in place of `clip`.
    int motion = -1;
    std::shared_ptr<const castlemist::extract::WornLive> live;
    std::vector<std::unordered_map<std::string, int>> motionTracks;
    bool moves() const { return live && !live->motions.empty(); }
    /// @}
    /// The part's atlas stand-ins (equip()); part 0 uses State::atlasDiffuse / atlasNormal.
    std::optional<ModelTextureCPU> atlasDiffuse, atlasNormal;
    bool atlasLater = false;   // EquipItem::atlasLater
    /// What infuse() puts on again (its atlas is above), what the infusion does to each of its
    /// materials, and the AMAT effect it draws them with, by the material's index.
    std::shared_ptr<const EquipItem> item;
    std::vector<std::pair<uint32_t, uint64_t>> materials;   ///< index, token
    std::map<uint32_t, uint64_t> infused;
    /// Counts for the status line.
    int geosets = 0, skipped = 0, brokenPasses = 0, missingTextures = 0, hiddenDraws = 0;
    bool emblem = false;   ///< a material has a place for a guild's emblem
    int skinned = 0, rigid = 0;
    /// The rider's: a texture of its own in place of the material's @p texture'th (invalid = none).
    std::function<bgfx::TextureHandle(uint32_t material, uint32_t texture)> given;
};

/// A model drawn beside the one on show (buildGuest). Kept apart from State::draws and parts, so that nothing which
/// lists or bakes the model meets it.
struct Guest {
    Part part;
    std::vector<Draw> draws;
    std::vector<uint32_t> order;
};

/// The people on the model (set_riders): one body's draws, submitted once per seat.
struct RiderSet : Guest {
    std::vector<bgfx::TextureHandle> textures;   ///< the body's own; its files' are State::texByFileId's
    std::unique_ptr<castlemist::extract::RiderStage> stage;
    std::vector<std::array<float, 16>> world;    ///< by seat, for this frame
    double seconds = 0, tickMs = 0;
};

struct WornSet;

constexpr float kHalfTan = 0.57735027f;   ///< of half the view's own lens: 60 degrees up and down

struct State {
    bool inited = false;
    HWND hwnd = nullptr;
    int width = 16, height = 16;
    bool sizeDirty = false;
    /// The bgfx view this surface draws in, and the swap chain it presents: view 0 and the
    /// device's own (an invalid handle) for the main surface, one of each for a create_view()
    /// one, whose swap chain render() makes on its first frame and again after a resize.
    bgfx::ViewId viewId = 0;
    bgfx::FrameBufferHandle window = BGFX_INVALID_HANDLE;

    /// Part 0 always exists while a model is loaded; equip() appends.
    std::vector<Part> parts;
    std::shared_ptr<RiderSet> riders;
    std::shared_ptr<WornSet> worn;   ///< what of the armor lives; null: nothing
    std::shared_ptr<const castlemist::extract::WornMore> wornMore;   ///< set_worn_more()
    Gw2Dat* wornDat = nullptr;
    bool inCombat = false;           ///< set_in_combat
    /// Character mode (load_character_rig): part 0 is a race's rig, which may draw
    /// nothing of its own; the rig is posed (bind) even with no clip, so a socketed
    /// item sits in the hand.
    bool characterMode = false;
    /// The character's body type and face (set_character_shape), by rig bone; empty = none.
    std::vector<std::array<float, 16>> shapeLocal, shapeSkin;
    std::vector<std::array<float, 3>> shapePlace;
    /// The weights of the parts' shapes (set_character_morphs), by token.
    std::vector<std::pair<uint64_t, float>> morphWeights;

    std::vector<Draw> draws;
    /// The order `draws` are drawn in (indices; gw2bgfx_order.h): bgfx's default sort with
    /// the program handle replaced by where in the load the program was first made. render()
    /// submits in it, skipping hidden draws; bake_model_textures() walks it too. View 0 and
    /// the bake view are Sequential, so this IS the draw order -- not bgfx's default sort
    /// itself, whose handle numbers depend on what was loaded before.
    std::vector<uint32_t> drawOrder;
    /// Owned textures, by fileId, so a model swap can free them. The 1x1
    /// stand-ins are tracked separately and outlive individual models.
    std::map<uint32_t, bgfx::TextureHandle> texByFileId;
    /// Handles in texByFileId that are cubemaps (DDS cube files), so a draw can
    /// match each texture to the dimension its sampler declares.
    std::set<uint16_t> cubeTextures;
    /// Handles in texByFileId whose file is a tiny solid white image: a mask that masks nothing.
    std::set<uint16_t> whiteTextures;
    /// The channels of a file's texture that have one value all over (a black glow map).
    std::map<uint16_t, std::array<std::optional<float>, 4>> flatChannels;
    /// set_atlas_textures(): the armor atlas stand-ins, uploaded on demand into
    /// texByFileId (see atlasTexture in set_model).
    std::optional<ModelTextureCPU> atlasDiffuse, atlasNormal;
    std::optional<ModelTextureCPU> glowMask;   ///< set_character_glow()
    std::shared_ptr<const std::vector<uint8_t>> emblem;   ///< set_character_emblem()
    /// set_uniform_overrides(): values that win over every draw's own material
    /// constants (the viewer's shader dyes). Not tied to a model.
    std::map<std::string, Vec4> overrides;
    bgfx::TextureHandle texWhite = BGFX_INVALID_HANDLE;
    /// A bare coat's colour and normals, which the client paints per character: grey with the
    /// alpha that neither glows (below 0.5) nor shines (above), and flat.
    bgfx::TextureHandle texBareColour = BGFX_INVALID_HANDLE, texBareNormal = BGFX_INVALID_HANDLE, texClear = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle texCube = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle texLightBuf = BGFX_INVALID_HANDLE;
    /// The same light with alpha 0, no lamp's highlight. An infusion's shaders for cloth and armour
    /// add that highlight; the usual ones of a character never read this buffer.
    bgfx::TextureHandle texLightNoSpec = BGFX_INVALID_HANDLE;
    /// AMAT role 35 (gSs12) with nothing solid behind it: scene depth for the soft-particle
    /// fade, or a stipple dither. One R32F texel holding a far depth -- see
    /// game_shader.cpp kRoleSceneDepth for why that is right for both readers.
    bgfx::TextureHandle texFarDepth = BGFX_INVALID_HANDLE;
    /// What role 36 samples: the model's opaque draws, drawn by kSceneCopyView into a target
    /// of the surface's size (ensureSceneTarget) in each frame that shows glass, and in no
    /// other. Its alpha is 0 all over: the client keeps a stencil id there, 0 is "none", and
    /// what our opaque passes would write is not one. The map's water makes the same choice
    /// (world_view.cpp). Idea from upstream 07266b5 by Ridwan Hidayatullah.
    bgfx::TextureHandle sceneTex = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle sceneDepthTex = BGFX_INVALID_HANDLE;   ///< the copy's depth buffer
    bgfx::FrameBufferHandle sceneFb = BGFX_INVALID_HANDLE;   ///< owns sceneTex and sceneDepthTex
    int sceneW = 0, sceneH = 0;
    /// What role 35 reads: the copy's depth buffer as the game's shaders expect it (detail/shaders.h
    /// PSDepth), made when a mesh on show first needs it (ensureDepthTarget).
    bgfx::TextureHandle depthTex = BGFX_INVALID_HANDLE;
    bgfx::FrameBufferHandle depthFb = BGFX_INVALID_HANDLE;   ///< owns depthTex
    bool depthTried = false;    ///< at this size
    bool readsDepth = false;    ///< some draw of the model has a depthSlot
    /// bgfx dedupes uniforms by name internally, but the host still needs a
    /// handle per name to call setUniform. One per name the loaded model's shaders
    /// declare, made by set_model() before it creates any shader (reserveUniform) and
    /// released with the model (destroyDraws), so a name does not hold one of bgfx's
    /// handles past the model that declared it. Never holds an invalid handle.
    castlemist::render::Gw2bgfxUniformTable<BgfxUniforms> uniforms;

    /// Bounding-sphere centre in the MODEL's own space, kept so the render-space
    /// centre can be re-derived whenever `base` changes. Storing only the mapped
    /// result meant a trim change left the pivot behind in the old space.
    float centreModel[3] = {0, 0, 0};
    /// The same point through `base`. This is what the trackball pivots about.
    float centre[3] = {0, 0, 0};
    float radius = 1.0f;
    /// Model -> render space (axis conversion + the per-model trim), WITHOUT
    /// the trackball. `world` below is this with the rotation folded in.
    float base[16];
    float world[16];
    float rotTrim[3] = {0, 0, 0};
    castlemist::render::RigTurn rigTurn;   ///< set_rig_turn

    /// Trackball orientation, accumulated as a matrix.
    ///
    /// Not Euler yaw/pitch. With angles the camera's up vector has to be
    /// derived from the pitch, and past +-90 deg it inverts: horizontal drags
    /// suddenly spin the other way and the model appears to jump around. This
    /// is the same model castlemist::render uses -- rotate the OBJECT by a
    /// composed increment and leave the camera still -- so the two views
    /// respond to the mouse identically, which is the point of having both.
    float rot[16];
    float startRot[16];   ///< the view the model opens with (chooseStartView)
    /// Camera distance as a multiple of the bounding radius, like
    /// castlemist::render's g_dist, so zoom feels the same in both views.
    float distMul = 3.0f;
    /// place_character(): the lens, how far off the frame's middle it looks (clip space), and the
    /// point it looks at, off the centre in units. At these values everywhere else.
    float halfTan = kHalfTan, shiftY = 0.0f, look[3] = {0, 0, 0};
    void ownLens() {
        halfTan = kHalfTan;
        shiftY = look[0] = look[1] = look[2] = 0.0f;
        portrait = {};
        portraitStill = false;
    }
    /// place_portrait(): how the lights stand then, and whether nobody turned or zoomed since.
    castlemist::render::PortraitLight portrait;
    bool portraitStill = false;
    bool drawing = false;   ///< in render(): a bake takes its light from the rig alone

    /// Draw every surface two-sided instead of honouring the effect's cull bits.
    ///
    /// The client decides this per surface, from the runtime material word's
    /// 0x4000 bit, and that word cannot be rebuilt from the archive yet (see the
    /// note at the `surf.materialFlags` assignment in setModel). With it stuck at
    /// zero NOTHING is two-sided, so every effect's cull applies -- and since
    /// `shaderPassFlags` bit 0 is set on essentially every GW2 effect, that is
    /// CULL_CCW everywhere. GW2 armour is full of single-sided sheet geometry
    /// (capes, tabards, skirts, loincloths, hair cards), and a sheet whose back
    /// faces are culled simply is not there from the other side: orbit under a
    /// character and the underside of the skirt or cape vanishes.
    ///
    /// Defaulting this on is the lesser error. Drawing a genuinely single-sided
    /// surface two-sided costs some fill rate and can show interior facets;
    /// culling a genuinely two-sided one deletes geometry outright, and a
    /// reference view you cannot orbit under is not much of a reference. Toggle
    /// it off (middle-click the surface) for true 1:1 culling.
    ///
    /// It never applies to triangles GW2 already made double-sided with a
    /// reversed copy (Draw::pairedIndexCount): those keep the material's cull,
    /// or the copy facing away can win the depth tie and shade the surface
    /// inside-out.
    bool forceTwoSided = true;

    /// @name Animation
    /// @{
    /// The resolved rig. Owns the bone names and float arrays that `poseBones`
    /// points into, so it must not be reassigned while `poseBones` is alive.
    mdl::Skeleton skel;
    float gearSize = 1.0f;   ///< how much bigger this character carries weapons and back items (mdl::gearSizeOfBody)
    /// Views into `skel.bones`, built once per model (see granny_pose.hpp).
    std::vector<castlemist::granny::PoseBone> poseBones;
    castlemist::extract::BillboardRig billboards;   ///< the bones of `skel` that turn to the camera
    castlemist::extract::SpringRig springs;         ///< the bones of `skel` that swing
    std::vector<std::shared_ptr<const mdl::SpringBone>> bodySprings;   ///< as the body has them, by bone, while a piece has its own say
    castlemist::extract::SpringState springState;
    double springTickMs = 0;   ///< clockMs()
    /// Decoded clips. Filtered to the valid ones, in file order -- the SAME
    /// filter castlemist::render's ModelPreview applies, so clip N means the
    /// same clip in both views and one UI selection can drive both.
    std::vector<castlemist::granny::Anim> clips;
    /// Parallel to `clips`: what each animates on the materials (uvAnims / matConstAnims with
    /// their tracks; extract::clip_material_tracks), as ModelPreview::animClipUvs / animClipConsts.
    std::vector<std::vector<ModelUvAnimCPU>> clipUvs;
    std::vector<std::vector<ModelMatConstAnimCPU>> clipConsts;
    /// One per geoset, by its index (Draw::meshIndex): what the clip and the user show of it.
    /// Of part 0, the model itself, only: an equipped item has no such list.
    castlemist::extract::PartVisibility vis;
    /// How fast the clip and the effects play; 1 = as authored (set_playback_speed, and set_speed
    /// of character mode).
    float speed = 1.0f;
    castlemist::gw2bgfxview::Effects effects;
    bool showEffects = true;
    size_t effectSprites = 0;       ///< of the last frame
    double effectsTickMs = 0;       ///< clockMs(); their own clock: they run without a clip too
    bool effectsLate = true;        ///< they stood still while the bones went on
    castlemist::fxsim::ClipWay clipWay;
    castlemist::fxsim::Came came = castlemist::fxsim::Came::Put;   ///< how the bones came to where this frame has them
    double bodyTickMs = 0;          ///< clockMs() of that
    /// The clip the materials' rest state reads first (extract::rest_clip_index), -1 = none.
    int restClip = -1;
    /// One per MODL material (by ModelMaterialData index) the clips animate: its plan,
    /// built at load, and its frame at (frameClip, frameTime), re-evaluated by render()
    /// only when the clip or the playhead changes. Draw::clipMat indexes it.
    struct ClipMat {
        uint32_t materialIndex = 0;
        castlemist::extract::ClipMaterialPlan plan;
        castlemist::extract::ClipMaterialFrame frame;
        int frameClip = -2;   // -2: not evaluated yet
        float frameTime = 0.0f;
    };
    std::vector<ClipMat> clipMats;
    /// What bindClipMaterials needs of each MODL material, by its index.
    struct ClipSource {
        decltype(mdl::Material::materialId) materialId{};
        std::vector<ModelUvAnimBinding> bindings;
    };
    std::unordered_map<uint32_t, ClipSource> clipSources;
    /// The model's own blend shapes (clip_shapes.h), one entry a geoset; empty without any. A geoset
    /// whose shapes were ever on is drawn from its own buffer, made then.
    struct ShapedMesh {
        std::vector<uint8_t> rest, now;
        bgfx::VertexLayout layout;
        castlemist::extract::ShapeVertexLayout at;
        bgfx::DynamicVertexBufferHandle vb = BGFX_INVALID_HANDLE;
    };
    castlemist::extract::ModelShapes shapes;
    std::vector<ShapedMesh> shapedMeshes;
    castlemist::extract::ClipShapeWeights shapeWeights;
    /// A frame got new values since refreshTimeMoves last read them.
    bool clipFramesMoved = false;
    /// Parallel to `clips`: 0 = the model's own ANIM chunk, else the fileId of
    /// the imported animation bank the clip came from.
    std::vector<uint32_t> clipBank;
    std::vector<uint64_t> clipToken;   ///< parallel to `clips` too, as is the next
    std::vector<float> clipMove;
    /// Clips whose blob decoded Malformed, one line each (granny::describe: token,
    /// bank, fault). They are not in `clips`, so indices stay compact and match
    /// the preview's; this is where the reason they are missing is kept.
    std::vector<std::string> clipFaults;
    /// Track-name lookup for the selected clip; rebuilt on selection, not per
    /// frame (a 400-track rig would otherwise rehash every name every frame).
    std::unordered_map<std::string, int> trackByName;
    int clipIndex = -1;   ///< -1 = bind pose.
    castlemist::granny::PoseMixer mix;   ///< several clips at once in place of `clipIndex`'s pose
    std::vector<castlemist::granny::PoseXform> handPose;   ///< the user's own (set_hand_pose), before both
    float animTime = 0.0f;
    bool playing = false;
    castlemist::render::ClipRun run;   ///< clips in a row (play_clip_run); empty = `clipIndex` goes round
    /// Frame clock for `playing`. bgfx has no per-frame delta of its own here.
    double lastTickMs = 0;   ///< clockMs()
    /// Per-bone model-space pose, recomputed once per frame and shared by every
    /// draw -- the rig is posed once, not once per geoset.
    std::vector<castlemist::granny::PoseXform> pose;
    /// The turn to the camera (set_look_at_camera), and what each clip asks for.
    castlemist::extract::AimPose aim;
    castlemist::extract::GroundedRig stand;   ///< the feet on a sloping ground (set_ground)
    castlemist::extract::GroundPass groundPass;   ///< under a body that walks in place, for what effects leave behind
    double standTickMs = 0;                   ///< clockMs()
    double windSeconds = 0, windTickMs = 0;   ///< the plants' own clock, which can stop; clockMs(), 0: it stood
    bool rigPosed = false;                    ///< the last frame's rig had another pose than its bind
    std::vector<uint64_t> clipAims;
    double aimTickMs = 0;   ///< clockMs()
    bool aimAtOnce = false;
    int skinnedDraws = 0;
    int rigidDraws = 0;
    /// @}

    /// Debug: GW2_GAME11_TIME=<seconds> pins the `Time` uniform (read at each initialize), so
    /// a headless shot of a material that animates by wall-clock time (the warclaw's
    /// prismatic sheen) comes out the same on every run. Only a finite value >= 0 pins;
    /// anything else is reported and ignored. Here, < 0 = not pinned: the wall clock.
    float pinnedTime = -1.0f;

    /// CASTLEMIST_BGFX_TRACE=<name>: a one-frame dump of the Game 1:1 draws, appended to
    /// <name> in the temp folder (a value that is not a plain file name gets the default
    /// name; gw2bgfx_trace.h). Opened by set_model() (and by a resize), closed once render() has
    /// written one frame, so a load leaves its texture and selection lines followed by
    /// the first frame's submits. Null when the variable is unset (see openTrace for the cost).
    std::unique_ptr<std::FILE, decltype(&std::fclose)> trace{nullptr, &std::fclose};

    std::string status;
};
State g;   // the current surface's (create_view, ViewScope)

/// The model of an armor's effect.
struct EffectModel : Guest {
    std::shared_ptr<const ModelPreview> model;     ///< its clips, and what its particles are made of
    std::vector<State::ClipMat> clipMats;
    castlemist::extract::PartVisibility vis;
    Effects sprites;                               ///< their materials
};

/// What lives on the character: every piece's (EquipItem::live) together.
struct WornSet {
    castlemist::extract::WornPlay play;
    std::map<std::pair<uint32_t, uint64_t>, std::unique_ptr<EffectModel>> models;   ///< by file and dyes
    struct Shown {
        size_t effect = 0;                                     ///< into the play's effects
        EffectModel* model = nullptr;
        int slot = -1;                                         ///< of its piece, -1: of none
        int bone = -1;                                         ///< of State::skel
        std::shared_ptr<const castlemist::render::StageEffect> fx;
        std::optional<castlemist::render::StageRun> run;
        uint64_t id = 0;                                       ///< of the run
        castlemist::render::StageClip clip;
        bool on = false;
        float strength = 1;                                    ///< Trail::Left::strength
        std::array<float, 16> world{};                         ///< for this frame, as partWorld
        std::vector<castlemist::granny::PoseXform> pose;
    };
    std::vector<Shown> shown;                                  ///< by effect of play
    std::vector<Shown> left;                                   ///< by run of `trail`
    castlemist::extract::Trail trail;
    castlemist::extract::WornBeside beside;
    std::shared_ptr<const castlemist::extract::WornLive> own;  ///< of the pieces; the play has more
    std::shared_ptr<const castlemist::extract::WornPrints> printsOf;
    Effects prints;                                            ///< their picture
    double seconds = 0;                                        ///< since the last frame
    template <class F>
    bool anyShown(F&& f) const {
        return std::any_of(shown.begin(), shown.end(), f) || std::any_of(left.begin(), left.end(), f);
    }
    std::vector<std::pair<int, castlemist::extract::WornGlow>> glows;   ///< by the slot of their piece
    double tickMs = 0;
    bool glowing = false;                                      ///< the glow of a fight is on
};

void BgfxUniforms::flush() {
    if (g.viewId == 0) bgfx::touch(0);   // another view's load must not clear the main surface
    bgfx::frame();
}

// The draw trace, after upstream castlemist 3f7674e (Ridwan Hidayatullah, MIT):
// shader pair, state, texture sources, sampler flags and uniform values of one
// frame, so a Game 1:1 draw can be read against the client's. GW2BGFX_TRACE
// tests the file before it evaluates its arguments, so with the variable unset
// a call costs one pointer test. Not literally free: the variable is read at each
// load and resize, and a draw keeps its mesh index and sampler sources either way.
void openTrace() {
    if (g.trace) return;
    const wchar_t* value = _wgetenv(L"CASTLEMIST_BGFX_TRACE");
    if (!value || !*value) return;
    // The variable only turns the trace on; the file is always in the temp folder
    // (gw2bgfx_trace.h), so the environment cannot aim the append anywhere else.
    std::error_code ec;
    const std::filesystem::path dir = std::filesystem::temp_directory_path(ec);
    if (ec) return;
    const std::filesystem::path path = dir / castlemist::render::gw2bgfx_trace_filename(value);
    g.trace.reset(_wfopen(path.c_str(), L"a"));
}

[[gnu::format(gnu_printf, 1, 2)]] void traceWrite(const char* format, ...) {
    va_list args;
    va_start(args, format);
    std::vfprintf(g.trace.get(), format, args);
    va_end(args);
    std::fflush(g.trace.get());   // one frame of lines: kept even if the process is killed before it closes
}

#define GW2BGFX_TRACE(...)                    \
    do {                                      \
        if (g.trace) traceWrite(__VA_ARGS__); \
    } while (0)

std::vector<uint8_t> decomp(Gw2Dat& dat, uint32_t idx) {
    const MftData& e = dat.mft_data_list[idx];
    std::vector<uint8_t> raw = read_entry_bytes(dat.file_info.file_path, e);
    return castlemist::cmp::decode_entry(raw, e.compression_flag != 0);
}

bgfx::UniformType::Enum uniformType(const BgfxBlobUniform& u) {
    if (u.isSampler())  return bgfx::UniformType::Sampler;
    if (u.type() == 3)  return bgfx::UniformType::Mat3;
    if (u.type() == 4)  return bgfx::UniformType::Mat4;
    return bgfx::UniformType::Vec4;
}

/// How many uniform handles a load may have in use: bgfx's own limit
/// (BGFX_CONFIG_MAX_UNIFORMS), or less with GW2_GAME11_UNIFORM_LIMIT=<n> set -- a
/// debug knob, read per load, so a test can run a load out of handles without
/// first filling 512 of them.
uint32_t uniformBudget() {
    uint32_t budget = bgfx::getCaps()->limits.maxUniforms;
    if (const char* lim = std::getenv("GW2_GAME11_UNIFORM_LIMIT"); lim && *lim) {
        char* end = nullptr;
        const unsigned long n = std::strtoul(lim, &end, 10);
        if (end && *end == '\0' && n > 0) budget = std::min<uint32_t>(budget, (uint32_t)std::min(n, 65535ul));
        else std::fprintf(stderr, "[gw2bgfx] GW2_GAME11_UNIFORM_LIMIT=%s ignored: not a positive integer\n", lim);
    }
    return budget;
}

/// Makes the host's handle for @p u, or checks the one already made for its name
/// (Gw2bgfxUniformTable::reserve, which says why it has to come before the shaders).
bool reserveUniform(const BgfxBlobUniform& u, uint32_t budget, bool& drained, std::string& why) {
    BgfxUniforms dev;
    return g.uniforms.reserve(dev, u.name, uniformType(u), u.num, budget, drained, why);
}

/// The handle set_model() reserved for @p u's name, or an invalid one (which every
/// caller skips) for a name it did not: the draw loops never make a uniform.
bgfx::UniformHandle uniformFor(const BgfxBlobUniform& u) { return g.uniforms.find(u.name); }

void releaseUniforms() {
    BgfxUniforms dev;
    g.uniforms.release(dev);
}

/// The engine table with its lights in this view's axes (detail/game_light_axes.h), as World
/// turns the normals, and in character mode (the Character Creation editor) the same with `CharLightCurve`, which only a whole character's shaders read: the output
/// levels at input 0, 0.5 and 1. Left unresolved it is zeros and bare skin draws
/// unlit grey; the offline identity curve keeps it lit (upstream's measurement,
/// docs/research/bgfx-character.md). Outside character mode nothing changes.
const std::map<std::string, Vec4>& engineUniforms() {
    static std::map<std::string, Vec4> plain, character;
    static castlemist::render::RigTurn made;   // the turn the two were made for; each surface has its own
    static castlemist::render::PortraitLight posed;
    const castlemist::render::PortraitLight portrait = g.drawing ? g.portrait : castlemist::render::PortraitLight{};
    if (plain.empty() || !(made == g.rigTurn) || !(posed == portrait)) {
        made = g.rigTurn;
        posed = portrait;
        plain = kEngineUniforms;
        for (auto& [name, value] : plain) {
            if (!castlemist::render::is_light_vector(name)) continue;
            const Vec4 game = value;
            castlemist::render::rig_light_to_view(posed, name == "BacklightDirection", game.v, value.v);
            castlemist::render::turn_light(made, value.v);
        }
        character = plain;
        character["CharLightCurve"] = Vec4{{0.0f, 0.5f, 1.0f, 0.0f}};
    }
    return g.characterMode ? character : plain;
}

/// Sets @p u from a live override, the draw's material constant @p matConsts or the engine
/// table -- or zeros when none has it (gw2bgfx_uniform_value): a bgfx uniform not set for a
/// draw keeps whatever was set last, by any draw, of this model or of the one before.
void setUniformValue(bgfx::UniformHandle h, const BgfxBlobUniform& u, const std::map<std::string, Vec4>& matConsts) {
    if (!bgfx::isValid(h)) return;
    const castlemist::render::Gw2bgfxUniformValue v =
        castlemist::render::gw2bgfx_uniform_value(u.name, u.num, g.overrides, matConsts, engineUniforms());
    bgfx::setUniform(h, v.data, v.num);
}

/// Works out Draw::movesByTime from what render() will feed the draw: its constants, live
/// overrides, textures and what the clip gives it where it stands now (render() raises
/// State::clipFramesMoved when that changes). What the camera changes is taken as not known.
void refreshTimeMoves(Draw& d) {
    d.movesByTime = d.scrolls;
    if (d.scrolls || !d.timeUse) return;
    castlemist::render::TimeInputs in;
    const State::ClipMat* cm = d.clipMat >= 0 ? &g.clipMats[size_t(d.clipMat)] : nullptr;
    const castlemist::extract::ClipMaterialFrame* clipFrame =
        cm == nullptr ? nullptr : cm->frameClip == -2 ? &cm->plan.rest : &cm->frame;
    in.uniform = [&](const std::string& name, int c) -> std::optional<float> {
        static const std::set<std::string> kPerFrame = {"ViewProjection", "World",          "WorldView", "View",
                                                        "grbones",        "CameraPosition", "ScreenDims"};
        if (kPerFrame.count(name)) return std::nullopt;
        for (const auto& [us, clip] : {std::pair{&d.vsU, &d.vsClip}, std::pair{&d.psU, &d.psClip}})
            for (size_t i = 0; i < clip->size() && i < us->size(); ++i)
                if (const int code = (*clip)[i]; code >= 0 && (*us)[i].name == name) {
                    if (clipFrame == nullptr || c > 3) return std::nullopt;
                    if (code < 16)
                        return c == code / 8 ? 1.0f : c == 2 ? clipFrame->uvOffset[code & 7][code / 8] : 0.0f;
                    if (size_t(code - 16) >= clipFrame->consts.size()) return std::nullopt;
                    return clipFrame->consts[size_t(code - 16)].value[c];
                }
        const castlemist::render::Gw2bgfxUniformValue v =
            castlemist::render::gw2bgfx_uniform_value(name, 255, g.overrides, d.matConsts, engineUniforms());
        return c < v.num * 4 ? v.data[c] : 0.0f;
    };
    in.texel = [&](int slot, int c) -> std::optional<float> {
        if (slot == d.sceneSlot || slot == d.depthSlot) return std::nullopt;
        for (const auto& [s, h] : d.textures) {
            if (s != slot) continue;
            if (h.idx == g.texWhite.idx) return 1.0f;
            if (h.idx == g.texBareColour.idx) return c == 3 ? 128.0f / 255.0f : 110.0f / 255.0f;
            if (h.idx == g.texFarDepth.idx) return c == 0 ? kFarSceneDepth : c == 3 ? 1.0f : 0.0f;
            if (h.idx == g.texLightNoSpec.idx) return c == 3 ? 0.0f : 64.0f / 255.0f;
            if (h.idx == g.texCube.idx || h.idx == g.texLightBuf.idx) return c == 3 ? 1.0f : 64.0f / 255.0f;
            if (const auto it = g.flatChannels.find(h.idx); it != g.flatChannels.end()) return it->second[size_t(c)];
            return std::nullopt;
        }
        return 0.0f;   // nothing bound there, as for a plant's wind map: it reads 0
    };
    in.colour = (d.state & BGFX_STATE_WRITE_RGB) != 0;
    const uint64_t blend = (d.state & BGFX_STATE_BLEND_MASK) >> BGFX_STATE_BLEND_SHIFT;
    // Another draw can blend by the alpha this one leaves behind.
    const bool readLater = std::any_of(g.draws.begin(), g.draws.end(), [&](const Draw& o) {
        return &o != &d && castlemist::render::blend_reads_target_alpha(uint32_t((o.state & BGFX_STATE_BLEND_MASK) >> BGFX_STATE_BLEND_SHIFT));
    });
    in.alpha = castlemist::render::blend_reads_source_alpha(uint32_t(blend)) ||
               (d.state & BGFX_STATE_BLEND_ALPHA_TO_COVERAGE) || (readLater && (d.state & BGFX_STATE_WRITE_A));
    d.movesByTime = d.timeUse->moves(in);
}

void freeDraw(Draw& d) {
    if (bgfx::isValid(d.vb)) bgfx::destroy(d.vb);
    if (bgfx::isValid(d.ib)) bgfx::destroy(d.ib);
    if (bgfx::isValid(d.ibSplit)) bgfx::destroy(d.ibSplit);
    if (bgfx::isValid(d.program)) bgfx::destroy(d.program);
}

/// Without giving back the uniforms and file textures only they used (releaseUnused).
void dropRiders() {
    if (!g.riders) return;
    for (Draw& d : g.riders->draws) freeDraw(d);
    for (const bgfx::TextureHandle h : g.riders->textures)
        if (bgfx::isValid(h)) bgfx::destroy(h);
    g.riders.reset();
}

void dropEffectModel(EffectModel& m) {
    for (Draw& d : m.draws) freeDraw(d);
    m.sprites.clear();
}

/// The same: without what only it used.
void dropWorn() {
    if (!g.worn) return;
    for (auto& [file, m] : g.worn->models) dropEffectModel(*m);
    g.worn->prints.clear();
    g.worn.reset();
}

void destroyDraws() {
    g.trace.reset();
    dropRiders();
    dropWorn();
    g.wornMore = nullptr;
    g.wornDat = nullptr;
    for (Draw& d : g.draws) {
        if (bgfx::isValid(d.vb)) bgfx::destroy(d.vb);
        if (bgfx::isValid(d.ib)) bgfx::destroy(d.ib);
        if (bgfx::isValid(d.ibSplit)) bgfx::destroy(d.ibSplit);
        if (bgfx::isValid(d.program)) bgfx::destroy(d.program);
    }
    g.draws.clear();
    for (State::ShapedMesh& m : g.shapedMeshes)
        if (bgfx::isValid(m.vb)) bgfx::destroy(m.vb);
    g.shapedMeshes.clear();
    g.shapes.clear();
    g.drawOrder.clear();
    g.parts.clear();
    g.characterMode = false;
    g.morphWeights.clear();
    g.shapeLocal.clear();
    g.shapeSkin.clear();
    g.shapePlace.clear();
    // After the programs: their shaders hold references of their own to the same names.
    releaseUniforms();
    // Textures are shared between draws via the fileId cache, so they are freed
    // here rather than per draw. The 1x1 stand-ins are not in this map.
    for (auto& kv : g.texByFileId)
        if (bgfx::isValid(kv.second) && kv.second.idx != g.texWhite.idx) bgfx::destroy(kv.second);
    g.texByFileId.clear();
    g.glowMask.reset();
    g.emblem.reset();
    g.cubeTextures.clear();
    g.whiteTextures.clear();
    g.flatChannels.clear();

    // The rig belongs to the model, not the device: drop it with the draws so a
    // model swap cannot leave the next one posed by the previous one's clips, or
    // leave `poseBones` pointing into a freed bone array.
    g.poseBones.clear();
    g.billboards = {};
    g.springs = {};
    g.bodySprings.clear();
    g.springState.clear();
    g.skel = mdl::Skeleton{};
    g.clips.clear();
    g.clipUvs.clear();
    g.clipConsts.clear();
    g.vis = castlemist::extract::PartVisibility{};
    g.effects.clear();
    g.effectSprites = 0;
    g.restClip = -1;
    g.clipMats.clear();
    g.clipSources.clear();
    g.clipBank.clear();
    g.clipToken.clear();
    g.clipMove.clear();
    g.groundPass.set_model({}, {});
    g.clipFaults.clear();
    g.trackByName.clear();
    g.pose.clear();
    g.handPose.clear();
    g.aim.set_rig(nullptr, {}, {});
    g.stand.set_rig({}, nullptr, {});
    g.clipAims.clear();
    g.clipIndex = -1;
    g.animTime = 0.0f;
    g.playing = false;
    g.run = {};
    g.skinnedDraws = 0;
    g.rigidDraws = 0;
}

/// Halves an RGBA8 image with a 2x2 box filter. Used to continue a mip chain
/// past where the file stops: GW2's atex chains bottom out at 4x4, but bgfx
/// sizes a mipped texture for the full chain down to 1x1 and samples whatever
/// is in the tail levels.
std::vector<uint8_t> boxHalve(const std::vector<uint8_t>& src, int w, int h) {
    const int nw = w > 1 ? w >> 1 : 1, nh = h > 1 ? h >> 1 : 1;
    std::vector<uint8_t> dst((size_t)nw * nh * 4);
    for (int y = 0; y < nh; ++y) {
        const int y0 = std::min(2 * y, h - 1), y1 = std::min(2 * y + 1, h - 1);
        for (int x = 0; x < nw; ++x) {
            const int x0 = std::min(2 * x, w - 1), x1 = std::min(2 * x + 1, w - 1);
            const uint8_t* a = &src[((size_t)y0 * w + x0) * 4];
            const uint8_t* b = &src[((size_t)y0 * w + x1) * 4];
            const uint8_t* c = &src[((size_t)y1 * w + x0) * 4];
            const uint8_t* d = &src[((size_t)y1 * w + x1) * 4];
            uint8_t* o = &dst[((size_t)y * nw + x) * 4];
            for (int k = 0; k < 4; ++k)
                o[k] = (uint8_t)((a[k] + b[k] + c[k] + d[k] + 2) >> 2);
        }
    }
    return dst;
}

/// Model -> render space. GW2's models stand along -Z; the view is Y-up. Doing the change
/// of basis once, in the world matrix, hands the shader geometry already in the
/// renderer's space, turned as castlemist::render::home_view turns it. The game's lights are
/// turned the same way (engineUniforms), so the same light falls on the same side in both views.
void buildBase() {
    float axisFix[16];
    bx::mtxIdentity(axisFix);
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) axisFix[row * 4 + col] = castlemist::render::kGameToView[row][col];

    float trim[16];
    bx::mtxRotateXYZ(trim, bx::toRad(g.rotTrim[0]), bx::toRad(g.rotTrim[1]), bx::toRad(g.rotTrim[2]));
    bx::mtxMul(g.base, trim, axisFix);

    // The pivot moves with the basis. Re-deriving it here rather than at load
    // time is the whole point: changing the trim (the right-click flip) rebuilds
    // `base`, and a centre still measured through the OLD base leaves the
    // trackball rotating about a point the model no longer occupies -- the model
    // then swings in a wide arc across the viewport instead of turning in place.
    const bx::Vec3 c =
        bx::mul(bx::Vec3(g.centreModel[0], g.centreModel[1], g.centreModel[2]), g.base);
    g.centre[0] = c.x;
    g.centre[1] = c.y;
    g.centre[2] = c.z;
}

/// Which of each draw's uniforms the clips in State::clips drive: one plan per MODL material,
/// shared by its draws (passes), and which uniforms of a draw take what of its frame. Run when
/// the draws are built and again when the clips are replaced (set_model_clips).
void bindClipMaterials(std::vector<Draw>& draws, int part, const std::unordered_map<uint32_t, State::ClipSource>& sources,
                       const std::vector<std::vector<ModelUvAnimCPU>>& clipUvs, const std::vector<std::vector<ModelMatConstAnimCPU>>& clipConsts,
                       int restClip, std::vector<State::ClipMat>& clipMats) {
    clipMats.clear();
    for (Draw& d : draws) {
        d.clipMat = -1;
        d.vsClip.clear();
        d.psClip.clear();
        if (d.part != part) continue;   // an equipped item: the clips and the plans are the model's
        const auto src = sources.find(d.materialIndex);
        if (src == sources.end()) continue;
        const State::ClipSource& mat = src->second;
        if (castlemist::extract::material_has_clip_anims(clipUvs, clipConsts, mat.materialId, mat.bindings)) {
            for (size_t ci = 0; ci < clipMats.size(); ++ci)
                if (clipMats[ci].materialIndex == d.materialIndex) { d.clipMat = (int)ci; break; }
            if (d.clipMat < 0) {
                State::ClipMat cm;
                cm.materialIndex = d.materialIndex;
                cm.plan = castlemist::extract::build_clip_material_plan(clipUvs, clipConsts, restClip,
                                                                       mat.materialId, mat.bindings);
                if (cm.plan.animated()) {
                    d.clipMat = (int)clipMats.size();
                    clipMats.push_back(std::move(cm));
                }
            }
        }
        if (d.clipMat >= 0) {
            const castlemist::extract::ClipMaterialPlan& plan = clipMats[(size_t)d.clipMat].plan;
            std::vector<std::string> constNames;   // decoded once per draw, by frame index
            for (const auto& c : plan.rest.consts) constNames.push_back(tokenDecode32(c.token));
            auto codes = [&](const std::vector<BgfxBlobUniform>& us, std::vector<int16_t>& out) {
                out.assign(us.size(), -1);
                for (size_t i = 0; i < us.size(); ++i) {
                    const BgfxBlobUniform& u = us[i];
                    if (u.isSampler()) continue;
                    // TexTransform<n>A / B of a UV set the clips drive.
                    if (u.name.size() == 14 && u.name.compare(0, 12, "TexTransform") == 0 && u.name[12] >= '0' &&
                        u.name[12] < '0' + castlemist::extract::kClipUvSets && (u.name[13] == 'A' || u.name[13] == 'B')) {
                        const int n = u.name[12] - '0';
                        if (plan.rest.uvDriven >> n & 1u) out[i] = (int16_t)((u.name[13] == 'B' ? 8 : 0) + n);
                        continue;
                    }
                    // An animated constant, matched as the MODL constants above.
                    if (castlemist::extract::is_engine_uniform(u.name)) continue;
                    const std::string canon = mdl::canonicalTokenName23(u.name);
                    for (size_t k = 0; k < constNames.size(); ++k)
                        if (!constNames[k].empty() && constNames[k] == canon) { out[i] = (int16_t)(16 + k); break; }
                }
            };
            codes(d.vsU, d.vsClip);
            codes(d.psU, d.psClip);
        }
    }
}

/// Folds the trackball into the world matrix, rotating about the model's own
/// centre rather than the origin -- a model whose bounds sit far off origin
/// (GW2 armour sits ~38 units below it) would otherwise swing around the scene
/// instead of turning in place.
void buildWorld();

/// The view a model of this size (model axes) opens with: the other views' home view
/// (render/model_view.h), orbit(-kHomeTurn, home_look_down()) here: this view's orbit() turns the
/// other way than castlemist::render's.
void chooseStartView(float x, float y, float z) {
    namespace r = castlemist::render;
    float turn[16], down[16];
    bx::mtxRotateY(turn, -r::kHomeTurn - (r::opens_on_its_side(x, y, z) ? bx::kPiHalf : 0.0f));
    bx::mtxRotateX(down, r::home_look_down(x, y, z));
    bx::mtxMul(g.startRot, turn, down);
}

void buildWorld() {
    float toOrigin[16], back[16], tmp[16], spin[16];
    bx::mtxTranslate(toOrigin, -g.centre[0], -g.centre[1], -g.centre[2]);
    bx::mtxTranslate(back, g.centre[0], g.centre[1], g.centre[2]);
    bx::mtxMul(tmp, toOrigin, g.rot);
    bx::mtxMul(spin, tmp, back);
    bx::mtxMul(g.world, g.base, spin);
}

/// One texel as it is: a near and a far depth must not blend.
constexpr uint64_t kExactTexel = BGFX_SAMPLER_POINT | BGFX_SAMPLER_UVW_CLAMP;

/// The pass that turns the copy's depth buffer into what role 35 reads. The device's, shared by
/// every surface; made with the first ensureDepthTarget().
struct DepthPass {
    bgfx::ProgramHandle program = BGFX_INVALID_HANDLE;
    bgfx::ProgramHandle stands = BGFX_INVALID_HANDLE;   ///< PSStands
    bgfx::UniformHandle sampler = BGFX_INVALID_HANDLE, planes = BGFX_INVALID_HANDLE, ground = BGFX_INVALID_HANDLE;
    bool tried = false;

    bool make() {
        if (!tried) {
            tried = true;
            const char* const hlsl = castlemist::render::shaders::kPost;
            sampler = bgfx::createUniform("s_depthBuffer", bgfx::UniformType::Sampler);
            planes = bgfx::createUniform("u_depthPlanes", bgfx::UniformType::Vec4);
            ground = bgfx::createUniform("u_depthGround", bgfx::UniformType::Vec4);
            program = own_program(own_shader(hlsl, "VSPost", true, {}),
                                  own_shader(hlsl, "PSDepth", false, {{"u_depthPlanes", bgfx::UniformType::Vec4, 0}, {"u_depthGround", bgfx::UniformType::Vec4, 16}}));
            stands = own_program(own_shader(hlsl, "VSPost", true, {}), own_shader(hlsl, "PSStands", false, {{"u_depthGround", bgfx::UniformType::Vec4, 16}}));
        }
        return bgfx::isValid(program) && bgfx::isValid(sampler) && bgfx::isValid(planes) && bgfx::isValid(ground);
    }
    void release() {
        if (bgfx::isValid(program)) bgfx::destroy(program);
        if (bgfx::isValid(stands)) bgfx::destroy(stands);
        if (bgfx::isValid(sampler)) bgfx::destroy(sampler);
        if (bgfx::isValid(planes)) bgfx::destroy(planes);
        if (bgfx::isValid(ground)) bgfx::destroy(ground);
        *this = {};
    }
};
DepthPass g_depthPass;

void destroySceneTarget() {
    if (bgfx::isValid(g.sceneFb)) bgfx::destroy(g.sceneFb);
    if (bgfx::isValid(g.depthFb)) bgfx::destroy(g.depthFb);
    g.sceneFb = g.depthFb = BGFX_INVALID_HANDLE;
    g.sceneTex = g.sceneDepthTex = g.depthTex = BGFX_INVALID_HANDLE;
    g.sceneW = g.sceneH = 0;
    g.depthTried = false;
}

/// The scene copy's target at the surface's size. False when it cannot be made: the glass then
/// keeps its grey stand-in, and the soft edges their far one. A size that failed is not tried again on every frame.
bool ensureSceneTarget() {
    if (g.sceneW == g.width && g.sceneH == g.height) return bgfx::isValid(g.sceneFb);
    destroySceneTarget();
    g.sceneW = g.width;
    g.sceneH = g.height;
    const uint16_t w = uint16_t(g.width), h = uint16_t(g.height);
    bgfx::TextureHandle tex[2] = {
        bgfx::createTexture2D(w, h, false, 1, bgfx::TextureFormat::RGBA8,
                              BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP),
        bgfx::createTexture2D(w, h, false, 1, bgfx::TextureFormat::D24S8, BGFX_TEXTURE_RT | kExactTexel)};
    if (bgfx::isValid(tex[0]) && bgfx::isValid(tex[1])) g.sceneFb = bgfx::createFrameBuffer(2, tex, true);
    if (!bgfx::isValid(g.sceneFb)) {
        for (bgfx::TextureHandle t : tex)
            if (bgfx::isValid(t)) bgfx::destroy(t);
        std::fprintf(stderr, "[gw2bgfx] no %dx%d scene copy: glass draws flat grey\n", g.width, g.height);
        return false;
    }
    g.sceneTex = tex[0];
    g.sceneDepthTex = tex[1];
    return true;
}

/// What role 35 reads, at the size of the scene copy that ensureSceneTarget() made. False when it
/// cannot be made: the soft edges keep their far stand-in.
bool ensureDepthTarget() {
    if (g.depthTried) return bgfx::isValid(g.depthFb);
    g.depthTried = true;
    if (!g_depthPass.make()) return false;
    bgfx::TextureHandle tex = bgfx::createTexture2D(uint16_t(g.sceneW), uint16_t(g.sceneH), false, 1, bgfx::TextureFormat::R32F,
                                                    BGFX_TEXTURE_RT | kExactTexel);
    if (bgfx::isValid(tex)) g.depthFb = bgfx::createFrameBuffer(1, &tex, true);
    if (!bgfx::isValid(g.depthFb)) {
        if (bgfx::isValid(tex)) bgfx::destroy(tex);
        std::fprintf(stderr, "[gw2bgfx] no %dx%d scene depth: soft edges are hard\n", g.sceneW, g.sceneH);
        return false;
    }
    g.depthTex = tex;
    return true;
}

/// The background and draw order of @p view, over the whole of a @p width x @p height target.
void setUpView(bgfx::ViewId view, int width, int height) {
    bgfx::setViewClear(view, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, kClearColour, 1.0f, 0);
    bgfx::setViewRect(view, 0, 0, uint16_t(width), uint16_t(height));
    // Draw in the order render() submits (State::drawOrder). The default mode sorts by
    // program handle, whose numbers depend on what loaded before (gw2bgfx_order.h).
    bgfx::setViewMode(view, bgfx::ViewMode::Sequential);
}

/// Gives back the swap chain of a create_view() surface. Two frames: bgfx destroys what
/// was let go of only once the frame it was let go in is through, and Windows allows one
/// swap chain per window.
void dropWindow() {
    if (!bgfx::isValid(g.window)) return;
    bgfx::setViewFrameBuffer(g.viewId, BGFX_INVALID_HANDLE);
    bgfx::destroy(g.window);
    g.window = BGFX_INVALID_HANDLE;
    bgfx::frame();
    bgfx::frame();
}

void drop_views();
void revive_views();

bool g_device_up = false;   // between initialize() and shutdown(), whichever view is current

/// The current surface can draw and load: bgfx makes things on a removed device without checking.
bool usable() { return g.inited && !device_lost(); }

} // namespace

bool available() { return true; }

bool device_lost() {
    return g_device_up && castlemist::render::device_gone(static_cast<ID3D11Device*>(bgfx::getInternalData()->context));
}

bool initialize(HWND target_window) {
    if (g.inited) return true;
    if (g.viewId != 0) { g.status = "the device is gone"; return false; }   // a view outlived shutdown()
    if (!target_window) { g.status = "no surface window"; return false; }

    RECT rc{};
    GetClientRect(target_window, &rc);
    g.hwnd = target_window;
    g.width = std::max<int>(16, rc.right - rc.left);
    g.height = std::max<int>(16, rc.bottom - rc.top);

    bgfx::Init init;
    // Direct3D 11 explicitly: the backend the client ships, so the one whose
    // state translation this is matching.
    init.type = bgfx::RendererType::Direct3D11;
    init.resolution.width = (uint32_t)g.width;
    init.resolution.height = (uint32_t)g.height;
    init.resolution.reset = kResetFlags;
    init.platformData.nwh = target_window;
    init.callback = &g_callback;
    Microsoft::WRL::ComPtr<ID3D11Device> given;   // a test's (device_maker.h)
    if (const auto& maker = castlemist::render::device_maker()) {
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
        if (FAILED(maker(nullptr, nullptr, &given, &context))) { g.status = "no device"; return false; }
        init.platformData.context = given.Get();
    }
    if (!bgfx::init(init)) {
        g.status = "bgfx::init failed (see stderr)";
        return false;
    }
    setUpView(0, g.width, g.height);
    bgfx::setViewClear(kSceneCopyView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, kClearColour & 0xffffff00u, 1.0f, 0);
    bgfx::setViewMode(kSceneCopyView, bgfx::ViewMode::Sequential);
    {
        const bgfx::ViewId order[] = {kSceneCopyView, kSceneDepthView, 0, kBakeView, kBakeBlitView};
        bgfx::setViewOrder(0, uint16_t(std::size(order)), order);
    }
    g.pinnedTime = -1.0f;   // a pin from an earlier initialize does not outlive its shutdown
    if (const char* pt = std::getenv("GW2_GAME11_TIME"); pt && *pt) {
        char* end = nullptr;
        const float t = std::strtof(pt, &end);
        if (end && *end == '\0' && std::isfinite(t) && t >= 0.0f) g.pinnedTime = t;
        else std::fprintf(stderr, "[gw2bgfx] GW2_GAME11_TIME=%s ignored: not a finite number of seconds >= 0\n", pt);
    }

    // Shared stand-ins for engine globals we have no offline source for. White
    // at gSs15 means "unshadowed"; the reflection cube is neutral grey, not
    // white, or every metal becomes a mirror.
    {
        const bgfx::Memory* mem = bgfx::alloc(4);
        mem->data[0] = mem->data[1] = mem->data[2] = 255; mem->data[3] = 255;
        g.texWhite = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, 0, mem);

        const uint8_t bareColour[4] = {110, 110, 110, 128}, bareNormal[4] = {128, 128, 255, 255};
        g.texBareColour = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, 0, bgfx::copy(bareColour, 4));
        g.texBareNormal = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, 0, bgfx::copy(bareNormal, 4));
        const uint8_t clear[4] = {0, 0, 0, 0};
        g.texClear = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, 0, bgfx::copy(clear, 4));

        const bgfx::Memory* cube = bgfx::alloc(6 * 4);
        for (int f = 0; f < 6; ++f) {
            cube->data[f * 4 + 0] = cube->data[f * 4 + 1] = cube->data[f * 4 + 2] = 64;
            cube->data[f * 4 + 3] = 255;
        }
        g.texCube = bgfx::createTextureCube(1, false, 1, bgfx::TextureFormat::RGBA8, 0, cube);

        // gSs14: the deferred light-accumulation buffer (screen-space sampled,
        // not a material texture -- see set_model()'s sampler-binding loop).
        // kEngineUniforms' own LightBuffer default is {0.25, 4.0, ...} with the
        // comment "broadcasting one value wrecks the specular exponent" -- .y=4
        // is a multiplier applied to whatever this slot samples, and 0.25*4=1
        // is a suspiciously exact "neutral" round-trip. White (1.0) here reads
        // as 4x overbright instead, and for a material whose colour pass
        // actually leans on this term (any that read gSs14 at all -- reflective/
        // "metal" materials in particular), that overexposure is enough to blow
        // out everything else in the blend and leave whatever multiplies
        // against it (here, a detail/mask texture) visually dominating the
        // final colour. Not a proven-correct reconstruction of the real light
        // buffer -- just a far less wrong placeholder than solid white.
        const bgfx::Memory* lightBuf = bgfx::alloc(4);
        lightBuf->data[0] = lightBuf->data[1] = lightBuf->data[2] = 64; // ~0.25 * 255
        lightBuf->data[3] = 255;
        g.texLightBuf = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, 0, lightBuf);
        const uint8_t noSpec[4] = {64, 64, 64, 0};
        g.texLightNoSpec = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, 0,
                                                 bgfx::copy(noSpec, sizeof noSpec));
        const float farDepth = kFarSceneDepth;
        g.texFarDepth = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::R32F, 0,
                                              bgfx::copy(&farDepth, sizeof farDepth));
    }

    bx::mtxIdentity(g.rot);
    bx::mtxIdentity(g.startRot);
    buildBase();
    buildWorld();
    g.inited = g_device_up = true;
    g.status = "bgfx ready";
    revive_views();
    return true;
}

void shutdown() {
    drop_views();
    if (!g.inited) return;
    destroyDraws();
    g.effects.shutdown();
    destroySceneTarget();
    g_depthPass.release();
    if (bgfx::isValid(g.texWhite)) bgfx::destroy(g.texWhite);
    if (bgfx::isValid(g.texBareColour)) bgfx::destroy(g.texBareColour);
    if (bgfx::isValid(g.texBareNormal)) bgfx::destroy(g.texBareNormal);
    if (bgfx::isValid(g.texClear)) bgfx::destroy(g.texClear);
    if (bgfx::isValid(g.texCube)) bgfx::destroy(g.texCube);
    if (bgfx::isValid(g.texLightBuf)) bgfx::destroy(g.texLightBuf);
    if (bgfx::isValid(g.texLightNoSpec)) bgfx::destroy(g.texLightNoSpec);
    if (bgfx::isValid(g.texFarDepth)) bgfx::destroy(g.texFarDepth);
    g.texWhite = g.texBareColour = g.texBareNormal = g.texClear = BGFX_INVALID_HANDLE;
    g.texCube = BGFX_INVALID_HANDLE;
    g.texLightBuf = BGFX_INVALID_HANDLE;
    g.texLightNoSpec = BGFX_INVALID_HANDLE;
    g.texFarDepth = BGFX_INVALID_HANDLE;
    bgfx::shutdown();
    g.inited = g_device_up = false;
    g.hwnd = nullptr;
}

bool save_screenshot(const char* path) {
    if (!usable() || !path) return false;
    if (g.viewId != 0) render();   // makes the view's swap chain when it has none yet
    g_callback.shotDone = false;
    g_callback.shotOk = false;
    bgfx::requestScreenShot(g.window, path);   // invalid: the device's own swap chain
    // The backbuffer is read back a frame or two after the request.
    for (int i = 0; i < 6 && !g_callback.shotDone; ++i) render();
    return g_callback.shotDone && g_callback.shotOk;
}

bool on_resize(int width, int height) {
    if (width <= 0 || height <= 0) return false; // minimised: resetting to 0x0 kills the swap chain
    if (width == g.width && height == g.height) return false;
    g.width = width;
    g.height = height;
    g.sizeDirty = true;
    if (g.portraitStill) g.halfTan = castlemist::render::portrait_half_tan(float(width) / float(height));
    return true;
}

void place_portrait(const castlemist::extract::PortraitCamera& c) {
    if (!g.inited) return;
    const float* const axes[3] = {c.right, c.up, c.look};
    float turned[16];   // the model's axes as the picture's: what base and rot make together
    bx::mtxIdentity(turned);
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) turned[row * 4 + col] = axes[col][row];
    float unbase[16];
    bx::mtxTranspose(unbase, g.base);   // a turn: this is its way back
    bx::mtxMul(g.rot, unbase, turned);
    const bx::Vec3 at(c.eye[0] + c.look[0] * c.distance, c.eye[1] + c.look[1] * c.distance, c.eye[2] + c.look[2] * c.distance);
    const bx::Vec3 based = bx::mul(at, g.base);
    const bx::Vec3 off = bx::mul(bx::Vec3(based.x - g.centre[0], based.y - g.centre[1], based.z - g.centre[2]), g.rot);
    g.look[0] = off.x;
    g.look[1] = off.y;
    g.look[2] = off.z;
    g.distMul = c.distance / g.radius;
    g.halfTan = castlemist::render::portrait_half_tan(float(g.width) / float(std::max(1, g.height)));
    g.shiftY = 0.0f;
    g.portrait = castlemist::render::portrait_light(c);
    g.portraitStill = true;
    buildWorld();
}

bool at_portrait() { return g.inited && g.portraitStill; }

std::optional<PortraitNow> portrait() {
    if (!g.inited || !g.portrait.on) return std::nullopt;
    PortraitNow now;
    now.light = g.portrait;
    float turned[16], back[16], unbase[16];
    bx::mtxMul(turned, g.base, g.rot);
    bx::mtxTranspose(back, turned);
    bx::mtxTranspose(unbase, g.base);
    float* const axes[3] = {now.camera.right, now.camera.up, now.camera.look};
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) axes[col][row] = turned[row * 4 + col];
    const bx::Vec3 at = bx::mul(bx::Vec3(g.look[0], g.look[1], g.look[2]), back);
    const bx::Vec3 centre = bx::mul(bx::Vec3(g.centre[0], g.centre[1], g.centre[2]), unbase);
    const float to[3] = {at.x + centre.x, at.y + centre.y, at.z + centre.z};
    now.camera.distance = g.distMul * g.radius;
    for (int i = 0; i < 3; ++i) now.camera.eye[i] = to[i] - now.camera.look[i] * now.camera.distance;
    return now;
}

void clear_model() {
    if (!g.inited) return;
    destroyDraws();
    g.status = "no model";
}

bool has_model() { return !g.draws.empty() || g.characterMode; }

void orbit(float d_yaw, float d_pitch) {
    // Compose the drag as a rotation applied AFTER the current orientation --
    // the same free trackball castlemist::render::orbit uses. No clamped axis
    // and no gimbal lock, so a drag means the same thing whichever way the
    // model is already facing.
    float ry[16], rx[16], inc[16], out[16];
    bx::mtxRotateY(ry, d_yaw);
    bx::mtxRotateX(rx, d_pitch);
    bx::mtxMul(inc, ry, rx);
    bx::mtxMul(out, g.rot, inc);
    std::memcpy(g.rot, out, sizeof(out));
    const bx::Vec3 look = bx::mul(bx::Vec3(g.look[0], g.look[1], g.look[2]), inc);   // about the point looked at
    g.look[0] = look.x;
    g.look[1] = look.y;
    g.look[2] = look.z;
    g.portraitStill = false;
    buildWorld();
}

void zoom(float factor) {
    g.portraitStill = false;
    g.distMul = std::clamp(g.distMul * factor, std::min(0.2f, g.distMul), 20.0f);   // a portrait may start nearer
}

void place_character(const castlemist::render::CharacterPlace& p) {
    if (!g.inited) return;
    g.ownLens();
    bx::mtxRotateY(g.rot, -p.turn);   // this view turns the other way than castlemist::render's (chooseStartView)
    const bx::Vec3 at = bx::mul(bx::Vec3(0.0f, 0.0f, -p.level), g.base);
    const bx::Vec3 off = bx::mul(bx::Vec3(at.x - g.centre[0], at.y - g.centre[1], at.z - g.centre[2]), g.rot);
    g.look[0] = off.x;
    g.look[1] = off.y;
    g.look[2] = off.z;
    g.distMul = p.distance / g.radius;
    g.halfTan = p.half_tan();
    g.shiftY = p.shift();
    buildWorld();
}

void reset_view() {
    g.ownLens();
    std::memcpy(g.rot, g.startRot, sizeof g.rot);
    g.distMul = 3.0f;
    buildWorld();
}

ViewTurn view_turn() {
    ViewTurn turn;
    std::memcpy(turn.rot, g.rot, sizeof turn.rot);
    turn.distance = g.distMul;
    return turn;
}

void set_view_turn(const ViewTurn& turn) {
    g.ownLens();
    std::memcpy(g.rot, turn.rot, sizeof g.rot);
    g.distMul = turn.distance;
    buildWorld();
}

void set_rig_turn(float turn, float height) {
    g.rigTurn = castlemist::render::clamped({turn, height});
}

void set_rotation_trim(float x_deg, float y_deg, float z_deg) {
    g.rotTrim[0] = x_deg;
    g.rotTrim[1] = y_deg;
    g.rotTrim[2] = z_deg;
    if (g.inited) { buildBase(); buildWorld(); }
}

void rotation_trim(float out_deg[3]) {
    out_deg[0] = g.rotTrim[0];
    out_deg[1] = g.rotTrim[1];
    out_deg[2] = g.rotTrim[2];
}

// Both states are composed at load, so this is just a pick at submit -- no
// reload, and it can be flipped between frames.
void set_force_two_sided(bool on) { g.forceTwoSided = on; }
bool force_two_sided() { return g.forceTwoSided; }

bool has_skeleton() { return !g.skel.bones.empty(); }
int skeleton_bone_count() { return (int)g.skel.bones.size(); }
int skinned_draw_count() { return g.skinnedDraws; }
int animation_count() { return (int)g.clips.size(); }

const char* animation_name(int i) {
    return (i >= 0 && i < (int)g.clips.size()) ? g.clips[i].name.c_str() : "";
}
float animation_duration(int i) {
    return (i >= 0 && i < (int)g.clips.size()) ? g.clips[i].duration : 0.0f;
}
uint64_t animation_token(int i) { return (i >= 0 && i < (int)g.clipToken.size()) ? g.clipToken[i] : 0u; }
float animation_move_speed(int i) { return (i >= 0 && i < (int)g.clipMove.size()) ? g.clipMove[i] : 0.0f; }
uint32_t animation_bank_file(int i) {
    return (i >= 0 && i < (int)g.clipBank.size()) ? g.clipBank[i] : 0u;
}
int malformed_clip_count() { return (int)g.clipFaults.size(); }
const std::string& malformed_clip_message(int i) {
    static const std::string none;
    return (i >= 0 && i < (int)g.clipFaults.size()) ? g.clipFaults[i] : none;
}
int current_animation() { return g.clipIndex; }

/// The next picture has the swinging parts at rest.
static void stillSprings() {
    g.springState.clear();
    for (Part& p : g.parts) p.springState.clear();
}

/// The clip on show; @p clip_index is a clip of the model, or -1.
static void showClip(int clip_index) {
    if (!g.playing && clip_index != g.clipIndex) stillSprings();   // a still pose: hanging
    g.clipIndex = clip_index;
    // Cache the clip's track lookup here rather than in render(): a 400-track rig
    // would otherwise rehash every track name on every frame.
    g.trackByName.clear();
    if (clip_index >= 0) g.trackByName = castlemist::granny::trackIndexByName(g.clips[clip_index]);
}

void set_animation(int clip_index) {
    if (clip_index < -1 || clip_index >= (int)g.clips.size()) clip_index = -1;
    g.handPose.clear();
    g.run = {};
    g.animTime = 0.0f;
    g.lastTickMs = clockMs();
    showClip(clip_index);
}

void play_clip_run(const castlemist::render::ClipRun& run) {
    set_animation(run.on() ? run.clips.front() : -1);
    if (g.clipIndex < 0) return;
    g.run = run;
    set_playing(true);
}
const castlemist::render::ClipRun& clip_run() { return g.run; }

void set_model_clips(const ModelPreview& model) {
    if (g.draws.empty()) return;
    g.clips = model.animClips;
    const size_t n = g.clips.size();
    g.clipUvs = model.animClipUvs;
    g.clipConsts = model.animClipConsts;
    g.clipBank = model.animClipBank;
    g.clipToken = model.animClipTokens;
    g.clipMove = model.animClipMoveSpeed;
    g.groundPass.set_model(g.clips, g.clipMove);
    g.clipAims = model.animClipAims;
    g.stand.set_clips(model.rigProps, model.animClipTokens, model.animClips);
    g.clipUvs.resize(n);
    g.clipConsts.resize(n);
    g.clipBank.resize(n);
    g.clipFaults.clear();
    g.restClip = castlemist::extract::rest_clip_index(g.clips);
    g.vis.set_clips(model.animClipVis, castlemist::extract::rest_visibility_clip(
                                             g.clips.size(), [](size_t i) { return g.clips[i].name; }));
    g.playing = false;
    set_animation(-1);
    bindClipMaterials(g.draws, 0, g.clipSources, g.clipUvs, g.clipConsts, g.restClip, g.clipMats);
    for (Draw& d : g.draws) refreshTimeMoves(d);
}

void set_anim_time(float seconds) {
    if (seconds != g.animTime) g.handPose.clear();
    if (!g.playing && seconds != g.animTime) stillSprings();   // a held frame: hanging, and it holds
    g.animTime = seconds;
}
void set_hand_pose(std::vector<castlemist::granny::PoseXform> pose) { g.handPose = std::move(pose); }
void begin_pose_mix(castlemist::granny::PoseMixer::Clips clips,
                    std::shared_ptr<const std::vector<castlemist::extract::ClipVisTracks>> parts) {
    g.mix.begin(std::move(clips));
    g.vis.begin_mix(std::move(parts));
}
void set_pose_mix(const std::vector<castlemist::granny::MixLayer>& layers, float yaw, float pitch, float roll) {
    g.vis.set_mix(castlemist::extract::clip_shares(layers));
    if (!g.poseBones.empty()) g.mix.update(g.poseBones, layers, yaw, pitch, roll);
}
void end_pose_mix() {
    g.mix.end();
    g.vis.begin_mix(nullptr);
}
void set_ground_offset(float x, float y) { g.groundPass.come(x, y); }
float anim_time() { return g.animTime; }

void set_playing(bool playing) {
    if (playing) g.handPose.clear();
    g.playing = playing;
    // Reset the clock on every transition, so a pause does not bank elapsed wall
    // time and jump the pose forward when playback resumes.
    g.lastTickMs = clockMs();
}
bool is_playing() { return g.playing; }

void set_playback_speed(float factor) { g.speed = std::clamp(factor, 0.05f, 8.0f); }
float playback_speed() { return g.speed; }

void set_part_shown(uint32_t slot, bool on) { g.vis.pick_slot(slot, on); }
void reset_parts() { g.vis.clear_picks(); }
bool has_clip_shapes() { return g.shapes.any(); }
void hold_shape(const std::string& name, float weight) { g.shapes.hold(name, weight); }
void release_shapes() { g.shapes.release(); }
float shape_weight(const std::string& name) { return g.shapes.weight(name); }
/// A far copy that the Parts list has ticked on.
static bool tickedOn(const Draw& d) {
    return d.part == 0 && g.vis.far_copy(d.meshIndex) && g.vis.ticked_on(d.meshIndex);
}
int part_state(uint32_t slot) {
    for (const Draw& d : g.draws)
        if (d.part == 0 && d.meshIndex < g.vis.size() && g.vis.slot(d.meshIndex) == slot &&
            (!d.hidden || g.vis.far_copy(d.meshIndex)))
            return (d.hidden ? tickedOn(d) : g.vis.shown(d.meshIndex)) ? 1 : 0;
    return -1;
}

// True when the selected clip moves something here: the rig, or material state (a clip of a
// model with no rig, like 564426's SandL, still slides UVs and fades constants).
bool clip_moves_materials(int clip) {
    if (clip < 0 || clip >= (int)g.clipUvs.size()) return false;
    return !g.clipUvs[clip].empty() || (clip < (int)g.clipConsts.size() && !g.clipConsts[clip].empty());
}

bool is_animating() {
    return g.playing && g.clipIndex >= 0 && g.clipIndex < (int)g.clips.size() &&
           (g.run.more() || !g.poseBones.empty() || clip_moves_materials(g.clipIndex) || g.shapes.moved_by(g.clips[g.clipIndex]) ||
            g.vis.clip_toggles(g.clipIndex, g.clips[g.clipIndex].duration, g.effects.any()));
}

bool set_effects(const ModelPreview& model) {
    if (!usable() || g.draws.empty()) return false;
    g.effectsTickMs = 0;
    return g.effects.set(model, g.poseBones.size(), [](size_t i) { return g.poseBones[i].name; });
}
void set_aim_rig(const ModelPreview& model) {
    if (g.draws.empty() || model.joints.size() != g.poseBones.size()) return;
    std::vector<uint64_t> joints;
    std::vector<int> parents;
    for (const castlemist::granny::PoseBone& b : g.poseBones) {
        joints.push_back(mdl::tokenizeBoneName(b.name));
        parents.push_back(b.parent);
    }
    g.aim.set_rig(model.aimSettings, joints, std::move(parents));
    g.clipAims = model.animClipAims;
    g.aimTickMs = 0;
    g.stand.set_rig(model.rigProps, model.aimSettings, g.poseBones);
    g.stand.set_clips(model.rigProps, model.animClipTokens, model.animClips);
}
void set_ground(const castlemist::extract::SlopedGround& ground) { g.stand.set_ground(ground); }
bool can_stand_on_ground() { return g.stand.can_stand(); }
/// One step of the feet on the ground, with g.pose as this frame has it.
static void standOnGround(int clip) {
    const double now = clockMs();
    const float seconds = g.standTickMs > 0 ? std::min(float((now - g.standTickMs) * 0.001), 0.05f) : 0.0f;
    g.standTickMs = now;
    g.stand.step(g.pose, clip, g.animTime, g.playing, seconds, g.pinnedTime >= 0.0f);
    g.stand.apply(g.pose);
}
void set_look_at_camera(bool on, bool at_once) {
    if (at_once) g.aimAtOnce = true;
    g.aim.set_on(on);
}
/// A bone of the model or of an item swings, or could: the switch is on.
static bool swings() {
    return castlemist::render::springs_swing() &&
           (g.springs.any() || std::any_of(g.parts.begin(), g.parts.end(), [](const Part& p) { return p.springs.any(); }));
}
static bool swinging() {
    return swings() && (g.springState.moving() || std::any_of(g.parts.begin(), g.parts.end(), [](const Part& p) { return p.springState.moving(); }));
}
/// The seconds of this frame the bones swing on.
static float swingSeconds() {
    const double now = clockMs();
    // At rest nothing was drawn: that wait was no time to swing in.
    float seconds = swinging() && g.springTickMs > 0 ? float((now - g.springTickMs) * 0.001) : 1.0f / 60;
    g.springTickMs = now;
    return g.pinnedTime >= 0.0f ? 0.0f : g.playing ? seconds * g.speed : seconds;
}
/// Moves the swinging bones of @p pose on by the frame's time and lays them over it.
static void swing(const castlemist::extract::SpringRig& rig, castlemist::extract::SpringState& state,
                  std::vector<castlemist::granny::PoseXform>& pose, const castlemist::extract::SpringFrame& frame) {
    if (!castlemist::render::springs_swing() || !rig.any()) return state.clear();
    if (rig.advance(state, pose, frame) && g.pinnedTime >= 0.0f) {   // the clock stands still: hanging, the same on every run
        state.clear();
        rig.advance(state, pose, frame);
    }
    rig.apply(state, pose);
}
/// Turns g.pose, this frame's, toward the camera at @p eye.
static void lookAtCamera(const float eye[3], bool clipOn) {
    const double now = clockMs();
    const float seconds = g.aimTickMs > 0 && g.pinnedTime < 0.0f ? std::min(float((now - g.aimTickMs) * 0.001), 0.05f) : 0.0f;
    g.aimTickMs = now;
    float back[16];
    bx::mtxInverse(back, g.world);
    const bx::Vec3 target = bx::mul(bx::Vec3(eye[0], eye[1], eye[2]), back);
    const uint64_t asked = clipOn && (size_t)g.clipIndex < g.clipAims.size() ? g.clipAims[(size_t)g.clipIndex] : 0;
    if (std::exchange(g.aimAtOnce, false)) g.aim.settle(g.pose, &target.x, asked);
    else g.aim.advance(g.pose, &target.x, asked, seconds);
    g.aim.apply(g.pose);
}
void set_show_effects(bool on) {
    g.showEffects = on;
    g.effectsTickMs = 0;
}
size_t effect_sprites() { return g.effectSprites; }
bool effect_origin(size_t emitter, float out[3]) { return g.effects.origin(emitter, out); }
/// Whether part @p i is a back item under a shield or a weapon that hangs on the middle of the back. The game does not
/// draw it then; a cape hangs from no bone and stays. The Ripper's rule too.
static bool underShield(int i) {
    if (i < 1 || i >= (int)g.parts.size() || g.parts[(size_t)i].slot != (int)castlemist::render::character::Slot::Back || g.parts[(size_t)i].socket < 0) return false;
    for (size_t p = 1; p < g.parts.size(); ++p)
        if ((int)p != i && g.parts[p].socket == g.parts[(size_t)i].socket &&
            std::any_of(g.draws.begin(), g.draws.end(), [&](const Draw& d) { return d.part == (int)p && !d.userHidden; }))
            return true;
    return false;
}
/// Not drawn: a back item under a shield, a LOD stand-in over the full-detail geosets, a draw hidden by hand
/// (set_draw_user_hidden), and, of the model itself (part 0), a mesh the clip hides at
/// the playhead or the user hid. An equipped item's meshes are no meshes of that list.
static bool drawShown(const Draw& d) {
    return (!d.hidden || tickedOn(d)) && !d.userHidden && (d.part != 0 || g.vis.shown(d.meshIndex)) && !underShield(d.part);
}
/// A part of a plant the wind moves. Under a pose, one with several bones follows those alone.
static bool swaying(const Draw& d) { return d.sway && castlemist::render::plants_in_wind() && !(d.skinned && g.rigPosed); }
/// A plant sways, with nothing paused.
static bool plantsMoving() {
    return g.pinnedTime < 0.0f && (g.playing || g.clipIndex < 0) &&
           std::any_of(g.draws.begin(), g.draws.end(), [](const Draw& d) { return swaying(d) && drawShown(d); });
}
static bool wornMoving() { return g.worn && (g.worn->play.moving() || g.worn->trail.any() || g.worn->glowing != g.inCombat); }
bool moves_by_itself() {
    if (is_animating() || wornMoving() || (g.riders && g.riders->stage->moves_alone()) || g.aim.moving() || g.stand.moving() || swinging() || plantsMoving() || (g.showEffects && g.effects.moving(g.vis))) return true;
    if (g.pinnedTime >= 0.0f) return false;   // the clock stands still
    if (std::exchange(g.clipFramesMoved, false))
        for (Draw& d : g.draws)
            if (d.clipMat >= 0) refreshTimeMoves(d);
    return std::any_of(g.draws.begin(), g.draws.end(), [](const Draw& d) { return d.movesByTime && drawShown(d); });
}

const std::string& last_status() { return g.status; }

// texByFileId keys of the set_atlas_textures() stand-ins; no real fileId uses them.
constexpr uint32_t kAtlasDiffuseKey = 0xFFFFFFF0u, kAtlasNormalKey = 0xFFFFFFF1u;
// The character's glow mask (set_character_glow).
constexpr uint32_t kGlowMaskKey = 0xFFFFFFF2u;
// The guild emblem (set_character_emblem).
constexpr uint32_t kEmblemKey = 0xFFFFFFF3u;

/// An RGBA8 image and every smaller level of it.
static std::vector<std::vector<uint8_t>> mipLevels(const ModelTextureCPU& src) {
    std::vector<std::vector<uint8_t>> out = {src.rgba};
    for (int w = src.width, h = src.height; w > 1 || h > 1;) {
        out.push_back(boxHalve(out.back(), w, h));
        w = w > 1 ? w >> 1 : 1;
        h = h > 1 ? h >> 1 : 1;
    }
    return out;
}

static void uploadLevels(bgfx::TextureHandle h, int width, int height, const std::vector<std::vector<uint8_t>>& levels) {
    for (size_t l = 0; l < levels.size(); ++l)
        bgfx::updateTexture2D(h, 0, (uint8_t)l, 0, 0, (uint16_t)std::max(1, width >> l), (uint16_t)std::max(1, height >> l),
                              bgfx::copy(levels[l].data(), (uint32_t)levels[l].size()));
}

// Fills every level of a mipped RGBA8 texture from level-0 pixels.
void uploadWithMips(bgfx::TextureHandle h, const ModelTextureCPU& src);

/// State::glowMask, or one as large that glows nowhere, so a later one can go into its texture.
ModelTextureCPU glowMaskOrBlack() {
    if (g.glowMask) return *g.glowMask;
    ModelTextureCPU t;
    t.width = t.height = kGlowMaskSide;
    t.rgba.assign((size_t)t.width * t.height * 4, 0);
    return t;
}

/// State::emblem, or a clear one as large, so a later one can go into its texture.
ModelTextureCPU emblemOrClear() {
    ModelTextureCPU t;
    t.width = t.height = kEmblemSide;
    if (g.emblem) t.rgba = *g.emblem;
    t.rgba.resize((size_t)kEmblemSide * kEmblemSide * 4, 0);
    return t;
}

void uploadWithMips(bgfx::TextureHandle h, const ModelTextureCPU& src) {
    uploadLevels(h, src.width, src.height, mipLevels(src));
}

void set_uniform_overrides(const std::map<std::string, std::array<float, 4>>& values) {
    g.overrides.clear();
    for (const auto& [name, v] : values) g.overrides[name] = Vec4{{v[0], v[1], v[2], v[3]}};
    for (Draw& d : g.draws) refreshTimeMoves(d);
}

void set_atlas_textures(const ModelTextureCPU* diffuse, const ModelTextureCPU* normal) {
    // A stand-in the loaded model already samples is rewritten in place (a
    // re-dye), so the draws keep their handles and nothing reloads.
    auto refresh = [](uint32_t key, const std::optional<ModelTextureCPU>& old, const ModelTextureCPU* now) {
        auto it = g.texByFileId.find(key);
        if (!now || !old || it == g.texByFileId.end() || !bgfx::isValid(it->second)) return;
        if (now->width == old->width && now->height == old->height) uploadWithMips(it->second, *now);
    };
    refresh(kAtlasDiffuseKey, g.atlasDiffuse, diffuse);
    refresh(kAtlasNormalKey, g.atlasNormal, normal);
    g.atlasDiffuse = diffuse ? std::optional<ModelTextureCPU>(*diffuse) : std::nullopt;
    g.atlasNormal = normal ? std::optional<ModelTextureCPU>(*normal) : std::nullopt;
}

namespace {
/// The submission order over every part's draws, fixed after each load (gw2bgfx_order.h). Both
/// cull variants of a draw share its blend and alpha-reference bits, so the two-sided toggle does
/// not change it. A program handle stands for its shader pair here only: bgfx gives a draw whose
/// pair is already made the same program, and every handle stays alive as long as the model.
void rebuildDrawOrder() {
    std::vector<uint8_t> rank;
    std::vector<uint32_t> program;
    std::set<std::pair<int, uint32_t>> glassMeshes, softMeshes;   // part and mesh: each part counts its own from 0
    for (const Draw& d : g.draws) {
        if (d.sceneSlot >= 0) glassMeshes.insert({d.part, d.meshIndex});
        if (d.depthSlot >= 0) softMeshes.insert({d.part, d.meshIndex});
    }
    g.readsDepth = !softMeshes.empty();
    // By slot, not by which piece was put on last: a see-through one is drawn over what is there, and the same
    // clothes are to look the same whatever came on or off before.
    std::vector<uint32_t> by_slot(g.draws.size());
    std::iota(by_slot.begin(), by_slot.end(), 0u);
    const auto slot_of = [](const Draw& d) { return d.part > 0 && d.part < (int)g.parts.size() ? g.parts[(size_t)d.part].slot : -1; };
    std::stable_sort(by_slot.begin(), by_slot.end(), [&](uint32_t a, uint32_t b) { return slot_of(g.draws[a]) < slot_of(g.draws[b]); });
    for (const uint32_t at : by_slot) {
        Draw& d = g.draws[at];
        const uint8_t blend = castlemist::render::gw2bgfx_blend_rank(
            (uint8_t)((d.state & BGFX_STATE_BLEND_MASK) >> BGFX_STATE_BLEND_SHIFT),
            (uint8_t)((d.state & BGFX_STATE_ALPHA_REF_MASK) >> BGFX_STATE_ALPHA_REF_SHIFT));
        rank.push_back(castlemist::render::gw2bgfx_order_rank(blend, d.sceneSlot >= 0));
        program.push_back(d.program.idx);
        d.inSceneCopy = castlemist::render::gw2bgfx_opaque_rank(blend) && !glassMeshes.count({d.part, d.meshIndex});
        d.laysDepth = d.inSceneCopy && !softMeshes.count({d.part, d.meshIndex});
    }
    g.drawOrder = castlemist::render::gw2bgfx_draw_order(rank, program);
    for (uint32_t& at : g.drawOrder) at = by_slot[at];
}

/// A model's clips, decoded (State::clips and what is parallel to it).
struct Clips {
    std::vector<castlemist::granny::Anim> clips;
    std::vector<std::vector<ModelUvAnimCPU>> uvs;
    std::vector<std::vector<ModelMatConstAnimCPU>> consts;
    std::vector<uint32_t> bank;
    std::vector<uint64_t> token;
    std::vector<float> move;
    std::vector<std::string> faults;
    std::vector<castlemist::extract::ClipVisTracks> vis;
    int rest = -1;
    int restVis = -1;   ///< the clip whose first frame says what is shown at rest
};

const mdl::EachIndex kOnAllCores = [](size_t n, const std::function<void(size_t)>& fn) {
    castlemist::render::parallel_for(n, [&](size_t i) { fn(i); });
};

/// Adds the clips of the files @p model's animations are kept in to its own.
void followAnimBanks(Gw2Dat& dat, const nlohmann::json& tpl, mdl::Model& model) {
    mdl::resolveAnimImports(model, tpl, [&](uint32_t fileId) {
        std::vector<uint8_t> bytes;
        uint32_t base = get_by_base_id(dat, fileId);
        if (base && base - 1 < dat.mft_data_list.size()) bytes = decomp(dat, base - 1);
        return bytes;
    }, 256, kOnAllCores);
}

/// Follows @p model's animation banks and decodes its clips (with their material tracks,
/// banks and faults), as set_model() describes: only when it is @p rigged, or when a clip
/// moves a material or a blend shape. Touches no view.
Clips readClips(Gw2Dat& dat, const nlohmann::json& tpl, mdl::Model& model, bool rigged) {
    Clips out;
    if (rigged || !model.anim.imports.empty()) followAnimBanks(dat, tpl, model);
    if (rigged || castlemist::extract::clips_touch_materials(model.anim.clips) ||
        castlemist::extract::clips_touch_shapes(model.anim.clips)) {
        // granny::decodeClips is the decode ModelPreview uses too (decodeClip per
        // clip, malformed ones split out), so the playable list and its order are
        // the same in both views. A malformed clip is not dropped silently: its
        // token, bank and fault go to clipFaults and the status line.
        castlemist::granny::DecodedClips decoded = castlemist::granny::decodeClips(model.anim.clips, kOnAllCores);
        for (size_t i = 0; i < decoded.playable.size(); ++i) {
            const mdl::AnimClip& src = model.anim.clips[decoded.source[i]];
            std::vector<ModelUvAnimCPU> uvs;
            std::vector<ModelMatConstAnimCPU> consts;
            castlemist::extract::clip_material_tracks(src, decoded.playable[i], uvs, consts);
            out.uvs.push_back(std::move(uvs));
            out.consts.push_back(std::move(consts));
            out.clips.push_back(std::move(decoded.playable[i]));
            out.bank.push_back(src.bankFileId);
            out.token.push_back(src.token);
            out.move.push_back(src.moveSpeed);
            castlemist::extract::ClipVisTracks vis;
            for (const auto& track : src.visTracks) vis.emplace_back(track.bone, track.keys);
            out.vis.push_back(std::move(vis));
        }
        for (const castlemist::granny::ClipFault& f : decoded.faults)
            out.faults.push_back(castlemist::granny::describe(f));
        out.rest = castlemist::extract::rest_clip_index(out.clips);
        out.restVis = castlemist::extract::rest_visibility_clip(out.clips.size(), [&](size_t i) { return out.clips[i].name; });
    }
    return out;
}

/// @p from as the loaded model's clips. Its @p geosets become the part list the clips show and
/// hide (State::vis).
void takeClips(Clips&& from, const std::vector<mdl::GeosetRaw>& geosets) {
    g.clips = std::move(from.clips);
    g.clipUvs = std::move(from.uvs);
    g.clipConsts = std::move(from.consts);
    g.clipBank = std::move(from.bank);
    g.clipToken = std::move(from.token);
    g.clipMove = std::move(from.move);
    g.groundPass.set_model(g.clips, g.clipMove);
    g.clipFaults = std::move(from.faults);
    g.restClip = from.rest;
    g.vis.set_clips(std::move(from.vis), from.restVis);
    for (size_t gi = 0; gi < geosets.size(); ++gi)
        g.vis.add(geosets[gi].sourceIndex >= 0 ? (uint32_t)geosets[gi].sourceIndex : (uint32_t)gi, geosets[gi].visBone,
                    castlemist::extract::mesh_flags_lod_proxy(geosets[gi].flags));
}

/// The blend shapes of @p model for the draws of its @p geosets.
void takeShapes(const mdl::Model& model, const std::vector<mdl::GeosetRaw>& geosets) {
    std::vector<std::shared_ptr<const castlemist::extract::FileShapes>> found(geosets.size());
    for (size_t gi = 0; gi < geosets.size(); ++gi)
        for (const mdl::Mesh& mesh : model.meshes)
            if (geosets[gi].sourceIndex >= 0 && mesh.sourceIndex == geosets[gi].sourceIndex && !mesh.morphTargets.empty() &&
                mesh.vertexCount == geosets[gi].vertexCount) {
                found[gi] = castlemist::extract::file_shapes(mesh);
                break;
            }
    if (std::none_of(found.begin(), found.end(), [](const auto& s) { return s != nullptr; })) return;
    for (size_t gi = 0; gi < geosets.size(); ++gi) {
        const mdl::GeosetRaw& gs = geosets[gi];
        State::ShapedMesh& m = g.shapedMeshes.emplace_back();
        m.layout = grFvfBuildVertexLayout(gs.fvf);
        const bool fits = found[gi] && grFvfStrideMatches(gs.fvf, m.layout) && (gs.fvf & (GR_FVF_POSITION | GR_FVF_POSITION4)) &&
                          gs.vertexBytes.size() == (size_t)gs.vertexCount * m.layout.getStride() &&
                          found[gi]->vertices.back() < gs.vertexCount;
        g.shapes.add(fits ? found[gi] : nullptr);
        if (!fits) continue;
        m.at.stride = m.layout.getStride();
        m.at.place = m.layout.getOffset(bgfx::Attrib::Position);
        if (gs.fvf & GR_FVF_TANGENT_FRAME) m.at.packedFrame = m.layout.getOffset(bgfx::Attrib::Normal);
        else if (gs.fvf & GR_FVF_NORMAL) m.at.normal = m.layout.getOffset(bgfx::Attrib::Normal);
        m.rest = m.now = gs.vertexBytes;
    }
}

/// Moves the shapes to where the clip (or the mix) has them at @p seconds; @p clip null: at rest.
void updateShapes(const castlemist::granny::Anim* clip, float seconds) {
    if (!g.shapes.any()) return;
    g.shapeWeights.clear();
    if (g.mix.on()) {
        for (const castlemist::granny::MixLayer& l : g.mix.layers())
            if (l.clip >= 0 && (size_t)l.clip < g.mix.clips().size()) g.shapeWeights.add(g.mix.clips()[(size_t)l.clip], l.time, l.weight);
    } else if (clip) {
        g.shapeWeights.add(*clip, seconds);
    }
    for (const size_t mi : g.shapes.update(g.shapeWeights)) {
        State::ShapedMesh& m = g.shapedMeshes[mi];
        const std::vector<uint32_t>& vertices = g.shapes.shapes(mi)->vertices;
        const std::vector<castlemist::extract::ShapeOffset>& add = g.shapes.offsets(mi);
        for (size_t i = 0; i < add.size(); ++i) {
            const size_t at = (size_t)vertices[i] * m.at.stride;
            std::memcpy(m.now.data() + at, m.rest.data() + at, m.at.stride);
            castlemist::extract::shape_raw_vertex(m.now.data() + at, m.at, add[i]);
        }
        if (!bgfx::isValid(m.vb)) {   // out of buffer handles: it is drawn at rest
            m.vb = bgfx::createDynamicVertexBuffer(bgfx::copy(m.now.data(), (uint32_t)m.now.size()), m.layout);
            continue;
        }
        const size_t from = vertices.front() * m.at.stride, to = (vertices.back() + size_t{1}) * m.at.stride;
        bgfx::update(m.vb, vertices.front(), bgfx::copy(m.now.data() + from, (uint32_t)(to - from)));
    }
}

/// The atlas stand-in's texByFileId key for part @p partIndex: part 0's are the
/// set_atlas_textures() pair, the others count down below them. No real fileId uses them.
uint32_t atlasKey(int partIndex, bool diffuse) {
    return (diffuse ? kAtlasDiffuseKey : kAtlasNormalKey) - 2u * (uint32_t)partIndex;
}

/// A posed bone's model-space matrix, row-vector (bx: v * M), as granny::skinMatrix
/// builds AnimatedWorld.
void poseRow(const castlemist::granny::PoseXform& w, float out[16]) {
    const float m[16] = {w.lin[0], w.lin[3], w.lin[6], 0, w.lin[1], w.lin[4], w.lin[7], 0,
                         w.lin[2], w.lin[5], w.lin[8], 0, w.pos[0],  w.pos[1],  w.pos[2],  1};
    std::memcpy(out, m, sizeof m);
}

/// poseRow() the other way round.
void setRow(castlemist::granny::PoseXform& w, const float m[16]) {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) w.lin[c * 3 + r] = m[r * 4 + c];
    for (int c = 0; c < 3; ++c) w.pos[c] = m[12 + c];
}

/// Moves a posed rig onto the character's shape (set_character_shape): each bone's own
/// change goes before its place on its parent, so the bones under it follow.
void shapePose(const std::vector<castlemist::granny::PoseBone>& bones, const std::vector<std::array<float, 16>>& local,
               const std::vector<std::array<float, 3>>& out, std::vector<castlemist::granny::PoseXform>& pose) {
    if (local.size() != pose.size() || out.size() != pose.size()) return;
    std::vector<std::array<float, 16>> was(pose.size()), now(pose.size());
    for (size_t i = 0; i < pose.size(); ++i) {
        poseRow(pose[i], was[i].data());
        const int p = bones[i].parent;
        float own[16];
        if (p >= 0 && (size_t)p < i) {
            float inv[16], place[16];
            bx::mtxInverse(inv, was[(size_t)p].data());
            bx::mtxMul(place, was[i].data(), inv);
            for (int c = 0; c < 3; ++c) place[12 + c] *= out[i][(size_t)c];
            bx::mtxMul(own, local[i].data(), place);
            bx::mtxMul(now[i].data(), own, now[(size_t)p].data());
        } else {
            float place[16];
            std::copy(was[i].begin(), was[i].end(), place);
            for (int c = 0; c < 3; ++c) place[12 + c] *= out[i][(size_t)c];
            bx::mtxMul(now[i].data(), local[i].data(), place);
        }
        const float* m = now[i].data();
        castlemist::granny::PoseXform& w = pose[i];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) w.lin[c * 3 + r] = m[r * 4 + c];
        for (int c = 0; c < 3; ++c) w.pos[c] = m[12 + c];
    }
}

/// The posed rig with its sockets where the worn pieces push them (native/bone_offset.hpp), for what hangs on
/// them. Before the character's shape: the game adds the move to the bone's own place on its parent.
void pushSockets(const std::vector<castlemist::granny::PoseBone>& bones, const std::vector<mdl::BoneOffset>& pushes,
                 std::vector<castlemist::granny::PoseXform>& pose) {
    std::vector<std::array<float, 16>> was(pose.size()), now(pose.size());
    std::vector<char> moved(pose.size(), 0);
    for (size_t i = 0; i < pose.size() && i < bones.size(); ++i) {
        poseRow(pose[i], was[i].data());
        now[i] = was[i];
        const int p = bones[i].parent;
        const bool child = p >= 0 && (size_t)p < i;
        const mdl::BoneOffset* own = nullptr;
        const uint64_t token = mdl::tokenizeBoneName(bones[i].name);
        for (const mdl::BoneOffset& o : pushes)
            if (o.bone == token) own = &o;
        if (!own && !(child && moved[(size_t)p])) continue;
        moved[i] = 1;
        float place[16];
        std::copy(was[i].begin(), was[i].end(), place);
        if (child) {
            float inv[16];
            bx::mtxInverse(inv, was[(size_t)p].data());
            bx::mtxMul(place, was[i].data(), inv);
        }
        if (own) {
            // The turn as a matrix for row vectors: its rows are the turned axes.
            const float *q = own->turn, x = q[0], y = q[1], z = q[2], w = q[3];
            const float turn[16] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 0,
                                    2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 0,
                                    2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y), 0, 0, 0, 0, 1};
            const float at[3] = {place[12], place[13], place[14]};
            place[12] = place[13] = place[14] = 0;
            float turned[16];
            bx::mtxMul(turned, turn, place);
            for (int c = 0; c < 3; ++c) turned[12 + c] = at[c] + own->move[c];
            std::copy(turned, turned + 16, place);
        }
        if (child) bx::mtxMul(now[i].data(), place, now[(size_t)p].data());
        else std::copy(place, place + 16, now[i].begin());
        setRow(pose[i], now[i].data());
    }
}

/// @p sockets, made from the pose @p was, on the pose @p now: each goes along with its own bone.
void carrySockets(const std::vector<castlemist::granny::PoseXform>& was, const std::vector<castlemist::granny::PoseXform>& now,
                  std::vector<castlemist::granny::PoseXform>& sockets) {
    for (size_t i = 0; i < sockets.size() && i < was.size() && i < now.size(); ++i) {
        float from[16], to[16], at[16], back[16], change[16], out[16];
        poseRow(was[i], from);
        poseRow(now[i], to);
        if (std::memcmp(from, to, sizeof from) == 0) continue;
        poseRow(sockets[i], at);
        bx::mtxInverse(back, from);
        bx::mtxMul(change, back, to);
        bx::mtxMul(out, at, change);
        setRow(sockets[i], out);
    }
}

/// A cloth mesh as the archive stores a geoset, so it goes the way of the others: the game's
/// shaders, its own material, the rig's bones. @p bones: the token64 of each bone its vertices name.
mdl::GeosetRaw geosetOf(const ModelMeshCPU& mesh, const std::vector<uint64_t>& bones) {
    mdl::GeosetRaw gs;
    gs.sourceIndex = mesh.sourceIndex;
    gs.visBone = mesh.visBone;
    // The frame in bytes, as the archive's skinned meshes have it: their vertex shader unpacks it
    // whatever the format says, and plain floats would come out leaning (Draw::packedFrame).
    gs.fvf = GR_FVF_POSITION | GR_FVF_WEIGHTS | GR_FVF_GROUP | GR_FVF_COLOR | GR_FVF_TANGENT_FRAME | GR_FVF_TEXCOORD_BITS;
    if (mesh.vertices.size() > 0xFFFF)
        std::fprintf(stderr, "[gw2bgfx] a cloth mesh of %zu vertices is not drawn: over 65535\n", mesh.vertices.size());
    if (mesh.vertices.empty() || mesh.vertices.size() > 0xFFFF) return gs;
    gs.vertexCount = (uint32_t)mesh.vertices.size();
    gs.materialIndex = mesh.materialIndex;
    std::map<uint32_t, uint8_t> slots;
    const uint32_t stride = grFvfDdiStride(gs.fvf);
    gs.vertexBytes.resize((size_t)stride * gs.vertexCount);
    for (int k = 0; k < 3; ++k) gs.minB[k] = 1e30f, gs.maxB[k] = -1e30f;
    uint8_t* at = gs.vertexBytes.data();
    auto put = [&](const void* from, size_t n) { std::memcpy(at, from, n); at += n; };
    for (const GVertex& v : mesh.vertices) {
        uint8_t weight[4] = {0, 0, 0, 0}, slot[4] = {0, 0, 0, 0};
        for (int k = 0; k < 4; ++k) {
            if (v.bwt[k] <= 0 || v.bidx[k] >= bones.size()) continue;
            auto it = slots.find(v.bidx[k]);
            if (it == slots.end()) {
                if (slots.size() >= 255) continue;
                it = slots.emplace(v.bidx[k], (uint8_t)slots.size()).first;
                gs.boneBindings.push_back(bones[v.bidx[k]]);
            }
            slot[k] = it->second;
            weight[k] = (uint8_t)std::lround(std::clamp(v.bwt[k], 0.0f, 1.0f) * 255.0f);
        }
        put(&v.px, 12);
        put(weight, 4);
        put(slot, 4);
        const uint8_t bgra[4] = {v.col[2], v.col[1], v.col[0], v.col[3]};
        put(bgra, 4);
        for (const float* n : {&v.nx, &v.tx, &v.bx}) {
            const auto byte = [](float c) { return (uint8_t)std::lround(std::clamp(c * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f); };
            const uint8_t zyx[4] = {byte(n[2]), byte(n[1]), byte(n[0]), 0};
            put(zyx, 4);
        }
        put(&v.u, 8);
        put(v.uv1, sizeof v.uv1);
        for (int k = 0; k < 3; ++k) {
            gs.minB[k] = std::min(gs.minB[k], (&v.px)[k]);
            gs.maxB[k] = std::max(gs.maxB[k], (&v.px)[k]);
        }
    }
    for (uint32_t i : mesh.indices) gs.indices.push_back((uint16_t)i);
    return gs;
}

/// Adds @p model's cloth in the shape it rests in to its @p geosets. Piece k is the same one as in
/// ModelPreview::clothPieces (model_preview.cpp skips the empty ones too), so a part number names it
/// in both views.
void appendCloth(const mdl::Model& model, const mdl::Skeleton& rig, std::vector<mdl::GeosetRaw>& geosets) {
    if (model.clothPieces.empty()) return;
    std::set<uint64_t> known;
    for (const mdl::Bone& b : rig.bones) known.insert(mdl::tokenizeBoneName(b.name));
    size_t k = 0;
    for (const mdl::ClothPiece& piece : model.clothPieces) {
        if (piece.verts.empty()) continue;
        std::vector<int> bones;
        for (size_t i = 0; i < piece.boneBindings.size(); ++i) bones.push_back(known.count(piece.boneBindings[i]) ? (int)i : -1);
        const ModelMeshCPU mesh = castlemist::extract::cloth_mesh(castlemist::extract::cloth_piece(piece, bones), k++);
        if (mdl::GeosetRaw gs = geosetOf(mesh, piece.boneBindings); gs.vertexCount) geosets.push_back(std::move(gs));
    }
}

/// Where a back item goes on @p body: the Ripper's rule (extract/back_item.h).
castlemist::BackPlace placeOfBack(const std::vector<mdl::GeosetRaw>& geosets, const mdl::Skeleton& item,
                                  const mdl::Skeleton& body, std::optional<bool> onBody) {
    std::set<std::string_view> bodyBones;
    for (const mdl::Bone& b : body.bones) bodyBones.insert(b.name);
    std::set<uint64_t> bound;
    for (const mdl::GeosetRaw& gs : geosets) bound.insert(gs.boneBindings.begin(), gs.boneBindings.end());
    std::vector<castlemist::BackJoint> joints;
    for (const mdl::Bone& b : item.bones)
        joints.push_back({b.name, b.parent < 0, bound.count(mdl::tokenizeBoneName(b.name)) != 0});
    return castlemist::back_place(joints, [&](std::string_view name) { return bodyBones.count(name) != 0; }, onBody);
}

/// The Ripper's is_cape(): made on the body's cape bone, with no stow point.
bool isCape(const mdl::Skeleton& item) {
    const auto has = [&](std::string_view name) {
        return std::any_of(item.bones.begin(), item.bones.end(), [&](const mdl::Bone& b) { return b.name == name; });
    };
    return has("bone:COGCape") && !has(castlemist::kBackStowPoint);
}

/// Row-vector matrix that turns and moves, never resizes, @p item so that its back holster lands on @p body 's:
/// the Ripper's merge_aligned(). A file can have its body lying down (12625). None when they agree already.
std::optional<std::array<float, 16>> alignToHolster(const mdl::Skeleton& item, const mdl::Skeleton& body) {
    const auto holster = [](const mdl::Skeleton& s) -> const float* {
        for (const mdl::Bone& b : s.bones)
            if (b.name == castlemist::kBackHolsterPoint) return b.invWorld;
        return nullptr;
    };
    const float *from = holster(item), *to = holster(body);
    if (!from || !to) return std::nullopt;
    float place[16], was[16];
    bx::mtxInverse(place, to);
    bx::mtxInverse(was, from);
    std::array<float, 16> m;
    bx::mtxMul(m.data(), from, place);
    for (int r = 0; r < 3; ++r) {
        float* a = &m[(size_t)r * 4];
        for (int q = 0; q < r; ++q) {
            const float* b = &m[(size_t)q * 4];
            const float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
            for (int c = 0; c < 3; ++c) a[c] -= b[c] * dot;
        }
        const float len = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        if (!(len > 1e-6f) || !std::isfinite(len)) return std::nullopt;
        for (int c = 0; c < 3; ++c) a[c] /= len;
    }
    for (size_t c = 0; c < 3; ++c) m[12 + c] = place[12 + c] - (was[12] * m[c] + was[13] * m[4 + c] + was[14] * m[8 + c]);
    float off = 0;
    for (int k = 0; k < 16; ++k) off = std::max(off, std::fabs(m[(size_t)k] - (k % 5 == 0 ? 1.0f : 0.0f)));
    if (off < 1e-3f) return std::nullopt;
    return m;
}

/// The bones only the item has (a cape's), by token: each moves with its nearest ancestor that
/// the body has too. Empty when the two share no bone.
std::unordered_map<uint64_t, int> bonesOnBody(const mdl::Skeleton& item, const mdl::Skeleton& body) {
    std::unordered_map<std::string, int> index;
    for (size_t i = 0; i < body.bones.size(); ++i) index.emplace(body.bones[i].name, (int)i);
    std::unordered_map<uint64_t, int> out;
    for (size_t i = 0; i < item.bones.size(); ++i) {
        int at = (int)i;
        for (size_t hop = 0; at >= 0 && (size_t)at < item.bones.size() && hop < item.bones.size(); ++hop) {
            if (const auto it = index.find(item.bones[(size_t)at].name); it != index.end()) {
                out[mdl::tokenizeBoneName(item.bones[i].name)] = it->second;
                break;
            }
            at = item.bones[(size_t)at].parent;
        }
    }
    return out;
}

/// The rig @p model poses with: its own skeleton, or the one its SKEL chunk names in
/// another file (the same resolution set_model() makes). Empty when it has neither.
mdl::Skeleton resolveRig(Gw2Dat& dat, const nlohmann::json& tpl, const mdl::Model& model) {
    if (!model.skeleton.bones.empty() || model.skeleton.externalRef == 0) return model.skeleton;
    try {
        const uint32_t rigBase = get_by_base_id(dat, model.skeleton.externalRef);
        if (rigBase && rigBase - 1 < dat.mft_data_list.size()) {
            std::vector<uint8_t> rigBytes = decomp(dat, rigBase - 1);
            mdl::Model ext = mdl::Extractor(rigBytes, tpl).extract();
            mdl::applySpringOverrides(ext.skeleton, model.skeleton.springOverrides);
            if (!ext.skeleton.bones.empty()) return ext.skeleton;
        }
    } catch (const std::exception&) { /* no rig */ }
    return model.skeleton;
}

/// Pose views over @p skel's bones (they point into it: rebuild after it moves).
std::vector<castlemist::granny::PoseBone> poseBonesOf(const mdl::Skeleton& skel) {
    std::vector<castlemist::granny::PoseBone> out(skel.bones.size());
    for (size_t i = 0; i < skel.bones.size(); ++i) {
        const mdl::Bone& b = skel.bones[i];
        out[i] = {b.name.c_str(), b.parent, b.localPos, b.localQuat, b.scaleShear, b.invWorld};
    }
    return out;
}

castlemist::extract::BillboardRig billboardsOf(const mdl::Skeleton& skel) {
    std::vector<uint8_t> kinds;
    std::vector<int> parents;
    for (const mdl::Bone& b : skel.bones) {
        kinds.push_back(castlemist::extract::billboard_kind(b.flags));
        parents.push_back(b.parent);
    }
    return {kinds, parents};
}

castlemist::extract::SpringRig springsOf(const mdl::Skeleton& skel) {
    return castlemist::extract::SpringRig::of(skel.bones, [](const auto& name) { return mdl::tokenizeBoneName(name); });
}

/// The body's springs with what the pieces it wears say about them.
void dressSprings() {
    const bool any = std::any_of(g.parts.begin(), g.parts.end(), [](const Part& p) { return !p.springOverrides.empty(); });
    if (!any && g.bodySprings.size() != g.skel.bones.size()) return;
    if (g.bodySprings.size() != g.skel.bones.size()) {
        g.bodySprings.clear();
        for (const mdl::Bone& b : g.skel.bones) g.bodySprings.push_back(b.spring);
    }
    for (size_t i = 0; i < g.skel.bones.size(); ++i) g.skel.bones[i].spring = g.bodySprings[i];
    for (const Part& p : g.parts) mdl::applySpringOverrides(g.skel, p.springOverrides);
    if (!any) g.bodySprings.clear();
    g.springs = springsOf(g.skel);
    g.springState.clear();
}

/// What a cape on the body swings by itself: the bones the body has are the body's to swing.
/// Returns the body's bone it hangs on, or -1 when nothing of it swings.
int keepOwnSprings(mdl::Skeleton& item, const mdl::Skeleton& body, const std::unordered_map<uint64_t, int>& onBody) {
    std::unordered_set<std::string> has;
    for (const mdl::Bone& b : body.bones) has.insert(b.name);
    int on = -1;
    for (mdl::Bone& b : item.bones) {
        if (!b.spring) continue;
        if (has.count(b.name)) {
            b.spring = nullptr;
            continue;
        }
        if (on >= 0 || b.parent < 0 || (size_t)b.parent >= item.bones.size()) continue;
        if (const auto it = onBody.find(mdl::tokenizeBoneName(item.bones[(size_t)b.parent].name)); it != onBody.end()) on = it->second;
    }
    return on;
}

/// Reads the MODL with fileId @p fileId. False + @p error when it is not one.
bool readModl(Gw2Dat& dat, const nlohmann::json& tpl, uint32_t fileId, mdl::Model& model,
              std::vector<mdl::GeosetRaw>& geosets, std::string& error) {
    const uint32_t base = fileId ? get_by_base_id(dat, fileId) : 0;
    if (!base || base - 1 >= dat.mft_data_list.size()) {
        error = "file " + std::to_string(fileId) + " is not in this archive";
        return false;
    }
    try {
        std::vector<uint8_t> bytes = decomp(dat, base - 1);
        if (bytes.size() < 12 || std::memcmp(bytes.data() + 8, "MODL", 4) != 0) {
            error = "file " + std::to_string(fileId) + " is not a model";
            return false;
        }
        mdl::Extractor ex(bytes, tpl);
        model = ex.extract();
        geosets = ex.extractGeosetsRaw();
    } catch (const std::exception& e) {
        error = "model " + std::to_string(fileId) + " failed to load: " + e.what();
        return false;
    }
    return true;
}

/// Gives back the uniform names and the file textures no draw uses any more. Without it a session of
/// trying on some 420 items filled bgfx's 512 uniforms, and every further item was refused.
void releaseUnused() {
    std::set<std::string> names;
    std::set<uint16_t> textures;
    const auto uses = [&](const std::vector<Draw>& draws) {
        for (const Draw& d : draws) {
            for (const auto* us : {&d.vsU, &d.psU})
                for (const BgfxBlobUniform& u : *us) names.insert(u.name);
            for (const auto& [slot, h] : d.textures) textures.insert(h.idx);
        }
    };
    uses(g.draws);
    if (g.riders) uses(g.riders->draws);
    if (g.worn)
        for (const auto& [file, m] : g.worn->models) uses(m->draws);
    BgfxUniforms dev;
    g.uniforms.release_unused(dev, names);
    const uint32_t atlases = atlasKey((int)g.parts.size(), false);   // the stand-ins go with their part
    std::erase_if(g.texByFileId, [&](const auto& kv) {
        if (kv.first >= atlases || textures.count(kv.second.idx) || kv.second.idx == g.texWhite.idx) return false;
        if (bgfx::isValid(kv.second)) bgfx::destroy(kv.second);
        g.cubeTextures.erase(kv.second.idx);   // its number goes to the next texture made
        g.whiteTextures.erase(kv.second.idx);
        g.flatChannels.erase(kv.second.idx);
        return true;
    });
}

/// Frees part @p index's draws and atlas stand-ins and takes it out of the list; the
/// parts after it move down one (their draws and atlas keys with them).
void removePart(size_t index) {
    if (index == 0 || index >= g.parts.size()) return;
    std::vector<Draw> kept;
    kept.reserve(g.draws.size());
    for (Draw& d : g.draws) {
        if (d.part == (int)index) {
            if (bgfx::isValid(d.vb)) bgfx::destroy(d.vb);
            if (bgfx::isValid(d.ib)) bgfx::destroy(d.ib);
            if (bgfx::isValid(d.ibSplit)) bgfx::destroy(d.ibSplit);
            if (bgfx::isValid(d.program)) bgfx::destroy(d.program);
            continue;
        }
        if (d.part > (int)index) --d.part;
        kept.push_back(std::move(d));
    }
    g.draws = std::move(kept);
    for (bool diffuse : {true, false}) {
        auto it = g.texByFileId.find(atlasKey((int)index, diffuse));
        if (it != g.texByFileId.end()) {
            if (bgfx::isValid(it->second) && it->second.idx != g.texWhite.idx) bgfx::destroy(it->second);
            g.texByFileId.erase(it);
        }
        for (size_t later = index + 1; later < g.parts.size(); ++later) {
            auto lt = g.texByFileId.find(atlasKey((int)later, diffuse));
            if (lt == g.texByFileId.end()) continue;
            const bgfx::TextureHandle h = lt->second;
            g.texByFileId.erase(lt);
            g.texByFileId[atlasKey((int)later - 1, diffuse)] = h;
        }
    }
    g.skinnedDraws -= g.parts[index].skinned;
    g.rigidDraws -= g.parts[index].rigid;
    g.parts.erase(g.parts.begin() + (std::ptrdiff_t)index);
    releaseUnused();
    rebuildDrawOrder();
}

int partIndexOf(int slot) {
    for (size_t i = 1; i < g.parts.size(); ++i)
        if (g.parts[i].slot == slot) return (int)i;
    return -1;
}

/// One of the archive's textures as makeTexture() takes it, read and decoded without touching
/// the view, so several threads can do it at once.
struct FileTexture {
    size_t row = 0;
    bool found = false;
    std::string error;                          ///< what stopped the read, "" for nothing
    std::vector<uint8_t> bytes;                 ///< a DDS file only
    std::optional<castlemist::dds::DdsTexture2D> dds;   ///< an uncompressed 2D one; its levels are below
    int width = 0, height = 0;                  ///< 0: no RGBA8 levels
    std::vector<std::vector<uint8_t>> levels;   ///< RGBA8, down to 1x1
    bool white = false;                         ///< solid_white_mask (ATEX only)
    std::array<std::optional<float>, 4> flat;   ///< flat_channels (ATEX only)
    std::string format;                         ///< ATEX only
    size_t storedMips = 0;
    bool isDds() const { return !bytes.empty(); }
};

FileTexture readTexture(Gw2Dat& dat, uint32_t fileId) {
    FileTexture out;
    try {
        out.row = texture_entry(dat, fileId, /*full=*/true);
        out.found = out.row < dat.mft_data_list.size();
        if (!out.found) return out;
        std::vector<uint8_t> bytes = decomp(dat, (uint32_t)out.row);
        // The levels under the top one: the file's own, then box halves past where its chain
        // stops, down to 1x1.
        auto fill = [&](auto&& stored) {
            int pw = out.width, ph = out.height;
            for (uint8_t lvl = 1; pw > 1 || ph > 1; ++lvl) {
                const int nw = pw > 1 ? pw >> 1 : 1, nh = ph > 1 ? ph >> 1 : 1;
                std::vector<uint8_t> cur = stored(lvl, nw, nh);
                if (cur.empty()) cur = boxHalve(out.levels.back(), pw, ph);
                out.levels.push_back(std::move(cur));
                pw = nw;
                ph = nh;
            }
        };
        // A plain DDS in the archive -- the material cubemaps (Twilight's
        // 221582/221585 are DXT1 cubes) ship this way, not as ATEX.
        //
        // An uncompressed 32-bit 2D one is copied to RGBA8 here, its stored
        // mips first: bimg takes an X8R8G8B8 / X8B8G8R8 file (DDPF_RGB without
        // DDPF_ALPHAPIXELS) as BGRA8, so its padding byte would reach the shader
        // as alpha. dds::parse_texture_2d decides opacity from the flags, as the
        // format says (upstream castlemist 3f7674e). Aurene's Fang's 1200316
        // (meshes 1 and 3) is such a file, but its padding bytes are all 255 in
        // the 2026-12 archive: its frame is the same either way.
        if (bytes.size() >= 4 && std::memcmp(bytes.data(), "DDS ", 4) == 0) {
            out.bytes = std::move(bytes);
            out.dds = castlemist::dds::parse_texture_2d(out.bytes.data(), out.bytes.size());
            if (!out.dds || out.dds->block_compressed) {
                out.dds.reset();   // bimg reads the file
                return out;
            }
            out.width = (int)out.dds->info.width;
            out.height = (int)out.dds->info.height;
            auto stored = [&](uint8_t lvl, int, int) {
                return castlemist::dds::rgba8_mip(out.bytes.data(), out.bytes.size(), *out.dds, lvl);
            };
            out.levels.push_back(stored(0, 0, 0));   // level 0 is always stored
            fill(stored);
            return out;
        }
        if (bytes.size() >= 4 && bytes[0] == 0x43) bytes[0] = 0x41;
        const castlemist::atex::Texture t = castlemist::atex::parse(bytes.data(), bytes.size());
        castlemist::atex::Image im = castlemist::atex::decode(t, 0);
        out.format = t.fmt_name;
        out.storedMips = t.mips.size();
        if (im.width <= 0 || im.height <= 0) return out;
        out.width = im.width;
        out.height = im.height;
        out.white = castlemist::render::solid_white_mask(im.rgba, im.width, im.height);
        out.flat = castlemist::render::flat_channels(im.rgba);
        out.levels.push_back(std::move(im.rgba));
        fill([&](uint8_t lvl, int w, int h) {
            // Prefer the file's own mip -- that is what the client
            // samples -- and only synthesise past where it stops.
            std::vector<uint8_t> own;
            if (lvl < t.mips.size()) {
                castlemist::atex::Image mi = castlemist::atex::decode(t, lvl);
                if (mi.width == w && mi.height == h) own = std::move(mi.rgba);
            }
            return own;
        });
    } catch (const std::exception& e) {
        out.error = e.what();
        if (out.error.empty()) out.error = "read failed";
    }
    return out;
}

/// An empty RGBA8 texture for @p t 's levels.
bgfx::TextureHandle createLevels(const FileTexture& t) {
    // WITH a mip chain, and anisotropic. A lone level 0 leaves
    // bgfx nothing to minify into: distant surfaces crawl, and a
    // grazing-angle surface -- most of a creature's body -- covers
    // a long footprint with one level and smears.
    return bgfx::createTexture2D((uint16_t)t.width, (uint16_t)t.height, true, 1, bgfx::TextureFormat::RGBA8,
                                 BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC |
                                     (t.dds && t.dds->srgb ? BGFX_TEXTURE_SRGB : 0));
}

/// The bgfx texture of what readTexture() read, or the white stand-in. @p made: it has its
/// levels already (upload_decoded).
bgfx::TextureHandle makeTexture(uint32_t fileId, const FileTexture& t, bgfx::TextureHandle made = BGFX_INVALID_HANDLE) {
    bgfx::TextureHandle h = BGFX_INVALID_HANDLE;
    if (t.isDds() && !t.dds && t.error.empty()) {
        bgfx::TextureInfo info{};
        h = bgfx::createTexture(bgfx::copy(t.bytes.data(), (uint32_t)t.bytes.size()),
                                BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC, 0, &info);
        if (bgfx::isValid(h) && info.cubeMap) g.cubeTextures.insert(h.idx);
        GW2BGFX_TRACE("  texture file %u row %zu DDS via bimg %ux%u%s mips %u format %d%s\n", fileId, t.row,
                      (unsigned)info.width, (unsigned)info.height, info.cubeMap ? " cube" : "",
                      (unsigned)info.numMips, (int)info.format,
                      bgfx::isValid(h) ? "" : " -- upload failed, white stand-in");
        return bgfx::isValid(h) ? h : g.texWhite;
    }
    if (bgfx::isValid(made) || !t.levels.empty()) {
        h = bgfx::isValid(made) ? made : createLevels(t);
        if (bgfx::isValid(h)) {
            if (!t.dds) {
                if (t.white) g.whiteTextures.insert(h.idx);
                g.flatChannels[h.idx] = t.flat;
            }
            if (!bgfx::isValid(made)) uploadLevels(h, t.width, t.height, t.levels);
        }
    }
    if (!t.error.empty()) {
        // Falls through to the stand-in.
        GW2BGFX_TRACE("  texture file %u row %zu failed: %s\n", fileId, t.row, t.error.c_str());
    } else if (!t.found) {
        GW2BGFX_TRACE("  texture file %u has no archive entry\n", fileId);
    } else if (t.dds) {
        if (g.trace) {
            // The fourth byte as stored in the top level: what bimg handed the
            // shader as alpha before, and what force_opaque now replaces.
            const castlemist::dds::DdsMip& m0 = t.dds->mips.front();
            int lo = 255, hi = 0;
            for (uint32_t y = 0; y < m0.height; ++y)
                for (uint32_t x = 0; x < m0.width; ++x) {
                    const int a = t.bytes[m0.offset + y * m0.row_pitch + x * 4 + 3];
                    lo = std::min(lo, a);
                    hi = std::max(hi, a);
                }
            traceWrite("  texture file %u row %zu DDS %ux%u stored mips %zu pixel flags 0x%X alpha mask 0x%X"
                       " fourth byte %d..%d -> RGBA8%s%s%s\n",
                       fileId, t.row, t.dds->info.width, t.dds->info.height, t.dds->mips.size(), t.dds->pixel_flags,
                       t.dds->alpha_mask, lo, hi, t.dds->force_opaque ? ", opaque (X8)" : ", stored alpha",
                       t.dds->srgb ? ", sRGB" : "", bgfx::isValid(h) ? "" : " -- upload failed, white stand-in");
        }
        return bgfx::isValid(h) ? h : g.texWhite;
    } else {
        GW2BGFX_TRACE("  texture file %u row %zu ATEX %s %dx%d stored mips %zu -> RGBA8\n", fileId, t.row,
                      t.format.c_str(), t.width, t.height, t.storedMips);
    }
    if (bgfx::isValid(h)) return h;
    GW2BGFX_TRACE("  texture file %u uses the white stand-in\n", fileId);
    return g.texWhite;
}

/// The materials the geosets name, each once.
std::vector<const mdl::Material*> usedMaterials(const mdl::Model& model, const std::vector<mdl::GeosetRaw>& geosets) {
    std::vector<const mdl::Material*> used;
    for (const mdl::GeosetRaw& gs : geosets)
        for (const auto& m : model.materials)
            if (m.index == gs.materialIndex) {
                if (std::find(used.begin(), used.end(), &m) == used.end()) used.push_back(&m);
                break;
            }
    return used;
}
} // namespace

/// A model's textures by file id.
struct DecodedTextures {
    struct File {
        FileTexture texture;
        bgfx::TextureHandle handle = BGFX_INVALID_HANDLE;   ///< upload_decoded(); the levels are then empty
    };
    std::map<uint32_t, File> files;
};

namespace {
DecodedTextures* g_decoded = nullptr;   // the current set_model()'s, or null

/// A material file's shaders and passes; AmatPackage::error says why it has none.
AmatPackage readAmat(Gw2Dat& dat, const nlohmann::json& tpl, uint32_t fileId) {
    AmatPackage pkg;
    const uint32_t fnBase = fileId ? get_by_base_id(dat, fileId) : 0;
    if (fnBase && fnBase - 1 < dat.mft_data_list.size()) {
        try {
            std::vector<uint8_t> amatBytes = decomp(dat, fnBase - 1);
            pkg = convertAmat(mdl::Extractor(amatBytes, tpl).extractAmatTree());
        } catch (const std::exception& e) { pkg.error = e.what(); }
    } else {
        pkg.error = "material has no shader file";
    }
    return pkg;
}

/// Builds the draws of one loaded MODL and appends them to g.draws as part
/// @p partIndex (g.parts[partIndex] must exist): its textures, its materials' AMAT
/// passes, and its geosets' bindings resolved against @p rig. The LOD default is
/// chosen among this part's draws, and the draw order is rebuilt over all of them.
/// On failure (no drawable geoset, or out of uniform handles) @p error says why,
/// and whatever it appended is still in g.draws: the caller drops it.
bool appendModelDraws(Gw2Dat& dat, const nlohmann::json& tpl, const mdl::Model& model,
                      const std::vector<mdl::GeosetRaw>& geosets, int partIndex, const mdl::Skeleton& rig,
                      std::string& error) {
    Part& part = g.parts[(size_t)partIndex];
    part.geosets = (int)geosets.size();
    const size_t firstDraw = g.draws.size();
    // boneBindings token64 -> skeleton index, via the engine's own bone-name
    // tokenizer. Built once for the model and shared by every geoset.
    std::unordered_map<uint64_t, int> tokMap;
    tokMap.reserve(rig.bones.size() * 2);
    for (size_t i = 0; i < rig.bones.size(); ++i)
        tokMap[mdl::tokenizeBoneName(rig.bones[i].name)] = (int)i;
    tokMap.insert(part.onBody.begin(), part.onBody.end());
    std::unordered_map<uint64_t, int> ownMap;   // for Draw::ownSlots
    if (part.socket < 0 && (part.hasClip || part.springBone >= 0 || part.moves()))
        for (size_t i = 0; i < part.rig.bones.size(); ++i) ownMap[mdl::tokenizeBoneName(part.rig.bones[i].name)] = (int)i;

    // Textures. Which archive row to load is the same decision the D3D views
    // make (texture_entry, texture_source.cpp): GW2 ships most textures as a
    // reduced/full PAIR, and the full copy is the entry holding fileId F+1 --
    // not merely the next archive row. Pairing by row order alone once loaded
    // an unrelated double-size texture as Frostfang's decal and painted the
    // axe black and red here while the D3D views drew it correctly.
    //
    // Read and decoded on several threads first (readTexture), then made here one by one.
    const std::vector<const mdl::Material*> used = usedMaterials(model, geosets);
    std::unordered_map<uint32_t, FileTexture> texAhead;
    {
        std::vector<std::pair<uint32_t, FileTexture*>> todo;
        for (const mdl::Material* m : used)
            for (const auto& t : m->textures)
                if (t.fileId && !g.texByFileId.count(t.fileId) && !(g_decoded && g_decoded->files.count(t.fileId)))
                    if (const auto [it, fresh] = texAhead.try_emplace(t.fileId); fresh) todo.emplace_back(t.fileId, &it->second);
        castlemist::render::parallel_for(todo.size(), [&](size_t i) { *todo[i].second = readTexture(dat, todo[i].first); });
    }
    auto loadTexture = [&](uint32_t fileId) -> bgfx::TextureHandle {
        auto it = g.texByFileId.find(fileId);
        if (it != g.texByFileId.end()) return it->second;
        FileTexture t;   // taken out of the lists: its pixels go when this returns
        bgfx::TextureHandle made = BGFX_INVALID_HANDLE;
        if (auto given = g_decoded ? g_decoded->files.extract(fileId) : decltype(g_decoded->files)::node_type{}) {
            t = std::move(given.mapped().texture);
            made = given.mapped().handle;
        } else if (auto ahead = texAhead.extract(fileId)) {
            t = std::move(ahead.mapped());
        } else {
            t = readTexture(dat, fileId);
        }
        const bgfx::TextureHandle h = makeTexture(fileId, t, made);
        g.texByFileId[fileId] = h;
        return h;
    };

    // Every place for a guild's emblem reads the one texture.
    auto emblemTexture = [&]() -> bgfx::TextureHandle {
        const auto [it, fresh] = g.texByFileId.try_emplace(kEmblemKey, bgfx::TextureHandle BGFX_INVALID_HANDLE);
        if (fresh) {
            it->second = bgfx::createTexture2D(kEmblemSide, kEmblemSide, true, 1, bgfx::TextureFormat::RGBA8,
                                               BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC);
            if (bgfx::isValid(it->second)) uploadWithMips(it->second, emblemOrClear());
        }
        return bgfx::isValid(it->second) ? it->second : g.texClear;
    };

    // A `diffuse` / `normal` slot naming fileId 0 is the character armor atlas
    // the game composites at runtime: the set_atlas_textures() stand-in, when
    // there is one. Cached in texByFileId under keys no real fileId uses, so a
    // model swap frees it with the rest.
    auto atlasTexture = [&](const mdl::MatTexture& t) -> bgfx::TextureHandle {
        if (mdl::is_empty_glow_mask(t)) {
            const auto [it, fresh] = g.texByFileId.try_emplace(kGlowMaskKey, bgfx::TextureHandle BGFX_INVALID_HANDLE);
            if (fresh) {
                const ModelTextureCPU mask = glowMaskOrBlack();
                it->second = bgfx::createTexture2D((uint16_t)mask.width, (uint16_t)mask.height, true, 1, bgfx::TextureFormat::RGBA8);
                if (bgfx::isValid(it->second)) uploadWithMips(it->second, mask);
            }
            return it->second;
        }
        const uint64_t token = t.token;
        const std::string role = castlemist::model::detokenizeName64(token);
        const bool diffuse = role == "diffuse";
        if (!diffuse && role != "normal") return BGFX_INVALID_HANDLE;
        const std::optional<ModelTextureCPU>& src =
            partIndex == 0 ? (diffuse ? g.atlasDiffuse : g.atlasNormal) : (diffuse ? part.atlasDiffuse : part.atlasNormal);
        if (!src || src->width <= 0 || src->height <= 0) return BGFX_INVALID_HANDLE;
        const uint32_t key = atlasKey(partIndex, diffuse);
        auto it = g.texByFileId.find(key);
        if (it != g.texByFileId.end()) return it->second;
        bgfx::TextureHandle h = bgfx::createTexture2D((uint16_t)src->width, (uint16_t)src->height, true, 1,
                                                      bgfx::TextureFormat::RGBA8,
                                                      BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC);
        if (bgfx::isValid(h) && !(partIndex != 0 && part.atlasLater)) uploadWithMips(h, *src);
        GW2BGFX_TRACE("  texture %s = composite atlas stand-in %dx%d (fileId %u)%s\n", role.c_str(), src->width,
                      src->height, src->fileId, bgfx::isValid(h) ? "" : " -- upload failed");
        g.texByFileId[key] = h;
        return h;
    };

    // Opaque render mode -- a render-mode token, not a material id, and the one
    // the paper-doll writes when not fading.
    const uint64_t opaqueToken = 0x914C6A8A883B1EEull;
    const int maxQuality = 4;

    // The materials' AMAT files, each read once: many materials of one model share a file.
    std::map<uint32_t, AmatPackage> amatByFile;
    {
        std::vector<std::pair<uint32_t, AmatPackage*>> todo;
        for (const mdl::Material* m : used)
            if (const auto [it, fresh] = amatByFile.try_emplace(m->materialFile); fresh)
                todo.emplace_back(m->materialFile, &it->second);
        castlemist::render::parallel_for(todo.size(), [&](size_t i) { *todo[i].second = readAmat(dat, tpl, todo[i].first); });
    }
    // part.skipped / part.brokenPasses: geosets not drawn, and passes selected but not
    // built (a shader or program bgfx would not make, or no vertex/index buffer handle
    // left). The load still draws the rest, and says so.
    using castlemist::render::TimeUse;
    std::map<std::pair<const AmatShaderBinary*, const AmatShaderBinary*>, std::shared_ptr<const TimeUse>> timeUses;
    // Uniform handles this load may use, and whether it has flushed a frame to get back
    // the ones the previous model freed (reserveUniform).
    const uint32_t uniformLimit = uniformBudget();
    bool uniformsDrained = false;

    for (size_t gi = 0; gi < geosets.size(); ++gi) {
        const mdl::GeosetRaw& gs = geosets[gi];
        auto skip = [&](const char* why) {
            ++part.skipped;
            GW2BGFX_TRACE(" mesh %zu material %u skipped: %s\n", gi, gs.materialIndex, why);
        };
        if (gs.vertexBytes.empty() || gs.indices.empty()) { skip("empty geometry"); continue; }

        bgfx::VertexLayout layout = grFvfBuildVertexLayout(gs.fvf);
        if (!grFvfStrideMatches(gs.fvf, layout)) { skip("vertex stride mismatch"); continue; }

        const mdl::Material* mat = nullptr;
        for (const auto& m : model.materials)
            if (m.index == gs.materialIndex) { mat = &m; break; }
        if (!mat) { skip("material missing"); continue; }

        const AmatPackage& pkg = amatByFile.at(mat->materialFile);
        if (!pkg.ok()) { skip(pkg.error.c_str()); continue; }

        const int tech = amatSelectTechnique(pkg, maxQuality);
        const auto infused = part.infused.find(gs.materialIndex);   // an infusion's colour is an effect of its own
        const uint64_t effectToken = infused == part.infused.end() ? opaqueToken : infused->second;
        GW2BGFX_TRACE(" mesh %zu material %u AMAT file %u technique %d requested token 0x%llX fvf 0x%X\n", gi,
                      gs.materialIndex, (unsigned)mat->materialFile, tech, (unsigned long long)effectToken,
                      (unsigned)gs.fvf);

        // Skinning needs BOTH halves of the vertex feed: `GR_FVF_WEIGHTS` (4 x
        // uint8 normalized) and `GR_FVF_GROUP` (4 x uint8 RAW slot indices).
        // Testing `!= 0` on the pair treated a weights-only geoset as skinned
        // and bound the game's skinned vertex shader to a buffer with no bone
        // indices at all. That combination is not hypothetical: `GrFvf.cpp`
        // DROPS `GR_FVF_GROUP` when a geoset has more than 255 bone bindings,
        // leaving exactly weights-without-indices.
        const bool hasSkinFeed = (gs.fvf & GR_FVF_WEIGHTS) && (gs.fvf & GR_FVF_GROUP);

        // Resolve this geoset's binding slots to rig bones. Done for EVERY
        // geoset, not just the ones with a vertex skin feed: a geoset's bindings
        // are what attach it to the rig, and a geoset without weights still has
        // them (see Draw::rigidBone). Resolving only the skinned ones is what
        // left rigid pieces frozen at bind pose.
        //
        // A slot count past the palette's 255 entries cannot be addressed by a
        // uint8 index, which is the same limit the engine enforces by dropping
        // GROUP -- that cap belongs to the vertex-indexed path only, so it is
        // applied below rather than here.
        std::vector<int> boneSlots, ownSlots;
        if (!rig.bones.empty() && !gs.boneBindings.empty()) {
            boneSlots.assign(gs.boneBindings.size(), -1);
            if (!ownMap.empty()) ownSlots.assign(gs.boneBindings.size(), -1);
            for (size_t k = 0; k < gs.boneBindings.size(); ++k) {
                const uint64_t token = mdl::bindingToken(gs, k, geosets);
                auto it = tokMap.find(token);
                if (it != tokMap.end()) boneSlots[k] = it->second;
                if (auto own = ownMap.find(token); own != ownMap.end()) ownSlots[k] = own->second;
            }
        }
        // An unresolvable rig means the palette would be all identity, so ask
        // for a rigid variant instead (2 for a packed frame, else 0) and let the geometry draw in bind pose
        // rather than binding a skinned shader to a palette that says nothing.
        const bool skinned = hasSkinFeed && !boneSlots.empty() && boneSlots.size() <= 255;

        // Rigid attach: no per-vertex feed, so there is no palette to index --
        // the geoset hangs off ONE bone and the client hands it that bone's
        // matrix as the surface transform. Take the first binding that resolved,
        // which on real geosets is the only one (probe: `skin` column = rigid,
        // `binds` = 1). Same rule model_preview.cpp applies for the D3D view, so
        // both surfaces agree on which pieces follow the rig.
        int rigidBone = -1;
        if (!skinned)
            for (size_t k = 0; k < boneSlots.size(); ++k)
                if (boneSlots[k] >= 0) {
                    rigidBone = boneSlots[k];
                    if (!ownSlots.empty()) ownSlots = {ownSlots[k]};
                    break;
                }
        // The skinned feed is the one the draw loop reaches via bits 0x2|0x4
        // (weights + indices) -- variant 1, the ONLY variant whose vertex shader
        // declares `grbones`. A rigid mesh opts out of it (surface flag 2) and gets
        // variant 2 when its tangent frame is packed (0x80), whose shader unpacks the
        // bytes; variant 0 reads them as they are and lights the mesh wrongly.
        // See GrVsVariant.
        const uint32_t variant = vsVariantFromMeshFlags(gs.fvf, skinned ? 0u : 2u, false);

        // The index order of the two-sided draw, the same for every pass of the geoset: made by
        // the first pass that culls.
        std::vector<uint16_t> splitIndices;
        uint32_t pairedIndexCount = 0;

        // One draw per pass the client draws, in pass order -- not pass 0 alone.
        // A material may paint nothing in pass 0: AMAT 543769 (Holographic Dawn's
        // blade) keeps only depth/StencilId effects there (write mask A, then 0
        // under its material flags) and its glow is pass 1. Pass 0 still lays
        // the depth the later pass tests against, so both are drawn; a pass the
        // material opts out of fails selection and is skipped.
        bool drew = false;
        for (const auto& [passIdx, sel] : amatSelectPasses(pkg, tech, effectToken, variant)) {
            const AmatShaderBinary& vsBin = pkg.shaders[sel.vertexShaderIndex].dx11Shader;
            const AmatShaderBinary& psBin = pkg.shaders[sel.pixelShaderIndex].dx11Shader;
            GW2BGFX_TRACE("  pass %u effect token 0x%llX%s VS %u PS %u variant %u pass flags 0x%X render state 0x%016llX\n",
                          passIdx, (unsigned long long)sel.effect->token,
                          sel.matchedMaterialToken ? "" : " (fallback)", sel.vertexShaderIndex,
                          sel.pixelShaderIndex, sel.variant, sel.effect->shaderPassFlags,
                          (unsigned long long)sel.effect->renderState);

            // Every uniform the pair declares gets its host handle first (reserveUniform):
            // a load that runs out stops here, before bgfx parses a shader into an invalid one.
            Draw d;
            d.packedFrame = (gs.fvf & GR_FVF_TANGENT_FRAME) && sel.variant != kVsPlain;
            d.vsU = parseBgfxBlobUniforms(vsBin.data);
            d.psU = parseBgfxBlobUniforms(psBin.data);
            for (const auto* us : {&d.vsU, &d.psU})
                for (const auto& u : *us) {
                    std::string why;
                    if (reserveUniform(u, uniformLimit, uniformsDrained, why)) continue;
                    error = "Game 1:1 cannot load this model: " + why + ", at geoset " + std::to_string(gi) +
                            " pass " + std::to_string(passIdx);
                    std::fprintf(stderr, "[gw2bgfx] %s\n", error.c_str());
                    return false;
                }

            bgfx::ShaderHandle vsh = bgfx::createShader(bgfx::copy(vsBin.data.data(), (uint32_t)vsBin.data.size()));
            bgfx::ShaderHandle fsh = bgfx::createShader(bgfx::copy(psBin.data.data(), (uint32_t)psBin.data.size()));
            // The program keeps references of its own; the load's are dropped either way.
            // Not createProgram(.., true): that gives the shaders up on some failures
            // (no program handle left) and not on others (a pair that does not link).
            if (bgfx::isValid(vsh) && bgfx::isValid(fsh)) d.program = bgfx::createProgram(vsh, fsh, false);
            if (bgfx::isValid(vsh)) bgfx::destroy(vsh);
            if (bgfx::isValid(fsh)) bgfx::destroy(fsh);
            if (!bgfx::isValid(d.program)) {
                GW2BGFX_TRACE("  pass %u not built: shader or program creation failed\n", passIdx);
                ++part.brokenPasses;
                continue;
            }

            // Which registers the pixel shader declares as cubes -- read from its
            // DXBC, since GW2's blobs leave the uniform texInfo at 0.
            const auto psDims = dxbcResourceDimensions(psBin.data);
            // Nothing masks this material's back light (detail/backlight_hold.h).
            bool unmaskedBacklight = false;
            for (const auto& s : psBin.samplers) {
                bgfx::TextureHandle h = BGFX_INVALID_HANDLE;
                // What feeds the slot, for the trace: the material's file, or which engine stand-in.
                const char* source = "white 2D stand-in";
                uint32_t fileId = 0;
                if (s.textureIndex < mat->textures.size()) {
                    const auto& mt = mat->textures[s.textureIndex];
                    fileId = mt.fileId;
                    source = "material";
                    if (part.given) h = part.given(gs.materialIndex, s.textureIndex);
                    if (!bgfx::isValid(h) && mt.fileId == 0) {
                        h = atlasTexture(mt);
                        if (bgfx::isValid(h)) source = "composite atlas";
                        else {
                            const std::string role = castlemist::model::detokenizeName64(mt.token);
                            if (role == "diffuse") h = g.texBareColour, source = "bare coat";
                            else if (role == "normal") h = g.texBareNormal, source = "bare coat normal";
                            else if (role.starts_with("emblem")) h = emblemTexture(), source = "guild emblem", part.emblem = true;   // clear without one, as the client has it
                        }
                    }
                    if (!bgfx::isValid(h)) {
                        h = loadTexture(mt.fileId);
                        if (mt.fileId != 0 && h.idx == g.texWhite.idx) ++part.missingTextures;
                    }
                }
                else if (s.textureIndex == kRoleSceneDepth) h = g.texFarDepth, source = "scene depth (role 35)";   // or a stipple
                else if (s.textureIndex == kRoleSceneColour) h = g.texLightBuf, source = "scene copy (role 36)";
                else if (s.textureSlot == 13)              h = g.texCube, source = "grey cube stand-in";
                else if (s.textureSlot == 14 && infused != part.infused.end())
                    h = g.texLightNoSpec, source = "light buffer stand-in, no highlight";
                else if (s.textureSlot == 14)              h = g.texLightBuf, source = "light buffer stand-in"; // gSs14: see texLightBuf's own doc comment
                else                                       h = g.texWhite;
                // Match the view to what the shader declares at this register: a
                // TextureCube slot only ever gets a cube (the stand-in grey cube
                // when the material's own failed to load), a 2D slot never gets
                // one. A 2D view on a cube slot is an error the debug layer stops on.
                auto dim = psDims.find(s.textureSlot);
                // An undeclared register (scan found nothing) keeps whatever it had.
                const bool slotIsCube = dim != psDims.end() && dim->second == kDxbcTextureCube;
                const bool slotIsFlat = dim != psDims.end() && dim->second != kDxbcTextureCube;
                const bool texIsCube = h.idx == g.texCube.idx || g.cubeTextures.count(h.idx) != 0;
                if (slotIsCube && !texIsCube) h = g.texCube, source = "grey cube stand-in (cube slot)";
                else if (slotIsFlat && texIsCube) h = g.texWhite, source = "white 2D stand-in (2D slot)";
                if (s.textureIndex == kRoleTwoEyes) d.eyeSlot = s.textureSlot;
                if (s.textureIndex == kRoleSceneColour && h.idx == g.texLightBuf.idx) d.sceneSlot = s.textureSlot;
                const bool stand = h.idx == g.texWhite.idx || h.idx == g.texCube.idx ||
                                   h.idx == g.texLightBuf.idx || h.idx == g.texLightNoSpec.idx ||
                                   h.idx == g.texFarDepth.idx || h.idx == g.texBareColour.idx ||
                                   h.idx == g.texBareNormal.idx || h.idx == g.texClear.idx;
                const uint32_t amatFlags =
                    s.stateIndex < pkg.samplerStates.size() ? pkg.samplerStates[s.stateIndex] : 0;
                // The client hands the file's flags to bgfx::setTexture as they are.
                const uint32_t wrap = amatFlags & (BGFX_SAMPLER_U_MASK | BGFX_SAMPLER_V_MASK);
                if (!stand && wrap && s.textureSlot < d.samplerFlags.size())
                    d.samplerFlags[s.textureSlot] = wrap | BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC;
                if (h.idx == g.texFarDepth.idx && castlemist::extract::reads_scene_depth(d.psU)) d.depthSlot = s.textureSlot;
                if (g.trace) {
                    // Every texture made from a file samples anisotropic (the bgfx creation
                    // flags); the 1x1 engine stand-ins keep bgfx's default, 0.
                    traceWrite("  PS slot %u texture index %u %s%s file %u%s sampler 0x%X AMAT sampler state %u = 0x%X\n",
                               (unsigned)s.textureSlot, (unsigned)s.textureIndex, source,
                               std::strcmp(source, "material") == 0 && h.idx == g.texWhite.idx ? " (failed: white)" : "",
                               fileId, g.cubeTextures.count(h.idx) ? " cube" : "",
                               stand ? 0u : (unsigned)(wrap | BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC),
                               (unsigned)s.stateIndex, amatFlags);
                }
                if (castlemist::render::backlight_mask_slot(s.textureSlot) && s.textureIndex + 1 == mat->textures.size() &&
                    (h.idx == g.texWhite.idx || g.whiteTextures.count(h.idx)))
                    unmaskedBacklight = std::any_of(d.psU.begin(), d.psU.end(),
                                                    [](const BgfxBlobUniform& u) { return u.name == "BacklightColor"; });
                d.textures.emplace_back((uint8_t)s.textureSlot, h);
            }

            // MODL material constants bind by NAME: the token32 decodes straight to
            // the uniform's name (base-23, not a hash). Keyed by the shader's own
            // spelling, matched through canonicalTokenName23 -- a `q` in a uniform
            // name decodes as `v` (`stafreq` <- MODL `stafrev`).
            for (const auto& cst : mat->constants) {
                const std::string name = tokenDecode32(cst.name);
                if (name.empty()) continue;
                const Vec4 v{{cst.value[0], cst.value[1], cst.value[2], cst.value[3]}};
                d.matConsts[name] = v;
                for (const auto* us : {&d.vsU, &d.psU})
                    for (const auto& u : *us)
                        if (mdl::canonicalTokenName23(u.name) == name) d.matConsts[u.name] = v;
            }
            if (partIndex == 0 && std::any_of(d.vsU.begin(), d.vsU.end(), [](const BgfxBlobUniform& u) { return u.name == "VegPara"; })) {
                d.sway = Vec4{};   // grass leans without values of its own
                for (const auto& cst : mat->constants)
                    if (tokenDecode32(cst.name) == castlemist::extract::constant_of_uniform("VegPara"))
                        d.sway = Vec4{{cst.value[0], cst.value[1], cst.value[2], cst.value[3]}};
            }
            if (unmaskedBacklight)
                if (const auto it = d.matConsts.find("blint"); it != d.matConsts.end())
                    it->second.v[0] = std::min(it->second.v[0], castlemist::render::kHeldBlint);

            // What the clips animate on this material, once every draw is built (bindClipMaterials).
            // Only part 0's: the clips are its model's, and the plans are keyed by its material indices.
            if (partIndex == 0)
                g.clipSources.try_emplace(gs.materialIndex, State::ClipSource{mat->materialId, castlemist::extract::uv_anim_bindings(*mat)});

            // The UV sets the material scrolls by itself, as in the Shader view (game_uv_scrolls):
            // the first moving entry of a set counts.
            for (const mdl::MatTexTransform& t : mat->texTransforms) {
                const ModelTexTransformCPU c{t.flags, t.uvIndex, t.columns, t.rows, t.count, t.fps,
                                             {t.scroll[0], t.scroll[1]}, {t.scrollFreq[0], t.scrollFreq[1]},
                                             {t.scale[0], t.scale[1]}, {t.scaleFreq[0], t.scaleFreq[1]}, t.rotate, t.rotate2};
                if (t.uvIndex >= d.scroll.size() || !castlemist::world::tex_transform_animates(c)) continue;
                auto& rate = d.scroll[t.uvIndex];
                if (rate[0] != 0 || rate[1] != 0) continue;
                rate = {t.scroll[0], t.scroll[1]};
                const std::string name = "TexTransform" + std::to_string(t.uvIndex);
                for (const auto* us : {&d.vsU, &d.psU})
                    for (const auto& u : *us) d.scrolls = d.scrolls || u.name == name + "A" || u.name == name + "B";
            }

            if (TimeUse::declares_time(vsBin.data) || TimeUse::declares_time(psBin.data)) {
                std::shared_ptr<const TimeUse>& use = timeUses[{&vsBin, &psBin}];
                if (!use) use = std::make_shared<const TimeUse>(vsBin.data, psBin.data);
                d.timeUse = use;
            }

            GrSurfaceState surf;
            surf.materialToken = effectToken;
            // NOT mat->materialFlags. That is ModelMaterialDataV*::materialFlags, a
            // file-format field; GrSurfaceState::materialFlags is the runtime word
            // *(surface->material + 28), which BgfxDraw_ComputeDepthState reads as a
            // state override mask (0x200 = force DEPTH_TEST_GREATER, 0x800 = kill
            // the RGB write mask). Feeding the file field in reads 0xA08 on every
            // material of some models: nothing is drawn at all. Zero means "no
            // overrides", which for pass 0 is LEQUAL + depth write + RGB|A.
            surf.materialFlags = 0;
            d.state = grComposeDrawState(*sel.effect, passIdx, surf).state;

            // The same composition with the engine's two-sided bit, for
            // State::forceTwoSided. Composing it rather than masking the cull field
            // out of `d.state` afterwards keeps this on the client's own path:
            // BgfxShader_SelectEffect (0x140BFDC40) guards the cull OR with
            // `(materialFlags & 0x4000) == 0` and ORs `effect.renderState` in
            // unconditionally afterwards, so masking would also strip any cull bits
            // that came from renderState -- which the client would have kept.
            // 0x4000 touches nothing else: neither grWriteMask (0x800 / 0x400) nor
            // grComputeDepthState (0x80 / 0x100 / 0x200 / 0x1000 / 0x2000) reads it.
            GrSurfaceState surfTwoSided = surf;
            surfTwoSided.materialFlags = 0x4000u;
            d.stateTwoSided = grComposeDrawState(*sel.effect, passIdx, surfTwoSided).state;

            const bgfx::Memory* vmem = bgfx::copy(gs.vertexBytes.data(), (uint32_t)gs.vertexBytes.size());
            d.vb = bgfx::createVertexBuffer(vmem, layout);
            d.ib = bgfx::createIndexBuffer(bgfx::copy(gs.indices.data(), (uint32_t)(gs.indices.size() * 2)));
            if (!bgfx::isValid(d.vb) || !bgfx::isValid(d.ib)) {   // out of buffer handles
                if (bgfx::isValid(d.vb)) bgfx::destroy(d.vb);
                if (bgfx::isValid(d.ib)) bgfx::destroy(d.ib);
                bgfx::destroy(d.program);
                ++part.brokenPasses;
                continue;
            }

            d.skinned = skinned;
            d.rigidBone = rigidBone;
            d.ownSlots = ownSlots;   // a rigid draw's: its one bone's
            // Only the vertex-indexed path reads the slot table; a rigid draw has
            // its bone in rigidBone and must not also upload a palette.
            if (skinned) {
                d.boneSlots = boneSlots;
                // Weighted only to bones this rig lacks (a weapon's cloth in an armour slot): not counted.
                if (std::any_of(boneSlots.begin(), boneSlots.end(), [](int bone) { return bone >= 0; })) {
                    ++g.skinnedDraws;
                    ++part.skinned;
                }
            }
            else if (rigidBone >= 0) { ++g.rigidDraws; ++part.rigid; }
            d.part = partIndex;

            d.meshIndex = (uint32_t)gi;
            d.materialIndex = gs.materialIndex;
            d.fvf = gs.fvf;
            d.passIndex = passIdx;
            d.vertexBytes = gs.vertexBytes;
            d.layout = layout;
            d.meshFlags = gs.flags;
            d.indexCount = (uint32_t)gs.indices.size();
            // Reversed pairs first, so each half of the forced-two-sided draw is one
            // contiguous slice (see Draw::pairedIndexCount). Only worth sorting when
            // the material culls: without a cull bit both states are the same.
            if ((d.state & BGFX_STATE_CULL_MASK) && splitIndices.empty()) {
                const uint32_t stride = layout.getStride();
                const uint32_t vertexCount = stride ? (uint32_t)(gs.vertexBytes.size() / stride) : 0;
                const bool hasSkin = skinned && layout.has(bgfx::Attrib::Indices) && layout.has(bgfx::Attrib::Weight);
                splitIndices = gs.indices;
                pairedIndexCount = (uint32_t)castlemist::render::partitionReversedTwins(
                    splitIndices,
                    [&](uint16_t i) {
                        std::array<float, 3> p{0, 0, 0};
                        if (i < vertexCount) {
                            float v[4] = {0, 0, 0, 0};
                            bgfx::vertexUnpack(v, bgfx::Attrib::Position, layout, gs.vertexBytes.data(), i);
                            p = {v[0], v[1], v[2]};
                        }
                        return p;
                    },
                    [&](uint16_t i) {
                        // The bones this corner follows, by skeleton bone (two slots
                        // can name one bone) and 8-bit weight, zero weights dropped
                        // and sorted, so equal skinning compares equal.
                        castlemist::render::CornerInfluence w{0, 0, 0, 0};
                        if (!hasSkin || i >= vertexCount) return w;
                        float slot[4] = {0, 0, 0, 0}, wt[4] = {0, 0, 0, 0};
                        bgfx::vertexUnpack(slot, bgfx::Attrib::Indices, layout, gs.vertexBytes.data(), i);
                        bgfx::vertexUnpack(wt, bgfx::Attrib::Weight, layout, gs.vertexBytes.data(), i);
                        size_t n = 0;
                        for (int k = 0; k < 4; ++k) {
                            const uint32_t w8 = (uint32_t)std::lround(std::clamp(wt[k], 0.0f, 1.0f) * 255.0f);
                            if (w8 == 0) continue;
                            const int s = (int)slot[k];
                            const int bone = s >= 0 && (size_t)s < boneSlots.size() ? boneSlots[(size_t)s] : -1;
                            w[n++] = ((uint32_t)(bone + 1) << 8) | w8;
                        }
                        std::sort(w.begin(), w.begin() + (std::ptrdiff_t)n);
                        return w;
                    });
            }
            if (d.state & BGFX_STATE_CULL_MASK) {
                d.pairedIndexCount = pairedIndexCount;
                // Mixed paired and lone: the split order gets its own buffer. All
                // paired, or none, draws straight from `ib`.
                if (d.pairedIndexCount > 0 && d.pairedIndexCount + 3 <= d.indexCount)
                    d.ibSplit = bgfx::createIndexBuffer(bgfx::copy(splitIndices.data(), (uint32_t)(splitIndices.size() * 2)));
            }
            GW2BGFX_TRACE("  pass %u draw state 0x%016llX two-sided 0x%016llX %u indices (%u in reversed pairs)%s%s\n",
                          passIdx, (unsigned long long)d.state, (unsigned long long)d.stateTwoSided, d.indexCount,
                          d.pairedIndexCount, skinned ? " skinned" : "", rigidBone >= 0 ? " rigid" : "");
            g.draws.push_back(std::move(d));
            drew = true;
        }
        if (!drew) skip("no pass built");
    }

    if (g.draws.size() == firstDraw) {
        error = "no drawable geosets (all " + std::to_string(geosets.size()) + " skipped)";
        return false;
    }

    if (partIndex == 0) bindClipMaterials(g.draws, 0, g.clipSources, g.clipUvs, g.clipConsts, g.restClip, g.clipMats);
    for (Draw& d : g.draws) refreshTimeMoves(d);   // all parts': each looks at the others' blending

    // Which draws the model view's default level shows (extract/model_lod_view.h): the
    // full-detail ones, not the LOD stand-ins on top of them; a model of stand-ins only
    // shows its far stand-in. Chosen from the draws that built, not from the geosets:
    // a level whose geosets all failed (layout, AMAT, shader) would leave nothing on
    // screen. Every draw stays in g.draws, in order, for the bakes.
    // Per part: one model's LOD levels say nothing about another's.
    {
        std::vector<uint32_t> flags;
        flags.reserve(g.draws.size() - firstDraw);
        for (size_t i = firstDraw; i < g.draws.size(); ++i) flags.push_back(g.draws[i].meshFlags);
        const std::vector<bool> shown = castlemist::extract::lod_view_default_shown(flags);
        for (size_t i = firstDraw; i < g.draws.size(); ++i) {
            g.draws[i].hidden = !shown[i - firstDraw];
            if (g.draws[i].hidden) {
                ++part.hiddenDraws;
                GW2BGFX_TRACE(" mesh %u pass %u hidden: LOD stand-in (mesh flags 0x%X)\n", g.draws[i].meshIndex,
                              g.draws[i].passIndex, g.draws[i].meshFlags);
            }
        }
    }
    rebuildDrawOrder();
    return true;
}
} // namespace

std::shared_ptr<DecodedTextures> decode_model_textures(Gw2Dat& dat, uint32_t mft_index, const std::atomic<bool>* cancel, uint64_t materials) {
    auto out = std::make_shared<DecodedTextures>();
    std::vector<uint32_t> todo;
    try {
        const auto tpl = castlemist::tpl::get_or_auto_load();
        if (!tpl || mft_index >= dat.mft_data_list.size()) return out;
        const std::vector<uint8_t> bytes = decomp(dat, mft_index);
        mdl::Extractor ex(bytes, *tpl);
        const mdl::Model model = ex.extract(materials);
        std::set<uint32_t> seen;
        std::vector<mdl::GeosetRaw> geosets = ex.extractGeosetsRaw();
        appendCloth(model, model.skeleton, geosets);
        for (const mdl::Material* m : usedMaterials(model, geosets))
            for (const auto& t : m->textures)
                if (t.fileId && seen.insert(t.fileId).second) todo.push_back(t.fileId);
    } catch (const std::exception&) {
        return out;   // set_model says why
    }
    std::mutex mu;
    size_t held = 0;
    castlemist::exportgltf::parallel_for(todo.size(), [&](size_t i) {
        {
            std::lock_guard<std::mutex> lk(mu);
            if (held > castlemist::exportgltf::kParallelBytes) return;   // the rest at load
        }
        DecodedTextures::File file;
        file.texture = readTexture(dat, todo[i]);
        size_t size = file.texture.bytes.size();
        for (const auto& level : file.texture.levels) size += level.size();
        std::lock_guard<std::mutex> lk(mu);
        held += size;
        out->files.emplace(todo[i], std::move(file));
    }, {}, cancel);
    return out;
}

bool upload_decoded(DecodedTextures& decoded) {
    if (!usable()) return false;
    for (auto& [id, file] : decoded.files) {
        FileTexture& t = file.texture;
        if (bgfx::isValid(file.handle) || t.levels.empty()) continue;   // a DDS bimg reads: at load
        file.handle = createLevels(t);
        if (!bgfx::isValid(file.handle)) return false;   // no room: the load gives the rest the stand-in
        uploadLevels(file.handle, t.width, t.height, t.levels);
        t.levels = {};
        if (g.viewId == 0) bgfx::touch(0);   // as BgfxUniforms::flush
        bgfx::frame();
        return true;
    }
    return false;
}

void drop_decoded(DecodedTextures& decoded) {
    if (usable())   // else they go with the device
        for (auto& [id, file] : decoded.files)
            if (bgfx::isValid(file.handle)) bgfx::destroy(file.handle);
    decoded.files.clear();
}

bool set_model(Gw2Dat& dat, uint32_t mft_index, std::string& error, DecodedTextures* decoded, uint64_t materials) {
    if (!usable()) { error = "the graphics device is not there"; return false; }
    struct UseDecoded {
        explicit UseDecoded(DecodedTextures* d) { g_decoded = d; }
        ~UseDecoded() {
            if (g_decoded) drop_decoded(*g_decoded);   // what the model did not use
            g_decoded = nullptr;
        }
    } useDecoded(decoded);
    destroyDraws();
    openTrace();
    // A load that fails (any return false, or a throw) closes the trace again; only a
    // load that succeeds leaves it open for render() to finish and close.
    struct CloseTraceUnlessLoaded {
        bool loaded = false;
        ~CloseTraceUnlessLoaded() {
            if (!loaded) g.trace.reset();
        }
    } traceGuard;
    GW2BGFX_TRACE("model MFT row %u\n", mft_index);

    auto tplPtr = castlemist::tpl::get_or_auto_load();
    if (!tplPtr) {
        error = "no struct template loaded (File -> Load Struct JSON...)";
        g.status = error;
        return false;
    }
    const nlohmann::json& tpl = *tplPtr;

    if (mft_index >= dat.mft_data_list.size()) { error = "MFT index out of range"; g.status = error; return false; }

    std::vector<mdl::GeosetRaw> geosets;
    mdl::Model model;
    try {
        std::vector<uint8_t> modlBytes = decomp(dat, mft_index);
        mdl::Extractor ex(modlBytes, tpl);
        model = ex.extract(materials);
        geosets = ex.extractGeosetsRaw();
    } catch (const std::exception& e) {
        error = std::string("model load failed: ") + e.what();
        g.status = error;
        return false;
    }
    if (geosets.empty() && model.clothPieces.empty()) { error = "model has no geosets"; g.status = error; return false; }

    // ------------------------------------------------------------------
    // The rig. Inline when the MODL carries skeleton data; otherwise the SKEL
    // chunk's `fileReference` names another model's rig and we follow it, the
    // same resolution build_model_preview does. Many rigged assets have
    // NEITHER: an armour piece binds to the skeleton the character assembly
    // supplies at runtime, and the piece does not reference it. Those keep their
    // bone bindings but cannot be posed here, and draw unskinned.
    // ------------------------------------------------------------------
    mdl::Model extRig;
    const mdl::Skeleton* srcSkel = &model.skeleton;
    if (model.skeleton.bones.empty() && model.skeleton.externalRef != 0) {
        try {
            uint32_t rigBase = get_by_base_id(dat, model.skeleton.externalRef);
            if (rigBase && rigBase - 1 < dat.mft_data_list.size()) {
                std::vector<uint8_t> rigBytes = decomp(dat, rigBase - 1);
                extRig = mdl::Extractor(rigBytes, tpl).extract();
                mdl::applySpringOverrides(extRig.skeleton, model.skeleton.springOverrides);
                if (!extRig.skeleton.bones.empty()) srcSkel = &extRig.skeleton;
            }
        } catch (const std::exception&) { /* no rig: draw unskinned */ }
    }
    appendCloth(model, *srcSkel, geosets);
    g.skel = *srcSkel;
    g.poseBones.resize(g.skel.bones.size());
    for (size_t i = 0; i < g.skel.bones.size(); ++i) {
        const mdl::Bone& b = g.skel.bones[i];
        g.poseBones[i] = {b.name.c_str(), b.parent, b.localPos, b.localQuat, b.scaleShear, b.invWorld};
    }
    g.billboards = billboardsOf(g.skel);
    g.springs = springsOf(g.skel);

    // Decode the embedded clips. `ptrSize` is per clip and must be passed
    // through: a 64-bit packfile's blob reads Duration out of the Name
    // pointer's high dword otherwise (see granny_anim.hpp). Keeping only the
    // valid ones matches ModelPreview's filter, which is what keeps clip
    // indices identical between this view and castlemist::render.
    //
    // Skipped without a rig unless a clip animates material state (uvAnimData /
    // matConstAnim: 564426's tentacles and cloud). Decoding is not cheap -- a boss's
    // ANIM chunk is 1.78 MB over 10 clips, and set_model runs on the UI thread inside
    // WM_PAINT -- and a rig-less model whose clips touch no material has nothing any of
    // it could move. Plenty of rigged-looking assets land here: an armour piece keeps its
    // bone bindings but references no skeleton, because the character assembly supplies
    // one at runtime. When it decodes, it decodes every clip, so the indices still match
    // ModelPreview's.
    //
    // Before deciding, follow the model's external animation banks. A rigged
    // MODL typically carries one static zeropose and names the files holding
    // its actual locomotion in ModelFileAnimationBank.imports; skipping them is
    // why a character used to load with a rig and nothing to play. A rig-less
    // model's material tracks can live only in a bank too, so a model that names
    // any is followed whatever its rig, as ModelPreview does (model_preview.cpp
    // resolves every model's imports): only then is it known whether a clip moves
    // a material. That read is one bank file per import, without the decode.
    //
    // A bake (@p decoded) plays none: a creature can have hundreds of clips to read.
    takeClips(decoded ? Clips{} : readClips(dat, tpl, model, !g.skel.bones.empty()), geosets);

    g.parts.emplace_back();
    if (!appendModelDraws(dat, tpl, model, geosets, 0, g.skel, error)) {
        destroyDraws();
        g.status = error;
        return false;
    }
    if (!decoded) takeShapes(model, geosets);

    // Bounding sphere, for framing: every geoset but the stand-ins hidden above. A stand-in
    // can reach well past the meshes it replaces (2598334's: 1.28 times the radius), which
    // framed the model small and off centre.
    std::vector<bool> shownMesh(geosets.size(), false);
    for (const Draw& d : g.draws)
        if (!d.hidden) shownMesh[d.meshIndex] = true;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t gi = 0; gi < geosets.size(); ++gi) {
        const mdl::GeosetRaw& gs = geosets[gi];
        if (castlemist::extract::mesh_flags_lod_proxy(gs.flags) && !shownMesh[gi]) continue;
        for (int i = 0; i < 3; ++i) {
            lo[i] = std::min(lo[i], gs.minB[i]);
            hi[i] = std::max(hi[i], gs.maxB[i]);
        }
    }
    g.centreModel[0] = (lo[0] + hi[0]) * 0.5f;
    g.centreModel[1] = (lo[1] + hi[1]) * 0.5f;
    g.centreModel[2] = (lo[2] + hi[2]) * 0.5f;
    g.radius = 0.0f;
    for (int i = 0; i < 3; ++i) g.radius = std::max(g.radius, (hi[i] - lo[i]) * 0.5f);
    if (!(g.radius > 0.0f)) g.radius = 1.0f;

    // buildBase maps centreModel through the new basis. The pivot is measured
    // through `base` only -- never through the trackball -- or it would chase
    // its own result.
    buildBase();
    // A new model gets a fresh orientation; leaving the old trackball on would
    // show the next model at whatever angle the last one was left at.
    chooseStartView(hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]);
    std::memcpy(g.rot, g.startRot, sizeof g.rot);
    g.distMul = 3.0f;
    g.ownLens();
    buildWorld();

    const int skipped = g.parts[0].skipped, brokenPasses = g.parts[0].brokenPasses, hiddenDraws = g.parts[0].hiddenDraws;

    char buf[256];
    std::snprintf(buf, sizeof(buf), "%zu draws from %zu geosets%s%s%s%s", g.draws.size(), geosets.size(),
                  skipped ? (" (" + std::to_string(skipped) + " skipped)").c_str() : "",
                  brokenPasses ? (", " + std::to_string(brokenPasses) + " passes not built").c_str() : "",
                  hiddenDraws ? (", " + std::to_string(hiddenDraws) + " stand-in draws hidden").c_str() : "",
                  g.skel.bones.empty()
                      ? (g.clips.empty() ? "" : " -- clips present but no rig in this file")
                      : (" -- rig " + std::to_string(g.skel.bones.size()) + " bones, " +
                         std::to_string(g.skinnedDraws) + " skinned, " +
                         std::to_string(g.rigidDraws) + " rigid, " +
                         std::to_string(g.clips.size()) + " clips").c_str());
    g.status = buf;
    GW2BGFX_TRACE(" loaded: %s\n", buf);
    if (!g.clipFaults.empty())   // e.g. "; 1 malformed clip(s): clip 0x... (bank 77): tg0.tt3.ori.data: ..."
        g.status += "; " + std::to_string(g.clipFaults.size()) + " malformed clip(s): " + g.clipFaults.front();
    traceGuard.loaded = true;
    // bgfx makes what was asked for at the next frame, and a lost device would not survive that:
    // a bake, whose first frame comes seconds later, has it made now.
    if (decoded) bgfx::frame();
    return true;
}

// ============================================================================
// Character mode -- the Character Creation editor (castlemist/ui/char_editor.h).
// ============================================================================

struct CharacterRig {
    uint32_t fileId = 0;
    mdl::Model model;
    std::vector<mdl::GeosetRaw> geosets;
    mdl::Skeleton skel;
    Clips clips;
    castlemist::extract::RigProps props;
};

std::shared_ptr<CharacterRig> read_character_rig(Gw2Dat& dat, uint32_t rig_file_id, std::string& error) {
    const auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl) {
        error = "no struct template loaded (File -> Load Struct JSON...)";
        return nullptr;
    }
    auto rig = std::make_shared<CharacterRig>();
    rig->fileId = rig_file_id;
    if (!readModl(dat, *tpl, rig_file_id, rig->model, rig->geosets, error)) return nullptr;
    rig->skel = resolveRig(dat, *tpl, rig->model);
    if (rig->skel.bones.empty()) {
        error = "file " + std::to_string(rig_file_id) + " has no skeleton";
        return nullptr;
    }
    rig->clips = readClips(dat, *tpl, rig->model, true);
    rig->props = castlemist::extract::read_rig_props(dat, rig_file_id);
    if (!rig->props.found) rig->props = castlemist::extract::read_rig_props(dat, rig->model.skeleton.externalRef);
    return rig;
}

bool load_character_rig(Gw2Dat& dat, uint32_t rig_file_id, std::string& error) {
    if (!usable()) { error = "the graphics device is not there"; return false; }
    const std::shared_ptr<CharacterRig> rig = read_character_rig(dat, rig_file_id, error);
    if (rig) return load_character_rig(dat, *rig, error);
    destroyDraws();
    g.status = error;
    return false;
}

bool load_character_rig(Gw2Dat& dat, CharacterRig& rig, std::string& error) {
    if (!usable()) { error = "the graphics device is not there"; return false; }
    const auto tplPtr = castlemist::tpl::get_or_auto_load();
    if (!tplPtr || rig.skel.bones.empty()) { error = "the rig was not read"; return false; }
    const nlohmann::json& tpl = *tplPtr;
    const uint32_t rig_file_id = rig.fileId;
    const mdl::Model model = std::move(rig.model);
    const std::vector<mdl::GeosetRaw> geosets = std::move(rig.geosets);
    destroyDraws();
    openTrace();
    GW2BGFX_TRACE("character rig file %u\n", rig_file_id);
    g.skel = std::move(rig.skel);
    rig.skel = {};
    g.gearSize = model.gearSize;
    g.poseBones = poseBonesOf(g.skel);
    g.billboards = billboardsOf(g.skel);
    g.stand.set_rig(rig.props, nullptr, g.poseBones);
    g.springs = springsOf(g.skel);
    takeClips(std::move(rig.clips), geosets);

    // Framing from the bind pose's body bones (a rig file may draw nothing), and the
    // trim that stands up a rig whose head is on +Z: this view stands models along -Z up
    // (buildBase), as nearly all are stored.
    castlemist::granny::composePose(g.poseBones, nullptr, 0.0f, g.pose);
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i < g.pose.size(); ++i) {
        if (g.skel.bones[i].name.rfind("bone:", 0) != 0) continue;
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], g.pose[i].pos[k]);
            hi[k] = std::max(hi[k], g.pose[i].pos[k]);
        }
    }
    if (lo[0] > hi[0]) for (int k = 0; k < 3; ++k) lo[k] = -1.0f, hi[k] = 1.0f;
    for (int k = 0; k < 3; ++k) g.centreModel[k] = (lo[k] + hi[k]) * 0.5f;
    g.radius = 0.0f;
    for (int k = 0; k < 3; ++k) g.radius = std::max(g.radius, (hi[k] - lo[k]) * 0.5f);
    if (!(g.radius > 0.0f)) g.radius = 1.0f;
    {
        std::vector<std::string> names;
        for (const mdl::Bone& b : g.skel.bones) names.push_back(b.name);
        const int head = castlemist::render::character::find_bone(names, "bone:Head");
        const int root = castlemist::render::character::find_bone(names, "bone:root");
        g.rotTrim[0] = head >= 0 && root >= 0 && g.pose[(size_t)head].pos[2] > g.pose[(size_t)root].pos[2] ? 180.0f : 0.0f;
        g.rotTrim[1] = g.rotTrim[2] = 0.0f;
    }
    buildBase();
    // The home view of every model, always from the front: a character is never "on its side".
    chooseStartView(1.0f, 1.0f, 1.0f);
    std::memcpy(g.rot, g.startRot, sizeof g.rot);
    g.distMul = 3.0f;
    g.ownLens();
    buildWorld();

    g.parts.emplace_back();
    g.parts[0].fileId = rig_file_id;
    if (!geosets.empty()) {
        std::string why;
        if (!appendModelDraws(dat, tpl, model, geosets, 0, g.skel, why)) {
            // The rig file's own geometry is a bonus; what is drawn of it is dropped.
            std::vector<Draw> none;
            for (Draw& d : g.draws) {
                if (bgfx::isValid(d.vb)) bgfx::destroy(d.vb);
                if (bgfx::isValid(d.ib)) bgfx::destroy(d.ib);
                if (bgfx::isValid(d.ibSplit)) bgfx::destroy(d.ibSplit);
                if (bgfx::isValid(d.program)) bgfx::destroy(d.program);
            }
            g.draws.swap(none);
            g.drawOrder.clear();
            g.skinnedDraws = g.rigidDraws = 0;
            const int geosetCount = g.parts[0].geosets;
            g.parts[0] = Part{};
            g.parts[0].fileId = rig_file_id;
            g.parts[0].geosets = geosetCount;
            g.parts[0].skipped = geosetCount;
            GW2BGFX_TRACE(" rig geometry not drawn: %s\n", why.c_str());
        }
    }
    g.characterMode = true;
    for (Draw& d : g.draws) refreshTimeMoves(d);   // engineUniforms() follows the mode
    g.status = "rig " + std::to_string(g.skel.bones.size()) + " bones, " + std::to_string(g.clips.size()) + " clips, " +
               std::to_string(g.draws.size()) + " draws of its own";
    GW2BGFX_TRACE(" loaded: %s\n", g.status.c_str());
    return true;
}

bool character_mode() { return g.characterMode; }

void set_character_bounds(const float centre[3], float radius) {
    if (!g.characterMode || !(radius > 0.0f)) return;
    std::copy(centre, centre + 3, g.centreModel);
    g.radius = radius;
    buildBase();
    buildWorld();
}

void set_character_shape(const std::vector<BoneShape>& shape) {
    g.shapeLocal.clear();
    g.shapeSkin.clear();
    g.shapePlace.clear();
    if (!g.characterMode || shape.empty()) return;
    std::array<float, 16> none;
    bx::mtxIdentity(none.data());
    g.shapeLocal.assign(g.skel.bones.size(), none);
    g.shapeSkin.assign(g.skel.bones.size(), none);
    g.shapePlace.assign(g.skel.bones.size(), {1, 1, 1});
    for (size_t i = 0; i < g.skel.bones.size(); ++i)
        for (const BoneShape& s : shape)
            if (s.bone == g.skel.bones[i].name) {
                g.shapeLocal[i] = s.local;
                g.shapeSkin[i] = s.skin;
                g.shapePlace[i] = s.place;
                break;
            }
}

namespace {

// The draw's vertices with State::morphWeights on, as the client adds a shape: every listed
// vertex takes weight x its offset. After upstream castlemist a18fea9 (Ridwan Hidayatullah, MIT).
void applyMorphs(Draw& d) {
    if (!d.morphs) return;
    const uint32_t stride = d.layout.getStride();
    uint8_t num = 0;
    bgfx::AttribType::Enum type = bgfx::AttribType::Count;
    bool normalized = false, asInt = false;
    d.layout.decode(bgfx::Attrib::Position, num, type, normalized, asInt);
    if (!stride || num < 3 || type != bgfx::AttribType::Float) return;
    std::vector<uint8_t> bytes = d.vertexBytes;
    const size_t count = bytes.size() / stride, at = d.layout.getOffset(bgfx::Attrib::Position);
    bool any = false;
    for (const auto& [token, weight] : g.morphWeights)
        for (const mdl::MorphTargetRaw& t : *d.morphs) {
            if (t.token != token) continue;
            for (const mdl::MorphTargetRaw::Vert& v : t.positions) {
                if (v.index >= count) continue;
                float p[3];
                std::memcpy(p, bytes.data() + v.index * stride + at, sizeof p);
                for (int k = 0; k < 3; ++k) p[k] += weight * v.v[k];
                std::memcpy(bytes.data() + v.index * stride + at, p, sizeof p);
                any = true;
            }
            break;
        }
    if (!any && !d.morphed) return;
    const bgfx::VertexBufferHandle vb = bgfx::createVertexBuffer(bgfx::copy(bytes.data(), (uint32_t)bytes.size()), d.layout);
    if (!bgfx::isValid(vb)) return;   // out of buffer handles: the face stays as it was
    bgfx::destroy(d.vb);
    d.vb = vb;
    d.morphed = any;
}

} // namespace

void set_character_morphs(const std::vector<std::pair<uint64_t, float>>& weights) {
    if (!g.characterMode || g.morphWeights == weights) return;
    g.morphWeights = weights;
    for (Draw& d : g.draws) applyMorphs(d);
}

bool character_has_morph(uint64_t token) {
    if (!g.characterMode) return false;
    for (const Draw& d : g.draws)
        if (d.morphs)
            for (const mdl::MorphTargetRaw& t : *d.morphs)
                if (t.token == token && !t.positions.empty()) return true;
    return false;
}

bool has_riders() { return g.riders != nullptr; }
bool rider_holds_pose() { return g.riders && g.riders->stage->missing(); }

namespace {

/// Builds a model as a part of its own among no other draws, then takes it out of the lists.
bool buildGuest(Gw2Dat& dat, const nlohmann::json& tpl, const mdl::Model& model, const std::vector<mdl::GeosetRaw>& geosets,
                Part&& part, Guest& out, std::string& error) {
    std::vector<Draw> models;
    models.swap(g.draws);
    const int skinned = g.skinnedDraws, rigid = g.rigidDraws;
    const size_t index = g.parts.size();
    g.parts.push_back(std::move(part));
    const bool drawn = appendModelDraws(dat, tpl, model, geosets, (int)index, g.parts[index].rig, error);
    out.part = std::move(g.parts[index]);
    out.part.given = nullptr;
    out.part.poseBones = poseBonesOf(out.part.rig);
    out.part.billboards = billboardsOf(out.part.rig);
    g.parts.pop_back();
    out.draws.swap(g.draws);
    out.order = g.drawOrder;
    g.draws.swap(models);
    g.skinnedDraws = skinned;
    g.rigidDraws = rigid;
    rebuildDrawOrder();
    return drawn;
}

/// The model of an armor's effect: its meshes with the game's shaders, its particles with the view's.
std::unique_ptr<EffectModel> buildEffect(Gw2Dat& dat, const nlohmann::json& tpl, const castlemist::extract::WornEffect& e) {
    auto out = std::make_unique<EffectModel>();
    out->model = e.model;
    out->sprites.set_materials(*e.model, g.effects);
    mdl::Model model;
    std::vector<mdl::GeosetRaw> geosets;
    std::string why;
    if (e.model->meshes.empty() || !readModl(dat, tpl, e.file, model, geosets, why) || geosets.empty()) return out;
    Part part;
    part.fileId = e.file;
    part.rig = resolveRig(dat, tpl, model);
    if (!buildGuest(dat, tpl, model, geosets, std::move(part), *out, why)) {
        GW2BGFX_TRACE(" effect %u not drawn: %s\n", e.file, why.c_str());
        for (Draw& d : out->draws) freeDraw(d);
        out->draws.clear();
        out->order.clear();
        return out;
    }
    std::unordered_map<uint32_t, State::ClipSource> sources;
    for (const mdl::Material& m : model.materials) sources.try_emplace(m.index, State::ClipSource{m.materialId, castlemist::extract::uv_anim_bindings(m)});
    const ModelPreview& p = *e.model;
    const int part_of = out->draws.empty() ? 0 : out->draws.front().part;
    bindClipMaterials(out->draws, part_of, sources, p.animClipUvs, p.animClipConsts, castlemist::extract::rest_clip_index(p.animClips), out->clipMats);
    out->vis.set_clips(p.animClipVis, castlemist::extract::rest_visibility_clip(p.animClips.size(), [&](size_t i) { return p.animClips[i].name; }));
    for (size_t gi = 0; gi < geosets.size(); ++gi)
        out->vis.add(geosets[gi].sourceIndex >= 0 ? (uint32_t)geosets[gi].sourceIndex : (uint32_t)gi, geosets[gi].visBone,
                     castlemist::extract::mesh_flags_lod_proxy(geosets[gi].flags));
    return out;
}

/// The glow of the armor as it is now: at rest or in a fight.
void putWornGlow() {
    WornSet& w = *g.worn;
    for (const auto& [slot, glow] : w.glows) {
        const int part = partIndexOf(slot);
        const std::array<float, 4>& v = g.inCombat ? glow.fight : glow.calm;
        for (Draw& d : g.draws)
            if (part > 0 && d.part == part) d.matConsts["glow"] = Vec4{{v[0], v[1], v[2], v[3]}};
    }
    w.glowing = g.inCombat;
}

/// Gathers what lives of the pieces that are on now. What was on before and still is goes on; a new effect's model is read
/// from @p dat (null: nothing is new).
void dressAll(Gw2Dat* dat);

void dressWorn(Gw2Dat* dat) {
    namespace ex = castlemist::extract;
    auto all = std::make_shared<ex::WornLive>();
    std::vector<std::pair<int, ex::WornGlow>> glows;
    for (Part& p : g.parts) {
        p.motion = -1;
        if (!p.live) continue;
        const std::string slot = std::to_string(p.slot);
        if (p.moves()) {
            p.motion = (int)all->motions.size();
            all->motions.push_back(p.live->motions.front());
            all->motions.back().piece = slot;
        }
        for (ex::WornEffect e : p.live->effects) {
            e.piece = slot;
            all->effects.push_back(std::move(e));
        }
        for (const ex::WornGlow& glow : p.live->glows) {
            glows.emplace_back(p.slot, glow);
            all->glows.push_back(glow);
        }
    }
    all->more = g.wornMore;
    if (all->empty()) {
        if (g.worn) {
            dropWorn();
            releaseUnused();
        }
        return;
    }
    if (!g.worn) g.worn = std::make_shared<WornSet>();
    WornSet& w = *g.worn;
    w.glows = std::move(glows);
    w.own = std::move(all);
    w.beside.follow(g.wornMore, 0, false);
    dressAll(dat);
    w.play.step(0, 0, 0, g.inCombat);
    putWornGlow();
}

WornSet::Shown showEffect(WornSet& w, size_t effect, const std::vector<std::string>& bones) {
    const castlemist::extract::WornEffect& e = w.play.live()->effects[effect];
    WornSet::Shown s;
    s.effect = effect;
    if (const auto it = w.models.find({e.file, e.dyed}); it != w.models.end()) s.model = it->second.get();
    s.slot = e.piece.empty() ? -1 : std::stoi(e.piece);
    s.bone = castlemist::extract::effect_bone(bones, e.at);
    s.fx = castlemist::render::StageEffect::make(e.model, e.clips);
    return s;
}

/// The pieces' own and what a clip brought, together.
void dressAll(Gw2Dat* dat) {
    namespace ex = castlemist::extract;
    WornSet& w = *g.worn;
    const std::shared_ptr<const ex::WornLive> was = w.play.live(), all = w.beside.with(w.own);
    std::vector<WornSet::Shown> old = std::move(w.shown);
    w.shown.clear();
    w.left.clear();
    w.play.set(all);
    w.trail.set(all);
    w.trail.forget_clips();
    const size_t before = w.models.size();
    std::erase_if(w.models, [&](auto& m) {
        if (std::any_of(all->effects.begin(), all->effects.end(), [&](const ex::WornEffect& e) { return std::pair(e.file, e.dyed) == m.first; })) return false;
        dropEffectModel(*m.second);
        return true;
    });
    if (w.models.size() != before) releaseUnused();
    const auto tpl = dat ? castlemist::tpl::get_or_auto_load() : nullptr;
    std::vector<std::string> bones;
    for (const mdl::Bone& b : g.skel.bones) bones.push_back(b.name);
    for (size_t i = 0; i < all->effects.size(); ++i) {
        const ex::WornEffect& e = all->effects[i];
        const std::pair key(e.file, e.dyed);
        if (!w.models.count(key) && tpl) w.models.emplace(key, buildEffect(*dat, *tpl, e));
        const auto same = std::find_if(old.begin(), old.end(), [&](const WornSet::Shown& s) {
            return was && ex::same_effect(was->effects[s.effect], e) && was->effects[s.effect].model == e.model;
        });
        if (same != old.end()) w.shown.push_back(std::move(*same)), old.erase(same);
        else w.shown.push_back(showEffect(w, i, bones));
        w.shown.back().effect = i;
    }
    if (all->prints != w.printsOf) {
        w.printsOf = all->prints;
        w.prints.clear();
        if (w.printsOf) w.prints.set_materials(*w.printsOf->picture, g.effects);
    }
}

std::vector<castlemist::extract::TrailClip> clipsPlaying() {
    std::vector<castlemist::extract::TrailClip> out;
    if (g.mix.on()) {
        for (const castlemist::granny::MixLayer& l : g.mix.layers())
            if (l.clip >= 0 && (size_t)l.clip < g.mix.clips().size() && !l.additive) out.push_back({&g.mix.clips()[(size_t)l.clip], l.time, l.weight});
    } else if (g.clipIndex >= 0 && g.clipIndex < (int)g.clips.size() && g.handPose.empty()) {
        out.push_back({&g.clips[(size_t)g.clipIndex], g.animTime, 1});
    }
    return out;
}

/// Some of the piece is drawn: armor under an outfit stays on, hidden.
bool pieceSeen(int slot) {
    const int part = partIndexOf(slot);
    return part > 0 && std::any_of(g.draws.begin(), g.draws.end(), [&](const Draw& d) { return d.part == part && !d.userHidden; });
}

/// Moves the armor's own play on by this frame's time.
void stepWorn(bool clipOn) {
    if (!g.worn) return;
    WornSet& w = *g.worn;
    const double now = clockMs();
    // With the clock pinned every frame is one 60th, as for the model's effects.
    const double seconds = g.pinnedTime >= 0.0f ? 1.0 / 60 : w.tickMs > 0 ? std::clamp((now - w.tickMs) * 0.001, 0.0, 0.25) : 0.0;
    w.tickMs = now;
    w.seconds += seconds * g.speed;
    const std::vector<castlemist::extract::TrailClip> playing = clipsPlaying();
    if (g.wornDat && w.beside.follow(g.wornMore, clipOn && !g.mix.on() ? animation_token(g.clipIndex) : 0,
                                     std::any_of(playing.begin(), playing.end(), [](const auto& c) { return !c.clip->marks.empty(); })))
        dressAll(g.wornDat);
    w.play.step(seconds * g.speed, clipOn && !g.playing ? 0.0 : seconds * g.speed, clipOn ? animation_token(g.clipIndex) : 0, g.inCombat);
    if (w.glowing != g.inCombat) putWornGlow();
}

/// Puts one run of an effect at @p at, and lets its particles run there.
/// @param drift  how far the ground under it went: its particles stay on the ground
void runEffect(WornSet::Shown& s, const castlemist::extract::WornEffect& e, const castlemist::granny::PoseXform& at,
               castlemist::render::StageFxDraw d, const std::array<float, 3>& drift, const float world[16],
               const castlemist::extract::BillboardView& facing) {
    std::array<float, 16> place;
    poseRow(at, place.data());
    bx::mtxMul(s.world.data(), place.data(), world);
    s.clip = castlemist::render::stage_clip(e.lengths, d.age * e.speed, d.loop, d.stop >= 0 ? d.stop * e.speed : -1);
    if (!s.model->part.poseBones.empty()) {
        const std::vector<castlemist::granny::Anim>& clips = s.model->model->animClips;
        const int c = s.clip.clip >= 0 ? e.clips[(size_t)s.clip.clip] : -1;
        castlemist::granny::composePose(s.model->part.poseBones, c >= 0 ? &clips[(size_t)c] : nullptr, (float)s.clip.seconds, s.pose, nullptr);
        if (s.model->part.billboards.any()) s.model->part.billboards.turn(s.pose, castlemist::extract::billboard_in(facing, place.data()));
    }
    if (!s.fx) return;
    if (!s.run || s.id != d.run) s.run.emplace(s.fx, std::vector<castlemist::render::StageTie>{}, d.run);
    s.id = d.run;
    d.effect = s.fx;
    d.speed = e.speed;
    for (size_t k = 0; k < 3; ++k) place[12 + k] -= drift[k];
    d.at = [place](double) { return place; };   // the same 16 numbers, column-major
    s.run->set_wind(castlemist::render::effects_wind(d.age));
    s.run->go(d);
}

/// Puts the effects where the posed character has their bones, and lets their particles run there.
/// @param world  the character's, as render() parks it
void placeWorn(const float world[16], const castlemist::extract::BillboardView& facing) {
    namespace ex = castlemist::extract;
    if (!g.worn) return;
    WornSet& w = *g.worn;
    const auto live = w.play.live();
    for (size_t i = 0; i < w.shown.size(); ++i) {
        const ex::WornEffect& e = live->effects[i];
        const ex::WornPlay::Run& run = w.play.effect(i);
        WornSet::Shown& s = w.shown[i];
        s.on = run.on && s.model && g.showEffects && (s.slot < 0 || pieceSeen(s.slot));
        if (!s.on) {
            s.run.reset();
            continue;
        }
        castlemist::granny::PoseXform at;
        if (s.bone >= 0 && (size_t)s.bone < g.pose.size()) at = g.pose[(size_t)s.bone];
        for (float& v : at.lin) v *= e.scale;
        castlemist::render::StageFxDraw d;
        d.run = run.id;
        d.age = run.age;
        d.loop = !e.once();
        d.stop = run.stop;
        d.between = true;
        d.came = g.came;
        runEffect(s, e, at, d, {}, world, facing);
    }
    // What was left behind.
    const std::vector<ex::TrailClip> playing = clipsPlaying();
    ex::Trail::Now now;
    now.seconds = std::exchange(w.seconds, 0.0);
    now.playing = &playing;
    now.body_clip = !g.mix.on() && g.clipIndex >= 0 ? animation_token(g.clipIndex) : 0;
    now.rig = &g.poseBones;
    now.pose = &g.pose;
    now.slope = g.stand.ground();
    now.ground = ex::step_ground();
    w.trail.step(now);
    std::vector<std::string> bones;
    std::vector<WornSet::Shown> left;
    for (const ex::Trail::Left& l : w.trail.left()) {
        const auto was = std::find_if(w.left.begin(), w.left.end(), [&](const WornSet::Shown& s) { return s.id == l.id; });
        left.push_back(was != w.left.end() ? std::move(*was) : showEffect(w, l.effect, bones));
        WornSet::Shown& s = left.back();
        s.on = s.model && g.showEffects;
        s.id = s.on ? s.id : 0;
        s.strength = l.strength;
        if (!s.on) continue;
        castlemist::render::StageFxDraw d;
        d.run = l.id;
        d.age = l.age;
        d.loop = l.loop;
        d.stop = l.stop;
        runEffect(s, live->effects[l.effect], l.at, d, w.trail.travelled(), world, facing);
        s.id = l.id;
    }
    w.left = std::move(left);
}

} // namespace

void set_in_combat(bool on) { g.inCombat = on; }
bool in_combat() { return g.inCombat; }
void set_worn_more(Gw2Dat& dat, std::shared_ptr<const castlemist::extract::WornMore> more) {
    g.wornMore = std::move(more);
    g.wornDat = &dat;
    dressWorn(&dat);
}
bool has_combat_look() {
    return g.worn && std::any_of(g.parts.begin(), g.parts.end(), [](const Part& p) { return p.live && p.live->fights() && pieceSeen(p.slot); });
}
void advance_worn(double seconds) {
    if (!g.worn || !(seconds > 0)) return;
    const bool clipOn = g.clipIndex >= 0 && g.clipIndex < (int)g.clips.size();
    constexpr double kStep = 1.0 / 30;   // small: an effect ends and another begins on its way
    for (double left = seconds; left > 1e-9; left -= kStep) {
        const double dt = std::min(kStep, left);
        g.worn->play.step(dt, dt, clipOn ? animation_token(g.clipIndex) : 0, g.inCombat);
    }
    g.worn->seconds += seconds;
}

bool set_riders(Gw2Dat& dat, std::shared_ptr<const castlemist::extract::RiderScene> scene, std::string& error) {
    error.clear();
    if (g.riders) {
        dropRiders();
        releaseUnused();
    }
    if (!usable() || g.draws.empty() || !scene || !scene->body || scene->places.empty()) return true;
    const auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl) { error = "no struct template loaded"; return false; }
    const ModelPreview& body = *scene->body;
    auto riders = std::make_shared<RiderSet>();
    Part part;
    part.rig.present = true;
    std::vector<uint64_t> tokens;
    for (const ModelJoint& j : body.joints) {
        mdl::Bone b;
        b.name = j.name;
        b.parent = j.parent;
        std::copy(std::begin(j.localPos), std::end(j.localPos), b.localPos);
        std::copy(std::begin(j.localQuat), std::end(j.localQuat), b.localQuat);
        std::copy(std::begin(j.localScale), std::end(j.localScale), b.scaleShear);
        std::copy(std::begin(j.invWorld), std::end(j.invWorld), b.invWorld);
        std::copy(std::begin(j.pos), std::end(j.pos), b.worldPos);
        tokens.push_back(mdl::tokenizeBoneName(b.name));
        part.rig.bones.push_back(std::move(b));
    }

    // The file's own materials, by their place in the body, with the body's pictures (its atlas, the
    // dyed hair) where it has one: a slot is told by its role and file.
    mdl::Model model;
    std::map<std::pair<uint32_t, uint32_t>, int> pictures;   // material, texture -> the body's texture
    for (size_t i = 0; i < body.gameMaterials.size(); ++i) {
        const GameMaterial& gm = body.gameMaterials[i];
        if (!gm.source) continue;
        mdl::Material m = *gm.source;
        m.index = (uint32_t)i;
        for (uint32_t t = 0; t < m.textures.size(); ++t) {
            const std::string token = mdl::detokenizeName64(m.textures[t].token), role = token.substr(0, token.find('_'));
            const bool mask = mdl::is_empty_glow_mask(m.textures[t]);
            for (const GameSamplerCPU& s : gm.samplers) {
                if (s.gameTex < 0 || s.gameTex >= (int)body.textures.size() || s.glowMask != mask || s.role != role ||
                    s.fileId != m.textures[t].fileId || body.textures[(size_t)s.gameTex].rgba.empty())
                    continue;
                pictures[{(uint32_t)i, t}] = s.gameTex;
                m.textures[t].fileId = 0;   // nothing to read
                break;
            }
        }
        model.materials.push_back(std::move(m));
    }
    std::map<int, bgfx::TextureHandle> made;
    part.given = [&](uint32_t material, uint32_t texture) -> bgfx::TextureHandle {
        const auto it = pictures.find({material, texture});
        if (it == pictures.end()) return BGFX_INVALID_HANDLE;
        const auto [at, fresh] = made.try_emplace(it->second, bgfx::TextureHandle BGFX_INVALID_HANDLE);
        if (fresh) {
            const ModelTextureCPU& t = body.textures[(size_t)it->second];
            if (t.width <= 0 || t.height <= 0 || t.rgba.size() < (size_t)t.width * (size_t)t.height * 4) return at->second;
            at->second = bgfx::createTexture2D((uint16_t)t.width, (uint16_t)t.height, true, 1, bgfx::TextureFormat::RGBA8,
                                               BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC);
            if (bgfx::isValid(at->second)) {
                uploadWithMips(at->second, t);
                riders->textures.push_back(at->second);
            }
        }
        return at->second;
    };
    std::vector<mdl::GeosetRaw> geosets;
    for (const ModelMeshCPU& mesh : body.meshes) {
        if (mesh.uvDiscarded || mesh.materialIndex >= body.gameMaterials.size()) continue;
        ModelMeshCPU shaped = mesh;
        if (!mesh.morphs.empty()) shaped.vertices = shaped_vertices(mesh);
        mdl::GeosetRaw gs = geosetOf(shaped, tokens);
        if (!gs.vertexCount) continue;
        gs.flags = mesh.meshFlags;
        geosets.push_back(std::move(gs));
    }

    const bool drawn = buildGuest(dat, *tpl, model, geosets, std::move(part), *riders, error);
    if (scene->glow[3] != 0.0f || scene->glow[0] != 0.0f || scene->glow[1] != 0.0f || scene->glow[2] != 0.0f)
        for (Draw& d : riders->draws) d.matConsts["sylglow"] = Vec4{{scene->glow[0], scene->glow[1], scene->glow[2], scene->glow[3]}};
    riders->stage = std::make_unique<castlemist::extract::RiderStage>(std::move(scene));
    riders->world.resize(riders->stage->riders().size());
    g.riders = std::move(riders);
    if (!drawn) {
        dropRiders();
        releaseUnused();
    }
    return drawn;
}

bool equip(Gw2Dat& dat, const EquipItem& item, std::string& error) {
    namespace ch = castlemist::render::character;
    error.clear();
    if (!usable() || !g.characterMode) { error = "load a character rig first"; return false; }
    // 0 .. kSlotCount-1: the editor's slots; kBaseSlot and up: the bare body's parts.
    if (item.slot < 0 || (item.slot >= ch::kSlotCount && item.slot < kBaseSlot)) { error = "no such slot"; return false; }
    auto tplPtr = castlemist::tpl::get_or_auto_load();
    if (!tplPtr) { error = "no struct template loaded"; return false; }
    const nlohmann::json& tpl = *tplPtr;
    mdl::Model model;
    std::vector<mdl::GeosetRaw> geosets;
    if (!readModl(dat, tpl, item.fileId, model, geosets, error)) return false;
    std::vector<uint64_t> extraBones;
    for (const std::string& b : item.extraBones) extraBones.push_back(mdl::tokenizeBoneName(b));
    for (const ModelMeshCPU& mesh : item.extraMeshes)
        if (mdl::GeosetRaw gs = geosetOf(mesh, extraBones); gs.vertexCount) {
            // The mesh names its material by position, a geoset by the file's own number.
            gs.materialIndex = mesh.materialIndex < model.materials.size() ? model.materials[mesh.materialIndex].index : UINT32_MAX;
            geosets.push_back(std::move(gs));
        }
    if (geosets.empty()) { error = "model " + std::to_string(item.fileId) + " has no geometry"; return false; }
    openTrace();
    GW2BGFX_TRACE("equip slot %d file %u\n", item.slot, item.fileId);

    // The candidate goes in as a new part; the slot's old one is dropped only once
    // the candidate has drawn.
    Part cand;
    cand.slot = item.slot;
    cand.fileId = item.fileId;
    if (item.atlasDiffuse) cand.atlasDiffuse = *item.atlasDiffuse;
    if (item.atlasNormal) cand.atlasNormal = *item.atlasNormal;
    cand.atlasLater = item.atlasLater;
    for (mdl::Material& m : model.materials) {
        cand.materials.emplace_back(m.index, m.token);
        if (!item.infusion) continue;
        if (const uint64_t effect = castlemist::infusion::apply(m, castlemist::infusion::applied_to(*item.infusion, m.token)))
            cand.infused[m.index] = effect;
    }
    {
        auto kept = std::make_shared<EquipItem>(item);
        kept->atlasDiffuse = kept->atlasNormal = nullptr;   // the caller's
        cand.item = std::move(kept);
    }
    const ch::Slot slot = (ch::Slot)item.slot;
    const ch::Wield wield = (ch::Wield)item.wield;
    if (ch::is_socket_slot(slot) || !item.socket.empty()) cand.rig = resolveRig(dat, tpl, model);
    // A cape is weighted to the body, as armour is: no bone to hang it from.
    if (slot == ch::Slot::Back && item.socket.empty() && item.grip.empty() && !cand.rig.bones.empty() &&
        placeOfBack(geosets, cand.rig, g.skel, item.backOnBody) == castlemist::BackPlace::Body)
        cand.onBody = bonesOnBody(cand.rig, g.skel);
    if (!cand.onBody.empty() && isCape(cand.rig)) cand.align = alignToHolster(cand.rig, g.skel);
    if (item.live && (ch::is_socket_slot(slot) || item.socket.empty())) {
        cand.live = item.live;
        if (cand.moves()) {   // its own bones go along with the body's, each by its own clip first
            cand.rig = resolveRig(dat, tpl, model);
            cand.onBody = bonesOnBody(cand.rig, g.skel);
            for (const castlemist::granny::Anim& clip : cand.live->motions.front().clips) cand.motionTracks.push_back(castlemist::granny::trackIndexByName(clip));
        }
    }
    if (!cand.onBody.empty()) cand.springBone = keepOwnSprings(cand.rig, g.skel, cand.onBody);
    if (cand.rig.bones.empty() || cand.moves()) cand.springOverrides = model.skeleton.springOverrides;
    if (cand.onBody.empty() && (ch::is_socket_slot(slot) || !item.socket.empty())) {
        std::vector<std::string> charNames, itemNames;
        for (const mdl::Bone& b : g.skel.bones) charNames.push_back(b.name);
        for (const mdl::Bone& b : cand.rig.bones) itemNames.push_back(b.name);
        const ch::Pairing pr = ch::pair_bones(slot, wield, charNames, itemNames, item.socket, item.grip, item.weaponType, item.weaponPlace);
        if (pr.how.empty() || pr.socket < 0) {
            error = !item.grip.empty() && pr.socket >= 0 ? "the item has no bone \"" + item.grip + "\""
                    : !item.socket.empty()               ? "the character has no bone \"" + item.socket + "\""
                                                         : "the character has no socket for this slot: choose one";
            g.trace.reset();
            return false;
        }
        cand.socket = pr.socket;
        cand.grip = pr.grip;
        cand.how = pr.how;
    }
    // The item's own Drawn / Stowed clip, when it has a rig and one: what shows of it, and its pose.
    if (!cand.rig.bones.empty()) {
        // Eight back skins (2328, 2330 to 2335, 2337) keep their clips in a file of their own.
        if (slot == ch::Slot::Back) followAnimBanks(dat, tpl, model);
        castlemist::granny::DecodedClips decoded = castlemist::granny::decodeClips(model.anim.clips);
        const auto name = [&](size_t i) { return std::string_view(decoded.playable[i].name); };
        const castlemist::Carry carry = slot == ch::Slot::Back || wield == ch::Wield::Stowed ? castlemist::Carry::PutAway : castlemist::Carry::InHand;
        std::vector<castlemist::extract::ClipVisTracks> vis(decoded.playable.size());
        for (size_t i = 0; i < vis.size(); ++i)
            for (const auto& track : model.anim.clips[decoded.source[i]].visTracks) vis[i].emplace_back(track.bone, track.keys);
        std::vector<uint64_t> partBones;
        for (const mdl::GeosetRaw& gs : geosets) partBones.push_back(gs.visBone);
        const int pose = item.itemPose ? castlemist::carried_clip(vis, name, carry, partBones, item.version) : -1;
        if (ch::is_socket_slot(slot)) {   // what the game hides while it is carried so: the Ripper's rule
            std::vector<std::string> names;
            for (const auto& clip : decoded.playable) names.push_back(clip.name);
            cand.versions = castlemist::extract::item_versions(vis, names, partBones);
            if (const int look = castlemist::carried_look_clip(vis, name, carry, partBones, item.version); look >= 0)
                cand.hidden = (int)std::erase_if(geosets, [&](const mdl::GeosetRaw& gs) {
                    return !castlemist::back_part_shown(vis[(size_t)look], gs.visBone, item.backParts);
                });
        }
        if (pose >= 0) {
            cand.clip = std::move(decoded.playable[(size_t)pose]);
            cand.hasClip = true;
            cand.trackByName = castlemist::granny::trackIndexByName(cand.clip);
        }
    }
    const size_t index = g.parts.size();
    g.parts.push_back(std::move(cand));
    Part& part = g.parts.back();
    part.poseBones = poseBonesOf(part.rig);   // after the move: the views point into part.rig
    part.billboards = billboardsOf(part.rig);
    part.springs = springsOf(part.rig);
    const mdl::Skeleton& bindTo = part.socket >= 0 ? part.rig : g.skel;
    if (!ch::is_socket_slot(slot) && part.socket < 0) {
        part.pushes = model.boneOffsets;
        std::erase_if(part.pushes, [](const mdl::BoneOffset& o) { return !mdl::moves_bone(o); });
    }
    if (!appendModelDraws(dat, tpl, model, geosets, (int)index, bindTo, error)) {
        removePart(index);
        g.trace.reset();
        return false;
    }
    for (Draw& d : g.draws)
        if (d.part == (int)index) {
            for (const auto& [name, v] : item.uniforms) d.matConsts[name] = Vec4{{v[0], v[1], v[2], v[3]}};
            refreshTimeMoves(d);
            if (const int from = d.meshIndex < geosets.size() ? geosets[d.meshIndex].sourceIndex : -1; from >= 0)
                for (const mdl::Mesh& mesh : model.meshes)
                    if (mesh.sourceIndex == from && !mesh.morphTargets.empty() && mesh.vertexCount == geosets[d.meshIndex].vertexCount) {
                        d.morphs = std::make_shared<const std::vector<mdl::MorphTargetRaw>>(mesh.morphTargets);
                        applyMorphs(d);
                        break;
                    }
        }
    // A piece worn on the body (not held at a socket) must follow the character's
    // bones: one that names none of them (a weapon skin in an armour slot) would
    // stand still at the origin while the body moves.
    if (part.socket < 0 && part.skinned + part.rigid == 0) {
        error = "model " + std::to_string(item.fileId) + " binds to none of this character's bones (a weapon or a prop?)";
        removePart(index);
        g.trace.reset();
        return false;
    }
    const int old = [&] {
        for (size_t i = 1; i < index; ++i)
            if (g.parts[i].slot == item.slot) return (int)i;
        return -1;
    }();
    if (old > 0) removePart((size_t)old);
    dressSprings();
    dressWorn(&dat);
    const Part& p = g.parts[(size_t)partIndexOf(item.slot)];
    int drawn = 0;
    for (const Draw& d : g.draws) drawn += d.part == partIndexOf(item.slot);
    g.status = std::to_string(drawn) + " draws, " + std::to_string(p.skipped) + " skipped, " +
               std::to_string(p.missingTextures) + " missing textures";
    if (p.socket >= 0) {
        g.status += ", " + (p.grip >= 0 ? p.rig.bones[(size_t)p.grip].name : std::string("item origin")) + " -> " +
                    g.skel.bones[(size_t)p.socket].name + " (" + p.how + ")";
    } else {
        g.status += ", " + std::to_string(p.skinned) + " skinned / " + std::to_string(p.rigid) + " rigid on the character";
    }
    if (p.hasClip) g.status += ", pose " + p.clip.name;
    if (p.hidden) g.status += ", " + std::to_string(p.hidden) + " hidden while worn";
    GW2BGFX_TRACE(" equipped: %s\n", g.status.c_str());
    return true;
}

void unequip(int slot) {
    const int i = partIndexOf(slot);
    if (i > 0) removePart((size_t)i);
    dressSprings();
    dressWorn(nullptr);
}

bool infuse(Gw2Dat& dat, int slot, std::shared_ptr<const castlemist::infusion::Effects> infusion, std::string& error) {
    namespace in = castlemist::infusion;
    error.clear();
    const int i = partIndexOf(slot);
    if (i <= 0 || !g.parts[(size_t)i].item) return false;
    const Part& part = g.parts[(size_t)i];
    const auto same = [](const auto* a, const auto* b) { return a == b || (a && b && *a == *b); };
    const auto does = [](const in::Effects* e, uint64_t token) { return e ? in::applied_to(*e, token) : in::Applied{}; };
    const bool changes = std::any_of(part.materials.begin(), part.materials.end(), [&](const auto& m) {
        const in::Applied now = does(part.item->infusion.get(), m.second), then = does(infusion.get(), m.second);
        return !same(now.swap, then.swap) || !same(now.tint, then.tint);
    });
    EquipItem item = *part.item;
    item.infusion = std::move(infusion);
    if (!changes) {
        g.parts[(size_t)i].item = std::make_shared<const EquipItem>(std::move(item));
        return false;
    }
    const std::optional<ModelTextureCPU> diffuse = part.atlasDiffuse, normal = part.atlasNormal;
    item.atlasDiffuse = diffuse ? &*diffuse : nullptr;
    item.atlasNormal = normal ? &*normal : nullptr;
    item.atlasLater = false;   // the part holds the pixels it shows
    return equip(dat, item, error);
}

bool set_part_atlas(int slot, const ModelTextureCPU* diffuse, const ModelTextureCPU* normal) {
    if (partIndexOf(slot) <= 0) return false;
    set_part_atlases({slot}, diffuse, normal);
    return true;
}

void set_character_glow(const ModelTextureCPU* mask) {
    if (!mask && !g.glowMask) return;
    g.glowMask = mask ? std::optional<ModelTextureCPU>(*mask) : std::nullopt;
    const auto it = g.texByFileId.find(kGlowMaskKey);
    if (it == g.texByFileId.end()) return;   // no skin that glows is on yet
    if (bgfx::isValid(it->second)) uploadWithMips(it->second, glowMaskOrBlack());
}

void set_character_emblem(std::shared_ptr<const std::vector<uint8_t>> rgba) {
    if (rgba && rgba->size() != (size_t)kEmblemSide * kEmblemSide * 4) rgba.reset();
    if (rgba == g.emblem) return;
    g.emblem = std::move(rgba);
    const auto it = g.texByFileId.find(kEmblemKey);
    if (it != g.texByFileId.end() && bgfx::isValid(it->second)) uploadWithMips(it->second, emblemOrClear());
}

void set_character_uniform(const std::string& name, const std::array<float, 4>& value) {
    for (Part& p : g.parts)
        if (p.item) {   // what infuse() equips again
            auto item = std::make_shared<EquipItem>(*p.item);
            item->uniforms[name] = value;
            p.item = std::move(item);
        }
    for (Draw& d : g.draws)
        if (d.part > 0) {
            d.matConsts[name] = Vec4{{value[0], value[1], value[2], value[3]}};
            refreshTimeMoves(d);
        }
}

void set_part_atlases(const std::vector<int>& slots, const ModelTextureCPU* diffuse, const ModelTextureCPU* normal) {
    for (const bool isDiffuse : {true, false}) {
        const ModelTextureCPU* now = isDiffuse ? diffuse : normal;
        if (!now) continue;
        std::vector<std::vector<uint8_t>> levels;
        for (const int slot : slots) {
            const int i = partIndexOf(slot);
            if (i <= 0) continue;
            std::optional<ModelTextureCPU>& held = isDiffuse ? g.parts[(size_t)i].atlasDiffuse : g.parts[(size_t)i].atlasNormal;
            const auto it = g.texByFileId.find(atlasKey(i, isDiffuse));
            if (it != g.texByFileId.end() && bgfx::isValid(it->second) && held && held->width == now->width &&
                held->height == now->height) {
                if (levels.empty()) levels = mipLevels(*now);
                uploadLevels(it->second, now->width, now->height, levels);
            }
            held = *now;
        }
    }
}

std::vector<PartInfo> equipped_parts() {
    std::vector<PartInfo> out;
    for (size_t i = 1; i < g.parts.size(); ++i) {
        const Part& p = g.parts[i];
        PartInfo info;
        info.slot = p.slot;
        info.fileId = p.fileId;
        for (const Draw& d : g.draws) info.draws += d.part == (int)i;
        info.geosets = p.geosets;
        info.skipped = p.skipped;
        info.brokenPasses = p.brokenPasses;
        info.missingTextures = p.missingTextures;
        info.emblem = p.emblem;
        info.skinned = p.skinned;
        info.rigid = p.rigid;
        if (p.socket >= 0 && p.socket < (int)g.skel.bones.size()) info.socket = g.skel.bones[(size_t)p.socket].name;
        if (p.grip >= 0 && p.grip < (int)p.rig.bones.size()) info.grip = p.rig.bones[(size_t)p.grip].name;
        info.how = p.how;
        if (p.hasClip) info.pose = p.clip.name;
        info.hidden = p.hidden;
        info.versions = p.versions;
        info.underShield = underShield((int)i);
        out.push_back(std::move(info));
    }
    return out;
}

std::vector<std::string> character_bone_names() {
    std::vector<std::string> out;
    for (const mdl::Bone& b : g.skel.bones) out.push_back(b.name);
    return out;
}

std::vector<std::string> part_bone_names(int slot) {
    std::vector<std::string> out;
    const int i = partIndexOf(slot);
    if (i > 0 && g.parts[(size_t)i].socket >= 0)
        for (const mdl::Bone& b : g.parts[(size_t)i].rig.bones) out.push_back(b.name);
    return out;
}

int draw_count() { return (int)g.draws.size(); }

std::string draw_label(int i) {
    if (i < 0 || i >= (int)g.draws.size()) return {};
    const Draw& d = g.draws[(size_t)i];
    const int slot = d.part >= 0 && d.part < (int)g.parts.size() ? g.parts[(size_t)d.part].slot : -1;
    const char* owner = slot < 0 || slot >= kBaseSlot
                            ? "Base"
                            : castlemist::render::character::slot_label((castlemist::render::character::Slot)slot);
    return std::string(owner) + " mesh " + std::to_string(d.meshIndex) + (d.passIndex ? " pass " + std::to_string(d.passIndex) : "") +
           (d.hidden ? " (LOD stand-in)" : "");
}

int draw_slot(int i) {
    if (i < 0 || i >= (int)g.draws.size()) return -1;
    const int part = g.draws[(size_t)i].part;
    return part >= 0 && part < (int)g.parts.size() ? g.parts[(size_t)part].slot : -1;
}

int draw_mesh(int i) { return i >= 0 && i < (int)g.draws.size() ? (int)g.draws[(size_t)i].meshIndex : -1; }
int draw_material(int i) { return i >= 0 && i < (int)g.draws.size() ? (int)g.draws[(size_t)i].materialIndex : -1; }

bool draw_user_hidden(int i) { return i >= 0 && i < (int)g.draws.size() && g.draws[(size_t)i].userHidden; }
void set_draw_user_hidden(int i, bool hidden) {
    if (i >= 0 && i < (int)g.draws.size()) g.draws[(size_t)i].userHidden = hidden;
}

void set_speed(float speed) { g.speed = std::isfinite(speed) ? std::clamp(speed, 0.0f, 8.0f) : 1.0f; }
float speed() { return g.speed; }

void render() {
    if (!usable()) return;
    struct Drawing {
        Drawing() { g.drawing = true; }
        ~Drawing() { g.drawing = false; }
    } const drawing;

    if (g.sizeDirty) {
        openTrace();   // a resize dumps its first frame too
        if (g.viewId == 0) bgfx::reset((uint32_t)g.width, (uint32_t)g.height, kResetFlags);
        else dropWindow();
        g.sizeDirty = false;
    }
    if (g.viewId != 0) {
        if (!bgfx::isValid(g.window))
            g.window = bgfx::createFrameBuffer(g.hwnd, uint16_t(g.width), uint16_t(g.height));
        if (!bgfx::isValid(g.window)) return;   // out of handles: without it the main surface would be drawn over
        // Every frame: the main surface's bgfx::reset() unhooks every view's target.
        bgfx::setViewFrameBuffer(g.viewId, g.window);
        setUpView(g.viewId, g.width, g.height);
    }
    bgfx::setViewRect(g.viewId, 0, 0, uint16_t(g.width), uint16_t(g.height));
    bgfx::touch(g.viewId);

    if (g.draws.empty()) {
        g.trace.reset();
        bgfx::frame();
        return;
    }

    // The camera does not move: it sits back along -Z with a plain +Y up, and
    // the trackball turns the model instead (see State::rot). That is what
    // castlemist::render does, and it is why the up vector can be a constant --
    // there is no pole for it to flip across.
    const float camDist = g.radius * g.distMul;
    const float at[3] = {g.centre[0] + g.look[0], g.centre[1] + g.look[1], g.centre[2] + g.look[2]};
    const float eye[3] = {at[0], at[1], at[2] - camDist};
    const float up[3] = {0.0f, 1.0f, 0.0f};

    float view[16], proj[16], viewProj[16];
    bx::mtxLookAt(view, bx::Vec3(eye[0], eye[1], eye[2]),
                  bx::Vec3(at[0], at[1], at[2]), bx::Vec3(up[0], up[1], up[2]));
    // Near/far bracketed to the model so the depth buffer keeps its precision.
    // Generous on the far side: the trackball can swing a long model's far end
    // well past the centre, and clipping it looks like geometry going missing.
    const float zf = camDist - g.look[2] + g.radius * 6.0f;
    float zn = std::max(camDist - g.look[2] - g.radius * 2.0f, g.radius * 0.02f);
    // A soft edge is measured in clip z, which runs far / (far - near) faster than the distance:
    // the game's near plane is close by, so its edges are as wide as their materials say.
    const bool wornSoft = g.showEffects && g.worn && g.worn->anyShown([](const WornSet::Shown& s) {
        return s.on && s.model && (s.model->sprites.soft() || std::any_of(s.model->draws.begin(), s.model->draws.end(), [](const Draw& d) { return d.depthSlot >= 0; }));
    });
    if (g.readsDepth || wornSoft) zn = std::min(zn, zf * 0.02f);
    if (g.portrait.on) zn = std::min(zn, castlemist::extract::kPortraitNear);
    const float aspect = float(g.width) / float(g.height > 0 ? g.height : 1);
    bx::mtxProj(proj, bx::toDeg(2.0f * std::atan(g.halfTan)), aspect, zn, zf, bgfx::getCaps()->homogeneousDepth);
    proj[9] += g.shiftY;
    bx::mtxMul(viewProj, view, proj);
    GW2BGFX_TRACE(" frame viewport %dx%d near %g far %g two-sided %s time %s\n", g.width, g.height, zn, zf,
                  g.forceTwoSided ? "forced" : "per material", g.pinnedTime >= 0.0f ? "pinned" : "wall clock");

    float worldView[16];
    bx::mtxMul(worldView, g.world, view);

    // Park the model where the client parks its Equipment Preview: 10 000 units
    // down Z (gw2-preview-render.md, `translate(0, y, z*0.85 - 10000)`), with the
    // view taking the inverse so WorldView -- and every pixel of a shader that
    // does not read absolute world position -- is unchanged. The ones that do
    // read it need this: AMAT 543769's hologram fades out within ~24 units of
    // z = 0, which at the origin was the whole blade. Everything the shaders see
    // as world space (World, the skin palette, View, ViewProjection, the camera)
    // moves together; `worldView` above is already the parked product.
    float world[16];
    {
        float park[16], unpark[16], v[16];
        bx::mtxTranslate(park, 0.0f, 0.0f, -10000.0f);
        bx::mtxTranslate(unpark, 0.0f, 0.0f, 10000.0f);
        bx::mtxMul(world, g.world, park);
        bx::mtxMul(v, unpark, view);
        std::memcpy(view, v, sizeof view);
        bx::mtxMul(viewProj, view, proj);
    }
    const float parkedEye[3] = {eye[0], eye[1], eye[2] - 10000.0f};

    // GW2's shaders want the transpose of what bx builds: bx is row-vector
    // (`v * M`), GW2's HLSL multiplies `mul(M, v)`. Uploaded as bx builds them,
    // every vertex lands off screen.
    float viewProjT[16], worldT[16], worldViewT[16], viewT[16];
    bx::mtxTranspose(viewProjT, viewProj);
    bx::mtxTranspose(worldT, world);
    bx::mtxTranspose(worldViewT, worldView);
    // The SKINNED vertex shader asks for `View`, where the plain one asks for
    // `World` -- both at cbuffer offset 160. It was not in the fed set at all, so
    // a skinned draw got whatever was left in that register.
    bx::mtxTranspose(viewT, view);

    // ------------------------------------------------------------------
    // Pose the rig once for the whole frame. Every skinned draw reads the same
    // per-bone result and only differs in which slots it picks out of it.
    //
    // The palette is WORLD-space, not model-space. GW2's skinned vertex shader
    // declares no `World` and no `WorldView` -- only `View` and `ViewProjection`
    // (verified on the real shaders with `gw2bgfx_probe --skinned`). The object
    // transform is therefore baked into the bone matrices by the engine, and
    // there is no later stage that could apply it.
    //
    // That is why a model-space palette made the view unrotatable: the trackball
    // lives in `g.world`, the skinned shader never reads it, so skinned geometry
    // ignored the mouse entirely -- animating or not. Note the consequence for
    // the bind pose too: `InverseBind * BindWorld` is identity, so a bind-pose
    // slot must upload `world`, NOT identity.
    // ------------------------------------------------------------------
    const bool clipOn = g.clipIndex >= 0 && g.clipIndex < (int)g.clips.size();
    // Character mode poses the rig even with no clip (bind): a socketed item takes its
    // place from the socket's posed matrix.
    const bool aims = (g.aim.on() && g.aim.can_aim()) || g.aim.active();
    const bool mixed = g.mix.on() && g.mix.pose().size() == g.poseBones.size();
    const bool byHand = !g.handPose.empty() && g.handPose.size() == g.poseBones.size();
    const bool stands = g.stand.on() || g.stand.active();
    const bool posed = (clipOn || mixed || byHand || g.characterMode || aims || stands || g.billboards.any() || (g.springs.any() && castlemist::render::springs_swing())) && !g.poseBones.empty();
    g.rigPosed = posed;
    float clipT = g.animTime;   // the playhead: poses the rig and drives the clip's material state
    if (clipOn) {
        const castlemist::granny::Anim& clip = g.clips[g.clipIndex];
        if (g.playing) {
            const double now = clockMs();
            if (g.lastTickMs != 0 && now > g.lastTickMs) {
                g.animTime += float(now - g.lastTickMs) * 0.001f * g.speed;
                if (!mixed) g.groundPass.play(g.clipIndex, (now - g.lastTickMs) * 0.001 * g.speed);
            }
            g.lastTickMs = now;
            // Playing wraps, so a clip loops instead of freezing on its last key.
            // granny_anim.hpp's sampler replicates boundary knots and does not loop
            // by itself -- that is a playback decision, not a curve one. Wrapped in
            // place (as the Shader view does), so a pause keeps a time inside the clip.
            if (!g.run.on() && clip.duration > 1e-6f && g.animTime > clip.duration) g.animTime = std::fmod(g.animTime, clip.duration);
            if (g.run.on()) {
                const castlemist::render::ClipStep s = castlemist::render::step_clip_run(g.run, g.animTime, animation_duration);
                if (s.clip != g.clipIndex) showClip(s.clip);
                g.animTime = s.time;
                if (s.ended) g.playing = false;
            }
        }
        // A scrubbed time is held in range: its end (the last key) stays reachable.
        clipT = std::clamp(g.animTime, 0.0f, std::max(g.clips[g.clipIndex].duration, 0.0f));
    }
    updateShapes(clipOn ? &g.clips[g.clipIndex] : nullptr, clipT);
    if (byHand) g.pose = g.handPose;
    else if (mixed) g.pose = g.mix.pose();
    else if (posed && !clipOn && !g.characterMode && !aims) {   // only to turn what faces the camera: the rest stays on the skin's bind
        g.pose.resize(g.poseBones.size());
        for (size_t i = 0; i < g.pose.size(); ++i) g.pose[i] = castlemist::extract::bind_pose(g.poseBones[i].invWorld);
    } else if (posed)
        castlemist::granny::composePose(g.poseBones, clipOn ? &g.clips[g.clipIndex] : nullptr, clipT, g.pose,
                                        clipOn ? &g.trackByName : nullptr);
    // The client's order: the feet, the look, the legs of a creature with many. A character's own shape
    // moves its feet, so they are put on the ground after it. What swings hangs on the pose before the shape.
    const bool ownShape = !g.shapeLocal.empty();
    const int standClip = clipOn && !mixed ? g.clipIndex : -1;
    if (posed && stands && !byHand && !ownShape) standOnGround(standClip);
    if (posed && aims && !byHand) lookAtCamera(eye, clipOn);
    if (posed && stands && !byHand && !ownShape) g.stand.apply_chains(g.pose);
    castlemist::extract::SpringFrame swung;
    if (swings()) swung.seconds = swingSeconds();
    if (byHand) g.springState.clear();   // a pose made by hand holds
    else if (posed) {
        std::vector<castlemist::extract::SpringClip> playing;
        if (mixed) playing = castlemist::extract::spring_clips(g.mix);
        else if (clipOn) playing = {{&g.clips[g.clipIndex], clipT, 1.0f}};
        castlemist::extract::SpringFrame own = swung;
        own.clips = playing.data();
        own.clip_count = playing.size();
        swing(g.springs, g.springState, g.pose, own);
    }
    // The sockets of the pieces in view: a hidden coat holds nothing out.
    std::vector<mdl::BoneOffset> pushes;
    for (size_t pi = 1; posed && pi < g.parts.size(); ++pi)
        if (!g.parts[pi].pushes.empty() && std::any_of(g.draws.begin(), g.draws.end(), [&](const Draw& d) { return d.part == (int)pi && !d.userHidden; }))
            mdl::join_bone_offsets(pushes, g.parts[pi].pushes, [](uint64_t bone) -> const float* {
                for (const mdl::Bone& b : g.skel.bones)
                    if (castlemist::is_gear_socket(b.name) && mdl::tokenizeBoneName(b.name) == bone) return b.localPos;
                return nullptr;
            });
    std::vector<castlemist::granny::PoseXform> socketPose;
    if (!pushes.empty()) {
        socketPose = g.pose;
        pushSockets(g.poseBones, pushes, socketPose);
        shapePose(g.poseBones, g.shapeLocal, g.shapePlace, socketPose);
    }
    if (posed) shapePose(g.poseBones, g.shapeLocal, g.shapePlace, g.pose);
    if (posed && stands && !byHand && ownShape) {
        const std::vector<castlemist::granny::PoseXform> before = pushes.empty() ? decltype(g.pose){} : g.pose;
        standOnGround(standClip);
        g.stand.apply_chains(g.pose);
        if (!pushes.empty()) carrySockets(before, g.pose, socketPose);
    }
    // Bones that turn to the camera, last of all. The trackball turns the model, so from the model's side
    // (up is -Z) it is the camera that goes round it: its axes, +Z ahead and +Y up here, taken back.
    castlemist::extract::BillboardView facing;
    if (g.billboards.any() || g.worn || std::any_of(g.parts.begin(), g.parts.end(), [](const Part& p) { return p.billboards.any(); })) {
        const float* m = g.world;
        const float ahead[3] = {m[2], m[6], m[10]}, camUp[3] = {m[1], m[5], m[9]};
        facing = castlemist::extract::billboard_view(ahead, camUp);
        if (posed) g.billboards.turn(g.pose, facing);
    }
    const std::vector<castlemist::granny::PoseXform>& sockets = pushes.empty() ? g.pose : socketPose;
    const bool shaped = posed && g.shapeSkin.size() == g.pose.size();
    // A bone's skinning matrix, with the character's shape when the bone is the character's.
    auto boneMatrix = [&](const std::vector<castlemist::granny::PoseBone>& bones,
                          const std::vector<castlemist::granny::PoseXform>& pose, int bone, float out[16]) {
        if (!shaped || &pose != &g.pose || !bones[(size_t)bone].invWorld)
            return castlemist::granny::skinMatrix(bones[(size_t)bone], pose[(size_t)bone], out);
        float inBone[16], row[16];
        bx::mtxMul(inBone, bones[(size_t)bone].invWorld, g.shapeSkin[(size_t)bone].data());
        poseRow(pose[(size_t)bone], row);
        bx::mtxMul(out, inBone, row);
    };
    // Each socketed part's world (row-vector, parked like `world`): its model carried
    // onto the socket's posed matrix through its grip (render/character_rig.h), and its
    // own rig posed by its Drawn / Stowed clip, or bind.
    stepWorn(clipOn);
    std::vector<std::array<float, 16>> partWorld(g.parts.size());
    std::vector<char> attached(g.parts.size(), 0);
    for (size_t pi = 1; pi < g.parts.size(); ++pi) {
        Part& part = g.parts[pi];
        const castlemist::granny::Anim* clip = part.hasClip ? &part.clip : nullptr;
        const std::unordered_map<std::string, int>* tracks = &part.trackByName;
        float pt = clip && clip->duration > 1e-6f ? std::fmod(std::max(clipT, 0.0f), clip->duration) : 0.0f;
        if (part.motion >= 0 && g.worn) {
            const castlemist::extract::WornPlay::At at = g.worn->play.motion((size_t)part.motion);
            clip = at.clip >= 0 && (size_t)at.clip < part.motionTracks.size() ? &part.live->motions.front().clips[(size_t)at.clip] : nullptr;
            if (clip) tracks = &part.motionTracks[(size_t)at.clip];
            pt = at.time;
        }
        if (!part.poseBones.empty()) castlemist::granny::composePose(part.poseBones, clip, pt, part.pose, clip ? tracks : nullptr);
        const castlemist::extract::SpringClip worn{clip, pt, 1.0f};
        castlemist::extract::SpringFrame own = swung;
        own.clips = &worn;
        own.clip_count = clip ? 1 : 0;
        if (part.springBone >= 0 && posed && part.springBone < (int)g.pose.size()) {   // a cape: placed as its draws are (drawBone)
            float onBody[16], place[16];
            boneMatrix(g.poseBones, g.pose, part.springBone, onBody);
            if (part.align) bx::mtxMul(place, part.align->data(), onBody);
            else std::memcpy(place, onBody, sizeof place);
            own.placement = place;
            swing(part.springs, part.springState, part.pose, own);
        }
        if (part.socket < 0 || !posed || part.socket >= (int)g.pose.size()) continue;
        float socketRow[16], onSocket[16];
        poseRow(sockets[(size_t)part.socket], socketRow);
        for (int k = 0; k < 12; ++k) socketRow[k] *= g.gearSize;   // as the Ripper's size_sockets()
        const float* inverseGrip = part.grip >= 0 && part.grip < (int)part.poseBones.size()
                                       ? part.poseBones[(size_t)part.grip].invWorld
                                       : nullptr;
        castlemist::render::character::socket_matrix(inverseGrip, socketRow, onSocket);
        if (part.springs.any()) {   // the character's own movement swings them too
            own.placement = onSocket;
            swing(part.springs, part.springState, part.pose, own);
        }
        if (part.billboards.any()) part.billboards.turn(part.pose, castlemist::extract::billboard_in(facing, onSocket));
        bx::mtxMul(partWorld[pi].data(), onSocket, world);
        attached[pi] = 1;
    }
    if (g.riders) {
        RiderSet& r = *g.riders;
        const double now = clockMs();
        if (r.tickMs != 0 && g.pinnedTime < 0.0f) r.seconds += std::clamp((now - r.tickMs) * 0.001, 0.0, 0.25) * g.speed;
        r.tickMs = now;
        std::vector<castlemist::granny::PoseXform> still;
        if (!posed)
            for (const castlemist::granny::PoseBone& b : g.poseBones) still.push_back(castlemist::extract::bind_pose(b.invWorld));
        castlemist::extract::RiderHost host;
        host.bones = &g.poseBones;
        host.pose = posed ? &g.pose : &still;
        host.clips = &g.clips;
        host.clip = clipOn ? g.clipIndex : -1;
        host.time = clipT;
        host.playing = g.playing;
        host.mix = mixed ? &g.mix : nullptr;
        host.seconds = r.seconds;
        r.stage->step(host);
        for (size_t i = 0; i < r.world.size(); ++i) {
            float place[16];
            castlemist::extract::row_matrix(r.stage->riders()[i].at, place);
            bx::mtxMul(r.world[i].data(), place, world);
        }
    }
    if (const auto by = g.groundPass.take(); by[0] != 0.0f || by[1] != 0.0f) {   // what effects left behind stays with the ground
        g.effects.drift(by[0], by[1]);
        if (g.worn)
            for (WornSet::Shown& s : g.worn->shown)   // these run in the character's space, too
                if (s.run) s.run->drift({by[0], by[1], 0.0f});
    }
    {
        const double now = clockMs();
        const double gone = g.pinnedTime >= 0.0f ? 1.0 / 60 : g.bodyTickMs > 0 ? (now - g.bodyTickMs) * 0.001 : 0.0;
        g.bodyTickMs = now;
        g.came = g.clipWay.at(clipOn ? g.clipIndex : -1, clipOn ? clipT : 0.0f, clipOn && g.playing ? gone * g.speed : 0.0);
        if (g.mix.on()) g.came = gone > 0.25 ? castlemist::fxsim::Came::Put : castlemist::fxsim::Came::Moving;   // it has no one playhead
    }
    if (posed) placeWorn(world, facing);
    // The one being drawn beside the model, a rider or an armor's effect; null = the model itself.
    struct GuestNow {
        const Part* part;
        const float* world;
        const std::vector<castlemist::granny::PoseXform>* pose;
        const std::vector<State::ClipMat>* clipMats;
        float strength = 1;   ///< of an effect that fades. What is see-through by itself stays as it is until the end
    };
    const GuestNow* guest = nullptr;
    // Each clip-animated material's state at the playhead, evaluated once here for all of its
    // draws, and only when the clip or the playhead moved since the last frame (orbiting and
    // effect repaints keep the cached frame).
    {
        const int clipNow = clipOn ? g.clipIndex : -1;
        const float clipTNow = clipOn ? clipT : 0.0f;
        for (State::ClipMat& cm : g.clipMats) {
            if (cm.frameClip == clipNow && cm.frameTime == clipTNow) continue;
            const auto before = cm.frameClip == -2 ? cm.plan.rest : cm.frame;
            castlemist::extract::eval_clip_material(cm.plan, g.clipUvs, g.clipConsts, clipNow, clipTNow, cm.frame);
            if (!(cm.frame == before)) g.clipFramesMoved = true;
            cm.frameClip = clipNow;
            cm.frameTime = clipTNow;
        }
    }

    // Scratch for one draw's palette, reused across draws and frames.
    std::vector<float> palette;

    g.vis.update(clipOn ? g.clipIndex : -1, clipOn ? clipT : 0.0f);
    if (g.showEffects) {
        const double now = clockMs();
        // A gap between frames (a drag, a hidden window) is not played through in one jump.
        // With the clock pinned every frame is one 60th, so a test's frames repeat.
        const float gone = g.pinnedTime >= 0.0f ? 1.0f / 60.0f : g.effectsTickMs ? float(now - g.effectsTickMs) * 0.001f : 0.0f;
        g.effectsTickMs = now;
        g.effects.set_air(!clipOn && !g.mix.on());
        g.effects.step(std::min(gone, 0.05f) * g.speed, g.vis, posed && g.pose.size() == g.poseBones.size() ? &g.pose : nullptr,
                       std::exchange(g.effectsLate, false) ? castlemist::fxsim::Came::Put : g.came, gone * g.speed);
    } else {
        g.effectsLate = true;
    }
    // Glass samples the opaque scene behind it, and a soft edge how far it is: drawn first, into
    // the copy's own target, and only when something on screen reads it.
    const auto shown = [](int Draw::*slot) {
        return std::any_of(g.draws.begin(), g.draws.end(), [&](const Draw& d) { return d.*slot >= 0 && drawShown(d); }) ||
               (g.worn && g.worn->anyShown([&](const WornSet::Shown& s) {
                    return s.on && s.model && std::any_of(s.model->draws.begin(), s.model->draws.end(), [&](const Draw& d) { return d.*slot >= 0 && !d.hidden; });
                }));
    };
    const bool glassShown = shown(&Draw::sceneSlot), softShown = shown(&Draw::depthSlot);
    const bool wornSprites = g.worn && g.worn->anyShown([](const WornSet::Shown& s) { return s.on && s.run && s.model->sprites.soft(); });
    const bool softEffects = g.showEffects && (g.effects.reads_depth() || wornSprites);
    const bool sceneCopy = (glassShown || softShown || softEffects) && ensureSceneTarget();
    const bool sceneDepth = sceneCopy && softShown && ensureDepthTarget();
    // What of a character lies on the ground reads it there, though nobody draws it: as in worn_view.cpp.
    float ground[4] = {0, 0, 0, 0};
    const bool onGround = sceneDepth && g.worn && g.worn->anyShown([](const WornSet::Shown& s) {
        return s.on && s.model && std::any_of(s.model->draws.begin(), s.model->draws.end(), [](const Draw& d) { return d.depthSlot >= 0 && !d.hidden; });
    });
    if (onGround) {
        castlemist::render::Mat4 body;
        bx::mtxMul(body.m, worldView, proj);
        castlemist::render::ground_in_depth(g.stand.ground(), body, ground);
    }

    // The wind of this moment. It blows in the model's space, so turning the view leaves a plant's bend as it is.
    if (plantsMoving()) {
        const double now = clockMs();
        if (g.windTickMs > 0) g.windSeconds += std::min((now - g.windTickMs) * 0.001, 0.1);
        g.windTickMs = now;
    } else g.windTickMs = 0;
    const double windSeconds = g.pinnedTime >= 0.0f ? double(g.pinnedTime) : g.windSeconds;
    castlemist::world::WindNow windNow = castlemist::world::wind_at(castlemist::render::kLightWind, windSeconds);
    const std::array<float, 3> blows = {windNow.dir[0], windNow.dir[1], windNow.dir[2]};
    for (int k = 0; k < 3; ++k) windNow.dir[k] = blows[0] * g.world[k] + blows[1] * g.world[4 + k] + blows[2] * g.world[8 + k];
    const castlemist::render::PlantCB wind = castlemist::render::plant_wind(windNow, windSeconds);

    // Submits one draw to @p viewId, with the state bits of @p keepState only.
    auto submitDraw = [&](const Draw& d, bgfx::ViewId viewId, uint64_t keepState) {
        // The world, rig and pose this draw follows: a socketed part's own, or the model's.
        const bool onSocket = guest || (d.part > 0 && (size_t)d.part < attached.size() && attached[(size_t)d.part]);
        const Part* own = guest ? guest->part : onSocket ? &g.parts[(size_t)d.part] : nullptr;
        const float* dWorld = guest ? guest->world : onSocket ? partWorld[(size_t)d.part].data() : world;
        const std::vector<castlemist::granny::PoseBone>& dBones = own ? own->poseBones : g.poseBones;
        const std::vector<castlemist::granny::PoseXform>& dPose =
            guest ? *guest->pose : own ? own->pose : g.pose;
        const bool dPosed = own ? !dPose.empty() : posed;
        // The matrix of the draw's bone @p bone, behind its binding slot @p slot: a back item on the body is
        // posed by its own bone first (Draw::ownSlots), then put where this body is (Part::align).
        auto drawBone = [&](int bone, size_t slot, float out[16]) {
            boneMatrix(dBones, dPose, bone, out);
            if (own || d.part <= 0) return;
            const Part& item = g.parts[(size_t)d.part];
            const auto before = [&](const float* m) {
                float both[16];
                bx::mtxMul(both, m, out);
                std::memcpy(out, both, sizeof both);
            };
            if (item.align) before(item.align->data());
            const int mine = slot < d.ownSlots.size() ? d.ownSlots[slot] : -1;
            if (mine < 0 || (size_t)mine >= item.pose.size() || item.pose.size() != item.poseBones.size()) return;
            float first[16];
            castlemist::granny::skinMatrix(item.poseBones[(size_t)mine], item.pose[(size_t)mine], first);
            before(first);
        };
        // --------------------------------------------------------------
        // This draw's own world matrix.
        //
        // The engine has one per SURFACE, not one per model: BgfxDraw_MeshDrawLoop
        // copies `surface->transform` (surface+8) into the draw context, and
        // BgfxShader_BindUniforms feeds that as `World`. For a rigid attach the
        // engine has already folded the attach bone's animated matrix into it.
        //
        // Same row-vector chain as a palette slot -- bindPos * InverseBind *
        // AnimatedWorld * world -- so an unposed or unattached draw falls back
        // to plain `g.world` and nothing moves.
        // --------------------------------------------------------------
        // The draw's clip-driven values (TexTransform<n>A/B, animated constants), or null.
        const std::vector<State::ClipMat>& clipMats = guest && guest->clipMats ? *guest->clipMats : g.clipMats;
        const castlemist::extract::ClipMaterialFrame* clipFrame =
            d.clipMat >= 0 && d.clipMat < (int)clipMats.size() ? &clipMats[(size_t)d.clipMat].frame : nullptr;

        float drawWorldT[16], drawWorldViewT[16];
        if (dPosed && d.rigidBone >= 0 && d.rigidBone < (int)dPose.size()) {
            float sk[16], dw[16], dwv[16];
            drawBone(d.rigidBone, 0, sk);
            bx::mtxMul(dw, sk, dWorld);
            bx::mtxMul(dwv, dw, view);
            bx::mtxTranspose(drawWorldT, dw);
            bx::mtxTranspose(drawWorldViewT, dwv);
        } else if (onSocket) {
            float dwv[16];
            bx::mtxMul(dwv, dWorld, view);
            bx::mtxTranspose(drawWorldT, dWorld);
            bx::mtxTranspose(drawWorldViewT, dwv);
        } else {
            std::memcpy(drawWorldT, worldT, sizeof drawWorldT);
            std::memcpy(drawWorldViewT, worldViewT, sizeof drawWorldViewT);
        }

        // A plant takes its own moment from where it stands: kPlantPlace, for the camera that sees it there.
        const bool sways = !guest && swaying(d);
        float plantVpT[16], plantViewT[16], plantEye[4] = {0, 0, 0, 1};
        if (sways) {
            float away[16], there[16];
            const float* at = castlemist::render::kPlantPlace;
            const float by[3] = {at[0] - drawWorldT[3], at[1] - drawWorldT[7], at[2] - drawWorldT[11]};
            bx::mtxTranslate(away, -by[0], -by[1], -by[2]);
            bx::mtxMul(there, away, viewProj);
            bx::mtxTranspose(plantVpT, there);
            bx::mtxMul(there, away, view);
            bx::mtxTranspose(plantViewT, there);
            for (int k = 0; k < 3; ++k) drawWorldT[4 * k + 3] = at[k], plantEye[k] = parkedEye[k] + by[k];
        }

        if (g.trace) {
            const bool split = g.forceTwoSided && d.pairedIndexCount > 0 && bgfx::isValid(d.ibSplit);
            const bool allPaired = g.forceTwoSided && d.pairedIndexCount > 0 && !split;
            const uint64_t st = g.forceTwoSided && !allPaired ? d.stateTwoSided : d.state;
            traceWrite(" submit view 0 mesh %u material %u pass %u state 0x%016llX write 0x%llX depth 0x%llX"
                       " cull 0x%llX blend 0x%llX equation 0x%llX alpha ref %llu%s\n",
                       d.meshIndex, d.materialIndex, d.passIndex, (unsigned long long)st,
                       (unsigned long long)(st & BGFX_STATE_WRITE_MASK),
                       (unsigned long long)(st & BGFX_STATE_DEPTH_TEST_MASK),
                       (unsigned long long)(st & BGFX_STATE_CULL_MASK),
                       (unsigned long long)(st & BGFX_STATE_BLEND_MASK),
                       (unsigned long long)(st & BGFX_STATE_BLEND_EQUATION_MASK),
                       (unsigned long long)((st & BGFX_STATE_ALPHA_REF_MASK) >> BGFX_STATE_ALPHA_REF_SHIFT),
                       split ? " (reversed pairs drawn with the material's own cull)" : "");
        }

        auto setAll = [&](const char* stage, const std::vector<BgfxBlobUniform>& list,
                          const std::vector<int16_t>& clipCodes) {
            for (size_t ui = 0; ui < list.size(); ++ui) {
                const BgfxBlobUniform& u = list[ui];
                if (u.isSampler()) {
                    // A pixel sampler with no texture bound, or a vertex sampler (this view binds none).
                    if (g.trace && (stage[0] == 'V' || std::none_of(d.textures.begin(), d.textures.end(),
                                                                    [&](const auto& t) { return t.first == u.regIndex; })))
                        traceWrite("  %s unresolved sampler %s slot %u\n", stage, u.name.c_str(), (unsigned)u.regIndex);
                    continue;
                }
                bgfx::UniformHandle h = uniformFor(u);
                if (!bgfx::isValid(h)) {
                    GW2BGFX_TRACE("  %s uniform %s byte %u has no handle\n", stage, u.name.c_str(), (unsigned)u.regIndex);
                    continue;
                }
                // Each branch below traces the value it picked (traceVec / traceMat).
                auto traceVec = [&](const char* source, const float* v) {
                    if (g.trace)
                        traceWrite("  %s %s byte %u %s (%g,%g,%g,%g)\n", stage, u.name.c_str(), (unsigned)u.regIndex,
                                   source, v[0], v[1], v[2], v[3]);
                };
                auto traceMat = [&](const char* source) {
                    GW2BGFX_TRACE("  %s %s byte %u %s\n", stage, u.name.c_str(), (unsigned)u.regIndex, source);
                };
                if (sways) {
                    const float* v = u.name == "ViewProjection"   ? plantVpT
                                     : u.name == "View"           ? plantViewT
                                     : u.name == "CameraPosition" ? plantEye
                                     : u.name == "Wind"           ? wind.wind
                                     : u.name == "WindGust"       ? wind.gust
                                     : u.name == "VegPara"        ? d.sway->v
                                                                  : nullptr;
                    if (v) {
                        bgfx::setUniform(h, v);
                        traceVec("wind", v);
                        continue;
                    }
                    if (u.name == "Time") {
                        const std::vector<float> t = castlemist::render::game_time(windSeconds);
                        bgfx::setUniform(h, t.data());
                        traceVec("wind time", t.data());
                        continue;
                    }
                }
                if (u.name == "ViewProjection") { bgfx::setUniform(h, viewProjT); traceMat("camera matrix"); continue; }
                if (u.name == "World")          { bgfx::setUniform(h, drawWorldT); traceMat("draw world matrix"); continue; }
                if (u.name == "WorldView")      { bgfx::setUniform(h, drawWorldViewT); traceMat("draw world-view matrix"); continue; }
                if (u.name == "View")           { bgfx::setUniform(h, viewT); traceMat("camera matrix"); continue; }
                // The engine's bone palette: `mat4 grbones[255]`, global param
                // index 115 (GrGetGlobalParamIndex, table at 0x141BF9660). Read
                // straight off the client's own embedded shaders, whose uniform
                // table records grbones as type 4 / num 255 / regCount 1020
                // (= 255 x 4 float4 rows) -- not inferred.
                //
                // Indexed by BONE-BINDING SLOT, not by rig bone; see
                // Draw::boneSlots. Only the slots this geoset uses are written,
                // and only as many entries as the shader declared: uploading the
                // full 255 when the shader asked for fewer would overrun its
                // constant buffer.
                if (u.name == "grbones") {
                    // Upload only the slots this geoset can actually address, not
                    // the declared 255. A vertex's GROUP index cannot exceed the
                    // geoset's own binding count -- verified across every mesh of
                    // fileIds 1634661/562804/904350, and the invariant the engine
                    // itself leans on when it drops GR_FVF_GROUP past 255.
                    //
                    // Real geosets use 2..55 slots, so sending 255 mat4s meant
                    // ~16 KB per draw per frame of matrices no shader would ever
                    // read -- around 147 KB a frame on a 9-draw model, every
                    // frame, while the UI thread was already the bottleneck.
                    const uint16_t cap = std::max<uint8_t>(1, u.num);
                    const size_t n = std::min<size_t>(d.boneSlots.size(), cap);
                    const uint16_t num = (uint16_t)std::max<size_t>(1, n);
                    palette.assign((size_t)num * 16, 0.0f);
                    for (size_t s = 0; s < (size_t)num; ++s) {
                        float* m = palette.data() + s * 16;
                        const int bone = (s < n) ? d.boneSlots[s] : -1;
                        // Row-vector chain: bindPos * InverseBind * AnimatedWorld
                        // * world == render space. An unposed or unresolved slot
                        // contributes identity for the first two, leaving `world`
                        // -- which is exactly what keeps a bind-pose skinned mesh
                        // under the trackball instead of pinned in place.
                        float combined[16];
                        if (!dPosed || bone < 0 || bone >= (int)dPose.size()) {
                            std::memcpy(combined, dWorld, sizeof combined);
                            if (sways) std::copy_n(castlemist::render::kPlantPlace, 3, combined + 12);
                        } else {
                            float sk[16];
                            drawBone(bone, s, sk);
                            bx::mtxMul(combined, sk, dWorld);
                        }
                        // Transposed last, because GW2's HLSL multiplies
                        // mul(M, v) -- the same reason World/ViewProjection go up
                        // transposed above.
                        bx::mtxTranspose(m, combined);
                    }
                    bgfx::setUniform(h, palette.data(), num);
                    GW2BGFX_TRACE("  %s grbones byte %u palette of %u (%s)\n", stage, (unsigned)u.regIndex, (unsigned)num,
                                  posed ? "posed" : "bind pose");
                    continue;
                }
                if (onGround && u.name == "WorldViewProjectionInv") {   // not transposed: model_renderer.cpp
                    castlemist::render::Mat4 there;
                    float dwv[16];
                    bx::mtxTranspose(dwv, drawWorldViewT);
                    bx::mtxMul(there.m, dwv, proj);
                    bgfx::setUniform(h, castlemist::render::inverse(there).m);
                    traceMat("back from the picture");
                    continue;
                }
                if (onGround && u.name == "TexelOffset") {
                    const float v[4] = {0, 0, 1, 0};
                    bgfx::setUniform(h, v);
                    traceVec("on a ground", v);
                    continue;
                }
                if (u.name == "CameraPosition") {
                    const float v[4] = {parkedEye[0], parkedEye[1], parkedEye[2], 1.0f};
                    bgfx::setUniform(h, v);
                    traceVec("camera", v);
                    continue;
                }
                // (1/w, 1/h, near, far), reciprocals first -- see
                // gw2-engine-uniform-values.md. Left unset it was zero, which
                // zeroed every screen-space fetch and every soft-particle depth.
                if (u.name == "ScreenDims") {
                    const float sd[4] = {1.0f / float(g.width), 1.0f / float(g.height), zn, zf};
                    bgfx::setUniform(h, sd);
                    traceVec("viewport", sd);
                    continue;
                }
                if (u.name == "Time") {
                    const std::vector<float> v =
                        castlemist::render::game_time(g.pinnedTime >= 0.0f ? double(g.pinnedTime) : clockMs() * 0.001);
                    bgfx::setUniform(h, v.data());
                    traceVec(g.pinnedTime >= 0.0f ? "pinned time" : "frame time", v.data());
                    continue;
                }
                // A set that scrolls by itself, and by the clip on top. A = (1, 0, offU, 0), B = (0, 1,
                // offV, 0): the identity kEngineUniforms holds, moved (render/detail/game_uniforms.h
                // game_uv_transform_consts).
                if (d.scrolls && u.name.size() == 14 && u.name.starts_with("TexTransform") && !g.overrides.count(u.name)) {
                    const size_t n = size_t(u.name[12] - '0'), axis = u.name[13] == 'B';
                    if (n < d.scroll.size() && (d.scroll[n][0] != 0 || d.scroll[n][1] != 0)) {
                        const double now = g.pinnedTime >= 0.0f ? double(g.pinnedTime) : clockMs() * 0.001;
                        float off = castlemist::render::game_uv_scroll_offset(d.scroll[n][axis], now, 1.0f);
                        if (clipFrame && ui < clipCodes.size() && clipCodes[ui] >= 0) off += clipFrame->uvOffset[n][axis];
                        const float v[4] = {axis ? 0.0f : 1.0f, axis ? 1.0f : 0.0f, off, 0};
                        bgfx::setUniform(h, v);
                        traceVec("scrolling UV transform", v);
                        continue;
                    }
                }
                // The clip's value wins over a live edit and the material's own, as in the
                // Shader view (game_update_mat_cbs).
                if (clipFrame && ui < clipCodes.size() && clipCodes[ui] >= 0) {
                    const int code = clipCodes[ui];
                    if (code < 16) {
                        const int n = code & 7;
                        const float a[4] = {1, 0, clipFrame->uvOffset[n][0], 0};
                        const float b[4] = {0, 1, clipFrame->uvOffset[n][1], 0};
                        bgfx::setUniform(h, code < 8 ? a : b);
                        traceVec("clip UV transform", code < 8 ? a : b);
                        continue;
                    }
                    if ((size_t)(code - 16) < clipFrame->consts.size()) {
                        bgfx::setUniform(h, clipFrame->consts[(size_t)(code - 16)].value);
                        traceVec("clip constant", clipFrame->consts[(size_t)(code - 16)].value);
                        continue;
                    }
                }
                setUniformValue(h, u, d.matConsts);
                if (g.trace) {
                    // The source gw2bgfx_uniform_value took it from, in its own order.
                    const castlemist::render::Gw2bgfxUniformValue v = castlemist::render::gw2bgfx_uniform_value(
                        u.name, u.num, g.overrides, d.matConsts, engineUniforms());
                    const char* source = g.overrides.count(u.name)      ? "override"
                                         : d.matConsts.count(u.name)    ? "material"
                                         : engineUniforms().count(u.name) ? "engine default"
                                                                         : "UNRESOLVED (zeros)";
                    if (v.num > 1) traceWrite("  %s %s byte %u %s, %u elements\n", stage, u.name.c_str(),
                                              (unsigned)u.regIndex, source, (unsigned)v.num);
                    else traceVec(source, v.data);
                }
            }
        };
        setAll("VS", d.vsU, d.vsClip);
        setAll("PS", d.psU, d.psClip);

        for (size_t i = 0; i < d.textures.size(); ++i) {
            const uint8_t slot = d.textures[i].first;
            for (const auto& u : d.psU) {
                if (!u.isSampler() || u.regIndex != slot) continue;
                if (const bgfx::UniformHandle sh = uniformFor(u); bgfx::isValid(sh))
                    bgfx::setTexture(slot, sh, sceneCopy && slot == d.sceneSlot    ? g.sceneTex
                                               : sceneDepth && slot == d.depthSlot ? g.depthTex
                                               : onGround && slot == d.eyeSlot     ? g.texClear
                                                                                   : d.textures[i].second,
                                     slot < d.samplerFlags.size() ? d.samplerFlags[slot] : UINT32_MAX);
                break;
            }
        }

        const auto setState = [&](uint64_t state) {
            const auto weak = static_cast<uint32_t>(255 * (guest ? guest->strength : 1.0f) + 0.5f);
            const bool fades = weak < 255 && !(state & BGFX_STATE_BLEND_MASK);
            bgfx::setState(state | (fades ? BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_FACTOR, BGFX_STATE_BLEND_INV_FACTOR) : 0), weak * 0x01010101u);
        };
        if (d.part == 0 && d.meshIndex < g.shapedMeshes.size() && bgfx::isValid(g.shapedMeshes[d.meshIndex].vb))
            bgfx::setVertexBuffer(0, g.shapedMeshes[d.meshIndex].vb);
        else bgfx::setVertexBuffer(0, d.vb);
        if (!g.forceTwoSided || d.pairedIndexCount == 0 || !bgfx::isValid(d.ibSplit)) {
            // Not split: no pairs (forced two-sided as usual), or every triangle is
            // paired (the material's own cull for all of them).
            const bool allPaired = g.forceTwoSided && d.pairedIndexCount > 0;
            bgfx::setIndexBuffer(d.ib, 0, d.indexCount);
            setState((g.forceTwoSided && !allPaired ? d.stateTwoSided : d.state) & keepState);
            bgfx::submit(viewId, d.program, 0, BGFX_DISCARD_ALL);
            return;
        }
        // Forced two-sided, but GW2 already made these triangles double-sided with
        // a reversed copy: cull them as the client does, or both copies tie on
        // depth and the later one -- possibly the inward one -- wins. Keep the
        // vertex buffer, textures, uniforms and transform for the lone-triangle
        // half; only the index range and the state change.
        bgfx::setIndexBuffer(d.ibSplit, 0, d.pairedIndexCount);
        setState(d.state & keepState);
        bgfx::submit(viewId, d.program, 0, BGFX_DISCARD_INDEX_BUFFER);
        bgfx::setIndexBuffer(d.ibSplit, d.pairedIndexCount, d.indexCount - d.pairedIndexCount);
        setState(d.stateTwoSided & keepState);
        bgfx::submit(viewId, d.program, 0, BGFX_DISCARD_ALL);
    };

    // The riders' draws, before the model's: what of it is see-through goes over them.
    const auto submitRiders = [&](bgfx::ViewId viewId, uint64_t keepState, auto&& wanted) {
        if (!g.riders) return;
        for (size_t seat = 0; seat < g.riders->world.size(); ++seat) {
            const GuestNow now{&g.riders->part, g.riders->world[seat].data(), &g.riders->stage->riders()[seat].pose, nullptr};
            guest = &now;
            for (const uint32_t di : g.riders->order)
                if (const Draw& d = g.riders->draws[di]; !d.hidden && wanted(d)) submitDraw(d, viewId, keepState);
        }
        guest = nullptr;
    };
    // The meshes of the armor's effects, after the model's: they are glow, for the most part.
    const auto submitWorn = [&](bgfx::ViewId viewId, uint64_t keepState, auto&& wanted) {
        if (!g.worn) return;
        const size_t worn = g.worn->shown.size();
        for (size_t i = 0; i < worn + g.worn->left.size(); ++i) {
            WornSet::Shown& s = i < worn ? g.worn->shown[i] : g.worn->left[i - worn];
            if (!s.on || s.clip.over || s.model->draws.empty()) continue;
            EffectModel& m = *s.model;
            const int clip = s.clip.clip >= 0 ? g.worn->play.live()->effects[s.effect].clips[(size_t)s.clip.clip] : -1;
            for (State::ClipMat& cm : m.clipMats)
                castlemist::extract::eval_clip_material(cm.plan, m.model->animClipUvs, m.model->animClipConsts, clip, (float)s.clip.seconds, cm.frame);
            m.vis.update(clip, (float)s.clip.seconds);
            const GuestNow now{&m.part, s.world.data(), &s.pose, &m.clipMats, s.strength};
            guest = &now;
            for (const uint32_t di : m.order)
                if (const Draw& d = m.draws[di]; !d.hidden && m.vis.shown(d.meshIndex) && wanted(d)) submitDraw(d, viewId, keepState);
        }
        guest = nullptr;
    };

    if (sceneCopy) {
        // bgfx::reset forgets a view's target, so it is named on every frame.
        bgfx::setViewFrameBuffer(kSceneCopyView, g.sceneFb);
        bgfx::setViewRect(kSceneCopyView, 0, 0, uint16_t(g.width), uint16_t(g.height));
        bgfx::touch(kSceneCopyView);   // cleared even when nothing opaque is behind it
        auto trace = std::move(g.trace);   // the same draws are traced again below
        g.trace.reset();
        int copied = 0;
        submitRiders(kSceneCopyView, ~uint64_t(BGFX_STATE_WRITE_A), [](const Draw& d) { return d.laysDepth; });
        for (const uint32_t di : g.drawOrder)
            if (const Draw& d = g.draws[di]; d.laysDepth && drawShown(d)) {
                submitDraw(d, kSceneCopyView, ~uint64_t(BGFX_STATE_WRITE_A));
                ++copied;
            }
        submitWorn(kSceneCopyView, ~uint64_t(BGFX_STATE_WRITE_A), [](const Draw& d) { return d.laysDepth; });
        // The solid passes that lay no depth, for the glass alone: over the others, which are done.
        if (glassShown)
            for (const uint32_t di : g.drawOrder)
                if (const Draw& d = g.draws[di]; d.inSceneCopy && !d.laysDepth && drawShown(d)) {
                    submitDraw(d, kSceneCopyView, ~uint64_t(BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z));
                    ++copied;
                }
        if (ground[3] > 0 && bgfx::isValid(g_depthPass.stands)) {   // what stands before the ground, for what lies on it
            bgfx::setUniform(g_depthPass.ground, ground);
            bgfx::setVertexCount(3);
            bgfx::setState(BGFX_STATE_WRITE_A | BGFX_STATE_DEPTH_TEST_GREATER);
            bgfx::submit(kSceneCopyView, g_depthPass.stands, 0, BGFX_DISCARD_ALL);
        }
        g.trace = std::move(trace);
        GW2BGFX_TRACE(" scene copy (role 36) in view %u: %d opaque draws, alpha 0\n", (unsigned)kSceneCopyView, copied);
    }
    if (sceneDepth) {
        bgfx::setViewFrameBuffer(kSceneDepthView, g.depthFb);
        bgfx::setViewRect(kSceneDepthView, 0, 0, uint16_t(g.width), uint16_t(g.height));
        const float planes[4] = {zn, zf, kFarSceneDepth, 0};
        bgfx::setUniform(g_depthPass.planes, planes);
        bgfx::setUniform(g_depthPass.ground, ground);
        bgfx::setTexture(0, g_depthPass.sampler, g.sceneDepthTex);
        bgfx::setVertexCount(3);
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A);
        bgfx::submit(kSceneDepthView, g_depthPass.program, 0, BGFX_DISCARD_ALL);
        GW2BGFX_TRACE(" scene depth (role 35) in view %u: near %g far %g\n", (unsigned)kSceneDepthView, zn, zf);
    }
    // In State::drawOrder, which is the draw order (the view is Sequential): as bgfx's default
    // sort puts the draws on a fresh device.
    submitRiders(g.viewId, ~uint64_t(0), [](const Draw&) { return true; });
    for (const uint32_t di : g.drawOrder)
        if (drawShown(g.draws[di])) submitDraw(g.draws[di], g.viewId, ~uint64_t(0));
    submitWorn(g.viewId, ~uint64_t(0), [](const Draw&) { return true; });

    g.effectSprites = 0;
    if (g.showEffects) {
        // The model's box is not parked for them: `worldView` is the product either way.
        float mvp[16];
        bx::mtxMul(mvp, worldView, proj);
        SceneDepth behind;
        if (sceneCopy && softEffects) behind = {g.sceneDepthTex, zn, zf};
        g.effectSprites = g.effects.draw(g.viewId, worldView, mvp, behind);
        if (g.worn) {
            const auto axis = [&](int k, float sign) {   // the camera's axes in the character's space
                const castlemist::render::Vec3 v{worldView[k], worldView[4 + k], worldView[8 + k]};
                const float n = sign / std::max(std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z), 1e-6f);
                return castlemist::render::Vec3{v.x * n, v.y * n, v.z * n};
            };
            g.effectSprites += g.worn->prints.draw_sprites(g.viewId, mvp, {}, castlemist::render::print_sprites(g.worn->trail.prints()));
            // What was left behind lies on the ground, which goes on under the character.
            float back[16], moved[16];
            const std::array<float, 3>& drift = g.worn->trail.travelled();
            bx::mtxTranslate(back, drift[0], drift[1], drift[2]);
            bx::mtxMul(moved, back, mvp);
            for (const std::vector<WornSet::Shown>* all : {&g.worn->shown, &g.worn->left})
                for (const WornSet::Shown& s : *all)
                    if (s.on && s.run && s.run->live()) {
                        const bool left = all == &g.worn->left;
                        castlemist::render::SpriteSet sprites = s.run->sprites(axis(0, 1), axis(1, 1), axis(2, -1), castlemist::render::kSpriteIntensity);
                        if (left) castlemist::render::hide_below_ground(sprites, g.stand.ground(), drift);
                        castlemist::render::weaken(sprites, s.strength);
                        g.effectSprites += s.model->sprites.draw_sprites(g.viewId, left ? moved : mvp, behind, sprites);
                    }
        }
    }

    bgfx::frame();
    g.trace.reset();   // one frame per load or resize
}

// ============================================================================
// bake_model_textures -- see the header doc comment for the full rationale.
//
// Unlike castlemist::render's D3D11 "Shader" mode, this view's lighting comes
// entirely from fixed uniforms (kEngineUniforms' shRed/shGreen/shBlue/shSun...,
// the paper-doll studio rig) -- there is no screen-space deferred light-buffer
// lookup to keep coherent with a remapped UV-space "camera", because this view
// never reconstructs one in the first place. That removes an entire class of
// risk the D3D11 bake had: whatever the real shader computes from these fixed
// uniforms is exactly as valid in UV space as it is on screen.
// ============================================================================
namespace {

/// One render of a material into its atlas. BakeLight::None takes its colour from several,
/// each with lights of its own.
enum class BakeShot {
    Game,   ///< the live view's light
    Flat,   ///< the same white light from everywhere: no sun, no shine, no rim, no reflection
    Dark,   ///< no light at all: what is left glows by itself
    Mirror, ///< no light, a white reflection: how much of the colour the reflection takes away
};

bool declares(const Draw& d, std::string_view name) {
    auto has = [&](const std::vector<BgfxBlobUniform>& list) {
        return std::any_of(list.begin(), list.end(), [&](const auto& u) { return u.name == name; });
    };
    return has(d.psU) || has(d.vsU);
}

/// Whether light alone makes the colour of @p d. One that reads none (fire, a hologram) or shows
/// the scene behind it (bent glass: the scene is bound where LightBuffer's shaders have that
/// buffer) is not less its glow: all of it is its own colour. @p drawsScene false: the shader
/// reads the scene for a discard or an opacity alone, which is no colour of it.
bool litByLight(const Draw& d, bool drawsScene) {
    if (declares(d, "LightBuffer")) return true;
    const bool scene = std::any_of(d.textures.begin(), d.textures.end(), [&](const auto& t) {
        return t.second.idx == g.texLightBuf.idx && (drawsScene || t.first != d.sceneSlot);
    });
    return !scene && (declares(d, "shSunColor") || declares(d, "shRed"));
}

/// Whether @p d mixes the reflection in by a fixed amount, not by a constant of the material
/// (envcp, envcr, envptrb ...) that bakeShotValue can set to zero.
bool fixedReflection(const Draw& d) {
    const bool cube = std::any_of(d.textures.begin(), d.textures.end(),
                                  [](const auto& t) { return t.second.idx == g.texCube.idx; });
    return cube && std::none_of(d.psU.begin(), d.psU.end(), [](const auto& u) { return u.name.starts_with("env"); });
}

/// What @p shot binds to @p name instead of the draw's own value, or nothing.
std::optional<Vec4> bakeShotValue(BakeShot shot, const Draw& d, const std::string& name) {
    if (shot == BakeShot::Game) return std::nullopt;
    const float level = shot == BakeShot::Flat ? 1.0f : 0.0f;
    if (name == "shRed" || name == "shGreen" || name == "shBlue") return Vec4{{0, 0, 0, level}};
    if (name == "shSunColor") {
        const float sun = declares(d, "shRed") ? 0.0f : level; // some know no light but the sun
        return Vec4{{sun, sun, sun, sun}};
    }
    if (name == "LightBuffer" && shot != BakeShot::Flat) return Vec4{{0, 0, 1.0f / 128.0f, 128.0f}};
    // (dark, middle, bright): the curve that leaves the light as it is. A shader with a sun as
    // well (AMAT 33116) adds (n.sun / 2 + 1/2)^2 / 4 to it: 1/16 all over without a sun, a
    // false glow, so the curve is that much lower.
    const bool curveAndSun = declares(d, "CharLightCurve") && declares(d, "shSun");
    if (name == "shSun" && curveAndSun) return Vec4{{0, 0, 0, 0}};
    if (name == "CharLightCurve") {
        const float less = curveAndSun ? 1.0f / 16.0f : 0.0f;
        return Vec4{{-less, 0.5f - less, 1.0f - less, 0}};
    }
    // What is left of the lights' directions stays the plain table's: a colour without light must
    // not follow how the view is lit.
    if (name == "shSun" || name == "shSunData" || name == "BacklightDirection") return kEngineUniforms.at(name);
    if (name == "BacklightColor" || name == "specstr" || name.starts_with("env")) return Vec4{{0, 0, 0, 0}};
    if (name == "speccp" || name == "rimcp") {
        const auto it = d.matConsts.find(name); // the fourth is the exponent
        return Vec4{{0, 0, 0, it == d.matConsts.end() ? 1.0f : it->second.v[3]}};
    }
    return std::nullopt;
}

// Builds a copy of `src` with every vertex's POSITION replaced by its own
// TexCoord0 remapped to clip space, using bgfx's own pack/unpack so this works
// regardless of which concrete storage format (float, half, packed int) this
// geoset's layout happens to use for either attribute.
std::vector<uint8_t> make_uv_position_verts(const std::vector<uint8_t>& src, const bgfx::VertexLayout& layout) {
    std::vector<uint8_t> out = src;
    const uint16_t stride = layout.getStride();
    if (stride == 0) return out;
    const uint32_t count = static_cast<uint32_t>(src.size() / stride);
    for (uint32_t i = 0; i < count; ++i) {
        float uv[4];
        bgfx::vertexUnpack(uv, bgfx::Attrib::TexCoord0, layout, src.data(), i);
        const float pos[4] = {uv[0] * 2.0f - 1.0f, -(uv[1] * 2.0f - 1.0f), 0.5f, 1.0f};
        bgfx::vertexPack(pos, false, bgfx::Attrib::Position, layout, out.data(), i);
    }
    return out;
}

} // namespace

bool bake_model_textures(ModelPreview& model) {
    if (!usable() || g.draws.empty()) return false;

    // Group this view's own draws by MODL material index, so a material with
    // several geosets (common -- Jormag's hide materials span multiple) bakes
    // all of them into the same target.
    // In State::drawOrder: the bake view has no depth test, so the order decides which
    // triangle lands where two overlap, and it is the order the model view draws in.
    std::map<uint32_t, std::vector<const Draw*>> byMaterial;
    for (const uint32_t di : g.drawOrder)
        if (g.draws[di].passIndex == 0) byMaterial[g.draws[di].materialIndex].push_back(&g.draws[di]);

    // Snapshot every diffuseTex an in-use material references BEFORE any
    // baking starts. GW2 materials that share one diffuseTex are not
    // necessarily disjoint regions of a shared atlas -- several are unrelated
    // full-UV users of the same reusable base texture with DIFFERENT real
    // shading (this ship: materials 9/10/12/18 all point at one wood texture,
    // but at least one of them is a distinct "damaged plank" variant with its
    // own AMAT constants). An earlier version of this function merged every
    // material sharing a texture into one bake pass, which is only correct
    // for the atlas case; here it just changed WHICH wrong material's result
    // ended up covering the whole thing. Each material below instead gets its
    // own independent output texture (cloned from this pristine snapshot, not
    // from whatever an earlier material already baked into that slot), so two
    // materials that happen to reference the same source diffuse can never
    // contaminate each other's result.
    std::map<int, std::vector<uint8_t>> pristineRgba;
    for (const ModelMaterialCPU& mat : model.materials) {
        if (mat.diffuseTex < 0 || mat.diffuseTex >= static_cast<int>(model.textures.size())) continue;
        if (byMaterial.find(mat.index) == byMaterial.end()) continue;
        pristineRgba.try_emplace(mat.diffuseTex, model.textures[static_cast<size_t>(mat.diffuseTex)].rgba);
    }
    std::set<int> claimedTex;

    float identity[16];
    bx::mtxIdentity(identity);
    // World turns the normals to the lights' axes; ViewProjection takes the turn back out of the
    // positions, which are the texture's (as in bake_model_atlas).
    float worldT[16];
    bx::mtxTranspose(worldT, g.base);
    // A fixed, reasonable "camera" for whatever a shader reads CameraPosition
    // for (rim/fresnel terms) -- there is no real camera in a UV-space bake,
    // so this is inherently a best-effort choice, same limitation any static
    // texture bake has. Reuses this view's own load-time framing.
    const float camPos[4] = {g.centre[0], g.centre[1], g.centre[2] - g.radius * g.distMul, 1.0f};
    const float timeVal[4] = {0, 0, 0, 0};

    bool bakedAny = false;

    for (ModelMaterialCPU& mat : model.materials) {
        auto it = byMaterial.find(mat.index);
        if (it == byMaterial.end() || it->second.empty()) continue;
        if (mat.diffuseTex < 0 || mat.diffuseTex >= static_cast<int>(model.textures.size())) continue;

        int srcTex = mat.diffuseTex;
        int outTex = srcTex;
        if (!claimedTex.insert(srcTex).second) {
            // A previous material already claimed this texture slot: give this
            // one its own copy, starting from the pristine pre-bake pixels
            // (not from whichever material's bake happened to run first).
            ModelTextureCPU clone = model.textures[static_cast<size_t>(srcTex)];
            auto pr = pristineRgba.find(srcTex);
            if (pr != pristineRgba.end()) clone.rgba = pr->second;
            // Distinct from the original AND from any other clone of it: the
            // glTF writer's texture cache (GltfWriter::add_or_reuse_texture)
            // dedups purely by fileId, so a clone that kept the source's own
            // fileId got silently collapsed back into the SAME image at
            // export time -- every material this function worked so hard to
            // give its own bake ended up sharing whichever one wrote first.
            // The high bit marks this as synthetic; real archive fileIds
            // never set it, so this can't collide with one.
            clone.fileId = 0x80000000u | mat.index;
            outTex = static_cast<int>(model.textures.size());
            model.textures.push_back(std::move(clone));
            mat.diffuseTex = outTex;
            mat.surfaceTex = -1;
        }

        ModelTextureCPU& tex = model.textures[static_cast<size_t>(outTex)];
        if (tex.width <= 0 || tex.height <= 0) continue;

        const std::vector<const Draw*>& draws = it->second;

        const uint16_t w = static_cast<uint16_t>(tex.width), h = static_cast<uint16_t>(tex.height);

        bgfx::TextureHandle rt = bgfx::createTexture2D(w, h, false, 1, bgfx::TextureFormat::RGBA8, 0
            | BGFX_TEXTURE_RT
            | BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT | BGFX_SAMPLER_MIP_POINT
            | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
        bgfx::TextureHandle blitTex = bgfx::createTexture2D(w, h, false, 1, bgfx::TextureFormat::RGBA8, 0
            | BGFX_TEXTURE_BLIT_DST | BGFX_TEXTURE_READ_BACK
            | BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT | BGFX_SAMPLER_MIP_POINT
            | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
        if (!bgfx::isValid(rt) || !bgfx::isValid(blitTex)) {
            if (bgfx::isValid(rt)) bgfx::destroy(rt);
            if (bgfx::isValid(blitTex)) bgfx::destroy(blitTex);
            continue;
        }
        bgfx::FrameBufferHandle fb = bgfx::createFrameBuffer(1, &rt, false); // false: we destroy rt ourselves

        bgfx::setViewFrameBuffer(kBakeView, fb);
        bgfx::setViewRect(kBakeView, 0, 0, w, h);
        bgfx::setViewClear(kBakeView, BGFX_CLEAR_COLOR, 0x000000ff);
        // No depth test here, so the order decides which triangle lands: submit order, not
        // bgfx's default program-handle sort (gw2bgfx_order.h).
        bgfx::setViewMode(kBakeView, bgfx::ViewMode::Sequential);

        std::vector<bgfx::VertexBufferHandle> scratchVb; // destroyed after this texture's submits

        for (const Draw* dp : draws) {
            const Draw& d = *dp;
            if (!bgfx::isValid(d.program) || !bgfx::isValid(d.ib) || d.vertexBytes.empty()) continue;

            std::vector<uint8_t> uvVerts = make_uv_position_verts(d.vertexBytes, d.layout);
            const bgfx::Memory* vmem = bgfx::copy(uvVerts.data(), static_cast<uint32_t>(uvVerts.size()));
            bgfx::VertexBufferHandle uvVb = bgfx::createVertexBuffer(vmem, d.layout);
            if (!bgfx::isValid(uvVb)) continue;
            scratchVb.push_back(uvVb);

            // The bind pose (texturing is pose-independent), as this view's own unposed path.
            auto setAll = [&](const std::vector<BgfxBlobUniform>& list) {
                for (const auto& u : list) {
                    if (u.isSampler()) continue;
                    bgfx::UniformHandle uh = uniformFor(u);
                    if (!bgfx::isValid(uh)) continue;
                    if (u.name == "ViewProjection") { bgfx::setUniform(uh, g.base); continue; }
                    if (u.name == "World" || u.name == "WorldView") { bgfx::setUniform(uh, worldT); continue; }
                    if (u.name == "View") { bgfx::setUniform(uh, identity); continue; }
                    if (u.name == "grbones") {
                        const uint16_t cap = std::max<uint8_t>(1, u.num);
                        static std::vector<float> palette;
                        palette.assign(static_cast<size_t>(cap) * 16, 0.0f);
                        for (uint16_t s = 0; s < cap; ++s) std::memcpy(palette.data() + s * 16, worldT, 64);
                        bgfx::setUniform(uh, palette.data(), cap);
                        continue;
                    }
                    if (u.name == "CameraPosition") { bgfx::setUniform(uh, camPos); continue; }
                    if (u.name == "Time") { bgfx::setUniform(uh, timeVal); continue; }
                    setUniformValue(uh, u, d.matConsts);
                }
            };
            setAll(d.vsU);
            setAll(d.psU);

            for (size_t i = 0; i < d.textures.size(); ++i) {
                const uint8_t slot = d.textures[i].first;
                for (const auto& u : d.psU) {
                    if (!u.isSampler() || u.regIndex != slot) continue;
                    if (const bgfx::UniformHandle sh = uniformFor(u); bgfx::isValid(sh))
                        bgfx::setTexture(slot, sh, d.textures[i].second,
                                         slot < d.samplerFlags.size() ? d.samplerFlags[slot] : UINT32_MAX);
                    break;
                }
            }

            bgfx::setVertexBuffer(0, uvVb);
            bgfx::setIndexBuffer(d.ib, 0, d.indexCount);
            // Keep this material's real write mask and blend function (an
            // effect that masks off a channel, or blends, must still do so
            // here), but strip depth test/write and culling: there is no
            // meaningful "camera depth" or front/back facing once geometry has
            // been remapped into UV space, and every triangle must land
            // regardless of the winding that remap produces.
            const uint64_t bakeState =
                (g.forceTwoSided ? d.stateTwoSided : d.state) &
                ~(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_MASK | BGFX_STATE_CULL_MASK);
            bgfx::setState(bakeState);
            bgfx::submit(kBakeView, d.program, 0, BGFX_DISCARD_ALL);
        }

        bgfx::blit(kBakeBlitView, blitTex, 0, 0, rt);
        std::vector<uint8_t> cpuBuf(static_cast<size_t>(w) * h * 4);
        uint32_t readyFrame = bgfx::readTexture(blitTex, cpuBuf.data());

        // readTexture's result lands some frames after this call, gated on the
        // frame counter bgfx::frame() returns (see bgfx's own picking example,
        // tools/../examples/30-picking) -- not available immediately. This
        // view's own reset flags keep everything on the calling thread
        // (BGFX_CONFIG_MULTITHREADED=0), so a small bounded number of frame()
        // calls is enough rather than an unbounded wait.
        uint32_t frameNum = bgfx::frame();
        for (int guard = 0; frameNum < readyFrame && guard < 8; ++guard) frameNum = bgfx::frame();

        for (bgfx::VertexBufferHandle vb : scratchVb) bgfx::destroy(vb);
        bgfx::destroy(fb);
        bgfx::destroy(rt);
        bgfx::destroy(blitTex);

        // Keep the source diffuse's own alpha (coverage/cutout mask): the bake
        // captures RGB shading, but the real alpha-test channel is exactly
        // what it always was.
        for (size_t p = 3; p + 1 <= cpuBuf.size() && p < tex.rgba.size(); p += 4) cpuBuf[p] = tex.rgba[p];

        tex.rgba = std::move(cpuBuf);
        mat.normalTex = -1; // already baked in; exporting it again would double-apply normal mapping
        bakedAny = true;
    }

    return bakedAny;
}

namespace {

// Packs one attribute of a GPU vertex from a plain float[4], reading the
// target format (and whether it needs [-1,1]/[0,1]-normalized scaling) off
// the layout itself -- so this works unmodified whether the geoset's real FVF
// stores an attribute as float, half or a normalized byte. A no-op when
// `layout` doesn't carry the attribute at all (e.g. a mesh with fewer UV
// channels than another geoset sharing the same material).
void packAttr(void* data, uint32_t index, bgfx::Attrib::Enum attr, const bgfx::VertexLayout& layout,
              const float v[4]) {
    if (!layout.has(attr)) return;
    uint8_t num;
    bgfx::AttribType::Enum type;
    bool normalized, asInt;
    layout.decode(attr, num, type, normalized, asInt);
    bgfx::vertexPack(v, normalized, attr, layout, data, index);
}

} // namespace

bool bake_model_atlas(ModelPreview& model, uint32_t resolution, const std::set<uint32_t>* onlyMaterials, BakeLight light,
                      const BakeHost& host) {
    // What reads `g` or calls bgfx goes through here; all else runs on this thread and its helpers.
    auto onWindow = [&](const std::function<void()>& piece) {
        if (host.on_window) return host.on_window(piece);
        piece();
        return true;
    };
    auto stopped = [&] { return host.cancel && host.cancel->load(); };

    // What the work off the window's thread needs of the loaded draws. `draw` itself is only
    // read in onWindow().
    struct DrawInfo {
        const Draw* draw;
        uint32_t materialIndex, meshIndex, fvf, passIndex;
        uint32_t slot;   ///< the mesh's place in the file, or its cloth part number (State::vis)
        uint64_t state;
        bgfx::VertexLayout layout;
        bool packedFrame, hasProgram;
    };
    std::vector<DrawInfo> draws;
    float identity[16], viewProjT[16], worldT[16];
    float camDist = 0.0f;
    uint32_t maxSize = 0;
    // The reflections BakeLight::None binds for the grey one: none, and white. The shaders divide
    // the reflection's rgb by its alpha, but read the light it also gives off without: so white
    // is 1 / 1, next to no light.
    bgfx::TextureHandle cubeBlack = BGFX_INVALID_HANDLE, cubeWhite = BGFX_INVALID_HANDLE;
    const bool begun = onWindow([&] {
        if (!usable()) return;
        for (const Draw& d : g.draws)
            draws.push_back({&d, d.materialIndex, d.meshIndex, d.fvf, d.passIndex, g.vis.slot(d.meshIndex), d.state, d.layout, d.packedFrame,
                             bgfx::isValid(d.program)});
        if (draws.empty()) return;
        bx::mtxIdentity(identity);
        // The fixed light shines in the live view's Y-up space, so the normals have to go there:
        // World (and the bone palette, which holds it) is the live view's rotation, the user's turn
        // too, and ViewProjection takes the atlas position back out of it. Both transposed, as the
        // shaders want them; a rotation's transpose is also its inverse.
        bx::mtxMul(viewProjT, g.base, g.rot);
        bx::mtxTranspose(worldT, viewProjT);
        camDist = g.radius * g.distMul;
        maxSize = std::min<uint32_t>(bgfx::getCaps()->limits.maxTextureSize, UINT16_MAX);
        if (light != BakeLight::None) return;
        auto cube = [](uint8_t rgb, uint8_t a) {
            const bgfx::Memory* mem = bgfx::alloc(6 * 4);
            for (uint32_t i = 0; i < mem->size; ++i) mem->data[i] = i % 4 == 3 ? a : rgb;
            return bgfx::createTextureCube(1, false, 1, bgfx::TextureFormat::RGBA8, 0, mem);
        };
        cubeBlack = cube(0, 255);
        cubeWhite = cube(1, 1);
        if (host.on_window) bgfx::frame();   // made now, as set_model() does for a bake
    });
    if (!begun || draws.empty()) return false;

    // One representative draw per material, for a mesh with no draw of its own (meshDraw
    // below). Materials gw2bgfxview never got a working shader for (missing AMAT, DXBC
    // failed to compile, ...) have no entry and are left completely untouched below --
    // same fallback as bake_model_textures.
    std::map<uint32_t, const DrawInfo*> repDraw;
    for (const DrawInfo& d : draws)
        if (d.passIndex == 0) repDraw.try_emplace(d.materialIndex, &d);

    // The draw a mesh is baked with: the one Game 1:1 made for that geoset. A material's
    // uniforms and textures are the same for all its meshes, its vertex shader is not: a
    // skinned mesh and a rigid one take different variants (GrVsVariant), and the vertex
    // layout follows the mesh's own format. Else one of the same format, else @p rep. Cloth is drawn
    // in a format of its own (geosetOf): found by its part number.
    auto meshDraw = [&](size_t mesh, uint32_t slot, const DrawInfo* rep) {
        const DrawInfo* same = nullptr;
        const ModelMeshCPU& of = model.meshes[mesh];
        for (const DrawInfo& d : draws) {
            if (castlemist::extract::is_cloth_mesh(of) && d.passIndex == 0 && d.slot == (uint32_t)of.sourceIndex) return &d;
            if (d.passIndex != 0 || d.materialIndex != slot || d.fvf != of.fvf) continue;
            if (d.meshIndex == mesh) return &d;
            if (!same) same = &d;
        }
        return same ? same : rep;
    };

    // model.meshes indices grouped by material position, source of truth for both the
    // new UV unwrap and the exported geometry (g.draws can be missing entries
    // this model.meshes/model.materials pairing never drops -- see
    // bake_model_textures's own note on the two being independent extractions).
    std::map<uint32_t, std::vector<int>> meshesByMat;
    for (size_t i = 0; i < model.meshes.size(); ++i) {
        const ModelMeshCPU& m = model.meshes[i];
        if (m.vertices.empty() || m.indices.empty()) continue;
        meshesByMat[m.materialIndex].push_back(static_cast<int>(i));
    }

    // Each triangle is seen from the axis it faces most, as far off as the live view opens:
    // seen from one side only, all that faces away took the full rim glow and went white
    // (3376226). The atlas positions sit at the origin.
    auto camFrom = [&](size_t axis, float out[4]) {
        const float d = (axis & 1 ? -1.0f : 1.0f) * camDist;
        for (size_t i = 0; i < 3; ++i) out[i] = worldT[i * 4 + axis / 2] * d;
        out[3] = 1.0f;
    };
    const float timeVal[4] = {0, 0, 0, 0};
    const float drawnId[4] = {1, 1, 1, 1};
    static const bgfx::Attrib::Enum kTexCoordAttribs[8] = {
        bgfx::Attrib::TexCoord0, bgfx::Attrib::TexCoord1, bgfx::Attrib::TexCoord2, bgfx::Attrib::TexCoord3,
        bgfx::Attrib::TexCoord4, bgfx::Attrib::TexCoord5, bgfx::Attrib::TexCoord6, bgfx::Attrib::TexCoord7,
    };

    auto texturesInUse = [&] {
        std::set<int> used;
        for (const ModelMaterialCPU& m : model.materials) {
            used.insert({m.diffuseTex, m.normalTex, m.emissiveTex, m.metalRoughTex, m.surfaceTex});
            for (const auto& ex : m.extraTextures) used.insert(ex.texIndex);
        }
        return used;
    };
    const std::set<int> usedBefore = texturesInUse();

    // What the bake makes of one material; the model takes them in order at the end.
    struct Baked {
        bool ok = false;
        ModelMaterialCPU mat;
        std::vector<ModelMeshCPU> meshes;   ///< parallel to the material's meshIdxs
        std::optional<ModelTextureCPU> diffuse, glow, normal;
    };
    auto bakeMaterial = [&](const uint32_t matPos, const std::vector<int>& meshIdxs, Baked& made) {
        // A mesh names its material by position in model.materials (past the end: none), a
        // draw and @p onlyMaterials by the file's own number; a model can skip numbers
        // (506639 holds only number 1).
        if (matPos >= model.materials.size()) return;
        made.mat = model.materials[matPos];
        ModelMaterialCPU* const mat = &made.mat;
        const uint32_t matIdx = mat->index;
        if (onlyMaterials && onlyMaterials->find(matIdx) == onlyMaterials->end()) return;
        // Glass drawn among the solids: baked here it is solid. It has its surface (extract/see_through.h).
        if (mat->surfaceTex >= 0 && !mat->isEffect) return;
        auto dit = repDraw.find(matIdx);
        if (dit == repDraw.end() || !dit->second->hasProgram || stopped()) return;

        // --- Chart generation: one xatlas mesh per ModelMeshCPU, all packed
        //     into one shared atlas for this material. ---
        const std::unique_ptr<xatlas::Atlas, decltype(&xatlas::Destroy)> made_atlas(xatlas::Create(), &xatlas::Destroy);
        xatlas::Atlas* const atlas = made_atlas.get();
        if (host.cancel)
            xatlas::SetProgressCallback(
                atlas,
                [](xatlas::ProgressCategory, int, void* cancel) {
                    return !static_cast<const std::atomic<bool>*>(cancel)->load();
                },
                const_cast<std::atomic<bool>*>(host.cancel));
        bool addOk = true;
        for (int mi : meshIdxs) {
            const ModelMeshCPU& mesh = model.meshes[static_cast<size_t>(mi)];
            std::vector<float> pos(mesh.vertices.size() * 3);
            for (size_t v = 0; v < mesh.vertices.size(); ++v) {
                pos[v * 3 + 0] = mesh.vertices[v].px;
                pos[v * 3 + 1] = mesh.vertices[v].py;
                pos[v * 3 + 2] = mesh.vertices[v].pz;
            }
            xatlas::MeshDecl decl;
            decl.vertexPositionData = pos.data();
            decl.vertexPositionStride = sizeof(float) * 3;
            decl.vertexCount = static_cast<uint32_t>(mesh.vertices.size());
            decl.indexData = mesh.indices.data();
            decl.indexCount = static_cast<uint32_t>(mesh.indices.size());
            decl.indexFormat = xatlas::IndexFormat::UInt32;
            // MeshDecl data is copied by AddMesh, so `pos` going out of scope
            // at the end of this iteration is fine.
            if (xatlas::AddMesh(atlas, decl) != xatlas::AddMeshError::Success) { addOk = false; break; }
        }
        if (!addOk || stopped()) return;

        xatlas::PackOptions packOpts;
        packOpts.resolution = resolution;
        packOpts.padding = 2;
        packOpts.bilinear = true;
        packOpts.maxChartSize = 2 * resolution; // else one long thin chart can be 387271 wide (1676758)
        xatlas::Generate(atlas, xatlas::ChartOptions(), packOpts);

        // atlasCount > 1 means this material's unwrap didn't fit `resolution`
        // and xatlas split it into more than one image; only the first is
        // used here (see bake_model_atlas's header doc). meshCount must match
        // meshIdxs 1:1 -- AddMesh was called exactly once per entry, in order.
        if (stopped() || atlas->meshCount != meshIdxs.size() || atlas->width == 0 || atlas->height == 0 ||
            atlas->width > maxSize || atlas->height > maxSize)
            return;
        const uint16_t w = static_cast<uint16_t>(atlas->width), h = static_cast<uint16_t>(atlas->height);

        // The vertices and triangles of one mesh, for the render.
        struct Piece {
            const Draw* draw;
            bgfx::VertexLayout layout;
            std::vector<uint8_t> verts;
            std::vector<uint32_t> indices;
            std::array<uint32_t, 6> count; // indices by the axis they face
            bgfx::VertexBufferHandle vb = BGFX_INVALID_HANDLE;
            bgfx::IndexBufferHandle ib = BGFX_INVALID_HANDLE;
        };
        std::vector<Piece> pieces;
        std::vector<ModelMeshCPU>& newMeshes = made.meshes;
        newMeshes.resize(meshIdxs.size());
        // Per new-mesh-vertex ORIGINAL uv0, parallel to newMeshes[k].vertices --
        // needed below to remap the normal map into the same new UV layout
        // (see the CPU resample after this loop); newMeshes[k].vertices[i].u/v
        // holds the NEW atlas UV by the time this loop is done, so this is the
        // only copy of the original left anywhere.
        std::vector<std::vector<std::array<float, 2>>> origUvByMesh(meshIdxs.size());

        for (size_t k = 0; k < meshIdxs.size(); ++k) {
            const xatlas::Mesh& am = atlas->meshes[k];
            const ModelMeshCPU& srcMesh = model.meshes[static_cast<size_t>(meshIdxs[k])];
            if (am.vertexCount == 0 || am.indexCount == 0) continue;
            const DrawInfo& rd = *meshDraw(static_cast<size_t>(meshIdxs[k]), matIdx, dit->second);

            // The source mesh with its own name, flags, visibility bone and blend shapes; only
            // the geometry is new, so its LODs go (they index the old vertices). Its vertex
            // colour is in the bake, and an export would multiply it in once more.
            ModelMeshCPU out = srcMesh;
            out.lodIndices.clear();
            out.hasColor = false;
            out.vertexCount = am.vertexCount;
            out.vertices.resize(am.vertexCount);
            out.indices.assign(am.indexArray, am.indexArray + am.indexCount);
            for (MorphTargetCPU& m : out.morphs) {
                if (m.delta.size() != srcMesh.vertices.size() * 3) continue;
                const std::vector<float> from = std::move(m.delta);
                m.delta.resize(static_cast<size_t>(am.vertexCount) * 3);
                for (size_t vi = 0; vi < am.vertexCount; ++vi)
                    std::copy_n(&from[static_cast<size_t>(am.vertexArray[vi].xref) * 3], 3, &m.delta[vi * 3]);
            }
            origUvByMesh[k].resize(am.vertexCount);

            std::vector<uint8_t> gpuVerts(static_cast<size_t>(am.vertexCount) * rd.layout.getStride());
            for (uint32_t vi = 0; vi < am.vertexCount; ++vi) {
                const xatlas::Vertex& av = am.vertexArray[vi];
                uint32_t xref = (av.xref < srcMesh.vertices.size()) ? av.xref : 0;
                GVertex gv = srcMesh.vertices[xref]; // original position/normal/tangent/uv0/skin, unchanged
                float au = (av.atlasIndex == 0) ? (av.uv[0] / static_cast<float>(atlas->width)) : 0.0f;
                float av2 = (av.atlasIndex == 0) ? (av.uv[1] / static_cast<float>(atlas->height)) : 0.0f;
                float origU = gv.u, origV = gv.v; // keep for shading before overwriting for export
                origUvByMesh[k][vi] = {origU, origV};

                // Export vertex: everything from the source, except the brand
                // new atlas UV (this bake's whole point) in place of the old
                // trim-sheet uv0.
                gv.u = au; gv.v = av2;
                out.vertices[vi] = gv;

                // GPU raster vertex, in the mesh's own layout:
                // POSITION <- new atlas UV in clip space (so this texel is
                // exactly where the rasterizer lands it); every other
                // attribute <- the ORIGINAL vertex, so the real shader still
                // samples the source trim sheet/normal map correctly.
                const float posClip[4] = {au * 2.0f - 1.0f, -(av2 * 2.0f - 1.0f), 0.5f, 1.0f};
                packAttr(gpuVerts.data(), vi, bgfx::Attrib::Position, rd.layout, posClip);
                auto packDir = [&](bgfx::Attrib::Enum attr, float x, float y, float z) {
                    auto byte = [](float c) { return std::clamp(c * 0.5f + 0.5f, 0.0f, 1.0f); };
                    const float raw[4] = {x, y, z, 0}, packed[4] = {byte(z), byte(y), byte(x), 0};
                    packAttr(gpuVerts.data(), vi, attr, rd.layout, rd.packedFrame ? packed : raw);
                };
                packDir(bgfx::Attrib::Normal, gv.nx, gv.ny, gv.nz);
                packDir(bgfx::Attrib::Tangent, gv.tx, gv.ty, gv.tz);
                packDir(bgfx::Attrib::Bitangent, gv.bx, gv.by, gv.bz);
                const float uv0[4] = {origU, origV, 0, 0};
                packAttr(gpuVerts.data(), vi, kTexCoordAttribs[0], rd.layout, uv0);
                for (int c = 1; c < 8; ++c) {
                    const float uvc[4] = {gv.uv1[c - 1][0], gv.uv1[c - 1][1], 0, 0};
                    packAttr(gpuVerts.data(), vi, kTexCoordAttribs[c], rd.layout, uvc);
                }
                // The vertex colour, B, G, R, A as the file stores it: the bytes the live view uploads.
                const float bgra[4] = {gv.col[2] / 255.0f, gv.col[1] / 255.0f, gv.col[0] / 255.0f, gv.col[3] / 255.0f};
                packAttr(gpuVerts.data(), vi, bgfx::Attrib::Color0, rd.layout, bgra);
                // All on one bone: every bone holds the same matrix here, and the file's weights do
                // not always add up to 1, which would move this point in the atlas (347384).
                const float wgt[4] = {1, 0, 0, 0};
                packAttr(gpuVerts.data(), vi, bgfx::Attrib::Weight, rd.layout, wgt);
                // NOT gv.bidx: those are skeleton-wide bone indices (model_types.h),
                // already remapped away from the small per-geoset boneBindings slot
                // index the live shader's grbones palette is actually sized for --
                // that slot mapping doesn't survive into ModelPreview. Since grbones
                // holds the same matrix in every slot (bake at bind
                // pose), which slot each component reads doesn't affect the result as
                // long as it's in bounds -- slot 0 always is (cap = max(1, u.num)),
                // where gv.bidx could exceed a large skeleton's real palette size and
                // read out of bounds.
                const float idx4[4] = {0, 0, 0, 0};
                packAttr(gpuVerts.data(), vi, bgfx::Attrib::Indices, rd.layout, idx4);
            }
            newMeshes[k] = std::move(out);

            std::array<std::vector<uint32_t>, 6> facing; // triangles by the axis they face: +x, -x, +y, ...
            for (uint32_t t = 0; t + 2 < am.indexCount; t += 3) {
                float n[3] = {0, 0, 0};
                for (uint32_t c = 0; c < 3; ++c) {
                    const GVertex& v = newMeshes[k].vertices[am.indexArray[t + c]];
                    n[0] += v.nx; n[1] += v.ny; n[2] += v.nz;
                }
                size_t axis = 0;
                for (size_t i = 1; i < 3; ++i) if (std::fabs(n[i]) > std::fabs(n[axis])) axis = i;
                auto& side = facing[axis * 2 + (n[axis] < 0.0f)];
                side.insert(side.end(), am.indexArray + t, am.indexArray + t + 3);
            }
            Piece& piece = pieces.emplace_back();
            piece.draw = rd.draw;
            piece.layout = rd.layout;
            piece.verts = std::move(gpuVerts);
            for (size_t axis = 0; axis < facing.size(); ++axis) {
                piece.indices.insert(piece.indices.end(), facing[axis].begin(), facing[axis].end());
                piece.count[axis] = static_cast<uint32_t>(facing[axis].size());
            }
        }

        std::vector<uint8_t> cpuBuf(static_cast<size_t>(w) * h * 4);
        std::vector<std::vector<uint16_t>> px; // the renders, when there are several
        std::vector<uint8_t> glowBuf; // BakeLight::None: what glows, or empty
        bool halves = false, rendered = false;
        // Everything of this material that bgfx does, in one go: nothing of it outlives the piece.
        const bool ran = !stopped() && onWindow([&] {
            // Without light: the flat render less what glows is the material's own colour. A blended
            // material (its glow is its colour) and one that reads no light need the one render.
            std::vector<BakeShot> shots{light == BakeLight::Game ? BakeShot::Game : BakeShot::Flat};
            if (light == BakeLight::None && !mat->isEffect) {
                bool lit = false, reflects = false;
                // extract::samples_scene, where the shader was read
                const bool drawsScene = mat->sceneDistortion || !mat->recipe || !mat->recipe->decoded;
                for (const Draw& d : g.draws) {
                    if (d.materialIndex != matIdx) continue;
                    lit |= litByLight(d, drawsScene);
                    reflects |= fixedReflection(d);
                }
                if (lit) shots.push_back(BakeShot::Dark);
                if (lit && reflects) shots.push_back(BakeShot::Mirror);
            }
            // Several renders are added up: in half floats, or a glow over a bright colour is cut off.
            halves = shots.size() > 1;
            const bgfx::TextureFormat::Enum rtFormat = halves ? bgfx::TextureFormat::RGBA16F : bgfx::TextureFormat::RGBA8;

            bgfx::TextureHandle rt = BGFX_INVALID_HANDLE, blitTex = BGFX_INVALID_HANDLE;
            bgfx::FrameBufferHandle fb = BGFX_INVALID_HANDLE;
            struct Free {   // also when something below throws
                std::function<void()> all;
                ~Free() { all(); }
            } const free{[&] {
                for (const Piece& piece : pieces) {
                    if (bgfx::isValid(piece.vb)) bgfx::destroy(piece.vb);
                    if (bgfx::isValid(piece.ib)) bgfx::destroy(piece.ib);
                }
                if (bgfx::isValid(fb)) bgfx::destroy(fb);
                if (bgfx::isValid(rt)) bgfx::destroy(rt);
                if (bgfx::isValid(blitTex)) bgfx::destroy(blitTex);
            }};
            rt = bgfx::createTexture2D(w, h, false, 1, rtFormat, 0
                | BGFX_TEXTURE_RT
                | BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT | BGFX_SAMPLER_MIP_POINT
                | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
            blitTex = bgfx::createTexture2D(w, h, false, 1, rtFormat, 0
                | BGFX_TEXTURE_BLIT_DST | BGFX_TEXTURE_READ_BACK
                | BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT | BGFX_SAMPLER_MIP_POINT
                | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
            if (!bgfx::isValid(rt) || !bgfx::isValid(blitTex)) return;
            fb = bgfx::createFrameBuffer(1, &rt, false);
            if (!bgfx::isValid(fb)) return; // the material keeps its own textures
            bgfx::setViewFrameBuffer(kBakeView, fb);
            bgfx::setViewRect(kBakeView, 0, 0, w, h);
            // Clear, not black: what a blended material discards stays as cleared.
            bgfx::setViewClear(kBakeView, BGFX_CLEAR_COLOR, 0x00000000);
            // No depth test here, so the order decides which triangle lands: submit order, not
            // bgfx's default program-handle sort (gw2bgfx_order.h).
            bgfx::setViewMode(kBakeView, bgfx::ViewMode::Sequential);

            for (Piece& piece : pieces) {
                piece.vb = bgfx::createVertexBuffer(
                    bgfx::copy(piece.verts.data(), static_cast<uint32_t>(piece.verts.size())), piece.layout);
                piece.ib = bgfx::createIndexBuffer(
                    bgfx::copy(piece.indices.data(), static_cast<uint32_t>(piece.indices.size() * sizeof(uint32_t))),
                    BGFX_BUFFER_INDEX32);
            }

            auto drawPiece = [&](const Piece& piece, BakeShot shot) {
                const Draw& rd = *piece.draw;
                // Rest-pose palette + material uniforms/textures: same convention
                // as bake_model_textures (bake at bind pose; texturing is
                // pose-independent).
                const float screenDims[4] = {1.0f / float(w), 1.0f / float(h), float(w), float(h)};
                std::vector<const Draw*> passes{&rd};
                for (const Draw& d : g.draws)
                    if (d.passIndex > 0 && d.meshIndex == rd.meshIndex && d.materialIndex == matIdx) passes.push_back(&d);
                for (const Draw* pass : passes) {
                    uint32_t first = 0;
                    for (size_t axis = 0; axis < piece.count.size(); ++axis) {
                        const uint32_t count = piece.count[axis];
                        if (!count) continue;
                        float camPos[4];
                        camFrom(axis, camPos);
                        auto setAll = [&](const std::vector<BgfxBlobUniform>& list) {
                            for (const auto& u : list) {
                                if (u.isSampler()) continue;
                                bgfx::UniformHandle uh = uniformFor(u);
                                if (!bgfx::isValid(uh)) continue;
                                // As the live view: zero blacked out every shader that fades near the
                                // scene behind it.
                                if (u.name == "ScreenDims") { bgfx::setUniform(uh, screenDims); continue; }
                                if (u.name == "ViewProjection") { bgfx::setUniform(uh, viewProjT); continue; }
                                if (u.name == "World" || u.name == "WorldView") { bgfx::setUniform(uh, worldT); continue; }
                                if (u.name == "View") { bgfx::setUniform(uh, identity); continue; }
                                if (u.name == "grbones") {
                                    const uint16_t cap = std::max<uint8_t>(1, u.num);
                                    static std::vector<float> palette;
                                    palette.assign(static_cast<size_t>(cap) * 16, 0.0f);
                                    for (uint16_t s = 0; s < cap; ++s) std::memcpy(palette.data() + s * 16, worldT, 64);
                                    bgfx::setUniform(uh, palette.data(), cap);
                                    continue;
                                }
                                if (u.name == "CameraPosition") { bgfx::setUniform(uh, camPos); continue; }
                                if (u.name == "Time") { bgfx::setUniform(uh, timeVal); continue; }
                                // An opaque shader writes it as alpha: not 0, so that what it drew
                                // black is told from what it discarded.
                                if (u.name == "StencilId" && !mat->isEffect) { bgfx::setUniform(uh, drawnId); continue; }
                                if (const auto v = bakeShotValue(shot, *pass, u.name)) { bgfx::setUniform(uh, v->v); continue; }
                                setUniformValue(uh, u, pass->matConsts);
                            }
                        };
                        setAll(pass->vsU);
                        setAll(pass->psU);
                        for (size_t i = 0; i < pass->textures.size(); ++i) {
                            const uint8_t slot = pass->textures[i].first;
                            for (const auto& u : pass->psU) {
                                if (!u.isSampler() || u.regIndex != slot) continue;
                                bgfx::TextureHandle tex = pass->textures[i].second;
                                if (shot != BakeShot::Game && tex.idx == g.texCube.idx)
                                    tex = shot == BakeShot::Mirror ? cubeWhite : cubeBlack;
                                if (const bgfx::UniformHandle sh = uniformFor(u); bgfx::isValid(sh))
                                    bgfx::setTexture(slot, sh, tex, slot < pass->samplerFlags.size() ? pass->samplerFlags[slot] : UINT32_MAX);
                                break;
                            }
                        }

                        bgfx::setVertexBuffer(0, piece.vb);
                        bgfx::setIndexBuffer(piece.ib, first, count);
                        first += count;
                        // Blending off: the texture takes the shader's own colour and alpha, and whoever
                        // draws the export blends them. Blended here, over the black clear and with the
                        // alpha the material does not write to the screen, glass and glow came out dark
                        // and opaque. A later pass does blend, over the first one.
                        uint64_t bakeState =
                            (g.forceTwoSided ? pass->stateTwoSided : pass->state) &
                            ~(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_MASK | BGFX_STATE_CULL_MASK);
                        if (pass == &rd)
                            bakeState = (bakeState & ~(BGFX_STATE_BLEND_MASK | BGFX_STATE_BLEND_EQUATION_MASK)) | BGFX_STATE_WRITE_A;
                        bgfx::setState(bakeState);
                        bgfx::submit(kBakeView, pass->program, 0, BGFX_DISCARD_ALL);
                    }
                }
            };

            bool arrived = true; // every render came back
            auto render = [&](BakeShot shot, void* out) {
                for (const Piece& piece : pieces)
                    if (bgfx::isValid(piece.vb) && bgfx::isValid(piece.ib)) drawPiece(piece, shot);
                bgfx::blit(kBakeBlitView, blitTex, 0, 0, rt);
                const uint32_t readyFrame = bgfx::readTexture(blitTex, out);
                uint32_t frameNum = bgfx::frame();
                for (int guard = 0; frameNum < readyFrame && guard < 8; ++guard) frameNum = bgfx::frame();
                arrived &= frameNum >= readyFrame;
            };
            if (!halves) {
                render(shots[0], cpuBuf.data());
            } else {
                px.assign(shots.size(), std::vector<uint16_t>(cpuBuf.size()));
                for (size_t s = 0; s < shots.size(); ++s) render(shots[s], px[s].data());
            }

            rendered = arrived;
            if (!arrived) {
                // bgfx may still write to these.
                static std::vector<std::vector<uint8_t>> late;
                static std::vector<std::vector<uint16_t>> lateHalves;
                late.push_back(std::move(cpuBuf));
                for (auto& shot : px) lateHalves.push_back(std::move(shot));
            }
        });
        pieces.clear();
        if (!ran || !rendered || stopped()) return; // the material keeps its own textures

        if (halves) {
            auto byte = [](float v) { return static_cast<uint8_t>(v > 0.0f ? std::min(v, 1.0f) * 255.0f + 0.5f : 0.0f); };
            // A metal colours its reflection, a coat's stays white.
            auto mirrorAt = [&](size_t p) { return px.size() > 2 ? bx::halfToFloat(px[2][p]) - bx::halfToFloat(px[1][p]) : 0.0f; };
            float mirrored = 0.0f, coloured = 0.0f;
            for (size_t p = 0; px.size() > 2 && p < cpuBuf.size(); p += 4) {
                const float c[3] = {mirrorAt(p), mirrorAt(p + 1), mirrorAt(p + 2)};
                mirrored += std::max({c[0], c[1], c[2]});
                coloured += std::max({c[0], c[1], c[2]}) - std::min({c[0], c[1], c[2]});
            }
            const bool metal = coloured > 0.02f * mirrored;
            glowBuf.resize(cpuBuf.size());
            bool glows = false;
            for (size_t p = 0; p < cpuBuf.size(); ++p) {
                const float flat = bx::halfToFloat(px[0][p]), dark = bx::halfToFloat(px[1][p]);
                if (p % 4 == 3) {
                    cpuBuf[p] = byte(flat);
                    glowBuf[p] = 255;
                    glows |= std::max({glowBuf[p - 1], glowBuf[p - 2], glowBuf[p - 3]}) >= 16;
                    continue;
                }
                // The shader's colour * (1 - k) + reflection * k. A white coat gives k: undone,
                // up to a near-full mirror. A metal gives 2 * its metal colour * k (AMAT 3423592), and
                // that colour is its own: it stays.
                const float mirror = std::max(mirrorAt(p), 0.0f);
                cpuBuf[p] = byte(metal ? flat - dark + mirror * 0.5f : (flat - dark) / (1.0f - std::min(mirror, 0.8f)));
                glowBuf[p] = byte(dark);
            }
            if (!glows) glowBuf.clear(); // however few: two eyes are 400 texels
        }

        // The render covers a texel only when a triangle holds its centre, and the preview or
        // an importer blends in the texels next to a chart: spread the charts' colour over
        // the padding, else every chart edge shows dark specks. So too over what a cutout
        // discards (left as cleared): its alpha comes from the diffuse below, and a soft edge
        // would show the black. What a blended material discards stays clear.
        std::vector<uint8_t> hole(static_cast<size_t>(w) * h, 0); // a cutout's shader discards it
        size_t insideCount = 0, discardedCount = 0;
        {
            ModelTextureCPU blank;
            blank.width = blank.height = 1;
            blank.rgba.assign(4, 0);
            std::vector<uint8_t> unused(cpuBuf.size()), covered(static_cast<size_t>(w) * h, 0);
            for (size_t k = 0; k < meshIdxs.size(); ++k) {
                std::vector<std::array<float, 2>> dstUv(newMeshes[k].vertices.size());
                for (size_t i = 0; i < dstUv.size(); ++i)
                    dstUv[i] = {newMeshes[k].vertices[i].u, newMeshes[k].vertices[i].v};
                atlas_bake::raster_uv_transfer(blank, dstUv, dstUv, newMeshes[k].indices.data(),
                                               static_cast<uint32_t>(newMeshes[k].indices.size()), unused, covered, w, h);
            }
            for (size_t t = 0; t < covered.size(); ++t) {
                const uint8_t* px = &cpuBuf[t * 4];
                // 255: the texel's centre is inside a triangle, as the render counts it.
                const bool inside = covered[t] == 255, drawn = px[0] || px[1] || px[2] || px[3];
                covered[t] = inside && (mat->isEffect || drawn);
                hole[t] = inside && !drawn && !mat->isEffect && mat->shaderDiscards;
                insideCount += inside;
                discardedCount += hole[t];
            }
            if (!glowBuf.empty()) {
                std::vector<uint8_t> glowCovered = covered;
                atlas_bake::dilate(glowBuf, glowCovered, w, h, 4);
            }
            atlas_bake::dilate(cpuBuf, covered, w, h, 4);
            for (size_t t = 0; t < hole.size(); ++t) hole[t] |= !covered[t]; // the padding beside a hole
        }

        // Alpha channel. Three different cases, because a flat 255 here silently
        // killed every particle/glass/foliage effect material's transparency
        // (reported on 1768614 mesh 16, a particle trim sheet):
        //  - isEffect (real blend/translucent materials): the pixel shader
        //    computes a genuine opacity and the GPU render above already wrote
        //    it, so keep it as rendered.
        //  - everything else with an original diffuse: GW2's ordinary opaque
        //    materials write a submodel-id CONSTANT to alpha, not real
        //    coverage (see dxbcAlphaIsConstant's doc comment) -- using the
        //    rendered value here would carry that meaningless id into the
        //    export. The real cutout mask lives in the original diffuse's own
        //    alpha channel, so remap that into the new UV layout the same way
        //    the normal map is remapped below (mat->diffuseTex still holds the
        //    ORIGINAL texture at this point).
        //  - no original diffuse to fall back to: leave it opaque.
        bool bakedHasCutout = false;
        if (mat->isEffect) {
            // Keep the GPU-rendered alpha, except where the blend never reads it (added
            // light: ONE, ONE or INV_SRC_COLOR). There the brightest channel stands for it:
            // black adds nothing, so it is clear.
            const uint64_t dst = (dit->second->state >> (BGFX_STATE_BLEND_SHIFT + 4)) & 0xf;
            const uint64_t src = (dit->second->state >> BGFX_STATE_BLEND_SHIFT) & 0xf;
            constexpr uint64_t kOne = BGFX_STATE_BLEND_ONE >> BGFX_STATE_BLEND_SHIFT;
            constexpr uint64_t kInvSrcColor = BGFX_STATE_BLEND_INV_SRC_COLOR >> BGFX_STATE_BLEND_SHIFT;
            if (src == kOne && (dst == kOne || dst == kInvSrcColor))
                for (size_t p = 0; p + 3 < cpuBuf.size(); p += 4)
                    cpuBuf[p + 3] = std::max({cpuBuf[p], cpuBuf[p + 1], cpuBuf[p + 2]});
        } else if (mat->diffuseTex >= 0 && mat->diffuseTex < static_cast<int>(model.textures.size())) {
            const ModelTextureCPU& srcDiffuse = model.textures[static_cast<size_t>(mat->diffuseTex)];
            std::vector<uint8_t> alphaDst(static_cast<size_t>(w) * h * 4, 0);
            std::vector<uint8_t> alphaCovered(static_cast<size_t>(w) * h, 0);
            for (size_t k = 0; k < meshIdxs.size(); ++k) {
                if (newMeshes[k].vertices.empty()) continue;
                std::vector<std::array<float, 2>> dstUv(newMeshes[k].vertices.size());
                for (size_t i = 0; i < dstUv.size(); ++i)
                    dstUv[i] = {newMeshes[k].vertices[i].u, newMeshes[k].vertices[i].v};
                // Through the UV set the original diffuse is bound to (still mat->diffuseUv here).
                atlas_bake::raster_uv_transfer(srcDiffuse, dstUv,
                                 atlas_bake::source_uv(newMeshes[k], origUvByMesh[k], mat->diffuseUv),
                                 newMeshes[k].indices.data(), static_cast<uint32_t>(newMeshes[k].indices.size()),
                                 alphaDst, alphaCovered, w, h);
            }
            // Fills the chart-padding border xatlas reserved -- left uncovered,
            // those texels default to alpha 0 (fully transparent) regardless of
            // the source, which would draw a transparent crack around every
            // chart edge with alphaMode MASK/BLEND below.
            atlas_bake::dilate(alphaDst, alphaCovered, w, h, 4);
            for (size_t p = 3; p < cpuBuf.size() && p < alphaDst.size(); p += 4) cpuBuf[p] = alphaDst[p];

            // Re-derive "does this have a real cutout" from the RESAMPLED
            // alpha actually written above, rather than trusting
            // srcDiffuse.hasCutout as-is: it's classified over the ORIGINAL
            // texture's full pixel grid, but the bake only transfers whatever
            // portion of it this mesh's UVs actually cover, at a different
            // resolution -- the ratio of transparent-to-opaque texels (what
            // the classification keys on) isn't guaranteed to survive that
            // unchanged. Same threshold/majority test as
            // texture_source.cpp's compute_alpha_cutout, just run over the
            // atlas's own pixels instead of the source's.
            size_t below = 0, total = 0;
            for (size_t p = 3; p < alphaDst.size(); p += 4) {
                if (alphaCovered[p / 4]) { total++; if (alphaDst[p] < 64) below++; }
            }
            if (total > 0) {
                double frac = static_cast<double>(below) / static_cast<double>(total);
                bakedHasCutout = frac > 0.005 && frac < 0.95;
            }
            // The shader can cut more than the diffuse's alpha says: by a mask, or a leaf card
            // seen edge-on (2599148 baked black sheets between its leaves).
            if (discardedCount * 200 > insideCount) {
                for (size_t t = 0; t < hole.size(); ++t)
                    if (hole[t]) cpuBuf[t * 4 + 3] = 0;
                bakedHasCutout = true;
            }
        } else {
            for (size_t p = 3; p < cpuBuf.size(); p += 4) cpuBuf[p] = 255;
        }

        ModelTextureCPU newTex;
        // Distinct per material (see the matching note in bake_model_textures):
        // the glTF writer's texture cache dedups by fileId alone, and every
        // default-constructed ModelTextureCPU here starts at fileId 0 -- left
        // that way, every material after the first baked one silently reused
        // the FIRST material's atlas image instead of getting its own. The
        // high bit marks this as synthetic (no real archive fileId sets it).
        newTex.fileId = 0x80000000u | matIdx;
        // w/h, not atlas->width/height: xatlas::Destroy(atlas) ran above.
        newTex.width = w;
        newTex.height = h;
        newTex.channels = "RGBA";
        newTex.hasCutout = bakedHasCutout; // else material_export.cpp defaults to alphaMode OPAQUE and ignores this alpha entirely
        newTex.rgba = std::move(cpuBuf);
        made.diffuse = std::move(newTex);
        mat->surfaceTex = -1;   // this picture has the opacity too
        // The shader has worked its colour constant or fade into the picture: not once more. Heat
        // haze keeps its alpha 0: its picture is only the stand-in for the scene behind it.
        const bool haze = mat->sceneDistortion && mat->tint[3] == 0.0f;
        std::fill_n(mat->tint, 4, 1.0f);
        if (haze) mat->tint[3] = 0.0f;
        if (!glowBuf.empty()) {
            ModelTextureCPU glow;
            glow.fileId = 0x20000000u | matIdx; // a bit of its own, as the diffuse and the normal map have
            glow.width = w;
            glow.height = h;
            glow.channels = "RGBA";
            glow.rgba = std::move(glowBuf);
            made.glow = std::move(glow);
        }
        // Both new textures below are indexed by the new atlas UV, which
        // exports as the mesh's ordinary u/v -> TEXCOORD_0 (mesh_export.cpp) --
        // never whatever non-zero channel the ORIGINAL diffuse/normal used
        // (see ModelMaterialCPU::diffuseUv's doc comment). Left non-zero here,
        // the exporter would tell Blender to sample these brand new,
        // TEXCOORD_0-only textures through a UV set that no longer means
        // anything for them.
        const uint8_t srcNormalUv = mat->normalUv; // the original map's set, for bake_normal_map below
        mat->diffuseUv = 0;
        mat->normalUv = 0;
        // Whatever these contributed (decal/detail/mask layers -- see
        // ModelMaterialCPU::extraTextures's own doc comment) is already
        // folded into the baked diffuse above by the real shader; exporting
        // them again via occlusionTexture (material_export.cpp) would be
        // stale, redundant data pointing at UV0-relative channels that no
        // longer apply once this material's geometry has a brand new UV.
        // Except the glow: the bake leaves it out of the diffuse, and it is
        // the export's emissive (material_export.cpp). A glowmask on another
        // UV set still lines up -- only UV0 is replaced -- and the "glow"
        // beside it then only lends its colour, wherever it samples.
        bool keptMask = std::any_of(mat->extraTextures.begin(), mat->extraTextures.end(), [](const auto& ex) {
            return ex.role == "glowmask" && ex.uvIndex != 0;
        });
        std::erase_if(mat->extraTextures, [&](const auto& ex) {
            if (ex.role == "glowmask") return ex.uvIndex == 0;
            if (ex.role == "glow") return ex.uvIndex == 0 && !keptMask;
            return true;
        });

        // Carry the original normal map along too, remapped into this SAME
        // new UV layout -- the real shader already consumed it to light the
        // baked diffuse above, but a destination engine (Unity/VRChat,
        // Poiyomi/Filamented) wants the raw tangent-space map itself, to
        // relight in real time, not lighting baked in under GW2's own fixed
        // daylight rig. See atlas_bake::raster_uv_transfer's doc comment for why this is a
        // CPU resample rather than a second GPU bake pass.
        //
        // The map's texels are re-expressed in the atlas UVs' own tangent
        // frame, MikkTSpace's, and the baked meshes' tangents are replaced by
        // that frame (both with or without a map; vertices are split where
        // MikkTSpace gives one vertex's corners different tangents), so a
        // reader honouring TANGENT and one regenerating it from the atlas UVs
        // (Blender's MikkTSpace) rebuild the plain export's normal on rotated
        // and mirrored charts alike. The source map is read through its own
        // UV set. The GPU pass and the alpha transfer above already ran on the
        // unsplit meshes; origUvByMesh no longer lines up with them after
        // this. See atlas_bake::bake_normal_map.
        const bool hasNormal = mat->normalTex >= 0 && mat->normalTex < static_cast<int>(model.textures.size());
        const ModelTextureCPU* srcNormal =
            hasNormal ? &model.textures[static_cast<size_t>(mat->normalTex)] : nullptr;
        std::vector<uint8_t> normDst = atlas_bake::bake_normal_map(srcNormal, newMeshes, origUvByMesh, srcNormalUv, w, h);
        if (!normDst.empty()) { // a map without decoded pixels is dropped, as no map
            ModelTextureCPU newNormal;
            newNormal.fileId = 0x40000000u | matIdx; // distinct bit from the diffuse's own synthetic id (0x80000000)
            newNormal.width = w;
            newNormal.height = h;
            newNormal.channels = "RGBA";
            newNormal.isNormal = true;
            newNormal.rgba = std::move(normDst);
            made.normal = std::move(newNormal);
        } else {
            mat->normalTex = -1;
        }

        made.ok = !stopped();
    };

    std::vector<std::pair<uint32_t, const std::vector<int>*>> todo;
    for (const auto& [matPos, meshIdxs] : meshesByMat) todo.emplace_back(matPos, &meshIdxs);
    std::vector<Baked> made(todo.size());
    std::atomic<size_t> done{0};
    auto bakeOne = [&](size_t i) {
        bakeMaterial(todo[i].first, *todo[i].second, made[i]);
        if (host.progress) host.progress(++done, todo.size());
    };
    if (host.progress) host.progress(0, todo.size());
    // With the window on another thread several materials are worked on at once; its renders
    // still come one by one.
    const std::function<void()> freeCubes = [&] {
        if (bgfx::isValid(cubeBlack)) bgfx::destroy(cubeBlack);
        if (bgfx::isValid(cubeWhite)) bgfx::destroy(cubeWhite);
    };
    try {
        if (host.on_window)
            castlemist::exportgltf::parallel_for(todo.size(), bakeOne, [&](size_t) {
                return static_cast<size_t>(resolution) * resolution * 48;   // the renders and the maps made of them
            }, host.cancel);
        else
            for (size_t i = 0; i < todo.size(); ++i) bakeOne(i);
    } catch (...) {
        onWindow(freeCubes);
        throw;
    }
    const bool ended = onWindow(freeCubes);
    if (!ended || stopped()) return false;

    bool bakedAny = false;
    for (size_t i = 0; i < todo.size(); ++i) {
        Baked& m = made[i];
        if (!m.ok) continue;
        auto add = [&](std::optional<ModelTextureCPU>& tex, int& slot) {
            if (!tex) return;
            slot = static_cast<int>(model.textures.size());
            model.textures.push_back(std::move(*tex));
        };
        add(m.diffuse, m.mat.diffuseTex);
        add(m.glow, m.mat.emissiveTex);
        add(m.normal, m.mat.normalTex);
        model.materials[todo[i].first] = std::move(m.mat);
        for (size_t k = 0; k < m.meshes.size(); ++k)
            if (!m.meshes[k].vertices.empty())
                model.meshes[static_cast<size_t>((*todo[i].second)[k])] = std::move(m.meshes[k]);
        bakedAny = true;
    }

    // The textures only baked materials used: without pixels the exporter leaves them out.
    const std::set<int> usedNow = texturesInUse();
    for (const int t : usedBefore) {
        if (t < 0 || t >= static_cast<int>(model.textures.size()) || usedNow.count(t)) continue;
        model.textures[static_cast<size_t>(t)].rgba = {};
    }
    return bakedAny;
}

// ============================================================================
// Views (create_view): `g` always holds the current surface's state. The others'
// rest in their View, the main one's in g_main, and a ViewScope swaps them. A swap
// moves the containers, so what points into them (Part, poseBones) stays valid.
// ============================================================================
struct View {
    State state;
};

namespace {

State g_main;               // the main surface's state while another is current
View* g_current = nullptr;  // null: the main surface
std::vector<View*> g_views;

void make_current(View* view) {
    if (view == g_current) return;
    std::swap(g, g_current ? g_current->state : g_main);   // the outgoing one's to its store
    std::swap(g, view ? view->state : g_main);             // the incoming one's out of its own
    g_current = view;
}

/// Frees what the current create_view() surface holds on the device.
void release_view() {
    if (!g.inited) return;
    destroyDraws();
    g.effects.shutdown();
    destroySceneTarget();
    dropWindow();
    // The device's, shared with the main surface.
    g.texWhite = g.texBareColour = g.texBareNormal = g.texClear = BGFX_INVALID_HANDLE;
    g.texCube = g.texLightBuf = g.texLightNoSpec = g.texFarDepth = BGFX_INVALID_HANDLE;
    g.inited = false;
}

/// Before the device goes: every surface still open lets go of it, and draws nothing after.
void drop_views() {
    for (View* v : g_views) {
        ViewScope scope(v);
        release_view();
    }
}

/// A new device after shutdown(): the surfaces still open draw on it, with nothing loaded.
void revive_views() {
    for (View* v : g_views) {
        State& s = v->state;
        s.texWhite = g.texWhite;
        s.texBareColour = g.texBareColour;
        s.texBareNormal = g.texBareNormal;
        s.texClear = g.texClear;
        s.texCube = g.texCube;
        s.texLightBuf = g.texLightBuf;
        s.texLightNoSpec = g.texLightNoSpec;
        s.texFarDepth = g.texFarDepth;
        s.inited = true;
    }
}

} // namespace

View* create_view(HWND window, std::string& error) {
    ViewScope main_scope(nullptr);
    if (!usable() || !window) {
        error = usable() ? "no window" : "bgfx is not initialised";
        return nullptr;
    }
    bgfx::ViewId id = kFirstViewId;
    while (std::any_of(g_views.begin(), g_views.end(), [&](const View* v) { return v->state.viewId == id; })) ++id;
    if (id >= kFirstViewId + kMaxViews) {
        error = "too many Game 1:1 views";
        return nullptr;
    }
    auto* v = new View;
    State& s = v->state;
    RECT rc{};
    GetClientRect(window, &rc);
    s.hwnd = window;
    s.width = std::max<int>(16, rc.right - rc.left);
    s.height = std::max<int>(16, rc.bottom - rc.top);
    s.viewId = id;
    s.texWhite = g.texWhite;
    s.texBareColour = g.texBareColour;
    s.texBareNormal = g.texBareNormal;
    s.texClear = g.texClear;
    s.texCube = g.texCube;
    s.texLightBuf = g.texLightBuf;
    s.texLightNoSpec = g.texLightNoSpec;
    s.texFarDepth = g.texFarDepth;
    s.pinnedTime = g.pinnedTime;
    s.inited = true;
    s.status = "bgfx ready";
    g_views.push_back(v);
    ViewScope scope(v);
    bx::mtxIdentity(g.rot);
    bx::mtxIdentity(g.startRot);
    buildBase();
    buildWorld();
    return v;
}

void destroy_view(View* view) {
    if (!view) return;
    if (g_current == view) make_current(nullptr);
    {
        ViewScope scope(view);
        release_view();
    }
    std::erase(g_views, view);
    delete view;
}

ViewScope::ViewScope(View* view) : previous_(g_current), switched_(view != g_current) {
    if (switched_) make_current(view);
}

ViewScope::~ViewScope() {
    if (switched_) make_current(previous_);
}

void copy_main_look() {
    if (!g_current) return;
    g.atlasDiffuse = g_main.atlasDiffuse;
    g.atlasNormal = g_main.atlasNormal;
    g.overrides = g_main.overrides;
    g.rigTurn = g_main.rigTurn;
    g.forceTwoSided = g_main.forceTwoSided;
    set_rotation_trim(g_main.rotTrim[0], g_main.rotTrim[1], g_main.rotTrim[2]);
}

View* current_view() { return g_current; }
int view_count() { return (int)g_views.size(); }

} // namespace castlemist::gw2bgfxview

#endif // CASTLEMIST_HAVE_BGFX
