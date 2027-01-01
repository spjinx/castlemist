/// @file
/// @brief Pictures of the shaders inside the game's program (shader_picture.h): the device, and
///        the search for the stand-ins that show the most.

#include "castlemist/render/shader_picture.h"

#include "castlemist/render/device_maker.h"
#include "detail/shader_compile.h"
#include "detail/shader_standins.h"

#include <d3d11.h>
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>
#include <thread>
#include <tuple>
#include <unordered_map>

namespace castlemist::render {
namespace {

using Microsoft::WRL::ComPtr;
using extract::ExeShader;
using extract::ExeShaderKind;
using extract::ExeShaderPass;
using extract::ExeShaders;

constexpr int kTrySize = 96;              // pixels a side while looking for the best values
constexpr float kNotWritten = -7777.0f;   // what a compute shader's outputs hold before it runs
constexpr float kGood = 0.22f;            // a picture with this much to see is taken at once

// The device was taken away, or a draw never ended.
struct DeviceLost {};

bool has_uniform(const ExeShader& s, std::initializer_list<const char*> stems) {
    for (const auto& u : s.view.uniforms)
        for (const char* n : stems)
            if (!u.sampler() && u.name.rfind(n, 0) == 0) return true;
    return false;
}

const dxbc::SigElement* input(const dxbc::Program& p, const char* semantic, uint32_t index) {
    for (const auto& e : p.isgn)
        if (_stricmp(e.semantic.c_str(), semantic) == 0 && e.semanticIndex == index) return &e;
    return nullptr;
}

// What a vertex shader wants to be given.
struct VertexNeeds {
    bool screen = false;      // no matrix: it fills the screen
    bool rows = false;        // where the thing stands comes with the vertex
    bool bones = false, wind = false, particles = false, water = false;
    bool placed = false;      // it moves the shape to its place
    bool world = false;
    bool unit = false;        // the shape is 1 big: a light or a box scales it
    bool nowhere = false;     // it gives no place on the screen that the card would use
    std::unordered_map<std::string, std::array<uint8_t, 3>> packed;   // vectors it unpacks from 0..1
};

VertexNeeds needs_of(const ExeShader& s, const dxbc::Program& p) {
    VertexNeeds n;
    const bool matrix = has_uniform(s, {"ViewProjection", "WorldViewProjection", "WorldView", "View", "u_modelViewProj", "u_viewProj",
                                        "LightViewProjection", "LightVolViewProjection"});
    n.screen = !matrix;
    n.bones = has_uniform(s, {"grbones"});
    n.wind = has_uniform(s, {"Wind"});
    n.particles = has_uniform(s, {"fldprta"});
    n.water = has_uniform(s, {"wtr"});
    for (const auto& u : s.view.uniforms)
        n.world = n.world || u.name == "World" || u.name == "WorldView" || u.name == "WorldViewProjection" || u.name == "u_modelViewProj";
    n.unit = has_uniform(s, {"LightPointPos", "LightSpotPos", "LightVolBox"});
    n.nowhere = std::none_of(p.osgn.begin(), p.osgn.end(), [](const dxbc::SigElement& e) { return e.systemValue == 1; });
    n.rows = !n.world && !n.bones && !n.particles && input(p, "TEXCOORD", 5) && input(p, "TEXCOORD", 6) && input(p, "TEXCOORD", 7);
    n.placed = n.world || n.rows || n.bones || n.unit;
    for (const auto& e : p.isgn) {
        std::array<uint8_t, 3> from{};
        if (dxbc::SigElement const* same = &e; unpacks_input(p, same->reg, from)) n.packed[e.semantic + std::to_string(e.semanticIndex)] = from;
    }
    return n;
}

struct Sig {   // a vertex shader's inputs, for its buffer
    std::string semantic;
    uint32_t index = 0;
    uint32_t type = 3;    // 1 uint, 2 int, 3 float
};

using Four = std::array<float, 4>;

Four packed_vector(Vec3 v, const VertexNeeds& needs, const std::string& name, float w) {
    const auto it = needs.packed.find(name);
    if (it == needs.packed.end()) return {v.x, v.y, v.z, w};
    Four out{0.5f, 0.5f, 0.5f, 1};
    out[it->second[0]] = v.x * 0.5f + 0.5f;
    out[it->second[1]] = v.y * 0.5f + 0.5f;
    out[it->second[2]] = v.z * 0.5f + 0.5f;
    return out;
}

// The value of one input at one vertex.
Four attribute(const Sig& s, const StandInVertex& v, const VertexNeeds& needs, bool unit_square) {
    std::string n = s.semantic;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::toupper(c)); });
    const std::string key = s.semantic + std::to_string(s.index);
    if (n == "POSITION") {
        if (needs.screen && unit_square) return {v.pos.x * 0.5f + 0.5f, 0.5f - v.pos.y * 0.5f, 0, 1};
        if (needs.unit) return {v.pos.x / kStandInRadius, v.pos.y / kStandInRadius, v.pos.z / kStandInRadius * 0.5f + 0.5f, 1};
        if (needs.screen || needs.placed) return {v.pos.x, v.pos.y, v.pos.z, 1};
        return {v.pos.x + kStandInPlace.x, v.pos.y + kStandInPlace.y, v.pos.z + kStandInPlace.z, 1};
    }
    if (n == "NORMAL") return packed_vector(v.normal, needs, key, 1);
    if (n == "TANGENT") return packed_vector(v.tangent, needs, key, 1);
    if (n == "BINORMAL" || n == "BITANGENT") return packed_vector(v.bitangent, needs, key, 1);
    if (n == "COLOR") {
        // Leaves and grass bend by their alpha: the foot stands still.
        return {1, 1, 1, needs.wind ? 0.25f * v.height * v.height : 1.0f};
    }
    if (n == "BLENDINDICES") return {0, 1, 0, 0};
    if (n == "BLENDWEIGHT") {
        const float t = std::clamp((v.height - 0.35f) / 0.4f, 0.0f, 1.0f);
        return {1 - t, t, 0, 0};
    }
    if (n == "TEXCOORD") {
        if (needs.rows && s.index == 7) return {1, 0, 0, kStandInPlace.x};
        if (needs.rows && s.index == 6) return {0, 1, 0, kStandInPlace.y};
        if (needs.rows && s.index == 5) return {0, 0, 1, kStandInPlace.z};
        if (needs.rows && s.index == 4) return {1, 1, 1, 1};
        return {v.u, v.v, v.u, v.v};
    }
    return {v.u, v.v, 0, 1};
}

// A cloud of square particles, as the game builds it (docs/research/gw2-particle-fields.md).
std::vector<Four> particle_attributes(const std::vector<Sig>& sigs, size_t& vertices) {
    std::vector<Four> out;
    uint32_t seed = 12345;
    const auto random = [&] {
        seed = seed * 1664525u + 1013904223u;
        return float(seed >> 8) / 16777216.0f;
    };
    vertices = 0;
    for (int k = 0; k < 700; ++k) {
        const Four place{random(), random(), random(), 1};
        const float byte = random(), size = 3 + 4 * random(), angle = 6.28f * random();
        for (const int corner : {0, 1, 2, 0, 2, 3}) {
            const float x = corner == 1 || corner == 2 ? 1.0f : 0.0f, y = corner >= 2 ? 1.0f : 0.0f;
            for (const Sig& s : sigs) {
                if (_stricmp(s.semantic.c_str(), "POSITION") == 0) out.push_back(place);
                else if (_stricmp(s.semantic.c_str(), "COLOR") == 0) out.push_back({x, y, byte, 1});
                else if (s.index == 0) out.push_back({size, size, 0, 0});
                else if (s.index == 1) out.push_back({angle, 0.8f, 0, 0});
                else out.push_back({0, corner == 0 ? 0.25f : corner == 1 ? 0.75f : corner == 2 ? -0.25f : -0.75f, 0, 0});
            }
            ++vertices;
        }
    }
    return out;
}

uint32_t cbuffer_bytes(const ExeShader& s, const dxbc::Program& p) {
    uint32_t n = 16;
    for (const auto& c : p.cbuffers)
        if (c.reg == 0) n = std::max(n, c.size * 16);
    for (const auto& u : s.view.uniforms)
        if (!u.sampler()) n = std::max(n, uint32_t(u.reg_index + u.reg_count * 16));
    return std::min<uint32_t>((n + 15) & ~15u, D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT * 16);
}

std::vector<uint8_t> cbuffer_data(const ExeShader& s, const dxbc::Program& p, const StandInFacts& facts, const StandInLook& look) {
    std::vector<uint8_t> out(cbuffer_bytes(s, p));
    const GameVals vals = standin_values(s.view.uniforms, facts, look);
    for (const auto& u : s.view.uniforms) {
        const auto it = vals.find(u.name);
        if (u.sampler() || it == vals.end() || size_t(u.reg_index) >= out.size()) continue;
        const size_t n = std::min({it->second.size() * 4, size_t(std::max(1, u.reg_count)) * 16, out.size() - size_t(u.reg_index)});
        std::memcpy(&out[size_t(u.reg_index)], it->second.data(), n);
    }
    return out;
}

// A vertex shader of our own whose outputs sit where @p pixel wants its inputs. For a pixel
// shader without a partner.
std::string standin_vertex_source(const dxbc::Program& pixel, bool screen) {
    std::vector<const dxbc::SigElement*> in;
    for (const auto& e : pixel.isgn)
        if (e.systemValue == 0 || e.systemValue == 1) in.push_back(&e);
    std::sort(in.begin(), in.end(), [](const auto* a, const auto* b) {
        return a->reg != b->reg ? a->reg < b->reg : (a->mask & -a->mask) < (b->mask & -b->mask);
    });
    std::string fields, body;
    uint32_t reg = 0, comp = 0;
    int pads = 0;
    const auto pad = [&](uint32_t n) {
        if (!n) return;
        fields += "  float" + std::to_string(n) + " pad" + std::to_string(pads) + " : PAD" + std::to_string(pads) + ";\n";
        ++pads;
    };
    int k = 0;
    const bool place = std::any_of(in.begin(), in.end(), [](const auto* e) { return e->systemValue == 1; });
    for (const dxbc::SigElement* e : in) {
        uint32_t first = 0, count = 0;
        while (first < 4 && !((e->mask >> first) & 1)) ++first;
        while (first + count < 4 && ((e->mask >> (first + count)) & 1)) ++count;
        while (reg < e->reg) {
            pad(4 - comp);
            ++reg;
            comp = 0;
        }
        if (first > comp) pad(first - comp);
        const std::string name = "o" + std::to_string(k++);
        const char* type = e->componentType == 1 ? "uint" : e->componentType == 2 ? "int" : "float";
        fields += "  " + std::string(e->systemValue ? "" : e->componentType == 3 ? "" : "nointerpolation ") + type + std::to_string(count) + " " + name +
                  " : " + e->semantic + std::to_string(e->semanticIndex) + ";\n";
        std::string value = "float4(uv, uv)";
        if (e->systemValue) value = "clip";
        else if (_stricmp(e->semantic.c_str(), "NORMAL") == 0) value = "float4(n, 0)";
        else if (_stricmp(e->semantic.c_str(), "COLOR") == 0) value = e->semanticIndex ? "float4(0.12, 0.16, 0.30, 1)" : "float4(0.2 + 0.8 * uv, 1 - uv.x, 1)";
        else if (_stricmp(e->semantic.c_str(), "POSITION") == 0) value = "clip";
        else if (e->semanticIndex == 1 && count == 3) value = "float4(n, 0)";
        else if (e->semanticIndex == 2 && count >= 3) value = "float4(t, 1)";
        else if (e->semanticIndex == 3 && count >= 3) value = "float4(b, 1)";
        else if (count >= 3 && e->semanticIndex > 3) value = "float4(p, 1)";
        body += "  o." + name + " = (" + type + std::to_string(count) + ")(" + value + ");\n";
        comp = first + count;
    }
    if (!place) {   // it does not read where it is on the screen; the card must know all the same
        fields += "  float4 at : SV_POSITION;\n";
        body += "  o.at = clip;\n";
    }
    return "cbuffer C : register(b0) { row_major float4x4 vp; }\nstruct O {\n" + fields +
           "};\nO main(float3 p : POSITION, float3 n : NORMAL, float3 t : TANGENT, float3 b : BITANGENT, float2 uv : TEXCOORD) {\n"
           "  O o = (O)0;\n  float4 clip = " +
           (screen ? "float4(p.xy, 0.5, 1)" : "mul(float4(p, 1), vp)") + ";\n" + body + "  return o;\n}\n";
}

struct Shape3 {   // what a vertex shader made of the shape
    std::vector<Four> clip;
    std::vector<std::pair<std::string, std::vector<Four>>> outputs;
};

bool usable(const Four& c) {
    return std::isfinite(c[0]) && std::isfinite(c[1]) && std::isfinite(c[2]) && std::isfinite(c[3]) && c[3] > 1e-6f;
}

} // namespace

// ------------------------------------------------------------------ device --

struct ShaderPainter::Impl {
    explicit Impl(bool on_cpu) : software(on_cpu) {}

    struct Shader {
        dxbc::Program program;
        VertexNeeds needs;
        ComPtr<ID3D11VertexShader> vs;
        ComPtr<ID3D11PixelShader> ps;
        ComPtr<ID3D11ComputeShader> cs;
        bool refused = false;
    };
    struct Vertices {   // the program that places the shape, the game's own or ours
        const ExeShader* game = nullptr;
        Shader* shader = nullptr;
        std::vector<uint8_t> code;   // ours
        ComPtr<ID3D11VertexShader> ours;
        std::vector<Sig> sigs;
        VertexNeeds needs;
        bool unit_square = false;
    };
    struct Plan {
        const ExeShaderPass* pass = nullptr;
        int partner = -1;
        StandInShape shape = StandInShape::Sphere;
        size_t look = 0;
        std::string view;
        bool unit_square = false;
        bool fixed_shape = false;
        ShaderPictureKind kind = ShaderPictureKind::Failed;
        bool failed = false;
        std::string why;
    };

    bool software = false;
    int restarts = 0;
    const ExeShaders* of = nullptr;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11SamplerState> wrap, clamp, compare;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11DepthStencilState> depth_state;
    ComPtr<ID3D11Query> done;
    std::unordered_map<uint32_t, Shader> shaders;
    std::map<StandInTexture, ComPtr<ID3D11ShaderResourceView>> made;
    using SceneKey = std::tuple<StandInShape, StandInView, int>;
    std::map<SceneKey, std::unique_ptr<StandInScene>> scenes;
    std::map<std::pair<SceneKey, StandInTexture>, ComPtr<ID3D11ShaderResourceView>> scene_textures;
    std::map<std::pair<uint32_t, StandInShape>, Plan> plans;

    void drop_device() {
        for (auto& [k, s] : shaders) {
            s.vs.Reset();
            s.ps.Reset();
            s.cs.Reset();
        }
        made.clear();
        scene_textures.clear();
        wrap.Reset();
        clamp.Reset();
        compare.Reset();
        raster.Reset();
        depth_state.Reset();
        done.Reset();
        ctx.Reset();
        dev.Reset();
    }

    bool start() {
        if (dev) return true;
        // Not the views' device: what goes wrong here stays here.
        const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        const auto make = [&](D3D_DRIVER_TYPE type) {
            return SUCCEEDED(D3D11CreateDevice(nullptr, type, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx));
        };
        if (const DeviceMaker& maker = device_maker()) {
            if (FAILED(maker(nullptr, nullptr, &dev, &ctx))) return false;
        } else if ((software || restarts >= 2 || !make(D3D_DRIVER_TYPE_HARDWARE)) && !make(D3D_DRIVER_TYPE_WARP)) {
            return false;
        }
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        dev->CreateSamplerState(&sd, &wrap);
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        dev->CreateSamplerState(&sd, &clamp);
        sd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        sd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
        dev->CreateSamplerState(&sd, &compare);
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        dev->CreateRasterizerState(&rd, &raster);
        D3D11_DEPTH_STENCIL_DESC dd{};
        dd.DepthEnable = TRUE;
        dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        dd.StencilEnable = TRUE;   // which pixels were drawn at all
        dd.StencilReadMask = dd.StencilWriteMask = 0xff;
        dd.FrontFace = {D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_REPLACE, D3D11_COMPARISON_ALWAYS};
        dd.BackFace = dd.FrontFace;
        dev->CreateDepthStencilState(&dd, &depth_state);
        D3D11_QUERY_DESC qd{D3D11_QUERY_EVENT, 0};
        dev->CreateQuery(&qd, &done);
        return wrap && clamp && compare && raster && depth_state && done;
    }

    // Waits for the card. A shader that never ends counts as a lost device.
    void finish() {
        ctx->End(done.Get());
        ctx->Flush();
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        for (int k = 0;; ++k) {
            const HRESULT hr = ctx->GetData(done.Get(), nullptr, 0, 0);
            if (hr == S_OK) break;
            if (FAILED(hr) || std::chrono::steady_clock::now() > until) throw DeviceLost{};
            if (k > 50) std::this_thread::sleep_for(std::chrono::microseconds(200));
            else std::this_thread::yield();
        }
        if (device_gone(dev.Get())) throw DeviceLost{};
    }

    Shader& shader(uint32_t place) {
        Shader& s = shaders[place];
        const ExeShader& e = of->shaders[place];
        if (!s.program.ok && !s.refused) {
            s.program = dxbc::decode(e.code().data(), e.code().size());
            if (e.kind == ExeShaderKind::Vertex) s.needs = needs_of(e, s.program);
        }
        if (s.refused || s.vs || s.ps || s.cs) return s;
        const auto code = e.code();
        HRESULT hr = E_FAIL;
        if (e.kind == ExeShaderKind::Vertex) hr = dev->CreateVertexShader(code.data(), code.size(), nullptr, &s.vs);
        else if (e.kind == ExeShaderKind::Pixel) hr = dev->CreatePixelShader(code.data(), code.size(), nullptr, &s.ps);
        else hr = dev->CreateComputeShader(code.data(), code.size(), nullptr, &s.cs);
        if (FAILED(hr)) {
            if (device_gone(dev.Get())) throw DeviceLost{};
            s.refused = true;
        }
        return s;
    }

    // -------------------------------------------------------------- textures --

    ComPtr<ID3D11ShaderResourceView> texture(const StandInPixels& p, uint32_t dimension, StandInTexture t) {
        ComPtr<ID3D11ShaderResourceView> view;
        if (p.rgba.empty()) return view;
        const DXGI_FORMAT format = t == StandInTexture::ShadowCompare ? DXGI_FORMAT_R32_FLOAT : DXGI_FORMAT_R32G32B32A32_FLOAT;
        std::vector<float> one;
        const float* data = p.rgba.data();
        UINT texel = 16;
        if (format == DXGI_FORMAT_R32_FLOAT) {
            for (size_t i = 0; i < p.rgba.size(); i += 4) one.push_back(p.rgba[i]);
            data = one.data();
            texel = 4;
        }
        const UINT row = UINT(p.width) * texel;
        if (dimension == 5) {
            D3D11_TEXTURE3D_DESC d{UINT(p.width), UINT(p.height), UINT(p.depth), 1, format, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
            const D3D11_SUBRESOURCE_DATA sd{data, row, row * UINT(p.height)};
            ComPtr<ID3D11Texture3D> tex;
            if (SUCCEEDED(dev->CreateTexture3D(&d, &sd, &tex))) dev->CreateShaderResourceView(tex.Get(), nullptr, &view);
        } else if (dimension == 2) {
            D3D11_TEXTURE1D_DESC d{UINT(p.width), 1, 1, format, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
            const D3D11_SUBRESOURCE_DATA sd{data, 0, 0};
            ComPtr<ID3D11Texture1D> tex;
            if (SUCCEEDED(dev->CreateTexture1D(&d, &sd, &tex))) dev->CreateShaderResourceView(tex.Get(), nullptr, &view);
        } else {
            const bool cube = dimension == 6;
            D3D11_TEXTURE2D_DESC d{};
            d.Width = UINT(p.width);
            d.Height = UINT(p.height);
            d.MipLevels = 1;
            d.ArraySize = cube ? 6 : 1;
            d.Format = format;
            d.SampleDesc.Count = 1;
            d.Usage = D3D11_USAGE_IMMUTABLE;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            d.MiscFlags = cube ? UINT(D3D11_RESOURCE_MISC_TEXTURECUBE) : 0;
            std::array<D3D11_SUBRESOURCE_DATA, 6> sd{};
            for (size_t k = 0; k < d.ArraySize; ++k) sd[k] = {data + k * size_t(p.width) * size_t(p.height) * 4, row, 0};
            ComPtr<ID3D11Texture2D> tex;
            if (SUCCEEDED(dev->CreateTexture2D(&d, sd.data(), &tex))) dev->CreateShaderResourceView(tex.Get(), nullptr, &view);
        }
        if (!view && device_gone(dev.Get())) throw DeviceLost{};
        return view;
    }

    ID3D11ShaderResourceView* standin(StandInTexture t, uint32_t dimension, StandInShape shape, StandInView what, int size) {
        if (!of_the_scene(t)) {
            auto& v = made[t];
            if (!v) v = texture(standin_pixels(t), dimension, t);
            return v.Get();
        }
        const SceneKey key{shape, what, size};
        auto& v = scene_textures[{key, t}];
        if (!v) {
            if (scene_textures.size() > 120) {   // pictures of many sizes: start over
                scene_textures.clear();
                scenes.clear();
                return standin(t, dimension, shape, what, size);
            }
            auto& scene = scenes[key];
            if (!scene) scene = std::make_unique<StandInScene>(standin_camera(shape), shape, what, size);
            v = texture(scene->pixels(t), 3, t);
        }
        return v.Get();
    }

    struct Stage {
        std::vector<std::pair<uint32_t, ID3D11ShaderResourceView*>> textures;
        std::vector<std::pair<uint32_t, ID3D11SamplerState*>> samplers;
    };
    // What a shader's texture and sampler registers get.
    Stage stage(const ExeShader& s, const dxbc::Program& p, StandInShape shape, bool whole, const StandInLook& look, int size) {
        Stage out;
        const bool device_depth = reads_device_depth(s.view.uniforms);
        std::vector<uint32_t> compares;
        for (const auto& in : p.code)
            if (in.opcode == dxbc::kSampleC || in.opcode == dxbc::kSampleCLz || in.opcode == dxbc::kGather4C || in.opcode == dxbc::kGather4PoC)
                for (const auto& o : in.ops)
                    if (o.type == dxbc::kOpSampler || o.type == dxbc::kOpResource) compares.push_back(o.type << 16 | o.reg());
        const auto compared = [&](uint32_t type, uint32_t reg) {
            return std::find(compares.begin(), compares.end(), type << 16 | reg) != compares.end();
        };
        for (const auto& r : p.resources) {
            std::string name, sampler;
            int engine = -1;
            for (const auto& slot : s.slots)
                if (uint32_t(slot.slot) == r.reg) {
                    name = slot.name;
                    engine = slot.engine;
                }
            for (const auto& u : s.view.uniforms)
                if (u.sampler() && uint32_t(u.reg_index) == r.reg) sampler = u.name;
            StandInTexture t = standin_texture_for(name, sampler, engine, r.dim, device_depth, compared(dxbc::kOpResource, r.reg));
            if (t == StandInTexture::Shadow && has_uniform(s, {"DepthPeelPush"})) t = StandInTexture::Layers;
            if (t == StandInTexture::Picture && look.alpha_picture) t = StandInTexture::PictureAlpha;
            // The light falls on the shape; the rest of the scene is what lies behind it.
            const bool lit = t == StandInTexture::SceneLight || t == StandInTexture::SceneNormal || t == StandInTexture::SceneAlbedo ||
                             t == StandInTexture::SceneRadiance;
            const StandInView what = whole ? StandInView::Whole : lit ? StandInView::Shape : StandInView::Behind;
            out.textures.emplace_back(r.reg, standin(t, r.dim, shape, what, size));
        }
        for (const uint32_t reg : p.samplers) {
            bool edge = false;
            for (const auto& r : p.resources)
                if (r.reg == reg) {
                    int engine = -1;
                    std::string name;
                    for (const auto& slot : s.slots)
                        if (uint32_t(slot.slot) == reg) {
                            engine = slot.engine;
                            name = slot.name;
                        }
                    const StandInTexture t = standin_texture_for(name, "", engine, r.dim, device_depth, false);
                    edge = of_the_scene(t) || t == StandInTexture::Ramp || t == StandInTexture::Lut3D || t == StandInTexture::Curve1D;
                }
            out.samplers.emplace_back(reg, compared(dxbc::kOpSampler, reg) ? compare.Get() : edge ? clamp.Get() : wrap.Get());
        }
        return out;
    }

    ComPtr<ID3D11Buffer> buffer(const void* data, size_t bytes, UINT bind) {
        D3D11_BUFFER_DESC d{};
        d.ByteWidth = UINT(bytes);
        d.Usage = D3D11_USAGE_IMMUTABLE;
        d.BindFlags = bind;
        const D3D11_SUBRESOURCE_DATA sd{data, 0, 0};
        ComPtr<ID3D11Buffer> b;
        if (FAILED(dev->CreateBuffer(&d, &sd, &b)) && device_gone(dev.Get())) throw DeviceLost{};
        return b;
    }

    // -------------------------------------------------------------- vertices --

    static std::vector<Sig> sigs_of(const dxbc::Program& p) {
        std::vector<Sig> out;
        for (const auto& e : p.isgn)
            if (e.systemValue == 0) out.push_back({e.semantic, e.semanticIndex, e.componentType});
        return out;
    }

    // The shape's vertices as @p v wants them.
    std::vector<Four> vertex_data(const Vertices& v, const std::vector<StandInVertex>& mesh, size_t& count) {
        if (v.needs.particles) return particle_attributes(v.sigs, count);
        std::vector<Four> out;
        out.reserve(mesh.size() * v.sigs.size());
        for (const StandInVertex& p : mesh)
            for (const Sig& s : v.sigs) {
                Four a = attribute(s, p, v.needs, v.unit_square);
                if (s.type != 3)   // whole numbers
                    for (float& x : a) {
                        const int32_t whole = int32_t(std::lround(x));
                        std::memcpy(&x, &whole, 4);
                    }
                out.push_back(a);
            }
        count = mesh.size();
        return out;
    }

    StandInFacts facts(const Vertices& v, StandInShape shape, int size, double seconds, bool tiles = false) const {
        StandInFacts f;
        f.camera = standin_camera(shape);
        f.size = size;
        f.seconds = seconds;
        f.placed = v.needs.placed;
        f.tiles = tiles;
        return f;
    }

    // Binds everything a vertex shader needs. False when the driver refuses it.
    bool bind_vertices(const Vertices& v, const std::vector<StandInVertex>& mesh, const StandInFacts& f, const StandInLook& look,
                       StandInShape shape, size_t& count) {
        const std::vector<Four> data = vertex_data(v, mesh, count);
        std::vector<D3D11_INPUT_ELEMENT_DESC> layout;
        for (size_t k = 0; k < v.sigs.size(); ++k) {
            const DXGI_FORMAT format = v.sigs[k].type == 1   ? DXGI_FORMAT_R32G32B32A32_UINT
                                       : v.sigs[k].type == 2 ? DXGI_FORMAT_R32G32B32A32_SINT
                                                             : DXGI_FORMAT_R32G32B32A32_FLOAT;
            layout.push_back({v.sigs[k].semantic.c_str(), v.sigs[k].index, format, 0, UINT(k * 16), D3D11_INPUT_PER_VERTEX_DATA, 0});
        }
        const uint8_t* code = v.game ? v.game->code().data() : v.code.data();
        const size_t bytes = v.game ? v.game->code().size() : v.code.size();
        ctx->IASetInputLayout(nullptr);
        if (!layout.empty()) {
            ComPtr<ID3D11InputLayout> made_layout;
            if (FAILED(dev->CreateInputLayout(layout.data(), UINT(layout.size()), code, bytes, &made_layout))) return false;
            ctx->IASetInputLayout(made_layout.Get());
            const ComPtr<ID3D11Buffer> vb = buffer(data.data(), data.size() * 16, D3D11_BIND_VERTEX_BUFFER);
            if (!vb) return false;
            const UINT stride = UINT(v.sigs.size() * 16), offset = 0;
            ctx->IASetVertexBuffers(0, 1, vb.GetAddressOf(), &stride, &offset);
        }
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        std::vector<uint8_t> cb;
        if (v.game) {
            cb = cbuffer_data(*v.game, v.shader->program, f, look);
            const Stage st = stage(*v.game, v.shader->program, shape, false, look, kTrySize);
            for (const auto& [reg, view] : st.textures) ctx->VSSetShaderResources(reg, 1, &view);
            for (const auto& [reg, sampler] : st.samplers) ctx->VSSetSamplers(reg, 1, &sampler);
            ctx->VSSetShader(v.shader->vs.Get(), nullptr, 0);
        } else {
            cb.resize(64);
            std::memcpy(cb.data(), f.camera.both.m, 64);
            ctx->VSSetShader(v.ours.Get(), nullptr, 0);
        }
        const ComPtr<ID3D11Buffer> b = buffer(cb.data(), cb.size(), D3D11_BIND_CONSTANT_BUFFER);
        ctx->VSSetConstantBuffers(0, 1, b.GetAddressOf());
        return true;
    }

    // Runs the vertex shader alone and reads back what it gives.
    std::optional<Shape3> capture(const Vertices& v, const std::vector<StandInVertex>& mesh, const StandInFacts& f, const StandInLook& look,
                                  StandInShape shape) {
        const dxbc::Program& p = v.shader->program;
        std::vector<D3D11_SO_DECLARATION_ENTRY> entries;
        std::vector<std::pair<std::string, uint32_t>> names;
        UINT stride = 0;
        for (const auto& e : p.osgn) {
            uint32_t first = 0, n = 0;
            while (first < 4 && !((e.mask >> first) & 1)) ++first;
            while (first + n < 4 && ((e.mask >> (first + n)) & 1)) ++n;
            if (!n || stride + n * 4 > 512) continue;
            entries.push_back({0, e.semantic.c_str(), e.semanticIndex, 0, BYTE(n), 0});
            names.emplace_back(e.semantic + (e.semanticIndex ? std::to_string(e.semanticIndex) : ""), n);
            stride += n * 4;
        }
        if (entries.empty()) return std::nullopt;
        ComPtr<ID3D11GeometryShader> gs;
        const auto code = v.game->code();
        if (FAILED(dev->CreateGeometryShaderWithStreamOutput(code.data(), code.size(), entries.data(), UINT(entries.size()), &stride, 1,
                                                             D3D11_SO_NO_RASTERIZED_STREAM, nullptr, &gs)))
            return std::nullopt;
        ctx->ClearState();
        size_t count = 0;
        if (!bind_vertices(v, mesh, f, look, shape, count)) return std::nullopt;
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = UINT(count * stride);
        bd.BindFlags = D3D11_BIND_STREAM_OUTPUT;
        ComPtr<ID3D11Buffer> out, read;
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &out))) return std::nullopt;
        bd.BindFlags = 0;
        bd.Usage = D3D11_USAGE_STAGING;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &read))) return std::nullopt;
        const UINT start = 0;
        ctx->GSSetShader(gs.Get(), nullptr, 0);
        ctx->SOSetTargets(1, out.GetAddressOf(), &start);
        ctx->Draw(UINT(count), 0);
        ctx->SOSetTargets(0, nullptr, nullptr);
        ctx->CopyResource(read.Get(), out.Get());
        finish();
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(ctx->Map(read.Get(), 0, D3D11_MAP_READ, 0, &m))) throw DeviceLost{};
        Shape3 r;
        size_t at = 0;
        for (const auto& [name, n] : names) {
            std::vector<Four> values(count, Four{0, 0, 0, 0});
            for (size_t k = 0; k < count; ++k) std::memcpy(values[k].data(), static_cast<const uint8_t*>(m.pData) + k * stride + at, n * 4);
            at += n * 4;
            if (n == 4 && r.clip.empty() && (_stricmp(name.c_str(), "SV_POSITION") == 0 || _stricmp(name.c_str(), "POSITION") == 0)) r.clip = std::move(values);
            else r.outputs.emplace_back(name, std::move(values));
        }
        ctx->Unmap(read.Get(), 0);
        if (r.clip.empty()) return std::nullopt;
        return r;
    }

    // A full-screen shader takes its square as -1 to 1 or as 0 to 1: the one that covers the
    // screen is right.
    bool wants_unit_square(Vertices v) {
        const auto covers = [&](bool unit) {
            v.unit_square = unit;
            const auto got = capture(v, standin_mesh(StandInShape::Screen, 0.25f), facts(v, StandInShape::Screen, kTrySize, 0), standin_looks()[0],
                                     StandInShape::Screen);
            if (!got) return 0.0f;
            float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
            for (const Four& c : got->clip) {
                if (!usable(c)) return 0.0f;
                for (size_t k = 0; k < 2; ++k) {
                    lo[k] = std::min(lo[k], c[k] / c[3]);
                    hi[k] = std::max(hi[k], c[k] / c[3]);
                }
            }
            float area = 1, whole = 1;
            for (size_t k = 0; k < 2; ++k) {
                area *= std::max(0.0f, std::min(hi[k], 1.0f) - std::max(lo[k], -1.0f)) / 2;
                whole *= std::max(1.0f, (hi[k] - lo[k]) / 2);
            }
            return area / whole;   // more than the screen is as wrong as less
        };
        return covers(true) > covers(false) + 0.05f;
    }

    // --------------------------------------------------------------- drawing --

    std::optional<RawPicture> draw(const Vertices& v, const ExeShader& pixel, Shader& ps, StandInShape shape, const StandInLook& look, int size,
                                   double seconds) {
        uint32_t targets = 0;
        std::array<bool, 8> whole_numbers{};
        for (const auto& e : ps.program.osgn)
            if (_stricmp(e.semantic.c_str(), "SV_TARGET") == 0 && e.semanticIndex < 8) {
                targets = std::max(targets, e.semanticIndex + 1);
                whole_numbers[e.semanticIndex] = e.componentType != 3;
            }
        const auto target = [&](DXGI_FORMAT format, UINT bind, bool read, ComPtr<ID3D11Texture2D>& tex) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width = d.Height = UINT(size);
            d.MipLevels = d.ArraySize = 1;
            d.Format = format;
            d.SampleDesc.Count = 1;
            d.Usage = read ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT;
            d.BindFlags = bind;
            d.CPUAccessFlags = read ? UINT(D3D11_CPU_ACCESS_READ) : 0;
            if (FAILED(dev->CreateTexture2D(&d, nullptr, &tex))) {
                if (device_gone(dev.Get())) throw DeviceLost{};
                return false;
            }
            return true;
        };
        ctx->ClearState();
        std::array<ComPtr<ID3D11Texture2D>, 8> tex, tex_read;
        std::array<ComPtr<ID3D11RenderTargetView>, 8> rtv;
        std::array<ID3D11RenderTargetView*, 8> bound{};
        const float zero[4] = {0, 0, 0, 0};
        for (uint32_t k = 0; k < targets; ++k) {
            const DXGI_FORMAT format = whole_numbers[k] ? DXGI_FORMAT_R32G32B32A32_UINT : DXGI_FORMAT_R32G32B32A32_FLOAT;
            if (!target(format, D3D11_BIND_RENDER_TARGET, false, tex[k]) || !target(format, 0, true, tex_read[k])) return std::nullopt;
            if (FAILED(dev->CreateRenderTargetView(tex[k].Get(), nullptr, &rtv[k]))) return std::nullopt;
            ctx->ClearRenderTargetView(rtv[k].Get(), zero);
            bound[k] = rtv[k].Get();
        }
        ComPtr<ID3D11Texture2D> depth, depth_read;
        ComPtr<ID3D11DepthStencilView> dsv;
        if (!target(DXGI_FORMAT_D32_FLOAT_S8X24_UINT, D3D11_BIND_DEPTH_STENCIL, false, depth) ||
            !target(DXGI_FORMAT_D32_FLOAT_S8X24_UINT, 0, true, depth_read) ||
            FAILED(dev->CreateDepthStencilView(depth.Get(), nullptr, &dsv)))
            return std::nullopt;
        ctx->ClearDepthStencilView(dsv.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

        const StandInFacts f = facts(v, shape, size, seconds, has_uniform(pixel, {"InterleaveParams"}));
        size_t count = 0;
        if (!bind_vertices(v, standin_mesh(shape), f, look, shape, count)) return std::nullopt;
        const bool whole = v.needs.screen || has_uniform(pixel, {"ClipToWorld", "ClipSpaceToShadowMap", "SsaoParams"});
        const Stage st = stage(pixel, ps.program, shape, whole, look, size);
        for (const auto& [reg, view] : st.textures) ctx->PSSetShaderResources(reg, 1, &view);
        for (const auto& [reg, sampler] : st.samplers) ctx->PSSetSamplers(reg, 1, &sampler);
        const std::vector<uint8_t> cb = cbuffer_data(pixel, ps.program, f, look);
        const ComPtr<ID3D11Buffer> b = buffer(cb.data(), cb.size(), D3D11_BIND_CONSTANT_BUFFER);
        ctx->PSSetConstantBuffers(0, 1, b.GetAddressOf());
        ctx->PSSetShader(ps.ps.Get(), nullptr, 0);
        const D3D11_VIEWPORT viewport{0, 0, float(size), float(size), 0, 1};
        ctx->RSSetViewports(1, &viewport);
        ctx->RSSetState(raster.Get());
        ctx->OMSetDepthStencilState(depth_state.Get(), 1);
        ctx->OMSetRenderTargets(targets, targets ? bound.data() : nullptr, dsv.Get());
        ctx->Draw(UINT(count), 0);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        for (uint32_t k = 0; k < targets; ++k) ctx->CopyResource(tex_read[k].Get(), tex[k].Get());
        ctx->CopyResource(depth_read.Get(), depth.Get());
        finish();

        RawPicture raw;
        raw.size = size;
        const size_t n = size_t(size) * size_t(size);
        D3D11_MAPPED_SUBRESOURCE m;
        for (uint32_t k = 0; k < targets; ++k) {
            if (FAILED(ctx->Map(tex_read[k].Get(), 0, D3D11_MAP_READ, 0, &m))) throw DeviceLost{};
            std::vector<float> o(n * 4);
            for (int y = 0; y < size; ++y) {
                const auto* row = static_cast<const uint8_t*>(m.pData) + size_t(y) * m.RowPitch;
                float* to = &o[size_t(y) * size_t(size) * 4];
                if (whole_numbers[k])
                    for (int x = 0; x < size * 4; ++x) to[x] = float(reinterpret_cast<const uint32_t*>(row)[x]);
                else std::memcpy(to, row, size_t(size) * 16);
            }
            ctx->Unmap(tex_read[k].Get(), 0);
            raw.outputs.push_back(std::move(o));
        }
        if (FAILED(ctx->Map(depth_read.Get(), 0, D3D11_MAP_READ, 0, &m))) throw DeviceLost{};
        raw.depth.resize(n);
        raw.drawn.resize(n);
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const auto* t = static_cast<const uint8_t*>(m.pData) + size_t(y) * m.RowPitch + size_t(x) * 8;
                const size_t i = size_t(y) * size_t(size) + size_t(x);
                std::memcpy(&raw.depth[i], t, 4);
                raw.drawn[i] = t[4];
            }
        ctx->Unmap(depth_read.Get(), 0);
        return raw;
    }

    // ---------------------------------------------------------------- pixels --

    // The vertex shader of @p partner, or one of ours when it is -1.
    std::optional<Vertices> vertices_for(int partner, const Shader& ps, bool screen) {
        Vertices v;
        if (partner >= 0) {
            v.game = &of->shaders[size_t(partner)];
            v.shader = &shader(uint32_t(partner));
            if (v.shader->refused) return std::nullopt;
            v.sigs = sigs_of(v.shader->program);
            v.needs = v.shader->needs;
            return v;
        }
        const std::string source = standin_vertex_source(ps.program, screen);
        ComPtr<ID3DBlob> code;
        if (FAILED(compile_shader(source, "main", "vs_5_0", &code))) return std::nullopt;
        const auto* p = static_cast<const uint8_t*>(code->GetBufferPointer());
        v.code.assign(p, p + code->GetBufferSize());
        // The driver would draw rubbish when an input is not where the pixel shader looks for it.
        const dxbc::Program own = dxbc::decode(v.code.data(), v.code.size());
        for (const auto& want : ps.program.isgn) {
            if (want.systemValue > 1 || !want.rwMask) continue;
            const bool there = std::any_of(own.osgn.begin(), own.osgn.end(), [&](const dxbc::SigElement& e) {
                return e.reg == want.reg && e.semanticIndex == want.semanticIndex && (want.mask & ~e.mask) == 0 &&
                       _stricmp(e.semantic.c_str(), want.semantic.c_str()) == 0;
            });
            if (!there) return std::nullopt;
        }
        if (FAILED(dev->CreateVertexShader(v.code.data(), v.code.size(), nullptr, &v.ours))) return std::nullopt;
        v.sigs = sigs_of(own);
        v.needs.screen = screen;
        return v;
    }

    static bool works_on_the_scene(const ExeShader& s) {   // a full-screen step, going by what it reads
        return has_uniform(s, {"ClipToWorld", "ClipToView", "InvProjection", "PrevViewProjection", "SsaoParams", "ClipSpaceToShadowMap"});
    }

    static StandInShape best_shape(const ExeShader& s, const VertexNeeds* vs) {
        if (vs && vs->screen) return StandInShape::Screen;
        if (vs && vs->particles) return StandInShape::Screen;
        if (has_uniform(s, {"WorldViewProjectionInv"})) return StandInShape::Box;
        if (has_uniform(s, {"wtr"}) || (vs && vs->water)) return StandInShape::Ground;
        if (s.kind == ExeShaderKind::Vertex && vs && (vs->bones || vs->wind)) return StandInShape::Column;
        return StandInShape::Sphere;
    }

    // Every input the pixel shader reads comes out of @p vs in the same register. A few of the
    // program's pairs do not fit: the game never draws with them as they are.
    static bool fit(const dxbc::Program& vs, const dxbc::Program& ps) {
        return std::all_of(ps.isgn.begin(), ps.isgn.end(), [&](const dxbc::SigElement& want) {
            // VFACE: the card itself says which side is seen.
            return want.systemValue != 0 || !want.rwMask || _stricmp(want.semantic.c_str(), "VFACE") == 0 || std::any_of(vs.osgn.begin(), vs.osgn.end(), [&](const dxbc::SigElement& e) {
                return e.reg == want.reg && e.semanticIndex == want.semanticIndex && _stricmp(e.semantic.c_str(), want.semantic.c_str()) == 0;
            });
        });
    }

    // Its passes, the one to try first in front: a plain vertex shader, and one that writes color.
    std::vector<const ExeShaderPass*> partners(const ExeShader& s) {
        std::vector<const ExeShaderPass*> out;
        const dxbc::Program& own = shader(uint32_t(&s - of->shaders.data())).program;
        for (const ExeShaderPass& p : s.passes)
            if (p.partner >= 0 && !shader(uint32_t(p.partner)).needs.nowhere && fit(shader(uint32_t(p.partner)).program, own) && std::none_of(out.begin(), out.end(), [&](const auto* q) { return q->partner == p.partner; })) out.push_back(&p);
        const bool scene = works_on_the_scene(s);
        const auto rank = [&](const ExeShaderPass* p) {
            const VertexNeeds& n = shader(uint32_t(p->partner)).needs;
            return (scene && !n.screen ? 8 : 0) + (n.bones ? 4 : 0) + (n.wind ? 2 : 0) + (n.rows ? 1 : 0);
        };
        std::stable_sort(out.begin(), out.end(), [&](const auto* a, const auto* b) { return rank(a) < rank(b); });
        if (out.size() > 3) out.resize(3);
        return out;
    }

    static float worth(const Developed& d) {
        if (!d.drawn) return 0;
        const float share = float(double(d.varied) / double(d.drawn));
        const float area = float(double(d.drawn) * 4 / double(d.rgba.size()));   // a sliver of the shape says less
        return share < 0.02f ? 0.0f : d.contrast * std::min(1.0f, share / 0.25f) * (d.scaled ? 0.8f : 1.0f) * (0.05f + 0.95f * std::min(1.0f, area / 0.3f));
    }

    static std::array<float, 3> backdrop(const std::string& view, uint64_t state, const std::array<float, 3>& asked) {
        // A pass that multiplies what is behind it shows nothing on black.
        const uint32_t blend = uint32_t((state >> 12) & 0xffff), src = blend & 15, dst = (blend >> 4) & 15;
        if (view == "On screen" && blend && (src == 9 || (src == 1 && dst >= 3))) return {0.72f, 0.72f, 0.70f};
        return asked;
    }

    Plan plan_pixel(uint32_t place, StandInShape asked) {
        const ExeShader& s = of->shaders[place];
        Shader& ps = shader(place);
        Plan best;
        best.why = "The graphics driver refused it.";
        best.failed = true;
        if (ps.refused) return best;
        std::vector<const ExeShaderPass*> with = partners(s);
        const bool alone = with.empty();   // with a vertex shader of ours, and the pass it has all the same
        if (alone) with.push_back(s.passes.empty() ? nullptr : &s.passes.front());
        float most = -1;
        size_t drawn = 0;
        for (const ExeShaderPass* pass : with) {
            const bool screen = alone && (asked == StandInShape::Screen || (asked == StandInShape::Best && !input(ps.program, "NORMAL", 0) &&
                                                                            !input(ps.program, "TEXCOORD", 1) && !input(ps.program, "COLOR", 0)));
            std::optional<Vertices> v = vertices_for(alone ? -1 : pass->partner, ps, screen);
            if (!v) continue;
            Plan plan;
            plan.pass = pass;
            plan.partner = alone ? -1 : pass->partner;
            plan.shape = v->needs.screen ? StandInShape::Screen : asked == StandInShape::Best ? best_shape(s, &v->needs) : asked;
            plan.fixed_shape = v->game && (v->needs.screen || v->needs.particles);
            if (v->needs.screen && v->game) plan.unit_square = v->unit_square = wants_unit_square(*v);
            const uint64_t state = pass ? pass->render_state : 0;
            const uint32_t flags = pass ? pass->flags : 0;
            const auto& looks = standin_looks();
            for (size_t k = 0; k < looks.size() && most < kGood; ++k) {
                const auto raw = draw(*v, s, ps, plan.shape, looks[k], kTrySize, 0.4);
                if (!raw) break;
                for (const std::string& view : raw_views(*raw, flags)) {
                    const auto back = backdrop(view, state, ShaderPictureAsk{}.background);
                    const Developed d = develop(*raw, view, state, flags, back);
                    // What the game puts on the screen comes first, then what else it writes.
                    const float w = worth(d) * (view == "On screen" ? 1.0f : view == "Color" ? 0.8f : view == "Alpha" ? 0.45f : view == "Depth" ? 0.12f : 0.6f);
                    if (w <= most && !(d.drawn > 0 && drawn == 0)) continue;
                    most = std::max(w, d.drawn > 0 && drawn == 0 ? 0.0f : most);
                    drawn = std::max(drawn, d.drawn);
                    plan.look = k;
                    plan.view = view;
                    plan.failed = false;
                    plan.kind = !d.drawn ? ShaderPictureKind::Nothing : w > 0 && view != "Depth" ? ShaderPictureKind::Varied : ShaderPictureKind::Flat;
                    best = plan;
                }
            }
            if (most >= kGood) break;
        }
        if (best.failed && best.why.empty()) best.why = "The graphics driver refused it.";
        if (best.kind == ShaderPictureKind::Flat) {
            const bool no_color = best.pass && !(game_write_mask(best.pass->flags) & 7);
            if (paints_one_color(ps.program)) best.kind = ShaderPictureKind::Plain;
            else if (best.view == "Depth" && no_color) best.kind = ShaderPictureKind::Varied;   // the depth is what it is for
        }
        return best;
    }

    void paint_pixel(uint32_t place, const ShaderPictureAsk& ask, const Plan& plan, ShaderPicture& out) {
        const ExeShader& s = of->shaders[place];
        Shader& ps = shader(place);
        std::optional<Vertices> v = vertices_for(plan.partner, ps, plan.shape == StandInShape::Screen);
        if (ps.refused || !v) return;
        v->unit_square = plan.unit_square;
        const auto raw = draw(*v, s, ps, plan.shape, standin_looks()[plan.look], ask.size, ask.seconds);
        if (!raw) return;
        const uint64_t state = plan.pass ? plan.pass->render_state : 0;
        const uint32_t flags = plan.pass ? plan.pass->flags : 0;
        out.views = raw_views(*raw, flags);
        out.view = std::find(out.views.begin(), out.views.end(), ask.view) != out.views.end() ? ask.view : plan.view;
        Developed d = develop(*raw, out.view, state, flags, backdrop(out.view, state, ask.background));
        out.kind = plan.kind;
        out.rgba = std::move(d.rgba);
        out.varied = d.varied;
        out.drawn = d.drawn;
        out.moves = reads_clock(s.view.uniforms) || (v->game && reads_clock(v->game->view.uniforms));
        // In words.
        const bool no_color = !out.views.empty() && out.views.front() != "On screen";
        if (!d.drawn) out.note = "It drew no pixel with any of the values that were tried.";
        else if (out.view == "Depth") out.note = std::string(no_color ? "The game keeps no color from it. " : out.kind == ShaderPictureKind::Plain ? "It writes one flat color. " : "") + "This is the depth: dark is near.";
        else if (out.kind == ShaderPictureKind::Plain) out.note = "One flat color: nothing in its code differs from pixel to pixel.";
        else if (out.kind == ShaderPictureKind::Flat) out.note = "One flat color with these stand-ins.";
        else if (out.view == "Alpha") out.note = "This is the alpha it writes.";
        else if (out.view.rfind("Output", 0) == 0) out.note = "This is one of the " + std::to_string(raw->outputs.size()) + " pictures it writes at once.";
        else if (out.view == "Color") out.note = no_color ? "The game keeps no color from it. This is what the code gives." : "This is its color, before it goes on the screen.";
        if (d.scaled && d.drawn && out.view != "Depth") out.note += out.note.empty() ? "Brightness set to fit." : " Brightness set to fit.";
    }

    // -------------------------------------------------------------- vertices --

    // How much of the picture the shape covers, and whether it is in one piece.
    static float fits(const Shape3& s) {
        float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
        size_t good = 0;
        for (size_t k = 0; k < s.clip.size(); ++k) {
            if (!usable(s.clip[k])) continue;
            ++good;
            for (size_t c = 0; c < 2; ++c) {
                const float x = std::clamp(s.clip[k][c] / s.clip[k][3], -1.0f, 1.0f);
                lo[c] = std::min(lo[c], x);
                hi[c] = std::max(hi[c], x);
            }
        }
        if (!good) return 0;
        return float(good) / float(s.clip.size()) * std::min(1.0f, (hi[0] - lo[0]) * (hi[1] - lo[1]));
    }

    Plan plan_vertex(uint32_t place, StandInShape asked) {
        const ExeShader& s = of->shaders[place];
        Shader& vs = shader(place);
        Plan best;
        best.failed = true;
        best.why = "The graphics driver refused it.";
        if (vs.refused) return best;
        for (const ExeShaderPass& p : s.passes)
            if (!best.pass) best.pass = &p;
        best.partner = best.pass ? best.pass->partner : -1;
        Vertices v{&s, &vs, {}, {}, sigs_of(vs.program), vs.needs, false};
        best.shape = vs.needs.screen ? StandInShape::Screen : asked == StandInShape::Best ? best_shape(s, &vs.needs) : asked;
        best.fixed_shape = vs.needs.screen || vs.needs.particles;
        if (vs.needs.screen) best.unit_square = v.unit_square = wants_unit_square(v);
        float most = -1;
        for (size_t k = 0; k < standin_looks().size() && most < 0.1f; ++k) {
            const auto got = capture(v, standin_mesh(best.shape, 0.5f), facts(v, best.shape, kTrySize, 0.4), standin_looks()[k], best.shape);
            if (!got) break;
            best.failed = false;
            if (const float w = fits(*got); w > most) {
                most = w;
                best.look = k;
            }
        }
        best.kind = most > 0 ? ShaderPictureKind::Varied : ShaderPictureKind::Nothing;
        best.view = "Shape";
        return best;
    }

    void paint_vertex(uint32_t place, const ShaderPictureAsk& ask, const Plan& plan, ShaderPicture& out);
    Plan plan_compute(uint32_t place);
    void paint_compute(uint32_t place, const ShaderPictureAsk& ask, const Plan& plan, ShaderPicture& out);
    struct Written {
        std::vector<float> rgba;      // size * size * 4
        std::vector<uint8_t> there;
        bool counts = false;          // whole numbers
    };
    std::optional<std::vector<Written>> run(uint32_t place, const StandInLook& look, int size, double seconds);
    static Developed develop_written(const Written& w, int from, int size, const std::array<float, 3>& background, std::string& note);

    ShaderPicture paint(const ShaderPictureAsk& ask) {
        ShaderPicture out;
        out.size = std::clamp(ask.size, 16, 1024);
        const uint32_t place = ask.shader;
        const ExeShaderKind kind = of->shaders[place].kind;
        const auto key = std::pair{place, ask.shape};
        auto it = plans.find(key);
        if (it == plans.end()) {
            Plan p = kind == ExeShaderKind::Pixel ? plan_pixel(place, ask.shape)
                     : kind == ExeShaderKind::Vertex ? plan_vertex(place, ask.shape)
                                                     : plan_compute(place);
            it = plans.emplace(key, std::move(p)).first;
        }
        const Plan& plan = it->second;
        out.shape = plan.shape;
        out.fixed_shape = plan.fixed_shape;
        out.partner = plan.partner;
        out.pass = plan.pass ? plan.pass->name : "";
        out.note = plan.why;
        if (plan.failed) return out;
        ShaderPictureAsk sized = ask;
        sized.size = out.size;
        if (kind == ExeShaderKind::Pixel) paint_pixel(place, sized, plan, out);
        else if (kind == ExeShaderKind::Vertex) paint_vertex(place, sized, plan, out);
        else paint_compute(place, sized, plan, out);
        return out;
    }
};

// ----------------------------------------------------- pictures of vertices --

namespace {

// Triangles on a picture, three times as fine as it, without the graphics card.
struct Canvas {
    int size, fine;
    std::vector<float> depth;
    std::vector<std::array<float, 3>> color;
    std::vector<uint8_t> there;

    explicit Canvas(int s) : size(s), fine(s <= 256 ? s * 3 : s * 2), depth(size_t(fine) * size_t(fine), 1e30f),
                             color(depth.size()), there(depth.size(), 0) {}

    struct Corner {
        float x, y, z, w;   // on the fine picture; w: 1 / the distance
    };
    template <class Shade> void triangle(const Corner& a, const Corner& b, const Corner& c, const Shade& shade) {
        const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (!(std::abs(area) > 1e-6f)) return;
        const int x0 = std::max(0, int(std::floor(std::min({a.x, b.x, c.x})))), x1 = std::min(fine - 1, int(std::ceil(std::max({a.x, b.x, c.x}))));
        const int y0 = std::max(0, int(std::floor(std::min({a.y, b.y, c.y})))), y1 = std::min(fine - 1, int(std::ceil(std::max({a.y, b.y, c.y}))));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const float px = float(x) + 0.5f, py = float(y) + 0.5f;
                const float wa = ((b.x - px) * (c.y - py) - (b.y - py) * (c.x - px)) / area;
                const float wb = ((c.x - px) * (a.y - py) - (c.y - py) * (a.x - px)) / area;
                const float wc = 1 - wa - wb;
                if (wa < 0 || wb < 0 || wc < 0) continue;
                const float z = wa * a.z + wb * b.z + wc * c.z;
                const size_t i = size_t(y) * size_t(fine) + size_t(x);
                if (z >= depth[i]) continue;
                std::array<float, 3> to;
                if (!shade(wa, wb, wc, area, to)) continue;
                depth[i] = z;
                color[i] = to;
                there[i] = 1;
            }
    }

    void picture(const std::array<float, 3>& background, std::vector<uint8_t>& rgba, std::vector<uint8_t>& drawn) const {
        const int n = fine / size;
        rgba.assign(size_t(size) * size_t(size) * 4, 255);
        drawn.assign(size_t(size) * size_t(size), 0);
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                float sum[3] = {};
                int hits = 0;
                for (int j = 0; j < n; ++j)
                    for (int i = 0; i < n; ++i) {
                        const size_t k = size_t(y * n + j) * size_t(fine) + size_t(x * n + i);
                        for (size_t c = 0; c < 3; ++c) sum[c] += there[k] ? color[k][c] : background[c];
                        hits += there[k];
                    }
                const size_t at = size_t(y) * size_t(size) + size_t(x);
                for (size_t c = 0; c < 3; ++c) rgba[at * 4 + c] = uint8_t(std::clamp(sum[c] / float(n * n), 0.0f, 1.0f) * 255.0f + 0.5f);
                drawn[at] = hits > 0;
            }
    }
};

} // namespace

void ShaderPainter::Impl::paint_vertex(uint32_t place, const ShaderPictureAsk& ask, const Plan& plan, ShaderPicture& out) {
    const ExeShader& s = of->shaders[place];
    Shader& vs = shader(place);
    Vertices v{&s, &vs, {}, {}, sigs_of(vs.program), vs.needs, plan.unit_square};
    const std::vector<StandInVertex> mesh = standin_mesh(plan.shape, 0.5f);
    const StandInFacts f = facts(v, plan.shape, ask.size, ask.seconds);
    const auto got = capture(v, mesh, f, standin_looks()[plan.look], plan.shape);
    if (!got) return;
    out.kind = plan.kind;
    out.moves = reads_clock(s.view.uniforms);
    out.views = {"Shape"};
    for (const auto& [name, values] : got->outputs) out.views.push_back(name);
    out.view = std::find(out.views.begin(), out.views.end(), ask.view) != out.views.end() ? ask.view : "Shape";

    // Where the shape would be without the shader's own work: its place and the camera, no more.
    const bool grid = !vs.needs.particles;
    std::vector<Four> plain;
    float moved = 0;
    if (grid && !vs.needs.screen)
        for (size_t k = 0; k < mesh.size(); ++k) {
            const Vec3 p{mesh[k].pos.x + kStandInPlace.x, mesh[k].pos.y + kStandInPlace.y, mesh[k].pos.z + kStandInPlace.z};
            Four c{};
            for (size_t j = 0; j < 4; ++j) c[j] = p.x * f.camera.both.m[j] + p.y * f.camera.both.m[4 + j] + p.z * f.camera.both.m[8 + j] + f.camera.both.m[12 + j];
            plain.push_back(c);
            if (usable(got->clip[k]))
                for (size_t j = 0; j < 2; ++j) moved = std::max(moved, std::abs(c[j] / c[3] - got->clip[k][j] / got->clip[k][3]));
        }

    // Off the picture, or far too small or big: made to fit.
    float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
    for (const Four& c : got->clip)
        if (usable(c))
            for (size_t j = 0; j < 2; ++j) {
                lo[j] = std::min(lo[j], c[j] / c[3]);
                hi[j] = std::max(hi[j], c[j] / c[3]);
            }
    float gain = 1, mid[2] = {0, 0};
    bool fitted = false;
    if (hi[0] >= lo[0]) {
        const float span = std::max({hi[0] - lo[0], hi[1] - lo[1], 1e-6f});
        const bool out_of_view = lo[0] > 0.9f || hi[0] < -0.9f || lo[1] > 0.9f || hi[1] < -0.9f || span < 0.4f || span > 6;
        if (grid && (vs.needs.screen || out_of_view)) {
            gain = 1.7f / span;
            for (size_t j = 0; j < 2; ++j) mid[j] = (lo[j] + hi[j]) / 2;
            fitted = !vs.needs.screen;
        }
    }

    Canvas canvas(ask.size);
    const Mat4 back = inverse(f.camera.both);
    const auto corner = [&](const Four& c) {
        const float x = (c[0] / c[3] - mid[0]) * gain, y = (c[1] / c[3] - mid[1]) * gain;
        return Canvas::Corner{(x * 0.5f + 0.5f) * float(canvas.fine), (0.5f - y * 0.5f) * float(canvas.fine), c[2] / c[3], 1 / c[3]};
    };
    const auto world = [&](const Four& c) {
        float w[4] = {};
        for (size_t j = 0; j < 4; ++j)
            for (size_t k = 0; k < 4; ++k) w[j] += c[k] * back.m[k * 4 + j];
        return Vec3{w[0] / w[3], w[1] / w[3], w[2] / w[3]};
    };
    const std::vector<Four>* values = nullptr;
    for (const auto& [name, all] : got->outputs)
        if (name == out.view) values = &all;
    float least = 0, most = 1;
    if (values) {
        least = 1e30f;
        most = -1e30f;
        for (const Four& c : *values)
            for (size_t j = 0; j < 3; ++j)
                if (std::isfinite(c[j])) {
                    least = std::min(least, c[j]);
                    most = std::max(most, c[j]);
                }
        if (least >= 0 && most <= 1.001f) least = 0, most = 1;
        if (!(most > least)) most = least + 1;
    }
    const Vec3 sun = norm({standin_sun().x + 0.4f, standin_sun().y + 0.5f, standin_sun().z});
    const float line = std::max(1.0f, float(canvas.fine) / 330.0f);
    const auto edges = [&](size_t k, const Canvas::Corner (&c)[3], float wa, float wb, float wc, float area) {
        // Near a line of the grid; the line across each little square is left out.
        const auto side = [&](const Canvas::Corner& p, const Canvas::Corner& q, float w) {
            return w * std::abs(area) / std::max(1e-6f, std::hypot(p.x - q.x, p.y - q.y));
        };
        const bool first = (k / 3) % 2 == 0;   // a, b, c and then a, c, d
        float reach = side(c[1], c[2], wa);
        reach = std::min(reach, first ? side(c[0], c[1], wc) : side(c[2], c[0], wb));
        return reach < line;
    };
    // The untouched shape as thin lines behind it, when the shader bends it.
    const bool bends = grid && !vs.needs.screen && !fitted && moved > 0.03f;
    if (bends && !values)
        for (size_t k = 0; k + 2 < plain.size(); k += 3) {
            const Canvas::Corner c[3] = {corner(plain[k]), corner(plain[k + 1]), corner(plain[k + 2])};
            Canvas::Corner behind[3] = {c[0], c[1], c[2]};
            for (auto& b : behind) b.z += 10;
            canvas.triangle(behind[0], behind[1], behind[2], [&](float wa, float wb, float wc, float area, std::array<float, 3>& to) {
                if (!edges(k, c, wa, wb, wc, area)) return false;
                to = {0.36f, 0.38f, 0.42f};
                return true;
            });
        }
    for (size_t k = 0; k + 2 < got->clip.size(); k += 3) {
        const Four &a = got->clip[k], &b = got->clip[k + 1], &c = got->clip[k + 2];
        if (!usable(a) || !usable(b) || !usable(c)) continue;
        const Canvas::Corner q[3] = {corner(a), corner(b), corner(c)};
        Vec3 n = vs.needs.screen ? Vec3{0, 1, 0} : cross(sub(world(b), world(a)), sub(world(c), world(a)));
        const float length = std::sqrt(dot(n, n));
        n = length > 1e-9f && std::isfinite(length) ? norm(n) : Vec3{0, 1, 0};
        if (!vs.needs.screen && dot(n, sub(f.camera.eye, world(a))) < 0) n = {-n.x, -n.y, -n.z};
        const float light = 0.28f + 0.72f * std::max(0.0f, dot(n, sun));
        canvas.triangle(q[0], q[1], q[2], [&](float wa, float wb, float wc, float area, std::array<float, 3>& to) {
            const bool edge = grid && edges(k, q, wa, wb, wc, area);
            if (values) {
                const float da = wa * q[0].w, db = wb * q[1].w, dc = wc * q[2].w, sum = da + db + dc;
                for (size_t j = 0; j < 3; ++j) {
                    const float x = ((*values)[k][j] * da + (*values)[k + 1][j] * db + (*values)[k + 2][j] * dc) / sum;
                    to[j] = std::isfinite(x) ? (x - least) / (most - least) : 0.0f;
                }
                return true;
            }
            const std::array<float, 3> fill{0.42f, 0.66f, 0.86f};
            for (size_t j = 0; j < 3; ++j) to[j] = edge ? 0.10f + 0.12f * light : fill[j] * light;
            return true;
        });
    }
    std::vector<uint8_t> drawn;
    canvas.picture(ask.background, out.rgba, drawn);
    Developed d;
    d.rgba = out.rgba;
    measure(d, drawn);
    out.varied = d.varied;
    out.drawn = d.drawn;
    if (out.kind != ShaderPictureKind::Nothing && !d.drawn) out.kind = ShaderPictureKind::Nothing;
    if (out.kind == ShaderPictureKind::Nothing) out.note = "Every point ends up in one place, or behind the camera, with the values that were tried.";
    else if (values) out.note = "What it hands to the pixel shader as " + out.view + ", as colors.";
    else if (vs.needs.particles) out.note = "The squares it puts into the air, one for each particle.";
    else if (vs.needs.screen) out.note = moved > 0 ? "" : "It covers the screen with a flat square.";
    else if (bends) out.note = "What it does to the shape. The gray lines are the shape as it was.";
    else out.note = "It puts the shape in its place and does not bend it.";
    if (fitted) out.note += " Size set to fit.";
}

// ----------------------------------------------------------------- compute --

namespace {
struct Uav {
    uint32_t reg = 0;
    bool counts = false;    // whole numbers
    bool read = false;      // the shader reads it too
};
std::vector<Uav> uavs_of(const dxbc::Program& p) {
    std::vector<Uav> out;
    for (const auto& in : p.code) {
        if (in.opcode == dxbc::kDclUavTyped && in.payload.size() >= 3) {   // the operand's words, then what it holds
            const uint32_t type = in.payload[2] & 15;   // 1 unorm, 2 snorm, 3 int, 4 uint, 5 float
            out.push_back({in.payload[1], type == 3 || type == 4, false});
        }
        if (in.opcode == 163 && in.ops.size() > 2)   // ld_uav_typed
            for (Uav& u : out)
                if (in.ops[2].type == dxbc::kOpUav && in.ops[2].reg() == u.reg) u.read = true;
    }
    return out;
}
// Pixels a side of what it reads and writes: a table of brightness has 256 places.
int compute_size(const dxbc::Program& p) {
    const auto all = uavs_of(p);
    return std::any_of(all.begin(), all.end(), [](const Uav& u) { return u.counts; }) ? 256 : 128;
}
} // namespace

std::optional<std::vector<ShaderPainter::Impl::Written>> ShaderPainter::Impl::run(uint32_t place, const StandInLook& look, int size, double seconds) {
    const ExeShader& s = of->shaders[place];
    Shader& cs = shader(place);
    if (cs.refused) return std::nullopt;
    std::array<uint32_t, 3> group{1, 1, 1};
    for (const auto& in : cs.program.code)
        if (in.opcode == dxbc::kDclThreadGroup)
            for (size_t k = 0; k < 3 && k < in.payload.size(); ++k) group[k] = std::max(1u, in.payload[k]);
    ctx->ClearState();
    const std::vector<Uav> uavs = uavs_of(cs.program);
    if (uavs.empty()) return std::nullopt;
    StandInFacts f;
    f.camera = standin_camera(StandInShape::Screen);
    f.size = size;
    f.seconds = seconds;
    const Stage st = stage(s, cs.program, StandInShape::Screen, true, look, size);
    for (const auto& [reg, view] : st.textures) {
        // Without a name a compute shader's input is the scene.
        ID3D11ShaderResourceView* use = view;
        for (const auto& r : cs.program.resources)
            if (r.reg == reg && r.dim == 3 && std::none_of(s.slots.begin(), s.slots.end(), [&](const auto& q) { return uint32_t(q.slot) == reg; }))
                use = standin(reg == 0 ? StandInTexture::Scene : StandInTexture::SceneBlurred, 3, StandInShape::Screen, StandInView::Whole, size);
        ctx->CSSetShaderResources(reg, 1, &use);
    }
    for (const auto& [reg, sampler] : st.samplers) ctx->CSSetSamplers(reg, 1, &sampler);
    const std::vector<uint8_t> cb = cbuffer_data(s, cs.program, f, look);
    const ComPtr<ID3D11Buffer> b = buffer(cb.data(), cb.size(), D3D11_BIND_CONSTANT_BUFFER);
    ctx->CSSetConstantBuffers(0, 1, b.GetAddressOf());
    ctx->CSSetShader(cs.cs.Get(), nullptr, 0);
    std::vector<ComPtr<ID3D11Texture2D>> tex(uavs.size()), read(uavs.size());
    std::vector<ComPtr<ID3D11UnorderedAccessView>> views(uavs.size());
    const StandInScene scene(standin_camera(StandInShape::Screen), StandInShape::Screen, StandInView::Whole, size);
    const StandInPixels start = scene.pixels(StandInTexture::SceneBlurred);
    for (size_t k = 0; k < uavs.size(); ++k) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = d.Height = UINT(size);
        d.MipLevels = d.ArraySize = 1;
        d.Format = uavs[k].counts ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R32G32B32A32_FLOAT;
        d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        const D3D11_SUBRESOURCE_DATA sd{start.rgba.data(), UINT(size) * 16, 0};
        if (FAILED(dev->CreateTexture2D(&d, uavs[k].read && !uavs[k].counts ? &sd : nullptr, &tex[k])) ||
            FAILED(dev->CreateUnorderedAccessView(tex[k].Get(), nullptr, &views[k])))
            return std::nullopt;
        if (uavs[k].counts) {
            const UINT none[4] = {0, 0, 0, 0};
            ctx->ClearUnorderedAccessViewUint(views[k].Get(), none);
            if (uavs[k].read) {   // how many pixels are how bright, as the step before would have counted
                std::vector<uint32_t> row(static_cast<size_t>(size));
                for (int x = 0; x < size; ++x) {
                    const float t = float(x) / float(size), a = (t - 0.62f) * 6, c = (t - 0.3f) * 12;
                    row[size_t(x)] = uint32_t(4000 * std::exp(-a * a) + 2200 * std::exp(-c * c));
                }
                const D3D11_BOX box{0, 0, 0, UINT(size), 1, 1};
                ctx->UpdateSubresource(tex[k].Get(), 0, &box, row.data(), UINT(size) * 4, 0);
            }
        } else if (!uavs[k].read) {
            const float none[4] = {kNotWritten, kNotWritten, kNotWritten, kNotWritten};
            ctx->ClearUnorderedAccessViewFloat(views[k].Get(), none);
        }
        ctx->CSSetUnorderedAccessViews(uavs[k].reg, 1, views[k].GetAddressOf(), nullptr);
        d.BindFlags = 0;
        d.Usage = D3D11_USAGE_STAGING;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(dev->CreateTexture2D(&d, nullptr, &read[k]))) return std::nullopt;
    }
    const auto groups = [&](uint32_t n) { return std::max(1u, (uint32_t(size) + n - 1) / n); };
    ctx->Dispatch(groups(group[0]), groups(group[1]), 1);
    for (size_t k = 0; k < uavs.size(); ++k) ctx->CopyResource(read[k].Get(), tex[k].Get());
    finish();
    std::vector<Written> out;
    const size_t n = size_t(size) * size_t(size);
    for (size_t k = 0; k < uavs.size(); ++k) {
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(ctx->Map(read[k].Get(), 0, D3D11_MAP_READ, 0, &m))) throw DeviceLost{};
        Written w;
        w.counts = uavs[k].counts;
        w.rgba.assign(n * 4, 0);
        w.there.assign(n, 0);
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const auto* row = static_cast<const uint8_t*>(m.pData) + size_t(y) * m.RowPitch;
                const size_t i = size_t(y) * size_t(size) + size_t(x);
                if (w.counts) {
                    const uint32_t c = reinterpret_cast<const uint32_t*>(row)[x];
                    for (size_t j = 0; j < 4; ++j) w.rgba[i * 4 + j] = float(c);
                    w.there[i] = c != 0;
                } else {
                    std::memcpy(&w.rgba[i * 4], row + size_t(x) * 16, 16);
                    w.there[i] = uavs[k].read ? std::memcmp(&w.rgba[i * 4], &start.rgba[i * 4], 16) != 0 : w.rgba[i * 4] != kNotWritten;
                }
            }
        ctx->Unmap(read[k].Get(), 0);
        out.push_back(std::move(w));
    }
    return out;
}

Developed ShaderPainter::Impl::develop_written(const Written& w, int from, int size, const std::array<float, 3>& background, std::string& note) {
    Developed d;
    int right = 0, bottom = 0;
    for (int y = 0; y < from; ++y)
        for (int x = 0; x < from; ++x)
            if (w.there[size_t(y) * size_t(from) + size_t(x)]) {
                right = std::max(right, x + 1);
                bottom = std::max(bottom, y + 1);
            }
    d.rgba.assign(size_t(size) * size_t(size) * 4, 255);
    std::vector<uint8_t> drawn(size_t(size) * size_t(size), 0);
    const auto byte = [](float v) { return uint8_t(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    const auto put = [&](int x, int y, const std::array<float, 3>& c, bool there) {
        const size_t i = size_t(y) * size_t(size) + size_t(x);
        for (size_t k = 0; k < 3; ++k) d.rgba[i * 4 + k] = byte(c[k]);
        drawn[i] = there;
    };
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) put(x, y, background, false);
    if (!right) return d;
    if (bottom == 1) {   // a row of numbers: bars
        if (right == 1) {
            for (int y = 0; y < size; ++y)
                for (int x = 0; x < size; ++x) put(x, y, {0.42f, 0.66f, 0.86f}, true);
            measure(d, drawn);
            const float v = w.rgba[0];
            note = "It writes one number: " + (v == std::floor(v) && std::abs(v) < 1e9f ? std::to_string(int64_t(v)) : std::to_string(v).substr(0, 7)) + ".";
            return d;
        }
        const int columns = w.counts ? from : right;
        float most = 0;
        for (int x = 0; x < columns; ++x) most = std::max(most, std::abs(w.rgba[size_t(x) * 4]));
        for (int x = 0; x < size; ++x) {
            const float v = std::abs(w.rgba[size_t(std::min(columns - 1, x * columns / size)) * 4]) / std::max(1e-9f, most);
            for (int y = 0; y < size; ++y) put(x, y, float(size - y) <= v * 0.92f * float(size) ? std::array<float, 3>{0.42f, 0.66f, 0.86f} : background, true);
        }
        measure(d, drawn);
        note = "It writes a row of " + std::to_string(right) + " numbers, shown as bars.";
        return d;
    }
    RawPicture raw;
    raw.size = size;
    raw.outputs.emplace_back(size_t(size) * size_t(size) * 4);
    raw.drawn.assign(size_t(size) * size_t(size), 0);
    const int across = std::max(right, bottom);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const size_t a = size_t(std::min(from - 1, y * across / size)) * size_t(from) + size_t(std::min(from - 1, x * across / size));
            const size_t i = size_t(y) * size_t(size) + size_t(x);
            std::memcpy(&raw.outputs[0][i * 4], &w.rgba[a * 4], 16);
            raw.drawn[i] = w.there[a];
        }
    d = develop(raw, "Color", 0, 0, background);
    note = "What it writes from a picture it is given.";
    return d;
}

ShaderPainter::Impl::Plan ShaderPainter::Impl::plan_compute(uint32_t place) {
    Plan best;
    best.failed = true;
    best.why = "The graphics driver refused it.";
    best.shape = StandInShape::Screen;
    best.fixed_shape = true;
    float most = -1;
    const auto& looks = standin_looks();
    const int size = compute_size(shader(place).program);
    for (size_t k = 0; k < looks.size() && most < kGood; ++k) {
        const auto got = run(place, looks[k], size, 0.4);
        if (!got) break;
        best.failed = false;
        for (size_t o = 0; o < got->size(); ++o) {
            std::string note;
            const Developed d = develop_written((*got)[o], size, kTrySize, ShaderPictureAsk{}.background, note);
            const float w = worth(d);
            if (w <= most) continue;
            most = w;
            best.look = k;
            best.view = "Output " + std::to_string(o + 1);
            best.kind = !d.drawn ? ShaderPictureKind::Nothing : w > 0 ? ShaderPictureKind::Varied : note.find("one number") != std::string::npos ? ShaderPictureKind::Plain : ShaderPictureKind::Flat;
        }
    }
    return best;
}

void ShaderPainter::Impl::paint_compute(uint32_t place, const ShaderPictureAsk& ask, const Plan& plan, ShaderPicture& out) {
    const int size = compute_size(shader(place).program);
    const auto got = run(place, standin_looks()[plan.look], size, ask.seconds);
    if (!got) return;
    for (size_t k = 0; k < got->size(); ++k) out.views.push_back("Output " + std::to_string(k + 1));
    out.view = std::find(out.views.begin(), out.views.end(), ask.view) != out.views.end() ? ask.view : plan.view;
    const size_t which = size_t(std::max(1, std::atoi(out.view.c_str() + 7)) - 1);
    out.note.clear();
    Developed d = develop_written((*got)[which], size, ask.size, ask.background, out.note);
    out.kind = plan.kind;
    out.moves = reads_clock(of->shaders[place].view.uniforms);
    out.varied = d.varied;
    out.drawn = d.drawn;
    out.rgba = std::move(d.rgba);
    if (!out.drawn) out.note = "It wrote nothing with any of the values that were tried.";
    if (d.scaled) out.note += " Brightness set to fit.";
}

// ------------------------------------------------------------------ outside --

ShaderPainter::ShaderPainter(bool software) : impl_(std::make_unique<Impl>(software)) {}
ShaderPainter::~ShaderPainter() = default;

void ShaderPainter::forget() {
    impl_->plans.clear();
    impl_->shaders.clear();
    impl_->of = nullptr;
}

int ShaderPainter::restarts() const { return impl_->restarts; }

ShaderPicture ShaderPainter::paint(const ExeShaders& all, const ShaderPictureAsk& ask) {
    ShaderPicture failed;
    failed.size = std::clamp(ask.size, 16, 1024);
    failed.shape = ask.shape;
    if (ask.shader >= all.shaders.size()) {
        failed.note = "There is no such shader.";
        return failed;
    }
    if (impl_->of != &all) {
        forget();
        impl_->of = &all;
    }
    if (!impl_->start()) {
        impl_->drop_device();
        failed.note = "The graphics card gave no device.";
        return failed;
    }
    if (impl_->shaders.size() > 200) impl_->shaders.clear();   // read again when asked for; the plans stay
    try {
        ShaderPicture p = impl_->paint(ask);
        if (p.rgba.empty() && p.note.empty()) p.note = "The graphics driver refused it.";
        return p;
    } catch (const DeviceLost&) {
        impl_->drop_device();
        ++impl_->restarts;
        // Not again: the next one may be drawn in peace.
        Impl::Plan p;
        p.failed = true;
        p.why = failed.note = "The graphics driver stopped while it drew this one. It was started again.";
        impl_->plans[{ask.shader, ask.shape}] = p;
        return failed;
    }
}

} // namespace castlemist::render
