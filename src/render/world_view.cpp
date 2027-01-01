/// @file
/// @brief WorldView: own D3D11 device, map camera, terrain chunks, streamed
///        instanced props, collision and water layers.
///
/// Shares nothing with the main renderer's globals (detail/state.h): every
/// device object lives in WorldView::Impl. The instanced draw (props,
/// collision, water) lives in world_draw.cpp.

#include "castlemist/exportgltf/world_lods.h"
#include "castlemist/render/world_view.h"

#include "castlemist/extract/map_types.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/core/env.h"
#include "castlemist/world/anim.h"
#include "castlemist/world/homestead.h"
#include "castlemist/world/map_wind.h"
#include "castlemist/world/terrain.h"
#include "castlemist/world/terrain_mesh.h"
#include "castlemist/world/zone_scatter.h"
#include "castlemist/render/world_sky.h"

#include "detail/light_calib.h"
#include "detail/mesh_bake.h"
#include "detail/shader_compile.h"
#include "detail/shaders.h"
#include "world_actors.h"
#include "world_bodies.h"
#include "world_steps.h"
#include "world_billboards.h"
#include "world_camera.h"
#include "world_decals_draw.h"
#include "world_draw.h"
#include "world_curtain.h"
#include "world_fade.h"
#include "world_fx.h"
#include "world_mirror.h"
#include "world_portal_lights.h"
#include "world_volume_lights.h"
#include "world_layers.h"
#include "world_lights.h"
#include "world_sky_draw.h"
#include "world_lamp_shadows.h"
#include "world_live_shadows.h"
#include "world_shadows.h"
#include "world_weather.h"
#include "frame_workers.h"
#include "world_game.h"
#include "world_change_look.h"
#include "world_ground_look.h"
#include "world_ingame.h"
#include "world_materials.h"
#include "world_night.h"
#include "world_filter.h"
#include "world_game_light.h"
#include "world_gpu_clock.h"
#include "world_last_steps.h"
#include "world_place.h"
#include "world_rivers.h"
#include "world_under_water.h"
#include "world_props.h"
#include "world_times.h"
#include "world_view_shaders.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

/// The shaders made out of the others' texts.
struct DerivedShaders {
    std::string foliage = world_shaders::foliage_source(false), foliageMat = world_shaders::foliage_source(true),
                skinned = world_shaders::prop_skinned_source(),
                propLayers = layered_source(world_shaders::kPropMat), skinnedLayers = layered_source(skinned),
                foliageLayers = layered_source(foliageMat),
                plant = plant_source(world_shaders::kPropMat), plantLayers = plant_source(propLayers),
                foliagePlant = plant_source(foliageMat), foliagePlantLayers = plant_source(foliageLayers),
                pick = world_shaders::pick_source(world_shaders::kPropMat, nullptr),
                pickAo = world_shaders::pick_source(world_shaders::kInstanced, "PSMain"),
                pickSkinned = world_shaders::pick_source(skinned, nullptr),
                pickSkinnedAo = world_shaders::pick_source(skinned, "PSAo");
};
const DerivedShaders& derived_shaders() {
    static const DerivedShaders d;
    return d;
}

/// Every shader WorldView::create needs: compiled one after another they take about two seconds. One
/// missing here is only compiled later, by the one that asks for it.
std::vector<ShaderText> world_shader_texts() {
    const DerivedShaders& d = derived_shaders();
    std::vector<ShaderText> out;
    for (const std::string& s : {std::string(world_shaders::kTerrain), std::string(world_shaders::kTerrainMat),
                                 std::string(world_shaders::kInstanced), std::string(world_shaders::kWater),
                                 std::string(world_shaders::kPropMat), std::string(world_shaders::kSky), d.foliage,
                                 d.foliageMat, d.skinned, d.propLayers, d.skinnedLayers, d.foliageLayers}) {
        out.push_back({s, "VSMain", "vs_5_0"});
        out.push_back({s, "PSMain", "ps_5_0"});
    }
    for (const std::string* s : {&d.plant, &d.plantLayers, &d.foliagePlant, &d.foliagePlantLayers})
        out.push_back({*s, "VSMain", "vs_5_0"});
    out.push_back({world_shaders::kSky, "PSPlace", "ps_5_0"});
    out.push_back({world_shaders::kWaterResolve, "VSMain", "vs_5_0"});
    out.push_back({world_shaders::kWaterResolve, "PSZeroAlpha", "ps_5_0"});
    out.push_back({world_shaders::kWaterResolve, "PSLinearDepth", "ps_5_0"});
    out.push_back({d.skinned, "PSAo", "ps_5_0"});
    out.push_back({d.pick, "PSPick", "ps_5_0"});
    out.push_back({d.pickAo, "PSPickAo", "ps_5_0"});
    out.push_back({d.pickSkinned, "PSPick", "ps_5_0"});
    out.push_back({d.pickSkinnedAo, "PSPickAo", "ps_5_0"});
    out.push_back({shaders::kNormalGBuffer, "VSNrm", "vs_5_0"});
    out.push_back({shaders::kNormalGBuffer, "PSNrm", "ps_5_0"});
    out.push_back({world_shaders::kNormalGBufferInst, "VSNrmInst", "vs_5_0"});
    out.push_back({plant_normals_source(), "VSNrmInst", "vs_5_0"});
    out.push_back({world_shaders::kNormalGBufferSkin, "VSNrmSkin", "vs_5_0"});
    out.push_back({shaders::kLightAccum, "VSFS", "vs_5_0"});
    out.push_back({shaders::kLightAccum, "PSLight", "ps_5_0"});
    for (ShaderText& t : WorldDecals::shader_texts()) out.push_back(std::move(t));
    for (ShaderText& t : WorldFilter::shader_texts()) out.push_back(std::move(t));
    for (ShaderText& t : WorldRivers::shader_texts()) out.push_back(std::move(t));
    out.push_back({world_shaders::kNormalStandIn, "PSNrmGloss", "ps_5_0"});
    for (ShaderText& t : WorldGameLight::shader_texts()) out.push_back(std::move(t));
    for (ShaderText& t : WorldLastSteps::shader_texts()) out.push_back(std::move(t));
    for (ShaderText& t : ShadowCasterPass::shader_texts()) out.push_back(std::move(t));
    for (ShaderText& t : WorldActors::shader_texts()) out.push_back(std::move(t));
    return out;
}

/// render()'s per-frame budget for building game materials (Shader): the
/// Map window's UI thread must not stall on it.
constexpr double kShaderBuildBudgetMs = 4.0;
/// castlemist's choice, UNPROVEN: the engine's per-model colour. The foliage
/// shaders (65 of Queensdale's game materials) pass ModelColor from the VS and
/// compute albedo * ModelColor * 2 (`add r0.xyz, r0, r0` after the multiply),
/// the "x vertex colour x 2" convention whose neutral is 0.5
/// (docs/research/gw2-material-channels.md: lerp(0.5, vc, tinter.A) * 2). The
/// alpha has the same neutral: AMAT 75863 and the bark 57715 multiply a layer by
/// ModelColor.w * 2, so an alpha of 1 drew it twice as bright. Left
/// at zero every foliage leaf draws black.
constexpr float kGameModelColor = 0.5f;

/// In-game: up to this many pixels from its middle a thing gets plain normals in the light buffer; its normal map would not show.
constexpr float kTinyPixels = 12.0f;
/// Terrain albedo (the fly view's LAYER_TERRAIN tint).
constexpr float kTerrainTint[3] = {0.52f, 0.56f, 0.46f};
/// Prop albedo (the fly view's LAYER_PROP tint).
constexpr float kPropTint[3] = {0.78f, 0.76f, 0.72f};
/// set_highlight: the chosen model, and the one placement the camera went to.
constexpr float kPickTint[3] = {0.10f, 0.72f, 0.20f};
constexpr float kPickOneTint[3] = {0.30f, 1.0f, 0.35f};
constexpr float kCollisionTint[3] = {0.90f, 0.42f, 0.36f};
constexpr const float (&kWaterTint)[3] = castlemist::world::kFlatWaterTint;
constexpr float kWaterAlpha = castlemist::world::kFlatWaterAlpha;
/// Clear colour == fog colour (the fly view's).
constexpr float kClear[4] = {0.10f, 0.11f, 0.13f, 1.0f};
/// Terrain chunks are in map space already: their game draws use this world.
const Mat4 kIdentityWorld = identity();

/// Constant buffer for world_shaders::kTerrain (register b0). The AO-look
/// shaders (kTerrain, kInstanced) declare it up to `albedo`; the textured ones
/// (kTerrainMat, kPropMat) also read the calibrated light (ruling P6).
struct WorldCB {
    Mat4 viewProj;
    float sunDir[3];    float exposure;
    float sunCol[3];    float aoStrength;
    float skyCol[3];    float fogStart;
    float groundCol[3]; float fogEnd;
    float fogCol[3];    float _pad0;
    float camPos[3];    float _pad1;
    float albedo[3];    float _pad2;
    /// Textured shaders only: detail/light_calib.h's sun and ambient DC (the
    /// game_material.cpp calibration). The AO look keeps sunCol / skyCol.
    float matSunCol[3]; float _pad3;
    float matSkyCol[3]; float _pad4;
};
static_assert(sizeof(WorldCB) % 16 == 0, "constant buffers are 16-byte multiples");
static_assert(kWorldLightsSlot != kLayerCBSlot, "a layered material's shader reads both");

/// One terrain vertex: MapVtx plus the sample's chunk coordinate (s, t) as
/// UNORM16, s = i/(n-1) from the west, t = j/(n-1) from the north. Both
/// terrain pipelines read it; kTerrain ignores (s, t).
struct TerrainVtx {
    float px, py, pz;
    uint8_t nx, ny, nz, ao;
    uint16_t s, t;
};
static_assert(sizeof(TerrainVtx) == 20, "TerrainVtx must stay 20 bytes -- the input layouts hardcode the stride");

/// Constant buffer for world_shaders::kTerrainMat's ChunkCB (register b1).
struct ChunkCB {
    float pickerOffset[2]; float pickerScale; float groundRepeats;
    float present[4];
    float normalMaps; float specPower; float albedoOnly; float groundRepeats0;
    float groundMove0[2]; float pad[2];
};
static_assert(sizeof(ChunkCB) % 16 == 0, "constant buffers are 16-byte multiples");

/// Constant buffer for world_shaders::kWater's WaterCB (register b1).
struct WaterCB {
    float heightOrigin[2]; float heightStep[2];
    float heightSize[2];   float softEdge; float depthAtt;
    float shallow[4];      ///< rgb, w = srgb decode
    float deep[4];         ///< rgb, w = surfaceFresnel
    float bumpM0[4], bumpM1[4];
    float bumpOff[4];
    float bumpAmount; float specPower; float hasBump; float hasHeight;
};
static_assert(sizeof(WaterCB) % 16 == 0, "constant buffers are 16-byte multiples");

/// The map-wide terrain height grid kWater samples (spec WaterPass): R32F
/// over the terrain sample grid, (chunksX (S-1) + 1) x (chunksY (S-1) + 1)
/// with S the first chunk's samples, every k-th sample so neither side passes
/// 4096. Texel (0, 0) is the grid's west/north corner; a texel no chunk
/// writes (a missing chunk, another sample count, a non-finite height) is
/// @p planeZ. False when the terrain has no usable chunk.
struct HeightGrid {
    std::vector<float> z;
    int w = 0, h = 0;
    float origin[2] = {0, 0};   ///< map x of column 0, map y of row 0 (the north edge)
    float step[2] = {0, 0};     ///< map units per texel: x east, y south
};
bool build_height_grid(const castlemist::world::Terrain& t, float planeZ, HeightGrid& g) {
    constexpr int kMaxSide = 4096;
    if (!t.present || t.chunksX <= 0 || t.chunksY <= 0) return false;
    const castlemist::world::TerrainChunk* ref = nullptr;
    for (const auto& c : t.chunks)
        if (c.samples >= 2 && c.heights.size() == static_cast<size_t>(c.samples) * c.samples &&
            c.rect[2] > c.rect[0] && c.rect[3] > c.rect[1]) { ref = &c; break; }
    if (!ref) return false;
    const int S = ref->samples;
    const long long W = static_cast<long long>(t.chunksX) * (S - 1) + 1;
    const long long H = static_cast<long long>(t.chunksY) * (S - 1) + 1;
    // k = ceil((side - 1) / (kMaxSide - 1)), so (side - 1) / k + 1 <= kMaxSide.
    const long long k = std::max<long long>(
        {1, (W - 1 + kMaxSide - 2) / (kMaxSide - 1), (H - 1 + kMaxSide - 2) / (kMaxSide - 1)});
    g.w = static_cast<int>((W - 1) / k + 1);
    g.h = static_cast<int>((H - 1) / k + 1);
    const float cw = ref->rect[2] - ref->rect[0], ch = ref->rect[3] - ref->rect[1];
    g.origin[0] = ref->rect[0] - static_cast<float>(ref->cx) * cw;
    g.origin[1] = ref->rect[3] + static_cast<float>(ref->cy) * ch;
    g.step[0] = cw / static_cast<float>(S - 1) * static_cast<float>(k);
    g.step[1] = ch / static_cast<float>(S - 1) * static_cast<float>(k);
    g.z.assign(static_cast<size_t>(g.w) * g.h, planeZ);
    for (const auto& c : t.chunks) {
        if (c.samples != S || c.heights.size() != static_cast<size_t>(S) * S) continue;
        if (c.cx < 0 || c.cy < 0 || c.cx >= t.chunksX || c.cy >= t.chunksY) continue;
        for (int j = 0; j < S; ++j) {
            const long long gy = static_cast<long long>(c.cy) * (S - 1) + j;
            if (gy % k) continue;
            for (int i = 0; i < S; ++i) {
                const long long gx = static_cast<long long>(c.cx) * (S - 1) + i;
                if (gx % k) continue;
                const float z = c.heights[static_cast<size_t>(j) * S + i];
                if (std::isfinite(z)) g.z[static_cast<size_t>(gy / k) * g.w + static_cast<size_t>(gx / k)] = z;
            }
        }
    }
    return true;
}

/// One uploaded terrain chunk.
struct ChunkGPU {
    ComPtr<ID3D11Buffer> vb;
    /// A chunk with hole tiles: its own index buffer without them (terrain_grid_indices, the decision
    /// CollisionIndex and the exports use; null with ibCount 0 when every tile is one). ownIb false: the
    /// shared full grid of its sample count.
    ComPtr<ID3D11Buffer> ib;
    UINT ibCount = 0;
    bool ownIb = false;
    int samples = 0;
    float center[3] = {0, 0, 0};
    float radius = 0;
    size_t src = 0;                    ///< index into the scene's terrain.chunks
    float rect[4] = {0, 0, 0, 0};      ///< x0, y0, x1, y1 (capture_chunk_albedo)
    // Material (note §1.2); see Impl::chunk_textured.
    bool resolved = false;
    float pickerOffset[2] = {0, 0};
    float pickerScale = 0;
    /// Ground repeats per chunk of UV set 1 and UV set 2 (the chunk's stored tiling, else the
    /// groundRepeatsPerChunk setting), and of colour slot 0, which a few shaders draw with set 2.
    float groundRepeats[2] = {castlemist::world::kGroundRepeatsPerChunk, castlemist::world::kGroundRepeatsPerChunk};
    float groundRepeats0 = castlemist::world::kGroundRepeatsPerChunk;
    /// The chunk's `uvData` movement of UV set 2, texture lengths a second; `moves` when slot 0 uses it.
    float flow[2] = {0, 0};
    bool moves = false;
    uint32_t color[4] = {0, 0, 0, 0}, normal[4] = {0, 0, 0, 0};
    uint32_t picker = 0, picker2 = 0;
    /// 1x1 UNORM pages from pickerSolid / picker2Solid (R, G, B, A;
    /// note §1.6), made when that page has no fileId.
    ComPtr<ID3D11ShaderResourceView> solid, solid2;
    // In-game (game_terrain_vertices): the lo-res AMAT and the texIndexArray
    // fileIds and roles by position. The samples come back from `vb` when the
    // chunk is built for the game shaders (no CPU copy in the other modes).
    uint32_t amat = 0;
    std::vector<uint32_t> posFileIds;
    std::vector<castlemist::world::TerrainTexRole> posRoles;
};

/// The shared index buffer for one sample count.
struct GridIB {
    ComPtr<ID3D11Buffer> ib;
    UINT count = 0;
};

/// Two triangles per sample quad, row-major sample order (index j*n + i): terrain_grid_indices of a chunk
/// without holes. Split along b-c (NE-SW): the client's ground query (zone_scatter.cpp Ground::height, derived
/// from 4535 / 4535 collider z; the renderer's own index buffer is UNPROVEN), the diagonal CollisionIndex walks
/// and the world export writes (world_cell.cpp push_quad; final review I2).
std::vector<uint32_t> grid_indices(int n) {
    return castlemist::world::terrain_grid_indices(castlemist::world::TerrainChunk{}, n);
}

} // namespace

struct WorldView::Impl {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain> swap;
    ComPtr<ID3D11Texture2D> off;     ///< create_offscreen: the target, for no swap chain
    WorldActors actors;              ///< a cinematic's, and the bodies
    WorldBodies bodies;              ///< add_body
    WorldSteps footsteps;            ///< show_steps
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11DepthStencilView> dsv;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11InputLayout> il;
    ComPtr<ID3D11Buffer> cb;
    ComPtr<ID3D11RasterizerState> rs;
    ComPtr<ID3D11DepthStencilState> dss;
    // Textured terrain (kTerrainMat).
    ComPtr<ID3D11VertexShader> vsMat;
    ComPtr<ID3D11PixelShader> psMat;
    ComPtr<ID3D11InputLayout> ilMat;
    ComPtr<ID3D11Buffer> cbChunk;
    ComPtr<ID3D11SamplerState> sWrap, sClamp;
    ComPtr<ID3D11ShaderResourceView> flatNormal;   ///< 1x1 (128,128,255,0): a missing normal slot
    // Instanced pipeline (props, collision, water).
    ComPtr<ID3D11VertexShader> vsInst;
    ComPtr<ID3D11PixelShader> psInst;
    ComPtr<ID3D11InputLayout> ilInst;
    ComPtr<ID3D11BlendState> bsAlpha;
    ComPtr<ID3D11DepthStencilState> dssNoWrite;   ///< water: depth-tested, not written
    // Water from its env preset (kWater).
    ComPtr<ID3D11VertexShader> vsWater;
    ComPtr<ID3D11PixelShader> psWater;
    ComPtr<ID3D11InputLayout> ilWater;
    ComPtr<ID3D11Buffer> cbWater;
    // Prop material pass (kPropMat).
    ComPtr<ID3D11VertexShader> vsProp;
    ComPtr<ID3D11PixelShader> psProp;
    ComPtr<ID3D11InputLayout> ilProp;
    /// Pass 2's blend state per WorldAlpha (null for Opaque, Clip, Unmapped);
    /// [Blend] is bsAlpha.
    ComPtr<ID3D11BlendState> bsProp[static_cast<int>(WorldAlpha::Count)];
    // Skinned props (kPropSkinned): PSMain textured, PSAo the AO look.
    ComPtr<ID3D11VertexShader> vsSkin;
    ComPtr<ID3D11PixelShader> psSkin, psSkinAo;
    // The chosen prop model's green (set_highlight): the static and skinned passes' own
    // vertex shaders, these pixel shaders, and a raster state nudged toward the camera so
    // it wins over the same surface drawn before.
    ComPtr<ID3D11PixelShader> psPick, psPickAo, psPickSkin, psPickSkinAo;
    ComPtr<ID3D11RasterizerState> rsPick;
    ComPtr<ID3D11InputLayout> ilSkin;
    ComPtr<ID3D11Buffer> cbSkin;                  ///< SkinCB (world_draw.cpp), per skinned bucket
    ComPtr<ID3D11Buffer> palette;                 ///< StructuredBuffer<float4x4>, every pose of the frame
    ComPtr<ID3D11ShaderResourceView> paletteSrv;
    UINT paletteCap = 0;                          ///< bones
    // Foliage (spec D6): kFoliageHead + kInstanced's PS (AO look) / kPropMat's PS (textured).
    ComPtr<ID3D11VertexShader> vsFol, vsFolMat;
    ComPtr<ID3D11PixelShader> psFol, psFolMat;
    ComPtr<ID3D11InputLayout> ilFol, ilFolMat;
    // The three textured prop pipelines with the materials' colour layers (world_layers.h).
    ComPtr<ID3D11VertexShader> vsPropLayers, vsSkinLayers, vsFolLayers;
    ComPtr<ID3D11PixelShader> psPropLayers, psSkinLayers, psFolLayers;
    ComPtr<ID3D11InputLayout> ilPropLayers, ilSkinLayers, ilFolLayers;
    // Their vertex shaders for plants in the wind (world_plants.h): props, foliage, each without and with layers.
    ComPtr<ID3D11VertexShader> vsPlant[4];
    ComPtr<ID3D11InputLayout> ilPlant[4];
    int w = 1, h = 1;
    WorldTimes times;                             ///< what each part of a frame costs, for bench()
    int partTables = 0;                           ///< bench_parts() has written: the whole picture, then without plants

    std::vector<ChunkGPU> chunks;
    std::map<int, GridIB> ibs;   ///< by sample count

    // Props: one MeshGPU per WorldScene::models entry, filled by add_models, then
    // one per distinct texture swap set of the placements (PropSwapSlots).
    PropSwapSlots swaps;
    std::vector<MeshGPU> models;
    std::vector<uint8_t> modelTried;                             ///< add_models already took it
    std::vector<std::shared_ptr<const ModelPreview>> previews;   ///< kept for picking
    std::vector<InstCPU> props;
    std::vector<std::vector<uint32_t>> instOf;                   ///< model -> indices into props
    int pickModel = -1, pickProp = -1;                           ///< set_highlight; -1: none
    std::vector<InstCPU> pickRest, pickOne;                      ///< this frame's highlighted instances
    InstancedBatch pickBatch, pickSkinBatch;
    // Collision: set_world keeps the CPU copy; ensure_collision() uploads
    // every mesh once, on first show (ruling R8), and releases the copy.
    castlemist::world::Collision colSrc;
    bool colPending = false;
    std::vector<MeshGPU> colMeshes;
    std::vector<InstCPU> colInsts;
    std::vector<uint8_t> colOpen;   ///< set_open_collision, by scene instance
    std::vector<uint8_t> colWall;   ///< by scene instance: a wall you can not see. Solid, those would hide the map
    GroundLook ground;              ///< the same meshes by kind of ground
    WallLook walls;                 ///< the walls you can not see, a look of their own
    void hide_open_collision() {
        const auto marked = [](const std::vector<uint8_t>& of, uint32_t i) { return i < of.size() && of[i]; };
        for (InstCPU& in : colInsts) in.hide = marked(colOpen, in.source) || marked(colWall, in.source);
    }
    // Water: the plane's quad and the extra surfaces (add_water_surfaces), an identity instance each.
    std::vector<MeshGPU> waterMesh;
    std::vector<InstCPU> waterInst;
    std::vector<uint8_t> waterSoft;     ///< by mesh: it fades out where the ground comes up
    /// Where In-game water may mirror: the plane, and the surfaces the file lets mirror. The nearest one does.
    struct MirrorAt { float z = 0; bool everywhere = false; float lo[2] = {0, 0}, hi[2] = {0, 0}; };
    std::vector<MirrorAt> mirrors;
    WorldRivers rivers;
    /// The plane's env preset (spec WaterPass): set_world copies
    /// environment.water[light.presetIndex] when the plane exists and the
    /// index is in range. waterNoPreset: a plane without one (warnings()).
    bool waterHasPreset = false;
    castlemist::model::Extractor::MapEnvWater waterPreset;
    float waterPlaneZ = 0;              ///< on a map with extra surfaces only: far below everything
    int waterCells = 32;   ///< ground cells per chunk side (water_tile_unit)
    bool waterNoPreset = false;
    int waterPresetIndex = -1;
    ComPtr<ID3D11ShaderResourceView> heightSrv;   ///< build_height_grid's R32F; null without terrain
    HeightGrid heightGrid;                          ///< its placement (z released after upload)
    // In-game water (map-game-look-plan.md §7): the preset's game material
    // drawn over its own mesh, with the frame targets its shader samples.
    GameWaterMesh waterGameMesh;        ///< set_world; released once add_water_game_material built it
    bool waterGameGiven = false;        ///< add_water_game_material ran since set_world
    bool waterGameFailed = false;       ///< its trace or build failed
    float waterFocus[3] = {0, 0, 0};    ///< focus_water's target (set_world): the shore cell's wet centroid
    float waterFocusFrom[2] = {0, 0};   ///< its dry centroid: the camera stands on that side
    bool hasWaterFocus = false;
    std::vector<uint8_t> propNoReflect;   ///< per scene prop: flags bit 12, NO_REFLECTION
    std::vector<uint8_t> propNoShadow;    ///< and bit 11, NO_SHADOWS
    std::vector<uint8_t> reflSkip;        ///< per props entry, this frame's reflection
    InstancedBatch reflBatch;             ///< the reflection's static props
    ComPtr<ID3D11ShaderResourceView> depthSrv;   ///< the depth buffer's R24 view (create_targets)
    // ensure_water_targets: the scene colour copy, the resolved depth, the reflection.
    ComPtr<ID3D11Texture2D> sceneCopy;
    ComPtr<ID3D11ShaderResourceView> sceneCopySrv, linDepthSrv, reflSrv;
    ComPtr<ID3D11RenderTargetView> linDepthRtv, reflRtv;
    ComPtr<ID3D11DepthStencilView> reflDsv;
    int reflW = 0, reflH = 0;
    bool waterTargetsTried = false, waterTargetsOk = false;
    size_t waterTargetBytes = 0;
    ComPtr<ID3D11VertexShader> vsResolve;
    ComPtr<ID3D11PixelShader> psZeroAlpha, psLinDepth;
    ComPtr<ID3D11Buffer> cbResolve;
    ComPtr<ID3D11BlendState> bsAlphaOnly;

    // Foliage: the zone instances (spec D6). set_world takes the grid with
    // its draw data (each instance's matrix and model, by model; built on the
    // worker); add_models fills the grid's spheres; draw() culls through the
    // grid into folBatch.
    std::unique_ptr<FoliageGrid> fol;
    FoliageShow folShow = FoliageShow::Colliders;
    float folScale = 1;                         ///< foliageDistanceScale
    /// The client's fadeRange factor at the graphics quality in force (2):
    /// 1.5 (zone_fade_quality_scale; castlemist applies it with the quality-2
    /// tiling, manifest `zoneFadeQualityScale`). Multiplies folScale.
    float folQuality = castlemist::world::zone_fade_quality_scale(
        castlemist::world::zone_scatter_rule_in_force().graphicsQuality);
    FoliageBatch folBatch;
    std::vector<FoliageVisible> folVis;         ///< this frame's foliage_cull survivors

    InstancedBatch batch;       ///< this frame's instanced draw (props too under Geometry)
    InstancedBatch propBatch;   ///< props under Materials: the material pass (static ones)
    InstancedBatch skinBatch;   ///< props under Materials that play a clip: (model, clip, LOD) buckets
    /// Per model, per clip index: the pose source of each clip an instance
    /// plays (add_models); bones borrow `previews[model]`.
    std::vector<std::vector<PoseRig>> rigs;
    /// By model: the ways its placements play their clips; InstCPU::clip is an index in here.
    std::vector<std::vector<castlemist::world::PropPlay>> plays;
    WorldBillboards billboards;                         ///< the props with bones that turn to the camera
    std::deque<std::vector<float>> gameTurned;          ///< their poses this frame, In-game and Shader (GameItem::pose)
    int clipMisses = 0, skinMisses = 0, clipDecodeFails = 0;   ///< unresolvedClips split: no such clip / no skin stream / clip exists but failed to decode

    WorldFx fx;             ///< the props' particles
    bool lampsAlone = false;   ///< set_lamps
    bool lamps_on() const { return fx.on() || lampsAlone; }
    WorldWeather weather;   ///< the map's rain, snow, mist and dust, with Effects
    WorldFilter filter;     ///< In-game: the map's glow, tint and colour table, over the finished scene
    int filterDraws = 0;    ///< its draw calls in the last frame
    WorldGameLight gameLight;    ///< In-game: the light buffer with corners, lift and shine
    WorldLastSteps lastSteps;    ///< In-game: light adjustment, light rays, smooth edges
    uint32_t stepsDrawn = 0;     ///< PictureStep bits that changed the last frame
    WorldGpuClock stepClock;     ///< what they cost
    uint32_t stepsTimed = 0;     ///< the PictureStep bits it is counting
    bool benching = false;
    bool still = false;          ///< this frame is a picture that is kept: nothing in it hangs on the clock's course
    WorldMarkers markers;   ///< the signs over it all
    WorldMarkers live;      ///< and those that move, over them
    WorldMarkers toolSigns; ///< and what a tool shows
    WorldMarkers pathSigns; ///< and the creatures' paths
    ChangeLook changes;     ///< what is another since a game update,
    WorldMarkers changeSigns;   ///< and its signs
    WorldLights lights;     ///< the map's lights, part of Effects
    WorldVolumeLights volumes;   ///< In-game: boxes of light worked out ahead, part of Effects
    WorldPortalLights panes;     ///< In-game: brighter and darker doorways, part of Effects
    WorldShadows shadows;   ///< the map's baked sun shadow
    WorldLiveShadows liveShadows;  ///< In-game: the sun's live ones near the camera, before it
    WorldLampShadows lampShadows;  ///< In-game: those of the three best spot lamps
    std::vector<FoliageVisible> folCast[ShadowPictures::kMost];   ///< scratch: the plants in each of their pictures
    /// A prop whose shadow falls into them. One in a pose has no world here yet: poses are made by the thread that draws.
    struct CastProp {
        uint32_t i;
        bool to[ShadowPictures::kMost];
        ShadowCaster c;
    };
    std::vector<CastProp> castProps;       ///< scratch
    struct CasterJobs { FrameWorkers::Job ground[ShadowPictures::kMost], props; };
    float shadowInfluence = 0;   ///< the day light's shadow strength (hour_shadow_influence)
    WorldMirror mirror;     ///< what shiny things mirror
    bool mirrorOn = true;
    WorldFade fade;         ///< set_shown: the picture before
    WorldCurtain curtain;   ///< set_curtain
    WorldDecals decals;     ///< the map's projected pictures (world_decals_draw.h)
    TextureCache textures;  ///< fileId -> texture, filled by add_textures
    size_t sharpBudget = 0; ///< bytes for sharpen's full-size textures: an eighth of the card's memory
    WorldShading shading = WorldShading::Materials;
    /// kSky's constants.
    struct SkyCB {
        Mat4 inv;
        float horizon[4];
    };
    struct SkyPlaceCB {
        float sets[4], fog[4], sun[4], sunDir[4], ambient[3][4], band[4];
    };
    // Sky (set_sky): one equirect per baked mode, drawn first under the
    // Materials look (kSky); its horizon colour becomes the fog colour.
    struct SkyGPU {
        int mode = 0;
        ComPtr<ID3D11ShaderResourceView> srv;
        float horizon[3] = {0, 0, 0};         ///< world_sky_horizon, display values (kSky's lower hemisphere)
        float horizonLinear[3] = {0, 0, 0};   ///< the same, decoded to linear (the fog lerps in linear)
        bool bare = false;                    ///< without its cards and clouds: skyDraw draws them over it
        bool placed = false;                  ///< no picture of its own: mixed from `pictures` for the place of the camera
    };
    std::vector<SkyGPU> skies;
    /// On a map with zones: the picture sets a place can show, and the stars (WorldSkyImage::sets).
    struct SkyPicture {
        ComPtr<ID3D11ShaderResourceView> srv;
        float horizon[3] = {0, 0, 0};
    };
    std::array<SkyPicture, 5> pictures;
    size_t skyBytes = 0;    ///< of the pictures and of skies
    WorldSkyDraw skyDraw;   ///< the moving cards and clouds, and the lens flares
    float skyGround = 0;    ///< 95 % of the land is lower than this (up is -Z)
    WorldSkyTime skyTime = WorldSkyTime::Day;
    ComPtr<ID3D11VertexShader> vsSky;
    ComPtr<ID3D11PixelShader> psSky, psSkyPlace;
    ComPtr<ID3D11Buffer> cbSky, cbSkyPlace;
    ComPtr<ID3D11SamplerState> sSky;              ///< linear, U wraps (longitude), V clamps
    ComPtr<ID3D11DepthStencilState> dssOff;       ///< the sky: no depth test or write
    // Shader shading (world_game.h): the game's material shaders for the near props.
    WorldGamePass game;
    GameVals gameVals;                 ///< base + env-rig uniforms, set_world
    std::vector<uint8_t> gameSkip;     ///< per prop: drawn by the game pass this frame
    /// One instance the game pass draws this frame: squared distance, prop
    /// (kGameFoliage for a zone instance, In-game), LOD, model and world;
    /// In-game, an animated placement's pose this frame (gamePoses; null: static).
    struct GameItem {
        float d2 = 0;
        uint32_t i = 0;
        int lod = 0;
        uint32_t m = 0;
        const Mat4* world = nullptr;
        const std::vector<float>* pose = nullptr;
        uint32_t tint = 0;   ///< a zone instance's colour (FoliageGrid::tint)
        int clip = WorldGamePass::kNoClip;   ///< a decoration's: the clip its materials go by (material_clip)
        float clipAt = 0;
        float radius = 0;   ///< of its ball in the world; 0: not known
    };
    /// In-game animated props (map-game-look-plan.md §8): one pose_palette per
    /// (model, play) drawn on game shaders this frame, at the material clock
    /// (the Materials skinned pass's pose_skinned takes the same time, so
    /// both play in step: every instance starts at 0).
    struct GamePose {
        uint64_t frame = 0;           ///< the select_game() it was last made in
        std::vector<float> bones;     ///< empty: the model has no rig for that clip
    };
    std::unordered_map<uint64_t, GamePose> gamePoses;   ///< by model << 32 | play; kept, so a pose finds its room again
    uint64_t gameFrame = 0;                             ///< counts select_game()
    static constexpr uint32_t kGameFoliage = UINT32_MAX;
    std::vector<FoliageVisible> folRest;   ///< In-game: the foliage survivors the game pass does not draw
    int gameProps_ = 0;                    ///< this frame's game-drawn props (gameDraw less the foliage)
    std::vector<GameItem> gameDraw;    ///< drawn by the game pass, nearest first
    /// One in range and frustum, with what choosing it needs, so that a big map's placements are read once.
    struct Candidate {
        float d2;
        uint32_t i;            ///< into props; from their count on, folVis
        uint32_t m = 0;
        int lod = 0, play = -1;
        int clip = WorldGamePass::kNoClip;
        float clipAt = 0;
        float radius = 0;      ///< In-game
        bool turns = false, rests = false;
        const Mat4* world = nullptr;
        bool operator<(const Candidate& o) const { return d2 != o.d2 ? d2 < o.d2 : i < o.i; }
    };
    using Candidates = std::vector<Candidate>;
    Candidates gameCand;                                ///< scratch: nearest first
    std::array<Candidates, 8> gameCandOf;               ///< scratch: of each share of the props
    /// The lists of draws of this frame, made by `workers` while this thread draws what comes before them.
    FrameWorkers workers;
    static constexpr size_t kMaxShares = 6;
    std::array<GameList, kMaxShares> normalLists, standInLists, solidLists;
    GameList groundList, blendedList;
    /// In-game terrain: the traced AMATs (null = failed), the chunks (index
    /// into `chunks`) drawn with the game shaders this frame, and a
    /// transparent black texel for a colour position with no texture.
    std::map<uint32_t, std::shared_ptr<const GameMaterial>> terrAmats;
    int terrAmatsFailed = 0;
    /// In-game fog: GrSetFog's uniforms from the map's own haze by day, at night
    /// and at dusk (the mix); then under water. On a map with zones the hour's is
    /// that of the place where the camera is (surface), as the last always is (dive).
    static constexpr size_t kFogSlots = 4;
    GameFog fog[kFogSlots];
    bool fogHave[kFogSlots] = {};
    std::string fogNote[kFogSlots];
    std::vector<uint32_t> terrGame;
    ComPtr<ID3D11ShaderResourceView> clearTexel;
    bool motion = true;
    bool wind = true;           ///< set_wind
    size_t effectsMost = 0;     ///< set_effects_most
    castlemist::world::WindGusts gusts;
    castlemist::world::WindNow windNow;   ///< this frame's, where the camera is; nothing with the wind off
    PlantCB plantWind;          ///< the same for the plants' shaders
    bool hasWater = false;      ///< a water preset is loaded (set_world)
    double clock = 0;           ///< set_time
    bool groundMoves = false;   ///< a ground chunk flows (uvData)
    int scrollingMaterials = 0;   ///< loaded props' materials whose texture moves
    WorldMaterialSettings mat;

    // Lighting (MapEnvRig layout; defaults are the fly view's).
    float sunDir[3], sunColor[3], fillColor[3];
    float sunIntensity = 1, fillIntensity = 0.3f;   ///< the env rig's; the textured shaders' calibration reads them
    WorldTimeLight hourLight[3];                    ///< by hour_slot, for where the camera is (surface); none by day on a map without zones
    castlemist::model::Extractor::MapEnvWater duskWater, nightWater;
    WorldWaterBody waterBody;                       ///< where the map has water
    castlemist::model::Extractor::MapSky mapEnv;    ///< the map's env blocks as stored: its own and all its zones
    castlemist::model::Extractor::MapSky env;       ///< the ones in use: those, or with their second blocks over them
    bool eventWeather = false;                      ///< the second blocks are on
    bool hasPlaces = false;                         ///< a zone of `env` counts somewhere
    castlemist::model::Extractor::MapEnvLight dayLight;
    WorldTimeLight wetLight;                        ///< under water where the camera is
    std::vector<EnvPart> parts;                     ///< the env blocks that count at the camera, and the hour and
    int partsHour = -1;                             ///< the water the light and haze were last mixed for
    bool partsWet = false;
    SkyPlace skyHere;                               ///< the sky there, for sky mode
    int skyHereMode = -1;                           ///< this one; -1: not worked out yet
    castlemist::model::Extractor::MapEnvWater wetWater;
    bool inWater = false;                           ///< this frame's camera is under water (draw)

    // Map extent for frame_all (map space; lo.z is the highest point, up = -Z).
    bool hasExtent = false;
    float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};

    bool layers[static_cast<int>(WorldLayer::Count)];
    WorldViewStats st;
    WorldCamera lastCam;
    bool hasFrame = false;
    bool lost = false;   ///< Device removed/reset or targets unrecoverable; owner must create() again.
    LARGE_INTEGER freq{};

    // A homestead layout's decorations are props with a layer of their own (world/homestead.h).
    castlemist::world::MapShown shown;                                   ///< set_shown; empty: all of it
    int homesteadProps = 0;                                              ///< how many of `props` are
    // Their states (WorldView::set_prop_state).
    struct Untouched { int clip = -1; uint32_t mesh = 0; uint64_t shows = 0; int look = -1, slide = -1; bool rests = false; };
    struct PartsAt { double at = 0; uint32_t prop = 0, slot = 0; };
    std::map<uint32_t, WorldModelStates> statesOf;                       ///< by model
    std::map<uint32_t, WorldRest> restOf;                                ///< by model, where its rest clip changes something
    std::map<std::pair<uint32_t, uint64_t>, WorldClipLook> clipLooks;    ///< by model and clip: what play_own asks
    bool glows = false, slides = false;                                  ///< some prop's materials go by one; and in the Materials look
    std::map<uint32_t, MeshGPU> wholeOf;                                 ///< by model with states: all its parts
    std::map<uint32_t, std::pair<uint64_t, Untouched>> stateOf;          ///< by index in `props`: its state, and how it was
    std::map<uint32_t, std::vector<uint64_t>> told;                      ///< by model: the clips set_shown can give (set_told_clips)
    std::unordered_map<uint32_t, uint64_t> placedClip;                   ///< by scene prop: the clip the map gave it, where set_shown gave another
    std::vector<PartsAt> partsAt;                                        ///< the parts to change as a play goes on
    std::map<uint32_t, std::shared_ptr<PreparedEffects>> fxOf;           ///< add_effects' models, to place again

    bool on(WorldLayer l) const { return layers[static_cast<int>(l)]; }
    /// Whether any prop is drawn: the map's own, or a layout's decorations.
    bool props_on() const { return on(WorldLayer::Props) || (homesteadProps > 0 && on(WorldLayer::Homestead)); }
    /// Hides what belongs to a layer that is off. Without a layout nothing is hidden: the Props layer
    /// alone decides then.
    void apply_prop_layers() {
        for (InstCPU& in : props)
            in.hide = away(in);
        for (const auto& [m, f] : fxOf) place_effects(m, f);
    }
    bool away(const InstCPU& in) const {
        return !shown.shows(in.source) || (homesteadProps > 0 && !on(in.homestead ? WorldLayer::Homestead : WorldLayer::Props));
    }
    /// Seconds that go on whatever the map's clock does.
    double now() const {
        LARGE_INTEGER t{};
        QueryPerformanceCounter(&t);
        return static_cast<double>(t.QuadPart) / static_cast<double>(freq.QuadPart);
    }
    /// How @p in plays the clip it was told to (InstCPU::animSequence), from map time @p from on; nothing when its model
    /// has no such clip.
    void play_told(InstCPU& in, double from) {
        const uint32_t m = swaps.model_of(in.mesh);
        in.clip = in.look = in.slide = -1;
        in.rests = false;
        in.mesh = swaps.slot_of(in.source, m);
        const auto pi = static_cast<uint32_t>(&in - props.data());
        std::erase_if(partsAt, [&](const PartsAt& p) { return p.prop == pi; });
        if (m >= previews.size() || !previews[m]) return;
        if (in.animSequence == 0) return rest(in, m);
        const ModelPreview& pv = *previews[m];
        castlemist::world::PropPlay play{castlemist::world::resolve_prop_sequence(pv.animClipTokens, in.animSequence, in.playOnce), in.playOnce, from};
        std::erase_if(play.clips, [&](int c) { return c < 0 || static_cast<size_t>(c) >= pv.animClips.size(); });
        if (shown.clip_of(in.source)) {
            // Where the picture stands still there is no way over: it is at the end at once.
            if (!motion || !materials_look()) {
                std::vector<float> durations;
                for (const auto& c : pv.animClips) durations.push_back(c.duration);
                play.from = clock - castlemist::world::prop_play_length(play, durations);
            }
            told_parts(in, m, play);
        }
        if (play.clips.empty()) return;
        play_own(in, m, play);
    }
    /// Placement @p in of model @p m, which nobody gave a clip, plays the model's rest clip as far as that changes
    /// anything. Like every clip it began with the map (docs/research/gw2-engine-gadgets.md section 1).
    void rest(InstCPU& in, uint32_t m) {
        const auto r = restOf.find(m);
        if (in.array || r == restOf.end()) return;
        in.shows = r->second.clip;
        const ModelPreview& pv = *previews[m];
        castlemist::world::PropPlay play{castlemist::world::resolve_prop_sequence(pv.animClipTokens, r->second.clip, in.playOnce), in.playOnce};
        std::erase_if(play.clips, [&](int c) { return static_cast<size_t>(c) >= pv.animClips.size(); });
        if (play.clips.empty()) return;
        in.rests = r->second.bones && start_play(in, m, play);
        if (!r->second.materials) return;
        in.look = play_index(m, play);
        glows = true;
        if (r->second.slides) in.slide = in.look, slides = true;
    }
    /// Placement @p in of model @p m shows the parts of the clip it was told to play: its slot is the one the map's own
    /// clip gave it. Parts that change on the way come in change_parts().
    void told_parts(InstCPU& in, uint32_t m, const castlemist::world::PropPlay& play) {
        const ModelPreview& pv = *previews[m];
        std::vector<WorldPartsStep> steps = play_parts(pv, play);
        if (steps.empty()) steps.push_back({0, castlemist::exportgltf::placed_hidden_parts(pv, in.animSequence)});
        const uint32_t placed = in.mesh;
        for (const WorldPartsStep& step : steps) {
            bool fresh = false;
            const uint32_t slot = swaps.take(placed, step.hidden, fresh);
            if (fresh) dress_slot(slot, m, wholeOf[m]);
            if (play.from + step.at <= clock + 1e-6) in.mesh = slot;
            else partsAt.push_back({play.from + step.at, static_cast<uint32_t>(&in - props.data()), slot});
        }
    }
    /// Slot @p slot draws model @p m with what `swaps` changes in it. @p whole: the model with all its parts.
    void dress_slot(uint32_t slot, uint32_t m, const MeshGPU& whole) {
        const castlemist::world::PropSwap& change = swaps.changes(slot);
        MeshGPU mesh = whole;
        swap_diffuses(mesh, *previews[m], change.blit);
        recolour(mesh, *previews[m], change.color);
        own_falloff(dev.Get(), mesh, change.constants);
        hide_parts(mesh, change.hidden);
        models[slot] = std::move(mesh);
        previews[slot] = previews[m];
    }
    /// Placement @p in of model @p m plays @p play from now on. False when the model has no bones to move.
    bool start_play(InstCPU& in, uint32_t m, const castlemist::world::PropPlay& play) {
        if (!models[m].vbSkin || previews[m]->joints.empty()) return false;
        in.clip = play_index(m, play);
        // castlemist's choice: an animated limb can leave the bind-pose
        // sphere, so skinned instances cull and pick LOD with it padded x1.5.
        if (!in.roomy) {
            in.radiusW *= 1.5f;
            ++st.animated;
        }
        in.roomy = true;
        return true;
    }
    /// Placement @p in plays the clip it names: its bones, and its materials where the clip changes them. False: neither.
    bool play_own(InstCPU& in, uint32_t m, const castlemist::world::PropPlay& play) {
        const bool moves = start_play(in, m, play);
        const auto [known, fresh] = clipLooks.try_emplace({m, in.animSequence});
        if (fresh) known->second = world_clip_look(*previews[m], in.animSequence);
        if (!known->second.materials) return moves;
        in.look = moves ? in.clip : play_index(m, play);
        glows = true;
        if (known->second.slides) in.slide = in.look, slides = true;
        return true;
    }
    /// The place of @p play in model @p m's plays, with a rig for each of its clips.
    int play_index(uint32_t m, const castlemist::world::PropPlay& play) {
        const ModelPreview& pv = *previews[m];
        std::vector<castlemist::world::PropPlay>& ps = plays[m];
        const auto known = std::find(ps.begin(), ps.end(), play);
        const auto index = static_cast<int>(known - ps.begin());
        if (known == ps.end()) ps.push_back(play);
        std::vector<PoseRig>& rs = rigs[m];
        if (rs.size() < pv.animClips.size()) rs.resize(pv.animClips.size());
        for (const int c : play.clips) {
            PoseRig& rig = rs[static_cast<size_t>(c)];
            if (rig.clip) continue;   // as skeleton.cpp's pose_bones
            rig.bones.resize(pv.joints.size());
            for (size_t j = 0; j < pv.joints.size(); ++j) {
                const ModelJoint& b = pv.joints[j];
                rig.bones[j] = {b.name.c_str(), b.parent, b.localPos, b.localQuat, b.localScale, b.invWorld};
            }
            rig.clip = &pv.animClips[static_cast<size_t>(c)];
            rig.trackByName = castlemist::granny::trackIndexByName(*rig.clip);
        }
        return index;
    }
    /// The loaded placement of scene prop @p prop, or -1. (`props` goes up by source.)
    int loaded_prop(uint32_t prop) const {
        const auto it = std::lower_bound(props.begin(), props.end(), prop, [](const InstCPU& in, uint32_t s) { return in.source < s; });
        return it != props.end() && it->source == prop && it->ready ? static_cast<int>(it - props.begin()) : -1;
    }
    /// Gives the placements whose play has come so far the parts it shows there.
    void change_parts() {
        std::erase_if(partsAt, [&](const PartsAt& p) {
            if (p.at > clock + 1e-6) return false;
            props[p.prop].mesh = p.slot;
            return true;
        });
    }
    /// The clip a decoration's materials go by, and where in it; at rest with -1. So for a prop of the map that plays
    /// a clip, its own or the rest one, or that a state of the map tells one; kNoClip for the others.
    int material_clip(const InstCPU& in, float& seconds) const {
        seconds = 0;
        const uint32_t m = swaps.model_of(in.mesh);
        if (!in.homestead && in.look < 0 && in.clip < 0 && !(told.count(m) && shown.clip_of(in.source))) return WorldGamePass::kNoClip;
        double at = 0;
        const PoseRig* rig = play_rig(m, in.clip >= 0 ? in.clip : in.look, clock, at);
        if (!rig) return -1;
        seconds = static_cast<float>(clip_time(at, rig->clip->duration));
        return static_cast<int>(rig - rigs[m].data());
    }
    /// Model @p m's particles and lights at its shown placements, and its particles on the plants.
    void place_effects(uint32_t m, const std::shared_ptr<PreparedEffects>& f) {
        std::map<uint64_t, std::vector<Mat4>> at;
        std::vector<FxAt> places;
        for (uint32_t pi : instOf[m]) {
            if (props[pi].hide) continue;
            at[f->clipLights.count(props[pi].shows) ? props[pi].shows : 0].push_back(props[pi].world);
            places.push_back({props[pi].world, props[pi].shows});
        }
        if (fol && m + 1 < fol->modelStart.size())
            for (uint32_t k = fol->modelStart[m]; k < fol->modelStart[m + 1]; ++k) {
                const uint32_t zi = fol->byModel[k];
                FxAt a;
                std::memcpy(a.world.m, &fol->world[static_cast<size_t>(zi) * 16], sizeof a.world.m);
                a.on = fol->collider[zi] ? FxPlace::On::Plant : FxPlace::On::LoosePlant;
                a.fadeAway = fol->fadeFar[zi];
                places.push_back(a);
            }
        fx.add(m, f, places, &waterBody);
        lights.add(m, {}, {});
        for (const auto& [shows, where] : at) lights.add(m, f->lights_at(shows), where, true);
    }

    Impl() {
        for (bool& l : layers) l = true;
        layers[static_cast<int>(WorldLayer::Collision)] = false;
        QueryPerformanceFrequency(&freq);
        reset_light();
    }

    void reset_light() {
        const MapEnvRig def;
        std::memcpy(sunDir, def.sunDir, sizeof sunDir);
        std::memcpy(sunColor, def.sunColor, sizeof sunColor);
        std::memcpy(fillColor, def.fillColor, sizeof fillColor);
        sunIntensity = def.sunIntensity;
        fillIntensity = def.fillIntensity;
    }

    bool create_targets() {
        rtv.Reset();
        dsv.Reset();
        depthSrv.Reset();
        release_water_targets();
        game.resize_prepass(dev.Get(), w, h);   // failure: the light buffer stand-in
        actors.resize(dev.Get(), w, h);
        ComPtr<ID3D11Texture2D> back;
        if (!swap) {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = static_cast<UINT>(w);
            td.Height = static_cast<UINT>(h);
            td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            off.Reset();
            if (FAILED(dev->CreateTexture2D(&td, nullptr, &off))) return false;
            back = off;
        } else if (FAILED(swap->GetBuffer(0, IID_PPV_ARGS(&back)))) {
            return false;
        }
        if (FAILED(dev->CreateRenderTargetView(back.Get(), nullptr, &rtv))) return false;
        D3D11_TEXTURE2D_DESC dd{};
        dd.Width = static_cast<UINT>(w);
        dd.Height = static_cast<UINT>(h);
        dd.MipLevels = 1;
        dd.ArraySize = 1;
        // Typeless, so In-game water can read it (depthSrv; the resolve to
        // view depth / far its shader samples).
        dd.Format = DXGI_FORMAT_R24G8_TYPELESS;
        dd.SampleDesc.Count = 1;
        dd.Usage = D3D11_USAGE_DEFAULT;
        dd.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> ds;
        if (FAILED(dev->CreateTexture2D(&dd, nullptr, &ds))) return false;
        D3D11_DEPTH_STENCIL_VIEW_DESC dv{};
        dv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        if (FAILED(dev->CreateDepthStencilView(ds.Get(), &dv, &dsv))) return false;
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sv.Texture2D.MipLevels = 1;
        if (FAILED(dev->CreateShaderResourceView(ds.Get(), &sv, &depthSrv))) depthSrv.Reset();   // no game water
        return true;
    }

    void release_water_targets() {
        sceneCopy.Reset();
        sceneCopySrv.Reset();
        linDepthSrv.Reset();
        reflSrv.Reset();
        linDepthRtv.Reset();
        reflRtv.Reset();
        reflDsv.Reset();
        reflW = reflH = 0;
        waterTargetsTried = waterTargetsOk = false;
        waterTargetBytes = 0;
    }

    /// The In-game water's targets at the swap chain's size (the reflection
    /// at half of it, castlemist's choice), made on first use after
    /// create_targets. False when any of them (or the depth view) fails: the
    /// water then keeps the Materials look.
    bool ensure_water_targets() {
        if (waterTargetsTried) return waterTargetsOk;
        waterTargetsTried = true;
        if (!depthSrv || !vsResolve) return false;
        auto tex = [&](UINT tw, UINT th, DXGI_FORMAT fmt, UINT bind, ComPtr<ID3D11Texture2D>& t) {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = tw;
            td.Height = th;
            td.MipLevels = td.ArraySize = 1;
            td.Format = fmt;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = bind;
            return SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &t));
        };
        const UINT W = static_cast<UINT>(w), H = static_cast<UINT>(h);
        reflW = std::max(1, w / 2);
        reflH = std::max(1, h / 2);
        const UINT RW = static_cast<UINT>(reflW), RH = static_cast<UINT>(reflH);
        ComPtr<ID3D11Texture2D> lin, refl, reflDepth;
        const bool ok =
            tex(W, H, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, sceneCopy) &&
            SUCCEEDED(dev->CreateShaderResourceView(sceneCopy.Get(), nullptr, &sceneCopySrv)) &&
            tex(W, H, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, lin) &&
            SUCCEEDED(dev->CreateRenderTargetView(lin.Get(), nullptr, &linDepthRtv)) &&
            SUCCEEDED(dev->CreateShaderResourceView(lin.Get(), nullptr, &linDepthSrv)) &&
            tex(RW, RH, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, refl) &&
            SUCCEEDED(dev->CreateRenderTargetView(refl.Get(), nullptr, &reflRtv)) &&
            SUCCEEDED(dev->CreateShaderResourceView(refl.Get(), nullptr, &reflSrv)) &&
            tex(RW, RH, DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_BIND_DEPTH_STENCIL, reflDepth) &&
            SUCCEEDED(dev->CreateDepthStencilView(reflDepth.Get(), nullptr, &reflDsv));
        if (!ok) {
            release_water_targets();
            waterTargetsTried = true;
            return false;
        }
        waterTargetBytes = static_cast<size_t>(W) * H * 8 + static_cast<size_t>(RW) * RH * 8;
        waterTargetsOk = true;
        return true;
    }

    /// Compiles @p src's VSMain/PSMain and creates both shaders and the input layout.
    bool compile(const char* src, const D3D11_INPUT_ELEMENT_DESC* el, UINT nel,
                 ComPtr<ID3D11VertexShader>& v, ComPtr<ID3D11PixelShader>& p, ComPtr<ID3D11InputLayout>& layout) {
        ComPtr<ID3DBlob> vsb, psb;
        if (FAILED(compile_shader(src, "VSMain", "vs_5_0", &vsb)) || FAILED(compile_shader(src, "PSMain", "ps_5_0", &psb)))
            return false;
        return SUCCEEDED(dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &v)) &&
               SUCCEEDED(dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &p)) &&
               SUCCEEDED(dev->CreateInputLayout(el, nel, vsb->GetBufferPointer(), vsb->GetBufferSize(), &layout));
    }

    /// Compiles @p src's vertex shader alone.
    bool compile_vs(const std::string& src, const std::vector<D3D11_INPUT_ELEMENT_DESC>& el, ComPtr<ID3D11VertexShader>& v,
                    ComPtr<ID3D11InputLayout>& layout) {
        ComPtr<ID3DBlob> b;
        return !src.empty() && SUCCEEDED(compile_shader(src.c_str(), "VSMain", "vs_5_0", &b)) &&
               SUCCEEDED(dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &v)) &&
               SUCCEEDED(dev->CreateInputLayout(el.data(), static_cast<UINT>(el.size()), b->GetBufferPointer(), b->GetBufferSize(), &layout));
    }

    /// The plants' vertex shaders for the props or the @p foliage; nothing moves without wind.
    PlantPipeline plants_of(bool foliage) const {
        const size_t k = foliage ? 2 : 0;
        return {ilPlant[k].Get(), vsPlant[k].Get(), ilPlant[k + 1].Get(), vsPlant[k + 1].Get(),
                plantWind.blows() ? &plantWind : nullptr};
    }

    /// The wind of this frame: one for the whole picture, from the env blocks at the camera, as the client has it.
    void feel_wind(const WorldCamera& cam) {
        const auto w = !wind ? castlemist::world::WindNumbers{}
                             : place_wind(env, materials_look() ? parts : env_parts(env, cam.pos), world_day_weight(skyTime));
        windNow = gusts.at(w, clock);
        plantWind = plant_wind(windNow, clock);
    }

    /// Compiles @p src's pixel shader @p entry.
    bool compile_ps(const char* src, const char* entry, ComPtr<ID3D11PixelShader>& p) {
        ComPtr<ID3DBlob> psb;
        if (FAILED(compile_shader(src, entry, "ps_5_0", &psb))) return false;
        return SUCCEEDED(dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &p));
    }

    /// Writes @p pal (16 floats per bone) into the palette buffer, growing it
    /// when needed. False with nothing to write or on failure.
    bool upload_palette(const std::vector<float>& pal) {
        const UINT bones = static_cast<UINT>(pal.size() / 16);
        if (bones == 0) return false;
        if (!palette || paletteCap < bones) {
            const UINT cap = std::max<UINT>(bones + bones / 2, 1024);
            D3D11_BUFFER_DESC bd{};
            bd.Usage = D3D11_USAGE_DYNAMIC;
            bd.ByteWidth = cap * 64;
            bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            bd.StructureByteStride = 64;
            ComPtr<ID3D11Buffer> nb;
            ComPtr<ID3D11ShaderResourceView> nv;
            D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
            vd.Format = DXGI_FORMAT_UNKNOWN;
            vd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            vd.Buffer.FirstElement = 0;
            vd.Buffer.NumElements = cap;
            if (FAILED(dev->CreateBuffer(&bd, nullptr, &nb)) ||
                FAILED(dev->CreateShaderResourceView(nb.Get(), &vd, &nv)))
                return false;
            palette = nb;
            paletteSrv = nv;
            paletteCap = cap;
        }
        D3D11_MAPPED_SUBRESOURCE ms;
        if (FAILED(ctx->Map(palette.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return false;
        std::memcpy(ms.pData, pal.data(), pal.size() * sizeof(float));
        ctx->Unmap(palette.Get(), 0);
        return true;
    }

    /// Which clip of model @p m plays on play @p p at @p t, and where in it (@p seconds); null when none does.
    const PoseRig* play_rig(uint32_t m, int p, double t, double& seconds) const {
        if (m >= plays.size() || p < 0 || static_cast<size_t>(p) >= plays[m].size()) return nullptr;
        std::vector<float> durations;
        for (const PoseRig& r : rigs[m]) durations.push_back(r.clip ? r.clip->duration : 0.0f);
        const auto at = castlemist::world::prop_play_at(plays[m][static_cast<size_t>(p)], durations, t);
        if (at.clip < 0 || static_cast<size_t>(at.clip) >= rigs[m].size() || !rigs[m][static_cast<size_t>(at.clip)].clip) return nullptr;
        seconds = at.seconds;
        return &rigs[m][static_cast<size_t>(at.clip)];
    }

    /// The palette of model @p m on play @p p at @p t; false when it has none.
    bool pose_play(uint32_t m, int p, double t, std::vector<float>& out) const {
        double seconds = 0;
        const PoseRig* rig = play_rig(m, p, t, seconds);
        if (rig) pose_palette(*rig, seconds, out);
        return rig != nullptr;
    }

    /// Appends the palette of a placement (InstCPU::turns) of mesh slot @p slot; its bones.
    size_t pose_turning(uint32_t slot, int play, double t, const Mat4& world, std::vector<float>& out) {
        const uint32_t m = swaps.model_of(slot);
        double seconds = 0;
        const PoseRig* rig = play_rig(m, play, t, seconds);
        const size_t bones = billboards.append(m, play, rig, seconds, world, out);
        st.springs = billboards.swung();
        return bones;
    }

    /// One pose per (model, play) with a visible skinned bucket, at @p t
    /// (time()), packed into the palette buffer (spec SkinnedPropPass). Every
    /// instance starts at t = 0 (gw2-proofs-maps.md section 3), so instances
    /// of a (model, play) share it, but for those that turn to the camera.
    bool pose_skinned(InstancedBatch& skinned, double t) {
        const std::vector<std::pair<uint32_t, int>> keys = skinned.palette_keys();
        std::vector<float> all, one;
        std::vector<uint32_t> base(keys.size(), 0), count(keys.size(), 0);
        for (size_t k = 0; k < keys.size(); ++k) {
            const auto [slot, c] = keys[k];
            const uint32_t m = swaps.model_of(slot);
            if (!pose_play(m, c, t, one)) continue;
            base[k] = static_cast<uint32_t>(all.size() / 16);
            count[k] = static_cast<uint32_t>(one.size() / 16);
            all.insert(all.end(), one.begin(), one.end());
        }
        skinned.set_palettes(base, count);
        skinned.each_turning([&](uint32_t slot, int play, const std::vector<const float*>& worlds) {
            const auto first = static_cast<uint32_t>(all.size() / 16);
            uint32_t bones = 0;
            for (const float* w : worlds) {
                Mat4 world;
                std::memcpy(world.m, w, sizeof world.m);
                bones = static_cast<uint32_t>(pose_turning(slot, play, t, world, all));
            }
            if (&skinned == &skinBatch) st.billboards += static_cast<int>(worlds.size());
            return std::pair{first, bones};
        });
        return upload_palette(all);
    }

    /// Whether the particles have a pass: the props' and the plants' go with their layers.
    bool effects_drawn() const {
        return fx.on() && materials_look() && (props_on() || (fol && layers[static_cast<int>(WorldLayer::Foliage)]));
    }
    /// The ready playing instance (clip >= 0) whose world centre is nearest
    /// @p pos, or null.
    const InstCPU* nearest_animated(const float pos[3]) const {
        const InstCPU* best = nullptr;
        float bestD2 = 0;
        for (const InstCPU& in : props) {
            if (!in.ready || in.hide || in.clip < 0) continue;
            const float dx = in.centerW[0] - pos[0], dy = in.centerW[1] - pos[1], dz = in.centerW[2] - pos[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (!best || d2 < bestD2) { best = &in; bestD2 = d2; }
        }
        return best;
    }

    /// The placed Collider zone instance whose sphere centre is nearest @p pos, or -1.
    int nearest_zone_tree(const float pos[3]) const {
        if (!fol) return -1;
        int best = -1;
        float bestD2 = 0;
        const size_t n = std::min(fol->collider.size(), fol->sphere.size() / 4);
        for (size_t i = 0; i < n; ++i) {
            const float* sp = &fol->sphere[i * 4];
            if (!fol->collider[i] || !(sp[3] >= 0)) continue;
            const float dx = sp[0] - pos[0], dy = sp[1] - pos[1], dz = sp[2] - pos[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (best < 0 || d2 < bestD2) { best = static_cast<int>(i); bestD2 = d2; }
        }
        return best;
    }

    /// The pixel rect of the world sphere (@p c, @p r) seen from @p cam (see
    /// WorldView::animated_screen_rect); false when wholly behind or off the surface.
    bool sphere_screen_rect(const WorldCamera& cam, const float c[3], float r, int rect[4]) const {
        if (w <= 0 || h <= 0) return false;
        const Mat4 VP = world_camera_viewproj(cam, static_cast<float>(w) / static_cast<float>(std::max(1, h)));
        // The 8 corners of the sphere's box (row vectors: clip = p VP). A corner
        // behind the camera makes the rect the whole surface (conservative); all
        // eight behind: none.
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        int behind = 0;
        for (int k = 0; k < 8; ++k) {
            const float p[3] = {c[0] + ((k & 1) ? r : -r), c[1] + ((k & 2) ? r : -r), c[2] + ((k & 4) ? r : -r)};
            float q[4];
            for (int j = 0; j < 4; ++j) q[j] = p[0] * VP.m[j] + p[1] * VP.m[4 + j] + p[2] * VP.m[8 + j] + VP.m[12 + j];
            if (!(q[3] > 1e-4f)) { ++behind; continue; }
            const float sx = (q[0] / q[3] * 0.5f + 0.5f) * static_cast<float>(w);
            const float sy = (0.5f - q[1] / q[3] * 0.5f) * static_cast<float>(h);
            x0 = std::min(x0, sx); x1 = std::max(x1, sx);
            y0 = std::min(y0, sy); y1 = std::max(y1, sy);
        }
        if (behind == 8) return false;
        if (behind > 0) { x0 = 0; y0 = 0; x1 = static_cast<float>(w); y1 = static_cast<float>(h); }
        const int L = std::clamp(static_cast<int>(std::floor(x0)), 0, w);
        const int T = std::clamp(static_cast<int>(std::floor(y0)), 0, h);
        const int R = std::clamp(static_cast<int>(std::ceil(x1)), 0, w);
        const int B = std::clamp(static_cast<int>(std::ceil(y1)), 0, h);
        if (R <= L || B <= T) return false;
        rect[0] = L; rect[1] = T; rect[2] = R; rect[3] = B;
        return true;
    }

    bool create_pipeline() {
        const D3D11_INPUT_ELEMENT_DESC el[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        if (!compile(world_shaders::kTerrain, el, 2, vs, ps, il)) return false;
        const D3D11_INPUT_ELEMENT_DESC elm[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R16G16_UNORM, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        if (!compile(world_shaders::kTerrainMat, elm, 3, vsMat, psMat, ilMat)) return false;
        // Slot 1 steps once per instance (the fly view's layout, device.cpp).
        const D3D11_INPUT_ELEMENT_DESC eli[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"TEXCOORD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        };
        if (!compile(world_shaders::kInstanced, eli, 6, vsInst, psInst, ilInst)) return false;
        // kWater: the water quad's MapVtx (stride 16), positions only.
        if (!compile(world_shaders::kWater, el, 1, vsWater, psWater, ilWater)) return false;
        // kPropMat: MatVtx (stride 32: kInstanced's 16 bytes, then uv0, uv1) + the instance stream.
        const D3D11_INPUT_ELEMENT_DESC elp[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 4, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 5, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"TEXCOORD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        };
        if (!compile(world_shaders::kPropMat, elp, 8, vsProp, psProp, ilProp)) return false;
        // kPropSkinned: kPropMat's layout plus SkinVtx in slot 2.
        const D3D11_INPUT_ELEMENT_DESC els[] = {
            elp[0], elp[1], elp[2], elp[3], elp[4], elp[5], elp[6], elp[7],
            {"BLENDINDICES", 0, kSkinBoneFormat, 2, offsetof(SkinVtx, bone), D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"BLENDWEIGHT", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 2, offsetof(SkinVtx, weight), D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        const DerivedShaders& more = derived_shaders();
        if (more.foliage.empty() || more.foliageMat.empty() ||
            !compile(more.foliage.c_str(), eli, 6, vsFol, psFol, ilFol) ||
            !compile(more.foliageMat.c_str(), elp, 8, vsFolMat, psFolMat, ilFolMat))
            return false;
        if (!compile(more.skinned.c_str(), els, 10, vsSkin, psSkin, ilSkin) ||
            !compile_ps(more.skinned.c_str(), "PSAo", psSkinAo))
            return false;
        {
            const D3D11_INPUT_ELEMENT_DESC uv23{"TEXCOORD", 6, DXGI_FORMAT_R32G32B32A32_FLOAT, kLayerUvStream, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
            std::vector<D3D11_INPUT_ELEMENT_DESC> ell(elp, elp + 8), elsl(els, els + 10);
            ell.push_back(uv23);
            elsl.push_back(uv23);
            if (more.propLayers.empty() || more.skinnedLayers.empty() || more.foliageLayers.empty() ||
                !compile(more.propLayers.c_str(), ell.data(), 9, vsPropLayers, psPropLayers, ilPropLayers) ||
                !compile(more.skinnedLayers.c_str(), elsl.data(), 11, vsSkinLayers, psSkinLayers, ilSkinLayers) ||
                !compile(more.foliageLayers.c_str(), ell.data(), 9, vsFolLayers, psFolLayers, ilFolLayers))
                return false;
            const D3D11_INPUT_ELEMENT_DESC colour{"COLOR", 0, DXGI_FORMAT_B8G8R8A8_UNORM, kPlantStream, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
            std::vector<D3D11_INPUT_ELEMENT_DESC> elc(elp, elp + 8);
            elc.push_back(colour);
            ell.push_back(colour);
            if (!compile_vs(more.plant, elc, vsPlant[0], ilPlant[0]) || !compile_vs(more.plantLayers, ell, vsPlant[1], ilPlant[1]) ||
                !compile_vs(more.foliagePlant, elc, vsPlant[2], ilPlant[2]) ||
                !compile_vs(more.foliagePlantLayers, ell, vsPlant[3], ilPlant[3]))
                return false;
        }
        if (!compile_ps(more.pick.c_str(), "PSPick", psPick) || !compile_ps(more.pickAo.c_str(), "PSPickAo", psPickAo) ||
            !compile_ps(more.pickSkinned.c_str(), "PSPick", psPickSkin) ||
            !compile_ps(more.pickSkinnedAo.c_str(), "PSPickAo", psPickSkinAo))
            return false;

        {
            ComPtr<ID3DBlob> vsb, psb;
            if (FAILED(compile_shader(world_shaders::kSky, "VSMain", "vs_5_0", &vsb)) ||
                FAILED(compile_shader(world_shaders::kSky, "PSMain", "ps_5_0", &psb)) ||
                FAILED(dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &vsSky)) ||
                FAILED(dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &psSky)) ||
                !compile_ps(world_shaders::kSky, "PSPlace", psSkyPlace))
                return false;
        }

        {   // In-game water's resolve passes (kWaterResolve).
            ComPtr<ID3DBlob> vsb;
            const char* src = world_shaders::kWaterResolve;
            if (FAILED(compile_shader(src, "VSMain", "vs_5_0", &vsb)) ||
                FAILED(dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &vsResolve)) ||
                !compile_ps(src, "PSZeroAlpha", psZeroAlpha) || !compile_ps(src, "PSLinearDepth", psLinDepth))
                return false;
        }

        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.ByteWidth = 16;   // ResolveCB: near, far
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &cbResolve))) return false;
        bd.ByteWidth = sizeof(SkyCB);
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &cbSky))) return false;
        bd.ByteWidth = sizeof(SkyPlaceCB);
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &cbSkyPlace))) return false;
        bd.ByteWidth = sizeof(WorldCB);
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &cb))) return false;
        bd.ByteWidth = sizeof(ChunkCB);
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &cbChunk))) return false;
        bd.ByteWidth = kSkinCBBytes;
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &cbSkin))) return false;
        bd.ByteWidth = sizeof(WaterCB);
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &cbWater))) return false;

        // Trilinear; pages clamp, ground wraps.
        D3D11_SAMPLER_DESC sm{};
        sm.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        sm.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sm.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(dev->CreateSamplerState(&sm, &sWrap))) return false;
        sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        if (FAILED(dev->CreateSamplerState(&sm, &sClamp))) return false;
        sm.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;   // the sky: longitude wraps, latitude clamps
        if (FAILED(dev->CreateSamplerState(&sm, &sSky))) return false;
        // castlemist's choice: the flat normal bound for a missing terrain
        // normal slot has alpha 0 (no specular); BC5 normal maps sample
        // alpha 1, as in the game.
        const uint8_t flat[4] = {128, 128, 255, 0};
        if (!(flatNormal = texel_srv(flat))) return false;
        const uint8_t clear[4] = {0, 0, 0, 0};
        if (!(clearTexel = texel_srv(clear))) return false;

        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;   // as the fly view: no winding assumption
        rd.DepthClipEnable = TRUE;
        if (FAILED(dev->CreateRasterizerState(&rd, &rs))) return false;
        rd.DepthBias = -16;
        rd.SlopeScaledDepthBias = -1.0f;
        if (FAILED(dev->CreateRasterizerState(&rd, &rsPick))) return false;

        D3D11_DEPTH_STENCIL_DESC dd{};
        dd.DepthEnable = TRUE;
        dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        dd.DepthFunc = D3D11_COMPARISON_LESS;
        if (FAILED(dev->CreateDepthStencilState(&dd, &dss))) return false;
        dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        if (FAILED(dev->CreateDepthStencilState(&dd, &dssNoWrite))) return false;
        dd.DepthEnable = FALSE;
        if (FAILED(dev->CreateDepthStencilState(&dd, &dssOff))) return false;

        D3D11_BLEND_DESC bl{};
        D3D11_RENDER_TARGET_BLEND_DESC& t = bl.RenderTarget[0];
        t.BlendEnable = TRUE;
        t.SrcBlend = D3D11_BLEND_SRC_ALPHA;
        t.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        t.BlendOp = D3D11_BLEND_OP_ADD;
        t.SrcBlendAlpha = D3D11_BLEND_ONE;
        t.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(dev->CreateBlendState(&bl, &bsAlpha))) return false;
        bsProp[static_cast<int>(WorldAlpha::Blend)] = bsAlpha;
        {   // In-game water: write only the target's alpha (PSZeroAlpha).
            D3D11_BLEND_DESC ba{};
            ba.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALPHA;
            if (FAILED(dev->CreateBlendState(&ba, &bsAlphaOnly))) return false;
        }
        // The prop pass's other modes: each preset's colour factors exactly
        // (decode_blend's table); the target's alpha is kept.
        t.SrcBlendAlpha = D3D11_BLEND_ZERO;
        t.DestBlendAlpha = D3D11_BLEND_ONE;
        const struct { WorldAlpha a; D3D11_BLEND src, dst; } modes[] = {
            {WorldAlpha::Additive, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_ONE},
            {WorldAlpha::AdditiveOne, D3D11_BLEND_ONE, D3D11_BLEND_ONE},
            {WorldAlpha::Premultiplied, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA},
            {WorldAlpha::Multiply, D3D11_BLEND_DEST_COLOR, D3D11_BLEND_ZERO},
            {WorldAlpha::Multiply2x, D3D11_BLEND_DEST_COLOR, D3D11_BLEND_SRC_COLOR},
            {WorldAlpha::Relief, D3D11_BLEND_DEST_COLOR, D3D11_BLEND_SRC_COLOR},
        };
        for (const auto& m : modes) {
            t.SrcBlend = m.src;
            t.DestBlend = m.dst;
            if (FAILED(dev->CreateBlendState(&bl, &bsProp[static_cast<int>(m.a)]))) return false;
        }
        return true;
    }

    /// A 1x1 R8G8B8A8_UNORM texture holding @p rgba; null on failure.
    ComPtr<ID3D11ShaderResourceView> texel_srv(const uint8_t rgba[4]) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = 1;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA sd{rgba, 4, 0};
        ComPtr<ID3D11Texture2D> t;
        ComPtr<ID3D11ShaderResourceView> v;
        if (FAILED(dev->CreateTexture2D(&td, &sd, &t)) || FAILED(dev->CreateShaderResourceView(t.Get(), nullptr, &v)))
            return nullptr;
        return v;
    }

    /// The UNORM page view of fileId @p id, or @p solid when the page has no
    /// file; null unless available.
    ID3D11ShaderResourceView* page_srv(uint32_t id, const ComPtr<ID3D11ShaderResourceView>& solid) const {
        return id ? textures.srv(id, false) : solid.Get();
    }

    /// Whether chunk @p g draws textured: Materials, resolved, a page rect,
    /// both pages available (Ready or solid), at least one colour slot, and
    /// every non-zero colour slot Ready. With no colour slot at all every
    /// ground SRV would be null (black), so it takes the AO look (ruling P5).
    bool chunk_textured(const ChunkGPU& g) const {
        if (!materials_look() || !g.resolved || !(g.pickerScale > 0)) return false;
        if (!page_srv(g.picker, g.solid) || !page_srv(g.picker2, g.solid2)) return false;
        bool any = false;
        for (uint32_t id : g.color) {
            if (id && textures.state(id) != TextureCache::State::Ready) return false;
            any = any || id != 0;
        }
        return any;
    }

    /// Binds chunk @p g's textures and ChunkCB for kTerrainMat (call only
    /// when chunk_textured(g)).
    void bind_chunk_material(const ChunkGPU& g, bool albedoOnly) {
        ChunkCB c{};
        c.pickerOffset[0] = g.pickerOffset[0];
        c.pickerOffset[1] = g.pickerOffset[1];
        c.pickerScale = g.pickerScale;
        c.groundRepeats = g.groundRepeats[0];
        c.groundRepeats0 = g.groundRepeats0;
        if (g.moves && !albedoOnly)
            for (int k = 0; k < 2; ++k) {
                const double d = static_cast<double>(g.flow[k]) * clock;
                c.groundMove0[k] = static_cast<float>(d - std::floor(d));
            }
        for (int k = 0; k < 4; ++k) c.present[k] = g.color[k] ? 1.0f : 0.0f;
        c.normalMaps = mat.terrainNormalMaps ? 1.0f : 0.0f;
        c.specPower = mat.terrainSpecPower;
        c.albedoOnly = albedoOnly ? 1.0f : 0.0f;
        D3D11_MAPPED_SUBRESOURCE ms;
        if (SUCCEEDED(ctx->Map(cbChunk.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
            std::memcpy(ms.pData, &c, sizeof c);
            ctx->Unmap(cbChunk.Get(), 0);
        }
        ID3D11ShaderResourceView* srv[10] = {};
        for (int k = 0; k < 4; ++k) {
            // An absent colour slot stays null: its weight is 0 (terrain_blend).
            srv[k] = g.color[k] ? textures.srv(g.color[k], mat.srgbColourTextures) : nullptr;
            ID3D11ShaderResourceView* n = g.normal[k] ? textures.srv(g.normal[k], false) : nullptr;
            srv[6 + k] = n ? n : flatNormal.Get();
        }
        srv[4] = page_srv(g.picker, g.solid);
        srv[5] = page_srv(g.picker2, g.solid2);
        ctx->PSSetShaderResources(0, 10, srv);
    }

    /// Selects the terrain pipeline: kTerrainMat when @p textured, else kTerrain.
    void use_terrain_pipeline(bool textured) {
        ctx->IASetInputLayout(textured ? ilMat.Get() : il.Get());
        ctx->VSSetShader(textured ? vsMat.Get() : vs.Get(), nullptr, 0);
        ctx->PSSetShader(textured ? psMat.Get() : ps.Get(), nullptr, 0);
    }

    void unbind_terrain_textures() {
        ID3D11ShaderResourceView* none[10] = {};
        ctx->PSSetShaderResources(0, 10, none);
    }

    void upload_world_cb(const WorldCB& c) {
        D3D11_MAPPED_SUBRESOURCE ms;
        if (SUCCEEDED(ctx->Map(cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
            std::memcpy(ms.pData, &c, sizeof c);
            ctx->Unmap(cb.Get(), 0);
        }
    }

    /// How high @p cam is over the middle of the piece of ground under it, 0 without one.
    float height_over_ground(const WorldCamera& cam) const {
        for (const ChunkGPU& c : chunks)
            if (cam.pos[0] >= c.rect[0] && cam.pos[0] < c.rect[2] && cam.pos[1] >= c.rect[1] && cam.pos[1] < c.rect[3])
                return std::max(c.center[2] - cam.pos[2], 0.0f);   // up is -z
        return 0;
    }

    /// How far ahead of @p cam is the place looked at, which lamps take part around: the higher up, the farther.
    float looked_at(const WorldCamera& cam) const { return std::max(kLookAhead, height_over_ground(cam)); }
    void place_looked_at(const WorldCamera& cam, float at[2]) const {
        Vec3 fwd, right, up;
        world_camera_basis(cam, fwd, right, up);
        const float ahead = looked_at(cam);
        at[0] = cam.pos[0] + fwd.x * ahead;
        at[1] = cam.pos[1] + fwd.y * ahead;
    }

    /// The state both terrain pipelines share: cbuffers, samplers, topology,
    /// raster, depth, blend.
    void bind_terrain_state() {
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11Buffer* cbs[2] = {cb.Get(), cbChunk.Get()};
        ctx->VSSetConstantBuffers(0, 2, cbs);
        ctx->PSSetConstantBuffers(0, 2, cbs);
        ID3D11SamplerState* ss[2] = {sWrap.Get(), sClamp.Get()};
        ctx->PSSetSamplers(0, 2, ss);
        ctx->OMSetDepthStencilState(dss.Get(), 0);
        ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        ctx->RSSetState(rs.Get());
        liveShadows.bind_sampler(ctx.Get());
        lampShadows.bind_sampler(ctx.Get());
        lights.bind_sampler(ctx.Get());
    }

    /// The chunk's index buffer and count: its own (hole tiles left out) or the shared full grid. @p fullGrid:
    /// the full grid even for a chunk with holes (capture_chunk_albedo: a texture covers the hole tiles too).
    std::pair<ID3D11Buffer*, UINT> chunk_ib(const ChunkGPU& g, bool fullGrid = false) {
        if (g.ownIb && !fullGrid) return {g.ib.Get(), g.ibCount};
        const GridIB& ib = ibs[g.samples];
        return {ib.ib.Get(), ib.count};
    }

    void draw_chunk(const ChunkGPU& g, bool fullGrid = false) {
        const auto [ib, count] = chunk_ib(g, fullGrid);
        if (!ib || count == 0) return;   // every tile a hole
        const UINT stride = sizeof(TerrainVtx), offset = 0;
        ctx->IASetVertexBuffers(0, 1, g.vb.GetAddressOf(), &stride, &offset);
        ctx->IASetIndexBuffer(ib, DXGI_FORMAT_R32_UINT, 0);
        ctx->DrawIndexed(count, 0, 0);
    }

    /// Materials and Shader both paint the Materials look (Shader then
    /// redraws its near props with the game's shaders).
    bool materials_look() const { return shading != WorldShading::Geometry; }

    /// 0 by day (and with the sky off), 1 at night, 2 at dusk.
    int hour_slot() const { return skyTime == WorldSkyTime::Night ? 1 : skyTime == WorldSkyTime::Dusk ? 2 : 0; }

    /// This frame's light when the camera is under water, the map has zones, or it is dusk or night and the map has a
    /// night light; null: the day's.
    const WorldTimeLight* hour_light() const {
        if (!materials_look()) return nullptr;
        if (const WorldTimeLight* own = actors.light()) return own;
        if (inWater && wetLight.have) return &wetLight;
        const WorldTimeLight& l = hourLight[hour_slot()];
        return l.have ? &l : nullptr;
    }
    float hour_shadow_influence() const {
        const WorldTimeLight* hour = hour_light();
        return hour ? hour->shadowInfluence : shadowInfluence;
    }
    /// The water preset with this hour's colours and numbers.
    const castlemist::model::Extractor::MapEnvWater& hour_water() const {
        return !materials_look() ? waterPreset : inWater ? wetWater : skyTime == WorldSkyTime::Night ? nightWater
               : skyTime == WorldSkyTime::Dusk ? duskWater : waterPreset;
    }
    /// What the other hours light with, from the map's day and night slots.
    void set_hours(const castlemist::world::Environment& e) {
        const auto& rigs = e.sky.lighting;
        const castlemist::model::Extractor::MapEnvLight none;
        const auto& night = rigs.size() > 1 ? rigs[1] : none;
        hourLight[0] = {};
        hourLight[1] = world_time_light(e.light, night, world_day_weight(WorldSkyTime::Night));
        hourLight[2] = world_time_light(e.light, night, world_day_weight(WorldSkyTime::Dusk));
        dayLight = e.light;
        mapEnv = e.sky;
        if (mapEnv.lighting.empty()) mapEnv.lighting.push_back(e.light);
        use_env();
    }
    /// `env` anew, and nothing left of what was worked out from the old one: `parts` and `skyHere` point into it.
    void use_env() {
        parts.clear();
        partsHour = -1;
        skyHere = {};
        skyHereMode = -1;
        env = eventWeather ? with_second_weather(mapEnv) : mapEnv;
        hasPlaces = env.hasPlaces();
        weather.set(env);
    }
    /// Whether light and haze change with the place: they are then mixed for the camera (surface).
    bool zoned() const { return hasPlaces && dayLight.present; }

    /// Which env blocks count at @p p, once a frame, and the light and the haze they make there. The client mixes
    /// them for every frame from the place alone (nothing fades over time), so nothing is done while they stay the same.
    void look_around(const float p[3]) {
        std::vector<EnvPart> now = env_parts(env, p);
        const auto same = [](const EnvPart& a, const EnvPart& b) { return a.zone == b.zone && a.w == b.w; };
        if (partsHour == hour_slot() && partsWet == inWater && std::equal(now.begin(), now.end(), parts.begin(), parts.end(), same))
            return;
        parts = std::move(now);
        partsHour = hour_slot();
        partsWet = inWater;
        skyHereMode = -1;
        if (inWater) dive();
        if (zoned()) surface();
    }
    void dive() {
        const float day = world_day_weight(skyTime);
        wetLight = world_time_light(dayLight, under_water_light(env, parts, day), 0);
        wetLight.vals["TimeOfDay"] = {day, day, day, day};
        castlemist::model::Extractor::MapHaze h;
        fogHave[3] = under_water_haze(env, parts, day, h);
        if (fogHave[3]) fog[3] = haze_fog(h);
        fogNote[3] = "the under-water haze[2] of the " + std::to_string(parts.size()) + " env blocks here";
    }
    void surface() {
        const float day = world_day_weight(skyTime);
        const size_t slot = static_cast<size_t>(hour_slot());
        const castlemist::model::Extractor::MapEnvLight l = place_light(env, parts, day);
        hourLight[slot] = world_time_light(dayLight, l, 0);
        if (hourLight[slot].have) hourLight[slot].vals["TimeOfDay"] = {day, day, day, day};
        castlemist::model::Extractor::MapHaze h;
        fogHave[slot] = place_haze(env, parts, day, h);
        if (fogHave[slot]) fog[slot] = haze_fog(h);
        fogNote[slot] = "the haze of the " + std::to_string(parts.size()) + " env block(s) at the camera, mixed by their weights";
    }

    /// The day weight of the sky mode @p mode: the picture's own when the hour has none.
    static float sky_day(int mode) { return mode == kWorldSkyDusk ? world_day_weight(WorldSkyTime::Dusk) : mode == 1 ? 0.0f : 1.0f; }
    /// Works out the sky at the camera (look_around) for the sky about to be drawn; null: it is the same everywhere.
    void look_up(const SkyGPU* k) {
        if (!k || !k->placed || skyHereMode == k->mode) return;
        std::array<bool, 4> have{};
        for (size_t n = 0; n < have.size(); ++n) have[n] = pictures[n].srv != nullptr;
        skyHere = place_sky(env, parts, sky_day(k->mode), have);
        skyHereMode = k->mode;
    }
    /// The sky where the camera is; null: it is the baked one, everywhere.
    const SkyPlace* sky_here(const SkyGPU& k) const { return k.placed && skyHereMode == k.mode ? &skyHere : nullptr; }
    const SkyPlace* sky_shown() const {
        const SkyGPU* k = current_sky();
        return k ? sky_here(*k) : nullptr;
    }
    static float by_day(float day, float night, float t) { return night + (day - night) * t; }
    /// The colour the sky @p k has at the horizon and distant ground fades to, display values.
    void horizon_of(const SkyGPU& k, float out[3]) const {
        const SkyPlace* here = sky_here(k);
        for (int c = 0; c < 3; ++c) {
            out[c] = k.horizon[c];
            if (!here) continue;
            if (here->in.haveFog) out[c] = here->in.fogFar[c];
            else {
                out[c] = 0;
                for (size_t n = 0; n < here->sets.size(); ++n) out[c] += here->sets[n] * pictures[n].horizon[c];
                out[c] *= by_day(here->params.dayBrightness, here->params.nightBrightness, sky_day(k.mode));
            }
            out[c] = std::clamp(out[c], 0.0f, 1.0f);
        }
    }

    /// The baked sky draw_sky would draw this frame, or null.
    const SkyGPU* current_sky() const {
        if (!materials_look() || skies.empty() || wet_haze()) return nullptr;
        std::vector<int> baked;
        for (const SkyGPU& k : skies) baked.push_back(k.mode);
        const int m = world_sky_mode(baked, skyTime);
        for (const SkyGPU& k : skies)
            if (k.mode == m) return &k;
        return nullptr;
    }

    template <class T>
    bool write_cb(ID3D11Buffer* b, const T& v) {
        D3D11_MAPPED_SUBRESOURCE ms;
        if (FAILED(ctx->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return false;
        std::memcpy(ms.pData, &v, sizeof v);
        ctx->Unmap(b, 0);
        return true;
    }
    /// The full-screen sky triangle (kSky), no depth; the caller rebinds its state.
    void draw_sky(const SkyGPU& k, const WorldCamera& cam) {
        SkyCB c{};
        c.inv = world_camera_sky_inv_viewproj(cam, static_cast<float>(w) / static_cast<float>(std::max(1, h)));
        horizon_of(k, c.horizon);
        if (!write_cb(cbSky.Get(), c)) return;
        const SkyPlace* here = sky_here(k);
        if (here) {
            const castlemist::exportgltf::sky::ApproxInputs& in = here->in;
            const castlemist::model::Extractor::MapSkyParams& p = here->params;
            const float t = sky_day(k.mode);
            SkyPlaceCB pc{};
            std::copy_n(here->sets.data(), 4, pc.sets);
            for (int i = 0; i < 3; ++i) {
                pc.fog[i] = in.fogFar[i];
                pc.sun[i] = in.sunColor[i];
                pc.sunDir[i] = in.sunDir[i];
                std::copy_n(in.sh[i], 4, pc.ambient[i]);
            }
            pc.fog[3] = in.haveFog ? by_day(p.dayHazeDensity, p.nightHazeDensity, t) : 0.0f;
            pc.sun[3] = in.haveSun ? by_day(p.dayLightIntensity, p.nightLightIntensity, t) : 0.0f;
            pc.sunDir[3] = by_day(p.dayBrightness, p.nightBrightness, t);
            pc.band[0] = by_day(p.dayHazeBottom, p.nightHazeBottom, t);
            pc.band[1] = by_day(p.dayHazeFalloff, p.nightHazeFalloff, 1 - std::sqrt(1 - t));
            pc.band[2] = pictures[4].srv ? by_day(p.dayStarDensity, p.nightStarDensity, t) : 0.0f;
            if (!write_cb(cbSkyPlace.Get(), pc)) return;
        }
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vsSky.Get(), nullptr, 0);
        ctx->PSSetShader(here ? psSkyPlace.Get() : psSky.Get(), nullptr, 0);
        ID3D11Buffer* cbs[2] = {cbSky.Get(), cbSkyPlace.Get()};
        ctx->PSSetConstantBuffers(0, here ? 2 : 1, cbs);
        ID3D11ShaderResourceView* srvs[6] = {k.srv.Get()};
        for (size_t n = 0; n < pictures.size(); ++n) srvs[n + 1] = pictures[n].srv.Get();
        ctx->PSSetShaderResources(0, here ? 6 : 1, srvs);
        ctx->PSSetSamplers(0, 1, sSky.GetAddressOf());
        ctx->OMSetDepthStencilState(dssOff.Get(), 0);
        ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        ctx->RSSetState(rs.Get());
        ctx->Draw(3, 0);
        ID3D11ShaderResourceView* none[6] = {};
        ctx->PSSetShaderResources(0, here ? 6 : 1, none);
        if (k.bare) st.skyLayers = skyDraw.draw_layers(sky_frame(k, cam));
    }
    WorldSkyDraw::Frame sky_frame(const SkyGPU& k, const WorldCamera& cam) const {
        return {dev.Get(), ctx.Get(), rs.Get(), dssOff.Get(), &cam, static_cast<float>(w) / static_cast<float>(std::max(1, h)), k.mode, clock, skyGround, sky_here(k)};
    }
    /// The half of a card the lens flares are of: the hour's own, also when day's picture serves for dusk.
    int flare_mode() const { return skyTime == WorldSkyTime::Dusk ? kWorldSkyDusk : skyTime == WorldSkyTime::Night ? 1 : 0; }

    /// The env rig's game uniforms (game_material.cpp's map-scene values).
    void build_game_vals() {
        gameVals.clear();
        game_base_uniforms(gameVals, 1.0f);
        MapEnvRig r;
        r.present = true;
        std::memcpy(r.sunDir, sunDir, sizeof r.sunDir);
        std::memcpy(r.sunColor, sunColor, sizeof r.sunColor);
        std::memcpy(r.fillColor, fillColor, sizeof r.fillColor);
        r.sunIntensity = sunIntensity;
        r.fillIntensity = fillIntensity;
        game_map_env_uniforms(gameVals, r, sunDir, 1.0f);   // sunDir is toward the sun (set_world negated the env's)
        // Engine uniforms that map props read (kGameModelColor above): TexTransform2/3 identity like 0/1,
        // and the per-model colour.
        gameVals["TexTransform2A"] = {1, 0, 0, 0};
        gameVals["TexTransform2B"] = {0, 1, 0, 0};
        gameVals["TexTransform3A"] = {1, 0, 0, 0};
        gameVals["TexTransform3B"] = {0, 1, 0, 0};
        gameVals["ModelColor"] = {kGameModelColor, kGameModelColor, kGameModelColor, kGameModelColor};
    }

    /// The last picture steps this frame has.
    uint32_t steps() const {
        if (shading != WorldShading::InGame) return 0;
        const uint32_t on = picture_steps(mat.picture, mat.stepsOff);
        return on & ~(!shadows.on() ? kStepLive | kStepTouch | kStepLamps : on & kStepLive ? 0u : kStepTouch);
    }
    /// The steps the light buffer has of the live shadows, once they are drawn.
    uint32_t live_steps() const { return liveShadows.shown() ? steps() & (kStepLive | kStepTouch) : 0; }
    /// Toward the sun (or the moon) of the hour; 0 when it gives no light.
    void sun_now(float out[3]) const {
        const WorldTimeLight* hour = hour_light();
        const GameVals& vals = hour ? hour->vals : gameVals;
        std::fill_n(out, 3, 0.0f);
        const auto to = vals.find("shSun"), colour = vals.find("shSunColor");
        if (to == vals.end() || colour == vals.end() || to->second.size() < 3 || colour->second.size() < 3) return;
        if (colour->second[0] + colour->second[1] + colour->second[2] > 0) std::copy_n(to->second.data(), 3, out);
    }
    /// A picture of what casts waits to be drawn, the sun's or a lamp's.
    bool shadows_wait() const { return (liveShadows.wanted() && !liveShadows.shown()) || (lampShadows.wanted() && !lampShadows.shown()); }
    /// How @p in casts in the pose @p pose (null: as it was made).
    ShadowCaster caster(const InstCPU& in, const std::vector<float>* pose, const WorldCamera& cam) const {
        const GameModelWorld* g = game.ready(in.mesh);
        if (g && pose && !game.can_animate(in.mesh, pose->size() / 16)) g = nullptr;
        ShadowCaster c = caster_shape(in.mesh, g);
        c.lod = caster_lod(c, in.centerW, in.radiusW, in.lodAt, cam);
        c.world = &in.world;
        c.pose = pose;
        return c;
    }
    ShadowCaster caster_shape(uint32_t m, const GameModelWorld* g) const {
        return {g ? ShadowCaster::Of::Map : ShadowCaster::Of::Plain, m, g, &models[m]};
    }
    int caster_lod(const ShadowCaster& c, const float* at, float radius, const float* own, const WorldCamera& cam) const {
        const float dx = at[0] - cam.pos[0], dy = at[1] - cam.pos[1], dz = at[2] - cam.pos[2];
        return game_lod(radius, dx * dx + dy * dy + dz * dz, c.game ? game.lod_count(c.slot) : static_cast<int>(models[c.slot].lodRanges.size()), own);
    }
    /// The ground and the plants of shadow picture @p k. Touches nothing but that picture's list and folCast[k].
    void cast_ground(int k, const WorldCamera& cam) {
        ShadowPictures to(liveShadows, &lampShadows);
        if (layers[static_cast<int>(WorldLayer::Terrain)])
            for (const ChunkGPU& g : chunks)
                if (const auto [ib, count] = chunk_ib(g); ib && count && to.reaches(k, g.center, g.radius))
                    to.add(k, ShadowGround{g.vb.Get(), ib, sizeof(TerrainVtx), count});
        if (!fol || !layers[static_cast<int>(WorldLayer::Foliage)]) return;
        float around[6][4];
        to.planes(k, around);
        FoliageCullStats none;
        foliage_cull(*fol, cam.pos, around, folScale * folQuality, folShow == FoliageShow::Colliders, kFoliageMaxVisible, folCast[k], none);
        for (const FoliageVisible& v : folCast[k]) {
            const size_t i = v.instance;
            if (v.fade < 0.5f || i >= fol->mesh.size() || fol->mesh[i] >= models.size() || i * 4 + 4 > fol->sphere.size() ||
                i * 16 + 16 > fol->world.size())
                continue;
            const uint32_t m = fol->mesh[i];
            const float* at = &fol->sphere[i * 4];
            if (!models[m].ok || !to.reaches(k, at, at[3])) continue;
            ShadowCaster c = caster_shape(m, game.ready(m));
            float own[2];
            c.lod = caster_lod(c, at, at[3], fol->lod_at(v.instance, own) ? own : nullptr, cam);
            c.world = reinterpret_cast<const Mat4*>(&fol->world[i * 16]);
            to.add(k, c);
        }
    }
    /// The props of the shadows' pictures, into castProps. Touches nothing else.
    void cast_props(const WorldCamera& cam) {
        const ShadowPictures to(liveShadows, &lampShadows);
        const int pictures = to.count();
        castProps.clear();
        for (uint32_t i = 0; i < props.size(); ++i) {
            const InstCPU& in = props[i];
            if (!in.ready || in.hide || in.mesh >= models.size() || !models[in.mesh].ok) continue;
            CastProp p{i, {}, {}};
            bool any = false;
            for (int k = 0; k < pictures; ++k) any |= p.to[k] = to.draws(k) && to.reaches(k, in.centerW, in.reach());
            if (!any || (in.source < propNoShadow.size() && propNoShadow[in.source] && !in.homestead)) continue;
            if (in.clip < 0 && !in.turns) p.c = caster(in, nullptr, cam);   // the others' poses are not to be made here
            castProps.push_back(p);
        }
    }
    /// Finds what casts into the shadows' pictures on other threads, for cast_shadows(): what stands near the camera or
    /// between it and the sun, in view or not, and what stands in the light of the lamps that have a shadow. After
    /// select_game(), which settles the models.
    void find_casters(const WorldCamera& cam, CasterJobs& jobs) {
        if (!shadows_wait()) return;
        const ShadowPictures to(liveShadows, &lampShadows);
        for (int k = 0; k < to.count(); ++k)
            if (to.draws(k)) jobs.ground[k] = workers.post([this, &cam, k] { cast_ground(k, cam); });
        castProps.clear();
        if (props_on()) jobs.props = workers.post([this, &cam] { cast_props(cam); });
    }
    /// Draws the shadows' pictures of what find_casters() found.
    void cast_shadows(const WorldCamera& cam, CasterJobs& jobs) {
        if (!shadows_wait()) return;
        const auto began = std::chrono::steady_clock::now();
        ShadowPictures to_all(liveShadows, &lampShadows);
        for (FrameWorkers::Job& j : jobs.ground) j.wait();
        jobs.props.wait();
        std::unordered_map<uint32_t, const std::vector<float>*> turned;   // those in view turn as they are drawn
        for (const GameItem& g : gameDraw)
            if (g.i != kGameFoliage && g.pose && props[g.i].turns) turned[g.i] = g.pose;
        for (CastProp& p : castProps) {
            if (!p.c.world) {
                const InstCPU& in = props[p.i];
                const std::vector<float>* pose = in.clip >= 0 ? game_pose(in.mesh, in.clip) : nullptr;
                if (in.turns)
                    if (const auto t = turned.find(p.i); t != turned.end()) pose = t->second;
                p.c = caster(in, pose, cam);
            }
            for (int k = 0; k < to_all.count(); ++k)
                if (p.to[k]) to_all.add(k, p.c);
        }
        actors.cast(to_all);
        st.liveCasters = static_cast<int>(liveShadows.size());
        const PlantCB* const wind = plantWind.blows() ? &plantWind : nullptr;
        st.liveDraws = liveShadows.draw(ctx.Get(), textures, wind);
        st.lampCasters = static_cast<int>(lampShadows.size());
        st.lampDraws = lampShadows.draw(ctx.Get(), liveShadows.caster(), textures, wind);
        st.lampPictures = lampShadows.drawn();
        if (lampShadows.shown()) stepsDrawn |= kStepLamps;
        st.liveMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - began).count();
    }
    /// Whether light_steps() is to have the materials' own normals, with their gloss.
    bool lights_shine() { return (steps() & kStepShine) && depthSrv && game.light_target_to_fill() && gameLight.ready(dev.Get(), w, h); }
    /// The game shaders' light buffer with corners, lift and shine, in light_prepass's and darken_sun's stead.
    /// @p own: @p lists has the materials' own normals and @p standIns those of the others; else vertex normals.
    /// False: none of them is on, or the graphics card cannot; the light buffer is empty then.
    /// @p with: the actors' frame, when some of them stand in the same buffer.
    bool light_steps(const WorldCamera& cam, bool own, const std::vector<const GameList*>& lists, const std::vector<const GameList*>& standIns,
                     const GameVals& vals, const WorldActors::Frame* with) {
        const uint32_t on = (steps() & (kStepCorners | kStepLift | kStepShine)) | live_steps();
        if ((!on && !with) || !depthSrv || !game.light_target_to_fill() || !gameLight.ready(dev.Get(), w, h)) return false;
        if (own) game.own_normals(ctx.Get(), lists, standIns, dsv.Get(), dss.Get(), dssNoWrite.Get(), rs.Get(), textures, w, h);
        else game.plain_normals(ctx.Get(), lists, dsv.Get(), dss.Get(), rs.Get(), textures, w, h);
        if (with) actors.add_normals(*with, game, own);
        WorldGameLight::Frame f;
        f.dev = dev.Get(); f.ctx = ctx.Get(); f.cam = &cam; f.w = w; f.h = h;
        f.target = game.light_target_to_fill(); f.normals = game.light_normals(); f.depth = depthSrv.Get();
        f.vals = &vals; f.encode = game.light_encode(); f.steps = on; f.live = &liveShadows;
        f.corners = mix_corners(env, parts, world_day_weight(skyTime), inWater);
        if (!gameLight.draw(f)) {
            actors.part_from_map();
            return false;
        }
        game.light_filled();
        stepsDrawn |= on;
        return true;
    }
    /// The light adjustment and the light rays, before the colour filter. @return the draw calls.
    int steps_before_filter(const SkyGPU* sky, const WorldCamera& cam, WorldLastSteps::Frame& f) {
        f = {};
        f.dev = dev.Get(); f.ctx = ctx.Get(); f.target = rtv.Get(); f.steps = steps(); f.now = now();
        f.settled = mat.eyeSettled || still || !swap;
        if (f.steps & kStepEye) f.eye = mix_eye(env, parts);
        int n = 0;
        if ((f.steps & kStepRays) && sky && depthSrv) {
            const WorldSkyDraw::Frame sf = sky_frame(*sky, cam);
            std::vector<SkyLayer> cards = skyDraw.marked(sf);
            const auto near_the_picture = [&] { return std::all_of(f.sunAt, f.sunAt + 2, [](float v) { return v > -0.135f && v < 1.135f; }); };
            if (!cards.empty() && WorldSkyDraw::on_screen(sf, cards.back(), f.sunAt) && near_the_picture()) {
                ctx->OMSetRenderTargets(0, nullptr, nullptr);
                if (ID3D11RenderTargetView* to = lastSteps.marks(dev.Get(), ctx.Get(), w, h)) {
                    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
                    ctx->RSSetViewports(1, &vp);
                    ctx->OMSetRenderTargets(1, &to, nullptr);
                    n = skyDraw.draw_marks(sf, cards, depthSrv.Get());
                    f.sun = n > 0;
                }
            }
        }
        const int drawn = lastSteps.before_filter(f);
        if (drawn) stepsDrawn |= f.steps & (kStepEye | (f.sun ? kStepRays : 0u));
        return n + drawn;
    }
    /// The baked shadow in the light buffer the game's shaders read.
    void darken_sun(const WorldCamera& cam, const GameVals& vals) {
        if (!shadows.shown()) return;
        float sun[2][4] = {};
        for (int i = 0; i < 2; ++i)
            if (const auto it = vals.find(i ? "shSunColor" : "shSun"); it != vals.end())
                std::copy_n(it->second.data(), std::min<size_t>(it->second.size(), 4), sun[i]);
        shadows.darken_light_buffer(ctx.Get(), cam, w, h, game.light_target(), game.light_normals(), depthSrv.Get(), sun[0], sun[1],
                                    game.light_encode());
    }

    /// Squared reach of the Shader range for an instance (In-game: none).
    float game_reach2(const InstCPU& in) const {
        if (shading == WorldShading::InGame) return std::numeric_limits<float>::infinity();
        const float r = std::max(0.0f, mat.shaderRange) + in.radiusW;
        return r * r;
    }

    /// Builds what prepare_shader can within @p budgetMs; returns the models
    /// in range still waiting.
    int prepare_game(const WorldCamera& cam, double budgetMs) {
        if (!gpu_ok()) return 0;
        const auto t0 = std::chrono::steady_clock::now();
        auto spent = [&]() {
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        };
        int terrainWaiting = 0;
        if (shading == WorldShading::InGame && layers[static_cast<int>(WorldLayer::Terrain)]) {
            // Terrain first, nearest chunk first: the ground is most of the frame.
            std::vector<std::pair<float, size_t>> todo;
            for (size_t ci = 0; ci < chunks.size(); ++ci) {
                const ChunkGPU& g = chunks[ci];
                // (A chunk whose tiles are all holes has nothing to draw in either look.)
                if (!g.amat || game.terrain_built(game.terrain_slot(g.src)) || chunk_ib(g).second == 0) continue;
                const auto it = terrAmats.find(g.amat);
                if (it == terrAmats.end()) { ++terrainWaiting; continue; }   // its trace is still coming
                if (!it->second) continue;                                    // failed: Materials terrain
                const float dx = g.center[0] - cam.pos[0], dy = g.center[1] - cam.pos[1], dz = g.center[2] - cam.pos[2];
                todo.emplace_back(dx * dx + dy * dy + dz * dz, ci);
            }
            std::sort(todo.begin(), todo.end());
            for (const auto& [d2, ci] : todo) {
                if (budgetMs > 0 && spent() >= budgetMs) { ++terrainWaiting; continue; }
                build_terrain_game(ci);
            }
        }
        std::vector<std::pair<float, uint32_t>> inRange;   // (distance², model), nearest instance per model
        std::vector<float> best(models.size(), -1.0f);
        for (const InstCPU& in : props) {
            // (Shader keeps animated placements on the Materials skinned pass;
            // In-game draws them on their game shaders, so builds their models too.)
            if (!in.ready || in.hide || (in.clip >= 0 && !in.rests && shading != WorldShading::InGame) || in.mesh >= models.size()) continue;
            const float dx = in.centerW[0] - cam.pos[0], dy = in.centerW[1] - cam.pos[1], dz = in.centerW[2] - cam.pos[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 > game_reach2(in)) continue;
            if (best[in.mesh] < 0 || d2 < best[in.mesh]) best[in.mesh] = d2;
        }
        // In-game: the models of the foliage in view (last frame's survivors) too.
        if (shading == WorldShading::InGame && fol && layers[static_cast<int>(WorldLayer::Foliage)])
            for (const FoliageVisible& v : folVis) {
                const uint32_t inst = v.instance;
                const uint32_t m = inst < fol->mesh.size() ? fol->mesh[inst] : UINT32_MAX;
                if (m >= best.size() || static_cast<size_t>(inst) * 4 + 3 >= fol->sphere.size()) continue;
                const float* sp = &fol->sphere[inst * 4];
                const float dx = sp[0] - cam.pos[0], dy = sp[1] - cam.pos[1], dz = sp[2] - cam.pos[2];
                const float d2 = dx * dx + dy * dy + dz * dz;
                if (best[m] < 0 || d2 < best[m]) best[m] = d2;
            }
        for (uint32_t m = 0; m < best.size(); ++m)
            if (best[m] >= 0) inRange.emplace_back(best[m], m);
        std::sort(inRange.begin(), inRange.end());
        int waiting = 0;
        for (const auto& [d2, m] : inRange) {
            const ModelPreview* pv = m < previews.size() ? previews[m].get() : nullptr;
            const uint32_t base = swaps.model_of(m);   // a swap set's slot shares its model's build
            if (game.needs_build(base, pv)) {
                const double spent =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                if (budgetMs > 0 && spent >= budgetMs) {
                    ++waiting;
                    continue;
                }
                game.build(dev.Get(), base, *pv, gameVals, swaps.hidden(base));
            }
            if (base != m && pv && game.needs_swap(m, base)) game.build_swap(m, base, *pv, swaps.changes(m));
            const GameModelWorld::State st = game.state(m, pv, textures);
            if (st == GameModelWorld::State::Waiting || st == GameModelWorld::State::NoData) ++waiting;
        }
        if (shading == WorldShading::InGame && layers[static_cast<int>(WorldLayer::Water)])
            waiting += rivers.prepare(dev.Get(), gameVals, budgetMs);
        return waiting + terrainWaiting;
    }

    /// Shader shading: which props in range and frustum the game pass
    /// draws this frame (gameDraw, gameSkip), and why the others fall back.
    /// In-game: no range, cap or draw budget (the owner: frame time does not
    /// matter for a viewer); with @p withFoliage the foliage survivors
    /// (folVis) that are at least half faded in join the props. Foliage not drawn
    /// goes to folRest for the Materials look.
    void select_game(const WorldCamera& cam, const float planes[6][4], bool withProps, bool withFoliage) {
        gameDraw.clear();
        gameCand.clear();
        gameSkip.assign(props.size(), 0);
        ++gameFrame;
        gameTurned.clear();
        folRest.clear();
        st.shaderFoliageGame = st.shaderFoliageFading = st.shaderFoliagePending = st.shaderFoliageNoShader = 0;
        const bool inGame = shading == WorldShading::InGame;
        const float farD = std::max(cam.farDist, 1.0f);
        const uint32_t nProps = static_cast<uint32_t>(props.size());
        // The props' shares, each sorted by itself; joined below.
        const size_t shares = withProps ? std::min(FrameWorkers::hands(), gameCandOf.size()) : 0;
        workers.run(shares, [&](size_t share) {
            Candidates& mine = gameCandOf[share];
            mine.clear();
            const auto end = static_cast<uint32_t>(nProps * (share + 1) / shares);
            for (auto i = static_cast<uint32_t>(nProps * share / shares); i < end; ++i) {
                const InstCPU& in = props[i];
                if (!in.ready || in.hide || in.mesh >= models.size() || !models[in.mesh].ok) continue;
                const float dx = in.centerW[0] - cam.pos[0], dy = in.centerW[1] - cam.pos[1], dz = in.centerW[2] - cam.pos[2];
                const float d2 = dx * dx + dy * dy + dz * dz;
                if (inGame) {   // the Materials cull's own reach: the far plane
                    const float reach = farD + in.reach();
                    if (d2 > reach * reach) continue;
                } else if (d2 > game_reach2(in)) {
                    continue;
                }
                bool out = false;
                for (int p = 0; p < 6 && !out; ++p)
                    out = planes[p][0] * in.centerW[0] + planes[p][1] * in.centerW[1] + planes[p][2] * in.centerW[2] +
                              planes[p][3] < -in.reach();
                if (out) continue;
                Candidate& c = mine.emplace_back(Candidate{d2, i, in.mesh});
                if (inGame) c.lod = game_lod(in.radiusW, d2, game.lod_count(in.mesh), in.lodAt), c.radius = in.radiusW;   // LOD by screen size, every one drawn
                if (game.clips_move(in.mesh)) c.clip = material_clip(in, c.clipAt);
                c.play = in.clip;
                c.turns = in.turns, c.rests = in.rests;
                c.world = &in.world;
            }
            std::sort(mine.begin(), mine.end());
        });
        // Foliage candidates: index nProps + k for folVis[k] (already culled
        // by foliage_cull). At the edge of its reach a plant is there or not, as a
        // chunk of the game's is (it fades in time, not with distance): a dithered
        // one would need the Materials look, whose fog differs from the game's.
        if (withFoliage && inGame && fol) {
            for (uint32_t k = 0; k < folVis.size(); ++k) {
                const uint32_t inst = folVis[k].instance;
                if (folVis[k].fade < 0.5f) { ++st.shaderFoliageFading; continue; }
                if (inst >= fol->mesh.size() || fol->mesh[inst] >= models.size() ||
                    static_cast<size_t>(inst) * 4 + 4 > fol->sphere.size() ||
                    static_cast<size_t>(inst) * 16 + 16 > fol->world.size()) {
                    folRest.push_back(folVis[k]);
                    continue;
                }
                const float* sp = &fol->sphere[static_cast<size_t>(inst) * 4];
                const float dx = sp[0] - cam.pos[0], dy = sp[1] - cam.pos[1], dz = sp[2] - cam.pos[2];
                gameCand.push_back({dx * dx + dy * dy + dz * dz, nProps + k});
            }
        }
        std::sort(gameCand.begin(), gameCand.end());
        for (size_t share = 0; share < shares; ++share) {
            const auto had = static_cast<std::ptrdiff_t>(gameCand.size());
            gameCand.insert(gameCand.end(), gameCandOf[share].begin(), gameCandOf[share].end());
            std::inplace_merge(gameCand.begin(), gameCand.begin() + had, gameCand.end());
        }
        if (inGame) pose_ahead(nProps);
        const size_t cap = static_cast<size_t>(std::max(0, mat.shaderMaxInstances));
        for (const Candidate& in : gameCand) {
            const float d2 = in.d2;
            const uint32_t i = in.i;
            if (i >= nProps) {   // a foliage instance (In-game)
                const FoliageVisible& v = folVis[i - nProps];
                const uint32_t m = fol->mesh[v.instance];
                const ModelPreview* pv = m < previews.size() ? previews[m].get() : nullptr;
                const GameModelWorld::State gs = game.state(m, pv, textures);
                bool drawn = false;
                if (gs == GameModelWorld::State::Ready) {
                    float at[2];
                    const int lod = game_lod(fol->sphere[static_cast<size_t>(v.instance) * 4 + 3], d2, game.lod_count(m),
                                             fol->lod_at(v.instance, at) ? at : nullptr);
                    gameDraw.push_back(
                        {d2, kGameFoliage, lod, m, reinterpret_cast<const Mat4*>(&fol->world[v.instance * 16]),
                         nullptr, v.instance < fol->tint.size() ? fol->tint[v.instance] : 0});
                    gameDraw.back().radius = fol->sphere[static_cast<size_t>(v.instance) * 4 + 3];
                    ++st.shaderFoliageGame;
                    drawn = true;
                } else if (gs == GameModelWorld::State::NoShader) {
                    ++st.shaderFoliageNoShader;
                } else {
                    ++st.shaderFoliagePending;
                }
                if (!drawn) folRest.push_back(v);
                continue;
            }
            // Shader keeps every placement with a clip of its own in the Materials skinned
            // pass; In-game puts it on its game skinned shader when it can, and both do so with one at rest.
            if (in.play >= 0 && !in.rests && !inGame) { ++st.shaderAnimated; continue; }
            const ModelPreview* pv = in.m < previews.size() ? previews[in.m].get() : nullptr;
            switch (game.state(in.m, pv, textures)) {
            case GameModelWorld::State::Ready: {
                if (!inGame && gameDraw.size() >= cap) { ++st.shaderCapped; break; }
                const std::vector<float>* pose = nullptr;
                if (in.turns) {   // it turns to the camera: a pose of its own, or the Materials skinned pass
                    std::vector<float>& own = gameTurned.emplace_back();
                    if (!game.can_animate(in.m, pose_turning(in.m, in.play, clock, *in.world, own))) {
                        gameTurned.pop_back();
                        ++st.shaderAnimated;
                        break;
                    }
                    pose = &own;
                    ++st.billboards;
                    if (in.play >= 0) ++st.shaderSkinned;
                }
                // An animated one with its clip's pose, or the Materials skinned pass when its
                // model cannot skin on its game shaders (can_animate).
                if (in.play >= 0 && !pose) {
                    pose = game_pose(in.m, in.play);
                    if (!pose || !game.can_animate(in.m, pose->size() / 16)) {
                        ++st.shaderAnimated;
                        break;
                    }
                    ++st.shaderSkinned;
                }
                gameDraw.push_back({d2, i, in.lod, in.m, in.world, pose, 0, in.clip, in.clipAt, in.radius});
                gameSkip[i] = 1;
                break;
            }
            case GameModelWorld::State::NoShader: ++st.shaderNoShader; break;
            default: ++st.shaderPending; break;
            }
        }
        gameProps_ = static_cast<int>(gameDraw.size()) - st.shaderFoliageGame;
    }

    /// The pose of (mesh slot @p slot's model, play @p c) this frame (gamePoses, made on first use),
    /// or null when the model has no rig for that clip.
    const std::vector<float>* game_pose(uint32_t slot, int c) {
        const uint32_t m = swaps.model_of(slot);
        GamePose& p = gamePoses[pose_key(m, c)];
        if (p.frame != gameFrame) {
            if (!pose_play(m, c, clock, p.bones)) p.bones.clear();
            p.frame = gameFrame;
        }
        return p.bones.empty() ? nullptr : &p.bones;
    }
    static uint64_t pose_key(uint32_t m, int c) { return static_cast<uint64_t>(m) << 32 | static_cast<uint32_t>(c); }

    /// The poses game_pose() will be asked for by the props (indices below @p nProps) of gameCand, on several threads.
    void pose_ahead(uint32_t nProps) {
        struct Due { uint32_t m; int c; GamePose* p; };
        std::vector<Due> due;
        for (const Candidate& in : gameCand) {
            if (in.i >= nProps || in.play < 0 || in.turns) continue;
            if (game.state(in.m, in.m < previews.size() ? previews[in.m].get() : nullptr, textures) != GameModelWorld::State::Ready) continue;
            const uint32_t m = swaps.model_of(in.m);
            GamePose& p = gamePoses[pose_key(m, in.play)];
            if (p.frame == gameFrame) continue;
            p.frame = gameFrame;
            due.push_back({m, in.play, &p});
        }
        workers.run(due.size(), [&](size_t k) {
            if (!pose_play(due[k].m, due[k].c, clock, due[k].p->bones)) due[k].p->bones.clear();
        });
    }

    /// Whether chunk @p g is within the far plane and the frustum.
    static bool chunk_in_view(const ChunkGPU& g, const WorldCamera& cam, float farD, const float planes[6][4]) {
        const float dx = g.center[0] - cam.pos[0], dy = g.center[1] - cam.pos[1], dz = g.center[2] - cam.pos[2];
        const float reach = farD + g.radius;
        if (dx * dx + dy * dy + dz * dz > reach * reach) return false;
        for (int p = 0; p < 6; ++p)
            if (planes[p][0] * g.center[0] + planes[p][1] * g.center[1] + planes[p][2] * g.center[2] + planes[p][3] <
                -g.radius)
                return false;
        return true;
    }

    /// The frame's GameDyn values (the bgfx matrices transposed, as scene.cpp writes them).
    void fill_game_frame(GameFrame& gf, const WorldCamera& cam, const Mat4& VP) const {
        auto pm = [](float out[16], const Mat4& m) {
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 4; ++j) out[i * 4 + j] = m.m[j * 4 + i];
        };
        pm(gf.v[static_cast<int>(GameDyn::ViewProjection)], VP);
        pm(gf.v[static_cast<int>(GameDyn::View)], gf.view);
        auto put4 = [&](GameDyn d, const float v[4]) { std::memcpy(gf.v[static_cast<int>(d)], v, 4 * sizeof(float)); };
        float* cp = gf.v[static_cast<int>(GameDyn::CameraPosition)];
        cp[0] = cam.pos[0]; cp[1] = cam.pos[1]; cp[2] = cam.pos[2]; cp[3] = 1;
        // (1/w, 1/h, w, h), as scene.cpp writes it.
        float* sd = gf.v[static_cast<int>(GameDyn::ScreenDims)];
        sd[0] = 1.0f / static_cast<float>(std::max(1, w)); sd[1] = 1.0f / static_cast<float>(std::max(1, h));
        sd[2] = static_cast<float>(w); sd[3] = static_cast<float>(h);
        put4(GameDyn::Time, game_time(clock).data());
        put4(GameDyn::Wind, plantWind.wind);
        put4(GameDyn::WindGust, plantWind.gust);
        gf.seconds = clock;   // UV scroll from the double clock (GameMatWorld::vsScroll)
        gf.scrollUnitSeconds = mat.uvScrollUnitSeconds;
        // Fog: In-game only (Shader keeps the zeros its base uniforms had);
        // the Fog toggle off zeroes it too (game_fog_slot is then -1).
        const int slot = game_fog_slot();
        const GameFog f = game_fog_for_frame(slot >= 0 ? &fog[slot] : nullptr, mat.fog);
        put4(GameDyn::FogColorNearMinusFar, f.nearMinusFar);
        put4(GameDyn::FogColorFar, f.colorFar);
        put4(GameDyn::FogColorHeight, f.colorHeight);
        put4(GameDyn::FogDepthCue, f.depthCue);
        put4(GameDyn::FogParam0, f.param0);
        const float day = world_day_weight(skyTime);
        const float dayWeight[4] = {day, day, day, day};
        put4(GameDyn::TimeOfDay, dayWeight);
    }

    /// Under water with the map's own haze: the far haze stands in for the sky (castlemist's choice).
    bool wet_haze() const { return game_fog_slot() == 3; }

    /// The haze slot the game shaders fog with this frame: In-game only, 1 at
    /// night, 2 at dusk, else 0 (day; also with the sky off), and 3 under water where the
    /// map has a haze for it; -1 when the map has none there or the Fog toggle is off.
    int game_fog_slot() const {
        if (shading != WorldShading::InGame || !mat.fog) return -1;
        const int slot = hour_slot();
        if (inWater && fogHave[3]) return 3;
        return fogHave[slot] ? slot : -1;
    }

    static GameFog haze_fog(const castlemist::model::Extractor::MapHaze& h) {
        GameHaze g;
        std::memcpy(g.nearColor, h.nearColor, sizeof g.nearColor);
        std::memcpy(g.farColor, h.farColor, sizeof g.farColor);
        std::memcpy(g.heightColor, h.heightColor, sizeof g.heightColor);
        std::memcpy(g.distRange, h.distRange, sizeof g.distRange);
        std::memcpy(g.heightRange, h.heightRange, sizeof g.heightRange);
        g.depthCue = h.depthCue;
        return game_fog_uniforms(g);
    }

    /// fog / fogHave / fogNote from the map's own block of @p sky (gw2-sky.md §A.2). surface() mixes the zones in.
    void set_fog(const castlemist::model::Extractor::MapSky& sky) {
        for (size_t k = 0; k < kFogSlots; ++k) {
            fog[k] = GameFog{};
            fogHave[k] = false;
            fogNote[k].clear();
        }
        if (!sky.present) return;
        castlemist::model::Extractor::MapHaze hours[2];
        const auto use = [&](size_t slot, const castlemist::model::Extractor::MapHaze* h) {
            fog[slot] = haze_fog(*h);
            fogHave[slot] = true;
        };
        for (size_t slot = 0; slot < 2; ++slot) {
            if (sky.haze.size() <= slot) continue;
            const castlemist::model::Extractor::MapHaze* h = &sky.haze[slot];
            use(slot, h);
            hours[slot] = *h;
            char b[256];
            std::snprintf(b, sizeof b, "dataGlobal haze[%zu] (distance %.0f..%.0f, height %.0f..%.0f, depthCue %.4g)",
                          slot, h->distRange[0], h->distRange[1], h->heightRange[0], h->heightRange[1],
                          h->depthCue);
            fogNote[slot] = b;
        }
        if (fogHave[0] && fogHave[1]) {
            const castlemist::model::Extractor::MapHaze dusk = mix_haze(hours[0], hours[1], world_day_weight(WorldSkyTime::Dusk));
            use(2, &dusk);
            fogNote[2] = "half of " + fogNote[0] + " and half of " + fogNote[1];
        }
    }

    /// In-game: builds chunk @p ci (index into `chunks`) for its AMAT's game
    /// shaders, once its trace is in (a failed trace: nothing, it keeps the
    /// Materials terrain). Its samples are read back from its TerrainVtx
    /// buffer (positions exact, normals at that buffer's 8 bits per axis).
    void build_terrain_game(size_t ci) {
        ChunkGPU& g = chunks[ci];
        const uint32_t slot = game.terrain_slot(g.src);
        if (game.terrain_built(slot)) return;
        const auto it = terrAmats.find(g.amat);
        if (it == terrAmats.end() || !it->second) return;
        std::vector<float> pos, nrm;
        if (!read_chunk_samples(g, pos, nrm)) pos.clear();   // build_terrain then fails it: Materials terrain
        std::vector<uint32_t> files = g.posFileIds;
        std::vector<ComPtr<ID3D11ShaderResourceView>> over(files.size());
        for (size_t j = 0; j < files.size() && j < g.posRoles.size(); ++j) {
            switch (g.posRoles[j]) {
            case castlemist::world::TerrainTexRole::Blend:   // the page, or its solid colour
                if (g.picker) files[j] = g.picker; else over[j] = g.solid;
                break;
            case castlemist::world::TerrainTexRole::Modx:
                if (g.picker2) files[j] = g.picker2; else over[j] = g.solid2;
                break;
            case castlemist::world::TerrainTexRole::Normal:   // none bound: flat
                if (!files[j]) over[j] = flatNormal;
                break;
            case castlemist::world::TerrainTexRole::Color:    // none bound: weight 0.01 of black (note §1.2)
                if (!files[j]) over[j] = clearTexel;
                break;
            default: break;
            }
        }
        const std::vector<GameTerrainVtx> verts =
            game_terrain_vertices(g.samples, pos, nrm, g.pickerOffset, g.pickerScale, g.groundRepeats[0], g.groundRepeats[1]);
        const auto [ib, count] = chunk_ib(g);
        game.build_terrain(dev.Get(), slot, *it->second, files, over, g.posRoles, verts, ib, count, gameVals, g.flow);
    }

    /// Chunk @p g's samples from its vertex buffer, through a staging copy:
    /// 3 floats each of position and (decoded, renormalised) normal.
    bool read_chunk_samples(const ChunkGPU& g, std::vector<float>& pos, std::vector<float>& nrm) {
        const size_t n = static_cast<size_t>(g.samples) * static_cast<size_t>(g.samples);
        if (!g.vb || n == 0) return false;
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(n * sizeof(TerrainVtx));
        bd.Usage = D3D11_USAGE_STAGING;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Buffer> stage;
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &stage))) return false;
        ctx->CopyResource(stage.Get(), g.vb.Get());
        D3D11_MAPPED_SUBRESOURCE ms{};
        if (FAILED(ctx->Map(stage.Get(), 0, D3D11_MAP_READ, 0, &ms))) return false;
        const TerrainVtx* v = static_cast<const TerrainVtx*>(ms.pData);
        pos.resize(n * 3);
        nrm.resize(n * 3);
        auto dec = [](uint8_t b) { return static_cast<float>(b) / 255.0f * 2.0f - 1.0f; };
        for (size_t k = 0; k < n; ++k) {
            pos[k * 3 + 0] = v[k].px;
            pos[k * 3 + 1] = v[k].py;
            pos[k * 3 + 2] = v[k].pz;
            float q[3] = {dec(v[k].nx), dec(v[k].ny), dec(v[k].nz)};
            const float l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
            for (int c = 0; c < 3; ++c) nrm[k * 3 + c] = l > 1e-6f ? q[c] / l : (c == 2 ? -1.0f : 0.0f);
        }
        ctx->Unmap(stage.Get(), 0);
        return true;
    }

    /// The order gameDraw's opaque submeshes are drawn in, cut into shares of about the same work: first each posed
    /// one that takes a skinned shader, then the others by (model, LOD) and the moment of the clip their materials
    /// are at, so each material binds once for all the instances of a group.
    struct SolidOrder {
        std::vector<uint32_t> posed, grouped;   ///< into gameDraw
        std::vector<size_t> cuts;               ///< of `grouped`: where each share begins, the end last
    };
    static bool same_group(const GameItem& a, const GameItem& b) {
        return a.m == b.m && a.lod == b.lod && a.clip == b.clip && a.clipAt == b.clipAt;
    }
    SolidOrder solid_order(size_t shares) const {
        SolidOrder o;
        const auto key = [](const GameItem& g) { return static_cast<size_t>(g.m) * kGameMaxLods + static_cast<size_t>(std::clamp(g.lod, 0, static_cast<int>(kGameMaxLods) - 1)); };
        std::vector<uint32_t> at(swaps.size() * kGameMaxLods + 1, 0);
        std::vector<uint32_t> rest;
        rest.reserve(gameDraw.size());
        for (uint32_t i = 0; i < gameDraw.size(); ++i) {
            const GameItem& g = gameDraw[i];
            if (g.pose && !game.poses_in_groups(g.m, g.lod)) {
                o.posed.push_back(i);
                continue;
            }
            rest.push_back(i);
            ++at[key(g) + 1];
        }
        for (size_t k = 1; k < at.size(); ++k) at[k] += at[k - 1];
        o.grouped.resize(rest.size());
        for (uint32_t i : rest) o.grouped[at[key(gameDraw[i])]++] = i;
        const auto moment = [&](uint32_t a, uint32_t b) {
            return std::pair(gameDraw[a].clip, gameDraw[a].clipAt) < std::pair(gameDraw[b].clip, gameDraw[b].clipAt);
        };
        for (size_t k = 0, end; k < o.grouped.size(); k = end) {
            bool mixed = false;
            for (end = k + 1; end < o.grouped.size() && key(gameDraw[o.grouped[end]]) == key(gameDraw[o.grouped[k]]); ++end)
                mixed = mixed || !same_group(gameDraw[o.grouped[end]], gameDraw[o.grouped[k]]);
            if (mixed) std::stable_sort(o.grouped.begin() + static_cast<std::ptrdiff_t>(k), o.grouped.begin() + static_cast<std::ptrdiff_t>(end), moment);
        }
        // A group costs about as much as eight more copies.
        const auto begins = [&](size_t k) { return k == 0 || !same_group(gameDraw[o.grouped[k]], gameDraw[o.grouped[k - 1]]); };
        size_t all = o.posed.size() * 8, sum = all;
        for (size_t k = 0; k < o.grouped.size(); ++k) all += begins(k) ? 9 : 1;
        o.cuts.push_back(0);
        for (size_t k = 0; k < o.grouped.size() && o.cuts.size() < shares; ++k) {
            const bool first = begins(k);
            if (first && sum * shares >= all * o.cuts.size()) o.cuts.push_back(k);
            sum += first ? 9 : 1;
        }
        while (o.cuts.size() <= shares) o.cuts.push_back(o.grouped.size());
        return o;
    }

    /// Share @p share of the opaque submeshes. Touches nothing but @p l.
    void list_solid(GameList& l, const SolidOrder& o, size_t share, const GameFrame& f) const {
        l.begin(game, f);
        if (share == 0)
            for (uint32_t i : o.posed) {
                const GameItem& g = gameDraw[i];
                l.set_clip(g.clip, g.clipAt);
                l.posed(g.m, *g.world, *g.pose, false, g.lod);
            }
        std::vector<const Mat4*> worlds;
        std::vector<uint32_t> tints;
        std::vector<const std::vector<float>*> poses;
        for (size_t k = o.cuts[share]; k < o.cuts[share + 1];) {
            const GameItem& first = gameDraw[o.grouped[k]];
            worlds.clear();
            tints.clear();
            poses.clear();
            bool posed = false;
            for (; k < o.cuts[share + 1] && same_group(gameDraw[o.grouped[k]], first); ++k) {
                const GameItem& g = gameDraw[o.grouped[k]];
                worlds.push_back(g.world);
                tints.push_back(g.tint);
                poses.push_back(g.pose);
                posed = posed || g.pose;
            }
            l.set_clip(first.clip, first.clipAt);
            l.group(first.m, worlds, first.lod, &tints, posed ? &poses : nullptr);
        }
    }

    /// The blended submeshes, farthest first. Touches nothing but @p l.
    void list_blended(GameList& l, const GameFrame& f) const {
        l.begin(game, f);
        for (auto it = gameDraw.rbegin(); it != gameDraw.rend(); ++it) {
            if (!game.has_blended(it->m)) continue;
            l.set_clip(it->clip, it->clipAt);
            if (it->pose)
                l.posed(it->m, *it->world, *it->pose, true, it->lod);
            else
                l.one(it->m, *it->world, true, it->lod, it->tint);
        }
    }

    /// The game pass over @p lists. Leaves the terrain state bound again.
    int draw_game(const std::vector<const GameList*>& lists, size_t& tris) {
        game.bind_common(ctx.Get());
        ctx->RSSetState(rs.Get());
        const int draws = game.draw(dev.Get(), ctx.Get(), lists, textures, dss.Get(), dssNoWrite.Get(), tris);
        ID3D11ShaderResourceView* none[16] = {};
        ctx->PSSetShaderResources(0, 16, none);
        bind_terrain_state();
        return draws;
    }

    /// While lost, nothing touches the device (device_lost() semantics).
    bool gpu_ok() const { return dev && !lost; }

    /// Uploads the pending collision (once per set_world). While lost it
    /// stays pending; the owner recreates the view anyway.
    void ensure_collision() {
        if (!colPending || !gpu_ok()) return;
        upload_collision(dev.Get(), colSrc, colMeshes, colInsts);
        hide_open_collision();
        colPending = false;
        colSrc = castlemist::world::Collision{};   // release the CPU copy
        st.collisionMeshes = static_cast<int>(
            std::count_if(colMeshes.begin(), colMeshes.end(), [](const MeshGPU& m) { return m.ok; }));
    }

    /// One quad over [x0,x1] x [y0,y1] at height z, facing up (-Z), with one
    /// identity instance.
    void build_water(float x0, float y0, float x1, float y1, float z) {
        PreparedModel q;
        const float xs[4] = {x0, x1, x0, x1}, ys[4] = {y0, y0, y1, y1};
        for (int k = 0; k < 4; ++k) {
            MapVtx v{};
            v.px = xs[k]; v.py = ys[k]; v.pz = z;
            v.nx = enc_n(0); v.ny = enc_n(0); v.nz = enc_n(-1);
            v.ao = 255;
            q.verts.push_back(v);
        }
        q.indices = {0, 1, 2, 1, 3, 2};
        const float lo[3] = {x0, y0, z}, hi[3] = {x1, y1, z};
        add_water_mesh(q, lo, hi, false);
    }

    void add_water_mesh(PreparedModel& q, const float lo[3], const float hi[3], bool soft) {
        q.lodRanges.emplace_back(0u, static_cast<uint32_t>(q.indices.size()));
        for (int k = 0; k < 3; ++k) q.center[k] = (lo[k] + hi[k]) * 0.5f;
        q.radius = std::max(0.5f * std::hypot(hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]), 1.0f);
        q.ok = true;
        MeshGPU m;
        if (!upload_mesh(dev.Get(), q, m)) return;
        waterMesh.push_back(std::move(m));
        waterSoft.push_back(soft ? 1 : 0);
        InstCPU in;
        in.mesh = static_cast<uint32_t>(waterMesh.size() - 1);
        in.world = identity();
        place(in, waterMesh.back());
        waterInst.push_back(in);
    }

    /// The `watr` chunk's own surfaces beside the plane, each at its height: one mesh with hard edges, one with soft.
    void add_water_surfaces(const castlemist::world::Water& w) {
        for (const bool soft : {false, true}) {
            PreparedModel q;
            float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
            for (const auto& f : w.surfaceShapes) {
                if (!f.ok() || f.softEdge != soft) continue;
                const uint32_t base = static_cast<uint32_t>(q.verts.size());
                for (size_t i = 0; i + 1 < f.points.size(); i += 2) {
                    MapVtx v{};
                    v.px = f.points[i]; v.py = f.points[i + 1]; v.pz = f.z;
                    v.nx = enc_n(0); v.ny = enc_n(0); v.nz = enc_n(-1);
                    v.ao = 255;
                    q.verts.push_back(v);
                }
                for (uint32_t i : f.indices) q.indices.push_back(base + i);
                for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], f.lo[k]), hi[k] = std::max(hi[k], f.hi[k]);
                lo[2] = std::min(lo[2], f.z), hi[2] = std::max(hi[2], f.z);
            }
            if (!q.indices.empty()) add_water_mesh(q, lo, hi, soft);
        }
    }

    /// The height In-game water mirrors at this frame: the nearest water below @p cam that may, as in the game, which
    /// mirrors one at a time. With none below, the nearest of all.
    float mirror_height(const WorldCamera& cam) const {
        float best = 1e30f, at = waterPlaneZ;
        for (const MirrorAt& m : mirrors) {
            float d = std::fabs(m.z - cam.pos[2]) + (cam.pos[2] > m.z ? 1e20f : 0.0f);   // up is -Z
            if (!m.everywhere)
                d = std::hypot(d, std::max({m.lo[0] - cam.pos[0], cam.pos[0] - m.hi[0], 0.0f}),
                               std::max({m.lo[1] - cam.pos[1], cam.pos[1] - m.hi[1], 0.0f}));
            if (d < best) best = d, at = m.z;
        }
        return at;
    }

    /// Uploads @p g as heightSrv (R32_FLOAT, one mip) and keeps its placement.
    void upload_height_grid(HeightGrid& g) {
        heightSrv.Reset();
        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(g.w);
        td.Height = static_cast<UINT>(g.h);
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R32_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA sd{g.z.data(), static_cast<UINT>(g.w) * 4, 0};
        ComPtr<ID3D11Texture2D> t;
        if (SUCCEEDED(dev->CreateTexture2D(&td, &sd, &t))) dev->CreateShaderResourceView(t.Get(), nullptr, &heightSrv);
        g.z.clear();
        g.z.shrink_to_fit();
        heightGrid = std::move(g);
    }

    /// The game counts a water repeat as 32 ground cells: a whole chunk on
    /// most maps, half of one where a chunk has 64 cells a side.
    float water_tile_unit() const { return mat.waterTileUnit * 32.0f / static_cast<float>(std::max(1, waterCells)); }

    /// Whether the water plane draws from its preset this frame (Materials
    /// shading, a preset, the quad uploaded); otherwise the flat sub-project 2 water.
    bool water_from_preset() const {
        return materials_look() && waterHasPreset &&
               std::any_of(waterInst.begin(), waterInst.end(), [](const InstCPU& in) { return in.ready; });
    }

    /// Draws the water plane and the extra surfaces with kWater (call only when water_from_preset()):
    /// alpha-blended, depth-tested, no depth writes. Returns how many were drawn
    /// (inside the far distance and the frustum).
    int draw_water(const float planes[6][4], const WorldCamera& cam, float farD, size_t& tris) {
        int n = 0;
        for (const InstCPU& in : waterInst)
            if (in.ready) n += draw_water_mesh(in, planes, cam, farD, tris);
        return n;
    }
    int draw_water_mesh(const InstCPU& in, const float planes[6][4], const WorldCamera& cam, float farD, size_t& tris) {
        const MeshGPU& m = waterMesh[in.mesh];
        const float dx = in.centerW[0] - cam.pos[0], dy = in.centerW[1] - cam.pos[1], dz = in.centerW[2] - cam.pos[2];
        const float reach = farD + in.reach();
        if (dx * dx + dy * dy + dz * dz > reach * reach) return 0;
        for (int p = 0; p < 6; ++p)
            if (planes[p][0] * in.centerW[0] + planes[p][1] * in.centerW[1] + planes[p][2] * in.centerW[2] +
                    planes[p][3] < -in.reach())
                return 0;

        const castlemist::model::Extractor::MapEnvWater& w = hour_water();
        WaterCB c{};
        const bool hasHeight = heightSrv && heightGrid.w > 0 && heightGrid.h > 0;
        c.heightOrigin[0] = heightGrid.origin[0];
        c.heightOrigin[1] = heightGrid.origin[1];
        c.heightStep[0] = hasHeight ? heightGrid.step[0] : 1.0f;
        c.heightStep[1] = hasHeight ? heightGrid.step[1] : 1.0f;
        c.heightSize[0] = static_cast<float>(std::max(1, heightGrid.w));
        c.heightSize[1] = static_cast<float>(std::max(1, heightGrid.h));
        c.softEdge = waterSoft[in.mesh] ? 1.0f : 0.0f;
        c.depthAtt = w.depthAttenuation;
        water_colour(w.surfaceShallowColor, c.shallow);
        water_colour(w.surfaceDeepColor, c.deep);
        c.shallow[3] = mat.srgbColourTextures ? 1.0f : 0.0f;
        c.deep[3] = w.surfaceFresnel;
        // Each bump's affine map from water_bump_uv: offset at (0, 0), then
        // the x and y axes. The offset is frac'd here (the bump wraps), so float UVs stay
        // precise however long the clock runs.
        const double t = clock;   // Motion off freezes the clock (the window stops advancing it); it does not rewind
        const float unit = water_tile_unit();
        float* M[2] = {c.bumpM0, c.bumpM1};
        for (int k = 0; k < 2; ++k) {
            float o[2], ex[2], ey[2];
            const float ang = water_bump_angle(w.bumpAngle[k], mat.waterBumpAngleDegrees);   // ruling P10
            water_bump_uv(0, 0, w.bumpTile[k], w.bumpSpeed[k], ang, t, unit, o);
            water_bump_uv(1, 0, w.bumpTile[k], 0, ang, 0, unit, ex);
            water_bump_uv(0, 1, w.bumpTile[k], 0, ang, 0, unit, ey);
            M[k][0] = ex[0]; M[k][1] = ey[0];   // u = dot(M.xy, xy)
            M[k][2] = ex[1]; M[k][3] = ey[1];   // v = dot(M.zw, xy)
            c.bumpOff[2 * k + 0] = o[0] - std::floor(o[0]);
            c.bumpOff[2 * k + 1] = o[1] - std::floor(o[1]);
        }
        const int bi = mat.waterBumpTextureIndex;
        const uint32_t bumpId = (bi >= 0 && static_cast<size_t>(bi) < w.textureFileIds.size())
                                    ? w.textureFileIds[static_cast<size_t>(bi)] : 0;
        ID3D11ShaderResourceView* bump = bumpId ? textures.srv(bumpId, false) : nullptr;
        c.bumpAmount = water_bump_strength(w.bumpAmount, mat.waterBumpStrengthScale);   // ruling P10
        c.specPower = mat.waterSpecPower;
        c.hasBump = bump ? 1.0f : 0.0f;   // missing texture: flat N
        c.hasHeight = hasHeight ? 1.0f : 0.0f;
        D3D11_MAPPED_SUBRESOURCE ms;
        if (FAILED(ctx->Map(cbWater.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return 0;
        std::memcpy(ms.pData, &c, sizeof c);
        ctx->Unmap(cbWater.Get(), 0);

        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetInputLayout(ilWater.Get());
        ctx->VSSetShader(vsWater.Get(), nullptr, 0);
        ctx->PSSetShader(psWater.Get(), nullptr, 0);
        ID3D11Buffer* cbs[2] = {cb.Get(), cbWater.Get()};
        ctx->VSSetConstantBuffers(0, 1, cbs);
        ctx->PSSetConstantBuffers(0, 2, cbs);
        ID3D11SamplerState* ss[2] = {sWrap.Get(), sClamp.Get()};
        ctx->PSSetSamplers(0, 2, ss);
        ID3D11ShaderResourceView* srv[2] = {bump, hasHeight ? heightSrv.Get() : nullptr};
        ctx->PSSetShaderResources(0, 2, srv);
        ctx->OMSetBlendState(bsAlpha.Get(), nullptr, 0xffffffff);
        ctx->OMSetDepthStencilState(dssNoWrite.Get(), 0);
        ctx->RSSetState(rs.Get());
        const UINT stride = m.stride, offset = 0;
        ctx->IASetVertexBuffers(0, 1, m.vb.GetAddressOf(), &stride, &offset);
        ctx->IASetIndexBuffer(m.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        const auto [first, count] = m.lodRanges[0];
        ctx->DrawIndexed(count, first, 0);
        tris += count / 3;
        ID3D11ShaderResourceView* none[2] = {};
        ctx->PSSetShaderResources(0, 2, none);
        ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        ctx->OMSetDepthStencilState(dss.Get(), 0);
        return 1;
    }

    const GridIB* grid_ib(int n) {
        auto it = ibs.find(n);
        if (it != ibs.end()) return it->second.ib ? &it->second : nullptr;
        GridIB& g = ibs[n];
        const std::vector<uint32_t> idx = grid_indices(n);
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.ByteWidth = static_cast<UINT>(idx.size() * sizeof(uint32_t));
        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA sd{idx.data(), 0, 0};
        if (FAILED(dev->CreateBuffer(&bd, &sd, &g.ib))) return nullptr;
        g.count = static_cast<UINT>(idx.size());
        return &g;
    }

    void upload_chunk(const castlemist::world::Terrain& t, size_t ci) {
        const castlemist::world::TerrainChunk& c = t.chunks[ci];
        const int n = c.samples;
        if (n < 2 || c.heights.size() != static_cast<size_t>(n) * n) return;
        const std::vector<float> nrm = castlemist::world::chunk_normals(t, ci);
        if (nrm.size() != c.heights.size() * 3) return;

        const float x0 = c.rect[0], y0 = c.rect[1], x1 = c.rect[2], y1 = c.rect[3];
        const float sx = (x1 - x0) / static_cast<float>(n - 1), sy = (y1 - y0) / static_cast<float>(n - 1);
        std::vector<TerrainVtx> v(c.heights.size());
        float zlo = 1e30f, zhi = -1e30f;
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const size_t k = static_cast<size_t>(j) * n + i;
                TerrainVtx& o = v[k];
                o.px = x0 + static_cast<float>(i) * sx;
                o.py = y1 - static_cast<float>(j) * sy;
                o.pz = c.heights[k];
                o.nx = enc_n(nrm[k * 3 + 0]);
                o.ny = enc_n(nrm[k * 3 + 1]);
                o.nz = enc_n(nrm[k * 3 + 2]);
                o.ao = 255;
                o.s = static_cast<uint16_t>(std::lround(65535.0 * i / (n - 1)));
                o.t = static_cast<uint16_t>(std::lround(65535.0 * j / (n - 1)));
                if (std::isfinite(o.pz)) { zlo = std::min(zlo, o.pz); zhi = std::max(zhi, o.pz); }
            }
        if (zlo > zhi) zlo = zhi = 0;
        if (!grid_ib(n)) return;

        ChunkGPU g;
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.ByteWidth = static_cast<UINT>(v.size() * sizeof(TerrainVtx));
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA sd{v.data(), 0, 0};
        if (FAILED(dev->CreateBuffer(&bd, &sd, &g.vb))) return;
        if (!c.holes.empty()) {
            // Hole tiles are not drawn, as CollisionIndex (walking, surface rays) and the exports leave them out.
            const std::vector<uint32_t> idx = castlemist::world::terrain_grid_indices(c);
            g.ownIb = true;
            g.ibCount = static_cast<UINT>(idx.size());
            if (!idx.empty()) {
                D3D11_BUFFER_DESC ibd{};
                ibd.Usage = D3D11_USAGE_IMMUTABLE;
                ibd.ByteWidth = static_cast<UINT>(idx.size() * sizeof(uint32_t));
                ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
                D3D11_SUBRESOURCE_DATA isd{idx.data(), 0, 0};
                if (FAILED(dev->CreateBuffer(&ibd, &isd, &g.ib))) return;
            }
        }
        g.samples = n;
        g.center[0] = (x0 + x1) * 0.5f;
        g.center[1] = (y0 + y1) * 0.5f;
        g.center[2] = (zlo + zhi) * 0.5f;
        const float ex = (x1 - x0) * 0.5f, ey = (y1 - y0) * 0.5f, ez = (zhi - zlo) * 0.5f;
        g.radius = std::sqrt(ex * ex + ey * ey + ez * ez);
        g.src = ci;
        std::memcpy(g.rect, c.rect, sizeof g.rect);
        const castlemist::world::TerrainMaterial& m = c.material;
        g.resolved = m.resolved;
        g.pickerOffset[0] = m.pickerOffset[0];
        g.pickerOffset[1] = m.pickerOffset[1];
        g.pickerScale = m.pickerScale;
        g.groundRepeats[0] = castlemist::world::ground_repeats_of_set(m, 1, mat.groundRepeatsPerChunk);
        g.groundRepeats[1] = castlemist::world::ground_repeats_of_set(m, 2, mat.groundRepeatsPerChunk);
        g.groundRepeats0 = castlemist::world::ground_repeats(m, 0, mat.groundRepeatsPerChunk);
        if (m.hasUvData)
            for (int k = 0; k < 2; ++k)
                if (std::isfinite(m.uvData.translation[k])) g.flow[k] = m.uvData.translation[k];
        g.moves = castlemist::world::ground_moves(m);
        groundMoves = groundMoves || g.moves;
        for (size_t k = 0; k < 4; ++k) {
            g.color[k] = k < m.textureFileIds.size() ? m.textureFileIds[k] : 0;
            g.normal[k] = k < m.normalFileIds.size() ? m.normalFileIds[k] : 0;
        }
        g.picker = m.pickerFileId;
        g.picker2 = m.picker2FileId;
        if (m.resolved && !g.picker) g.solid = texel_srv(m.pickerSolid);
        if (m.resolved && !g.picker2) g.solid2 = texel_srv(m.picker2Solid);
        if (m.resolved && m.materialFileId && !m.texIndexFileIds.empty() &&
            m.texIndexRoles.size() == m.texIndexFileIds.size()) {
            g.amat = m.materialFileId;
            g.posFileIds = m.texIndexFileIds;
            g.posRoles = m.texIndexRoles;
        }
        chunks.push_back(std::move(g));

        if (!hasExtent) {
            lo[0] = std::min(x0, x1); lo[1] = std::min(y0, y1); lo[2] = zlo;
            hi[0] = std::max(x0, x1); hi[1] = std::max(y0, y1); hi[2] = zhi;
            hasExtent = true;
        } else {
            lo[0] = std::min({lo[0], x0, x1}); lo[1] = std::min({lo[1], y0, y1}); lo[2] = std::min(lo[2], zlo);
            hi[0] = std::max({hi[0], x0, x1}); hi[1] = std::max({hi[1], y0, y1}); hi[2] = std::max(hi[2], zhi);
        }
    }

    /// The camera of the picture in the water.
    struct Pond {
        WorldCamera cam;
        Mat4 viewProj;
        float planes[6][4];
        bool clipped = false;
    };
    Pond pond_of(const WorldCamera& cam) const {
        constexpr float kClipBias = 2;   // map units under the surface: no seam at the shore (castlemist's choice)
        const float aspect = static_cast<float>(w) / static_cast<float>(std::max(1, h));
        const float z = mirror_height(cam);
        Pond m;
        m.cam = game_water_mirror(cam, z);
        m.viewProj = world_camera_viewproj(m.cam, aspect);
        frustum_planes(m.viewProj, m.planes);   // culled before the near plane tilts
        m.clipped = game_water_oblique(m.viewProj, m.cam, aspect, z, kClipBias);
        return m;
    }
    /// How its props are drawn: the Materials look.
    PropMatPipeline pond_pipeline(ID3D11BlendState* const* blendOf) const {
        const InstPipeline pl{ilInst.Get(), vsInst.Get(), psInst.Get(), bsAlpha.Get(), dssNoWrite.Get(), dss.Get()};
        PropMatPipeline pm{pl,      ilProp.Get(), vsProp.Get(), psProp.Get(), sWrap.Get(),
                                 blendOf, &textures,    mat.srgbColourTextures,
                                 clock, mat.uvScrollUnitSeconds, nullptr,
                                 ilPropLayers.Get(), vsPropLayers.Get(), psPropLayers.Get()};
        pm.plants = plants_of(false);
        return pm;
    }
    /// The props in it, into reflBatch. Touches nothing else but reflSkip and what the materials keep
    /// (PropMatGPU::look), so it is waited for before any other props of the Materials look are drawn.
    void cull_pond(const Pond& pond, float farD) {
        reflBatch.clear();
        reflSkip.assign(props.size(), 0);
        for (size_t i = 0; i < props.size(); ++i) {
            const uint32_t src = props[i].source;
            if (src < propNoReflect.size() && propNoReflect[src]) reflSkip[i] = 1;
            // What moves is not in the mirror; what only rests is, as its file has it (castlemist's choice).
            if (props[i].turns || (props[i].clip >= 0 && !props[i].rests)) reflSkip[i] = 1;
        }
        reflBatch.cull_into(props, models, kPropTint, 1.0f, pond.cam, farD, pond.planes, CullSkin::All, &reflSkip);
        reflBatch.gather(pond_pipeline(nullptr), 1);
    }

    /// Clears, culls and draws into the back buffer (no Present).
    /// In-game water's reflection (map-game-look-plan.md §7): what lies above
    /// the water seen from game_water_mirror(cam), clipped at the plane
    /// (game_water_oblique), into reflRtv: the sky, the Materials terrain and
    /// the static props in the Materials look, less those flagged
    /// NO_REFLECTION (prop flags bit 12). Foliage, animated props, collision
    /// and the game shaders stay out (castlemist's choice, for the frame
    /// time). @p c is the frame's WorldCB, @p culling cull_pond() at work; the main target, its viewport and
    /// @p c are bound again after. Returns draw calls.
    int draw_water_reflection(const WorldCB& c, const Pond& pond, float farD, const SkyGPU* sky, FrameWorkers::Job& culling) {
        const WorldCamera& mc = pond.cam;
        int draws = 0;
        ctx->OMSetRenderTargets(1, reflRtv.GetAddressOf(), reflDsv.Get());
        const D3D11_VIEWPORT rv{0, 0, static_cast<float>(reflW), static_cast<float>(reflH), 0, 1};
        ctx->RSSetViewports(1, &rv);
        ctx->ClearRenderTargetView(reflRtv.Get(), kClear);
        ctx->ClearDepthStencilView(reflDsv.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
        WorldCB rc = c;
        rc.viewProj = pond.viewProj;
        for (int k = 0; k < 3; ++k) rc.camPos[k] = mc.pos[k];
        upload_world_cb(rc);
        if (sky) {
            draw_sky(*sky, mc);
            ++draws;
        }
        bind_terrain_state();
        if (pond.clipped && layers[static_cast<int>(WorldLayer::Terrain)]) {
            int cur = -1;
            for (const ChunkGPU& g : chunks) {
                if (!chunk_in_view(g, mc, farD, pond.planes)) continue;
                const bool tex = chunk_textured(g);
                if (cur != static_cast<int>(tex)) {
                    use_terrain_pipeline(tex);
                    cur = static_cast<int>(tex);
                }
                if (tex) bind_chunk_material(g, false);
                draw_chunk(g);
                ++draws;
            }
            if (cur == 1) unbind_terrain_textures();
        }
        if (pond.clipped && props_on()) {
            culling.wait();
            if (reflBatch.upload(dev.Get(), ctx.Get())) {
                ID3D11BlendState* blendOf[static_cast<int>(WorldAlpha::Count)];
                for (int k = 0; k < static_cast<int>(WorldAlpha::Count); ++k) blendOf[k] = bsProp[k].Get();
                const PropMatPipeline pm = pond_pipeline(blendOf);
                size_t tris = 0;
                int untextured = 0;
                draws += reflBatch.draw_materials(ctx.Get(), pm, 1, tris, untextured);
            }
        }
        ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
        const D3D11_VIEWPORT vp{0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
        ctx->RSSetViewports(1, &vp);
        upload_world_cb(c);
        bind_terrain_state();
        return draws;
    }

    /// In-game water (map-game-look-plan.md §7), where the game draws it:
    /// after the opaque surfaces, before the blended ones: copy_scene_for_water()
    /// first, then the water mesh draws with its game material, the
    /// reflection (role 46) and ScreenDims = (1/w, 1/h, near, far). Returns
    /// draw calls.
    int draw_game_water(const GameFrame& gf, float farD, size_t& tris) {
        GameFrame wf = gf;
        game_water_screen_dims(w, h, farD, wf.v[static_cast<int>(GameDyn::ScreenDims)]);
        const GameWaterUniforms u = game_water_uniforms(hour_water(), clock, water_tile_unit(), mat.waterBumpAngleDegrees);
        const int n = game.draw_water(dev.Get(), ctx.Get(), wf, u, linDepthSrv.Get(), sceneCopySrv.Get(), reflSrv.Get(),
                                      textures, dss.Get(), dssNoWrite.Get(), tris);
        bind_terrain_state();
        return n;
    }

    /// The rivers (world_rivers.h), after the sea. @p gf: the game's own shaders, for those that are ready.
    int draw_rivers(const GameFrame* gf, const WorldCamera& cam, const float planes[6][4], float farD, size_t& tris) {
        WorldRivers::Frame f;
        f.look = gf ? WorldRivers::Look::Game : materials_look() ? WorldRivers::Look::Materials : WorldRivers::Look::Flat;
        f.dev = dev.Get(); f.ctx = ctx.Get(); f.worldCb = cb.Get();
        f.wrap = sWrap.Get(); f.clamp = sClamp.Get(); f.rs = rs.Get();
        f.blend = bsAlpha.Get(); f.dss = dss.Get(); f.dssNoWrite = dssNoWrite.Get();
        f.textures = &textures; f.planes = planes; f.camPos = cam.pos; f.farD = farD; f.clock = clock;
        f.srgb = mat.srgbColourTextures;
        GameFrame wf;
        if (gf) {
            wf = *gf;
            game_water_screen_dims(w, h, farD, wf.v[static_cast<int>(GameDyn::ScreenDims)]);
            f.game = &wf;
            f.light = &game;
            f.sceneDepth = linDepthSrv.Get();
            f.sceneColour = sceneCopySrv.Get();
        }
        const int n = rivers.draw(f, tris);
        bind_terrain_state();
        return n;
    }

    /// What the game's water shaders see behind the water: the frame so far
    /// is copied (alpha cleared first: PS 3 reads it as a stencil id) for the
    /// refraction (role 36), the depth buffer resolved to view depth / far
    /// (role 35). False when the target cannot be read.
    bool copy_scene_for_water(float farD) {
        ComPtr<ID3D11Resource> back;
        rtv->GetResource(&back);
        if (!back) return false;
        ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vsResolve.Get(), nullptr, 0);
        ctx->PSSetShader(psZeroAlpha.Get(), nullptr, 0);
        ctx->OMSetBlendState(bsAlphaOnly.Get(), nullptr, 0xffffffff);
        ctx->OMSetDepthStencilState(dssOff.Get(), 0);
        ctx->RSSetState(rs.Get());
        ctx->Draw(3, 0);
        ctx->CopyResource(sceneCopy.Get(), back.Get());
        const float nf[4] = {world_camera_near(farD), farD, 0, 0};
        D3D11_MAPPED_SUBRESOURCE ms;
        if (SUCCEEDED(ctx->Map(cbResolve.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
            std::memcpy(ms.pData, nf, sizeof nf);
            ctx->Unmap(cbResolve.Get(), 0);
        }
        ctx->OMSetRenderTargets(1, linDepthRtv.GetAddressOf(), nullptr);
        ctx->PSSetShader(psLinDepth.Get(), nullptr, 0);
        ctx->PSSetConstantBuffers(0, 1, cbResolve.GetAddressOf());
        ctx->PSSetShaderResources(0, 1, depthSrv.GetAddressOf());
        ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        ctx->Draw(3, 0);
        ID3D11ShaderResourceView* none = nullptr;
        ctx->PSSetShaderResources(0, 1, &none);
        ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
        return true;
    }

    /// set_world: focus_water's shore from the height grid @p g before it
    /// is uploaded (see WorldView::focus_water).
    void find_water_focus(const HeightGrid& g, const castlemist::world::WorldScene& s) {
        constexpr float kCell = 8000;
        struct Cell { int wet = 0, all = 0, props = 0; double wx = 0, wy = 0, dx = 0, dy = 0; };
        std::map<std::pair<int, int>, Cell> cells;
        auto key = [&](float x, float y) {
            return std::make_pair(static_cast<int>(std::floor(x / kCell)), static_cast<int>(std::floor(y / kCell)));
        };
        for (int j = 0; j < g.h; ++j)
            for (int i = 0; i < g.w; ++i) {
                const float z = g.z[static_cast<size_t>(j) * g.w + i];
                if (!std::isfinite(z)) continue;
                const float x = g.origin[0] + static_cast<float>(i) * g.step[0];
                const float y = g.origin[1] - static_cast<float>(j) * g.step[1];
                Cell& c = cells[key(x, y)];
                ++c.all;
                if (z > waterPlaneZ) { ++c.wet; c.wx += x; c.wy += y; }   // up is -Z
                else { c.dx += x; c.dy += y; }
            }
        for (const auto& p : s.props) {
            auto it = cells.find(key(p.world[12], p.world[13]));
            if (it != cells.end()) ++it->second.props;
        }
        double best = 0;
        for (const auto& [k, c] : cells) {
            if (c.all < 16 || c.wet == 0 || c.wet == c.all) continue;
            const double f = static_cast<double>(c.wet) / c.all;
            const double score = 4 * f * (1 - f) + 0.25 * std::min(1.0, c.props / 200.0);
            if (score <= best) continue;
            best = score;
            waterFocus[0] = static_cast<float>(c.wx / c.wet);
            waterFocus[1] = static_cast<float>(c.wy / c.wet);
            waterFocus[2] = waterPlaneZ;
            waterFocusFrom[0] = static_cast<float>(c.dx / (c.all - c.wet));
            waterFocusFrom[1] = static_cast<float>(c.dy / (c.all - c.wet));
            hasWaterFocus = true;
        }
    }

    /// The chosen model's placements once more, in green, over the finished frame
    /// (set_highlight): one pass that works for every look, as it depends on none of them.
    /// @p pm and @p sk are the frame's own prop pipelines. Returns the draw calls.
    int draw_highlight(const WorldCB& c, const WorldCamera& cam, float farD, const float planes[6][4],
                       const PropMatPipeline& pm, const PropMatPipeline& sk, size_t& tris) {
        st.highlighted = 0;
        if (static_cast<size_t>(pickModel) >= instOf.size()) return 0;
        pickRest.clear();
        pickOne.clear();
        for (uint32_t pi : instOf[static_cast<size_t>(pickModel)])
        {
            const bool one = static_cast<int>(props[pi].source) == pickProp;
            if (!one && !shown.shows(props[pi].source)) continue;   // not on the map now: only the one that was asked for
            std::vector<InstCPU>& to = one ? pickOne : pickRest;
            to.push_back(props[pi]);
            to.back().hide = false;   // green shows with its layer off too
        }
        const bool mats = materials_look();
        pickBatch.clear();
        pickSkinBatch.clear();
        const CullSkin still = mats ? CullSkin::Static : CullSkin::All;
        int n = pickBatch.cull_into(pickRest, models, kPickTint, 1.0f, cam, farD, planes, still) +
                pickBatch.cull_into(pickOne, models, kPickOneTint, 1.0f, cam, farD, planes, still);
        if (mats)
            n += pickSkinBatch.cull_into(pickRest, models, kPickTint, 1.0f, cam, farD, planes, CullSkin::Skinned) +
                 pickSkinBatch.cull_into(pickOne, models, kPickOneTint, 1.0f, cam, farD, planes, CullSkin::Skinned);
        st.highlighted = n;
        if (n == 0) return 0;
        upload_world_cb(c);   // the game passes bind buffers of their own
        bind_terrain_state();
        ctx->RSSetState(rsPick.Get());
        int draws = 0, untextured = 0;
        PropMatPipeline p = pm;
        p.ao.ps = psPickAo.Get();
        p.ps = psPick.Get();
        p.psLayers = nullptr;   // green over all: the diffuse's shape is enough
        if (!mats) {
            draws += pickBatch.draw(dev.Get(), ctx.Get(), p.ao, tris);
        } else {
            if (pickBatch.upload(dev.Get(), ctx.Get()))
                for (int pass : {1, 2}) draws += pickBatch.draw_materials(ctx.Get(), p, pass, tris, untextured);
            if (pose_skinned(pickSkinBatch, pm.time) && pickSkinBatch.upload(dev.Get(), ctx.Get())) {
                PropMatPipeline s = sk;
                s.ao.ps = psPickSkinAo.Get();
                s.ps = psPickSkin.Get();
                s.psLayers = nullptr;
                ctx->VSSetShaderResources(1, 1, paletteSrv.GetAddressOf());
                for (int pass : {1, 2}) draws += pickSkinBatch.draw_materials(ctx.Get(), s, pass, tris, untextured);
                ID3D11ShaderResourceView* none = nullptr;
                ctx->VSSetShaderResources(1, 1, &none);
                ID3D11Buffer* noVb = nullptr;
                const UINT zero = 0;
                ctx->IASetVertexBuffers(2, 1, &noVb, &zero, &zero);
            }
        }
        ctx->RSSetState(rs.Get());
        return draws;
    }

    /// GW2_MAPWIN_PARTS: what each part of @p frames frames costs, as a table added to the file @p to.
    void bench_parts(const WorldCamera& cam, int frames, float wallMs, const std::string& to) {
        std::vector<std::vector<WorldTimes::Part>> seen, work;
        WorldBallast ballast;
        times.turn(true);
        for (int i = 0; i < 2 * frames; ++i) {
            const bool busy = i % 2 != 0;
            if (motion) clock += 1.0 / 60;
            if (busy && !ballast.queue(dev.Get(), ctx.Get(), wallMs * 1.5f + 10)) break;
            draw(cam);
            ctx->Flush();
            if (auto parts = times.read(); !parts.empty()) (busy ? work : seen).push_back(std::move(parts));
        }
        times.turn(false);
        ++partTables;
        std::ofstream(to, std::ios::app) << w << "x" << h << ", " << frames << " frames, " << st.draws << " draws, plants "
                                         << (layers[static_cast<int>(WorldLayer::Foliage)] ? "on" : "off") << "\n"
                                         << world_times_table(seen, work, static_cast<uint64_t>(w) * static_cast<uint64_t>(h)) << "\n";
    }

    void draw(const WorldCamera& cam) {
        LARGE_INTEGER t0, t1;
        QueryPerformanceCounter(&t0);

        times.begin(dev.Get(), ctx.Get(), &game.counts, "choose");
        ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
        D3D11_VIEWPORT vp{0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
        ctx->RSSetViewports(1, &vp);
        // As the client: at once below the water's height, and back as soon as the camera is over it.
        inWater = shading == WorldShading::InGame && layers[static_cast<int>(WorldLayer::Water)] && waterBody.contains(cam.pos);
        if (materials_look()) look_around(cam.pos);
        feel_wind(cam);
        float back[4] = {kClear[0], kClear[1], kClear[2], kClear[3]};
        if (wet_haze()) std::copy_n(fog[game_fog_slot()].colorFar, 3, back);
        ctx->ClearRenderTargetView(rtv.Get(), back);
        ctx->ClearDepthStencilView(dsv.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

        const float farD = std::max(cam.farDist, 1.0f);
        const Mat4 VP = world_camera_viewproj(cam, static_cast<float>(w) / static_cast<float>(std::max(1, h)));
        float planes[6][4];
        frustum_planes(VP, planes);

        // Shader: pick the game-drawn props first, so the light pre-pass (its
        // own targets and this depth buffer, cleared again after it) can run
        // before anything of the frame is drawn.
        stepsDrawn = 0;
        const bool moves = motion && !still && (st.animated > 0 || st.plantsMoved > 0);   // so the next frame comes by itself
        if (std::exchange(stepsTimed, steps()) != steps()) stepClock.restart();
        {
            WorldLiveShadows::Frame lf{.dev = dev.Get(), .ctx = ctx.Get(), .cam = &cam, .w = w, .h = h, .on = (steps() & kStepLive) != 0,
                                       .influence = hour_shadow_influence(), .clock = clock, .every = still || benching || !swap};
            sun_now(lf.sun);
            const bool whole = liveShadows.begin(lf);   // a frame that costs less is not what the card is measured by
            if (steps() && whole && !benching && !still) stepClock.begin(dev.Get(), ctx.Get());
        }
        st.liveCasters = st.liveDraws = 0;
        st.lampShadows = st.lampCasters = st.lampPictures = st.lampDraws = 0;
        st.liveMs = 0;
        st.shaderInstances = st.shaderDraws = 0;
        st.shaderPending = st.shaderNoShader = st.shaderAnimated = st.shaderCapped = st.shaderSkinned = 0;
        st.billboards = st.springs = st.plantsMoved = 0;
        {
            float blows[3];
            for (int k = 0; k < 3; ++k) blows[k] = windNow.dir[k] * (windNow.speed + windNow.gust);
            billboards.begin_frame(cam, clock, blows);
        }
        st.foliageVisible = st.foliageDraws = st.foliageKtris = st.foliageTiles = st.foliageCapped = 0;
        st.shaderFoliage = 0;
        st.foliageCullMs = 0;
        st.highlighted = 0;
        const bool gameProps = world_shading_uses_game(shading) && props_on();
        // In-game: the terrain chunks in view whose game material is ready
        // draw with it (and go into the light pre-pass); the rest keep the
        // Materials terrain, counted.
        const bool gameTerrain = shading == WorldShading::InGame && layers[static_cast<int>(WorldLayer::Terrain)];
        st.terrainGame = st.terrainGameFallback = 0;
        terrGame.clear();
        std::vector<uint8_t> chunkGame(chunks.size(), 0);
        if (gameTerrain) {
            for (uint32_t ci = 0; ci < chunks.size(); ++ci) {
                const ChunkGPU& g = chunks[ci];
                if (!chunk_in_view(g, cam, farD, planes) || chunk_ib(g).second == 0) continue;
                if (game.terrain_state(game.terrain_slot(g.src), textures) == GameModelWorld::State::Ready) {
                    terrGame.push_back(ci);
                    chunkGame[ci] = 1;
                } else {
                    ++st.terrainGameFallback;
                }
            }
            st.terrainGame = static_cast<int>(terrGame.size());
        }
        // In-game water: the preset's game material once it is Ready and the
        // targets it samples exist; otherwise the Materials preset water.
        st.waterGame = st.waterReflDraws = 0;
        const GameModelWorld::State waterState = game.water_state(textures);
        st.waterGameState = !waterGameGiven ? 0
                            : (waterGameFailed || waterState == GameModelWorld::State::NoShader) ? 3
                            : waterState == GameModelWorld::State::Ready ? 2 : 1;
        const bool gameWater = shading == WorldShading::InGame && mat.inGameWater && layers[static_cast<int>(WorldLayer::Water)] &&
                               waterHasPreset && waterState == GameModelWorld::State::Ready && ensure_water_targets();
        const bool showRivers = layers[static_cast<int>(WorldLayer::Water)] && !rivers.empty();
        const bool gameRivers = showRivers && shading == WorldShading::InGame && mat.inGameWater && rivers.any_game() && ensure_water_targets();
        st.waterMB = static_cast<float>(rivers.bytes() + game.water_bytes() + (waterTargetsOk ? waterTargetBytes : 0)) / (1024.0f * 1024.0f);
        // Foliage (spec D6 "Cull"): tiles, then instances by fade and sphere,
        // capped nearest tile first. Culled before the light pre-pass, which
        // In-game's game-drawn foliage joins.
        const bool folOn = layers[static_cast<int>(WorldLayer::Foliage)] && fol;
        const bool gameFol = folOn && shading == WorldShading::InGame;
        FoliageCullStats fst;
        st.shaderFoliageGame = st.shaderFoliageFading = st.shaderFoliagePending = st.shaderFoliageNoShader = 0;
        gameDraw.clear();
        gameProps_ = 0;
        if (folOn) {
            LARGE_INTEGER f0, f1;
            QueryPerformanceCounter(&f0);
            foliage_cull(*fol, cam.pos, planes, folScale * folQuality, folShow == FoliageShow::Colliders,
                         kFoliageMaxVisible, folVis, fst);
            QueryPerformanceCounter(&f1);
            if (freq.QuadPart)
                st.foliageCullMs = static_cast<float>(1000.0 * static_cast<double>(f1.QuadPart - f0.QuadPart) /
                                                      static_cast<double>(freq.QuadPart));
        }
        {
            WorldLights::Frame lf;
            lf.dev = dev.Get(); lf.ctx = ctx.Get(); lf.cam = &cam; lf.planes = planes; lf.w = w; lf.h = h; lf.clock = clock;
            lf.on = lamps_on() && materials_look(); lf.props = props_on();
            lf.day = world_day_weight(skyTime);
            lf.now = now();
            lf.baked = shading != WorldShading::InGame;   // there the volume lights hold their light
            lf.ahead = looked_at(cam);
            lf.still = still;
            lf.textures = &textures;
            lf.shades = (steps() & kStepLamps) && lampShadows.create(dev.Get());
            lights.begin(lf);
            lampShadows.begin(ctx.Get(), lights.shades(), moves);
            st.lampShadows = lampShadows.lamps();
        }
        shadows.begin({.dev = dev.Get(), .ctx = ctx.Get(), .cam = &cam, .h = h, .lit = materials_look(), .influence = hour_shadow_influence(),
                       .all = !swap});   // off screen nobody says that another frame follows
        WorldActors::Frame af;
        GameFrame actorFrame;
        const bool withActors = world_shading_uses_game(shading) && actors.any();
        if (withActors) {
            actorFrame.view = world_camera_view(cam);
            actorFrame.viewProj = VP;
            fill_game_frame(actorFrame, cam, VP);
            const WorldTimeLight* hour = hour_light();
            if (hour) actorFrame.set_hour_light(hour->vals);
            af = {dev.Get(), ctx.Get(), rtv.Get(), dsv.Get(), cb.Get(), &textures, &mat, rs.Get(), dss.Get(), dssNoWrite.Get(),
                  &actorFrame, hour ? &hour->vals : &gameVals, &cam, w, h, clock};
            actors.place(af);
        }
        const bool together = withActors && shading == WorldShading::InGame && actors.lit_with_map();
        // The boxes of light and the lamps, over a light buffer that has the sun.
        const auto add_lamps = [&](const WorldGamePass& to, ID3D11ShaderResourceView* depth, bool gloss) {
            if (lamps_on() && shading == WorldShading::InGame && volumes.known()) {
                WorldVolumeLights::Frame vf;
                vf.dev = dev.Get(); vf.ctx = ctx.Get(); vf.cam = &cam; vf.planes = planes; vf.w = w; vf.h = h;
                vf.day = world_day_weight(skyTime); vf.now = now(); vf.still = still;
                place_looked_at(cam, vf.at);
                vf.target = to.light_target(); vf.normals = to.light_normals(); vf.depth = depth;
                vf.encode = to.light_encode();
                volumes.draw(vf);
            }
            lampShadows.bind_sampler(ctx.Get());
            lights.add_to_light_buffer(ctx.Get(), to.light_target(), to.light_normals(), depth, to.light_encode(), gloss);
        };
        GameFrame gf;
        // What the jobs read, then the jobs: gone in the other order, each waited for.
        std::vector<WorldGamePass::PrepassInst> li;
        GameList::Order normalOrder, standInOrder;
        SolidOrder solidOrder;
        Pond pond;
        int staticShown = 0, skinnedShown = 0;
        std::array<FrameWorkers::Job, kMaxShares> normalJobs, solidJobs;
        FrameWorkers::Job blendedJob, pondJob, staticJob, skinnedJob;
        CasterJobs casterJobs;
        const size_t shares = std::min(FrameWorkers::hands(), kMaxShares);
        game.clear_light();
        // The rest of the picture's lists, in the order they are drawn in; once gf and gameDraw are as they stay.
        const bool matProps = materials_look();
        bool handed = false;
        const bool mirrored = gameWater && game.water_in_view(planes);   // else nobody sees the picture in the water
        const auto hand_over = [&] {
            if (std::exchange(handed, true)) return;
            if (mirrored) {
                pond = pond_of(cam);
                if (pond.clipped && props_on()) pondJob = workers.post([&] { cull_pond(pond, farD); });
            }
            propBatch.clear();
            skinBatch.clear();
            if (matProps && props_on()) {
                const std::vector<uint8_t>* skip = gameProps ? &gameSkip : nullptr;
                staticJob = workers.post([&, skip] {
                    staticShown = propBatch.cull_into(props, models, kPropTint, 1.0f, cam, farD, planes, CullSkin::Static, skip);
                });
                skinnedJob = workers.post([&, skip] {
                    skinnedShown = skinBatch.cull_into(props, models, kPropTint, 1.0f, cam, farD, planes, CullSkin::Skinned, skip);
                });
            }
            if (!gameDraw.empty()) {
                solidOrder = solid_order(shares);
                for (size_t k = 0; k < shares; ++k)
                    solidJobs[k] = workers.post([&, k] { list_solid(solidLists[k], solidOrder, k, gf); });
                blendedJob = workers.post([&] { list_blended(blendedList, gf); });
            }
        };
        if (gameProps || gameFol) select_game(cam, planes, gameProps, gameFol);
        find_casters(cam, casterJobs);
        if (gameProps || gameTerrain || gameFol || gameWater || gameRivers || together) {
            gf.view = world_camera_view(cam);
            gf.viewProj = VP;
            fill_game_frame(gf, cam, VP);
            const WorldTimeLight* hour = hour_light();
            if (hour) gf.set_hour_light(hour->vals);
            const GameVals& vals = hour ? hour->vals : gameVals;
            gf.set_shadow(shadows.moments(), shadows.rows(), vals, hour_shadow_influence());
            if (mirrorOn) actorFrame.mirror = gf.mirror = mirror.frame(dev.Get(), ctx.Get(), env, cam.pos, world_day_weight(skyTime), now());
            game.begin_frame(gf);
            std::vector<WorldGamePass::PrepassInst> wet;
            if (gameRivers) {
                WorldRivers::Frame rf;
                rf.planes = planes, rf.camPos = cam.pos, rf.farD = farD;
                rivers.add_to_prepass(rf, wet);
            }
            if (!gameDraw.empty() || !terrGame.empty() || !wet.empty() || together) {
                // The game's frame order (gw2-frame-pass-order.md): every
                // surface the game shaders draw goes into the normal prepass
                // that feeds their light buffer, terrain included.
                li.reserve(gameDraw.size() + terrGame.size() + wet.size());
                for (uint32_t ci : terrGame) li.push_back({game.terrain_slot(chunks[ci].src), &kIdentityWorld, 0});
                const float tiny = kTinyPixels * 2 * std::tan(0.5f * cam.fovY) / static_cast<float>(h);
                for (const GameItem& g : gameDraw)
                    li.push_back({g.m, g.world, g.lod, g.pose, nullptr, g.radius > 0 && g.radius * g.radius < g.d2 * tiny * tiny});
                li.insert(li.end(), wet.begin(), wet.end());
                stepClock.mark(ctx.Get());
                const bool own = lights_shine();
                if (own) game.settle_normals(li, textures);
                const auto normals = own ? GameList::Normals::Own : GameList::Normals::Vertex;
                normalOrder = GameList::prepass_order(game, li, shares, normals);
                if (own) standInOrder = GameList::prepass_order(game, li, shares, GameList::Normals::StandIn);
                for (size_t k = 0; k < shares; ++k)
                    normalJobs[k] = workers.post([&, k, own, normals] {
                        normalLists[k].begin(game, gf);
                        normalLists[k].normals(li, normalOrder, k, normals);
                        if (!own) return;
                        standInLists[k].begin(game, gf);
                        standInLists[k].normals(li, standInOrder, k, GameList::Normals::StandIn);
                    });
                hand_over();
                times.mark("live shadows");
                cast_shadows(cam, casterJobs);
                times.mark("prepass");
                std::vector<const GameList*> lists, standIns;
                for (size_t k = 0; k < shares; ++k) {
                    normalJobs[k].wait();
                    lists.push_back(&normalLists[k]);
                    if (own) standIns.push_back(&standInLists[k]);
                }
                if (!light_steps(cam, own, lists, standIns, vals, together ? &af : nullptr)) {
                    if (own) game.light_prepass(ctx.Get(), li, dsv.Get(), dss.Get(), rs.Get(), textures, vals, w, h);
                    else game.light_prepass(ctx.Get(), lists, dsv.Get(), dss.Get(), rs.Get(), textures, vals, w, h);
                    darken_sun(cam, vals);
                }
                stepClock.mark(ctx.Get());
                st.plantsMoved += game.plants_moved();
                times.mark("light");
                add_lamps(game, depthSrv.Get(), (stepsDrawn & kStepShine) != 0);
                ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
                ctx->RSSetViewports(1, &vp);
                ctx->ClearDepthStencilView(dsv.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
            }
        }

        hand_over();

        times.mark("other");
        if (shadows_wait()) {   // nothing is on the game's shaders
            cast_shadows(cam, casterJobs);
            ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
            ctx->RSSetViewports(1, &vp);
        }

        if (withActors) {
            af.steps = live_steps();
            if (together) {
                af.steps |= steps() & (kStepCorners | kStepLift | kStepShine);
                af.corners = mix_corners(env, parts, world_day_weight(skyTime), inWater);
                af.lamps = add_lamps;
            }
            af.live = &liveShadows;
            af.depth = depthSrv.Get();
            actors.prepare(af);
            ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
            ctx->RSSetViewports(1, &vp);
            ctx->ClearDepthStencilView(dsv.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
        }

        const bool plainBodies = !withActors && bodies.any();
        const auto body_frame = [&] {
            return ActorLayer::Frame{dev.Get(), ctx.Get(), cb.Get(), &textures, &mat, clock, shading == WorldShading::Geometry};
        };

        WorldCB c{};
        c.viewProj = VP;
        const Vec3 sun = norm({sunDir[0], sunDir[1], sunDir[2]});
        c.sunDir[0] = sun.x; c.sunDir[1] = sun.y; c.sunDir[2] = sun.z;
        // The old mesh-only map view's budget: sun up to ~0.55, ambient ~0.30.
        for (int k = 0; k < 3; ++k) c.sunCol[k] = sunColor[k] * 0.55f;
        c.skyCol[0] = fillColor[0] * 0.26f; c.skyCol[1] = fillColor[1] * 0.28f; c.skyCol[2] = fillColor[2] * 0.32f;
        c.groundCol[0] = 0.07f; c.groundCol[1] = 0.065f; c.groundCol[2] = 0.06f;
        // With a sky, distant ground fades into the sky's horizon instead of
        // the flat clear colour (the sky pass is drawn first, below).
        const SkyGPU* sky = current_sky();
        look_up(sky);
        st.skyMode = sky ? sky->mode : -1;
        for (int k = 0; k < 3; ++k) c.fogCol[k] = sky ? sky->horizonLinear[k] : kClear[k];
        if (sky && sky_here(*sky)) {
            horizon_of(*sky, c.fogCol);
            for (int k = 0; k < 3; ++k) c.fogCol[k] = std::pow(c.fogCol[k], 2.2f);
        }
        c.exposure = 1.0f;
        c.aoStrength = 1.0f;
        // farDist is both the cull distance and the far plane here; the fog
        // ramp keeps the fly view's ratio to the cull distance.
        c.fogStart = farD * 0.55f;
        c.fogEnd = farD;
        // In-game: the Materials fallbacks fog in the game shaders' haze
        // (FogColorFar, a linear ramp through its half-way point).
        if (const int fs = game_fog_slot(); fs >= 0 && game_fog_linear_ramp(fog[fs], c.fogStart, c.fogEnd))
            for (int k = 0; k < 3; ++k) c.fogCol[k] = std::pow(std::clamp(fog[fs].colorFar[k], 0.0f, 1.0f), 2.2f);
        // The Fog toggle off: no distance fog in any look (the water's
        // reflection pass takes this buffer too).
        if (!mat.fog) world_fog_ramp_off(c.fogStart, c.fogEnd);
        for (int k = 0; k < 3; ++k) c.camPos[k] = cam.pos[k];
        for (int k = 0; k < 3; ++k) c.albedo[k] = kTerrainTint[k];
        // The textured shaders' light: the measured calibration for textured
        // game materials (game_material.cpp's rig, via detail/light_calib.h).
        // The AO look's budget above is tuned for a constant 0.78 albedo and
        // left real textures about 2x too dark (ruling P6).
        calibrated_light(sunColor, sunIntensity, fillColor, fillIntensity, 1.0f, c.matSunCol, c.matSkyCol);
        if (const WorldTimeLight* hour = hour_light()) {
            const float plain[3] = {0.26f, 0.28f, 0.32f};   // skyCol's shares, above
            for (int k = 0; k < 3; ++k) {
                c.sunDir[k] = hour->sunDir[k];
                c.sunCol[k] = hour->sunColor[k] * 0.55f * hour->sunScale;
                c.skyCol[k] = hour->fillColor[k] * plain[k] * hour->ambientScale;
                c.groundCol[k] *= hour->ambientScale;
                c.matSunCol[k] = hour->sun[k];
                c.matSkyCol[k] = hour->ambient[k];
            }
        }
        lights.bind(ctx.Get(), false);   // the picture in the water has another camera
        times.mark("water picture");
        if (mirrored) st.waterReflDraws = draw_water_reflection(c, pond, farD, sky, pondJob);
        times.mark("sky");
        lights.bind(ctx.Get(), true);
        upload_world_cb(c);
        st.skyLayers = st.skyFlares = 0;
        if (sky) draw_sky(*sky, cam);
        times.mark("ground");
        bind_terrain_state();

        int visible = 0, draws = 0, untextured = 0;
        size_t tris = 0;
        int cur = -1;   // terrain pipeline bound: -1 none yet, 0 kTerrain, 1 kTerrainMat
        if (layers[static_cast<int>(WorldLayer::Terrain)]) {
            for (uint32_t ci = 0; ci < chunks.size(); ++ci) {
                const ChunkGPU& g = chunks[ci];
                if (chunkGame[ci] || !chunk_in_view(g, cam, farD, planes)) continue;
                const bool tex = chunk_textured(g);
                if (cur != static_cast<int>(tex)) {
                    use_terrain_pipeline(tex);
                    cur = static_cast<int>(tex);
                }
                if (tex)
                    bind_chunk_material(g, false);
                else
                    ++untextured;
                draw_chunk(g);
                ++visible;
                ++draws;
                tris += chunk_ib(g).second / 3;
            }
        }
        if (cur == 1) unbind_terrain_textures();
        if (!terrGame.empty()) {   // In-game: the chunks on their game material
            groundList.begin(game, gf);
            const std::vector<const Mat4*> one{&kIdentityWorld};
            for (uint32_t ci : terrGame) {
                groundList.group(game.terrain_slot(chunks[ci].src), one, 0);
                ++visible;
            }
            const int n = draw_game({&groundList}, tris);
            draws += n;
            st.shaderDraws += n;
        }

        // Props, then collision, then water: the translucent plane goes last
        // so everything under it is already in the depth buffer. Under
        // Materials the props take the material pass instead: pass 1
        // (opaque, clip, the AO look) before collision and water, pass 2
        // (blend, additive; no depth writes) after them.
        // Under Materials the props that play a clip take the skinned pass
        // (the same two passes, with kPropSkinned); Geometry draws them all static.
        times.mark("choose");
        batch.clear();
        if (gameProps) st.shaderInstances = gameProps_;
        if (matProps && props_on()) {
            staticJob.wait();
            skinnedJob.wait();
            visible += staticShown + skinnedShown + (gameProps ? gameProps_ : 0);
        } else if (props_on()) {
            visible += batch.cull_into(props, models, kPropTint, 1.0f, cam, farD, planes);
        }
        const bool byKind = layers[static_cast<int>(WorldLayer::Collision)] && ground.on() && ground.ready(dev.Get(), ctx.Get());
        if (byKind)
            visible += ground.cull(colInsts, colMeshes, cam, farD, planes);
        else if (layers[static_cast<int>(WorldLayer::Collision)])
            visible += batch.cull_into(colInsts, colMeshes, kCollisionTint, 1.0f, cam, farD, planes);
        // Foliage: the culled survivors into (mesh, LOD) buckets; In-game, only
        // those the game pass does not draw.
        folBatch.clear();
        if (folOn) {
            const int matFol = folBatch.cull_into(gameFol ? folRest : folVis, *fol, models, cam);
            st.foliageVisible = matFol + st.shaderFoliageGame;
            st.foliageTiles = fst.tiles;
            st.foliageCapped = fst.capped;
            visible += st.foliageVisible;
            if (world_shading_uses_game(shading)) st.shaderFoliage = matFol;
        }
        // Water: the flat sub-project 2 plane in the instanced batch, unless
        // it draws from its env preset (kWater, right after the batch: still
        // after pass 1 and collision, before pass 2).
        // In-game with the water's game material ready: neither (it draws below).
        const bool presetWater = layers[static_cast<int>(WorldLayer::Water)] && !gameWater && water_from_preset();
        if (layers[static_cast<int>(WorldLayer::Water)] && !presetWater && !gameWater)
            visible += batch.cull_into(waterInst, waterMesh, kWaterTint, kWaterAlpha, cam, farD, planes);
        const InstPipeline pl{ilInst.Get(), vsInst.Get(), psInst.Get(), bsAlpha.Get(), dssNoWrite.Get(), dss.Get()};
        ID3D11BlendState* blendOf[static_cast<int>(WorldAlpha::Count)];
        for (int k = 0; k < static_cast<int>(WorldAlpha::Count); ++k) blendOf[k] = bsProp[k].Get();
        const std::function<void(uint32_t, int, uint32_t, float*)> slid = [this](uint32_t slot, int play, uint32_t material, float* by) {
            const uint32_t m = swaps.model_of(slot);
            double at = 0;
            if (const PoseRig* rig = play_rig(m, play, clock, at))
                clip_slide(*previews[m], static_cast<size_t>(rig - rigs[m].data()), static_cast<float>(clip_time(at, rig->clip->duration)), material, by);
        };
        PropMatPipeline pm{pl,      ilProp.Get(), vsProp.Get(), psProp.Get(), sWrap.Get(),
                                 blendOf, &textures,    mat.srgbColourTextures,
                                 clock, mat.uvScrollUnitSeconds, nullptr,
                                 ilPropLayers.Get(), vsPropLayers.Get(), psPropLayers.Get()};
        pm.slid = &slid;
        // The skinned pass: kPropSkinned's PSAo for the AO look, PSMain textured. Its plants follow their bones alone.
        PropMatPipeline sk = pm;
        pm.plants = plants_of(false);
        pm.movedPlants = &st.plantsMoved;
        sk.ao = InstPipeline{ilSkin.Get(), vsSkin.Get(), psSkinAo.Get(), bsAlpha.Get(), dssNoWrite.Get(), dss.Get()};
        sk.il = ilSkin.Get();
        sk.vs = vsSkin.Get();
        sk.ps = psSkin.Get();
        sk.cbSkin = cbSkin.Get();
        sk.ilLayers = ilSkinLayers.Get();
        sk.vsLayers = vsSkinLayers.Get();
        sk.psLayers = psSkinLayers.Get();
        // Foliage: kFoliageHead's VS with kInstanced's PS (AO) and kPropMat's PS (textured), both dithered.
        const InstPipeline folAo{ilFol.Get(), vsFol.Get(), psFol.Get(), bsAlpha.Get(), dssNoWrite.Get(), dss.Get()};
        PropMatPipeline folPm = pm;
        folPm.ao = folAo;
        folPm.il = ilFolMat.Get();
        folPm.vs = vsFolMat.Get();
        folPm.ps = psFolMat.Get();
        folPm.ilLayers = ilFolLayers.Get();
        folPm.vsLayers = vsFolLayers.Get();
        folPm.psLayers = psFolLayers.Get();
        folPm.plants = plants_of(true);
        size_t folTris = 0;
        int folUntextured = 0;   // the foliage's AO-look sub-ranges (not counted in materialsUntextured)
        int matUntextured = 0;
        times.mark("solid props");
        const bool propsUp = matProps && propBatch.upload(dev.Get(), ctx.Get());
        const bool folUp = matProps && folBatch.upload(dev.Get(), ctx.Get());
        const bool skinUp = matProps && pose_skinned(skinBatch, pm.time) && skinBatch.upload(dev.Get(), ctx.Get());
        if (skinUp) ctx->VSSetShaderResources(1, 1, paletteSrv.GetAddressOf());
        if (propsUp) draws += propBatch.draw_materials(ctx.Get(), pm, 1, tris, matUntextured);
        if (skinUp) draws += skinBatch.draw_materials(ctx.Get(), sk, 1, tris, matUntextured);
        if (!gameDraw.empty()) {
            std::vector<const GameList*> lists;
            for (size_t k = 0; k < shares; ++k) solidJobs[k].wait(), lists.push_back(&solidLists[k]);
            const int n = draw_game(lists, tris);
            draws += n;
            st.shaderDraws += n;
        }
        if (bodies.any() && !(withActors && liveShadows.shown())) {   // as in the game: the round one stands in for the live ones
            ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
            bodies.draw_shadow(dev.Get(), ctx.Get(), depthSrv.Get(), cam, w, h);
            ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
            bind_terrain_state();
        }
        if (plainBodies) {
            bodies.draw_plain(body_frame(), 1);
            bind_terrain_state();
        }
        if (withActors) {
            draws += actors.draw_solid(af, VP, tris);
            bind_terrain_state();
        }
        // Foliage pass 1 (opaque, clip, AO look; depth writes on), before the
        // translucent water; Geometry draws it all in the AO look.
        if (folUp) st.foliageDraws += folBatch.draw_materials(ctx.Get(), folPm, 1, folTris, folUntextured);
        else if (!matProps) st.foliageDraws += folBatch.draw(dev.Get(), ctx.Get(), folAo, folTris);
        times.mark("decals");
        st.decalDraws = 0;
        if (matProps) {   // on the solid scene, under the water and everything see-through
            st.decalDraws = decals.draw(dev.Get(), ctx.Get(),
                                        {cb.Get(), sWrap.Get(), rs.Get(), dss.Get(), &textures, planes, cam.pos, farD,
                                         layers[static_cast<int>(WorldLayer::Terrain)],
                                         layers[static_cast<int>(WorldLayer::Props)], clock, &shown.prop},   // decals lie on the map's own props
                                        tris);
            draws += st.decalDraws;
        }
        st.decals = matProps ? decals.parts_drawn() : 0;
        st.decalParts = decals.parts();
        times.mark("other");
        if (byKind) {   // solid, so before the water that may be in the batch
            bind_terrain_state();
            draws += ground.paint(dev.Get(), ctx.Get(), tris);
            bind_terrain_state();
        }
        draws += batch.draw(dev.Get(), ctx.Get(), pl, tris);
        times.mark("water");
        const bool behind = (gameWater || gameRivers) && copy_scene_for_water(farD);
        if (gameWater && behind) {
            st.waterGame = draw_game_water(gf, farD, tris);
            visible += st.waterGame;
            draws += st.waterGame + st.waterReflDraws;
        }
        if (presetWater) {
            const int n = draw_water(planes, cam, farD, tris);
            visible += n;
            draws += n;
        }
        st.riversShown = st.riversGame = 0;
        if (showRivers) {
            draws += draw_rivers(gameRivers && behind ? &gf : nullptr, cam, planes, farD, tris);
            st.riversShown = rivers.shown();
            st.riversGame = rivers.shown_game();
            visible += st.riversShown;
        }
        times.mark("blended props");
        // Pass 2 per batch: the blended static buckets, then the blended
        // skinned ones (each sorted back to front within its own batch only).
        if (propsUp) draws += propBatch.draw_materials(ctx.Get(), pm, 2, tris, matUntextured);
        if (folUp) st.foliageDraws += folBatch.draw_materials(ctx.Get(), folPm, 2, folTris, folUntextured);
        if (skinUp) {
            draws += skinBatch.draw_materials(ctx.Get(), sk, 2, tris, matUntextured);
            ID3D11ShaderResourceView* none = nullptr;
            ctx->VSSetShaderResources(1, 1, &none);
            ID3D11Buffer* noVb = nullptr;
            const UINT zero = 0;
            ctx->IASetVertexBuffers(2, 1, &noVb, &zero, &zero);
        }
        if (!gameDraw.empty()) {
            blendedJob.wait();
            const int n = draw_game({&blendedList}, tris);
            draws += n;
            st.shaderDraws += n;
        }

        times.mark("other");
        if (withActors) {
            draws += actors.draw_through(af, tris);
            bind_terrain_state();
        }
        if (plainBodies) {
            bodies.draw_plain(body_frame(), 2);
            bind_terrain_state();
        }

        times.mark("particles");
        // The props' particles, over everything solid and the water; Geometry stays bare.
        if (effects_drawn()) {
            ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
            WorldFx::Frame ff;
            ff.dev = dev.Get(); ff.ctx = ctx.Get(); ff.textures = &textures; ff.sampler = sWrap.Get();
            ff.depth = dssNoWrite.Get(); ff.raster = rs.Get();
            ff.cam = &cam; ff.viewProj = VP; ff.planes = planes; ff.clock = clock;
            ff.aspect = static_cast<float>(w) / static_cast<float>(std::max(1, h));
            ff.fogStart = c.fogStart; ff.fogEnd = c.fogEnd; ff.day = world_day_weight(skyTime);
            ff.wind = wind_vector(windNow); ff.still = !wind;
            ff.kinds = {props_on(), layers[static_cast<int>(WorldLayer::Foliage)], folShow != FoliageShow::Colliders, folScale * folQuality};
            FxLimits most;
            if (effectsMost) most.particles = effectsMost;
            fx.set_limits(most);
            draws += fx.draw(ff);
        }
        if (footsteps.any() && fx.on() && materials_look()) {
            ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
            SpritePainter::Target sf;
            sf.dev = dev.Get(); sf.ctx = ctx.Get(); sf.textures = &textures; sf.sampler = sWrap.Get();
            sf.depth = dssNoWrite.Get(); sf.raster = rs.Get(); sf.viewProj = VP;
            draws += footsteps.draw_prints(sf);
            if (depthSrv) {   // the dust has a soft edge where it meets the ground: it reads the depth
                ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
                sf.behind = depthSrv.Get(), sf.nearZ = world_camera_near(cam.farDist), sf.farZ = farD;
            }
            draws += footsteps.draw_dust(sf, cam);
            ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
        }

        times.mark("weather");
        // Rain, snow, mist and dust, last: the target without the depth buffer, which the shader reads.
        if (fx.on() && matProps && weather.known() > 0) {
            ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
            WorldWeather::Frame wf;
            wf.dev = dev.Get(); wf.ctx = ctx.Get(); wf.textures = &textures; wf.sampler = sWrap.Get(); wf.raster = rs.Get();
            wf.depth = depthSrv.Get(); wf.cam = &cam; wf.viewProj = VP.m; wf.nearDist = world_camera_near(cam.farDist); wf.farDist = farD;
            wf.clock = clock; wf.day = world_day_weight(skyTime); wf.sky = &env; wf.parts = &parts;
            wf.underWater = waterBody.contains(cam.pos);
            draws += weather.draw(wf);
            ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
        }

        times.mark("doorways");
        // Doorways and windows that brighten or darken what is behind them.
        if (lamps_on() && shading == WorldShading::InGame && !byKind && depthSrv && panes.known()) {
            WorldPortalLights::Frame pf;
            pf.dev = dev.Get(); pf.ctx = ctx.Get(); pf.cam = &cam; pf.w = w; pf.h = h; pf.day = world_day_weight(skyTime);
            pf.fogStart = c.fogStart; pf.fogEnd = c.fogEnd;
            pf.target = rtv.Get(); pf.depth = depthSrv.Get();
            draws += panes.draw(pf);
            ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
        }

        times.mark("flares");
        if (sky && depthSrv) {   // the lens flares, over everything that is in the world
            ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
            WorldSkyDraw::Frame sf = sky_frame(*sky, cam);
            sf.mode = flare_mode();
            draws += st.skyFlares = skyDraw.draw_flares(sf, depthSrv.Get());
            ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
        }

        times.mark("filter");
        // The game's colour filter, over the finished scene and under everything that is ours. Not over the kinds of
        // ground: their colours must stay those of their list.
        // The game's light adjustment and light rays go before it, its smooth edges after it.
        filterDraws = 0;
        lastSteps.rest();
        if (shading == WorldShading::InGame && !byKind) {
            WorldLastSteps::Frame lf;
            stepClock.mark(ctx.Get());
            int n = steps() ? steps_before_filter(sky, cam, lf) : 0;
            if (mat.colourFilter)
                n += filterDraws = filter.draw(dev.Get(), ctx.Get(), rtv.Get(), w, h, parts, world_day_weight(skyTime), inWater, lastSteps.original());
            if (steps() & kStepEdges) {
                const int smooth = lastSteps.edges(lf);
                if (smooth) stepsDrawn |= kStepEdges;
                n += smooth;
            }
            stepClock.mark(ctx.Get());
            if (n > 0 || steps()) {
                ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
                ctx->RSSetViewports(1, &vp);
                bind_terrain_state();
            }
            draws += n;
        }

        times.mark("markers");
        if (pickModel >= 0) draws += draw_highlight(c, cam, farD, planes, pm, sk, tris);
        if (walls.on()) {
            upload_world_cb(c);   // as in draw_highlight
            bind_terrain_state();
            draws += walls.paint(dev.Get(), ctx.Get(), bsAlpha.Get(), dssNoWrite.Get(), tris);
            bind_terrain_state();
        }
        if (changes.on()) {
            upload_world_cb(c);
            bind_terrain_state();
            draws += changes.paint(dev.Get(), ctx.Get(), props, models, cam, farD, planes, bsAlpha.Get(), dssNoWrite.Get(), dss.Get(), tris);
            bind_terrain_state();
        }
        for (WorldMarkers* signs : {&changeSigns, &markers, &pathSigns, &toolSigns, &live})
            draws += signs->draw({dev.Get(), ctx.Get(), rtv.Get(), dsv.Get(), depthSrv.Get(), VP.m, cam.pos, world_camera_near(cam.farDist), farD, w, h});

        times.end();
        draws += st.foliageDraws;
        tris += folTris;
        st.foliageKtris = static_cast<int>(folTris / 1000);
        stepClock.end(ctx.Get());
        liveShadows.unbind(ctx.Get());
        lampShadows.unbind(ctx.Get());
        st.visible = visible;
        st.draws = draws;
        st.chunksUntextured = untextured;
        st.materialsUntextured = matUntextured;
        st.ktris = static_cast<int>(tris / 1000);
        QueryPerformanceCounter(&t1);
        if (freq.QuadPart)
            st.ms = static_cast<float>(1000.0 * static_cast<double>(t1.QuadPart - t0.QuadPart) /
                                       static_cast<double>(freq.QuadPart));
    }
};

WorldView::WorldView() : d(std::make_unique<Impl>()) {}
WorldView::~WorldView() = default;

bool WorldView::create(HWND surface) {
    d = std::make_unique<Impl>();
    createFailure_ = CreateFailure{};
    auto failed = [&](CreateStage stage, HRESULT why) {
        d = std::make_unique<Impl>();
        createFailure_ = CreateFailure{stage, static_cast<long>(why)};
        return false;
    };
    if (!surface) return failed(CreateStage::Surface, S_OK);
    compile_ahead(world_shader_texts());   // while the device is made
    RECT rc{};
    GetClientRect(surface, &rc);
    d->w = std::max<int>(1, rc.right - rc.left);
    d->h = std::max<int>(1, rc.bottom - rc.top);

    DXGI_SWAP_CHAIN_DESC sc{};
    sc.BufferCount = 2;
    sc.BufferDesc.Width = static_cast<UINT>(d->w);
    sc.BufferDesc.Height = static_cast<UINT>(d->h);
    sc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sc.OutputWindow = surface;
    sc.SampleDesc.Count = 1;
    sc.Windowed = TRUE;
    sc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL got{};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, ARRAYSIZE(levels),
                                               D3D11_SDK_VERSION, &sc, &d->swap, &d->dev, &got, &d->ctx);
    if (FAILED(hr))
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, ARRAYSIZE(levels),
                                           D3D11_SDK_VERSION, &sc, &d->swap, &d->dev, &got, &d->ctx);
    if (FAILED(hr)) return failed(CreateStage::Device, hr);
    ComPtr<IDXGIDevice> xd;
    ComPtr<IDXGIAdapter> card;
    DXGI_ADAPTER_DESC about{};
    if (SUCCEEDED(d->dev.As(&xd)) && SUCCEEDED(xd->GetAdapter(&card))) card->GetDesc(&about);
    d->sharpBudget = std::clamp<size_t>(about.DedicatedVideoMemory / 8, size_t{256} << 20, size_t{1} << 30);
    return start();
}

bool WorldView::create_offscreen(ID3D11Device* dev, ID3D11DeviceContext* ctx, int w, int h) {
    d = std::make_unique<Impl>();
    createFailure_ = CreateFailure{};
    if (!dev || !ctx || w <= 0 || h <= 0) {
        createFailure_.stage = CreateStage::Surface;
        return false;
    }
    compile_ahead(world_shader_texts());
    d->dev = dev;
    d->ctx = ctx;
    d->w = w;
    d->h = h;
    if (!start()) return false;
    d->actors.keep_normals();
    d->actors.create(dev);   // without it the map draws, only without actors
    d->actors.resize(dev, w, h);
    return true;
}

void WorldView::prepare_offscreen() { compile_ahead(world_shader_texts()); }

ID3D11Texture2D* WorldView::target() const { return d->off.Get(); }
WorldActors& WorldView::actors() { return d->actors; }

void WorldView::add_actor(int actor, const std::vector<ActorPart>& parts, std::shared_ptr<const ModelPreview> game) {
    if (d->gpu_ok()) d->actors.add(d->dev.Get(), actor, parts, std::move(game), d->gameVals);
}
int WorldView::add_body(const WorldBodyModel& body) {
    return d->gpu_ok() ? d->bodies.add(d->dev.Get(), d->actors, d->w, d->h, body, d->gameVals) : -1;
}
void WorldView::clear_bodies(uint32_t ownFrom, uint32_t ownTo) {
    d->bodies.clear(d->actors);
    d->textures.drop(ownFrom, ownTo);
}
void WorldView::show_bodies(std::vector<CineActorDraw> bodies, const WorldRoundShadow& shadow) {
    d->bodies.show(d->actors, std::move(bodies), shadow);
}
void WorldView::show_creatures(std::vector<CineActorDraw> bodies, std::vector<WorldRoundShadow> shadows) {
    d->bodies.show_others(d->actors, std::move(bodies), std::move(shadows));
}
int WorldView::bodies_round() const { return d->bodies.round(); }
void WorldView::show_steps(WorldFootsteps steps) { d->footsteps.show(std::move(steps), wind_vector(d->windNow)); }
int WorldView::actor_state(int actor) { return d->actors.state(actor, d->textures); }
void WorldView::share_textures(const TextureCache& from) {
    if (d->gpu_ok()) d->textures = from;
}

bool WorldView::start() {
    auto failed = [&](CreateStage stage, HRESULT why) {
        d = std::make_unique<Impl>();
        createFailure_ = CreateFailure{stage, static_cast<long>(why)};
        return false;
    };
    if (!d->create_targets()) return failed(CreateStage::Targets, S_OK);
    if (!d->create_pipeline()) return failed(CreateStage::Pipeline, S_OK);
    d->fade.reset();
    d->curtain.reset();
    d->gameLight.reset();
    d->liveShadows.reset();
    d->lampShadows.reset();
    d->stepClock.reset();
    d->lastSteps.reset();
    d->game.keep_normals(true);
    d->decals.create(d->dev.Get());   // without it the map draws, only without decals
    d->rivers.create(d->dev.Get());   // the same for the rivers
    if (!d->game.create(d->dev.Get())) return failed(CreateStage::Game, S_OK);
    if (!d->game.create_prepass(d->dev.Get())) return failed(CreateStage::Prepass, S_OK);
    return true;
}

WorldView::CreateFailure WorldView::create_failure() const {
    return createFailure_;
}

const char* WorldView::stage_name(CreateStage s) {
    switch (s) {
    case CreateStage::None: return "none";
    case CreateStage::Surface: return "surface";
    case CreateStage::Device: return "device";
    case CreateStage::Targets: return "targets";
    case CreateStage::Pipeline: return "pipeline";
    case CreateStage::Game: return "game";
    case CreateStage::Prepass: return "prepass";
    }
    return "unknown";
}

void WorldView::resize(int w, int h) {
    if (d->lost || !d->dev || w <= 0 || h <= 0) return;
    d->ctx->OMSetRenderTargets(0, nullptr, nullptr);
    d->rtv.Reset();
    d->dsv.Reset();
    d->ctx->Flush();
    d->w = w;
    d->h = h;
    // Either failure leaves the view without targets; report it as a lost
    // device so the owner recreates it rather than drawing nothing forever.
    if ((d->swap && FAILED(d->swap->ResizeBuffers(0, static_cast<UINT>(w), static_cast<UINT>(h), DXGI_FORMAT_UNKNOWN, 0))) ||
        !d->create_targets())
        d->lost = true;
}

namespace {
/// How high 95 % of the land is at most; 0 without land.
float land_height(const castlemist::world::Terrain& t) {
    std::vector<float> h;
    for (const auto& c : t.chunks)
        for (size_t i = 0; i < c.heights.size(); i += 7) h.push_back(-c.heights[i]);
    if (h.empty()) return 0;
    const auto at = h.begin() + static_cast<std::ptrdiff_t>(h.size() * 95 / 100);
    std::nth_element(h.begin(), at, h.end());
    return *at;
}
} // namespace

void WorldView::set_world(const castlemist::world::WorldScene& s, std::unique_ptr<FoliageGrid> grid,
                          std::unique_ptr<std::vector<DecalPart>> groundDecals, bool afterGround) {
    const bool haveChunks = afterGround && !d->chunks.empty();   // the extent so far is theirs too
    if (!haveChunks) d->chunks.clear();
    d->swaps.reset(s, d->told);
    d->models.assign(d->swaps.size(), MeshGPU{});
    d->modelTried.assign(s.models.size(), 0);
    d->previews.assign(d->swaps.size(), nullptr);
    d->rigs.assign(s.models.size(), {});
    d->plays.assign(s.models.size(), {});
    d->billboards.reset(s.models.size());
    d->clipMisses = d->skinMisses = d->clipDecodeFails = 0;
    d->game.reset(d->swaps.size(), s.terrain.chunks.size());
    d->terrAmats.clear();
    d->terrAmatsFailed = 0;
    d->instOf.assign(s.models.size(), {});
    d->fx.reset();
    d->lights.reset();
    d->lights.set_placed(s.environment.lights);
    d->volumes.set(s.environment.lights.volumes);
    d->panes.set(s.environment.lights.portals);
    if (!afterGround) d->shadows.reset();
    d->shadowInfluence = s.environment.light.present ? s.environment.light.shadowInfluence : 0.0f;
    d->filter.set(s.environment.sky);
    d->lastSteps.forget();
    d->mirror.set(s.environment.cubemaps);
    d->fxOf.clear();
    d->statesOf.clear();
    d->restOf.clear();
    d->clipLooks.clear();
    d->glows = d->slides = false;
    d->wholeOf.clear();
    d->stateOf.clear();
    d->partsAt.clear();
    d->placedClip.clear();
    d->homesteadProps = 0;
    d->shown = {};
    d->colOpen.clear();
    d->fade.stop();
    d->pickModel = d->pickProp = -1;
    d->props.clear();
    d->colSrc = castlemist::world::Collision{};
    d->colPending = false;
    d->colMeshes.clear();
    d->colInsts.clear();
    d->colWall.clear();
    d->ground.forget();
    d->walls.forget();
    d->changes.set(nullptr);
    d->changeSigns.set(nullptr);
    d->waterMesh.clear();
    d->waterInst.clear();
    d->waterSoft.clear();
    d->mirrors.clear();
    d->scrollingMaterials = 0;
    d->groundMoves = false;
    d->hasWater = false;
    d->waterCells = 32;
    d->waterHasPreset = d->waterNoPreset = false;
    d->waterPreset = castlemist::model::Extractor::MapEnvWater{};
    d->waterPresetIndex = s.environment.light.presetIndex;
    d->heightSrv.Reset();
    d->heightGrid = HeightGrid{};
    d->waterGameMesh = GameWaterMesh{};
    d->waterGameGiven = d->waterGameFailed = false;
    d->hasWaterFocus = false;
    d->propNoReflect.assign(s.props.size(), 0);
    for (size_t pi = 0; pi < s.props.size(); ++pi)
        d->propNoReflect[pi] = static_cast<uint8_t>((s.props[pi].flags >> 12) & 1u);   // NO_REFLECTION
    d->propNoShadow.assign(s.props.size(), 0);
    for (size_t pi = 0; pi < s.props.size(); ++pi) d->propNoShadow[pi] = static_cast<uint8_t>((s.props[pi].flags >> 11) & 1u);
    d->hasExtent = haveChunks;
    d->hasFrame = false;
    d->st = WorldViewStats{};
    if (!afterGround) d->textures.clear();
    const auto& L = s.environment.light;
    if (L.present) {
        // The env's sunDir is the direction the light travels (z > 0 = down; spec
        // Amendments, D5); the shaders' uSunDir is toward the sun (dot(N, L)), so it
        // is negated once here (review I7: unnegated, the map was lit from below).
        for (int k = 0; k < 3; ++k) d->sunDir[k] = -L.sunDir[k];
        std::memcpy(d->sunColor, L.sunColor, sizeof d->sunColor);
        std::memcpy(d->fillColor, L.fillColor, sizeof d->fillColor);
        d->sunIntensity = L.sunIntensity;
        d->fillIntensity = L.fillIntensity;
    } else {
        d->reset_light();
    }
    d->build_game_vals();
    d->set_hours(s.environment);
    d->waterBody.set(s.water);
    d->set_fog(s.environment.sky);
    d->skyGround = land_height(s.terrain);
    if (!haveChunks && d->gpu_ok() && s.terrain.present)
        for (size_t i = 0; i < s.terrain.chunks.size(); ++i) d->upload_chunk(s.terrain, i);
    d->st.chunks = static_cast<int>(d->chunks.size());
    if (!d->hasExtent && s.hasBounds) {
        d->lo[0] = std::min(s.bounds[0], s.bounds[2]); d->hi[0] = std::max(s.bounds[0], s.bounds[2]);
        d->lo[1] = std::min(s.bounds[1], s.bounds[3]); d->hi[1] = std::max(s.bounds[1], s.bounds[3]);
        d->lo[2] = d->hi[2] = 0;
        d->hasExtent = true;
    }

    // Props: recorded now, drawn once add_models brings their model. The
    // extent grows by each translation (ruling R7), so a props-only map
    // frames its props rather than z = 0.
    for (size_t pi = 0; pi < s.props.size(); ++pi) {
        const auto& p = s.props[pi];
        if (p.model >= s.models.size() || !finite16(p.world)) continue;
        InstCPU in;
        in.mesh = p.model;
        in.source = static_cast<uint32_t>(pi);
        in.world = colmajor_to_rowvec(p.world);
        in.scale = max_column_length(p.world);
        in.animSequence = in.shows = p.animSequence;
        in.playOnce = (p.flags & castlemist::world::kPropPlayOnce) != 0;
        in.homestead = p.group == castlemist::world::kHomesteadGroup;
        in.array = p.animSequence == 0 && !plays_rest_clip(p);
        d->homesteadProps += in.homestead;
        if ((in.ownLod = castlemist::exportgltf::prop_lod_override(p.lod1, p.lod2, p.flags, in.lodAt)))
            for (float& at : in.lodAt) at *= in.scale;
        d->instOf[p.model].push_back(static_cast<uint32_t>(d->props.size()));
        d->props.push_back(in);
        const float* t = p.world + 12;   // column 3 = translation
        for (int k = 0; k < 3; ++k) {
            d->lo[k] = d->hasExtent ? std::min(d->lo[k], t[k]) : t[k];
            d->hi[k] = d->hasExtent ? std::max(d->hi[k], t[k]) : t[k];
        }
        d->hasExtent = true;
    }
    d->apply_prop_layers();

    // Foliage (spec D6): the worker-built grid with its draw data (each zone
    // instance's matrix and model, by model), placed by add_models. The UI
    // thread only takes it over (spec Performance); only a missing or
    // mismatched grid is built here.
    {
        const size_t n = s.zones.instances.size();
        if (!grid || grid->tileOf.size() != n || grid->sphere.size() != n * 4 || grid->mesh.size() != n ||
            grid->world.size() != n * 16 || grid->models != s.models.size() ||
            grid->modelStart.size() != s.models.size() + 1)
            grid = std::make_unique<FoliageGrid>(build_foliage_grid(s));
        d->fol = std::move(grid);
        d->folVis.clear();
        d->st.foliageInstances = static_cast<int>(n);
        d->st.zoneTrees = static_cast<int>(d->fol->colliders);
        d->st.zoneUnlinked = static_cast<int>(s.zones.collidersUnlinked);
    }

    if (!d->gpu_ok()) return;
    d->decals.set_world(s, groundDecals ? *groundDecals : terrain_decal_parts(s));

    // Collision: ~1M triangles on a big map, off by default -- kept on the
    // CPU here and uploaded when the layer is first shown (ruling R8).
    d->colSrc = s.collision;
    d->colPending = true;
    for (const auto& i : s.collision.instances) d->colWall.push_back(castlemist::world::is_unseen_wall(i));
    d->ground.take(s.collision, castlemist::world::ground_table(s));
    d->walls.take(s.collision);

    // Water: one plane at the stored height over the map bounds (or, with no
    // bounds, the extent so far). The game's plane has no edge at all; ours ends
    // at the map (gw2-proofs-maps.md §1).
    if (s.water.hasPlane && std::isfinite(s.water.planeZ) &&
        !castlemist::world::ground_hides_sea(s.terrain, s.water.planeZ, s.hasBounds ? s.bounds : nullptr)) {
        if (s.hasBounds)
            d->build_water(std::min(s.bounds[0], s.bounds[2]), std::min(s.bounds[1], s.bounds[3]),
                           std::max(s.bounds[0], s.bounds[2]), std::max(s.bounds[1], s.bounds[3]), s.water.planeZ);
        else if (d->hasExtent && d->hi[0] > d->lo[0] && d->hi[1] > d->lo[1])
            d->build_water(d->lo[0], d->lo[1], d->hi[0], d->hi[1], s.water.planeZ);
    }
    const bool plane = !d->waterMesh.empty();
    if (plane) d->mirrors.push_back({s.water.planeZ, true, {0, 0}, {0, 0}});
    d->add_water_surfaces(s.water);
    for (const bool any : {false, true})   // none that may: the nearest mirrors all the same (castlemist's choice)
        for (const auto& f : s.water.surfaceShapes)
            if (f.ok() && (f.mayMirror || (any && d->mirrors.empty())))
                d->mirrors.push_back({f.z, false, {f.lo[0], f.lo[1]}, {f.hi[0], f.hi[1]}});
    d->rivers.set_world(d->dev.Get(), s);
    d->st.rivers = d->rivers.count();
    // The water's env preset (spec WaterPass): water preset k with lighting
    // preset k (as the game: 0 day, 1 night). No preset: the flat water, warned.
    if (!d->waterMesh.empty()) {
        const int pi = s.environment.light.presetIndex;
        if (pi >= 0 && static_cast<size_t>(pi) < s.environment.water.size()) {
            d->waterHasPreset = true;
            d->waterPreset = d->duskWater = d->nightWater = d->wetWater = s.environment.water[static_cast<size_t>(pi)];
            if (pi == 0 && s.environment.water.size() > 1) {   // slot 0 by day, slot 1 at night
                const auto& night = s.environment.water[1];
                d->duskWater = mix_env_water(d->waterPreset, night, world_day_weight(WorldSkyTime::Dusk));
                d->nightWater = mix_env_water(d->waterPreset, night, world_day_weight(WorldSkyTime::Night));
            }
            if (s.environment.water.size() > 2) d->wetWater = mix_env_water(d->waterPreset, s.environment.water[2], 0);
            d->waterPlaneZ = plane ? s.water.planeZ : 1e9f;
            if (!s.terrain.chunks.empty() && s.terrain.chunks[0].samples > 1) d->waterCells = s.terrain.chunks[0].samples - 1;
            d->hasWater = true;
            d->st.waterPreset = true;
            // NaN where no chunk writes: the In-game water's mesh takes that
            // as open water; kWater then gets the plane height there.
            HeightGrid g;
            if (build_height_grid(s.terrain, std::numeric_limits<float>::quiet_NaN(), g)) {
                // In-game water's mesh, kept until its game material arrives
                // (add_water_game_material), and focus_water's shore.
                constexpr int kWaterGridCells = 256;   // a side at most (castlemist's choice)
                float bounds[4];
                const bool hasB = s.hasBounds;
                if (hasB) std::memcpy(bounds, s.bounds, sizeof bounds);
                if (world_water_preset(s) && plane)
                    d->waterGameMesh = game_water_mesh(g.z, g.w, g.h, g.origin, g.step, s.water.planeZ,
                                                       d->waterPreset.depthAttenuation, kWaterGridCells,
                                                       hasB ? bounds : nullptr);
                if (plane) d->find_water_focus(g, s);
                for (float& z : g.z)
                    if (!std::isfinite(z)) z = plane ? s.water.planeZ : 1e5f;   // no ground: deep under a surface
                d->upload_height_grid(g);
            }
            if (world_water_preset(s)) add_game_water_surfaces(d->waterGameMesh, s.water, s.terrain, d->waterPreset.depthAttenuation);
        } else {
            d->waterNoPreset = true;
        }
    }
}

void WorldView::add_models(const std::vector<WorldModelLoad>& batch) {
    if (!d->gpu_ok()) return;
    for (const WorldModelLoad& l : batch) {
        const uint32_t m = l.model;
        if (!l.preview || m >= d->swaps.models()) { ++d->st.modelsFailed; continue; }
        if (d->modelTried[m]) continue;   // loaded, failed, or earlier in this batch
        d->modelTried[m] = 1;
        d->decals.add(l.decals);
        if (l.preview->meshes.empty()) { ++d->st.modelsEmpty; continue; }
        if (!l.prep || !upload_mesh(d->dev.Get(), *l.prep, d->models[m])) { ++d->st.modelsFailed; continue; }
        // The material pass's state: each material's diffuse, and its alpha
        // mode for every combination of the texture's flags (read when the
        // texture is Ready, at draw time; prop_alpha_index).
        const std::vector<PropMaterial> pms = prop_materials(*l.preview);
        std::vector<PropMatGPU>& mats = d->models[m].materials;
        mats.resize(pms.size());
        for (size_t k = 0; k < pms.size(); ++k) {
            mats[k].m = pms[k];
            mats[k].blends = word_blends(l.preview->materials[k]);
            mats[k].takesTint = k < l.tinted.size() && l.tinted[k];
            mats[k].plant = l.preview->materials[k].plant;
            std::copy_n(l.preview->materials[k].plantSway, 4, mats[k].sway);
            if (pms[k].textured) mats[k].layers = prop_layers(*l.preview, l.preview->materials[k]);
            if (mats[k].layers && !upload_layers(d->dev.Get(), *mats[k].layers)) mats[k].layers.reset();
            if (pms[k].scroll >= 0) ++d->scrollingMaterials;
            for (int f = 0; f < 8; ++f)
                mats[k].alphaBy[f] =
                    world_alpha_mode(l.preview->materials[k], (f & 1) != 0, (f & 2) != 0, (f & 4) != 0);
        }
        ++d->st.modelsLoaded;
        d->previews[m] = l.preview;
        // The placements with their own textures: the same buffers, other diffuses.
        for (uint32_t slot : d->swaps.settle(m, *l.preview, l.hidden)) {
            d->dress_slot(slot, m, d->models[m]);
            ++d->st.swapSets;
        }
        if (l.states.list.size() >= 2 || d->told.count(m)) d->wholeOf[m] = d->models[m];
        if (l.states.list.size() >= 2 || l.states.rest) d->statesOf[m] = l.states;
        if (l.rest.clip) d->restOf[m] = l.rest;
        hide_parts(d->models[m], d->swaps.hidden(m));   // last: the slots above are copies of the whole model
        // Its zone instances: world spheres into the foliage grid (one
        // MeshGPU serves the model's props and zone instances alike).
        if (d->fol && m + 1 < d->fol->modelStart.size()) {
            const MeshGPU& mg = d->models[m];
            float at[2];
            bool own[2];
            castlemist::exportgltf::model_lod_distances(l.preview->lodOverride, at, own);
            foliage_set_lods(*d->fol, m, at, mg.radius);
            for (uint32_t k = d->fol->modelStart[m]; k < d->fol->modelStart[m + 1]; ++k) {
                const uint32_t zi = d->fol->byModel[k];
                Mat4 W;
                std::memcpy(W.m, &d->fol->world[static_cast<size_t>(zi) * 16], sizeof W.m);
                const Vec3 c = transformPoint({mg.center[0], mg.center[1], mg.center[2]}, W);
                const float cw[3] = {c.x, c.y, c.z};
                foliage_set_sphere(*d->fol, zi, cw, mg.radius * max_column_length(W.m));
                if (d->fol->sphere[static_cast<size_t>(zi) * 4 + 3] >= 0) ++d->st.foliagePlaced;
            }
        }
        // Clips (spec SkinnedPropPass, note §5): an instance plays the clip
        // its animSequence names when the model has a skin stream; otherwise
        // it stays in bind pose and is counted. No fallback rule: every clip a
        // map names is one its model has (gw2-proofs-maps.md section 3).
        const ModelPreview& pv = *l.preview;
        const bool skinnable = d->models[m].vbSkin && !pv.joints.empty();
        const bool turns = skinnable && d->billboards.set(m, pv);
        const float turnReach = turns ? WorldBillboards::reach(pv, d->models[m].center) : 0.0f;
        for (uint32_t pi : d->instOf[m]) {
            InstCPU& in = d->props[pi];
            place(in, d->models[m]);
            if (!in.ownLod) {
                bool fromFile[2];
                castlemist::exportgltf::model_lod_distances(pv.lodOverride, in.lodAt, fromFile);
                for (float& at : in.lodAt) at *= in.scale;
            }
            in.mesh = d->swaps.slot_of(in.source, m);
            if (in.mesh != m) ++d->st.swappedProps;
            in.clip = in.look = in.slide = -1;
            in.rests = false;
            in.turns = turns && in.ready;
            in.turnW = in.turns ? turnReach * in.scale : 0.0f;   // a card can turn out of the bind pose's sphere
            if (!in.ready) continue;
            if (in.animSequence == 0) {
                d->rest(in, m);
                continue;
            }
            castlemist::world::PropPlay play{
                castlemist::world::resolve_prop_sequence(pv.animClipTokens, in.animSequence, in.playOnce), in.playOnce};
            std::erase_if(play.clips, [&](int c) { return static_cast<size_t>(c) >= pv.animClips.size(); });
            if (d->shown.clip_of(in.source)) {
                // Told to play it before its model was in: it has played, as for one who comes later in the game.
                if (in.playOnce) {
                    std::vector<float> durations;
                    for (const auto& c : pv.animClips) durations.push_back(c.duration);
                    play.from = d->clock - castlemist::world::prop_play_length(play, durations);
                }
                d->told_parts(in, m, play);
            }
            if (play.clips.empty()) {
                ++d->st.unresolvedClips;
                // animationTokens holds every clip token, animClipTokens only
                // the decoded ones: present there, the clip exists but failed.
                if (std::find(pv.animationTokens.begin(), pv.animationTokens.end(), in.animSequence) !=
                    pv.animationTokens.end()) {
                    ++d->clipDecodeFails;
                    ++d->st.clipsFailedDecode;
                } else {
                    ++d->clipMisses;
                }
                continue;
            }
            if (!d->play_own(in, m, play)) {
                ++d->st.unresolvedClips;
                ++d->skinMisses;
            }
        }
        if (l.rest.clip)   // the effects may have come first
            if (const auto f = d->fxOf.find(m); f != d->fxOf.end()) d->place_effects(m, f->second);
    }
}

std::vector<WorldPropState> WorldView::prop_states(uint32_t prop) const {
    const int i = d->loaded_prop(prop);
    if (i < 0 || !d->props[static_cast<size_t>(i)].homestead) return {};
    const auto s = d->statesOf.find(d->swaps.model_of(d->props[static_cast<size_t>(i)].mesh));
    return s == d->statesOf.end() || s->second.list.size() < 2 ? std::vector<WorldPropState>{} : s->second.list;
}

WorldPropShows WorldView::prop_shows(uint32_t prop) const {
    WorldPropShows out;
    const int i = d->loaded_prop(prop);
    if (i < 0) return out;
    const InstCPU& in = d->props[static_cast<size_t>(i)];
    if (const auto s = d->stateOf.find(static_cast<uint32_t>(i)); s != d->stateOf.end()) {
        out.state = out.looks = s->second.first;
        return out;
    }
    const auto s = d->statesOf.find(d->swaps.model_of(in.mesh));
    if (!in.homestead || s == d->statesOf.end()) return out;
    const auto& list = s->second.list;
    for (const WorldPropState& k : list)
        if (in.animSequence != 0 && k.token == in.animSequence) out.looks = k.token;
    if (in.animSequence == 0 && s->second.atRest >= 0) out.looks = list[static_cast<size_t>(s->second.atRest)].token;
    return out;
}

WorldView::PropClip WorldView::prop_clip(uint32_t prop) const {
    PropClip out;
    const int i = d->loaded_prop(prop);
    if (i < 0) return out;
    const InstCPU& in = d->props[static_cast<size_t>(i)];
    const uint32_t m = d->swaps.model_of(in.mesh);
    double at = 0;
    const PoseRig* rig = d->play_rig(m, in.clip, d->clock, at);
    if (!rig) return out;
    const auto c = static_cast<size_t>(rig - d->rigs[m].data());
    if (d->previews[m] && c < d->previews[m]->animClipTokens.size()) out.clip = d->previews[m]->animClipTokens[c];
    out.duration = rig->clip->duration;
    out.seconds = static_cast<float>(clip_time(at, out.duration));
    return out;
}

bool WorldView::set_prop_state(uint32_t prop, uint64_t token) {
    const int i = d->loaded_prop(prop);
    if (i < 0) return false;
    const auto pi = static_cast<uint32_t>(i);
    InstCPU& in = d->props[pi];
    const uint32_t m = d->swaps.model_of(in.mesh);
    const auto known = d->statesOf.find(m);
    if (!in.homestead || known == d->statesOf.end()) return false;
    const auto find = [&](uint64_t t) -> const WorldPropState* {
        for (const WorldPropState& s : known->second.list)
            if (s.token == t) return &s;
        return nullptr;
    };
    const WorldPropState* to = find(token);
    if (token != 0 && !to) return false;
    const auto had = d->stateOf.find(pi);
    if ((had == d->stateOf.end() ? 0 : had->second.first) == token) return true;
    std::erase_if(d->partsAt, [&](const Impl::PartsAt& p) { return p.prop == pi; });
    const Impl::Untouched before = had == d->stateOf.end() ? Impl::Untouched{in.clip, in.mesh, in.shows, in.look, in.slide, in.rests} : had->second.second;
    if (!to) {
        in.clip = before.clip;
        in.mesh = before.mesh;
        in.shows = before.shows;
        in.look = before.look;
        in.slide = before.slide;
        in.rests = before.rests;
        d->stateOf.erase(had);
    } else {
        const WorldPropShows was = prop_shows(prop);
        const ModelPreview& pv = *d->previews[m];
        castlemist::world::PropPlay play = state_play(find(was.looks), *to);
        std::erase_if(play.clips, [&](int c) { return c < 0 || static_cast<size_t>(c) >= pv.animClips.size(); });
        std::vector<float> durations;
        for (const auto& c : pv.animClips) durations.push_back(c.duration);
        // Where the picture stands still there is no way over: it is at the end at once.
        const bool moves = d->motion && d->materials_look();
        play.from = moves ? d->clock : d->clock - castlemist::world::prop_play_length(play, durations);
        for (const WorldPartsStep& step : play_parts(pv, play)) {
            bool fresh = false;
            const uint32_t slot = d->swaps.take(before.mesh, step.hidden, fresh);
            if (fresh) d->dress_slot(slot, m, d->wholeOf[m]);
            d->partsAt.push_back({play.from + step.at, pi, slot});
        }
        if (!play.clips.empty() && !d->start_play(in, m, play)) in.clip = -1;
        in.shows = token;
        in.look = in.slide = -1;
        in.rests = false;
        d->stateOf[pi] = {token, before};
        d->change_parts();
        d->fx.restart(m, token, play.from);
    }
    if (const auto f = d->fxOf.find(m); f != d->fxOf.end()) d->place_effects(m, f->second);
    return true;
}

void WorldView::set_told_clips(std::map<uint32_t, std::vector<uint64_t>> clips) { d->told = std::move(clips); }

void WorldView::set_shown(const castlemist::world::MapShown& shown, bool fade) {
    if (d->shown == shown) return;
    fade = fade && d->hasFrame && !d->lost && d->ctx && d->rtv && d->dsv;
    if (fade) {   // the picture as it was: the last one is gone once it is on the screen
        const WorldViewStats keep = d->st;
        d->draw(d->lastCam);
        d->st = keep;
        d->fade.draw(d->ctx.Get(), d->rtv.Get(), d->w, d->h, d->lastCam, d->now());   // one that is still on its way
        d->fade.begin(d->dev.Get(), d->ctx.Get(), d->rtv.Get(), d->lastCam, d->now());
    }
    const castlemist::world::MapShown was = std::exchange(d->shown, shown);
    std::unordered_set<uint32_t> touched;   // models
    for (InstCPU& in : d->props) {
        const uint64_t before = was.clip_of(in.source), clip = shown.clip_of(in.source);
        bool changed = false;
        if (before != clip) {
            if (before == 0) d->placedClip.try_emplace(in.source, in.animSequence);
            const auto placed = d->placedClip.find(in.source);
            in.animSequence = in.shows = clip ? clip : placed != d->placedClip.end() ? placed->second : 0;
            if (in.ready) d->play_told(in, clip ? d->clock : 0);
            changed = true;
        }
        const bool hide = d->away(in);
        changed |= std::exchange(in.hide, hide) != hide;
        if (changed) touched.insert(d->swaps.model_of(in.mesh));
    }
    for (const uint32_t m : touched)
        if (const auto f = d->fxOf.find(m); f != d->fxOf.end()) d->place_effects(m, f->second);
    d->lights.set_lit(shown.lamp, fade);
}

void WorldView::set_open_collision(std::vector<uint8_t> open) {
    d->colOpen = std::move(open);
    d->hide_open_collision();
}

bool WorldView::fading() const { return d->fade.on() || d->lights.fading() || (d->lamps_on() && d->shading == WorldShading::InGame && d->volumes.busy()) || (!d->lost && d->ctx && d->lastSteps.adapting(d->ctx.Get())) ||
           mirror_changing(); }

void WorldView::add_textures(const std::vector<std::shared_ptr<const CappedTexture>>& batch) {
    if (!d->gpu_ok()) return;
    for (const auto& t : batch)
        if (t) {
            d->textures.add(d->dev.Get(), *t);
            d->filter.take_table(*t);
        }
}

std::vector<uint32_t> WorldView::sharpen(const float from[3]) {
    if (!d->gpu_ok()) return {};
    if (!d->materials_look()) return d->textures.plan_sharp({}, 0);   // gives them all back
    constexpr float kNear = 2500;   // castlemist's choice: further off a small texture is sharp enough
    auto edge = [&](const float c[3], float r) {
        return std::max(0.0f, std::hypot(c[0] - from[0], c[1] - from[1], c[2] - from[2]) - r);
    };
    std::unordered_map<uint32_t, float> meshAt;   // model slot -> its nearest placement
    auto near_mesh = [&](uint32_t mesh, float at) {
        if (!(at < kNear)) return;
        const auto [it, fresh] = meshAt.try_emplace(mesh, at);
        if (!fresh) it->second = std::min(it->second, at);
    };
    for (const InstCPU& in : d->props)
        if (in.ready && !in.hide) near_mesh(in.mesh, edge(in.centerW, in.radiusW));
    if (d->fol)
        for (const FoliageVisible& v : d->folVis) {
            const size_t i = v.instance;
            if (i < d->fol->mesh.size() && i * 4 + 3 < d->fol->sphere.size())
                near_mesh(d->fol->mesh[i], edge(&d->fol->sphere[i * 4], d->fol->sphere[i * 4 + 3]));
        }
    std::vector<std::pair<float, uint32_t>> order;   // distance, slot (the chunks after the models, the decals last)
    for (const auto& [mesh, at] : meshAt)
        if (mesh < d->models.size()) order.emplace_back(at, mesh);
    const auto nModels = static_cast<uint32_t>(d->models.size());
    for (size_t c = 0; c < d->chunks.size(); ++c)
        if (const float at = edge(d->chunks[c].center, d->chunks[c].radius); at < kNear)
            order.emplace_back(at, nModels + static_cast<uint32_t>(c));
    const auto nChunks = static_cast<uint32_t>(d->chunks.size());
    const std::vector<WorldDecals::Near> decals = d->decals.near_textures(from, kNear);
    for (size_t k = 0; k < decals.size(); ++k)
        order.emplace_back(decals[k].at, nModels + nChunks + static_cast<uint32_t>(k));
    std::sort(order.begin(), order.end());
    std::vector<uint32_t> want;
    for (const auto& [at, i] : order) {
        if (i >= nModels + nChunks) {
            const WorldDecals::Near& n = decals[i - nModels - nChunks];
            want.push_back(n.colour);
            if (n.mask) want.push_back(n.mask);
            continue;
        }
        if (i >= nModels) {
            const ChunkGPU& g = d->chunks[i - nModels];
            want.insert(want.end(), g.color, g.color + 4);
            want.insert(want.end(), g.normal, g.normal + 4);
            continue;
        }
        for (const PropMatGPU& pm : d->models[i].materials)
            if (pm.m.textured) {
                want.push_back(prop_diffuse(pm, d->textures));
                if (pm.layers) want.insert(want.end(), pm.layers->files.begin(), pm.layers->files.end());
            }
        if (world_shading_uses_game(d->shading)) d->game.texture_ids(i, want);
    }
    return d->textures.plan_sharp(want, d->sharpBudget);
}

void WorldView::add_sharp_textures(const std::vector<std::shared_ptr<const CappedTexture>>& batch) {
    if (!d->gpu_ok()) return;
    for (const auto& t : batch)
        if (t) d->textures.add_sharp(d->dev.Get(), *t, d->sharpBudget);
}

void WorldView::add_models(const std::vector<std::pair<uint32_t, std::shared_ptr<const ModelPreview>>>& batch) {
    if (!d->gpu_ok()) return;
    // The CPU half (flatten + AO) touches no D3D and runs across cores; the
    // prepared overload then creates the buffers serially. Models the view
    // will ignore (out of range, already tried, null) are not prepared.
    std::vector<WorldModelLoad> loads(batch.size());
    std::vector<uint8_t> seen(d->swaps.models(), 0);
    std::vector<size_t> todo;
    for (size_t i = 0; i < batch.size(); ++i) {
        loads[i].model = batch[i].first;
        loads[i].preview = batch[i].second;
        const uint32_t m = batch[i].first;
        if (!batch[i].second || m >= d->swaps.models() || d->modelTried[m] || seen[m]) continue;
        seen[m] = 1;
        todo.push_back(i);
    }
    parallel_for(todo.size(), [&](size_t k) {
        loads[todo[k]].prep = prepare_world_model_shared(*batch[todo[k]].second, false);
    });
    add_models(loads);
}

void WorldView::render(const WorldCamera& cam) {
    if (d->lost || !d->ctx || !d->rtv || !d->dsv) return;
    if (d->layers[static_cast<int>(WorldLayer::Collision)]) d->ensure_collision();
    d->st.shaderBuildMs = 0;
    if (world_shading_uses_game(d->shading) &&
        (d->props_on() ||
         (d->shading == WorldShading::InGame && d->layers[static_cast<int>(WorldLayer::Terrain)]))) {
        const auto t0 = std::chrono::steady_clock::now();
        d->prepare_game(cam, kShaderBuildBudgetMs);
        d->st.shaderBuildMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
        d->st.shaderBuildMsMax = std::max(d->st.shaderBuildMsMax, d->st.shaderBuildMs);
    }
    d->draw(cam);
    d->fade.draw(d->ctx.Get(), d->rtv.Get(), d->w, d->h, cam, d->now());
    d->curtain.draw(d->dev.Get(), d->ctx.Get(), d->rtv.Get(), d->w, d->h);
    d->lastCam = cam;
    d->hasFrame = true;
    if (!d->swap) return;   // off screen: target() has it
    // Sync interval 0: the map window paints on the UI thread at the frame pacer's rate, and
    // waiting for the vertical blank held that thread a whole refresh per frame (UI2
    // audit F2). Windowed, so DWM composes it without tearing.
    const HRESULT hr = d->swap->Present(0, 0);   // DXGI_STATUS_OCCLUDED is not an error
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) d->lost = true;
}

void WorldView::set_layer(WorldLayer l, bool on) {
    const int i = static_cast<int>(l);
    if (i < 0 || i >= static_cast<int>(WorldLayer::Count)) return;
    const bool was = d->layers[i];
    d->layers[i] = on;
    if (was != on && d->homesteadProps > 0 && (l == WorldLayer::Props || l == WorldLayer::Homestead)) d->apply_prop_layers();
    if (on && l == WorldLayer::Collision) d->ensure_collision();
}

int WorldView::pick(int sx, int sy, const WorldCamera& cam) const {
    if (!d->props_on()) return -1;
    float o[3], dir[3];
    world_camera_ray(cam, d->w, d->h, sx, sy, o, dir);
    // Sphere test first; candidates nearest-entry first, so the exact test
    // stops once no remaining sphere can beat the best hit.
    std::vector<std::pair<float, uint32_t>> cand;   // (sphere entry t, index into props)
    for (uint32_t i = 0; i < d->props.size(); ++i) {
        const InstCPU& in = d->props[i];
        if (!in.ready || in.hide || in.mesh >= d->previews.size() || !d->previews[in.mesh]) continue;
        const float oc[3] = {in.centerW[0] - o[0], in.centerW[1] - o[1], in.centerW[2] - o[2]};
        const float tca = oc[0] * dir[0] + oc[1] * dir[1] + oc[2] * dir[2];
        const float d2 = oc[0] * oc[0] + oc[1] * oc[1] + oc[2] * oc[2] - tca * tca;
        const float r2 = in.radiusW * in.radiusW;
        if (!(d2 <= r2)) continue;   // also rejects NaN
        const float thc = std::sqrt(r2 - d2);
        if (tca + thc < 0) continue;   // behind the camera
        cand.emplace_back(std::max(tca - thc, 0.0f), i);
    }
    std::sort(cand.begin(), cand.end());
    int best = -1;
    float bestT = 0;
    for (const auto& [enter, i] : cand) {
        if (best >= 0 && enter > bestT) break;
        const InstCPU& in = d->props[i];
        // in.world holds the scene's column-major bytes as-is (colmajor_to_rowvec).
        const float t = ray_model_hit(*d->previews[in.mesh], in.world.m, o, dir, d->swaps.hidden(in.mesh));
        if (t >= 0 && (best < 0 || t < bestT)) {
            best = static_cast<int>(in.source);
            bestT = t;
        }
    }
    return best;
}

void WorldView::set_highlight(int model, int prop) {
    d->pickModel = model;
    d->pickProp = model < 0 ? -1 : prop;
}

bool WorldView::prop_sphere(uint32_t prop, float centre[3], float& radius) const {
    for (const InstCPU& in : d->props) {
        if (in.source != prop) continue;
        if (!in.ready) return false;
        for (int k = 0; k < 3; ++k) centre[k] = in.centerW[k];
        radius = in.radiusW;
        return true;
    }
    return false;
}

bool WorldView::layer(WorldLayer l) const {
    const int i = static_cast<int>(l);
    return i >= 0 && i < static_cast<int>(WorldLayer::Count) && d->layers[i];
}

WorldViewStats WorldView::stats() const {
    WorldViewStats s = d->st;
    s.scrollingMaterials = d->scrollingMaterials;
    s.effects = d->fx.on();
    s.effectModels = d->fx.models();
    s.lights = d->lights.known();
    s.volumeLights = d->volumes.known();
    s.volumeLightsShown = d->lamps_on() && d->shading == WorldShading::InGame ? d->volumes.shown() : 0;
    s.volumeMB = static_cast<float>(static_cast<double>(d->volumes.bytes()) / (1024.0 * 1024.0));
    s.portalLights = d->panes.known();
    s.shadows = d->shadows.shown();
    s.shadowMB = static_cast<float>(static_cast<double>(d->shadows.bytes()) / (1024.0 * 1024.0));
    s.mirrorPoints = d->mirror.points();
    s.mirrorPoint = d->mirrorOn ? d->mirror.point() : -1;
    s.mirrorMaterials = d->game.mirroring();
    s.mirrorMs = d->mirror.ms();
    s.mirrorMB = static_cast<float>(static_cast<double>(d->mirror.bytes()) / (1024.0 * 1024.0));
    s.weather = d->weather.known();
    s.skyMB = static_cast<float>(static_cast<double>(d->skyBytes + d->skyDraw.bytes()) / (1024.0 * 1024.0));
    s.weatherShown = d->fx.on() && d->materials_look() ? d->weather.shown() : 0;
    s.lightsShown = d->lamps_on() ? d->lights.shown() : 0;
    s.effectPlacements = d->fx.stats().emitters;
    const bool drawn = d->effects_drawn();
    s.effectsShown = drawn ? d->fx.stats().places : 0;
    s.particles = drawn ? d->fx.stats().particles : 0;
    s.effectMs = drawn ? d->fx.stats().ms : 0;
    s.effectMcycles = drawn ? d->fx.stats().mcycles : 0;
    s.effectFill = drawn ? d->fx.stats().fill : 0;
    s.sharpTextures = d->textures.sharp();
    s.sharpMB = static_cast<float>(static_cast<double>(d->textures.sharp_bytes()) / (1024.0 * 1024.0));
    s.textures = d->textures.ready();
    s.texturesFailed = d->textures.failed();
    s.textureMB = static_cast<float>(static_cast<double>(d->textures.bytes()) / (1024.0 * 1024.0));
    s.shaderModels = d->game.models_built();
    s.shaderSkinModelsFailed = d->game.skin_models_failed();
    s.shaderSkinModelsUnskinned = d->game.skin_models_unskinned();
    s.shaderModelsFailed = d->game.models_failed();
    s.shaderPrograms = d->game.programs();
    s.shaderLightStandIns = d->game.light_stand_ins();
    s.shaderMB = static_cast<float>(static_cast<double>(d->game.gpu_bytes()) / (1024.0 * 1024.0));
    s.gameFog = d->game_fog_slot();
    s.fog = d->mat.fog;
    s.colourFilter = d->mat.colourFilter;
    s.filterDraws = d->filterDraws;
    s.pictureSteps = d->stepsDrawn;
    s.stepsGpuMs = d->stepClock.best_ms();
    s.stepsGpuFrames = d->stepClock.frames();
    s.ownNormalDraws = d->stepsDrawn & kStepShine ? d->game.own_normal_draws() : 0;
    s.standInNormalDraws = d->stepsDrawn & kStepShine ? d->game.stand_in_normal_draws() : 0;
    s.underWater = d->inWater;
    s.terrainAmats = static_cast<int>(d->terrAmats.size()) - d->terrAmatsFailed;
    s.terrainAmatsFailed = d->terrAmatsFailed;
    s.terrainChunksBuilt = d->game.terrain_built_count();
    s.terrainChunksFailed = d->game.terrain_failed_count();
    return s;
}

bool WorldView::device_lost() const { return d->lost; }

bool WorldView::read_pixels(std::vector<uint8_t>& rgba) {
    if (d->lost || !d->ctx || !d->rtv || !d->dsv || !d->hasFrame) return false;
    // A DISCARD swap chain's back buffer is undefined after Present, so the
    // last frame is drawn again (same camera) and read before presenting.
    // The redraw must not change what stats() reports about the presented frame.
    if (d->layers[static_cast<int>(WorldLayer::Collision)]) d->ensure_collision();
    const WorldViewStats keep = d->st;
    d->still = true;
    d->draw(d->lastCam);
    d->curtain.draw(d->dev.Get(), d->ctx.Get(), d->rtv.Get(), d->w, d->h);
    d->still = false;
    d->st = keep;
    ComPtr<ID3D11Texture2D> back = d->off;
    if (!back && FAILED(d->swap->GetBuffer(0, IID_PPV_ARGS(&back)))) return false;
    D3D11_TEXTURE2D_DESC td;
    back->GetDesc(&td);
    D3D11_TEXTURE2D_DESC sd = td;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> stg;
    if (FAILED(d->dev->CreateTexture2D(&sd, nullptr, &stg))) return false;
    d->ctx->CopyResource(stg.Get(), back.Get());
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(d->ctx->Map(stg.Get(), 0, D3D11_MAP_READ, 0, &ms))) return false;

    const size_t row = static_cast<size_t>(td.Width) * 4;
    rgba.resize(row * td.Height);
    for (size_t y = 0; y < td.Height; ++y) {
        uint8_t* to = rgba.data() + y * row;
        std::memcpy(to, static_cast<const uint8_t*>(ms.pData) + y * ms.RowPitch, row);
        for (size_t x = 3; x < row; x += 4) to[x] = 255;
    }
    d->ctx->Unmap(stg.Get(), 0);
    return true;
}

bool WorldView::save_screenshot(const char* bmpPath) {
    std::vector<uint8_t> px;
    if (!bmpPath || !read_pixels(px)) return false;
    const int w = d->w, h = d->h;
    const int stride = (w * 3 + 3) & ~3;
    const uint32_t dataSize = static_cast<uint32_t>(stride) * static_cast<uint32_t>(h), fileSize = 54 + dataSize;
    std::vector<uint8_t> bmp(fileSize, 0);
    const uint32_t off = 54, ih = 40;
    const uint16_t planes = 1, bpp = 24;
    bmp[0] = 'B'; bmp[1] = 'M';
    std::memcpy(&bmp[2], &fileSize, 4);
    std::memcpy(&bmp[10], &off, 4);
    std::memcpy(&bmp[14], &ih, 4);
    std::memcpy(&bmp[18], &w, 4);
    std::memcpy(&bmp[22], &h, 4);
    std::memcpy(&bmp[26], &planes, 2);
    std::memcpy(&bmp[28], &bpp, 2);
    std::memcpy(&bmp[34], &dataSize, 4);
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = px.data() + static_cast<size_t>(h - 1 - y) * static_cast<size_t>(w) * 4;   // BMP is bottom-up
        uint8_t* dst = bmp.data() + 54 + static_cast<size_t>(y) * stride;
        for (int x = 0; x < w; ++x) {   // RGBA -> BGR
            dst[x * 3 + 0] = row[x * 4 + 2];
            dst[x * 3 + 1] = row[x * 4 + 1];
            dst[x * 3 + 2] = row[x * 4 + 0];
        }
    }
    FILE* f = std::fopen(bmpPath, "wb");
    if (!f) return false;
    const bool ok = std::fwrite(bmp.data(), 1, bmp.size(), f) == bmp.size();
    return std::fclose(f) == 0 && ok;
}

void WorldView::set_sky(const std::vector<WorldSkyImage>& modes, std::shared_ptr<const WorldSkyLive> live) {
    if (!d->gpu_ok()) return;
    d->skies.clear();
    d->pictures = {};
    d->skyBytes = 0;
    d->skyHereMode = -1;
    d->skyDraw.set(d->dev.Get(), d->ctx.Get(), std::move(live));
    for (const WorldSkyImage& m : modes) {
        if (m.width <= 0 || m.height <= 0 || m.rgba.size() < static_cast<size_t>(m.width) * m.height * 4) continue;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(m.width);
        td.Height = static_cast<UINT>(m.height);
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA sd{m.rgba.data(), static_cast<UINT>(m.width) * 4, 0};
        ComPtr<ID3D11Texture2D> t;
        Impl::SkyGPU k;
        k.mode = m.mode;
        k.bare = m.bare;
        if (FAILED(d->dev->CreateTexture2D(&td, &sd, &t)) ||
            FAILED(d->dev->CreateShaderResourceView(t.Get(), nullptr, &k.srv)))
            continue;
        d->skyBytes += static_cast<size_t>(td.Width) * td.Height * 4;
        float hz[3] = {m.horizon[0], m.horizon[1], m.horizon[2]};
        if (!m.hasHorizon) world_sky_horizon(m, 0.04f, hz);
        if (m.sets) {
            for (size_t n = 0; n < d->pictures.size(); ++n)
                if (m.sets >> n & 1) d->pictures[n] = {k.srv, {hz[0], hz[1], hz[2]}};
            continue;
        }
        for (int c = 0; c < 3; ++c) {
            k.horizon[c] = hz[c];
            k.horizonLinear[c] = std::pow(hz[c], 2.2f);
        }   // the shaders gamma-encode by 1/2.2
        d->skies.push_back(std::move(k));
    }
    // A place's sky is mixed from the pictures: its modes are those they make up.
    const bool day = d->pictures[0].srv || d->pictures[2].srv, night = d->pictures[1].srv || d->pictures[3].srv;
    for (const auto& [mode, has] : {std::pair{0, day}, std::pair{1, night}, std::pair{kWorldSkyDusk, day && night}}) {
        if (!has) continue;
        Impl::SkyGPU k;
        k.mode = mode;
        k.bare = k.placed = true;
        d->skies.push_back(std::move(k));
    }
}
bool WorldView::has_event_weather() const { return has_second_weather(d->mapEnv); }
void WorldView::set_event_weather(bool on) {
    if (on == d->eventWeather) return;
    d->eventWeather = on;
    d->use_env();
}
bool WorldView::event_weather() const { return d->eventWeather; }
void WorldView::add_game_materials(const std::vector<WorldGameLoad>& batch) {
    if (!d->gpu_ok()) return;
    for (const WorldGameLoad& l : batch) d->game.add(l.model, l.game);
}
void WorldView::add_terrain_game_materials(const std::vector<WorldTerrainGameLoad>& batch) {
    for (const WorldTerrainGameLoad& l : batch) {
        if (!l.amatFileId || d->terrAmats.count(l.amatFileId)) continue;
        d->terrAmats.emplace(l.amatFileId, l.game);
        if (!l.game) ++d->terrAmatsFailed;
    }
}
void WorldView::add_water_game_material(const WorldWaterGameLoad& l) {
    if (!d->gpu_ok()) return;
    if (l.river >= 0) return d->rivers.add_game(l);
    if (d->waterGameGiven) return;
    d->waterGameGiven = true;
    if (!l.game || !d->waterHasPreset || l.amatFileId != d->waterPreset.materialFileId) {
        d->waterGameFailed = true;
        return;
    }
    d->game.build_water(d->dev.Get(), *l.game, d->waterPreset.textureFileIds, d->waterGameMesh, d->gameVals);
    if (d->game.water_state(d->textures) == GameModelWorld::State::NoShader) d->waterGameFailed = true;
    d->waterGameMesh = GameWaterMesh{};   // on the GPU now (or failed): the CPU copy goes
}

int WorldView::prepare_shader(const WorldCamera& cam, double budgetMs) { return d->prepare_game(cam, budgetMs); }

bool WorldView::focus_water(WorldCamera& cam) const {
    if (!d->hasWaterFocus) return false;
    const Vec3 target{d->waterFocus[0], d->waterFocus[1], d->waterFocus[2]};
    // Out over the water, away from the shore's dry side, looking back at it.
    Vec3 back{target.x - d->waterFocusFrom[0], target.y - d->waterFocusFrom[1], 0};
    back = dot(back, back) > 1 ? norm(back) : Vec3{-0.894f, -0.447f, 0};   // no dry side: from the south-west
    const Vec3 pos{target.x + back.x * 2500, target.y + back.y * 2500, target.z - 500};   // up is -Z
    Vec3 h = sub(target, pos);
    h.z = 0;
    h = norm(h);
    const float pitch = 0.26f;   // ~15 degrees below the horizon (+Z is down)
    const Vec3 fwd = norm(Vec3{h.x * std::cos(pitch), h.y * std::cos(pitch), std::sin(pitch)});
    const Vec3 right = norm(cross(kWorldUp, fwd));
    const Vec3 up = norm(cross(fwd, right));
    cam.pos[0] = pos.x; cam.pos[1] = pos.y; cam.pos[2] = pos.z;
    cam.fwd[0] = fwd.x; cam.fwd[1] = fwd.y; cam.fwd[2] = fwd.z;
    cam.up[0] = up.x; cam.up[1] = up.y; cam.up[2] = up.z;
    return true;
}

bool WorldView::focus_props(WorldCamera& cam) const {
    // The densest 3000-unit cell of loaded props (XY), framed from its
    // south-west, above its highest prop, 15 degrees down: the props fill the
    // lower half and the horizon (and sky) the upper.
    constexpr float kCell = 3000;
    std::map<std::pair<int, int>, std::vector<const InstCPU*>> cells;
    for (const InstCPU& in : d->props) {
        if (!in.ready || in.hide) continue;
        cells[{static_cast<int>(std::floor(in.centerW[0] / kCell)), static_cast<int>(std::floor(in.centerW[1] / kCell))}]
            .push_back(&in);
    }
    const std::vector<const InstCPU*>* best = nullptr;
    for (const auto& [k, v] : cells)
        if (!best || v.size() > best->size()) best = &v;
    if (!best || best->empty()) return false;
    float c[2] = {0, 0}, top = 1e30f;
    std::vector<float> zs;
    for (const InstCPU* in : *best) {
        c[0] += in->centerW[0];
        c[1] += in->centerW[1];
        zs.push_back(in->centerW[2]);
        top = std::min(top, in->centerW[2] - std::min(in->radiusW, 2000.0f));   // up is -Z
    }
    c[0] /= static_cast<float>(best->size());
    c[1] /= static_cast<float>(best->size());
    std::nth_element(zs.begin(), zs.begin() + static_cast<std::ptrdiff_t>(zs.size() / 2), zs.end());
    const float zMid = zs[zs.size() / 2];
    const Vec3 target{c[0], c[1], zMid};
    const Vec3 pos{c[0] - 1800, c[1] - 900, std::min(top, zMid) - 400};
    Vec3 h = sub(target, pos);
    h.z = 0;
    h = norm(h);
    const float pitch = 0.26f;   // ~15 degrees below the horizon (+Z is down)
    const Vec3 fwd = norm(Vec3{h.x * std::cos(pitch), h.y * std::cos(pitch), std::sin(pitch)});
    Vec3 right = norm(cross(kWorldUp, fwd));
    const Vec3 up = norm(cross(fwd, right));
    cam.pos[0] = pos.x; cam.pos[1] = pos.y; cam.pos[2] = pos.z;
    cam.fwd[0] = fwd.x; cam.fwd[1] = fwd.y; cam.fwd[2] = fwd.z;
    cam.up[0] = up.x; cam.up[1] = up.y; cam.up[2] = up.z;
    return true;
}

std::string WorldView::adapter() const {
    if (!d->dev) return {};
    ComPtr<IDXGIDevice> xd;
    ComPtr<IDXGIAdapter> a;
    DXGI_ADAPTER_DESC desc{};
    if (FAILED(d->dev.As(&xd)) || FAILED(xd->GetAdapter(&a)) || FAILED(a->GetDesc(&desc))) return {};
    std::string out;
    for (const wchar_t* p = desc.Description; *p; ++p) out.push_back(*p < 128 ? static_cast<char>(*p) : '?');
    return out;
}

bool WorldView::bench(const WorldCamera& cam, int frames, WorldViewBench& out) {
    out = WorldViewBench{};
    if (!d->gpu_ok() || !d->rtv || !d->dsv || frames <= 0) return false;
    D3D11_QUERY_DESC qd{D3D11_QUERY_EVENT, 0};
    D3D11_QUERY_DESC qj{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
    D3D11_QUERY_DESC qt{D3D11_QUERY_TIMESTAMP, 0};
    ComPtr<ID3D11Query> ev, disjoint, tBegin, tEnd;
    if (FAILED(d->dev->CreateQuery(&qd, &ev)) || FAILED(d->dev->CreateQuery(&qj, &disjoint)) ||
        FAILED(d->dev->CreateQuery(&qt, &tBegin)) || FAILED(d->dev->CreateQuery(&qt, &tEnd)))
        return false;
    const WorldViewStats keep = d->st;
    const double clock = d->clock;
    d->benching = true;
    // A quarter more frames first, unmeasured: the driver compiles a shader
    // on its first draw and the GPU clocks up.
    std::vector<float> cpu, gpu, wall, cycles;
    const int warm = std::max(1, frames / 4);
    for (int i = 0; i < warm + frames; ++i) {
        if (d->motion) d->clock += 1.0 / 60;   // what moves is part of the frame's cost
        ULONG64 c0 = 0, c1 = 0;
        QueryThreadCycleTime(GetCurrentThread(), &c0);
        const auto t0 = std::chrono::steady_clock::now();
        d->ctx->Begin(disjoint.Get());
        d->ctx->End(tBegin.Get());
        d->draw(cam);
        d->ctx->End(tEnd.Get());
        d->ctx->End(disjoint.Get());
        d->ctx->End(ev.Get());
        const auto t1 = std::chrono::steady_clock::now();
        QueryThreadCycleTime(GetCurrentThread(), &c1);
        BOOL done = FALSE;
        while (d->ctx->GetData(ev.Get(), &done, sizeof done, 0) == S_FALSE) {
        }
        const auto t2 = std::chrono::steady_clock::now();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
        UINT64 a = 0, b = 0;
        while (d->ctx->GetData(disjoint.Get(), &dj, sizeof dj, 0) == S_FALSE) {
        }
        d->ctx->GetData(tBegin.Get(), &a, sizeof a, 0);
        d->ctx->GetData(tEnd.Get(), &b, sizeof b, 0);
        if (i < warm) continue;
        cpu.push_back(std::chrono::duration<float, std::milli>(t1 - t0).count());
        cycles.push_back(static_cast<float>(static_cast<double>(c1 - c0) * 1e-6));
        wall.push_back(std::chrono::duration<float, std::milli>(t2 - t0).count());
        if (!dj.Disjoint && dj.Frequency > 0 && b >= a)
            gpu.push_back(static_cast<float>(static_cast<double>(b - a) * 1000.0 / static_cast<double>(dj.Frequency)));
    }
    auto stat = [](std::vector<float>& v, float& med, float& mx) {
        if (v.empty()) return;
        std::sort(v.begin(), v.end());
        med = v[v.size() / 2];
        mx = v.back();
    };
    stat(cpu, out.cpuMedian, out.cpuMax);
    stat(cycles, out.cyclesMedian, out.cyclesMax);
    stat(gpu, out.gpuMedian, out.gpuMax);
    stat(wall, out.wallMedian, out.wallMax);
    if (const std::string to = castlemist::core::env::text("GW2_MAPWIN_PARTS"); !to.empty() && d->partTables < 2) d->bench_parts(cam, frames, out.wallMedian, to);
    d->benching = false;
    d->st = keep;
    d->clock = clock;
    return true;
}
void WorldView::set_sky_time(WorldSkyTime t) { d->skyTime = t; }
WorldSkyTime WorldView::sky_time() const { return d->skyTime; }
int WorldView::sky_mode() const {
    const Impl::SkyGPU* k = d->current_sky();
    return k ? k->mode : -1;
}

void WorldView::set_shading(WorldShading s) { d->shading = s; }
WorldShading WorldView::shading() const { return d->shading; }
void WorldView::set_material_settings(const WorldMaterialSettings& s) { d->mat = s; }
const WorldMaterialSettings& WorldView::material_settings() const { return d->mat; }

void WorldView::set_motion(bool on) { d->motion = on; }
bool WorldView::motion() const { return d->motion; }
void WorldView::set_wind(bool on) { d->wind = on; }
bool WorldView::wind() const { return d->wind; }
castlemist::world::WindNow WorldView::wind_now() const { return d->windNow; }
void WorldView::set_effects(bool on) { d->fx.set_on(on); }
bool WorldView::effects() const { return d->fx.on(); }
void WorldView::set_effects_most(size_t particles) { d->effectsMost = particles; }
WorldMarkers& WorldView::markers() { return d->markers; }
void WorldView::set_shadow_map(std::shared_ptr<const WorldShadowMap> map) { d->shadows.set(std::move(map)); }
void WorldView::set_mirror_files(std::function<std::vector<uint8_t>(uint32_t)> read) {
    d->volumes.read_with(read);
    d->mirror.read_with(std::move(read));
}
void WorldView::show_mirror(bool on) { d->mirrorOn = on; }
bool WorldView::mirror_changing() const { return d->mirrorOn && world_shading_uses_game(d->shading) && d->mirror.busy(); }
void WorldView::settle_mirror(const WorldCamera& cam) {
    d->mirror.settle(d->env, cam.pos);
    float at[2];
    d->place_looked_at(cam, at);
    if (d->lamps_on() && d->shading == WorldShading::InGame) d->volumes.settle(at);
}
void WorldView::begin_shot(const WorldCamera& cam) {
    d->lights.restart();
    settle_mirror(cam);
}
void WorldView::set_lamps(bool on) { d->lampsAlone = on; }
void WorldView::show_lamps(const std::vector<CineLamp>& lamps) { d->lights.set_passing(lamps); }
bool WorldView::lamps_changing() const {
    return d->lamps_on() && (d->lights.fading() || (d->shading == WorldShading::InGame && d->volumes.busy()));
}
void WorldView::set_shadows(bool on) { d->shadows.show(on); }
WorldShadowState WorldView::shadow_state() const {
    return d->shadows.failed() ? WorldShadowState::Failed : d->shadows.have() ? WorldShadowState::Ready
           : d->shadows.loading() ? WorldShadowState::Sending : WorldShadowState::None;
}
bool WorldView::set_curtain(const std::array<float, 4>& color) { return d->curtain.set(color); }
WorldMarkers& WorldView::live_signs() { return d->live; }
WorldMarkers& WorldView::tool_signs() { return d->toolSigns; }
WorldMarkers& WorldView::path_signs() { return d->pathSigns; }
void WorldView::set_changes(std::shared_ptr<const std::vector<WorldChangeShape>> shapes) { d->changes.set(std::move(shapes)); }
WorldMarkers& WorldView::change_signs() { return d->changeSigns; }
void WorldView::set_ground_kinds(bool on, int only) { d->ground.choose(on, only); }
void WorldView::set_unseen_walls(bool on) { d->walls.show(on); }
void WorldView::ray(int sx, int sy, const WorldCamera& cam, float origin[3], float dir[3]) const {
    world_camera_ray(cam, d->w, d->h, sx, sy, origin, dir);
}
void WorldView::add_effects(const std::vector<WorldEffectLoad>& batch) {
    for (const WorldEffectLoad& l : batch) {
        if (!l.fx || l.model >= d->instOf.size()) continue;
        d->place_effects(l.model, l.fx);
        d->fxOf.insert_or_assign(l.model, l.fx);
    }
}
bool WorldView::effect_sphere(const float from[3], int model, float centre[3], float& radius) const {
    return d->fx.nearest(from, model, centre, radius);
}
void WorldView::set_time(double seconds) {
    d->clock = seconds;
    d->change_parts();
}
double WorldView::time() const { return d->clock; }
bool WorldView::animating() const {
    return d->materials_look() && d->motion &&
           (d->skyDraw.runs(sky_mode(), d->flare_mode(), d->sky_shown()) || (d->lamps_on() && d->lights.flickers()) || (d->fx.on() && d->weather.shown() > 0) || (d->fx.showing() && d->effects_drawn()) || d->scrollingMaterials > 0 || d->groundMoves || d->hasWater || !d->rivers.empty() || d->st.animated > 0 || d->st.plantsMoved > 0 || d->slides || d->billboards.swinging() || d->decals.moving() ||
            (world_shading_uses_game(d->shading) && (d->glows || d->game.scrolls())));
}

bool WorldView::focus_animated(WorldCamera& cam) const {
    const InstCPU* in = d->nearest_animated(cam.pos);
    if (!in) return false;
    Vec3 f{cam.fwd[0], cam.fwd[1], cam.fwd[2]};
    if (!(dot(f, f) > 1e-12f)) f = Vec3{1, 0, 0};
    f = norm(f);
    const float back = 4.0f * in->radiusW;
    cam.pos[0] = in->centerW[0] - f.x * back;
    cam.pos[1] = in->centerW[1] - f.y * back;
    cam.pos[2] = in->centerW[2] - f.z * back;
    return true;
}

bool WorldView::animated_screen_rect(const WorldCamera& cam, int rect[4]) const {
    const InstCPU* in = d->nearest_animated(cam.pos);
    if (!in) return false;
    return d->sphere_screen_rect(cam, in->centerW, in->radiusW, rect);
}

void WorldView::set_foliage_show(FoliageShow s) { d->folShow = s; }
void WorldView::set_foliage_distance_scale(float scale) {
    d->folScale = (scale > 0 && std::isfinite(scale)) ? scale : 1.0f;
}
float WorldView::foliage_fade_quality_scale() const { return d->folQuality; }

bool WorldView::focus_foliage(WorldCamera& cam, float quantile, bool collidersOnly) const {
    float pos[3], fwd[3];
    if (!d->fol || !foliage_focus_view(*d->fol, quantile, collidersOnly, pos, fwd)) return false;
    const Vec3 f{fwd[0], fwd[1], fwd[2]};
    const Vec3 right = norm(cross(kWorldUp, f));
    const Vec3 up = norm(cross(f, right));
    for (int k = 0; k < 3; ++k) { cam.pos[k] = pos[k]; cam.fwd[k] = fwd[k]; }
    cam.up[0] = up.x; cam.up[1] = up.y; cam.up[2] = up.z;
    return true;
}

bool WorldView::focus_zone_tree(WorldCamera& cam, int rect[4]) {
    const int i = d->nearest_zone_tree(cam.pos);
    if (i < 0) return false;
    const float* sp = &d->fol->sphere[static_cast<size_t>(i) * 4];
    Vec3 f{cam.fwd[0], cam.fwd[1], cam.fwd[2]};
    if (!(dot(f, f) > 1e-12f)) f = Vec3{1, 0, 0};
    f = norm(f);
    const float back = 4.0f * sp[3];
    cam.pos[0] = sp[0] - f.x * back;
    cam.pos[1] = sp[1] - f.y * back;
    cam.pos[2] = sp[2] - f.z * back;
    set_layer(WorldLayer::Collision, true);
    rect[0] = rect[1] = rect[2] = rect[3] = 0;
    d->sphere_screen_rect(cam, sp, sp[3], rect);
    return true;
}

std::vector<std::string> WorldView::warnings() const {
    std::vector<std::string> w = material_setting_warnings(d->mat);
    if (d->waterNoPreset)
        w.push_back("water: no preset for lighting preset " + std::to_string(d->waterPresetIndex) +
                    "; flat water (note \xc2\xa7" "6)");
    if (d->clipMisses > 0)
        w.push_back(std::to_string(d->clipMisses) +
                    " animated placements name no clip of their model; drawn in bind pose");
    if (d->clipDecodeFails > 0)
        w.push_back(std::to_string(d->clipDecodeFails) +
                    " animated placements name a clip that failed to decode; drawn in bind pose");
    if (d->skinMisses > 0)
        w.push_back(std::to_string(d->skinMisses) +
                    " animated placements name a clip of a model without a skin stream (no joints, or prepared "
                    "without skin); drawn in bind pose");
    if (d->shading == WorldShading::Shader) {
        w.push_back("shader: game shaders draw static props within " + std::to_string(static_cast<int>(d->mat.shaderRange)) +
                    " units, at most " + std::to_string(d->mat.shaderMaxInstances) +
                    " (castlemist's choice); terrain, water, animated props and the rest keep the Materials look");
        w.push_back("shader: ModelColor = 0.5 on props (neutral of albedo * ModelColor * 2, UNPROVEN), plants have their own; wind, local lights, "
                    "shadows and fog are off; env cube grey");
    }
    if (d->shading == WorldShading::InGame) {
        w.push_back("in-game: every prop in the far plane and frustum draws with its game shader every frame, LOD "
                    "by screen size; no range, cap or draw budget (game materials still build as they stream in, "
                    "nearest first, under a 4 ms per-frame build budget)");
        w.push_back("in-game: ModelColor = 0.5 on props (UNPROVEN), plants have their own; blur by distance is "
                    "off; env cube grey (map-game-look-plan.md \xc2\xa7" "4)");
        if (d->mat.picture == PictureLook::Low)
            w.push_back("in-game: Picture is Low: no shadows in corners, no shine from the materials' gloss, no smooth edges, light rays or "
                        "light adjustment (gw2-engine-last-picture.md)");
        else
            w.push_back("in-game: the last picture steps are the game's (gw2-engine-last-picture.md); a surface whose material has no normal "
                        "pass of its own gets a stand-in gloss, and characters keep the plain light");
        w.push_back("in-game: animated props draw on their own game shaders: smooth-skinned meshes with the skinned "
                    "VS (variant 1) and the clip's pose as grbones (layout PROVEN from its DXBC), rigid attaches with "
                    "their bone folded into World (the client's rule); the pose is castlemist's clip playback "
                    "(every placement at phase 0 and looping, UNPROVEN), bones by skeleton index (equivalent to the "
                    "client's per-mesh binding slots); map-game-look-plan.md \xc2\xa7" "8");
        if (d->st.shaderAnimated > 0 || d->game.skin_models_failed() > 0)
            w.push_back("in-game: " + std::to_string(d->st.shaderAnimated) +
                        " animated placement(s) in view keep the Materials skinned pass: their model's skinned VS "
                        "failed to build (" + std::to_string(d->game.skin_models_failed()) +
                        " model(s)), or a vertex indexes a bone past the pose or the shader's 255-entry palette");
        if (d->game.skin_models_unskinned() > 0)
            w.push_back("in-game: " + std::to_string(d->game.skin_models_unskinned()) +
                        " model(s) have a smooth-skinned mesh whose shader has no skinned program; drawn unskinned "
                        "(bind pose) with the plain VS, as the client's BgfxShader_FindVsVariant falls back");
        w.push_back("in-game: foliage draws with its model's game shader up to the middle of its fade band and "
                    "not beyond (the game fades whole chunks over time there; its stipple fade, fxclr / "
                    "StippleDensity, is not traced); no wind");
        w.push_back("in-game: terrain draws with each chunk's lo-res shader everywhere (the hi-res switch is UNPROVEN); "
                    "textures bound by texIndexArray position (UNPROVEN in client code), TexTransform0/1 identity; "
                    "ground repeats are each chunk's stored number; a chunk whose shader did not read keeps the "
                    "Materials terrain");
        if (d->terrAmatsFailed > 0)
            w.push_back("in-game: " + std::to_string(d->terrAmatsFailed) +
                        " terrain shader(s) did not read; their chunks keep the Materials terrain");
        if (d->waterHasPreset) {
            const auto& st = d->st;
            if (st.waterGameState == 3)
                w.push_back("in-game: the water's game material (shader " + std::to_string(d->waterPreset.materialFileId) +
                            ") failed to trace or build, or no terrain lies under the plane; the water keeps the "
                            "Materials preset water (map-game-look-plan.md \xc2\xa7" "7)");
            else
                w.push_back("in-game: water draws with its preset's game material (shader " +
                            std::to_string(d->waterPreset.materialFileId) +
                            ") over a grid at the water plane where the terrain lies below it or is missing, out to "
                            "the map bounds (at most 256 cells a side, castlemist's choice), and over the extra water "
                            "surfaces; until it is ready "
                            "the Materials preset water stands in");
            w.push_back("in-game: water reflection = sky, Materials terrain and static props (not NO_REFLECTION) from "
                        "the mirrored camera at half size; no foliage, animated props or game shaders in it, env cube "
                        "unused (BlurryWater 0), shore-churn stencil id 0 everywhere, no map shadow on it (castlemist's "
                        "choices, map-game-look-plan.md \xc2\xa7" "7)");
        }
        if (d->rivers.failed_game() > 0)
            w.push_back("in-game: " + std::to_string(d->rivers.failed_game()) + " of " + std::to_string(d->rivers.count()) +
                        " rivers did not get their game shader; they keep the Materials look");
        const int fs = d->game_fog_slot();
        if (!d->mat.fog)
            w.push_back("in-game: Fog off (map window toggle): the game shaders' fog uniforms are zero and the "
                        "Materials fallbacks draw without distance fog; the game always fogs");
        else if (fs >= 0)
            w.push_back("in-game: game-shader fog from " + d->fogNote[fs] +
                        " (GrSetFog's uniforms, derived, gw2-sky.md \xc2\xa7" "A.2); "
                        "the Materials fallbacks fog towards the same FogColorFar on a linear ramp through the "
                        "game's half-way distance (castlemist's approximation, no height fog)");
        else
            w.push_back(std::string("in-game: no game-shader fog: the map has no ") +
                        (d->skyTime == WorldSkyTime::Night ? "night" : d->skyTime == WorldSkyTime::Dusk ? "day and night" : "day") + " haze slot");
    }
    if ((d->skyTime == WorldSkyTime::Night || d->skyTime == WorldSkyTime::Dusk) && d->materials_look() && !d->hour_light())
        w.push_back("night: the map has no night light of its own; lit as by day");
    return w;
}

bool WorldView::capture_chunk_albedo(size_t chunk, int size, std::vector<uint8_t>& rgba) {
    rgba.clear();
    if (!d->gpu_ok() || size <= 0 || size > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) return false;
    const ChunkGPU* found = nullptr;
    for (const ChunkGPU& c : d->chunks)
        if (c.src == chunk) { found = &c; break; }
    if (!found || !d->chunk_textured(*found)) return false;
    const ChunkGPU& g = *found;

    // Its own target and staging copy: the swap chain's targets are not touched.
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = static_cast<UINT>(size);
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> rt, stg;
    ComPtr<ID3D11RenderTargetView> rtv;
    if (FAILED(d->dev->CreateTexture2D(&td, nullptr, &rt)) ||
        FAILED(d->dev->CreateRenderTargetView(rt.Get(), nullptr, &rtv)))
        return false;
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(d->dev->CreateTexture2D(&td, nullptr, &stg))) return false;

    // Orthographic, top down over the chunk's rect (row vectors, translation
    // in the last row): x0 -> NDC -1 (column 0, west), y1 -> NDC +1 (row 0,
    // north). No depth buffer is bound, so nothing is depth tested.
    const float x0 = g.rect[0], y0 = g.rect[1], x1 = g.rect[2], y1 = g.rect[3];
    const float hx = 0.5f * (x1 - x0), hy = 0.5f * (y1 - y0);
    if (!(std::fabs(hx) > 0) || !(std::fabs(hy) > 0)) return false;
    WorldCB c{};
    c.viewProj.m[0] = 1.0f / hx;
    c.viewProj.m[5] = 1.0f / hy;
    c.viewProj.m[12] = -(x0 + hx) / hx;
    c.viewProj.m[13] = -(y0 + hy) / hy;
    c.viewProj.m[14] = 0.5f;
    c.viewProj.m[15] = 1.0f;
    c.exposure = 1.0f;
    d->upload_world_cb(c);   // draw() writes the whole buffer again each frame

    d->ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(size), static_cast<float>(size), 0, 1};
    d->ctx->RSSetViewports(1, &vp);
    const float clear[4] = {0, 0, 0, 0};
    d->ctx->ClearRenderTargetView(rtv.Get(), clear);
    d->bind_terrain_state();
    d->use_terrain_pipeline(true);
    d->bind_chunk_material(g, true);
    d->draw_chunk(g, true);   // the albedo of hole tiles too: the capture is a texture, not the drawn surface
    d->unbind_terrain_textures();
    d->ctx->OMSetRenderTargets(0, nullptr, nullptr);   // draw() binds the swap chain's targets again
    d->ctx->CopyResource(stg.Get(), rt.Get());

    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(d->ctx->Map(stg.Get(), 0, D3D11_MAP_READ, 0, &ms))) return false;
    rgba.resize(static_cast<size_t>(size) * size * 4);
    for (int y = 0; y < size; ++y)
        std::memcpy(rgba.data() + static_cast<size_t>(y) * size * 4,
                    static_cast<const uint8_t*>(ms.pData) + static_cast<size_t>(y) * ms.RowPitch,
                    static_cast<size_t>(size) * 4);
    d->ctx->Unmap(stg.Get(), 0);
    return true;
}

WorldCamera WorldView::frame_all(float* speedHint) const {
    WorldCamera cam;
    float lo[3] = {-1000, -1000, 0}, hi[3] = {1000, 1000, 0};
    if (d->hasExtent) {
        std::memcpy(lo, d->lo, sizeof lo);
        std::memcpy(hi, d->hi, sizeof hi);
    }
    const Vec3 c{(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f};
    const float ex = hi[0] - lo[0], ey = hi[1] - lo[1], ez = hi[2] - lo[2];
    float R = 0.5f * std::sqrt(ex * ex + ey * ey + ez * ez);
    if (!std::isfinite(R) || R < 1.0f) R = 1.0f;

    // The old mesh-only map view's framing: back along -X and above the
    // highest point -- "above" is the smallest z, since up is -Z.
    const Vec3 pos{c.x - R * 0.62f, c.y, lo[2] - R * 0.28f};
    const Vec3 fwd = norm(sub(c, pos));
    Vec3 right = cross(kWorldUp, fwd);
    if (dot(right, right) < 1e-6f) right = Vec3{0, 1, 0};
    const Vec3 up = norm(cross(fwd, norm(right)));
    cam.pos[0] = pos.x; cam.pos[1] = pos.y; cam.pos[2] = pos.z;
    cam.fwd[0] = fwd.x; cam.fwd[1] = fwd.y; cam.fwd[2] = fwd.z;
    cam.up[0] = up.x; cam.up[1] = up.y; cam.up[2] = up.z;
    cam.farDist = std::max(R * 3.0f, 5000.0f);
    if (speedHint) *speedHint = std::clamp(R * 0.5f, 20.0f, 20000.0f);
    return cam;
}

} // namespace castlemist::render
