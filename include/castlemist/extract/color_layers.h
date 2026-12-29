/// @file
/// @brief The colour layers of a GW2 material, worked out from its own pixel shader.
///
/// Many map objects draw more than one colour texture: a painted trim over the wood, snow
/// over a rock, a dirt map times all of it. find_color_layers() runs the shader's own
/// arithmetic (native/dxbc_slice.hpp) on made-up texel values and fits the answer to
///
///     colour = lerp(... lerp(base, layer1, w1) ..., layerN, wN), a stretch of it times 2 x mod
///
/// Nothing is taken from names or tables: a rule is only returned when it gives the shader's
/// own result for values it was not fitted on (docs/research/gw2-map-layers.md).
/// @ingroup extract
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace castlemist::model {
struct AmatSet;
}

namespace castlemist::extract {

/// @brief How one number between 0 and 1 of a texture becomes a weight.
enum class LayerCurve : uint8_t {
    Twice,       ///< saturate(2 x)
    Plain,       ///< x
    Inverse,     ///< 1 - x
    UpperHalf,   ///< saturate(2 x - 1)
    TwiceInverse ///< saturate(2 (1 - x))
};
/// @p x (0..1) through @p c.
float layer_curve(LayerCurve c, float x);
const char* layer_curve_name(LayerCurve c);   ///< "2a" / "a" / "1-a" / "2a-1" / "2(1-a)"

/// @brief One factor of a layer's weight: a channel of a texture through a curve.
struct LayerFactor {
    int texture = -1;   ///< the material's texture index
    int channel = 3;    ///< 0..3 = r g b a
    LayerCurve curve = LayerCurve::Twice;
};

/// @brief A texture that multiplies a layer: colour x (1 + fade (2 rgb - 1)), so 0.5 changes nothing.
struct LayerProduct {
    int texture = -1;   ///< the material's texture index
    std::string fade;   ///< the material constant (its x) that is the fade; "" = 1, a plain 2 x rgb
};

/// @brief One colour texture laid over what is below it. The first has no weight (it covers all).
struct ColorLayerRule {
    int texture = -1;                   ///< the material's texture index
    std::vector<LayerFactor> weight;    ///< multiplied together
    /// Also x smoothstep(fall.x, fall.y, ((1 - N.z) / 2)^2), N the normal on the map (up is -Z):
    /// only where the surface faces up. fall is the material constant "prjfall".
    bool facing = false;
    std::vector<std::string> scale;     ///< material constants (their x) that also multiply the weight
    std::vector<LayerProduct> times;    ///< the textures that multiply this layer
    std::vector<std::string> tints;     ///< material constants (rgb) that multiply it, `gain` with them
    float gain = 1;
    bool modelColor = false;            ///< a placement's colour multiplies this layer
};

struct ColorLayerRules {
    std::vector<ColorLayerRule> layers;   ///< bottom first; empty when `why` says so
    std::map<int, std::string> uvScale;   ///< texture index -> the material constant (its x) its UV is multiplied by
    bool factorTwo = false;               ///< the 2 of `times` was read off too (else it is GW2's usual)
    std::string why;                      ///< why there is no rule ("" when there is one)
};

/// @brief The colour layers of pixel shader @p psIdx of @p set (kept, so a shader is worked out once). Thread-safe.
ColorLayerRules find_color_layers(const castlemist::model::AmatSet& set, int psIdx);

}  // namespace castlemist::extract
