/// @file
/// @brief The engine's uniform values and an effect's write mask (detail/game_uniforms.h).

#include "detail/state.h"

#include "detail/game_uniforms.h"
#include "detail/light_calib.h"

#include <cmath>
#include <initializer_list>
#include <string>

namespace castlemist::render {

// Render-target write mask, built exactly as the engine builds it from an effect's
// shaderPassFlags (Gw2-64 sub_140AAFDB0, BgfxDraw.cpp):
//
//     if (flags & 0x0004)  mask = 0                 // depth-only pass
//     else                 mask = (flags & 0x0008 ? 0 : RGB)
//                               | (flags & 0x4000 ? 0 : A)
//
// bgfx then hands `state & 0xF` straight to D3D11 as RenderTargetWriteMask
// (sub_140B744E0 masks the state with 0xFFFFFF00F and does
// `LOBYTE(desc.RenderTargetWriteMask) = state & 0xF`), and the bit order matches
// D3D11_COLOR_WRITE_ENABLE_* one-for-one.
//
// This replaces the old hardcoded "blended draws get mask 7, everything else 15".
// The observation behind that was right -- in the capture every blended draw does
// use mask 7, because the target's alpha is a submodel/stencil id the opaque pass
// owns -- but the cause is the 0x4000 flag on those effects, not the fact that
// they blend. Reading it off the flag also covers the opaque effects that mask
// alpha and the (rare) blended ones that do not.
UINT8 game_write_mask(uint32_t passFlags) {
    if (passFlags & 0x0004u) return 0;
    UINT8 m = 0;
    if (!(passFlags & 0x0008u))
        m |= D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    if (!(passFlags & 0x4000u)) m |= D3D11_COLOR_WRITE_ENABLE_ALPHA;
    return m;
}

// The map-scene rig as the forward materials read it (detail/game_uniforms.h).
void game_map_env_uniforms(GameVals& vals, const MapEnvRig& r, const float sunToward[3], float lit) {
    auto put = [&](const char* n, std::initializer_list<float> f) { vals[n] = std::vector<float>(f); };
    // The backlight pair has no MapEnvRig field yet (the mapc `env` chunk does carry
    // backlightColor/backlightIntensity -- see docs/research/gw2-map-lighting.md --
    // we just don't parse them), so write an explicit zero rather than leave the
    // cbuffer slot to chance. Zero = no backlight, which is the safe neutral.
    put("BacklightColor", {0, 0, 0, 0});
    put("BacklightDirection", {0, 0, 1, 0});

    float sd[3] = {sunToward[0], sunToward[1], sunToward[2]};
    { float l = std::sqrt(sd[0]*sd[0] + sd[1]*sd[1] + sd[2]*sd[2]); if (l > 1e-6f) { sd[0]/=l; sd[1]/=l; sd[2]/=l; } }
    put("shSun", {sd[0], sd[1], sd[2], 0});
    put("shSunData", {sd[0], sd[1], sd[2], 0});
    // Calibrated against the REAL light buffer, not by eye. Decoding the game's own
    // buffer (sample1 RT 6826, x4) gives this distribution over the frame:
    //     p1 0.32   p10 0.49   p25 0.78   p50 0.98   p90 1.06   max 1.28
    // Two things to match: a fully lit surface sits near 1.0-1.28, and -- easy to
    // miss -- the buffer NEVER drops below ~0.32, so shadowed sides stay well off
    // black.
    //
    // These are the same numbers the forward materials want. GW2's deferred light
    // pass and its forward material shaders run the SAME model off the SAME rig:
    //     colour = dot(float4(N,1), sh{Red,Green,Blue})            // SH ambient
    //            + saturate(dot(float4(N,1), shSun)) * shSunColor  // sun
    // (deferred: sample1 ps 8641 cb0[50..54]; forward: AMAT 135429 ps 4 cb0[1..6]),
    // so one calibration serves both.
    //
    // Solved for the measured targets rather than dialled in: with
    // luminance(sunColor) = 0.92 and luminance(fillColor) = 0.66,
    //     ambient DC  0.32 / 0.66 = 0.49  -> shadow side lands on the measured p1
    //     sun         0.75 / 0.92 = 0.82  -> 0.32 + 0.75 = 1.07, the measured p90
    // The previous 0.62 sun / 0.12 ambient gave ~0.68 lit and ~0.08 shadow: about
    // 4x too dark in shadow. That was survivable only because a 1.9x post exposure
    // and 1.18 gamma sat on top of it; both are gone now (they were compensating for
    // the unlit normal-prepass shader being drawn), so the rig has to be right here.
    // (kCalibSunLum = 0.919, kCalibFillLum = 0.656: the default sun / fill
    // luminances; detail/light_calib.h, shared with WorldView's textured shaders.)
    // Those two are the DEFAULT rig's luminances, so they did not move when
    // parseMapEnv's R/B swap was fixed (final review I1). A map's own rig did:
    // its colours now arrive R, G, B instead of B, G, R, so a warm sun gains
    // luminance (red weighs 0.2126, blue 0.0722) and a cool fill loses some.
    // The measured targets above came from the game's light buffer, not from
    // castlemist's reading of the rig, so the calibration itself stands.
    float sunC[3], amb[3];
    calibrated_light(r.sunColor, r.sunIntensity, r.fillColor, r.fillIntensity, lit, sunC, amb);
    put("shSunColor", {sunC[0], sunC[1], sunC[2], 1});
    // SH-ambient DC from the intensity-weighted fill/sky colour, plus a modest
    // up-facing sky gradient (.y). The floor is the measured p1 (~0.32 luminance),
    // so shadow sides keep material detail exactly as the game's buffer does.
    float aR = amb[0], aG = amb[1], aB = amb[2];
    const float gy = 0.30f;                              // share of ambient added to the .y (sky) term
    put("shRed",   {0, aR*gy, 0, aR});
    put("shGreen", {0, aG*gy, 0, aG});
    put("shBlue",  {0, aB*gy, 0, aB});
    put("SunColor", {0, 0, 0, 0});
    put("SunDirection", {-sd[0], -sd[1], -sd[2], 0}); // travel direction = -toward-light
}

// The engine uniforms that are neither rig nor camera (detail/game_uniforms.h).
void game_base_uniforms(GameVals& vals, float lit) {
    auto put = [&](const char* n, std::initializer_list<float> f) { vals[n] = std::vector<float>(f); };
    // Identity for every UV set a VS may transform. Only 0 and 1 used to be filled, so a
    // VS reading TexTransform2..4 (AMAT 3845942) got zeros and every texture on those UV
    // sets sampled the single texel at (0, 0).
    for (int n = 0; n < kGameTexTransforms; ++n) {
        const std::string k = "TexTransform" + std::to_string(n);
        put((k + "A").c_str(), {1, 0, 0, 0});
        put((k + "B").c_str(), {0, 1, 0, 0});
    }
    // `LightBuffer` is NOT a scalar -- it is the engine's shared range-compression
    // constant VECTOR, and each lane means something different. Measured identical in
    // every material cbuffer of the capture (sample1 eid 1650 cb0[0], and the light
    // pass's own cb0[0] at eid 1599):
    //
    //     .x = 0.25   light-buffer ENCODE  (the light pass ends `mul o0, light, .x`)
    //     .y = 4.0    light-buffer DECODE  (materials do `light * .y`)
    //     .z = 1/128  reciprocal of .w
    //     .w = 128    SPECULAR POWER scale (`pow(NdotH, gloss * .w)`)
    //
    // This used to broadcast 0.8 into all four lanes, which silently wrecked the two
    // lanes that are not the decode: every shader computing specular got an exponent
    // of gloss*0.8 instead of gloss*128, turning a tight highlight into a wash across
    // the whole surface.
    //
    // Only the DECODE is ours to change: our light buffer is stored display-referred
    // rather than pre-divided by 4 (see kLightBufferDecode in state.h), so the
    // matching decode is 1.0 and `buffer * decode` lands on the same physical light
    // as the game's 0.245 * 4.0. The other three lanes are the game's own values.
    put("LightBuffer", {kLightBufferEncode * 0.25f, kLightBufferDecode * lit, 1.0f / 128.0f, 128.0f});
    // Character shaders pass the light through this curve: left unset they draw black.
    put("CharLightCurve", {kCharLightCurve[0], kCharLightCurve[1], kCharLightCurve[2], kCharLightCurve[3]});
    put("fxclr", {1, 1, 1, 1});                        // stipple-fade visibility (0 = discards all)
    put("StippleDensity", {0, 0, 0, 0}); put("StencilId", {0, 0, 0, 0});
    // Paired with ScreenDims in the deferred light-buffer fetch:
    //     uv = (screenPos.xy + TexelOffset.x) * ScreenDims.xy
    // Zero is correct on D3D11, where pixel centres already sit at the half-texel;
    // this is the D3D9-era half-pixel fixup. Set explicitly so the value is a
    // decision rather than an unwritten cbuffer slot that happens to be zero.
    put("TexelOffset", {0, 0, 0, 0});
    put("AmbientColor", {0, 0, 0, 0}); put("fadedif", {1, 1, 1, 1});
    // The model's own colour; the shaders double it, so 0.5 changes nothing and 0 draws black.
    put("ModelColor", {0.5f, 0.5f, 0.5f, 0.5f});
    // Alpha-test reference. Measured from a real frame: the material cbuffer holds
    // 0.25 here, and every cutout shader discards where diffuse alpha < 0.25 (they
    // spell it `saturate(2a) < 0.5`). Leaving this at 0 disabled the cutout in the
    // game shaders that read AlphaRef instead of hardcoding the constant, which drew
    // masked geometry (foliage, grates, hair) as solid quads.
    put("AlphaRef", {0.25f, 0.25f, 0.25f, 0.25f});
    put("FogColorNearMinusFar", {0, 0, 0, 0}); put("FogColorFar", {0, 0, 0, 0}); put("FogColorHeight", {0, 0, 0, 0});
    put("FogDepthCue", {0, 0, 0, 0}); put("FogParam0", {0, 0, 0, 0});
    put("WorldToShadowA", {0, 0, 0, 0}); put("WorldToShadowB", {0, 0, 0, 0}); put("WorldToShadowC", {0, 0, 0, 0});
    // Shadowing, explicitly disabled rather than left to chance. The lit material
    // shaders sample the shadow map at gSs15 (bound to solid WHITE by
    // build_one_game_mat) and then fade the result with WorldToShadowD:
    //     shadow = saturate(v7.w * WorldToShadowD.x + WorldToShadowD.y)
    // blended toward the sampled value. With a white map and D = 0 the whole chain
    // collapses to shadow = 1.0 (fully lit) -- traced through the real shader,
    // AMAT 135429 ps 4 instructions 8..30. That is the right offline answer: we
    // have no shadow-caster render, so nothing should be in shadow.
    put("WorldToShadowD", {0, 0, 0, 0});
    // No local lights. GW2's forward materials loop over LightCount point/spot
    // lights supplied per object by the engine; offline there are none, so the model
    // is lit by the global environment rig alone (SH ambient + sun), which is what
    // "lit like the game" means for a map's daylight.
    put("LightCount", {0, 0, 0, 0});
    put("LightPointAndSpotData", {0, 0, 0, 0});
}

} // namespace castlemist::render
