/// @file
/// @brief Pure surface rules (surface_rules.h), moved from render/world_materials.cpp.

#include "castlemist/world/surface_rules.h"

#include <algorithm>
#include <cmath>

namespace castlemist::world {

bool dark_coverage(const std::vector<uint8_t>& rgba) {
    const size_t n = rgba.size() / 4;
    const size_t step = n > 65536 ? n / 65536 : 1;   // as compute_alpha_cutout: ~64k samples
    size_t passing = 0;
    for (size_t p = 0; p < n; p += step) {
        const uint8_t* t = &rgba[p * 4];
        if (t[3] < 64) continue;   // discarded by the clip (alpha < 0.25)
        if (t[0] > 16 || t[1] > 16 || t[2] > 16) return false;
        ++passing;
    }
    return passing > 0;
}

bool tex_transform_animates(const ModelTexTransformCPU& t) {
    return t.columns == 1 && t.rows == 1 && t.count == 1 && t.scrollFreq[0] == 0 && t.scrollFreq[1] == 0 &&
           (t.scroll[0] != 0 || t.scroll[1] != 0) && t.scale[0] == 0 && t.scale[1] == 0 && t.scaleFreq[0] == 0 && t.scaleFreq[1] == 0 && t.rotate == 0 &&
           t.rotate2 == 0;
}

bool tex_transform_moves(const ModelTexTransformCPU& t) {
    return t.columns != 0 && (t.fps != 0 || t.scroll[0] != 0 || t.scroll[1] != 0 || t.scale[0] != 0 || t.scale[1] != 0 ||
                              t.rotate != 0);
}

void tex_transform_rows(const ModelTexTransformCPU& t, double seconds, float m[6]) {
    double s[2] = {1, 1}, off[2] = {0, 0}, turn = 0;
    if (t.flags & 4) {
        // scale: speeds; scaleFreq and scrollFreq: (from, to) of the width and the height.
        const float* range[2] = {t.scaleFreq, t.scrollFreq};
        for (int k = 0; k < 2; ++k) {
            const double lo = range[k][0], hi = range[k][1], d = std::abs(hi - lo);
            off[k] = t.scroll[k] * seconds - std::floor(t.scroll[k] * seconds);
            if (t.flags & 8) {   // there and back at an even speed, from 1 or the nearest end of the range
                const double from = std::min(std::max(1.0, lo), hi) - lo;
                const double at = d > 0 ? std::fmod(std::abs(from + t.scale[k] * seconds), 2 * d) : 0.0;
                s[k] = lo + (at < d ? at : 2 * d - at);
            } else if (d > 0) {
                s[k] = std::sin(t.scale[k] / d * seconds) * d + hi;
            }
        }
        turn = t.rotate * seconds;
    } else {
        if (t.fps != 0 && t.count != 0 && t.columns != 0 && t.rows != 0) {
            const double f = std::fmod(std::floor(t.fps * seconds), static_cast<double>(t.count));
            const int frame = f > 0 ? static_cast<int>(f) : 0;
            off[0] = static_cast<double>(frame % t.columns) / t.columns;
            off[1] = static_cast<double>(frame / t.columns) / t.rows;
        }
        for (int k = 0; k < 2; ++k) {
            double moved = t.scroll[k] * (t.scrollFreq[k] != 0 ? std::sin(t.scrollFreq[k] * seconds) : seconds);
            if (t.scrollFreq[k] == 0 && t.rotate == 0) moved -= std::floor(moved);
            off[k] += moved;
            if (t.scaleFreq[k] == 0) continue;
            const double by = t.scale[k] * std::sin(t.scaleFreq[k] * seconds);
            s[k] = by == -1.0 ? 1.0 : 1.0 + by;
        }
        turn = t.rotate * (t.rotate2 != 0 ? std::sin(t.rotate2 * seconds) : seconds);
    }
    const double c = std::cos(turn), n = std::sin(turn);
    // About the middle: move by -1/2, scale, scroll, turn, move back (the ranges of flag 4 scroll last).
    const double a[4] = {s[0] * c, -s[1] * n, s[0] * n, s[1] * c};
    double to[2] = {off[0], off[1]};
    if (!(t.flags & 4) && turn != 0) {
        to[0] = off[0] * c - off[1] * n;
        to[1] = off[0] * n + off[1] * c;
    }
    for (int k = 0; k < 2; ++k) {
        const double o = 0.5 - 0.5 * (a[k * 2] + a[k * 2 + 1]) + to[k];
        m[k * 3] = static_cast<float>(a[k * 2]);
        m[k * 3 + 1] = static_cast<float>(a[k * 2 + 1]);
        m[k * 3 + 2] = static_cast<float>(o);
        for (int i = 0; i < 3; ++i)
            if (!std::isfinite(m[k * 3 + i])) m[k * 3 + i] = i == k ? 1.0f : 0.0f;
    }
}

void water_colour(const uint8_t stored[4], float rgb[3]) {
    // Bytes 2, 1, 0 as R, G, B, as the client reads the env light and haze colours (parseMapEnv;
    // final review I1). 2026-10-25: read 0, 1, 2 Lion's Arch's sea came out tan and olive
    // (B9 A3 60 / 46 3D 0C), B, G, R a blue and a teal. The water import itself is not traced.
    for (int k = 0; k < 3; ++k) rgb[k] = static_cast<float>(stored[2 - k]) / 255.0f;
}

float water_depth_mix(float terrainZ, float planeZ, float depthAttenuation) {
    if (!(depthAttenuation > 0) || !std::isfinite(depthAttenuation)) return 0.0f;
    const float t = (terrainZ - planeZ) / depthAttenuation;
    if (!(t > 0)) return 0.0f;   // also NaN
    return t < 1 ? t : 1.0f;
}

} // namespace castlemist::world
