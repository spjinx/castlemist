/// @file
/// @brief Light, haze, wind and sky above water by place (see world_place.h).

#include "world_place.h"
#include "world_night.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace castlemist::render {

using Extractor = castlemist::model::Extractor;

namespace {

/// @p from's parts over @p z's, where it has them. False: it has none.
bool lay_over(Extractor::MapEnvZone& z, const Extractor::MapEnvZone& from) {
    bool any = false;
    const auto take = [&](bool has, auto... part) {
        if (!has) return;
        ((z.*part = from.*part), ...);
        any = true;
    };
    using Z = Extractor::MapEnvZone;
    take(std::any_of(from.lighting.begin(), from.lighting.end(), [](const auto& l) { return l.present && !l.lights.empty(); }), &Z::lighting);
    take(!from.haze.empty(), &Z::haze);
    take(!from.effect.empty(), &Z::effect);
    take(!from.wind.empty(), &Z::wind);
    take(from.hasSky, &Z::hasSky, &Z::params);
    take(from.hasCards, &Z::hasCards, &Z::cards);
    take(from.hasClouds, &Z::hasClouds, &Z::clouds);
    take(!from.particleFields.empty(), &Z::particleFields, &Z::particleFieldCutouts);
    return any;
}

/// Lays the second block of @p z, and that one's own, over @p to; blocks that name each other in a ring count once.
bool lay_all(const Extractor::MapSky& sky, const Extractor::MapEnvZone& z, Extractor::MapEnvZone& to) {
    bool any = false;
    std::vector<const Extractor::MapEnvZone*> seen{&z};
    for (const auto* t = sky.secondOf(z); t && std::find(seen.begin(), seen.end(), t) == seen.end(); t = sky.secondOf(*t)) {
        any = lay_over(to, *t) || any;
        seen.push_back(t);
    }
    return any;
}

} // namespace

Extractor::MapEnvLight place_light(const Extractor::MapSky& sky, const std::vector<EnvPart>& parts, float day) {
    const auto lit = [](const std::vector<Extractor::MapEnvLight>& rigs, size_t slot) {
        return rigs.size() > slot && rigs[slot].present && !rigs[slot].lights.empty();
    };
    Extractor::MapEnvLight mix;
    float sum = 0;
    for (const EnvPart& q : parts) {
        const auto& rigs = q.zone && lit(q.zone->lighting, 0) ? q.zone->lighting : sky.lighting;
        if (!lit(rigs, 0) || !(q.w > 0)) continue;
        const auto one = mix_env_light(rigs[0], rigs[lit(rigs, 1) ? 1 : 0], day);
        mix = sum > 0 ? mix_env_light(mix, one, sum / (sum + q.w)) : one;
        sum += q.w;
    }
    return mix;
}

bool place_haze(const Extractor::MapSky& sky, const std::vector<EnvPart>& parts, float day, Extractor::MapHaze& out) {
    float sum = 0;
    for (const EnvPart& q : parts) {
        const auto& hazes = q.zone && !q.zone->haze.empty() ? q.zone->haze : sky.haze;
        if (hazes.empty() || !(q.w > 0)) continue;
        const auto one = mix_haze(hazes[0], hazes[hazes.size() > 1 ? 1 : 0], day);
        out = sum > 0 ? mix_haze(out, one, sum / (sum + q.w)) : one;
        sum += q.w;
    }
    return sum > 0;
}

castlemist::world::WindNumbers place_wind(const Extractor::MapSky& sky, const std::vector<EnvPart>& parts, float day) {
    castlemist::world::WindNumbers sum, out;
    float all = 0;
    for (const EnvPart& q : parts) {
        const auto& slots = q.zone && !q.zone->wind.empty() ? q.zone->wind : sky.wind;
        if (slots.empty() || !(q.w > 0)) continue;
        sum.add(castlemist::world::wind_by_day(slots, day), q.w);
        all += q.w;
    }
    if (all > 0) out.add(sum, 1 / all);
    return out;
}

SkyPlace place_sky(const Extractor::MapSky& sky, const std::vector<EnvPart>& parts, float day, const std::array<bool, 4>& have) {
    SkyPlace out;
    if (const auto light = place_light(sky, parts, day); light.present) castlemist::exportgltf::sky::approx_light(out.in, light);
    Extractor::MapHaze haze;
    if (place_haze(sky, parts, day, haze)) castlemist::exportgltf::sky::approx_haze(out.in, haze);

    using P = Extractor::MapSkyParams;
    constexpr float P::*kNumbers[] = {&P::dayBrightness, &P::dayHazeBottom, &P::dayHazeDensity, &P::dayHazeFalloff, &P::dayLightIntensity,
                                      &P::dayStarDensity, &P::nightBrightness, &P::nightHazeBottom, &P::nightHazeDensity,
                                      &P::nightHazeFalloff, &P::nightLightIntensity, &P::nightStarDensity, &P::verticalOffset};
    float cards = 0, clouds = 0;   // what the zones with their own leave to the map's
    for (const EnvPart& q : parts) {
        if (!(q.w > 0)) continue;
        const P& p = q.zone && q.zone->hasSky ? q.zone->params : sky.params;
        for (const auto n : kNumbers) out.params.*n += std::isfinite(p.*n) ? q.w * p.*n : 0.0f;
        for (size_t night = 0; night < 2; ++night) {
            const size_t other = night + 2;
            const bool second = have[other] && ((p.flags & 1) || !have[night]);
            out.sets[second ? other : night] += q.w * (night ? 1 - day : day);
        }
        if (q.zone && q.zone->hasCards) out.cards.push_back({q.zone, q.w});
        else cards += q.w;
        if (q.zone && q.zone->hasClouds) out.clouds.push_back({q.zone, q.w});
        else clouds += q.w;
    }
    if (cards > 0) out.cards.insert(out.cards.begin(), {nullptr, cards});
    if (clouds > 0) out.clouds.insert(out.clouds.begin(), {nullptr, clouds});
    return out;
}

bool has_second_weather(const Extractor::MapSky& sky) {
    return std::any_of(sky.zones.begin(), sky.zones.end(), [&](const Extractor::MapEnvZone& z) {
        Extractor::MapEnvZone none;
        return Extractor::MapSky::zoneCounts(z) && lay_all(sky, z, none);
    });
}

Extractor::MapSky with_second_weather(const Extractor::MapSky& sky) {
    Extractor::MapSky out = sky;
    for (size_t i = 0; i < sky.zones.size(); ++i) {
        if (!Extractor::MapSky::zoneCounts(sky.zones[i])) continue;
        lay_all(sky, sky.zones[i], out.zones[i]);
        out.zones[i].bindTarget = 0;   // it is there: nothing is left to lay over
    }
    return out;
}

} // namespace castlemist::render
