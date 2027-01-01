/// @file
/// @brief The echo of a place (world/echo_scan.h).
#include "castlemist/world/echo_scan.h"

#include "castlemist/world/frame.h"

#include <algorithm>
#include <cmath>

namespace castlemist::world {

namespace {

constexpr float kDegree = 3.14159265358979f / 180.0f;
/// The client's order: far apart rays follow each other, so a part of a sweep already covers all sides.
constexpr int kStride = 23;

float unit(float v) { return std::clamp(v, 0.0f, 1.0f); }
float ramp(float x, float a, float b) { return unit((x - a) / (b - a)); }
float square(float v) { return v * v; }

} // namespace

void echo_ray(int i, float dir[3]) {
    const int col = i % kEchoColumns, row = i / kEchoColumns;
    const float around = static_cast<float>(col) / kEchoColumns * 360.0f * kDegree;
    const float up = (static_cast<float>(row) / (kEchoRows - 1) * 100.0f - 20.0f) * kDegree;
    dir[0] = std::cos(up) * std::cos(around);
    dir[1] = std::cos(up) * std::sin(around);
    dir[2] = -std::sin(up);
}

EchoStats echo_stats(const std::vector<EchoRay>& rays) {
    EchoStats s;
    for (const EchoRay& r : rays) {
        if (!r.counts) continue;
        ++s.rays;
        if (!r.hit) continue;
        ++s.hits;
        const float all = (r.surface.low + r.surface.middle + r.surface.high) / 3.0f;
        s.low += r.surface.low;
        s.middle += r.surface.middle;
        s.high += r.surface.high;
        s.all += all;
        s.distance += r.metres;
        s.most = std::max(s.most, r.metres);
        if (r.metres < kEchoNearMetres) {
            ++s.nearHits;
            s.nearAll += all;
        } else {
            ++s.farHits;
            s.farAll += all;
            s.farDistance += r.metres;
        }
    }
    const float n = static_cast<float>(std::max<size_t>(1, s.hits));
    for (float* v : {&s.low, &s.middle, &s.high, &s.all, &s.distance}) *v /= n;
    s.nearAll /= static_cast<float>(std::max<size_t>(1, s.nearHits));
    s.farAll /= static_cast<float>(std::max<size_t>(1, s.farHits));
    s.farDistance = std::max(kEchoNearMetres, s.farDistance / static_cast<float>(std::max<size_t>(1, s.farHits)));
    return s;
}

std::optional<castlemist::audio::ReverbNumbers> echo_of(const EchoStats& s) {
    using castlemist::audio::gain_mb;
    if (s.rays < kEchoLeastRays) return std::nullopt;
    const float rays = static_cast<float>(s.rays);
    const float hit = static_cast<float>(s.hits) / rays, near = static_cast<float>(s.nearHits) / rays, far = static_cast<float>(s.farHits) / rays;
    const float size = unit(0.5f * (s.farDistance + s.most) / 100.0f);
    const float closed = ramp(hit, 0.5f, 1.25f);
    castlemist::audio::ReverbNumbers r;
    r.roomLF = gain_mb(0.95f * square(1 - s.low) * closed + 0.3f);
    r.room = gain_mb(0.95f * square(1 - s.middle) * closed + 0.3f);
    r.roomHF = gain_mb(0.95f * square(1 - s.high) * closed + 0.3f);
    r.decayTime = 5.5f * unit(size * square(1 - s.all) / 0.95f) * square(hit);
    r.decayHFRatio = 0.83f;
    r.reflections = gain_mb((1 - s.nearAll) * near);
    r.reflectionsDelay = 0.3f * ramp(s.distance, 2, 200);
    r.reverb = 0;
    // The client ramps the size (0 .. 1) between 15 and 100 here, which is always 0.
    r.reverbDelay = 0;
    r.referenceHF = 5000;
    r.referenceLF = 250;
    r.diffusion = r.density = 100;
    // The repeating echo: kept with the rest, not played.
    r.echoDelay = 1.15f * ramp(s.farDistance, 15, 120) * far + 0.1f;
    r.echoDecayRatio = 0.45f * (1 - s.farAll) * square(hit) + 0.1f;
    r.echoWetMix = unit(0.7f * ramp(hit, 0.5f, 1.6f) * size * (1 - s.all) + 0.3f);
    r.echoDryMix = 1;
    return castlemist::audio::clamp_reverb(r);
}

void EchoScan::step(const CollisionIndex& index, const float ear[3], int count) {
    for (int k = 0; k < count; ++k) {
        float dir[3];
        echo_ray(next_, dir);
        EchoRay& r = rays_[static_cast<size_t>(next_)];
        r = {};
        r.counts = true;
        if (const auto hit = index.raycast(ear, dir, kEchoRayMetres / static_cast<float>(kMetresPerMapUnit))) {
            r.hit = true;
            r.metres = hit->t * static_cast<float>(kMetresPerMapUnit);
            r.surface = hit->source == HitSource::Terrain ? ground_ : hit->surface < surfaces_.size() ? surfaces_[hit->surface] : EchoSurface{};
            r.counts = r.surface.known;
        }
        next_ = (next_ + kStride) % kEchoRays;
        ++cast_;
    }
}

std::optional<castlemist::audio::ReverbNumbers> EchoScan::numbers() const { return whole() ? echo_of(stats()) : std::nullopt; }

} // namespace castlemist::world
