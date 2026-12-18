/// @file
/// @brief WorldView's In-game shading rules (see world_ingame.h).

#include "world_ingame.h"

#include <algorithm>
#include <cmath>

namespace castlemist::render {

std::vector<GameTerrainVtx> game_terrain_vertices(int n, const std::vector<float>& pos, const std::vector<float>& nrm,
                                                  const float pickerOffset[2], float pickerScale, float groundRepeats) {
    std::vector<GameTerrainVtx> v;
    if (n < 2) return v;
    const size_t count = static_cast<size_t>(n) * static_cast<size_t>(n);
    if (pos.size() < count * 3 || nrm.size() < count * 3) return v;
    v.resize(count);
    auto at = [&](int i, int j) { return &pos[(static_cast<size_t>(j) * n + i) * 3]; };
    auto unit = [](const float* a, const float* b, float out[3]) {
        float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (int k = 0; k < 3; ++k) out[k] = l > 1e-12f ? d[k] / l : 0.0f;
    };
    const float inv = 1.0f / static_cast<float>(n - 1);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            GameTerrainVtx& o = v[static_cast<size_t>(j) * n + i];
            const float* p = at(i, j);
            const float* q = &nrm[(static_cast<size_t>(j) * n + i) * 3];
            o.px = p[0]; o.py = p[1]; o.pz = p[2];
            o.nx = q[0]; o.ny = q[1]; o.nz = q[2];
            float t[3], b[3];
            unit(at(std::max(i - 1, 0), j), at(std::min(i + 1, n - 1), j), t);
            unit(at(i, std::max(j - 1, 0)), at(i, std::min(j + 1, n - 1)), b);
            o.tx = t[0]; o.ty = t[1]; o.tz = t[2];
            o.bx = b[0]; o.by = b[1]; o.bz = b[2];
            const float s = static_cast<float>(i) * inv, tt = static_cast<float>(j) * inv;
            o.u0 = pickerOffset[0] + pickerScale * s;
            o.v0 = pickerOffset[1] + pickerScale * tt;
            o.u1 = o.u2 = s * groundRepeats;
            o.v1 = o.v2 = tt * groundRepeats;
        }
    return v;
}

GameFog game_fog_uniforms(const GameHaze& h) {
    GameFog f;
    for (int k = 0; k < 4; ++k) {
        f.nearMinusFar[k] = h.nearColor[k] - h.farColor[k];
        f.colorFar[k] = h.farColor[k];
        f.colorHeight[k] = h.heightColor[k];
        f.depthCue[k] = h.depthCue;
    }
    auto range = [](const float r[2], float& scale, float& bias) {
        const float span = r[1] - r[0];
        if (!(span > 0) || !std::isfinite(span) || !std::isfinite(r[0])) {
            scale = bias = 0;
            return;
        }
        scale = 1.0f / span;
        bias = -r[0] / span;
    };
    range(h.distRange, f.param0[0], f.param0[1]);
    range(h.heightRange, f.param0[2], f.param0[3]);
    return f;
}

void game_fog_eval(const GameFog& f, float dist, float z, float out[4]) {
    auto sat = [](float x) { return std::clamp(x, 0.0f, 1.0f); };
    float fx = dist * f.param0[0] + f.param0[1];
    float fy = z * f.param0[2] + f.param0[3];
    fx = 1.0f - sat(std::exp2(-fx));
    fy = 1.0f - sat(std::exp2(-fy));
    float cd[4];
    for (int k = 0; k < 4; ++k) cd[k] = f.colorFar[k] + f.nearMinusFar[k] * (1.0f - fx);
    fx = std::min(fx, cd[3]);
    fy = std::min(fy, f.colorHeight[3]);
    fy *= std::min(dist * f.depthCue[0], 1.0f);
    for (int k = 0; k < 3; ++k) out[k] = f.colorHeight[k] * fy * (1.0f - fx) + cd[k] * fx;
    out[3] = fy * (1.0f - fx) + fx;
}

bool game_fog_linear_ramp(const GameFog& f, float& start, float& end) {
    if (!(f.param0[0] > 0) || !std::isfinite(f.param0[0]) || !std::isfinite(f.param0[1])) return false;
    const float span = 1.0f / f.param0[0];
    const float d0 = -f.param0[1] * span;
    start = d0;
    end = d0 + 2.0f * span;
    return true;
}

int game_lod(float radiusW, float d2, int lodCount) {
    if (lodCount <= 1 || !std::isfinite(d2) || !std::isfinite(radiusW)) return 0;
    const float sr = radiusW / std::sqrt(std::max(d2, 1e-4f));   // ~ tan(angular radius)
    const int lod = (sr > 0.20f) ? 0 : (sr > 0.06f ? 1 : (sr > 0.02f ? 2 : 3));
    return std::min(lod, lodCount - 1);
}

void GameDrawBudget::update(float frameMs, int used, int wanted) {
    if (!(targetMs > 0)) {
        allowance = INT_MAX;
        return;
    }
    if (!std::isfinite(frameMs) || frameMs <= 0) return;
    const int fl = std::max(1, floorDraws);
    if (frameMs > targetMs * 1.1f) {
        // Over the target: the draws that would have fit, never below the floor.
        if (used > fl) {
            const double fit = static_cast<double>(used) * (targetMs / frameMs);
            allowance = std::max(fl, static_cast<int>(fit));
        }
        return;
    }
    if (unlimited() || frameMs > targetMs * 0.8f) return;
    // Well under the target.
    if (used >= wanted) {   // every candidate fitted: nothing to hold back
        allowance = INT_MAX;
        return;
    }
    const long long grown = static_cast<long long>(allowance) * 5 / 4 + 64;
    allowance = grown >= INT_MAX ? INT_MAX : static_cast<int>(grown);
}

} // namespace castlemist::render
