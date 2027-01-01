/// @file
/// @brief The strength of the lights a map places (its `lght` chunk), as the game works it out.
///
/// Read in the client's light code; docs/research/gw2-map-lighting.md, "The light maths".

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "castlemist/native/gw2model.hpp"

namespace castlemist::world {

inline constexpr float kMaxLightStrength = 50;   ///< a limit against damaged files; real lights reach about 10

/// @brief The game's flicker curve @p index (0..17) at @p x in 0..1; 1 for any other index.
inline float light_curve(int index, float x) {
    const auto e = [x] { return (((20.139f * x - 40.278f) * x + 21.174f) * x - 1.0347f) * x; };
    const auto f = [x] { return ((-3.2f * x + 4.8f) * x - 0.6f) * x; };
    const float w = 1 - std::fabs(2 * (x - 0.5f));
    switch (index) {
        case 1: return x;
        case 2: return e();
        case 3: return e() * 0.75f + 0.25f;
        case 4: return e() * 0.5f + 0.5f;
        case 5: return e() * 0.25f + 0.75f;
        case 6: return (((-4.3561f * x + 16.354f) * x - 20.059f) * x + 8.0606f) * x;
        case 7: return (((-21.333f * x + 42.667f) * x - 30.667f) * x + 9.3333f) * x;
        case 8: return ((5.0667f * x - 11.4f) * x + 6.3333f) * x;
        case 9: return x * x;
        case 10: return x * x * x * x;
        case 11: return f();
        case 12: return f() * 0.75f + 0.25f;
        case 13: return f() * 0.5f + 0.5f;
        case 14: return f() * 0.25f + 0.75f;
        case 15: return w * w;
        case 16: return w * w * w * w;
        case 17: return w;
        default: return 1;
    }
}

/// @brief Which curve a stored curveType means: its low 18 bits hold one set bit, the index. 0 when none is set.
inline int light_curve_index(uint32_t stored) {
    const uint32_t bits = stored & 0x3ffffu;
    int i = 0;
    for (uint32_t b = bits; b > 1; b >>= 1) ++i;
    return i;
}

/// @brief A placed light's strength averaged over its flicker: (curve + stored) x amplitude. The stored intensity is one
///        less than the strength of a light without a curve: -1 is off. @p steady: file flag 2, the curve is not used.
///        Below 0 the light takes light away (3,744 records on 170 maps).
inline float light_mean_signed(float intensity, bool steady, const castlemist::model::Extractor::MapLightCurve* c) {
    float v = intensity + 1;
    if (c && !steady) {
        if (c->curveType & 0x40000u) {   // wanders between 0 and 1
            v = 0.5f * c->amplitude + intensity;
        } else {
            float sum = 0;
            const int index = light_curve_index(c->curveType);
            for (int i = 0; i < 16; ++i) sum += light_curve(index, (static_cast<float>(i) + 0.5f) / 16);
            v = (sum / 16 + 0.5f * c->gust + intensity) * c->amplitude;   // the gusts' middle: 3 / 6
        }
    }
    return std::isfinite(v) ? std::clamp(v, -kMaxLightStrength, kMaxLightStrength) : 0.0f;
}
/// @brief light_mean_signed for a program that has no lights that take light away: 0 for those.
inline float light_mean_strength(float intensity, bool steady, const castlemist::model::Extractor::MapLightCurve* c) {
    return std::max(light_mean_signed(intensity, steady, c), 0.0f);
}

} // namespace castlemist::world
