/// @file
/// @brief WorldView's Shader shading: the game's own bgfx DXBC material
///        shaders (ModelPreview::gameMaterials) on WorldView's device, for
///        the props near the camera.
///
/// Mirrors the main window's map-scene Shader path (scene.cpp
/// render_scene_game, game_material.cpp build_one_game_mat): one draw per
/// instance and submesh, the instance's World / WorldViewProjection /
/// WorldView written into the material's vertex cbuffer per draw, GVertex
/// vertices, the env rig's uniforms. What differs is only what WorldView
/// needs: its own device, textures from its TextureCache (capped at
/// WorldMaterialSettings::maxTextureSize), shaders and layouts shared across
/// materials by their DXBC bytes, one dynamic cbuffer per size instead of
/// two per material, and the build split out so it can run under a time
/// budget. The light buffer (sampler role 34, and the other engine globals
/// the extraction marks 1) comes from the light pre-pass the main window
/// runs (lighting.cpp: a world-normal G-buffer of the drawn opaque
/// submeshes, then kLightAccum off the env rig's SH uniforms), over the
/// game-drawn instances only.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/world/prop_swaps.h"

#include "detail/game_uniforms.h"
#include "detail/math.h"
#include "world_ingame.h"
#include "world_materials.h"

namespace castlemist::render {

/// The most LODs a game model keeps: the screen-size rule (game_lod) picks 0..3.
inline constexpr size_t kGameMaxLods = 4;


/// The engine uniforms that change per frame or per instance.
/// The fog uniforms are per frame too (In-game sets them from the map's haze,
/// world_ingame.h game_fog_uniforms; Shader leaves them zero, as the static
/// base uniforms had them).
enum class GameDyn : uint8_t { World, WorldViewProjection, WorldView, ViewProjection, View, CameraPosition, ScreenDims,
                               Time, FogColorNearMinusFar, FogColorFar, FogColorHeight, FogDepthCue, FogParam0, Count };

/// The GameDyn a bgfx uniform name is, or Count for any other.
GameDyn game_dyn_of(const std::string& name);

/// One material as the pass draws it.
struct GameMatWorld {
    ID3D11VertexShader* vs = nullptr;   ///< owned by the pass's program cache
    ID3D11PixelShader* ps = nullptr;
    ID3D11InputLayout* il = nullptr;
    ID3D11BlendState* blend = nullptr;        ///< non-null: drawn in the blended pass
    ID3D11BlendState* opaqueBlend = nullptr;  ///< blending off, the effect's write mask
    bool depthWrite = true;                   ///< shaderPassFlags & 0x40 clears it
    /// Per PS slot: a material texture by fileId (TextureCache, UNORM view),
    /// or one of the stand-ins (GameSamplerCPU::global: 1 grey light buffer,
    /// 2 grey env cube, 3 white shadow map, 4 far depth), or for the water
    /// one of the targets WorldView fills (5 scene depth, 6 scene colour
    /// copy, 7 water reflection; draw_water). -1 = unbound.
    uint32_t texFile[16] = {};
    /// The model's own texture where a placement swapped it (build_swap), used when the
    /// swap's texture failed to decode; 0 elsewhere.
    uint32_t ownFile[16] = {};
    int8_t global[16];
    /// Per-draw textures that are neither a cached fileId nor a stand-in (a
    /// terrain chunk's solid page, a flat normal): (slot, view), bound last.
    std::vector<std::pair<int, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>>> fixedSrv;
    /// PS slots (bit k = slot k) sampled clamped, not wrapped: a terrain chunk's
    /// pages (game_terrain_role_clamps).
    uint16_t clampSlots = 0;
    /// The cbuffers: their bytes with every static uniform and material
    /// constant in place, and where the GameDyn values go.
    struct Dyn { uint16_t off; GameDyn var; uint8_t vec4s; };
    std::vector<uint8_t> vsBase, psBase;
    std::vector<Dyn> vsDyn, psDyn;
    /// The registers that scroll a UV set by the material's texTransforms
    /// (game_uv_scrolls): written from GameFrame::seconds on every cbuffer write.
    std::vector<GameUvScroll> vsScroll, psScroll;
    bool lightStandIn = false;   ///< some slot is a global 1 (light buffer / other)
    /// The light pre-pass alpha-tests slot 0 (GameMaterial::prepassTextureCutout:
    /// a texture-sampling discard, not the stipple fade).
    bool cutout = false;
    /// In-game animated props (map-game-look-plan.md §8): the effect's skinned
    /// VS (GameMaterial::vsSkinDXBC, variant 1), its layout and cbuffer plan,
    /// and where its `grbones` palette sits. `skinWanted` with a null `vsSkin`:
    /// the trace had one and it failed to build here.
    ID3D11VertexShader* vsSkin = nullptr;
    ID3D11InputLayout* ilSkin = nullptr;
    std::vector<uint8_t> vsSkinBase;
    std::vector<Dyn> vsSkinDyn;
    std::vector<GameUvScroll> vsSkinScroll;
    int colourOff = -1;  ///< ModelColor's byte offset in vsBase (a plant's colour is written there per instance)
    int bonesOff = -1;   ///< grbones' byte offset in vsSkinBase
    int bonesMax = 0;    ///< palette entries the shader declares (255 in every traced one)
    bool skinWanted = false;
    /// The skin's `blint` in psBase (-1: none) and the texture that masks what it scales:
    /// solid white masks nothing, and settle() then holds blint down (detail/backlight_hold.h).
    int blintOff = -1;
    int blintSlot = 0;       ///< the PS slot of that texture
    float blintOwn = 0;      ///< blint as the material has it
    /// Where a placement's own shader values go: each uniform the engine does not fill,
    /// by its token name. Shared by the copies build_swap makes.
    struct ConstAt { std::string name; int off; enum : uint8_t { Vs, Ps, VsSkin } in; };
    std::shared_ptr<const std::vector<ConstAt>> constAt;
    bool ok = false;
    GameMatWorld() { for (auto& g : global) g = -1; }
};

/// One model's game-shader state.
struct GameModelWorld {
    enum class State : uint8_t { NoData, Waiting, Ready, NoShader };
    std::shared_ptr<const ModelPreview> game;   ///< add(): gameMaterials + texture headers
    Microsoft::WRL::ComPtr<ID3D11Buffer> vb, ib;
    /// kind / bone: how the submesh follows an animated instance's pose
    /// (game_mesh_skin_kind; bone = the Rigid submesh's bone, -1 otherwise).
    struct Sub {
        uint32_t first = 0, count = 0, mat = 0;
        int mesh = -1;   ///< the mesh's number in the model file (ModelMeshCPU::sourceIndex)
        GameSkinKind kind = GameSkinKind::Static;
        int bone = -1;
    };
    /// Per LOD, one per non-empty mesh: lodSubs[0] is LOD0 (`indices`), lodSubs[k]
    /// each mesh's index set k clamped to the sets it has (mesh_bake.cpp flatten's
    /// packing, so the game pass and the Materials look agree on a LOD).
    std::vector<std::vector<Sub>> lodSubs;
    std::vector<std::vector<Sub>> wholeSubs;   ///< build() hid parts: lodSubs with them, for the swap sets; else empty
    std::vector<GameMatWorld> mats;   ///< by position, as ModelMeshCPU::materialIndex
    UINT stride = sizeof(GVertex);    ///< sizeof(GameTerrainVtx) for a terrain slot
    State state = State::NoData;
    bool built = false;               ///< build() ran (Ready or NoShader)
    bool texturesSettled = false;     ///< every material texture Ready or Failed
    bool lightStandIn = false;
    /// Animated instances (map-game-look-plan.md §8): the largest bone a
    /// Smooth submesh drawn with its skinned VS indexes (-1: none), the
    /// smallest palette those submeshes' shaders declare, whether one of
    /// them failed to build its skinned VS (skinFailed), and whether one has
    /// no skinned VS in its AMAT (skinUnskinned: the client then draws it
    /// with variant 0, unskinned, BgfxShader_FindVsVariant's fallback).
    int maxBone = -1, bonesMax = 0;
    bool skinFailed = false, skinUnskinned = false;
};

/// Per-frame values of the GameDyn uniforms (16 floats each; the bgfx
/// matrices are the transposed row-vector Mat4s, as scene.cpp writes them).
struct GameFrame {
    float v[static_cast<int>(GameDyn::Count)][16] = {};
    Mat4 view{}, viewProj{};
    double seconds = 0;              ///< the frame clock, double (the float Time steps after days)
    float scrollUnitSeconds = 1;     ///< WorldMaterialSettings::uvScrollUnitSeconds
};

class WorldGamePass {
public:
    /// The stand-in textures and the sampler. False on failure.
    bool create(ID3D11Device* dev);
    /// Drops every model's state (set_world); keeps the program cache.
    /// @p terrainSlots more slots follow the models, one per terrain chunk
    /// (terrain_slot), drawn by the same functions as a model.
    void reset(size_t models, size_t terrainSlots = 0);
    /// The slot of terrain chunk @p chunk (after the models).
    uint32_t terrain_slot(size_t chunk) const { return static_cast<uint32_t>(terrainBase_ + chunk); }
    /// Whether terrain slot @p slot was built (Waiting, Ready or NoShader).
    bool terrain_built(uint32_t slot) const { return slot < models_.size() && models_[slot].built; }
    /// Builds terrain slot @p slot from its AMAT's positional trace @p c
    /// (trace_terrain_game_material): material sampler at position j binds
    /// @p posOverride[j] when set, else @p posFileIds[j] from the texture
    /// cache (0: grey). One LOD; the vertices @p verts and the chunk's index
    /// buffer @p ib (@p ibCount indices, shared, not copied). The positions whose
    /// @p posRoles is a page are sampled clamped. NoShader when
    /// the material fails to build or its VS reads past GameTerrainVtx.
    void build_terrain(ID3D11Device* dev, uint32_t slot, const GameMaterial& c, const std::vector<uint32_t>& posFileIds,
                       const std::vector<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>>& posOverride,
                       const std::vector<castlemist::world::TerrainTexRole>& posRoles,
                       const std::vector<GameTerrainVtx>& verts, ID3D11Buffer* ib, uint32_t ibCount,
                       const GameVals& vals);
    /// Terrain slot @p slot's state: NoData before build_terrain, Waiting
    /// until its cached textures settle in @p tex, then Ready or NoShader.
    GameModelWorld::State terrain_state(uint32_t slot, const TextureCache& tex);
    int terrain_built_count() const { return terrainBuilt_; }
    int terrain_failed_count() const { return terrainFailed_; }
    /// Some built game material scrolls a UV set: the view needs frames while Motion runs.
    bool scrolls() const { return scrolls_; }
    /// Records a traced model; false when @p m is out of range or already had data.
    bool add(uint32_t m, std::shared_ptr<const ModelPreview> game);
    /// @p m's state, with @p preview the model's geometry (null: not in yet):
    /// NoData before add(), Waiting until build() ran and every material
    /// texture is settled in @p tex, then Ready or NoShader.
    GameModelWorld::State state(uint32_t m, const ModelPreview* preview, const TextureCache& tex);
    /// Adds the textures slot @p m's shaders sample to @p out, once built.
    void texture_ids(uint32_t m, std::vector<uint32_t>& out) const {
        if (m >= models_.size()) return;
        for (const GameMatWorld& g : models_[m].mats)
            for (uint32_t id : g.texFile)
                if (id) out.push_back(id);
    }
    /// Whether @p m has data and geometry but has not been built yet.
    bool needs_build(uint32_t m, const ModelPreview* preview) const;
    /// Creates @p m's GPU state from its game data and @p preview's LOD0
    /// meshes. NoShader when any submesh's material has no usable game
    /// shader (the whole model then falls back). The parts @p hidden (Sub::mesh, ascending)
    /// are not drawn in this slot; build_swap() sees them.
    void build(ID3D11Device* dev, uint32_t m, const ModelPreview& preview, const GameVals& vals,
               const std::vector<int>& hidden = {});
    /// Slot @p slot (below the terrain) becomes model @p base, already built, with the
    /// textures and shader values of a placement's @p changes: the same buffers and
    /// shaders. NoShader when @p base is. Nothing before @p base is built.
    void build_swap(uint32_t slot, uint32_t base, const ModelPreview& preview, const castlemist::world::PropSwap& changes);
    /// Whether slot @p slot is still to be made by build_swap from the built @p base.
    bool needs_swap(uint32_t slot, uint32_t base) const {
        return slot < terrainBase_ && base < terrainBase_ && models_[base].built && !models_[slot].built;
    }
    /// The frame's camera values (call once per frame before draw_instance).
    void begin_frame(const GameFrame& f) { frame_ = f; }
    /// Binds the shared sampler on slots 0-15 and the topology.
    void bind_common(ID3D11DeviceContext* ctx);
    /// Draws instance @p world of Ready model @p m at LOD @p lod (clamped to
    /// its LODs): the opaque submeshes (@p blendedPass false) or the blended
    /// ones. Returns draw calls, adds triangles to @p tris.
    int draw_instance(ID3D11Device* dev, ID3D11DeviceContext* ctx, uint32_t m, const Mat4& world, bool blendedPass,
                      const TextureCache& tex, ID3D11DepthStencilState* dss, ID3D11DepthStencilState* dssNoWrite,
                      size_t& tris, int lod = 0, uint32_t tint = 0);
    /// Compiles the light pre-pass (kNormalGBuffer, kLightAccum). False on failure.
    bool create_prepass(ID3D11Device* dev);
    /// (Re)creates the pre-pass targets at @p w x @p h; false on failure
    /// (the pass then binds the grey stand-in).
    bool resize_prepass(ID3D11Device* dev, int w, int h);
    /// One instance of the light pre-pass: model, world, LOD, and for an
    /// animated instance its pose (pose_palette; null: static).
    struct PrepassInst {
        uint32_t m = 0;
        const Mat4* world = nullptr;
        int lod = 0;
        const std::vector<float>* pose = nullptr;
    };
    /// The light pre-pass over the opaque submeshes of @p insts using @p dsv
    /// (cleared here): fills the light buffer the draws then bind at their
    /// global-1 slots. @p vals carries the SH rig. Leaves the context's
    /// targets unbound.
    void light_prepass(ID3D11DeviceContext* ctx, const std::vector<PrepassInst>& insts,
                       ID3D11DepthStencilView* dsv, ID3D11DepthStencilState* dss, ID3D11RasterizerState* rs,
                       const TextureCache& tex, const GameVals& vals, int w, int h);
    /// Forgets the frame's light buffer (the next draws bind the stand-in).
    void clear_light() { lightValid_ = false; }
    /// The light buffer light_prepass just filled and the normals it read (null without one), for more lights on top.
    ID3D11RenderTargetView* light_target() const { return lightValid_ ? lightRtv_.Get() : nullptr; }
    ID3D11ShaderResourceView* light_normals() const { return nrmSrv_.Get(); }
    static float light_encode();   ///< what light_prepass multiplied the light by
    /// Draws the opaque submeshes of Ready model @p m at LOD @p lod for every
    /// world in @p worlds: each material is bound once, then per instance only
    /// the cbuffers that read per-instance values are rewritten. Returns draw calls.
    /// @p tints: per world its plant's colour (FoliageGrid::tint), null = none has one.
    int draw_opaque_group(ID3D11Device* dev, ID3D11DeviceContext* ctx, uint32_t m, const std::vector<const Mat4*>& worlds,
                          const TextureCache& tex, ID3D11DepthStencilState* dss, size_t& tris, int lod = 0,
                          const std::vector<uint32_t>* tints = nullptr);
    /// Whether Ready model @p m has any blended submesh.
    bool has_blended(uint32_t m) const;
    /// In-game animated props (map-game-look-plan.md §8): whether instances of
    /// Ready model @p m posed with a @p bones-bone pose draw on their game
    /// shaders. False when a Smooth submesh's skinned VS failed to build, or
    /// indexes a bone past the pose or past its shader's palette; the caller
    /// then keeps the Materials skinned pass for them.
    bool can_animate(uint32_t m, size_t bones) const;
    /// draw_instance for an animated instance posed by @p pose (pose_palette:
    /// 16 floats per bone): a Smooth submesh with its material's skinned VS
    /// and `grbones` = game_bone_palette(pose, world); a Rigid one with the
    /// plain VS and World = game_rigid_world; a Static one, and a Smooth one
    /// whose AMAT has no skinned VS (the client's variant-0 fallback, bind
    /// pose), with the plain VS and @p world. Call can_animate first.
    int draw_animated(ID3D11Device* dev, ID3D11DeviceContext* ctx, uint32_t m, const Mat4& world,
                      const std::vector<float>& pose, bool blendedPass, const TextureCache& tex,
                      ID3D11DepthStencilState* dss, ID3D11DepthStencilState* dssNoWrite, size_t& tris, int lod = 0);
    /// Built models with a Smooth submesh whose skinned VS failed to build /
    /// whose AMAT has none (cumulative since reset()).
    int skin_models_failed() const { return skinFailed_; }
    int skin_models_unskinned() const { return skinUnskinned_; }
    /// How many LODs Ready model @p m has (0 when it is not built).
    int lod_count(uint32_t m) const;
    /// Draw calls one instance of Ready model @p m costs at LOD @p lod (both passes).
    int draws_per_instance(uint32_t m, int lod) const;

    /// The In-game water (map-game-look-plan.md §7): one slot apart from the
    /// models and terrain, built from the water preset's game material @p c
    /// (trace_water_game_material: the sampler at texture position j binds
    /// @p texFileIds[j]; the engine roles 35 / 36 / 46 bind draw_water's
    /// targets) over @p mesh, with its own GameWaterVtx input layout. NoShader
    /// when the material fails to build or its VS reads an input other than
    /// POSITION, NORMAL and COLOR.
    void build_water(ID3D11Device* dev, const GameMaterial& c, const std::vector<uint32_t>& texFileIds,
                     const GameWaterMesh& mesh, const GameVals& vals);
    /// The water slot's state: NoData before build_water, Waiting until its
    /// textures settle in @p tex, then Ready or NoShader.
    GameModelWorld::State water_state(const TextureCache& tex);
    /// Draws the Ready water with frame @p f (its ScreenDims as
    /// game_water_screen_dims), the client-filled uniforms @p u and the
    /// frame's scene depth (view depth / far), scene colour copy and
    /// reflection (null: the stand-ins). Depth-tested; depth written unless
    /// the material says not. Returns draw calls, adds triangles to @p tris.
    int draw_water(ID3D11Device* dev, ID3D11DeviceContext* ctx, const GameFrame& f, const GameWaterUniforms& u,
                   ID3D11ShaderResourceView* sceneDepth, ID3D11ShaderResourceView* sceneColour,
                   ID3D11ShaderResourceView* reflection, const TextureCache& tex, ID3D11DepthStencilState* dss,
                   ID3D11DepthStencilState* dssNoWrite, size_t& tris);
    /// Bytes of the water mesh's buffers (0 before build_water).
    size_t water_bytes() const { return waterBytes_; }

    int models_built() const { return built_; }
    int models_failed() const { return failed_; }
    int programs() const { return static_cast<int>(vs_.size() + ps_.size()); }
    int light_stand_ins() const { return lightStandIns_; }
    /// Bytes of the built models' vertex and index buffers (cumulative since reset()).
    size_t gpu_bytes() const { return gpuBytes_; }

private:
    bool build_mat(ID3D11Device* dev, const GameMaterial& c, const ModelPreview& game, const GameVals& vals,
                   GameMatWorld& g);
    ID3D11Buffer* cbuffer(ID3D11Device* dev, size_t bytes, bool vs);
    void write_cb(ID3D11DeviceContext* ctx, ID3D11Buffer* b, const std::vector<uint8_t>& base,
                  const std::vector<GameMatWorld::Dyn>& dyn, const std::vector<GameUvScroll>& scroll, int colourOff = -1,
                  uint32_t tint = 0);
    /// Binds @p g's shaders, layout, cbuffers and textures (not blend/depth);
    /// with @p skinned its skinned VS and layout instead of the plain ones.
    void bind_material(ID3D11DeviceContext* ctx, const GameMatWorld& g, ID3D11Buffer* vcb, ID3D11Buffer* pcb,
                       const TextureCache& tex, bool skinned = false);
    /// write_cb for @p g's skinned VS: its base with the frame's values, then
    /// @p palette (game_bone_palette) at bonesOff.
    void write_skin_cb(ID3D11DeviceContext* ctx, ID3D11Buffer* b, const GameMatWorld& g,
                       const std::vector<float>& palette);
    /// inst_ for one instance.
    void set_instance(const Mat4& world);
    /// @p m's submeshes at LOD @p lod, clamped to its LODs (null when it has none).
    const std::vector<GameModelWorld::Sub>* subs_at(uint32_t m, int lod) const;
    /// Ready once every cached texture of @p g's materials settled (state()'s rule).
    GameModelWorld::State settle(GameModelWorld& g, const TextureCache& tex);

    std::vector<GameModelWorld> models_;
    std::unordered_map<uint64_t, Microsoft::WRL::ComPtr<ID3D11VertexShader>> vs_;
    std::unordered_map<uint64_t, Microsoft::WRL::ComPtr<ID3D11PixelShader>> ps_;
    std::unordered_map<uint64_t, Microsoft::WRL::ComPtr<ID3D11InputLayout>> il_;
    std::unordered_map<uint64_t, Microsoft::WRL::ComPtr<ID3D11BlendState>> blend_;
    std::unordered_map<size_t, Microsoft::WRL::ComPtr<ID3D11Buffer>> vsCb_, psCb_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> grey_, envCube_, white_, farDepth_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_, clamp_;
    uint16_t clampBound_ = 0;   ///< the clampSlots of the samplers bound now (bind_common: 0)
    // The water slot.
    GameModelWorld water_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> waterIl_;
    /// Byte offsets of the client-filled water uniforms in the water material's
    /// cbuffers (-1: the shader has none): wtrprmv, wtrprmd, wtrprme (VS);
    /// wtrprmp, wtrclrs, wtrclrd, wtrclrp, BlurryWater (PS).
    int waterVsOff_[3] = {-1, -1, -1}, waterPsOff_[5] = {-1, -1, -1, -1, -1};
    ID3D11ShaderResourceView* engine_[3] = {};   ///< draw_water's targets while it draws
    size_t waterBytes_ = 0;
    // Light pre-pass.
    Microsoft::WRL::ComPtr<ID3D11VertexShader> nrmVs_, lightVs_, nrmSkinVs_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> nrmSkinIl_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> bonesCb_;   ///< kNormalGBufferSkin's palette (255 row-vector matrices)
    std::vector<float> pal_, palRow_;               ///< scratch: a draw's grbones / the pre-pass palette
    Microsoft::WRL::ComPtr<ID3D11PixelShader> nrmPs_, lightPs_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> nrmIl_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> nrmCb_, lightCb_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> nrmRtv_, lightRtv_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> nrmSrv_, lightSrv_;
    bool lightValid_ = false;
    GameFrame frame_;
    bool scrolls_ = false;   ///< some built material has a UV scroll plan (scrolls())
    float inst_[3][16] = {};   ///< World, WorldViewProjection, WorldView of the instance being drawn
    std::vector<uint8_t> scratch_;
    int built_ = 0, failed_ = 0, lightStandIns_ = 0;
    int terrainBuilt_ = 0, terrainFailed_ = 0;
    int skinFailed_ = 0, skinUnskinned_ = 0;
    size_t terrainBase_ = 0;
    size_t gpuBytes_ = 0;
};

} // namespace castlemist::render
