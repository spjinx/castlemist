/// @file
/// @brief The colour of each plant of a map's zones (zon2 `hslRanges`).
///
/// Read in Gw2-64.exe (PE timestamp 1797545871): ZnModel's instance colour at 0x140cc53b0 and its
/// colour conversion at 0x140cc54f0. Rules and counts: docs/research/gw2-zone-tint.md.
#pragma once

#include "castlemist/world/zones.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include <nlohmann/json_fwd.hpp>

struct Gw2Dat;
struct ModelPreview;

namespace castlemist::world {

struct WorldScene;

/// `layerFlags` bit: the layer's plants take a colour from its hslRanges (0x140cc53b0).
inline constexpr uint32_t kZoneLayerTinted = 0x80;
/// `layerFlags` bit: the layer's subModel stays as it is (0x140cc7810).
inline constexpr uint32_t kZoneLayerSubPlain = 0x200;
/// `modelArray[].flags` bit: this model stays as it is.
inline constexpr uint32_t kZoneModelPlain = 0x400000;

/// @brief ModelColor (r, g, b; 0..255, the shaders double it) of a hue, saturation and value of 0..1.
std::array<uint8_t, 3> zone_model_color(float hue, float saturation, float value);

/// @brief A plant's colour: r | g << 8 | b << 16 | kZoneTintSet; 0 = as its textures are.
///        kZoneTintAll: its layer gives it a material that takes the colour, whatever its own does.
///        The ranges are the game's; the draw within them is ours (a hash of the plant's cell and
///        place, the same every time), because the game's depends on its build order.
uint32_t zone_instance_tint(const ZoneScatter& z, const ZoneInstance& i);
inline constexpr uint32_t kZoneTintSet = 1u << 24, kZoneTintAll = 1u << 25;

/// @brief What the shaders multiply the texture by, linear: (2 c)^2.2 of each byte.
std::array<float, 3> zone_tint_linear(uint32_t tint);

/// @brief Whether AMAT @p amatFile's picked shaders put ModelColor on the whole texture, as
///        ModelMaterialCPU::placement_tints. Read once per file; thread-safe.
bool amat_takes_color(Gw2Dat& dat, const nlohmann::json& tpl, uint32_t amatFile);

/// @brief Sets ZoneLayer::materialTakesColor of every layer with a material of its own.
void read_zone_layer_materials(Gw2Dat& dat, const nlohmann::json& tpl, ZoneScatter& z);

/// @brief Per material of @p preview, whether it takes a plant's colour (placement_tints); empty when model
///        @p model of the scene is no zone model.
std::vector<uint8_t> zone_model_materials(const WorldScene& s, uint32_t model, const ModelPreview& preview);

} // namespace castlemist::world
