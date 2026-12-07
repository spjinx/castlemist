// castlemist: AMAT census round r5 (batches 32-37; amat_census/read/batch_32..37.md, ps read 2026-11-07), integrated 2026-11-08.
// Included by GW2Core.cginc before CM_CutoutValue (declarations + the helpers its hooks call). The census mesh modes 500-599 are
// in GW2CensusR5Mesh.cginc, the particle families 500-599 in GW2CensusR5Particle.cginc. C# routing: CastlemistCensusR5.cs.
//
// Cutout options (the batch-32 "CUT" shared option; 25 prop groups of batches 32 / 36 / 37):
//   _CutoutChannel 500 = r x a (2f39 2270371), 501 = g x a (d509 242073): the product of two channels of the cutout map
//   _R5Cut = (cutptrb, signed, perturb uv set, 0): the cutout tap at uv + perturb(_PerturbTex) x cutptrb (7c27, d17a, 998a, 286e,
//            3c27, 2f39, 5305). signed 1: rg x 2 - 1, 0: raw rg (3c27 / 2f39's "unsigned P"). The offset is added in Unity UV space as
//            CM_Perturb adds its own (no v flip; UNPROVEN sign, as there)
//   The groups' extra sat(2 D.a) factor is not folded into the cutout: the holes profile's own clip stands in (UNPROVEN equivalence)
//
// Shared body owned by r5: the hi-res GGX prop body (B35-HR = B52-PBR, 187794's lighting; e17a 2577377, cf19 2602180).
//   _R5HiRes 1: the smoothness is GW2's roughness curve of the shine (the packed map's G, = sat(2 D.a - 1)):
//   r = smooth01(max(((1 - g)^0.35 - 0.35) x 1.0526, 0)), smoothness = 1 - r (CensusR5HiResSmoothness); metallic 0 (GW2's F0 0.04 is
//   Unity's dielectric). Unity's GGX stands in for GW2's (spec: "do not hand-port the GGX"); the env x envcp is the C# reflection tint.
//   UNPROVEN: that r is a perceptual roughness (GW2's D uses r^2) and that the packed G carries the raw shine.

#ifndef CASTLEMIST_GW2_CENSUS_R5_INCLUDED
#define CASTLEMIST_GW2_CENSUS_R5_INCLUDED

float4 _R5Cut;
half _R5HiRes;
float4 _R5A, _R5B, _R5C, _R5D;   // per mode / family constants (GW2CensusR5Mesh.cginc / GW2CensusR5Particle.cginc name each)

// The cutout tap's perturb offset (_R5Cut); 0 when off.
float2 CensusR5CutUV(float4 uv01, float4 uv23)
{
    if (_R5Cut.x == 0) return 0;
    half2 p = CM_TEX(_PerturbTex, CM_PickUV(uv01, uv23, _R5Cut.z)).rg;
    if (_R5Cut.y > 0.5) p = p * 2.0 - 1.0;
    return p * _R5Cut.x;
}

// _CutoutChannel 500 / 501: the product r x a / g x a; any other channel keeps the single-channel value v.
half CensusR5CutChannel(half4 t, half v, float ch)
{
    if (ch < 499.5) return v;
    return ch < 500.5 ? t.r * t.a : t.g * t.a;
}

// B35-HR (owner r5): GW2's hi-res body's roughness curve of the shine g, as a Unity smoothness.
// Census phase 3: _R5HiRes 2 = B52-PBR (batch 52 3429 2577380 / 31e9 2602184, ps read 2026-11-07): R = smooth01(((1 - g)^0.4 + 0.8) / 2.6)
// (GW2's alpha = R^2, read as the perceptual roughness as B35-HR's: UNPROVEN), the spec x smooth01(min(4.465522 g, 1)) (CensusR5HiResSpec).
// Unity's GGX stands in for GW2's literal G (multiplied, not divided) and its raw-cube env: the curve is the only part ported.
half CensusR5HiResSmoothness(half g)
{
    half r = CM_Smooth01(max((pow(saturate(1.0 - g), 0.35) - 0.35) * 1.0526, 0));
    half rb = CM_Smooth01(saturate((pow(saturate(1.0 - g), 0.4) + 0.8) / 2.6));
    return 1.0 - saturate(_R5HiRes > 1.5 ? rb : r);
}
half CensusR5HiResSpec(half g) { return _R5HiRes > 1.5 ? CM_Smooth01(min(4.465522 * g, 1.0)) : 1.0; }

#endif
