// castlemist: the AMAT census integration (2026-11-07). The dat-wide census of GW2's pixel shaders found 2,189 unread
// groups; batches 01-10 (amat_census/read/batch_NN.md, the read specs) hold the ones skill effects use. This file
// routes those AMATs to the blocks / modes / families that port them; the HLSL lives in GW2Core.cginc (volume decal
// modes 15+, the census mesh block _UseCensusFx), GW2Particle.cginc (families 100+) and GW2 Distort.shader.
// Every port names its AMAT and "ps read 2026-11-07"; what the specs could not prove is marked UNPROVEN.

using System.Collections.Generic;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist
{
    public static partial class CastlemistMaterials
    {
        /// The census volume decals: AMAT -> (_VdMode, _VdSub). GW2Core.cginc's modes 15-27 (batch 01) and later.
        static readonly Dictionary<long, Vector2Int> CensusVdMode = new Dictionary<long, Vector2Int>
        {
            // batch 01
            { 1764051, new Vector2Int(15, 1) }, { 1764098, new Vector2Int(15, 0) },
            { 1998234, new Vector2Int(16, 1) }, { 1765371, new Vector2Int(16, 0) },
            { 1072599, new Vector2Int(17, 0) },
            { 3331271, new Vector2Int(18, 0) },
            { 648022, new Vector2Int(19, 0) }, { 643099, new Vector2Int(19, 1) },
            { 3331571, new Vector2Int(21, 0) }, { 3331537, new Vector2Int(21, 1) },
            { 56215, new Vector2Int(22, 0) },
            { 919273, new Vector2Int(23, 0) }, { 1821913, new Vector2Int(23, 1) }, { 1633468, new Vector2Int(23, 2) }, { 3670585, new Vector2Int(23, 3) },
            { 602877, new Vector2Int(24, 0) },
            { 1764483, new Vector2Int(25, 0) },
            { 2082779, new Vector2Int(26, 0) },
            { 958107, new Vector2Int(27, 0) }, { 1010218, new Vector2Int(27, 1) },
            { 217124, new Vector2Int(2, 1) },   // mode 2 + _VdSub 1 (48765's multiply, stepped mask, no inside test)
            // batch 07
            { 433189, new Vector2Int(28, 0) }, { 2075386, new Vector2Int(29, 0) },
        };

        public static bool IsCensusVolDecal(MaterialsFile.MaterialEntry e) { return CensusVdMode.ContainsKey(e.Amat) || R7VdMode.ContainsKey(e.Amat); }   // + census r7

        /// Census variants of a profiled shader (the exporter gave them "default"): the profile whose Unity path draws the read body.
        /// Their extra terms are listed per AMAT in amat_census/integrate_phase1.md (batch 09: ramp-glow / perturb-glow options not ported).
        static readonly Dictionary<long, string> CensusProfile = new Dictionary<long, string>
        {
            // batch 09: fx-ramp-glow (1998356) variants
            { 1946721, "fx-ramp-glow" }, { 2039027, "fx-ramp-glow" }, { 2592195, "fx-ramp-glow" }, { 2433197, "fx-ramp-glow" },
            { 2343665, "fx-ramp-glow" }, { 3690677, "fx-ramp-glow" }, { 2220176, "fx-ramp-glow" },
            // batch 09: fx-perturb-glow (1946706) variants
            { 1946707, "fx-perturb-glow" }, { 2591868, "fx-perturb-glow" }, { 2591869, "fx-perturb-glow" }, { 2592194, "fx-perturb-glow" },
            { 2659974, "fx-perturb-glow" }, { 1991409, "fx-perturb-glow" }, { 2323782, "fx-perturb-glow" },
            // batches 09 / 10: fire meshes (740364 / 965703 / 2351649 variants) on the fire block
            { 1875134, "fx-fire" }, { 2037940, "fx-fire" }, { 1761530, "fx-fire" }, { 1762771, "fx-fire" }, { 1861765, "fx-fire" }, { 2056370, "fx-fire" }, { 2592191, "fx-fire" }, { 1820447, "fx-fire" }, { 1820439, "fx-fire" }, { 1913773, "fx-fire" }, { 1507457, "fx-fire" }, { 3767002, "fx-fire" }, { 2234086, "fx-fire" }, { 2213107, "fx-fire" }, { 2213108, "fx-fire" },
            // batch 11: 2351649 / 2213107 variants (mode 4); batch 14: 1504135 (740364, mode 0)
            { 2475743, "fx-fire" }, { 2236616, "fx-fire" }, { 2213110, "fx-fire" }, { 2213111, "fx-fire" }, { 2247309, "fx-fire" }, { 2306901, "fx-fire" }, { 2700400, "fx-fire" }, { 2306725, "fx-fire" }, { 2314106, "fx-fire" }, { 2977272, "fx-fire" }, { 2344196, "fx-fire" }, { 1504135, "fx-fire" },
        };

        /// Census fire variants (batches 09 / 10): AMAT -> the _FireMode of the read shader they vary (their dyes, palettes, edge bands
        /// and fog scales are listed in integrate_phase1.md, not ported).
        static readonly Dictionary<long, int> CensusFireMode = new Dictionary<long, int>
        {
            { 1875134, 0 }, { 2037940, 0 }, { 1761530, 0 }, { 1762771, 0 }, { 1861765, 0 }, { 2056370, 0 }, { 2592191, 0 },
            { 1820447, 1 }, { 1820439, 1 }, { 1913773, 1 }, { 1507457, 1 },
            { 3767002, 4 }, { 2234086, 4 }, { 2213107, 4 }, { 2213108, 4 },
            { 2475743, 4 }, { 2236616, 4 }, { 2213110, 4 }, { 2213111, 4 }, { 2247309, 4 }, { 2306901, 4 }, { 2700400, 4 }, { 2306725, 4 }, { 2314106, 4 }, { 2977272, 4 }, { 2344196, 4 }, { 1504135, 0 },   // batches 11 / 14 (their burn / dye / palette / gain options: integrate_phase2.md)
            { 1820429, 2 }, { 2141414, 2 }, { 1875133, 2 }, { 1876403, 2 }, { 2376964, 2 }, { 2109950, 2 }, { 2191675, 2 }, { 740477, 2 }, { 643097, 2 }, { 2460490, 3 }, { 1875606, 3 },
        };

        static void CensusProfileOverride(MaterialsFile.MaterialEntry e)
        {
            if (CensusProfile.TryGetValue(e.Amat, out string p) && (e.Profile == null || e.Profile == "default")) e.Profile = p;
        }

        /// Batch 06: the step-mask family (43744's block): AMAT -> (_StepMaskSrc, _StepMaskOut).
        static readonly Dictionary<long, Vector2Int> CensusStepMask = new Dictionary<long, Vector2Int>
        {
            { 57059, new Vector2Int(2, 0) }, { 43013, new Vector2Int(0, 0) }, { 23482, new Vector2Int(4, 1) }, { 53318, new Vector2Int(0, 1) },
            { 711483, new Vector2Int(1, 1) }, { 55156, new Vector2Int(1, 0) }, { 1010435, new Vector2Int(3, 1) }, { 58370, new Vector2Int(0, 2) },
            { 841306, new Vector2Int(5, 1) }, { 3707542, new Vector2Int(5, 1) },   // 3707542 (ps 23, read 2026-11-10): + a diffuse uv scale / scroll (cb4, not exported), the depth perturb at uv0
        };

        /// Batch 06: 57320's rim glow with ModelColor = repcolr and the weight x repfade (1822663, 2138670, 216726).
        public static bool IsRepRim(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("repcolr") && e.Gw2.ContainsKey("repfade") && e.Gw2.Count == 2 && e.Extras.Count == 0;
        }

        /// The @p n-th (0-based) extra layer of @p role (the exporter writes the extras in texture-slot order: mask, mask_2, ...).
        static MaterialsFile.MapRef ExtraNth(MaterialsFile.MaterialEntry e, string role, int n)
        {
            foreach (MaterialsFile.Extra x in e.Extras)
                if (x.Role == role && n-- == 0) return x.Map;
            return null;
        }

        static Vector4 CV(MaterialsFile.MaterialEntry e, string n, Vector4 fb)
        {
            n = CN(e, n);
            return new Vector4((float)e.Const(n, 0, fb.x), (float)e.Const(n, 1, fb.y), (float)e.Const(n, 2, fb.z), (float)e.Const(n, 3, fb.w));
        }

        static float CX(MaterialsFile.MaterialEntry e, string n, double fb) { return (float)e.Const(CN(e, n), 0, fb); }

        /// The exporter name table drops a trailing "a" (colora -> color, uva -> uv, depa -> dep, ismaya -> ismay): either spelling is read.
        /// Its names are decoded tokens, which cannot spell j, q or z (canonicalTokenName23 in gw2model.hpp): the shader's
        /// zotile / prjfall / esize are keyed xotile / prkfall / esixe. Either spelling is read; the one asked for wins.
        /// Each spelling is looked up in gw2 and gw2Vectors alike (Const reads either): a constant may sit in only one,
        /// and an exact vector key beats a folded scalar one.
        static string CN(MaterialsFile.MaterialEntry e, string n)
        {
            if (CHas(e, n)) return n;
            if (n.EndsWith("a") && CHas(e, n.Substring(0, n.Length - 1))) return n.Substring(0, n.Length - 1);
            string f = n.Replace('j', 'k').Replace('q', 'v').Replace('z', 'x');
            if (f == n) return n;
            if (CHas(e, f)) return f;
            string fs = f.TrimEnd('a');
            return fs.Length > 0 && CHas(e, fs) ? fs : n;
        }

        /// The entry carries constant `k` in gw2 or (non-null) in gw2Vectors.
        static bool CHas(MaterialsFile.MaterialEntry e, string k)
        {
            double[] v;
            return e.Gw2.ContainsKey(k) || (e.Gw2Vectors.TryGetValue(k, out v) && v != null);
        }

        /// A colour constant (rgb) with its multiplier's x in w (3331271's alfaclr / alfamlt ...).
        static Vector4 CColMul(MaterialsFile.MaterialEntry e, string col, string mul)
        {
            Vector4 c = CV(e, col, Vector4.one);
            c.w = CX(e, mul, 1);
            return c;
        }

        /// The census volume decals (see CensusVdMode): unlit, the AMAT's blend (Gw2PortedBlocks), modes 15+ in GW2Core.cginc.
        static void CensusVolDecal(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            Vector2Int ms = CensusVdMode.TryGetValue(e.Amat, out Vector2Int ms0) ? ms0 : R7VdMode[e.Amat];   // + census r7 (CastlemistCensusR7.cs)
            int vm = ms.x, sub = ms.y;
            SetF(mat, "_UseVolDecal", 1f);
            SetF(mat, "_VdMode", vm);
            SetF(mat, "_VdSub", sub);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase", "_UseNormalMap" })
                SetF(mat, f, 0f);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            SetF(mat, "_ZWrite", 0f);
            SetF(mat, "_UnityScale", ctx.UnityScale);
            bool alphaRef = vm != 15 && vm != 24 && vm != 2 && vm != 28 && vm != 29;   // GW2's AlphaRef discard (the specs' "AlphaRef")
            SetF(mat, "_Cutoff", alphaRef ? (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255) : 1f / 255f);
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            SetVec(mat, "_VdVolcove", Vec2Name(e, "volcove", "volcove", new Vector4(1, 0, 0, 0)));
            SetVec(mat, "_VdVolcolo", Vec2Name(e, "volcolo", "volcolo", Vector4.one));
            SetVec(mat, "_VdStepcol", CV(e, "stepcol", new Vector4(1, 0, 0, 0)));
            SetVec(mat, "_VdStepmin", new Vector4(CX(e, "stepmin", 0.75), CX(e, "stepmax", 1), 0, 0));
            MaterialsFile.MapRef X(string role) { MaterialsFile.Extra x = e.ExtraOf(role); return x != null ? x.Map : null; }
            void L(MaterialsFile.MapRef m, string tex) { Layer(ctx, mat, tag, folder, m, tex, null); }
            switch (vm)
            {
                case 2:   // 217124 (batch 01): t1 the mask (.r)
                    L(ExtraNth(e, "mask", 0), "_VdTex");
                    SetVec(mat, "_VdStepmin", new Vector4(CX(e, "stepmin", 0.9856), 0, 0, 0));
                    SetVec(mat, "_VdStepcol", new Vector4(0, 0, 0, CX(e, "stepmas", 0)));
                    break;
                case 15:   // 1764051 / 1764098 (batch 01): hologram
                    L(ExtraNth(e, "mask", 0), "_VdTex");
                    L(ExtraNth(e, "mask", 1), "_SwB");
                    L(X("ramp"), "_MaskTex");
                    L(X("scanlines"), "_RampTex");
                    L(X("flow"), "_FlowTex");
                    SetVec(mat, "_SwColor", CV(e, "color", Vector4.one));
                    SetVec(mat, "_PxScroll", new Vector4(CX(e, "flowscl", 1), CX(e, "flowspd", 0), CX(e, "dtlscl", 1), CX(e, "dtlspd", 0)));
                    SetVec(mat, "_PxPar", new Vector4(CX(e, "slscale", 1), CX(e, "slscrll", 0), CX(e, "dtlopct", 0), CX(e, "addopct", 1)));
                    SetVec(mat, "_VdAdmult", new Vector4(CX(e, "hexscll", 0), CX(e, "hexscrl", 0), CX(e, "hexopct", 0), 0));
                    SetVec(mat, "_PxAdd", CV(e, "bkgrclr", Vector4.zero));
                    break;
                case 16:   // 1998234 / 1765371 (batch 01): family 15's perturbed glow in a box
                    L(X("perturb"), "_VdTex");
                    L(e.Map("emissionMap"), "_EmissionMap");
                    L(X("mask") ?? X("perturbmask"), "_MaskTex");
                    SetVec(mat, "_PxScroll", new Vector4(CX(e, "dcscale", 1), CX(e, "uoffset", 0), CX(e, "voffset", 0), 0));
                    SetVec(mat, "_PxPar", new Vector4(CX(e, "ptscale", 1), CX(e, "xspeed", 0), CX(e, "yspeed", 0), CX(e, "ptamnt", 0)));
                    SetVec(mat, "_PxAdd", new Vector4(CX(e, "xadd", 0), CX(e, "yadd", 0), CX(e, "opacity", 1), 0));
                    SetVec(mat, "_VdVolcolo", e.Gw2.ContainsKey("flwcntr") ? CV(e, "flwcntr", Vector4.one) : CV(e, "vcolor", Vector4.one));
                    SetVec(mat, "_VdStepcol", CV(e, "glowcfb", new Vector4(0, 0, 0, 1)));
                    SetVec(mat, "_SwColor", CV(e, "glowcf", Vector4.one));
                    SetVec(mat, "_VdUvscale", CV(e, "volcolr", Vector4.one));
                    SetVec(mat, "_VdStepmin", new Vector4(CX(e, "stepmin", 0.75), 0, 0, 0));
                    if (sub == 1 && CX(e, "opacity", 1) <= 0) ctx.Warnings.Add(tag + ": 1998234 opacity is 0 at rest: invisible until its clip animates it");
                    break;
                case 17:   // 1072599 (batch 01)
                    L(X("perturb"), "_VdTex");
                    L(X("mask"), "_MaskTex");
                    SetVec(mat, "_VdUvscale", CV(e, "scaleuv", new Vector4(0.01f, 0.01f, 0, 0)));
                    SetVec(mat, "_PxScroll", CV(e, "perturb", Vector4.zero));
                    SetVec(mat, "_VdAdmult", new Vector4(CX(e, "glow", 0), (float)e.Const("glow", 1, 1), CX(e, "opacity", 1), 0));
                    break;
                case 18:   // 3331271 (batch 01): the colour swirl
                    L(X("diffuseb"), "_VdTex");
                    L(X("topmask"), "_SwB");
                    L(X("bottonmask"), "_MaskTex");
                    L(X("midmask"), "_RampTex");
                    SetVec(mat, "_SwRot", CV(e, "outter", Vector4.zero));
                    SetVec(mat, "_SwRotB", CV(e, "inner", Vector4.zero));
                    SetVec(mat, "_CxA", CColMul(e, "alfaclr", "alfamlt"));
                    SetVec(mat, "_CxB", CColMul(e, "redaclr", "redamlt"));
                    SetVec(mat, "_CxC", CColMul(e, "grenclr", "grnamlt"));
                    SetVec(mat, "_CxD", CColMul(e, "bluclr", "bluamlt"));
                    SetVec(mat, "_CxE", CColMul(e, "redbclr", "redbmlt"));
                    SetVec(mat, "_CxF", CColMul(e, "grebclr", "grnbmlt"));
                    SetVec(mat, "_CxG", CColMul(e, "blubclr", "blubmlt"));
                    SetVec(mat, "_CxH", CColMul(e, "alfbclr", "alfbmlt"));
                    SetVec(mat, "_VdAdmult", new Vector4(CX(e, "admult", 1), 0, 0, 0));
                    ctx.Warnings.Add(tag + ": 3331271 admult " + CX(e, "admult", 1) + " at rest (clip-animated); its background / flow layers are not read by its ps");
                    break;
                case 19:   // 648022 / 643099 (batch 01): sun-lit specular decal
                    if (sub == 0)
                    {
                        L(X("mask"), "_MaskTex");
                        L(e.Map("normal"), "_BumpMap");
                        L(X("diffuseb"), "_VdTex");
                        SetVec(mat, "_PxScroll", new Vector4(CX(e, "difscal", 1), CX(e, "animdif", 0), CX(e, "specpow", 16), CX(e, "sparkb", 1)));
                    }
                    else
                    {
                        L(X("decalperturb") ?? X("perturb"), "_VdTex");
                        L(X("mask"), "_MaskTex");
                        L(X("normal") ?? e.Map("normal"), "_BumpMap");
                        SetVec(mat, "_PxScroll", new Vector4(CX(e, "difscal", 1), 0, CX(e, "specpow", 16), 0));
                        SetVec(mat, "_PxPar", new Vector4(CX(e, "pertscl", 1), CX(e, "panim", 0), CX(e, "perturb", 0), 0));
                    }
                    SetVec(mat, "_SwColor", CV(e, "speccol", Vector4.one));
                    break;
                case 21:   // 3331571 / 3331537 (batch 01): erosion
                    L(X("mask"), "_MaskTex");
                    L(X("noise"), "_VdTex");
                    SetVec(mat, "_PxScroll", new Vector4(CX(e, "smosped", 0), CX(e, "timec", 0), CX(e, "drawin", 0), CX(e, sub == 1 ? "esoft" : "edgsoft", 0.5)));
                    SetVec(mat, "_PxPar", CV(e, "smoopac", new Vector4(0, 1, 0, 1)));
                    SetVec(mat, "_SwColor", sub == 1 ? (e.Gw2.ContainsKey("colora") ? CV(e, "colora", Vector4.one) : CV(e, "color", Vector4.one)) : CV(e, "tint", Vector4.one));
                    SetVec(mat, "_PxAdd", CV(e, "colorb", Vector4.one));
                    SetVec(mat, "_VdAdmult", new Vector4(CX(e, "fade", 1), CX(e, "ovrbri", 1), 0, 0));
                    SetVec(mat, "_VdUvscale", e.Gw2.ContainsKey("nscrla") ? CV(e, "nscrla", Vector4.zero) : CV(e, "nscrl", Vector4.zero));
                    break;
                case 22:   // 56215 (batch 01): lit decal + env cube (the reflection probe; no light added)
                    L(X("cutout"), "_MaskTex");
                    L(e.Map("normal"), "_BumpMap");
                    SetVec(mat, "_VdAdmult", new Vector4(CX(e, "cutfade", 0), 0, 0, 0));
                    SetVec(mat, "_SwColor", CV(e, "envcr", Vector4.zero));
                    break;
                case 23:   // 919273 / 1821913 / 1633468 / 3670585 (batch 01): the flow decal tiers
                    L(X("flow"), "_FlowTex");
                    L(X("decal"), "_VdTex");
                    L(X("decalflow") ?? X("flow"), "_PerturbTex");
                    L(X("mask"), "_MaskTex");
                    L(e.Map("normal"), "_BumpMap");
                    L(X("masknormal"), "_RampTex");
                    L(X("masknormalen"), "_SwB");
                    L(e.Cubemaps.Count > 0 ? e.Cubemaps[0].Map : null, "_EnvCube");
                    SetVec(mat, "_PxScroll", new Vector4(CX(e, "flowspd", 0), CX(e, "flow", 0), CX(e, "dflowsp", 0), CX(e, "decflow", 0)));
                    SetVec(mat, "_PxPar", new Vector4(CX(e, "difscl", 1), CX(e, "decscl", 1), CX(e, "liteinf", 0), CX(e, "msknrm", 0)));
                    SetVec(mat, "_VdStepcol", CV(e, "step", new Vector4(0, 0.9f, 1, 1)));
                    SetVec(mat, "_SwColor", CV(e, "envcr", Vector4.zero));
                    SetVec(mat, "_PxAdd", CV(e, "speccp", new Vector4(0, 0, 0, 32)));
                    if (sub >= 2 && e.Cubemaps.Count == 0) ctx.Warnings.Add(tag + ": flow decal without its cube: the env term reads grey");
                    if (sub == 3) ctx.Warnings.Add(tag + ": 3670585's engine-cube term (modx, envamt) is not ported");
                    break;
                case 24:   // 602877 (batch 01): 2x multiply, perturbed
                    L(e.Map("normal"), "_BumpMap");
                    L(X("mask"), "_MaskTex");
                    SetVec(mat, "_PxScroll", new Vector4(CX(e, "panim", 0), CX(e, "difscal", 1), CX(e, "decptrb", 0), CX(e, "decpe", 0)));
                    break;
                case 25:   // 1764483 (batch 01): view-space tiled opacity
                    L(X("flow"), "_FlowTex");
                    L(X("opacitytile"), "_VdTex");
                    SetVec(mat, "_VdAdmult", new Vector4(CX(e, "fadeadd", 0), 0, 0, 0));
                    break;
                case 26:   // 2082779 (batch 01): glow step
                    L(X("perturb"), "_VdTex");
                    SetVec(mat, "_PxScroll", new Vector4(CX(e, "ptbscal", 1), CX(e, "prtscru", 0), CX(e, "prtscrv", 0), CX(e, "perturb", 0)));
                    SetVec(mat, "_VdStepmin", new Vector4(CX(e, "glowmin", 0), CX(e, "glowmax", 1), 0, 0));
                    SetVec(mat, "_SwColor", CV(e, "glowcol", Vector4.one));
                    SetVec(mat, "_VdAdmult", new Vector4(CX(e, "glowint", 1), CX(e, "opacity", 1), 0, 0));
                    break;
                case 27:   // 958107 / 1010218 (batch 01): perturbed glow step
                    L(X("perturb"), "_VdTex");
                    L(e.Map("emissionMap"), "_EmissionMap");
                    L(X("pulse"), "_MaskTex");
                    SetVec(mat, "_PxScroll", new Vector4((float)e.Const("scrollp", 0, 0), (float)e.Const("scrollp", 1, 0), CX(e, "perturb", 0), 0));
                    SetVec(mat, "_SwColor", CV(e, "glowcol", Vector4.one));
                    if (sub == 1)
                    {
                        SetVec(mat, "_VdStepmin", new Vector4((float)e.Const("step", 0, 0), (float)e.Const("step", 1, 1), 0, 0));
                        SetVec(mat, "_PxPar", CV(e, "glowpul", new Vector4(1, 0, 0, 1)));
                    }
                    break;
            }
            if (vm >= 700) CensusR7VolDecal(ctx, mat, tag, folder, e, vm, sub);   // census r7
        }

        /// The census particle families (100+, GW2Particle.cginc): maps and constants.
        static void CensusParticle(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, ParticleFamily fam)
        {
            if ((int)fam >= 300) { CensusR3Particle(ctx, mat, tag, folder, e, fam); return; }   // census r3 (CastlemistCensusR3.cs)
            MaterialsFile.MapRef X(string role) { MaterialsFile.Extra x = e.ExtraOf(role); return x != null ? x.Map : null; }
            void L(MaterialsFile.MapRef m, string tex) { Layer(ctx, mat, tag, folder, m, tex, null); }
            L(e.Map("baseColor"), "_MainTex");
            SetF(mat, "_FrameBlend", 0f);   // the census families sample t0 once unless they say otherwise
            if ((int)fam >= 500 && (int)fam < 600) { CensusR5Particle(ctx, mat, tag, folder, e, fam); return; }   // census round r5
            if ((int)fam >= 700 && (int)fam < 800) { CensusR7Particle(ctx, mat, tag, folder, e, fam); return; }   // census r7
            switch (fam)
            {
                case ParticleFamily.NrmEdge:   // 3331531 / 1765604 (batch 01)
                    L(e.Map("normal"), "_LayerTex");
                    L(X("mask"), "_MaskTex");
                    SetF(mat, "_PtcSub", e.Amat == 3331531 ? 1f : 0f);
                    SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
                    break;
                case ParticleFamily.DualScroll:   // 1676453 (batch 01)
                    L(X("scroll"), "_LayerTex");
                    break;
                case ParticleFamily.TripleMask:   // 2491268 / 2491269 / 2491360 / 2491361 (batch 02)
                    TripleMaskSetup(ctx, mat, tag, folder, e, "_PtcColor");
                    SetF(mat, "_PtcSub", e.Amat == 2491361 ? 2f : e.Amat == 2491360 ? 3f : 0f);
                    SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
                    SetF(mat, "_SoftFade", CX(e, "depfade", 0) > 0 ? 1f : 0f);
                    SetF(mat, "_DepDist", (float)(CX(e, "depfade", 0) * ctx.UnityScale));
                    break;
                case ParticleFamily.ScrollNoise:   // 2477544 (batch 02)
                    L(X("pmask"), "_LayerTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "dspeed", 0), CX(e, "pscaleu", 1), CX(e, "pspeed", 0), CX(e, "perturb", 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "bright", 1), CX(e, "sspow", 1), CX(e, "son", 0), CX(e, "powc", 1)));
                    SetVec(mat, "_CxC", new Vector4(CX(e, "premult", 1), 0, 0, 0));
                    SetVec(mat, "_PtcGlowA", CV(e, "colorl", Vector4.zero));
                    SetVec(mat, "_PtcGlowB", CV(e, "colorh", Vector4.one));
                    break;
                case ParticleFamily.GlowStep:   // 1997178 / 1998390 (batch 03)
                    L(X("flow"), "_FlowTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "flwscal", 1), CX(e, "flwspd", 0), CX(e, "flwfade", 0), CX(e, "flwmid", 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "step", 0.75), CX(e, "fadepow", 1), CX(e, "diffade", 1), CX(e, "glowpow", 1)));
                    { Vector4 gc = CV(e, "glowclr", Vector4.one); gc.w = CX(e, "glwmult", 1); SetVec(mat, "_CxC", gc); }
                    SetVec(mat, "_PtcColor", CV(e, "color", Vector4.one));
                    SetF(mat, "_SoftFade", CX(e, "dptfade", 17) > 0 ? 1f : 0f);
                    SetF(mat, "_DepDist", (float)(CX(e, "dptfade", 17) * ctx.UnityScale));
                    break;
                case ParticleFamily.MirrorRibbon:   // 958315 (batch 03)
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("mask"), "_MaskTex");
                    L(X("scrollmask"), "_LayerTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "offsetp", 0), CX(e, "scrollp", 0), CX(e, "offsetd", 0), CX(e, "scrolld", 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "pmin", 0), CX(e, "pmax", 0), CX(e, "pmask", 0), CX(e, "premult", 1)));
                    SetVec(mat, "_CxC", new Vector4((float)e.Const("stepcol", 0, 0), (float)e.Const("stepcol", 1, 1), CX(e, "fadedif", 1), 0));
                    SetVec(mat, "_PtcGlowA", CV(e, "colorl", Vector4.one));
                    SetVec(mat, "_PtcGlowB", CV(e, "colorh", Vector4.one));
                    break;
                case ParticleFamily.StepSrc:   // 1764984 (batch 04)
                    L(X("alpha") ?? X("mask"), "_MaskTex");
                    SetF(mat, "_StepMin", CX(e, "step", 0.75));
                    SetF(mat, "_AlphaScale", CX(e, "fadedif", 1));
                    SetVec(mat, "_PtcPert", new Vector4(0, CX(e, "uvscale", 1), 0, 0));
                    SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
                    break;
                case ParticleFamily.MotionBlur:   // 831279 (batch 04)
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("detail"), "_LayerTex");
                    SetVec(mat, "_PtcRot", new Vector4(CX(e, "texausc", 1), CX(e, "texavsc", 1), CX(e, "texau", 0), CX(e, "texav", 0)));
                    SetVec(mat, "_PtcRotB", new Vector4(CX(e, "texbusc", 1), CX(e, "texbvsc", 1), CX(e, "texbu", 0), CX(e, "texbv", 0)));
                    SetVec(mat, "_PtcPertSpeed", new Vector4(CX(e, "ptrbu", 0), CX(e, "ptrbv", 0), 0, 0));
                    SetVec(mat, "_PtcPert", new Vector4(CX(e, "difptrb", 0), CX(e, "mblur", 0), 0, 0));
                    SetVec(mat, "_CxA", CV(e, "texblow", Vector4.zero));
                    SetVec(mat, "_CxB", CV(e, "texbhi", Vector4.one));
                    SetVec(mat, "_PtcGlowA", CV(e, "remaphi", Vector4.one));
                    SetVec(mat, "_PtcGlowB", CV(e, "remaplo", Vector4.zero));
                    SetF(mat, "_StepMin", CX(e, "step", 0.75));
                    SetF(mat, "_AlphaScale", CX(e, "diffade", 1));
                    SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
                    break;
                case ParticleFamily.FlashStrip:   // 2490763 (batch 04)
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("ramp"), "_MaskTex");
                    SetVec(mat, "_PtcPert", new Vector4(CX(e, "perturb", 0), CX(e, "pscale", 1), 0, 0));
                    SetVec(mat, "_PtcRot", new Vector4(CX(e, "flashs", 0), 0, 0, 0));
                    SetF(mat, "_AlphaScale", CX(e, "diffade", 1));
                    break;
                case ParticleFamily.DyePalette:   // batch 07
                    SetF(mat, "_PtcSub", e.Amat == 2350194 ? 0f : e.Amat == 2384300 ? 2f : 1f);
                    SetVec(mat, "_PtcPert", new Vector4(CX(e, "dyesat", 1), CX(e, "addmore", 0), 0, 0));
                    SetVec(mat, "_FireDye", Vector4.one);
                    SetF(mat, "_FrameBlend", e.Amat == 2467490 ? 1f : 0f);
                    ctx.Warnings.Add(tag + ": palette-dye sprite: the dye palette texel (dyedot) is a runtime composite, drawn white (UNPROVEN)");
                    break;
                case ParticleFamily.FlowRampEdge:   // 1766541 (batch 11)
                    L(X("flow"), "_FlowTex");
                    L(X("ramp"), "_RampTex");
                    L(X("edge") ?? X("mask"), "_MaskTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "flowspd", 0), CX(e, "flow", 0), CX(e, "pedge", 0), CX(e, "colorsp", 0)));
                    break;
                case ParticleFamily.PaletteGlow:   // 2127072 (0) / 2179217 (1) (batch 11)
                    SetF(mat, "_PtcSub", e.Amat == 2179217 ? 1f : 0f);
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("mask"), "_MaskTex");
                    L(X("alpha") ?? X("diffuse"), "_VdTex");
                    L(X("glow"), "_SwB");
                    SetVec(mat, "_CxA", CV(e, "uvsstg", new Vector4(0, 0, 1, 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "masptrb", 0), CX(e, "difptrb", 0), CX(e, "glofade", 1), CX(e, "diffade", 1)));
                    SetVec(mat, "_CxC", new Vector4(CX(e, "msmin", 0), CX(e, "msmax", 1), CX(e, "stepmin", 0), CX(e, "stepmax", 1)));
                    SetVec(mat, "_CxD", new Vector4(CX(e, "dyemin", 0), CX(e, "dyemax", 1), CX(e, "dyemine", 0), CX(e, "dyemaxe", 1)));
                    SetVec(mat, "_CxE", CV(e, "highcol", Vector4.zero));
                    SetVec(mat, "_CxF", new Vector4(CX(e, "nglowin", 0), 0, 0, 0));
                    CensusPalettes(mat, e, "_FireDye", "_CxG");
                    break;
                case ParticleFamily.FlowFacing:   // 1764872 (batch 13)
                    L(X("flow"), "_FlowTex");
                    L(X("mask"), "_MaskTex");
                    SetVec(mat, "_CxA", CV(e, "flow", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxB", CV(e, "difuv", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxC", CV(e, "endcl", Vector4.one));
                    SetVec(mat, "_CxD", CV(e, "dotfal", new Vector4(0, 1, 0, 1)));
                    SetVec(mat, "_CxE", new Vector4(CX(e, "flowamt", 0), 0, 0, 0));
                    break;
                case ParticleFamily.PalGlowSprite:   // 2127069 (batch 14)
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("mask"), "_MaskTex");
                    L(X("noise"), "_VdTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "perturb", 0), CX(e, "ptrbu", 0), CX(e, "ptrbv", 0), CX(e, "nintens", 1)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "mskscal", 1), CX(e, "mskuspd", 0), CX(e, "mskvspd", 0), 0));
                    CensusPalettes(mat, e, "_FireDye", null);
                    break;
                case ParticleFamily.DyeInvStep:   // 2332252 (batch 15)
                    L(X("mask"), "_MaskTex");
                    L(DyeMaskMap(e), "_SwB");
                    SetF(mat, "_StepMin", CX(e, "stepmin", 0.75));
                    CensusDyeRows(mat, e, "hsmnt", 4);
                    break;
                case ParticleFamily.DyeNoiseMask:   // 2570984 (batch 15)
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("diffuseb") ?? X("color"), "_LayerTex");
                    L(DyeMaskMap(e), "_SwB");
                    L(X("noise"), "_VdTex");
                    L(X("mask"), "_MaskTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "ptrbu", 0), CX(e, "ptrbv", 0), CX(e, "perturb", 0), CX(e, "nintens", 1)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "mskscal", 1), CX(e, "mskuspd", 0), CX(e, "mskvspd", 0), CX(e, "modx", 1)));
                    CensusDyeRows(mat, e, "hsmnt", 4);
                    break;
                case ParticleFamily.FlipFlowDye:   // 3780649 (batch 15)
                    L(X("flow"), "_FlowTex");
                    L(DyeMaskMap(e), "_SwB");
                    SetVec(mat, "_CxA", CV(e, "uvmvspd", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxB", CV(e, "flowspe", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxC", CV(e, "uv", Vector4.zero));
                    SetColor(mat, "_FlowStart", (Color)CV(e, "startcl", Vector4.one));
                    SetColor(mat, "_FlowEnd", (Color)CV(e, "endcl", Vector4.one));
                    CensusDyeRows(mat, e, "hsmnt", 4);
                    break;
                case ParticleFamily.DepthRamp:   // 55602 (batch 02): the sprite is maindiffuse, the ramp the baseColor
                    L(X("maindiffuse"), "_MainTex");
                    L(e.Map("baseColor"), "_LayerTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "deppow", 1), CX(e, "brtmult", 1), 0, 0));
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", (float)(CX(e, "dpdis", 17) * ctx.UnityScale));
                    break;
            }
        }

        /// Census options on the existing particle families (variants: batch_NN.md).
        static void CensusParticleTweaks(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, ParticleFamily fam)
        {
            CensusR5ParticleTweaks(ctx, mat, tag, folder, e, fam);   // census round r5 (CastlemistCensusR5.cs)
            CensusR7ParticleTweaks(ctx, mat, tag, folder, e, fam);   // census r7
            MaterialsFile.MapRef X(string role) { MaterialsFile.Extra x = e.ExtraOf(role); return x != null ? x.Map : null; }
            switch (e.Amat)
            {
                case 59070:     // batch 02: soft x ahlphaf (inside the coverage), no depth fade
                    SetF(mat, "_AlphaScale", CX(e, "ahlphaf", 1));
                    break;
                case 2503038:   // batch 02: perturbed glow + tileoff + an alpha tile (edgemask, t4)
                    SetF(mat, "_PtcSub", 1f);
                    SetVec(mat, "_PtcRotUV", CV(e, "tileoff", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_PtcRotB", CV(e, "alptile", new Vector4(1, 1, 0, 0)));
                    Layer(ctx, mat, tag, folder, X("edgemask"), "_AddTex", null);
                    break;
                case 3670553:   // batch 02: family 72 + a flow-warped uv and lerp(X, modx X Y, envamt)
                    SetF(mat, "_PtcSub", 2f);
                    SetVec(mat, "_CxA", CV(e, "flowtil", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxB", new Vector4((float)e.Const("flowamt", 0, 0), (float)e.Const("flowamt", 1, 0), CX(e, "uscroll", 0), CX(e, "modx", 1)));
                    SetVec(mat, "_PtcRot", CV(e, "bouncrg", new Vector4(0, 1, 1, 1)));
                    break;
                case 1764926: case 2502842: case 849209: case 1762755: case 2478139: case 1761757: case 2198974:
                    // batch 03: family 5 without the uv1 phase, colorl / colorh with colorp (_PtcSub 1-4: see GW2Particle.cginc)
                    SetF(mat, "_PtcSoftPert", 1f);
                    SetColor(mat, "_FlowEnd", (Color)CV(e, "colorl", Vector4.one));
                    SetColor(mat, "_FlowStart", (Color)CV(e, e.Amat == 2198974 ? "coltint" : "colorh", Vector4.one));
                    SetVec(mat, "_FlowStep", new Vector4((float)e.Const("colorl", 3, 0), (float)e.Const("colorh", 3, 1), CX(e, "colorp", 1), CX(e, "premult", 1)));
                    SetF(mat, "_PtcSub", e.Amat == 1762755 ? 2f : e.Amat == 1761757 ? 3f : e.Amat == 2198974 ? 4f : 1f);
                    if (e.Amat == 1761757)
                    {
                        Layer(ctx, mat, tag, folder, X("noise"), "_MaskTex", null);
                        SetVec(mat, "_CxA", new Vector4(CX(e, "flown", 0), CX(e, "scalen", 1), CX(e, "glowpow", 1), CX(e, "glow", 1)));
                    }
                    if (e.Amat == 2198974)
                    {
                        Layer(ctx, mat, tag, folder, X("ramp"), "_LayerTex", null);
                        SetF(mat, "_AlphaScale", CX(e, "diffade", 1));
                        SetF(mat, "_AlphaPremultiply", 1f);   // the no-discard path; o is rebuilt by _PtcSub 4
                    }
                    if (e.Amat != 849209 && e.Amat != 2502842 && e.Amat != 2478139) SetF(mat, "_AdditiveFog", 1f);
                    else SetF(mat, "_AdditiveFog", 0f);   // fog to the colour (6825643c / 2478139)
                    break;
                case 2476500: case 904569: case 1009892:
                    // batch 04: family 5 without the uv1 phase; the colour lerp by |vc.r| / |vc.a|^powclr (_PtcSub 5 / 6; 6 premultiplied, alpha 0)
                    SetF(mat, "_PtcSoftPert", 1f);
                    SetF(mat, "_PtcSub", e.Amat == 1009892 ? 6f : 5f);
                    SetVec(mat, "_FlowStep", new Vector4(0, 1, CX(e, "powclr", 1), 0));
                    if (e.Amat == 1009892) SetF(mat, "_AlphaPremultiply", 1f);
                    break;
                case 1938259: SetF(mat, "_AdditiveFog", 1f); break;
                case 1761522: case 1861862:
                    // batch 10: = 6825643c (batch 03, _PtcSub 1): no uv1 phase, colorl / colorh with colorp; 1861862 dye not ported
                    SetF(mat, "_PtcSoftPert", 1f);
                    SetF(mat, "_PtcSub", 1f);
                    SetColor(mat, "_FlowEnd", (Color)CV(e, "colorl", Vector4.one));
                    SetColor(mat, "_FlowStart", (Color)CV(e, "colorh", Vector4.one));
                    SetVec(mat, "_FlowStep", new Vector4((float)e.Const("colorl", 3, 0), (float)e.Const("colorh", 3, 1), CX(e, "colorp", 1), 0));
                    break;
                case 3024504: SetF(mat, "_PtcStraight", 1f); SetF(mat, "_PtcFadeVcR", 0f); break;   // batch 07: = 52696 (+ addcol, not ported)
                case 234797: SetF(mat, "_PtcVcColour", 1f); SetF(mat, "_PtcFadeVcR", 0f); break;   // batch 07: mode 11 x 2 vc, no vc.r (UNPROVEN that mode 11 reads them)
                case 55700: SetF(mat, "_PtcBright", CX(e, "intense", 1)); break;   // batch 06: = 46460 x intense
                case 1977901: SetVec(mat, "_PtcPertSpeed", Vector4.zero); break;   // batch 05: = 1938409, the scroll in the VS (not ported)
                case 3670559: case 3670593:
                    // batch 05: family 72 _PtcSub 1 (the normal-mapped env); t2 "normal" raw, t1 heightb, the cube cubemaps[0]
                    SetF(mat, "_PtcSub", 1f);
                    Layer(ctx, mat, tag, folder, X("normal"), "_BumpMap", null);
                    Layer(ctx, mat, tag, folder, X("heightb") ?? X("height"), "_LayerTex", null);
                    SetVec(mat, "_CxA", CV(e, "uvscrol", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "nrmamt", 1), CX(e, "modx", 1), CX(e, "envamt", 0), 0));
                    break;
                case 43014:   // batch 05: family 10 straight, faded by vc.r, x fadedif, AlphaRef, no soft
                    SetF(mat, "_PtcStraight", 1f);
                    SetF(mat, "_PtcFadeVcR", 1f);
                    SetF(mat, "_PtcVcColour", 0f);
                    SetF(mat, "_AlphaScale", CX(e, "fadedif", 1));
                    SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
                    break;   // batch 04: = 958020, fogged to black
                case 1111966: case 1009506:
                    // batch 04: family 1 _PtcSoftPert 5 / 4
                    SetF(mat, "_PtcSoftPert", e.Amat == 1111966 ? 5f : 4f);
                    Layer(ctx, mat, tag, folder, X("perturb") ?? e.Map("distortion"), "_PerturbTex", null);
                    Layer(ctx, mat, tag, folder, X("mask"), "_MaskTex", null);
                    SetVec(mat, "_PtcPert", new Vector4(CX(e, "perturb", 0), 0, (float)e.Const("maskscl", 0, 1), (float)e.Const("maskscl", 1, 1)));
                    SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("pscroll", 0, 0), (float)e.Const("pscroll", 1, 0), (float)e.Const("pscale", 0, 1), (float)e.Const("pscale", 1, 1)));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case 1762901: SetF(mat, "_PtcFadeVcR", 0f); SetF(mat, "_PtcVcColour", 1f); break;   // batch 04: = 56023, soft over dfade
                case 543181: SetVec(mat, "_PtcPertSpeed", Vector4.zero); break;                       // batch 04: 1938409 unscrolled (uv1 UNPROVEN)
                case 2490994:   // batch 01: Fade x lerp(cutout, 1, ramp.r), vc without the x 2, no soft (NoSoftFadeAmats)
                    SetF(mat, "_PtcSub", 1f);
                    SetF(mat, "_PtcVcColour", 2f);
                    Layer(ctx, mat, tag, folder, X("cutout"), "_LayerTex", null);
                    Layer(ctx, mat, tag, folder, X("ramp"), "_AddTex", null);
                    SetF(mat, "_FrameBlend", 0f);
                    break;
            }
            CensusPtcPhase2(ctx, mat, tag, folder, e, fam);
        }

        // ---- census batches 11-15 (ps read 2026-11-07; amat_census/integrate_phase2.md). None of these AMATs is in an export yet:
        //      the texture roles below are the specs' guesses (UNPROVEN until a materials.json shows them).

        /// The dye mask extra (role names UNPROVEN: the specs name the sampler slot only).
        static MaterialsFile.MapRef DyeMaskMap(MaterialsFile.MaterialEntry e)
        {
            foreach (string r in new[] { "dyemask", "dyemsk", "dye", "dyemap" })
            {
                MaterialsFile.Extra x = e.ExtraOf(r);
                if (x != null) return x.Map;
            }
            return null;
        }

        /// GW2's shader-dye rows <prefix>a..n -> _Dye1R.._Dye4B (raw, by name: the weighted groups' cbuffer is transposed); channels past
        /// @p channels (hsgldr: 2) and missing rows are the identity, which makes every dye form a no-op.
        /// Census merge 2026-11-08: the same binding as round r4's R4DyeRows (CastlemistCensusR4.cs), which it forwards to.
        static void CensusDyeRows(Material mat, MaterialsFile.MaterialEntry e, string prefix, int channels)
        {
            R4DyeRows(mat, e, prefix, channels);
        }

        /// The dye palette texels (GW2 reads its runtime dye texture at dyedot / dyedotb): white stand-ins, with the shaders' authoring
        /// override lerp(P, testdya / testdyb, testdye) folded in (testdye 0 in shipping data, UNPROVEN).
        static void CensusPalettes(Material mat, MaterialsFile.MaterialEntry e, string a, string b)
        {
            float td = CX(e, "testdye", 0);
            Vector4 w = Vector4.one;
            if (a != null) SetVec(mat, a, Vector4.Lerp(w, CV(e, "testdya", Vector4.one), td));
            if (b != null) SetVec(mat, b, Vector4.Lerp(w, CV(e, "testdyb", Vector4.one), td));
        }

        /// The particle dye (GW2Particle CM_PtcDye): AMAT -> (_PtcDye form, _PtcDyeLum k, row prefix). 1 sequential, 2 weighted, 3 constant
        /// dyechan weights (hsgldr rows), 4 x the palette.
        static readonly Dictionary<long, (int form, float lum, string rows)> CensusPtcDyeTab = new Dictionary<long, (int, float, string)>
        {
            // batch 12
            { 2472088, (2, 0, "hsmnt") },
            // batch 13
            { 1861654, (1, 4, "hsmnt") }, { 2212563, (1, 4, "hsmnt") }, { 2056070, (1, 4, "hsmnt") }, { 2109997, (1, 4, "hsmnt") },
            { 2453946, (2, 4, "hsmnt") }, { 2236621, (3, 0, "hsgldr") },
            // batch 14 (family 5)
            { 2162656, (1, 4, "hsmnt") }, { 2247310, (1, 0, "hsmnt") }, { 2406930, (2, 4, "hsmnt") }, { 2056109, (1, 0, "hsmnt") },
            { 2069819, (1, 0, "hsmnt") }, { 2063390, (1, 0, "hsarmr") }, { 2083335, (1, 0, "hsgldr") }, { 1861863, (1, 0, "hsmnt") },
            { 2127752, (1, 0, "hsmnt") }, { 1861726, (1, 0, "hsmnt") }, { 2270280, (2, 0, "hsmnt") }, { 2659963, (2, 4, "hsmnt") },
            { 2190875, (2, 0, "hsmnt") }, { 2237203, (1, 0, "hsmnt") },
            // batch 15
            { 2069688, (1, 0, "hsmnt") }, { 2332253, (2, 0, "hsmnt") }, { 1861766, (1, 4, "hsarmr") }, { 2161906, (1, 4, "hsgldr") },
            { 2236497, (2, 4, "hsmnt") }, { 2286642, (2, 4, "hsmnt") }, { 1861601, (1, 4, "hsmnt") }, { 1876404, (1, 4, "hsmnt") },
            { 1876122, (1, 0, "hsmnt") }, { 1861600, (1, 4, "hsmnt") }, { 2247616, (1, 20, "hsmnt") }, { 2659965, (2, 0, "hsmnt") },
            { 1875132, (1, 0, "hsmnt") }, { 2099251, (4, 4, "hsmnt") }, { 1932565, (4, 0, "hsmnt") }, { 1913772, (1, 4, "hsmnt") },
            { 1862572, (1, 0, "hsmnt") }, { 2286641, (2, 0, "hsmnt") },
            // census merge 2026-11-08 (integrate_merge.md): the other rounds' particle dyes on families 1-5 / 123 (shared:dye-forms):
            // r5 602a / 0dfd (family 4), 214b (MotionBlur, mask t3); r6 86e8 / b495 (family 4), faeb (family 1); r8 a9ba (family 4, no
            // mask tap), 6240 (MotionBlur): _PtcDye 3 on the hsgldr rows
            { 1861725, (1, 0, "hsmnt") }, { 2237140, (2, 0, "hsmnt") }, { 2037851, (1, 0, "hsmnt") },
            { 1862456, (1, 0, "hsmnt") }, { 3107322, (1, 0, "hsmnt") }, { 1875415, (1, 0, "hsmnt") },
            { 1766916, (3, 0, "hsgldr") }, { 2236618, (3, 0, "hsgldr") },
            // census phase 3 (integrate_merge.md "Shared bodies, phase 3"): the families that had no _PtcDye call. Family 62 (r6 5512 / 93e9,
            // r8 6a6a: on the final colour; 93e9 with the dp3 rows), 600 (r6 b1ec: SEQ on x, its own lum 6), 601 (r6 3562 / 6c95: SUM, its
            // own lum 4 of x), 16 (r3 08b8: the base tap), family 1 (r3 a4ae), family 4 (r8 d471 + the gate)
            { 2179522, (1, 0, "hsmnt") }, { 1875571, (1, 0, "hsmnt") }, { 2140537, (3, 0, "hsgldr") },
            { 1861861, (1, 0, "hsmnt") }, { 2659982, (2, 0, "hsmnt") }, { 3441915, (2, 0, "hsmnt") },
            { 2343638, (2, 0, "hsmnt") }, { 1932990, (1, 6, "hsmnt") }, { 2163045, (3, 0, "hsgldr") },
            // r8's R8DyeDeferred sites (families 800/10, 800/20: SEQ2 hsgldr, mask t1; 803 2185833: dyechan); their lum4 is r8's own code
            { 2083334, (1, 0, "hsgldr") }, { 2190884, (1, 0, "hsgldr") }, { 2083333, (1, 0, "hsgldr") }, { 2140535, (1, 0, "hsgldr") },
            { 1862117, (1, 0, "hsgldr") }, { 1766915, (1, 0, "hsgldr") }, { 1862146, (1, 0, "hsgldr") }, { 2010185, (1, 0, "hsgldr") },
            { 2185833, (3, 0, "hsgldr") },
        };

        static void CensusPtcPhase2(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, ParticleFamily fam)
        {
            MaterialsFile.MapRef X(string role) { MaterialsFile.Extra x = e.ExtraOf(role); return x != null ? x.Map : null; }
            void L(MaterialsFile.MapRef m, string tex) { Layer(ctx, mat, tag, folder, m, tex, null); }
            SetVec(mat, "_R9PtcDye", Vector4.zero);   // census phase 3: re-imports in place start off
            if (e.Amat == 2179522) SetVec(mat, "_R9PtcDye", new Vector4(1, 0, 0, 0));   // batch 38 93e9: the dp3 rows
            if (e.Amat == 2163045) SetVec(mat, "_R9PtcDye", new Vector4(0, 1, CX(e, "dfdssmn", 0), CX(e, "dfdssmx", 1)));   // batch 51 d471's gate
            if (CensusPtcDyeTab.TryGetValue(e.Amat, out var dy))
            {
                SetF(mat, "_PtcDye", dy.form);
                SetF(mat, "_PtcDyeLum", dy.lum);
                CensusDyeRows(mat, e, dy.rows, dy.rows == "hsgldr" ? 2 : 4);
                if (dy.form == 3) SetVec(mat, "_PtcDyeK", new Vector4(CX(e, "dyechan", 0), (float)e.Const(CN(e, "dyechan"), 1, 0), 0, 0));
                if (dy.form == 4) CensusPalettes(mat, e, "_FireDye", null);
                // the mask: the sprite texel (family 32: 2069688 / 2332253), else the dyemask extra in _SwB at uv0
                bool spriteMask = fam == ParticleFamily.RadialGlow;
                SetF(mat, "_PtcDyeMask", spriteMask ? 1f : 0f);
                if (spriteMask) L(e.Map("baseColor"), "_MainTex");
                else if (dy.form < 3) L(DyeMaskMap(e), "_SwB");
            }
            switch (e.Amat)
            {
                // ---- batch 11
                case 1699090: case 1699089:
                    break;   // 882183 / 1053007 + a day / night fade (ntfade, dayfade x TimeOfDay) and 1699090's palette end colour: not ported
                // ---- batch 12
                case 1709899: SetF(mat, "_PtcSub", 1f); CensusPalettes(mat, e, "_FireDye", null); break;   // family 31 x normalize(palette)
                case 591286: SetF(mat, "_PtcNoFog", 1f); break;                                              // 20760, unfogged
                case 1998167: SetF(mat, "_PtcSub", 1f); break;                                               // the 2x multiply on vc
                case 2432931: SetF(mat, "_PtcVcColour", 2f); break;                                          // 20760 x vc, no x 2
                case 2671673:   // family 3 + the palette step (dyesat _PtcPert.y)
                    SetF(mat, "_PtcSub", 3f);
                    SetVec(mat, "_PtcPert", new Vector4(0, CX(e, "dyesat", 1), 0, 0));
                    CensusPalettes(mat, e, "_FireDye", null);
                    break;
                // ---- batch 13
                case 2351651:   // 1710790 with diffade after the colour step, on the rgb too
                    SetF(mat, "_PtcOpacityPost", Mathf.Max(CX(e, "diffade", 1), 1e-4f));
                    SetF(mat, "_PtcFlowDiffade", 1f);
                    break;
                case 2591870: case 2413052:   // 2490884 / 1938409's tap unscrolled; GW2's base tap at uv1 read as uv0 (the emitter's flag decides); 2591870's fogamt not ported
                    SetF(mat, "_PtcSoftPert", 1f);
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    SetVec(mat, "_PtcPert", new Vector4(CX(e, "perturb", 0), 0, 0, 0));
                    SetVec(mat, "_PtcPertSpeed", Vector4.zero);
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case 1861654: case 2212563: SetF(mat, "_PtcSub", 1f); break;   // the dye on 2 A0 T vc, x A0, x 57320's height fade
                case 2056070: SetF(mat, "_PtcSub", 2f); break;                 // the dye on the premultiplied colour
                case 2109997:   // 1938409's tap + the dye + the A^2 alpha
                    SetF(mat, "_PtcSub", 4f);
                    SetF(mat, "_PtcSoftPert", 1f);
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    SetVec(mat, "_PtcPert", new Vector4(CX(e, "perturb", 0), 0, 0, 0));
                    SetVec(mat, "_PtcPertSpeed", new Vector4(CX(e, "pspedu", 0), CX(e, "pspedv", 0), 0, 0));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case 2453946: SetF(mat, "_AlphaScale", CX(e, "diffade", 1)); SetF(mat, "_PtcBright", CX(e, "diffade", 1)); break;   // diffade on a and rgb
                case 2261256: SetF(mat, "_PtcStraight", 1f); SetF(mat, "_AdditiveFog", 0f); break;   // straight, a x T.r, fog to colour
                case 1765582:   // 53260 + one perturbed tap: difptrb = (scale, scroll u, scroll v, strength)
                    SetF(mat, "_PtcSoftPert", 1f);
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("difptrb", 3, 0), (float)e.Const("difptrb", 0, 1), 0, 0));
                    SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("difptrb", 1, 0), (float)e.Const("difptrb", 2, 0), 0, 0));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case 3601632: SetF(mat, "_PtcStraight", 1f); SetF(mat, "_AlphaScale", 1f); break;   // = 3672407 without diffade
                case 2009932: SetF(mat, "_PtcBright", 2f); break;                                    // 1053007 x 4 (its normalised palette: white)
                case 2074597: case 2289818: case 2384299: case 2179208:   // family 32 + the palette glow (2179208 = 2289818's form, batch 14)
                    SetF(mat, "_PtcSub", e.Amat == 2074597 ? 1f : e.Amat == 2384299 ? 3f : 2f);
                    SetVec(mat, "_PtcPert", new Vector4(CX(e, "gradpwr", 1), CX(e, "ovbrt", 0), CX(e, "dyemin", 0), CX(e, "dyemax", 1)));
                    SetVec(mat, "_PtcMlt", new Vector4(1, CX(e, "dyesat", 1), 0, 0));
                    CensusPalettes(mat, e, "_FireDye", null);
                    SetVec(mat, "_PtcGlowA", Vector4.one);   // the second palette texel (dyedotb): white stand-in
                    break;
                case 2161976: case 2348214: case 3567192:   // family 5's flow with the palette colour (B13-P0 / P1 / P2): dyesat, dyeadd
                    SetF(mat, "_PtcSub", e.Amat == 2161976 ? 8f : e.Amat == 2348214 ? 9f : 10f);
                    SetVec(mat, "_FlowStep", new Vector4(0, 1, CX(e, "dyesat", 1), CX(e, "dyeadd", 0)));
                    if (e.Amat != 2161976) SetF(mat, "_AlphaPremultiply", 1f);
                    CensusPalettes(mat, e, "_FireDye", null);
                    break;
                case 2236621:   // = 2476500 (5937: no phase, C = lerp(startcl, endcl, |vc.r|^powclr)) + the constant two-channel dye
                    SetF(mat, "_PtcSoftPert", 1f);
                    SetF(mat, "_PtcSub", 5f);
                    SetVec(mat, "_FlowStep", new Vector4(0, 1, CX(e, "powclr", 1), 0));
                    break;
                case 2306243: case 2179206:   // b07-DyePalette + vc.g / vc.b weights (mode 3), straight; ovrbrt _PtcPert.z
                    SetF(mat, "_PtcSub", 3f);
                    SetVec(mat, "_PtcPert", new Vector4(CX(e, "dyesat", 1), CX(e, "addmore", 0), CX(e, "ovrbrt", 0), 0));
                    if (e.Amat == 2306243) SetF(mat, "_AdditiveFog", 1f);
                    break;
                // ---- batch 14 (family 5)
                case 2162656: case 2247310: case 2406930:   // the dye-over: lerp(dyed, 4 lum(dyed) T lerp(oendcl, ostarcl, w), dyeove)
                    SetF(mat, "_PtcDyeOver", 1f);
                    SetF(mat, "_PtcDyeLumSrc", 1f);
                    SetVec(mat, "_CxB", CV(e, "ostarcl", Vector4.one));
                    SetVec(mat, "_CxC", CV(e, "oendcl", Vector4.one));
                    SetVec(mat, "_CxD", new Vector4(CX(e, "dyeove", 0), 0, 0, 0));
                    break;
                case 2037943: case 2037980:   // 1998428 route, a0 x opacity, the far fade (1: rgb; 2: alpha, unfogged)
                    SetF(mat, "_PtcSoftPert", 1f);
                    SetF(mat, "_AlphaScale", CX(e, "opacity", 1));
                    SetVec(mat, "_PtcFarFade", new Vector4(e.Amat == 2037943 ? 1 : 2, 100 * CX(e, "neardis", 0), 100 * CX(e, "fardist", 1), 0));
                    if (e.Amat == 2037980) SetF(mat, "_PtcNoFog", 1f);
                    break;
                case 2056109:   // 2759298's alpha + the dye on C; the time-of-day fade (fdinsrt .. fdoutnd) not ported (shown always)
                    SetF(mat, "_AlphaPremultiply", 3f);
                    SetF(mat, "_PtcDyeTarget", 1f);
                    break;
                case 2069819: case 1861726:   // 5937 (no phase, powclr colour) + the dye; 2069819's fresnel fade not ported (sprites: N.V ~ 1)
                    SetF(mat, "_PtcSoftPert", 1f);
                    SetF(mat, "_PtcSub", 5f);
                    SetVec(mat, "_FlowStep", new Vector4(0, 1, CX(e, "powclr", 1), 0));
                    break;
                case 2063390: SetF(mat, "_PtcDyeTarget", 1f); break;   // 1710790, rgb = 2 T dye(C) (rows hsarmr)
                case 2083335: SetF(mat, "_PtcSoftPert", 1f); break;    // 1998428 + the two-channel hsgldr dye (mask rg)
                case 2659963: SetF(mat, "_PtcSoftPert", 1f); SetF(mat, "_PtcDyeTarget", 1f); SetF(mat, "_PtcDyeLumSrc", 1f); break;
                case 2127752: case 2270280: case 2237203: case 2245377:   // 5937 + the premultiplied outputs (_PtcFlowOut)
                    SetF(mat, "_PtcSoftPert", 1f);
                    SetF(mat, "_PtcSub", 5f);
                    SetVec(mat, "_FlowStep", new Vector4(0, 1, CX(e, "powclr", 1), 0));
                    SetF(mat, "_PtcFlowOut", e.Amat == 2237203 ? 2f : 1f);
                    break;
                case 2124603: SetF(mat, "_AlphaPremultiply", 4f); SetF(mat, "_PtcOpacityPost", Mathf.Max(CX(e, "opacity", 1), 1e-4f)); break;
                case 1765661: SetF(mat, "_PtcOpacityPost", Mathf.Max(CX(e, "opacity", 1), 1e-4f)); break;
                case 3698986: case 3699260:   // 882183 x 4 ovrb; 3699260 x the screen tile (zotile, the tile in _MaskTex)
                    SetF(mat, "_PtcBright", 2 * CX(e, "ovrb", 1));
                    if (e.Amat == 3699260)
                    {
                        SetF(mat, "_PtcScreenTile", Mathf.Max(CX(e, "zotile", 1), 1e-4f));
                        L(X("tile") ?? X("screen") ?? X("background"), "_MaskTex");
                    }
                    break;
                case 1894864:   // 5937 straight with 7c84's colour (lerp(endcl, startcl, |vc.a|^powclr))
                    SetF(mat, "_PtcSoftPert", 1f);
                    SetF(mat, "_PtcSub", 7f);
                    SetVec(mat, "_FlowStep", new Vector4(0, 1, CX(e, "powclr", 1), 0));
                    break;
                case 1998251: SetF(mat, "_PtcSoftPert", 1f); SetF(mat, "_PtcNoFog", 1f); break;
                case 1716529: SetF(mat, "_AlphaPremultiply", 3f); break;
                case 3423453: SetF(mat, "_PtcNoFog", 1f); break;
                // ---- batch 15
                case 797687: SetF(mat, "_PtcSoftPert", 1f); break;   // family 50 without the uv1 phase
                case 1763125:   // 2591650 route + the ramp colour
                    SetF(mat, "_PtcSoftPert", 1f);
                    SetF(mat, "_PtcFlowRamp", 1f);
                    L(X("ramp"), "_RampTex");
                    break;
                case 3800140: SetF(mat, "_PtcBright", Mathf.Clamp01(1 - CX(e, "stepout", 0))); break;
                case 2069688: SetF(mat, "_PtcSub", 4f); break;   // the dyed radial glow, alpha A (2332253: A^2)
                case 2161906: SetF(mat, "_PtcSub", 1f); break;   // rgb x soft only
                case 2247616: SetF(mat, "_PtcSub", 2f); break;   // vc.a in the dye's input, rgb x soft only
                case 1876404: SetF(mat, "_AlphaScale", CX(e, "opacity", 1)); break;   // its alpha T.a opacity^2 soft (no vc.a) not ported: x opacity once
                case 53784: SetVec(mat, "_PtcLitK", new Vector4(8, 1, 0.25f, 0)); break;   // 72966 with ambint 1 / minint 0.25 literals
            }
        }

        /// The census mesh effects: AMAT -> _CxMode (GW2Core.cginc, _UseCensusFx).
        static readonly Dictionary<long, int> CensusFxMode = new Dictionary<long, int>
        {
            { 1764157, 1 }, { 55603, 2 },   // batch 01
            { 2491268, 3 }, { 2491269, 3 }, { 2592544, 3 }, { 3331714, 3 }, { 1764041, 4 }, { 1764087, 5 }, { 1763210, 6 }, { 977534, 7 },
            { 3331581, 8 }, { 53574, 9 }, { 991148, 10 },   // batch 02
            { 1728690, 11 }, { 2075356, 12 }, { 2245550, 13 }, { 2082766, 14 }, { 3671404, 15 }, { 3658843, 15 }, { 2490754, 16 },
            { 1763022, 17 }, { 54332, 18 }, { 54723, 19 }, { 959700, 20 }, { 959294, 21 }, { 2477573, 22 }, { 1765259, 23 },   // batch 03
            { 1009476, 24 }, { 543090, 25 }, { 959278, 26 }, { 2999483, 27 }, { 54545, 28 }, { 54330, 29 },   // batch 04
            { 53312, 30 },   // batch 06
            // batches 11-15 (integrate_phase2.md)
            { 959534, 31 }, { 3790450, 32 }, { 3769745, 33 }, { 3769759, 33 }, { 2127967, 34 }, { 2191510, 35 }, { 2109677, 36 },
            { 2485852, 37 }, { 2672317, 37 }, { 2293356, 38 },   // batch 11
            { 2412338, 39 }, { 2485593, 39 }, { 2384301, 39 }, { 2179209, 40 }, { 1862155, 41 }, { 3708480, 41 }, { 1862147, 41 },
            { 1423504, 42 }, { 1485014, 43 }, { 2037941, 44 }, { 2044242, 44 }, { 2013064, 48 },   // batch 12
            { 2037972, 44 }, { 2149780, 45 }, { 2063389, 45 }, { 2245549, 46 }, { 3367772, 47 },   // batch 13
            { 2117074, 48 }, { 2013041, 48 },   // batch 14
            { 2179323, 40 },   // batch 15
        };

        /// The census mesh modes' sub-variants (_VdSub) for batches 11-15.
        static readonly Dictionary<long, int> CensusFxSub = new Dictionary<long, int>
        {
            { 3769759, 1 }, { 2672317, 1 }, { 2485593, 1 }, { 2384301, 2 }, { 2179209, 1 }, { 3708480, 1 }, { 1862147, 2 },
            { 2044242, 1 }, { 2037972, 2 }, { 2063389, 1 }, { 2013041, 1 }, { 2013064, 2 },
        };

        /// The census AMATs on the Fresnel block (FresnelMode): batch 03 2199082 (4 + tint); batch 04 the generic perturbed mode 5 and options.
        static readonly Dictionary<long, int> CensusFrMode = new Dictionary<long, int>
        {
            { 2199082, 4 },
            { 2038683, 3 }, { 2592192, 3 }, { 1761524, 1 }, { 1009949, 1 },
            { 534593, 5 }, { 977961, 5 }, { 1691905, 5 }, { 1010352, 5 }, { 3672032, 5 }, { 1070404, 5 }, { 1677209, 5 }, { 500478, 5 },
            { 2332596, 3 },   // batch 12: = 2592192
            { 2306724, 5 }, { 2485533, 5 }, { 2270370, 5 }, { 2038347, 5 }, { 2343681, 5 }, { 2351650, 5 },   // batch 13
        };

        static void CensusFresnelOpts(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, int mode)
        {
            Vector4 opts = Vector4.zero, tint = Vector4.one;
            Vector4 Twice(string n) { Vector4 c = CV(e, n, new Vector4(0.5f, 0.5f, 0.5f, 1)); return new Vector4(2 * c.x, 2 * c.y, 2 * c.z, c.w); }
            SetF(mat, "_UseDye", 0f);
            void Dye()
            {
                // batch 13: the weighted hsmnt dye on mode 5's colour, the mask at the base UV (role UNPROVEN)
                SetF(mat, "_UseDye", 1f);
                Layer(ctx, mat, tag, folder, DyeMaskMap(e) ?? e.ExtraOf("mask")?.Map, "_DyeMask", null);
                SetF(mat, "_DyeMaskUV", mat.GetFloat("_FrBaseUV"));
                CensusDyeRows(mat, e, "hsmnt", 4);
            }
            switch (e.Amat)
            {
                case 2332596: goto case 2592192;   // batch 12: = 2592192 without fogamt (not ported anyway)
                case 2343681: case 2351650: opts = new Vector4(1, 1, 0, 0); break;   // batch 13: = 534593 (2351650 without a ramp: white)
                case 2038347: opts = new Vector4(1, 0, 0, 0); break;                 // batch 13: = 1691905 without a ramp, alpha 0 (One / One)
                case 2270370: case 2306724:
                    // batch 13: 534593 without a ramp + the dye, x (1 + intens); 2306724's fresnel power (fresnel, frespow) not ported
                    opts = new Vector4(1, 1, 0, 0);
                    float it = 1 + CX(e, "intens", 0);
                    tint = new Vector4(it, it, it, 1);
                    Dye();
                    break;
                case 2485533:
                    // batch 13: 3672032's setup, straight + clip (fog to colour), + the dye on 2 T modxcol
                    opts = new Vector4(1, 0, 1, 1);
                    tint = Twice("modxcol");
                    Layer(ctx, mat, tag, folder, e.Map("normal"), "_FrPerturb", "_FrPerturbUV");
                    SetVec(mat, "_FrPerturbAmt", new Vector4(CX(e, "modptrb", 0), 0, 0, 0));
                    SetF(mat, "_FrDepdist", CX(e, "depth", CX(e, "depfade", 17)));
                    SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
                    Dye();
                    break;
                case 2199082: tint = Twice("color"); break;
                case 2038683:
                {
                    opts.x = 1;
                    Vector4 d = CV(e, "difcol", Vector4.one), m = CV(e, "modxcol", Vector4.one);
                    tint = new Vector4(d.x * m.x, d.y * m.y, d.z * m.z, 1);
                    break;
                }
                case 2592192:
                    opts = new Vector4(1, 0, 1, 0);
                    SetF(mat, "_FrDepdist", CX(e, "depfade", 17));
                    SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
                    break;
                case 1761524: opts.w = 1; break;
                case 1009949:
                    opts.w = 2;
                    tint = Twice("modxcol");
                    Layer(ctx, mat, tag, folder, e.ExtraOf("cutout")?.Map, "_DetailMod", "_FrModUV");
                    SetF(mat, "_FrModUV", 2f);
                    break;
                case 534593: case 977961: opts = new Vector4(1, 1, 0, 0); break;
                case 1691905: opts = new Vector4(1, 0, 0, 0); break;
                case 1010352:
                    opts = new Vector4(1, 1, 1, 0);
                    SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
                    break;
                case 3672032: case 1070404: case 1677209: case 500478:
                    // t1 the mask, t2 the ramp, t3 the perturb: maps.normal (a NormalMap import: _FrOpts.w 1 unpacks it)
                    opts = new Vector4(e.Amat == 3672032 || e.Amat == 1070404 ? 1 : 0, 0, 0, 1);
                    tint = Twice("modxcol");
                    Layer(ctx, mat, tag, folder, e.Map("normal"), "_FrPerturb", "_FrPerturbUV");
                    SetVec(mat, "_FrPerturbAmt", new Vector4(CX(e, "modptrb", 0), 0, 0, 0));
                    SetF(mat, "_FrDepdist", CX(e, "depth", 17));
                    break;
            }
            if (mode == 5 && e.Gw2.ContainsKey("perturb")) SetVec(mat, "_FrPerturbAmt", new Vector4(CX(e, "perturb", 0), 0, 0, 0));
            SetVec(mat, "_FrOpts", opts);
            SetVec(mat, "_FrTint", tint);
        }

        /// The triple mask's constants (batch 02: CM_TripleMask), textures and its rgbaclr into @p colProp.
        static void TripleMaskSetup(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, string colProp)
        {
            MaterialsFile.MapRef X(string role) { MaterialsFile.Extra x = e.ExtraOf(role); return x != null ? x.Map : null; }
            Layer(ctx, mat, tag, folder, X("scrolla"), "_MaskTex", null);
            Layer(ctx, mat, tag, folder, X("scrollb"), "_VdTex", null);
            Layer(ctx, mat, tag, folder, X("keymask"), "_SwB", null);
            Layer(ctx, mat, tag, folder, X("staticmask"), "_RampTex", null);
            Layer(ctx, mat, tag, folder, e.Map("normal"), "_BumpMap", null);
            SetVec(mat, "_CxA", new Vector4(CX(e, "ptbsclu", 1), CX(e, "ptbsclv", 1), CX(e, "ptbspdu", 0), CX(e, "ptbspdv", 0)));
            SetVec(mat, "_CxB", new Vector4(CX(e, "pertamt", 0), CX(e, "difspdu", 0), CX(e, "difspdv", 0), CX(e, "rgbaovr", 1)));
            SetVec(mat, "_CxC", new Vector4(CX(e, "asclu", 1), CX(e, "asclv", 1), CX(e, "aspdu", 0), CX(e, "aspdv", 0)));
            SetVec(mat, "_CxD", new Vector4(CX(e, "assmin", 0), CX(e, "assmax", 1), CX(e, "bssmin", 0), CX(e, "bssmax", 1)));
            SetVec(mat, "_CxE", new Vector4(CX(e, "bsclu", 1), CX(e, "bsclv", 1), CX(e, "bspdu", 0), CX(e, "bspdv", 0)));
            SetVec(mat, "_CxF", new Vector4(CX(e, "keysclu", 1), CX(e, "keysclv", 1), CX(e, "keyspdu", 0), CX(e, "keyspdv", 0)));
            SetVec(mat, "_CxG", new Vector4(CX(e, "kyofstu", 0), CX(e, "kyofstv", 0), CX(e, "keyssmn", 0), CX(e, "keyssmx", 1)));
            SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 0), CX(e, "optssmn", 0), CX(e, "optssmx", 1), 0));
            SetVec(mat, colProp, CV(e, "rgbaclr", Vector4.one));
            if (e.Gw2.ContainsKey("fogamt")) ctx.Warnings.Add(tag + ": fogamt " + CX(e, "fogamt", 1) + " not ported (fogged fully)");
        }

        public static bool IsCensusFx(MaterialsFile.MaterialEntry e) { return CensusFxMode.ContainsKey(e.Amat) || CensusR5FxMode.ContainsKey(e.Amat) || R7FxMode.ContainsKey(e.Amat); }   // + census rounds r5, r7

        /// The spectral hologram (1764041 / 1764087, _CxMode 4 / 5) draws its opaque pass only once the One / InvSrcColor overlay
        /// pass is ported: alone it is a flat bkgrclr silhouette (lavender / teal panels over the 1764172 cuff, render 2026-11-07).
        /// Set true to draw it again (the shader discards while _CxA.w is 0).
        const bool CensusDrawSpectralOpaque = false;

        static void CensusFx(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            int m = CensusFxMode.TryGetValue(e.Amat, out int m0) ? m0 : CensusR5FxMode.TryGetValue(e.Amat, out int m5) ? m5 : R7FxMode[e.Amat].x;   // + census rounds r5 (500-599), r7 (700-799)
            SetF(mat, "_UseCensusFx", 1f);
            SetF(mat, "_CxMode", m);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase", "_UseNormalMap", "_UseDetailMod" })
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
            MaterialsFile.MapRef X(string role) { MaterialsFile.Extra x = e.ExtraOf(role); return x != null ? x.Map : null; }
            void L(MaterialsFile.MapRef mr, string tex) { Layer(ctx, mat, tag, folder, mr, tex, null); }
            L(e.Map("baseColor"), "_MainTex");
            if (CensusFxSub.TryGetValue(e.Amat, out int cxs)) SetF(mat, "_VdSub", cxs);   // batches 11-15
            switch (m)
            {
                case 1:   // 1764157 (batch 01): triplanar clouds
                    L(X("clouds"), "_MaskTex");
                    SetVec(mat, "_CxA", CV(e, "addcolr", Vector4.one));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "ssmin", 0), CX(e, "ssmax", 1), CX(e, "addfill", 0), CX(e, "addstr", 1)));
                    break;
                case 3:   // batch 02: the triple mask on a mesh
                    TripleMaskSetup(ctx, mat, tag, folder, e, "_SwColor");
                    L(X("fresnel"), "_FrRamp");
                    SetF(mat, "_VdSub", e.Amat == 2592544 ? 1f : e.Amat == 3331714 ? 2f : 0f);
                    break;
                case 4:   // 1764041 (batch 02): the spectral hologram, opaque pass
                case 5:   // 1764087
                    L(X("mask"), "_MaskTex");
                    float on = CensusDrawSpectralOpaque ? 1f : 0f;
                    if (!CensusDrawSpectralOpaque) mat.SetShaderPassEnabled("ShadowCaster", false);   // no shadow from a pass that draws nothing
                    SetVec(mat, "_CxA", m == 4 ? new Vector4(CX(e, "dfslrp", 0), 0, 0, on) : new Vector4(CX(e, "slscale", 1), CX(e, "loadopc", 1), 0, on));
                    SetVec(mat, "_SwColor", CV(e, "bkgrclr", Vector4.zero));
                    SetF(mat, "_Cutoff", 0.5f);
                    ctx.Warnings.Add(tag + ": the spectral hologram overlay pass (One / InvSrcColor) is not drawn (census batch 02, deferred)");
                    break;
                case 6:   // 1763210 (batch 02): facing step
                    SetVec(mat, "_CxA", new Vector4(CX(e, "angler", 1), (float)e.Const("opacity", 3, 1), CX(e, "smstpmn", 0), CX(e, "smstpmx", 1)));
                    break;
                case 7:   // 977534 (batch 02): flow portal
                    L(X("mask"), "_MaskTex");
                    L(X("foreground"), "_VdTex");
                    L(X("perturb") ?? e.Map("distortion"), "_FlowTex");
                    SetVec(mat, "_CxA", CV(e, "parall", Vector4.zero));
                    SetVec(mat, "_CxB", CV(e, "perturb", Vector4.zero));
                    SetVec(mat, "_CxC", CV(e, "animfor", Vector4.zero));
                    SetVec(mat, "_CxD", CV(e, "step", new Vector4(0, 1, 0, 0)));
                    SetVec(mat, "_CxE", CV(e, "frntcol", Vector4.one));
                    SetVec(mat, "_CxF", CV(e, "backcol", Vector4.one));
                    break;
                case 8:   // 3331581 (batch 02): lookup scroll
                    L(X("scrolla"), "_SwB");
                    L(X("scrollb"), "_VdTex");
                    L(X("perturb") ?? e.Map("distortion"), "_FlowTex");
                    L(X("lerpmask"), "_FrMask");
                    L(X("mask"), "_MaskTex");
                    L(e.Map("normal"), "_BumpMap");
                    L(X("fresnel"), "_FrRamp");
                    L(X("maskperturb"), "_PerturbTex");
                    L(X("maskperturba"), "_RampTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "sscale", 1), CX(e, "pertscl", 1), CX(e, "pertamt", 0), CX(e, "lerpscl", 1)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "aspdu", 0), CX(e, "aspdv", 0), CX(e, "bspdu", 0), CX(e, "bspdv", 0)));
                    SetVec(mat, "_CxC", new Vector4(CX(e, "maskprt", 0), CX(e, "mprtscl", 1), 0, 0));
                    SetVec(mat, "_CxD", CV(e, "ecolor", Vector4.zero));
                    break;
                case 9:   // 53574 (batch 02): height band
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "banstar", 0), CX(e, "bandist", 1), CX(e, "banheig", 0), CX(e, "banptrb", 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "difptrb", 0), CX(e, "diffade", 1), 0, 0));
                    SetVec(mat, "_SwColor", CV(e, "modxcol", new Vector4(0.5f, 0.5f, 0.5f, 1)));
                    break;
                case 10:   // 991148 (batch 02): triplanar step
                    L(X("flow"), "_FlowTex");
                    L(X("smoke"), "_MaskTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "pscale", 1), CX(e, "pscroll", 0), CX(e, "pmask", 0), CX(e, "perturb", 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "sscale", 1), CX(e, "sscroll", 0), CX(e, "stepmin", 0), CX(e, "stepmax", 1)));
                    SetVec(mat, "_CxC", new Vector4(CX(e, "blendsm", 0.5), 0, 0, 0));
                    break;
                case 11:   // 1728690 (batch 03): scroll cloud
                    L(X("fresnel"), "_FrRamp");
                    SetVec(mat, "_CxA", CV(e, "uva", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxB", CV(e, "uvb", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxC", CV(e, "colora", Vector4.one));
                    SetVec(mat, "_CxD", CV(e, "colorb", Vector4.one));
                    SetVec(mat, "_CxE", CV(e, "cloudcl", Vector4.one));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depth", 17), 0, 0, 0));
                    break;
                case 12:   // 2075356 (batch 03): fresnel step mod
                    L(X("perturb") ?? e.Map("distortion"), "_FrPerturb");
                    L(X("ramp"), "_FrRamp");
                    L(X("mask"), "_FrMask");
                    L(X("smoothstep"), "_MaskTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "stepmin", 0.75), CX(e, "stepfad", 0), CX(e, "perturb", 0), CX(e, "prtrubm", 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "diffade", 1), 0, 0, 0));
                    SetVec(mat, "_SwColor", CV(e, "color", Vector4.one));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depdist", 17), 0, 0, 0));
                    break;
                case 13:   // 2245550 (batch 03): fresnel bump 2x multiply (ramp t1: no extra exported, the baseColor stands in, UNPROVEN)
                    L(e.Map("normal"), "_BumpMap");
                    L(X("ramp") ?? e.Map("baseColor"), "_FrRamp");
                    SetVec(mat, "_SwColor", CV(e, "color", Vector4.one));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 17), 0, 0, 0));
                    break;
                case 14:   // 2082766 (batch 03): fresnel masked perturb
                    L(X("perturb") ?? e.Map("distortion"), "_FrPerturb");
                    L(X("mask"), "_FrMask");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "perturb", 0), 0, 0, 0));
                    SetVec(mat, "_SwColor", CV(e, "color", Vector4.one));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 17), 0, 0, 0));
                    break;
                case 15:   // 3671404 / 3658843 (batch 03): TriFresnel (slots by role, UNPROVEN: flow the perturb, noise the triplanar map)
                    L(X("flow"), "_FrPerturb");
                    L(X("noise"), "_FlowTex");
                    L(ExtraNth(e, "mask", 0), "_MaskTex");
                    L(X("normal") ?? ExtraNth(e, "mask", 1), "_VdTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "distamo", 0), CX(e, "distspe", 0), CX(e, "prtscal", 1), CX(e, "trscale", 1)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "fresmul", 1), CX(e, "transp", 1), CX(e, "normpow", 1), CX(e, "maskop", 0)));
                    SetVec(mat, "_CxC", CV(e, "frescol", Vector4.one));
                    SetVec(mat, "_SwColor", CV(e, "color", Vector4.zero));
                    break;
                case 16:   // 2490754 (batch 03): flash scroll
                    L(X("perturb") ?? e.Map("distortion"), "_FrPerturb");
                    L(X("ramp"), "_FrRamp");
                    L(X("mask"), "_FrMask");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "pscale", 1), CX(e, "perturb", 0), CX(e, "flashs", 0), 0));
                    SetVec(mat, "_SwColor", CV(e, "color", Vector4.one));
                    break;
                case 17:   // 1763022 (batch 03): quad scroll
                    L(X("ramp"), "_FrRamp");
                    L(X("scrolla"), "_SwB");
                    L(X("scrollb"), "_VdTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "diffade", 1), 0, 0, 0));
                    SetVec(mat, "_CxC", CV(e, "colora", Vector4.one));
                    SetVec(mat, "_CxD", CV(e, "colorb", Vector4.one));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depdist", 17), 0, 0, 0));
                    break;
                case 18:   // 54332 (batch 03): near fade 0 (its ramp is the baseColor slot t0)
                    L(e.Map("baseColor"), "_FrRamp");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "depthpo", 1), CX(e, "fadeadd", 1), CX(e, "diffade", 1), 0));
                    SetVec(mat, "_CxC", CV(e, "coredif", Vector4.one));
                    SetVec(mat, "_CxD", CV(e, "fadedif", Vector4.one));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depdis", 17), 0, 0, 0));
                    break;
                case 19:   // 54723 (batch 03): near fade 1; A t0 (_MainTex), B t2 (diffuse, _VdTex), mask t1 (_MaskTex)
                    L(X("diffuse"), "_VdTex");
                    L(X("mask"), "_MaskTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "deppow", 1), 0, CX(e, "diffade", 1), 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depamt", 17), 0, 0, 0));
                    break;
                case 20: case 21: case 22:   // 959700 / 959294 / 2477573 (batch 03): ErodeLit
                    L(e.Map("normal"), "_BumpMap");
                    L(X("mask"), "_MaskTex");
                    SetVec(mat, "_CxA", CV(e, "colorg", Vector4.one));
                    SetVec(mat, "_CxB", CV(e, "rim", new Vector4(0, 1, 0, 0)));
                    SetVec(mat, "_CxC", CV(e, "rimcol", Vector4.zero));
                    SetVec(mat, "_CxD", new Vector4(CX(e, "eataway", 0), CX(e, "fadeh", 0), CX(e, "fadew", 1), CX(e, "maskspd", 0)));
                    SetVec(mat, "_CxE", new Vector4(CX(e, "maskscl", 1), CX(e, "maskpow", 1), CX(e, "gradadd", 0), CX(e, "gradpow", 1)));
                    SetVec(mat, "_CxF", new Vector4(CX(e, "speed", 0), 0, 0, 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 17), 0, 0, 0));
                    break;
                case 23:   // 1765259 (batch 03): portal. t0 diffuse (background), t1 height, t2 opa (the hole), t4 flow, t5 mask (UNPROVEN slot roles)
                    L(X("diffuse") ?? e.Map("baseColor"), "_MainTex");
                    L(X("height"), "_VdTex");
                    L(X("opa"), "_MaskTex");
                    L(X("flow"), "_FlowTex");
                    L(X("mask"), "_SwB");
                    SetVec(mat, "_CxA", CV(e, "open", Vector4.one));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "ismaya", 0), CX(e, "depa", 0), CX(e, "scrollr", 0), 0));
                    SetVec(mat, "_CxC", CV(e, "uva", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxD", CV(e, "tint", Vector4.one));
                    SetVec(mat, "_CxE", CV(e, "modlpos", Vector4.zero));
                    break;
                case 24: case 25:   // 1009476 / 543090 (batch 04): REP
                    L(e.Map("normal"), "_BumpMap");
                    SetVec(mat, "_CxA", CV(e, "repcolr", Vector4.one));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "repfade", 1), CX(e, "diffade", 1), (float)e.Const("modlpos", 2, 0), 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 17), 0, 0, 0));
                    break;
                case 26:   // 959278 (batch 04): two-step dissolve
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("smoothstepb"), "_MaskTex");
                    SetVec(mat, "_CxA", CV(e, "perturb", Vector4.zero));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "stepmin", 0.75), (float)e.Const("stepcol", 0, 1), (float)e.Const("stepcol", 3, 0), 0));
                    SetVec(mat, "_CxC", new Vector4(CX(e, "stpbmin", 0.75), (float)e.Const("stpbcol", 0, 1), (float)e.Const("stpbcol", 3, 0), 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 17), 0, 0, 0));
                    break;
                case 27:   // 2999483 (batch 04): ice
                    L(X("normalmap"), "_BumpMap");
                    L(X("mask"), "_MaskTex");
                    SetVec(mat, "_CxA", CV(e, "uva", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxB", CV(e, "uvb", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxC", CV(e, "uvc", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depth", 17), 0, 0, 0));
                    break;
                case 28:   // 54545 (batch 04): flicker core (t1 / t2 roles by name, UNPROVEN)
                    L(X("multiply"), "_FrMask");
                    L(X("ramp"), "_DetailMod");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "fadeadd", 1), CX(e, "diffade", 1), 0, 0));
                    break;
                case 29:   // 54330 (batch 04): triple ramp
                    L(X("ramp"), "_FrRamp");
                    L(X("rampin"), "_FrMask");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "fadeadd", 1), CX(e, "diffade", 1), CX(e, "inpow", 1), 0));
                    SetVec(mat, "_CxH", new Vector4(17, 0, 0, 0));
                    break;
                case 30:   // 53312 (batch 06): view-ramp 2x multiply tint; the ramp is t0 (the baseColor slot)
                    L(X("ramp") ?? e.Map("baseColor"), "_FrRamp");
                    SetVec(mat, "_SwColor", CV(e, "modxcol", new Vector4(0.5f, 0.5f, 0.5f, 1)));
                    break;
                case 31:   // 959534 (batch 11): screenstep
                    L(X("flow"), "_FlowTex");
                    L(X("noise"), "_VdTex");
                    L(X("mask"), "_MaskTex");
                    SetVec(mat, "_CxA", CV(e, "step", new Vector4(0, 1, 0, 1)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "flow", 0), CX(e, "flowscl", 1), CX(e, "difscal", 1), CX(e, "texbias", 0)));
                    SetVec(mat, "_CxC", CV(e, "scroll", Vector4.zero));
                    SetVec(mat, "_CxD", CV(e, "colorh", Vector4.one));
                    SetVec(mat, "_CxE", CV(e, "colorl", Vector4.one));
                    break;
                case 32:   // 3790450 (batch 11): maskstep
                    L(X("mask"), "_MaskTex");
                    L(X("distort") ?? X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "distscl", 1), CX(e, "distamt", 0), CX(e, "colscl", 1), 0));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "minstep", 0), CX(e, "maxstep", 1), 0, 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 17), 0, 0, 0));
                    break;
                case 33:   // 3769745 / 3769759 (batch 11): dualflow
                    L(X("flow"), "_FlowTex");
                    L(X("decal") ?? X("diffuseb"), "_VdTex");
                    L(X("decflow") ?? X("flowb"), "_FireFlowB");
                    L(X("mask"), "_MaskTex");
                    L(X("maskb") ?? ExtraNth(e, "mask", 1), "_SwB");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "difscl", 1), CX(e, "flowspd", 0), CX(e, "flow", 0), 0));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "decscl", 1), CX(e, "dflowsp", 0), CX(e, "decflow", 0), 0));
                    SetVec(mat, "_CxC", CV(e, "volcolo", Vector4.one));
                    SetVec(mat, "_CxD", CV(e, "step", new Vector4(1, 0.75f, 1, 1)));
                    SetVec(mat, "_CxE", new Vector4((float)e.Const("dtss", 0, 0), (float)e.Const("dtss", 1, 1), e.Amat == 3769759 ? 4 * CX(e, "ovrb", 1) : 2, 0));
                    SetVec(mat, "_CxF", CV(e, "uvs", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 17), 0, 0, 0));
                    break;
                case 34:   // 2127967 (batch 11): flowcutdye (the sequential dye)
                    L(X("flow"), "_FlowTex");
                    L(X("cut") ?? X("cutout"), "_MaskTex");
                    L(X("cutptrb") ?? X("perturb"), "_PerturbTex");
                    L(DyeMaskMap(e), "_DyeMask");
                    CensusDyeRows(mat, e, "hsmnt", 4);
                    SetVec(mat, "_CxA", CV(e, "flow", new Vector4(1, 1, 1, 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "inflow", 0), CX(e, "cutflow", 0), CX(e, "cutptrb", 0), CX(e, "step", 0.75)));
                    SetVec(mat, "_CxC", CV(e, "startcl", Vector4.one));
                    SetVec(mat, "_CxD", CV(e, "endcl", Vector4.one));
                    SetVec(mat, "_CxE", new Vector4(CX(e, "powclr", 1), CX(e, "fadedif", 1), 0, 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depdist", 17), 0, 0, 0));
                    break;
                case 35:   // 2191510 (batch 11): screentile (the weighted dye)
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("cut") ?? X("edge") ?? X("mask"), "_MaskTex");
                    L(DyeMaskMap(e), "_DyeMask");
                    L(X("glow"), "_VdTex");
                    CensusDyeRows(mat, e, "hsmnt", 4);
                    SetVec(mat, "_CxA", CV(e, "uvss", new Vector4(0, 0, 1, 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "cutptrb", 0), CX(e, "step", 0.75), CX(e, "zotile", 1), CX(e, "perturb", 0)));
                    SetVec(mat, "_CxC", new Vector4(CX(e, "glodif", 0), 0, 0, 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 17), 0, 0, 0));
                    break;
                case 36:   // 2109677 (batch 11): ramp + mask + Dye2 (hsgldr)
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("mask"), "_MaskTex");
                    L(X("ramp"), "_FrRamp");
                    L(DyeMaskMap(e), "_DyeMask");
                    CensusDyeRows(mat, e, "hsgldr", 2);
                    SetVec(mat, "_CxA", new Vector4(CX(e, "masptrb", 0), CX(e, "difptrb", 0), CX(e, "diffade", 1), 0));
                    SetVec(mat, "_CxB", CV(e, "rgbover", Vector4.one));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depdist", 17), 0, 0, 0));
                    break;
                case 37:   // 2485852 / 2672317 (batch 11): dyescroll
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("ptrbstr") ?? X("perturbstr"), "_FrMask");
                    L(X("mask"), "_MaskTex");
                    L(X("ramp"), "_FrRamp");
                    L(DyeMaskMap(e), "_DyeMask");
                    L(e.Map("normal"), "_BumpMap");
                    CensusDyeRows(mat, e, "hsmnt", 4);
                    SetVec(mat, "_CxA", new Vector4((float)e.Const("ptrscro", 0, 0), (float)e.Const("ptrscro", 1, 0), (float)e.Const("difscro", 0, 0), (float)e.Const("difscro", 1, 0)));
                    SetVec(mat, "_CxB", new Vector4((float)e.Const("mskscr", 0, 0), (float)e.Const("mskscr", 1, 0), (float)e.Const("dyescr", 0, 0), (float)e.Const("dyescr", 1, 0)));
                    SetVec(mat, "_CxC", new Vector4(CX(e, "perturb", 0), CX(e, "pmask", 0), CX(e, "ltamt", 1), CX(e, "diffade", 1)));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depdist", 17), 0, 0, 0));
                    break;
                case 38:   // 2293356 (batch 11): shlayer
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("perturbb") ?? ExtraNth(e, "perturb", 1), "_FrPerturb");
                    L(X("alpha") ?? X("mask"), "_MaskTex");
                    L(X("layer") ?? X("diffuseb"), "_VdTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "perta", 0), CX(e, "pertb", 0), CX(e, "deffade", 1), 0));
                    SetVec(mat, "_CxB", new Vector4((float)e.Const("distfad", 0, 0), (float)e.Const("distfad", 1, 1), 0, 0));
                    SetVec(mat, "_CxC", CV(e, "modcol", new Vector4(0.5f, 0.5f, 0.5f, 1)));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 17), 0, 0, 0));
                    break;
                case 39:   // 2412338 / 2485593 / 2384301 (batch 12): perturbed-mask glow
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("perturbb") ?? ExtraNth(e, "perturb", 1), "_FrPerturb");
                    L(X("mask"), "_MaskTex");
                    L(X("noise") ?? X("alpha"), "_VdTex");
                    L(X("noiseb") ?? ExtraNth(e, "noise", 1), "_FrMask");
                    L(X("glow"), "_SwB");
                    L(DyeMaskMap(e), "_DyeMask");
                    CensusDyeRows(mat, e, "hsmnt", 4);
                    CensusPalettes(mat, e, "_FireDye", null);
                    SetVec(mat, "_CxA", CV(e, "scrptrb", Vector4.zero));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "ptrbsca", 1), CX(e, "ptrbscb", 1), CX(e, "scrmsbu", 0), CX(e, "scrmsbv", 0)));
                    SetVec(mat, "_CxC", CV(e, "perturb", Vector4.zero));
                    SetVec(mat, "_CxD", new Vector4(CX(e, "msmin", 0), CX(e, "msmax", 1), CX(e, "stepmin", 0), CX(e, "stepmax", 1)));
                    SetVec(mat, "_CxE", new Vector4(CX(e, "fresmin", -1), CX(e, "fresmax", 0), CX(e, "glofade", 1), CX(e, "diffade", 1)));
                    SetVec(mat, "_CxF", new Vector4(CX(e, "tmstpa", 0), CX(e, "tmstpb", 0), 0, 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depdist", 17), 0, 0, 0));
                    break;
                case 40:   // 2179323 / 2179209 (batches 15 / 12): palette noise
                    L(X("flow"), "_FlowTex");
                    L(X("noise"), "_VdTex");
                    L(e.Map("normal"), "_BumpMap");
                    L(X("ramp"), "_FrRamp");
                    L(X("mask"), "_MaskTex");
                    CensusPalettes(mat, e, "_FireDye", "_CxG");
                    SetVec(mat, "_CxA", CV(e, "flow", Vector4.zero));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "noisscl", 1), CX(e, "nscroll", 0), CX(e, "stepmin", 0), CX(e, "stepmax", 1)));
                    SetVec(mat, "_CxC", new Vector4(CX(e, "rampspd", 0), CX(e, "rstpmin", 0), CX(e, "rstpmax", 1), CX(e, "glowove", 0)));
                    SetVec(mat, "_CxD", new Vector4(CX(e, "fresnel", 1), CX(e, "frespow", 1), CX(e, "fresbia", 0), CX(e, "nglowin", 0)));
                    SetVec(mat, "_CxE", new Vector4(CX(e, "deptdis", CX(e, "depdist", 17)), CX(e, "diffade", 1), 0, 0));
                    SetVec(mat, "_CxF", CV(e, "highcol", Vector4.zero));
                    break;
                case 41:   // 1862155 / 3708480 / 1862147 (batch 12): Dye2Ch (hsgldr)
                    L(DyeMaskMap(e), "_DyeMask");
                    L(X("tint") ?? X("mask"), "_VdTex");
                    L(X("ramp"), "_FrRamp");
                    CensusDyeRows(mat, e, "hsgldr", 2);
                    SetVec(mat, "_CxA", new Vector4(CX(e, "scrlspd", 0), CX(e, "frsnstr", 1), CX(e, "diffade", 1), 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depdist", 17), 0, 0, 0));
                    break;
                case 42:   // 1423504 (batch 12): TriEdgeRim
                    L(e.Map("normal"), "_BumpMap");
                    L(X("triplanar") ?? X("edge"), "_VdTex");
                    L(X("mask"), "_MaskTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "trscale", 1), CX(e, "trscrol", 0), CX(e, "stepmin", 0), CX(e, "stepmax", 1)));
                    SetVec(mat, "_CxB", CV(e, "edgcol", Vector4.one));
                    SetVec(mat, "_CxC", CV(e, "repcolr", Vector4.one));
                    SetVec(mat, "_CxD", new Vector4(CX(e, "opacity", 1), 0, 0, 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depdist", 17), 0, 0, 0));
                    break;
                case 43:   // 1485014 (batch 12): ScanStep
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("scanline") ?? X("scan"), "_VdTex");
                    SetVec(mat, "_CxA", CV(e, "perturb", Vector4.zero));
                    SetVec(mat, "_CxB", new Vector4((float)e.Const("step", 0, 0), (float)e.Const("step", 1, 1), CX(e, "slpertr", 1), CX(e, "scanlb", 1)));
                    SetVec(mat, "_CxC", CV(e, "difcol", Vector4.one));
                    SetVec(mat, "_CxD", CV(e, "slcol", Vector4.one));
                    SetVec(mat, "_CxE", new Vector4(CX(e, "os", 1), CX(e, "near", 0), CX(e, "far", 1), 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 17), 0, 0, 0));
                    break;
                case 44:   // 2037941 / 2044242 / 2037972 (batches 12 / 13): NoiseFlowStep
                    L(X("flow"), "_FlowTex");
                    L(X("noise"), "_VdTex");
                    L(X("noiseb") ?? ExtraNth(e, "noise", 1), "_FrMask");
                    L(X("diffuseb") ?? X("base"), "_MaskTex");
                    SetVec(mat, "_CxA", CV(e, "flow", new Vector4(1, 1, 1, 0)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "noiscal", 1), CX(e, "noiscab", 1), CX(e, "stepmin", 0), CX(e, "stepmax", 1)));
                    SetVec(mat, "_CxC", new Vector4((float)e.Const("stepcol", 0, 0), (float)e.Const("stepcol", 1, 1), CX(e, "diffade", 1), 0));
                    SetVec(mat, "_CxD", CV(e, "endcl", Vector4.one));
                    SetVec(mat, "_CxE", CV(e, "startcl", Vector4.one));
                    SetVec(mat, "_CxF", new Vector4(100 * CX(e, "neardis", 0), 100 * CX(e, "fardist", 1e4), 0, 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 17), 0, 0, 0));
                    break;
                case 45:   // 2149780 / 2063389 (batch 13): BEAM (2063389's dye rows hsarmr)
                    L(X("noise") ?? X("perturb"), "_PerturbTex");
                    L(X("noiseb") ?? ExtraNth(e, "noise", 1), "_VdTex");
                    L(X("ramp"), "_FrRamp");
                    L(X("mask"), "_MaskTex");
                    L(X("maskb") ?? ExtraNth(e, "mask", 1), "_FrMask");
                    L(DyeMaskMap(e), "_DyeMask");
                    CensusDyeRows(mat, e, "hsarmr", 4);
                    SetVec(mat, "_CxA", new Vector4(CX(e, "pscale", 1), CX(e, "perturb", 0), e.Amat == 2063389 ? CX(e, "npertur", 0) : CX(e, "thick", 0), CX(e, "nexpo", 1)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "fscollu", 0), CX(e, "fscollv", 0), CX(e, "speedp", 1), CX(e, "diffade", 1)));
                    SetVec(mat, "_CxC", new Vector4(CX(e, "stepmin", 0), CX(e, "stepmax", 1), 0, 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 17), 0, 0, 0));
                    break;
                case 46:   // 2245549 (batch 13): TRI triplanar scroll
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("ramp"), "_FrRamp");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "pscale", 1), CX(e, "difscal", 1), CX(e, "perturb", 0), 0));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "pscrolh", 0), CX(e, "pscrolv", 0), CX(e, "dscrolh", 0), CX(e, "dscrolv", 0)));
                    SetVec(mat, "_CxC", CV(e, "modxcol", new Vector4(0.5f, 0.5f, 0.5f, 1)));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 17), 0, 0, 0));
                    break;
                case 47:   // 3367772 (batch 13): DUO palette two-tone
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("mask"), "_MaskTex");
                    CensusPalettes(mat, e, "_FireDye", "_CxG");
                    SetVec(mat, "_CxA", CV(e, "falloff", new Vector4(0, 1, 0, 1)));
                    SetVec(mat, "_CxB", CV(e, "prtbtil", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxC", CV(e, "diftil", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxD", new Vector4(CX(e, "prtbamt", 0), 0, 0, 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 17), 0, 0, 0));
                    break;
                case 48:   // 2117074 / 2013041 (batch 14), 2013064 (batch 12): palglow
                    L(X("perturb") ?? e.Map("distortion"), "_PerturbTex");
                    L(X("noise"), "_VdTex");
                    L(X("mask") ?? X("mod"), "_MaskTex");
                    L(X("ramp") ?? X("fresnel"), "_FrRamp");
                    CensusPalettes(mat, e, "_FireDye", null);
                    SetVec(mat, "_CxA", new Vector4(CX(e, "modx", 1), CX(e, "nintens", 1), CX(e, "perturb", 0), CX(e, "diffade", 1)));
                    SetVec(mat, "_CxB", new Vector4(CX(e, "ptrbu", 0), CX(e, "ptrbv", 0), CX(e, "mskuspd", 0), CX(e, "mskvspd", 0)));
                    SetVec(mat, "_CxC", new Vector4(CX(e, "mskscal", 1), CX(e, "maskamt", 1), 0, 0));
                    SetVec(mat, "_CxH", new Vector4(CX(e, "depfade", 17), 0, 0, 0));
                    break;
                case 2:   // 55603 (batch 01): depth edge
                    L(X("addtwo"), "_MaskTex");
                    L(X("elecolor"), "_VdTex");
                    SetVec(mat, "_CxA", new Vector4(CX(e, "depthdi", 100), CX(e, "depthpo", 1), CX(e, "adddept", 1), CX(e, "depthad", 0)));
                    SetVec(mat, "_CxB", CV(e, "depthco", Vector4.zero));
                    SetVec(mat, "_CxC", new Vector4(CX(e, "edgepow", 1), CX(e, "fadeadd", 1), CX(e, "diffade", 1), 0));
                    break;
            }
            if (m >= 500 && m < 600) CensusR5Fx(ctx, mat, tag, folder, e, m);   // census round r5 (CastlemistCensusR5.cs)
            if (m >= 700 && m < 800) CensusR7Fx(ctx, mat, tag, folder, e, m);   // census r7
        }

        /// The clip-animated constants of the census modes (MaterialConstantAnimation): constant -> (property, the components it fills).
        /// 977534 (_CxMode 7, the flow portal): its step rests at (0.854, 1) and opens per clip (projectiles08 / 12); unmapped, the
        /// portal stayed shut (render 2026-11-07). Other census modes are not mapped yet (UNPROVEN which of their constants animate).
        static readonly Dictionary<long, Dictionary<string, string>> CensusAnim = new Dictionary<long, Dictionary<string, string>>
        {
            { 1764156, new Dictionary<string, string> { { "loadopt", "_CxH" } } },
            { 977534, new Dictionary<string, string> { { "step", "_CxD" }, { "perturb", "_CxB" }, { "parall", "_CxA" }, { "animfor", "_CxC" },
                                                        { "frntcol", "_CxE" }, { "backcol", "_CxF" } } },
        };

        static bool CensusAnimatedProperties(MaterialsFile.MaterialEntry e, string constant, List<KeyValuePair<string, int>> r)
        {
            if (!CensusAnim.TryGetValue(e.Amat, out var map) || !map.TryGetValue(constant, out string prop)) return false;
            // all four components (the 45354 lesson: a lone component zeroes the rest in the property block)
            r.Add(new KeyValuePair<string, int>(prop + ".x", 0)); r.Add(new KeyValuePair<string, int>(prop + ".y", 1));
            r.Add(new KeyValuePair<string, int>(prop + ".z", 2)); r.Add(new KeyValuePair<string, int>(prop + ".w", 3));
            return true;
        }

        /// Census options on the existing mesh blocks (variants: batch_NN.md), after the block routing.
        static void CensusMeshTweaks(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            CensusR7MeshTweaks(ctx, mat, tag, folder, e);   // census r7
            MaterialsFile.MapRef X(string role) { MaterialsFile.Extra x = e.ExtraOf(role); return x != null ? x.Map : null; }
            switch (e.Amat)
            {
                case 2591624:
                    // batch 02 (ps read 2026-11-07): opaque unlit, rgb = 2 T color bright (T exported as the emissionMap); fogamt not ported
                    SetF(mat, "_Unlit", 1f);
                    SetF(mat, "_UseEmission", 0f);
                    SetF(mat, "_UsePacked", 0f);
                    Layer(ctx, mat, tag, folder, e.Map("baseColor") ?? e.Map("emissionMap"), "_MainTex", "_MainTexUV");
                    {
                        float b = 2 * CX(e, "bright", 1);
                        Vector4 c = CV(e, "color", Vector4.one);
                        SetColor(mat, "_Color", new Color(b * c.x, b * c.y, b * c.z, 1));
                    }
                    break;
                case 339442:
                    // batch 02: 13822 + 2 glow repcolr fadeglo repfade, added unlit (replaces the export emission colour)
                    {
                        Vector4 c = CV(e, "repcolr", Vector4.one);
                        SetColor(mat, "_EmissionColor", new Color(2 * c.x, 2 * c.y, 2 * c.z, 1));
                    }
                    SetF(mat, "_EmissionStrength", CX(e, "fadeglo", 1) * CX(e, "repfade", 1));
                    break;
                case 14603:
                    // batch 02: 14165 body + glow x fadeglo x a Time.zw pulse (the pulse is not ported: Time.z / w are sine waves of 3 s and 10 s)
                    SetF(mat, "_EmissionStrength", CX(e, "fadeglo", 1));
                    break;
                case 522732:
                    // batch 02: 27303 + a burn dissolve: discard b burn < 0.5 (b = mask(uv1).g; GW2 also x sat(2 T.a)), edge
                    // smooth01(sat((1 - b burn - burnoff) 10)) x 2 burncol added (the cutout block burn)
                    if (X("mask") != null)
                    {
                        Layer(ctx, mat, tag, folder, X("mask"), "_CutoutTex", null);
                        SetF(mat, "_UseCutout", 1f);
                        SetF(mat, "_CutoutUV", 1f);
                        SetF(mat, "_CutoutChannel", 1f);
                        SetF(mat, "_CutoutScale", CX(e, "burn", 1));
                        SetF(mat, "_BurnOffset", CX(e, "burnoff", 0));
                        Vector4 bc = CV(e, "burncol", Vector4.zero);
                        SetColor(mat, "_BurnColor", new Color(2 * bc.x, 2 * bc.y, 2 * bc.z, 1));
                    }
                    break;
                case 157417:   // batch 04: 1478777 x soft over the literal 17
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", 17f * ctx.UnityScale);
                    break;
                case 1009487:   // batch 04: 21471 x soft(depfade), mask.r
                    Layer(ctx, mat, tag, folder, X("mask"), "_MaskTex", "_MaskUV");
                    SetF(mat, "_UseMask", 1f);
                    SetF(mat, "_MaskChannel", 0f);
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", CX(e, "depfade", 17) * ctx.UnityScale);
                    break;
                case 225208: case 58135: case 1212451: case 53349:
                    // batch 04: 23507 fx-alpha (alpha x ramp(|N.V|) x diffade, AlphaRef, straight); 225208 / 58135 x soft(depdist); 1212451 x mask(uv1).r
                    SetF(mat, "_Unlit", 1f);
                    SetF(mat, "_UseEmission", 0f);
                    SetF(mat, "_UsePacked", 0f);
                    if (X("ramp") != null) { Layer(ctx, mat, tag, folder, X("ramp"), "_RampTex", null); SetF(mat, "_UseRamp", 1f); }
                    SetF(mat, "_AlphaScale", CX(e, "diffade", 1));
                    SetF(mat, "_AlphaTest", 1f);
                    SetF(mat, "_Cutoff", 1f / 255f);
                    if (e.Gw2.ContainsKey("depdist")) { SetF(mat, "_SoftFade", 1f); SetF(mat, "_DepDist", CX(e, "depdist", 17) * ctx.UnityScale); }
                    if (e.Amat == 1212451 && X("mask") != null)
                    {
                        Layer(ctx, mat, tag, folder, X("mask"), "_MaskTex", "_MaskUV");
                        SetF(mat, "_UseMask", 1f);
                        SetF(mat, "_MaskChannel", 0f);
                        SetF(mat, "_MaskUV", 1f);
                    }
                    if (e.Amat == 53349) { Vector4 m = CV(e, "modxcol", new Vector4(0.5f, 0.5f, 0.5f, 1)); SetColor(mat, "_Color", new Color(2 * m.x, 2 * m.y, 2 * m.z, 1)); }
                    break;
                case 619977:   // batch 04: 25628 (ramp colour) x soft over the literal 17
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", 17f * ctx.UnityScale);
                    break;
                case 49807:   // batch 05: 45354 premultiplied (no discard), fog to black
                    SetF(mat, "_AlphaPremultiply", 1f);
                    SetF(mat, "_AlphaTest", 0f);
                    SetF(mat, "_AdditiveFog", 1f);
                    SetF(mat, "_UseStep", 1f);
                    SetF(mat, "_StepMin", CX(e, "stepmin", 0.75));
                    SetVec(mat, "_StepCol", CV(e, "stepcol", new Vector4(1, 1, 1, 0)));
                    break;
                case 53920:   // batch 05: prop-lit (sat(2 D.a) fadedif clip) x 2 modxcol
                {
                    Vector4 m = CV(e, "modxcol", new Vector4(0.5f, 0.5f, 0.5f, 1));
                    SetColor(mat, "_Color", new Color(2 * m.x, 2 * m.y, 2 * m.z, 1));
                    break;
                }
                case 1465505:   // batch 09: 1676989 with the depth fade over the literal 17
                    SetF(mat, "_DepDist", 17f * ctx.UnityScale);
                    break;
                case 2037942:   // batch 09: 55051 + a soft fade (the distance fade to the fog colour, neardis / fardist, not ported)
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", CX(e, "depfade", 17) * ctx.UnityScale);
                    break;
                case 1764156:
                    // batch 06 (ps read 2026-11-07): the load-in dissolve; at rest (loadopt 0) GW2 draws none of it. Its shadow pass
                    // does not clip: off while the dissolve is on
                    SetF(mat, "_CxLoadIn", 1f);
                    SetVec(mat, "_CxH", CV(e, "loadopt", Vector4.zero));
                    Layer(ctx, mat, tag, folder, X("clouds"), "_DissolveTex", null);
                    SetF(mat, "_UnityScale", ctx.UnityScale);
                    mat.SetShaderPassEnabled("ShadowCaster", false);
                    break;
                case 1504135:
                    // batch 14 (ps read 2026-11-07): 740364 whose colours are the hsgldr rows' first column (colorl = (hsgldra.x, hsgldrb.x,
                    // hsgldrc.x), colorh = d / e / f); its noise taps read .r (740364: .g), not ported
                    SetVec(mat, "_FireColorL", new Vector4(CX(e, "hsgldra", 1), CX(e, "hsgldrb", 1), CX(e, "hsgldrc", 1), 1));
                    SetVec(mat, "_FireColorH", new Vector4(CX(e, "hsgldrd", 1), CX(e, "hsgldre", 1), CX(e, "hsgldrf", 1), 1));
                    break;
                case 43774:
                    // batch 01 (ps read 2026-11-07): discard T.a < 0.5, out = T: unlit, no vertex colour
                    SetF(mat, "_Unlit", 1f);
                    SetF(mat, "_AlphaTest", 1f);
                    SetF(mat, "_Cutoff", 0.5f);
                    break;
                case 57887:
                    // batch 01 (ps read 2026-11-07): 23507's fx-alpha (alpha x ramp(|N.V|) x diffade; no ramp exported: white) + a raw
                    // perturb at uv1 (difptrb, no x 2 - 1) + the mod at uv2 x 4 (the mod block's 2 x _Color 2) x ModelColor (1)
                    SetF(mat, "_Unlit", 1f);
                    SetF(mat, "_UseEmission", 0f);
                    SetF(mat, "_UsePacked", 0f);
                    SetF(mat, "_AlphaScale", CX(e, "diffade", 1));
                    Layer(ctx, mat, tag, folder, X("perturb") ?? e.Map("distortion"), "_PerturbTex", null);
                    SetF(mat, "_PerturbUV", 1f);
                    SetF(mat, "_PerturbSigned", 0f);
                    SetF(mat, "_BasePtrb", CX(e, "difptrb", 0));
                    Layer(ctx, mat, tag, folder, X("mod"), "_DetailMod", null);
                    SetF(mat, "_UseDetailMod", X("mod") != null ? 1f : 0f);
                    SetF(mat, "_DetailModUV", 2f);
                    SetF(mat, "_DetailModStrength", 1f);
                    SetColor(mat, "_Color", new Color(2, 2, 2, 1));
                    break;
            }
        }
    }
}
