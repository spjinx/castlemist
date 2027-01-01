/// @file
/// @brief How the game reads a sound's volume, pitch and attenuation curves
///        (docs/research/gw2-proofs-sound.md, chapters 1 and 2).
/// @ingroup world
#pragma once

#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <tuple>
#include <utility>

namespace castlemist::world {

/// @brief A volume or pitch param as its [min, max], held to @p least .. @p most as the game does. A stored 0 is 0.
///        A param that follows a script property (type 2) has no value here: 1.
inline std::pair<float, float> sound_param_range(const castlemist::model::SoundParam& p, float least, float most) {
    float lo = p.value, hi = p.value;
    if (p.type == 1 && p.hasRandom) std::tie(lo, hi) = std::minmax(p.randomMin, p.randomMax);
    if (p.type == 2 || !std::isfinite(lo) || !std::isfinite(hi)) lo = hi = 1;
    return {std::clamp(lo, least, most), std::clamp(hi, least, most)};
}
inline std::pair<float, float> sound_volume_range(const castlemist::model::SoundParam& p) { return sound_param_range(p, 0, 1); }
inline std::pair<float, float> sound_pitch_range(const castlemist::model::SoundParam& p) { return sound_param_range(p, 0.25f, 4); }

/// @brief Whether the sound's flags say its own curve @p which counts, not its category's.
inline bool sound_has_own_curve(uint32_t flags, castlemist::model::SoundCurve which) {
    uint32_t own = 0;
    switch (which) {
    case castlemist::model::kCurveLowPass: own = 0x100; break;
    case castlemist::model::kCurvePan3D: own = 0x200; break;
    case castlemist::model::kCurveSpread3D: own = 0x400; break;
    case castlemist::model::kCurveVolumeA: own = 0x800; break;
    case castlemist::model::kCurveVolumeB: own = 0x1000; break;
    case castlemist::model::kCurveHighPass: own = 0x20000; break;
    default: break;
    }
    return (flags & (0x20u | own)) != 0;
}

/// @brief The curve @p which of @p m that counts: its own, else the one of @p category; null when there is neither.
inline const castlemist::model::SoundParam* sound_curve(const castlemist::model::MetaSound& m, castlemist::model::SoundCurve which,
                                                        const castlemist::model::Extractor::AudioSettings::Category* category) {
    if (sound_has_own_curve(m.flags, which) && m.hasAttenuation) return &m.attenuationData.curve[which];
    if (!category || !category->hasCurves) return nullptr;
    switch (which) {
    case castlemist::model::kCurveLowPass: return &category->lowPass;
    case castlemist::model::kCurvePan3D: return &category->pan3D;
    case castlemist::model::kCurveSpread3D: return &category->spread3D;
    case castlemist::model::kCurveVolumeA: return &category->volumeA;
    case castlemist::model::kCurveVolumeB: return &category->volumeB;
    case castlemist::model::kCurveHighPass: return &category->highPass;
    default: return nullptr;
    }
}

} // namespace castlemist::world
