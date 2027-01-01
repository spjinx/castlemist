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

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/world/prop_swaps.h"

#include "detail/game_uniforms.h"
#include "detail/math.h"
#include "frame_consts.h"
#include "world_ingame.h"
#include "world_materials.h"
#include "world_times.h"

namespace castlemist::render {

/// The most LODs a game model keeps: the screen-size rule (game_lod) picks 0..3.
inline constexpr size_t kGameMaxLods = 4;


/// The engine uniforms that change per frame or per instance.
/// The fog uniforms are per frame too (In-game sets them from the map's haze,
/// world_ingame.h game_fog_uniforms; Shader leaves them zero, as the static
/// base uniforms had them). From ShSun to SunDirection they are the light of the hour: written only when
/// GameFrame::hourLight is set (dusk and night); by day the static base has them. TimeOfDay is the day weight
/// (1 day, 0 night), written every frame: it puts the windows and lamps on models out by day. The four WorldToShadow rows, and
/// ShSunData with them, are written only while the map's baked shadow is drawn (GameFrame::set_shadow).
enum class GameDyn : uint8_t { World, WorldViewProjection, WorldView, ViewProjection, View, CameraPosition, ScreenDims,
                               Time, FogColorNearMinusFar, FogColorFar, FogColorHeight, FogDepthCue, FogParam0, Wind, WindGust, ShSun, ShSunData,
                               ShSunColor, ShRed, ShGreen, ShBlue, SunDirection, TimeOfDay, WorldToShadowA, WorldToShadowB, WorldToShadowC, WorldToShadowD, Count };

/// The GameDyn a bgfx uniform name is, or Count for any other.
GameDyn game_dyn_of(const std::string& name);

/// How many bytes of its constants (b0) the shader @p dxbc reads. The game's pixel shaders come with room for
/// 32 KB and read a few hundred bytes. SIZE_MAX: not known, or it picks them by a number of its own.
size_t shader_constants_read(const std::vector<uint8_t>& dxbc);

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
    /// copy, 7 water reflection; draw_water), or kNoEmblem. -1 = unbound.
    static constexpr int8_t kNoEmblem = 8;   ///< a guild's emblem, of no guild: clear, as the client has it
    uint32_t texFile[16] = {};
    /// The model's own texture where a placement swapped it (build_swap), used when the
    /// swap's texture failed to decode; 0 elsewhere.
    uint32_t ownFile[16] = {};
    int8_t global[16];
    /// Per-draw textures that are neither a cached fileId nor a stand-in (a
    /// terrain chunk's solid page, a flat normal): (slot, view), bound last.
    std::vector<std::pair<int, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>>> fixedSrv;
    /// How each PS slot is read outside 0-1, four bits a slot (GameSamplerCPU::wrap; 0 repeats).
    /// A terrain chunk's pages are clamped (game_terrain_role_clamps).
    uint64_t wrapSlots = 0;
    /// The cbuffers: their bytes with every static uniform and material
    /// constant in place, as far as the shader reads them, and where the GameDyn values go.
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
    /// @p vs drawing many copies a call, each with its own GameCopyValues from b1 (dxbc_patch::with_instances), and its
    /// layout; null when the shader could not be edited or the pixel shader needs per-instance values too.
    ID3D11VertexShader* vsMany = nullptr;
    ID3D11InputLayout* ilMany = nullptr;
    bool allCopyValues = false;   ///< it reads the second half of GameCopyValues too
    bool psOwn = false;           ///< the pixel shader reads per-instance values
    /// The views of texFile (null: no texture there, or not to be had), good while TextureCache::changed() is viewsAt.
    mutable ID3D11ShaderResourceView* views[16] = {};
    mutable uint64_t viewsAt = UINT64_MAX;
    uint8_t plant = 0;   ///< ModelMaterialCPU::plant: the light pre-pass bends it as @p vs does
    int swayOff = -1;    ///< VegPara's byte offset in vsBase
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
    /// What the model's clips move on this material: its UV sets and constants, and where they sit, by
    /// ConstAt's stage. Null when they move nothing, or the game data brought no clips.
    struct ClipAt { int off; uint32_t token; int uvSet; int axis; };   ///< uvSet -1: the constant `token`
    struct ClipLook {
        castlemist::extract::ClipMaterialPlan plan;
        std::vector<std::vector<ModelUvAnimCPU>> uvs;         ///< ModelPreview::animClipUvs: build() lets go of the game data
        std::vector<std::vector<ModelMatConstAnimCPU>> consts;
        std::vector<ClipAt> at[3];
    };
    std::shared_ptr<const ClipLook> clipLook;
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
    /// The materials' own normal passes (GameMaterial::normalPass), by the same positions; not ok: it has none.
    /// Empty unless the pass keeps them (WorldGamePass::keep_normals).
    std::vector<GameMatWorld> normals;
    bool normalsSettled = false;      ///< every texture they sample Ready or Failed
    UINT stride = sizeof(GVertex);    ///< sizeof(GameTerrainVtx) for a terrain slot
    State state = State::NoData;
    bool built = false;               ///< build() ran (Ready or NoShader)
    bool blended = false;             ///< some submesh is drawn in the blended pass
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

class WorldGamePass;

/// Per-frame values of the GameDyn uniforms (16 floats each; the bgfx
/// matrices are the transposed row-vector Mat4s, as scene.cpp writes them).
struct GameFrame {
    float v[static_cast<int>(GameDyn::Count)][16] = {};
    Mat4 view{}, viewProj{};
    double seconds = 0;              ///< the frame clock, double (the float Time steps after days)
    float scrollUnitSeconds = 1;     ///< WorldMaterialSettings::uvScrollUnitSeconds
    bool hourLight = false;          ///< the values from ShSun on are set (set_hour_light)
    /// The light of dusk or night (WorldTimeLight::vals) into `v`; a name it lacks stays 0.
    void set_hour_light(const GameVals& vals);
    bool shadow = false;             ///< the map's baked shadow is drawn: the WorldToShadow rows and ShSunData are set
    ID3D11ShaderResourceView* mirror = nullptr;      ///< what shiny things mirror (world_mirror.h); null: a plain grey
    ID3D11ShaderResourceView* shadowMap = nullptr;   ///< its depth and depth squared, for the shaders that test it themselves
    /// @p rows: the client's WorldToShadowA..D; @p vals: the hour's, for shSunData; @p influence goes in its w.
    void set_shadow(ID3D11ShaderResourceView* map, const float rows[4][4], const GameVals& vals, float influence);
    /// Whether @p d is written each frame; the others keep what the material was built with.
    bool sets(GameDyn d) const {
        return d < GameDyn::ShSun || d == GameDyn::TimeOfDay || (d >= GameDyn::WorldToShadowA ? shadow : hourLight || (shadow && d == GameDyn::ShSunData));
    }
};

/// What one copy has of its own, in b1 of GameMatWorld::vsMany; most shaders read the first two only.
struct GameCopyValues { float world[16], worldView[16], wvp[16], colour[4]; };
inline constexpr uint32_t kCopyVec4s = sizeof(GameCopyValues) / 16, kShortCopyVec4s = 8;

/// One instance of the light pre-pass: model, world, LOD, and for an
/// animated instance its pose (pose_palette; null: static).
struct GamePrepassInst {
    uint32_t m = 0;
    const Mat4* world = nullptr;
    int lod = 0;
    const std::vector<float>* pose = nullptr;
    const WorldGamePass* of = nullptr;   ///< whose model @p m is (null: this pass's own)
    bool tiny = false;   ///< a few pixels high: own_normals gives it the stand-in, its normal map would not show
};

/// Placements to be drawn, as plain data: the draw calls in their order, and all their constants. Made without
/// Direct3D, so several can be made at once on threads of their own; WorldGamePass::draw() then draws them.
/// The pass's models, the frame and what is listed must stay as they are until then.
class GameList {
public:
    /// Empty again, for models of @p pass in the frame @p f; at no clip.
    void begin(const WorldGamePass& pass, const GameFrame& f);
    /// The clip the next ones are in (WorldGamePass::set_clip).
    void set_clip(int clip, float seconds) { clip_ = clip, clipSeconds_ = seconds; }
    /// Copies of one model at one LOD; as WorldGamePass::draw_opaque_group.
    void group(uint32_t m, const std::vector<const Mat4*>& worlds, int lod, const std::vector<uint32_t>* tints = nullptr,
               const std::vector<const std::vector<float>*>* poses = nullptr);
    /// One placement; as draw_instance.
    void one(uint32_t m, const Mat4& world, bool blendedPass, int lod, uint32_t tint);
    /// One in a pose; as draw_animated.
    void posed(uint32_t m, const Mat4& world, const std::vector<float>& pose, bool blendedPass, int lod);
    /// Which normals: every solid surface's vertex normals; the materials' own normal passes, where there is one; vertex
    /// normals with a stand-in gloss, for those that need normals and have no such pass.
    enum class Normals : uint8_t { Vertex, Own, StandIn };
    /// The order the light pre-pass draws in: copies of one model at one LOD that play no clip side by side, then
    /// the others (the posed ones first for Normals::Own); and where each of @p parts lists begins, the end last.
    struct Order {
        std::vector<uint32_t> at;
        std::vector<size_t> parts;
    };
    static Order prepass_order(const WorldGamePass& pass, const std::vector<GamePrepassInst>& insts, size_t parts, Normals which = Normals::Vertex);
    /// Part @p part of them, for WorldGamePass::light_prepass() and own_normals().
    void normals(const std::vector<GamePrepassInst>& insts, const Order& order, size_t part, Normals which = Normals::Vertex);

private:
    friend class WorldGamePass;
    static constexpr uint32_t kNowhere = UINT32_MAX;
    /// One draw call. The places are in room_.
    struct Item {
        const GameModelWorld* gm;
        const GameMatWorld* g;
        uint32_t first, count, copies;   ///< copies 0: one, by itself
        bool skinned, blended, noDepth;   ///< noDepth: it leaves the depth alone
        uint32_t vs, vsBytes, ps;
        uint32_t own = kNowhere, ownBytes = 0;   ///< the GameCopyValues of its copies
    };
    struct Normal {
        const GameModelWorld* gm;
        const GameMatWorld* cut;         ///< cut out by this material's first texture; null: whole
        uint32_t first, count, copies;   ///< copies 0: skinned; 1: with the shader for one, whose last bits differ
        uint32_t at, bytes, plant;
    };
    /// Constants already in room_, by whose they are and the moment of the clip.
    struct Placed { const GameMatWorld* g = nullptr; int clip = 0; float at = 0; uint32_t place = 0; };
    using PlacedSet = std::array<Placed, 128>;
    /// Where @p g has its place in @p set. True: it is there; else @p p is to be filled.
    bool find(PlacedSet& set, const GameMatWorld& g, Placed*& p) const;

    const std::vector<GameMatWorld::ClipAt>* clip_at(const GameMatWorld& g);
    void put_clip(uint8_t* p, size_t size, const std::vector<GameMatWorld::ClipAt>* at) const;
    void set_instance(const Mat4& world);
    /// The constants of @p g with the frame's values and the clip's, for the instance in inst_.
    uint32_t put_vs(const GameMatWorld& g, uint32_t tint);
    uint32_t put_ps(const GameMatWorld& g);
    /// The same for all copies: made once for each moment of a clip.
    uint32_t shared_vs(const GameMatWorld& g);
    uint32_t shared_ps(const GameMatWorld& g);
    uint32_t put_plant(const GameMatWorld& g);
    /// The GameCopyValues of @p worlds, what one draw takes of them every 64 KB. @p colour: ModelColor for those without a tint.
    uint32_t put_copies(const std::vector<const Mat4*>& worlds, const std::vector<uint32_t>* tints, uint32_t vec4s, const float colour[4]);
    /// What @p s is drawn with in the pass being listed; null: not in it.
    const GameMatWorld* look_of(const GameModelWorld& gm, const GameModelWorld::Sub& s, bool blended, bool posed) const;
    void put_single(const GameModelWorld& gm, const GameMatWorld& g, const GameModelWorld::Sub& s, const Mat4& world, uint32_t tint, bool blended);
    bool no_depth(const GameMatWorld& g, bool blended) const { return (blended || ownNormals_) && !g.depthWrite; }
    void own_normals(const std::vector<GamePrepassInst>& insts, const Order& order, size_t part);

    const WorldGamePass* pass_ = nullptr;
    const GameFrame* frame_ = nullptr;
    ConstRoom room_;
    std::vector<Item> items_;
    std::vector<Normal> normals_;
    uint32_t camera_ = kNowhere;   ///< normals_: the skinned shader's CB
    int plantsMoved_ = 0;
    bool ownNormals_ = false;      ///< the materials' own normal passes are being listed
    PlacedSet vsAt_, psAt_, plantAt_;
    float inst_[3][16] = {};   ///< World, WorldViewProjection, WorldView of the instance being listed
    int clip_ = -2;            ///< WorldGamePass::kNoClip
    float clipSeconds_ = 0;
    castlemist::extract::ClipMaterialFrame clipFrame_;   ///< of the material being listed
    std::vector<float> pal_;                             ///< scratch: a draw's grbones
};

class WorldGamePass {
public:
    WorldDrawCounts counts;   ///< since create()
    /// The stand-in textures and the sampler. False on failure.
    bool create(ID3D11Device* dev);
    /// Drops every model's state (set_world); keeps the program cache.
    /// @p terrainSlots more slots follow the models, one per terrain chunk
    /// (terrain_slot), drawn by the same functions as a model.
    void reset(size_t models, size_t terrainSlots = 0);
    /// Whether build() and build_terrain() also make the materials' own normal passes, for own_normals().
    void keep_normals(bool on) { keepNormals_ = on; }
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
                       const GameVals& vals, const float flow[2] = nullptr);
    /// Terrain slot @p slot's state: NoData before build_terrain, Waiting
    /// until its cached textures settle in @p tex, then Ready or NoShader.
    GameModelWorld::State terrain_state(uint32_t slot, const TextureCache& tex);
    /// Built materials that sample the mirror picture.
    int mirroring() const {
        int n = 0;
        for (const GameModelWorld& m : models_)
            n += static_cast<int>(std::count_if(m.mats.begin(), m.mats.end(), [](const GameMatWorld& g) { return std::find(std::begin(g.global), std::end(g.global), 2) != std::end(g.global); }));
        return n;
    }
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
    /// The clip the next draws are in, and where in it: for the materials it moves (GameMatWorld::clipLook).
    /// -1: at rest; kNoClip (as it starts): the materials stay as they were built.
    static constexpr int kNoClip = -2;
    void set_clip(int clip, float seconds) { clip_ = clip, clipSeconds_ = seconds; }
    /// Whether a clip of @p m moves one of its materials.
    bool clips_move(uint32_t m) const {
        return m < models_.size() && std::any_of(models_[m].mats.begin(), models_[m].mats.end(), [](const GameMatWorld& g) { return g.clipLook != nullptr; });
    }
    /// Draws instance @p world of Ready model @p m at LOD @p lod (clamped to
    /// its LODs): the opaque submeshes (@p blendedPass false) or the blended
    /// ones. Returns draw calls, adds triangles to @p tris.
    int draw_instance(ID3D11Device* dev, ID3D11DeviceContext* ctx, uint32_t m, const Mat4& world, bool blendedPass,
                      const TextureCache& tex, ID3D11DepthStencilState* dss, ID3D11DepthStencilState* dssNoWrite,
                      size_t& tris, int lod = 0, uint32_t tint = 0);
    /// Draws @p lists one after the other. Their constants go to the card in one go first, and only what differs
    /// from the draw before is set. Returns draw calls.
    int draw(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::vector<const GameList*>& lists, const TextureCache& tex,
             ID3D11DepthStencilState* dss, ID3D11DepthStencilState* dssNoWrite, size_t& tris);
    /// Every placement by itself, with constants of its own and everything set again: a test's measure for the above.
    void set_plain(bool on) { plain_ = on; }

    /// Compiles the light pre-pass (kNormalGBuffer, kLightAccum). False on failure.
    bool create_prepass(ID3D11Device* dev);
    /// (Re)creates the pre-pass targets at @p w x @p h; false on failure
    /// (the pass then binds the grey stand-in).
    bool resize_prepass(ID3D11Device* dev, int w, int h);
    using PrepassInst = GamePrepassInst;
    /// The light pre-pass over the opaque submeshes of @p insts using @p dsv
    /// (cleared here): fills the light buffer the draws then bind at their
    /// global-1 slots. @p vals carries the SH rig. Leaves the context's
    /// targets unbound.
    void light_prepass(ID3D11DeviceContext* ctx, const std::vector<PrepassInst>& insts,
                       ID3D11DepthStencilView* dsv, ID3D11DepthStencilState* dss, ID3D11RasterizerState* rs,
                       const TextureCache& tex, const GameVals& vals, int w, int h);
    /// The same with GameList::normals() already made.
    void light_prepass(ID3D11DeviceContext* ctx, const std::vector<const GameList*>& lists,
                       ID3D11DepthStencilView* dsv, ID3D11DepthStencilState* dss, ID3D11RasterizerState* rs,
                       const TextureCache& tex, const GameVals& vals, int w, int h);
    /// The next draws read @p from's light buffer, as it is in this frame.
    void share_light(const WorldGamePass& from) { lightSrv_ = from.lightSrv_, lightValid_ = from.lightValid_; }
    /// The parts of plants the last light_prepass bent in the wind (GameFrame's Wind and WindGust).
    int plants_moved() const { return plantsMoved_; }
    /// The first half of light_prepass as the game does it: each material's own normal pass, with its normal map, its
    /// holes and its gloss in the alpha (of 128). A surface that reads the light buffer without such a pass, or whose
    /// textures are still coming, gets its vertex normals and a stand-in gloss; one that does neither is left out.
    /// Fills light_normals() and @p dsv; the caller then fills light_target_to_fill() and calls light_filled().
    /// @p own and @p standIns: GameList::normals() of each kind, made after settle_normals().
    /// @p onto, for all of them: another pass's normal_target(), drawn over as it and @p dsv are.
    void own_normals(ID3D11DeviceContext* ctx, const std::vector<const GameList*>& own, const std::vector<const GameList*>& standIns,
                     ID3D11DepthStencilView* dsv, ID3D11DepthStencilState* dss, ID3D11DepthStencilState* dssNoWrite,
                     ID3D11RasterizerState* rs, const TextureCache& tex, int w, int h, ID3D11RenderTargetView* onto = nullptr);
    void own_normals(ID3D11DeviceContext* ctx, const std::vector<PrepassInst>& insts, ID3D11DepthStencilView* dsv,
                     ID3D11DepthStencilState* dss, ID3D11DepthStencilState* dssNoWrite, ID3D11RasterizerState* rs,
                     const TextureCache& tex, int w, int h, ID3D11RenderTargetView* onto = nullptr);
    /// Whose own normal passes @p insts can be drawn with now: those whose textures are there.
    void settle_normals(const std::vector<PrepassInst>& insts, const TextureCache& tex);
    /// The same with light_prepass's own normals, for a caller that lights them itself.
    void plain_normals(ID3D11DeviceContext* ctx, const std::vector<PrepassInst>& insts, ID3D11DepthStencilView* dsv,
                       ID3D11DepthStencilState* dss, ID3D11RasterizerState* rs, const TextureCache& tex, int w, int h,
                       ID3D11RenderTargetView* onto = nullptr);
    void plain_normals(ID3D11DeviceContext* ctx, const std::vector<const GameList*>& lists, ID3D11DepthStencilView* dsv,
                       ID3D11DepthStencilState* dss, ID3D11RasterizerState* rs, const TextureCache& tex, int w, int h,
                       ID3D11RenderTargetView* onto = nullptr);
    ID3D11RenderTargetView* normal_target() const { return nrmRtv_.Get(); }
    /// The next draws read @p lent as their light buffer; null: this pass's own again.
    void lend_light(ID3D11ShaderResourceView* lent) { lent_ = lent; }
    ID3D11ShaderResourceView* light() const { return lightValid_ ? lightSrv_.Get() : nullptr; }
    ID3D11RenderTargetView* light_target_to_fill() const { return lightRtv_.Get(); }
    void light_filled() { lightValid_ = lightRtv_ != nullptr; }
    /// What own_normals drew last: draw calls with the materials' own passes, and with the stand-in.
    int own_normal_draws() const { return ownNormalDraws_; }
    int stand_in_normal_draws() const { return standInNormalDraws_; }
    /// Forgets the frame's light buffer (the next draws bind the stand-in).
    void clear_light() { lightValid_ = false; }
    /// The picture behind the next draws, for a sampler whose `global` is 6 (null: a grey stand-in).
    /// @p depth: how far it is, for one whose `global` is 5 (null: nothing there).
    void set_scene(ID3D11ShaderResourceView* scene, ID3D11ShaderResourceView* depth = nullptr) { engine_[0] = depth, engine_[1] = scene; }
    /// The light buffer light_prepass just filled and the normals it read (null without one), for more lights on top.
    ID3D11RenderTargetView* light_target() const { return lightValid_ ? lightRtv_.Get() : nullptr; }
    ID3D11ShaderResourceView* light_normals() const { return nrmSrv_.Get(); }
    static float light_encode();   ///< what light_prepass multiplied the light by
    /// Draws the opaque submeshes of Ready model @p m at LOD @p lod for every
    /// world in @p worlds: each material is bound once and draws many copies a
    /// call (GameMatWorld::vsMany); a material that cannot draws one by one, and
    /// only the cbuffers that read per-instance values are rewritten. Returns draw calls.
    /// @p tints: per world its plant's colour (FoliageGrid::tint), null = none has one.
    /// @p poses: per world the pose it is drawn in (draw_animated's), null = as made; null = none has one.
    /// Only for a model with poses_in_groups().
    int draw_opaque_group(ID3D11Device* dev, ID3D11DeviceContext* ctx, uint32_t m, const std::vector<const Mat4*>& worlds,
                          const TextureCache& tex, ID3D11DepthStencilState* dss, size_t& tris, int lod = 0,
                          const std::vector<uint32_t>* tints = nullptr,
                          const std::vector<const std::vector<float>*>* poses = nullptr);
    /// Whether posed placements of Ready model @p m can go into draw_opaque_group: each opaque submesh at LOD
    /// @p lod hangs on one bone, so its pose is part of its matrix.
    bool poses_in_groups(uint32_t m, int lod) const;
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
    /// Ready model @p m, for a pass that draws its shape alone; null when it is not.
    const GameModelWorld* ready(uint32_t m) const {
        return m < models_.size() && models_[m].state == GameModelWorld::State::Ready ? &models_[m] : nullptr;
    }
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
    /// Whether any of it may be inside @p planes; false for certain only.
    bool water_in_view(const float planes[6][4]) const { return any_box_in_view(waterBoxes_, planes); }
    /// Bytes of the water mesh's buffers (0 before build_water).
    size_t water_bytes() const { return waterBytes_; }

    int models_built() const { return built_; }
    int models_failed() const { return failed_; }
    int programs() const { return static_cast<int>(vs_.size() + ps_.size()); }
    int light_stand_ins() const { return lightStandIns_; }
    /// Bytes of the built models' vertex and index buffers (cumulative since reset()).
    size_t gpu_bytes() const { return gpuBytes_; }

private:
    friend class GameList;
    bool build_mat(ID3D11Device* dev, const GameMaterial& c, const ModelPreview& game, const GameVals& vals,
                   GameMatWorld& g);
    /// shader_constants_read, kept by the program's hash.
    size_t constants_read(uint64_t program, const std::vector<uint8_t>& dxbc);
    /// @p base at @p p (@p base.size() bytes) with the frame's values and those of the instance @p inst.
    static void fill_cb(uint8_t* p, const GameFrame& f, const float inst[3][16], const std::vector<uint8_t>& base,
                        const std::vector<GameMatWorld::Dyn>& dyn, const std::vector<GameUvScroll>& scroll, int colourOff = -1,
                        uint32_t tint = 0);
    /// What is in each texture slot of @p g now.
    void textures_of(const GameMatWorld& g, const TextureCache& tex, ID3D11ShaderResourceView* out[16]) const;
    ID3D11ShaderResourceView* const* views_of(const GameMatWorld& g, const TextureCache& tex) const;
    void set_samplers(ID3D11DeviceContext* ctx, const GameMatWorld& g);
    /// The view of @p s 's own cubemap (GameSamplerCPU::cube), made once per file; null when it failed.
    ID3D11ShaderResourceView* own_cube(ID3D11Device* dev, const GameSamplerCPU& s);
    /// Whether submesh @p s of @p gm draws with its material's own normal pass; @p posed: in a pose.
    static bool has_normals(const GameModelWorld& gm, const GameModelWorld::Sub& s, bool posed);
    /// Drops the normal passes whose textures failed. False while one is still coming.
    static bool settle_normals(GameModelWorld& gm, const TextureCache& tex);
    void begin_normals(ID3D11DeviceContext* ctx, ID3D11DepthStencilView* dsv, ID3D11RasterizerState* rs, int w, int h, ID3D11RenderTargetView* onto = nullptr);
    void accumulate(ID3D11DeviceContext* ctx, const GameVals& vals);
    /// @p m's submeshes at LOD @p lod, clamped to its LODs (null when it has none).
    const std::vector<GameModelWorld::Sub>* subs_at(uint32_t m, int lod) const;
    /// The normals_ of @p lists with the pixel shader @p ps. Returns draw calls.
    int draw_normals(ID3D11DeviceContext* ctx, const std::vector<const GameList*>& lists, ID3D11DepthStencilState* dss, ID3D11PixelShader* ps,
                     const TextureCache& tex);
    /// Ready once every cached texture of @p g's materials settled (state()'s rule).
    GameModelWorld::State settle(GameModelWorld& g, const TextureCache& tex);

    std::vector<GameModelWorld> models_;
    std::unordered_map<uint64_t, Microsoft::WRL::ComPtr<ID3D11VertexShader>> vs_;
    /// The shaders and layouts of GameMatWorld::vsMany, by the game shader's hash and the cbuffer's size;
    /// a null one could not be made.
    std::unordered_map<uint64_t, std::pair<Microsoft::WRL::ComPtr<ID3D11VertexShader>, Microsoft::WRL::ComPtr<ID3D11InputLayout>>> many_;
    std::unordered_map<uint64_t, Microsoft::WRL::ComPtr<ID3D11PixelShader>> ps_;
    std::unordered_map<uint64_t, Microsoft::WRL::ComPtr<ID3D11InputLayout>> il_;
    std::unordered_map<uint64_t, Microsoft::WRL::ComPtr<ID3D11BlendState>> blend_;
    std::unordered_map<uint64_t, size_t> constantsRead_;
    FrameConsts consts_;
    uint32_t lightWrites_ = 0;
    GameList own_;          ///< for one placement at a time
    GameList standIns_;     ///< for own_normals() without lists
    bool plain_ = false;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> grey_, envCube_, white_, clear_, farDepth_;
    std::unordered_map<uint32_t, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>> cubes_;   ///< materials' own cubemaps, by file
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_, clamp_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> wrap_[16];   ///< by GameSamplerCPU::wrap
    uint64_t wrapBound_ = 0;   ///< the wrapSlots of the samplers bound now (bind_common: 0)
    // The water slot.
    GameModelWorld water_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> waterIl_;
    /// Byte offsets of the client-filled water uniforms in the water material's
    /// cbuffers (-1: the shader has none): wtrprmv, wtrprmd, wtrprme (VS);
    /// wtrprmp, wtrclrs, wtrclrd, wtrclrp, BlurryWater (PS).
    int waterVsOff_[3] = {-1, -1, -1}, waterPsOff_[5] = {-1, -1, -1, -1, -1};
    ID3D11ShaderResourceView* engine_[3] = {};   ///< draw_water's targets while it draws; [1] also set_scene
    size_t waterBytes_ = 0;
    std::vector<std::array<float, 6>> waterBoxes_;   ///< game_water_boxes
    // Light pre-pass.
    Microsoft::WRL::ComPtr<ID3D11VertexShader> lightVs_, nrmVs_, nrmSkinVs_, nrmInstVs_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> nrmIl_, nrmInstIl_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> nrmPlantVs_;   ///< plant_normals_source; null: plants' normals stay put
    Microsoft::WRL::ComPtr<ID3D11InputLayout> nrmPlantIl_;
    int plantsMoved_ = 0;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> nrmSkinIl_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> nrmPs_, nrmGlossPs_, lightPs_;
    bool keepNormals_ = false;
    int ownNormalDraws_ = 0, standInNormalDraws_ = 0;
    Microsoft::WRL::ComPtr<ID3D11Buffer> nrmCb_[2], lightCb_;   ///< nrmCb_: PSNrm's, without and with the cutout
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> nrmRtv_, lightRtv_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> nrmSrv_, lightSrv_;
    bool lightValid_ = false;
    ID3D11ShaderResourceView* lent_ = nullptr;   ///< lend_light
    GameFrame frame_;
    bool scrolls_ = false;   ///< some built material has a UV scroll plan (scrolls())
    int clip_ = kNoClip;
    float clipSeconds_ = 0;
    int built_ = 0, failed_ = 0, lightStandIns_ = 0;
    int terrainBuilt_ = 0, terrainFailed_ = 0;
    int skinFailed_ = 0, skinUnskinned_ = 0;
    size_t terrainBase_ = 0;
    size_t gpuBytes_ = 0;
};

} // namespace castlemist::render
