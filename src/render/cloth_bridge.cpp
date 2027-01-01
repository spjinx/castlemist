/// @file
/// @brief Driving the reverse-engineered GW2 cloth solver from the displayed mesh.

#include "detail/state.h"

#include "castlemist/extract/cloth_mesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace castlemist::render {

// --- live cloth simulation --------------------------------------------------
// Step the solver one frame and stream the deformed verts into g_vb_cloth.
// Returns the buffer to draw with, or nullptr when cloth isn't running. File-driven
// cloth moves only its own submeshes; their bones then carry them as at rest.
ID3D11Buffer* cloth_step_and_upload() {
    if (!g_cloth_enabled || !g_cloth.active() || !g_vb_cloth || !g_ctx) return nullptr;
    // Real time, so cloth falls as fast at 30 frames a second as at 144; the solver steps at a
    // fixed 30 a second and blends between its steps. A pinned clock: one 60th a frame.
    const LONGLONG now = now_qpc();
    float dt = 1.0f / 60.0f;
    if (g_time_pin < 0.0f && g_cloth_last && g_qpc_freq.QuadPart)
        dt = std::clamp(static_cast<float>(double(now - g_cloth_last) / g_qpc_freq.QuadPart), 0.0f, 0.1f);
    g_cloth_last = now;
    g_cloth.update(dt, g_cloth_wind);
    if (g_cloth_work.size() != g_cloth_rest.size()) g_cloth_work = g_cloth_rest;
    if (g_cloth_file_active) {
        g_cloth.writeBackProxy();
        for (const GVertex& v : g_cloth.proxyVertices()) {
            GVertex& to = g_cloth_work[v.bidx[0]];   // set_cloth_enabled
            to.px = v.px, to.py = v.py, to.pz = v.pz;
            to.nx = v.nx, to.ny = v.ny, to.nz = v.nz;
        }
    } else {
        g_cloth.writeBack(g_cloth_work);
    }
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(g_ctx->Map(g_vb_cloth.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return nullptr;
    std::memcpy(ms.pData, g_cloth_work.data(), g_cloth_work.size() * sizeof(GVertex));
    g_ctx->Unmap(g_vb_cloth.Get(), 0);
    return g_vb_cloth.Get();
}

namespace {

/// The submesh of cloth piece @p k, or null when the model has no mesh of it.
const SubMesh* cloth_submesh(size_t k) {
    for (size_t i = 0; i < g_subs.size(); ++i)
        if (g_parts.slot(i) == static_cast<uint32_t>(castlemist::extract::kClothPart) + k) return &g_subs[i];
    return nullptr;
}

/// True when submesh @p s has the piece's very vertices: a few models store the cloth once more
/// as a plain mesh (3845803, 3712468).
bool same_surface(const SubMesh& s, const ClothPieceCPU& p) {
    if (s.matIndex != p.materialIndex || s.lodVerts.empty() || static_cast<size_t>(s.lodVerts[0]) != p.vertices.size() ||
        s.firstVertex + p.vertices.size() > g_cloth_rest.size())
        return false;
    std::vector<std::array<float, 3>> a, b;
    for (size_t i = 0; i < p.vertices.size(); ++i) {
        const GVertex &x = g_cloth_rest[s.firstVertex + i], &y = p.vertices[i];
        a.push_back({x.px, x.py, x.pz});
        b.push_back({y.px, y.py, y.pz});
    }
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    return a == b;
}

} // namespace

bool has_cloth() {
    return g_has_model && (!g_cloth_pieces.empty() || (g_cloth_rest.size() >= 3 && g_cloth_lod0.size() >= 3));
}
bool cloth_enabled() { return g_cloth_enabled; }
void set_cloth_wind(float x, float y, float z) { g_cloth_wind[0] = x; g_cloth_wind[1] = y; g_cloth_wind[2] = z; }

void cloth_stats(int& verts, int& locked, float& maxDisp, float& meanDisp) {
    verts = static_cast<int>(g_cloth.vertexCount());
    locked = static_cast<int>(g_cloth.lockedCount());
    maxDisp = 0.0f; meanDisp = 0.0f;
    if (g_cloth_enabled) g_cloth.displacementStats(maxDisp, meanDisp);
}

void set_cloth_enabled(bool on) {
    if (on == g_cloth_enabled) return;
    if (on) {
        // Preferred: the authored cloth, on the submeshes the model has of it. The solver puts the
        // pinned vertices first and keeps a vertex's other fields: bidx[0] says which one it is.
        std::vector<ClothPieceCPU> moving;
        for (size_t k = 0; k < g_cloth_pieces.size(); ++k)
            if (const SubMesh* s = cloth_submesh(k); s && s->firstVertex + g_cloth_pieces[k].vertices.size() <= g_cloth_rest.size()) {
                ClothPieceCPU& p = moving.emplace_back(g_cloth_pieces[k]);
                for (size_t i = 0; i < p.vertices.size(); ++i) p.vertices[i].bidx[0] = s->firstVertex + static_cast<uint32_t>(i);
            }
        if (g_vb_cloth && !moving.empty() && g_cloth.buildFromPieces(moving)) {
            for (size_t i = 0; i < g_subs.size(); ++i)
                g_subs[i].underCloth = g_parts.slot(i) < static_cast<uint32_t>(castlemist::extract::kClothPart) &&
                                       std::any_of(moving.begin(), moving.end(), [&](const ClothPieceCPU& p) { return same_surface(g_subs[i], p); });
            g_cloth_work = g_cloth_rest;
            g_cloth_file_active = true;
            g_cloth_enabled = true;
            springs_beside_cloth();
            return;
        }
        // Fallback demo: auto-pin the whole render mesh as one cloth.
        if (g_cloth_rest.size() < 3 || g_cloth_lod0.size() < 3 || !g_vb_cloth) return;
        ModelMeshCPU mm;
        mm.vertices = g_cloth_rest;
        mm.indices  = g_cloth_lod0;
        if (!g_cloth.buildFromMesh(mm, /*pinAxis=Z (up is -Z)*/ 2, 0.12f)) { g_cloth.clear(); return; }
        g_cloth_work = g_cloth_rest;
        g_cloth_file_active = false;
        g_cloth_enabled = true;
    } else {
        g_cloth_enabled = false;
        g_cloth_file_active = false;
        for (SubMesh& s : g_subs) s.underCloth = false;
        g_cloth.clear();
        springs_beside_cloth();
    }
}


} // namespace castlemist::render
