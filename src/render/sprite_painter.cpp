/// @file
/// @brief Sprites on Direct3D 11 (sprite_painter.h).

#include "sprite_painter.h"

#include "detail/game_uniforms.h"
#include "detail/shaders.h"
#include "world_materials.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <optional>

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {
struct Code {
    ComPtr<ID3DBlob> vs, ps, straight, soft, softStraight;
};
/// Compiled once: a view has several painters, and the walker's makes its first step while the picture moves.
const Code& compiled() {
    static const Code code = [] {
        const char* src = shaders::kParticle;
        const D3D_SHADER_MACRO hard[] = {{"NO_SOFT", "1"}, {nullptr, nullptr}};
        const auto one = [&](const char* entry, const char* target, const D3D_SHADER_MACRO* how) {
            ComPtr<ID3DBlob> out, err;
            return SUCCEEDED(D3DCompile(src, std::strlen(src), "sprites", how, nullptr, entry, target, 0, 0, &out, &err)) ? out : nullptr;
        };
        return Code{one("VSPart", "vs_5_0", hard), one("PSPart", "ps_5_0", hard), one("PSPartStraight", "ps_5_0", hard),
                    one("PSPart", "ps_5_0", nullptr), one("PSPartStraight", "ps_5_0", nullptr)};
    }();
    return code;
}
}  // namespace

bool SpritePainter::ready(ID3D11Device* dev) {
    if (made_ == dev) return !failed_;
    made_ = dev;
    failed_ = true;
    vb_.Reset();
    vbCap_ = 0;
    blends_.clear();
    const Code& code = compiled();
    if (!code.vs || !code.ps || !code.straight || !code.soft || !code.softStraight) return false;
    const auto& [vs, ps, straight, soft, softStraight] = code;
    const D3D11_INPUT_ELEMENT_DESC el[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 28, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 44, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    static_assert(sizeof(PartVtx) == 52);
    if (FAILED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vs_)) ||
        FAILED(dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &ps_)) ||
        FAILED(dev->CreatePixelShader(straight->GetBufferPointer(), straight->GetBufferSize(), nullptr, &psStraight_)) ||
        FAILED(dev->CreatePixelShader(soft->GetBufferPointer(), soft->GetBufferSize(), nullptr, &psSoft_)) ||
        FAILED(dev->CreatePixelShader(softStraight->GetBufferPointer(), softStraight->GetBufferSize(), nullptr, &psSoftStraight_)) ||
        FAILED(dev->CreateInputLayout(el, static_cast<UINT>(std::size(el)), vs->GetBufferPointer(), vs->GetBufferSize(), &il_)))
        return false;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = sizeof(Mat4) + 64;
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &cb_))) return false;
    // Additive; the shader has multiplied by the alpha. Only the colour is written.
    D3D11_BLEND_DESC bl{};
    auto& t = bl.RenderTarget[0];
    t.BlendEnable = TRUE;
    t.SrcBlend = t.DestBlend = t.SrcBlendAlpha = t.DestBlendAlpha = D3D11_BLEND_ONE;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(dev->CreateBlendState(&bl, &add_))) return false;
    D3D11_SAMPLER_DESC smp{};
    smp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    smp.AddressU = smp.AddressV = smp.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    smp.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(dev->CreateSamplerState(&smp, &wrap_))) return false;
    // The soft disc a cloud without a texture draws with (device.cpp, g_softDisc).
    constexpr int S = 64;
    std::vector<uint8_t> px(S * S * 4, 255);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x) {
            const float a = std::clamp(1.0f - std::hypot((x + 0.5f) / S * 2 - 1, (y + 0.5f) / S * 2 - 1), 0.0f, 1.0f);
            px[static_cast<size_t>(y * S + x) * 4 + 3] = static_cast<uint8_t>(a * a * 255);
        }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = S;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA sd{px.data(), S * 4, 0};
    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(dev->CreateTexture2D(&td, &sd, &tex)) || FAILED(dev->CreateShaderResourceView(tex.Get(), nullptr, &disc_))) return false;
    failed_ = false;
    return true;
}

/// The cloud material's own blend (its render state), else additive.
ID3D11BlendState* SpritePainter::blend_of(ID3D11Device* dev, const FxMaterial* m) {
    if (!m || !m->hasRenderState) return add_.Get();
    const auto it = blends_.find(m->renderState);
    if (it != blends_.end()) return it->second ? it->second.Get() : add_.Get();
    ComPtr<ID3D11BlendState> b;
    D3D11_BLEND_DESC bd;
    if (game_blend_desc(m->renderState, 0x4000u, bd)) dev->CreateBlendState(&bd, &b);
    return blends_.emplace(m->renderState, b).first->second ? b.Get() : add_.Get();
}

int SpritePainter::draw(const Target& f, const std::vector<PartVtx>& vtx, const std::vector<FxSpan>& spans) {
    if (vtx.empty()) return 0;
    int draws = 0;
    if (vbCap_ < vtx.size()) {
        vb_.Reset();
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        vbCap_ = vtx.size() * 3 / 2;
        bd.ByteWidth = static_cast<UINT>(vbCap_ * sizeof(PartVtx));
        if (FAILED(f.dev->CreateBuffer(&bd, nullptr, &vb_))) { vbCap_ = 0; return 0; }
    }
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(f.ctx->Map(vb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return 0;
    std::memcpy(ms.pData, vtx.data(), vtx.size() * sizeof(PartVtx));
    f.ctx->Unmap(vb_.Get(), 0);
    std::optional<SpriteRule> told;   // the law in cb_
    float edge = 0;                   // and the soft edge
    constexpr float kHard = 0.1f;     // units: of a sprite without one, where the shader makes the test
    const auto tell = [&](const SpriteRule& rule, float soft) {
        soft = f.behind ? std::max(soft, kHard) : 0.0f;
        if (told == rule && edge == soft) return true;
        if (FAILED(f.ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return false;
        const std::array<float, 16> law = sprite_constants(rule, soft, f.nearZ, f.farZ);
        std::memcpy(ms.pData, f.viewProj.m, sizeof(Mat4));
        std::memcpy(static_cast<uint8_t*>(ms.pData) + sizeof(Mat4), law.data(), sizeof law);
        f.ctx->Unmap(cb_.Get(), 0);
        told = rule, edge = soft;
        return true;
    };
    const UINT stride = sizeof(PartVtx), zero = 0;
    f.ctx->IASetInputLayout(il_.Get());
    f.ctx->IASetVertexBuffers(0, 1, vb_.GetAddressOf(), &stride, &zero);
    f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    f.ctx->VSSetShader(vs_.Get(), nullptr, 0);
    f.ctx->VSSetConstantBuffers(0, 1, cb_.GetAddressOf());
    f.ctx->PSSetConstantBuffers(0, 1, cb_.GetAddressOf());
    ID3D11SamplerState* sampler = f.sampler ? f.sampler : wrap_.Get();
    f.ctx->PSSetSamplers(0, 1, &sampler);
    f.ctx->OMSetDepthStencilState(f.depth, 0);
    if (f.behind) f.ctx->PSSetShaderResources(1, 1, &f.behind);
    f.ctx->RSSetState(f.raster);
    for (const FxSpan& s : spans) {
        ID3D11ShaderResourceView* srv = disc_.Get();
        if (s.material && s.material->texture) {
            // As the model view samples them: the stored values, not turned linear.
            const TextureCache::State st = f.textures->state(s.material->texture);
            if (st == TextureCache::State::Unknown) continue;   // still on its way
            if (ID3D11ShaderResourceView* t = f.textures->srv(s.material->texture, false)) srv = t;
        }
        ID3D11BlendState* blend = blend_of(f.dev, s.material);
        f.ctx->OMSetBlendState(blend, nullptr, 0xffffffff);
        // A SrcAlpha blend multiplies by the alpha itself.
        const bool straight = blend != add_.Get() && s.material->straight;
        f.ctx->PSSetShader(f.behind ? (straight ? psSoftStraight_.Get() : psSoft_.Get()) : straight ? psStraight_.Get() : ps_.Get(), nullptr, 0);
        f.ctx->PSSetShaderResources(0, 1, &srv);
        if (!tell(s.rule, s.material ? s.material->soft : 0.0f)) continue;
        f.ctx->Draw(s.count, s.start);
        ++draws;
    }
    ID3D11ShaderResourceView* none = nullptr;
    f.ctx->PSSetShaderResources(0, 1, &none);
    if (f.behind) f.ctx->PSSetShaderResources(1, 1, &none);
    f.ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    return draws;
}

} // namespace castlemist::render
