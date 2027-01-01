/// @file
/// @brief Every HLSL source string the model renderer compiles at startup.
///
/// Kept together so a shader can be found and diffed without hunting through
/// pipeline code. These are castlemist's *own* reconstruction shaders; the
/// game's real material shaders are DXBC blobs pulled out of the .dat and are
/// never compiled here.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

namespace castlemist::render::shaders {

// Same HLSL as gw2viewer.cpp (albedo * lambert + hemispheric ambient, optional
// 3DCX normal mapping, effect-material emissive path).
inline constexpr const char* kModel = R"(
cbuffer CB : register(b0) {
    row_major float4x4 uMVP;
    row_major float4x4 uModel;
    float3 uLightDir;  float uHasTex;
    float4 uTint;
    float  uHasNormal; float uIsEffect; float uHasSkin; float uMatKind; // matKind: 0 normal, 1 terrain, 2 water, 3 collision, 4 navmesh
    float  uExposure; float uLightMode; float uCutout; float _cbpad; // exposure(0=>1); lightMode 1=camera headlight
};
// Bone matrix palette as an unbounded StructuredBuffer (4 float4 rows per bone),
// so rigs of ANY size work (no fixed cap). Rows are row-major SkinMat rows, so
// float4x4(r0,r1,r2,r3) rebuilds the row-major matrix and mul(rowvec, M) is exact.
StructuredBuffer<float4> gBoneRows : register(t2);
float4x4 boneMat(uint i){ uint b=i*4u; return float4x4(gBoneRows[b], gBoneRows[b+1u], gBoneRows[b+2u], gBoneRows[b+3u]); }
Texture2D    gDiffuse : register(t0);
Texture2D    gNormal  : register(t1);
SamplerState gSamp    : register(s0);

struct VSIn  { float3 pos:POSITION; float3 nrm:NORMAL; float3 tan:TANGENT; float3 bit:BITANGENT; float2 uv:TEXCOORD0;
               uint4 bidx:BLENDINDICES; float4 bwt:BLENDWEIGHT; };
struct VSOut { float4 pos:SV_POSITION; float3 nrm:NORMAL; float3 tan:TANGENT; float3 bit:BITANGENT; float2 uv:TEXCOORD0;
               float up:TEXCOORD1; float height:TEXCOORD2; };

VSOut VSMain(VSIn i){
    VSOut o;
    float3 p = i.pos, nn = i.nrm, tt = i.tan, bb = i.bit;
    if (uHasSkin > 0.5){
        // Linear-blend skinning: blend the per-bone skin matrices by weight, then
        // transform position + tangent frame into the animated (model) space.
        float4x4 sm = i.bwt.x*boneMat(i.bidx.x) + i.bwt.y*boneMat(i.bidx.y)
                    + i.bwt.z*boneMat(i.bidx.z) + i.bwt.w*boneMat(i.bidx.w);
        p  = mul(float4(i.pos,1.0), sm).xyz;
        nn = mul(float4(i.nrm,0.0), sm).xyz;
        tt = mul(float4(i.tan,0.0), sm).xyz;
        bb = mul(float4(i.bit,0.0), sm).xyz;
    }
    o.pos = mul(float4(p,1.0), uMVP);
    o.nrm = normalize(mul(float4(nn,0.0), uModel).xyz);
    o.tan = normalize(mul(float4(tt,0.0), uModel).xyz);
    o.bit = normalize(mul(float4(bb,0.0), uModel).xyz);
    o.uv  = i.uv;
    o.up  = -i.nrm.z;  // geometric up-ness before rotation, for slope colour. Negated:
                       // GW2's +Z points DOWN, so a flat, sky-facing face has nrm.z = -1.
    o.height = p.z;    // world height (Z), for depth-tinting grass
    return o;
}

// Directional lighting calibrated to GW2's real per-map environment rig (env
// chunk, PackMapEnvDataLightV75: {byte3 color; float intensity; float3 dir}).
// A representative day preset has ONE dominant warm sun -- colour (255,233,192),
// intensity ~1.3 -- plus several dim COOL sky fills (intensity ~0.1-0.3, e.g.
// (124,172,248)). The old stand-in instead summed three near-equal white lights
// (0.85+0.45+0.30) on top of a bright ambient, for a peak radiance of ~2.1: any
// albedo above ~0.48 then clipped flat to white after saturate(). Here we mirror
// the game's shape -- a bright key + weak coloured fills + a modest hemisphere
// ambient -- for a sane energy budget, and let tonemapGamma() roll off highlights
// instead of hard-clipping (GW2 renders HDR, then tonemaps in post).
static const float3 kL0 = float3(-0.372, 0.651, 0.661); // key/sun (upper front-left)
static const float3 kL1 = float3( 0.780, 0.300,-0.548); // sky fill (right, cool)
static const float3 kL2 = float3( 0.000,-0.640,-0.768); // rim     (low back)
static const float3 kSun = float3(1.00, 0.91, 0.75);    // warm sun colour (env 255,233,192)
static const float3 kSky = float3(0.62, 0.74, 1.00);    // cool sky-fill colour (env ~124,172,248)
float wrapd(float3 N, float3 L){ float d = dot(N, L) * 0.5 + 0.5; return d * d; }
float3 envLight(float3 N){
    float ex = uExposure > 0.001 ? uExposure : 1.0;
    // Hemisphere ambient: cool sky above, slightly warmer ground bounce below.
    // The floor is deliberately non-trivial so faces turned away from the sun
    // (e.g. steep shadow-side cliffs) keep material detail instead of crushing to
    // black -- GW2's real ambient/sky term does the same.
    float3 amb = lerp(float3(0.21,0.22,0.25), float3(0.34,0.35,0.34), N.y * 0.5 + 0.5);
    amb *= _cbpad > 0.0 ? _cbpad : 1.0;   // ambient scale (0 = unset = 1; the CPU sends >= 1e-4)
    if (uLightMode > 0.5){
        // Camera-following headlight. The key light comes from -uLightDir, a
        // camera-relative direction the CPU tilts via the "light angle" slider, so
        // the surface facing the viewer stays lit no matter how the model is
        // orbited (fixes "kamera diubah jadi gelap"). A weak opposite rim keeps
        // some shape; tilting the angle away from the camera darkens the front.
        float3 Lk = normalize(-uLightDir);
        float key = saturate(dot(N, Lk)) * 0.88 + wrapd(N, Lk) * 0.12;
        float rim = wrapd(N, normalize(float3(-Lk.x, Lk.y, -Lk.z))) * 0.10;
        return amb + (kSun * key + kSky * rim) * ex;
    }
    // Key sun: mostly Lambert with a touch of wrap so shadowed faces don't go black.
    float key  = saturate(dot(N, kL0)) * 0.80 + wrapd(N, kL0) * 0.20;
    float fill = wrapd(N, kL1) * 0.22;   // dim cool fill
    float rim  = wrapd(N, kL2) * 0.12;   // dim warm back-rim
    float3 diff = kSun * (key + rim * 0.5) + kSky * fill;
    return amb + diff * ex;               // ambient stays fixed; ex scales only direct light
}
// HDR-ish tonemap + gamma. The exponential rolloff asymptotes to 1 so bright
// surfaces read as bright rather than snapping to a flat, detail-less white
// (which is what made lit models look "putih"). Replaces a hard saturate().
float3 tonemapGamma(float3 c){
    c = 1.0 - exp(-max(c, 0.0) * 1.05);
    return pow(saturate(c), 1.0/2.2);
}

float4 PSMain(VSOut i):SV_TARGET{
    float3 N = normalize(i.nrm);
    float ndl = saturate(dot(N, -uLightDir));
    float3 amb = lerp(float3(0.18,0.20,0.24), float3(0.42,0.42,0.40), N.y*0.5+0.5);

    // Terrain: grass on flat ground, rock on steep slopes (slope from geometric
    // up-ness), with a little height variation. No real splat textures yet.
    if (uMatKind > 0.5 && uMatKind < 1.5){
        float slope = saturate(1.0 - i.up);                 // 0 flat .. 1 vertical
        float3 grass = float3(0.24, 0.42, 0.17);
        float3 grassHi = float3(0.34, 0.52, 0.24);
        float3 rock  = float3(0.34, 0.30, 0.26);
        float3 g = lerp(grass, grassHi, saturate(i.height*0.002 + 0.5));
        float3 albedo = lerp(g, rock, smoothstep(0.28, 0.62, slope));
        float3 col = albedo * envLight(N);
        return float4(tonemapGamma(col), 1.0);
    }
    // Water: translucent blue sheet (pools where terrain sits below it).
    if (uMatKind > 1.5 && uMatKind < 2.5){
        float3 water = float3(0.04, 0.22, 0.38);
        float fres = pow(1.0 - saturate(N.y), 4.0);          // subtle rim brighten
        float3 col = water * (0.7 + ndl*0.4) + float3(0.05,0.10,0.14)*fres;
        return float4(pow(saturate(col), 1.0/2.2), 0.78);
    }
    // Collision: translucent orange overlay (physics geometry), lit for shape.
    if (uMatKind > 2.5 && uMatKind < 3.5){
        float3 c = float3(1.00, 0.55, 0.08) * (0.45 + ndl*0.55);
        return float4(pow(saturate(c), 1.0/2.2), 0.55);
    }
    // Nav mesh: translucent magenta overlay (coarse pathfinding regions + portal edges).
    if (uMatKind > 3.5){
        float3 c = float3(0.85, 0.20, 0.85) * (0.45 + ndl*0.55);
        return float4(pow(saturate(c), 1.0/2.2), 0.55);
    }

    float4 tex = uHasTex > 0.5 ? gDiffuse.Sample(gSamp, i.uv) : float4(0.75,0.75,0.78,1.0);
    // GW2 ordinary (non-blended) materials are CUTOUT, never alpha-blended. Verified
    // against a real frame capture (sample1.rdc): 50 of 87 material/prepass pixel
    // shaders run exactly
    //     add_sat a,a,a ; add a,-0.5 ; lt a,0 ; discard_nz     ==  clip(saturate(2a) - 0.5)
    // on the DIFFUSE alpha -- i.e. discard where alpha < 0.25 -- and then write a
    // CONSTANT alpha (32 shaders `mov o0.w, cb0[..]`, 12 a literal; only 8 compute a
    // real opacity, and those are the genuinely blended ones). So a diffuse map's
    // alpha channel is a coverage MASK, not opacity: using it to blend is what made
    // foliage/hair/grates/chain look wrong. Cutout here, opaque alpha on output.
    // uCutout gates it to textures whose alpha really is a mask (see hasCutout), so a
    // material that just leaves alpha at 0 is not erased.
    if (uHasTex > 0.5 && uIsEffect < 0.5 && uCutout > 0.5) clip(saturate(tex.a * 2.0) - 0.5);
    // 7 and 8: a see-through surface baked with the material's own shaders (extract/see_through.h):
    // lit, and its alpha is its opacity; 8 also writes colour x alpha, for a One source blend.
    if (uIsEffect > 6.5){
        float3 o = tonemapGamma(tex.rgb * uTint.rgb * envLight(N));
        return float4(uIsEffect > 7.5 ? o * tex.a : o, tex.a);
    }
    if (uIsEffect > 0.5){
        // Split each texel between a shaded-surface part and a self-illuminated
        // (emissive) part. Genuinely bright pixels -- runes, energy trails, fire,
        // gem cores -- read as glow; the dark body of a texture (metal, cloth, a
        // plain diffuse map that only *looks* effect-y to the classifier) is lit
        // like an ordinary surface instead of collapsing to a flat, unlit blob.
        // That flat-blob output was the "aneh dan jelek" look on weapon/armor/mount
        // skins. envLight(N) here uses the geometric normal (no normal map in the
        // effect pass), which is enough to give the surface real form.
        float lum  = dot(tex.rgb, float3(0.299,0.587,0.114));
        float glow = smoothstep(0.30, 0.80, lum);        // 0 = surface .. 1 = emissive
        float3 base = tex.rgb * uTint.rgb;
        float3 lit  = base * envLight(N);                // shaded as a lit surface
        float3 col  = lerp(lit, base, glow) + base * glow * 0.5;  // emissive punch on the glow
        // uIsEffect 2 to 5: the material's own shader takes its opacity from the diffuse alpha
        // (detail/effect_alpha.h); 3 and 5 also write colour x alpha, as that shader does for
        // its One source blend; 4 and 5 have no lighting: the texture's colour as it is.
        // 1: no such reading, the brightness keys the alpha as well.
        // 6: the texture is a shape read by its green alone, and the tint is the colour.
        float  a    = (uIsEffect > 5.5 ? tex.g : uIsEffect > 1.5 ? tex.a : saturate(max(lum, tex.a))) * uTint.a;
        float3 o    = uIsEffect > 5.5 ? saturate(uTint.rgb) : uIsEffect > 3.5 ? saturate(base) : tonemapGamma(col);
        if ((uIsEffect > 2.5 && uIsEffect < 3.5) || uIsEffect > 4.5) o *= a;
        return float4(o, a);
    }
    if (uHasNormal > 0.5){
        float2 nxy = gNormal.Sample(gSamp, i.uv).xy * 2.0 - 1.0;
        float  nz  = sqrt(saturate(1.0 - dot(nxy,nxy)));
        float3x3 TBN = float3x3(normalize(i.tan), normalize(i.bit), N);
        N = normalize(mul(float3(nxy, nz), TBN));
        ndl = saturate(dot(N, -uLightDir));
    }
    float3 albedo = tex.rgb * uTint.rgb;
    float3 col = albedo * envLight(N);
    return float4(tonemapGamma(col), uMatKind < -0.5 ? uTint.a : 1.0);   // -1: a see-through flat colour
}
)";

// Unlit coloured lines for the skeleton overlay (bone lines + joint
// crosses). Reuses register(b0): only the leading uMVP of CB is read.
inline constexpr const char* kLine = R"(
cbuffer CB : register(b0) { row_major float4x4 uMVP; };
struct LineOut { float4 pos : SV_POSITION; float3 col : COLOR; };
LineOut VSLine(float3 pos : POSITION, float3 col : COLOR) { LineOut o; o.pos = mul(float4(pos, 1.0), uMVP); o.col = col; return o; }
float4 PSLine(LineOut i) : SV_TARGET { return float4(i.col, 1.0); }
)";

// Glass, water and heat haze in the Full view: materials whose own shader draws a tinted copy
// of the scene (AMAT texture role 36; glass_material.cpp). Compiled after kModel in one source,
// so it shares kModel's CB, skinning, light and tonemap. No scene copy is made here: the pixel
// shader gives what the surface adds (o.add) and how much of what is behind passes through
// (o.through), and a dual-source blend puts the two together.
inline constexpr const char* kGlass = R"(
cbuffer Glass : register(b1) {
    float3 uEye;       float uShine;      // uShine: the shader samples the environment cube
    float3 uPassTint;  float uMaskTint;   // uMaskTint 1: the mask's blue says where the tint is
    float4 uSpec;                         // highlight colour, power
    float4 uMaskSel;                      // which mask channel is the opacity
    float  uOpacity; float uCover; float uGlow; float uPane;  // uOpacity: see GlassOpacity
    uint   uCoverUv; uint uMaskUv; uint uPaneUv; uint _g1;
    float3 uGateHi; float uGateMult;
    float3 uGateLo; float _g2;
    float4 uLayerBy;                      // GlassCB::layerBy
};
Texture2D gMask : register(t3);
Texture2D gGlow : register(t4);
Texture2D gPane : register(t5);
TextureCube gOwnCube : register(t6);

struct GlassIn  { float3 pos:POSITION; float3 nrm:NORMAL; float2 uv[8]:TEXCOORD0;
                  uint4 bidx:BLENDINDICES; float4 bwt:BLENDWEIGHT; };
struct GlassV   { float4 pos:SV_POSITION; float3 nrm:NORMAL; float3 wpos:TEXCOORD0;
                  float2 uvCover:TEXCOORD1; float2 uvMask:TEXCOORD2; float2 uvPane:TEXCOORD3; };
struct GlassOut { float4 add:SV_Target0; float4 through:SV_Target1; };

GlassV VSGlass(GlassIn i){
    GlassV o;
    float3 p = i.pos, nn = i.nrm;
    if (uHasSkin > 0.5){
        float4x4 sm = i.bwt.x*boneMat(i.bidx.x) + i.bwt.y*boneMat(i.bidx.y)
                    + i.bwt.z*boneMat(i.bidx.z) + i.bwt.w*boneMat(i.bidx.w);
        p  = mul(float4(i.pos,1.0), sm).xyz;
        nn = mul(float4(i.nrm,0.0), sm).xyz;
    }
    o.pos  = mul(float4(p,1.0), uMVP);
    o.wpos = mul(float4(p,1.0), uModel).xyz;
    o.nrm  = mul(float4(nn,0.0), uModel).xyz;
    o.uvCover = i.uv[uCoverUv];
    o.uvMask  = i.uv[uMaskUv];
    o.uvPane  = i.uv[uPaneUv];
    return o;
}

GlassOut PSGlass(GlassV i){
    if (uOpacity > 5.5){
        float4 top = gGlow.Sample(gSamp, i.uvCover);
        float3 mask = uCover > 0.5 ? gMask.Sample(gSamp, i.uvMask).rgb : 1.0;
        float k = saturate(uLayerBy.x + uLayerBy.y * top.a + uLayerBy.z * mask.g);
        float3 c = top.rgb;
        if (uPane > 0.5) c *= 2.0 * gPane.Sample(gSamp, i.uvCover).rgb;
        float3 light = 2.0 * top.rgb * uPassTint * (uLayerBy.w > 0.5 ? k.xxx : mask);
        GlassOut g;
        g.add = float4(tonemapGamma(c * envLight(normalize(i.nrm))) * k + saturate(light), 1.0);
        g.through = float4((1.0 - k).xxx, 1.0);
        return g;
    }
    if (uOpacity > 4.5){
        // AMAT 221571's pixel shader: its own cube, seen through the surface as through a window.
        float3 look = normalize(i.wpos - uEye) - 0.03 * gDiffuse.Sample(gSamp, i.uvCover).rgb;
        float4 sky = gOwnCube.Sample(gSamp, look);
        sky.rgb /= max(sky.a, 1.0 / 255);
        GlassOut g;
        g.add = float4(saturate(sky.rgb * sky.rgb), 1.0);
        g.through = float4(0.0, 0.0, 0.0, 1.0);
        return g;
    }
    if (uOpacity > 3.5){
        // AMAT 45571's pixel shader, line for line. Its blend is One / InvSrcColor.
        float3 d = uGateMult * gMask.Sample(gSamp, i.uvMask).rgb - gDiffuse.Sample(gSamp, i.uvCover).rgb;
        float3 c = saturate(d.r * saturate(uGateLo * saturate(1.0 - d) + d * uGateHi));
        GlassOut g;
        g.add = float4(c, 1.0);
        g.through = float4(1.0 - c, 1.0);
        return g;
    }
    float3 V = normalize(uEye - i.wpos);
    float3 N = normalize(i.nrm);
    if (dot(N, V) < 0.0) N = -N;                       // both sides of a sheet shine
    float rim = pow(1.0 - saturate(dot(N, V)), 1.5);   // the game's own fresnel power

    float4 mask = gMask.Sample(gSamp, i.uvMask);
    float3 tint = lerp(1.0, uPassTint, uMaskTint > 0.5 ? mask.z : 1.0);
    float3 through = tint * (1.0 - 0.3 * pow(rim, 4.0));
    float3 add  = 0.0;

    // The part its own texture covers: lead, dirt, frosting. saturate(2a), as the game does.
    float cover = 0.0;
    if (uCover > 0.5){
        float4 tex = gDiffuse.Sample(gSamp, i.uvCover);
        cover = saturate(tex.a * 2.0);
        add   = tonemapGamma(tex.rgb * envLight(N)) * cover;
        through *= 1.0 - cover;
    }
    // Shine: a plain sky-over-ground reflection by fresnel, and one highlight.
    float3 R = reflect(-V, N);
    float  k = uShine * rim * 0.6;
    add   = add * (1.0 - k) + lerp(float3(0.30,0.29,0.28), float3(0.62,0.70,0.80), R.y*0.5+0.5) * k;
    through *= 1.0 - k;
    float3 H = normalize(V - normalize(uLightDir));
    add += uSpec.rgb * pow(saturate(dot(N, H)), max(uSpec.w, 1.0));
    if (uGlow > 0.0) add += gGlow.Sample(gSamp, i.uvCover).rgb * uGlow;

    float o = 1.0;
    if (uOpacity > 2.5)      o = rim;
    else if (uOpacity > 1.5) o = cover;
    else if (uOpacity > 0.5) o = dot(mask, uMaskSel);
    GlassOut r;
    if (uPane > 0.5){
        // The game draws scene x 2 x the pane's own texture; the blend adds the two outputs up.
        float3 k = through * 2.0 * gPane.Sample(gSamp, i.uvPane).rgb;
        r.add = float4(saturate(k - 1.0), 1.0);
        r.through = float4(saturate(k), 1.0);
        return r;
    }
    r.add  = float4(saturate(add) * o, 1.0);
    r.through = float4(1.0 - o + o * saturate(through), 1.0);
    return r;
}
)";

// Flat-colored wireframe overlay for "which submesh is this" -- drawn as a
// second pass over one already-shaded submesh. The full GVertex input struct
// (identical to kModel's VSIn) is declared purely so this shader's reflected
// input signature is compatible with g_il, letting the highlight pass reuse
// it without a second input layout; only POSITION and the skin inputs are
// actually read. Skinning mirrors VSMain exactly (same rest-pose g_vb + bone
// palette) so a posed model's highlight tracks its current pose. Reuses the
// SAME CB layout as kModel so the highlight pass can set uMVP/uHasSkin/uTint
// on the shared g_cb without a separate constant buffer.
inline constexpr const char* kHighlight = R"(
cbuffer CB : register(b0) {
    row_major float4x4 uMVP;
    row_major float4x4 uModel;
    float3 uLightDir;  float uHasTex;
    float4 uTint;
    float  uHasNormal; float uIsEffect; float uHasSkin; float uMatKind;
    float  uExposure; float uLightMode; float uCutout; float _cbpad;
};
StructuredBuffer<float4> gBoneRowsHi : register(t2);
float4x4 boneMatHi(uint i){ uint b=i*4u; return float4x4(gBoneRowsHi[b], gBoneRowsHi[b+1u], gBoneRowsHi[b+2u], gBoneRowsHi[b+3u]); }
struct VSInHi { float3 pos:POSITION; float3 nrm:NORMAL; float3 tan:TANGENT; float3 bit:BITANGENT; float2 uv:TEXCOORD0;
                uint4 bidx:BLENDINDICES; float4 bwt:BLENDWEIGHT; };
float4 VSHighlight(VSInHi i) : SV_POSITION {
    float3 p = i.pos;
    if (uHasSkin > 0.5) {
        float4x4 sm = i.bwt.x*boneMatHi(i.bidx.x) + i.bwt.y*boneMatHi(i.bidx.y)
                    + i.bwt.z*boneMatHi(i.bidx.z) + i.bwt.w*boneMatHi(i.bidx.w);
        p = mul(float4(i.pos,1.0), sm).xyz;
    }
    return mul(float4(p,1.0), uMVP);
}
float4 PSHighlight() : SV_TARGET { return uTint; }
)";

// The colour-by debug view (debug_view.cpp): one flat colour per draw (uTint), or with
// uIslands one per triangle from gTriColor (packed 0xAABBGGRR, debug_colors.h) at
// uTriBase + SV_PrimitiveID. A light two-sided N.L keeps the shape readable without
// moving the colour far from the legend's swatch: a face turned to the light is the
// swatch itself. Same VSIn and CB layout as kModel (g_il and g_cb serve it); uTriBase
// is the CB's last slot, written as the bits of a uint.
inline constexpr const char* kColorBy = R"(
cbuffer CB : register(b0) {
    row_major float4x4 uMVP;
    row_major float4x4 uModel;
    float3 uLightDir;  float uHasTex;
    float4 uTint;
    float  uHasNormal; float uIslands; float uHasSkin; float uMatKind;
    float  uExposure; float uLightMode; float uCutout; uint uTriBase;
};
StructuredBuffer<float4> gBoneRowsCb : register(t2);
Buffer<uint> gTriColor : register(t3);
float4x4 boneMatCb(uint i){ uint b=i*4u; return float4x4(gBoneRowsCb[b], gBoneRowsCb[b+1u], gBoneRowsCb[b+2u], gBoneRowsCb[b+3u]); }
struct VSInCb { float3 pos:POSITION; float3 nrm:NORMAL; float3 tan:TANGENT; float3 bit:BITANGENT; float2 uv:TEXCOORD0;
                uint4 bidx:BLENDINDICES; float4 bwt:BLENDWEIGHT; };
struct VSOutCb { float4 pos:SV_POSITION; float3 nrm:NORMAL; };
VSOutCb VSColorBy(VSInCb i){
    VSOutCb o;
    float3 p = i.pos, n = i.nrm;
    if (uHasSkin > 0.5){
        float4x4 sm = i.bwt.x*boneMatCb(i.bidx.x) + i.bwt.y*boneMatCb(i.bidx.y)
                    + i.bwt.z*boneMatCb(i.bidx.z) + i.bwt.w*boneMatCb(i.bidx.w);
        p = mul(float4(i.pos,1.0), sm).xyz;
        n = mul(float4(i.nrm,0.0), sm).xyz;
    }
    o.pos = mul(float4(p,1.0), uMVP);
    o.nrm = mul(float4(n,0.0), uModel).xyz;
    return o;
}
float4 PSColorBy(VSOutCb i, uint prim : SV_PrimitiveID) : SV_TARGET {
    float3 c = uTint.rgb;
    if (uIslands > 0.5){
        uint p = gTriColor[uTriBase + prim];
        c = float3(p & 255u, (p >> 8) & 255u, (p >> 16) & 255u) / 255.0;
    }
    float3 N = normalize(i.nrm);
    float d = abs(dot(N, normalize(-uLightDir)));
    return float4(c * (0.62 + 0.38 * d), 1.0);
}
)";

// The normal views (normal_view.cpp). PSNormalMap draws the normal map of a material that has
// no game shader to ask, at UV0 (one with a game shader runs that, edited: dxbc_patch.h); alpha
// 1 marks a texel of a normal map, 0.5 a surface without one. PSWorldNormal turns those texels
// into the model's own axes with the tangent frame the Full view uses. It draws every triangle
// again and keeps the pixels whose depth is the one the texel was drawn at, so what a cutout
// removed stays removed. Positions come already skinned, as in the light pre-pass.
inline constexpr const char* kNormalView = R"(
cbuffer CB : register(b0) {
    row_major float4x4 uMVP; row_major float4x4 uModel;
    float3 uLightDir; float uHasTex;
    float4 _cbTint;
    float  uHasNormal; float3 _cbFlags;
    float  _cbExposure; float _cbLightMode; float uCutout; float _cbPad;
};
Texture2D    gDiffuse : register(t0);
Texture2D    gNormal  : register(t1);
SamplerState gSamp    : register(s0);
struct VIn  { float3 pos:POSITION; float3 nrm:NORMAL; float3 tan:TANGENT; float3 bit:BITANGENT; float2 uv:TEXCOORD0; };
struct VOut { float4 pos:SV_POSITION; float3 nrm:TEXCOORD0; float3 tan:TEXCOORD1; float3 bit:TEXCOORD2; float2 uv:TEXCOORD3;
              float3 at:TEXCOORD4; };
VOut VSNormal(VIn i){
    VOut o;
    o.pos = mul(float4(i.pos, 1.0), uMVP);
    o.nrm = i.nrm; o.tan = i.tan; o.bit = i.bit; o.uv = i.uv; o.at = i.pos;
    return o;
}
float4 PSNormalMap(VOut i):SV_TARGET{
    if (uHasTex > 0.5 && uCutout > 0.5) clip(saturate(gDiffuse.Sample(gSamp, i.uv).a * 2.0) - 0.5);
    if (uHasNormal > 0.5) return float4(gNormal.Sample(gSamp, i.uv).rgb, 1.0);
    return float4(0.35, 0.35, 0.35, 0.5);
}
Texture2D        gMap   : register(t0);
Texture2D<float> gDepth : register(t1);
float4 PSWorldNormal(VOut i):SV_TARGET{
    int3 px = int3(i.pos.xy, 0);
    float4 m = gMap.Load(px);
    clip(m.a - 0.25);
    // The game's vertex shader rounds its positions another way than uMVP does: allow a slope's
    // worth and half a percent of the distance (1 - z shrinks with it).
    clip(fwidth(i.pos.z) + 0.005 * (1.0 - i.pos.z) + 0.000001 - abs(gDepth.Load(px) - i.pos.z));
    float3 n = i.nrm;
    if (m.a > 0.75 && dot(i.tan, i.tan) > 0.0001 && dot(i.bit, i.bit) > 0.0001) {
        float2 xy = m.xy * 2.0 - 1.0;
        n = xy.x * normalize(i.tan) + xy.y * normalize(i.bit) + sqrt(saturate(1.0 - dot(xy, xy))) * normalize(i.nrm);
    }
    // The back of a two-sided surface faces the other way. ddx x ddy is the side towards the viewer.
    if (dot(i.nrm, cross(ddx(i.at), ddy(i.at))) < 0.0) n = -n;
    n = normalize(n);
    return float4(float3(n.x, n.y, -n.z) * 0.5 + 0.5, 1.0);   // GW2's +Z points down: blue is up
}
)";

// Per-vertex-colored line shader for the Blender-style gizmo, ground grid and
// world-axis triad. Reuses register(b0)'s leading uMVP (CB). Alpha lets faint
// grid lines and highlighted handles share one draw.
inline constexpr const char* kGizmo = R"(
cbuffer CB : register(b0) { row_major float4x4 uMVP; };
struct VIn  { float3 pos:POSITION; float4 col:COLOR0; };
struct VOut { float4 pos:SV_POSITION; float4 col:COLOR0; };
VOut VSGiz(VIn i){ VOut o; o.pos = mul(float4(i.pos,1.0), uMVP); o.col = i.col; return o; }
float4 PSGiz(VOut i):SV_TARGET{ return i.col; }
)";

// The particle sprites: their corners are render::PartVtx (particle_sprites.h).

inline constexpr const char* kParticle = R"(
// uSoft: over how many units, near, far; w: the material's own law (render::sprite_rule), 0 = none
// uLow, uHigh: the two colours of one whose colour runs between them, w: where it leaves and reaches them; uPair.x: the power
cbuffer CB : register(b0) { row_major float4x4 uMVP; float4 uSoft; float4 uLow; float4 uHigh; float4 uPair; };
Texture2D tex0 : register(t0);
SamplerState samp0 : register(s0);
// luv = quad-local coordinate in [-1,1] on each axis (the billboard corner sign),
// carried separately from the atlas uv so the soft-edge falloff is correct even
// when uv is a flipbook sub-rect.
// own: the particle's alpha, and what its opacity is multiplied by, for a law.
struct VSIn  { float3 pos:POSITION; float2 uv:TEXCOORD0; float2 luv:TEXCOORD1; float2 own:TEXCOORD2; float4 col:COLOR0; };
struct VSOut { float4 pos:SV_POSITION; float2 uv:TEXCOORD0; float2 luv:TEXCOORD1; float4 col:COLOR0; float3 own:TEXCOORD2; };
VSOut VSPart(VSIn i){ VSOut o; o.pos = mul(float4(i.pos,1), uMVP); o.own = float3(i.own, o.pos.w); o.uv=i.uv; o.luv=i.luv; o.col=i.col; return o; }
// How much of the sprite shows before the solid thing behind it: the game's own soft edge
// (DepthFade in its shader library). texDepth: the depth buffer of the solid parts, the size of
// the picture. NO_SOFT: the map window's effects, which have no such texture.
#ifdef NO_SOFT
float Soft(VSOut i) { return 1; }
#else
Texture2D<float> texDepth : register(t1);
float Soft(VSOut i) {
    if (uSoft.x <= 0) return 1;
    float d = texDepth.Load(int3(i.pos.xy, 0));
    if (d >= 1) return 1;   // nothing behind
    float behind = uSoft.y * uSoft.z / (uSoft.z - d * (uSoft.z - uSoft.y));
    return smoothstep(0, 1, saturate((behind - i.own.z) / uSoft.x));
}
#endif
// What the game's own shader writes, as far as extract::SpriteLaw::apply knows it: the colour in rgb, the opacity in a.
float Smooth(float x) { x = saturate(x); return x * x * (3 - 2 * x); }
float Left(float of, float fade, float from) { return Smooth((of + fade - 1) * from / max(1 - from, 1e-4)); }
float4 Law(float4 t, VSOut i) {
    int is = int(uSoft.w);
    int how = (is >> 4) & 7, runs = (is >> 7) & 3;   // SpriteFade, SpritePair
    float from = frac(uSoft.w), fade = i.own.x;
    if (how == 4) fade = Smooth((t.a - i.col.g) / (i.col.b - i.col.g)) * i.own.x;
    else if (how == 5) fade = Smooth((t.a * i.own.x - i.col.g) / (i.col.b - i.col.g));
    else if (how) {
        float a = Left(t.a, i.own.x, from), l = Left(dot(t.rgb, float3(0.3, 0.59, 0.11)), i.own.x, from);
        fade = how == 1 ? a : how == 3 ? l : lerp(l, a, t.a);
    }
    float3 c = i.col.rgb;
    if (runs) {
        float at = pow(max(runs == 1 ? i.col.r : runs == 3 ? i.own.x : fade, 1e-6), uPair.x);
        if (runs == 2) at = Smooth((at - uLow.w) / (uHigh.w - uLow.w));
        c = lerp(uLow.rgb, uHigh.rgb, at);
    }
    int mask = is >> 10;   // 1 to 3: the picture is no colour, this channel of it lies between the two
    c = mask ? lerp(uLow.rgb, uHigh.rgb, mask == 1 ? t.r : mask == 2 ? t.g : t.b) : c * t.rgb;
    return float4(c * ((is & 1) ? t.a : 1) * ((is & 2) ? fade : 1), i.own.y * ((is & 4) ? t.a : 1) * ((is & 8) ? fade : 1));
}
float4 PSPart(VSOut i):SV_TARGET{
    float4 t = tex0.Sample(samp0, i.uv);
    // Round off the billboard: fade the outer rim of the quad so sprites read as
    // soft round puffs instead of hard bright squares (the "efek partikel jelek"
    // look). Only the outer ~28% is touched, so authored sprite detail is kept.
    float r    = length(i.luv);
    float edge = 1.0 - smoothstep(0.72, 1.0, r);
    if (uSoft.w > 0) return Law(t, i) * i.col.a * edge * Soft(i);
    // premultiply-ish additive glow: modulate by particle color, weight by alpha
    float3 rgb = t.rgb * i.col.rgb;
    float  a   = t.a * i.col.a * edge * Soft(i);
    return float4(rgb * a, a);
}
// For a material whose blend multiplies the source by SrcAlpha: the colour as it is. The
// game's shader for these (AMAT 19255: 2 x texture x colour, alpha out) leaves the alpha to
// the blend, so PSPart's own multiply counted it twice. The x2 comes in through the vertex
// colour, only for a shader that has it.
float4 PSPartStraight(VSOut i):SV_TARGET{
    float4 t = tex0.Sample(samp0, i.uv);
    float edge = 1.0 - smoothstep(0.72, 1.0, length(i.luv));
    if (uSoft.w > 0) {
        float4 c = Law(t, i);
        return float4(c.rgb, c.a * i.col.a * edge * Soft(i));
    }
    return float4(t.rgb * i.col.rgb, t.a * i.col.a * edge * Soft(i));
}
)";

// Fullscreen blit of the game-shader output to the backbuffer.
//
// The game's equivalent final pass is literally three instructions -- sample,
// `mul r0, r0, cb0[0].x` with cb0[0].x = 0.999985, move out -- i.e. a plain copy
// with NO tonemap operator, because nothing upstream ever left LDR (see
// kGameLightDecode in state.h). This used to apply exposure 1.9, an ambient lift
// and a soft-knee filmic curve; that was compensation for a light-buffer decode
// that was 5x too dark, and with the decode fixed it only distorts the image.
//
// gP.x/y/z survive as *viewer* knobs (GW2_POSTEXP / POSTAMB / POSTGAMMA) and are
// neutral (1,0,1) by default, so the default output matches the game.
inline constexpr const char* kPost = R"(
Texture2D gScene : register(t0);
SamplerState gSamp : register(s0);
cbuffer Post : register(b0) { float4 gP; float4 gGround; }; // x=exposure y=ambient z=invGamma; gGround: PSDepth
struct VO { float4 pos:SV_Position; float2 uv:TEXCOORD0; };
VO VSPost(uint id:SV_VertexID) {
    VO o; float2 t = float2((id << 1) & 2, id & 2);
    o.uv = t; o.pos = float4(t * float2(2,-2) + float2(-1,1), 0, 1); return o;
}
float4 PSPost(VO i):SV_Target {
    float3 c = gScene.Sample(gSamp, i.uv).rgb;
    c = c * gP.x + gP.y;                        // exposure + ambient lift (neutral by default)
    // No tonemap operator, matching the game: its final pass is a plain copy. The
    // soft-knee rolloff that used to live here existed to hide the over-bright
    // result of a 1.9x exposure that itself only existed because the renderer was
    // drawing with each material's normal-prepass shader instead of its lit one.
    // Both are gone; with gP = (1,0,1) this is now literally a copy.
    c = pow(saturate(c), gP.z);                // gamma (invGamma in gP.z)
    return float4(c, 1);
}
// The scene as a refracting material reads it: alpha 0, as Game 1:1's copy has it.
float4 PSBehind(VO i):SV_Target { return float4(gScene.Load(int3(i.pos.xy, 0)).rgb, 0); }
// The depth buffer in gScene as the game's shaders read the scene's depth (AMAT texture role 35):
// they take texel * far - near for its distance and subtract the pixel's own depth before the
// divide (clip z), so a texel is (that same clip z + near) / far, and a surface that touches
// another reads exactly 0 between them. gP: near, far, what the empty background gets.
// Drawing the depth in a pass of its own is an idea from upstream (Ridwan Hidayatullah, MIT), 3d27797.
// gGround: the ground under a character, which nobody drew (detail/trail_sprites.h ground_in_depth);
// its depth at x, y of the picture is x * .x + y * .y + .z, and .w is 0 where there is none.
float GroundDepth(VO i) { return gGround.w > 0 ? dot(float3(i.uv * float2(2,-2) + float2(-1,1), 1), gGround.xyz) : 0; }
float4 PSDepth(VO i):SV_Target {
    float d = gScene.Load(int3(i.pos.xy, 0)).r;
    float g = GroundDepth(i);
    if (g > 0) d = min(d, g);
    if (d >= 1) return gP.z;
    return (gP.x * gP.y / (gP.y - d * (gP.y - gP.x)) * d + gP.x) / gP.y;
}
// Marks what stands before that ground in the alpha of the scene's copy, drawn where it is nearer than
// the ground (the depth test: greater). Footprints and the like leave out what has an odd number there,
// so they lie on the ground and not on the legs.
struct Stands { float4 mark:SV_Target; float depth:SV_Depth; };
Stands PSStands(VO i) {
    Stands o; o.mark = float4(0, 0, 0, 1 / 255.0); o.depth = GroundDepth(i);
    if (o.depth <= 0 || o.depth >= 1) discard;
    return o;
}
)";

// (1) World-normal G-buffer. Reuses CB (register b0): only uMVP + uModel are read.
// Input is GVertex (POSITION+NORMAL used) -- works with the already-skinned buffer,
// so the stored normals match exactly what the material pass will draw at each pixel.
// The cutout MUST be applied here too. In the real frame the normal prepass runs the
// SAME `clip(saturate(2*diffuse.a) - 0.5)` test before writing the normal (e.g. the
// captured prepass PS samples `t0.wxyz` -> alpha only, discards, then writes
// normal*0.5+0.5). Without it, cut-away texels (leaf gaps, hair card edges, grate
// holes) still deposit a normal, so the light buffer -- and every material that
// samples it at t14 -- gets lit geometry where the game has a hole.
inline constexpr const char* kNormalGBuffer = R"(
cbuffer CB : register(b0) {
    row_major float4x4 uMVP; row_major float4x4 uModel;
    float3 uLightDir; float uHasTex;
    float4 _cbTint;
    float4 _cbFlags;
    float  _cbExposure; float _cbLightMode; float uCutout; float uCutoff; // uCutoff > 0: moved in the Shader view
};
Texture2D    gDiffuse : register(t0);
SamplerState gSamp    : register(s0);
// Same inputs in the same order as kModel's VSIn: this pass reuses g_il, and D3D11
// matches an input layout by register. Leaving tan/bit out hands `uv` the tangent,
// and the cut-out test then drops whole areas of opaque armor and skin.
struct VIn  { float3 pos:POSITION; float3 nrm:NORMAL; float3 tan:TANGENT; float3 bit:BITANGENT; float2 uv:TEXCOORD0; };
struct VOut { float4 pos:SV_POSITION; float3 wn:TEXCOORD0; float2 uv:TEXCOORD1; };
VOut VSNrm(VIn i){
    VOut o;
    o.pos = mul(float4(i.pos, 1.0), uMVP);
    o.wn  = normalize(mul(float4(i.nrm, 0.0), uModel).xyz);  // world-space normal
    o.uv  = i.uv;
    return o;
}
float4 PSNrm(VOut i):SV_TARGET{
    if (uHasTex > 0.5 && uCutout > 0.5) {
        float a = gDiffuse.Sample(gSamp, i.uv).a;
        clip(uCutoff > 0.0 ? a - uCutoff : saturate(a * 2.0) - 0.5);
    }
    return float4(normalize(i.wn) * 0.5 + 0.5, 1.0);
}
)";

// (2) Fullscreen light-accumulation pass. Reads the world-normal buffer and writes
// the game's EXACT SH diffuse-lighting model -- ported verbatim from the real
// Forward-SH-lit material pixel shader extracted from the client executable
// (tools/shaders/exe_shaders #1428). The game computes, per channel:
//     SH ambient = dot(float4(N,1), sh{Red,Green,Blue})     (directional, not flat)
//     sun diffuse = saturate(dot(float4(N,1), shSun)) * shSunColor.rgb
//     colour      = SH ambient + shadow * sun diffuse        (shadow = 1 offline)
// driven by the SAME sh* rig the forward materials use (g_game_vals), so deferred
// materials (which sample this buffer as gSs14) and forward materials shade with
// one consistent, game-accurate lighting model. Background (N=0) collapses to the
// SH DC term (each channel's .w) = ambient only. .a carries a specular proxy.
inline constexpr const char* kLightAccum = R"(
Texture2D gNrm : register(t0);
SamplerState gSamp : register(s0);
// encParams.x = kGameLightEncode (0.25). The game's light-buffer pixel shader ends
// with `mul o0, light, cb0[0].x` for exactly this reason: the buffer is 8-bit UNORM,
// so light is stored pre-divided and every material multiplies it back by 4.0. Doing
// the same here means our buffer is interchangeable with the game's, quantisation
// included, and the materials' own x4 decode lands on the right value.
cbuffer L : register(b0) {
    float4 shRed; float4 shGreen; float4 shBlue; float4 shSun; float4 shSunColor;
    float4 encParams;
};
struct VO { float4 pos:SV_Position; float2 uv:TEXCOORD0; };
VO VSFS(uint id:SV_VertexID){
    VO o; float2 t = float2((id << 1) & 2, id & 2);
    o.uv = t; o.pos = float4(t * float2(2,-2) + float2(-1,1), 0, 1); return o;
}
float4 PSLight(VO i):SV_Target{
    float enc = encParams.x;
    float3 n = gNrm.Sample(gSamp, i.uv).rgb * 2.0 - 1.0;
    float len = length(n);
    // no geometry: SH DC term (ambient only), encoded like everything else
    if (len < 0.1) return float4(shRed.w, shGreen.w, shBlue.w, 0.0) * enc;
    n /= len;
    float4 N4 = float4(n, 1.0);
    float3 amb = float3(dot(N4, shRed), dot(N4, shGreen), dot(N4, shBlue)); // directional SH ambient
    float ndl = saturate(dot(N4, shSun));            // shSun.w = 0 => dot(n, shSun.xyz)
    float3 diff = amb + shSunColor.rgb * ndl;
    // .a is the sun's shine, which materials multiply by their own shine colour. encParams.yzw
    // points at the viewer (the model view): a highlight, N.H to one power for all, as the
    // forward variants of the same materials have it. Without it (map scenes): a broad N.L lobe.
    float shine = pow(ndl, 8.0);
    if (dot(encParams.yzw, encParams.yzw) > 0.0)
        shine = ndl > 0.0 ? pow(saturate(dot(n, normalize(normalize(shSun.xyz) + encParams.yzw))), 64.0) : 0.0;
    float spec = shine * shSunColor.w;
    // Encode into the 0..1/enc range the 8-bit buffer carries, exactly as the game's
    // light pass does. Values above 1/enc (4.0) clip -- the game's own buffer peaks at
    // ~1.28 decoded, so there is ample headroom.
    return float4(diff, spec) * enc;
}
)";

} // namespace castlemist::render::shaders
