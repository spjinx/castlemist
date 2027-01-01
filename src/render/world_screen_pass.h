/// @file
/// @brief What the Map window's full-screen passes share: the triangle, the states, a constant buffer and their targets.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <initializer_list>

namespace castlemist::render {

/// The vertex shader of every pass (VSScreen); a pass's own source goes behind it. `uv` starts at the top left.
#define CM_SCREEN_PASS_HLSL R"(
struct Screen { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
Screen VSScreen(uint id : SV_VertexID) {
    Screen o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
float Smooth(float x) { x = saturate(x); return x * x * (3 - 2 * x); }
)"

/// @brief A picture that can be drawn to and read.
struct ScreenTarget {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    int w = 0, h = 0;
    /// Makes it (again) when it has another size or format. False when that failed; it is empty then.
    bool fit(ID3D11Device* dev, int width, int height, DXGI_FORMAT format);
};

class ScreenPass {
public:
    /// @p source: CM_SCREEN_PASS_HLSL and the pixel shaders; @p cbBytes: their constants, at b0.
    bool create(ID3D11Device* dev, const char* source, UINT cbBytes);
    bool pixel(ID3D11Device* dev, const char* source, const char* entry, Microsoft::WRL::ComPtr<ID3D11PixelShader>& to) const;
    /// Binds the states; @p rgbOnly keeps the target's alpha.
    void begin(ID3D11DeviceContext* ctx, bool rgbOnly) const;
    /// Draws @p ps into @p to with @p in at t0 on. Unbinds what it read before and leaves @p in bound.
    void draw(ID3D11DeviceContext* ctx, ID3D11PixelShader* ps, const ScreenTarget& to, std::initializer_list<ID3D11ShaderResourceView*> in,
              const void* constants) const;
    void draw(ID3D11DeviceContext* ctx, ID3D11PixelShader* ps, ID3D11RenderTargetView* to, int w, int h,
              std::initializer_list<ID3D11ShaderResourceView*> in, const void* constants) const;
    /// Unbinds the pictures and the target.
    void end(ID3D11DeviceContext* ctx) const;

private:
    static constexpr UINT kInputs = 4;
    UINT cbBytes_ = 0;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> clamp_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> rgbOnly_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> noDepth_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_;
};

} // namespace castlemist::render
