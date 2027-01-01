#include "castlemist/world/terrain_blend.h"

#include <cmath>

namespace castlemist::world {

void terrain_blend(const TerrainBlendInput& in, float albedoOut[3], float weightsOut[4]) {
    // Picker channel -> ground slot: R colord(3), G colorc(2), B colorb(1), A color(0).
    float w[4] = {in.picker.rgba[3], in.picker.rgba[2], in.picker.rgba[1], in.picker.rgba[0]};
    bool any = false;
    for (int i = 0; i < 4; ++i) {
        if (!in.present[i]) w[i] = 0;
        if (w[i] != 0) any = true;
    }
    if (!any) {
        int s = 0;
        if (!in.present[0])
            for (int i = 1; i < 4; ++i)
                if (in.present[i]) { s = i; break; }
        w[s] = 1.0f / 255.0f;
    }
    float k[4], d = 0;
    for (int i = 0; i < 4; ++i) {
        k[i] = w[i] * (in.ground[i].rgba[3] + 0.01f);
        d += k[i];
    }
    for (int i = 0; i < 4; ++i) {
        k[i] /= d;
        weightsOut[i] = k[i];
    }
    float a[3];
    for (int c = 0; c < 3; ++c) {
        a[c] = 0;
        for (int i = 0; i < 4; ++i) a[c] += k[i] * in.ground[i].rgba[c];
    }
    const float lum = 0.30f * a[0] + 0.59f * a[1] + 0.11f * a[2];
    for (int c = 0; c < 3; ++c) {
        float v = lum + (a[c] - lum) * (2 * in.modx.rgba[1]);
        albedoOut[c] = 2 * in.modx.rgba[0] * v;
    }
}

void page_uv(const TerrainMaterial& m, float s, float t, float uv[2]) {
    uv[0] = m.pickerOffset[0] + m.pickerScale * s;
    uv[1] = m.pickerOffset[1] + m.pickerScale * t;
}

float ground_uv_shift(float repeats) {
    if (!(repeats > 0) || !std::isfinite(repeats)) return 0.0f;
    const float half = repeats * 0.5f;
    return half - std::floor(half);
}

void ground_uv(float s, float t, float repeats, float uv[2]) {
    const float shift = ground_uv_shift(repeats);
    uv[0] = s * repeats - shift;
    uv[1] = t * repeats - shift;
}

void ground_scroll(const TerrainMaterial& m, double seconds, float out[2]) {
    for (int k = 0; k < 2; ++k) {
        const double d = m.hasUvData ? static_cast<double>(m.uvData.translation[k]) * seconds : 0.0;
        out[k] = std::isfinite(d) ? static_cast<float>(d - std::floor(d)) : 0.0f;
    }
}

bool ground_moves(const TerrainMaterial& m) {
    return m.hasUvData && m.groundUvSet[0] == 2 && (m.uvData.translation[0] != 0 || m.uvData.translation[1] != 0);
}

float ground_repeats_of_set(const TerrainMaterial& m, int uvSet, float fallback) {
    if (m.tilingCount < 3 || uvSet < 1 || uvSet > 2) return fallback;
    return static_cast<float>(m.tiling[uvSet]);
}

float ground_repeats(const TerrainMaterial& m, int slot, float fallback) {
    const int set = (slot >= 0 && slot < 4 && m.groundUvSet[slot] == 2) ? 2 : 1;
    return ground_repeats_of_set(m, set, fallback);
}

// Read off the picked vertex and pixel shader of every terrain shader the 289 maps use (27 lo-res
// AMATs, 2026-12-22): which vertex UV set feeds each sampler.
//   - 17 shaders take two UV sets: every ground texture is on set 1, the pages on set 0. Their
//     tiling[2] is never used.
//   - 5 take three sets and sample slot 0 (`color`) and slot 6 (`normal`) at set 2: the ids below.
//   - 5 take three sets but sample every ground texture at set 1 (283811, 283812, 421456, 450157,
//     465193); their slot 9 (`ramp`) is read at a computed coordinate.
// tiling[1] and tiling[2] differ on 800 chunks; only 11 of them (Spirit Vale, shader 197591, 8 and 4)
// are on a shader of the second kind, so only there does the first layer repeat differently.
int terrain_slot0_uv_set(uint32_t amatFileId) {
    switch (amatFileId) {
    case 184991: case 197591: case 293481: case 1151160: case 1840602: return 2;
    default: return 1;
    }
}

bool terrain_shader_known(uint32_t amatFileId) {
    switch (amatFileId) {
    // three UV sets, slot 0 on set 2
    case 184991: case 197591: case 293481: case 1151160: case 1840602:
    // three UV sets, every ground texture on set 1
    case 283811: case 283812: case 421456: case 450157: case 465193:
    // two UV sets
    case 184796: case 184989: case 184993: case 187795: case 190649: case 195296: case 196663: case 196664:
    case 198156: case 198157: case 274862: case 274867: case 679005: case 908244: case 969752: case 1262387:
    case 2065708:
        return true;
    default: return false;
    }
}

} // namespace castlemist::world
