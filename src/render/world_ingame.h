/// @file
/// @brief WorldView's In-game shading: the pure rules that replace the Shader
///        pass's range and instance cap (docs/research/map-game-look-plan.md
///        §3) -- the LOD of a game-drawn instance and the adaptive draw-call
///        budget. No Direct3D; the render tests check them without a device.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <climits>
#include <cstddef>
#include <vector>

#include "castlemist/extract/model_types.h"

namespace castlemist::render {

/// One terrain vertex for the game's terrain shaders (In-game shading): the
/// first 72 bytes of a GVertex, field for field, so game_input_layout's
/// offsets and the light pre-pass's layout read it unchanged with this
/// stride. TEXCOORD0 is the page UV, TEXCOORD1 the ground UV
/// (gw2-world-materials.md §1.5, PROVEN per AMAT); TEXCOORD2 repeats the
/// ground UV for the AMATs that give the first ground texture a third set
/// (197591, 1151160; what the client writes there is UNPROVEN).
struct GameTerrainVtx {
    float px, py, pz;
    float nx, ny, nz;
    float tx, ty, tz;      ///< along increasing s (east), UNPROVEN sign (note §1.2)
    float bx, by, bz;      ///< along increasing t (south)
    float u0, v0;          ///< TEXCOORD0: page UV
    float u1, v1;          ///< TEXCOORD1: ground UV
    float u2, v2;          ///< TEXCOORD2: ground UV again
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
/// gw2-world-frame.md §4.3), TEXCOORD1 = TEXCOORD2 = (s, t) * @p groundRepeats
/// (UNPROVEN, gw2-world-materials.md §1.6). Tangent and bitangent: the unit
/// position differences along +s and +t (central inside, one-sided at the
/// edges). Empty when @p n < 2 or the arrays are short.
std::vector<GameTerrainVtx> game_terrain_vertices(int n, const std::vector<float>& pos, const std::vector<float>& nrm,
                                                  const float pickerOffset[2], float pickerScale, float groundRepeats);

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

/// The LOD a game-drawn instance uses: the props' screen-size rule
/// (world_draw.cpp screen_lod: radius / distance above 0.20 -> 0, 0.06 -> 1,
/// 0.02 -> 2, else 3), clamped to the model's @p lodCount LODs. 0 when
/// @p lodCount <= 1 or the distance is not finite.
int game_lod(float radiusW, float d2, int lodCount);

/// The In-game pass's draw-call allowance (plan §3): not a cap but a
/// controller on the UI thread's frame time. Unlimited (INT_MAX) until a
/// frame runs over the target; then the allowance follows the draws that fit
/// the target; frames well under it grow it back, and once every candidate of
/// a frame fits again it is unlimited. Candidates past the allowance draw in
/// the Materials look for that frame (nearest are taken first).
struct GameDrawBudget {
    float targetMs = 16;       ///< WorldMaterialSettings::inGameTargetMs; <= 0: always unlimited
    int floorDraws = 2000;     ///< never below this many draws
    int allowance = INT_MAX;   ///< this frame's allowance

    bool unlimited() const { return allowance == INT_MAX; }
    /// Back to unlimited (set_world, a new mode, a new target).
    void reset() { allowance = INT_MAX; }
    /// After a frame: @p frameMs its CPU time, @p used the game draws it made,
    /// @p wanted the draws its candidates asked for (used < wanted: some fell back).
    void update(float frameMs, int used, int wanted);
};

} // namespace castlemist::render
