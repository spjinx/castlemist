/// @file
/// @brief The values the program's shaders get for their pictures, by name, and what their code
///        says about itself (detail/shader_standins.h).

#include "detail/shader_standins.h"

#include "castlemist/extract/map_types.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <unordered_map>

namespace castlemist::render {
namespace {

Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 scale(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }

// Every name anyone here knows, with a value for it.
GameVals known_values(const StandInFacts& f, const StandInLook& look) {
    GameVals all;
    game_base_uniforms(all, 1.0f);
    const Vec3 sun = standin_sun();
    const float sun3[3] = {sun.x, sun.y, sun.z};
    game_map_env_uniforms(all, MapEnvRig{}, sun3, 1.0f);

    const auto put = [&](const char* n, std::initializer_list<float> v) { all[n] = std::vector<float>(v); };
    const auto matrix = [&](const char* n, const Mat4& m) {   // the shaders have it on its side
        std::vector<float> v(16);
        for (size_t r = 0; r < 4; ++r)
            for (size_t c = 0; c < 4; ++c) v[r * 4 + c] = m.m[c * 4 + r];
        all[n] = std::move(v);
    };
    // One name for each row: "ClipToWorld0" to "3", "WorldToGoboA" to "C".
    const auto rows = [&](const std::string& stem, const char* ends, const Mat4& m) {
        for (size_t c = 0; ends[c]; ++c) all[stem + ends[c]] = {m.m[c], m.m[4 + c], m.m[8 + c], m.m[12 + c]};
    };
    const StandInCamera& cam = f.camera;
    const Mat4 world = f.placed ? translate(kStandInPlace) : identity();
    const float r = kStandInRadius, t = float(f.seconds), n = cam.near_z, z = cam.far_z;
    const float px = 1.0f / float(f.size);
    const Vec3 at = kStandInPlace;

    matrix("World", world);
    matrix("View", cam.view);
    matrix("ViewProjection", cam.both);
    matrix("WorldView", mul(world, cam.view));
    matrix("WorldViewProjection", mul(world, cam.both));
    matrix("u_modelViewProj", mul(world, cam.both));
    matrix("u_viewProj", cam.both);
    {   // a decal's box goes from -1 to 1
        const Mat4 m = inverse(mul(mul(scaleMat(0.62f * r), translate(at)), cam.both));
        all["WorldViewProjectionInv"].assign(m.m, m.m + 16);
    }
    const Mat4 back = inverse(cam.both), lens_back = inverse(cam.proj);
    rows("ClipToWorld", "0123", back);
    rows("ClipToView", "0123", lens_back);
    rows("InvProjection", "0123", lens_back);
    rows("PrevViewProjection", "ABCD", mul(back, mul(lookAt(add(cam.eye, {6, 0, 1}), add(cam.at, {2, 0, 0}), kWorldUp), cam.proj)));
    rows("ContactShadowsProjection", "ABCD", cam.proj);
    rows("ContactShadowsProjectionInv", "ABCD", lens_back);
    rows("ContactShadowsWorldToView", "ABC", cam.view);
    rows("SsaoWorldToView", "ABC", cam.view);
    const Mat4 shadow = standin_shadow_view();
    rows("WorldToShadow", "ABC", shadow);
    rows("WorldToSpotShadow", "ABCD", shadow);
    rows("WorldToGobo", "ABC", mul(shadow, scaleMat(1.5f)));
    matrix("LightViewProjection", cam.both);
    matrix("LightVolViewProjection", cam.both);

    for (const char* k : {"CameraPosition", "WorldCameraPos", "LightCameraPosition"}) put(k, {cam.eye.x, cam.eye.y, cam.eye.z, 1});
    put("ScreenDims", {px, px, n, z});
    put("ScreenDimsInv", {px, px, n, z});
    put("gr_u_screenDims", {float(f.size), float(f.size), n, z});
    put("TexelOffset", {0, 0, 1, 0});
    put("DepthToViewZ", {-n * z / (z - n), -z / (z - n), 0, 0});
    put("ZRange", {1 / (z - n), -n / (z - n), 0, 0});
    put("ZRangeToGradientCoord", {1, 0, 1, 0});
    put("range", {n, z, 1 / (z - n), z});
    put("Time", {t, t, t, t});
    put("TimeOfDay", {0.5f, 0.5f, 0.5f, 0.5f});
    put("LightBuffer", {0.25f, 4.0f, 1.0f / 128.0f, 128.0f});
    put("ModelColor", {1, 1, 1, 1});
    all["fxclr"].assign(look.effect.begin(), look.effect.end());
    all["control"].assign(look.control.begin(), look.control.end());
    put("fade", {1, 0.02f, 1, 1});
    put("bgfx_clear_color", {0.35f, 0.55f, 0.75f, 1});
    put("bgfx_clear_depth", {0.5f, 0, 0, 0});
    put("SubmodelId", {0.4f, 0.4f, 0.4f, 0.4f});
    put("StencilId", {0.4f, 0.4f, 0.4f, 0.4f});

    if (look.fog > 0) {   // from the middle of the scene on
        put("FogColorFar", {0.62f, 0.72f, 0.84f, look.fog});
        put("FogColorNearMinusFar", {-0.1f, -0.08f, -0.04f, 0});
        put("FogColorHeight", {0.75f, 0.78f, 0.80f, look.fog});
        put("FogDepthCue", {1 / (z - n), -n / (z - n), 1, 0});
        put("FogParam0", {0.01f, -0.01f * at.z, 0.5f, 0.5f});
    }

    // Lights.
    const Vec3 lamp = add(at, {0.5f * r, 1.0f * r, -0.7f * r}), beam = norm(sub(at, lamp));
    const Vec3 side = norm(cross(kWorldUp, beam)), over = cross(beam, side);
    put("LightDirection", {-sun.x, -sun.y, -sun.z, 0});
    put("LightColor", {1.0f, 0.92f, 0.78f, 1});
    put("LightPointPos", {lamp.x, lamp.y, lamp.z, 3 * r});
    put("LightPointColor", {2.4f, 2.0f, 1.5f, 1 / (1.5f * r)});
    put("LightSpotPos", {lamp.x, lamp.y, lamp.z, 1 / (4.0f * r)});
    put("LightSpotDir", {beam.x, beam.y, beam.z, 2.2f * r});
    put("LightSpotColor", {3.0f, 2.5f, 1.8f, -1 / (8 * r)});
    put("LightSpotAtten", {5.0f, -3.6f, 1.0f, 1.0f});
    put("LightSpotRight", {side.x * r, side.y * r, side.z * r, 0});
    put("LightSpotUp", {over.x * r, over.y * r, over.z * r, 0});
    put("LightPortalScale", {1, 0.2f, 0.25f / r, 0.25f / r});
    put("LightRayScreenPos", {0.3f, 0.25f, 1, 1});
    put("LightRayParams", {0.9f, 0.6f, 0.5f, 1});
    // A box of 8 cells a side, and how its layers lie side by side in the textures.
    put("LightVolBox", {at.x - 1.3f * r, at.y - 1.3f * r, at.z - 1.3f * r, 2.6f * r});
    put("LightVolFrac", {1, 1, 1, 2.6f * r / 8});
    put("LightVolDims", {16, 16, 2, 1});
    put("LightVolPackDims", {64, 8, 8, 1});
    for (const char* k : {"Red", "Green", "Blue", "Sun", "SunColor"}) all[std::string("PostLightSh") + k] = all[std::string("sh") + k];
    put("PostLightShSunDir", {sun.x, sun.y, sun.z, 0});
    put("PostLightConstants", {0.25f, 1, 1, 1});
    for (const char* k : {"InteriorColorA", "InteriorColorB"}) put(k, {0.9f, 0.6f, 0.2f, 0.5f});
    for (const char* k : {"OutlineColorA", "OutlineColorB"}) put(k, {0.3f, 0.8f, 1.0f, 1});

    // Shadows.
    put("ShadowBias", {0.004f, 0.004f, 0, 0});
    put("ShadowRange", {2.6f * r, 4.4f * r, 1, 1});
    put("ShadowMapConfiguration", {4, 0, 1.0f / 256, 0});
    {
        std::vector<float> centers, radii, to;
        for (int k = 0; k < 4; ++k) {
            centers.insert(centers.end(), {at.x, at.y, at.z, (3.0f + float(k)) * r});
            radii.insert(radii.end(), {3.0f * r, 5.0f * r, 8.0f * r, 12.0f * r});
            for (size_t c = 0; c < 4; ++c)
                for (size_t q = 0; q < 4; ++q) to.push_back(shadow.m[q * 4 + c]);
        }
        all["ShadowMapCascadeBoundSphereCenters"] = centers;
        all["ShadowMapCascadeSplitRadii"] = radii;
        all["ShadowMapCascadeWorldToShadow"] = to;
    }
    put("ContactShadowsSettings", {0.35f * r, 16, 0.12f * r, 1});
    put("ContactShadowsSettings2", {1, 1, 1, 1});
    put("ContactShadowsDebugSettings", {0, 0, 0, 0});

    // The picture's last steps.
    put("BloomAmount", {0.6f, 0.6f, 0.6f, 0.6f});
    put("BlendScaled", {0, 1, 1, 1});
    put("BlurParams", {2 * px, 2 * px, 2, 1});
    put("PostProcSaturation", {1.2f, 1.2f, 1.2f, 1.2f});
    put("PostProcTintColorA", {1, 1, 1, 1});
    put("PostProcTintColorB", {0, 0, 0, 0});
    put("TransferAmount", {0.15f, 0.15f, 0.15f, 0.15f});
    put("Levels", {5, 0.2f, 1, 1});
    put("DofParams", {0.35f, 4, 0.35f, 1});
    put("DofStep", {2 * px, 2 * px, 2 * px, 2 * px});
    put("DownsampleLevel", {0, 0, 0, 0});
    put("MotionBlurParams", {1, 2, 1, 1});
    put("MotionBlurDebug", {0, 0, 0, 0});
    put("SsaoParams", {0.4f * r, 1, 1, 1});
    put("SobelParams", {px, px, 1, 1});
    put("SobelAddParams", {1, 1, 1, 1});
    put("ExposureControl", {1, 1, 1, 1});
    put("Exposures", {0.5f, 1, 2, 1});
    put("FusionExponents", {1, 1, 1, 1});
    put("TonemappingControl", {1, 1, 1, 1});
    put("FilmicParamsA", {0.22f, 0.30f, 0.10f, 0.20f});
    put("FilmicParamsB", {0.01f, 0.30f, 11.2f, 1});
    put("HistParams", {-6, 0.15f, 1, 256 * 256});
    put("HistParams2", {10, 95, 1, 1});
    put("DebugRect", {0.1f, 0.1f, 0.8f, 0.8f});
    put("Distort", {0.03f, t, 1, 1});
    put("gr_u_gamma", {1, 1, 1, 1});
    put("u_imageOptions", {0, 0, 0, 0});
    // Film pictures: from the brightness and two colour parts to red, green and blue.
    put("crc", {1.596f, -0.813f, 0, 0});
    put("cbc", {0, -0.391f, 2.018f, 0});
    put("adj", {-0.871f, 0.529f, -1.082f, 1});
    put("yscale", {1.164f, 1.164f, 1.164f, 1});

    // The sky and the water.
    put("skypara", {0.05f, 0.5f, 0.4f, 0.3f});
    put("skyparb", {1, 1, 1, 1});
    put("sunDir", {sun.x, sun.y, -sun.z, 1});
    put("sunClr", {1.0f, 0.9f, 0.7f, 0.5f});
    for (const char* k : {"cldPara", "cldParb"}) put(k, {0.05f, 0.1f, 0.5f, 1});
    put("uvTrans", {0.01f * t, 0.005f * t, 1, 1});
    put("wtrclrd", {0.08f, 0.24f, 0.30f, 0.8f});
    put("wtrclrs", {0.30f, 0.62f, 0.60f, 0.5f});
    put("wtrclrp", {0.60f, 0.75f, 0.85f, 1});
    for (const char* k : {"wtrprmp", "wtrprmv"}) put(k, {0.02f, 0.5f, 1, 1});
    for (const char* k : {"wtrprmd", "wtrprme"}) put(k, {0.05f, 0.05f, 0.02f, 0.02f});

    // Wind.
    put("Wind", {40, 18, 0, 1});
    put("WindGust", {22, 10, 0, 1});
    put("VegPara", {0.004f, 0.5f, 0.5f, 1});

    {   // A field of particles: a cube of them that repeats, with the camera in it (docs/research/gw2-particle-fields.md).
        const float cube = 6 * r;
        const Vec3 ahead = norm(sub(cam.at, cam.eye));
        const auto place = [&](float e, float d) { return (e - cube / 2 + (cube / 2 + 65) * d) / cube; };
        put("fldprta", {place(cam.eye.x, ahead.x), place(cam.eye.y, ahead.y), place(cam.eye.z, ahead.z), t});
        put("fldprtb", {cube, 1, 0.03f, at.z - cube / 2});
        put("fldprtc", {0.3f, 0.1f, 0.9f, cube});
        put("fldprtd", {0, 1, 1, 0.1f * cube});
        put("fldprte", {4, 9, 0.2f, 0.5f});
        put("fldprtf", {0, 0.1f, 60, 90});
        put("fldprtg", {0, 0, 0, 0.5f});
        put("transformCount", {0, 0, 0, 0});
    }
    {   // Two bones: the foot stays, the top leans over and back.
        const float lean = 0.55f + 0.12f * std::sin(t * 2);
        const Vec3 foot{0, 0, 0.35f * r};
        const Mat4 one = translate(at);
        const Mat4 two = mul(mul(mul(translate(scale(foot, -1)), rotY(-lean)), translate(foot)), one);
        std::vector<float>& v = all["grbones"];
        for (int bone = 0; bone < 255; ++bone) {
            const Mat4& m = bone & 1 ? two : one;
            for (size_t c = 0; c < 4; ++c)
                for (size_t q = 0; q < 4; ++q) v.push_back(m.m[q * 4 + c]);
        }
    }
    return all;
}

} // namespace

const std::vector<StandInLook>& standin_looks() {
    static const std::vector<StandInLook> all = [] {
        std::vector<StandInLook> v(8);
        v[1].alpha_picture = true;
        v[1].effect = {1, 1, 1, 0.6f};
        v[1].control = {0.3f, 0.3f, 0.3f, 0.3f};
        v[2].effect = {0.35f, 0.65f, 1.0f, 0.5f};
        v[2].control = {0.75f, 0.5f, 0.25f, 0.5f};
        v[2].unknown = 0.25f;
        v[2].fog = 0.6f;
        v[3].effect = {0, 0, 0, 0};
        v[3].control = {0, 0, 0, 0};
        v[3].unknown = 0;
        v[4].effect = {0.5f, 0.5f, 0.5f, 1};
        v[4].control = {1, 1, 1, 1};
        v[4].unknown = 1;
        v[4].alpha_picture = true;
        v[5].effect = {0, 0, 0, 1};
        v[5].control = {2, 2, 2, 2};
        v[5].unknown = 4;
        v[5].fog = 1;
        v[6].effect = {1, 0.9f, 0.8f, 1};
        v[6].control = {0.1f, 0.9f, 0.1f, 0.9f};
        v[6].unknown = 0.05f;
        v[6].alpha_picture = true;
        v[7].control = {0.05f, 0.95f, 0.05f, 0.95f};
        v[7].unknown = 0.5f;
        return v;
    }();
    return all;
}

GameVals standin_values(const std::vector<extract::AmatViewUniform>& uniforms, const StandInFacts& facts, const StandInLook& look) {
    const GameVals all = known_values(facts, look);
    GameVals out;
    const auto named = [&](const char* name) {
        return std::any_of(uniforms.begin(), uniforms.end(), [&](const auto& u) { return u.name == name; });
    };
    const bool flat_lens = !named("ClipToWorld3");
    for (const extract::AmatViewUniform& u : uniforms) {
        if (u.sampler()) continue;
        if (flat_lens && u.name.rfind("ClipToWorld", 0) == 0) {
            // It takes the place in the world as it comes, without a division: a camera without perspective.
            const StandInCamera& cam = facts.camera;
            const Vec3 f = norm(sub(cam.at, cam.eye)), right = norm(cross(kWorldUp, f)), up = cross(f, right);
            const float half = 1.05f * kStandInRadius, deep = 6 * kStandInRadius;
            const auto part = [&](const Vec3& v) { return u.name.back() == '0' ? v.x : u.name.back() == '1' ? v.y : v.z; };
            out[u.name] = {part(right) * half, part(up) * half, part(f) * deep, part(cam.at) - part(f) * deep * 0.9f};
            continue;
        }
        if (named("ClipSpaceToShadowMap0") && (u.name.rfind("ClipSpaceToShadowMap", 0) == 0 || u.name.rfind("InvProjection", 0) == 0)) {
            // From (x, y, 1) on the screen times the distance over the far end, to the light's view.
            const StandInCamera& cam = facts.camera;
            Mat4 lens{};
            lens.m[0] = cam.far_z / cam.proj.m[0];
            lens.m[5] = cam.far_z / cam.proj.m[5];
            lens.m[10] = cam.far_z;
            lens.m[15] = 1;
            Mat4 screen = identity();   // from u and v to -1..1
            screen.m[0] = 2;
            screen.m[5] = -2;
            screen.m[12] = -1;
            screen.m[13] = 1;
            const Mat4 m = u.name[0] == 'I' ? lens : mul(mul(mul(lens, inverse(cam.view)), standin_shadow_view()), screen);
            const size_t c = size_t(u.name.back() - '0') & 3;
            out[u.name] = {m.m[c], m.m[4 + c], m.m[8 + c], m.m[12 + c]};
            continue;
        }
        if (u.name == "ScreenDimsInv" && facts.tiles) {
            out[u.name] = {1.0f / float(facts.size), 1.0f / float(facts.size), 4, 4};
            continue;
        }
        const auto it = all.find(u.name);
        out[u.name] = it != all.end() ? it->second : std::vector<float>(size_t(std::max(1, u.reg_count)) * 4, look.unknown);
    }
    return out;
}

// --------------------------------------------------------- reading the code --

bool reads_clock(const std::vector<extract::AmatViewUniform>& uniforms) {
    return std::any_of(uniforms.begin(), uniforms.end(), [](const extract::AmatViewUniform& u) {
        return u.name == "Time" || u.name == "fldprta" || u.name == "Distort" || u.name == "uvTrans" || u.name == "grbones";
    });
}

bool reads_device_depth(const std::vector<extract::AmatViewUniform>& uniforms) {
    // This one takes a place on the screen times its distance.
    if (std::any_of(uniforms.begin(), uniforms.end(), [](const auto& u) { return u.name.rfind("ClipSpaceToShadowMap", 0) == 0; })) return false;
    for (const auto& u : uniforms)
        for (const char* s : {"ClipToWorld", "ClipToView", "InvProjection", "PrevViewProjection", "DepthToViewZ"})
            if (!u.sampler() && u.name.rfind(s, 0) == 0) return true;
    return false;
}

bool paints_one_color(const dxbc::Program& p) {
    using namespace dxbc;
    if (!p.ok || !p.complete) return false;
    // Which parts of which registers hold something that can differ between two pixels.
    std::unordered_map<uint32_t, uint8_t> temps;
    std::set<uint32_t> arrays;
    std::vector<bool> branches;   // the open ones: whether what they test differs
    int loops = 0;
    bool stopped = false;         // some pixels leave early
    const auto differs = [&](auto&& self, const Operand& o) -> uint8_t {   // for x, y, z and w of the result
        uint8_t from = 0;
        switch (o.type) {
            case kOpTemp: {
                const auto it = temps.find(o.reg());
                from = it == temps.end() ? 0 : it->second;
                break;
            }
            case kOpIndexableTemp: from = arrays.count(o.reg()) ? 15 : 0; break;
            case kOpImm32: case kOpImm64: case kOpSampler: case kOpNull: case kOpConstantBuffer: case kOpImmConstantBuffer: break;
            default: from = 15; break;   // what comes from the shape
        }
        for (const Operand& r : o.relative)
            if (self(self, r)) from = 15;
        if (o.numComponents != 4 || o.selMode == 0) return from;
        uint8_t out = 0;
        for (int c = 0; c < 4; ++c)
            if ((from >> o.swz[size_t(c)]) & 1) out |= uint8_t(1 << c);
        return out;
    };
    const auto pass = [&]() -> bool {   // false when an output differs
        for (const Instruction& in : p.code) {
            if (in.decl || in.opcode == kCustomData) continue;
            const bool inside = stopped || std::any_of(branches.begin(), branches.end(), [](bool b) { return b; });
            const bool tests = !in.ops.empty() && differs(differs, in.ops[0]) != 0;
            switch (in.opcode) {
                case kIf: case kSwitch: branches.push_back(tests); continue;
                case kEndif: case kEndswitch:
                    if (!branches.empty()) branches.pop_back();
                    continue;
                case kLoop: ++loops; continue;
                case kEndloop: --loops; continue;
                case kBreakc: case kRetc: case kContinuec: stopped = stopped || tests; continue;
                case kRet: case kBreak: case kContinue: stopped = stopped || inside; continue;
                case kElse: case kDiscard: case kNop: case kCase: case kDefault: continue;
                default: break;
            }
            const bool two = in.opcode == kSincos || in.opcode == kUdiv || in.opcode == kUmul || in.opcode == kImul || in.opcode == kSwapc;
            const size_t written = two ? 2 : 1;
            const uint8_t dots = in.opcode == kDp2 ? 3 : in.opcode == kDp3 ? 7 : in.opcode == kDp4 ? 15 : 0;
            bool texture = isSample(in.opcode);
            uint8_t from = 0;
            for (size_t k = written; k < in.ops.size(); ++k) {
                if (in.ops[k].type == kOpResource || in.ops[k].type == kOpUav) {   // the same place of a texture is the same for all
                    texture = true;
                    continue;
                }
                uint8_t d = differs(differs, in.ops[k]);
                if (dots) d = d & dots ? 15 : 0;
                from |= d;
            }
            if (texture && from) from = 15;
            for (size_t k = 0; k < written && k < in.ops.size(); ++k) {
                const Operand& o = in.ops[k];
                const uint8_t mask = o.numComponents == 4 ? o.mask : 15;
                const uint8_t now = inside ? mask : uint8_t(from & mask);
                if (o.type == kOpTemp) {
                    uint8_t& t = temps[o.reg()];
                    t = uint8_t((branches.empty() && loops == 0 ? t & ~mask : t) | now);
                } else if (o.type == kOpIndexableTemp) {
                    if (now) arrays.insert(o.reg());
                } else if ((o.type == kOpOutput || o.type == kOpOutputDepth || o.type == kOpOutputDepthGe || o.type == kOpOutputDepthLe) && now) {
                    return false;
                }
            }
        }
        return true;
    };
    if (!pass()) return false;
    branches.clear();   // again: a loop carries what it wrote
    loops = 0;
    return pass();
}

bool unpacks_input(const dxbc::Program& p, uint32_t reg, std::array<uint8_t, 3>& from) {
    for (const dxbc::Instruction& in : p.code) {
        if (in.opcode != dxbc::kMad || in.ops.size() != 4) continue;
        const dxbc::Operand &to = in.ops[0], &v = in.ops[1], &two = in.ops[2], &one = in.ops[3];
        if (v.type != dxbc::kOpInput || v.reg() != reg || two.type != dxbc::kOpImm32 || one.type != dxbc::kOpImm32) continue;
        size_t k = 0;
        bool fits = true;
        std::array<uint8_t, 3> got{0, 1, 2};
        for (int c = 0; c < 4 && k < 3; ++c) {
            if (!((to.mask >> c) & 1)) continue;
            fits = fits && two.immf(c) == 2.0f && one.immf(c) == -1.0f;
            got[k++] = v.selMode == 0 ? uint8_t(c) : v.swz[size_t(c)];
        }
        if (!fits || k < 3) continue;
        from = got;
        return true;
    }
    return false;
}

// ----------------------------------------------------------- the pictures --

namespace {

// bgfx's blend factors, for one channel. What is behind is opaque.
float factor(uint32_t f, float src, float src_a, float dst) {
    switch (f) {
        case 1: case 8: case 11: return 0;
        case 3: return src;
        case 4: return 1 - src;
        case 5: return src_a;
        case 6: return 1 - src_a;
        case 9: return dst;
        case 10: return 1 - dst;
        default: return 1;
    }
}
float blended(uint32_t op, float s, float fs, float d, float fd) {
    switch (op) {
        case 1: return s * fs - d * fd;
        case 2: return d * fd - s * fs;
        case 3: return std::min(s, d);
        case 4: return std::max(s, d);
        default: return s * fs + d * fd;
    }
}
constexpr const char* kOnScreen = "On screen";

} // namespace

std::vector<std::string> raw_views(const RawPicture& raw, uint32_t pass_flags) {
    std::vector<std::string> out;
    if (!raw.outputs.empty()) {
        if (game_write_mask(pass_flags) & 7) out.emplace_back(kOnScreen);
        out.emplace_back("Color");
        out.emplace_back("Alpha");
        for (size_t k = 1; k < raw.outputs.size(); ++k) out.push_back("Output " + std::to_string(k + 1));
    }
    if (!raw.depth.empty()) out.emplace_back("Depth");
    return out;
}

void measure(Developed& d, const std::vector<uint8_t>& drawn) {
    d.varied = d.drawn = 0;
    d.contrast = 0;
    std::unordered_map<uint32_t, size_t> colors;
    const size_t n = std::min(d.rgba.size() / 4, drawn.size());
    for (size_t i = 0; i < n; ++i) {
        if (!drawn[i]) continue;
        const uint8_t* p = &d.rgba[i * 4];
        ++d.drawn;
        ++colors[uint32_t(p[0] >> 2) << 16 | uint32_t(p[1] >> 2) << 8 | uint32_t(p[2] >> 2)];
    }
    if (!d.drawn) return;
    const uint32_t most = std::max_element(colors.begin(), colors.end(), [](const auto& a, const auto& b) {
        return a.second != b.second ? a.second < b.second : a.first > b.first;
    })->first;
    const int base[3] = {int((most >> 16) << 2) + 2, int(((most >> 8) & 255) << 2) + 2, int((most & 255) << 2) + 2};
    double sum[3] = {}, squares[3] = {};
    for (size_t i = 0; i < n; ++i) {
        if (!drawn[i]) continue;
        int off = 0;
        for (size_t c = 0; c < 3; ++c) {
            const int v = d.rgba[i * 4 + c];
            off = std::max(off, std::abs(v - base[c]));
            sum[c] += v;
            squares[c] += double(v) * v;
        }
        if (off > 6) ++d.varied;
    }
    double spread = 0;
    for (size_t c = 0; c < 3; ++c) {
        const double mean = sum[c] / double(d.drawn);
        spread = std::max(spread, std::sqrt(std::max(0.0, squares[c] / double(d.drawn) - mean * mean)));
    }
    d.contrast = float(std::min(1.0, spread / 64.0));
}

Developed develop(const RawPicture& raw, const std::string& view, uint64_t state, uint32_t pass_flags,
                  const std::array<float, 3>& background) {
    Developed d;
    const size_t n = size_t(raw.size) * size_t(raw.size);
    d.rgba.assign(n * 4, 255);
    const auto byte = [](float v) { return uint8_t(clamp01(v) * 255.0f + 0.5f); };
    for (size_t i = 0; i < n; ++i)
        for (size_t c = 0; c < 3; ++c) d.rgba[i * 4 + c] = byte(background[c]);

    std::vector<float> shown(n * 3, 0.0f);
    const auto clean = [](float v) { return std::isfinite(v) ? std::clamp(v, -1e6f, 1e6f) : 0.0f; };
    const bool on_screen = view == kOnScreen;
    if (view == "Depth") {
        for (size_t i = 0; i < n && i < raw.depth.size(); ++i) shown[i * 3] = shown[i * 3 + 1] = shown[i * 3 + 2] = clean(raw.depth[i]);
    } else {
        size_t target = 0;
        if (view.rfind("Output ", 0) == 0) target = size_t(std::max(1, std::atoi(view.c_str() + 7)) - 1);
        if (target >= raw.outputs.size()) return d;
        const std::vector<float>& o = raw.outputs[target];
        const uint32_t blend = uint32_t((state >> 12) & 0xffff), op = uint32_t((state >> 28) & 7);
        const uint32_t fs = blend & 15, fd = (blend >> 4) & 15;
        const uint32_t mask = game_write_mask(pass_flags);
        for (size_t i = 0; i < n; ++i) {
            const float a = clean(o[i * 4 + 3]);
            for (size_t c = 0; c < 3; ++c) {
                float v = view == "Alpha" ? a : clean(o[i * 4 + c]);
                if (on_screen) {
                    const float dst = background[c], src = v;
                    if (!((mask >> c) & 1)) v = dst;
                    else if (blend) v = blended(op, src, factor(fs, src, a, dst), dst, factor(fd, src, a, dst));
                }
                shown[i * 3 + c] = v;
            }
        }
    }
    // Values that do not fit 0 to 1, or fill almost nothing of it, are scaled to fit.
    std::array<float, 3> lo{}, hi{}, low{0, 0, 0}, gain{1, 1, 1};
    float least = 1e30f, most = -1e30f, widest = 0;
    std::vector<float> all;
    for (size_t c = 0; c < 3; ++c) {
        all.clear();
        for (size_t i = 0; i < n; ++i)
            if (raw.drawn[i]) all.push_back(shown[i * 3 + c]);
        if (all.empty()) break;
        const auto at = [&](double q) {
            const size_t k = std::min(all.size() - 1, size_t(q * double(all.size())));
            std::nth_element(all.begin(), all.begin() + ptrdiff_t(k), all.end());
            return all[k];
        };
        lo[c] = at(0.01);
        hi[c] = at(0.99);
        least = std::min(least, lo[c]);
        most = std::max(most, hi[c]);
        widest = std::max(widest, hi[c] - lo[c]);
    }
    const bool faint = widest < (on_screen ? 0.03f : 0.12f) && widest > 1e-5f * std::max(1.0f, std::abs(most));
    if (faint) {   // a channel that does not differ stays as it is
        const auto differs = [&](size_t c) { return hi[c] - lo[c] > 0.1f * widest; };
        least = 1e30f;
        most = -1e30f;
        for (size_t c = 0; c < 3; ++c)
            if (differs(c)) {
                least = std::min(least, lo[c]);
                most = std::max(most, hi[c]);
            }
        for (size_t c = 0; c < 3; ++c)
            if (differs(c)) {
                gain[c] = 0.92f / (most - least);
                low[c] = least - 0.04f / gain[c];
            }
        d.scaled = true;
    } else if (most > 1.6f || least < -0.05f) {
        const float from = least < 0 || most - least < 0.4f * most ? least : 0;
        gain.fill(0.96f / std::max(1e-9f, most - from));
        low.fill(from);
        d.scaled = true;
    }
    for (size_t i = 0; i < n; ++i)
        if (raw.drawn[i])
            for (size_t c = 0; c < 3; ++c) d.rgba[i * 4 + c] = byte((shown[i * 3 + c] - low[c]) * gain[c]);
    measure(d, raw.drawn);
    return d;
}

} // namespace castlemist::render
