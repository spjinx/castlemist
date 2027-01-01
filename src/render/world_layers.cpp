#include "world_layers.h"

#include "castlemist/render/world_prep.h"

#include <algorithm>
#include <string_view>

namespace castlemist::render {
namespace {

constexpr const char* kLayerHead = R"(
cbuffer LayerCB : register(b3) {
    uint4  uLayerCount;
    uint4  uLayerUv[2];
    float4 uLayerScale[2];
    float4 uLayerBase;
    float4 uLayerA[4];
    float4 uLayerB[4];
    uint4  uLayerW[4];
    float4 uLayerT[4];
    float4 uLayerC[4];
};
Texture2D tLayer[8] : register(t8);
)";

constexpr const char* kLayerBody = R"(
float layer_curve(float x, uint c) {
    if (c == 0) return saturate(2.0 * x);
    if (c == 1) return x;
    if (c == 2) return 1.0 - x;
    if (c == 3) return saturate(2.0 * x - 1.0);
    return saturate(2.0 * (1.0 - x));
}
// The diffuse's stored numbers with every layer over them, linear.
float3 layer_colour(float4 diffuse, VSOut i) {
    float2 uv[4] = {i.luv01.xy, i.luv01.zw, i.luv23.xy, i.luv23.zw};
    float4 s[9];
    s[0] = diffuse;
    [unroll] for (uint k = 0; k < 8; ++k) {
        s[k + 1] = 0;
        float2 at = uv[uLayerUv[k / 4][k % 4] & 3] * uLayerScale[k / 4][k % 4];
        float2 dx = ddx(at), dy = ddy(at);
        [branch] if (k < uLayerCount.y) s[k + 1] = tLayer[k].SampleGrad(sWrap, at, dx, dy);
    }
    float up = (1.0 - normalize(i.nrm).z) * 0.5;   // up is -Z
    float3 c = 0;
    [unroll] for (uint n = 0; n < 4; ++n) {
        [branch] if (n < uLayerCount.x) {
            float w = uLayerA[n].y;
            if (uLayerA[n].z != 0) {
                float t = saturate((up * up - uLayerB[n].x) / max(uLayerB[n].y - uLayerB[n].x, 1e-5));
                w *= t * t * (3.0 - 2.0 * t);
            }
            [unroll] for (uint f = 0; f < 4; ++f) {
                uint p = uLayerW[n][f];
                if (f < (uint)uLayerB[n].z) w *= layer_curve(s[p & 255][(p >> 8) & 3], p >> 16);
            }
            float3 rgb = s[(uint)uLayerA[n].x].rgb * uLayerC[n].rgb;
            if (uLayerB[n].w > 0) rgb *= 1.0 + uLayerT[n].y * (2.0 * s[(uint)uLayerT[n].x].rgb - 1.0);
            if (uLayerB[n].w > 1) rgb *= 1.0 + uLayerT[n].w * (2.0 * s[(uint)uLayerT[n].z].rgb - 1.0);
            if (uLayerA[n].w != 0) rgb *= pow(abs(uTint), 1.0 / 2.2);
            c = n == 0 ? rgb : lerp(c, rgb, saturate(w));
        }
    }
    c = max(c, 0);
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

)";

uint32_t file_of(const ModelPreview& m, const ModelLayerTextureCPU& t) {
    return t.texIndex >= 0 && static_cast<size_t>(t.texIndex) < m.textures.size()
               ? m.textures[static_cast<size_t>(t.texIndex)].fileId : 0;
}

} // namespace

std::shared_ptr<PropLayers> prop_layers(const ModelPreview& m, const ModelMaterialCPU& mat) {
    if (mat.colorLayers.empty() || mat.colorLayers.size() > kMaxColorLayers) return nullptr;
    auto out = std::make_shared<PropLayers>();
    LayerCB& cb = out->data;
    bool ok = true;
    // 0 = the diffuse, k + 1 = files[k]: a texture on another UV set is read again.
    auto slot = [&](const ModelLayerTextureCPU& t) -> uint32_t {
        const uint32_t file = file_of(m, t);
        if (t.texIndex == mat.diffuseTex && t.uv == mat.diffuseUv && t.scale == mat.colorLayers[0].tex.scale) return 0;
        for (size_t k = 0; k < out->files.size(); ++k)
            if (out->files[k] == file && cb.uvSet[k] == t.uv && cb.uvScale[k] == t.scale) return static_cast<uint32_t>(k + 1);
        if (!file || t.uv > 3 || out->files.size() >= kMaxLayerTextures) { ok = false; return 0; }
        cb.uvSet[out->files.size()] = t.uv;
        cb.uvScale[out->files.size()] = t.scale;
        out->files.push_back(file);
        return static_cast<uint32_t>(out->files.size());
    };
    for (size_t n = 0; n < mat.colorLayers.size(); ++n) {
        const ModelColorLayerCPU& l = mat.colorLayers[n];
        if (l.weight.size() > 4 || l.times.size() > 2) return nullptr;
        cb.a[n][0] = static_cast<float>(slot(l.tex));
        cb.a[n][1] = l.scale;
        cb.a[n][2] = l.facing ? 1.0f : 0.0f;
        cb.a[n][3] = l.modelColor ? 1.0f : 0.0f;
        std::copy_n(l.color, 3, cb.color[n]);
        cb.b[n][0] = l.fall[0];
        cb.b[n][1] = l.fall[1];
        cb.b[n][2] = static_cast<float>(l.weight.size());
        cb.b[n][3] = static_cast<float>(l.times.size());
        for (size_t k = 0; k < l.weight.size(); ++k)
            cb.weight[n][k] = slot(l.weight[k].tex) | static_cast<uint32_t>(l.weight[k].channel & 3) << 8 |
                              static_cast<uint32_t>(l.weight[k].curve) << 16;
        for (size_t k = 0; k < l.times.size(); ++k) {
            cb.times[n][k * 2] = static_cast<float>(slot(l.times[k].tex));
            cb.times[n][k * 2 + 1] = l.times[k].fade;
        }
    }
    if (!ok) return nullptr;
    cb.base[0] = mat.colorLayers[0].tex.scale;
    cb.count[0] = static_cast<uint32_t>(mat.colorLayers.size());
    cb.count[1] = static_cast<uint32_t>(out->files.size());
    out->own = out->files;
    return out;
}

bool layers_need_more_uvs(const ModelPreview& m) {
    for (const ModelMaterialCPU& mat : m.materials)
        for (const ModelColorLayerCPU& l : mat.colorLayers) {
            if (l.tex.uv > 1) return true;
            for (const auto& w : l.weight) if (w.tex.uv > 1) return true;
            for (const auto& t : l.times) if (t.tex.uv > 1) return true;
        }
    return false;
}

std::vector<uint32_t> layer_files(const ModelPreview& m, const ModelMaterialCPU& mat) {
    const auto layers = prop_layers(m, mat);
    if (!layers) return {};
    std::vector<uint32_t> out = std::move(layers->files);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool layer_views(const PropLayers& l, const TextureCache& textures, ID3D11ShaderResourceView* out[kMaxLayerTextures]) {
    if (!l.cb) return false;
    for (size_t k = 0; k < kMaxLayerTextures; ++k) {
        out[k] = nullptr;
        if (k >= l.files.size()) continue;
        out[k] = textures.srv(textures.state(l.files[k]) == TextureCache::State::Failed ? l.own[k] : l.files[k], false);
        if (!out[k]) return false;
    }
    return true;
}

bool upload_layers(ID3D11Device* dev, PropLayers& l) {
    const D3D11_BUFFER_DESC bd{sizeof(LayerCB), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    const D3D11_SUBRESOURCE_DATA sd{&l.data, 0, 0};
    l.cb.Reset();
    return dev && SUCCEEDED(dev->CreateBuffer(&bd, &sd, &l.cb));
}

std::string layered_source(std::string s) {
    bool ok = true;
    auto put = [&](std::string_view find, const std::string& with) {
        const size_t at = s.find(find);
        if (at == std::string::npos) { ok = false; return; }
        s.replace(at, find.size(), with);
    };
    const std::string uv1 = "float2 uv1 : TEXCOORD5;", uv = "float2 uv  : TEXCOORD2;", set = "o.uv   = MoveUv(",
                      ps = "float4 PSMain(", sample = "tDiffuse.Sample(sWrap, i.uv);";
    put(uv1, uv1 + "\n    float4 uv23: TEXCOORD6;");
    put(uv, uv + "\n    float4 luv01 : LAYERUV0;\n    float4 luv23 : LAYERUV1;");
    put(set, "o.luv01 = float4(i.uv0, i.uv1);\n    o.luv23 = i.uv23;\n    " + set);
    put(ps, kLayerBody + ps);
    put(sample, "tDiffuse.Sample(sWrap, i.uv * uLayerBase.x);\n    d.rgb = layer_colour(d, i);");
    put("    d.rgb *= uTint;\n", "");   // each layer that takes it has it already
    if (!ok) return {};
    const size_t first = s.find("cbuffer WorldCB");
    return first == std::string::npos ? std::string() : s.insert(first, kLayerHead);
}

} // namespace castlemist::render
