#include "castlemist/ripper/worn_emblem.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <optional>

#include "castlemist/ripper/guild_emblem.h"

namespace castlemist::ripper {

namespace {

constexpr float kLift = 0.04f;   // game units (about a millimetre): in front of the cloth, and too little to see
constexpr int kMostSide = 1024;
constexpr size_t kSide = static_cast<size_t>(kEmblemSize);

struct Box {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
};

std::array<float, 2> uv_of(const GVertex& v, int set) {
    if (set <= 0 || set > 7) return {v.u, v.v};
    return {v.uv1[set - 1][0], v.uv1[set - 1][1]};
}

// The triangles that show some of the emblem: 0 to 1 is all there is of it.
std::vector<uint32_t> shown_triangles(const ModelMeshCPU& mesh, int set, Box& box) {
    std::vector<uint32_t> out;
    for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const uint32_t* id = &mesh.indices[t];
        if (std::max({id[0], id[1], id[2]}) >= mesh.vertices.size()) continue;
        std::array<std::array<float, 2>, 3> p;
        for (size_t k = 0; k < 3; ++k) p[k] = uv_of(mesh.vertices[id[k]], set);
        const float x0 = std::min({p[0][0], p[1][0], p[2][0]}), x1 = std::max({p[0][0], p[1][0], p[2][0]});
        const float y0 = std::min({p[0][1], p[1][1], p[2][1]}), y1 = std::max({p[0][1], p[1][1], p[2][1]});
        if (!(x1 > 0 && x0 < 1 && y1 > 0 && y0 < 1)) continue;   // not a number: out too
        out.insert(out.end(), id, id + 3);
        box = {std::min(box.x0, x0), std::min(box.y0, y0), std::max(box.x1, x1), std::max(box.y1, y1)};
    }
    return out;
}

// Clear pixels take the color beside them, so that no dark line shows where the picture is made smaller.
void bleed(std::vector<uint8_t>& px, int w, int h) {
    const auto at = [w](int x, int y) { return (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4; };
    std::vector<uint8_t> has(static_cast<size_t>(w) * static_cast<size_t>(h));
    std::array<uint64_t, 3> sum{};
    uint64_t n = 0;
    for (size_t i = 0; i < has.size(); ++i)
        if (px[i * 4 + 3]) {
            has[i] = 1, ++n;
            for (size_t c = 0; c < 3; ++c) sum[c] += px[i * 4 + c];
        }
    if (!n) return;
    for (int round = 0; round < 8; ++round) {
        const std::vector<uint8_t> had = has;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                if (had[at(x, y) / 4]) continue;
                std::array<int, 3> c{};
                int m = 0;
                for (const auto& [dx, dy] : {std::pair{-1, 0}, std::pair{1, 0}, std::pair{0, -1}, std::pair{0, 1}}) {
                    if (x + dx < 0 || y + dy < 0 || x + dx >= w || y + dy >= h || !had[at(x + dx, y + dy) / 4]) continue;
                    for (size_t k = 0; k < 3; ++k) c[k] += px[at(x + dx, y + dy) + k];
                    ++m;
                }
                if (!m) continue;
                for (size_t k = 0; k < 3; ++k) px[at(x, y) + k] = static_cast<uint8_t>(c[k] / m);
                has[at(x, y) / 4] = 1;
            }
    }
    for (size_t i = 0; i < has.size(); ++i)
        if (!has[i])
            for (size_t c = 0; c < 3; ++c) px[i * 4 + c] = static_cast<uint8_t>(sum[c] / n);
}

// The emblem where @p box of the UVs has it, as solid as the game's shader makes it; clear around it.
ModelTextureCPU picture_over(const std::vector<uint8_t>& rgba, const Box& box) {
    const auto side = [](float span) {
        const auto want = static_cast<uint32_t>(std::ceil(std::clamp(span, 0.0f, 64.0f) * kEmblemSize - 0.5f));
        return std::clamp(static_cast<int>(std::bit_ceil(std::max(want, 1u))), 4, kMostSide);
    };
    ModelTextureCPU t;
    t.width = side(box.x1 - box.x0);
    t.height = side(box.y1 - box.y0);
    t.mipCount = 1;
    t.fmt = "guild emblem";
    t.channels = "RGBA";
    t.rgba.resize(static_cast<size_t>(t.width) * static_cast<size_t>(t.height) * 4);
    const auto cover = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= kEmblemSize || y >= kEmblemSize) return 0;
        return std::min(255, 2 * rgba[(static_cast<size_t>(y) * kSide + static_cast<size_t>(x)) * 4 + 3]);
    };
    for (int y = 0; y < t.height; ++y)
        for (int x = 0; x < t.width; ++x) {
            const float u = box.x0 + (static_cast<float>(x) + 0.5f) / static_cast<float>(t.width) * (box.x1 - box.x0);
            const float v = box.y0 + (static_cast<float>(y) + 0.5f) / static_cast<float>(t.height) * (box.y1 - box.y0);
            const float fx = u * kEmblemSize - 0.5f, fy = v * kEmblemSize - 0.5f;
            if (!(fx > -1 && fy > -1 && fx < kEmblemSize && fy < kEmblemSize)) continue;
            const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy));
            const float ax = fx - static_cast<float>(ix), ay = fy - static_cast<float>(iy);
            std::array<float, 4> c{};
            for (int k = 0; k < 4; ++k) {
                const int px = ix + (k & 1), py = iy + (k >> 1);
                const float a = static_cast<float>(cover(px, py)) * ((k & 1) ? ax : 1 - ax) * ((k >> 1) ? ay : 1 - ay);
                if (!(a > 0)) continue;
                const uint8_t* s = &rgba[(static_cast<size_t>(py) * kSide + static_cast<size_t>(px)) * 4];
                for (size_t i = 0; i < 3; ++i) c[i] += a * s[i];
                c[3] += a;
            }
            if (!(c[3] > 0)) continue;
            uint8_t* o = &t.rgba[(static_cast<size_t>(y) * static_cast<size_t>(t.width) + static_cast<size_t>(x)) * 4];
            for (size_t i = 0; i < 3; ++i) o[i] = static_cast<uint8_t>(std::min(255.0f, c[i] / c[3] + 0.5f));
            o[3] = static_cast<uint8_t>(std::min(255.0f, c[3] + 0.5f));
        }
    bleed(t.rgba, t.width, t.height);
    return t;
}

// @p triangles of @p mesh, lifted off it, their UVs on the picture over @p box. @p back: seen from behind.
ModelMeshCPU lifted(const ModelMeshCPU& mesh, const std::vector<uint32_t>& triangles, int set, const Box& box, uint32_t material, bool back) {
    ModelMeshCPU out;
    out.materialIndex = material;
    out.meshFlags = mesh.meshFlags;
    out.fvf = mesh.fvf;
    out.stride = mesh.stride;
    out.hasTangents = mesh.hasTangents;
    out.hasSkin = mesh.hasSkin;
    out.meshName = mesh.meshName;
    out.visBone = mesh.visBone;
    out.uvDiscarded = mesh.uvDiscarded;
    std::vector<uint32_t> to(mesh.vertices.size(), UINT32_MAX), from;
    for (size_t t = 0; t < triangles.size(); t += 3)
        for (size_t k = 0; k < 3; ++k) {
            const uint32_t i = triangles[t + (back ? 2 - k : k)];
            if (to[i] == UINT32_MAX) {
                to[i] = static_cast<uint32_t>(from.size());
                from.push_back(i);
            }
            out.indices.push_back(to[i]);
        }
    const float way = back ? -1.0f : 1.0f;
    for (const uint32_t i : from) {
        GVertex v = mesh.vertices[i];
        const std::array<float, 2> uv = uv_of(v, set);
        v.u = (uv[0] - box.x0) / (box.x1 - box.x0);
        v.v = (uv[1] - box.y0) / (box.y1 - box.y0);
        for (auto& c : v.uv1) c[0] = v.u, c[1] = v.v;
        std::fill_n(v.col, 4, uint8_t{255});
        const float len = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
        if (len > 1e-6f) {
            v.nx *= way, v.ny *= way, v.nz *= way;
            v.px += v.nx / len * kLift, v.py += v.ny / len * kLift, v.pz += v.nz / len * kLift;
        }
        out.vertices.push_back(v);
    }
    out.vertexCount = static_cast<uint32_t>(out.vertices.size());
    for (const MorphTargetCPU& m : mesh.morphs) {   // it moves as the cloth under it does
        if (m.delta.size() < mesh.vertices.size() * 3) continue;
        MorphTargetCPU one{m.name, {}, m.weight, m.moved, m.token};
        for (const uint32_t i : from) one.delta.insert(one.delta.end(), &m.delta[size_t{i} * 3], &m.delta[size_t{i} * 3] + 3);
        out.morphs.push_back(std::move(one));
    }
    return out;
}

bool seen_from_behind(const ModelMaterialCPU& m, const ModelMeshCPU& mesh) {
    // As the prints have it: neither the colour pass nor the state word culls.
    return mesh.meshName == "cloth" || (m.hasRenderState && !(m.passFlags & 3) && !((m.renderState >> 36) & 3));
}

} // namespace

bool takes_emblem(const ModelPreview& piece) {
    return std::any_of(piece.materials.begin(), piece.materials.end(), [](const ModelMaterialCPU& m) { return m.emblemUv >= 0; });
}

bool wear_emblem(ModelPreview& piece, const std::vector<uint8_t>& rgba) {
    if (rgba.size() != kSide * kSide * 4) return false;
    put_emblem_on(piece, rgba);
    const size_t materials = piece.materials.size(), meshes = piece.meshes.size();
    bool laid = false;
    for (size_t at = 0; at < materials; ++at) {
        const int set = piece.materials[at].emblemUv;
        if (set < 0 || set > 7) continue;
        Box box;
        std::vector<std::pair<size_t, std::vector<uint32_t>>> on;
        for (size_t mi = 0; mi < meshes; ++mi)
            if (piece.meshes[mi].materialIndex == at)
                if (std::vector<uint32_t> t = shown_triangles(piece.meshes[mi], set, box); !t.empty()) on.emplace_back(mi, std::move(t));
        if (on.empty() || !(box.x1 - box.x0 > 1e-6f) || !(box.y1 - box.y0 > 1e-6f) || !std::isfinite(box.x1 - box.x0) ||
            !std::isfinite(box.y1 - box.y0))
            continue;
        ModelMaterialCPU m;
        m.index = static_cast<uint32_t>(piece.materials.size());
        m.materialName = "GuildEmblem";
        m.overlay = true;
        m.diffuseTex = m.surfaceTex = static_cast<int>(piece.textures.size());
        piece.textures.push_back(picture_over(rgba, box));
        for (const auto& [mi, triangles] : on)
            for (const bool back : {false, true})
                if (!back || seen_from_behind(piece.materials[at], piece.meshes[mi])) {
                    piece.meshes.push_back(lifted(piece.meshes[mi], triangles, set, box, m.index, back));
                    piece.totalVerts += piece.meshes.back().vertexCount;
                    piece.totalTris += static_cast<uint32_t>(piece.meshes.back().indices.size() / 3);
                }
        if (!piece.gameMaterials.empty()) piece.gameMaterials.emplace_back().index = m.index;   // side by side with `materials`
        piece.materials.push_back(std::move(m));
        laid = true;
    }
    return laid;
}

} // namespace castlemist::ripper
