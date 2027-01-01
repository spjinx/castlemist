/// @file
/// @brief WorldView's instanced draw: mesh upload, cull into buckets, one
///        instance stream per frame.

#include "world_draw.h"

#include "world_ingame.h"

#include "castlemist/world/zone_tint.h"
#include "detail/mesh_bake.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

/// Per-instance stream entry (the fly view's MapInstGPU): the three world
/// columns of the row-vector world matrix, then rgb tint + alpha.
struct InstGPU {
    float r0[4], r1[4], r2[4], tint[4];
};
static_assert(sizeof(InstGPU) == 64, "the instance input layout hardcodes a 64-byte stride");
static_assert(sizeof(InstGPU) == sizeof(FoliageInstGPU), "bind_streams strides both streams alike");

/// Drawn in pass 2 (blended, depth writes off).
bool is_pass2(WorldAlpha a) {
    return a != WorldAlpha::Opaque && a != WorldAlpha::Clip && a != WorldAlpha::Unmapped;
}

/// world_shaders::kPropMat's MatCB (register b1).
struct MatCB {
    float uvOffset[2]; float uvSet; float alphaMode;
    float textured;    float tint[3];
    float uvTurn[4] = {1, 0, 0, 1};   ///< the 2 x 2 of tex_transform_rows, by rows
};
static_assert(sizeof(MatCB) == kMatCBBytes);

/// world_shaders::kPropSkinned's SkinCB (register b2).
struct SkinCB {
    uint32_t base, count;
    uint32_t step;   ///< bones from one instance's palette to the next; 0: they share one
    uint32_t _pad;
};
static_assert(sizeof(SkinCB) == kSkinCBBytes, "the owner creates SkinCB's buffer with kSkinCBBytes");

/// The props' LOD rule, the In-game look's too (game_lod).
int screen_lod(float radiusW, float d2, const MeshGPU& m, const float* switchAt = nullptr) {
    return game_lod(radiusW, d2, static_cast<int>(m.lodRanges.size()), switchAt);
}

} // namespace

void place(InstCPU& in, const MeshGPU& m) {
    const Vec3 c = transformPoint({m.center[0], m.center[1], m.center[2]}, in.world);
    in.centerW[0] = c.x; in.centerW[1] = c.y; in.centerW[2] = c.z;
    in.radiusW = m.radius * in.scale;
    in.ready = std::isfinite(c.x) && std::isfinite(c.y) && std::isfinite(c.z) && std::isfinite(in.radiusW);
}

bool finite16(const float w[16]) {
    for (int k = 0; k < 16; ++k)
        if (!std::isfinite(w[k])) return false;
    return true;
}

bool upload_mesh(ID3D11Device* dev, const PreparedModel& p, MeshGPU& out) {
    const bool mat = !p.matVerts.empty();
    const size_t nv = mat ? p.matVerts.size() : p.verts.size();
    if (!dev || !p.ok || nv == 0 || p.indices.empty()) return false;
    if (!p.skinVerts.empty() && p.skinVerts.size() != nv) return false;
    MeshGPU m;
    m.stride = mat ? static_cast<UINT>(sizeof(MatVtx)) : static_cast<UINT>(sizeof(MapVtx));
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.ByteWidth = static_cast<UINT>(nv * m.stride);
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sd{mat ? static_cast<const void*>(p.matVerts.data()) : p.verts.data(), 0, 0};
    if (FAILED(dev->CreateBuffer(&bd, &sd, &m.vb))) return false;
    if (!p.skinVerts.empty()) {
        bd.ByteWidth = static_cast<UINT>(p.skinVerts.size() * sizeof(SkinVtx));
        sd.pSysMem = p.skinVerts.data();
        if (FAILED(dev->CreateBuffer(&bd, &sd, &m.vbSkin))) return false;
    }
    if (!p.uv23.empty() && p.uv23.size() == nv) {
        bd.ByteWidth = static_cast<UINT>(p.uv23.size() * sizeof(p.uv23[0]));
        sd.pSysMem = p.uv23.data();
        if (FAILED(dev->CreateBuffer(&bd, &sd, &m.vbUv23))) return false;
    }
    if (!p.colours.empty() && p.colours.size() == nv) {
        bd.ByteWidth = static_cast<UINT>(p.colours.size() * sizeof(p.colours[0]));
        sd.pSysMem = p.colours.data();
        if (FAILED(dev->CreateBuffer(&bd, &sd, &m.vbColour))) return false;
    }
    bd.ByteWidth = static_cast<UINT>(p.indices.size() * sizeof(uint32_t));
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    sd.pSysMem = p.indices.data();
    if (FAILED(dev->CreateBuffer(&bd, &sd, &m.ib))) return false;
    m.lodRanges = p.lodRanges;
    m.subRanges = p.subRanges;
    std::memcpy(m.center, p.center, sizeof m.center);
    m.radius = p.radius;
    m.ok = true;
    out = std::move(m);
    return true;
}

void swap_diffuses(MeshGPU& mesh, const ModelPreview& preview, const castlemist::world::PropBlit& blit) {
    for (size_t i = 0; i < mesh.materials.size() && i < preview.materials.size(); ++i) {
        PropMatGPU& pm = mesh.materials[i];
        if (pm.layers) {
            pm.layers = std::make_shared<PropLayers>(*pm.layers);
            for (uint32_t& f : pm.layers->files)
                f = castlemist::world::swapped_texture(preview.materials[i].blitSlots, f, blit);
        }
        const uint32_t own = pm.m.diffuseFileId;
        const uint32_t to = castlemist::world::swapped_texture(preview.materials[i].blitSlots, own, blit);
        if (to == own) continue;
        pm.m.diffuseFileId = to;
        pm.ownFileId = own;
    }
}

void recolour(MeshGPU& mesh, const ModelPreview& preview, const std::array<uint8_t, 4>& color) {
    if (color == std::array<uint8_t, 4>{}) return;
    const std::array<float, 4> c = castlemist::world::model_color(color);
    for (size_t i = 0; i < mesh.materials.size() && i < preview.materials.size(); ++i) {
        for (int k = 0; k < 3; ++k) {
            const float by = std::pow(c[static_cast<size_t>(k)] * 2.0f, 2.2f);
            mesh.materials[i].layerTint[k] = by;
            if (preview.materials[i].placement_tints()) mesh.materials[i].tint[k] = by;
        }
    }
}

void own_falloff(ID3D11Device* dev, MeshGPU& mesh, const std::vector<castlemist::world::PropConstant>& constants) {
    for (const castlemist::world::PropConstant& c : constants) {
        if (c.name != "prkfall") continue;
        uint32_t from = UINT32_MAX;
        for (const std::vector<SubRange>& subs : mesh.subRanges)
            for (const SubRange& s : subs)
                if (s.mesh == static_cast<int>(c.mesh)) from = s.material;
        if (from >= mesh.materials.size() || !mesh.materials[from].layers) continue;
        PropMatGPU own = mesh.materials[from];
        own.layers = std::make_shared<PropLayers>(*own.layers);
        for (size_t n = 0; n < own.layers->data.count[0]; ++n) std::copy_n(c.value, 2, own.layers->data.b[n]);
        if (!upload_layers(dev, *own.layers)) continue;
        const auto to = static_cast<uint32_t>(mesh.materials.size());
        mesh.materials.push_back(std::move(own));
        for (std::vector<SubRange>& subs : mesh.subRanges)
            for (SubRange& s : subs)
                if (s.mesh == static_cast<int>(c.mesh)) s.material = to;
    }
}

void hide_parts(MeshGPU& mesh, const std::vector<int>& hidden) {
    for (std::vector<SubRange>& subs : mesh.subRanges)
        for (SubRange& s : subs)
            if (std::binary_search(hidden.begin(), hidden.end(), s.mesh)) {
                s.count = 0;
                mesh.partsHidden = true;
            }
}

uint32_t prop_diffuse(const PropMatGPU& pm, const TextureCache& textures) {
    return pm.ownFileId && textures.state(pm.m.diffuseFileId) == TextureCache::State::Failed ? pm.ownFileId
                                                                                            : pm.m.diffuseFileId;
}

void upload_collision(ID3D11Device* dev, const castlemist::world::Collision& C, std::vector<MeshGPU>& meshes,
                      std::vector<InstCPU>& insts) {
    meshes.clear();
    insts.clear();
    {
        std::vector<PreparedModel> prep(C.meshes.size());
        parallel_for(C.meshes.size(), [&](size_t i) { prep[i] = prepare_collision_mesh(C.meshes[i]); });
        meshes.resize(C.meshes.size());
        for (size_t i = 0; i < prep.size(); ++i) upload_mesh(dev, prep[i], meshes[i]);
    }
    for (size_t i = 0; i < C.instances.size(); ++i) {
        const auto& ci = C.instances[i];
        if (ci.mesh >= meshes.size() || !meshes[ci.mesh].ok || !finite16(ci.world)) continue;
        InstCPU in;
        in.mesh = ci.mesh;
        in.source = static_cast<uint32_t>(i);
        in.world = colmajor_to_rowvec(ci.world);
        in.scale = max_column_length(ci.world);
        place(in, meshes[ci.mesh]);
        if (in.ready) insts.push_back(in);
    }
}

bool InstancedBatch::ensure_capacity(ID3D11Device* dev, uint32_t need) {
    if (instVB_ && instCap_ >= need) return true;
    const uint32_t cap = std::max<uint32_t>(need + need / 2, 4096);
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.ByteWidth = cap * sizeof(InstGPU);
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ComPtr<ID3D11Buffer> nb;
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &nb))) return false;
    instVB_ = nb;
    instCap_ = cap;
    return true;
}

int InstancedBatch::cull_into(const std::vector<InstCPU>& insts, const std::vector<MeshGPU>& meshes,
                              const float* tint, float alpha, const WorldCamera& cam, float farD,
                              const float planes[6][4], CullSkin which, const std::vector<uint8_t>* skip) {
    bucketOf_.assign(meshes.size() * 4, -1);
    skinBucketOf_.clear();
    int visible = 0;
    const bool useSkip = skip && skip->size() == insts.size();
    for (size_t ii = 0; ii < insts.size(); ++ii) {
        const InstCPU& in = insts[ii];
        if (!in.ready || in.hide || in.mesh >= meshes.size()) continue;   // model not streamed in yet, or its layer is off
        if (useSkip && (*skip)[ii]) continue;
        const bool posed = in.clip >= 0 || in.turns;
        if ((which == CullSkin::Static && posed) || (which == CullSkin::Skinned && !posed)) continue;
        const MeshGPU& m = meshes[in.mesh];
        if (!m.ok) continue;
        const float dx = in.centerW[0] - cam.pos[0], dy = in.centerW[1] - cam.pos[1],
                    dz = in.centerW[2] - cam.pos[2];
        const float d2 = dx * dx + dy * dy + dz * dz, reach = farD + in.reach();
        if (d2 > reach * reach) continue;   // one compare; rejects most of a big map
        bool out = false;
        for (int p = 0; p < 6 && !out; ++p)
            out = planes[p][0] * in.centerW[0] + planes[p][1] * in.centerW[1] + planes[p][2] * in.centerW[2] +
                      planes[p][3] < -in.reach();
        if (out) continue;
        const int lod = screen_lod(in.radiusW, d2, m, in.lodAt);
        int* slot;
        if (which == CullSkin::Skinned || (which == CullSkin::Static && in.slide >= 0)) {   // (mesh, play, LOD)
            const int play = which == CullSkin::Skinned ? in.clip : in.slide;
            const uint64_t key = (static_cast<uint64_t>(in.mesh) << 34) |
                                 (static_cast<uint64_t>(static_cast<uint32_t>(play)) << 2) |
                                 static_cast<uint64_t>(lod);
            slot = &skinBucketOf_.try_emplace(key, -1).first->second;
        } else {
            slot = &bucketOf_[static_cast<size_t>(in.mesh) * 4 + static_cast<size_t>(lod)];
        }
        if (*slot < 0) {
            *slot = static_cast<int>(buckets_.size());
            Bucket nb{&m, lod, tint, alpha, {}, {}, {}, d2};
            nb.meshIndex = in.mesh;
            nb.clip = which == CullSkin::Skinned ? in.clip : -1;
            nb.turns = which == CullSkin::Skinned && in.turns;
            nb.slide = which == CullSkin::All ? -1 : in.slide;
            buckets_.push_back(std::move(nb));
        }
        Bucket& bk = buckets_[static_cast<size_t>(*slot)];
        bk.worlds.push_back(in.world.m);
        bk.nearD2 = std::min(bk.nearD2, d2);
        ++visible;
    }
    return visible;
}

std::vector<std::pair<uint32_t, int>> InstancedBatch::palette_keys() {
    std::vector<std::pair<uint32_t, int>> keys;
    for (Bucket& b : buckets_) {
        b.paletteKey = -1;
        if (b.clip < 0 || b.turns) continue;
        const std::pair<uint32_t, int> k{b.meshIndex, b.clip};
        const auto it = std::find(keys.begin(), keys.end(), k);   // a handful per frame
        b.paletteKey = static_cast<int>(it - keys.begin());
        if (it == keys.end()) keys.push_back(k);
    }
    return keys;
}

void InstancedBatch::set_palettes(const std::vector<uint32_t>& base, const std::vector<uint32_t>& count) {
    for (Bucket& b : buckets_) {
        const size_t k = static_cast<size_t>(b.paletteKey);
        if (b.paletteKey < 0 || k >= base.size() || k >= count.size()) continue;
        b.paletteBase = base[k];
        b.boneCount = count[k];
    }
}

bool InstancedBatch::upload(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    first_.clear();
    uint32_t total = 0;
    for (const Bucket& b : buckets_) total += static_cast<uint32_t>(b.worlds.size());
    if (total == 0 || !ensure_capacity(dev, total)) return false;
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(ctx->Map(instVB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return false;
    auto* dst = static_cast<InstGPU*>(ms.pData);
    first_.assign(buckets_.size(), 0);
    uint32_t off = 0;
    for (size_t b = 0; b < buckets_.size(); ++b) {
        first_[b] = off;
        for (const float* m : buckets_[b].worlds) {
            // Column c of the row-vector W (W[r][c] = m[r*4+c]), so that
            // world_c = dot((p,1), column c) -- the fly view's pack_inst.
            InstGPU& o = dst[off++];
            float* cols[3] = {o.r0, o.r1, o.r2};
            for (int c = 0; c < 3; ++c)
                for (int r = 0; r < 4; ++r) cols[c][r] = m[r * 4 + c];
            for (int k = 0; k < 3; ++k) o.tint[k] = buckets_[b].tint[k];
            o.tint[3] = buckets_[b].alpha;
        }
    }
    ctx->Unmap(instVB_.Get(), 0);
    return true;
}

void InstancedBatch::bind_streams(ID3D11DeviceContext* ctx, size_t b, ID3D11Buffer* cbSkin) const {
    const Bucket& bk = buckets_[b];
    const bool skin = cbSkin && (bk.clip >= 0 || bk.turns) && bk.mesh->vbSkin;
    ID3D11Buffer* vbs[] = {bk.mesh->vb.Get(), instVB_.Get(), skin ? bk.mesh->vbSkin.Get() : nullptr};
    const UINT strides[] = {bk.mesh->stride, sizeof(InstGPU), sizeof(SkinVtx)};
    const UINT offsets[] = {0, first_[b] * static_cast<UINT>(sizeof(InstGPU)), 0};
    ctx->IASetVertexBuffers(0, skin ? 3 : 2, vbs, strides, offsets);
    ctx->IASetIndexBuffer(bk.mesh->ib.Get(), DXGI_FORMAT_R32_UINT, 0);
    if (!skin) return;
    const SkinCB c{bk.paletteBase, bk.boneCount, bk.turns ? bk.boneCount : 0, 0};
    D3D11_MAPPED_SUBRESOURCE ms;
    if (SUCCEEDED(ctx->Map(cbSkin, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
        std::memcpy(ms.pData, &c, sizeof c);
        ctx->Unmap(cbSkin, 0);
    }
    ctx->VSSetConstantBuffers(2, 1, &cbSkin);
}

int InstancedBatch::draw(ID3D11Device* dev, ID3D11DeviceContext* ctx, const InstPipeline& pl, size_t& tris) {
    if (!upload(dev, ctx)) return 0;
    return draw_uploaded(ctx, pl, tris);
}

int InstancedBatch::draw_uploaded(ID3D11DeviceContext* ctx, const InstPipeline& pl, size_t& tris) {
    if (buckets_.empty() || first_.size() != buckets_.size()) return 0;   // upload() failed or did not run
    ctx->IASetInputLayout(pl.il);
    ctx->VSSetShader(pl.vs, nullptr, 0);
    ctx->PSSetShader(pl.ps, nullptr, 0);
    bool blending = false;
    int draws = 0;
    for (size_t b = 0; b < buckets_.size(); ++b) {
        const Bucket& bk = buckets_[b];
        if (bk.lod >= static_cast<int>(bk.mesh->lodRanges.size())) continue;
        const auto range = bk.mesh->lodRanges[static_cast<size_t>(bk.lod)];
        if (range.second == 0) continue;
        if (bk.alpha < 1.0f && !blending) {
            ctx->OMSetBlendState(pl.bsAlpha, nullptr, 0xffffffff);
            ctx->OMSetDepthStencilState(pl.dssNoWrite, 0);
            blending = true;
        }
        bind_streams(ctx, b);
        auto issue = [&](uint32_t first, uint32_t count) {
            if (count == 0) return;
            ctx->DrawIndexedInstanced(count, static_cast<UINT>(bk.worlds.size()), first, 0, 0);
            ++draws;
            tris += static_cast<size_t>(count / 3) * bk.worlds.size();
        };
        if (bk.mesh->partsHidden && static_cast<size_t>(bk.lod) < bk.mesh->subRanges.size())
            for (const SubRange& s : bk.mesh->subRanges[static_cast<size_t>(bk.lod)]) issue(s.first, s.count);
        else
            issue(range.first, range.second);
    }
    if (blending) {
        ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        ctx->OMSetDepthStencilState(pl.dss, 0);
    }
    return draws;
}

bool InstancedBatch::lod_ok(const Bucket& bk) {
    return bk.lod >= 0 && bk.lod < static_cast<int>(bk.mesh->lodRanges.size()) &&
           bk.mesh->lodRanges[static_cast<size_t>(bk.lod)].second > 0;
}

const std::vector<SubRange>* InstancedBatch::subs_of(const Bucket& bk) {
    const auto lod = static_cast<size_t>(bk.lod);
    return lod < bk.mesh->subRanges.size() ? &bk.mesh->subRanges[lod] : nullptr;
}

void InstancedBatch::gather(const PropMatPipeline& pl, int pass) {
    gathered_ = pass;
    plantsMoved_ = 0;
    bare_.clear();
    parts_.clear();
    more_.clear();
    room_.clear();
    // Sub-range @p r's diffuse view and alpha mode; null when it draws in the
    // AO look (no diffuse, UV2+, texture pending or failed, Unmapped blend).
    auto look_of = [&](const PropMatGPU& pm, WorldAlpha& a) -> ID3D11ShaderResourceView* {
        if (!pm.m.textured) return nullptr;
        const uint32_t file = prop_diffuse(pm, *pl.textures);
        ID3D11ShaderResourceView* srv = pl.textures->srv(file, pl.srgb);
        if (!srv) return nullptr;
        a = pm.alphaBy[prop_alpha_index(pl.textures->info(file))];
        if (a == WorldAlpha::Relief) return pl.textures->srv(file, false);   // directions, not a colour
        return a == WorldAlpha::Unmapped ? nullptr : srv;
    };
    auto resolve = [&](const MeshGPU& m, const SubRange& r, WorldAlpha& a) -> ID3D11ShaderResourceView* {
        if (r.count == 0 || r.material >= m.materials.size()) return nullptr;
        const PropMatGPU& pm = m.materials[r.material];
        if (pm.look.at != pl.textures->changed() || pm.look.srgb != pl.srgb) {
            PropMatGPU::Look l{pl.textures->changed(), pl.srgb, nullptr, WorldAlpha::Opaque};
            l.srv = look_of(pm, l.alpha);
            pm.look = l;
        }
        a = pm.look.alpha;
        return pm.look.srv;
    };
    // The constants of one textured sub-range.
    auto add_part = [&](size_t b, const SubRange& r, ID3D11ShaderResourceView* srv, WorldAlpha a) {
        const Bucket& bk = buckets_[b];
        const PropMatGPU& pm = bk.mesh->materials[r.material];
        Part part{b, &r, srv, a};
        // Its other colour textures too, once all are there.
        std::array<ID3D11ShaderResourceView*, kMaxLayerTextures> more;
        const bool layers = pm.layers && pl.psLayers && pl.srgb && layer_views(*pm.layers, *pl.textures, more.data());
        if (layers) {
            part.srv = pl.textures->srv(prop_diffuse(pm, *pl.textures), false);   // as stored: the shader decodes the sum
            part.more = static_cast<int>(more_.size());
            more_.push_back(more);
        }
        MatCB c{};
        c.uvSet = static_cast<float>(pm.m.uvSet);
        c.alphaMode = static_cast<float>(static_cast<int>(a));
        c.textured = 1.0f;
        for (int k = 0; k < 3; ++k) c.tint[k] = layers ? pm.layerTint[k] : pm.blends && a == WorldAlpha::Opaque ? 1.0f : pm.tint[k];
        if (pm.m.scroll >= 0) {   // added to the diffuse's own UV set only (the shader's uUvSet pick)
            float r[6];
            tex_transform_rows(pm.m.motion, pl.time / static_cast<double>(pl.scrollUnitSeconds), r);
            c.uvTurn[0] = r[0], c.uvTurn[1] = r[1], c.uvTurn[2] = r[3], c.uvTurn[3] = r[4];
            c.uvOffset[0] = r[2], c.uvOffset[1] = r[5];
        }
        if (bk.slide >= 0 && pl.slid) (*pl.slid)(bk.meshIndex, bk.slide, r.material, c.uvOffset);
        if (pm.takesTint && !(pm.blends && a == WorldAlpha::Opaque)) c.textured = 2.0f;
        part.mat = room_.put(&c, sizeof c);
        part.plants = pm.plant && pl.plants.wind && bk.mesh->vbColour;
        if (part.plants) {
            PlantCB p = *pl.plants.wind;
            std::copy_n(pm.sway, 4, p.sway);
            p.kind = static_cast<float>(pm.plant);
            part.plant = room_.put(&p, sizeof p);
            ++plantsMoved_;
        }
        parts_.push_back(part);
    };
    if (pass == 1) {
        // What draws in the AO look, then the textured opaque and clip sub-ranges.
        for (size_t b = 0; b < buckets_.size(); ++b) {
            const Bucket& bk = buckets_[b];
            if (!lod_ok(bk)) continue;
            const std::vector<SubRange>* subs = subs_of(bk);
            if (!subs || subs->empty()) {   // no per-submesh ranges: the whole LOD
                const auto range = bk.mesh->lodRanges[static_cast<size_t>(bk.lod)];
                bare_.push_back({b, range.first, range.second});
                continue;
            }
            for (const SubRange& r : *subs) {
                WorldAlpha a = WorldAlpha::Opaque;
                if (r.count == 0) continue;
                if (ID3D11ShaderResourceView* srv = resolve(*bk.mesh, r, a)) {
                    if (a == WorldAlpha::Opaque || a == WorldAlpha::Clip) add_part(b, r, srv, a);
                    continue;
                }
                if (r.material < bk.mesh->materials.size() && bk.mesh->materials[r.material].blends &&
                    !bk.mesh->materials[r.material].m.textured) continue;
                bare_.push_back({b, r.first, r.count});
            }
        }
    } else if (pass == 2) {
        auto blended = [&](const Bucket& bk) {
            const std::vector<SubRange>* subs = subs_of(bk);
            if (!lod_ok(bk) || !subs) return false;
            for (const SubRange& r : *subs) {
                WorldAlpha a = WorldAlpha::Opaque;
                if (resolve(*bk.mesh, r, a) && is_pass2(a)) return true;
            }
            return false;
        };
        std::vector<size_t> which;
        std::vector<float> dist;
        for (size_t b = 0; b < buckets_.size(); ++b)
            if (blended(buckets_[b])) {
                which.push_back(b);
                dist.push_back(std::sqrt(buckets_[b].nearD2));
            }
        for (size_t k : blend_back_to_front(dist)) {
            const size_t b = which[k];
            for (const SubRange& r : *subs_of(buckets_[b])) {
                WorldAlpha a = WorldAlpha::Opaque;
                ID3D11ShaderResourceView* srv = resolve(*buckets_[b].mesh, r, a);
                if (srv && is_pass2(a)) add_part(b, r, srv, a);
            }
        }
    }
}

int InstancedBatch::draw_materials(ID3D11DeviceContext* ctx, const PropMatPipeline& pl, int pass, size_t& tris,
                                   int& untextured) {
    if (gathered_ != pass) gather(pl, pass);
    gathered_ = 0;
    if (buckets_.empty() || first_.size() != buckets_.size()) return 0;   // upload() failed or did not run
    if (pl.movedPlants) *pl.movedPlants += plantsMoved_;
    int draws = 0;
    auto issue = [&](const Bucket& bk, uint32_t first, uint32_t count) {
        ctx->DrawIndexedInstanced(count, static_cast<UINT>(bk.worlds.size()), first, 0, 0);
        ++draws;
        tris += static_cast<size_t>(count / 3) * bk.worlds.size();
    };
    size_t streams = SIZE_MAX;
    if (pass == 1) {
        // The AO look first, with kInstanced exactly as Geometry draws it.
        ctx->IASetInputLayout(pl.ao.il);
        ctx->VSSetShader(pl.ao.vs, nullptr, 0);
        ctx->PSSetShader(pl.ao.ps, nullptr, 0);
        for (const Bare& p : bare_) {
            if (p.bucket != streams) bind_streams(ctx, p.bucket, pl.cbSkin);
            streams = p.bucket;
            issue(buckets_[p.bucket], p.first, p.count);
        }
        untextured += static_cast<int>(bare_.size());
    }
    if (parts_.empty()) return draws;
    if (pass == 2) ctx->OMSetDepthStencilState(pl.ao.dssNoWrite, 0);
    ComPtr<ID3D11Device> dev;
    ctx->GetDevice(&dev);
    consts_.send(dev.Get(), ctx, {&room_});
    ctx->PSSetSamplers(0, 1, &pl.sampler);
    int shaders = -1, curBlend = -1;
    streams = SIZE_MAX;
    for (const Part& p : parts_) {
        const Bucket& bk = buckets_[p.bucket];
        if (p.bucket != streams) bind_streams(ctx, p.bucket, pl.cbSkin);
        streams = p.bucket;
        const bool layers = p.more >= 0, plant = p.plants;
        if (const int want = (layers ? 1 : 0) | (plant ? 2 : 0); want != shaders) {
            ctx->IASetInputLayout(plant ? layers ? pl.plants.ilLayers : pl.plants.il : layers ? pl.ilLayers : pl.il);
            ctx->VSSetShader(plant ? layers ? pl.plants.vsLayers : pl.plants.vs : layers ? pl.vsLayers : pl.vs, nullptr, 0);
            ctx->PSSetShader(layers ? pl.psLayers : pl.ps, nullptr, 0);
            shaders = want;
        }
        if (const int want = static_cast<int>(p.alpha); pass == 2 && want != curBlend) {
            ctx->OMSetBlendState(pl.blendOf[want], nullptr, 0xffffffff);
            curBlend = want;
        }
        consts_.bind(dev.Get(), ctx, FrameConsts::To::Both, 1, 0, p.mat, sizeof(MatCB));
        if (plant) {
            consts_.bind(dev.Get(), ctx, FrameConsts::To::Vs, kPlantCBSlot, 0, p.plant, sizeof(PlantCB));
            const UINT colourStride = 4, zero = 0;
            ctx->IASetVertexBuffers(kPlantStream, 1, bk.mesh->vbColour.GetAddressOf(), &colourStride, &zero);
        }
        if (layers) {
            ctx->PSSetShaderResources(kLayerTextureSlot, static_cast<UINT>(kMaxLayerTextures), more_[static_cast<size_t>(p.more)].data());
            ctx->PSSetConstantBuffers(kLayerCBSlot, 1, bk.mesh->materials[p.range->material].layers->cb.GetAddressOf());
            const UINT uvStride = 4 * sizeof(float), zero = 0;
            ctx->IASetVertexBuffers(kLayerUvStream, 1, bk.mesh->vbUv23.GetAddressOf(), &uvStride, &zero);
        }
        ctx->PSSetShaderResources(0, 1, &p.srv);
        issue(bk, p.range->first, p.range->count);
    }
    ID3D11ShaderResourceView* none[kMaxLayerTextures] = {};
    ctx->PSSetShaderResources(0, 1, none);
    ctx->PSSetShaderResources(kLayerTextureSlot, static_cast<UINT>(kMaxLayerTextures), none);
    if (pass == 2) {
        ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        ctx->OMSetDepthStencilState(pl.ao.dss, 0);
    }
    return draws;
}

int FoliageBatch::cull_into(const std::vector<FoliageVisible>& vis, const FoliageGrid& g,
                            const std::vector<MeshGPU>& meshes, const WorldCamera& cam) {
    const std::vector<uint32_t>& meshOf = g.mesh;
    bucketOf_.assign(meshes.size() * 4, -1);
    int n = 0;
    for (const FoliageVisible& v : vis) {
        const uint32_t i = v.instance;
        if (static_cast<size_t>(i) * 16 + 15 >= g.world.size() || i >= meshOf.size() || static_cast<size_t>(i) * 4 + 3 >= g.sphere.size()) continue;
        const uint32_t mi = meshOf[i];
        if (mi >= meshes.size() || !meshes[mi].ok) continue;
        const MeshGPU& m = meshes[mi];
        const float* sp = &g.sphere[static_cast<size_t>(i) * 4];
        const float dx = sp[0] - cam.pos[0], dy = sp[1] - cam.pos[1], dz = sp[2] - cam.pos[2];
        const float d2 = dx * dx + dy * dy + dz * dz;
        float at[2];
        const int lod = screen_lod(sp[3], d2, m, g.lod_at(i, at) ? at : nullptr);
        int& slot = bucketOf_[static_cast<size_t>(mi) * 4 + static_cast<size_t>(lod)];
        if (slot < 0) {
            slot = static_cast<int>(buckets_.size());
            Bucket nb{&m, lod, nullptr, 1.0f, {}, {}, {}, d2};
            nb.meshIndex = mi;
            buckets_.push_back(std::move(nb));
        }
        Bucket& bk = buckets_[static_cast<size_t>(slot)];
        bk.worlds.push_back(&g.world[static_cast<size_t>(i) * 16]);
        bk.fade.push_back(v.fade);
        bk.plantTint.push_back(i < g.tint.size() ? g.tint[i] : 0);
        bk.nearD2 = std::min(bk.nearD2, d2);
        ++n;
    }
    return n;
}

bool FoliageBatch::upload(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    first_.clear();
    uint32_t total = 0;
    for (const Bucket& b : buckets_) total += static_cast<uint32_t>(b.worlds.size());
    if (total == 0 || !ensure_capacity(dev, total)) return false;
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(ctx->Map(instVB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return false;
    auto* dst = static_cast<FoliageInstGPU*>(ms.pData);
    first_.assign(buckets_.size(), 0);
    uint32_t off = 0;
    for (size_t b = 0; b < buckets_.size(); ++b) {
        first_[b] = off;
        const Bucket& bk = buckets_[b];
        for (size_t k = 0; k < bk.worlds.size(); ++k) {
            const float* m = bk.worlds[k];   // columns of the row-vector W, as InstancedBatch::upload
            FoliageInstGPU& o = dst[off++];
            float* cols[3] = {o.r0, o.r1, o.r2};
            for (int c = 0; c < 3; ++c)
                for (int r = 0; r < 4; ++r) cols[c][r] = m[r * 4 + c];
            o.fade = k < bk.fade.size() ? bk.fade[k] : 1.0f;
            const uint32_t tint = k < bk.plantTint.size() ? bk.plantTint[k] : 0;
            if (tint & castlemist::world::kZoneTintAll) o.fade += 2.0f;
            const std::array<float, 3> rgb = castlemist::world::zone_tint_linear(tint);
            std::copy(rgb.begin(), rgb.end(), o.tint);
        }
    }
    ctx->Unmap(instVB_.Get(), 0);
    return true;
}

int FoliageBatch::draw(ID3D11Device* dev, ID3D11DeviceContext* ctx, const InstPipeline& pl, size_t& tris) {
    if (!upload(dev, ctx)) return 0;
    return draw_uploaded(ctx, pl, tris);
}

} // namespace castlemist::render
