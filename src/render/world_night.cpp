/// @file
/// @brief The Map window's night and dusk light, haze and water (see world_night.h).

#include "world_night.h"

#include "detail/light_calib.h"

#include <algorithm>
#include <cmath>

namespace castlemist::render {

namespace {

using Extractor = castlemist::model::Extractor;
using Light = Extractor::MapEnvLight::Light;

constexpr float kDegrees = 57.29577951308232f;

float mix(float day, float night, float w) { return day * w + night * (1.0f - w); }
void mix_n(const float* day, const float* night, float w, float* out, int n) {
    for (int k = 0; k < n; ++k) out[k] = mix(day[k], night[k], w);
}
void mix_bytes(const uint8_t* day, const uint8_t* night, float w, uint8_t* out) {
    for (int k = 0; k < 4; ++k)
        out[k] = static_cast<uint8_t>(std::clamp(mix(day[k], night[k], w) + 0.5f, 0.0f, 255.0f));
}

/// The azimuth and the height above the ground plane of @p d, in degrees.
void to_angles(const float d[3], float& azimuth, float& height) {
    azimuth = std::atan2(d[1], d[0]) * kDegrees;
    height = std::atan2(d[2], std::hypot(d[0], d[1])) * kDegrees;
}

/// The sun, the fill and the count from `lights`, by parseMapEnv's rule: the first light is the sun.
void read_rig(Extractor::MapEnvLight& l) {
    const Light& s = l.lights.front();
    std::copy_n(s.color, 3, l.sunColor);
    std::copy_n(s.direction, 3, l.sunDir);
    l.sunIntensity = s.intensity;
    float sum[3] = {0, 0, 0}, weight = 0;
    for (size_t i = 1; i < l.lights.size(); ++i) {
        const float k = std::max(0.0f, l.lights[i].intensity);
        for (int c = 0; c < 3; ++c) sum[c] += l.lights[i].color[c] * k;
        weight += k;
    }
    l.fillIntensity = weight > 1e-6f ? weight : 0.0f;
    if (weight > 1e-6f)
        for (int c = 0; c < 3; ++c) l.fillColor[c] = sum[c] / weight;
    l.lightCount = static_cast<int>(l.lights.size());
}

} // namespace

Extractor::MapEnvLight mix_env_light(const Extractor::MapEnvLight& day, const Extractor::MapEnvLight& night, float w) {
    if (w >= 1 || !night.present || night.lights.empty()) return day;
    if (w <= 0 || !day.present || day.lights.empty()) return night;
    Extractor::MapEnvLight out = day;
    out.lights.clear();
    for (size_t i = 0; i < std::max(day.lights.size(), night.lights.size()); ++i) {
        // A light only one of them has fades in or out where it stands.
        Light a = i < day.lights.size() ? day.lights[i] : night.lights[i];
        Light b = i < night.lights.size() ? night.lights[i] : day.lights[i];
        if (i >= day.lights.size()) a.intensity = 0;
        if (i >= night.lights.size()) b.intensity = 0;
        Light m;
        mix_n(a.color, b.color, w, m.color, 3);
        m.intensity = mix(a.intensity, b.intensity, w);
        float az[2], up[2];
        to_angles(a.direction, az[0], up[0]);
        to_angles(b.direction, az[1], up[1]);
        const float azimuth = mix(az[0], az[1], w) / kDegrees, height = mix(up[0], up[1], w) / kDegrees;
        m.direction[0] = std::cos(height) * std::cos(azimuth);
        m.direction[1] = std::cos(height) * std::sin(azimuth);
        m.direction[2] = std::sin(height);
        out.lights.push_back(m);
    }
    read_rig(out);
    out.shadowInfluence = mix(day.shadowInfluence, night.shadowInfluence, w);
    out.hasBacklight = day.hasBacklight && night.hasBacklight;
    mix_n(day.backlightColor, night.backlightColor, w, out.backlightColor, 3);
    out.backlightIntensity = mix(day.backlightIntensity, night.backlightIntensity, w);
    return out;
}

Extractor::MapHaze mix_haze(const Extractor::MapHaze& day, const Extractor::MapHaze& night, float w) {
    if (w >= 1) return day;
    if (w <= 0) return night;
    Extractor::MapHaze out;
    mix_n(day.nearColor, night.nearColor, w, out.nearColor, 4);
    mix_n(day.farColor, night.farColor, w, out.farColor, 4);
    mix_n(day.heightColor, night.heightColor, w, out.heightColor, 4);
    mix_n(day.distRange, night.distRange, w, out.distRange, 2);
    mix_n(day.heightRange, night.heightRange, w, out.heightRange, 2);
    mix_n(day.sunDirRange, night.sunDirRange, w, out.sunDirRange, 2);
    out.depthCue = mix(day.depthCue, night.depthCue, w);
    return out;
}

Extractor::MapEnvWater mix_env_water(const Extractor::MapEnvWater& day, const Extractor::MapEnvWater& night, float w) {
    if (w >= 1) return day;
    Extractor::MapEnvWater out = day;   // flags, material, textures, constants
    const auto one = [&](float Extractor::MapEnvWater::* f) { out.*f = mix(day.*f, night.*f, w); };
    const auto two = [&](float (Extractor::MapEnvWater::* f)[2]) { mix_n(day.*f, night.*f, w, out.*f, 2); };
    const auto bytes = [&](uint8_t (Extractor::MapEnvWater::* f)[4]) { mix_bytes(day.*f, night.*f, w, out.*f); };
    using W = Extractor::MapEnvWater;
    for (auto f : {&W::animAmplitude, &W::animChoppiness, &W::bumpAmount, &W::patternAngle, &W::patternTile, &W::patternSpeed,
                   &W::patternEdge, &W::surfaceFresnel, &W::distortAmount, &W::depthAttenuation, &W::foamSpawn,
                   &W::foamDissolve, &W::foamDepthAttenuation})
        one(f);
    for (auto f : {&W::animWind, &W::bumpAngle, &W::bumpScale, &W::bumpSpeed, &W::bumpTile}) two(f);
    for (auto f : {&W::surfaceShallowColor, &W::surfaceDeepColor, &W::patternColor, &W::foamColor0, &W::foamColor1}) bytes(f);
    return out;
}

WorldTimeLight world_time_light(const Extractor::MapEnvLight& day, const Extractor::MapEnvLight& night, float w) {
    WorldTimeLight out;
    if (!day.present || !night.present || night.lights.empty() || w >= 1) return out;
    const Extractor::MapEnvLight now = mix_env_light(day, night, w);
    out.have = true;
    out.shadowInfluence = now.shadowInfluence;
    float len = std::sqrt(now.sunDir[0] * now.sunDir[0] + now.sunDir[1] * now.sunDir[1] + now.sunDir[2] * now.sunDir[2]);
    if (!(len > 1e-6f)) len = 1;
    for (int k = 0; k < 3; ++k) {
        out.sunDir[k] = -now.sunDir[k] / len;   // the file has the way the light travels
        out.sunColor[k] = now.sunColor[k];
        out.fillColor[k] = now.fillColor[k];
    }

    calibrated_light(now.sunColor, now.sunIntensity, now.fillColor, now.fillIntensity, 1.0f, out.sun, out.ambient);
    if (day.fillIntensity > 1e-6f) {
        const float white[3] = {1, 1, 1};
        float unused[3], strength[3];
        calibrated_light(white, 1, white, day.fillIntensity, 1.0f, unused, strength);
        out.ambientScale = std::min(now.fillIntensity / day.fillIntensity, 0.90f / strength[0]);
        for (int k = 0; k < 3; ++k) out.ambient[k] = now.fillColor[k] * strength[k] * out.ambientScale;
    }
    if (day.sunIntensity > 1e-6f) out.sunScale = std::clamp(now.sunIntensity / day.sunIntensity, 0.0f, 3.0f);

    MapEnvRig r;
    r.present = true;
    std::copy_n(now.sunColor, 3, r.sunColor);
    std::copy_n(now.fillColor, 3, r.fillColor);
    r.sunIntensity = now.sunIntensity;
    r.fillIntensity = now.fillIntensity;
    game_map_env_uniforms(out.vals, r, out.sunDir, 1.0f);
    // The same ambient as above in the game's three rows: {0, up share, 0, constant}.
    const char* const rows[3] = {"shRed", "shGreen", "shBlue"};
    for (int k = 0; k < 3; ++k) {
        std::vector<float>& v = out.vals[rows[k]];
        const float was = v[3];
        const float up = was > 0 ? v[1] / was : 0.0f;
        v = {0, out.ambient[k] * up, 0, out.ambient[k]};
    }
    out.vals["TimeOfDay"] = {w, w, w, w};
    return out;
}

} // namespace castlemist::render
