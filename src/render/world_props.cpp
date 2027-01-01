/// @file
/// @brief CPU-side preparation of WorldView's prop models.

#include "world_props.h"
#include "world_layers.h"

#include "castlemist/render/world_prep.h"
#include "castlemist/world/homestead.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>

namespace castlemist::render {

PreparedModel prepare_world_model(const ModelPreview& m, bool withSkin) {
    PreparedModel p;
    if (m.meshes.empty()) return p;
    if (!std::isfinite(m.radius) || !std::isfinite(m.center[0]) || !std::isfinite(m.center[1]) ||
        !std::isfinite(m.center[2]))
        return p;
    flatten(m, p.verts, p.indices, p.lodRanges, &p.subRanges);
    if (p.verts.empty() || p.lodRanges.empty() || p.lodRanges[0].second == 0) {
        p = PreparedModel{};
        return p;
    }
    bake_ao(p.verts, p.indices);
    for (int k = 0; k < 3; ++k) p.center[k] = m.center[k];
    p.radius = m.radius;
    if (p.radius <= 0) {
        float r2 = 0;
        for (const MapVtx& v : p.verts) {
            const float dx = v.px - p.center[0], dy = v.py - p.center[1], dz = v.pz - p.center[2];
            r2 = std::max(r2, dx * dx + dy * dy + dz * dz);
        }
        p.radius = std::max(std::sqrt(r2), 1.0f);
    }

    // MatVtx in flatten's vertex order: mesh by mesh, each mesh's vertices.
    const bool skin = withSkin && m.joints.size() <= kSkinMaxJoints;
    p.matVerts.reserve(p.verts.size());
    if (skin) p.skinVerts.reserve(p.verts.size());
    const bool moreUvs = layers_need_more_uvs(m);
    if (moreUvs) p.uv23.reserve(p.verts.size());
    const bool plant = std::any_of(m.materials.begin(), m.materials.end(), [](const ModelMaterialCPU& x) { return x.plant != 0; });
    if (plant) p.colours.reserve(p.verts.size());
    size_t vi = 0;
    for (const ModelMeshCPU& mesh : m.meshes) {
        for (const GVertex& g : mesh.vertices) {
            const MapVtx& s = p.verts[vi++];
            MatVtx o;
            o.px = s.px; o.py = s.py; o.pz = s.pz;
            o.nx = s.nx; o.ny = s.ny; o.nz = s.nz; o.ao = s.ao;
            o.u0 = g.u; o.v0 = g.v;
            o.u1 = g.uv1[0][0]; o.v1 = g.uv1[0][1];
            p.matVerts.push_back(o);
            if (moreUvs) p.uv23.push_back({g.uv1[1][0], g.uv1[1][1], g.uv1[2][0], g.uv1[2][1]});
            if (plant) p.colours.push_back({g.col[0], g.col[1], g.col[2], g.col[3]});
            if (skin) {
                SkinVtx k{};
                for (int j = 0; j < 4; ++j) {
                    k.bone[j] = static_cast<uint16_t>(std::min<uint32_t>(g.bidx[j], kSkinMaxJoints - 1));
                    const float w = std::isfinite(g.bwt[j]) ? std::clamp(g.bwt[j], 0.0f, 1.0f) : 0.0f;
                    k.weight[j] = mesh.hasSkin ? static_cast<uint8_t>(std::lround(w * 255.0f)) : 0;
                }
                p.skinVerts.push_back(k);
            }
        }
    }
    std::vector<MapVtx>().swap(p.verts);   // the GVertex-order copy is in matVerts now
    p.ok = true;
    return p;
}

std::shared_ptr<const PreparedModel> prepare_world_model_shared(const ModelPreview& m, bool withSkin) {
    return std::make_shared<const PreparedModel>(prepare_world_model(m, withSkin));
}

PreparedModel prepare_collision_mesh(const castlemist::world::CollisionMesh& m) {
    PreparedModel p;
    const size_t nv = m.verts.size() / 3;
    if (nv == 0) return p;
    for (float f : m.verts)
        if (!std::isfinite(f)) return p;
    p.indices.reserve(m.indices.size());
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const uint32_t a = m.indices[t], b = m.indices[t + 1], c = m.indices[t + 2];
        if (a >= nv || b >= nv || c >= nv) continue;
        p.indices.insert(p.indices.end(), {a, b, c});
    }
    if (p.indices.empty()) return p;

    // Area-weighted vertex normals: the unnormalized cross product is twice
    // the triangle's area, so summing it weights each face by its size.
    std::vector<float> acc(nv * 3, 0.0f);
    const float* v = m.verts.data();
    for (size_t t = 0; t < p.indices.size(); t += 3) {
        const uint32_t i0 = p.indices[t], i1 = p.indices[t + 1], i2 = p.indices[t + 2];
        const Vec3 e1{v[i1 * 3] - v[i0 * 3], v[i1 * 3 + 1] - v[i0 * 3 + 1], v[i1 * 3 + 2] - v[i0 * 3 + 2]};
        const Vec3 e2{v[i2 * 3] - v[i0 * 3], v[i2 * 3 + 1] - v[i0 * 3 + 1], v[i2 * 3 + 2] - v[i0 * 3 + 2]};
        const Vec3 n = cross(e1, e2);
        for (uint32_t i : {i0, i1, i2}) {
            acc[i * 3] += n.x; acc[i * 3 + 1] += n.y; acc[i * 3 + 2] += n.z;
        }
    }
    float lo[3] = {v[0], v[1], v[2]}, hi[3] = {v[0], v[1], v[2]};
    p.verts.resize(nv);
    for (size_t i = 0; i < nv; ++i) {
        MapVtx& o = p.verts[i];
        o.px = v[i * 3]; o.py = v[i * 3 + 1]; o.pz = v[i * 3 + 2];
        const Vec3 n = norm({acc[i * 3], acc[i * 3 + 1], acc[i * 3 + 2]});
        o.nx = enc_n(n.x); o.ny = enc_n(n.y); o.nz = enc_n(n.z);
        o.ao = 255;
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], v[i * 3 + k]);
            hi[k] = std::max(hi[k], v[i * 3 + k]);
        }
    }
    for (int k = 0; k < 3; ++k) p.center[k] = (lo[k] + hi[k]) * 0.5f;
    float r2 = 0;
    for (const MapVtx& o : p.verts) {
        const float dx = o.px - p.center[0], dy = o.py - p.center[1], dz = o.pz - p.center[2];
        r2 = std::max(r2, dx * dx + dy * dy + dz * dz);
    }
    p.radius = std::max(std::sqrt(r2), 1.0f);
    p.lodRanges.emplace_back(0u, static_cast<uint32_t>(p.indices.size()));
    p.ok = true;
    return p;
}

Mat4 colmajor_to_rowvec(const float w[16]) {
    Mat4 r;
    std::memcpy(r.m, w, sizeof r.m);   // see the header: R = M^T is the same bytes
    return r;
}

float max_column_length(const float w[16]) {
    float best = 0;
    for (int c = 0; c < 3; ++c) {
        const float* col = w + c * 4;
        best = std::max(best, std::sqrt(col[0] * col[0] + col[1] * col[1] + col[2] * col[2]));
    }
    return best;
}

float ray_model_hit(const ModelPreview& m, const float w[16], const float o[3], const float d[3],
                    const std::vector<int>& hidden) {
    for (int k = 0; k < 16; ++k)
        if (!std::isfinite(w[k])) return -1;
    for (int k = 0; k < 3; ++k)
        if (!std::isfinite(o[k]) || !std::isfinite(d[k])) return -1;
    // A(r,c) = w[c*4 + r]; its inverse by cofactors, in double.
    auto A = [&](int r, int c) { return static_cast<double>(w[c * 4 + r]); };
    const double c00 = A(1, 1) * A(2, 2) - A(1, 2) * A(2, 1), c01 = A(1, 2) * A(2, 0) - A(1, 0) * A(2, 2),
                 c02 = A(1, 0) * A(2, 1) - A(1, 1) * A(2, 0);
    const double det = A(0, 0) * c00 + A(0, 1) * c01 + A(0, 2) * c02;
    if (!std::isfinite(det) || std::fabs(det) < 1e-30) return -1;
    const double id = 1.0 / det;
    const double inv[3][3] = {
        {c00 * id, (A(0, 2) * A(2, 1) - A(0, 1) * A(2, 2)) * id, (A(0, 1) * A(1, 2) - A(0, 2) * A(1, 1)) * id},
        {c01 * id, (A(0, 0) * A(2, 2) - A(0, 2) * A(2, 0)) * id, (A(0, 2) * A(1, 0) - A(0, 0) * A(1, 2)) * id},
        {c02 * id, (A(0, 1) * A(2, 0) - A(0, 0) * A(2, 1)) * id, (A(0, 0) * A(1, 1) - A(0, 1) * A(1, 0)) * id},
    };
    // Model-space ray: o' = A^-1 (o - T), d' = A^-1 d, d' left unnormalized
    // so that o' + t d' maps back to o + t d (t in the caller's units).
    const double rel[3] = {o[0] - static_cast<double>(w[12]), o[1] - static_cast<double>(w[13]),
                           o[2] - static_cast<double>(w[14])};
    double mo[3], md[3];
    for (int r = 0; r < 3; ++r) {
        mo[r] = inv[r][0] * rel[0] + inv[r][1] * rel[1] + inv[r][2] * rel[2];
        md[r] = inv[r][0] * d[0] + inv[r][1] * d[1] + inv[r][2] * d[2];
    }

    // Moller-Trumbore, two-sided, over every mesh's LOD0 triangles.
    double best = -1;
    for (const ModelMeshCPU& mesh : m.meshes) {
        if (std::binary_search(hidden.begin(), hidden.end(), mesh.sourceIndex)) continue;
        const size_t nv = mesh.vertices.size();
        const std::vector<uint32_t>& ix = mesh.indices;
        for (size_t t = 0; t + 2 < ix.size(); t += 3) {
            if (ix[t] >= nv || ix[t + 1] >= nv || ix[t + 2] >= nv) continue;
            const GVertex& a = mesh.vertices[ix[t]];
            const GVertex& b = mesh.vertices[ix[t + 1]];
            const GVertex& c = mesh.vertices[ix[t + 2]];
            const double e1[3] = {double(b.px) - a.px, double(b.py) - a.py, double(b.pz) - a.pz};
            const double e2[3] = {double(c.px) - a.px, double(c.py) - a.py, double(c.pz) - a.pz};
            const double p[3] = {md[1] * e2[2] - md[2] * e2[1], md[2] * e2[0] - md[0] * e2[2],
                                 md[0] * e2[1] - md[1] * e2[0]};
            const double det2 = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
            if (std::fabs(det2) < 1e-20) continue;   // parallel or degenerate
            const double inv2 = 1.0 / det2;
            const double s[3] = {mo[0] - a.px, mo[1] - a.py, mo[2] - a.pz};
            const double u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * inv2;
            if (u < 0 || u > 1) continue;
            const double q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
            const double v = (md[0] * q[0] + md[1] * q[1] + md[2] * q[2]) * inv2;
            if (v < 0 || u + v > 1) continue;
            const double tt = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv2;
            if (tt >= 0 && std::isfinite(tt) && (best < 0 || tt < best)) best = tt;
        }
    }
    return best < 0 ? -1.0f : static_cast<float>(best);
}

void PropSwapSlots::reset(const castlemist::world::WorldScene& s, const std::map<uint32_t, std::vector<uint64_t>>& told) {
    models_ = s.models.size();
    swaps_ = castlemist::world::prop_swaps(s);
    atRest_.clear();
    slot_.resize(swaps_.sets.size());
    for (size_t k = 0; k < slot_.size(); ++k) slot_[k] = swaps_.sets[k].model;
    // Room for the looks of a layout's decorations: most show one or two sets of parts, none more than six.
    spare_ = swaps_.sets.size();
    std::set<uint32_t> decorations;
    for (const castlemist::world::PropInstance& p : s.props)
        if (p.group == castlemist::world::kHomesteadGroup) decorations.insert(p.model);
    // And for each clip a placement can be told to play: the parts it shows, twice where they change on the way.
    size_t clips = 0;
    for (const auto& [m, c] : told)
        if (m < swaps_.ofModel.size()) clips += c.size() * (1 + swaps_.ofModel[m].size()) * 2;
    swaps_.sets.resize(spare_ + std::min<size_t>(decorations.size() * 4, 1024) + std::min<size_t>(clips, 4096));
}

uint32_t PropSwapSlots::take(uint32_t base, const std::vector<int>& hidden, bool& fresh) {
    fresh = false;
    if (base >= size() || this->hidden(base) == hidden) return base;
    castlemist::world::PropSwap want = changes(base);
    want.model = model_of(base);
    want.hidden = hidden;
    if (want == castlemist::world::PropSwap{want.model, {}, {}, {}, 0, this->hidden(want.model)}) return want.model;
    for (size_t k = 0; k < spare_; ++k)
        if ((k >= slot_.size() || slot_[k] == models_ + k) && swaps_.sets[k] == want) return static_cast<uint32_t>(models_ + k);
    if (spare_ >= swaps_.sets.size()) return base;
    fresh = true;
    swaps_.sets[spare_] = std::move(want);
    return static_cast<uint32_t>(models_ + spare_++);
}

namespace {

/// Whether @p c gives one of the model's meshes a value its material does not have already.
bool changes_constant(const ModelPreview& p, const castlemist::world::PropConstant& c) {
    for (const ModelMeshCPU& mesh : p.meshes) {
        if (mesh.sourceIndex < 0 || static_cast<uint32_t>(mesh.sourceIndex) != c.mesh) continue;
        if (mesh.materialIndex >= p.materials.size()) return false;
        for (const auto& [name, v] : p.materials[mesh.materialIndex].namedConstantVectors)
            if (name == c.name) return !std::equal(v.begin(), v.end(), std::begin(c.value));
        return true;
    }
    return false;
}

} // namespace

std::vector<uint32_t> PropSwapSlots::settle(uint32_t m, const ModelPreview& preview,
                                            const std::map<uint64_t, std::vector<int>>& hidden) {
    std::vector<uint32_t> used;
    if (m >= swaps_.ofModel.size()) return used;
    // The model's own slot is a placement without a clip (and every plant).
    castlemist::world::PropSwap own{m};
    if (const auto h = hidden.find(0); h != hidden.end() && !h->second.empty()) atRest_[m] = own.hidden = h->second;
    if (swaps_.ofModel[m].empty()) return used;
    castlemist::world::BlitSlots all;
    for (const ModelMaterialCPU& mat : preview.materials) all.insert(all.end(), mat.blitSlots.begin(), mat.blitSlots.end());
    const bool takesColor = std::any_of(preview.materials.begin(), preview.materials.end(),
                                        [](const ModelMaterialCPU& mat) { return mat.modelColor; });
    for (uint32_t k : swaps_.ofModel[m]) {
        castlemist::world::PropSwap& b = swaps_.sets[k];
        if (!takesColor) b.color = {};
        if (const auto h = hidden.find(b.clip); h != hidden.end()) b.hidden = h->second;
        b.clip = 0;
        b.blit = castlemist::world::effective_blit(all, b.blit);
        std::erase_if(b.constants, [&](const castlemist::world::PropConstant& c) { return !changes_constant(preview, c); });
        slot_[k] = m;
        if (b == own) continue;
        const auto same = std::find_if(used.begin(), used.end(),
                                       [&](uint32_t s) { return swaps_.sets[s - models_] == b; });
        slot_[k] = same != used.end() ? *same : static_cast<uint32_t>(models_ + k);
        if (slot_[k] == models_ + k) used.push_back(slot_[k]);
    }
    return used;
}

uint32_t PropSwapSlots::slot_of(uint32_t prop, uint32_t model) const {
    const int32_t k = prop < swaps_.ofProp.size() ? swaps_.ofProp[prop] : -1;
    return k < 0 ? model : slot_[static_cast<size_t>(k)];
}

const std::vector<int>& PropSwapSlots::hidden(uint32_t slot) const {
    static const std::vector<int> kNone;
    if (slot >= models_) return changes(slot).hidden;
    const auto it = atRest_.find(slot);
    return it == atRest_.end() ? kNone : it->second;
}

const castlemist::world::PropSwap& PropSwapSlots::changes(uint32_t slot) const {
    static const castlemist::world::PropSwap kNone{};
    return slot < models_ || slot >= size() ? kNone : swaps_.sets[slot - models_];
}

} // namespace castlemist::render
