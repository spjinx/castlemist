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

#ifndef CASTLEMIST_HAVE_BGFX

// Configured without external/bgfx. Everything still links; the UI asks
// available() and hides the mode.
namespace castlemist::gw2bgfxview {
static const std::string kUnavailable = "built without bgfx (external/bgfx missing)";
bool available() { return false; }
bool initialize(HWND) { return false; }
void shutdown() {}
bool on_resize(int, int) { return false; }
bool set_model(Gw2Dat&, uint32_t, std::string& error) { error = kUnavailable; return false; }
void set_atlas_textures(const ModelTextureCPU*, const ModelTextureCPU*) {}
void set_uniform_overrides(const std::map<std::string, std::array<float, 4>>&) {}
void clear_model() {}
bool has_model() { return false; }
void orbit(float, float) {}
void zoom(float) {}
void reset_view() {}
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
uint32_t animation_bank_file(int) { return 0; }
int malformed_clip_count() { return 0; }
const std::string& malformed_clip_message(int) { return kUnavailable; }
void set_animation(int) {}
int current_animation() { return -1; }
void set_anim_time(float) {}
float anim_time() { return 0.0f; }
void set_playing(bool) {}
bool is_playing() { return false; }
int skinned_draw_count() { return 0; }
void render() {}
bool save_screenshot(const char*) { return false; }
bool bake_model_textures(ModelPreview&) { return false; }
bool bake_model_atlas(ModelPreview&, uint32_t, const std::set<uint32_t>*) { return false; }
const std::string& last_status() { return kUnavailable; }
} // namespace castlemist::gw2bgfxview

#else

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <vector>

#include <bgfx/bgfx.h>
#include <bgfx/platform.h>
#include <bx/math.h>

#include <xatlas.h>

#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/material_edit.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/format/dds.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/granny_clips.hpp"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/gw2_atex.hpp"
#include "castlemist/native/gw2model.hpp"

#include "amat_load.h"
#include "detail/atlas_resample.h"
#include "bgfx_draw.h"
#include "gr_fvf.h"
#include "gr_token.h"
#include "gw2bgfx_order.h"
#include "gw2bgfx_trace.h"
#include "gw2bgfx_uniforms.h"
#include "reversed_twins.h"

using namespace gw2bgfx;
namespace mdl = castlemist::model;
namespace atlas_bake = castlemist::render::atlas_bake;

namespace castlemist::gw2bgfxview {
namespace {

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
/// animation playback started driving a repaint every 16 ms from TIMER_ANIM,
/// because then the UI thread is inside `frame()` essentially all the time. The
/// whole window goes treacly: dragging to rotate stutters or appears to stop
/// outright, and clicking a different entry in the list feels dead.
///
/// The animation timer already paces playback at ~60 fps, so vsync was only
/// adding a blocking wait on top of a cadence that existed anyway. Dropping it
/// gives the message loop its thread back. Tearing is not a concern for a
/// composited child window presenting at the timer's rate.
constexpr uint32_t kResetFlags = BGFX_RESET_NONE;

/// The paper-doll studio rig, evaluated -- the values the engine supplies that
/// do not come out of the archive. Measured from the client; see
/// docs/research/gw2-engine-uniform-values.md.
const std::map<std::string, Vec4> kEngineUniforms = {
    {"shRed",   {{0.19360f, 0.08209f, 0.13942f, 0.66239f}}},
    {"shGreen", {{0.22712f, 0.09183f, 0.18630f, 0.65143f}}},
    {"shBlue",  {{0.29937f, 0.11538f, 0.25859f, 0.69094f}}},
    {"shSun",       {{-0.46890f, -0.60577f, -0.64279f, 0.0f}}},
    {"shSunColor",  {{0.95120f, 0.99645f, 1.05000f, 1.05f}}},
    {"shSunData",   {{-0.46890f, -0.60577f, -0.64279f, -1.0f}}},
    {"BacklightColor",     {{1.5f, 1.5f, 1.5f, 1.5f}}},
    {"BacklightDirection", {{0.66341f, 0.38302f, -0.64279f, 0.0f}}},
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
    std::map<std::string, Vec4> matConsts;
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
    /// The geoset's ModelMeshDataV66.flags (GeosetRaw::flags): 0x4 / 0x1 mark a LOD
    /// stand-in (extract/model_lod_view.h).
    uint32_t meshFlags = 0;
    /// Not drawn: not at the model view's default level among the draws that BUILT
    /// (extract::lod_view_default_shown) -- a stand-in beside full-detail draws, which
    /// it would sit on top of. Still in the draw list, in order, so the bakes see it.
    bool hidden = false;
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
    /// The client draws these with vertex-shader variant 0, which declares no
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
    void flush() {
        bgfx::touch(0);
        bgfx::frame();
    }
    Handle create(const std::string& name, Type type, uint16_t num) { return bgfx::createUniform(name.c_str(), type, num); }
    void destroy(Handle h) { bgfx::destroy(h); }
};

struct State {
    bool inited = false;
    HWND hwnd = nullptr;
    int width = 16, height = 16;
    bool sizeDirty = false;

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
    /// set_atlas_textures(): the armor atlas stand-ins, uploaded on demand into
    /// texByFileId (see atlasTexture in set_model).
    std::optional<ModelTextureCPU> atlasDiffuse, atlasNormal;
    /// set_uniform_overrides(): values that win over every draw's own material
    /// constants (the viewer's shader dyes). Not tied to a model.
    std::map<std::string, Vec4> overrides;
    bgfx::TextureHandle texWhite = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle texCube = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle texLightBuf = BGFX_INVALID_HANDLE;
    /// AMAT role 35 (gSs12): scene depth for the soft-particle fade, or a
    /// stipple dither. One R32F texel holding a far depth -- see
    /// game_shader.cpp kRoleSceneDepth for why that is right for both readers.
    bgfx::TextureHandle texFarDepth = BGFX_INVALID_HANDLE;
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

    /// Trackball orientation, accumulated as a matrix.
    ///
    /// Not Euler yaw/pitch. With angles the camera's up vector has to be
    /// derived from the pitch, and past +-90 deg it inverts: horizontal drags
    /// suddenly spin the other way and the model appears to jump around. This
    /// is the same model castlemist::render uses -- rotate the OBJECT by a
    /// composed increment and leave the camera still -- so the two views
    /// respond to the mouse identically, which is the point of having both.
    float rot[16];
    /// Camera distance as a multiple of the bounding radius, like
    /// castlemist::render's g_dist, so zoom feels the same in both views.
    float distMul = 3.0f;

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
    /// Views into `skel.bones`, built once per model (see granny_pose.hpp).
    std::vector<castlemist::granny::PoseBone> poseBones;
    /// Decoded clips. Filtered to the valid ones, in file order -- the SAME
    /// filter castlemist::render's ModelPreview applies, so clip N means the
    /// same clip in both views and one UI selection can drive both.
    std::vector<castlemist::granny::Anim> clips;
    /// Parallel to `clips`: what each animates on the materials (uvAnims / matConstAnims with
    /// their tracks; extract::clip_material_tracks), as ModelPreview::animClipUvs / animClipConsts.
    std::vector<std::vector<ModelUvAnimCPU>> clipUvs;
    std::vector<std::vector<ModelMatConstAnimCPU>> clipConsts;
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
    /// Parallel to `clips`: 0 = the model's own ANIM chunk, else the fileId of
    /// the imported animation bank the clip came from.
    std::vector<uint32_t> clipBank;
    /// Clips whose blob decoded Malformed, one line each (granny::describe: token,
    /// bank, fault). They are not in `clips`, so indices stay compact and match
    /// the preview's; this is where the reason they are missing is kept.
    std::vector<std::string> clipFaults;
    /// Track-name lookup for the selected clip; rebuilt on selection, not per
    /// frame (a 400-track rig would otherwise rehash every name every frame).
    std::unordered_map<std::string, int> trackByName;
    int clipIndex = -1;   ///< -1 = bind pose.
    float animTime = 0.0f;
    bool playing = false;
    /// Frame clock for `playing`. bgfx has no per-frame delta of its own here.
    uint64_t lastTickMs = 0;
    /// Per-bone model-space pose, recomputed once per frame and shared by every
    /// draw -- the rig is posed once, not once per geoset.
    std::vector<castlemist::granny::PoseXform> pose;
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
State g;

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

/// Sets @p u from a live override, the draw's material constant @p matConsts or the engine
/// table -- or zeros when none has it (gw2bgfx_uniform_value): a bgfx uniform not set for a
/// draw keeps whatever was set last, by any draw, of this model or of the one before.
void setUniformValue(bgfx::UniformHandle h, const BgfxBlobUniform& u, const std::map<std::string, Vec4>& matConsts) {
    if (!bgfx::isValid(h)) return;
    const castlemist::render::Gw2bgfxUniformValue v =
        castlemist::render::gw2bgfx_uniform_value(u.name, u.num, g.overrides, matConsts, kEngineUniforms);
    bgfx::setUniform(h, v.data, v.num);
}

void destroyDraws() {
    g.trace.reset();
    for (Draw& d : g.draws) {
        if (bgfx::isValid(d.vb)) bgfx::destroy(d.vb);
        if (bgfx::isValid(d.ib)) bgfx::destroy(d.ib);
        if (bgfx::isValid(d.ibSplit)) bgfx::destroy(d.ibSplit);
        if (bgfx::isValid(d.program)) bgfx::destroy(d.program);
    }
    g.draws.clear();
    g.drawOrder.clear();
    // After the programs: their shaders hold references of their own to the same names.
    releaseUniforms();
    // Textures are shared between draws via the fileId cache, so they are freed
    // here rather than per draw. The 1x1 stand-ins are not in this map.
    for (auto& kv : g.texByFileId)
        if (bgfx::isValid(kv.second) && kv.second.idx != g.texWhite.idx) bgfx::destroy(kv.second);
    g.texByFileId.clear();
    g.cubeTextures.clear();

    // The rig belongs to the model, not the device: drop it with the draws so a
    // model swap cannot leave the next one posed by the previous one's clips, or
    // leave `poseBones` pointing into a freed bone array.
    g.poseBones.clear();
    g.skel = mdl::Skeleton{};
    g.clips.clear();
    g.clipUvs.clear();
    g.clipConsts.clear();
    g.restClip = -1;
    g.clipMats.clear();
    g.clipBank.clear();
    g.clipFaults.clear();
    g.trackByName.clear();
    g.pose.clear();
    g.clipIndex = -1;
    g.animTime = 0.0f;
    g.playing = false;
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

/// Model -> render space. GW2 authors Z-up; the view is Y-up. Doing the change
/// of basis once, in the world matrix, hands the shader geometry already in the
/// renderer's space.
void buildBase() {
    float axisFix[16];
    bx::mtxIdentity(axisFix);
    axisFix[0] = 1.0f; axisFix[1] = 0.0f; axisFix[2]  = 0.0f;  // e_x -> ( 1, 0, 0)
    axisFix[4] = 0.0f; axisFix[5] = 0.0f; axisFix[6]  = -1.0f; // e_y -> ( 0, 0,-1)
    axisFix[8] = 0.0f; axisFix[9] = 1.0f; axisFix[10] = 0.0f;  // e_z -> ( 0, 1, 0)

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

/// Folds the trackball into the world matrix, rotating about the model's own
/// centre rather than the origin -- a model whose bounds sit far off origin
/// (GW2 armour sits ~38 units below it) would otherwise swing around the scene
/// instead of turning in place.
void buildWorld() {
    float toOrigin[16], back[16], tmp[16], spin[16];
    bx::mtxTranslate(toOrigin, -g.centre[0], -g.centre[1], -g.centre[2]);
    bx::mtxTranslate(back, g.centre[0], g.centre[1], g.centre[2]);
    bx::mtxMul(tmp, toOrigin, g.rot);
    bx::mtxMul(spin, tmp, back);
    bx::mtxMul(g.world, g.base, spin);
}

} // namespace

bool available() { return true; }

bool initialize(HWND target_window) {
    if (g.inited) return true;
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
    if (!bgfx::init(init)) {
        g.status = "bgfx::init failed (see stderr)";
        return false;
    }
    bgfx::setViewClear(0, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0x20242bff, 1.0f, 0);
    bgfx::setViewRect(0, 0, 0, uint16_t(g.width), uint16_t(g.height));
    // Draw in the order render() submits (State::drawOrder). The default mode sorts by
    // program handle, whose numbers depend on what loaded before (gw2bgfx_order.h).
    bgfx::setViewMode(0, bgfx::ViewMode::Sequential);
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
        const float farDepth = 1.0e6f;
        g.texFarDepth = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::R32F, 0,
                                              bgfx::copy(&farDepth, sizeof farDepth));
    }

    bx::mtxIdentity(g.rot);
    buildBase();
    buildWorld();
    g.inited = true;
    g.status = "bgfx ready";
    return true;
}

void shutdown() {
    if (!g.inited) return;
    destroyDraws();
    if (bgfx::isValid(g.texWhite)) bgfx::destroy(g.texWhite);
    if (bgfx::isValid(g.texCube)) bgfx::destroy(g.texCube);
    if (bgfx::isValid(g.texLightBuf)) bgfx::destroy(g.texLightBuf);
    if (bgfx::isValid(g.texFarDepth)) bgfx::destroy(g.texFarDepth);
    g.texWhite = BGFX_INVALID_HANDLE;
    g.texCube = BGFX_INVALID_HANDLE;
    g.texLightBuf = BGFX_INVALID_HANDLE;
    g.texFarDepth = BGFX_INVALID_HANDLE;
    bgfx::shutdown();
    g.inited = false;
    g.hwnd = nullptr;
}

bool save_screenshot(const char* path) {
    if (!g.inited || !path) return false;
    g_callback.shotDone = false;
    g_callback.shotOk = false;
    bgfx::requestScreenShot(BGFX_INVALID_HANDLE, path);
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
    return true;
}

void clear_model() {
    if (!g.inited) return;
    destroyDraws();
    g.status = "no model";
}

bool has_model() { return !g.draws.empty(); }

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
    buildWorld();
}

void zoom(float factor) { g.distMul = std::clamp(g.distMul * factor, 0.2f, 20.0f); }

void reset_view() {
    bx::mtxIdentity(g.rot);
    g.distMul = 3.0f;
    buildWorld();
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
uint32_t animation_bank_file(int i) {
    return (i >= 0 && i < (int)g.clipBank.size()) ? g.clipBank[i] : 0u;
}
int malformed_clip_count() { return (int)g.clipFaults.size(); }
const std::string& malformed_clip_message(int i) {
    static const std::string none;
    return (i >= 0 && i < (int)g.clipFaults.size()) ? g.clipFaults[i] : none;
}
int current_animation() { return g.clipIndex; }

void set_animation(int clip_index) {
    if (clip_index < -1 || clip_index >= (int)g.clips.size()) clip_index = -1;
    g.clipIndex = clip_index;
    g.animTime = 0.0f;
    g.lastTickMs = GetTickCount64();
    // Cache the clip's track lookup here rather than in render(): a 400-track rig
    // would otherwise rehash every track name on every frame.
    g.trackByName.clear();
    if (clip_index >= 0) g.trackByName = castlemist::granny::trackIndexByName(g.clips[clip_index]);
}

void set_anim_time(float seconds) { g.animTime = seconds; }
float anim_time() { return g.animTime; }

void set_playing(bool playing) {
    g.playing = playing;
    // Reset the clock on every transition, so a pause does not bank elapsed wall
    // time and jump the pose forward when playback resumes.
    g.lastTickMs = GetTickCount64();
}
bool is_playing() { return g.playing; }

// True when the selected clip moves something here: the rig, or material state (a clip of a
// model with no rig, like 564426's SandL, still slides UVs and fades constants).
bool clip_moves_materials(int clip) {
    if (clip < 0 || clip >= (int)g.clipUvs.size()) return false;
    return !g.clipUvs[clip].empty() || (clip < (int)g.clipConsts.size() && !g.clipConsts[clip].empty());
}

bool is_animating() {
    return g.playing && g.clipIndex >= 0 && g.clipIndex < (int)g.clips.size() &&
           (!g.poseBones.empty() || clip_moves_materials(g.clipIndex));
}

const std::string& last_status() { return g.status; }

// texByFileId keys of the set_atlas_textures() stand-ins; no real fileId uses them.
constexpr uint32_t kAtlasDiffuseKey = 0xFFFFFFF0u, kAtlasNormalKey = 0xFFFFFFF1u;

// Fills every level of a mipped RGBA8 texture from level-0 pixels.
static void uploadWithMips(bgfx::TextureHandle h, const ModelTextureCPU& src) {
    std::vector<uint8_t> prev = src.rgba;
    int pw = src.width, ph = src.height;
    bgfx::updateTexture2D(h, 0, 0, 0, 0, (uint16_t)pw, (uint16_t)ph, bgfx::copy(prev.data(), (uint32_t)prev.size()));
    for (uint8_t lvl = 1; pw > 1 || ph > 1; ++lvl) {
        const int nw = pw > 1 ? pw >> 1 : 1, nh = ph > 1 ? ph >> 1 : 1;
        std::vector<uint8_t> cur = boxHalve(prev, pw, ph);
        bgfx::updateTexture2D(h, 0, lvl, 0, 0, (uint16_t)nw, (uint16_t)nh, bgfx::copy(cur.data(), (uint32_t)cur.size()));
        prev = std::move(cur);
        pw = nw; ph = nh;
    }
}

void set_uniform_overrides(const std::map<std::string, std::array<float, 4>>& values) {
    g.overrides.clear();
    for (const auto& [name, v] : values) g.overrides[name] = Vec4{{v[0], v[1], v[2], v[3]}};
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

bool set_model(Gw2Dat& dat, uint32_t mft_index, std::string& error) {
    if (!g.inited) { error = "bgfx surface not initialised"; return false; }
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
        model = ex.extract();
        geosets = ex.extractGeosetsRaw();
    } catch (const std::exception& e) {
        error = std::string("model load failed: ") + e.what();
        g.status = error;
        return false;
    }
    if (geosets.empty()) { error = "model has no geosets"; g.status = error; return false; }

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
                if (!extRig.skeleton.bones.empty()) srcSkel = &extRig.skeleton;
            }
        } catch (const std::exception&) { /* no rig: draw unskinned */ }
    }
    g.skel = *srcSkel;
    g.poseBones.resize(g.skel.bones.size());
    for (size_t i = 0; i < g.skel.bones.size(); ++i) {
        const mdl::Bone& b = g.skel.bones[i];
        g.poseBones[i] = {b.name.c_str(), b.parent, b.localPos, b.localQuat, b.scaleShear, b.invWorld};
    }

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
    const bool rigged = !g.skel.bones.empty();
    if (rigged || !model.anim.imports.empty())
        mdl::resolveAnimImports(model, tpl, [&](uint32_t fileId) {
            std::vector<uint8_t> bytes;
            uint32_t base = get_by_base_id(dat, fileId);
            if (base && base - 1 < dat.mft_data_list.size()) bytes = decomp(dat, base - 1);
            return bytes;
        });
    if (rigged || castlemist::extract::clips_touch_materials(model.anim.clips)) {
        // granny::decodeClips is the decode ModelPreview uses too (decodeClip per
        // clip, malformed ones split out), so the playable list and its order are
        // the same in both views. A malformed clip is not dropped silently: its
        // token, bank and fault go to clipFaults and the status line.
        castlemist::granny::DecodedClips decoded = castlemist::granny::decodeClips(model.anim.clips);
        for (size_t i = 0; i < decoded.playable.size(); ++i) {
            const mdl::AnimClip& src = model.anim.clips[decoded.source[i]];
            std::vector<ModelUvAnimCPU> uvs;
            std::vector<ModelMatConstAnimCPU> consts;
            castlemist::extract::clip_material_tracks(src, decoded.playable[i], uvs, consts);
            g.clipUvs.push_back(std::move(uvs));
            g.clipConsts.push_back(std::move(consts));
            g.clips.push_back(std::move(decoded.playable[i]));
            g.clipBank.push_back(src.bankFileId);
        }
        for (const castlemist::granny::ClipFault& f : decoded.faults)
            g.clipFaults.push_back(castlemist::granny::describe(f));
        g.restClip = castlemist::extract::rest_clip_index(g.clips);
    }

    // boneBindings token64 -> skeleton index, via the engine's own bone-name
    // tokenizer. Built once for the model and shared by every geoset.
    std::unordered_map<uint64_t, int> tokMap;
    tokMap.reserve(g.skel.bones.size() * 2);
    for (size_t i = 0; i < g.skel.bones.size(); ++i)
        tokMap[mdl::tokenizeBoneName(g.skel.bones[i].name)] = (int)i;

    // Bounding sphere, for framing.
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (const auto& gs : geosets)
        for (int i = 0; i < 3; ++i) {
            lo[i] = std::min(lo[i], gs.minB[i]);
            hi[i] = std::max(hi[i], gs.maxB[i]);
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
    bx::mtxIdentity(g.rot);
    g.distMul = 3.0f;
    buildWorld();

    // Textures. Which archive row to load is the same decision the D3D views
    // make (texture_entry, texture_source.cpp): GW2 ships most textures as a
    // reduced/full PAIR, and the full copy is the entry holding fileId F+1 --
    // not merely the next archive row. Pairing by row order alone once loaded
    // an unrelated double-size texture as Frostfang's decal and painted the
    // axe black and red here while the D3D views drew it correctly.
    auto loadTexture = [&](uint32_t fileId) -> bgfx::TextureHandle {
        auto it = g.texByFileId.find(fileId);
        if (it != g.texByFileId.end()) return it->second;
        bgfx::TextureHandle h = BGFX_INVALID_HANDLE;
        const size_t row = texture_entry(dat, fileId, /*full=*/true);
        if (row < dat.mft_data_list.size()) {
            try {
                std::vector<uint8_t> bytes = decomp(dat, (uint32_t)row);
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
                    if (const std::optional<castlemist::dds::DdsTexture2D> dds =
                            castlemist::dds::parse_texture_2d(bytes.data(), bytes.size());
                        dds && !dds->block_compressed) {
                        const int w = (int)dds->info.width, ht = (int)dds->info.height;
                        h = bgfx::createTexture2D((uint16_t)w, (uint16_t)ht, true, 1, bgfx::TextureFormat::RGBA8,
                                                  BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC |
                                                      (dds->srgb ? BGFX_TEXTURE_SRGB : 0));
                        if (bgfx::isValid(h)) {
                            // The file's own mips, then box halves past where the chain stops,
                            // as the ATEX path below.
                            std::vector<uint8_t> prev;
                            int prevW = 0, prevH = 0, pw = w, ph = ht;
                            for (uint8_t lvl = 0;; ++lvl) {
                                std::vector<uint8_t> cur = castlemist::dds::rgba8_mip(bytes.data(), bytes.size(), *dds, lvl);
                                if (cur.empty()) cur = boxHalve(prev, prevW, prevH);   // level 0 is always stored
                                bgfx::updateTexture2D(h, 0, lvl, 0, 0, (uint16_t)pw, (uint16_t)ph,
                                                      bgfx::copy(cur.data(), (uint32_t)cur.size()));
                                if (pw == 1 && ph == 1) break;
                                prev = std::move(cur);
                                prevW = pw;
                                prevH = ph;
                                pw = pw > 1 ? pw >> 1 : 1;
                                ph = ph > 1 ? ph >> 1 : 1;
                            }
                        }
                        if (g.trace) {
                            // The fourth byte as stored in the top level: what bimg handed the
                            // shader as alpha before, and what force_opaque now replaces.
                            const castlemist::dds::DdsMip& m0 = dds->mips.front();
                            int lo = 255, hi = 0;
                            for (uint32_t y = 0; y < m0.height; ++y)
                                for (uint32_t x = 0; x < m0.width; ++x) {
                                    const int a = bytes[m0.offset + y * m0.row_pitch + x * 4 + 3];
                                    lo = std::min(lo, a);
                                    hi = std::max(hi, a);
                                }
                            traceWrite("  texture file %u row %zu DDS %ux%u stored mips %zu pixel flags 0x%X alpha mask 0x%X"
                                       " fourth byte %d..%d -> RGBA8%s%s%s\n",
                                       fileId, row, dds->info.width, dds->info.height, dds->mips.size(), dds->pixel_flags,
                                       dds->alpha_mask, lo, hi, dds->force_opaque ? ", opaque (X8)" : ", stored alpha",
                                       dds->srgb ? ", sRGB" : "", bgfx::isValid(h) ? "" : " -- upload failed, white stand-in");
                        }
                        if (!bgfx::isValid(h)) h = g.texWhite;
                        g.texByFileId[fileId] = h;
                        return h;
                    }
                    bgfx::TextureInfo info{};
                    h = bgfx::createTexture(bgfx::copy(bytes.data(), (uint32_t)bytes.size()),
                                            BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC, 0, &info);
                    if (bgfx::isValid(h) && info.cubeMap) g.cubeTextures.insert(h.idx);
                    GW2BGFX_TRACE("  texture file %u row %zu DDS via bimg %ux%u%s mips %u format %d%s\n", fileId, row,
                                  (unsigned)info.width, (unsigned)info.height, info.cubeMap ? " cube" : "",
                                  (unsigned)info.numMips, (int)info.format,
                                  bgfx::isValid(h) ? "" : " -- upload failed, white stand-in");
                    if (!bgfx::isValid(h)) h = g.texWhite;
                    g.texByFileId[fileId] = h;
                    return h;
                }
                if (bytes.size() >= 4 && bytes[0] == 0x43) bytes[0] = 0x41;
                castlemist::atex::Texture t = castlemist::atex::parse(bytes.data(), bytes.size());
                castlemist::atex::Image im = castlemist::atex::decode(t, 0);
                if (im.width > 0 && im.height > 0) {
                    // WITH a mip chain, and anisotropic. A lone level 0 leaves
                    // bgfx nothing to minify into: distant surfaces crawl, and a
                    // grazing-angle surface -- most of a creature's body -- covers
                    // a long footprint with one level and smears.
                    h = bgfx::createTexture2D((uint16_t)im.width, (uint16_t)im.height, true, 1,
                                              bgfx::TextureFormat::RGBA8,
                                              BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC);
                    if (bgfx::isValid(h)) {
                        std::vector<uint8_t> prev = im.rgba;
                        int pw = im.width, ph = im.height;
                        bgfx::updateTexture2D(h, 0, 0, 0, 0, (uint16_t)pw, (uint16_t)ph,
                                              bgfx::copy(prev.data(), (uint32_t)prev.size()));
                        for (uint8_t lvl = 1; pw > 1 || ph > 1; ++lvl) {
                            const int nw = pw > 1 ? pw >> 1 : 1, nh = ph > 1 ? ph >> 1 : 1;
                            std::vector<uint8_t> cur;
                            // Prefer the file's own mip -- that is what the client
                            // samples -- and only synthesise past where it stops.
                            if (lvl < t.mips.size()) {
                                castlemist::atex::Image mi = castlemist::atex::decode(t, lvl);
                                if (mi.width == nw && mi.height == nh) cur = std::move(mi.rgba);
                            }
                            if (cur.empty()) cur = boxHalve(prev, pw, ph);
                            bgfx::updateTexture2D(h, 0, lvl, 0, 0, (uint16_t)nw, (uint16_t)nh,
                                                  bgfx::copy(cur.data(), (uint32_t)cur.size()));
                            prev = std::move(cur);
                            pw = nw; ph = nh;
                        }
                    }
                }
                GW2BGFX_TRACE("  texture file %u row %zu ATEX %s %dx%d stored mips %zu -> RGBA8\n", fileId, row,
                              t.fmt_name.c_str(), im.width, im.height, t.mips.size());
            } catch (const std::exception& e) {
                // Falls through to the stand-in.
                GW2BGFX_TRACE("  texture file %u row %zu failed: %s\n", fileId, row, e.what());
            }
        } else {
            GW2BGFX_TRACE("  texture file %u has no archive entry\n", fileId);
        }
        if (!bgfx::isValid(h)) {
            GW2BGFX_TRACE("  texture file %u uses the white stand-in\n", fileId);
            h = g.texWhite;
        }
        g.texByFileId[fileId] = h;
        return h;
    };

    // A `diffuse` / `normal` slot naming fileId 0 is the character armor atlas
    // the game composites at runtime: the set_atlas_textures() stand-in, when
    // there is one. Cached in texByFileId under keys no real fileId uses, so a
    // model swap frees it with the rest.
    auto atlasTexture = [&](uint64_t token) -> bgfx::TextureHandle {
        const std::string role = castlemist::model::detokenizeName64(token);
        const bool diffuse = role == "diffuse";
        if (!diffuse && role != "normal") return BGFX_INVALID_HANDLE;
        const std::optional<ModelTextureCPU>& src = diffuse ? g.atlasDiffuse : g.atlasNormal;
        if (!src || src->width <= 0 || src->height <= 0) return BGFX_INVALID_HANDLE;
        const uint32_t key = diffuse ? kAtlasDiffuseKey : kAtlasNormalKey;
        auto it = g.texByFileId.find(key);
        if (it != g.texByFileId.end()) return it->second;
        bgfx::TextureHandle h = bgfx::createTexture2D((uint16_t)src->width, (uint16_t)src->height, true, 1,
                                                      bgfx::TextureFormat::RGBA8,
                                                      BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC);
        if (bgfx::isValid(h)) uploadWithMips(h, *src);
        GW2BGFX_TRACE("  texture %s = composite atlas stand-in %dx%d (fileId %u)%s\n", role.c_str(), src->width,
                      src->height, src->fileId, bgfx::isValid(h) ? "" : " -- upload failed");
        g.texByFileId[key] = h;
        return h;
    };

    // Opaque render mode -- a render-mode token, not a material id, and the one
    // the paper-doll writes when not fading.
    const uint64_t effectToken = 0x914C6A8A883B1EEull;
    const int maxQuality = 4;

    std::map<uint32_t, AmatPackage> amatByMaterial;
    int skipped = 0;
    // Passes selected but not built: a shader or program bgfx would not make, or no
    // vertex/index buffer handle left. The load still draws the rest, and says so.
    int brokenPasses = 0;
    // Uniform handles this load may use, and whether it has flushed a frame to get back
    // the ones the previous model freed (reserveUniform).
    const uint32_t uniformLimit = uniformBudget();
    bool uniformsDrained = false;

    for (size_t gi = 0; gi < geosets.size(); ++gi) {
        const mdl::GeosetRaw& gs = geosets[gi];
        auto skip = [&](const char* why) {
            ++skipped;
            GW2BGFX_TRACE(" mesh %zu material %u skipped: %s\n", gi, gs.materialIndex, why);
        };
        if (gs.vertexBytes.empty() || gs.indices.empty()) { skip("empty geometry"); continue; }

        bgfx::VertexLayout layout = grFvfBuildVertexLayout(gs.fvf);
        if (!grFvfStrideMatches(gs.fvf, layout)) { skip("vertex stride mismatch"); continue; }

        const mdl::Material* mat = nullptr;
        for (const auto& m : model.materials)
            if (m.index == gs.materialIndex) { mat = &m; break; }
        if (!mat) { skip("material missing"); continue; }

        auto ai = amatByMaterial.find(gs.materialIndex);
        if (ai == amatByMaterial.end()) {
            AmatPackage pkg;
            uint32_t fnBase = mat->materialFile ? get_by_base_id(dat, mat->materialFile) : 0;
            if (fnBase && fnBase - 1 < dat.mft_data_list.size()) {
                try {
                    std::vector<uint8_t> amatBytes = decomp(dat, fnBase - 1);
                    pkg = convertAmat(mdl::Extractor(amatBytes, tpl).extractAmatTree());
                } catch (const std::exception& e) { pkg.error = e.what(); }
            } else {
                pkg.error = "material has no AMAT file";
            }
            ai = amatByMaterial.emplace(gs.materialIndex, std::move(pkg)).first;
        }
        const AmatPackage& pkg = ai->second;
        if (!pkg.ok()) { skip(pkg.error.c_str()); continue; }

        const int tech = amatSelectTechnique(pkg, maxQuality);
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
        std::vector<int> boneSlots;
        if (!g.skel.bones.empty() && !gs.boneBindings.empty()) {
            boneSlots.assign(gs.boneBindings.size(), -1);
            for (size_t k = 0; k < gs.boneBindings.size(); ++k) {
                auto it = tokMap.find(gs.boneBindings[k]);
                if (it != tokMap.end()) boneSlots[k] = it->second;
            }
        }
        // An unresolvable rig means the palette would be all identity, so ask
        // for the plain variant instead and let the geometry draw in bind pose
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
            for (int bi : boneSlots)
                if (bi >= 0) { rigidBone = bi; break; }
        // The skinned feed is the one the draw loop reaches via bits 0x2|0x4
        // (weights + indices) -- variant 1, the ONLY variant whose vertex shader
        // declares `grbones`. Passing 0x80 here asked for variant 2, which does
        // not read the palette at all: the mesh would have drawn in bind pose no
        // matter how correct the uploaded matrices were. See GrVsVariant.
        const uint32_t variant =
            vsVariantFromMeshFlags(skinned ? (GR_FVF_WEIGHTS | GR_FVF_GROUP) : 0u, 0u, false);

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
            d.vsU = parseBgfxBlobUniforms(vsBin.data);
            d.psU = parseBgfxBlobUniforms(psBin.data);
            for (const auto* us : {&d.vsU, &d.psU})
                for (const auto& u : *us) {
                    std::string why;
                    if (reserveUniform(u, uniformLimit, uniformsDrained, why)) continue;
                    destroyDraws();
                    error = "Game 1:1 cannot load this model: " + why + ", at geoset " + std::to_string(gi) +
                            " pass " + std::to_string(passIdx);
                    g.status = error;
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
                ++brokenPasses;
                continue;
            }

            // Which registers the pixel shader declares as cubes -- read from its
            // DXBC, since GW2's blobs leave the uniform texInfo at 0.
            const auto psDims = dxbcResourceDimensions(psBin.data);
            for (const auto& s : psBin.samplers) {
                bgfx::TextureHandle h = BGFX_INVALID_HANDLE;
                // What feeds the slot, for the trace: the material's file, or which engine stand-in.
                const char* source = "white 2D stand-in";
                uint32_t fileId = 0;
                if (s.textureIndex < mat->textures.size()) {
                    const auto& mt = mat->textures[s.textureIndex];
                    fileId = mt.fileId;
                    source = "material";
                    if (mt.fileId == 0) {
                        h = atlasTexture(mt.token);
                        if (bgfx::isValid(h)) source = "composite atlas";
                    }
                    if (!bgfx::isValid(h)) h = loadTexture(mt.fileId);
                }
                else if (s.textureIndex == 35)             h = g.texFarDepth, source = "far depth R32F";   // scene depth / stipple
                else if (s.textureSlot == 13)              h = g.texCube, source = "grey cube stand-in";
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
                if (g.trace) {
                    const bool stand = h.idx == g.texWhite.idx || h.idx == g.texCube.idx ||
                                       h.idx == g.texLightBuf.idx || h.idx == g.texFarDepth.idx;
                    const uint32_t amatFlags =
                        s.stateIndex < pkg.samplerStates.size() ? pkg.samplerStates[s.stateIndex] : 0;
                    // Every texture made from a file samples anisotropic (the bgfx creation
                    // flags); the 1x1 engine stand-ins keep bgfx's default, 0.
                    traceWrite("  PS slot %u texture index %u %s%s file %u%s sampler 0x%X AMAT sampler state %u = 0x%X\n",
                               (unsigned)s.textureSlot, (unsigned)s.textureIndex, source,
                               std::strcmp(source, "material") == 0 && h.idx == g.texWhite.idx ? " (failed: white)" : "",
                               fileId, g.cubeTextures.count(h.idx) ? " cube" : "",
                               stand ? 0u : (unsigned)(BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC),
                               (unsigned)s.stateIndex, amatFlags);
                }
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

            // What the clips animate on this material: one plan per MODL material, shared by
            // its draws (passes), and which of this draw's uniforms take what of its frame.
            d.clipMat = -1;
            d.vsClip.clear();
            d.psClip.clear();
            if (const std::vector<ModelUvAnimBinding> bindings = castlemist::extract::uv_anim_bindings(*mat);
                castlemist::extract::material_has_clip_anims(g.clipUvs, g.clipConsts, mat->materialId, bindings)) {
                for (size_t ci = 0; ci < g.clipMats.size(); ++ci)
                    if (g.clipMats[ci].materialIndex == gs.materialIndex) { d.clipMat = (int)ci; break; }
                if (d.clipMat < 0) {
                    State::ClipMat cm;
                    cm.materialIndex = gs.materialIndex;
                    cm.plan = castlemist::extract::build_clip_material_plan(g.clipUvs, g.clipConsts, g.restClip,
                                                                           mat->materialId, bindings);
                    if (cm.plan.animated()) {
                        d.clipMat = (int)g.clipMats.size();
                        g.clipMats.push_back(std::move(cm));
                    }
                }
            }
            if (d.clipMat >= 0) {
                const castlemist::extract::ClipMaterialPlan& plan = g.clipMats[(size_t)d.clipMat].plan;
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
                ++brokenPasses;
                continue;
            }

            d.skinned = skinned;
            d.rigidBone = rigidBone;
            // Only the vertex-indexed path reads the slot table; a rigid draw has
            // its bone in rigidBone and must not also upload a palette.
            if (skinned) { d.boneSlots = boneSlots; ++g.skinnedDraws; }
            else if (rigidBone >= 0) ++g.rigidDraws;

            d.meshIndex = (uint32_t)gi;
            d.materialIndex = gs.materialIndex;
            d.passIndex = passIdx;
            d.vertexBytes = gs.vertexBytes;
            d.layout = layout;
            d.meshFlags = gs.flags;
            d.indexCount = (uint32_t)gs.indices.size();
            // Reversed pairs first, so each half of the forced-two-sided draw is one
            // contiguous slice (see Draw::pairedIndexCount). Only worth sorting when
            // the material culls: without a cull bit both states are the same.
            if (d.state & BGFX_STATE_CULL_MASK) {
                const uint32_t stride = layout.getStride();
                const uint32_t vertexCount = stride ? (uint32_t)(gs.vertexBytes.size() / stride) : 0;
                const bool hasSkin = skinned && layout.has(bgfx::Attrib::Indices) && layout.has(bgfx::Attrib::Weight);
                std::vector<uint16_t> indices = gs.indices;
                d.pairedIndexCount = (uint32_t)castlemist::render::partitionReversedTwins(
                    indices,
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
                // Mixed paired and lone: the split order gets its own buffer. All
                // paired, or none, draws straight from `ib`.
                if (d.pairedIndexCount > 0 && d.pairedIndexCount + 3 <= d.indexCount)
                    d.ibSplit = bgfx::createIndexBuffer(bgfx::copy(indices.data(), (uint32_t)(indices.size() * 2)));
            }
            GW2BGFX_TRACE("  pass %u draw state 0x%016llX two-sided 0x%016llX %u indices (%u in reversed pairs)%s%s\n",
                          passIdx, (unsigned long long)d.state, (unsigned long long)d.stateTwoSided, d.indexCount,
                          d.pairedIndexCount, skinned ? " skinned" : "", rigidBone >= 0 ? " rigid" : "");
            g.draws.push_back(std::move(d));
            drew = true;
        }
        if (!drew) skip("no pass built");
    }

    if (g.draws.empty()) {
        error = "no drawable geosets (all " + std::to_string(geosets.size()) + " skipped)";
        g.status = error;
        return false;
    }

    // Which draws the model view's default level shows (extract/model_lod_view.h): the
    // full-detail ones, not the LOD stand-ins on top of them; a model of stand-ins only
    // shows its far stand-in. Chosen from the draws that built, not from the geosets:
    // a level whose geosets all failed (layout, AMAT, shader) would leave nothing on
    // screen. Every draw stays in g.draws, in order, for the bakes.
    int hiddenDraws = 0;
    {
        std::vector<uint32_t> flags;
        flags.reserve(g.draws.size());
        for (const Draw& d : g.draws) flags.push_back(d.meshFlags);
        const std::vector<bool> shown = castlemist::extract::lod_view_default_shown(flags);
        for (size_t i = 0; i < g.draws.size(); ++i) {
            g.draws[i].hidden = !shown[i];
            if (g.draws[i].hidden) {
                ++hiddenDraws;
                GW2BGFX_TRACE(" mesh %u pass %u hidden: LOD stand-in (mesh flags 0x%X)\n", g.draws[i].meshIndex,
                              g.draws[i].passIndex, g.draws[i].meshFlags);
            }
        }
    }
    // The submission order, fixed now (gw2bgfx_order.h). Both cull variants of a draw share
    // its blend and alpha-reference bits, so the two-sided toggle does not change it. A
    // program handle stands for its shader pair here only: bgfx gives a draw whose pair is
    // already made the same program, and every handle stays alive as long as the model.
    {
        std::vector<uint8_t> rank;
        std::vector<uint32_t> program;
        for (const Draw& d : g.draws) {
            rank.push_back(castlemist::render::gw2bgfx_blend_rank(
                (uint8_t)((d.state & BGFX_STATE_BLEND_MASK) >> BGFX_STATE_BLEND_SHIFT),
                (uint8_t)((d.state & BGFX_STATE_ALPHA_REF_MASK) >> BGFX_STATE_ALPHA_REF_SHIFT)));
            program.push_back(d.program.idx);
        }
        g.drawOrder = castlemist::render::gw2bgfx_draw_order(rank, program);
    }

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
    return true;
}

void render() {
    if (!g.inited) return;

    if (g.sizeDirty) {
        openTrace();   // a resize dumps its first frame too
        bgfx::reset((uint32_t)g.width, (uint32_t)g.height, kResetFlags);
        g.sizeDirty = false;
    }
    bgfx::setViewRect(0, 0, 0, uint16_t(g.width), uint16_t(g.height));
    bgfx::touch(0);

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
    const float eye[3] = {g.centre[0], g.centre[1], g.centre[2] - camDist};
    const float up[3] = {0.0f, 1.0f, 0.0f};

    float view[16], proj[16], viewProj[16];
    bx::mtxLookAt(view, bx::Vec3(eye[0], eye[1], eye[2]),
                  bx::Vec3(g.centre[0], g.centre[1], g.centre[2]), bx::Vec3(up[0], up[1], up[2]));
    // Near/far bracketed to the model so the depth buffer keeps its precision.
    // Generous on the far side: the trackball can swing a long model's far end
    // well past the centre, and clipping it looks like geometry going missing.
    const float zn = std::max(camDist - g.radius * 2.0f, g.radius * 0.02f);
    const float zf = camDist + g.radius * 6.0f;
    const float aspect = float(g.width) / float(g.height > 0 ? g.height : 1);
    bx::mtxProj(proj, 60.0f, aspect, zn, zf, bgfx::getCaps()->homogeneousDepth);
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
    const bool posed = clipOn && !g.poseBones.empty();
    float clipT = g.animTime;   // the playhead: poses the rig and drives the clip's material state
    if (clipOn) {
        const castlemist::granny::Anim& clip = g.clips[g.clipIndex];
        if (g.playing) {
            const uint64_t now = GetTickCount64();
            if (g.lastTickMs != 0 && now > g.lastTickMs)
                g.animTime += float(now - g.lastTickMs) * 0.001f;
            g.lastTickMs = now;
            // Playing wraps, so a clip loops instead of freezing on its last key.
            // granny_anim.hpp's sampler replicates boundary knots and does not loop
            // by itself -- that is a playback decision, not a curve one. Wrapped in
            // place (as the Shader view does), so a pause keeps a time inside the clip.
            if (clip.duration > 1e-6f && g.animTime > clip.duration) g.animTime = std::fmod(g.animTime, clip.duration);
        }
        // A scrubbed time is held in range: its end (the last key) stays reachable.
        clipT = std::clamp(g.animTime, 0.0f, std::max(clip.duration, 0.0f));
    }
    if (posed) castlemist::granny::composePose(g.poseBones, &g.clips[g.clipIndex], clipT, g.pose, &g.trackByName);
    // Each clip-animated material's state at the playhead, evaluated once here for all of its
    // draws, and only when the clip or the playhead moved since the last frame (orbiting and
    // effect repaints keep the cached frame).
    {
        const int clipNow = clipOn ? g.clipIndex : -1;
        const float clipTNow = clipOn ? clipT : 0.0f;
        for (State::ClipMat& cm : g.clipMats) {
            if (cm.frameClip == clipNow && cm.frameTime == clipTNow) continue;
            castlemist::extract::eval_clip_material(cm.plan, g.clipUvs, g.clipConsts, clipNow, clipTNow, cm.frame);
            cm.frameClip = clipNow;
            cm.frameTime = clipTNow;
        }
    }

    // Scratch for one draw's palette, reused across draws and frames.
    std::vector<float> palette;

    // In State::drawOrder, which is the draw order (view 0 is Sequential): as bgfx's default
    // sort puts the draws on a fresh device.
    for (const uint32_t di : g.drawOrder) {
        const Draw& d = g.draws[di];
        if (d.hidden) continue;   // a LOD stand-in over the full-detail geosets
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
        const castlemist::extract::ClipMaterialFrame* clipFrame =
            d.clipMat >= 0 && d.clipMat < (int)g.clipMats.size() ? &g.clipMats[(size_t)d.clipMat].frame : nullptr;

        float drawWorldT[16], drawWorldViewT[16];
        if (posed && d.rigidBone >= 0 && d.rigidBone < (int)g.pose.size()) {
            float sk[16], dw[16], dwv[16];
            castlemist::granny::skinMatrix(g.poseBones[d.rigidBone], g.pose[d.rigidBone], sk);
            bx::mtxMul(dw, sk, world);
            bx::mtxMul(dwv, dw, view);
            bx::mtxTranspose(drawWorldT, dw);
            bx::mtxTranspose(drawWorldViewT, dwv);
        } else {
            std::memcpy(drawWorldT, worldT, sizeof drawWorldT);
            std::memcpy(drawWorldViewT, worldViewT, sizeof drawWorldViewT);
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
                        if (!posed || bone < 0 || bone >= (int)g.pose.size()) {
                            std::memcpy(combined, world, sizeof combined);
                        } else {
                            float sk[16];
                            castlemist::granny::skinMatrix(g.poseBones[bone], g.pose[bone], sk);
                            bx::mtxMul(combined, sk, world);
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
                if (u.name == "CameraPosition") {
                    const float v[4] = {parkedEye[0], parkedEye[1], parkedEye[2], 1.0f};
                    bgfx::setUniform(h, v);
                    traceVec("camera", v);
                    continue;
                }
                // (1/w, 1/h, w, h), reciprocals first -- measured, see
                // gw2-engine-uniform-values.md. Left unset it was zero, which
                // zeroed every screen-space fetch and every soft-particle depth.
                if (u.name == "ScreenDims") {
                    const float sd[4] = {1.0f / float(g.width), 1.0f / float(g.height), float(g.width), float(g.height)};
                    bgfx::setUniform(h, sd);
                    traceVec("viewport", sd);
                    continue;
                }
                if (u.name == "Time") {
                    const float t = g.pinnedTime >= 0.0f ? g.pinnedTime : float(GetTickCount64() % 100000) * 0.001f;
                    const float v[4] = {t, t, t, t};
                    bgfx::setUniform(h, v);
                    traceVec(g.pinnedTime >= 0.0f ? "pinned time" : "frame time", v);
                    continue;
                }
                // The clip's value wins over a live edit and the material's own, as in the
                // Shader view (game_update_mat_cbs). A = (1, 0, offU, 0), B = (0, 1, offV, 0):
                // the identity kEngineUniforms holds, moved (render/detail/game_uniforms.h
                // game_uv_transform_consts; this surface has no static scroll).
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
                        u.name, u.num, g.overrides, d.matConsts, kEngineUniforms);
                    const char* source = g.overrides.count(u.name)      ? "override"
                                         : d.matConsts.count(u.name)    ? "material"
                                         : kEngineUniforms.count(u.name) ? "engine default"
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
                    bgfx::setTexture(slot, sh, d.textures[i].second);
                break;
            }
        }

        bgfx::setVertexBuffer(0, d.vb);
        if (!g.forceTwoSided || d.pairedIndexCount == 0 || !bgfx::isValid(d.ibSplit)) {
            // Not split: no pairs (forced two-sided as usual), or every triangle is
            // paired (the material's own cull for all of them).
            const bool allPaired = g.forceTwoSided && d.pairedIndexCount > 0;
            bgfx::setIndexBuffer(d.ib, 0, d.indexCount);
            bgfx::setState(g.forceTwoSided && !allPaired ? d.stateTwoSided : d.state);
            bgfx::submit(0, d.program, 0, BGFX_DISCARD_ALL);
            continue;
        }
        // Forced two-sided, but GW2 already made these triangles double-sided with
        // a reversed copy: cull them as the client does, or both copies tie on
        // depth and the later one -- possibly the inward one -- wins. Keep the
        // vertex buffer, textures, uniforms and transform for the lone-triangle
        // half; only the index range and the state change.
        bgfx::setIndexBuffer(d.ibSplit, 0, d.pairedIndexCount);
        bgfx::setState(d.state);
        bgfx::submit(0, d.program, 0, BGFX_DISCARD_INDEX_BUFFER);
        bgfx::setIndexBuffer(d.ibSplit, d.pairedIndexCount, d.indexCount - d.pairedIndexCount);
        bgfx::setState(d.stateTwoSided);
        bgfx::submit(0, d.program, 0, BGFX_DISCARD_ALL);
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

// Reserved view ids for the bake's own offscreen passes -- render()'s live
// on-screen view (id 0) is untouched by these.
constexpr bgfx::ViewId kBakeView = 1;
constexpr bgfx::ViewId kBakeBlitView = 2;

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
    if (!g.inited || g.draws.empty()) return false;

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

            // Identity palette: bake at bind pose (texturing is pose-
            // independent), same convention as this view's own unposed path.
            auto setAll = [&](const std::vector<BgfxBlobUniform>& list) {
                for (const auto& u : list) {
                    if (u.isSampler()) continue;
                    bgfx::UniformHandle uh = uniformFor(u);
                    if (!bgfx::isValid(uh)) continue;
                    if (u.name == "ViewProjection" || u.name == "World" || u.name == "WorldView" ||
                        u.name == "View") {
                        bgfx::setUniform(uh, identity);
                        continue;
                    }
                    if (u.name == "grbones") {
                        const uint16_t cap = std::max<uint8_t>(1, u.num);
                        static std::vector<float> palette;
                        palette.assign(static_cast<size_t>(cap) * 16, 0.0f);
                        for (uint16_t s = 0; s < cap; ++s) std::memcpy(palette.data() + s * 16, identity, 64);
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
                        bgfx::setTexture(slot, sh, d.textures[i].second);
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

bool bake_model_atlas(ModelPreview& model, uint32_t resolution, const std::set<uint32_t>* onlyMaterials) {
    if (!g.inited || g.draws.empty()) return false;

    // One representative draw per material -- its program, uniforms, textures
    // and render state are the same for every geoset sharing that material
    // (see bake_model_textures's own grouping), so it stands in for all of
    // them here too. Materials gw2bgfxview never got a working shader for
    // (missing AMAT, DXBC failed to compile, ...) have no entry and are left
    // completely untouched below -- same fallback as bake_model_textures.
    std::map<uint32_t, const Draw*> repDraw;
    for (const Draw& d : g.draws)
        if (d.passIndex == 0) repDraw.try_emplace(d.materialIndex, &d);

    // model.meshes indices grouped by material, source of truth for both the
    // new UV unwrap and the exported geometry (g.draws can be missing entries
    // this model.meshes/model.materials pairing never drops -- see
    // bake_model_textures's own note on the two being independent extractions).
    std::map<uint32_t, std::vector<int>> meshesByMat;
    for (size_t i = 0; i < model.meshes.size(); ++i) {
        const ModelMeshCPU& m = model.meshes[i];
        if (m.vertices.empty() || m.indices.empty()) continue;
        meshesByMat[m.materialIndex].push_back(static_cast<int>(i));
    }

    float identity[16];
    bx::mtxIdentity(identity);
    const float camPos[4] = {g.centre[0], g.centre[1], g.centre[2] - g.radius * g.distMul, 1.0f};
    const float timeVal[4] = {0, 0, 0, 0};
    static const bgfx::Attrib::Enum kTexCoordAttribs[8] = {
        bgfx::Attrib::TexCoord0, bgfx::Attrib::TexCoord1, bgfx::Attrib::TexCoord2, bgfx::Attrib::TexCoord3,
        bgfx::Attrib::TexCoord4, bgfx::Attrib::TexCoord5, bgfx::Attrib::TexCoord6, bgfx::Attrib::TexCoord7,
    };

    bool bakedAny = false;

    for (auto& [matIdx, meshIdxs] : meshesByMat) {
        if (onlyMaterials && onlyMaterials->find(matIdx) == onlyMaterials->end()) continue;
        auto dit = repDraw.find(matIdx);
        if (dit == repDraw.end() || !bgfx::isValid(dit->second->program)) continue;
        const Draw& rd = *dit->second;

        ModelMaterialCPU* mat = nullptr;
        for (auto& m : model.materials)
            if (m.index == matIdx) { mat = &m; break; }
        if (!mat) continue;

        // --- Chart generation: one xatlas mesh per ModelMeshCPU, all packed
        //     into one shared atlas for this material. ---
        xatlas::Atlas* atlas = xatlas::Create();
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
        if (!addOk) { xatlas::Destroy(atlas); continue; }

        xatlas::PackOptions packOpts;
        packOpts.resolution = resolution;
        packOpts.padding = 2;
        packOpts.bilinear = true;
        xatlas::Generate(atlas, xatlas::ChartOptions(), packOpts);

        // atlasCount > 1 means this material's unwrap didn't fit `resolution`
        // and xatlas split it into more than one image; only the first is
        // used here (see bake_model_atlas's header doc). meshCount must match
        // meshIdxs 1:1 -- AddMesh was called exactly once per entry, in order.
        if (atlas->meshCount != meshIdxs.size() || atlas->width == 0 || atlas->height == 0) {
            xatlas::Destroy(atlas);
            continue;
        }
        const uint16_t w = static_cast<uint16_t>(atlas->width), h = static_cast<uint16_t>(atlas->height);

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
            xatlas::Destroy(atlas);
            continue;
        }
        bgfx::FrameBufferHandle fb = bgfx::createFrameBuffer(1, &rt, false);
        bgfx::setViewFrameBuffer(kBakeView, fb);
        bgfx::setViewRect(kBakeView, 0, 0, w, h);
        bgfx::setViewClear(kBakeView, BGFX_CLEAR_COLOR, 0x000000ff);
        // No depth test here, so the order decides which triangle lands: submit order, not
        // bgfx's default program-handle sort (gw2bgfx_order.h).
        bgfx::setViewMode(kBakeView, bgfx::ViewMode::Sequential);

        std::vector<bgfx::VertexBufferHandle> scratchVb;
        std::vector<bgfx::IndexBufferHandle> scratchIb;
        std::vector<ModelMeshCPU> newMeshes(meshIdxs.size());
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

            ModelMeshCPU out;
            out.materialIndex = matIdx;
            out.hasTangents = srcMesh.hasTangents;
            out.hasSkin = srcMesh.hasSkin;
            out.vertexCount = am.vertexCount;
            out.vertices.resize(am.vertexCount);
            out.indices.assign(am.indexArray, am.indexArray + am.indexCount);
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

                // GPU raster vertex, same layout as the representative draw:
                // POSITION <- new atlas UV in clip space (so this texel is
                // exactly where the rasterizer lands it); every other
                // attribute <- the ORIGINAL vertex, so the real shader still
                // samples the source trim sheet/normal map correctly.
                const float posClip[4] = {au * 2.0f - 1.0f, -(av2 * 2.0f - 1.0f), 0.5f, 1.0f};
                packAttr(gpuVerts.data(), vi, bgfx::Attrib::Position, rd.layout, posClip);
                const float nrm[4] = {gv.nx, gv.ny, gv.nz, 0};
                packAttr(gpuVerts.data(), vi, bgfx::Attrib::Normal, rd.layout, nrm);
                const float tan[4] = {gv.tx, gv.ty, gv.tz, 0};
                packAttr(gpuVerts.data(), vi, bgfx::Attrib::Tangent, rd.layout, tan);
                const float bit[4] = {gv.bx, gv.by, gv.bz, 0};
                packAttr(gpuVerts.data(), vi, bgfx::Attrib::Bitangent, rd.layout, bit);
                const float uv0[4] = {origU, origV, 0, 0};
                packAttr(gpuVerts.data(), vi, kTexCoordAttribs[0], rd.layout, uv0);
                for (int c = 1; c < 8; ++c) {
                    const float uvc[4] = {gv.uv1[c - 1][0], gv.uv1[c - 1][1], 0, 0};
                    packAttr(gpuVerts.data(), vi, kTexCoordAttribs[c], rd.layout, uvc);
                }
                const float wgt[4] = {gv.bwt[0], gv.bwt[1], gv.bwt[2], gv.bwt[3]};
                packAttr(gpuVerts.data(), vi, bgfx::Attrib::Weight, rd.layout, wgt);
                // NOT gv.bidx: those are skeleton-wide bone indices (model_types.h),
                // already remapped away from the small per-geoset boneBindings slot
                // index the live shader's grbones palette is actually sized for --
                // that slot mapping doesn't survive into ModelPreview. Since grbones
                // is forced to an all-identity palette above regardless (bake at bind
                // pose), which slot each component reads doesn't affect the result as
                // long as it's in bounds -- slot 0 always is (cap = max(1, u.num)),
                // where gv.bidx could exceed a large skeleton's real palette size and
                // read out of bounds.
                const float idx4[4] = {0, 0, 0, 0};
                packAttr(gpuVerts.data(), vi, bgfx::Attrib::Indices, rd.layout, idx4);
            }
            newMeshes[k] = std::move(out);

            const bgfx::Memory* vmem = bgfx::copy(gpuVerts.data(), static_cast<uint32_t>(gpuVerts.size()));
            bgfx::VertexBufferHandle vb = bgfx::createVertexBuffer(vmem, rd.layout);
            if (!bgfx::isValid(vb)) continue;
            scratchVb.push_back(vb);
            const bgfx::Memory* imem =
                bgfx::copy(am.indexArray, static_cast<uint32_t>(am.indexCount * sizeof(uint32_t)));
            bgfx::IndexBufferHandle ib = bgfx::createIndexBuffer(imem, BGFX_BUFFER_INDEX32);
            if (!bgfx::isValid(ib)) continue;
            scratchIb.push_back(ib);

            // Identity palette + material uniforms/textures: same convention
            // as bake_model_textures (bake at bind pose; texturing is
            // pose-independent).
            auto setAll = [&](const std::vector<BgfxBlobUniform>& list) {
                for (const auto& u : list) {
                    if (u.isSampler()) continue;
                    bgfx::UniformHandle uh = uniformFor(u);
                    if (!bgfx::isValid(uh)) continue;
                    if (u.name == "ViewProjection" || u.name == "World" || u.name == "WorldView" ||
                        u.name == "View") {
                        bgfx::setUniform(uh, identity);
                        continue;
                    }
                    if (u.name == "grbones") {
                        const uint16_t cap = std::max<uint8_t>(1, u.num);
                        static std::vector<float> palette;
                        palette.assign(static_cast<size_t>(cap) * 16, 0.0f);
                        for (uint16_t s = 0; s < cap; ++s) std::memcpy(palette.data() + s * 16, identity, 64);
                        bgfx::setUniform(uh, palette.data(), cap);
                        continue;
                    }
                    if (u.name == "CameraPosition") { bgfx::setUniform(uh, camPos); continue; }
                    if (u.name == "Time") { bgfx::setUniform(uh, timeVal); continue; }
                    setUniformValue(uh, u, rd.matConsts);
                }
            };
            setAll(rd.vsU);
            setAll(rd.psU);
            for (size_t i = 0; i < rd.textures.size(); ++i) {
                const uint8_t slot = rd.textures[i].first;
                for (const auto& u : rd.psU) {
                    if (!u.isSampler() || u.regIndex != slot) continue;
                    if (const bgfx::UniformHandle sh = uniformFor(u); bgfx::isValid(sh))
                        bgfx::setTexture(slot, sh, rd.textures[i].second);
                    break;
                }
            }

            bgfx::setVertexBuffer(0, vb);
            bgfx::setIndexBuffer(ib, 0, am.indexCount);
            const uint64_t bakeState =
                (g.forceTwoSided ? rd.stateTwoSided : rd.state) &
                ~(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_MASK | BGFX_STATE_CULL_MASK);
            bgfx::setState(bakeState);
            bgfx::submit(kBakeView, rd.program, 0, BGFX_DISCARD_ALL);
        }

        bgfx::blit(kBakeBlitView, blitTex, 0, 0, rt);
        std::vector<uint8_t> cpuBuf(static_cast<size_t>(w) * h * 4);
        uint32_t readyFrame = bgfx::readTexture(blitTex, cpuBuf.data());
        uint32_t frameNum = bgfx::frame();
        for (int guard = 0; frameNum < readyFrame && guard < 8; ++guard) frameNum = bgfx::frame();

        for (bgfx::VertexBufferHandle vb : scratchVb) bgfx::destroy(vb);
        for (bgfx::IndexBufferHandle ib : scratchIb) bgfx::destroy(ib);
        bgfx::destroy(fb);
        bgfx::destroy(rt);
        bgfx::destroy(blitTex);
        xatlas::Destroy(atlas);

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
            // keep the GPU-rendered alpha as-is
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
        int newTexIdx = static_cast<int>(model.textures.size());
        model.textures.push_back(std::move(newTex));
        mat->diffuseTex = newTexIdx;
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
            int newNormalIdx = static_cast<int>(model.textures.size());
            model.textures.push_back(std::move(newNormal));
            mat->normalTex = newNormalIdx;
        } else {
            mat->normalTex = -1;
        }

        for (size_t k = 0; k < meshIdxs.size(); ++k)
            if (!newMeshes[k].vertices.empty())
                model.meshes[static_cast<size_t>(meshIdxs[k])] = std::move(newMeshes[k]);

        bakedAny = true;
    }

    return bakedAny;
}

} // namespace castlemist::gw2bgfxview

#endif // CASTLEMIST_HAVE_BGFX
