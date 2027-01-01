/// @file
/// @brief The Shader view's debug tools that ask the game's own pixel shader: the normal-map
///        and world-normal views (ColorBy::NormalMap / WorldNormal) and the movable alpha
///        cutoff (castlemist/render/model_renderer.h).
///
/// Both run the material's own shader with a small edit (dxbc_patch.h), so the UV sets, the
/// scrolling and the cutout are the game's, not a second guess at them. Nothing here is made
/// until it is first used, and nothing touches the model or its textures.

#include "detail/state.h"

#include "detail/shaders.h"

#include "castlemist/extract/shader_recipe.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace castlemist::render {

namespace {

ComPtr<ID3DBlob> compile(const char* entry, const char* target) {
    ComPtr<ID3DBlob> b, err;
    if (FAILED(D3DCompile(shaders::kNormalView, std::strlen(shaders::kNormalView), nullptr, nullptr, nullptr, entry, target,
                          0, 0, &b, &err))) {
        std::fprintf(stderr, "normal view: %s: %s\n", entry,
                     err ? static_cast<const char*>(err->GetBufferPointer()) : "does not compile");
        return {};
    }
    return b;
}

/// Submesh @p s as the normal views see it: its game material when that can be drawn.
GameMatGPU* game_mat(const SubMesh& s) {
    return s.matIndex < g_game_mats.size() && g_game_mats[s.matIndex].ok ? &g_game_mats[s.matIndex] : nullptr;
}
const MaterialGPU* plain_mat(const SubMesh& s) { return s.matIndex < g_mats.size() ? &g_mats[s.matIndex] : nullptr; }

/// The game shader of @p g writing its normal map, or null (then PSNormalMap draws it).
ID3D11PixelShader* normal_ps(GameMatGPU& g) {
    const int v = cutoff_moved(g) ? 1 : 0;
    if (!g.normalTried[v]) {
        g.normalTried[v] = true;
        const std::vector<uint8_t> b = dxbc_patch::with_sample_output(v ? g.cutBytes : g.psBytes, g.normalSlot);
        if (!b.empty()) g_dev->CreatePixelShader(b.data(), b.size(), nullptr, &g.normalPs[v]);
    }
    return g.normalPs[v].Get();
}

enum class Surface { Map, Grey, Hidden };
/// What the normal views draw for @p s: its normal map, grey (it has none), or nothing (a
/// see-through surface without one, a glow or a decal, which would only hide what is behind it).
Surface surface_of(const SubMesh& s) {
    const GameMatGPU* g = game_mat(s);
    const MaterialGPU* m = plain_mat(s);
    if (!m && !g_mats.empty()) return Surface::Hidden;   // an editor helper, as in the other views
    if (g ? g->normalSlot >= 0 : (m && m->srvNormal)) return Surface::Map;
    return (g ? g->blend != nullptr : (m && (m->isEffect || m->blend))) ? Surface::Hidden : Surface::Grey;
}

void upload(const CB& cb) {
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(g_ctx->Map(g_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
    std::memcpy(ms.pData, &cb, sizeof cb);
    g_ctx->Unmap(g_cb.Get(), 0);
}

}  // namespace

bool copy_depth() {
    ComPtr<ID3D11Resource> depth;
    ComPtr<ID3D11Texture2D> tex;
    if (!g_dsv) return false;
    g_dsv->GetResource(&depth);
    if (FAILED(depth.As(&tex))) return false;
    D3D11_TEXTURE2D_DESC want{}, have{};
    tex->GetDesc(&want);
    if (g_nvDepth) g_nvDepth->GetDesc(&have);
    if (!g_nvDepth || have.Width != want.Width || have.Height != want.Height) {
        g_nvDepth.Reset();
        g_nvDepthSRV.Reset();
        want.Format = DXGI_FORMAT_R24G8_TYPELESS;   // D24_UNORM_S8_UINT's family
        want.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
        vd.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
        vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        vd.Texture2D.MipLevels = 1;
        if (FAILED(g_dev->CreateTexture2D(&want, nullptr, &g_nvDepth)) ||
            FAILED(g_dev->CreateShaderResourceView(g_nvDepth.Get(), &vd, &g_nvDepthSRV)))
            return false;
    }
    g_ctx->CopyResource(g_nvDepth.Get(), tex.Get());
    return true;
}

void restore_depth() {
    ComPtr<ID3D11Resource> depth;
    if (!g_dsv || !g_nvDepth) return;
    g_dsv->GetResource(&depth);
    g_ctx->CopyResource(depth.Get(), g_nvDepth.Get());
}

namespace {

ID3D11Buffer* skinned_vertices() {
    if (g_skin_ok && g_vb_skinned && rig_posed() && cpu_skin_into(g_vb_skinned.Get())) return g_vb_skinned.Get();
    return g_vb.Get();
}

void bind_mesh(ID3D11Buffer* vb) {
    UINT stride = sizeof(GVertex), off = 0;
    g_ctx->IASetVertexBuffers(0, 1, &vb, &stride, &off);
    g_ctx->IASetIndexBuffer(g_ib.Get(), DXGI_FORMAT_R32_UINT, 0);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

}  // namespace

void prepare_debug_shaders(const GameMaterial& c, GameMatGPU& g) {
    g.psBytes = c.psDXBC;
    // Only a texture of the model's own counts: a slot the game fills while it runs (a character's
    // skin, the light buffer) holds a stand-in here.
    uint32_t own = 0;
    for (const GameSamplerCPU& s : c.samplers) {
        if (s.global != 0 || s.gameTex < 0 || s.slot < 0 || s.slot >= 16 || !g.srv[s.slot]) continue;
        own |= 1u << s.slot;
        if (g.normalSlot < 0 && s.role == "normal") g.normalSlot = s.slot;
    }
    // A shader that is given a normal map and never reads it draws grey, and the legend says so.
    if (g.normalSlot >= 0)
        if (const dxbc::Program p = dxbc::decode(c.psDXBC); dxbc_patch::detail::plain_ps(p) && dxbc_patch::first_sample(p, g.normalSlot) < 0)
            g.normalSlot = -1;
    if (!c.recipe) return;
    const extract::ShaderRecipe& r = *c.recipe;
    // The recipe lists the colour shader's discards first, in the shader's order.
    int n = 0;
    for (const extract::RecipeDiscard& d : r.discard) {
        if (d.pass != "colour") break;
        const int at = n++;
        if (d.kind != "texture" && d.kind != "mixed") continue;
        g.hasCutout = true;
        if (!g.cutBytes.empty() || d.kind != "texture" || !d.hasThreshold || d.guarded || d.compare.size() < 2 ||
            d.compare[1] != '<' || d.slot < 0 || d.slot >= 16 || !(own & (1u << d.slot)) || !(d.threshold > 0.0 && d.threshold < 1.0))
            continue;
        const dxbc_patch::Cutout cut{at, d.slot, d.channel};
        g.cutBytes = dxbc_patch::with_cutoff(c.psDXBC, cut);
        if (g.cutBytes.empty()) continue;
        g.cut = cut;
        g.cutOwn = static_cast<float>(d.threshold);
    }
}

bool cutoff_moved(const GameMatGPU& g) { return g.ok && g_alpha_cutoff >= 0.0f && !g.cutBytes.empty(); }

ID3D11PixelShader* game_ps(GameMatGPU& g) {
    if (!cutoff_moved(g)) return g.ps.Get();
    if (!g.cutTried) {
        g.cutTried = true;
        g_dev->CreatePixelShader(g.cutBytes.data(), g.cutBytes.size(), nullptr, &g.cutPs);
    }
    return g.cutPs ? g.cutPs.Get() : g.ps.Get();
}

void bind_cutoff() {
    if (g_alpha_cutoff < 0.0f) return;
    if (!g_cutCB) {
        D3D11_BUFFER_DESC d{};
        d.ByteWidth = 16;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(g_dev->CreateBuffer(&d, nullptr, &g_cutCB))) return;
    }
    const float v[4] = {g_alpha_cutoff, 0, 0, 0};
    g_ctx->UpdateSubresource(g_cutCB.Get(), 0, nullptr, v, 0, 0);
    ID3D11Buffer* b[] = {g_cutCB.Get()};
    g_ctx->PSSetConstantBuffers(dxbc_patch::kCutoffRegister, 1, b);
}

CutoffState alpha_cutoff_state() {
    if (!g_game_any_ok) return CutoffState::NoShaders;
    bool cutout = false;
    for (const SubMesh& s : g_subs) {
        const GameMatGPU* g = game_mat(s);
        if (g && !g->cutBytes.empty()) return CutoffState::Ok;
        cutout = cutout || (g && g->hasCutout);
    }
    return cutout ? CutoffState::Fixed : CutoffState::NoCutout;
}

void set_alpha_cutoff(float value) { g_alpha_cutoff = value < 0.0f ? -1.0f : std::min(value, 1.0f); }
float alpha_cutoff() { return g_alpha_cutoff; }

float alpha_cutoff_own() {
    for (const SubMesh& s : g_subs)
        if (const GameMatGPU* g = game_mat(s); g && !g->cutBytes.empty()) return g->cutOwn;
    return 0.25f;
}

bool normal_view_drawable() {
    if (!g_nv_tried && g_dev) {
        g_nv_tried = true;
        ++g_color_by_serial;   // the legend says whether the view is available
        const ComPtr<ID3DBlob> vs = compile("VSNormal", "vs_5_0"), map = compile("PSNormalMap", "ps_5_0"),
                               world = compile("PSWorldNormal", "ps_5_0");
        if (vs && map && world) {
            g_dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g_nvVs);
            g_dev->CreatePixelShader(map->GetBufferPointer(), map->GetBufferSize(), nullptr, &g_nvMapPs);
            g_dev->CreatePixelShader(world->GetBufferPointer(), world->GetBufferSize(), nullptr, &g_nvWorldPs);
        }
    }
    return g_nvVs && g_nvMapPs && g_nvWorldPs;
}

void draw_normal_maps(ID3D11Buffer* vbUse, const Mat4& model, const Mat4& mvp) {
    const float bf[4] = {0, 0, 0, 0};
    bind_mesh(vbUse);
    bind_game_samplers(nullptr);
    g_ctx->OMSetDepthStencilState(g_dss.Get(), 0);
    g_ctx->OMSetBlendState(g_blendOpaque.Get(), bf, 0xffffffff);
    bind_cutoff();
    for (const SubMesh& s : g_subs) {
        if (!s.drawn() || s.indexCount == 0 || surface_of(s) == Surface::Hidden) continue;
        GameMatGPU* g = game_mat(s);
        if (ID3D11PixelShader* ps = g ? normal_ps(*g) : nullptr) {
            ID3D11ShaderResourceView* srvs[16];
            for (int i = 0; i < 16; ++i) srvs[i] = g->srv[i].Get();
            g_ctx->IASetInputLayout(g->layout.Get());
            g_ctx->VSSetShader(g->vs.Get(), nullptr, 0);
            g_ctx->PSSetShader(ps, nullptr, 0);
            g_ctx->VSSetConstantBuffers(0, 1, g->vcb.GetAddressOf());
            g_ctx->PSSetConstantBuffers(0, 1, g->pcb.GetAddressOf());
            g_ctx->PSSetShaderResources(0, 16, srvs);
            bind_game_samplers(g);
        } else {
            const MaterialGPU* m = plain_mat(s);
            CB cb{};
            cb.model = model;
            cb.mvp = mvp;
            cb.hasTex = m && m->srv ? 1.0f : 0.0f;
            cb.cutout = m && m->cutout ? 1.0f : 0.0f;
            cb.hasNormal = m && m->srvNormal ? 1.0f : 0.0f;
            upload(cb);
            ID3D11ShaderResourceView* srvs[2] = {m ? m->srv.Get() : nullptr, m ? m->srvNormal.Get() : nullptr};
            g_ctx->IASetInputLayout(g_il.Get());
            g_ctx->VSSetShader(g_nvVs.Get(), nullptr, 0);
            g_ctx->PSSetShader(g_nvMapPs.Get(), nullptr, 0);
            g_ctx->VSSetConstantBuffers(0, 1, g_cb.GetAddressOf());
            g_ctx->PSSetConstantBuffers(0, 1, g_cb.GetAddressOf());
            g_ctx->PSSetShaderResources(0, 2, srvs);
            bind_game_samplers(nullptr);
        }
        // Of a double-sided surface the same copy as the material pass keeps, in both passes here.
        draw_game_geometry(s, g ? g->passFlags : 0);
    }
    ID3D11ShaderResourceView* none[16] = {};
    g_ctx->PSSetShaderResources(0, 16, none);
}

void render_normal_view(const Mat4& view, const Mat4& proj) {
    if (!g_vb || !g_ib) return;
    ID3D11Buffer* vb = skinned_vertices();
    const bool world = g_color_by == ColorBy::WorldNormal && g_nrmRTV && g_nrmSRV;
    ComPtr<ID3D11RenderTargetView> shown;
    ComPtr<ID3D11DepthStencilView> depth;
    g_ctx->OMGetRenderTargets(1, &shown, &depth);
    if (world) {   // the normal maps go to the light pre-pass's buffer, unused in this view
        const float none[4] = {0, 0, 0, 0};
        g_ctx->ClearRenderTargetView(g_nrmRTV.Get(), none);
        g_ctx->OMSetRenderTargets(1, g_nrmRTV.GetAddressOf(), depth.Get());
    }
    render_game_normals(vb);
    if (world) {
        const bool ok = copy_depth();
        g_ctx->OMSetRenderTargets(1, shown.GetAddressOf(), depth.Get());
        g_ctx->ClearDepthStencilView(depth.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        if (ok) {
            bind_mesh(vb);
            g_ctx->IASetInputLayout(g_il.Get());
            g_ctx->VSSetShader(g_nvVs.Get(), nullptr, 0);
            g_ctx->PSSetShader(g_nvWorldPs.Get(), nullptr, 0);
            g_ctx->VSSetConstantBuffers(0, 1, g_cb.GetAddressOf());
            ID3D11ShaderResourceView* srvs[2] = {g_nrmSRV.Get(), g_nvDepthSRV.Get()};
            g_ctx->PSSetShaderResources(0, 2, srvs);
            for_each_lod_copy([&](int) {
                CB cb{};
                cb.model = model_matrix();
                cb.mvp = mul(cb.model, mul(view, proj));
                upload(cb);
                for (const SubMesh& s : g_subs) {
                    if (!s.drawn() || s.indexCount == 0 || surface_of(s) == Surface::Hidden) continue;
                    const GameMatGPU* g = game_mat(s);
                    draw_game_geometry(s, g ? g->passFlags : 0);
                }
            });
            ID3D11ShaderResourceView* none[2] = {};
            g_ctx->PSSetShaderResources(0, 2, none);
        }
    }
    g_ctx->RSSetState(g_rsSolid.Get());
}

std::vector<ColorByRow> normal_view_legend(size_t max_rows) {
    std::vector<uint32_t> map, grey, hidden;
    for (const SubMesh& s : g_subs) {
        if (!s.drawn() || s.indexCount == 0) continue;
        const Surface k = surface_of(s);
        std::vector<uint32_t>& to = k == Surface::Map ? map : k == Surface::Grey ? grey : hidden;
        if (std::find(to.begin(), to.end(), s.matIndex) == to.end()) to.push_back(s.matIndex);
    }
    const auto names = [](std::vector<uint32_t> v) {
        std::sort(v.begin(), v.end());
        std::string t = v.size() == 1 ? "material " : "materials ";
        for (size_t i = 0; i < v.size(); ++i) t += (i ? ", " : "") + std::to_string(v[i]);
        return t;
    };
    std::vector<ColorByRow> out;
    const auto row = [&](uint8_t r, uint8_t g, uint8_t b, bool swatch, std::string text) {
        if (out.size() < max_rows) out.push_back({static_cast<uint32_t>(out.size()), r, g, b, swatch, std::move(text)});
    };
    if (g_color_by == ColorBy::WorldNormal) {
        row(128, 128, 255, true, "faces up (model axes)");
        row(128, 128, 0, true, "faces down");
        row(255, 128, 128, true, "faces +X");
        row(128, 255, 128, true, "faces +Y");
        if (!grey.empty()) row(0, 0, 0, false, "No normal map: " + names(grey));
    } else {
        if (!map.empty()) row(128, 128, 255, true, "flat spot of a normal map");
        if (!grey.empty()) row(89, 89, 89, true, "no normal map: " + names(grey));
    }
    if (map.empty()) row(0, 0, 0, false, "This model has no normal map");
    if (!hidden.empty()) row(0, 0, 0, false, "Not drawn (see-through): " + names(hidden));
    return out;
}

}  // namespace castlemist::render
