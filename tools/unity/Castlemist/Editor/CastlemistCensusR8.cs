// castlemist: AMAT census round r8 (batches 50-55; amat_census/read/batch_5N.md, ps read 2026-11-07; ledger amat_census/integrate_r8.md).
// Routes the r8 AMATs to the census mesh modes _CxMode 800-899 (GW2CensusR8.cginc), the particle families 800-899
// (GW2CensusR8Particle.cginc), and options on existing families / blocks. Texture roles: these AMATs are in no export yet, so
// each map is looked up by the role names GW2's uniforms suggest and else by its texture slot (slot 0 the baseColor, slot n the
// n-th extra: UNPROVEN, the exporter writes extras in slot order but may skip unused or placeholder slots). Whatever the specs
// could not prove is marked UNPROVEN; the dye forms are deferred to their owner (shared:dye forms (owner r4)).

using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist
{
    public static partial class CastlemistMaterials
    {
        /// The r8 census mesh effects: AMAT -> (_CxMode, _R8Sub).
        static readonly Dictionary<long, Vector2Int> CensusR8FxMode = new Dictionary<long, Vector2Int>
        {
            // batch 50
            { 1893468, new Vector2Int(800, 0) }, { 2270033, new Vector2Int(801, 0) }, { 1765236, new Vector2Int(801, 1) },
            { 1998250, new Vector2Int(802, 0) }, { 1998237, new Vector2Int(802, 1) }, { 1891718, new Vector2Int(802, 2) },
            { 888308, new Vector2Int(803, 0) }, { 1820427, new Vector2Int(804, 0) }, { 3005983, new Vector2Int(805, 0) },
            { 2292522, new Vector2Int(806, 0) }, { 3707750, new Vector2Int(807, 0) }, { 218313, new Vector2Int(827, 0) },
            // batch 51
            { 2563815, new Vector2Int(808, 0) }, { 2602174, new Vector2Int(808, 1) }, { 2139942, new Vector2Int(809, 0) },
            { 1894451, new Vector2Int(810, 0) }, { 2591885, new Vector2Int(811, 0) }, { 3373905, new Vector2Int(811, 0) }, { 2591887, new Vector2Int(811, 1) },
            { 3769094, new Vector2Int(812, 0) }, { 757102, new Vector2Int(812, 1) }, { 3707440, new Vector2Int(813, 0) },
            // batch 52
            { 3705369, new Vector2Int(828, 0) }, { 3705368, new Vector2Int(828, 1) },
            { 1110394, new Vector2Int(814, 0) }, { 1194745, new Vector2Int(814, 0) }, { 1195550, new Vector2Int(814, 1) }, { 1944653, new Vector2Int(815, 0) },
            // batch 53
            { 1710581, new Vector2Int(816, 0) }, { 1302463, new Vector2Int(817, 0) }, { 1451381, new Vector2Int(817, 1) }, { 1634402, new Vector2Int(817, 2) },
            { 218322, new Vector2Int(827, 1) }, { 591744, new Vector2Int(827, 2) },
            // batch 54
            { 1465262, new Vector2Int(818, 0) }, { 1730276, new Vector2Int(819, 0) }, { 499158, new Vector2Int(820, 0) },
            { 3676069, new Vector2Int(821, 0) }, { 3676068, new Vector2Int(821, 1) }, { 3699261, new Vector2Int(813, 1) },
            { 633419, new Vector2Int(826, 0) }, { 633418, new Vector2Int(826, 1) },
            // batch 55
            { 1601612, new Vector2Int(822, 0) }, { 2139024, new Vector2Int(823, 0) }, { 1676968, new Vector2Int(824, 0) }, { 3705383, new Vector2Int(825, 0) },
        };

        public static bool IsCensusR8Fx(MaterialsFile.MaterialEntry e) { return CensusR8FxMode.ContainsKey(e.Amat); }

        /// A map by role (the first of @p roles that the material has, as a map or an extra), else by texture slot (UNPROVEN fallback).
        static MaterialsFile.MapRef R8Tex(MaterialsFile.MaterialEntry e, int slot, params string[] roles)
        {
            foreach (string r in roles)
            {
                MaterialsFile.MapRef m = e.Map(r);
                if (m != null) return m;
                MaterialsFile.Extra x = e.ExtraOf(r);
                if (x != null) return x.Map;
            }
            if (slot == 0) return e.Map("baseColor");
            return slot - 1 < e.Extras.Count ? e.Extras[slot - 1].Map : null;
        }

        static Vector4 R8Mul(Vector4 v, float k) { return new Vector4(v.x * k, v.y * k, v.z * k, v.w * k); }

        static void CensusR8Fx(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            Vector2Int ms = CensusR8FxMode[e.Amat];
            int m = ms.x, sub = ms.y;
            SetF(mat, "_UseCensusFx", 1f);
            SetF(mat, "_CxMode", m);
            SetF(mat, "_R8Sub", sub);
            SetF(mat, "_Unlit", 1f);
            // the r8 modes draw alone: every block the frag checks before the census block off
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase",
                                         "_UseNormalMap", "_UseDetailMod", "_UseEnvCube", "_UseBumpShade", "_UseHolo", "_UseTwirl", "_UseLitSheen", "_UseProjFlow",
                                         "_UseShieldDome", "_UseBlendScroll", "_UseStepMask", "_UseScreenFire", "_UseFlowStep", "_UseRipple", "_UseModxCut",
                                         "_UseRimGlow", "_UseScrollLayer", "_UseSwirlMesh", "_UseFresnel", "_UseTunnel", "_UseVolDecal", "_UseIsect", "_UseFlowEdge", "_CxLoadIn" })
                SetF(mat, f, 0f);
            bool opaque = e.Blend == null || e.Blend.SrcRgb == 0;
            if (!opaque)
            {
                mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
                mat.SetShaderPassEnabled("ShadowCaster", false);
                mat.SetOverrideTag("RenderType", "Transparent");
                SetF(mat, "_ZWrite", 0f);
            }
            SetF(mat, "_UnityScale", ctx.UnityScale);
            SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
            void L(int slot, string tex, params string[] roles) { Layer(ctx, mat, tag, folder, R8Tex(e, slot, roles), tex, null); }
            Vector4 Half = new Vector4(0.5f, 0.5f, 0.5f, 1);
            L(0, "_MainTex", "baseColor", "diffuse");
            bool unproven = false;
            switch (m)
            {
                case 800:   // 1893468 (batch 50): t1 edge mask, t2 perturb
                    L(1, "_MaskTex", "mask", "edgemask", "edge"); L(2, "_PerturbTex", "perturb", "distortion");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "depa", 0) * CX(e, "ismaya", 0), CX(e, "perturb", 0), CX(e, "mpertur", 0), CX(e, "opacity", 1)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "ptrbu", 0), CX(e, "ptrbv", 0), CX(e, "edgemin", 0), CX(e, "edgemax", 0)));
                    SetVec(mat, "_CxC", CV(e, "modxcol", Half));
                    unproven = true;
                    break;
                case 801:   // 2270033 / 1765236 (batch 50): six layers t0 / t7 / t3 / t4 / t5 / t6, shape t1, flow t8, noise t9 (slots, UNPROVEN roles)
                {
                    L(1, "_MaskTex", "mask", "shape"); L(3, "_SwB"); L(4, "_RampTex"); L(5, "_FrRamp"); L(6, "_FrMask"); L(7, "_VdTex");
                    L(8, "_FlowTex", "flow"); L(9, "_PerturbTex", "noise");
                    string[] uvs = { "uva", "uvb", "uvc", "uvd", "uve", "uvf" }, props = { "_CxA", "_CxB", "_CxC", "_CxD", "_CxE", "_CxF" };
                    for (int k = 0; k < 6; k++) SetVec(mat, props[k], CV(e, uvs[k], new Vector4(1, 1, 0, 0)));
                    bool lit = sub == 1;   // 1765236: the flow constants hard-wired
                    SetVec(mat, "_CxG", lit ? new Vector4(1, 1, 0.5f, -0.3f) : CV(e, "rgflwsc", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxH", lit ? new Vector4(0.2f, 0.15f, 0.1f, CX(e, "open", 1))
                                            : new Vector4((float)e.Const("rgflwsp", 0, 0), (float)e.Const("rgflwsp", 1, 0), CX(e, "flowstr", 0), CX(e, "open", 1)));
                    float im = CX(e, "ismaya", 0);
                    SetVec(mat, "_R8A", new Vector4((float)e.Const("tint", 3, 1), CX(e, "scrollr", 0), (float)e.Const(CN(e, "depa"), 0, 0) * im, (float)e.Const(CN(e, "depa"), 1, 0) * im));
                    SetVec(mat, "_R8B", R8Mul(CV(e, "scrb", Vector4.zero), im));
                    unproven = true;
                    break;
                }
                case 802:   // RG-NOISE (batch 50): t1 ramp, t2 mask, t3 noise, t4 perturb
                    L(1, "_RampTex", "ramp", "fresnel"); L(2, "_MaskTex", "mask"); L(3, "_VdTex", "noise"); L(4, "_PerturbTex", "perturb", "distortion");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "prtscal", 1), CX(e, "ptrbu", 0), CX(e, "ptrbv", 0), CX(e, "perturb", 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "noizscl", 1), CX(e, "nozscrv", 0), CX(e, "nizaddv", 0), CX(e, "nintens", 1)));
                    SetVec(mat, "_CxC", new Vector4(CX(e, "difzscl", 1), CX(e, "dfsscrv", 0), CX(e, "dfsaddv", 0), CX(e, "maskscl", 1)));
                    SetVec(mat, "_CxD", new Vector4(CX(e, "mskscrv", 0), CX(e, "mskaddv", 0), CX(e, "frsnmin", 0), CX(e, "frsnmax", 1)));
                    SetVec(mat, "_CxE", CV(e, "modxcol", Half));
                    SetVec(mat, "_CxF", new Vector4(CX(e, "tpscale", 0.01), CX(e, "opacity", 1), 0, 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depdist", 17), 0, 0, 0));
                    break;
                case 803:   // 888308 (batch 50): t1 mask (.g, uv2), t2 B (uv0), t3 ramp
                    L(1, "_MaskTex", "mask"); L(2, "_VdTex", "diffuseb", "glow"); L(3, "_RampTex", "ramp", "fresnel");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "opacity", 1), CX(e, "depdist", 17), 0, 0));
                    unproven = true;
                    break;
                case 804:   // 1820427 (batch 50): t1 distortion, t2 the masked map
                    L(1, "_VdTex", "distortion", "perturb"); L(2, "_MaskTex", "mask");
                    SetVec(mat, "_CxA", CV(e, "uva", new Vector4(1, 1, 0, 0))); SetVec(mat, "_CxB", CV(e, "uvb", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxC", CV(e, "uvc", new Vector4(1, 1, 0, 0))); SetVec(mat, "_CxD", CV(e, "uvd", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxE", new Vector4((float)e.Const("falloff", 0, 0), (float)e.Const("falloff", 1, 1), CX(e, "distamt", 0), CX(e, "dstamts", 0)));
                    SetVec(mat, "_CxF", CV(e, "tint", Vector4.one));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depdist", 17), 0, 0, 0));
                    SetVec(mat, "_R8A", new Vector4(1, 0, 0, 0));   // "driver": a clip-driven clock (UNPROVEN): time
                    break;
                case 805:   // 3005983 (batch 50): t1 perturb
                    L(1, "_PerturbTex", "perturb", "distortion", "normal");
                    SetVec(mat, "_CxA", CV(e, "uvcut", new Vector4(0, 1, 0, 1)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "norscal", 1), CX(e, "disscrx", 0), CX(e, "disscry", 0), CX(e, "distpow", 0)));
                    SetVec(mat, "_CxC", CV(e, "difcol", Half)); SetVec(mat, "_CxD", CV(e, "difncol", Half));
                    SetVec(mat, "_CxE", new Vector4(CX(e, "dispow", 1), CX(e, "fadenea", 0), CX(e, "fadeclo", 0), CX(e, "deptfad", 17)));
                    SetVec(mat, "_R8A", new Vector4(1, 0, 0, 0));   // TimeOfDay: day (no Unity global)
                    break;
                case 806:   // 2292522 (batch 50): t1 warp, t2 flow, t3 detail, t4 tint noise, t5 flow b (slots, UNPROVEN roles)
                    L(1, "_PerturbTex", "warp", "perturb"); L(2, "_FlowTex", "flow"); L(3, "_MaskTex", "detail"); L(4, "_SwB", "noise"); L(5, "_VdTex", "flowb");
                    SetVec(mat, "_CxA", CV(e, "tinta", Vector4.one)); SetVec(mat, "_CxB", CV(e, "tintb", Vector4.one));
                    SetVec(mat, "_CxC", CV(e, "flowspd", Vector4.zero));
                    SetVec(mat, "_CxD", new Vector4((float)e.Const("flowspb", 0, 0), (float)e.Const("flowspb", 1, 0), CX(e, "open", 1), CX(e, "depthfa", 17)));
                    unproven = true;
                    break;
                case 807:   // 3707750 (batch 50): mode 27's slots
                    L(1, "_BumpMap", "normalmap", "normal"); L(2, "_MaskTex", "mask");
                    SetVec(mat, "_CxA", CV(e, "uva", new Vector4(1, 1, 0, 0))); SetVec(mat, "_CxB", CV(e, "uvb", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxC", CV(e, "uvc", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depth", 17), 0, 0, 0));
                    SetVec(mat, "_R8A", new Vector4(0.5f, 0.5f, 0.8f, 0)); SetVec(mat, "_R8B", new Vector4(0.02f, 0.02f, 0.25f, 0));
                    break;
                case 808:   // 2563815 / 2602174 (batch 51)
                    L(1, "_VdTex", "diffuseb"); L(2, "_SwB", "diffusec"); L(3, "_RampTex", "ramp", "fresnel");
                    SetVec(mat, "_CxA", CV(e, "difacol", Half)); SetVec(mat, "_CxB", CV(e, "difbcol", Half)); SetVec(mat, "_CxC", CV(e, "difccol", Half));
                    SetVec(mat, "_CxD", new Vector4(sub == 1 ? CX(e, "ripanim", 1) : 1, 0, 0, 0));
                    break;
                case 809:   // 2139942 (batch 51)
                    L(1, "_VdTex", "glow", "emissionMap"); L(2, "_PerturbTex", "perturb", "distortion"); L(3, "_MaskTex", "mask");
                    SetVec(mat, "_CxA", CV(e, "glowcm", Vector4.one)); SetVec(mat, "_CxB", new Vector4(CX(e, "difptrb", 0), 0, 0, 0));
                    break;
                case 810:   // 1894451 (batch 51)
                    L(1, "_PerturbTex", "perturb", "distortion"); L(2, "_MaskTex", "mask"); L(3, "_RampTex", "ramp", "fresnel");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "difptrb", 0), CX(e, "traptrb", 0), CX(e, "opacity", 1), 0));
                    SetVec(mat, "_CxB", CV(e, "modxcol", Half));
                    break;
                case 811:   // 2591885 / 3373905 / 2591887 (batch 51)
                {
                    L(1, "_PerturbTex", "perturb", "distortion"); L(2, "_RampTex", "ramp", "fresnel");
                    SetVec(mat, "_CxA", CV(e, "tint", Half));
                    Vector4 ed = CV(e, "edge", Vector4.zero); ed.w = sub == 1 ? -1 : 1;
                    SetVec(mat, "_CxB", ed);
                    SetVec(mat, "_CxC", new Vector4(CX(e, "perturb", 0), CX(e, "fogamt", 1), 0, 0));
                    break;
                }
                case 812:   // 3769094 / 757102 (batch 51)
                    L(2, "_PerturbTex", "perturb", "distortion");
                    SetVec(mat, "_CxA", CV(e, "emblcol", Half)); SetVec(mat, "_CxB", new Vector4(CX(e, "perturb", 0), 0, 0, 0));
                    SetF(mat, "_AdditiveFog", sub == 1 ? 1f : 0f);
                    break;
                case 813:   // 3707440 (batch 51) / 3699261 (batch 54: edgectr, edgecol compiled in)
                    L(1, "_VdTex", "normal"); L(2, "_SwB", "seethru", "seethrough"); L(3, "_PerturbTex", "perturb", "distortion");
                    SetVec(mat, "_CxA", CV(e, "normuv", new Vector4(1, 1, 0, 0))); SetVec(mat, "_CxB", CV(e, "seertil", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxC", CV(e, "perttil", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxD", sub == 1 ? new Vector4(0.149020f, 0.152941f, 1, 1) : CV(e, "edgecol", Vector4.one));
                    SetVec(mat, "_CxE", sub == 1 ? new Vector4(1.1f, 0, CX(e, "prtbamt", 0), 0)
                                                 : new Vector4((float)e.Const("edgectr", 0, 0), (float)e.Const("edgectr", 1, 1), CX(e, "prtbamt", 0), 0));
                    unproven = true;
                    break;
                case 814:   // 1110394 / 1194745 / 1195550 (batch 52)
                    L(1, "_PerturbTex", "perturb", "distortion"); L(2, "_MaskTex", "mask");
                    SetVec(mat, "_CxA", CV(e, "sclspd", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxB", new Vector4((float)e.Const("fadeh", 0, 0), (float)e.Const("fadeh", 1, 1), CX(e, "opacity", 1), sub));
                    break;
                case 815:   // 1944653 (batch 52)
                    L(1, "_RampTex", "ramp", "fresnel");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "pscale", 1), CX(e, "fscollu", 0), CX(e, "fscollv", 0), CX(e, "perturb", 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "thick", 0), 0, 0, 0));
                    break;
                case 816:   // 1710581 (batch 53)
                    L(1, "_MaskTex", "mask"); L(2, "_PerturbTex", "perturb", "distortion");
                    SetVec(mat, "_CxA", new Vector4((float)e.Const("gloscl", 0, 1), (float)e.Const("gloscl", 1, 1), (float)e.Const("goffset", 0, 0.5), (float)e.Const("goffset", 1, 0.5)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "gloscrl", 0), CX(e, "perturb", 0), CX(e, "pscale", 1), 0));
                    SetVec(mat, "_CxC", CV(e, "glocol", Vector4.zero));
                    break;
                case 817:   // 1302463 / 1451381 / 1634402 (batch 53): t0 noise, t1 distortion, t2 mask
                    L(1, "_PerturbTex", "distortion", "perturb"); L(2, "_MaskTex", "mask", "alpha");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "hidepr", 0), 0, 0, 0));
                    break;
                case 818:   // 1465262 (batch 54)
                    L(2, "_MaskTex", "mask"); L(3, "_RampTex", "ramp");
                    SetVec(mat, "_CxA", CV(e, "min", Vector4.zero)); SetVec(mat, "_CxB", CV(e, "max", Vector4.one));
                    unproven = true;
                    break;
                case 819:   // 1730276 (batch 54)
                    L(1, "_RampTex", "ramp", "fresnel");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "modfade", 1), 0, 0, 0));
                    break;
                case 820: break;   // 499158 (batch 54): t0 only
                case 821:   // 3676069 / 3676068 (batch 54)
                    L(1, "_PerturbTex", "perturb", "distortion"); L(2, "_VdTex", "normal"); L(3, "_SwB", "diffuseb", "base");
                    SetVec(mat, "_CxA", new Vector4(sub, 0, 0, 0));
                    unproven = true;
                    break;
                case 822:   // 1601612 (batch 55)
                    L(1, "_SwB", "diffuseb", "color"); L(2, "_FlowTex", "flow");
                    SetVec(mat, "_CxA", CV(e, "repcolr", Vector4.one)); SetVec(mat, "_CxB", new Vector4(CX(e, "repfade", 1), 0, 0, 0));
                    break;
                case 823:   // 2139024 (batch 55)
                    L(1, "_BumpMap", "normal");
                    SetVec(mat, "_CxA", CV(e, "repcolr", Vector4.one)); SetVec(mat, "_CxB", new Vector4(CX(e, "repfade", 1), 0, 0, 0));
                    break;
                case 824:   // 1676968 (batch 55)
                    L(1, "_VdTex", "sparkle", "glow");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "sparkly", 1), CX(e, "speed", 0), 0, 0));
                    break;
                case 825:   // 3705383 (batch 55)
                    L(1, "_VdTex", "normal"); L(2, "_MaskTex", "mask");
                    SetVec(mat, "_CxA", CV(e, "uvscrol", new Vector4(1, 1, 0, 0)));
                    break;
                case 826:   // 633419 / 633418 (batch 54)
                    SetVec(mat, "_CxA", CV(e, "modxcol", Half)); SetVec(mat, "_CxB", new Vector4(sub, 0, 0, 0));
                    SetVec(mat, "_R8A", new Vector4(1, 0, 0, 0));   // TimeOfDay: day (no Unity global)
                    break;
                case 828:   // 3705369 / 3705368 (batch 52): t1 normal
                    L(1, "_BumpMap", "normal");
                    SetVec(mat, "_CxA", new Vector4((float)e.Const("lghtrng", 0, 0), (float)e.Const("lghtrng", 1, 1), sub, 0));
                    SetVec(mat, "_CxB", CV(e, "fxtint", Vector4.one));
                    break;
                case 827:   // 218313 / 218322 / 591744 (batches 50 / 53): t1 glow, t2 mask, t3 perturb
                    L(1, "_VdTex", "glow", "emissionMap"); L(2, "_MaskTex", "mask"); L(3, "_PerturbTex", "perturb", "distortion");
                    SetVec(mat, "_CxA", CV(e, "ghotint", Vector4.one));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "gloover", 0), CX(e, "gloptrb", 0), CX(e, "glofade", 1), CX(e, "dfade", 1)));
                    if (sub == 1) ctx.Warnings.Add(tag + ": 218322's 57320 height fade not ported (x 1)");
                    break;
            }
            if (unproven && e.Extras.Count > 0) ctx.Warnings.Add(tag + ": census r8 mode " + m + ": texture slots taken by role else slot order (UNPROVEN)");
        }

        /// r8 options on the existing mesh paths (after CensusMeshTweaks).
        static void CensusR8MeshTweaks(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            switch (e.Amat)
            {
                case 757193:
                    // batch 52 32be (ps read 2026-11-07): 71203's lantern sprite (LanternFx) with diffade named fadedif, alpha 0, One / One
                    // reverse-subtract (the AMAT's blend): rgb = T T.a fadedif (1 - fog)
                    SetF(mat, "_Unlit", 1f);
                    SetF(mat, "_UseRamp", 0f);
                    SetF(mat, "_UseEmission", 0f);
                    SetF(mat, "_UsePacked", 0f);
                    SetF(mat, "_AlphaPremultiply", 1f);
                    SetF(mat, "_AdditiveFog", 1f);
                    SetColor(mat, "_Color", new Color(1f, 1f, 1f, CX(e, "fadedif", 1)));
                    break;
                case 45984:
                    // batch 54 9b8d (ps read 2026-11-07): 23496's perturbed fire mesh without diffade or the premultiply: rgb = T (1 - fog), a = T.a
                    SetF(mat, "_Unlit", 1f);
                    SetF(mat, "_UseRamp", 0f);
                    SetF(mat, "_UseEmission", 0f);
                    SetF(mat, "_UsePacked", 0f);
                    SetF(mat, "_AlphaPremultiply", 0f);
                    SetF(mat, "_AdditiveFog", 1f);
                    SetColor(mat, "_Color", Color.white);
                    {
                        MaterialsFile.MapRef pm = e.ExtraOf("perturb")?.Map ?? e.Map("distortion");
                        if (pm != null)
                        {
                            Layer(ctx, mat, tag, folder, pm, "_PerturbTex", "_PerturbUV");
                            SetF(mat, "_PerturbNormalMap", 0f);
                            SetF(mat, "_BasePtrb", CX(e, "perturb", 0));
                        }
                    }
                    break;
            }
        }

        // ---- particles ----

        /// r8 particle AMATs: AMAT -> (family, _R8Sub). Families 800+ are GW2CensusR8Particle.cginc's; lower ones are existing families (options in
        /// CensusR8ParticleTweaks).
        static readonly Dictionary<long, Vector2Int> CensusR8Ptc = new Dictionary<long, Vector2Int>
        {
            // family 800 sub-variants
            { 2155923, new Vector2Int(800, 1) }, { 728762, new Vector2Int(800, 2) }, { 905467, new Vector2Int(800, 3) }, { 1823840, new Vector2Int(800, 4) },
            { 1767248, new Vector2Int(800, 5) }, { 1195109, new Vector2Int(800, 6) }, { 1201684, new Vector2Int(800, 7) }, { 1998538, new Vector2Int(800, 8) },
            { 665509, new Vector2Int(800, 9) }, { 2083334, new Vector2Int(800, 10) }, { 2083333, new Vector2Int(800, 10) }, { 2190884, new Vector2Int(800, 10) },
            { 2140535, new Vector2Int(800, 10) }, { 1862117, new Vector2Int(800, 10) }, { 1823021, new Vector2Int(800, 11) }, { 1009033, new Vector2Int(800, 12) },
            { 1823002, new Vector2Int(800, 13) }, { 1761637, new Vector2Int(800, 14) }, { 58330, new Vector2Int(800, 15) }, { 2038769, new Vector2Int(800, 16) },
            { 1493042, new Vector2Int(800, 17) }, { 591743, new Vector2Int(800, 18) }, { 959284, new Vector2Int(800, 19) }, { 1766915, new Vector2Int(800, 20) },
            { 1862146, new Vector2Int(800, 20) }, { 2010185, new Vector2Int(800, 20) }, { 575910, new Vector2Int(800, 21) }, { 591319, new Vector2Int(800, 21) },
            { 3567075, new Vector2Int(800, 22) },
            // new families
            { 1765282, new Vector2Int(801, 0) }, { 1001073, new Vector2Int(802, 0) }, { 958021, new Vector2Int(802, 0) }, { 2185833, new Vector2Int(803, 0) },
            { 3769529, new Vector2Int(804, 0) }, { 1761769, new Vector2Int(805, 0) },
            // routes onto existing families
            { 2163045, new Vector2Int((int)ParticleFamily.Fade, 0) }, { 1766916, new Vector2Int((int)ParticleFamily.Fade, 0) },
            { 2592197, new Vector2Int((int)ParticleFamily.Fade, 0) }, { 2236618, new Vector2Int((int)ParticleFamily.MotionBlur, 0) },
            { 2140537, new Vector2Int((int)ParticleFamily.PrismCrystal, 0) }, { 2485712, new Vector2Int((int)ParticleFamily.Soft, 0) },
            { 1200322, new Vector2Int((int)ParticleFamily.Nebula, 0) }, { 2139984, new Vector2Int((int)ParticleFamily.Step, 0) },
            { 56094, new Vector2Int((int)ParticleFamily.Soft, 0) }, { 1761635, new Vector2Int((int)ParticleFamily.Soft, 0) },
            { 1761634, new Vector2Int((int)ParticleFamily.Soft, 0) },
        };

        static bool CensusR8FamilyOf(MaterialsFile.MaterialEntry e, out ParticleFamily f)
        {
            f = ParticleFamily.Basic;
            if (!CensusR8Ptc.TryGetValue(e.Amat, out Vector2Int v)) return false;
            f = (ParticleFamily)v.x;
            return true;
        }

        static bool CensusR8ReadParticle(long amat) { return CensusR8Ptc.ContainsKey(amat); }

        /// The r8 particle families 800+ (GW2CensusR8Particle.cginc): maps and constants.
        static void CensusR8Particle(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, ParticleFamily fam)
        {
            int sub = CensusR8Ptc[e.Amat].y;
            void L(int slot, string tex, params string[] roles) { Layer(ctx, mat, tag, folder, R8Tex(e, slot, roles), tex, null); }
            void NoSoft() { SetF(mat, "_SoftFade", 0f); }
            void Soft(double d) { SetF(mat, "_SoftFade", d > 0 ? 1f : 0f); SetF(mat, "_DepDist", (float)(d * ctx.UnityScale)); }
            Vector4 V(string n, Vector4 fb) { return CV(e, n, fb); }
            L(0, "_MainTex", "baseColor", "diffuse");
            SetF(mat, "_FrameBlend", 0f);
            SetF(mat, "_R8Sub", sub);
            float Clip() { return (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255); }
            switch ((int)fam)
            {
                case 800:
                    switch (sub)
                    {
                        case 1: SetVec(mat, "_R8A", new Vector4(CX(e, "deppow", 1), 0, 0, 0)); break;
                        case 2:
                            L(1, "_LayerTex", "palette", "dyepal");
                            SetVec(mat, "_R8A", new Vector4((float)e.Const("uvcoord", 0, 0.5), (float)e.Const("uvcoord", 1, 0.5), 0, 0));
                            break;
                        case 3: case 4: case 5: case 6:
                        {
                            L(1, "_MaskTex", "noise");
                            float us = (float)e.Const("uvscale", 0, 1);
                            SetVec(mat, "_R8A", new Vector4(us, (float)e.Const("uvscale", 1, us), (float)e.Const("uvscrol", 0, 0), (float)e.Const("uvscrol", 1, 0)));
                            SetF(mat, "_FrameBlend", 1f);
                            break;
                        }
                        case 7: Soft(CX(e, "deptest", 17)); SetF(mat, "_FrameBlend", 1f); break;
                        case 8:
                            L(1, "_LayerTex", "glow", "emissionMap");
                            SetVec(mat, "_R8A", V("glowcol", Vector4.one)); SetVec(mat, "_R8B", new Vector4(CX(e, "glowint", 1), 0, 0, 0));
                            break;
                        case 9:
                            L(1, "_FlowTex", "flow"); L(2, "_LayerTex", "ageramp", "ramp");
                            SetVec(mat, "_Flow", new Vector4(CX(e, "flowuvs", 1), CX(e, "flowpow", 0), 0, 0));
                            break;
                        case 10:
                            L(1, "_MaskTex", "mask", "dyemask");
                            SetVec(mat, "_R8A", new Vector4(e.Amat == 2190884 ? 1 : e.Amat == 2140535 ? 2 : e.Amat == 1862117 ? 3 : 0, 0, 0, 0));
                            if (e.Amat == 2083333) Soft(17);
                            if (e.Amat == 2140535 || e.Amat == 1862117) NoSoft();
                            SetF(mat, "_FrameBlend", 1f);
                            break;
                        case 11:
                            SetVec(mat, "_R8A", V("dpthval", new Vector4(0, 0, 0, 0)));
                            SetVec(mat, "_R8B", V("dpthcol", Vector4.zero));
                            SetVec(mat, "_R8C", new Vector4(CX(e, "scnefog", 0), 0, 0, 0));
                            Soft(CX(e, "dfadevl", 17));
                            break;
                        case 12:
                            L(1, "_PerturbTex", "perturb", "distortion");
                            SetVec(mat, "_R8A", new Vector4(CX(e, "difptrb", 0), 0, 0, 0));
                            NoSoft();
                            break;
                        case 13:
                            L(1, "_PerturbTex", "perturb", "distortion");
                            SetVec(mat, "_R8A", new Vector4((float)e.Const("pscale", 0, 1), (float)e.Const("pscrlv", 0, 0), CX(e, "difptrb", 0) * CX(e, "fadedis", 1), 0));
                            Soft(17);
                            break;
                        case 14: SetVec(mat, "_R8A", new Vector4(CX(e, "opacity", 1), 0, 0, 0)); NoSoft(); SetF(mat, "_FrameBlend", 1f); break;
                        case 15:
                            L(1, "_PerturbTex", "perturb", "distortion"); L(2, "_MaskTex", "mask");
                            SetVec(mat, "_R8A", new Vector4(CX(e, "perturb", 0), 0, 0, 0));
                            SetF(mat, "_Cutoff", Clip());
                            break;
                        case 16:
                            L(1, "_LayerTex", "diffuseb", "layer"); L(2, "_MaskTex", "mask");
                            SetVec(mat, "_R8A", new Vector4(CX(e, "step", CX(e, "stepmin", 0.75)), CX(e, "fadedif", 1), 0, 0));
                            NoSoft();
                            break;
                        case 17:
                            SetVec(mat, "_R8A", new Vector4(CX(e, "step", CX(e, "stepmin", 0.75)), CX(e, "fadedif", 1), CX(e, "uvspeed", 0), 0));
                            SetF(mat, "_Cutoff", Clip());
                            NoSoft();
                            break;
                        case 18: SetVec(mat, "_R8A", new Vector4(CX(e, "fdistn", 0), CX(e, "fdistf", 1), 0, 0)); Soft(17); SetF(mat, "_FrameBlend", 1f); break;
                        case 19: SetVec(mat, "_R8A", new Vector4(CX(e, "fadedif", 1), 0, 0, 0)); SetF(mat, "_Cutoff", Clip()); SetF(mat, "_FrameBlend", 1f); break;
                        case 20:
                            L(1, "_MaskTex", "mask", "dyemask");
                            SetVec(mat, "_R8A", new Vector4(CX(e, "fadedif", 1), e.Amat == 1862146 ? 1 : e.Amat == 2010185 ? 2 : 0, 0, 0));
                            if (e.Amat == 1766915) SetF(mat, "_Cutoff", Clip());
                            NoSoft();
                            break;
                        case 21:
                            L(1, "_PerturbTex", "perturb", "distortion"); L(2, "_MaskTex", "mask"); L(3, "_FlowTex", "flow");
                            SetVec(mat, "_R8A", new Vector4(CX(e, "flowt", 1), CX(e, "flowp", 1), CX(e, "min", 0), CX(e, "max", 1)));
                            SetVec(mat, "_R8B", new Vector4(CX(e, "flowds", 1), CX(e, "flowdu", 0), CX(e, "flowdv", 0), CX(e, "flowd", 0)));
                            SetVec(mat, "_R8C", new Vector4(e.Amat == 575910 ? 1 : 0, 0, 0, 0));
                            SetVec(mat, "_PtcGlowA", V("vcolori", Vector4.one)); SetVec(mat, "_PtcGlowB", V("vcoloro", Vector4.one));
                            SetF(mat, "_Cutoff", Clip());
                            NoSoft();
                            break;
                        case 22:
                            // family 15's slots: t1 perturb, t2 glow (emissionMap), t3 perturbmask; t4 the dye palette (dyedotb) not read: white
                            L(1, "_PerturbTex", "perturb", "distortion"); L(2, "_LayerTex", "emissionMap", "glow"); L(3, "_MaskTex", "perturbmask");
                            SetF(mat, "_StepMin", CX(e, "stepmin", 0.75));
                            SetVec(mat, "_PtcGlowA", V("glowcfb", new Vector4(0, 0, 0, 1))); SetVec(mat, "_PtcGlowB", V("glowcf", Vector4.one));
                            SetVec(mat, "_PtcPert", new Vector4(CX(e, "ptscale", 1), CX(e, "ptamnt", 0), 0, 0));
                            SetVec(mat, "_PtcPertSpeed", new Vector4(CX(e, "xspeed", 0), CX(e, "yspeed", 0), CX(e, "xadd", 0), CX(e, "yadd", 0)));
                            Soft(CX(e, "dpthfad", 17));
                            SetF(mat, "_AdditiveFog", 1f);
                            ctx.Warnings.Add(tag + ": its glow x the dye palette texel (t4 at dyedotb) is drawn white (not read)");
                            break;
                    }
                    break;
                case 801:   // 1765282: t1 flow-distort, t2 normal-ish (raw rg), t3 mask, t4 flow, t7 tile
                    L(1, "_PerturbTex", "perturb", "distortion"); L(2, "_VdTex", "normal"); L(3, "_MaskTex", "mask"); L(4, "_FlowTex", "flow"); L(7, "_LayerTex", "tile");
                    SetVec(mat, "_CxA", V("macrouv", new Vector4(1, 1, 0, 0))); SetVec(mat, "_CxB", V("framtil", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxC", V("normal", new Vector4(1, 1, 0, 0))); SetVec(mat, "_CxD", V("distamt", Vector4.zero));
                    SetVec(mat, "_CxE", V("timing", new Vector4(0, 1, 0, 0))); SetVec(mat, "_CxF", V("flow", new Vector4(1, 0, 1, 0)));
                    SetF(mat, "_Cutoff", Clip());
                    Soft(17);
                    ctx.Warnings.Add(tag + ": census r8 family 801: texture slots by role else slot order (UNPROVEN)");
                    break;
                case 802:   // 1001073 / 958021: t1 perturb, t2 pulse mask, t3 ramp
                    L(1, "_PerturbTex", "perturb", "distortion"); L(2, "_MaskTex", "mask", "pulse"); L(3, "_RampTex", "ramp");
                    SetVec(mat, "_R8A", new Vector4(CX(e, "perturb", 0), CX(e, "dpersca", 1), CX(e, "pspeed", 0), CX(e, "pwidth", 0.1)));
                    SetVec(mat, "_R8B", new Vector4(CX(e, "pmaskan", 0), 0, 0, 0));
                    SetF(mat, "_Cutoff", Clip());
                    Soft(24);
                    break;
                case 803:   // 2185833: t1 flow, t2 glow mask, t3 light map
                    L(1, "_FlowTex", "flow"); L(2, "_MaskTex", "mask", "glowmask"); L(3, "_LayerTex", "light", "lightmap");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "lscale", 1), CX(e, "flowu", 0), CX(e, "flowv", 0), CX(e, "ltptrb", 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "scrligu", 0), CX(e, "scrligv", 0), CX(e, "ltstpmi", 0), CX(e, "ltstpma", 1)));
                    SetVec(mat, "_CxC", V("glocol", Vector4.one)); SetVec(mat, "_CxD", new Vector4(CX(e, "edgeglo", 1), 0, 0, 0));
                    SetF(mat, "_Cutoff", Clip());
                    // its constant dye (dyechan, hsgldr rows): R8DyeDeferred, _PtcDye 3 (CensusPtcDyeTab; census phase 3)
                    break;
                case 804:   // 3769529: t0 noise, t1 colour, t2 perturb, t3 edge mask, t4 dissolve map
                    L(1, "_LayerTex", "diffuseb", "seethru", "color"); L(2, "_PerturbTex", "perturb", "distortion"); L(3, "_MaskTex", "mask", "edgemask");
                    L(4, "_AddTex", "dissolve", "dissolvemap");
                    SetVec(mat, "_CxA", V("perttil", new Vector4(1, 1, 0, 0))); SetVec(mat, "_CxB", V("seertil", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxC", V("normuv", new Vector4(1, 1, 0, 0))); SetVec(mat, "_CxD", V("maskedg", new Vector4(0, 1, 0, 1)));
                    SetVec(mat, "_CxE", V("edgecol", Vector4.one));
                    SetVec(mat, "_CxF", new Vector4((float)e.Const("distscl", 0, 1), (float)e.Const("distscl", 1, (float)e.Const("distscl", 0, 1)), CX(e, "mskptrb", 0), CX(e, "prtbamt", 0)));
                    SetVec(mat, "_CxG", new Vector4((float)e.Const("normsmt", 0, 0), (float)e.Const("normsmt", 1, 1), CX(e, "dissmin", 0), CX(e, "dissmax", 1)));
                    SetVec(mat, "_CxH", V("normcol", Vector4.one));
                    SetVec(mat, "_PtcEdge", new Vector4(2, 0, CX(e, "depthpo", 1), 0));   // the near fade over depdis (CM_PtcNearFade)
                    Soft(CX(e, "depdis", 17));
                    SetF(mat, "_Cutoff", Clip());
                    ctx.Warnings.Add(tag + ": census r8 family 804: texture slots by role else slot order (UNPROVEN)");
                    break;
                case 805:   // 1761769: t1 the scroll layer
                    L(1, "_LayerTex", "scroll", "diffuseb");
                    SetVec(mat, "_CxA", V("uva", new Vector4(1, 1, 0, 0))); SetVec(mat, "_CxB", V("uvb", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxC", V("tint", Vector4.one));
                    SetF(mat, "_SoftFade", 1f); SetF(mat, "_DepDist", CX(e, "depth", 17) * ctx.UnityScale);
                    break;
            }
        }

        /// r8 options on the existing particle families (after CensusParticleTweaks).
        static void CensusR8ParticleTweaks(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, ParticleFamily fam)
        {
            switch (e.Amat)
            {
                case 2163045: case 1766916:
                    // batch 51 d471 / a9ba: family 4 (x 2 vc / no vc colour) + the constant 2-channel dye (_PtcDye 3, CensusPtcDyeTab; d471's
                    // gate: _R9PtcDye, census phase 3)
                    SetF(mat, "_PtcVcColour", e.Amat == 2163045 ? 1f : 0f);
                    SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
                    break;
                case 2592197: SetF(mat, "_PtcVcColour", 1f); break;   // batch 50 809c: = 2490927 (fogmod not ported)
                case 2236618:
                    // batch 51 6240: B04-MBLUR (831279) with the literal step 0.75, no diffade; its dye on the x 2 colour not drawn (shared:dye forms (owner r4))
                    SetF(mat, "_StepMin", 0.75f);
                    SetF(mat, "_AlphaScale", 1f);
                    break;   // its dye: _PtcDye 3 (CensusPtcDyeTab, census merge)
                case 2140537: break;   // 1377175 + _PtcDye 3 on the final colour (CensusPtcDyeTab; census phase 3)
                case 2139984:
                    // batch 50 91d9: 1676190 (family 3, vc without x 2) with the soft fade over dfadevl
                    SetF(mat, "_PtcVcColour", 2f);
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", CX(e, "dfadevl", 17) * ctx.UnityScale);
                    break;
                case 56094: SetF(mat, "_PtcBright", CX(e, "modcon", 1)); SetF(mat, "_SoftFade", 0f); break;   // batch 54 3773: = 55700 (modcon)
                case 1761635: SetF(mat, "_AlphaScale", CX(e, "opacity", 1)); SetF(mat, "_SoftFade", 0f); break;   // batch 54 99d4: = 59070
                case 1761634: SetF(mat, "_AlphaScale", CX(e, "opacity", 1)); break;   // batch 54 3d15: 19092 soft17 x opacity
            }
        }
    }
}
