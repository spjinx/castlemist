/// @file
/// @brief WorldView's Shader shading: the game's material shaders on the
///        Map window's device (see world_game.h).

#include "world_game.h"

#include "castlemist/extract/material_edit.h"   // is_engine_uniform

#include "detail/backlight_hold.h"
#include "detail/effect_alpha.h"   // material_draws_nothing
#include "detail/shader_compile.h"
#include "detail/sampler_wrap.h"
#include "detail/shaders.h"   // kNormalGBuffer, kLightAccum (the main window's light pre-pass)
#include "detail/state.h"     // kFarSceneDepth, CB
#include "dxbc_patch.h"
#include "world_plants.h"
#include "world_view_shaders.h"   // kNormalGBufferSkin, kNormalGBufferInst

#include <d3dcompiler.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <map>

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

/// FNV-1a over the bytes, then the size: the program cache's key.
uint64_t hash_bytes(const std::vector<uint8_t>& b) {
    uint64_t h = 1469598103934665603ull;
    for (uint8_t c : b) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h ^ (static_cast<uint64_t>(b.size()) * 0x9E3779B97F4A7C15ull);
}

/// Whether any of @p dyn differs from one instance to the next.
bool per_instance(const std::vector<GameMatWorld::Dyn>& dyn) {
    return std::any_of(dyn.begin(), dyn.end(), [](const GameMatWorld::Dyn& d) { return d.var <= GameDyn::WorldView; });
}

ComPtr<ID3D11ShaderResourceView> solid_srv(ID3D11Device* dev, DXGI_FORMAT fmt, const void* texel, UINT pitch,
                                           bool cube) {
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = 1;
    td.MipLevels = 1;
    td.ArraySize = cube ? 6 : 1;
    td.Format = fmt;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    td.MiscFlags = cube ? D3D11_RESOURCE_MISC_TEXTURECUBE : 0;
    D3D11_SUBRESOURCE_DATA sd[6];
    for (auto& d : sd) d = {texel, pitch, pitch};
    ComPtr<ID3D11Texture2D> t;
    ComPtr<ID3D11ShaderResourceView> v;
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.Format = fmt;
    if (cube) {
        vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
        vd.TextureCube.MipLevels = 1;
    } else {
        vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        vd.Texture2D.MipLevels = 1;
    }
    if (FAILED(dev->CreateTexture2D(&td, sd, &t)) || FAILED(dev->CreateShaderResourceView(t.Get(), &vd, &v)))
        return nullptr;
    return v;
}

} // namespace

GameDyn game_dyn_of(const std::string& n) {
    static const char* const kNames[] = {"World", "WorldViewProjection", "WorldView", "ViewProjection", "View",
                                         "CameraPosition", "ScreenDims", "Time", "FogColorNearMinusFar",
                                         "FogColorFar", "FogColorHeight", "FogDepthCue", "FogParam0", "Wind", "WindGust",
                                         "shSun", "shSunData", "shSunColor", "shRed", "shGreen", "shBlue",
                                         "SunDirection", "TimeOfDay", "WorldToShadowA", "WorldToShadowB", "WorldToShadowC", "WorldToShadowD"};
    static_assert(sizeof kNames / sizeof kNames[0] == static_cast<size_t>(GameDyn::Count), "one name per GameDyn");
    for (int k = 0; k < static_cast<int>(GameDyn::Count); ++k)
        if (n == kNames[k]) return static_cast<GameDyn>(k);
    return GameDyn::Count;
}

void GameFrame::set_hour_light(const GameVals& vals) {
    for (const auto& [name, value] : vals) {
        const GameDyn d = game_dyn_of(name);
        if (d == GameDyn::Count || d < GameDyn::ShSun) continue;
        std::copy_n(value.data(), std::min<size_t>(value.size(), 4), v[static_cast<int>(d)]);
    }
    hourLight = true;
}

void GameFrame::set_shadow(ID3D11ShaderResourceView* map, const float rows[4][4], const GameVals& vals, float influence) {
    shadow = map != nullptr;
    shadowMap = map;
    if (!map) return;
    for (int k = 0; k < 4; ++k) std::copy_n(rows[k], 4, v[static_cast<int>(GameDyn::WorldToShadowA) + k]);
    float* sun = v[static_cast<int>(GameDyn::ShSunData)];
    if (const auto it = vals.find("shSunData"); it != vals.end()) std::copy_n(it->second.data(), std::min<size_t>(it->second.size(), 4), sun);
    sun[3] = influence;
}

bool WorldGamePass::create(ID3D11Device* dev) {
    // The stand-ins build_one_game_mat binds: GW2_GLOBALLIT's default grey
    // (110) for the light buffer and other globals, a grey (64) env cube, a
    // white shadow map (fully lit) and a far scene depth.
    const uint8_t grey[4] = {110, 110, 110, 255}, cube[4] = {64, 64, 64, 255}, white[4] = {255, 255, 255, 255}, clear[4] = {};
    const float farZ = kFarSceneDepth;
    grey_ = solid_srv(dev, DXGI_FORMAT_R8G8B8A8_UNORM, grey, 4, false);
    envCube_ = solid_srv(dev, DXGI_FORMAT_R8G8B8A8_UNORM, cube, 4, true);
    white_ = solid_srv(dev, DXGI_FORMAT_R8G8B8A8_UNORM, white, 4, false);
    clear_ = solid_srv(dev, DXGI_FORMAT_R8G8B8A8_UNORM, clear, 4, false);
    farDepth_ = solid_srv(dev, DXGI_FORMAT_R32_FLOAT, &farZ, 4, false);
    D3D11_SAMPLER_DESC sm{};
    sm.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sm.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sm.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(dev->CreateSamplerState(&sm, &sampler_))) return false;
    // The water's screen-space targets: clamped, so a distorted lookup at the
    // edge does not wrap to the far side. The terrain's blend pages too
    // (game_terrain_role_clamps).
    sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (FAILED(dev->CreateSamplerState(&sm, &clamp_))) return false;
    sm.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    for (uint8_t w = 0; w < 16; ++w) {
        sm.AddressU = sampler_address(w);
        sm.AddressV = sampler_address(static_cast<uint8_t>(w >> 2));
        if (FAILED(dev->CreateSamplerState(&sm, &wrap_[w]))) return false;
    }
    return grey_ && envCube_ && white_ && clear_ && farDepth_;
}

void WorldGamePass::reset(size_t models, size_t terrainSlots) {
    models_.clear();
    models_.resize(models + terrainSlots);
    cubes_.clear();
    terrainBase_ = models;
    built_ = failed_ = lightStandIns_ = 0;
    terrainBuilt_ = terrainFailed_ = 0;
    skinFailed_ = skinUnskinned_ = 0;
    gpuBytes_ = 0;
    scrolls_ = false;
    water_ = GameModelWorld{};
    waterBytes_ = 0;
    waterBoxes_.clear();
}

bool WorldGamePass::add(uint32_t m, std::shared_ptr<const ModelPreview> game) {
    if (m >= terrainBase_ || m >= models_.size() || models_[m].game || models_[m].built) return false;
    if (!game) {   // the trace failed: nothing to draw with
        models_[m].built = true;
        models_[m].state = GameModelWorld::State::NoShader;
        ++failed_;
        return true;
    }
    models_[m].game = std::move(game);
    models_[m].state = GameModelWorld::State::Waiting;
    return true;
}

bool WorldGamePass::needs_build(uint32_t m, const ModelPreview* preview) const {
    return m < models_.size() && models_[m].game && !models_[m].built && preview;
}

GameModelWorld::State WorldGamePass::state(uint32_t m, const ModelPreview* preview, const TextureCache& tex) {
    if (m >= models_.size()) return GameModelWorld::State::NoData;
    GameModelWorld& g = models_[m];
    if (g.state == GameModelWorld::State::NoShader) return g.state;
    if (!g.built) return g.game ? GameModelWorld::State::Waiting : GameModelWorld::State::NoData;
    if (!preview) return GameModelWorld::State::Waiting;
    return settle(g, tex);
}

GameModelWorld::State WorldGamePass::settle(GameModelWorld& g, const TextureCache& tex) {
    if (!g.texturesSettled) {
        for (const GameMatWorld& mat : g.mats)
            for (int k = 0; k < 16; ++k)
                if (mat.ok && mat.texFile[k] &&
                    (tex.state(mat.texFile[k]) == TextureCache::State::Unknown ||
                     (mat.ownFile[k] && tex.state(mat.texFile[k]) == TextureCache::State::Failed &&
                      tex.state(mat.ownFile[k]) == TextureCache::State::Unknown)))
                    return GameModelWorld::State::Waiting;
        for (GameMatWorld& mat : g.mats) {
            for (int k = 0; k < 16; ++k)   // a swap that did not decode: the model's own texture
                if (mat.ownFile[k] && tex.state(mat.texFile[k]) == TextureCache::State::Failed) mat.texFile[k] = mat.ownFile[k];
            if (mat.blintOff < 0 || !tex.info(mat.texFile[mat.blintSlot]).solidWhite) continue;
            const float blint = std::min(mat.blintOwn, kHeldBlint);
            std::memcpy(&mat.psBase[static_cast<size_t>(mat.blintOff)], &blint, sizeof blint);
        }
        g.texturesSettled = true;
        g.state = GameModelWorld::State::Ready;
    }
    return g.state;
}

GameModelWorld::State WorldGamePass::terrain_state(uint32_t slot, const TextureCache& tex) {
    if (slot < terrainBase_ || slot >= models_.size()) return GameModelWorld::State::NoData;
    GameModelWorld& g = models_[slot];
    if (!g.built) return GameModelWorld::State::NoData;
    if (g.state == GameModelWorld::State::NoShader) return g.state;
    return settle(g, tex);
}

void WorldGamePass::build_terrain(ID3D11Device* dev, uint32_t slot, const GameMaterial& c,
                                  const std::vector<uint32_t>& posFileIds,
                                  const std::vector<ComPtr<ID3D11ShaderResourceView>>& posOverride,
                                  const std::vector<castlemist::world::TerrainTexRole>& posRoles,
                                  const std::vector<GameTerrainVtx>& verts, ID3D11Buffer* ib, uint32_t ibCount,
                                  const GameVals& vals, const float flow[2]) {
    if (slot < terrainBase_ || slot >= models_.size()) return;
    GameModelWorld& gm = models_[slot];
    if (gm.built) return;
    gm.built = true;
    gm.state = GameModelWorld::State::NoShader;
    gm.stride = sizeof(GameTerrainVtx);
    auto fail = [&]() {
        gm.mats.clear();
        gm.lodSubs.clear();
        gm.vb.Reset();
        gm.ib.Reset();
        ++terrainFailed_;
    };
    // The VS must read nothing past the 72 bytes a terrain vertex has.
    std::vector<std::string> names;
    std::vector<D3D11_INPUT_ELEMENT_DESC> el;
    if (verts.empty() || !ib || ibCount == 0 || !game_input_layout(c.vsDXBC, names, el)) return fail();
    for (const D3D11_INPUT_ELEMENT_DESC& e : el) {
        const UINT size = e.Format == DXGI_FORMAT_R32G32_FLOAT ? 8u : 12u;
        if (e.AlignedByteOffset + size > sizeof(GameTerrainVtx)) return fail();
    }
    // The positional trace names textures by position: a one-material
    // texture list with the chunk's fileIds there.
    ModelPreview texList;
    texList.textures.resize(posFileIds.size());
    for (size_t j = 0; j < posFileIds.size(); ++j) texList.textures[j].fileId = posFileIds[j];
    GameMaterial one = c;
    one.index = 0;
    gm.mats.assign(1, GameMatWorld{});
    GameMatWorld& g = gm.mats[0];
    if (!build_mat(dev, one, texList, vals, g)) return fail();
    const auto own_pages = [&](const std::vector<GameSamplerCPU>& samplers, GameMatWorld& to) {
        for (const GameSamplerCPU& s : samplers) {
            if (s.slot < 0 || s.slot >= 16 || s.gameTex < 0) continue;
            const size_t j = static_cast<size_t>(s.gameTex);
            // s.slot is the texture's slot, taken as its sampler's too (as the water path does):
            // the game's shaders seen so far pair t# with s# of the same number.
            if (j < posRoles.size() && game_terrain_role_clamps(posRoles[j])) to.wrapSlots |= 0xAull << (4 * s.slot);
            if (j < posOverride.size() && posOverride[j]) {
                to.texFile[s.slot] = 0;
                to.global[s.slot] = -1;
                to.fixedSrv.emplace_back(s.slot, posOverride[j]);
            }
        }
    };
    if (keepNormals_ && c.normalPass) {
        GameMaterial pass = *c.normalPass;
        pass.index = 0;
        std::vector<D3D11_INPUT_ELEMENT_DESC> in;
        gm.normals.assign(1, GameMatWorld{});
        if (game_input_layout(pass.vsDXBC, names, in) && std::all_of(in.begin(), in.end(), [](const D3D11_INPUT_ELEMENT_DESC& e) {
                return e.AlignedByteOffset + (e.Format == DXGI_FORMAT_R32G32_FLOAT ? 8u : 12u) <= sizeof(GameTerrainVtx);
            }) && build_mat(dev, pass, texList, vals, gm.normals[0])) {
            own_pages(pass.samplers, gm.normals[0]);
        }
    }
    if (flow && (flow[0] != 0 || flow[1] != 0)) {   // the chunk's uvData moves TexTransform2 (gw2-proofs-maps.md §2)
        ModelTexTransformCPU t;
        t.uvIndex = 2;
        t.columns = t.rows = 1;
        t.count = 1;
        t.scroll[0] = flow[0];
        t.scroll[1] = flow[1];
        game_uv_scrolls(c.vsUniforms, {t}, g.vsScroll);
        if (!gm.normals.empty() && gm.normals[0].ok) game_uv_scrolls(c.normalPass->vsUniforms, {t}, gm.normals[0].vsScroll);
        scrolls_ = scrolls_ || !g.vsScroll.empty();
    }
    own_pages(c.samplers, g);
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(GameTerrainVtx));
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sd{verts.data(), 0, 0};
    if (FAILED(dev->CreateBuffer(&bd, &sd, &gm.vb))) return fail();
    gm.ib = ib;   // the view's shared grid (or the chunk's own) index buffer
    gm.lodSubs.assign(1, {GameModelWorld::Sub{0, ibCount, 0}});
    gm.lightStandIn = g.lightStandIn;
    gpuBytes_ += verts.size() * sizeof(GameTerrainVtx);
    gm.state = GameModelWorld::State::Waiting;   // until its textures settle (terrain_state())
    ++terrainBuilt_;
}

namespace {
/// What @p game's clips move on the material of @p c, and where that sits in its shaders' constants.
std::shared_ptr<const GameMatWorld::ClipLook> clip_look(const GameMaterial& c, const ModelPreview& game) {
    namespace ex = castlemist::extract;
    if (game.animClipUvs.empty() && game.animClipConsts.empty()) return nullptr;
    const auto m = std::find_if(game.materials.begin(), game.materials.end(), [&](const ModelMaterialCPU& x) { return x.index == c.index; });
    if (m == game.materials.end() || !ex::material_has_clip_anims(game.animClipUvs, game.animClipConsts, m->materialId, m->uvAnimBindings))
        return nullptr;
    auto look = std::make_shared<GameMatWorld::ClipLook>();
    look->uvs = game.animClipUvs;
    look->consts = game.animClipConsts;
    look->plan = ex::build_clip_material_plan(game.animClipUvs, game.animClipConsts, ex::rest_clip_index(game.animClips), m->materialId,
                                              m->uvAnimBindings);
    if (!look->plan.animated()) return nullptr;
    const std::vector<GameShaderUniform>* stages[3] = {&c.vsUniforms, &c.psUniforms, &c.vsSkinUniforms};
    for (int stage = 0; stage < 3; ++stage)
        for (const GameShaderUniform& u : *stages[stage]) {
            if (u.type == 0 || u.byteOff < 0) continue;
            if (u.name.size() == 14 && u.name.starts_with("TexTransform") && u.name[12] >= '0' && u.name[12] < '0' + ex::kClipUvSets &&
                (u.name[13] == 'A' || u.name[13] == 'B')) {
                look->at[stage].push_back({u.byteOff, 0, u.name[12] - '0', u.name[13] - 'A'});
                continue;
            }
            if (ex::is_engine_uniform(u.name)) continue;
            const std::string name = castlemist::model::canonicalTokenName23(u.name);
            for (const auto& k : look->plan.rest.consts)
                if (castlemist::model::decodeToken23(k.token) == name) look->at[stage].push_back({u.byteOff, k.token, -1, 0});
        }
    return look;
}
} // namespace

size_t shader_constants_read(const std::vector<uint8_t>& dxbc) {
    const dxbc::Program p = dxbc::decode(dxbc);
    if (!p.ok || !p.complete) return SIZE_MAX;
    size_t bytes = 16;   // the least a buffer can have
    for (const dxbc::CbDecl& c : p.cbuffers) {
        if (c.reg != 0) continue;
        if (c.dynamicIndexed) return SIZE_MAX;
        bytes = std::max<size_t>(bytes, static_cast<size_t>(c.size) * 16);
    }
    return bytes;
}

size_t WorldGamePass::constants_read(uint64_t program, const std::vector<uint8_t>& dxbc) {
    const auto [it, added] = constantsRead_.try_emplace(program, 0);
    if (added) it->second = shader_constants_read(dxbc);
    return it->second;
}

ID3D11ShaderResourceView* WorldGamePass::own_cube(ID3D11Device* dev, const GameSamplerCPU& s) {
    const auto [it, fresh] = cubes_.try_emplace(s.fileId);
    if (fresh) it->second = make_cube(dev, *s.cube);
    return it->second.Get();
}

bool WorldGamePass::build_mat(ID3D11Device* dev, const GameMaterial& c, const ModelPreview& game, const GameVals& vals,
                              GameMatWorld& g) {
    if (!c.ok || c.vsDXBC.empty() || c.psDXBC.empty()) return false;
    const uint64_t hv = hash_bytes(c.vsDXBC), hp = hash_bytes(c.psDXBC);
    ComPtr<ID3D11VertexShader>& vs = vs_[hv];
    if (!vs && FAILED(dev->CreateVertexShader(c.vsDXBC.data(), c.vsDXBC.size(), nullptr, &vs))) {
        vs_.erase(hv);
        return false;
    }
    ComPtr<ID3D11PixelShader>& ps = ps_[hp];
    if (!ps && FAILED(dev->CreatePixelShader(c.psDXBC.data(), c.psDXBC.size(), nullptr, &ps))) {
        ps_.erase(hp);
        return false;
    }
    ComPtr<ID3D11InputLayout>& il = il_[hv];
    if (!il) {
        std::vector<std::string> names;
        std::vector<D3D11_INPUT_ELEMENT_DESC> el;
        if (!game_input_layout(c.vsDXBC, names, el) ||
            FAILED(dev->CreateInputLayout(el.data(), static_cast<UINT>(el.size()), c.vsDXBC.data(), c.vsDXBC.size(),
                                          &il))) {
            il_.erase(hv);
            return false;
        }
    }
    g.vs = vs.Get();
    g.ps = ps.Get();
    g.il = il.Get();
    g.vsMany = nullptr;
    g.ilMany = nullptr;

    auto blend_of = [&](uint64_t key, const D3D11_BLEND_DESC& d) -> ID3D11BlendState* {
        ComPtr<ID3D11BlendState>& b = blend_[key];
        if (!b && FAILED(dev->CreateBlendState(&d, &b))) {
            blend_.erase(key);
            return nullptr;
        }
        return b.Get();
    };
    // Keys: the opaque state depends only on the write mask; the blended one
    // on the blend fields (bits 12..35) and the mask.
    const UINT8 mask = game_write_mask(c.shaderPassFlags);
    g.opaqueBlend = blend_of(0xF000000000000000ull | mask, game_opaque_blend_desc(c.shaderPassFlags));
    D3D11_BLEND_DESC bd;
    if (game_blend_desc(c.renderState, c.shaderPassFlags, bd))
        g.blend = blend_of((c.renderState & 0x0000000FFFFFF000ull) | (static_cast<uint64_t>(mask) << 40), bd);
    if (!g.opaqueBlend) return false;
    g.depthWrite = (c.shaderPassFlags & 0x0040u) == 0;
    g.cutout = c.prepassTextureCutout;   // not the stipple fade: see game_material.cpp

    for (const GameSamplerCPU& s : c.samplers) {
        if (s.slot < 0 || s.slot >= 16) continue;
        const int k = s.slot;
        if (s.global == 0 || s.global >= 5) g.wrapSlots |= static_cast<uint64_t>(s.wrap & 0xF) << (4 * k);
        if (s.isCube && s.global < 5) {   // only a cube is read there: the material's own, else the grey one
            g.global[k] = 2;
            if (ID3D11ShaderResourceView* own = s.cube ? own_cube(dev, s) : nullptr) g.fixedSrv.emplace_back(k, own);
        } else if (s.global == 1 && s.role.starts_with("emblem")) {
            g.global[k] = GameMatWorld::kNoEmblem;
        } else if (s.global != 0) {
            g.global[k] = static_cast<int8_t>(s.global);
            if (s.global == 3) g.wrapSlots |= 0xAull << (4 * k);   // the shadow map does not repeat
            if (s.global == 1) g.lightStandIn = true;
        } else if (s.gameTex >= 0 && static_cast<size_t>(s.gameTex) < game.textures.size() &&
                   game.textures[static_cast<size_t>(s.gameTex)].fileId) {
            g.texFile[k] = game.textures[static_cast<size_t>(s.gameTex)].fileId;
        } else {
            g.global[k] = 1;   // the composited atlas (fileId 0) or no texture: grey, never white
        }
    }

    auto plan = [&](const std::vector<GameShaderUniform>& u, uint32_t cb, const std::vector<GameConstOverride>& k,
                    std::vector<uint8_t>& base, std::vector<GameMatWorld::Dyn>& dyn, size_t read) {
        base.assign(game_cb_size(u, cb), 0);
        game_fill_cb(base, u, vals, k);
        const size_t whole = base.size();
        if (read < whole) base.resize(read);
        for (const GameShaderUniform& x : u) {
            if (x.type == 0) continue;
            const GameDyn d = game_dyn_of(x.name);
            if (d == GameDyn::Count) continue;
            const int vec4s = std::clamp(x.vec4s, 0, 4);
            if (x.byteOff < 0 || static_cast<size_t>(x.byteOff) + static_cast<size_t>(vec4s) * 16 > whole) continue;
            // A shader may read a matrix's first rows only: those are still the placement's.
            const size_t left = base.size() - std::min(base.size(), static_cast<size_t>(x.byteOff));
            if (vec4s && left < 16) continue;
            dyn.push_back({static_cast<uint16_t>(x.byteOff), d, static_cast<uint8_t>(std::min<size_t>(static_cast<size_t>(vec4s), left / 16))});
        }
    };
    plan(c.vsUniforms, c.vsConstBuf, c.vsConsts, g.vsBase, g.vsDyn, constants_read(hv, c.vsDXBC));
    g.colourOff = -1;
    for (const GameShaderUniform& u : c.vsUniforms)
        if (u.type != 0 && u.name == "ModelColor") g.colourOff = u.byteOff;
    g.plant = castlemist::extract::plant_kind(c.vsDXBC, c.vsUniforms);
    g.swayOff = -1;
    for (const GameShaderUniform& u : c.vsUniforms)
        if (u.name == "VegPara" && u.byteOff >= 0 && static_cast<size_t>(u.byteOff) + 16 <= g.vsBase.size()) g.swayOff = u.byteOff;
    plan(c.psUniforms, c.psConstBuf, c.psConsts, g.psBase, g.psDyn, constants_read(hp, c.psDXBC));
    g.psOwn = per_instance(g.psDyn);
    if (!g.blend && g.vsBase.size() % 16 == 0 && !g.psOwn) {
        const auto [at, added] = many_.try_emplace(hv ^ (static_cast<uint64_t>(g.vsBase.size()) * 0x100000001B3ull));
        auto& [mv, ml] = at->second;
        std::vector<std::string> names;
        std::vector<D3D11_INPUT_ELEMENT_DESC> el;
        std::vector<std::pair<uint32_t, uint32_t>> own;   // the register, and its place in GameCopyValues
        for (const GameMatWorld::Dyn& d : g.vsDyn) {
            if (d.var > GameDyn::WorldView) continue;
            const size_t to = d.var == GameDyn::World ? offsetof(GameCopyValues, world)
                              : d.var == GameDyn::WorldView ? offsetof(GameCopyValues, worldView) : offsetof(GameCopyValues, wvp);
            for (uint32_t k = 0; k < d.vec4s; ++k) own.emplace_back(d.off / 16u + k, static_cast<uint32_t>(to / 16) + k);
        }
        if (g.colourOff >= 0 && static_cast<size_t>(g.colourOff) + 16 <= g.vsBase.size())
            own.emplace_back(static_cast<uint32_t>(g.colourOff) / 16u, static_cast<uint32_t>(offsetof(GameCopyValues, colour) / 16));
        g.allCopyValues = std::any_of(own.begin(), own.end(), [](const auto& o) { return o.second >= kShortCopyVec4s; });
        const bool whole = g.colourOff % 16 <= 0 && std::none_of(g.vsDyn.begin(), g.vsDyn.end(), [](const auto& d) { return d.off % 16; });
        if (added && whole && game_input_layout(c.vsDXBC, names, el))
            if (const std::vector<uint8_t> e = dxbc_patch::with_instances(c.vsDXBC, own, g.allCopyValues ? kCopyVec4s : kShortCopyVec4s);
                e.empty() || FAILED(dev->CreateVertexShader(e.data(), e.size(), nullptr, &mv)) ||
                FAILED(dev->CreateInputLayout(el.data(), static_cast<UINT>(el.size()), e.data(), e.size(), &ml)))
                mv.Reset();
        if (mv) {
            g.vsMany = mv.Get();
            g.ilMany = ml.Get();
        }
    }
    g.blintOff = -1;
    if (std::any_of(c.psUniforms.begin(), c.psUniforms.end(),
                    [](const GameShaderUniform& u) { return u.name == "BacklightColor"; })) {
        int last = 15;   // the material's own texture in the highest slot
        while (last > 0 && !g.texFile[last]) --last;
        for (const GameShaderUniform& u : c.psUniforms)
            if (u.name == "blint" && backlight_mask_slot(last) && g.texFile[last] && u.byteOff >= 0 &&
                static_cast<size_t>(u.byteOff) + sizeof(float) <= g.psBase.size()) {
                g.blintOff = u.byteOff;
                g.blintSlot = last;
                std::memcpy(&g.blintOwn, &g.psBase[static_cast<size_t>(u.byteOff)], sizeof g.blintOwn);
            }
    }
    {
        auto at = std::make_shared<std::vector<GameMatWorld::ConstAt>>();
        auto note = [&](const std::vector<GameShaderUniform>& u, decltype(GameMatWorld::ConstAt::in) in) {
            for (const GameShaderUniform& x : u)
                if (x.type != 0 && x.byteOff >= 0 && !castlemist::extract::is_engine_uniform(x.name))
                    at->push_back({castlemist::extract::constant_of_uniform(x.name), x.byteOff, in});
        };
        note(c.vsUniforms, GameMatWorld::ConstAt::Vs);
        note(c.psUniforms, GameMatWorld::ConstAt::Ps);
        note(c.vsSkinUniforms, GameMatWorld::ConstAt::VsSkin);
        g.constAt = std::move(at);
    }
    g.clipLook = clip_look(c, game);
    g.vsScroll.clear();
    g.psScroll.clear();
    const ModelMaterialCPU* src = nullptr;
    for (const auto& m : game.materials)
        if (m.index == c.index) {
            src = &m;
            game_uv_scrolls(c.vsUniforms, m.texTransforms, g.vsScroll);
            game_uv_scrolls(c.psUniforms, m.texTransforms, g.psScroll);
            break;
        }
    // The skinned feed (variant 1) for animated instances, map-game-look-plan.md
    // §8. Optional: a failure here leaves vsSkin null with skinWanted set, and
    // only the animated instances of the model fall back.
    g.skinWanted = !c.vsSkinDXBC.empty();
    if (g.skinWanted) {
        int off = -1, max = 0;
        for (const GameShaderUniform& u : c.vsSkinUniforms)
            if (u.name == "grbones" && u.type == 4) {   // mat4 grbones[255], regCount 1020
                off = u.byteOff;
                max = u.vec4s / 4;
            }
        const uint64_t hs = hash_bytes(c.vsSkinDXBC);
        bool skinOk = off >= 0 && max > 0;
        ID3D11VertexShader* sv = nullptr;
        ID3D11InputLayout* sil = nullptr;
        if (skinOk) {
            // Our vertices hold the normal and the tangents as floats; the shader's input stays the same otherwise.
            const uint64_t key = ~hs;
            ComPtr<ID3D11VertexShader>& v = vs_[key];
            const std::vector<uint8_t> edited = v ? std::vector<uint8_t>() : dxbc_patch::with_float_frame(c.vsSkinDXBC);
            const std::vector<uint8_t>& code = edited.empty() ? c.vsSkinDXBC : edited;
            if (!v && FAILED(dev->CreateVertexShader(code.data(), code.size(), nullptr, &v))) {
                vs_.erase(key);
                skinOk = false;
            } else {
                sv = v.Get();
            }
        }
        if (skinOk) {
            ComPtr<ID3D11InputLayout>& l = il_[hs];
            std::vector<std::string> names;
            std::vector<D3D11_INPUT_ELEMENT_DESC> el;
            if (!l && (!game_input_layout(c.vsSkinDXBC, names, el) ||
                       FAILED(dev->CreateInputLayout(el.data(), static_cast<UINT>(el.size()), c.vsSkinDXBC.data(),
                                                     c.vsSkinDXBC.size(), &l)))) {
                il_.erase(hs);
                skinOk = false;
            } else {
                sil = l.Get();
            }
        }
        if (skinOk) {
            plan(c.vsSkinUniforms, c.vsSkinConstBuf, c.vsSkinConsts, g.vsSkinBase, g.vsSkinDyn, SIZE_MAX);
            if (static_cast<size_t>(off) + static_cast<size_t>(max) * 64 <= g.vsSkinBase.size()) {
                g.vsSkin = sv;
                g.ilSkin = sil;
                g.bonesOff = off;
                g.bonesMax = max;
                g.vsSkinScroll.clear();
                if (src) game_uv_scrolls(c.vsSkinUniforms, src->texTransforms, g.vsSkinScroll);
            } else {
                g.vsSkinBase.clear();
                g.vsSkinDyn.clear();
            }
        }
    }
    g.ok = true;
    return true;
}

static void note_blended(GameModelWorld& gm) {
    gm.blended = !gm.lodSubs.empty() && std::any_of(gm.lodSubs[0].begin(), gm.lodSubs[0].end(), [&](const auto& s) { return gm.mats[s.mat].blend; });
}

/// Takes the parts @p hidden (ascending) out of every LOD.
static void leave_out(std::vector<std::vector<GameModelWorld::Sub>>& lodSubs, const std::vector<int>& hidden) {
    for (auto& subs : lodSubs)
        std::erase_if(subs, [&](const GameModelWorld::Sub& s) {
            return std::binary_search(hidden.begin(), hidden.end(), s.mesh);
        });
}

void WorldGamePass::build(ID3D11Device* dev, uint32_t m, const ModelPreview& preview, const GameVals& vals,
                          const std::vector<int>& hidden) {
    if (m >= models_.size()) return;
    GameModelWorld& gm = models_[m];
    if (gm.built || !gm.game) return;
    gm.built = true;
    gm.state = GameModelWorld::State::NoShader;
    const ModelPreview& game = *gm.game;

    // Materials by position, as the meshes name them and build_game_materials holds them.
    gm.mats.assign(std::max(preview.materials.size(), game.gameMaterials.size()), GameMatWorld{});
    for (size_t i = 0; i < game.gameMaterials.size(); ++i)
        build_mat(dev, game.gameMaterials[i], game, vals, gm.mats[i]);
    if (keepNormals_) {
        gm.normals.assign(gm.mats.size(), GameMatWorld{});
        for (size_t i = 0; i < game.gameMaterials.size(); ++i)
            if (gm.mats[i].ok && !gm.mats[i].blend && game.gameMaterials[i].normalPass)
                build_mat(dev, *game.gameMaterials[i].normalPass, game, vals, gm.normals[i]);
    }

    // Heat haze as a mesh only bends the picture behind it. Without that picture (global 6, world_actors.cpp) it came
    // out as a white box round the flame of a lit torch. Not drawn then, as in the model view's Full. Asked of the
    // load with the shaders: the map's own does not know what a shader reads.
    std::vector<bool> haze(game.gameMaterials.size());
    for (size_t i = 0; i < haze.size(); ++i) {
        const GameMaterial& c = game.gameMaterials[i];
        const auto m = std::find_if(game.materials.begin(), game.materials.end(), [&](const ModelMaterialCPU& x) { return x.index == c.index; });
        haze[i] = m != game.materials.end() && m->sceneDistortion && material_draws_nothing(*m) &&
                  std::none_of(c.samplers.begin(), c.samplers.end(), [](const GameSamplerCPU& s) { return s.global == 6; });
    }

    // Every mesh's vertices once; per LOD each mesh's index set, packed as
    // mesh_bake.cpp flatten packs them (LOD k = lodIndices[k - 1], clamped to
    // the sets the mesh has), so a LOD here is the Materials look's LOD.
    std::vector<GVertex> verts;
    std::vector<uint32_t> idx;
    std::vector<uint32_t> base;
    size_t maxLods = 1;
    for (const ModelMeshCPU& mesh : preview.meshes) {
        base.push_back(static_cast<uint32_t>(verts.size()));
        verts.insert(verts.end(), mesh.vertices.begin(), mesh.vertices.end());
        maxLods = std::max(maxLods, mesh.lodIndices.size() + 1);
    }
    maxLods = std::min<size_t>(maxLods, kGameMaxLods);
    bool allOk = true;
    gm.lodSubs.assign(maxLods, {});
    for (size_t lod = 0; lod < maxLods; ++lod) {
        for (size_t mi = 0; mi < preview.meshes.size(); ++mi) {
            const ModelMeshCPU& mesh = preview.meshes[mi];
            if (mesh.indices.empty() || mesh.vertices.empty()) continue;
            if (mesh.materialIndex >= preview.materials.size()) continue;   // a helper mesh with no material: not drawn
            if (mesh.materialIndex < haze.size() && haze[mesh.materialIndex]) continue;
            const std::vector<uint32_t>* src = &mesh.indices;
            if (lod > 0 && !mesh.lodIndices.empty()) src = &mesh.lodIndices[std::min(lod - 1, mesh.lodIndices.size() - 1)];
            GameModelWorld::Sub sub;
            sub.first = static_cast<uint32_t>(idx.size());
            sub.mat = mesh.materialIndex;
            sub.mesh = mesh.sourceIndex;
            sub.kind = game_mesh_skin_kind(mesh.hasSkin, mesh.fvf);
            if (sub.kind == GameSkinKind::Rigid) sub.bone = static_cast<int>(mesh.vertices[0].bidx[0]);
            for (uint32_t i : *src)
                if (i < mesh.vertices.size()) idx.push_back(base[mi] + i);
            sub.count = static_cast<uint32_t>(idx.size()) - sub.first;
            if (sub.count == 0) continue;
            if (sub.mat >= gm.mats.size() || !gm.mats[sub.mat].ok) allOk = false;
            gm.lodSubs[lod].push_back(sub);
        }
    }
    if (!allOk || gm.lodSubs.empty() || gm.lodSubs[0].empty()) {
        gm.mats.clear();
        gm.lodSubs.clear();
        ++failed_;
        return;
    }
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(GVertex));
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sd{verts.data(), 0, 0};
    bool bufOk = SUCCEEDED(dev->CreateBuffer(&bd, &sd, &gm.vb));
    bd.ByteWidth = static_cast<UINT>(idx.size() * sizeof(uint32_t));
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    sd.pSysMem = idx.data();
    bufOk = bufOk && SUCCEEDED(dev->CreateBuffer(&bd, &sd, &gm.ib));
    if (!bufOk) {
        gm.mats.clear();
        gm.lodSubs.clear();
        gm.vb.Reset();
        gm.ib.Reset();
        ++failed_;
        return;
    }
    gpuBytes_ += verts.size() * sizeof(GVertex) + idx.size() * sizeof(uint32_t);
    // Animated instances: the bones the Smooth meshes index (all four
    // components: the VS reads each, weight 0 or not) and their palettes.
    for (size_t mi = 0; mi < preview.meshes.size(); ++mi) {
        const ModelMeshCPU& mesh = preview.meshes[mi];
        if (mesh.indices.empty() || game_mesh_skin_kind(mesh.hasSkin, mesh.fvf) != GameSkinKind::Smooth) continue;
        if (mesh.materialIndex >= gm.mats.size()) continue;
        const GameMatWorld& x = gm.mats[mesh.materialIndex];
        if (!x.vsSkin) {
            if (x.skinWanted) gm.skinFailed = true;      // castlemist could not build it
            else gm.skinUnskinned = true;                // the AMAT has no variant 1: the client's fallback
            continue;
        }
        gm.bonesMax = gm.bonesMax ? std::min(gm.bonesMax, x.bonesMax) : x.bonesMax;
        for (const GVertex& v : mesh.vertices)
            for (uint32_t b : v.bidx) gm.maxBone = std::max(gm.maxBone, static_cast<int>(std::min<uint32_t>(b, 1u << 20)));
    }
    skinFailed_ += gm.skinFailed ? 1 : 0;
    skinUnskinned_ += gm.skinUnskinned ? 1 : 0;
    for (const GameMatWorld& x : gm.mats) gm.lightStandIn = gm.lightStandIn || (x.ok && x.lightStandIn);
    for (const GameModelWorld::Sub& s : gm.lodSubs[0]) lightStandIns_ += gm.mats[s.mat].lightStandIn ? 1 : 0;
    // Only a prop that will draw with its game shaders asks WorldView for frames
    // (a fallen-back prop scrolls, if at all, through the Materials path).
    for (const GameModelWorld::Sub& s : gm.lodSubs[0])
        scrolls_ = scrolls_ || !gm.mats[s.mat].vsScroll.empty() || !gm.mats[s.mat].psScroll.empty();
    gm.state = GameModelWorld::State::Waiting;   // until its textures settle (state())
    gm.game.reset();   // the CPU copy is not needed once built (the window keeps its own)
    if (!hidden.empty()) {
        gm.wholeSubs = gm.lodSubs;
        leave_out(gm.lodSubs, hidden);
    }
    note_blended(gm);
    ++built_;
}

void WorldGamePass::build_swap(uint32_t slot, uint32_t base, const ModelPreview& preview,
                               const castlemist::world::PropSwap& changes) {
    if (!needs_swap(slot, base)) return;
    GameModelWorld& gm = models_[slot];
    gm = models_[base];
    if (gm.state == GameModelWorld::State::NoShader) return;
    if (!gm.wholeSubs.empty()) gm.lodSubs = std::exchange(gm.wholeSubs, {});
    gm.state = GameModelWorld::State::Waiting;
    gm.texturesSettled = gm.normalsSettled = false;
    for (std::vector<GameMatWorld>* look : {&gm.mats, &gm.normals})
    for (size_t i = 0; i < look->size() && i < preview.materials.size(); ++i) {
        GameMatWorld& g = (*look)[i];
        if (g.blintOff >= 0)   // the base may hold it down for its own mask
            std::memcpy(&g.psBase[static_cast<size_t>(g.blintOff)], &g.blintOwn, sizeof g.blintOwn);
        for (int k = 0; k < 16; ++k) {
            const uint32_t own = g.texFile[k];
            const uint32_t to = castlemist::world::swapped_texture(preview.materials[i].blitSlots, own, changes.blit);
            if (to == own) continue;
            g.texFile[k] = to;
            g.ownFile[k] = own;
            g.viewsAt = UINT64_MAX;
        }
    }
    leave_out(gm.lodSubs, changes.hidden);
    if (changes.color != std::array<uint8_t, 4>{}) {
        const std::array<float, 4> c = castlemist::world::model_color(changes.color);
        for (std::vector<GameMatWorld>* look : {&gm.mats, &gm.normals})
        for (GameMatWorld& g : *look) {
            if (!g.constAt) continue;
            for (const GameMatWorld::ConstAt& at : *g.constAt) {
                std::vector<uint8_t>& to = at.in == GameMatWorld::ConstAt::Ps ? g.psBase
                                           : at.in == GameMatWorld::ConstAt::Vs ? g.vsBase : g.vsSkinBase;
                if (at.name != "modelcolor" || static_cast<size_t>(at.off) + sizeof c > to.size()) continue;
                std::memcpy(&to[static_cast<size_t>(at.off)], c.data(), sizeof c);
            }
        }
    }
    // A value is for one mesh: that mesh gets a material of its own, as others may share it.
    std::map<int, uint32_t> own;
    for (const castlemist::world::PropConstant& c : changes.constants) {
        const int mesh = static_cast<int>(c.mesh);
        if (!own.count(mesh)) {
            const auto s = std::find_if(gm.lodSubs[0].begin(), gm.lodSubs[0].end(), [&](const auto& x) { return x.mesh == mesh; });
            if (s == gm.lodSubs[0].end()) continue;
            own[mesh] = static_cast<uint32_t>(gm.mats.size());
            gm.mats.push_back(GameMatWorld(gm.mats[s->mat]));
            if (!gm.normals.empty()) gm.normals.push_back(GameMatWorld(gm.normals[s->mat]));
        }
        for (std::vector<GameMatWorld>* look : {&gm.mats, &gm.normals}) {
            if (own[mesh] >= look->size() || !(*look)[own[mesh]].constAt) continue;
            GameMatWorld& g = (*look)[own[mesh]];
            for (const GameMatWorld::ConstAt& at : *g.constAt) {
                std::vector<uint8_t>& to = at.in == GameMatWorld::ConstAt::Ps ? g.psBase
                                           : at.in == GameMatWorld::ConstAt::Vs ? g.vsBase : g.vsSkinBase;
                if (at.name != c.name || static_cast<size_t>(at.off) + sizeof c.value > to.size()) continue;
                std::memcpy(&to[static_cast<size_t>(at.off)], c.value, sizeof c.value);
                if (at.in == GameMatWorld::ConstAt::Ps && at.off == g.blintOff) g.blintOwn = c.value[0];
            }
        }
    }
    for (auto& subs : gm.lodSubs)
        for (GameModelWorld::Sub& s : subs)
            if (const auto it = own.find(s.mesh); it != own.end()) s.mat = it->second;
    note_blended(gm);
}

bool WorldGamePass::create_prepass(ID3D11Device* dev) {
    auto blob = [](const char* src, const char* entry, const char* target, ComPtr<ID3DBlob>& out) {
        return SUCCEEDED(compile_shader(src, entry, target, &out));
    };
    ComPtr<ID3DBlob> ov, nv, np, ng, lv, lp;
    if (!blob(world_shaders::kNormalStandIn, "PSNrmGloss", "ps_5_0", ng) ||
        FAILED(dev->CreatePixelShader(ng->GetBufferPointer(), ng->GetBufferSize(), nullptr, &nrmGlossPs_)))
        return false;
    if (!blob(shaders::kNormalGBuffer, "VSNrm", "vs_5_0", ov) || !blob(world_shaders::kNormalGBufferInst, "VSNrmInst", "vs_5_0", nv) || !blob(shaders::kNormalGBuffer, "PSNrm", "ps_5_0", np) ||
        !blob(shaders::kLightAccum, "VSFS", "vs_5_0", lv) || !blob(shaders::kLightAccum, "PSLight", "ps_5_0", lp))
        return false;
    // GVertex as VSNrm and VSNrmInst declare it (the model view's layout order): the tangent frame, unused, comes
    // before UV0 (the cutout's texture coordinate).
    const D3D11_INPUT_ELEMENT_DESC el[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TANGENT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"BITANGENT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    for (int cut = 0; cut < 2; ++cut) {
        CB cb{};
        cb.hasTex = cb.cutout = static_cast<float>(cut);
        const D3D11_BUFFER_DESC fixed{sizeof(CB), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
        const D3D11_SUBRESOURCE_DATA sd{&cb, 0, 0};
        if (FAILED(dev->CreateBuffer(&fixed, &sd, &nrmCb_[cut]))) return false;
    }
    bd.ByteWidth = 24 * sizeof(float);   // shRed, shGreen, shBlue, shSun, shSunColor, encParams
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &lightCb_))) return false;
    // Animated props (kNormalGBufferSkin): optional; without it their Smooth
    // submeshes lay their normals in bind pose.
    ComPtr<ID3DBlob> sv;
    const D3D11_INPUT_ELEMENT_DESC sel[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_UINT, 0, offsetof(GVertex, bidx), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(GVertex, bwt), D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    ComPtr<ID3DBlob> pv;   // optional too: plants then keep the light of their still shape
    const std::string plants = plant_normals_source();
    std::vector<D3D11_INPUT_ELEMENT_DESC> pel(std::begin(el), std::end(el));
    pel.push_back({"COLOR", 0, DXGI_FORMAT_B8G8R8A8_UNORM, 0, offsetof(GVertex, col), D3D11_INPUT_PER_VERTEX_DATA, 0});
    if (plants.empty() || !blob(plants.c_str(), "VSNrmInst", "vs_5_0", pv) ||
        FAILED(dev->CreateVertexShader(pv->GetBufferPointer(), pv->GetBufferSize(), nullptr, &nrmPlantVs_)) ||
        FAILED(dev->CreateInputLayout(pel.data(), 6, pv->GetBufferPointer(), pv->GetBufferSize(), &nrmPlantIl_)))
        nrmPlantVs_.Reset();
    if (!blob(world_shaders::kNormalGBufferSkin, "VSNrmSkin", "vs_5_0", sv) ||
        FAILED(dev->CreateVertexShader(sv->GetBufferPointer(), sv->GetBufferSize(), nullptr, &nrmSkinVs_)) ||
        FAILED(dev->CreateInputLayout(sel, 5, sv->GetBufferPointer(), sv->GetBufferSize(), &nrmSkinIl_))) {
        nrmSkinVs_.Reset();
        nrmSkinIl_.Reset();
    }
    return SUCCEEDED(dev->CreateVertexShader(ov->GetBufferPointer(), ov->GetBufferSize(), nullptr, &nrmVs_)) &&
           SUCCEEDED(dev->CreateInputLayout(el, 5, ov->GetBufferPointer(), ov->GetBufferSize(), &nrmIl_)) &&
           SUCCEEDED(dev->CreateVertexShader(nv->GetBufferPointer(), nv->GetBufferSize(), nullptr, &nrmInstVs_)) &&
           SUCCEEDED(dev->CreatePixelShader(np->GetBufferPointer(), np->GetBufferSize(), nullptr, &nrmPs_)) &&
           SUCCEEDED(dev->CreateVertexShader(lv->GetBufferPointer(), lv->GetBufferSize(), nullptr, &lightVs_)) &&
           SUCCEEDED(dev->CreatePixelShader(lp->GetBufferPointer(), lp->GetBufferSize(), nullptr, &lightPs_)) &&
           SUCCEEDED(dev->CreateInputLayout(el, 5, nv->GetBufferPointer(), nv->GetBufferSize(), &nrmInstIl_));
}

bool WorldGamePass::resize_prepass(ID3D11Device* dev, int w, int h) {
    nrmRtv_.Reset();
    nrmSrv_.Reset();
    lightRtv_.Reset();
    lightSrv_.Reset();
    lightValid_ = false;
    if (w <= 0 || h <= 0) return false;
    // As device.cpp's create_targets: RGBA8 normals, an RGBA16F light buffer.
    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(w);
    td.Height = static_cast<UINT>(h);
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> n, l;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &n)) ||
        FAILED(dev->CreateRenderTargetView(n.Get(), nullptr, &nrmRtv_)) ||
        FAILED(dev->CreateShaderResourceView(n.Get(), nullptr, &nrmSrv_)))
        return false;
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    return SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &l)) &&
           SUCCEEDED(dev->CreateRenderTargetView(l.Get(), nullptr, &lightRtv_)) &&
           SUCCEEDED(dev->CreateShaderResourceView(l.Get(), nullptr, &lightSrv_));
}

void WorldGamePass::light_prepass(ID3D11DeviceContext* ctx, const std::vector<PrepassInst>& insts,
                                  ID3D11DepthStencilView* dsv, ID3D11DepthStencilState* dss, ID3D11RasterizerState* rs,
                                  const TextureCache& tex, const GameVals& vals, int w, int h) {
    own_.begin(*this, frame_);
    own_.normals(insts, GameList::prepass_order(*this, insts, 1), 0);
    light_prepass(ctx, std::vector<const GameList*>{&own_}, dsv, dss, rs, tex, vals, w, h);
}

void WorldGamePass::light_prepass(ID3D11DeviceContext* ctx, const std::vector<const GameList*>& lists,
                                  ID3D11DepthStencilView* dsv, ID3D11DepthStencilState* dss, ID3D11RasterizerState* rs,
                                  const TextureCache& tex, const GameVals& vals, int w, int h) {
    lightValid_ = false;
    if (!nrmInstVs_ || !nrmRtv_ || !lightRtv_ || !dsv) return;
    plain_normals(ctx, lists, dsv, dss, rs, tex, w, h);
    accumulate(ctx, vals);
}

void WorldGamePass::plain_normals(ID3D11DeviceContext* ctx, const std::vector<PrepassInst>& insts, ID3D11DepthStencilView* dsv,
                                  ID3D11DepthStencilState* dss, ID3D11RasterizerState* rs, const TextureCache& tex, int w, int h,
                                  ID3D11RenderTargetView* onto) {
    own_.begin(*this, frame_);
    own_.normals(insts, GameList::prepass_order(*this, insts, 1), 0);
    plain_normals(ctx, std::vector<const GameList*>{&own_}, dsv, dss, rs, tex, w, h, onto);
}

void WorldGamePass::plain_normals(ID3D11DeviceContext* ctx, const std::vector<const GameList*>& lists, ID3D11DepthStencilView* dsv,
                                  ID3D11DepthStencilState* dss, ID3D11RasterizerState* rs, const TextureCache& tex, int w, int h,
                                  ID3D11RenderTargetView* onto) {
    lightValid_ = false;
    if (!nrmInstVs_ || !nrmRtv_ || !dsv) return;
    begin_normals(ctx, dsv, rs, w, h, onto);
    draw_normals(ctx, lists, dss, nrmPs_.Get(), tex);
}

bool WorldGamePass::has_normals(const GameModelWorld& gm, const GameModelWorld::Sub& s, bool posed) {
    if (!gm.normalsSettled || s.mat >= gm.normals.size() || !gm.normals[s.mat].ok) return false;
    return !posed || s.kind != GameSkinKind::Smooth || !gm.mats[s.mat].vsSkin || gm.normals[s.mat].vsSkin;
}

bool WorldGamePass::settle_normals(GameModelWorld& gm, const TextureCache& tex) {
    using State = TextureCache::State;
    if (gm.normalsSettled) return true;
    for (const GameMatWorld& g : gm.normals)
        for (int k = 0; g.ok && k < 16; ++k)
            if (g.texFile[k] && (tex.state(g.texFile[k]) == State::Unknown ||
                                 (g.ownFile[k] && tex.state(g.texFile[k]) == State::Failed && tex.state(g.ownFile[k]) == State::Unknown)))
                return false;
    for (GameMatWorld& g : gm.normals)
        for (int k = 0; g.ok && k < 16; ++k) {
            if (g.ownFile[k] && tex.state(g.texFile[k]) == State::Failed) g.texFile[k] = g.ownFile[k];
            if (g.texFile[k] && tex.state(g.texFile[k]) == State::Failed) g.ok = false;
        }
    return gm.normalsSettled = true;
}

void WorldGamePass::settle_normals(const std::vector<PrepassInst>& insts, const TextureCache& tex) {
    for (const PrepassInst& in : insts)
        if (!in.tiny && !in.of && in.m < models_.size()) settle_normals(models_[in.m], tex);
}

void WorldGamePass::own_normals(ID3D11DeviceContext* ctx, const std::vector<PrepassInst>& insts, ID3D11DepthStencilView* dsv,
                                ID3D11DepthStencilState* dss, ID3D11DepthStencilState* dssNoWrite, ID3D11RasterizerState* rs,
                                const TextureCache& tex, int w, int h, ID3D11RenderTargetView* onto) {
    using Normals = GameList::Normals;
    settle_normals(insts, tex);
    own_.begin(*this, frame_);
    own_.normals(insts, GameList::prepass_order(*this, insts, 1, Normals::Own), 0, Normals::Own);
    standIns_.begin(*this, frame_);
    standIns_.normals(insts, GameList::prepass_order(*this, insts, 1, Normals::StandIn), 0, Normals::StandIn);
    own_normals(ctx, std::vector<const GameList*>{&own_}, std::vector<const GameList*>{&standIns_}, dsv, dss, dssNoWrite, rs, tex, w, h, onto);
}

void WorldGamePass::own_normals(ID3D11DeviceContext* ctx, const std::vector<const GameList*>& own, const std::vector<const GameList*>& standIns,
                                ID3D11DepthStencilView* dsv, ID3D11DepthStencilState* dss, ID3D11DepthStencilState* dssNoWrite,
                                ID3D11RasterizerState* rs, const TextureCache& tex, int w, int h, ID3D11RenderTargetView* onto) {
    lightValid_ = false;
    ownNormalDraws_ = standInNormalDraws_ = 0;
    if (!nrmInstVs_ || !nrmRtv_ || !dsv) return;
    begin_normals(ctx, dsv, rs, w, h, onto);
    bind_common(ctx);
    ComPtr<ID3D11Device> dev;
    ctx->GetDevice(&dev);
    size_t tris = 0;
    ownNormalDraws_ = draw(dev.Get(), ctx, own, tex, dss, dssNoWrite, tris);
    ID3D11ShaderResourceView* none[16] = {};
    ctx->PSSetShaderResources(0, 16, none);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    standInNormalDraws_ = draw_normals(ctx, standIns, dss, nrmGlossPs_.Get(), tex);
}

void WorldGamePass::begin_normals(ID3D11DeviceContext* ctx, ID3D11DepthStencilView* dsv, ID3D11RasterizerState* rs, int w, int h,
                                  ID3D11RenderTargetView* onto) {
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
    // Pass 1: world normals of every drawn opaque submesh (lighting.cpp
    // render_scene_light_prepass), with the material's own prepass cutout.
    const float nclr[4] = {0.5f, 0.5f, 0.5f, 0.0f};
    if (!onto) {
        ctx->ClearRenderTargetView(nrmRtv_.Get(), nclr);
        ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
        onto = nrmRtv_.Get();
    }
    ctx->OMSetRenderTargets(1, &onto, dsv);
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(rs);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

void WorldGamePass::accumulate(ID3D11DeviceContext* ctx, const GameVals& vals) {
    ID3D11ShaderResourceView* none = nullptr;
    // Pass 2: the env rig's SH diffuse per pixel (kLightAccum) into the light buffer.
    float sh[24] = {};
    auto put = [&](int i, const char* n) {
        auto it = vals.find(n);
        if (it == vals.end()) return;
        for (size_t k = 0; k < 4 && k < it->second.size(); ++k) sh[i * 4 + static_cast<int>(k)] = it->second[k];
    };
    put(0, "shRed");
    put(1, "shGreen");
    put(2, "shBlue");
    put(3, "shSun");
    put(4, "shSunColor");
    sh[20] = light_encode();
    D3D11_MAPPED_SUBRESOURCE lms;
    if (SUCCEEDED(ctx->Map(lightCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &lms))) {
        std::memcpy(lms.pData, sh, sizeof sh);
        ++lightWrites_;
        ctx->Unmap(lightCb_.Get(), 0);
    }
    counts.writes = lightWrites_ + consts_.writes;
    ctx->OMSetRenderTargets(1, lightRtv_.GetAddressOf(), nullptr);
    ctx->IASetInputLayout(nullptr);
    ctx->VSSetShader(lightVs_.Get(), nullptr, 0);
    ctx->PSSetShader(lightPs_.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, lightCb_.GetAddressOf());
    ctx->PSSetShaderResources(0, 1, nrmSrv_.GetAddressOf());
    ctx->Draw(3, 0);
    ctx->PSSetShaderResources(0, 1, &none);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    lightValid_ = true;
}

bool WorldGamePass::can_animate(uint32_t m, size_t bones) const {
    if (m >= models_.size() || models_[m].state != GameModelWorld::State::Ready) return false;
    const GameModelWorld& gm = models_[m];
    if (gm.skinFailed) return false;
    if (gm.maxBone < 0) return true;   // no Smooth submesh on a skinned VS
    const size_t usable = std::min(bones, static_cast<size_t>(std::max(gm.bonesMax, 0)));
    return static_cast<size_t>(gm.maxBone) < usable;
}

bool WorldGamePass::poses_in_groups(uint32_t m, int lod) const {
    const std::vector<GameModelWorld::Sub>* subs = subs_at(m, lod);
    if (!subs) return false;
    for (const GameModelWorld::Sub& s : *subs) {
        const GameMatWorld& g = models_[m].mats[s.mat];
        if (!g.blend && s.kind == GameSkinKind::Smooth && g.vsSkin) return false;
    }
    return true;
}

bool WorldGamePass::has_blended(uint32_t m) const { return m < models_.size() && models_[m].blended; }

const std::vector<GameModelWorld::Sub>* WorldGamePass::subs_at(uint32_t m, int lod) const {
    if (m >= models_.size() || models_[m].state != GameModelWorld::State::Ready || models_[m].lodSubs.empty())
        return nullptr;
    const auto& l = models_[m].lodSubs;
    return &l[static_cast<size_t>(std::clamp(lod, 0, static_cast<int>(l.size()) - 1))];
}

int WorldGamePass::lod_count(uint32_t m) const {
    return m < models_.size() ? static_cast<int>(models_[m].lodSubs.size()) : 0;
}

int WorldGamePass::draws_per_instance(uint32_t m, int lod) const {
    const std::vector<GameModelWorld::Sub>* subs = subs_at(m, lod);
    return subs ? static_cast<int>(subs->size()) : 0;
}

void WorldGamePass::fill_cb(uint8_t* p, const GameFrame& f, const float inst[3][16], const std::vector<uint8_t>& base,
                            const std::vector<GameMatWorld::Dyn>& dyn, const std::vector<GameUvScroll>& scroll, int colourOff, uint32_t tint) {
    std::memcpy(p, base.data(), base.size());
    for (const GameMatWorld::Dyn& d : dyn) {
        if (!f.sets(d.var)) continue;   // as built
        const int v = static_cast<int>(d.var);
        const float* src = v <= static_cast<int>(GameDyn::WorldView) ? inst[v] : f.v[v];
        std::memcpy(p + d.off, src, static_cast<size_t>(d.vec4s) * 16);
    }
    if (tint && colourOff >= 0 && static_cast<size_t>(colourOff) + 12 <= base.size()) {   // alpha stays the base's
        const float c[3] = {static_cast<float>(tint & 255) / 255.0f, static_cast<float>((tint >> 8) & 255) / 255.0f,
                            static_cast<float>((tint >> 16) & 255) / 255.0f};
        std::memcpy(p + colourOff, c, sizeof c);
    }
    for (const GameUvScroll& s : scroll) {
        if (static_cast<size_t>(s.byteOff) + 16 > base.size()) continue;
        float r[6];
        castlemist::world::tex_transform_rows(s.motion, f.seconds / static_cast<double>(f.scrollUnitSeconds), r);
        std::memcpy(p + s.byteOff, r + s.axis * 3, 12);   // .w keeps the base's
    }
}

void WorldGamePass::bind_common(ID3D11DeviceContext* ctx) {
    ID3D11SamplerState* ss[16];
    for (auto& s : ss) s = sampler_.Get();
    ctx->PSSetSamplers(0, 16, ss);
    wrapBound_ = 0;
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

void WorldGamePass::build_water(ID3D11Device* dev, const GameMaterial& c, const std::vector<uint32_t>& texFileIds,
                                const GameWaterMesh& mesh, const GameVals& vals) {
    GameModelWorld& gm = water_;
    if (gm.built) return;
    gm.built = true;
    gm.state = GameModelWorld::State::NoShader;
    gm.stride = sizeof(GameWaterVtx);
    auto fail = [&]() {
        gm.mats.clear();
        gm.lodSubs.clear();
        gm.vb.Reset();
        gm.ib.Reset();
        waterIl_.Reset();
    };
    if (mesh.verts.empty() || mesh.indices.empty()) return fail();
    // The water VS reads POSITION, NORMAL and COLOR (only COLOR.w); the
    // generic game layout has no byte COLOR, so the water has its own.
    std::vector<std::string> names;
    std::vector<D3D11_INPUT_ELEMENT_DESC> el;
    if (!game_input_layout(c.vsDXBC, names, el)) return fail();
    std::vector<D3D11_INPUT_ELEMENT_DESC> wl;
    for (const D3D11_INPUT_ELEMENT_DESC& e : el) {
        D3D11_INPUT_ELEMENT_DESC d = e;
        d.InputSlot = 0;
        d.InputSlotClass = D3D11_INPUT_PER_VERTEX_DATA;
        d.InstanceDataStepRate = 0;
        const std::string sem = e.SemanticName ? e.SemanticName : "";
        if (sem == "POSITION" && e.SemanticIndex == 0) {
            d.Format = DXGI_FORMAT_R32G32B32_FLOAT;
            d.AlignedByteOffset = offsetof(GameWaterVtx, px);
        } else if (sem == "NORMAL" && e.SemanticIndex == 0) {
            d.Format = DXGI_FORMAT_R32G32B32_FLOAT;
            d.AlignedByteOffset = offsetof(GameWaterVtx, nx);
        } else if (sem == "COLOR" && e.SemanticIndex == 0) {
            d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            d.AlignedByteOffset = offsetof(GameWaterVtx, rgba);
        } else {
            return fail();
        }
        wl.push_back(d);
    }
    if (wl.empty() || FAILED(dev->CreateInputLayout(wl.data(), static_cast<UINT>(wl.size()), c.vsDXBC.data(),
                                                    c.vsDXBC.size(), &waterIl_)))
        return fail();
    ModelPreview texList;
    texList.textures.resize(texFileIds.size());
    for (size_t j = 0; j < texFileIds.size(); ++j) texList.textures[j].fileId = texFileIds[j];
    GameMaterial one = c;
    one.index = 0;
    gm.mats.assign(1, GameMatWorld{});
    GameMatWorld& g = gm.mats[0];
    if (!build_mat(dev, one, texList, vals, g)) return fail();
    g.il = waterIl_.Get();
    for (const GameSamplerCPU& s : c.samplers) {
        if (s.slot < 0 || s.slot >= 16) continue;
        const int8_t role = s.engineRole == 35 ? 5 : s.engineRole == 36 ? 6 : s.engineRole == 46 ? 7 : 0;
        if (!role) continue;
        g.texFile[s.slot] = 0;
        g.global[s.slot] = role;
    }
    auto find = [](const std::vector<GameShaderUniform>& us, const char* n, size_t size) {
        for (const GameShaderUniform& x : us)
            if (x.type != 0 && x.name == n && x.byteOff >= 0 && static_cast<size_t>(x.byteOff) + 16 <= size)
                return x.byteOff;
        return -1;
    };
    const char* vsNames[3] = {"wtrprmv", "wtrprmd", "wtrprme"};
    const char* psNames[5] = {"wtrprmp", "wtrclrs", "wtrclrd", "wtrclrp", "BlurryWater"};
    for (int k = 0; k < 3; ++k) waterVsOff_[k] = find(c.vsUniforms, vsNames[k], g.vsBase.size());
    for (int k = 0; k < 5; ++k) waterPsOff_[k] = find(c.psUniforms, psNames[k], g.psBase.size());

    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.ByteWidth = static_cast<UINT>(mesh.verts.size() * sizeof(GameWaterVtx));
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sd{mesh.verts.data(), 0, 0};
    if (FAILED(dev->CreateBuffer(&bd, &sd, &gm.vb))) return fail();
    bd.ByteWidth = static_cast<UINT>(mesh.indices.size() * sizeof(uint32_t));
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    sd.pSysMem = mesh.indices.data();
    if (FAILED(dev->CreateBuffer(&bd, &sd, &gm.ib))) return fail();
    gm.lodSubs.assign(1, {GameModelWorld::Sub{0, static_cast<uint32_t>(mesh.indices.size()), 0}});
    waterBytes_ = mesh.verts.size() * sizeof(GameWaterVtx) + mesh.indices.size() * sizeof(uint32_t);
    waterBoxes_ = game_water_boxes(mesh);
    gm.state = GameModelWorld::State::Waiting;
}

GameModelWorld::State WorldGamePass::water_state(const TextureCache& tex) {
    if (!water_.built) return GameModelWorld::State::NoData;
    if (water_.state == GameModelWorld::State::NoShader) return water_.state;
    return settle(water_, tex);
}

int WorldGamePass::draw_water(ID3D11Device* dev, ID3D11DeviceContext* ctx, const GameFrame& f,
                              const GameWaterUniforms& u, ID3D11ShaderResourceView* sceneDepth,
                              ID3D11ShaderResourceView* sceneColour, ID3D11ShaderResourceView* reflection,
                              const TextureCache& tex, ID3D11DepthStencilState* dss,
                              ID3D11DepthStencilState* dssNoWrite, size_t& tris) {
    if (water_.state != GameModelWorld::State::Ready || water_.mats.empty() || water_.lodSubs.empty()) return 0;
    const GameMatWorld& g = water_.mats[0];
    const GameFrame keep = frame_;
    frame_ = f;
    own_.begin(*this, f);
    own_.set_instance(identity());
    std::vector<uint8_t> vb = g.vsBase, pb = g.psBase;
    const float* vsv[3] = {u.prmv, u.prmd, u.prme};
    const float* psv[5] = {u.prmp, u.clrs, u.clrd, u.clrp, u.blurry};
    for (int k = 0; k < 3; ++k)
        if (waterVsOff_[k] >= 0) std::memcpy(vb.data() + waterVsOff_[k], vsv[k], 16);
    for (int k = 0; k < 5; ++k)
        if (waterPsOff_[k] >= 0) std::memcpy(pb.data() + waterPsOff_[k], psv[k], 16);
    uint32_t vsAt, psAt;
    fill_cb(own_.room_.room(vb.size(), vsAt), f, own_.inst_, vb, g.vsDyn, g.vsScroll);
    fill_cb(own_.room_.room(pb.size(), psAt), f, own_.inst_, pb, g.psDyn, g.psScroll);
    engine_[0] = sceneDepth;
    engine_[1] = sceneColour;
    engine_[2] = reflection;
    bind_common(ctx);
    ctx->IASetInputLayout(g.il);
    ctx->VSSetShader(g.vs, nullptr, 0);
    ctx->PSSetShader(g.ps, nullptr, 0);
    consts_.send(dev, ctx, {&own_.room_}, plain_);
    consts_.bind(dev, ctx, FrameConsts::To::Vs, 0, 0, vsAt, vb.size());
    consts_.bind(dev, ctx, FrameConsts::To::Ps, 0, 0, psAt, pb.size());
    counts.writes = lightWrites_ + consts_.writes;
    ID3D11ShaderResourceView* srv[16];
    textures_of(g, tex, srv);
    ctx->PSSetShaderResources(0, 16, srv);
    set_samplers(ctx, g);
    for (int k = 0; k < 16; ++k)
        if (g.global[k] >= 5 && g.global[k] <= 7) ctx->PSSetSamplers(static_cast<UINT>(k), 1, clamp_.GetAddressOf());
    const UINT stride = water_.stride, offset = 0;
    ctx->IASetVertexBuffers(0, 1, water_.vb.GetAddressOf(), &stride, &offset);
    ctx->IASetIndexBuffer(water_.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
    ctx->OMSetBlendState(g.blend ? g.blend : g.opaqueBlend, nullptr, 0xffffffff);
    ctx->OMSetDepthStencilState(g.depthWrite ? dss : dssNoWrite, 0);
    const GameModelWorld::Sub& s = water_.lodSubs[0][0];
    ++counts.draws;
    ++counts.binds;
    ctx->DrawIndexed(s.count, s.first, 0);
    tris += s.count / 3;
    engine_[0] = engine_[1] = engine_[2] = nullptr;
    ID3D11ShaderResourceView* none[16] = {};
    ctx->PSSetShaderResources(0, 16, none);
    bind_common(ctx);   // the shared sampler back on every slot
    frame_ = keep;
    return 1;
}

float WorldGamePass::light_encode() { return kLightBufferEncode; }

} // namespace castlemist::render
