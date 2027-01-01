/// @file
/// @brief WorldView's In-game shading: the pure rules that replace the Shader
///        pass's range and instance cap (docs/research/map-game-look-plan.md
///        §3) -- the LOD of a game-drawn instance, the fog uniforms and the
///        Fog toggle, the water maths and the skinned bone palette. No
///        Direct3D; the render tests check them without a device.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <array>
#include <cstddef>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_view.h"
#include "castlemist/world/world_scene.h"

#include "detail/math.h"

namespace castlemist::render {

/// One terrain vertex for the game's terrain shaders (In-game shading): the
/// first 72 bytes of a GVertex, field for field, so game_input_layout's
/// offsets and the light pre-pass's layout read it unchanged with this
/// stride. TEXCOORD0 is the page UV, TEXCOORD1 the ground UV
/// (gw2-world-materials.md §1.5, PROVEN per AMAT); TEXCOORD2 is the ground
/// UV of the third set, for the AMATs that give the first ground texture a
/// set of its own (197591, 1151160 and three more). Each set repeats as
/// often as the chunk's `tiling` byte of that set says (§1.6).
struct GameTerrainVtx {
    float px, py, pz;
    float nx, ny, nz;
    float tx, ty, tz;      ///< along increasing s (east), UNPROVEN sign (note §1.2)
    float bx, by, bz;      ///< along increasing t (south)
    float u0, v0;          ///< TEXCOORD0: page UV
    float u1, v1;          ///< TEXCOORD1: ground UV
    float u2, v2;          ///< TEXCOORD2: ground UV of the third set
};
static_assert(sizeof(GameTerrainVtx) == 72, "GameTerrainVtx is GVertex's first 72 bytes");
static_assert(offsetof(GVertex, u) == offsetof(GameTerrainVtx, u0) &&
                  offsetof(GVertex, uv1) == offsetof(GameTerrainVtx, u1) &&
                  offsetof(GVertex, uv1) + 8 == offsetof(GameTerrainVtx, u2) &&
                  offsetof(GVertex, tx) == offsetof(GameTerrainVtx, tx) &&
                  offsetof(GVertex, bx) == offsetof(GameTerrainVtx, bx),
              "GameTerrainVtx must keep GVertex's offsets");

/// The game-shader vertices of one terrain chunk (In-game shading): @p n x @p n
/// samples, row-major, row 0 north, column 0 west, as TerrainChunk::heights;
/// @p pos and @p nrm 3 floats per sample (map space). The chunk coordinate is
/// s = i/(n-1) east, t = j/(n-1) south; TEXCOORD0 = @p pickerOffset +
/// @p pickerScale * (s, t) (the chunk's sub-rect of its page, PROVEN,
/// gw2-world-frame.md §4.3), TEXCOORD1 = ground_uv(s, t, @p groundRepeats),
/// TEXCOORD2 = ground_uv(s, t, @p groundRepeats2) (world/terrain_blend.h; a
/// negative @p groundRepeats2 means "as @p groundRepeats"). Tangent and bitangent: the unit
/// position differences along +s and +t (central inside, one-sided at the
/// edges). Empty when @p n < 2 or the arrays are short.
std::vector<GameTerrainVtx> game_terrain_vertices(int n, const std::vector<float>& pos, const std::vector<float>& nrm,
                                                  const float pickerOffset[2], float pickerScale, float groundRepeats,
                                                  float groundRepeats2 = -1.0f);

/// Whether the terrain texture of role @p r is sampled clamped: the blend and modx
/// pages. A page covers 4x4 chunks once and does not tile, so at its edge a wrapping
/// sampler mixes in the page's far side (a line one page texel wide, a cross where four
/// pages meet). The ground textures tile and wrap.
inline bool game_terrain_role_clamps(castlemist::world::TerrainTexRole r) {
    return r == castlemist::world::TerrainTexRole::Blend || r == castlemist::world::TerrainTexRole::Modx;
}

/// One env haze slot as the fog reads it (Extractor::MapHaze's fields, colours
/// RGBA 0..1 as parsed from the stored B, G, R, A bytes).
struct GameHaze {
    float nearColor[4] = {0, 0, 0, 0}, farColor[4] = {0, 0, 0, 0}, heightColor[4] = {0, 0, 0, 0};
    float distRange[2] = {0, 0}, heightRange[2] = {0, 0};
    float depthCue = 0;
};

/// The game shaders' fog uniforms (VSCalculateFog's inputs), as GrSetFog
/// stores them (gw2-sky.md §A.2, derived from static code).
struct GameFog {
    float nearMinusFar[4] = {0, 0, 0, 0};   ///< FogColorNearMinusFar = near - far (all four)
    float colorFar[4] = {0, 0, 0, 0};       ///< FogColorFar
    float colorHeight[4] = {0, 0, 0, 0};    ///< FogColorHeight
    float depthCue[4] = {0, 0, 0, 0};       ///< FogDepthCue (broadcast)
    float param0[4] = {0, 0, 0, 0};         ///< FogParam0 = (1/(d1-d0), -d0/(d1-d0), 1/(h1-h0), -h0/(h1-h0))
};

/// GrSetFog's stores for @p h. An empty or inverted range (d1 <= d0, or
/// h1 <= h0) gets 0 in its two FogParam0 lanes, so its fog term is 0
/// everywhere (castlemist's choice: the client would divide by zero).
GameFog game_fog_uniforms(const GameHaze& h);

/// VSCalculateFog (gw2-sky.md §A.2, the HLSL text in Gw2-64.exe) at
/// @p dist from the camera and world height @p z (map space as stored):
/// the fog colour premultiplied by its weight (rgb) and the weight (a).
/// The material shader then lerps its colour towards it. For the tests and
/// the warnings; the game's VS computes the same on the GPU.
void game_fog_eval(const GameFog& f, float dist, float z, float out[4]);

/// The linear fog ramp (start, end) the Materials-look fallbacks use under
/// In-game so they sit in the same haze as the game shaders: start = d0 and
/// end = d0 + 2 (d1 - d0), which crosses the game's 1 - 2^-(d-d0)/(d1-d0) at
/// its half-way point d1 (castlemist's approximation; no height fog). False
/// (and nothing written) when @p f has no distance term.
bool game_fog_linear_ramp(const GameFog& f, float& start, float& end);

/// The fog the frame's game shaders get (map window Fog toggle,
/// WorldMaterialSettings::fog): @p f when @p fogOn and @p f is non-null, else
/// all zero, which VSCalculateFog weighs 0 at every distance and height
/// (game_fog_eval's alpha is 0: the material colour is left as it is). Shader
/// shading passes null: its base uniforms always had the zeros.
GameFog game_fog_for_frame(const GameFog* f, bool fogOn);

/// The Materials-look distance fog (world_view_shaders.h: saturate((d -
/// start) / max(1, end - start)), then lerp towards the fog colour) at
/// distance @p dist. For the tests; the shaders compute the same.
float world_fog_factor(float dist, float start, float end);

/// The Materials-look fog ramp with the Fog toggle off: a start no distance
/// reaches, so world_fog_factor is 0 everywhere (sky and clear colour stay).
void world_fog_ramp_off(float& start, float& end);

/// The LOD a game-drawn instance uses: the props' screen-size rule
/// (world_draw.cpp screen_lod: radius / distance above 0.20 -> 0, 0.06 -> 1,
/// 0.02 -> 2, else 3), clamped to the model's @p lodCount LODs. 0 when
/// @p lodCount <= 1 or the distance is not finite.
/// @p switchAt (InstCPU::lodAt): nearer than the game's own two switch distances, measured
/// to the sphere's edge, it keeps the game's finer LOD, unless it is a speck on screen.
int game_lod(float radiusW, float d2, int lodCount, const float* switchAt = nullptr);

/// @name In-game animated props (docs/research/map-game-look-plan.md §8)
/// How a placement that plays a clip draws on its AMAT's game shaders. What
/// the shaders read is PROVEN from their DXBC (AMATs 75863, 22906, 85101,
/// 14084: the skinned VS variant 1 declares `mat4 grbones[255]` after its
/// TexTransforms (byte 368 in 75863's, 304 in 22906's; WorldGamePass takes it
/// from each shader's uniform table), reads BLENDINDICES as uint4, shifts each index left by 2 and dots rows
/// 0..2 of each palette entry with (POSITION, 1), weighted by BLENDWEIGHT,
/// not renormalised, into the world position it then fogs and projects with
/// ViewProjection; it declares `View` where the plain VS declares `World`).
/// @{

/// GR_FVF bits a mesh's vertex feed carries (gr_fvf.h): blend weights and
/// blend indices. Both set is the feed BgfxDraw_MeshDrawLoop (0x140AB2CA0)
/// draws with VS variant 1, the skinned one.
inline constexpr uint32_t kGameFvfWeights = 0x2, kGameFvfGroup = 0x4;

/// How a submesh of an animated model follows the pose.
enum class GameSkinKind : uint8_t {
    Static,   ///< no bone binding: the instance's World
    Rigid,    ///< one bone binding, no per-vertex weights: variant 0 with that bone folded into World
    Smooth,   ///< weights and indices: variant 1, the grbones palette
};

/// The kind of a ModelMeshCPU: Smooth when @p fvf carries weights and
/// indices and @p hasSkin; Rigid when @p hasSkin without them
/// (model_preview.cpp's rigid attach: every vertex bound to one bone); else
/// Static. The rigid rule is the client's (gw2-animation-banks.md "Rigid
/// attach": the bone's animated world matrix becomes the surface transform).
GameSkinKind game_mesh_skin_kind(bool hasSkin, uint32_t fvf);

/// The `grbones` entries for one draw: for each bone b of @p pose (16 floats
/// per bone, granny::skinMatrix as pose_palette writes it: row-major,
/// row-vector), C = pose[b] * @p world, stored as the bgfx uniform layout of
/// a row-vector matrix (transposed, as World is written), so the VS's row k
/// dotted with (p, 1) is (p C)_k. The first min(bones, @p maxBones) entries
/// (the shader's declared count; WorldGamePass::can_animate checks no vertex
/// indexes past them). False, @p out cleared, when @p pose is empty or not a
/// multiple of 16, or @p maxBones <= 0.
bool game_bone_palette(const std::vector<float>& pose, const Mat4& world, int maxBones, std::vector<float>& out);

/// The skinned VS's position maths on the CPU, for the tests: sum over k of
/// wt[k] * (rows 0..2 of palette entry idx[k]) . (p, 1). An index at or past
/// @p count reads zeros, as an out-of-range constant read does.
void game_skin_point(const std::vector<float>& palette, size_t count, const uint32_t idx[4], const float wt[4],
                     const float p[3], float out[3]);

/// The World a Rigid submesh draws with: pose[@p bone] * @p world (row-vector);
/// @p world when the bone is out of range.
Mat4 game_rigid_world(const std::vector<float>& pose, int bone, const Mat4& world);
/// @}

/// @name In-game water (docs/research/map-game-look-plan.md §7)
/// The env water AMAT 187551 (VS 0, PS 3 in the current dat) as WorldView
/// feeds it. What the shader reads is PROVEN from its DXBC; what the client
/// writes into the uniforms it fills itself (wtrprm*, wtrclr*, BlurryWater)
/// is castlemist's reading of the preset and is UNPROVEN unless said.
/// @{

/// One vertex of the water mesh: VS 0's inputs POSITION, NORMAL and COLOR
/// (only COLOR.w is read, squared, as the depth weight; R8G8B8A8_UNORM).
struct GameWaterVtx {
    float px, py, pz;
    float nx, ny, nz;
    uint8_t rgba[4];
};
static_assert(sizeof(GameWaterVtx) == 28, "GameWaterVtx: the water input layout hardcodes the stride");

/// The water mesh: a grid at the water height over the cells of the terrain
/// height grid that dip below it.
struct GameWaterMesh {
    std::vector<GameWaterVtx> verts;
    std::vector<uint32_t> indices;
    int cells = 0;   ///< grid cells kept (two triangles each)
};

/// Boxes around the water, one for each square of the map with some in it: the least x, y, z, then the greatest,
/// with room for waves.
std::vector<std::array<float, 6>> game_water_boxes(const GameWaterMesh& mesh);
/// Whether one of @p boxes may reach into the picture; false only when none does.
bool any_box_in_view(const std::vector<std::array<float, 6>>& boxes, const float planes[6][4]);

/// COLOR.w of a water vertex @p depth map units above the ground under it:
/// 255 saturate(depth / @p depthAttenuation), rounded; 255 when
/// depthAttenuation <= 0. The shader squares it into the weight that tints
/// the refraction, scales its distortion and fades the pattern. The game
/// does the same per vertex (docs/research/gw2-proofs-maps.md §1).
uint8_t game_water_depth_alpha(float depth, float depthAttenuation);

/// The water mesh over the terrain height grid @p z (@p w x @p h, row-major;
/// texel (i, j) at map (origin[0] + i step[0], origin[1] - j step[1]), as
/// WorldView's HeightGrid): one vertex per sample of a grid coarsened so
/// neither side passes @p maxCells cells, at height @p planeZ, normal up
/// (0, 0, -1); a cell is kept when any fine sample inside it lies below the
/// plane (z > planeZ: up is -Z) or has no terrain (not finite: open water).
/// COLOR.w = game_water_depth_alpha of the coarse sample's depth (255 where
/// it has no terrain). With @p bounds (x0, y0, x1, y1, any order), up to four
/// more quads cover the part of that rectangle outside the grid, deep: the
/// open sea past the terrain. Empty when the grid is unusable.
GameWaterMesh game_water_mesh(const std::vector<float>& z, int w, int h, const float origin[2], const float step[2],
                              float planeZ, float depthAttenuation, int maxCells, const float* bounds = nullptr);

/// Adds the extra water surfaces of @p w to @p m, each at its own height. One with a soft edge gets the depth over
/// @p ground in COLOR.w as the plane's mesh has it, the others count as deep.
void add_game_water_surfaces(GameWaterMesh& m, const castlemist::world::Water& w, const castlemist::world::Terrain& ground,
                             float depthAttenuation);

/// A water preset colour as the shader's wtrclrs / wtrclrd / wtrclrp: bytes
/// 2, 1, 0 as R, G, B and byte 3 / 255 as A: the game's own order
/// (docs/research/gw2-proofs-maps.md §1).
void game_water_colour(const uint8_t stored[4], float out[4]);

/// The client-filled uniforms of AMAT 187551 (VS wtrprmv / wtrprmd /
/// wtrprme, PS wtrprmp / wtrclrs / wtrclrd / wtrclrp / BlurryWater).
struct GameWaterUniforms {
    float prmv[4] = {0, 0, 0, 0};    ///< xy: bump 0 / 1 tiling; zw: pattern scroll
    float prmd[4] = {0, 0, 0, 0};    ///< bump 0 scroll (xy), bump 1 scroll (zw)
    float prme[4] = {0, 0, 0, 0};    ///< x: pattern tiling
    float prmp[4] = {0, 0, 0, 0};    ///< bump 0 / 1 normal gain, screen bend, fresnel power
    float clrs[4] = {0, 0, 0, 0};    ///< shallow colour (a: pattern weight at the shore)
    float clrd[4] = {0, 0, 0, 0};    ///< deep colour (a: 0)
    float clrp[4] = {0, 0, 0, 0};    ///< twice the pattern colour (a: pattern opacity)
    float blurry[4] = {0, 0, 0, 0};  ///< BlurryWater: x/y env-cube share, z its mip
};

/// Map units a water texture moves in one second at speed 1.
inline constexpr double kWaterSpeedUnits = 32.0;

/// GameWaterUniforms from preset @p w at @p seconds, as the game fills them
/// each frame (docs/research/gw2-proofs-maps.md §1). A texture repeats
/// bumpTile (patternTile) times per @p tileUnit = 3072 units, one ground
/// chunk, and moves speed * kWaterSpeedUnits units a second toward the angle
/// (degrees when @p angleDegrees); the texture itself is not turned.
/// prmp = (bumpScale0, bumpScale1, bumpAmount / 1024, surfaceFresnel);
/// clrs.a = patternEdge, clrd.a = 0, clrp.rgb = twice patternColor.
/// BlurryWater is 0, the game's own default (the planar reflection alone).
GameWaterUniforms game_water_uniforms(const castlemist::model::Extractor::MapEnvWater& w, double seconds,
                                      float tileUnit, bool angleDegrees);

/// The camera the reflection target is drawn from: @p c mirrored in the
/// plane z = @p planeZ (position and forward), with up the negated mirror of
/// c's up. That keeps the camera right-handed (no winding flip) and draws the
/// reflection upside down, which is how PS 3 samples it: at
/// (u, 1 - v) of the screen position (PROVEN from its DXBC).
WorldCamera game_water_mirror(const WorldCamera& c, float planeZ);

/// Clips @p vp (row-vector view * proj for @p mirror at @p aspect, D3D 0..1
/// depth) at the water plane: column 2 becomes s (0, 0, -1, planeZ + bias),
/// so clip z < 0 below the water and the near plane lies on it (Lengyel's
/// oblique near plane); s, the largest that keeps every far-plane corner
/// above the water inside the far plane. False, @p vp untouched, when no
/// far corner is above the water (nothing there to reflect).
bool game_water_oblique(Mat4& vp, const WorldCamera& mirror, float aspect, float planeZ, float bias);

/// ScreenDims as PS 3 reads it: (1/w, 1/h, near, far). Its refraction test
/// and shore fade only work out with zw = (near, far): z/(w - d (w - z))
/// is then view depth / far for a D3D depth d, and depth * far - near -
/// clip z the water depth along the view ray (derived from the DXBC; the
/// other game shaders read only xy, so this is the water's own frame).
void game_water_screen_dims(int width, int height, float farDist, float out[4]);

/// The scene depth PS 3 samples (role 35) for D3D depth @p d: view depth /
/// far = near / (far - d (far - near)). What WorldView's depth resolve writes.
float game_water_linear_depth(float d, float nearZ, float farZ);
/// @}

} // namespace castlemist::render
