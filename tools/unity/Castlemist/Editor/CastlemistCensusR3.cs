// castlemist: AMAT census round r3 (batches 21-25; amat_census/read/batch_NN.md, ps read 2026-11-07, integrated 2026-11-08). Routes the
// r3 AMATs to the blocks that port them: GW2CensusR3.cginc (_CxMode / _VdMode 300+), GW2CensusR3Particle.cginc (families 300 / 301),
// GW2CensusR3Distort.cginc (_R3DMode 300+), and options on the existing blocks / families. Per-group status: amat_census/integrate_r3.md.
// None of these AMATs is in an export yet (no materials.json to check): the texture roles bound here are the specs' slot names with
// fallbacks (UNPROVEN until a model using them is exported). ModelColor (a runtime per-instance tint) rests at R3ModelColor (UNPROVEN).
// Hooks into the shared files are one line each (IsDistort, BuildDistort's end, BuildGW2's dispatch / tweaks, FamilyOf, CensusParticle,
// the particle tweaks, the read-AMAT warning, the fademod test).

using System.Collections.Generic;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist
{
    public static partial class CastlemistMaterials
    {
        /// GW2's ModelColor at rest for the r3 ports: 2 x 0.5 = 1 on rgb (the map props' neutral 0x80, PropColors.cs), alpha 1. UNPROVEN on effects.
        static readonly Vector4 R3ModelColor = new Vector4(0.5f, 0.5f, 0.5f, 1f);

        // ---------------------------------------------------------------- Distort (batch 21)

        /// Batch 21's refractions: AMAT -> the profile whose Castlemist/GW2 Distort path draws the read body (CensusR3Distort adds the deltas).
        static readonly Dictionary<long, string> CensusR3DistortProfiles = new Dictionary<long, string>
        {
            // = 74113 (opaque glass + decal): 2127071 identical (decal at uv0), 2314865 (+ opacity cut), 2393830 / 2595983 / 3375820 (+ glow),
            // 296891 (no depth test, mask cutout); = 55669: 560805 (repcolr), 1053008 (view-reflection offset, palette tint)
            { 2127071, "glass-refract" }, { 2314865, "glass-refract" }, { 2393830, "glass-refract" }, { 2595983, "glass-refract" },
            { 3375820, "glass-refract" }, { 296891, "glass-refract" }, { 560805, "glass-refract" }, { 1053008, "glass-refract" },
            // = 63923 (glass-refract-mask): 1633088 (+ rim), 62769 (stepped mask.g alpha)
            { 1633088, "glass-refract-mask" }, { 62769, "glass-refract-mask" },
            // the subsurface glass body (2598341 / 2141364): drawn whole by _R3DMode 305 / 306
            { 2598341, "fx-distort-opaque" }, { 2141364, "fx-distort-opaque" },
            // plain refractions: 1765659 / 1894297 / 2261255 (alpha mask.r, 5/6), 59157 / 82527 (opaque + spec), 3769536 (= 27304 + mask2),
            // 866159 (= 752360, the step on the diffuse's alpha)
            { 1765659, "fx-distort-mask" }, { 1894297, "fx-distort-mask" }, { 2261255, "fx-distort-mask" },
            { 59157, "fx-distort-opaque" }, { 82527, "fx-distort-opaque" }, { 3769536, "fx-distort-step" }, { 866159, "fx-distort-mask" },
        };

        /// IsDistort's hook: true for a batch 21 refraction, whose profile it sets (when the export gave "default") before BuildDistort reads it.
        static bool CensusR3DistortRoute(MaterialsFile.MaterialEntry e)
        {
            if (!CensusR3DistortProfiles.TryGetValue(e.Amat, out string p)) return false;
            if (e.Profile == null || e.Profile == "default") e.Profile = p;
            return true;
        }

        /// BuildDistort's tail: the batch 21 deltas (GW2CensusR3Distort.cginc); _R3DMode 0 for every other material.
        static void CensusR3Distort(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_R3DMode", 0f);
            if (!CensusR3DistortProfiles.ContainsKey(e.Amat)) return;
            MaterialsFile.MapRef X(string role) { MaterialsFile.Extra x = e.ExtraOf(role); return x != null ? x.Map : null; }
            void L(MaterialsFile.MapRef m, string tex, string uv) { Layer(ctx, mat, tag, folder, m, tex, uv); }
            Vector4 Twice(string n) { Vector4 c = CV(e, n, new Vector4(0.5f, 0.5f, 0.5f, 1)); return new Vector4(2 * c.x, 2 * c.y, 2 * c.z, c.w); }
            MaterialsFile.MapRef glow = X("glow") ?? e.Map("emissionMap");
            switch (e.Amat)
            {
                case 2127071: break;   // = 74113 (code-identical; its decal on uv0 comes with the map's uv)
                case 560805:           // = 55669 with repcolr for modxcol
                {
                    Vector4 r = Twice("repcolr");
                    SetColor(mat, "_Tint", new Color(r.x, r.y, r.z, 1));
                    break;
                }
                case 2314865:          // = 74113 + clip(opacity - AlphaRef) over the whole surface
                    if (CX(e, "opacity", 1) <= 1.0 / 255) ctx.Warnings.Add(tag + ": 2314865 opacity " + CX(e, "opacity", 1) + " at rest: GW2 discards the whole surface (drawn anyway)");
                    break;
                case 2393830:          // 300: + 2 glofade glow(uv1) in the decal's lit term
                case 2595983:          // 301: the glow at uv0 + gloptrb t3(uv1).rg
                case 3375820:          // 302: + modxcol -> t3(uv1).rgb x 2
                {
                    int m = e.Amat == 2393830 ? 300 : e.Amat == 2595983 ? 301 : 302;
                    SetF(mat, "_R3DMode", m);
                    L(glow, "_DistortTex2", "_DistortUV2");
                    SetF(mat, "_UseMap2", 0f);
                    if (m != 300) L(X("glowperturb") ?? X("perturb") ?? X("mod"), "_RampTex", null);
                    if (m == 302) { L(X("mod") ?? X("tint"), "_RampTex", null); SetColor(mat, "_Tint", Color.white); }
                    SetVec(mat, "_R3DA", new Vector4(CX(e, "glofade", 1), CX(e, "gloptrb", 0), 0, 0));
                    if (glow == null) ctx.Warnings.Add(tag + ": " + e.Amat + " without its glow map (UNPROVEN role)");
                    break;
                }
                case 296891:           // = 74113, no depth test on the offset, cutout clip(mask(uv1).g masfade - 0.5) (opaque)
                {
                    SetF(mat, "_DepthReject", 0f);
                    MaterialsFile.MapRef mk = X("mask");
                    L(mk, "_MaskTex", "_MaskUV");
                    SetF(mat, "_AlphaSource", mk != null ? 1f : 0f);
                    SetF(mat, "_MaskChannel", 1f);
                    double mf = CX(e, "masfade", 1);
                    SetF(mat, "_Cutoff", (float)(mf > 1e-4 ? 0.5 / mf : 2.0));
                    break;
                }
                case 1053008:          // 304: off = view reflection x distort (no map), tint = pal(t0 @ dyedot) modxcol 2, grab x tint x 2
                    SetF(mat, "_R3DMode", 304f);
                    L(e.Map("baseColor") ?? X("palette"), "_MainTex", null);
                    SetF(mat, "_UseMainTex", 0f);
                    SetVec(mat, "_R3DA", new Vector4((float)e.Const("dyedot", 0, 0), (float)e.Const("dyedot", 1, 0), 0, 0));
                    break;
                case 1633088:          // 303: 63923 + the rim in the decal's lit term
                    SetF(mat, "_R3DMode", 303f);
                    SetVec(mat, "_R3DA", CV(e, "rimcp", new Vector4(0, 0, 0, 1)));
                    SetVec(mat, "_R3DB", new Vector4(CX(e, "rim", 1), 0, 0, 0));
                    break;
                case 62769:            // 63923 with alpha = the step of mask.g (stepmin, stepfad), AlphaRef
                    SetF(mat, "_AlphaSource", 2f);
                    SetF(mat, "_MaskChannel", 1f);
                    SetF(mat, "_StepMin", CX(e, "stepmin", 0.75));
                    SetVec(mat, "_StepCol", new Vector4(1, 1, 1, CX(e, "stepfad", 1)));
                    break;
                case 2598341: case 2141364:
                {
                    // 305 / 306: the subsurface glass (opaque; GW2 also cuts its prepass). t0 normal, t1 decal, t2 subsurface, t3 mask, t4 glow
                    SetF(mat, "_R3DMode", e.Amat == 2598341 ? 305f : 306f);
                    SetF(mat, "_Glass", 0f);
                    SetF(mat, "_UseLit", 0f);
                    SetF(mat, "_GrabTint", 0f);
                    MaterialsFile.MapRef nm = e.Map("normal");
                    L(nm ?? X("normal") ?? X("distort"), "_DistortTex", "_DistortUV");
                    SetF(mat, "_DistortIsNormal", nm != null ? 1f : 0f);
                    L(X("decal") ?? e.Map("baseColor"), "_MainTex", "_MainUV");
                    L(X("subsurface"), "_MaskTex", "_MaskUV");
                    L(X("mask"), "_RampTex", null);
                    SetF(mat, "_UseRamp", 0f);
                    if (e.Amat == 2141364) L(glow, "_DistortTex2", "_DistortUV2");
                    SetF(mat, "_UseMap2", 0f);
                    SetF(mat, "_AlphaSource", 0f);
                    SetF(mat, "_SrcBlend", (float)BlendMode.One);
                    SetF(mat, "_DstBlend", (float)BlendMode.Zero);
                    SetF(mat, "_ZWrite", 1f);
                    SetVec(mat, "_R3DA", new Vector4(CX(e, "pardist", 0), CX(e, "glofade", 1), 0, 0));
                    break;
                }
                case 1765659: case 1894297:
                    // alpha mask(uv1).r (5/6, AlphaRef), off ((2 rg - 1) distort + distort) x the screen fade with the depth test, rgb grab 2 modxcol;
                    // 1894297 (309): alpha x modxcol.w
                    SetF(mat, "_DistortBias", 1f);
                    SetF(mat, "_ViewReflect", 0f);
                    SetF(mat, "_DepthReject", 1f);
                    if (e.Amat == 1894297)
                    {
                        SetF(mat, "_R3DMode", 309f);
                        Vector4 t = Twice("modxcol");
                        SetColor(mat, "_Tint", new Color(t.x, t.y, t.z, t.w));   // a x modxcol.w (_Tint.a)
                    }
                    break;
                case 59157: case 82527: case 2261255:
                    // 307: opaque, off (n.xy distort + distort) x the screen fade, rgb grab (x 2 modxcol; 82527 none) + spec; 308 (2261255): alpha
                    // mask.r, spec x mask.rgb
                    SetF(mat, "_R3DMode", e.Amat == 2261255 ? 308f : 307f);
                    SetF(mat, "_DistortBias", 1f);
                    SetF(mat, "_ViewReflect", 0f);
                    if (e.Amat == 82527) SetColor(mat, "_Tint", Color.white);
                    SetVec(mat, "_R3DA", CV(e, "speccp", new Vector4(0, 0, 0, 32)));
                    break;
                case 3769536:          // 310: = 27304 (step of t1.g), alpha x t2(uv1).g; off (2 rg - 1) distort, no bias
                    SetF(mat, "_R3DMode", 310f);
                    L(ExtraNth(e, "mask", 1) ?? X("mask2") ?? X("maskb"), "_RampTex", null);
                    SetF(mat, "_UseRamp", 0f);
                    SetF(mat, "_DistortBias", 0f);
                    break;
                case 866159:
                {
                    // = 752360 with the step on the diffuse's own alpha (t1.a, no mask map), soft over the literal 17; rgb t1 grab 2 (no test)
                    MaterialsFile.MapRef bc = e.Map("baseColor");
                    SetF(mat, "_ViewReflect", 0f);
                    SetF(mat, "_DistortBias", 0f);
                    SetF(mat, "_DepthReject", 0f);
                    SetF(mat, "_UseVertexColor", 0f);
                    L(bc, "_MainTex", "_MainUV");
                    SetF(mat, "_TintTex", bc != null ? 1f : 0f);
                    SetF(mat, "_UseMainTex", 0f);
                    SetColor(mat, "_Tint", Color.white);
                    L(bc, "_MaskTex", "_MaskUV");
                    SetF(mat, "_MaskChannel", 3f);
                    SetF(mat, "_AlphaSource", bc != null ? 2f : 0f);
                    SetF(mat, "_StepMin", CX(e, "stepmin", 0.75));
                    SetF(mat, "_StepVertexAlpha", 1f);
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", (float)(17.0 * ctx.UnityScale));
                    SetF(mat, "_SrcBlend", (float)BlendMode.SrcAlpha);
                    SetF(mat, "_DstBlend", (float)BlendMode.OneMinusSrcAlpha);
                    SetF(mat, "_ZWrite", 0f);
                    break;
                }
            }
        }

        // ---------------------------------------------------------------- Meshes (GW2.shader)

        /// The r3 census mesh effects: AMAT -> (_CxMode, sub) (GW2CensusR3.cginc).
        static readonly Dictionary<long, Vector2Int> CensusR3FxMode = new Dictionary<long, Vector2Int>
        {
            { 757435, new Vector2Int(300, 0) },                                                            // batch 22
            { 75582, new Vector2Int(301, 1) }, { 89673, new Vector2Int(301, 0) }, { 1955465, new Vector2Int(302, 0) },
            { 2039026, new Vector2Int(303, 0) }, { 157368, new Vector2Int(304, 0) }, { 1999173, new Vector2Int(305, 0) },
            // B22-REVEAL: sub = mode (0-3) + 10 amount from MC.w + 20 grain
            { 42940, new Vector2Int(306, 0) }, { 42953, new Vector2Int(306, 0) }, { 44518, new Vector2Int(306, 0) },
            { 42915, new Vector2Int(306, 1) }, { 44366, new Vector2Int(306, 1) }, { 44752, new Vector2Int(306, 1) }, { 46146, new Vector2Int(306, 11) },
            { 43249, new Vector2Int(306, 2) }, { 43038, new Vector2Int(306, 3) }, { 44695, new Vector2Int(306, 3) }, { 965616, new Vector2Int(306, 23) },
            { 2709084, new Vector2Int(307, 0) }, { 2247724, new Vector2Int(307, 1) }, { 2140704, new Vector2Int(307, 2) },   // batch 23 B23-SCR
            { 1676077, new Vector2Int(308, 0) },                                                           // batch 24 B24-ENVDISSOLVE
            { 1983295, new Vector2Int(309, 0) }, { 1983281, new Vector2Int(309, 1) },                      // batch 25 B25-curlmask
            { 3772449, new Vector2Int(310, 0) },                                                           // batch 21 parallax step edge glow
        };

        /// The r3 volume decals: AMAT -> _VdMode (GW2CensusR3.cginc).
        static readonly Dictionary<long, int> CensusR3VdMode = new Dictionary<long, int>
        {
            { 106446, 300 }, { 157437, 301 },                                                              // batch 22
            { 2306713, 302 }, { 1932984, 303 }, { 2565294, 304 }, { 2659968, 305 }, { 959533, 306 },      // batch 24
        };

        public static bool IsCensusR3(MaterialsFile.MaterialEntry e) { return CensusR3FxMode.ContainsKey(e.Amat) || CensusR3VdMode.ContainsKey(e.Amat); }

        /// Sets the blend the spec reads when the export carries none (with one, the ported-block rule applies it raw afterwards).
        static void R3Blend(Material mat, MaterialsFile.MaterialEntry e, BlendMode src, BlendMode dst)
        {
            if (e.Blend != null) return;
            SetF(mat, "_SrcBlend", (float)src);
            SetF(mat, "_DstBlend", (float)dst);
            SetF(mat, "_SrcBlendAlpha", (float)src);
            SetF(mat, "_DstBlendAlpha", (float)dst);
            bool opaque = src == BlendMode.One && dst == BlendMode.Zero;
            if (!opaque)
            {
                mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
                mat.SetShaderPassEnabled("ShadowCaster", false);
                mat.SetOverrideTag("RenderType", "Transparent");
                SetF(mat, "_ZWrite", 0f);
            }
        }

        /// BuildGW2's dispatch hook: the r3 mesh modes and volume decals.
        static void CensusR3Mesh(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            MaterialsFile.MapRef X(string role) { MaterialsFile.Extra x = e.ExtraOf(role); return x != null ? x.Map : null; }
            void L(MaterialsFile.MapRef m, string tex) { Layer(ctx, mat, tag, folder, m, tex, null); }
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase", "_UseNormalMap", "_UseDetailMod" })
                SetF(mat, f, 0f);
            bool trans = e.Blend != null && e.Blend.SrcRgb != 0;
            if (trans)
            {
                mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
                mat.SetShaderPassEnabled("ShadowCaster", false);
                mat.SetOverrideTag("RenderType", "Transparent");
                SetF(mat, "_ZWrite", 0f);
            }
            SetF(mat, "_UnityScale", ctx.UnityScale);
            SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
            SetVec(mat, "_CxH", R3ModelColor);
            MaterialsFile.MapRef bc = e.Map("baseColor");
            L(bc, "_MainTex");

            if (CensusR3VdMode.TryGetValue(e.Amat, out int vm))
            {
                SetF(mat, "_UseVolDecal", 1f);
                SetF(mat, "_VdMode", vm);
                SetF(mat, "_VdSub", 0f);
                SetF(mat, "_UseCensusFx", 0f);
                mat.SetShaderPassEnabled("ShadowCaster", false);
                SetVec(mat, "_VdVolcove", Vec2Name(e, "volcove", "volcove", new Vector4(1, 0, 0, 0)));
                SetVec(mat, "_VdVolcolo", Vec2Name(e, "volcolo", "volcolo", Vector4.one));
                SetVec(mat, "_VdStepcol", CV(e, "stepcol", new Vector4(1, 0, 0, 0)));
                SetVec(mat, "_VdStepmin", new Vector4(CX(e, "stepmin", 0.75), CX(e, "stepmax", 1), 0, 0));
                MaterialsFile.MapRef dyeMask = X("dyemask") ?? X("dye") ?? X("mask");
                switch (vm)
                {
                    case 300: R3Blend(mat, e, BlendMode.SrcAlpha, BlendMode.One); break;                         // 106446
                    case 301: R3Blend(mat, e, BlendMode.DstColor, BlendMode.Zero); break;                        // 157437
                    case 302: case 303:                                                                          // 2306713 / 1932984
                        L(dyeMask, "_VdTex");
                        R3Blend(mat, e, BlendMode.SrcAlpha, BlendMode.OneMinusSrcAlpha);
                        CensusDyeRows(mat, e, "hsmnt", 4);   // census merge: the sequential dye (CensusR3DyeStub -> CM_DyeG)
                        break;
                    case 304:                                                                                    // 2565294
                        L(dyeMask, "_VdTex");
                        R3Blend(mat, e, BlendMode.DstColor, BlendMode.SrcColor);
                        CensusDyeRows(mat, e, "hsmnt", 4);   // census merge: the sum dye
                        break;
                    case 305:                                                                                    // 2659968
                        L(X("glow") ?? ExtraNth(e, "mask", 0), "_MaskTex");
                        L(X("dyemask") ?? X("dye") ?? ExtraNth(e, "mask", 1), "_VdTex");
                        SetVec(mat, "_SwColor", CV(e, "glowcol", Vector4.one));
                        R3Blend(mat, e, BlendMode.SrcAlpha, BlendMode.One);
                        CensusDyeRows(mat, e, "hsmnt", 4);   // census merge: the sum dye
                        break;
                    case 306:                                                                                    // 959533
                        L(X("mask"), "_MaskTex");
                        L(e.Map("normal") ?? X("normal"), "_BumpMap");
                        L(X("spec") ?? X("specular"), "_VdTex");
                        SetVec(mat, "_VdStepcol", CV(e, "step", new Vector4(0, 1, 0, 1)));
                        SetVec(mat, "_SwColor", CV(e, "speccp", new Vector4(0, 0, 0, 32)));
                        R3Blend(mat, e, BlendMode.SrcAlpha, BlendMode.OneMinusSrcAlpha);
                        break;
                }
                return;
            }

            Vector2Int ms = CensusR3FxMode[e.Amat];
            int m = ms.x, sub = ms.y;
            SetF(mat, "_UseCensusFx", 1f);
            SetF(mat, "_CxMode", m);
            SetF(mat, "_UseVolDecal", 0f);
            switch (m)
            {
                case 300:   // 757435: second signed offset map
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("perturbb") ?? ExtraNth(e, "perturb", 1), "_FlowTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "pardist", 0), CX(e, "perturb", 0), CX(e, "ptrbb", 0), CX(e, "opacity", 1)));
                    R3Blend(mat, e, BlendMode.SrcAlpha, BlendMode.One);
                    break;
                case 301:   // 75582 / 89673
                    SetVec(mat, "_CxA", new Vector4(sub, 0, 0, 0));
                    R3Blend(mat, e, BlendMode.One, BlendMode.OneMinusSrcColor);
                    break;
                case 302: case 303: case 304:   // 1955465 / 2039026 (desat 0: MC.x's rest value UNPROVEN) / 157368
                    if (m == 304) L(X("decal") ?? X("layer") ?? (e.Extras.Count > 0 ? e.Extras[0].Map : null), "_VdTex");
                    SetVec(mat, "_CxA", Vector4.zero);
                    R3Blend(mat, e, BlendMode.SrcAlpha, BlendMode.OneMinusSrcAlpha);
                    break;
                case 305:   // 1999173: control.x 1 (UNPROVEN)
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    SetVec(mat, "_CxA", new Vector4(1, 0, 0, 0));
                    R3Blend(mat, e, BlendMode.One, BlendMode.One);
                    break;
                case 306:   // B22-REVEAL
                {
                    int mode = sub % 10;
                    L(X("mask"), "_MaskTex");
                    L(X("noise"), "_VdTex");
                    SetVec(mat, "_CxA", new Vector4(mode, CX(e, "consta", 0), sub >= 20 ? 1 : 0, sub >= 10 && sub < 20 ? 1 : 0));
                    if (mode == 0) R3Blend(mat, e, BlendMode.One, BlendMode.OneMinusSrcColor);
                    else if (mode == 1) R3Blend(mat, e, BlendMode.SrcAlpha, BlendMode.OneMinusSrcAlpha);
                    else if (mode == 2) R3Blend(mat, e, BlendMode.DstColor, BlendMode.Zero);
                    else R3Blend(mat, e, BlendMode.DstColor, BlendMode.SrcColor);
                    if (sub < 10 && CX(e, "consta", 0) <= 0) ctx.Warnings.Add(tag + ": reveal amount (consta) 0 at rest: hidden until its clip raises it");
                    if (e.Amat == 44695 || e.Amat == 44752) ctx.Warnings.Add(tag + ": GW2's bicubic taps (texdimd / texdimm) are bilinear here");
                    break;
                }
                case 307:   // B23-SCR: control.x 1 (UNPROVEN)
                    SetVec(mat, "_CxA", new Vector4(1, sub, 0, 0));
                    if (sub == 0) R3Blend(mat, e, BlendMode.One, BlendMode.OneMinusSrcAlpha);
                    else R3Blend(mat, e, BlendMode.SrcAlpha, BlendMode.OneMinusSrcAlpha);
                    break;
                case 308:   // 1676077
                    L(e.Map("normal") ?? X("normal"), "_BumpMap");
                    L(e.Cubemaps.Count > 0 ? e.Cubemaps[0].Map : null, "_EnvCube");
                    L(X("addnormal") ?? X("normalb"), "_FlowTex");
                    L(X("mask"), "_MaskTex");
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "anscale", 0), CX(e, "anspeed", 0), CX(e, "addnorm", 0), CX(e, "pscale", 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "pspeed", 0), CX(e, "perturb", 0), CX(e, "maskani", 0), CX(e, "bref", 0)));
                    SetVec(mat, "_CxC", CV(e, "envcr", Vector4.one));
                    SetVec(mat, "_CxD", CV(e, "glowcol", Vector4.zero));
                    R3Blend(mat, e, BlendMode.One, BlendMode.OneMinusSrcAlpha);
                    if (e.Cubemaps.Count == 0) ctx.Warnings.Add(tag + ": 1676077 without its cube: the reflection reads grey");
                    break;
                case 310:   // 3772449: parallax (offset t1) + step + edge glow, mask t2 perturbed by t3, ramp t4
                    L(X("offset") ?? X("parallax") ?? X("uvoffset"), "_FlowTex");
                    L(X("mask"), "_MaskTex");
                    L(X("mskptrb") ?? X("maskperturb") ?? X("perturb"), "_PerturbTex");
                    L(X("ramp"), "_RampTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "paraper", 0), CX(e, "pardist", 0), CX(e, "mskptrb", 0), CX(e, "stepmin", 0.75)));
                    SetVec(mat, "_CxB", CV(e, "stepcol", Vector4.one));
                    SetVec(mat, "_CxC", CV(e, "edgeglo", Vector4.one));
                    SetVec(mat, "_CxD", new Vector4(CX(e, "edgemin", 0), CX(e, "edgemax", 1), 0, 0));
                    R3Blend(mat, e, BlendMode.SrcAlpha, BlendMode.OneMinusSrcAlpha);
                    break;
                case 309:   // B25-curlmask modes 0 / 1
                {
                    L(X("palette"), "_MainTex");
                    L(X("maskperturb") ?? X("perturb"), "_PerturbTex");
                    L(X("base") ?? bc, "_VdTex");
                    L(X("flow"), "_FlowTex");
                    L(X("mask"), "_MaskTex");
                    L(X("fade"), "_RampTex");
                    L(X("maskcolor") ?? X("maskcolour"), "_SwB");
                    L(X("curl"), "_DissolveTex");
                    Vector4 cs = CV(e, "curlspd", Vector4.zero), ps = CV(e, "mskpspd", Vector4.zero);
                    SetVec(mat, "_CxA", new Vector4(CX(e, "curlscl", 1), cs.x, cs.y, CX(e, "curlstr", 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "maskscl", 1), CX(e, "fadepow", 1), CX(e, "flowspd", 0), CX(e, "baseopc", 1)));
                    SetVec(mat, "_CxC", new Vector4(CX(e, "rimpowr", 1), CX(e, "rimstr", 0), CX(e, "mskprtb", 0), CX(e, "mskpowr", 1)));
                    SetVec(mat, "_CxD", new Vector4(CX(e, "mskpscl", 1), ps.x, ps.y, CX(e, "mskscal", 1)));
                    SetVec(mat, "_CxE", new Vector4((float)e.Const("dyedot", 0, 0), (float)e.Const("dyedot", 1, 0), (float)e.Const("dyedotb", 0, 0), (float)e.Const("dyedotb", 1, 0)));
                    SetVec(mat, "_CxF", new Vector4(CX(e, "fstdyem", 1), CX(e, "scddyem", 1), CX(e, "dfade", 17), sub));
                    if (sub == 0) R3Blend(mat, e, BlendMode.SrcAlpha, BlendMode.OneMinusSrcAlpha);
                    ctx.Warnings.Add(tag + ": curl mask: the dye palette (t0 at dyedot / dyedotb) is a runtime composite: white when unbound (UNPROVEN)");
                    break;
                }
            }
        }

        /// After CensusMeshTweaks: options on the existing lit / unlit paths.
        static void CensusR3MeshTweaks(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            switch (e.Amat)
            {
                case 157369:   // batch 22: out (t0.rgb, MC.w), opaque, no fog: the generic unlit path
                    SetF(mat, "_Unlit", 1f);
                    break;
            }
        }

        /// The fademod mod (57859's block) also without modxcol: batch 23's 72346 / 84110 / 233517 / 88452 (_Color stays white).
        static readonly HashSet<long> CensusR3FadeModNoModx = new HashSet<long> { 72346, 84110, 233517, 88452 };

        // ---------------------------------------------------------------- Particles

        /// The r3 particle routes: families 300 / 301 (GW2CensusR3Particle.cginc) and read families with census options (CensusR3ParticleTweaks).
        static readonly Dictionary<long, ParticleFamily> CensusR3Family = new Dictionary<long, ParticleFamily>
        {
            { 1821528, (ParticleFamily)300 }, { 2117040, (ParticleFamily)300 },                                   // batch 21 prism variants
            { 2037893, (ParticleFamily)300 }, { 2037981, (ParticleFamily)300 }, { 2140047, (ParticleFamily)300 },   // batch 22 prism variants
            { 2591888, ParticleFamily.PrismCrystal },                                                              // batch 22: = 1377175 + fogamt
            { 835865, ParticleFamily.LitStep },                                                                    // batch 22: = 43955 x MC.rgb
            { 2599380, (ParticleFamily)301 }, { 909345, (ParticleFamily)301 }, { 2599957, (ParticleFamily)301 },   // batch 23 simple sprites
            { 2124604, ParticleFamily.Step }, { 1029867, ParticleFamily.LitStep },                                 // batch 23: = 1676190, = 46939
            { 2343638, ParticleFamily.LitStep },                                                                   // batch 24: = 43955 + a dye
            { 1932990, ParticleFamily.Soft },                                                                      // batch 24 a4ae: = 1861600 + 680919's perturb
        };

        static bool CensusR3FamilyOf(MaterialsFile.MaterialEntry e, out ParticleFamily f) { return CensusR3Family.TryGetValue(e.Amat, out f); }

        /// CensusParticle's hook for families 300+.
        static void CensusR3Particle(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, ParticleFamily fam)
        {
            MaterialsFile.MapRef X(string role) { MaterialsFile.Extra x = e.ExtraOf(role); return x != null ? x.Map : null; }
            void L(MaterialsFile.MapRef m, string tex) { Layer(ctx, mat, tag, folder, m, tex, null); }
            MaterialsFile.MapRef bc = e.Map("baseColor");
            SetF(mat, "_FrameBlend", 0f);
            if ((int)fam == 300)
            {
                // the prism crystal (1377175's ps) variants: opaque, cut 0.5
                int sub = e.Amat == 1821528 ? 300 : e.Amat == 2117040 ? 301 : e.Amat == 2140047 ? 303 : 302;
                SetF(mat, "_PtcSub", sub);
                L(sub == 301 ? (X("diffuse") ?? bc) : bc, "_MainTex");
                L(e.Map("normal"), "_LayerTex");
                L(X("parallax"), "_MaskTex");
                L(X("prism"), "_AddTex");
                L(X("glow") ?? e.Map("emissionMap"), "_FlowTex");
                L(X("ramp"), "_RampTex");
                L(sub == 301 ? (X("palette") ?? X("dye")) : null, "_PerturbTex");
                float K(string n, double fb) => CX(e, n, fb);
                SetVec(mat, "_PtcPert", new Vector4(K("prsmspd", 0), K("prsmfad", 0), K("parptrb", 0), K("pardist", 0)));
                SetVec(mat, "_PtcColor", CV(e, "parcol", new Vector4(0, 0, 0, 1)));
                SetVec(mat, "_PtcLitK", CV(e, "speccp", new Vector4(0, 0, 0, 1)));
                SetVec(mat, "_CxA", CV(e, "priscol", new Vector4(0.5f, 0.5f, 0.5f, 1)));
                Vector4 gc = CV(e, "glowcol", Vector4.one); gc.w = K("rmpofst", 0);
                SetVec(mat, "_CxB", gc);
                SetVec(mat, "_CxC", new Vector4(K("glowmul", 1), K("dyesat", 0), K("parmult", 1), 0));
                SetVec(mat, "_CxD", new Vector4((float)e.Const("dyedot", 0, 0), (float)e.Const("dyedot", 1, 0), 0, 0));
                Vector4 dv = CV(e, "dpthval", new Vector4(0, 1, 1e4f, 1e5f));
                SetVec(mat, "_CxE", 100 * dv);
                Vector4 dc = CV(e, "dpthcol", Vector4.zero); dc.w = (float)e.Const("scnefog", 0, 0);
                SetVec(mat, "_CxF", dc);
                SetF(mat, "_Cutoff", 0.5f);
                SetF(mat, "_AdditiveFog", 0f);
                SetF(mat, "_ZWrite", 1f);
                if (e.Amat == 2117040) ctx.Warnings.Add(tag + ": 2117040's transparent aura pass (ps 89, batch 25 B25-aura) is not drawn; the palette (t0 @ dyedot) is white when unbound (UNPROVEN)");
                if (e.Amat == 2037981) ctx.Warnings.Add(tag + ": 2037981 fogload not ported");
                return;
            }
            // 301: simple sprites; MC in _PtcColor
            SetF(mat, "_PtcSub", e.Amat == 2599380 ? 300f : e.Amat == 909345 ? 301f : 302f);
            L(bc, "_MainTex");
            SetVec(mat, "_PtcColor", R3ModelColor);
            SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
        }

        /// After CensusParticleTweaks: the r3 options on the read families, and the soft-fade constants the shared lookup does not know.
        static void CensusR3ParticleTweaks(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, ParticleFamily fam)
        {
            void Soft(string n, double fb)
            {
                double d = e.Const(n, 0, fb);
                SetF(mat, "_SoftFade", d > 0 ? 1f : 0f);
                SetF(mat, "_DepDist", (float)(System.Math.Max(d, 0) * ctx.UnityScale));
            }
            switch (e.Amat)
            {
                case 2591888:   // batch 22: = 1377175
                    if (System.Math.Abs(e.Const("fogamt", 0, 1) - 1) > 1e-3) ctx.Warnings.Add(tag + ": 2591888 fogamt != 1: GW2's scaled fog not ported");
                    break;
                case 835865:    // batch 22: = 43955 (LitStep mode 3) x MC.rgb (neutral)
                case 2343638:   // batch 24: = 43955 with the base tap dyed by t1: shared:dye-forms (owner r4)
                    SetF(mat, "_PtcLitMode", 3f);
                    SetF(mat, "_AlphaPremultiply", 0f);
                    SetF(mat, "_PtcFadeVcR", 0f);
                    // census phase 3: 2343638's base tap dyed (_PtcDye 2, CensusPtcDyeTab); the mask is t1 (the first extra when unnamed: UNPROVEN)
                    if (e.Amat == 2343638 && DyeMaskMap(e) == null && e.Extras.Count > 0) Layer(ctx, mat, tag, folder, e.Extras[0].Map, "_SwB", null);
                    break;
                case 1932990:
                    // census phase 3 (batch 24 a4ae, ps read 2026-11-07): 1861600 (family 1 soft, _PtcDye 1) with 680919's two-tap counter-scrolled
                    // perturb (batch 24's "_PtcSoftPert 2" is the existing _PtcSoftPert 1), _PtcDyeLum 6, dye mask t2, D = depdist
                    SetF(mat, "_PtcSoftPert", 1f);
                    SetVec(mat, "_PtcPert", new Vector4(CX(e, "perturb", 0), CX(e, "pscale", 1), CX(e, "anim", 0), 0));
                    Layer(ctx, mat, tag, folder, e.Map("normal") ?? e.ExtraOf("perturb")?.Map, "_PerturbTex", null);
                    SetF(mat, "_FrameBlend", 0f);
                    Soft("depdist", 17);
                    if (DyeMaskMap(e) == null) ctx.Warnings.Add(tag + ": 1932990's dye mask (t2) is not named in the export: drawn undyed (UNPROVEN role)");
                    break;
                case 1029867:   // batch 23: = 46939 (LitStep mode 3, premultiplied) + a distance fade-in (distfad, not ported)
                    SetF(mat, "_PtcLitMode", 3f);
                    SetF(mat, "_AlphaPremultiply", 1f);
                    SetF(mat, "_PtcFadeVcR", 0f);
                    SetF(mat, "_FrameBlend", 0f);
                    SetVec(mat, "_PtcLitK", new Vector4(8, 1, 0, 0));
                    ctx.Warnings.Add(tag + ": 1029867's distance fade-in (distfad) not ported");
                    break;
                case 2124604:   // batch 23: = 1676190 (step x vc on all four), D = dfadevl; lum on 2 T MC (= lum T at the neutral MC)
                    SetF(mat, "_PtcFadeVcR", 0f);
                    SetF(mat, "_AlphaScale", 1f);
                    SetF(mat, "_PtcVcColour", 2f);
                    Soft("dfadevl", 17);
                    break;
                case 2599380: case 2599957: Soft("dfadevl", 17); break;   // batch 23
                case 909345: Soft("depdist", 17); break;                    // batch 23
            }
        }
    }
}
