// castlemist: AMAT census round r7 (batches 44-49, amat_census/read/batch_NN.md, ps read 2026-11-07). Routes this round's AMATs to
// GW2CensusR7.cginc (census mesh _CxMode 700-799, volume decal _VdMode 700-799, the void options _R7Void) and GW2CensusR7Particle.cginc
// (particle families 700-799), plus id maps onto existing families / modes. Hooks: CastlemistCensus.cs (IsCensusFx / CensusFx,
// IsCensusVolDecal / CensusVolDecal, CensusParticle, CensusParticleTweaks, CensusMeshTweaks) and CastlemistMaterials.cs (FamilyOf, the
// read-particle warning, Void). The ledger is amat_census/integrate_r7.md. Many of these AMATs are old shaders without material
// constants or are in no export yet: their texture roles are guessed from the spec's names, then by slot order (R7Tex), UNPROVEN.

using System.Collections.Generic;
using UnityEngine;

namespace Castlemist
{
    public static partial class CastlemistMaterials
    {
        /// Census mesh effects of round r7: AMAT -> (_CxMode, _VdSub). Modes < 700 are existing census modes.
        static readonly Dictionary<long, Vector2Int> R7FxMode = new Dictionary<long, Vector2Int>
        {
            // batch 44
            { 76913, new Vector2Int(700, 0) },
            { 228435, new Vector2Int(701, 0) }, { 194278, new Vector2Int(701, 1) }, { 635765, new Vector2Int(701, 2) }, { 195092, new Vector2Int(701, 3) },
            { 681335, new Vector2Int(702, 0) }, { 1108507, new Vector2Int(702, 1) },
            { 959403, new Vector2Int(703, 1) }, { 959652, new Vector2Int(703, 2) }, { 1126783, new Vector2Int(703, 3) },
            // batch 45
            { 49891, new Vector2Int(701, 4) }, { 16060, new Vector2Int(704, 0) }, { 216951, new Vector2Int(704, 1) },
            { 25626, new Vector2Int(705, 0) }, { 185229, new Vector2Int(706, 0) },
            // batch 46
            { 591742, new Vector2Int(716, 0) }, { 1767754, new Vector2Int(717, 0) }, { 3806811, new Vector2Int(718, 0) },
            { 2666793, new Vector2Int(719, 0) }, { 2247103, new Vector2Int(720, 0) }, { 2242293, new Vector2Int(720, 1) },
            // batch 47
            { 2141139, new Vector2Int(7, 0) },   // = 977534 (B02-M3) without fog (not ported: fogged)
            { 674708, new Vector2Int(708, 0) }, { 2672202, new Vector2Int(709, 0) }, { 1996480, new Vector2Int(710, 0) }, { 1996481, new Vector2Int(711, 0) },
            { 2055649, new Vector2Int(730, 0) }, { 2286749, new Vector2Int(731, 0) }, { 3771082, new Vector2Int(731, 0) }, { 2485640, new Vector2Int(732, 0) },
            // batch 48
            { 2485853, new Vector2Int(733, 0) }, { 2286372, new Vector2Int(733, 1) },
            // batch 49
            { 3376105, new Vector2Int(700, 1) }, { 1998487, new Vector2Int(707, 0) }, { 3804165, new Vector2Int(703, 4) },
            { 2211967, new Vector2Int(708, 1) }, { 1766540, new Vector2Int(712, 0) }, { 2037985, new Vector2Int(713, 0) },
            { 591285, new Vector2Int(714, 0) }, { 591258, new Vector2Int(714, 1) }, { 3646776, new Vector2Int(715, 0) },
        };

        /// Census volume decals of round r7: AMAT -> (_VdMode, _VdSub). Modes < 700 are existing census modes.
        static readonly Dictionary<long, Vector2Int> R7VdMode = new Dictionary<long, Vector2Int>
        {
            // batch 45
            { 2592365, new Vector2Int(23, 0) },   // = 919273's flow decal tier 0 + fogamt (not ported)
            { 1761203, new Vector2Int(704, 0) }, { 588206, new Vector2Int(705, 0) }, { 1998377, new Vector2Int(706, 0) }, { 957855, new Vector2Int(707, 0) },
            // batch 46
            { 157440, new Vector2Int(700, 0) }, { 757251, new Vector2Int(700, 1) }, { 525825, new Vector2Int(701, 0) },
            { 2332198, new Vector2Int(702, 0) }, { 1761480, new Vector2Int(702, 1) }, { 757103, new Vector2Int(703, 0) },
            { 757183, new Vector2Int(708, 0) }, { 1761013, new Vector2Int(709, 0) },
        };

        /// Census particles of round r7: AMAT -> family (700+ are GW2CensusR7Particle.cginc's) and its _PtcSub.
        static readonly Dictionary<long, Vector2Int> R7Particle = new Dictionary<long, Vector2Int>
        {
            // family 700: fade variants
            { 43025, new Vector2Int(700, 0) }, { 515981, new Vector2Int(700, 1) }, { 59136, new Vector2Int(700, 2) }, { 1507969, new Vector2Int(700, 3) },
            { 1762774, new Vector2Int(700, 4) }, { 2503202, new Vector2Int(700, 5) }, { 3806530, new Vector2Int(700, 6) }, { 3707517, new Vector2Int(700, 7) },
            { 224394, new Vector2Int(701, 0) },
            // family 702: family 1 variants (blend colour ramp)
            { 2292503, new Vector2Int(702, 0) }, { 1996483, new Vector2Int(702, 1) }, { 1996484, new Vector2Int(702, 1) }, { 1996482, new Vector2Int(702, 2) },
            { 2069377, new Vector2Int(702, 3) }, { 2069378, new Vector2Int(702, 4) },
            // family 703: B47-SKYWIN
            { 3707651, new Vector2Int(703, 0) }, { 3769345, new Vector2Int(703, 1) }, { 3707652, new Vector2Int(703, 2) }, { 3804795, new Vector2Int(703, 3) }, { 3806559, new Vector2Int(703, 4) },
            { 2778577, new Vector2Int(704, 0) }, { 1498571, new Vector2Int(705, 0) }, { 1383306, new Vector2Int(705, 1) },
            { 1764851, new Vector2Int(706, 0) }, { 339332, new Vector2Int(707, 0) }, { 3707331, new Vector2Int(708, 0) },
            // code-identical / near variants of existing families (the family's own setup; the tweaks below)
            { 3028389, new Vector2Int((int)ParticleFamily.Fade, 0) },        // batch 44 451f: = 1601524
            { 228470, new Vector2Int((int)ParticleFamily.Fade, 0) },         // batch 44 a742: = 19255 without the fog
            { 2592232, new Vector2Int((int)ParticleFamily.Soft, 0) },        // batch 47 0da0: = 680919 + fogamt (not ported)
            { 2591656, new Vector2Int((int)ParticleFamily.TripleMask, 0) },  // batch 47 62c9: = 2491268 + fogamt (not ported)
            { 2591657, new Vector2Int((int)ParticleFamily.ScrollMask, 0) },  // batch 46 72d9: = 2292464 + fogamt (not ported)
            { 2498640, new Vector2Int((int)ParticleFamily.ScrollMask, 0) },  // batch 46 b12c: = 2292464 + a DYE-W on t0 (not ported)
            { 560848, new Vector2Int((int)ParticleFamily.LitStep, 0) },      // batch 46 fff2: = 560796 (mode 8) without the frame blend
            { 51323, new Vector2Int((int)ParticleFamily.LitStep, 0) },       // batch 46 b436: = 1377633 (mode 3); height fade, 2 color tint not ported
        };

        static bool R7FamilyOf(MaterialsFile.MaterialEntry e, out ParticleFamily f)
        {
            f = ParticleFamily.Basic;
            if (!R7Particle.TryGetValue(e.Amat, out Vector2Int v)) return false;
            f = (ParticleFamily)v.x;
            return true;
        }

        static bool R7IsReadParticle(long amat) { return R7Particle.ContainsKey(amat); }

        /// A material's texture by the spec's role names, else by slot order (baseColor, then the extras): UNPROVEN for the old shaders
        static MaterialsFile.MapRef R7Tex(MaterialsFile.MaterialEntry e, int slot, params string[] roles)
        {
            foreach (string r in roles)
            {
                MaterialsFile.MapRef m = e.Map(r);
                if (m != null) return m;
                MaterialsFile.Extra x = e.ExtraOf(r);
                if (x != null) return x.Map;
            }
            var all = new List<MaterialsFile.MapRef>();
            if (e.Map("baseColor") != null) all.Add(e.Map("baseColor"));
            foreach (MaterialsFile.Extra x in e.Extras) all.Add(x.Map);
            return slot < all.Count ? all[slot] : null;
        }

        /// The first of @p names the material carries (component @p c), else @p fb (the specs spell some constants in mixed case)
        static float R7C(MaterialsFile.MaterialEntry e, double fb, int c, params string[] names)
        {
            foreach (string n in names)
            {
                string k = CN(e, n);
                if (e.Gw2.ContainsKey(k) || e.Gw2Vectors.ContainsKey(k)) return (float)e.Const(k, c, fb);
                k = CN(e, n.ToLowerInvariant());
                if (e.Gw2.ContainsKey(k) || e.Gw2Vectors.ContainsKey(k)) return (float)e.Const(k, c, fb);
            }
            return (float)fb;
        }

        static void R7DyeRows(Material mat, MaterialsFile.MaterialEntry e)
        {
            string[] rows = { "hsmnta", "hsmntb", "hsmntc", "hsmntd", "hsmnte", "hsmntf", "hsmntg", "hsmnth", "hsmnti", "hsmntl", "hsmntm", "hsmntn" };
            for (int k = 0; k < 12; k++)
            {
                int ch = k / 3 + 1, row = k % 3;
                Vector4 id = new Vector4(row == 0 ? 1 : 0, row == 1 ? 1 : 0, row == 2 ? 1 : 0, 0);
                SetVec(mat, "_Dye" + ch + (row == 0 ? "R" : row == 1 ? "G" : "B"), CV(e, rows[k], id));
            }
        }

        /// The void layers' maps and constants (2577357's names, as Void()) for the void-lite modes 730-733
        static void R7VoidLayers(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, int flowSlot, int flowbSlot, int noiseSlot)
        {
            Layer(ctx, mat, tag, folder, R7Tex(e, flowSlot, "flow"), "_VoidFlow", null);
            Layer(ctx, mat, tag, folder, R7Tex(e, flowbSlot, "flowb"), "_VoidFlowB", null);
            Layer(ctx, mat, tag, folder, R7Tex(e, noiseSlot, "noise"), "_VoidNoise", null);
            float C(string n, double d) { return (float)e.Const(n, 0, d); }
            SetVec(mat, "_VoidBot", new Vector4(C("botscal", 4), C("btptspd", 0.1), C("botdist", 0.4), C("btptstr", 0.38)));
            SetVec(mat, "_VoidBotScroll", new Vector4(C("botscru", 0), C("botscrv", 0), C("botmult", 1), 0f));
            SetVec(mat, "_VoidMid", new Vector4(C("midscal", 0.5), C("midptsp", -0.1), C("middist", 0.2), C("mdptstr", 0.6)));
            SetVec(mat, "_VoidMidScroll", new Vector4(C("midscru", 0), C("midscrv", 0.05), C("midmult", 1), 0f));
            SetVec(mat, "_VoidTop", new Vector4(C("topscal", 1), C("tpptspd", 0.1), C("topdist", -0.06), C("tpptstr", 0)));
            SetVec(mat, "_VoidTopScroll", new Vector4(C("topscru", 0.2), C("topscrv", 0), C("topmult", 2), 0f));
        }

        /// CensusFx's r7 modes (700+): maps and constants; CensusFx already set _UseCensusFx, _CxMode, _Unlit, the queue, _Cutoff, _MainTex
        static void CensusR7Fx(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, int m)
        {
            int sub = R7FxMode[e.Amat].y;
            SetF(mat, "_VdSub", sub);
            void L(int slot, string tex, params string[] roles) { Layer(ctx, mat, tag, folder, R7Tex(e, slot, roles), tex, null); }
            Vector4 V(string n, Vector4 fb) { return CV(e, n, fb); }
            float X(string n, double fb) { return CX(e, n, fb); }
            switch (m)
            {
                case 700:
                    SetVec(mat, "_SwColor", sub == 0 ? new Vector4(0.298039f, 0.741176f, 1f, 0.5f) : V("color", Vector4.one));
                    break;
                case 701:
                    if (sub == 0) { L(1, "_DetailMod", "mod", "detail"); L(2, "_RampTex", "ramp", "fresnel"); }
                    else if (sub == 1) { L(0, "_FrPerturb", "perturb"); L(1, "_MainTex", "diffuse"); L(2, "_MaskTex", "mask", "alpha"); }
                    else if (sub == 2) { L(0, "_DetailMod", "mod", "detail"); L(1, "_MainTex", "diffuse"); }
                    else if (sub == 4) L(1, "_MaskTex", "mask", "mod");
                    break;
                case 702:
                    L(1, "_FrPerturb", "noise", "perturb"); L(2, "_MaskTex", "mask"); L(3, "_RampTex", "ramp");
                    SetVec(mat, "_CxA", sub == 0 ? new Vector4(0.01f, 0.04f, 0.3f, 1.666667f) : new Vector4(0.01f, 0.02f, 0.2f, 1.25f));
                    break;
                case 703:
                    L(1, "_FrPerturb", "perturb", "flow"); L(2, "_MaskTex", "mask", "cutout"); L(3, "_VdTex", "color", "colour", "diffuseb");
                    if (sub == 4)
                    {
                        SetVec(mat, "_CxA", new Vector4(X("scalep", 1), X("pscroll", 0), X("dscroll", 0), X("scaletr", 1)));
                        SetVec(mat, "_CxB", new Vector4(X("scale", 1), (float)e.Const("scroll", 0, 0), (float)e.Const("scroll", 1, 0), 0));
                        SetVec(mat, "_SwColor", V("dcolor", Vector4.one));
                        SetVec(mat, "_CxC", V("rimcolo", Vector4.one));
                    }
                    break;
                case 706:
                    L(1, "_MainTex", "tint", "diffuse");
                    Layer(ctx, mat, tag, folder, e.Map("normal") ?? R7Tex(e, 0), "_BumpMap", null);
                    break;
                case 707:   // the TriFresnel extension (round r7): 1998487
                    L(1, "_FrPerturb", "perturb", "flow"); L(2, "_MaskTex", "mask");
                    SetVec(mat, "_CxA", V("sclspd", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxB", new Vector4(X("edgthik", 1), X("depdist", 17), (float)e.Const("fadeh", 0, 0), (float)e.Const("fadeh", 1, 1)));
                    SetVec(mat, "_CxC", new Vector4(0, X("opacity", 1), 0, 0));
                    SetVec(mat, "_SwColor", V("color", Vector4.one));
                    break;
                case 708:
                    Layer(ctx, mat, tag, folder, e.Map("normal"), "_BumpMap", null);
                    L(2, "_VdTex", "noise");
                    if (sub == 0)
                    {
                        SetVec(mat, "_SwColor", V("repcolr", Vector4.one));
                        SetVec(mat, "_CxA", new Vector4(X("repfade", 1), X("perturb", 0), X("fadeupd", 0), X("fadeupw", 1)));
                        SetVec(mat, "_CxB", new Vector4(X("anim", 0), 0, 0, X("depdist", 17)));
                    }
                    else
                    {
                        SetVec(mat, "_SwColor", V("colr", Vector4.one));
                        SetVec(mat, "_CxA", new Vector4(X("fader", 1), 0, 0, 1));
                        SetVec(mat, "_CxB", new Vector4(0, 0, 0, 17));
                    }
                    break;
                case 709:
                    L(1, "_MaskTex", "mask"); L(2, "_FrPerturb", "perturb");
                    SetVec(mat, "_CxA", new Vector4(X("gloscrl", 0), X("scale", 0), X("amglow", 1), X("perturb", 0)));
                    SetVec(mat, "_CxB", new Vector4((float)e.Const("goffset", 0, 0), (float)e.Const("goffset", 1, 0), (float)e.Const("gloscl", 0, 1), (float)e.Const("gloscl", 1, 1)));
                    SetVec(mat, "_CxC", new Vector4(X("dfade", 0), 0, 0, 0));
                    { Vector4 c = V("glocol", Vector4.one); c.w = X("igover", 1); SetVec(mat, "_SwColor", c); }
                    break;
                case 710:
                    L(1, "_FrRamp", "fresnel", "ramp"); L(2, "_RampTex", "blndcol", "blend");
                    SetVec(mat, "_CxA", V(CN(e, "uva"), new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxB", V("uvb", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxC", new Vector4(X("depth", 17), X("texmod", 1), X("blndcol", 0), 0));
                    SetVec(mat, "_SwColor", V(CN(e, "rima"), Vector4.zero));
                    break;
                case 711:
                    L(1, "_FrRamp", "fresnel", "ramp"); L(2, "_MaskTex", "mask"); L(3, "_VdTex", "noise"); L(4, "_FrPerturb", "perturb"); L(5, "_RampTex", "blndcol", "blend");
                    SetVec(mat, "_CxA", new Vector4(X("ptrbu", 0), X("ptrbv", 0), X("perturb", 0), X("nintens", 1)));
                    SetVec(mat, "_CxC", new Vector4(0, 0, X("blndcol", 0), 0));
                    break;
                case 712:
                    L(1, "_FlowTex", "flow"); L(2, "_RampTex", "ramp"); L(3, "_MaskTex", "mask", "edge");
                    SetVec(mat, "_CxA", new Vector4(X("flowspd", 0), X("flow", 0), X("pedge", 0), X("colorsp", 0)));
                    break;
                case 713:
                    L(1, "_FrPerturb", "perturb"); L(2, "_VdTex", "noise");
                    SetVec(mat, "_CxA", new Vector4(X("flicker", 1), X("frequen", 1), X("nscale", 1), X("perturb", 0)));
                    SetVec(mat, "_SwColor", V("color", Vector4.one));
                    break;
                case 714:
                    L(1, "_FrPerturb", "perturb", "anim"); L(2, "_VdTex", "sparkle", "sparklea"); L(3, "_SwB", "sparkleb"); L(4, "_MaskTex", "mask");
                    SetVec(mat, "_CxA", new Vector4(X("spkspd", 0), X("ssize", 1), X("fanim", 0), X("fade", 1)));
                    SetVec(mat, "_SwColor", V("dcolor", Vector4.one));
                    break;
                case 715:
                    L(1, "_FrRamp", "fresnel", "ramp");
                    SetVec(mat, "_SwColor", V("dcolor", Vector4.one));
                    break;
                case 716:
                    L(1, "_VdTex", "detail"); L(2, "_MaskTex", "mask");
                    SetVec(mat, "_CxA", new Vector4(X("pulsesp", 0), X("pulsesc", 0), X("depdist", 0), 0));
                    SetVec(mat, "_SwColor", V("addcol", Vector4.one));
                    break;
                case 717:
                    SetVec(mat, "_SwColor", V("addcolr", Vector4.one));
                    SetVec(mat, "_CxA", new Vector4(X("smstmin", 0), X("smstmax", 1), 0, 0));
                    break;
                case 718:
                    L(1, "_VdTex", "seer", "overlay");
                    SetVec(mat, "_CxA", V("macrouv", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxB", V("seertil", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxC", new Vector4((float)e.Const("alpstp", 0, 0), (float)e.Const("alpstp", 1, 1), X("macnorm", 0), X("prjnorm", 0)));
                    SetVec(mat, "_CxD", new Vector4((float)e.Const("edgefal", 0, 0), (float)e.Const("edgefal", 1, 1), 0, 0));
                    SetVec(mat, "_SwColor", V("edgcolr", Vector4.one));
                    break;
                case 719:
                    L(1, "_SwB", "layera2"); L(2, "_VdTex", "layerb"); L(3, "_MaskTex", "mask");
                    SetVec(mat, "_CxA", V("ascroll", Vector4.zero));
                    SetVec(mat, "_CxB", V("bscroll", Vector4.zero));
                    SetVec(mat, "_CxC", new Vector4(X("tiling", 1), X("numpixl", 16), X("smthstp", 0.1), 0));
                    SetVec(mat, "_CxD", new Vector4(X("alprngl", 0), X("alprngh", 1), 0, 0));
                    SetVec(mat, "_CxE", V("blackbk", Vector4.zero));
                    SetVec(mat, "_CxF", V("aedge", Vector4.one));
                    SetVec(mat, "_CxG", V("bedge", Vector4.one));
                    break;
                case 720:
                    L(1, "_MaskTex", "mask"); L(2, "_FlowTex", "flowa", "flow"); L(3, "_FrPerturb", "flowb");
                    SetVec(mat, "_CxA", new Vector4(X("ascale", 1), X("ascrolu", 0), X("ascrolv", 0), X("bflow", 0)));
                    SetVec(mat, "_CxB", new Vector4(X("bscale", 1), X("bscrolu", 0), X("bscrolv", 0), X("dflow", 0)));
                    SetVec(mat, "_CxC", new Vector4(X("dscale", 1), X("dscrolu", 0), X("dscrolv", 0), X("diffpow", 1)));
                    SetVec(mat, "_CxD", new Vector4(X("mflow", 0), X("depfade", 0), X("diffade", 1), X("add", 1)));
                    SetVec(mat, "_CxE", V("colrmid", Vector4.one));
                    SetVec(mat, "_CxF", V("colrlow", Vector4.zero));
                    SetVec(mat, "_CxG", V("colrhig", Vector4.one));
                    SetVec(mat, "_CxH", new Vector4(X("stepmax", 1), 0, 0, 0));
                    break;
                case 730:
                    R7VoidLayers(ctx, mat, tag, folder, e, 1, 2, 3);
                    SetVec(mat, "_CxA", new Vector4((float)e.Const("dyedot", 0, 0.5), (float)e.Const("dyedot", 1, 0.5), 0, 0));
                    break;
                case 731: case 732: case 733:
                    R7VoidLayers(ctx, mat, tag, folder, e, 0, 1, 2);
                    L(3, "_MaskTex", "dyemask", "dyemaska", "mask");
                    L(4, "_VdTex", "dyemaskb", "maskb");
                    R7DyeRows(mat, e);
                    bool ab = m == 731 || (m == 733 && sub == 1);
                    SetVec(mat, "_CxB", V(ab ? "diffa" : "diff", Vector4.one));
                    SetVec(mat, "_CxC", V("diffb", Vector4.one));
                    SetVec(mat, "_CxD", V("diffab", Vector4.one));
                    SetVec(mat, "_CxE", V("diffbb", Vector4.one));
                    // census phase 3: 733's DyeSeq palettes are drawn (GW2CensusR7.cginc); 3771082 / 2485640 / 2286372's ripple / rise band is
                    // r4's (CensusR4 rows, added to this block's output as cm_R4Emit)
                    break;
            }
        }

        /// CensusVolDecal's r7 modes (700+): CensusVolDecal set the block, the queue, _MainTex, volcove / volcolo and the step defaults
        static void CensusR7VolDecal(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, int vm, int sub)
        {
            void L(int slot, string tex, params string[] roles) { Layer(ctx, mat, tag, folder, R7Tex(e, slot, roles), tex, null); }
            Vector4 V(string n, Vector4 fb) { return CV(e, n, fb); }
            float X(string n, double fb) { return CX(e, n, fb); }
            SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
            switch (vm)
            {
                case 701: L(1, "_VdTex", "mask"); break;
                case 702:
                    if (sub == 0) SetVec(mat, "_VdAdmult", new Vector4(X("pulsint", 0.6), X("volfade", 1), 0, 0));
                    else { L(1, "_VdTex", "mask", "glowmask"); SetVec(mat, "_VdAdmult", new Vector4(0, 1, X("glwamnt", 0), 0)); SetVec(mat, "_SwColor", V("glwcol", Vector4.one)); }
                    break;
                case 703:
                    SetVec(mat, "_VdStepmin", new Vector4((float)e.Const("smostep", 2, 0.75), 0, 0, 0));
                    SetVec(mat, "_VdStepcol", new Vector4((float)e.Const("smostep", 1, 1), 0, 0, (float)e.Const("smostep", 0, 0)));
                    break;
                case 704:   // 1761203: mode 10's setup (544825: panimu, panimv, decptrb; the perturb t1)
                    L(1, "_VdTex", "perturb");
                    SetVec(mat, "_PxScroll", new Vector4(X("panimu", 0), X("panimv", 0), X("decptrb", 0), 0));
                    break;
                case 705:
                    L(1, "_VdTex", "mask");
                    SetVec(mat, "_SwColor", V("owncolr", Vector4.one));
                    SetVec(mat, "_PxAdd", V("capcolr", Vector4.one));
                    SetVec(mat, "_VdAdmult", new Vector4((float)e.Const("control", 0, 0), (float)e.Const("control", 1, 0), 0, 0));
                    ctx.Warnings.Add(tag + ": 588206 control " + e.Const("control", 0, 0) + " at rest (runtime-driven capture progress, UNPROVEN)");
                    break;
                case 706:
                    L(1, "_SwB", "layertw", "layerb"); L(2, "_RampTex", "layerth", "layerc"); L(3, "_VdTex", "flow"); L(4, "_MaskTex", "mask");
                    SetVec(mat, "_PxScroll", V("layeron", new Vector4(1, 0, 0, 0)));
                    SetVec(mat, "_PxPar", V("layertw", new Vector4(1, 0, 0, 0)));
                    SetVec(mat, "_PxAdd", V("layerth", new Vector4(1, 0, 0, 0)));
                    SetVec(mat, "_VdUvscale", new Vector4((float)e.Const("sclflow", 0, 1), (float)e.Const("sclflow", 1, 1), 0, 0));
                    break;
                case 707:
                    L(1, "_MaskTex", "mask"); L(2, "_SwB", "glow"); L(3, "_VdTex", "perturb");
                    SetVec(mat, "_PxScroll", new Vector4((float)e.Const("ptscale", 0, 1), (float)e.Const("ptscale", 1, 1), (float)e.Const("scrollp", 0, 0), (float)e.Const("scrollp", 1, 0)));
                    SetVec(mat, "_PxPar", new Vector4(X("gpertur", 0), X("gstepl", 0), X("gsteph", 1), X("rampon", 0)));
                    SetVec(mat, "_PxAdd", V("glowc", Vector4.one));
                    SetVec(mat, "_VdUvscale", new Vector4((float)e.Const("scaleuv", 0, 1), (float)e.Const("scaleuv", 1, 1), X("perturb", 0), 0));
                    SetVec(mat, "_VdStepmin", new Vector4(X("stepl", 0), X("steph", 1), 0, 0));
                    break;
                case 708:
                    L(1, "_SwB", "modb", "diffuseb"); L(2, "_MaskTex", "mask"); L(3, "_VdTex", "perturb");
                    SetVec(mat, "_PxScroll", V("modxscr", Vector4.zero));
                    SetVec(mat, "_PxPar", V("modxsp", new Vector4(1, 0, 1, 0)));
                    SetVec(mat, "_PxAdd", new Vector4((float)e.Const("ptrbscr", 0, 0), (float)e.Const("ptrbscr", 1, 0), X("ptrbscl", 1), X("masptrb", 0)));
                    SetVec(mat, "_SwColor", V("modxcol", Vector4.one));
                    SetVec(mat, "_VdUvscale", V("modbcol", Vector4.one));
                    break;
                case 709:
                    SetVec(mat, "_VdAdmult", V("rate", Vector4.zero));
                    break;
            }
        }

        /// CensusParticle's r7 families (700+): maps and constants (CensusParticle bound _MainTex and _FrameBlend 0)
        static void CensusR7Particle(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, ParticleFamily fam)
        {
            int f = (int)fam, sub = R7Particle[e.Amat].y;
            SetF(mat, "_PtcSub", sub);
            void L(int slot, string tex, params string[] roles) { Layer(ctx, mat, tag, folder, R7Tex(e, slot, roles), tex, null); }
            Vector4 V(string n, Vector4 fb) { return CV(e, n, fb); }
            float X(string n, double fb) { return CX(e, n, fb); }
            switch (f)
            {
                case 700:
                    if (sub == 2) { L(1, "_MaskTex", "mask"); SetF(mat, "_FrameBlend", 1f); }
                    else if (sub == 4) L(1, "_MaskTex", "mask");
                    else if (sub == 5) L(1, "_MaskTex", "ramp", "fresnel");
                    else if (sub == 6)
                    {
                        Layer(ctx, mat, tag, folder, R7Tex(e, 1, "perturb") ?? e.Map("distortion"), "_PerturbTex", null);
                        L(2, "_LayerTex", "projection", "color");
                        SetVec(mat, "_PtcPert", new Vector4(X("perturb", 0), 0, 0, 0));
                        SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("ptscrll", 0, 0), (float)e.Const("ptscrll", 1, 0), 0, 0));
                        SetVec(mat, "_PtcRotB", V("projuv", new Vector4(1, 1, 0, 0)));
                    }
                    else if (sub == 7) SetVec(mat, "_PtcRot", V("camdist", new Vector4(0, 1, 1e6f, 1e6f + 1)));
                    break;
                case 702:
                    if (sub == 0)
                    {
                        Layer(ctx, mat, tag, folder, e.Map("normal") ?? R7Tex(e, 1, "perturb"), "_PerturbTex", null);
                        L(2, "_MaskTex", "mask");
                        SetVec(mat, "_PtcPert", new Vector4(X("perturb", 0), X("pscale", 1), X("anim", 0), 0));
                    }
                    else
                    {
                        L(1, "_LayerTex", "blndcol", "blend", "ramp");
                        SetVec(mat, "_PtcRot", new Vector4(X("blndcol", 0), X("blndmin", 0), X("blndmax", 1), X("glwover", 1)));
                    }
                    break;
                case 703:
                    L(1, "_PerturbTex", "perturb"); L(2, "_MaskTex", "mask"); L(3, "_LayerTex", "background", "sky"); L(4, "_AddTex", "overlay");
                    SetVec(mat, "_PtcRot", new Vector4(X("zotile", 1), X("bpscale", 0), X("bgovrb", 1), X("movrb", 1)));
                    SetVec(mat, "_PtcRotB", new Vector4(X("step", 0.75), X("fadedif", 1), 0, 0));
                    SetVec(mat, "_PtcColor", V("backcol", Vector4.one));
                    SetVec(mat, "_PtcGlowA", V(CN(e, "colora"), Vector4.one));
                    SetVec(mat, "_PtcGlowB", V("colorb", Vector4.one));
                    SetVec(mat, "_PtcLitK", V("colorc", Vector4.one));
                    SetVec(mat, "_PtcMlt", V("colorr", new Vector4(0, 1, 0, 1)));
                    SetVec(mat, "_PtcDistAmt", V("maskcol", Vector4.zero));
                    break;
                case 704:
                    L(1, "_MaskTex", "mask"); L(2, "_LayerTex", "noisecolor", "noise"); L(3, "_AddTex", "noisemask"); L(4, "_PerturbTex", "noiseamount");
                    SetF(mat, "_StepMin", X("step", 0.75));
                    SetF(mat, "_AlphaScale", X("fadedif", 1));
                    SetVec(mat, "_PtcPert", new Vector4(R7C(e, 0, 0, "NoiseCa"), R7C(e, 0, 0, "noiseba"), R7C(e, 0, 0, "noiseam"), R7C(e, 1, 0, "apowcol")));
                    SetVec(mat, "_PtcColor", V("modxcol", Vector4.one));
                    SetVec(mat, "_PtcMlt", new Vector4(R7C(e, 0, 0, "ColorMA"), 0, 0, 0));
                    break;
                case 705:
                {
                    float us = ctx.UnityScale;
                    Vector4 w = V("lfworld", Vector4.zero);   // GW2 world (x, y, z down) -> Unity (x, -z, y) x UnityScale; map frame UNPROVEN
                    SetVec(mat, "_PtcRot", new Vector4(w.x * us, -w.z * us, w.y * us, 1));
                    SetVec(mat, "_PtcRotB", new Vector4((float)e.Const("fadeban", 0, 0.5), (float)e.Const("fadeban", 1, 1), 0, 0));
                    SetF(mat, "_FrameBlend", sub == 0 ? 1f : 0f);
                    break;
                }
                case 706:
                    SetVec(mat, "_PtcRot", V("crssm", new Vector4(1, 1, 0, 0)));
                    break;
                case 707:
                    Layer(ctx, mat, tag, folder, e.Map("normal") ?? R7Tex(e, 2), "_BumpMap", null);
                    L(3, "_MaskTex", "mask");
                    SetF(mat, "_StepMin", X("step", 0.75));
                    SetF(mat, "_AlphaScale", X("fadedif", 1));
                    SetVec(mat, "_PtcRot", new Vector4(X("pscale", 1), 0, 0, 0));
                    SetVec(mat, "_PtcColor", V("cubecol", Vector4.one));
                    break;
                case 708:
                    L(2, "_MainTex", "color", "diffuse"); L(0, "_PerturbTex", "noise"); L(1, "_MaskTex", "tile"); L(3, "_LayerTex", "flash");
                    SetVec(mat, "_PtcRot", V("flasht", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_PtcRotB", V("distspd", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_PtcMlt", V("tiling", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_PtcGlowA", V("acolor", Vector4.one));
                    SetVec(mat, "_PtcGlowB", V("bcolor", Vector4.one));
                    SetVec(mat, "_PtcPert", new Vector4(X("distsz", 0), 0, 0, 0));
                    break;
            }
        }

        /// Options for this round's ids mapped onto existing particle families (called from CensusParticleTweaks)
        static void CensusR7ParticleTweaks(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, ParticleFamily fam)
        {
            switch (e.Amat)
            {
                case 228470: SetF(mat, "_PtcVcColour", 1f); break;   // = 19255: x 2 vc (GW2's fog dropped here: fogged)
                case 2592232:   // = 680919 (+ fogamt, not ported)
                    SetF(mat, "_PtcSoftPert", 1f);
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("perturb", 0, 0), (float)e.Const("pscale", 0, 1), (float)e.Const("anim", 0, 0), 0));
                    Layer(ctx, mat, tag, folder, e.Map("normal"), "_PerturbTex", null);
                    break;
                case 560848:   // = 560796 (LitStep mode 8) sampling t0 / t1 once
                    SetF(mat, "_PtcLitMode", 8f);
                    Layer(ctx, mat, tag, folder, e.Map("normal"), "_LayerTex", null);
                    SetVec(mat, "_PtcColor", CV(e, "ambcol", new Vector4(0, 0, 0, 1)));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case 51323:   // = 1377633 (LitStep mode 3); its height fade (pfades) and 2 color tint not ported
                    SetF(mat, "_PtcLitMode", 3f);
                    ctx.Warnings.Add(tag + ": 51323 height fade and 2 color tint not ported");
                    break;
                case 2591656: case 2591657:
                    if (e.Gw2.ContainsKey("fogamt")) ctx.Warnings.Add(tag + ": fogamt not ported (fogged fully)");
                    break;
                case 2498640: ctx.Warnings.Add(tag + ": 2498640 DYE-W on t0 (t6 mask) not ported"); break;
            }
        }

        /// Options for this round's mesh ids on existing paths (called from CensusMeshTweaks, every GW2 mesh material)
        static void CensusR7MeshTweaks(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            if (e.Amat != 2602785 && e.Amat != 3375858) { SetF(mat, "_R7Void", 0f); SetF(mat, "_R7VoidNoiseR", 0f); }
            switch (e.Amat)
            {
                case 217980: case 633187:
                    // batch 44 4d5a / 3e72: 43774 (unlit holes) with the cut on sat(2 T.a) < 0.5 = T.a < 0.25; 633187 without the fog (fogged)
                    SetF(mat, "_Unlit", 1f);
                    SetF(mat, "_AlphaTest", 1f);
                    SetF(mat, "_Cutoff", 0.25f);
                    break;
            }
        }

        /// The void family options (called at the end of Void(); round r7 owns the void body): see CensusR7VoidSurface (GW2CensusR7.cginc)
        static void CensusR7Void(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            float X(string n, double fb) { return CX(e, n, fb); }
            if (e.Amat == 2602785)
            {
                // batch 47 b1e8: _VoidReveal; bottom noise .r. t10 (the world tile) by role, else slot 10 (UNPROVEN)
                SetF(mat, "_R7Void", 1f);
                SetF(mat, "_R7VoidNoiseR", 1f);
                Layer(ctx, mat, tag, folder, R7Tex(e, 10, "wstile", "worldtile", "tile"), "_MaskTex", null);
                Vector4 dp = CV(e, "dpthval", new Vector4(0, 1, 0, 1));
                float dm = X("distmod", 1);
                SetVec(mat, "_R7VoidA", CV(e, "macrouv", new Vector4(1, 1, 0, 0)));
                SetVec(mat, "_R7VoidB", CV(e, "flow", Vector4.zero));
                SetVec(mat, "_R7VoidC", dp * (100 * dm));
                SetVec(mat, "_R7VoidD", new Vector4((float)e.Const("flowamt", 0, 0), (float)e.Const("flowamt", 1, 0), X("swirl", 0), X("scnefog", 0)));
                SetVec(mat, "_R7VoidE", new Vector4((float)e.Const("wstileb", 0, 1), (float)e.Const("wstileb", 1, 1), 0, 0));
                SetVec(mat, "_R7VoidF", CV(e, "dpthcol", Vector4.zero));
                if (e.Gw2.ContainsKey("fogamt")) ctx.Warnings.Add(tag + ": 2602785 fogamt not ported");
            }
            else if (e.Amat == 3375858)
            {
                // batch 48 3079: _VoidLit + _VoidDissolve; t10 the void mask, t11 the dissolve, t2 the glow map (unperturbed add)
                SetF(mat, "_R7Void", 2f);
                Layer(ctx, mat, tag, folder, R7Tex(e, 10, "voidmask", "mask"), "_MaskTex", null);
                Layer(ctx, mat, tag, folder, R7Tex(e, 11, "dissolve"), "_DissolveTex", null);
                SetVec(mat, "_R7VoidA", new Vector4(X("dissolv", 0), X("disssiz", 0), X("disscon", 1), X("glowstr", 1)));
                SetVec(mat, "_R7VoidF", CV(e, "disscol", Vector4.one));
            }
        }
    }
}
