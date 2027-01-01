// castlemist: AMAT census round r4 (batches 26-31, ps read 2026-11-07; amat_census/read/batch_26..31.md, the ledger
// amat_census/integrate_r4.md). All 240 groups of these batches are lit models (mounts, gliders, gear, props); their bodies ride the
// exporter's lit profiles (src/exportgltf/shader_profiles.cpp, census_r4) and the generic lit path. This file wires the two shared
// add-ons this round owns, per AMAT, on top of whatever body the material gets:
//   - the census dye forms (GW2CensusR4.cginc CM_R4Dye; _UseDye + _R4DyeForm 400 sequential / 401 weighted, 0 = GW2Core CM_Dye,
//     _R4DyeK channel select for the two-channel hsgldr / Dye2 form), rows bound by name (hsmnt a..n, hsgldr a..f);
//   - ripple-on-lit / rise (CM_R4RippleSurface; _R4Rip 400 / 401): the mount "summon" ripple of batches 26-31 as a clip x dn and an
//     unlit emission on the lit body.
// The texture roles of the noise / triplanar maps and the dye mask are guesses (no member AMAT is in an export: UNPROVEN until a
// materials.json shows them).

using System.Collections.Generic;
using UnityEngine;

namespace Castlemist
{
    public static partial class CastlemistMaterials
    {
        const int R4None = -1, R4CmDye = 0, R4Seq = 400, R4Sum = 401;
        // census phase 3: the post-light forms (CM_R9PostDye): 900 the weighted sum, 901 the guild recolour (seq, hsgldr, mask .rg), 902 the
        // glider post-dye (seq, hsgldr, the constant weights dyechan, no mask)
        const int R9PostSum = 900, R9Guild = 901, R9PostConst = 902;
        // ripple colour sets: 0 the literal set (1, .702, 0)->(1, .957, .702) / (0, 1, .467)->(.702, .933, 1); 1-3 RIPDYE A / B / C
        // (computed in the shader from the channel-4 rows); 10 8f75's literal orange sweep; 11 batch 31 61b7's rplwclr / rphgclr +
        // trlwclr / trhgclr; 12 batch 31 0d73's riplowc / riphigc + trhigc -> trlowc; 13 L-RISE cola..cold; 14 L-RISE, cola / colb swapped
        const int RcLit = 0, RcA = 1, RcB = 2, RcC = 3, RcOrange = 10, RcUni31 = 11, RcUni31b = 12, RcRise = 13, RcRiseSwap = 14;

        sealed class R4Spec
        {
            public int Dye = R4None;            // R4None, R4CmDye, R4Seq, R4Sum
            public string Rows = "hsmnt";
            public bool Two;                    // the two-channel form: mask .rg only (hsgldr, Dye2)
            public int Rip;                     // 0, 400 ripple, 401 rise simple
            public int Col = RcLit;
            public float Rim = 1f;              // 0.8: rim08 / _RippleRim 0.8
            public bool Raw;                    // the noise used raw (no x 2 - 1)
            public float Height = 1f;           // -1: L-RISE's (maxscl - minscl) denominator
            public bool NoiseIsBase;            // 2191504 / 1964182: the ripple noise reads t0 (the diffuse)
            public bool NoHole;                 // census phase 3: `_RiseCutNoHole`, the clip on the band only (_R4RipC.w 1)
            public int TriBack = 2, NoiseBack = 1;  // census phase 3: the fallback extras, counted from the last (3753721: noise t2 / tri t3 = 2, 1)
            public bool TriNormal;              // census phase 3: `_RippleTexNormal` / `_RippleTriNormal`, the triplanar taps decoded as normals
        }

        static R4Spec D(int form, bool two = false, string rows = "hsmnt") { return new R4Spec { Dye = form, Two = two, Rows = rows }; }
        static R4Spec Rp(int form = R4None, int col = RcLit, float rim = 1f, bool raw = false, bool two = false, string rows = "hsmnt",
                         int rip = 400, float height = 1f, bool noiseBase = false, bool noHole = false, int triBack = 2, int noiseBack = 1,
                         bool triNormal = false)
        {
            return new R4Spec { Dye = form, Two = two, Rows = rows, Rip = rip, Col = col, Rim = rim, Raw = raw, Height = height, NoiseIsBase = noiseBase,
                                NoHole = noHole, TriBack = triBack, NoiseBack = noiseBack, TriNormal = triNormal };
        }

        /// Census r4: AMAT -> the dye form / ripple add-on its read shader carries (batch_NN.md rows). The dye form is the order of the
        /// shader's own uniforms: channel by channel (hsmnta b c) = R4Seq, row by row (hsmnta d g l) = R4Sum (gw2-proofs-materials.md).
        static readonly Dictionary<long, R4Spec> CensusR4 = new Dictionary<long, R4Spec>
        {
            // ---- batch 26 (B26-RIPLIT: the literal set, rim4; c690 / 1229 raw noise)
            { 3106854, Rp(R4Sum, raw: true) }, { 3188152, Rp(R4Sum) }, { 2306898, Rp() },
            { 2083606, Rp(R4Sum) }, { 2418925, Rp(R4Sum) },
            { 2156025, Rp(R4Sum) }, { 2213103, Rp(R4Seq) }, { 2418910, Rp(R4Sum) }, { 2191506, Rp(R4Seq) },
            { 1964188, Rp() }, { 2565529, Rp() }, { 2236935, Rp(R4Sum) }, { 2667025, Rp(R4Sum) }, { 2127683, Rp(R4Seq) },
            { 3107176, D(R4Sum) }, { 1875572, D(R4Seq) }, { 1750285, D(R4Seq) }, { 2069541, D(R4Sum) }, { 2156028, D(R4Sum) },
            { 2419175, D(R4Sum) }, { 2127693, D(R4Seq) }, { 1964311, D(R4Seq) },
            // ---- batch 27 (B14 ripple: the literal set; RIPDYE A-D; SEQ = 400, SUM = 401)
            { 2069375, Rp(R4Seq) }, { 2127684, Rp(R4Sum) }, { 2667026, Rp(R4Sum) }, { 2075809, Rp(R4Seq) },
            { 1964182, Rp(R4Seq, noiseBase: true) }, { 2472307, Rp(R4Sum) }, { 2179687, Rp(R4Sum) },
            { 2191504, Rp(R4Seq, RcA, noiseBase: true) }, { 2236934, Rp(R4Seq, RcB) }, { 2213104, Rp(R4Sum, RcB) }, { 2191507, Rp(R4Sum, RcC) },
            { 2109907, Rp(R4Seq, RcOrange) },                                // RIPDYE D: its band colour UNPROVEN (the literal one)
            { 2199510, Rp(R4Sum, RcB) },                                     // RIPDYE B or C: not separated (UNPROVEN)
            { 2127968, D(R4Seq) }, { 2329403, D(R4Sum) }, { 1876826, D(R4Seq, true) }, { 2069558, D(R4Sum) }, { 2351555, D(R4Sum) },
            { 2197952, D(R4Sum) }, { 1875310, D(R4Seq) }, { 2665504, D(R4Sum) }, { 2075813, D(R4Seq) }, { 3023821, D(R4Sum) },
            { 3188517, D(R4Sum) }, { 1862457, D(R4Seq) }, { 1876608, D(R4Seq) }, { 2344197, D(R4Sum) }, { 1862458, D(R4Seq) },
            { 2083619, D(R4Sum) }, { 2163247, D(R4Sum) },
            // ---- batch 28 (R-B14; _RippleDyeCol 1 = RIPDYE B; 3796558 _RippleRim 0.8; 2124189 raw noise)
            { 2213105, Rp(R4Sum, RcB) }, { 2213106, Rp(R4Sum, RcB) }, { 2286370, Rp(R4Sum) }, { 2344192, Rp(R4Sum) },
            { 2083605, Rp(R4Seq) }, { 1915264, Rp(R4Seq) }, { 3796558, Rp(R4Seq, rim: 0.8f) }, { 2069373, Rp(R4Sum) },
            { 1767751, Rp(R4Seq) }, { 2213102, Rp(R4Seq, RcB) }, { 2602179, Rp(R4Seq) }, { 2124189, Rp(raw: true) },
            { 2418917, Rp(R4Sum) }, { 2191503, Rp(R4Seq) },                  // + B28-VOID: shared:void (owner r7)
            { 2015391, D(R4Seq) }, { 1750666, D(R4Seq) }, { 1983561, D(R4Seq) }, { 2603182, D(R4Seq) }, { 1996518, D(R4Seq, true) },
            { 3023060, D(R4Seq) }, { 2449464, D(R4Sum) }, { 2191508, D(R4Sum) }, { 2247721, D(R4Sum) }, { 2247723, D(R4Sum) },
            { 1875166, D(R4Seq) }, { 2069648, D(R4Seq) }, { 2419037, D(R4Sum) }, { 3442866, D(R4Sum) },   // B28-VOID bodies: shared:void (owner r7)
            // ---- batch 29 (B14 ripple, the literal set)
            { 1933058, Rp(R4Seq) }, { 2069374, Rp(R4Sum) }, { 2015184, Rp(R4Seq) }, { 3436852, Rp(R4Sum) }, { 2124187, Rp(R4Sum) },
            { 3376101, Rp(R4Sum) }, { 2270848, Rp(R4Sum) }, { 1999170, Rp(R4Seq) },
            { 2575539, D(R4Seq) }, { 2015524, D(R4Seq) }, { 2127817, D(R4Sum) }, { 2123481, D(R4Sum) }, { 3365873, D(R4Sum) },
            { 2261384, D(R4Sum) }, { 3708710, D(R4Sum) },
            // ---- batch 30 (L-RISE: cola..cold, (maxscl - minscl); 2075806 the simple form; 3676070 / 3172175 baked = the literal set)
            { 2029156, Rp(col: RcRise) }, { 2063497, Rp(col: RcRiseSwap) },
            { 2075806, Rp(col: RcRise, rip: 401) },
            { 3676070, Rp(R4Sum) }, { 3172175, Rp(R4Sum) },
            { 3172276, D(R4Sum) }, { 2384393, D(R4Seq, true, "hsgldr") }, { 2303331, D(R4Sum) }, { 2314107, D(R4Sum) },
            // ---- batch 31 (RIP: CM_Dye is GW2Core's own form; Dye2 = two-channel sequential)
            { 2700362, Rp(R4CmDye) }, { 2149943, Rp(R4Seq, RcUni31, two: true, rows: "hsgldr") },
            { 3796557, Rp(R4CmDye, rim: 0.8f) }, { 3796556, Rp(R4CmDye, rim: 0.8f) }, { 2667027, Rp(R4CmDye) }, { 3630040, Rp(R4CmDye) },
            { 3769081, Rp(col: RcUni31b, rim: 0.8f) },
            { 1029815, D(R4Seq, true, "hsgldr") }, { 1411131, D(R4Seq, true, "hsgldr") }, { 1322501, D(R4Seq, true, "hsgldr") },
            { 1437850, D(R4Seq, true, "hsgldr") }, { 1729407, D(R4Seq, true, "hsgldr") }, { 1876178, D(R4Seq, true, "hsgldr") },
            { 2051614, D(R4Seq, true, "hsgldr") }, { 1459282, D(R4Seq, true, "hsgldr") }, { 2286315, D(R4Seq, true) },
            { 2256361, D(R4CmDye) }, { 2303330, D(R4CmDye) }, { 2433120, D(R4CmDye) }, { 2593732, D(R4CmDye) },
            // ---- census merge 2026-11-08 (integrate_merge.md): the other rounds' shared:dye-forms / shared:ripple-on-lit deferrals on
            //      lit bodies, routed onto this table. Only the dye form / ripple named by the spec row is wired; each group's other
            //      terms (glows, layer dyes, tints, wraps, cut options) stay as their round's ledger lists them. UNPROVEN as the rows above.
            // r3 (batches 22 / 25): B22-RIPPLE = L-RISE (batch 48's note); B14 + _RippleCol cola..cold; the SEQ / SUM legacy-spec clips
            { 2117631, Rp(col: RcRise) },
            { 2056405, Rp(col: RcRise) }, { 2056406, Rp(col: RcRise) }, { 2150051, Rp(col: RcRise) },
            { 1996486, D(R4Seq) }, { 2323964, D(R4Sum) }, { 2485639, Rp(R4Sum) },
            // r5 (batches 32-37): B14 ripples (the literal set), the sequential / sum / transposed (= 401) dyes
            { 2602180, Rp() }, { 1964184, Rp() }, { 1876407, Rp() }, { 1876405, Rp() }, { 2069371, Rp() }, { 1915263, Rp() },
            { 2069369, Rp(R4Seq) }, { 1983557, Rp(R4Seq) }, { 1999169, Rp(R4Seq) }, { 1876409, Rp(R4Seq, triNormal: true) },
            { 2281194, D(R4Sum) }, { 3187496, D(R4Sum) }, { 3429089, D(R4Sum) }, { 2261351, D(R4Sum) }, { 2229201, D(R4Sum) },
            { 1876850, D(R4Seq) }, { 2351554, D(R4Sum) }, { 2332296, D(R4Sum) }, { 2270371, D(R4Sum) },
            // r6 (batches 38-39): 75b0 unlit SEQ(2 D vc) (mask t1); 8233 B14 on the layer-dye body; cf68 the forward-lit SEQ body + B14
            { 1891695, D(R4Seq) }, { 2602181, Rp() }, { 3676071, Rp(R4Sum) },
            // r7 (batch 48): the L-RISE family (cola..cold, (maxscl - minscl)); c07b swapped; 20d0 / f7c4 / 6400 raw noise; b5b5 rise simple
            { 2117628, Rp(col: RcRise) }, { 2056404, Rp(col: RcRise) }, { 2117626, Rp(col: RcRise) },
            { 2029153, Rp(col: RcRiseSwap) }, { 2029154, Rp(col: RcRise) }, { 2117630, Rp(col: RcRise) },
            { 2117627, Rp(col: RcRise) }, { 2075804, Rp(col: RcRise, raw: true) },
            { 2117629, Rp(col: RcRise, raw: true) }, { 2075808, Rp(col: RcRise, raw: true) },
            { 2075807, Rp(col: RcRise, rip: 401) },
            // r8 (batches 52 / 54): B14 on LB + ENV / B52-PBR; L-RISE baked (3676070's literal set; rim4, the hole kept)
            { 2602186, Rp() }, { 2602185, Rp() }, { 2602184, Rp() },
            { 3098674, Rp() }, { 3270749, Rp() }, { 3376104, Rp() }, { 2602183, Rp() },
            // ---- census phase 3 (2026-11-08, integrate_merge.md "Shared bodies, phase 3"): the ripple variants R4Spec could not express.
            //      Rim -1 = `_RiseNoRim` (constant 1); noHole = `_RiseCutNoHole`; swap = noise below the triplanar slot. Body terms as above.
            { 2056403, Rp(col: RcRise, rim: -1f) },                         // batch 48 f774: L-RISE, no N.V rim, tri t2 / perturb t3
            { 3753721, Rp(rim: 0.8f, triBack: 1, noiseBack: 2) },                       // batch 54 af53: baked, rim08, noise t2 / tri t3, cut sat(2D.a) Y
            { 3780547, Rp(rim: 0.8f, noHole: true) },                       // batch 54 b4c2: baked, rim08, noise t4 / tri t3, cut Y
            { 3780546, Rp(rim: 0.8f, noHole: true) },                       // batch 54 7a59: two-layer PL, baked, rim08, noise t7 / tri t6
            { 3376103, Rp(noHole: true) },                                  // batch 54 3ede: three-layer PL, baked, rim4, noise t9 / tri t8
            { 3376102, Rp(noHole: true) },                                  // batch 54 2513: B35-HR (wired in r5) + baked rise, noise t8 / tri t7
            { 2075805, Rp(col: RcRise, rip: 401, noHole: true) },           // batch 48 0805: rise simple on PL, clip on Y only
            { 2406931, D(R9PostSum) }, { 2406932, D(R9PostSum) },          // batch 36 369f / 93b3 `_DyePostLight` (mask t4 uv0)
            { 2199308, D(R9Guild, true, "hsgldr") }, { 2199307, D(R9Guild, true, "hsgldr") },   // batch 36 7db8 / 67ba `_GuildRecolor` (t4 uv1' .rg)
            { 2140536, D(R9PostConst, true, "hsgldr") },                   // batch 34 86ac `_LitPostDye` (dyechan); its DM body: as routed
            { 2083604, Rp(col: RcRise, rip: 401, noHole: true) },           // batch 25 69b5 "B08": = the rise simple (edge 0.1, no noise; dxbc
                                                                            //   read 2026-11-08), cola->colb sweep, colc->cold band, clip on Y
            { 2602182, Rp() },                                              // batch 36 afba B36-REVEAL = the baked rise (rim4, edge .15; dxbc 2026-11-08)
            { 3729311, Rp(R9PostSum) },                                     // batch 36 3e13: the same reveal + `_DyePostLight` (mask t4 uv0) on lit + edge
            { 1871957, Rp(R4Seq) },                                         // batch 37 791d: B14 + SEQ (colour triplanar = the usual form)
            { 3771082, Rp(rim: 0.8f, noHole: true, triBack: 2, noiseBack: 1) }, // batch 47 2107: void-lite 731 + B14 (rim08, noise t6 / tri t5), clip b1
            { 2485640, Rp(col: RcB, noHole: true) },                        // batch 47 856f: void-lite 732 + B14, _RippleDyeCol 1 (= RIPDYE B), clip b1
            { 2286372, Rp(col: RcB, noHole: true) },                        // batch 48 3b84: B48-VOIDDYE + rise, Dye4(red) band (RIPDYE B: UNPROVEN gate)
            { 2191505, Rp(col: RcC) },                                      // batch 48 6b53: the rise of B48-STORM (Dye4(red), sat(4 e Dr) = RIPDYE C);
                                                                            //   the storm body itself is not ported
            { 2069370, Rp(R4Seq, triBack: 3, noiseBack: 2) },               // batch 38 4d52 B38-VOID: the B14 ripple + SEQ (t4) only (tri t5 / noise t6
            { 1876406, Rp(R4Seq, triBack: 3, noiseBack: 2) },               //   below the void map t7: UNPROVEN slots); the B38-VOID window is not ported
            { 1876408, Rp(R4Seq, triNormal: true, triBack: 4) },            // batch 38 b5ba: B14 + SEQ, triplanar t4 as normals, noise t7 (t4 = 4th
                                                                            //   extra from the end if t4..t7 are all extras: UNPROVEN)
        };

        /// The dye mask extra (role names UNPROVEN beyond the ripper's "dyemask", src/ripper/shader_dye.cpp).
        static MaterialsFile.MapRef R4DyeMask(MaterialsFile.MaterialEntry e)
        {
            foreach (string r in new[] { "dyemask", "dyemsk", "dye", "dyemap" })
            {
                MaterialsFile.Extra x = e.ExtraOf(r);
                if (x != null) return x.Map;
            }
            return null;
        }

        /// The dye rows <prefix>a..n -> _Dye1R.._Dye4B (raw); channels past @p channels and missing rows: the identity. True when some row
        /// is not the identity (a picked dye).
        static bool R4DyeRows(Material mat, MaterialsFile.MaterialEntry e, string prefix, int channels)
        {
            string[] L = { "a", "b", "c", "d", "e", "f", "g", "h", "i", "l", "m", "n" };
            string[] P = { "_Dye1R", "_Dye1G", "_Dye1B", "_Dye2R", "_Dye2G", "_Dye2B", "_Dye3R", "_Dye3G", "_Dye3B", "_Dye4R", "_Dye4G", "_Dye4B" };
            bool dyed = false;
            for (int k = 0; k < 12; k++)
            {
                Vector4 id = k % 3 == 0 ? new Vector4(1, 0, 0, 0) : k % 3 == 1 ? new Vector4(0, 1, 0, 0) : new Vector4(0, 0, 1, 0);
                Vector4 v = k / 3 < channels ? CV(e, prefix + L[k], id) : id;
                if ((v - id).sqrMagnitude > 1e-8f) dyed = true;
                SetVec(mat, P[k], v);
            }
            return dyed;
        }

        /// The noise / triplanar extras of a lit ripple: by role when the export names them as 3670906's (flowulk / perturbulk), else the
        /// last two extras (the read groups put them in the two highest material slots: UNPROVEN, the extras are in slot order).
        static void R4RippleMaps(MaterialsFile.MaterialEntry e, R4Spec s, out MaterialsFile.MapRef noise, out MaterialsFile.MapRef tri)
        {
            MaterialsFile.Extra n = e.ExtraOf("flowulk") ?? e.ExtraOf("noise"), t = e.ExtraOf("perturbulk") ?? e.ExtraOf("triplanar");
            noise = n != null ? n.Map : null;
            tri = t != null ? t.Map : null;
            int c = e.Extras.Count;
            if (s.NoiseIsBase) noise = e.Map("baseColor");
            int ti = s.NoiseIsBase ? 1 : s.TriBack, ni = s.NoiseBack;
            if (tri == null && c >= ti) tri = e.Extras[c - ti].Map;
            if (noise == null && !s.NoiseIsBase && c >= ni) noise = e.Extras[c - ni].Map;
        }

        static void CensusR4Tweaks(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_R4DyeForm", 0f);
            SetF(mat, "_R4Rip", 0f);
            SetF(mat, "_R4RipAnim", 0f);
            if (CensusR4Fx.TryGetValue(e.Amat, out int fx)) { CensusR4Mesh(ctx, mat, tag, folder, e, fx); return; }
            if (!CensusR4.TryGetValue(e.Amat, out R4Spec s)) return;

            if (s.Dye != R4None || s.Col == RcA || s.Col == RcB || s.Col == RcC)
            {
                bool dyed = R4DyeRows(mat, e, s.Rows, s.Rows == "hsgldr" || s.Two ? 2 : 4);
                SetVec(mat, "_R4DyeK", s.Dye == R9PostConst ? new Vector4(CX(e, "dyechan", 0), (float)e.Const(CN(e, "dyechan"), 1, 0), 0, 0)
                                       : s.Two ? new Vector4(1, 1, 0, 0) : Vector4.one);
                SetVec(mat, "_R4DyeOpt", Vector4.zero);
                MaterialsFile.MapRef m = R4DyeMask(e);
                MaterialsFile.MapRef bc = e.Map("baseColor");
                // The ripper bakes a picked dye into the diffuse when the mask shares its UV set (shader_dye.cpp set_shader_dyes): then
                // the shader dye would apply twice
                bool baked = dyed && m != null && bc != null && m.Uv == bc.Uv;
                if (s.Dye == R9PostConst)
                {
                    SetF(mat, "_UseDye", 1f);
                    SetF(mat, "_R4DyeForm", s.Dye);
                }
                else if (s.Dye != R4None && m != null && !baked)
                {
                    Layer(ctx, mat, tag, folder, m, "_DyeMask", "_DyeMaskUV");
                    SetF(mat, "_UseDye", 1f);
                    SetF(mat, "_R4DyeForm", s.Dye);
                }
                else if (s.Dye != R4None)
                    ctx.Warnings.Add(tag + ": census r4 dye (AMAT " + e.Amat + ") " + (baked ? "left off: the export's diffuse is already dyed"
                                                                                           : "without its dye mask (role UNPROVEN)"));
            }

            if (s.Rip >= 400)
            {
                SetF(mat, "_R4Rip", s.Rip);
                SetVec(mat, "_R4RipA", new Vector4(CX(e, "minscl", 1), CX(e, "maxscl", 1), CX(e, "prtbrip", 0), s.TriNormal ? 1 : 0));
                SetF(mat, "_R4RipAnim", CX(e, "ripanim", 0));
                SetVec(mat, "_R4RipF", CV(e, "sclspdf", Vector4.zero));
                SetVec(mat, "_R4RipN", CV(e, "sclspdn", Vector4.zero));
                SetVec(mat, "_R4RipO", new Vector4(s.Rim, s.Raw ? 1 : 0, s.Height, 0));
                int cm = s.Col == RcA ? 1 : s.Col == RcB ? 2 : s.Col == RcC ? 3 : 0;
                SetVec(mat, "_R4RipC", new Vector4(cm, 1, 1, s.NoHole ? 1 : 0));   // y is not used: CM_ObjG gives the object position in GW2 units
                Vector4 rl = new Vector4(1, 0.701961f, 0, 1), rh = new Vector4(1, 0.956863f, 0.701961f, 1);
                Vector4 tl = new Vector4(0, 1, 0.466667f, 1), th = new Vector4(0.701961f, 0.933333f, 1, 1);
                switch (s.Col)
                {
                    case RcOrange: rl = new Vector4(0.862745f, 0.549020f, 0.298039f, 1); rh = new Vector4(0.929412f, 0.839216f, 0.619608f, 1); break;
                    case RcUni31: rl = CV(e, "rplwclr", rl); rh = CV(e, "rphgclr", rh); tl = CV(e, "trlwclr", tl); th = CV(e, "trhgclr", th); break;
                    case RcUni31b: rl = CV(e, "riplowc", rl); rh = CV(e, "riphigc", rh); tl = CV(e, "trhigc", tl); th = CV(e, "trlowc", th); break;
                    case RcRise: rl = CV(e, "cola", rl); rh = CV(e, "colb", rh); tl = CV(e, "colc", tl); th = CV(e, "cold", th); break;
                    case RcRiseSwap: rl = CV(e, "colb", rl); rh = CV(e, "cola", rh); tl = CV(e, "colc", tl); th = CV(e, "cold", th); break;
                }
                SetVec(mat, "_R4RipLo", rl); SetVec(mat, "_R4RipHi", rh); SetVec(mat, "_R4TrLo", tl); SetVec(mat, "_R4TrHi", th);
                if (s.Rip == 400)
                {
                    R4RippleMaps(e, s, out MaterialsFile.MapRef noise, out MaterialsFile.MapRef tri);
                    Layer(ctx, mat, tag, folder, noise, "_SfFlow", null);
                    Layer(ctx, mat, tag, folder, tri, "_SfTile", null);
                    if (noise == null || tri == null) ctx.Warnings.Add(tag + ": census r4 ripple (AMAT " + e.Amat + ") without its noise / triplanar map");
                }
                // the ripple's clip (sat(2 T.a) dn) is in the forward passes only: the shadow keeps the whole body (not ported)
            }
        }

        /// Census r4 mesh effects: AMAT -> _CxMode (400-499; GW2CensusR4.cginc CM_R4Mesh).
        static readonly Dictionary<long, int> CensusR4Fx = new Dictionary<long, int>
        {
            { 3107323, 400 },   // batch 30 b933 FX-ROTRING
        };

        static void CensusR4Mesh(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, int m)
        {
            SetF(mat, "_UseCensusFx", 1f);
            SetF(mat, "_CxMode", m);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply",
                                         "_PremultipliedBase", "_UseNormalMap", "_UseDetailMod", "_UseDye" })
                SetF(mat, f, 0f);
            if (e.Blend != null && e.Blend.SrcRgb != 0)
            {
                mat.renderQueue = Mathf.Max(mat.renderQueue, (int)UnityEngine.Rendering.RenderQueue.Transparent + e.RenderQueueOffset);
                mat.SetShaderPassEnabled("ShadowCaster", false);
                mat.SetOverrideTag("RenderType", "Transparent");
                SetF(mat, "_ZWrite", 0f);
            }
            SetF(mat, "_UnityScale", ctx.UnityScale);
            SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
            MaterialsFile.MapRef X(int n) { return n < e.Extras.Count ? e.Extras[n].Map : null; }
            switch (m)
            {
                case 400:
                    // 3107323 (batch 30, ps read 2026-11-07): t0 baseColor; t1 / t2 / t3 = the extras in slot order (roles UNPROVEN: no export)
                    Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
                    Layer(ctx, mat, tag, folder, X(0), "_MaskTex", null);
                    Layer(ctx, mat, tag, folder, X(1), "_VdTex", null);
                    Layer(ctx, mat, tag, folder, R4DyeMask(e) ?? X(2), "_DyeMask", null);
                    R4DyeRows(mat, e, "hsmnt", 4);
                    SetVec(mat, "_R4DyeK", Vector4.one);
                    SetVec(mat, "_CxA", CV(e, "rota", Vector4.zero));
                    Vector4 rb = CV(e, "rotb", Vector4.zero), mb = CV(e, "mltblnd", new Vector4(1, 0, 0, 0));
                    SetVec(mat, "_CxB", new Vector4(rb.x, rb.y, mb.x, mb.y));
                    SetVec(mat, "_CxC", CV(e, "uvoffst", new Vector4(0, 0, 1, 1)));
                    SetVec(mat, "_CxD", CV(e, "color", Vector4.one));
                    if (e.Extras.Count < 3) ctx.Warnings.Add(tag + ": census r4 3107323 with " + e.Extras.Count + " extras (4 maps expected)");
                    break;
            }
        }

        /// The clip-animated ripple constant (ripanim: the mount summon) of the census r4 ripples.
        static bool CensusR4AnimatedProperties(MaterialsFile.MaterialEntry e, string constant, List<KeyValuePair<string, int>> r)
        {
            if (constant != "ripanim" || !CensusR4.TryGetValue(e.Amat, out R4Spec s) || s.Rip < 400) return false;
            r.Add(new KeyValuePair<string, int>("_R4RipAnim", 0));
            return true;
        }
    }
}
