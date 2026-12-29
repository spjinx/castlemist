/// @file
/// @brief Decal pieces for the map window (castlemist/render/world_decals.h).

#include "castlemist/render/world_decals.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/world/decal_mesh.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace castlemist::render {
namespace cw = castlemist::world;

namespace {

bool drawn(const cw::WorldScene& s, size_t k) {
    return k < s.extras.decalLooks.size() && s.extras.decalLooks[k].ok &&
           cw::decal_skip(s.extras.decals.decals[k]) == cw::DecalSkip::None;
}

/// Projects @p tris and appends the result as a part when anything is left.
void add_part(const cw::WorldScene& s, uint32_t k, bool terrain, const std::vector<float>& tris, std::vector<DecalPart>& out) {
    const cw::MapDecal& d = s.extras.decals.decals[k];
    const cw::DecalLook& look = s.extras.decalLooks[k];
    cw::DecalMesh m;
    cw::project_decal(d, tris, m);
    if (m.idx.empty()) return;
    float tint[3];
    if (look.blend == cw::DecalBlend::Relief) {
        const cw::DecalAxes ax = cw::decal_axes(d);
        const auto& L = s.environment.light;
        float sun[3] = {0, 0, -1};   // toward the sun; straight up when the map has no light
        const float len = std::sqrt(L.sunDir[0] * L.sunDir[0] + L.sunDir[1] * L.sunDir[1] + L.sunDir[2] * L.sunDir[2]);
        if (L.present && len > 0)
            for (int r = 0; r < 3; ++r) sun[r] = -L.sunDir[r] / len;
        const float* axis[3] = {ax.u, ax.v, ax.n};
        for (int r = 0; r < 3; ++r) tint[r] = sun[0] * axis[r][0] + sun[1] * axis[r][1] + sun[2] * axis[r][2];
    } else {
        for (int r = 0; r < 3; ++r) tint[r] = std::pow(look.tint[r], 2.2f);   // the pass shades in linear
    }
    DecalPart p;
    p.decal = k;
    p.terrain = terrain;
    p.verts.resize(m.vertices());
    for (size_t v = 0; v < p.verts.size(); ++v) {
        DecalVtx& o = p.verts[v];
        std::memcpy(o.pos, &m.pos[v * 3], sizeof o.pos);
        std::memcpy(o.nrm, &m.nrm[v * 3], sizeof o.nrm);
        cw::decal_uv(d, look.colourUv, &m.raw[v * 2], o.uvColour);
        cw::decal_uv(d, look.maskUv, &m.raw[v * 2], o.uvMask);
        std::memcpy(o.tint, tint, sizeof o.tint);
        o.fade = look.fade;
        o.step = look.step;
    }
    p.idx = std::move(m.idx);
    out.push_back(std::move(p));
}

} // namespace

std::vector<DecalPart> terrain_decal_parts(const cw::WorldScene& s) {
    std::vector<DecalPart> out;
    std::vector<float> tris;
    for (size_t k = 0; k < s.extras.decals.decals.size(); ++k) {
        const cw::MapDecal& d = s.extras.decals.decals[k];
        if (!drawn(s, k) || (d.flags & cw::kDecalNoTerrain)) continue;
        tris.clear();
        cw::decal_terrain_triangles(s.terrain, d, tris);
        add_part(s, static_cast<uint32_t>(k), true, tris, out);
    }
    return out;
}

std::vector<DecalPart> model_decal_parts(const cw::WorldScene& s, uint32_t model, const ModelPreview& m) {
    std::vector<DecalPart> out;
    const auto& on = s.extras.decalProps;
    auto it = std::lower_bound(on.begin(), on.end(), model, [](const cw::DecalOnProp& x, uint32_t v) { return x.model < v; });
    std::vector<float> tris;
    while (it != on.end() && it->model == model) {
        const uint32_t k = it->decal;
        tris.clear();
        for (; it != on.end() && it->model == model && it->decal == k; ++it)
            if (k < s.extras.decals.decals.size() && it->prop < s.props.size())
                cw::decal_model_triangles(m, s.props[it->prop].world, s.extras.decals.decals[k], tris);
        if (k < s.extras.decals.decals.size() && drawn(s, k)) add_part(s, k, false, tris, out);
    }
    return out;
}

std::vector<uint32_t> decal_texture_ids(const cw::WorldScene& s) {
    std::vector<uint32_t> out;
    std::unordered_set<uint32_t> seen;
    for (size_t k = 0; k < s.extras.decals.decals.size(); ++k) {
        if (!drawn(s, k)) continue;
        for (uint32_t id : {s.extras.decalLooks[k].colour, s.extras.decalLooks[k].mask})
            if (id && seen.insert(id).second) out.push_back(id);
    }
    return out;
}

} // namespace castlemist::render
