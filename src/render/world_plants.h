/// @file
/// @brief Plants in the wind (docs/research/gw2-plant-wind.md): the game's two formulas, for grass and for trees, in
///        the Materials look's vertex shaders and in the light pre-pass of the looks with the game's own shaders.
///
/// Only what is drawn moves: picking, walking and culling keep the shape the plant is stored in.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include "castlemist/world/map_wind.h"

#include <d3d11.h>

#include <cstdint>
#include <string>

namespace castlemist::render {

inline constexpr UINT kPlantCBSlot = 6;         ///< b6 of the vertex shader
inline constexpr UINT kPlantStream = 4;         ///< vertex buffer slot of the vertex colours (GVertex::col)

/// @brief The shaders' constants (register b6): the wind as the game's own shaders get it, and one material's values.
struct PlantCB {
    float wind[4] = {0, 0, 0, 0};    ///< Wind: units a second; w its length
    float gust[4] = {0, 0, 0, 0};    ///< WindGust: the same for the gust on top of it
    float sway[4] = {0, 0, 0, 0};    ///< VegPara (ModelMaterialCPU::plantSway)
    float kind = 0, seconds = 0;     ///< ModelMaterialCPU::plant; the shaders' Time.x
    float _pad[2] = {0, 0};

    /// Whether there is any wind.
    bool blows() const { return wind[3] > 0 || gust[3] > 0; }
};
static_assert(sizeof(PlantCB) == 64);

/// @brief The constants of @p w at @p seconds of the view's clock, without a material.
PlantCB plant_wind(const castlemist::world::WindNow& w, double seconds);

/// @brief The cbuffer and `plant_move(place, normal, colour, r0, r1, r2)`: where the wind takes a corner of a plant.
///        All in the model's space; r0 to r2 are the columns of its world matrix, colour is the vertex's as the game's
///        shader reads it (x the branches, y the phase, z the leaf edges, w the main bend).
extern const char* const kPlantHlsl;

/// @brief @p source (kPropMat, foliage_source, or those with layers) with its vertices moved by plant_move; it then
///        reads COLOR from kPlantStream too. Empty when @p source lost a line it needs.
std::string plant_source(std::string source);

/// @brief The light pre-pass's vertex shader for many copies of a plant (kNormalGBufferInst with the same move).
std::string plant_normals_source();

/// @brief The same move in the vertex shaders of a model on show (plant_view.cpp).
enum class PlantPass : int {
    Model,     ///< kModel, the Materials look
    Normals,   ///< kNormalGBuffer, the light pre-pass
    Outline,   ///< kHighlight, a picked part
};
/// @brief Empty when the shader lost a line it needs.
std::string plant_view_source(PlantPass pass);

} // namespace castlemist::render
