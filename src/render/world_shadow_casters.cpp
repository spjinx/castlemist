/// @file
/// @brief The depth pictures of what casts a shadow (world_shadow_casters.h).

#include "world_shadow_casters.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

#include "detail/mesh_bake.h"
#include "world_plants.h"

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

constexpr int kLods = 8;             ///< LODs a slot is counted with
constexpr UINT kCopyStream = 1, kSkinStream = 2;

/// One copy in the buffer.
struct Copy {
    float r0[4], r1[4], r2[4];       ///< the columns of its world matrix
    uint32_t bones, count, pad[2];   ///< its pose: the first row in tBones and how many bones
};
static_assert(sizeof(Copy) == 64);

constexpr const char* kCaster = R"(
cbuffer LightView : register(b0) { row_major float4x4 uLightViewProj; };
StructuredBuffer<float4> tBones : register(t0);   // three rows a bone
struct VIn {
    float3 pos : POSITION;
#ifdef PLANT
    float4 nrm : NORMAL;
    float4 plant : COLOR0;
#endif
#ifdef POSED
    uint4 bone : BLENDINDICES;
    float4 share : BLENDWEIGHT;
#endif
#ifdef HOLES
    float2 uv : TEXCOORD0;
#endif
    float4 r0 : COPY0;
    float4 r1 : COPY1;
    float4 r2 : COPY2;
    uint4 pose : COPY3;
};
struct VOut {
    float4 pos : SV_Position;
#ifdef HOLES
    float2 uv : TEXCOORD0;
#endif
};
VOut VSCast(VIn i) {
    float3 m = i.pos;
#ifdef PLANT
    m = plant_move(m, PLANT_NORMAL, i.plant, i.r0, i.r1, i.r2);
#endif
#ifdef POSED
    if (i.pose.y > 0) {
        float4 share = dot(i.share, 1.0) > 0.01 ? i.share : float4(1, 0, 0, 0);
        float4 p = float4(m, 1);
        float3 posed = 0;
        [unroll] for (int k = 0; k < 4; ++k) {
            uint at = i.pose.x + min(i.bone[k], i.pose.y - 1) * 3;
            posed += share[k] * float3(dot(p, tBones[at]), dot(p, tBones[at + 1]), dot(p, tBones[at + 2]));
        }
        m = posed;
    }
#endif
    float4 p4 = float4(m, 1);
    VOut o;
    o.pos = mul(float4(dot(p4, i.r0), dot(p4, i.r1), dot(p4, i.r2), 1), uLightViewProj);
#ifdef HOLES
    o.uv = i.uv;
#endif
    return o;
}
)";
constexpr const char* kHoles = R"(
Texture2D tHoles : register(t0);
SamplerState sWrap : register(s0);
void PSHoles(float4 pos : SV_Position, float2 uv : TEXCOORD0) { clip(tHoles.Sample(sWrap, uv).a - 0.25); }
)";

void put_copy(Copy& c, const Mat4& w, uint32_t bones, uint32_t count) {
    for (int k = 0; k < 4; ++k) c.r0[k] = w.m[k * 4], c.r1[k] = w.m[k * 4 + 1], c.r2[k] = w.m[k * 4 + 2];
    c.bones = bones;
    c.count = count;
    c.pad[0] = c.pad[1] = 0;
}

} // namespace

// ---- the list ----------------------------------------------------------------

void ShadowCasterList::clear() {
    for (const Group& g : groups_) groupOf_[static_cast<size_t>(g.first.of)][g.key] = -1;
    groups_.clear();
    items_.clear();
    ground_.clear();
}

void ShadowCasterList::add(const ShadowCaster& c) {
    if (!c.world || (!c.game && !c.mesh)) return;
    const bool posed = c.pose && c.pose->size() >= 16;
    const size_t key = (static_cast<size_t>(c.slot) * kLods + static_cast<size_t>(std::clamp(c.lod, 0, kLods - 1))) * 2 + (posed ? 1 : 0);
    std::vector<int32_t>& of = groupOf_[static_cast<size_t>(c.of)];
    if (key >= of.size()) of.resize(std::max(key + 1, of.size() * 2), -1);
    int32_t& g = of[key];
    if (g < 0) {
        g = static_cast<int32_t>(groups_.size());
        groups_.push_back({c, key, 0});
        if (!posed) groups_.back().first.pose = nullptr;
    }
    ++groups_[static_cast<size_t>(g)].copies;
    items_.push_back({static_cast<uint32_t>(g), c.world, posed ? c.pose : nullptr});
}

// ---- the pass ----------------------------------------------------------------

std::string ShadowCasterPass::source(int move, bool game, bool holes) {
    std::string s;
    if (move == kPlant) s += std::string("#define PLANT 1\n#define PLANT_NORMAL ") + (game ? "i.nrm.xyz" : "(i.nrm.xyz * 2.0 - 1.0)") + "\n" + kPlantHlsl;
    if (move == kPosed) s += "#define POSED 1\n";
    if (holes) s += "#define HOLES 1\n";
    return s + kCaster;
}

std::vector<ShaderText> ShadowCasterPass::shader_texts() {
    std::vector<ShaderText> out{{kHoles, "PSHoles", "ps_5_0"}};
    for (int move = 0; move < kMoves; ++move)
        for (const bool game : {false, true})
            for (const bool holes : {false, true}) out.push_back({source(move, game, holes), "VSCast", "vs_5_0"});
    return out;
}

bool ShadowCasterPass::create(ID3D11Device* dev) {
    if (made_ == dev) return ok_;
    reset();
    made_ = dev;
    ComPtr<ID3DBlob> b;
    if (FAILED(compile_shader(kHoles, "PSHoles", "ps_5_0", &b)) ||
        FAILED(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &ps_)))
        return false;
    for (int move = 0; move < kMoves; ++move)
        for (const bool game : {false, true})
            for (const bool holes : {false, true}) {
                const int at = pipe(move, game, holes);
                std::vector<D3D11_INPUT_ELEMENT_DESC> el{{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}};
                const auto add = [&](const char* name, DXGI_FORMAT f, UINT slot, size_t offset) {
                    el.push_back({name, 0, f, slot, static_cast<UINT>(offset), D3D11_INPUT_PER_VERTEX_DATA, 0});
                };
                if (move == kPlant) {
                    add("NORMAL", game ? DXGI_FORMAT_R32G32B32_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12);
                    add("COLOR", DXGI_FORMAT_B8G8R8A8_UNORM, game ? 0 : kPlantStream, game ? offsetof(GVertex, col) : 0);
                }
                if (move == kPosed && game) {
                    add("BLENDINDICES", DXGI_FORMAT_R32G32B32A32_UINT, 0, offsetof(GVertex, bidx));
                    add("BLENDWEIGHT", DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(GVertex, bwt));
                } else if (move == kPosed) {
                    add("BLENDINDICES", kSkinBoneFormat, kSkinStream, offsetof(SkinVtx, bone));
                    add("BLENDWEIGHT", DXGI_FORMAT_R8G8B8A8_UNORM, kSkinStream, offsetof(SkinVtx, weight));
                }
                if (holes) add("TEXCOORD", DXGI_FORMAT_R32G32_FLOAT, 0, game ? offsetof(GVertex, u) : offsetof(MatVtx, u0));
                for (UINT k = 0; k < 4; ++k)
                    el.push_back({"COPY", k, k < 3 ? DXGI_FORMAT_R32G32B32A32_FLOAT : DXGI_FORMAT_R32G32B32A32_UINT, kCopyStream, k * 16,
                                  D3D11_INPUT_PER_INSTANCE_DATA, 1});
                b.Reset();
                if (FAILED(compile_shader(source(move, game, holes), "VSCast", "vs_5_0", &b)) ||
                    FAILED(dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &vs_[at])) ||
                    FAILED(dev->CreateInputLayout(el.data(), static_cast<UINT>(el.size()), b->GetBufferPointer(), b->GetBufferSize(), &il_[at])))
                    return false;
            }
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.SlopeScaledDepthBias = 1.5f;     // the game's
    rd.DepthClipEnable = FALSE;         // what stands before the light's box still casts
    D3D11_RASTERIZER_DESC rc = rd;
    rc.DepthClipEnable = TRUE;
    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = sizeof(Mat4);
    if (FAILED(dev->CreateRasterizerState(&rd, &raster_)) || FAILED(dev->CreateRasterizerState(&rc, &clips_)) ||
        FAILED(dev->CreateDepthStencilState(&dd, &depth_)) ||
        FAILED(dev->CreateSamplerState(&sd, &wrap_)) || FAILED(dev->CreateBuffer(&bd, nullptr, &viewCb_)))
        return false;
    bd.ByteWidth = sizeof(PlantCB);
    return ok_ = SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &plantCb_));
}

bool ShadowCasterPass::room(ID3D11Device* dev, ComPtr<ID3D11Buffer>& b, UINT& has, UINT bytes, bool bones) {
    if (b && has >= bytes) return true;
    UINT size = 1u << 18;
    while (size < bytes) size *= 2;
    b.Reset();
    has = 0;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.ByteWidth = size;
    bd.BindFlags = bones ? D3D11_BIND_SHADER_RESOURCE : D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (bones) bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, bd.StructureByteStride = 16;
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &b))) return false;
    if (bones) {
        bonesSrv_.Reset();
        if (FAILED(dev->CreateShaderResourceView(b.Get(), nullptr, &bonesSrv_))) {
            b.Reset();
            return false;
        }
    }
    has = size;
    return true;
}

void ShadowCasterPass::parts_of(const Frame& f, const ShadowCasterList::Group& g, uint32_t from, std::vector<Part>& out) const {
    const bool posed = g.first.pose != nullptr;
    const bool blows = f.wind && f.wind->blows();
    const size_t begin = out.size();
    const auto put = [&](int move, bool game, uint32_t first, uint32_t count, ID3D11ShaderResourceView* holes, uint8_t plant, const float* sway) {
        const int p = pipe(move, game, holes != nullptr);
        if (move != kPlant && !holes)   // a range that goes on where another of the model ends: one call
            for (size_t i = begin; i < out.size(); ++i)
                if (out[i].pipe == p && out[i].first + out[i].count == first) {
                    out[i].count += count;
                    return;
                }
        out.push_back({p, &g, first, count, from, holes, sway, static_cast<float>(plant)});
    };
    if (const GameModelWorld* gm = g.first.game) {
        if (gm->lodSubs.empty()) return;
        for (const GameModelWorld::Sub& s : gm->lodSubs[std::min<size_t>(static_cast<size_t>(std::max(g.first.lod, 0)), gm->lodSubs.size() - 1)]) {
            if (s.mat >= gm->mats.size() || gm->mats[s.mat].blend) continue;
            const GameMatWorld& m = gm->mats[s.mat];
            ID3D11ShaderResourceView* holes = m.cutout && m.texFile[0] ? f.textures->srv(m.texFile[0], false) : nullptr;
            const bool follows = posed && (s.kind == GameSkinKind::Rigid || (s.kind == GameSkinKind::Smooth && m.vsSkin));
            const bool plant = !follows && blows && m.plant;
            put(follows ? kPosed : plant ? kPlant : kStill, true, s.first, s.count, holes, m.plant,
                m.swayOff >= 0 ? reinterpret_cast<const float*>(m.vsBase.data() + m.swayOff) : nullptr);
        }
        return;
    }
    const MeshGPU& mesh = *g.first.mesh;
    if (!mesh.ok || mesh.lodRanges.empty()) return;
    const size_t lod = std::min<size_t>(static_cast<size_t>(std::max(g.first.lod, 0)), mesh.lodRanges.size() - 1);
    const bool follows = posed && mesh.vbSkin;
    if (lod >= mesh.subRanges.size() || mesh.subRanges[lod].empty()) {
        if (mesh.lodRanges[lod].second) put(follows ? kPosed : kStill, false, mesh.lodRanges[lod].first, mesh.lodRanges[lod].second, nullptr, 0, nullptr);
        return;
    }
    for (const SubRange& r : mesh.subRanges[lod]) {
        if (!r.count || (g.first.hidden && std::binary_search(g.first.hidden->begin(), g.first.hidden->end(), r.mesh))) continue;
        const PropMatGPU* pm = r.material < mesh.materials.size() ? &mesh.materials[r.material] : nullptr;
        ID3D11ShaderResourceView* holes = nullptr;
        if (pm && pm->m.textured) {
            const uint32_t file = prop_diffuse(*pm, *f.textures);
            ID3D11ShaderResourceView* srv = f.textures->srv(file, false);
            const WorldAlpha a = srv ? pm->alphaBy[prop_alpha_index(f.textures->info(file))] : WorldAlpha::Opaque;
            if (a != WorldAlpha::Opaque && a != WorldAlpha::Clip) continue;
            if (a == WorldAlpha::Clip && pm->m.uvSet == 0) holes = srv;
        } else if (pm && pm->blends) {
            continue;
        }
        const bool plant = !follows && blows && pm && pm->plant && mesh.vbColour;
        put(follows ? kPosed : plant ? kPlant : kStill, false, r.first, r.count, holes, pm ? pm->plant : uint8_t{0}, pm ? pm->sway : nullptr);
    }
}

bool ShadowCasterPass::has_plants(const ShadowCasterList& l) {
    return std::any_of(l.groups_.begin(), l.groups_.end(), [](const ShadowCasterList::Group& g) {
        if (const GameModelWorld* gm = g.first.game)
            return std::any_of(gm->mats.begin(), gm->mats.end(), [](const GameMatWorld& m) { return m.plant != 0; });
        const std::vector<PropMatGPU>& mats = g.first.mesh->materials;
        return g.first.mesh->vbColour && std::any_of(mats.begin(), mats.end(), [](const PropMatGPU& m) { return m.plant != 0; });
    });
}

int ShadowCasterPass::draw(const Frame& f, const View* views, size_t count) {
    if (!count || !create(f.dev)) return 0;
    ID3D11DeviceContext* const ctx = f.ctx;
    size_t copies = 1;   // the first: a piece of ground, where it lies
    for (size_t v = 0; v < count; ++v) copies += views[v].list->items_.size();
    // The poses, each once however many stand in it.
    poseAt_.clear();
    bonesNow_.clear();
    for (size_t v = 0; v < count; ++v)
        for (const ShadowCasterList::Item& i : views[v].list->items_) {
            if (!i.pose) continue;
            const auto [at, fresh] = poseAt_.try_emplace(i.pose);
            if (!fresh) continue;
            const size_t bones = i.pose->size() / 16;
            at->second = {static_cast<uint32_t>(bonesNow_.size() / 4), static_cast<uint32_t>(bones)};
            for (size_t b = 0; b < bones; ++b)
                for (size_t col = 0; col < 3; ++col)
                    for (size_t row = 0; row < 4; ++row) bonesNow_.push_back((*i.pose)[b * 16 + row * 4 + col]);
        }
    if (!room(f.dev, copies_, copiesBytes_, static_cast<UINT>(copies * sizeof(Copy)), false)) return 0;
    D3D11_MAPPED_SUBRESOURCE ms;
    if (!bonesNow_.empty()) {
        if (!room(f.dev, bones_, bonesBytes_, static_cast<UINT>(bonesNow_.size() * sizeof(float)), true) ||
            FAILED(ctx->Map(bones_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms)))
            return 0;
        std::memcpy(ms.pData, bonesNow_.data(), bonesNow_.size() * sizeof(float));
        ctx->Unmap(bones_.Get(), 0);
    }
    if (FAILED(ctx->Map(copies_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return 0;
    Copy* const to = static_cast<Copy*>(ms.pData);
    put_copy(to[0], identity(), 0, 0);
    size_t at = 1;
    for (size_t v = 0; v < count; ++v) {
        const ShadowCasterList& l = *views[v].list;
        next_.clear();
        size_t from = at;
        for (const ShadowCasterList::Group& g : l.groups_) {
            next_.push_back(static_cast<uint32_t>(from));
            from += g.copies;
        }
        for (const ShadowCasterList::Item& i : l.items_) {
            const auto pose = i.pose ? poseAt_.find(i.pose)->second : std::pair<uint32_t, uint32_t>{0, 0};
            put_copy(to[next_[i.group]++], *i.world, pose.first, pose.second);
        }
        at = from;
    }
    ctx->Unmap(copies_.Get(), 0);

    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ctx->OMSetDepthStencilState(depth_.Get(), 0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetConstantBuffers(0, 1, viewCb_.GetAddressOf());
    ctx->VSSetConstantBuffers(kPlantCBSlot, 1, plantCb_.GetAddressOf());
    ctx->PSSetSamplers(0, 1, wrap_.GetAddressOf());
    if (bonesSrv_) ctx->VSSetShaderResources(0, 1, bonesSrv_.GetAddressOf());
    const UINT offset = 0, copyStride = sizeof(Copy);
    ctx->IASetVertexBuffers(kCopyStream, 1, copies_.GetAddressOf(), &copyStride, &offset);

    int draws = 0;
    size_t first = 1;
    for (size_t v = 0; v < count; ++v) {
        const View& view = views[v];
        const ShadowCasterList& l = *view.list;
        const D3D11_VIEWPORT vp{0, 0, static_cast<float>(view.size), static_cast<float>(view.size), 0, 1};
        ctx->RSSetViewports(1, &vp);
        ctx->RSSetState(view.clip ? clips_.Get() : raster_.Get());
        ctx->ClearDepthStencilView(view.dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
        ctx->OMSetRenderTargets(0, nullptr, view.dsv);
        if (FAILED(ctx->Map(viewCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) continue;
        std::memcpy(ms.pData, &view.viewProj, sizeof view.viewProj);
        ctx->Unmap(viewCb_.Get(), 0);
        parts_.clear();
        for (const ShadowCasterList::Group& g : l.groups_) {
            parts_of(f, g, static_cast<uint32_t>(first), parts_);
            first += g.copies;
        }
        std::stable_sort(parts_.begin(), parts_.end(), [](const Part& a, const Part& b) { return a.pipe < b.pipe; });
        int bound = -1;
        const auto use = [&](int p) {
            if (p == bound) return;
            const bool holes = p & 1;
            if (bound < 0 || holes != ((bound & 1) != 0)) ctx->PSSetShader(holes ? ps_.Get() : nullptr, nullptr, 0);
            ctx->IASetInputLayout(il_[p].Get());
            ctx->VSSetShader(vs_[p].Get(), nullptr, 0);
            bound = p;
        };
        if (!l.ground_.empty()) use(pipe(kStill, true, false));   // only the place is read, at 0 in every kind of vertex
        for (const ShadowGround& g : l.ground_) {
            ctx->IASetVertexBuffers(0, 1, &g.vb, &g.stride, &offset);
            ctx->IASetIndexBuffer(g.ib, DXGI_FORMAT_R32_UINT, 0);
            ctx->DrawIndexedInstanced(g.count, 1, 0, 0, 0);
            ++draws;
        }
        const ShadowCasterList::Group* shape = nullptr;
        ID3D11ShaderResourceView* seen = nullptr;
        for (const Part& p : parts_) {
            use(p.pipe);
            if (shape != p.group) {
                shape = p.group;
                const GameModelWorld* gm = shape->first.game;
                const MeshGPU* m = shape->first.mesh;
                ID3D11Buffer* vb = gm ? gm->vb.Get() : m->vb.Get();
                const UINT stride = gm ? gm->stride : m->stride;
                ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
                ctx->IASetIndexBuffer(gm ? gm->ib.Get() : m->ib.Get(), DXGI_FORMAT_R32_UINT, 0);
                if (!gm) {
                    const UINT skin = sizeof(SkinVtx), colour = 4;
                    if (m->vbSkin) ctx->IASetVertexBuffers(kSkinStream, 1, m->vbSkin.GetAddressOf(), &skin, &offset);
                    if (m->vbColour) ctx->IASetVertexBuffers(kPlantStream, 1, m->vbColour.GetAddressOf(), &colour, &offset);
                }
            }
            if (p.holes && p.holes != seen) ctx->PSSetShaderResources(0, 1, &(seen = p.holes));
            if (p.pipe / 4 == kPlant) {
                PlantCB c = *f.wind;
                c.kind = p.kind;
                if (p.sway) std::memcpy(c.sway, p.sway, sizeof c.sway);
                if (FAILED(ctx->Map(plantCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) continue;
                std::memcpy(ms.pData, &c, sizeof c);
                ctx->Unmap(plantCb_.Get(), 0);
            }
            ctx->DrawIndexedInstanced(p.count, shape->copies, p.first, 0, p.from);
            ++draws;
        }
    }
    ID3D11ShaderResourceView* none = nullptr;
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ctx->PSSetShaderResources(0, 1, &none);
    ctx->VSSetShaderResources(0, 1, &none);
    ID3D11Buffer* noVb[4] = {};
    const UINT zero[4] = {};
    ctx->IASetVertexBuffers(1, 4, noVb, zero, zero);
    return draws;
}

} // namespace castlemist::render
