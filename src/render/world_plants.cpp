/// @file
/// @brief Plants in the wind (see world_plants.h).

#include "world_plants.h"

#include "detail/game_uniforms.h"
#include "world_view_shaders.h"

#include <algorithm>
#include <string_view>

namespace castlemist::render {

const char* const kPlantHlsl = R"(
cbuffer PlantCB : register(b6) {
    float4 uWind;
    float4 uGust;
    float4 uSway;
    float  uPlant;  float uPlantTime;  float2 _plantPad;
};
float4 plant_wave(float4 x) {
    float4 t = abs(frac(x) * 2.0 - 1.0);
    return t * t * (3.0 - 2.0 * t);
}
float3 plant_move(float3 m, float3 n, float4 c, float4 r0, float4 r1, float4 r2) {
    float phase = frac((r0.w + r1.w + r2.w) * 0.01) * 100.0;   // each plant starts somewhere else
    float3 wind = uWind.x * r0.xyz + uWind.y * r1.xyz + uWind.z * r2.xyz;
    float3 gust = uGust.x * r0.xyz + uGust.y * r1.xyz + uGust.z * r2.xyz;
    float t = uPlantTime;
    if (uPlant < 1.5) {   // grass: it leans sideways, by the main bend
        float g = plant_wave((t * 0.6 + phase).xxxx).x * 0.1 + 0.9;
        float k = g * c.w;
        k = k * k;
        k = k * k + k;
        m.xy += (gust * g + wind).xy * k;
        return m;
    }
    float bp = phase + c.y;
    float g = plant_wave((t * 0.25 + phase + 0.5).xxxx).x * 0.5 + 0.5;
    float e = dot(m, (bp + c.z).xxx) + t, b = bp + t;
    float4 w = plant_wave(float4(e, e, b, b) * uSway.zzww * float4(1.975, 0.793, 0.375, 0.193));
    float f = 1.0 - min((uWind.w + uGust.w) * 0.0005, 1.0);
    f = 1.0 - f * f;
    float3 p = m + float3(n.xy * uSway.x * c.z, c.x * uSway.y) * f * float3(w.xx + w.yy, w.z + w.w);
    float bend = c.w * c.w;
    bend = bend * bend + bend;
    bend = bend * c.x * 0.5 + bend;
    float3 q = p + bend * (gust * g + wind);
    float len = dot(q, q);
    return len > 1e-8 ? q * (length(p) / sqrt(len)) : q;   // it bends and does not grow
}
)";

PlantCB plant_wind(const castlemist::world::WindNow& w, double seconds) {
    PlantCB c;
    for (int k = 0; k < 3; ++k) c.wind[k] = w.dir[k] * w.speed, c.gust[k] = w.dir[k] * w.gust;
    c.wind[3] = w.speed;
    c.gust[3] = w.gust;
    c.seconds = game_time(seconds)[0];
    return c;
}

std::string plant_source(std::string s) {
    bool ok = true;
    const auto put = [&](std::string_view find, const std::string& with) {
        const size_t at = s.find(find);
        if (at == std::string::npos) { ok = false; return; }
        s.replace(at, find.size(), with);
    };
    const std::string uv1 = "float2 uv1 : TEXCOORD5;", cb = "cbuffer WorldCB";
    put(uv1, uv1 + "\n    float4 plant : COLOR0;");
    put("float4 p = float4(i.pos, 1.0);",
        "float4 p = float4(plant_move(i.pos, i.nao.xyz * 2.0 - 1.0, i.plant, i.r0, i.r1, i.r2), 1.0);");
    put(cb, kPlantHlsl + cb);
    return ok ? s : std::string();
}

std::string plant_normals_source() {
    std::string s = std::string(kPlantHlsl) + world_shaders::kNormalGBufferInst;
    bool ok = true;
    const auto put = [&](std::string_view find, const std::string& with) {
        const size_t at = s.find(find);
        if (at == std::string::npos) { ok = false; return; }
        s.replace(at, find.size(), with);
    };
    put("uint id:SV_InstanceID;", "float4 plant:COLOR0; uint id:SV_InstanceID;");
    put("o.pos = mul(float4(i.pos, 1.0), uCopy[i.id * 2]);",
        "float4x4 W = transpose(uCopy[i.id * 2 + 1]);   // the world columns by rows\n"
        "    o.pos = mul(float4(plant_move(i.pos, i.nrm, i.plant, W[0], W[1], W[2]), 1.0), uCopy[i.id * 2]);");
    return ok ? s : std::string();
}

} // namespace castlemist::render
