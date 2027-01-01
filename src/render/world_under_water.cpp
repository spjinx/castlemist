/// @file
/// @brief Where the game has water, and its light and haze below the surface (see world_under_water.h).

#include "world_under_water.h"

#include "world_night.h"

#include <algorithm>

namespace castlemist::render {

float night_water_factor(const std::vector<uint8_t>& mods, size_t which, float day) {
    const float kept = which < mods.size() ? static_cast<float>(mods[which]) / 255.0f : 1.0f;
    return 1.0f + (1.0f - std::clamp(day, 0.0f, 1.0f)) * (kept - 1.0f);
}

castlemist::model::Extractor::MapEnvLight under_water_light(castlemist::model::Extractor::MapEnvLight l,
                                                            const std::vector<uint8_t>& mods, float day) {
    const float k = night_water_factor(mods, 0, day);
    for (auto& one : l.lights) one.intensity *= k;
    l.sunIntensity *= k;
    l.fillIntensity *= k;
    return l;
}

castlemist::model::Extractor::MapHaze under_water_haze(castlemist::model::Extractor::MapHaze h,
                                                       const std::vector<uint8_t>& mods, float day) {
    const float k = night_water_factor(mods, 2, day);
    for (int c = 0; c < 3; ++c) {
        h.nearColor[c] *= k;
        h.farColor[c] *= k;
        h.heightColor[c] *= k;
    }
    return h;
}

castlemist::model::Extractor::MapEnvLight under_water_light(const castlemist::model::Extractor::MapSky& sky,
                                                            const std::vector<EnvPart>& parts, float day) {
    const auto third = [](const auto& rigs) { return rigs.size() > 2 && rigs[2].present && !rigs[2].lights.empty(); };
    castlemist::model::Extractor::MapEnvLight mix;
    float sum = 0;
    for (const EnvPart& q : parts) {
        const auto& rigs = q.zone && third(q.zone->lighting) ? q.zone->lighting : sky.lighting;
        if (!third(rigs) || !(q.w > 0)) continue;
        const auto one = under_water_light(rigs[2], q.zone ? q.zone->nightMods : sky.nightMods, day);
        mix = sum > 0 ? mix_env_light(mix, one, sum / (sum + q.w)) : one;
        sum += q.w;
    }
    return mix;
}

bool under_water_haze(const castlemist::model::Extractor::MapSky& sky, const std::vector<EnvPart>& parts, float day,
                      castlemist::model::Extractor::MapHaze& out) {
    float sum = 0;
    for (const EnvPart& q : parts) {
        const auto& hazes = q.zone && q.zone->haze.size() > 2 ? q.zone->haze : sky.haze;
        if (hazes.size() <= 2 || !(q.w > 0)) continue;
        const auto one = under_water_haze(hazes[2], q.zone ? q.zone->nightMods : sky.nightMods, day);
        out = sum > 0 ? mix_haze(out, one, sum / (sum + q.w)) : one;
        sum += q.w;
    }
    return sum > 0;
}

} // namespace castlemist::render
