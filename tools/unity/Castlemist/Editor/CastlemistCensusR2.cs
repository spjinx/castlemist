// castlemist: AMAT census round r2 (batches 16-20; amat_census/read/batch_16..20.md, ps read 2026-11-07). Routes the read AMATs to
// GW2CensusR2.cginc (Castlemist/GW2 _CxMode 200-299), GW2CensusR2Particle.cginc (GW2 Particle families 200-299) and
// GW2CensusR2Distort.cginc (GW2 Distort _FlowRamp.x 200-299), and maps identical / settings-only twins onto the read AMAT
// (R2Alias: the AMAT id is rewritten, so every existing route takes them; the exporter's shader_profiles.cpp has the same list).
// None of these AMATs is in an export yet: the texture roles are guessed (R2X falls through several names) and every UV set
// comes from the material's map when there is one, else the spec's reading (UNPROVEN). Per-group status: amat_census/integrate_r2.md.

using System.Collections.Generic;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist
{
    public static partial class CastlemistMaterials
    {
        /// Identical / settings-only twins: AMAT -> (the read AMAT it is drawn as, the exporter profile it takes when the export had none).
        static readonly Dictionary<long, KeyValuePair<long, string>> R2Alias = new Dictionary<long, KeyValuePair<long, string>>
        {
            // batch 16
            { 3239888, R2P(23497, "fx-soft-additive") },          // 259d: = 23497, full text
            { 75333, R2P(77876, "prop-unlit-holes") },            // 1086: no vc x 2; the cut x diffade not mapped
            { 79172, R2P(69623, "prop-decal") },                  // 1ee8: the diffuse perturb / mask cut / glow from the diffuse not mapped
            // batch 17
            { 2591623, R2P(23408, "fx-premultiplied") },          // 0452: fogamt only (not ported)
            { 2592233, R2P(19116, "fx-premultiplied") },          // 6b88: fogamt only
            { 230429, R2P(16104, "prop-lit") },                   // e003: the cut x diffade not mapped
            { 106577, R2P(74121, "prop-lit") },                   // da29: the cut x diffade not mapped
            { 88795, R2P(16104, "prop-lit") },                    // cc1f: LB-lit stand-in (mod, modxcol, flat spec, emissive alpha not mapped)
            { 228712, R2P(16104, "prop-lit") },                   // b97c: LB-lit stand-in (two mod layers, mask cut not mapped)
            { 1895856, R2P(16104, "prop-lit") },                  // 58b0: = b97c
            // batch 18
            { 2592196, R2P(53315, null) },                        // 0036: = 53315 + fogamt (not ported)
            { 2491370, R2P(1009235, null) },                      // 8e43: 1009235 (its perturb scroll read as the offset, not scrolled)
            { 665426, R2P(44709, "fx-alpha-glow") },              // b4e9: x mask(uv0').r (CensusR2MeshTweaks)
            { 3711720, R2P(44709, "fx-alpha-glow") },             // 964e
            { 2198765, R2P(44709, "fx-alpha-glow") },             // dd83: fog to black
            { 86688, R2P(49659, "glass-refract") },               // 345b: ModelColor for modxcol (white stand-in)
            // batch 19
            { 2598415, R2P(797215, null) },                       // cdc2: camfade over fogdist (CensusR2DistortTweaks)
            { 2591578, R2P(1946875, null) },                      // 8ba5: mask at uv0', no camfade
            { 3331647, R2P(2236615, "fx-distort-mask") },         // db28: alpha = soft(depdist) only
            { 1915265, R2P(19093, "subsurface-decal") },          // 3a80: + clip sat(2 T.a) < 0.5
            { 18917, R2P(19093, "subsurface-decal") },            // a2d3: SLD (no backlight shadow / sun fill)
            { 1726793, R2P(19093, "subsurface-decal") },          // 0aac: SLD + decal glow (not mapped)
            { 2289696, R2P(19093, "subsurface-decal") },          // 2020: SLD + pulsing glow (not mapped)
            { 2248096, R2P(2314655, null) },                      // 1669: the interior route
            { 2977355, R2P(561567, "weapon-glow") },              // e164: own cube, parallax overlay not mapped
            { 56852, R2P(57131, "decal-glow") },                  // d74d: + clip sat(2T.a) cutfade (not mapped)
            { 665508, R2P(57131, "decal-glow") },                 // b1fd: + rim, mask cut (not mapped)
            { 3135701, R2P(57131, "decal-glow") },                // 364a: + detail normal, cut (not mapped)
            { 2596393, R2P(57131, "decal-glow") },                // 2031
            { 1261260, R2P(835943, "legacy-untagged") },          // 9c2a: + decal glow (not mapped)
            // batch 20
            { 1009058, R2P(709206, "fx-distort-soft") },          // 048c: identical
            { 1821458, R2P(709206, "fx-distort-soft") },          // b0d3: no fog term (Unity fog stands in)
            { 3707490, R2P(592660, "fx-distort-step") },          // 3d0e: no ramp, stepcol.x x diffade (CensusR2DistortTweaks)
            { 2174880, R2P(47396, "fx-distort-mask") },           // 4708: x soft(dfade)
            { 575930, R2P(57131, "decal-glow") },                 // 4091: + second normal (not mapped)
            { 3674494, R2P(57131, "decal-glow") },                // c05d: + decal scroll (not mapped)
            { 2082796, R2P(57131, "decal-glow") },                // fe39: + decal over diffuse by mask, step cut (not mapped)
            { 515671, R2P(54632, "subsurface-decal") },           // ad20: + second diffuse layer, decal glow (not mapped)
            { 106525, R2P(54632, "subsurface-decal") },           // 513c: + facing glow, spec map (not mapped)
            { 60237, R2P(54632, "subsurface-decal") },            // bd24: + cut (not mapped)
        };

        static KeyValuePair<long, string> R2P(long amat, string profile) { return new KeyValuePair<long, string>(amat, profile); }

        /// The R2 AMATs that Castlemist/GW2 Distort draws (their own modes, and twins whose read AMAT the Distort routes by id).
        static readonly HashSet<long> R2DistortIds = new HashSet<long>
        {
            724105, 919288, 2671674, 1861599, 866291, 1313105, 2123479, 2185831, 2185832,      // mode 200
            1761762, 1946708, 1765051, 1946705, 1998235, 2044241, 2146420, 2268725, 2270253,   // mode 201
            2478898, 2306242, 2374819, 2475829, 1998586, 2261267, 2375034, 2329257,            // mode 202
            53719, 681502, 1485013, 977535, 3331546, 1761602,                                  // modes 203-207
            2598415, 2591578, 3331647, 1009058, 1821458, 3707490, 2174880, 86688,              // twins (R2Alias)
        };

        /// Rewrites an alias to its read AMAT (once) and gives it the read AMAT's exporter profile when the export had none.
        static void CensusR2Prepare(MaterialsFile.MaterialEntry e)
        {
            if (!R2Alias.TryGetValue(e.Amat, out KeyValuePair<long, string> a)) return;
            if (!R2Original.ContainsKey(e)) R2Original[e] = e.Amat;
            e.Amat = a.Key;
            if (a.Value != null && (e.Profile == null || e.Profile == "default")) e.Profile = a.Value;
        }
        static readonly Dictionary<MaterialsFile.MaterialEntry, long> R2Original = new Dictionary<MaterialsFile.MaterialEntry, long>();
        static long R2Id(MaterialsFile.MaterialEntry e) { return R2Original.TryGetValue(e, out long o) ? o : e.Amat; }

        public static bool IsCensusR2Distort(MaterialsFile.MaterialEntry e)
        {
            CensusR2Prepare(e);
            return R2DistortIds.Contains(R2Id(e)) || R2DistortIds.Contains(e.Amat);
        }

        static MaterialsFile.MapRef R2X(MaterialsFile.MaterialEntry e, params string[] roles)
        {
            foreach (string r in roles)
            {
                MaterialsFile.MapRef m = e.Map(r);
                if (m != null) return m;
                MaterialsFile.Extra x = e.ExtraOf(r);
                if (x != null && x.Map != null) return x.Map;
            }
            return null;
        }
        static int R2Uv(MaterialsFile.MapRef m, int fb) { return m != null ? Mathf.Clamp(m.Uv, 0, 3) : fb; }
        static Vector4 R2Gam(MaterialsFile.MaterialEntry e, string n, float k = 1)
        {
            Vector4 c = CV(e, n, Vector4.one);
            return new Vector4(k * c.x, k * c.y, k * c.z, c.w);
        }

        /// shared:Dye forms (owner r4): the dye rows (hsmnt* / hsgldr*, bound by name) through round r4's binder (census merge 2026-11-08;
        /// the GW2.shader / GW2 Particle.shader call sites run the shared CM_DyeG; the Distort shader's R2Dye stays an identity: no rows there).
        static void R2DyeRows(Material mat, MaterialsFile.MaterialEntry e, bool glider) { R4DyeRows(mat, e, glider ? "hsgldr" : "hsmnt", glider ? 2 : 4); }

        // ---------------------------------------------------------------- Castlemist/GW2: _CxMode 200-299

        /// The R2 generic effect mesh (_CxMode 200): see GW2CensusR2.cginc.
        sealed class R2Gen
        {
            public int uvB, uvP, uvM, uvX;
            public Vector4 pTap = new Vector4(1, 1, 0, 0);
            public float basePtrb, maskPtrb, xPtrb, dyePtrb;
            public float alpha = 1, soft; public int ramp, maskCh = 4;
            public Vector3 tint = Vector3.one; public float lum4;
            public int pal; public float dyesat = 1, dyeadd; public int dye;
            public int step; public float smin, sw, sgain = 1;
            public int outMode, xMode; public bool fogCol; public int flags;
            public Vector4 r2a, r2b, r2c;
            public string note;
        }

        const int FSigned = 1, FBasePtrbMask = 2, FBasePtrbMaskP = 4, FMaskMulG = 8, FVc2 = 16, FVFade = 32, FNoTa = 64, FMaskRgb = 128,
                  FUGrow = 256, FMaskWarp = 2048, FZoom = 4096, FVc1 = 8192, FTaAfter = 16384;

        static float K(MaterialsFile.MaterialEntry e, string n, double fb = 1) { return CX(e, n, fb); }
        static float Kc(MaterialsFile.MaterialEntry e, string n, int c, double fb) { return (float)e.Const(CN(e, n), c, fb); }

        /// AMAT -> its R2 generic body, built from the material's constants (batch_16 / 17 / 18 specs).
        static R2Gen R2GenFor(MaterialsFile.MaterialEntry e, long id)
        {
            switch (id)
            {
                // ---- batch 16: the 57224 / B04-F5 family: P = perturb(uv0) x 2 - 1, T = base(uv1 + P difptrb), a = ramp T.a mask diffade [soft] [step]
                case 1764927: return new R2Gen { uvB = 1, uvM = 2, flags = FSigned, basePtrb = K(e, "difptrb", 0), alpha = K(e, "diffade"), soft = K(e, "dfade", 0), ramp = 1, maskCh = 0 };
                case 1633423: return new R2Gen { uvB = 1, uvM = 0, flags = FSigned, basePtrb = K(e, "difptrb", 0), alpha = K(e, "diffade"), soft = K(e, "dfade", 0), ramp = 1, maskCh = 0 };
                case 574943: case 592682: return new R2Gen { uvB = 1, uvM = 2, flags = FSigned, basePtrb = K(e, "difptrb", 0), alpha = K(e, "diffade"), ramp = 1, maskCh = 0 };
                case 1821462: return new R2Gen { uvB = 1, uvM = 2, flags = FSigned, basePtrb = K(e, "difptrb", 0), maskPtrb = K(e, "difptrb", 0), alpha = K(e, "diffade"), ramp = 1, maskCh = 0 };
                case 2084093: case 2592193:
                    return new R2Gen { uvB = 1, uvM = 3, uvX = 2, flags = FSigned, basePtrb = K(e, "difptrb", 0), alpha = K(e, "diffade"), soft = K(e, "dpthfad", 0), ramp = 1, maskCh = 0,
                                       step = 3, smin = K(e, "stepmin", 0.75), sw = K(e, "stepfad", 0), note = id == 2592193 ? "fogamt not ported" : null };
                case 2281919:
                {
                    float p = K(e, "perturb", 0);
                    return new R2Gen { uvB = 1, uvM = 3, uvX = 2, flags = FSigned, basePtrb = p, maskPtrb = p, xPtrb = p, alpha = K(e, "diffade"), soft = K(e, "dpthfad", 0), ramp = 1, maskCh = 0,
                                       step = 3, smin = K(e, "stepmin", 0.75), sw = K(e, "stepfad", 0) };
                }
                // palette-dyed fresnel glows (the palette a runtime composite: white stand-in)
                case 3252382:
                    return new R2Gen { pal = 1, ramp = 1, alpha = K(e, "diffade") * K(e, "tokfade"), soft = K(e, "dfade", 0), xMode = 4,
                                       r2b = new Vector4(K(e, "tileu"), K(e, "tilev"), K(e, "scrollu", 0), K(e, "scrollv", 0)) };
                case 3252383: return new R2Gen { pal = 1, ramp = 1, uvM = 1, maskCh = 0, alpha = K(e, "diffade") * K(e, "tokfade"), soft = K(e, "dfade", 0) };
                case 2374841:
                {
                    float s = K(e, "ptrbscl");
                    return new R2Gen { pTap = new Vector4(s, s, K(e, "ptrbu", 0), K(e, "ptrbv", 0)), basePtrb = K(e, "mskptrb", 0), ramp = 2, soft = K(e, "dpthfad", 0),
                                       alpha = K(e, "diffade"), pal = 2, dyesat = K(e, "dyesat"), dyeadd = K(e, "dyeadd", 0), outMode = 1 };
                }
                // StepPremul (55890) + mask + soft
                case 1726569:
                    return new R2Gen { uvB = 1, uvM = 2, maskCh = 0, basePtrb = K(e, "perturb", 0), step = 1, smin = K(e, "stepmin", 0.75), sw = Kc(e, "stepcol", 3, 0),
                                       sgain = Kc(e, "stepcol", 0, 1), soft = K(e, "dfade", 0) };
                case 1727329:
                    return new R2Gen { uvM = 1, maskCh = 0, step = 1, smin = K(e, "stepmin", 0.75), sw = Kc(e, "stepcol", 3, 0), sgain = Kc(e, "stepcol", 0, 1), soft = K(e, "dfade", 0) };
                case 3331667: case 2433196:   // 43744 + soft(dfade) / + fogamt (2433196; not ported): straight + AlphaRef, fog to colour
                    return new R2Gen { maskCh = 0, step = 1, smin = K(e, "stepmin", 0.75), sw = Kc(e, "stepcol", 3, 0), sgain = Kc(e, "stepcol", 0, 1),
                                       soft = id == 3331667 ? K(e, "dfade", 0) : 0, outMode = 1, fogCol = true };
                case 55274: return new R2Gen { uvX = 1, xMode = 3, flags = FNoTa, ramp = 1, alpha = K(e, "diffade") };
                case 53720: return new R2Gen { xMode = 2, ramp = 1, alpha = K(e, "diffade") };
                case 2191173:   // ModxCut, neutral tint, mask unperturbed; opaque cut 0.5
                    return new R2Gen { uvB = 1, uvM = 2, maskCh = 0, flags = FSigned, basePtrb = K(e, "difptrb", 0), alpha = K(e, "diffade"), outMode = 2, fogCol = true };
                // ---- batch 17: FxShaping variants
                case 2306244:
                    return new R2Gen { ramp = 1, alpha = K(e, "diffade"), pal = 2, dyesat = K(e, "dyesat"), dyeadd = K(e, "dyeadd", 0),
                                       r2a = new Vector4(K(e, "lightin"), K(e, "light", 0), 0, 0) };
                case 2759034: return new R2Gen { ramp = 1, alpha = K(e, "diffade"), pal = 1 };
                case 72531:
                    return new R2Gen { uvX = 1, flags = FSigned, xMode = 1, xPtrb = K(e, "modptrb", 0), ramp = 4, alpha = K(e, "fadedif") * K(e, "diffade"), outMode = 3 };
                case 339217: case 957952:
                    return new R2Gen { uvP = 1, uvM = 2, maskCh = 0, basePtrb = K(e, "modptrb", 0), ramp = 1, alpha = K(e, "diffade"),
                                       outMode = id == 957952 ? 1 : 0, fogCol = id == 957952 };
                case 60383: case 90263:
                {
                    Vector4 m = R2Gam(e, "modxcol", 2);
                    return new R2Gen { uvM = 1, maskCh = id == 60383 ? 0 : 4, ramp = 1, alpha = K(e, "diffade"), tint = new Vector3(m.x, m.y, m.z) };
                }
                case 959776:
                {
                    Vector4 m = R2Gam(e, "modxcol", 2);
                    return new R2Gen { uvM = 1, maskCh = 0, alpha = K(e, "diffade"), tint = new Vector3(m.x, m.y, m.z), outMode = 2, fogCol = true };
                }
                case 1862118: return new R2Gen { flags = FVc2, dye = 3, lum4 = 4, ramp = 1, alpha = K(e, "diffade") };
                case 1876123:
                {
                    Vector4 m = R2Gam(e, "modxcol", 2);
                    return new R2Gen { tint = new Vector3(m.x, m.y, m.z), dye = 2, ramp = 1, alpha = K(e, "diffade"), outMode = 1, fogCol = true };
                }
                case 2338643: return new R2Gen { dye = 1, ramp = 1, alpha = K(e, "diffade"), outMode = 1, fogCol = true };
                case 3629128:
                {
                    float p = K(e, "perturb", 0);
                    return new R2Gen { uvP = 1, flags = FSigned, basePtrb = p, dyePtrb = p, dye = 1, ramp = 1, alpha = K(e, "diffade"), outMode = 1, fogCol = true };
                }
                case 2789610: return new R2Gen { uvX = 1, xMode = 1, dye = 2, lum4 = 4, ramp = 1, alpha = K(e, "diffade") };
                case 2983198: return new R2Gen { uvB = 1, flags = FSigned | FVFade, basePtrb = K(e, "perturb", 0), dye = 1, alpha = K(e, "diffade") };
                case 1766918:
                    return new R2Gen { flags = FMaskWarp, maskCh = 0, dye = 3, alpha = K(e, "diffade"), outMode = 1, fogCol = true,
                                       r2b = new Vector4(K(e, "prtbspd", 0), K(e, "prtbstr", 0), K(e, "maskspd", 0), 1) };
                // ---- batch 18
                case 63795: return new R2Gen { flags = FSigned | FUGrow, basePtrb = K(e, "perturb", 0), alpha = K(e, "diffade") };
                case 560773:   // 23496 as a 2x multiply (DstColor / SrcColor, CensusR2MeshTweaks), fog to grey
                    return new R2Gen { flags = FSigned | FVFade, basePtrb = K(e, "perturb", 0), alpha = K(e, "diffade"), outMode = 1, fogCol = true };
                case 561883:
                {
                    Vector4 r = R2Gam(e, "repcolr", 2);
                    return new R2Gen { uvM = 1, maskCh = 0, ramp = 1, alpha = K(e, "diffade") * K(e, "repfade"), tint = new Vector3(r.x, r.y, r.z) };
                }
                case 2602173:
                {
                    float r = K(e, "ripanim");
                    return new R2Gen { ramp = 1, alpha = K(e, "diffade") * r, tint = new Vector3(r, r, r), outMode = 1, fogCol = true, note = "ripanim is clip-animated: its rest value only" };
                }
                case 339441:
                {
                    Vector4 m = R2Gam(e, "modxcol", 2);
                    return new R2Gen { uvM = 1, maskCh = 1, flags = FSigned | FBasePtrbMask | FMaskMulG, pTap = new Vector4(1, 1, K(e, "puspeed", 0), K(e, "pvspeed", 0)),
                                       basePtrb = K(e, "difptrb", 0), maskPtrb = K(e, "traptrb", 0), step = 1, smin = K(e, "stepmin", 0.75), sw = Kc(e, "stepcol", 3, 0),
                                       sgain = Kc(e, "stepcol", 0, 1), ramp = 3, tint = new Vector3(m.x, m.y, m.z) };
                }
                case 2028798:
                    return new R2Gen { uvP = 1, maskCh = 1, flags = FSigned | FBasePtrbMaskP, basePtrb = K(e, "difptrb", 0), maskPtrb = K(e, "mskptrb", 0),
                                       step = 1, smin = K(e, "stepmin", 0.75), sw = Kc(e, "stepcol", 3, 0), sgain = Kc(e, "stepcol", 0, 1), outMode = 1, fogCol = true };
                case 1109610:
                    return new R2Gen { uvP = 1, flags = FSigned | FMaskRgb, basePtrb = K(e, "difptrb", 0), step = 1, smin = K(e, "stepmin", 0.75),
                                       sw = Kc(e, "stepcol", 3, 0), sgain = Kc(e, "stepcol", 0, 1) };
                case 1925425:
                    return new R2Gen { step = 1, smin = K(e, "stepmin", 0.75), sw = Kc(e, "stepcol", 3, 0), sgain = Kc(e, "stepcol", 0, 1), outMode = 2, fogCol = true };
                case 1482469: case 1492972:
                    return new R2Gen { flags = FZoom, step = 1, smin = K(e, "stepmin", 0.75), sw = Kc(e, "stepcol", 3, 0), sgain = Kc(e, "stepcol", 0, 1), alpha = K(e, "opacity"),
                                       outMode = 1, fogCol = true, r2b = new Vector4(K(e, "distscl"), K(e, "minscl"), Kc(e, "disfade", 0, 0), Kc(e, "disfade", 1, 1)) };
                case 2593548:
                    return new R2Gen { step = 5, smin = K(e, "stepmin", 0.75), sw = Kc(e, "stepcol", 3, 0), sgain = Kc(e, "stepcol", 0, 1), alpha = K(e, "faddif"), outMode = 1, fogCol = true };
                case 1762269:
                    return new R2Gen { maskCh = 0, step = 4, smin = K(e, "stepmin", 0.75), sw = Kc(e, "stepcol", 3, 0), sgain = Kc(e, "stepcol", 0, 1), outMode = 1, fogCol = true };
                case 1761221:
                {
                    Vector4 dt = CV(e, "dtinter", Vector4.one);
                    return new R2Gen { uvB = 1, uvX = 0, xMode = 5, xPtrb = K(e, "perturb", 0), step = 1, smin = K(e, "stepmin", 0.75), sw = Kc(e, "stepcol", 3, 0),
                                       sgain = Kc(e, "stepcol", 0, 1), outMode = 1, fogCol = true, r2b = new Vector4(dt.x, dt.y, dt.z, K(e, "dintens")) };
                }
                case 1946797:
                {
                    float ov = Mathf.Max(K(e, "overtex"), 1e-4f);
                    return new R2Gen { maskCh = 0, flags = FNoTa | FTaAfter | FVc1, step = 2, smin = K(e, "stepmin", 0) / ov, sw = K(e, "stepmax", 1) / ov, outMode = 4 };
                }
            }
            return null;
        }

        /// The F3x (mode 201) AMATs: (uv P, B, M, D; out mode, dye form, soft constant name, uvY).
        static readonly Dictionary<long, int[]> R2F3x = new Dictionary<long, int[]>
        {
            //                       uvP uvB uvM uvD out dye uvY
            { 1465852, new[] { 2, 3, 1, 0, 0, 0, 0 } },   // 03c2: = 574526 + the mask perturbed
            { 2220280, new[] { 1, 3, 0, 2, 1, 0, 0 } },   // a9f4
            { 2247117, new[] { 1, 3, 0, 2, 1, 0, 0 } },   // 4b32: + soft(dpthfad)
            { 1659359, new[] { 1, 3, 0, 2, 1, 3, 2 } },   // b667: dye dp4, mask uv2 + P dyeptrb
            { 1862144, new[] { 1, 3, 0, 2, 2, 5, 2 } },   // 16d8: dye dp3
            { 1730266, new[] { 2, 3, 1, 0, 3, 5, 3 } },   // 83e8: RGBA ramp, dye dp3 at uv3 unperturbed
            { 2156256, new[] { 2, 3, 1, 0, 4, 0, 0 } },   // 8715: straight + clip, fog to colour
        };

        static readonly Dictionary<long, int> R2Mode = new Dictionary<long, int>
        {
            { 1822664, 202 }, { 1822665, 202 },                                       // B16-TRIRIM
            { 2406928, 203 }, { 2433118, 203 }, { 2406929, 203 }, { 2433117, 203 },   // B16-SUNSHEET
            { 1761060, 204 }, { 3121320, 204 }, { 2659983, 204 }, { 1301089, 204 },   // B16-FLOWPERT (+ batch 18's 1301089)
            { 2508306, 205 }, { 2508307, 205 },                                       // B16-NOISEDYE
            { 3805123, 206 }, { 3711325, 207 }, { 2149778, 208 },
        };

        /// The census r2 volume decals: AMAT -> (_VdMode, _VdSub) (GW2CensusR2.cginc CM_CensusR2Decal).
        static readonly Dictionary<long, Vector2Int> R2DecalMode = new Dictionary<long, Vector2Int>
        {
            { 958040, new Vector2Int(200, 0) }, { 1764886, new Vector2Int(200, 1) }, { 2037894, new Vector2Int(201, 0) }, { 1894373, new Vector2Int(202, 0) },
        };

        static int CensusR2ModeOf(MaterialsFile.MaterialEntry e)
        {
            long id = R2Id(e);
            if (R2DecalMode.ContainsKey(id)) return 1;
            if (R2Mode.TryGetValue(id, out int m)) return m;
            if (R2F3x.ContainsKey(id)) return 201;
            return R2GenFor(e, id) != null ? 200 : 0;
        }

        public static bool IsCensusR2Fx(MaterialsFile.MaterialEntry e) { return CensusR2ModeOf(e) > 0; }

        static void CensusR2Fx(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            long id = R2Id(e);
            int m = CensusR2ModeOf(e);
            if (m == 1) { CensusR2Decal(ctx, mat, tag, folder, e, R2DecalMode[id]); return; }
            SetF(mat, "_UseCensusFx", 1f);
            SetF(mat, "_CxMode", m);
            SetF(mat, "_VdSub", 0f);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase", "_UseNormalMap", "_UseDetailMod", "_UseDye" })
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
            foreach (string v in new[] { "_CxA", "_CxB", "_CxC", "_CxD", "_CxE", "_CxF", "_CxG", "_CxH", "_R2A", "_R2B", "_R2C" }) SetVec(mat, v, Vector4.zero);
            SetVec(mat, "_R2D", Vector4.one);
            R2DyeRows(mat, e, false);
            void L(MaterialsFile.MapRef mr, string tex) { Layer(ctx, mat, tag, folder, mr, tex, null); }
            MaterialsFile.MapRef bc = e.Map("baseColor") ?? R2X(e, "diffuse");
            MaterialsFile.MapRef pert = R2X(e, "perturb", "distortion", "normal", "distort");
            MaterialsFile.MapRef mask = R2X(e, "mask", "cutout", "alpha", "opacity");
            MaterialsFile.MapRef ramp = R2X(e, "fresnel", "ramp", "falloff");
            MaterialsFile.MapRef dyem = R2X(e, "dyemask", "dye");
            L(bc, "_MainTex");
            switch (m)
            {
                case 200:
                {
                    R2Gen g = R2GenFor(e, id);
                    MaterialsFile.MapRef xl = g.xMode == 2 ? R2X(e, "colorramp", "ramp2", "color") : g.xMode == 3 ? R2X(e, "screen", "layer", "overlay", "diffuse2")
                                            : g.xMode == 4 ? R2X(e, "screen", "tile", "screentile") : R2X(e, "mod", "detail", "layer", "modulate");
                    L(pert, "_PerturbTex");
                    L(mask, "_MaskTex");
                    L(ramp, "_FrRamp");
                    L(dyem, "_DyeMask");
                    if (g.xMode == 2) L(xl, "_RampTex");
                    else if (g.xMode > 0) L(xl, "_DetailMod");
                    if (g.step == 3) L(R2X(e, "step", "stepmap", "noise"), "_SwB");
                    SetVec(mat, "_CxA", new Vector4(R2Uv(bc, g.uvB), R2Uv(pert, g.uvP), R2Uv(mask, g.uvM), R2Uv(g.step == 3 ? R2X(e, "step", "stepmap", "noise") : xl, g.uvX)));
                    SetVec(mat, "_CxB", g.pTap);
                    SetVec(mat, "_CxC", new Vector4(g.basePtrb, g.maskPtrb, g.xPtrb, g.dyePtrb));
                    SetVec(mat, "_CxD", new Vector4(g.alpha, g.soft, g.ramp, g.maskCh));
                    SetVec(mat, "_CxE", new Vector4(g.tint.x, g.tint.y, g.tint.z, g.lum4));
                    SetVec(mat, "_CxF", new Vector4(g.pal, g.dyesat, g.dyeadd, g.dye));
                    SetVec(mat, "_CxG", new Vector4(g.step, g.smin, g.sw, g.sgain));
                    SetVec(mat, "_CxH", new Vector4(g.outMode, g.xMode, g.fogCol ? 1 : 0, g.flags));
                    SetVec(mat, "_R2A", g.r2a);
                    SetVec(mat, "_R2B", g.r2b);
                    SetVec(mat, "_R2C", g.r2c);
                    if (g.dye == 3 || g.dye == 5) R2DyeRows(mat, e, e.Gw2.ContainsKey("hsgldra"));
                    if (g.outMode == 2) SetF(mat, "_Cutoff", 0.5f);
                    if (g.note != null) ctx.Warnings.Add(tag + ": census r2 " + id + ": " + g.note);
                    if (g.pal > 0) ctx.Warnings.Add(tag + ": census r2 " + id + ": the dye palette (dyedot) is a runtime composite: white stand-in (UNPROVEN)");
                    break;
                }
                case 201:
                {
                    int[] f = R2F3x[id];
                    MaterialsFile.MapRef mod = R2X(e, "mod", "detail", "modulate");
                    Layer(ctx, mat, tag, folder, pert, "_FrPerturb", null);
                    Layer(ctx, mat, tag, folder, mask, "_FrMask", null);
                    Layer(ctx, mat, tag, folder, ramp, "_FrRamp", null);
                    Layer(ctx, mat, tag, folder, mod, "_DetailMod", null);
                    Layer(ctx, mat, tag, folder, dyem, "_DyeMask", null);
                    SetVec(mat, "_CxA", new Vector4(R2Uv(pert, f[0]), R2Uv(bc, f[1]), R2Uv(mask, f[2]), R2Uv(mod, f[3])));
                    float dif = K(e, "difptrb", 0);
                    SetVec(mat, "_CxB", new Vector4(dif, K(e, "mskptrb", 0), K(e, "modptrb", 0), f[6] == 2 ? K(e, "dyeptrb", 0) : 0));
                    SetVec(mat, "_CxC", new Vector4(K(e, "diffade"), id == 2247117 ? K(e, "dpthfad", 0) : 0, f[4], f[5]));
                    bool rgbP = id != 1465852 && id != 2156256;
                    bool boost = id == 2220280 || id == 2247117 || id == 1659359;
                    SetVec(mat, "_CxD", new Vector4(rgbP ? 1 : 0, boost ? 1 : 0, R2Uv(dyem, f[6]), 0));
                    if (f[5] > 0) R2DyeRows(mat, e, true);
                    break;
                }
                case 202:
                {
                    // the literals per AMAT (gamma colours)
                    bool b = id == 1822665;
                    SetVec(mat, "_CxA", b ? new Vector4(0.545098f, 0.564706f, 1, 1) : new Vector4(1, 0.541176f, 0, 1));
                    SetVec(mat, "_CxB", b ? new Vector4(0.345098f, 0.341176f, 0, 1) : new Vector4(0, 0.309804f, 0.168627f, 1));
                    SetVec(mat, "_CxC", new Vector4(0.008f, K(e, "diffade"), 0, 0));
                    L(R2X(e, "flow", "distortion"), "_FlowTex");
                    L(R2X(e, "noise", "mask", "clouds"), "_MaskTex");
                    SetF(mat, "_Cutoff", 0.5f);
                    break;
                }
                case 203:
                {
                    bool m1 = id == 2406929 || id == 2433117;
                    SetF(mat, "_VdSub", m1 ? 1f : 0f);
                    L(pert, "_FrPerturb");
                    L(R2X(e, "noise"), "_SwB");
                    L(R2X(e, "colorramp", "ramp", "gradient"), "_RampTex");
                    L(R2X(e, "fresnel", "falloff"), "_FrRamp");
                    L(R2X(e, "flow"), "_FlowTex");
                    L(mask, "_MaskTex");
                    L(R2X(e, "overlay", "detail", "mod"), "_DetailMod");
                    L(dyem, "_DyeMask");
                    SetVec(mat, "_CxA", new Vector4(K(e, "light"), K(e, "htstpmn", 0), K(e, "htstpmx"), K(e, "diffade")));
                    SetVec(mat, "_CxB", CV(e, "step", new Vector4(0, 1, 0, 1)));
                    SetVec(mat, "_CxC", CV(e, "flotim", Vector4.zero));
                    SetVec(mat, "_CxD", new Vector4(K(e, "nsefla", 0), K(e, "nseflb", 0), K(e, "difscrl", 0), 0));
                    SetVec(mat, "_CxE", CV(e, "diffush", Vector4.one));
                    SetVec(mat, "_CxF", CV(e, "diffusl", Vector4.one));
                    SetVec(mat, "_CxG", new Vector4(K(e, "flbsc"), K(e, "prefltm", 0), K(e, "preflow", 0), K(e, "mskflow", 0)));
                    ctx.Warnings.Add(tag + ": census r2 SUNSHEET: the sun is the main light's direction (read only); light as a scalar gain UNPROVEN");
                    break;
                }
                case 204:
                {
                    L(R2X(e, "flow", "flowmap"), "_FlowTex");
                    L(pert, "_PerturbTex");
                    L(ramp, "_FrRamp");
                    L(dyem, "_DyeMask");
                    SetVec(mat, "_CxA", CV(e, "perturb", Vector4.zero));
                    SetVec(mat, "_CxB", new Vector4(K(e, "diffade"), id == 1301089 ? 0 : K(e, "dpthfad", 0), id == 2659983 ? 1 : 0, 0));
                    SetVec(mat, "_CxC", id == 3121320 ? CV(e, "tint", Vector4.one) : Vector4.one);
                    break;
                }
                case 205:
                {
                    L(R2X(e, "glow", "layer"), "_DetailMod");
                    L(pert, "_PerturbTex");
                    L(R2X(e, "perturbb", "distort", "perturb2"), "_FrPerturb");
                    L(mask, "_MaskTex");
                    L(R2X(e, "emissive", "emission", "emissionMap"), "_EmissionMap");
                    L(dyem, "_DyeMask");
                    L(R2X(e, "noise"), "_DissolveTex");
                    SetVec(mat, "_CxA", CV(e, "nsscrsc", new Vector4(0, 0, 1, 0)));
                    SetVec(mat, "_CxB", new Vector4(Kc(e, "noisest", 0, 0), Kc(e, "noisest", 1, 1), Kc(e, "stepodi", 0, 0), Kc(e, "stepodi", 1, 1)));
                    SetVec(mat, "_CxC", CV(e, "scrptrd", Vector4.zero));
                    SetVec(mat, "_CxD", new Vector4(K(e, "ptrbsca"), K(e, "distscl"), Kc(e, "maskscl", 0, 1), Kc(e, "maskscl", 1, 1)));
                    SetVec(mat, "_CxE", CV(e, "perturb", Vector4.zero));
                    SetVec(mat, "_CxF", CV(e, "pertglo", Vector4.zero));
                    SetVec(mat, "_CxG", CV(e, "scrmsk", Vector4.zero));
                    SetVec(mat, "_CxH", new Vector4(Kc(e, "nsestpo", 0, 0), Kc(e, "nsestpo", 1, 0), Kc(e, "nsestpo", 2, 0), K(e, "ripanim", 0)));
                    SetVec(mat, "_R2A", new Vector4(K(e, "difbmul"), K(e, "mskbglo"), K(e, "mskaglo"), K(e, "mincol")));
                    SetVec(mat, "_R2B", new Vector4(Kc(e, "maskov", 0, 0), Kc(e, "maskov", 1, 0), K(e, "glofade"), K(e, "diffade")));
                    SetVec(mat, "_R2C", CV(e, "difcol", Vector4.one));
                    SetVec(mat, "_R2D", CV(e, "modtwox", new Vector4(0.5f, 0.5f, 0.5f, 1)));
                    break;
                }
                case 206:
                    L(pert, "_PerturbTex");
                    L(mask, "_MaskTex");
                    L(R2X(e, "glow"), "_DetailMod");
                    L(R2X(e, "cutout", "cut"), "_SwB");
                    L(R2X(e, "parallaxperturb", "prxperturb", "perturb2"), "_FrPerturb");
                    SetVec(mat, "_CxA", new Vector4(K(e, "prxptrb", 0), K(e, "pardist", 0), K(e, "gloptrb", 0), K(e, "cutptrb", 0)));
                    SetVec(mat, "_CxB", new Vector4(K(e, "cutout"), K(e, "stepmin", 0), K(e, "stepmax"), K(e, "edgeoff", 0)));
                    SetVec(mat, "_CxC", CV(e, "edgecol", Vector4.zero));
                    break;
                case 207:
                    L(pert, "_PerturbTex");
                    L(R2X(e, "layerb", "decal", "diffuse2"), "_DetailMod");
                    L(R2X(e, "blend", "mask"), "_MaskTex");
                    L(R2X(e, "mod", "modulate"), "_SwB");
                    SetVec(mat, "_CxA", new Vector4(K(e, "difptrb", 0), K(e, "decptrb", 0), K(e, "pardist", 0), K(e, "rimpow")));
                    SetVec(mat, "_CxB", CV(e, "rimc", Vector4.zero));
                    break;
                case 208:
                    L(pert, "_PerturbTex");
                    L(R2X(e, "normal", "bump"), "_BumpMap");
                    SetVec(mat, "_CxA", new Vector4(K(e, "scrollu", 0), K(e, "scrollv", 0), K(e, "pscrolu", 0), K(e, "pscrolv", 0)));
                    SetVec(mat, "_CxB", new Vector4(K(e, "texscal"), K(e, "pscale"), K(e, "fresnel"), K(e, "specpow", 16)));
                    SetVec(mat, "_CxC", new Vector4(K(e, "edgemin", 0), K(e, "edgemax"), K(e, "diffade"), 0));
                    SetVec(mat, "_CxD", CV(e, "txcolor", Vector4.one));
                    SetVec(mat, "_CxE", CV(e, "egcolor", Vector4.zero));
                    SetVec(mat, "_CxF", CV(e, "speccol", Vector4.zero));
                    break;
            }
            if (e.Gw2.ContainsKey("fogamt") && System.Math.Abs(K(e, "fogamt") - 1) > 1e-3)
                ctx.Warnings.Add(tag + ": census r2 " + id + ": fogamt " + K(e, "fogamt") + " not ported (fogged fully)");
        }

        /// The census r2 volume decals (CensusVolDecal's preamble, then the mode's constants).
        static void CensusR2Decal(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, Vector2Int ms)
        {
            long id = R2Id(e);
            SetF(mat, "_UseVolDecal", 1f);
            SetF(mat, "_VdMode", ms.x);
            SetF(mat, "_VdSub", ms.y);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase", "_UseNormalMap", "_UseCensusFx" })
                SetF(mat, f, 0f);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            SetF(mat, "_ZWrite", 0f);
            SetF(mat, "_UnityScale", ctx.UnityScale);
            SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
            SetVec(mat, "_VdVolcove", Vec2Name(e, "volcove", "volcove", new Vector4(1, 0, 0, 0)));
            void L(MaterialsFile.MapRef mr, string tex) { Layer(ctx, mat, tag, folder, mr, tex, null); }
            L(e.Map("baseColor"), "_MainTex");
            foreach (string v in new[] { "_CxA", "_CxB", "_CxC", "_CxD" }) SetVec(mat, v, Vector4.zero);
            switch (ms.x)
            {
                case 200:
                    L(R2X(e, "perturb", "distortion", "normal"), "_VdTex");
                    L(R2X(e, "glow"), "_EmissionMap");
                    SetVec(mat, "_CxA", new Vector4(K(e, "distort", 0), K(e, "distspd", 0), K(e, "stepmin", 0), K(e, "stepmax")));
                    SetVec(mat, "_CxB", Vec2Name(e, "volcolo", "volcolo", Vector4.one));
                    SetVec(mat, "_CxC", CV(e, "glowcol", Vector4.zero));
                    if (ms.y == 1) ctx.Warnings.Add(tag + ": census r2 1764886: its scene refraction stands in as 0.5 grey (no grab on Castlemist/GW2), the VS rotation left out (UNPROVEN)");
                    break;
                case 201:
                    L(R2X(e, "perturb", "distortion", "normal"), "_VdTex");
                    L(R2X(e, "mask"), "_MaskTex");
                    SetVec(mat, "_CxA", new Vector4(K(e, "uscroll", 0), K(e, "vscroll", 0), K(e, "prtmsks"), K(e, "prtpars")));
                    SetVec(mat, "_CxB", new Vector4(K(e, "maskper", 0), K(e, "stepmin", 0), K(e, "stepmax"), K(e, "diffade")));
                    SetVec(mat, "_CxC", new Vector4(K(e, "parscal"), K(e, "pardist", 0), K(e, "paraper", 0), 0));
                    SetVec(mat, "_CxD", CV(e, "modcol", new Vector4(0.5f, 0.5f, 0.5f, 1)));
                    break;
                case 202:
                    L(R2X(e, "mask"), "_MaskTex");
                    L(R2X(e, "interior"), "_VdTex");
                    L(R2X(e, "swirl"), "_SwB");
                    L(R2X(e, "decal"), "_EmissionMap");
                    SetVec(mat, "_CxA", new Vector4(K(e, "intileu"), K(e, "intilev"), K(e, "teardis", 0), K(e, "pardist", 0)));
                    SetVec(mat, "_CxB", new Vector4(K(e, "galpha"), K(e, "sspeed", 0), 0, 0));
                    SetVec(mat, "_CxC", CV(e, "textint", Vector4.one));
                    ctx.Warnings.Add(tag + ": census r2 1894373: the tear's VS terms (v0.xy, v1.xy) stand in as 0 / the view (UNPROVEN)");
                    break;
            }
        }

        /// Options on the existing routes for the R2 twins (after SetTweaks / CensusMeshTweaks).
        static void CensusR2MeshTweaks(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            long id = R2Id(e);
            switch (id)
            {
                case 665426: case 3711720:   // 44709 x mask(uv0').r
                    Layer(ctx, mat, tag, folder, R2X(e, "mask"), "_MaskTex", "_MaskUV");
                    SetF(mat, "_UseMask", R2X(e, "mask") != null ? 1f : 0f);
                    SetF(mat, "_MaskChannel", 0f);
                    break;
                case 2198765: SetF(mat, "_AdditiveFog", 1f); break;
                case 560773:
                    SetF(mat, "_SrcBlend", (float)BlendMode.DstColor);
                    SetF(mat, "_DstBlend", (float)BlendMode.SrcColor);
                    SetF(mat, "_UseFogNeutral", 1f);
                    SetF(mat, "_FogNeutral", 0.5f);
                    break;
            }
        }

        // ---------------------------------------------------------------- Castlemist/GW2 Particle: families 200-299

        /// AMAT -> (family, _PtcSub).
        static readonly Dictionary<long, Vector2Int> R2Family = new Dictionary<long, Vector2Int>
        {
            { 2037983, new Vector2Int(200, 0) }, { 1823023, new Vector2Int(200, 1) }, { 2190888, new Vector2Int(200, 2) }, { 2117561, new Vector2Int(200, 3) },
            { 2190885, new Vector2Int(200, 4) }, { 1876092, new Vector2Int(200, 5) }, { 1932968, new Vector2Int(200, 6) }, { 2478837, new Vector2Int(200, 7) },
            { 454697, new Vector2Int(200, 8) }, { 591311, new Vector2Int(200, 9) }, { 959517, new Vector2Int(200, 10) },
            { 2236617, new Vector2Int(201, 0) }, { 1862156, new Vector2Int(201, 1) },
            { 1998166, new Vector2Int(202, 0) }, { 959358, new Vector2Int(202, 1) }, { 3674495, new Vector2Int(202, 2) }, { 2586624, new Vector2Int(202, 3) },
            { 2685148, new Vector2Int(202, 3) },
            { 1862040, new Vector2Int(203, 0) }, { 3805092, new Vector2Int(204, 0) },
        };

        static bool CensusR2Family(MaterialsFile.MaterialEntry e, out ParticleFamily fam)
        {
            CensusR2Prepare(e);
            fam = ParticleFamily.Basic;
            if (!R2Family.TryGetValue(R2Id(e), out Vector2Int f)) return false;
            fam = (ParticleFamily)f.x;
            ReadParticleAmats.Add(e.Amat);   // read (batch_16..20.md): no "not read" warning
            return true;
        }

        static void CensusR2Particle(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, ParticleFamily fam)
        {
            long id = R2Id(e);
            Vector2Int f = R2Family[id];
            SetF(mat, "_PtcSub", f.y);
            void L(MaterialsFile.MapRef mr, string tex) { Layer(ctx, mat, tag, folder, mr, tex, null); }
            L(e.Map("baseColor"), "_MainTex");
            MaterialsFile.MapRef pert = R2X(e, "perturb", "distortion", "normal", "distort");
            L(pert, "_PerturbTex");
            L(R2X(e, "dyemask", "dye"), "_AddTex");
            R2DyeRows(mat, e, e.Gw2.ContainsKey("hsgldra"));
            SetF(mat, "_AlphaScale", K(e, "diffade", e.Const("fadedif", 0, 1)));
            SetF(mat, "_StepMin", K(e, "stepmin", e.Const("step", 0, 0.75)));
            foreach (string v in new[] { "_CxA", "_CxB", "_CxC", "_CxD", "_CxE" }) SetVec(mat, v, Vector4.zero);
            bool soft17 = false, noSoft = false;
            switch (f.x)
            {
                case 200:
                    SetF(mat, "_StepMin", K(e, "step", e.Const("stepmin", 0, 0.75)));
                    switch (f.y)
                    {
                        case 0: SetVec(mat, "_CxA", new Vector4(K(e, "difptrb", 0), 0, 0, 0)); SetF(mat, "_FrameBlend", 0f); break;
                        case 1:
                            SetVec(mat, "_CxA", CV(e, "dpthval", new Vector4(1e4f, 1e4f, 1e4f, 1e4f)));
                            Vector4 dc = CV(e, "dpthcol", Vector4.one);
                            SetVec(mat, "_CxB", new Vector4(dc.x, dc.y, dc.z, K(e, "scnefog", 0)));
                            soft17 = true;
                            ctx.Warnings.Add(tag + ": census r2 1823023: the view distance read as the camera distance (UNPROVEN)");
                            break;
                        case 2: SetVec(mat, "_CxA", new Vector4(Kc(e, "dyechan", 0, 0), Kc(e, "dyechan", 1, 0), 0, 0)); soft17 = true; break;
                        case 3: case 4: case 7: soft17 = true; break;
                        case 5: noSoft = true; SetF(mat, "_FrameBlend", 0f); break;
                        case 6: noSoft = true; SetF(mat, "_FrameBlend", 0f); L(R2X(e, "multiply", "mask", "layer"), "_LayerTex"); SetVec(mat, "_CxA", new Vector4(K(e, "perturb", 0), 0, 0, 0)); break;
                        case 8: { Vector4 r = R2Gam(e, "repcolr", 2); SetVec(mat, "_CxA", new Vector4(r.x, r.y, r.z, 1)); soft17 = true; break; }
                        case 9: soft17 = true; break;
                        case 10: noSoft = true; L(R2X(e, "mask", "multiply"), "_MaskTex"); break;
                    }
                    if (f.y == 7) { SetVec(mat, "_CxA", new Vector4(K(e, "pspedu", 0), K(e, "pspedv", 0), K(e, "perturb", 0), 0)); SetF(mat, "_FrameBlend", 0f); }
                    break;
                case 201:
                    soft17 = true;
                    if (f.y == 1) SetVec(mat, "_CxA", new Vector4(Kc(e, "dyechan", 0, 0), Kc(e, "dyechan", 1, 0), 0, 0));
                    break;
                case 202:
                    switch (f.y)
                    {
                        case 0: noSoft = true; SetF(mat, "_AdditiveFog", 1f); break;
                        case 1:
                            soft17 = true;
                            L(R2X(e, "glow", "layer"), "_LayerTex");
                            SetVec(mat, "_CxA", new Vector4(K(e, "difptrb", 0), 0, 0, 0));
                            SetVec(mat, "_CxB", CV(e, "glowcf", new Vector4(0, 0, 0, 0)));
                            SetF(mat, "_AlphaScale", 1f);
                            break;
                        case 2:
                            noSoft = true;
                            L(R2X(e, "stepmask", "mask"), "_MaskTex");
                            SetVec(mat, "_CxA", new Vector4(K(e, "difuscl"), K(e, "difvscl"), K(e, "upanspd", 0), K(e, "vpanspd", 0)));
                            SetVec(mat, "_CxB", new Vector4(K(e, "perturb", 0), 0, 0, 0));
                            break;
                        case 3: noSoft = true; SetVec(mat, "_CxA", new Vector4(K(e, "perturb", 0), 0, 0, 0)); break;
                    }
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case 203:
                    L(R2X(e, "mask"), "_MaskTex");
                    SetF(mat, "_FrameBlend", 0f);
                    if (K(e, "pardist", 0) != 0) ctx.Warnings.Add(tag + ": census r2 1862040: the view parallax (pardist) is not ported on a billboard (UNPROVEN frame)");
                    break;
                case 204:
                    L(R2X(e, "stars", "star", "layer"), "_LayerTex");
                    SetVec(mat, "_CxA", CV(e, "startil", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxB", CV(e, "nrmlspd", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_CxC", new Vector4(Kc(e, "distort", 0, 0), Kc(e, "distort", 1, 0), K(e, "starpow"), K(e, "opacity")));
                    SetVec(mat, "_CxD", CV(e, "startnt", Vector4.one));
                    SetVec(mat, "_CxE", CV(e, "falloff", new Vector4(0, 1, 0, 0)));
                    SetF(mat, "_FrameBlend", 0f);
                    if (e.Gw2.ContainsKey("fogamt")) ctx.Warnings.Add(tag + ": census r2 3805092 fogamt not ported");
                    break;
            }
            if (soft17)
            {
                SetF(mat, "_SoftFade", 1f);
                SetF(mat, "_DepDist", (float)(17.0 * ctx.UnityScale));
            }
            if (noSoft) SetF(mat, "_SoftFade", 0f);
        }

        // ---------------------------------------------------------------- Castlemist/GW2 Distort: _FlowRamp.x 200-299

        static readonly Dictionary<long, Vector2Int> R2DistortMode = new Dictionary<long, Vector2Int>
        {
            { 724105, new Vector2Int(200, 1) }, { 919288, new Vector2Int(200, 2) }, { 2671674, new Vector2Int(200, 3) }, { 1861599, new Vector2Int(200, 4) },
            { 866291, new Vector2Int(200, 0) }, { 1313105, new Vector2Int(200, 0) }, { 2123479, new Vector2Int(200, 0) }, { 2185831, new Vector2Int(200, 0) },
            { 2185832, new Vector2Int(200, 0) },
            { 1761762, new Vector2Int(201, 0) }, { 1946708, new Vector2Int(201, 0) }, { 1765051, new Vector2Int(201, 0) },
            { 1946705, new Vector2Int(201, 1) }, { 1998235, new Vector2Int(201, 1) }, { 2044241, new Vector2Int(201, 1) }, { 2146420, new Vector2Int(201, 1) },
            { 2268725, new Vector2Int(201, 2) }, { 2270253, new Vector2Int(201, 3) },
            { 2478898, new Vector2Int(202, 0) }, { 2306242, new Vector2Int(202, 1) }, { 2374819, new Vector2Int(202, 1) }, { 2475829, new Vector2Int(202, 1) },
            { 1998586, new Vector2Int(202, 2) }, { 2261267, new Vector2Int(202, 3) }, { 2375034, new Vector2Int(202, 4) }, { 2329257, new Vector2Int(202, 5) },
            { 53719, new Vector2Int(203, 0) }, { 681502, new Vector2Int(203, 1) }, { 1485013, new Vector2Int(204, 0) }, { 977535, new Vector2Int(205, 0) },
            { 3331546, new Vector2Int(206, 0) }, { 1761602, new Vector2Int(207, 0) },
        };

        /// The end of BuildDistort: the R2 modes, and the options on the existing routes for the R2 twins.
        static void CensusR2Distort(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            long id = R2Id(e);
            if (!R2DistortMode.TryGetValue(id, out Vector2Int dm))
            {
                CensusR2DistortTweaks(ctx, mat, e, id);
                return;
            }
            void L(MaterialsFile.MapRef mr, string tex) { Layer(ctx, mat, tag, folder, mr, tex, null); }
            MaterialsFile.MapRef dist = R2X(e, "distort", "adddistort", "distortion", "normal");
            MaterialsFile.MapRef mask = R2X(e, "mask", "alpha");
            int mode = dm.x, sub = dm.y;
            SetVec(mat, "_FlowRamp", new Vector4(mode, 0, 0, 0));
            foreach (string v in new[] { "_R2A", "_R2B", "_R2C" }) SetVec(mat, v, Vector4.zero);
            SetVec(mat, "_R2D", new Vector4(1, 1, 1, 0));
            SetVec(mat, "_CubeCol", Vector4.one);
            SetVec(mat, "_StepCol", Vector4.zero);
            R2DyeRows(mat, e, e.Gw2.ContainsKey("hsgldra"));
            L(dist, "_DistortTex");
            L(mask, "_MaskTex");
            SetF(mat, "_Distort", K(e, "distort", 0));
            SetF(mat, "_SrcBlend", (float)BlendMode.SrcAlpha);
            SetF(mat, "_DstBlend", (float)BlendMode.OneMinusSrcAlpha);
            SetF(mat, "_ZWrite", 0f);
            SetF(mat, "_AdditiveFog", 0f);
            SetF(mat, "_DepthReject", 1f);
            SetF(mat, "_Cutoff", 1f / 255f);
            SetF(mat, "_SoftFade", 0f);
            SetF(mat, "_MaskChannel", 0f);
            SetColor(mat, "_Tint", Color.white);
            bool opaque = false;
            float D(string n, double fb) { return (float)(e.Const(n, 0, fb) * ctx.UnityScale); }
            switch (mode)
            {
                case 200:
                {
                    bool vr = id == 724105 || id == 919288 || id == 2671674 || id == 1861599 || id == 866291;   // 709206's shape (the view reflection); else 729279's
                    int dye = id == 2123479 ? 1 : id == 2185831 || id == 2185832 ? 3 : 0;
                    SetVec(mat, "_R2A", new Vector4(sub, dye, vr ? 1 : 0, id == 2185832 ? 1 : 0));
                    SetVec(mat, "_R2B", new Vector4(id == 2671674 ? K(e, "dyesat") : Kc(e, "dyechan", 0, 0), Kc(e, "dyechan", 1, 0), K(e, "saturat"), 0));
                    SetF(mat, "_DepthReject", 0f);
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", D("depdist", 17.0));
                    if (id == 919288) SetF(mat, "_MaskChannel", 1f);
                    if (id == 866291 || id == 1313105)
                    {
                        // one map: the offset from its rg, the alpha from its a; the literal 17
                        MaterialsFile.MapRef one = dist ?? e.Map("baseColor");
                        L(one, "_DistortTex");
                        L(one, "_MaskTex");
                        SetF(mat, "_MaskChannel", 3f);
                        SetF(mat, "_DepDist", (float)(17.0 * ctx.UnityScale));
                    }
                    if (id == 2671674)
                    {
                        L(R2X(e, "distort", "distortion"), "_DistortTex");
                        SetVec(mat, "_R2C", new Vector4(1, 1, 1, 0));   // the palette: white stand-in (UNPROVEN)
                        ctx.Warnings.Add(tag + ": census r2 2671674: the dye palette is a runtime composite: white stand-in");
                    }
                    if (sub == 4 || dye == 1) L(R2X(e, "dyemask", "dye"), "_MainTex");
                    if (id == 2185832)
                    {
                        L(R2X(e, "light", "glow", "lightmap"), "_DistortTex2");
                        SetVec(mat, "_R2C", new Vector4(K(e, "ltstpmi", 0), K(e, "ltstpma"), K(e, "edgeglo"), K(e, "ltptrb", 0)));
                        SetVec(mat, "_R2D", new Vector4(K(e, "lscale"), K(e, "scrligu", 0), K(e, "scrligv", 0), 0));
                        SetVec(mat, "_CubeCol", CV(e, "glocol", Vector4.one));
                    }
                    break;
                }
                case 201:
                {
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", D("depfade", 17.0));
                    float distred = K(e, "distred", 0) / Mathf.Max(ctx.UnityScale, 1e-6f);
                    SetVec(mat, "_R2A", new Vector4(sub, 0, 0, 0));
                    SetVec(mat, "_R2B", new Vector4(K(e, "dispow"), K(e, "fdpwr", 0), distred, K(e, "mpertur", 0)));
                    bool mask2 = id == 2044241 || id == 2146420;
                    SetVec(mat, "_R2C", new Vector4(K(e, "bpertur", 0), mask2 ? 1 : 0, id == 1946708 ? K(e, "flow", 0) : 0, id == 1765051 ? 1 : 0));
                    if (mask2) L(R2X(e, "mask2", "maskb", "mask_2"), "_DistortTex2");
                    if (id == 1946708) L(R2X(e, "flow"), "_RampTex");
                    if (sub == 1)
                    {
                        Vector4 c = CV(e, "color", Vector4.one);
                        SetColor(mat, "_Tint", id == 2146420 ? Color.white : new Color(c.x, c.y, c.z, c.w));   // 2146420: ModelColor, white stand-in (UNPROVEN)
                        if (id == 2146420) ctx.Warnings.Add(tag + ": census r2 2146420: ModelColor (runtime) stands in white");
                    }
                    if (sub >= 2)
                    {
                        SetVec(mat, "_R2C", new Vector4(K(e, "scrollh", 0), K(e, "scrollv", 0), K(e, "mskdist", 0), K(e, "nsedist")));
                        SetVec(mat, "_R2D", new Vector4(K(e, "hueshif", 0), K(e, "saturtn"), K(e, "value"), 0));
                        L(R2X(e, "noise", "huenoise"), "_RampTex");
                        if (sub == 3)
                        {
                            L(e.Map("baseColor"), "_MainTex");
                            L(R2X(e, "dyemask", "dye"), "_DistortTex2");
                            Vector4 c = CV(e, "color", Vector4.one);
                            SetColor(mat, "_Tint", new Color(c.x, c.y, c.z, 1));
                        }
                        else
                        {
                            SetVec(mat, "_CubeCol", Vector4.one);   // the palette: white stand-in (UNPROVEN)
                            ctx.Warnings.Add(tag + ": census r2 2268725: the dye palette is a runtime composite: white stand-in");
                        }
                    }
                    if (id == 1761762 || id == 1946708 || id == 1946705 || id == 1998235 || id == 2044241) SetVec(mat, "_R2D", new Vector4(K(e, "hueshif", 0), K(e, "saturtn"), K(e, "value"), 1));   // no fog term
                    if (id == 1765051) opaque = true;
                    break;
                }
                case 202:
                {
                    float km = sub == 0 || sub >= 4 ? 2 : sub == 1 ? 1 : 3;
                    SetVec(mat, "_R2A", new Vector4(sub, km, 0, 0));
                    SetVec(mat, "_CubeCol", new Vector4(K(e, "ru", 0), K(e, "rv", 0), K(e, "gu", 0), K(e, "gv", 0)));
                    SetVec(mat, "_StepCol", new Vector4(K(e, "bu", 0), K(e, "bv", 0), 0, 0));
                    SetVec(mat, "_R2B", new Vector4(K(e, "dyesat"), K(e, "dyeadd", 0), 0, (float)(K(e, "fogdist", 10000) * ctx.UnityScale)));
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", D("depdist", 17.0));
                    if (sub == 0 || sub >= 4) L(e.Map("baseColor") ?? R2X(e, "color", "diffuse"), "_MainTex");
                    if (sub >= 4) L(R2X(e, "dyemask", "dye"), "_DistortTex2");
                    if (sub == 2 || sub == 3)
                    {
                        Vector4 c = CV(e, "color", Vector4.one);
                        SetColor(mat, "_Tint", new Color(c.x, c.y, c.z, c.w));
                        SetVec(mat, "_R2C", new Vector4(K(e, "flow", 0), K(e, "offsetu", 0), K(e, "offsetv", 0), 0));
                        L(R2X(e, "flow"), "_DistortTex2");
                        if (sub == 3) L(R2X(e, "ramp", "fresnel"), "_RampTex");
                    }
                    if (sub == 1)
                    {
                        SetVec(mat, "_R2D", new Vector4(1, 1, 1, 0));   // the palette: white stand-in (UNPROVEN)
                        ctx.Warnings.Add(tag + ": census r2 " + id + ": the dye palette is a runtime composite: white stand-in");
                    }
                    break;
                }
                case 203:
                    opaque = true;
                    SetVec(mat, "_R2A", new Vector4(sub, 0, 0, 0));
                    SetVec(mat, "_R2B", new Vector4(K(e, "disrevs"), K(e, "disfren"), 0, 0));
                    SetF(mat, "_DepthReject", 0f);
                    L(R2X(e, "normal", "distort2", "adddistort"), "_DistortTex2");
                    if (sub == 1) L(e.Map("baseColor") ?? R2X(e, "tint", "color"), "_MainTex");
                    break;
                case 204:
                    opaque = true;
                    SetVec(mat, "_R2B", CV(e, "perturb", Vector4.zero));
                    SetVec(mat, "_R2C", new Vector4(Kc(e, "step", 0, 0), Kc(e, "step", 1, 1), K(e, "slpertr", 0), K(e, "scanlb")));
                    SetVec(mat, "_R2D", new Vector4(K(e, "os"), 0, 0, 0));
                    SetVec(mat, "_CubeCol", CV(e, "difcol", Vector4.zero));
                    SetVec(mat, "_StepCol", CV(e, "slcol", Vector4.zero));
                    L(R2X(e, "perturb"), "_RampTex");
                    L(e.Map("baseColor") ?? R2X(e, "pattern"), "_MainTex");
                    L(R2X(e, "scanlines", "scan", "scanline"), "_DistortTex2");
                    break;
                case 205:
                    opaque = true;
                    SetVec(mat, "_R2B", CV(e, "perturb", Vector4.zero));
                    SetVec(mat, "_R2C", new Vector4(Kc(e, "distort", 0, 0), Kc(e, "distort", 1, 0), K(e, "percol", 0), 0));
                    SetVec(mat, "_CubeCol", CV(e, "discol", new Vector4(0.498f, 0.498f, 0.498f, 1)));
                    SetF(mat, "_DepthReject", 0f);
                    L(R2X(e, "perturb"), "_DistortTex2");
                    break;
                case 206:
                {
                    SetVec(mat, "_R2B", CV(e, "fadctrl", new Vector4(0, 1, 0, 1)));
                    SetVec(mat, "_R2C", new Vector4(K(e, "colmult"), 0, 0, 0));
                    Vector4 c = CV(e, "color", Vector4.one);
                    SetColor(mat, "_Tint", new Color(c.x, c.y, c.z, c.w));
                    L(e.Map("baseColor") ?? R2X(e, "color"), "_MainTex");
                    ctx.Warnings.Add(tag + ": census r2 3331546: the fade driver (VS v2.x) stands in as the vertex red; v1.z as 0 (UNPROVEN)");
                    break;
                }
            }
            if (mode == 207)
            {
                SetVec(mat, "_R2B", CV(e, "flow", new Vector4(1, 0, 1, 0)));
                SetVec(mat, "_R2C", new Vector4(Kc(e, "stepcol", 0, 0), Kc(e, "stepcol", 1, 1), 0, 0));
                SetVec(mat, "_R2A", new Vector4(0, 0, 0, (float)(10000.0 * ctx.UnityScale)));
                Vector4 en = CV(e, "endcl", Vector4.one), st = CV(e, "startcl", Vector4.one);
                SetColor(mat, "_Tint", new Color(en.x, en.y, en.z, 1));
                SetVec(mat, "_R2D", new Vector4(st.x, st.y, st.z, 0));
                SetVec(mat, "_CubeCol", new Vector4(K(e, "ru", 0), K(e, "rv", 0), K(e, "gu", 0), K(e, "gv", 0)));
                SetVec(mat, "_StepCol", new Vector4(K(e, "bu", 0), K(e, "bv", 0), 0, 0));
                SetF(mat, "_SoftFade", 1f);
                SetF(mat, "_DepDist", D("depdist", 17.0));
                L(e.Map("baseColor"), "_MainTex");
                L(R2X(e, "flow"), "_DistortTex2");
                ctx.Warnings.Add(tag + ": census r2 1761602: the per-particle phase (v0.x) is 0 and uv0' is uv0 (UNPROVEN)");
            }
            if (opaque)
            {
                SetF(mat, "_SrcBlend", (float)BlendMode.One);
                SetF(mat, "_DstBlend", (float)BlendMode.Zero);
                SetF(mat, "_ZWrite", 1f);
            }
            if (e.Gw2.ContainsKey("fogamt") && System.Math.Abs(K(e, "fogamt") - 1) > 1e-3)
                ctx.Warnings.Add(tag + ": census r2 " + id + ": fogamt not ported");
        }

        /// The R2 twins on the existing Distort routes (after BuildDistort's own settings).
        static void CensusR2DistortTweaks(MaterialContext ctx, Material mat, MaterialsFile.MaterialEntry e, long id)
        {
            switch (id)
            {
                case 2598415:   // 797215 with the camera fade over fogdist GW2 units
                {
                    Vector4 fr = mat.GetVector("_FlowRamp");
                    fr.z = (float)(e.Const("fogdist", 0, 10000) * ctx.UnityScale);
                    SetVec(mat, "_FlowRamp", fr);
                    break;
                }
                case 2591578:   // 1946875 with the mask at TEXCOORD0.zw (_FlowRamp.w 1) and no camera fade
                {
                    Vector4 fr = mat.GetVector("_FlowRamp");
                    fr.z = 1e9f;
                    fr.w = 1;
                    SetVec(mat, "_FlowRamp", fr);
                    break;
                }
                case 3331647:   // 2236615 with alpha = soft(depdist) only
                    SetF(mat, "_AlphaSource", 0f);
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", (float)(e.Const("depdist", 0, 16.0) * ctx.UnityScale));
                    SetF(mat, "_DepthReject", 1f);
                    break;
                case 3707490:   // 592660 without the ramp, stepcol.x x diffade
                {
                    SetF(mat, "_UseRamp", 0f);
                    Vector4 sc = mat.GetVector("_StepCol");
                    sc.x = (float)(e.Const("stepcol", 0, 1) * e.Const("diffade", 0, 1));
                    SetVec(mat, "_StepCol", sc);
                    break;
                }
                case 2174880:   // 47396 x soft(dfade)
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", (float)(e.Const("dfade", 0, 17.0) * ctx.UnityScale));
                    break;
            }
        }
    }
}
