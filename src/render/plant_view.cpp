/// @file
/// @brief The single-model view's plants in the wind: which parts sway, the wind's clock, and the shaders of the
///        Materials look, the light pre-pass and the outline of a picked part.
///
/// The game's own shaders (Shader look) sway by themselves once they are given the wind. The orbit is the camera's:
/// the wind turns with the model, so a plant bends the same way from every side.

#include "castlemist/render/plant_view.h"

#include <algorithm>
#include <cstdio>
#include <cstddef>
#include <cstring>
#include <iterator>

#include "detail/game_uniforms.h"
#include "detail/shader_compile.h"
#include "detail/shaders.h"
#include "detail/state.h"
#include "world_plants.h"

namespace castlemist::render {
namespace {

bool g_wind = true;

double wind_seconds() { return g_time_pin >= 0.0f ? g_time_pin : g_plant_clock.seconds; }
/// The wind stops with what else moves: the effects, or the clip that is on.
bool held() {
    const bool clip = g_clip_index >= 0 && g_clip_index < static_cast<int>(g_clips.size());
    return g_time_pin >= 0.0f || g_fxPaused || (clip && !g_anim_playing);
}

bool part_sways(size_t material) {
    if (material >= g_mats.size() || !g_mats[material].plant) return false;
    return g_mode != RenderMode::GameShader || !g_game_any_ok || (material < g_game_mats.size() && g_game_mats[material].ok);
}

void build_pipe() {
    PlantPipe& p = g_plant_pipe;
    p.tried = true;
    D3D11_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TANGENT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"BITANGENT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_UINT, 0, 112, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 128, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_B8G8R8A8_UNORM, 0, offsetof(GVertex, col), D3D11_INPUT_PER_VERTEX_DATA, 0},   // as the game's shaders get it
    };
    D3D11_BUFFER_DESC bd{sizeof(PlantCB), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    const char* const entry[] = {"VSMain", "VSNrm", "VSHighlight"};
    bool ok = SUCCEEDED(g_dev->CreateBuffer(&bd, nullptr, &p.cb));
    for (int i = 0; i < 3 && ok; ++i) {
        ComPtr<ID3DBlob> code;
        ok = SUCCEEDED(compile_shader(plant_view_source(static_cast<PlantPass>(i)), entry[i], "vs_5_0", &code)) &&
             SUCCEEDED(g_dev->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &p.vs[i]));
        for (UINT set = 0; i == 0 && set < 8 && ok; ++set) {   // the three take the same corners
            il[4].AlignedByteOffset = 48 + 8 * set;
            ok = SUCCEEDED(g_dev->CreateInputLayout(il, static_cast<UINT>(std::size(il)), code->GetBufferPointer(),
                                                    code->GetBufferSize(), &p.layout[set]));
        }
    }
    if (!ok) p.cb.Reset();   // they stand still
}

} // namespace

void set_plants_in_wind(bool on) { g_wind = on; }
bool plants_in_wind() { return g_wind; }
fx::Vec3 effects_wind(double seconds) {
    if (!g_wind) return {};
    const castlemist::world::WindNow w = castlemist::world::wind_at(kLightWind, seconds);
    return {w.dir[0] * w.force(), w.dir[1] * w.force(), w.dir[2] * w.force()};
}
bool has_plants() {
    return std::any_of(g_mats.begin(), g_mats.end(), [](const MaterialGPU& m) { return m.plant != 0; });
}

bool plants_sway() {
    return g_wind && g_swap && !g_guest_place && g_color_by == ColorBy::Off &&
           (g_mode == RenderMode::Full || g_mode == RenderMode::GameShader) && has_plants();
}

bool plants_moving() {
    return !held() && plants_sway() &&
           std::any_of(g_subs.begin(), g_subs.end(), [](const SubMesh& s) { return s.drawn() && part_sways(s.matIndex); });
}

void step_plants() {
    const LONGLONG now = plants_moving() ? now_qpc() : 0;
    if (now && g_plant_clock.last && g_qpc_freq.QuadPart)   // a view that was not drawn for a while goes on where it was
        g_plant_clock.seconds += std::min(double(now - g_plant_clock.last) / g_qpc_freq.QuadPart, 0.1);
    g_plant_clock.last = now;
}

PlantCB plant_now() {
    const double seconds = wind_seconds();
    castlemist::world::WindNow w = castlemist::world::wind_at(kLightWind, seconds);
    const Vec3 d{w.dir[0], w.dir[1], w.dir[2]};
    for (int k = 0; k < 3; ++k) w.dir[k] = d.x * g_rot.m[k] + d.y * g_rot.m[4 + k] + d.z * g_rot.m[8 + k];
    return plant_wind(w, seconds);
}

std::string plant_view_source(PlantPass pass) {
    std::string s = pass == PlantPass::Model ? shaders::kModel : pass == PlantPass::Normals ? shaders::kNormalGBuffer : shaders::kHighlight;
    bool ok = true;
    const auto put = [&](std::string_view find, const std::string& with) {
        const size_t at = s.find(find);
        if (at == std::string::npos) { ok = false; return; }
        s.replace(at, find.size(), with);
    };
    char move[400];
    std::snprintf(move, sizeof move,
                  "float4x4 W = transpose(uModel);   // the world columns by rows, but for where it stands\n"
                  "    float3 q = plant_move(%s, %s, i.plant, float4(W[0].xyz, %.1f), float4(W[1].xyz, %.1f), float4(W[2].xyz, %.1f));\n    ",
                  pass == PlantPass::Normals ? "i.pos" : "p", pass == PlantPass::Model ? "nn" : "i.nrm", kPlantPlace[0], kPlantPlace[1],
                  kPlantPlace[2]);
    if (pass == PlantPass::Normals) {
        put("float2 uv:TEXCOORD0; };", "float2 uv:TEXCOORD0; uint4 bidx:BLENDINDICES; float4 bwt:BLENDWEIGHT; float4 plant:COLOR0; };");
        put("o.pos = mul(float4(i.pos, 1.0), uMVP);", std::string(move) + "o.pos = mul(float4(q, 1.0), uMVP);");
    } else {
        put("float4 bwt:BLENDWEIGHT; };", "float4 bwt:BLENDWEIGHT; float4 plant:COLOR0; };");
        if (pass == PlantPass::Model) put("o.pos = mul(float4(p,1.0), uMVP);", std::string(move) + "o.pos = mul(float4(q,1.0), uMVP);");
        else put("return mul(float4(p,1.0), uMVP);", std::string(move) + "return mul(float4(q,1.0), uMVP);");
    }
    return ok ? kPlantHlsl + s : std::string();
}

bool bind_plant(PlantPass pass, size_t material) {
    if (!plants_sway() || !part_sways(material)) return false;
    if (!g_plant_pipe.tried) build_pipe();
    const MaterialGPU& m = g_mats[material];
    if (!g_plant_pipe.cb || m.uvSet < 0 || m.uvSet > 7) return false;
    PlantCB c = plant_now();
    std::copy_n(m.sway, 4, c.sway);
    c.kind = m.plant;
    D3D11_MAPPED_SUBRESOURCE to;
    if (FAILED(g_ctx->Map(g_plant_pipe.cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &to))) return false;
    std::memcpy(to.pData, &c, sizeof c);
    g_ctx->Unmap(g_plant_pipe.cb.Get(), 0);
    g_ctx->VSSetConstantBuffers(kPlantCBSlot, 1, g_plant_pipe.cb.GetAddressOf());
    g_ctx->VSSetShader(g_plant_pipe.vs[static_cast<int>(pass)].Get(), nullptr, 0);
    g_ctx->IASetInputLayout(g_plant_pipe.layout[pass == PlantPass::Model ? m.uvSet : 0].Get());
    return true;
}

} // namespace castlemist::render
