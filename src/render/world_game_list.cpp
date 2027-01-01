/// @file
/// @brief GameList and the pass's draws from it: many placements, their constants filled in one go, then drawn.
///
/// What a prop costs here is processor time, not the card's: each buffer that is filled again and each
/// state that is set goes through the driver. So the lists are made first, on several threads (they
/// touch no Direct3D); then all constants go into one buffer with one Map, a draw only names its place
/// in it, and what the draw before had already set is not set again. The draws, and their order, are
/// those of one placement after the other.

#include "world_game.h"

#include "detail/mul4.h"
#include "detail/state.h"   // CB
#include "dxbc_patch.h"
#include "world_plants.h"
#include "world_view_shaders.h"   // kNormalInstances

#include <algorithm>
#include <cstring>

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

constexpr size_t kMostBound = FrameConsts::kMostBound;

/// What the context has, so that nothing is set twice.
struct Bound {
    ID3D11DeviceContext* ctx;
    const void *vb = nullptr, *ib = nullptr, *il = nullptr, *vs = nullptr;
    void mesh(const GameModelWorld& gm) {
        if (vb != gm.vb.Get()) {
            const UINT stride = gm.stride, offset = 0;
            ctx->IASetVertexBuffers(0, 1, gm.vb.GetAddressOf(), &stride, &offset);
            vb = gm.vb.Get();
        }
        if (ib != gm.ib.Get()) {
            ctx->IASetIndexBuffer(gm.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
            ib = gm.ib.Get();
        }
    }
    void shader(ID3D11InputLayout* l, ID3D11VertexShader* s) {
        if (il != l) ctx->IASetInputLayout(l);
        if (vs != s) ctx->VSSetShader(s, nullptr, 0);
        il = l;
        vs = s;
    }
};

}  // namespace

void GameList::begin(const WorldGamePass& pass, const GameFrame& f) {
    pass_ = &pass;
    frame_ = &f;
    room_.clear();
    items_.clear();
    normals_.clear();
    camera_ = kNowhere;
    plantsMoved_ = 0;
    vsAt_.fill({});
    psAt_.fill({});
    plantAt_.fill({});
    ownNormals_ = false;
    set_clip(WorldGamePass::kNoClip, 0);
}

bool GameList::find(PlacedSet& set, const GameMatWorld& g, Placed*& p) const {
    p = &set[(reinterpret_cast<uintptr_t>(&g) / sizeof g) % set.size()];
    if (p->g == &g && p->clip == clip_ && p->at == clipSeconds_) return true;
    *p = {&g, clip_, clipSeconds_, 0};
    return false;
}

const std::vector<GameMatWorld::ClipAt>* GameList::clip_at(const GameMatWorld& g) {
    if (clip_ == WorldGamePass::kNoClip || !g.clipLook) return nullptr;
    castlemist::extract::eval_clip_material(g.clipLook->plan, g.clipLook->uvs, g.clipLook->consts, clip_, clipSeconds_, clipFrame_);
    return g.clipLook->at;
}

/// Over constants that have their base and their scrolling already.
void GameList::put_clip(uint8_t* p, size_t size, const std::vector<GameMatWorld::ClipAt>* at) const {
    if (!at) return;
    for (const GameMatWorld::ClipAt& a : *at) {
        if (a.off < 0 || static_cast<size_t>(a.off) + 16 > size) continue;
        if (a.uvSet >= 0) {
            if (!(clipFrame_.uvDriven >> a.uvSet & 1)) continue;
            float moved;
            std::memcpy(&moved, p + a.off + 8, sizeof moved);
            moved += clipFrame_.uvOffset[a.uvSet][a.axis];
            std::memcpy(p + a.off + 8, &moved, sizeof moved);
            continue;
        }
        for (const auto& k : clipFrame_.consts)
            if (k.token == a.token) std::memcpy(p + a.off, k.value, sizeof k.value);
    }
}

void GameList::set_instance(const Mat4& world) {
    put_turned(inst_[0], world);
    put_turned(inst_[1], mul4(world, frame_->viewProj));
    put_turned(inst_[2], mul4(world, frame_->view));
}

uint32_t GameList::put_vs(const GameMatWorld& g, uint32_t tint) {
    const auto* clip = clip_at(g);
    uint32_t at;
    uint8_t* p = room_.room(g.vsBase.size(), at);
    WorldGamePass::fill_cb(p, *frame_, inst_, g.vsBase, g.vsDyn, g.vsScroll, g.colourOff, tint);
    put_clip(p, g.vsBase.size(), clip ? clip + GameMatWorld::ConstAt::Vs : nullptr);
    return at;
}

uint32_t GameList::put_ps(const GameMatWorld& g) {
    const auto* clip = clip_at(g);
    uint32_t at;
    uint8_t* p = room_.room(g.psBase.size(), at);
    WorldGamePass::fill_cb(p, *frame_, inst_, g.psBase, g.psDyn, g.psScroll, -1, 0);
    put_clip(p, g.psBase.size(), clip ? clip + GameMatWorld::ConstAt::Ps : nullptr);
    return at;
}

uint32_t GameList::shared_vs(const GameMatWorld& g) {
    Placed* p;
    if (!find(vsAt_, g, p)) p->place = put_vs(g, 0);
    return p->place;
}

uint32_t GameList::shared_ps(const GameMatWorld& g) {
    if (g.psOwn || pass_->plain_) return put_ps(g);
    Placed* p;
    if (!find(psAt_, g, p)) p->place = put_ps(g);
    return p->place;
}

uint32_t GameList::put_plant(const GameMatWorld& g) {
    Placed* found;
    if (find(plantAt_, g, found)) return found->place;
    PlantCB p;
    std::copy_n(frame_->v[static_cast<int>(GameDyn::Wind)], 4, p.wind);
    std::copy_n(frame_->v[static_cast<int>(GameDyn::WindGust)], 4, p.gust);
    p.seconds = frame_->v[static_cast<int>(GameDyn::Time)][0];
    p.kind = static_cast<float>(g.plant);
    if (g.swayOff >= 0) std::memcpy(p.sway, g.vsBase.data() + g.swayOff, sizeof p.sway);
    return found->place = room_.put(&p, sizeof p);
}

uint32_t GameList::put_copies(const std::vector<const Mat4*>& worlds, const std::vector<uint32_t>* tints, uint32_t vec4s,
                                   const float colour[4]) {
    const size_t one = vec4s * size_t{16}, perDraw = dxbc_patch::instances_per_draw(vec4s);
    const size_t last = (worlds.size() - 1) / perDraw;
    uint32_t at;
    uint8_t* p = room_.room(last * kMostBound + (worlds.size() - last * perDraw) * one, at);
    for (size_t i = 0; i < worlds.size(); ++i) {
        GameCopyValues v;
        put_turned(v.world, *worlds[i]);
        put_turned(v.worldView, mul4(*worlds[i], frame_->view));
        if (vec4s > kShortCopyVec4s) {
            put_turned(v.wvp, mul4(*worlds[i], frame_->viewProj));
            std::memcpy(v.colour, colour, sizeof v.colour);
            if (const uint32_t t = tints && i < tints->size() ? (*tints)[i] : 0; t)
                for (int k = 0; k < 3; ++k) v.colour[k] = static_cast<float>(t >> (8 * k) & 255) / 255.0f;
        }
        std::memcpy(p + i / perDraw * kMostBound + i % perDraw * one, &v, one);
    }
    return at;
}

const GameMatWorld* GameList::look_of(const GameModelWorld& gm, const GameModelWorld::Sub& s, bool blended, bool posed) const {
    if ((gm.mats[s.mat].blend != nullptr) != blended) return nullptr;
    if (!ownNormals_) return &gm.mats[s.mat];
    return WorldGamePass::has_normals(gm, s, posed) ? &gm.normals[s.mat] : nullptr;
}

void GameList::put_single(const GameModelWorld& gm, const GameMatWorld& g, const GameModelWorld::Sub& s, const Mat4& world, uint32_t tint, bool blended) {
    set_instance(world);
    const uint32_t vs = put_vs(g, tint), ps = shared_ps(g);
    items_.push_back({&gm, &g, s.first, s.count, 0, false, blended, no_depth(g, blended), vs, static_cast<uint32_t>(g.vsBase.size()), ps});
}

void GameList::group(uint32_t m, const std::vector<const Mat4*>& placed, int lod, const std::vector<uint32_t>* tints,
                               const std::vector<const std::vector<float>*>* poses) {
    const std::vector<GameModelWorld::Sub>* subs = pass_->subs_at(m, lod);
    if (!subs || placed.empty()) return;
    const GameModelWorld& gm = pass_->models_[m];
    uint32_t shortAt = kNowhere, longAt = kNowhere;   // these copies' values, for the next submesh too
    float longColour[4] = {};
    bool longTinted = false;
    std::vector<Mat4> onBone;
    std::vector<const Mat4*> bonePtrs;
    for (const GameModelWorld::Sub& s : *subs) {
        const GameMatWorld* const look = look_of(gm, s, false, false);
        if (!look) continue;
        const GameMatWorld& g = *look;
        // A posed placement's rigid submesh sits on its bone, so each submesh has matrices of its own.
        const bool rides = poses && s.kind == GameSkinKind::Rigid;
        if (rides) {
            onBone.clear();
            bonePtrs.clear();
            for (size_t i = 0; i < placed.size(); ++i)
                onBone.push_back((*poses)[i] ? game_rigid_world(*(*poses)[i], s.bone, *placed[i]) : *placed[i]);
            for (const Mat4& w : onBone) bonePtrs.push_back(&w);
        }
        const std::vector<const Mat4*>& worlds = rides ? bonePtrs : placed;
        if (!g.vsMany || worlds.size() < 2 || pass_->plain_) {
            for (size_t i = 0; i < worlds.size(); ++i) put_single(gm, g, s, *worlds[i], tints && i < tints->size() ? (*tints)[i] : 0, false);
            continue;
        }
        const uint32_t vec4s = g.allCopyValues ? kCopyVec4s : kShortCopyVec4s;
        float colour[4] = {};
        bool tinted = true;
        if (g.allCopyValues && g.colourOff >= 0 && static_cast<size_t>(g.colourOff) + sizeof colour <= g.vsBase.size()) {
            std::memcpy(colour, g.vsBase.data() + g.colourOff, sizeof colour);
            if (const auto* clip = clip_at(g))
                for (const GameMatWorld::ClipAt& a : clip[GameMatWorld::ConstAt::Vs])
                    for (const auto& k : clipFrame_.consts)
                        if (a.uvSet < 0 && a.off == g.colourOff && k.token == a.token) {
                            std::memcpy(colour, k.value, sizeof colour);
                            tinted = false;   // the clip's colour goes over the plant's
                        }
        }
        uint32_t own = kNowhere;
        if (rides) {
            own = put_copies(worlds, tinted ? tints : nullptr, vec4s, colour);
        } else if (!g.allCopyValues) {
            if (shortAt == kNowhere) shortAt = put_copies(worlds, nullptr, vec4s, colour);
            own = shortAt;
        } else {
            if (longAt == kNowhere || longTinted != tinted || std::memcmp(longColour, colour, sizeof colour) != 0) {
                longAt = put_copies(worlds, tinted ? tints : nullptr, vec4s, colour);
                longTinted = tinted;
                std::memcpy(longColour, colour, sizeof colour);
            }
            own = longAt;
        }
        const uint32_t vs = shared_vs(g), ps = shared_ps(g);
        const size_t perDraw = dxbc_patch::instances_per_draw(vec4s);
        for (size_t i = 0; i < worlds.size(); i += perDraw) {
            const uint32_t n = static_cast<uint32_t>(std::min(worlds.size() - i, perDraw));
            items_.push_back({&gm, &g, s.first, s.count, n, false, false, no_depth(g, false), vs, static_cast<uint32_t>(g.vsBase.size()), ps,
                              own + static_cast<uint32_t>(i / perDraw * kMostBound), n * vec4s * 16});
        }
    }
}

void GameList::one(uint32_t m, const Mat4& world, bool blendedPass, int lod, uint32_t tint) {
    const std::vector<GameModelWorld::Sub>* subs = pass_->subs_at(m, lod);
    if (!subs) return;
    const GameModelWorld& gm = pass_->models_[m];
    for (const GameModelWorld::Sub& s : *subs)
        if (const GameMatWorld* g = look_of(gm, s, blendedPass, false)) put_single(gm, *g, s, world, tint, blendedPass);
}

void GameList::posed(uint32_t m, const Mat4& world, const std::vector<float>& pose, bool blendedPass, int lod) {
    const std::vector<GameModelWorld::Sub>* subs = pass_->subs_at(m, lod);
    if (!subs) return;
    const GameModelWorld& gm = pass_->models_[m];
    bool palReady = false;
    for (const GameModelWorld::Sub& s : *subs) {
        const GameMatWorld* const look = look_of(gm, s, blendedPass, true);
        if (!look) continue;
        const GameMatWorld& g = *look;
        if (s.kind != GameSkinKind::Smooth || !g.vsSkin) {
            put_single(gm, g, s, s.kind == GameSkinKind::Rigid ? game_rigid_world(pose, s.bone, world) : world, 0, blendedPass);
            continue;
        }
        if (!palReady) palReady = game_bone_palette(pose, world, gm.bonesMax, pal_);
        if (!palReady) continue;
        set_instance(world);
        const auto* clip = clip_at(g);
        // The bones are the last and by far the largest part: only as many as the pose has. can_animate()
        // keeps out a mesh that asks for more.
        const size_t size = g.vsSkinBase.size(), palette = std::min(pal_.size() * sizeof(float), static_cast<size_t>(g.bonesMax) * 64);
        const bool bones = g.bonesOff >= 0 && static_cast<size_t>(g.bonesOff) + palette <= size;
        const bool last = bones && !pass_->plain_ && static_cast<size_t>(g.bonesOff) + static_cast<size_t>(g.bonesMax) * 64 >= size;
        const size_t used = last ? static_cast<size_t>(g.bonesOff) + palette : size;
        uint32_t vs;
        uint8_t* p = room_.room(size, vs);
        WorldGamePass::fill_cb(p, *frame_, inst_, g.vsSkinBase, g.vsSkinDyn, g.vsSkinScroll, -1, 0);
        put_clip(p, size, clip ? clip + GameMatWorld::ConstAt::VsSkin : nullptr);
        if (bones) std::memcpy(p + g.bonesOff, pal_.data(), palette);
        room_.shorten(vs, used);
        const uint32_t ps = shared_ps(g);
        items_.push_back({&gm, &g, s.first, s.count, 0, true, blendedPass, no_depth(g, blendedPass), vs, static_cast<uint32_t>(used), ps});
    }
}

ID3D11ShaderResourceView* const* WorldGamePass::views_of(const GameMatWorld& g, const TextureCache& tex) const {
    if (g.viewsAt != tex.changed()) {
        for (int k = 0; k < 16; ++k) g.views[k] = g.texFile[k] ? tex.srv(g.texFile[k], false) : nullptr;
        g.viewsAt = tex.changed();
    }
    return g.views;
}

void WorldGamePass::textures_of(const GameMatWorld& g, const TextureCache& tex, ID3D11ShaderResourceView* out[16]) const {
    ID3D11ShaderResourceView* const* views = views_of(g, tex);
    for (int k = 0; k < 16; ++k) {
        out[k] = nullptr;
        if (g.texFile[k]) {
            out[k] = views[k] ? views[k] : grey_.Get();   // a failed decode: grey, as the extraction does
            continue;
        }
        switch (g.global[k]) {
        case 1: out[k] = lent_ ? lent_ : lightValid_ ? lightSrv_.Get() : grey_.Get(); break;
        case 2: out[k] = frame_.mirror ? frame_.mirror : envCube_.Get(); break;
        case 3: out[k] = frame_.shadowMap ? frame_.shadowMap : white_.Get(); break;
        case 4: out[k] = farDepth_.Get(); break;
        case 5: out[k] = engine_[0] ? engine_[0] : farDepth_.Get(); break;
        case 6: out[k] = engine_[1] ? engine_[1] : grey_.Get(); break;
        case 7: out[k] = engine_[2] ? engine_[2] : grey_.Get(); break;
        case GameMatWorld::kNoEmblem: out[k] = clear_.Get(); break;
        default: break;
        }
    }
    for (const auto& [k, v] : g.fixedSrv)
        if (k >= 0 && k < 16) out[k] = v.Get();
}

void WorldGamePass::set_samplers(ID3D11DeviceContext* ctx, const GameMatWorld& g) {
    if (g.wrapSlots == wrapBound_) return;
    ID3D11SamplerState* ss[16];
    for (int k = 0; k < 16; ++k) ss[k] = wrap_[g.wrapSlots >> (4 * k) & 0xF].Get();
    ctx->PSSetSamplers(0, 16, ss);
    wrapBound_ = g.wrapSlots;
}

int WorldGamePass::draw(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::vector<const GameList*>& lists, const TextureCache& tex,
                        ID3D11DepthStencilState* dss, ID3D11DepthStencilState* dssNoWrite, size_t& tris) {
    using To = FrameConsts::To;
    std::vector<const ConstRoom*> rooms;
    for (const GameList* l : lists) rooms.push_back(&l->room_);
    consts_.send(dev, ctx, rooms, plain_);
    Bound bound{ctx};
    const GameMatWorld* mat = nullptr;
    const void *ps = nullptr, *blend = nullptr, *depth = nullptr;
    ID3D11ShaderResourceView* srv[16];
    bool srvKnown = false;
    int draws = 0;
    for (size_t part = 0; part < lists.size(); ++part) {
        uint32_t vsAt = GameList::kNowhere, psAt = vsAt, ownAt = vsAt;
        for (const GameList::Item& i : lists[part]->items_) {
            const GameMatWorld& g = *i.g;
            if (plain_) {   // everything again
                bound = Bound{ctx};
                mat = nullptr;
                ps = blend = depth = nullptr;
                vsAt = psAt = ownAt = GameList::kNowhere;
                srvKnown = false;
            }
            bound.mesh(*i.gm);
            if (i.copies) bound.shader(g.ilMany, g.vsMany);
            else if (i.skinned) bound.shader(g.ilSkin, g.vsSkin);
            else bound.shader(g.il, g.vs);
            if (mat != &g) {
                mat = &g;
                ++counts.binds;
                if (ps != g.ps) ctx->PSSetShader(g.ps, nullptr, 0);
                ps = g.ps;
                ID3D11ShaderResourceView* want[16];
                textures_of(g, tex, want);
                UINT from = 0, to = 16;
                if (srvKnown) {
                    while (from < 16 && want[from] == srv[from]) ++from;
                    while (to > from && want[to - 1] == srv[to - 1]) --to;
                }
                if (to > from) ctx->PSSetShaderResources(from, to - from, want + from);
                std::copy_n(want, 16, srv);
                srvKnown = true;
                set_samplers(ctx, g);
                ID3D11BlendState* const b = i.blended ? g.blend : g.opaqueBlend;
                if (blend != b) ctx->OMSetBlendState(b, nullptr, 0xffffffff);
                blend = b;
                ID3D11DepthStencilState* const d = i.noDepth ? dssNoWrite : dss;
                if (depth != d) ctx->OMSetDepthStencilState(d, 0);
                depth = d;
            }
            if (vsAt != i.vs) consts_.bind(dev, ctx, To::Vs, 0, part, i.vs, i.vsBytes);
            if (psAt != i.ps) consts_.bind(dev, ctx, To::Ps, 0, part, i.ps, g.psBase.size());
            vsAt = i.vs;
            psAt = i.ps;
            ++counts.draws;
            if (i.copies) {
                if (ownAt != i.own) consts_.bind(dev, ctx, To::VsMany, dxbc_patch::kCopiesRegister, part, i.own, i.ownBytes);
                ownAt = i.own;
                ctx->DrawIndexedInstanced(i.count, i.copies, i.first, 0, 0);
                tris += static_cast<size_t>(i.copies) * (i.count / 3);
            } else {
                ctx->DrawIndexed(i.count, i.first, 0);
                tris += i.count / 3;
            }
        }
        draws += static_cast<int>(lists[part]->items_.size());
    }
    counts.writes = lightWrites_ + consts_.writes;
    return draws;
}

int WorldGamePass::draw_opaque_group(ID3D11Device* dev, ID3D11DeviceContext* ctx, uint32_t m, const std::vector<const Mat4*>& worlds,
                                     const TextureCache& tex, ID3D11DepthStencilState* dss, size_t& tris, int lod,
                                     const std::vector<uint32_t>* tints, const std::vector<const std::vector<float>*>* poses) {
    own_.begin(*this, frame_);
    own_.set_clip(clip_, clipSeconds_);
    own_.group(m, worlds, lod, tints, poses);
    return draw(dev, ctx, {&own_}, tex, dss, dss, tris);
}

int WorldGamePass::draw_instance(ID3D11Device* dev, ID3D11DeviceContext* ctx, uint32_t m, const Mat4& world, bool blendedPass,
                                 const TextureCache& tex, ID3D11DepthStencilState* dss, ID3D11DepthStencilState* dssNoWrite,
                                 size_t& tris, int lod, uint32_t tint) {
    own_.begin(*this, frame_);
    own_.set_clip(clip_, clipSeconds_);
    own_.one(m, world, blendedPass, lod, tint);
    return draw(dev, ctx, {&own_}, tex, dss, dssNoWrite, tris);
}

int WorldGamePass::draw_animated(ID3D11Device* dev, ID3D11DeviceContext* ctx, uint32_t m, const Mat4& world, const std::vector<float>& pose,
                                 bool blendedPass, const TextureCache& tex, ID3D11DepthStencilState* dss,
                                 ID3D11DepthStencilState* dssNoWrite, size_t& tris, int lod) {
    own_.begin(*this, frame_);
    own_.set_clip(clip_, clipSeconds_);
    own_.posed(m, world, pose, blendedPass, lod);
    return draw(dev, ctx, {&own_}, tex, dss, dssNoWrite, tris);
}

GameList::Order GameList::prepass_order(const WorldGamePass& pass, const std::vector<GamePrepassInst>& insts, size_t parts, Normals which) {
    Order o;
    const bool own = which == Normals::Own;
    constexpr size_t kAlone = SIZE_MAX, kLeftOut = SIZE_MAX - 1;
    const auto key = [&](const GamePrepassInst& in) {
        const bool foreign = !in.world || in.of || in.m >= pass.models_.size();   // another pass's model keeps no normal passes
        if (own && (foreign || in.tiny)) return kLeftOut;
        if (foreign || in.pose || (pass.plain_ && !own)) return kAlone;
        return (in.m * kGameMaxLods + static_cast<size_t>(std::clamp(in.lod, 0, static_cast<int>(kGameMaxLods) - 1))) * 2 + (in.tiny ? 1 : 0);
    };
    // How many copies each model has at each LOD, then where they begin. Vertex normals take one by itself after them all.
    std::vector<uint32_t> n(pass.models_.size() * kGameMaxLods * 2, 0), first(n.size(), 0);
    const uint32_t least = own ? 1 : 2;
    uint32_t alone = 0, all = 0;
    for (const GamePrepassInst& in : insts) {
        const size_t k = key(in);
        if (k == kLeftOut) continue;
        ++all;
        if (k == kAlone) ++alone;
        else ++n[k];
    }
    uint32_t next = own ? alone : 0;
    for (size_t k = 0; k < n.size(); ++k)
        if (n[k] >= least) first[k] = next, next += n[k];
    if (own) next = 0;
    o.at.resize(all);
    for (uint32_t i = 0; i < insts.size(); ++i) {
        const size_t k = key(insts[i]);
        if (k != kLeftOut) o.at[k != kAlone && n[k] >= least ? first[k]++ : next++] = i;
    }
    // Parts of about the same work, copies together: a model that begins costs about as much as eight more copies.
    size_t before = kAlone, sum = 0;
    std::vector<uint8_t> costs(all);
    for (size_t k = 0; k < all; ++k) {
        const size_t now = key(insts[o.at[k]]);
        sum += costs[k] = now == kAlone || now != before ? 9 : 1;
        before = now;
    }
    o.parts.push_back(0);
    for (size_t k = 0, had = 0; k < all && o.parts.size() < parts; had += costs[k++])
        if (costs[k] > 1 && k > 0 && had * parts >= sum * o.parts.size()) o.parts.push_back(k);
    while (o.parts.size() <= parts) o.parts.push_back(all);
    return o;
}

/// The materials' own passes stand in items_, as the colours do.
void GameList::own_normals(const std::vector<GamePrepassInst>& insts, const Order& order, size_t part) {
    ownNormals_ = true;
    std::vector<const Mat4*> worlds;
    for (size_t k = order.parts[part], end = order.parts[part + 1]; k < end;) {
        const GamePrepassInst& in = insts[order.at[k]];
        if (in.pose) {
            posed(in.m, *in.world, *in.pose, false, in.lod);
            ++k;
            continue;
        }
        worlds.clear();
        for (; k < end && !insts[order.at[k]].pose && insts[order.at[k]].m == in.m && insts[order.at[k]].lod == in.lod; ++k)
            worlds.push_back(insts[order.at[k]].world);
        group(in.m, worlds, in.lod);
    }
    ownNormals_ = false;
}

void GameList::normals(const std::vector<GamePrepassInst>& insts, const Order& order, size_t part, Normals which) {
    if (which == Normals::Own) return own_normals(insts, order, part);
    // Translucent surfaces read the light buffer, they do not write it.
    const auto wanted = [&](const GameModelWorld& gm, const GameModelWorld::Sub& s, const GamePrepassInst& in) {
        const GameMatWorld& g = gm.mats[s.mat];
        return !g.blend && (which == Normals::Vertex || (g.lightStandIn && (in.tiny || !WorldGamePass::has_normals(gm, s, in.pose != nullptr))));
    };
    // Plants in the wind: their corners go where the colour pass will draw them.
    const bool windy = pass_->nrmPlantVs_ && (frame_->v[static_cast<int>(GameDyn::Wind)][3] > 0 || frame_->v[static_cast<int>(GameDyn::WindGust)][3] > 0);
    const bool plain = pass_->plain_;
    const auto add = [&](const GameModelWorld& gm, const GameModelWorld::Sub& s, uint32_t copies, uint32_t at, uint32_t bytes) {
        const GameMatWorld& g = gm.mats[s.mat];
        const bool bends = windy && g.plant && copies;
        plantsMoved_ += bends;
        const Normal d{&gm, g.cutout && g.texFile[0] ? &g : nullptr, s.first, s.count, copies, at, bytes, bends ? put_plant(g) : kNowhere};
        // Parts that differ only in their colours are one here when they lie next to each other. Not with many copies:
        // all of a part comes before the next one, and where copies touch the last one drawn stays.
        if (Normal* b = normals_.empty() ? nullptr : &normals_.back(); b && !plain && copies < 2 && b->gm == d.gm && b->at == at && b->copies == copies &&
                                                                       !b->cut && !d.cut && b->plant == d.plant && b->first + b->count == d.first) {
            b->count += d.count;
            return;
        }
        normals_.push_back(d);
    };
    // The pairs kNormalGBufferInst reads.
    const auto pairs = [&](size_t n, auto&& world) {
        uint32_t at;
        uint8_t* p = room_.room(n * 2 * sizeof(Mat4), at);
        for (size_t j = 0; j < n; ++j) {
            const Mat4 two[2] = {mul4(world(j), frame_->viewProj), world(j)};
            std::memcpy(p + j * sizeof two, two, sizeof two);
        }
        return at;
    };
    constexpr uint32_t kPair = 2 * sizeof(Mat4);

    for (size_t k = order.parts[part], end = order.parts[part + 1], e = k; k < end; k = e) {
        const GamePrepassInst& in = insts[order.at[k]];
        const WorldGamePass& of = in.of ? *in.of : *pass_;
        const std::vector<GameModelWorld::Sub>* subs = of.subs_at(in.m, in.lod);
        // The copies of one model at one LOD that play no clip: a call for all of them.
        for (e = k + 1; !plain && !in.pose && !in.of && in.world && e < end; ++e) {
            const GamePrepassInst& o = insts[order.at[e]];
            if (o.m != in.m || o.lod != in.lod || o.tiny != in.tiny || o.pose || o.of || !o.world) break;
        }
        if (!subs || !in.world) continue;
        const GameModelWorld& gm = of.models_[in.m];
        if (std::none_of(subs->begin(), subs->end(), [&](const GameModelWorld::Sub& s) { return wanted(gm, s, in); })) continue;
        if (!in.pose) {
            for (size_t i = k; i < e; i += world_shaders::kNormalInstances) {
                const size_t n = std::min<size_t>(e - i, world_shaders::kNormalInstances);
                const uint32_t at = pairs(n, [&](size_t j) -> const Mat4& { return *insts[order.at[i + j]].world; });
                for (const GameModelWorld::Sub& s : *subs)
                    if (wanted(gm, s, in)) add(gm, s, static_cast<uint32_t>(n), at, static_cast<uint32_t>(n) * kPair);
            }
            continue;
        }
        uint32_t still = kNowhere, bones = kNowhere, bonesBytes = 0;
        for (const GameModelWorld::Sub& s : *subs) {
            if (!wanted(gm, s, in)) continue;
            const GameMatWorld& g = gm.mats[s.mat];
            // The pose this submesh follows (posed()'s rule).
            if (s.kind == GameSkinKind::Smooth && g.vsSkin && in.pose->size() >= 16 && pass_->nrmSkinVs_) {
                if (bones == kNowhere) {   // the pose * World palette, row-vector, as kNormalGBufferSkin reads it
                    const size_t n = std::min<size_t>(in.pose->size() / 16, 255);
                    bonesBytes = static_cast<uint32_t>(n * sizeof(Mat4));
                    uint8_t* p = room_.room(bonesBytes, bones);
                    for (size_t b = 0; b < n; ++b) {
                        Mat4 pb;
                        std::memcpy(pb.m, in.pose->data() + b * 16, sizeof pb.m);
                        const Mat4 c = mul4(pb, *in.world);
                        std::memcpy(p + b * sizeof c, &c, sizeof c);
                    }
                }
                add(gm, s, 0, bones, bonesBytes);
            } else if (s.kind == GameSkinKind::Rigid) {
                const Mat4 w = game_rigid_world(*in.pose, s.bone, *in.world);
                add(gm, s, 1, pairs(1, [&](size_t) -> const Mat4& { return w; }), kPair);
            } else {
                if (still == kNowhere) still = pairs(1, [&](size_t) -> const Mat4& { return *in.world; });
                add(gm, s, 1, still, kPair);
            }
        }
        if (bones != kNowhere && camera_ == kNowhere) {
            CB cb{};
            cb.mvp = frame_->viewProj;
            camera_ = room_.put(&cb, sizeof cb);
        }
    }
}

int WorldGamePass::draw_normals(ID3D11DeviceContext* ctx, const std::vector<const GameList*>& lists, ID3D11DepthStencilState* dss,
                                ID3D11PixelShader* ps, const TextureCache& tex) {
    using To = FrameConsts::To;
    ComPtr<ID3D11Device> dev;
    ctx->GetDevice(&dev);
    std::vector<const ConstRoom*> rooms;
    for (const GameList* l : lists) rooms.push_back(&l->room_);
    consts_.send(dev.Get(), ctx, rooms, plain_);
    plantsMoved_ = 0;
    ctx->OMSetDepthStencilState(dss, 0);
    ctx->PSSetShader(ps, nullptr, 0);
    ctx->PSSetSamplers(0, 1, sampler_.GetAddressOf());
    Bound bound{ctx};
    int cut = -1, draws = 0;
    ID3D11ShaderResourceView* dif = nullptr;
    for (size_t part = 0; part < lists.size(); ++part) {
        const GameList& l = *lists[part];
        plantsMoved_ += l.plantsMoved_;
        uint32_t at = GameList::kNowhere, plant = at, zero = at;   // what is in b1, the plants' slot and b0
        for (const GameList::Normal& d : l.normals_) {
            bound.mesh(*d.gm);
            const bool alone = d.copies == 1 && d.plant == GameList::kNowhere;
            if (alone) bound.shader(nrmIl_.Get(), nrmVs_.Get());
            else if (!d.copies) bound.shader(nrmSkinIl_.Get(), nrmSkinVs_.Get());
            else if (d.plant != GameList::kNowhere) bound.shader(nrmPlantIl_.Get(), nrmPlantVs_.Get());
            else bound.shader(nrmInstIl_.Get(), nrmInstVs_.Get());
            if (d.plant != GameList::kNowhere && d.plant != plant) {
                consts_.bind(dev.Get(), ctx, To::Vs, kPlantCBSlot, part, d.plant, sizeof(PlantCB));
                plant = d.plant;
            }
            if (alone || !d.copies) {   // the CB begins with the same two matrices as a copy
                const uint32_t want = alone ? d.at : l.camera_;
                if (want != zero) consts_.bind(dev.Get(), ctx, To::Vs, 0, part, want, alone ? d.bytes : sizeof(CB));
                zero = want;
            }
            if (!alone && d.at != at) consts_.bind(dev.Get(), ctx, To::VsMany, 1, part, d.at, d.bytes);
            if (!alone) at = d.at;
            ID3D11ShaderResourceView* const by = d.cut ? views_of(*d.cut, tex)[0] : nullptr;
            if (const int c = by ? 1 : 0; c != cut) {
                ctx->PSSetConstantBuffers(0, 1, nrmCb_[c].GetAddressOf());
                cut = c;
            }
            if (by && by != dif) ctx->PSSetShaderResources(0, 1, &by);
            if (by) dif = by;
            ++counts.draws;
            if (d.copies && !alone) ctx->DrawIndexedInstanced(d.count, d.copies, d.first, 0, 0);
            else ctx->DrawIndexed(d.count, d.first, 0);
        }
        draws += static_cast<int>(l.normals_.size());
    }
    ID3D11ShaderResourceView* const none = nullptr;
    ctx->PSSetShaderResources(0, 1, &none);
    return draws;
}

} // namespace castlemist::render
