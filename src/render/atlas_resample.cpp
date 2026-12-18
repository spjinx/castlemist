/// @file
/// @brief The UI atlas bake's CPU resample, dilation and normal-map convention.
///        See detail/atlas_resample.h.

#include "detail/atlas_resample.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace castlemist::render::atlas_bake {

void sample_wrap(const ModelTextureCPU& tex, float u, float v, uint8_t out[4]) {
    float fu = u - std::floor(u), fv = v - std::floor(v);
    float fx = fu * static_cast<float>(tex.width) - 0.5f, fy = fv * static_cast<float>(tex.height) - 0.5f;
    int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
    float tx = fx - static_cast<float>(x0), ty = fy - static_cast<float>(y0);
    auto wrapIdx = [](int v2, int n) { int m = v2 % n; return m < 0 ? m + n : m; };
    auto texel = [&](int xi, int yi) -> const uint8_t* {
        xi = wrapIdx(xi, tex.width);
        yi = wrapIdx(yi, tex.height);
        return &tex.rgba[(static_cast<size_t>(yi) * static_cast<size_t>(tex.width) + xi) * 4];
    };
    const uint8_t* p00 = texel(x0, y0);
    const uint8_t* p10 = texel(x0 + 1, y0);
    const uint8_t* p01 = texel(x0, y0 + 1);
    const uint8_t* p11 = texel(x0 + 1, y0 + 1);
    for (int c = 0; c < 4; ++c) {
        float top = p00[c] * (1 - tx) + p10[c] * tx;
        float bot = p01[c] * (1 - tx) + p11[c] * tx;
        out[c] = static_cast<uint8_t>(std::clamp(top * (1 - ty) + bot * ty, 0.0f, 255.0f));
    }
}

void raster_uv_transfer(const ModelTextureCPU& src, const std::vector<std::array<float, 2>>& dstUv,
                        const std::vector<std::array<float, 2>>& srcUv, const uint32_t* indices,
                        uint32_t indexCount, std::vector<uint8_t>& dst, std::vector<uint8_t>& covered,
                        int dstW, int dstH) {
    for (uint32_t t = 0; t + 2 < indexCount; t += 3) {
        uint32_t ia = indices[t], ib = indices[t + 1], ic = indices[t + 2];
        if (ia >= dstUv.size() || ib >= dstUv.size() || ic >= dstUv.size()) continue;
        float ax = dstUv[ia][0] * dstW, ay = dstUv[ia][1] * dstH;
        float bx = dstUv[ib][0] * dstW, by = dstUv[ib][1] * dstH;
        float cx = dstUv[ic][0] * dstW, cy = dstUv[ic][1] * dstH;
        int x0 = std::max(0, static_cast<int>(std::floor(std::min({ax, bx, cx}))));
        int x1 = std::min(dstW - 1, static_cast<int>(std::ceil(std::max({ax, bx, cx}))));
        int y0 = std::max(0, static_cast<int>(std::floor(std::min({ay, by, cy}))));
        int y1 = std::min(dstH - 1, static_cast<int>(std::ceil(std::max({ay, by, cy}))));
        float denom = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
        if (std::fabs(denom) < 1e-8f) continue; // degenerate triangle in UV space
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                float px = x + 0.5f, py = y + 0.5f;
                float w0 = ((by - cy) * (px - cx) + (cx - bx) * (py - cy)) / denom;
                float w1 = ((cy - ay) * (px - cx) + (ax - cx) * (py - cy)) / denom;
                float w2 = 1.0f - w0 - w1;
                constexpr float kEps = -0.01f; // small tolerance so edge texels aren't missed
                if (w0 < kEps || w1 < kEps || w2 < kEps) continue;
                float su = w0 * srcUv[ia][0] + w1 * srcUv[ib][0] + w2 * srcUv[ic][0];
                float sv = w0 * srcUv[ia][1] + w1 * srcUv[ib][1] + w2 * srcUv[ic][1];
                uint8_t rgba[4];
                sample_wrap(src, su, sv, rgba);
                size_t o = (static_cast<size_t>(y) * dstW + x) * 4;
                for (int c = 0; c < 4; ++c) dst[o + c] = rgba[c];
                covered[static_cast<size_t>(y) * dstW + x] = 1;
            }
        }
    }
}

void dilate(std::vector<uint8_t>& dst, std::vector<uint8_t>& covered, int w, int h, int iterations) {
    for (int it = 0; it < iterations; ++it) {
        std::vector<uint8_t> next = covered;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                size_t idx = static_cast<size_t>(y) * w + x;
                if (covered[idx]) continue;
                static const int dxs[4] = {1, -1, 0, 0}, dys[4] = {0, 0, 1, -1};
                for (int d = 0; d < 4; ++d) {
                    int nx = x + dxs[d], ny = y + dys[d];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                    size_t nIdx = static_cast<size_t>(ny) * w + nx;
                    if (!covered[nIdx]) continue;
                    for (int c = 0; c < 4; ++c) dst[idx * 4 + c] = dst[nIdx * 4 + c];
                    next[idx] = 1;
                    break;
                }
            }
        }
        covered = std::move(next);
    }
}

void flip_normal_green_with_bitangent(std::vector<uint8_t>& rgba, std::vector<ModelMeshCPU>& meshes) {
    for (size_t p = 1; p < rgba.size(); p += 4) rgba[p] = static_cast<uint8_t>(255 - rgba[p]);
    for (ModelMeshCPU& mesh : meshes) {
        for (GVertex& v : mesh.vertices) {
            v.bx = -v.bx;
            v.by = -v.by;
            v.bz = -v.bz;
        }
    }
}

} // namespace castlemist::render::atlas_bake
