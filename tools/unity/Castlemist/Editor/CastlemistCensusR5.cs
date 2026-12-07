// castlemist: AMAT census round r5 (batches 32-37; amat_census/read/batch_32..37.md, ps read 2026-11-07), integrated 2026-11-08.
// Per-group status (ported / deferred, with reasons) is in amat_census/integrate_r5.md. This file routes the round's AMATs; the HLSL is in
// GW2CensusR5.cginc (cutout options, the B35-HR smoothness), GW2CensusR5Mesh.cginc (census mesh modes 500-599) and
// GW2CensusR5Particle.cginc (particle families 500-599). Most of these AMATs are lit props: their body is the exporter's profile row
// (src/exportgltf/shader_profiles.cpp, "census r5" block; it shows after a re-export), and this file adds what the Unity lit path can take
// on top: the batch-32 cutout (CUT), the fademod without modxcol, the modxcol x 2 tint, and the hi-res body (B35-HR, owned by r5).
// None of these AMATs is in an export yet: the extra slots they read are bound by role name where GW2's names are known (cutout, perturb,
// mod, normal, ramp) and in the exporter's slot order otherwise (UNPROVEN until an export carries them).

using System.Collections.Generic;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist
{
    public static partial class CastlemistMaterials
    {
        // ---------------------------------------------------------------------------------------------------------------------------------
        // Particles

        /// Round r5's particle AMATs: their family (500-599 = GW2CensusR5Particle.cginc; the rest are variants of read families).
        static readonly Dictionary<long, ParticleFamily> CensusR5Family = new Dictionary<long, ParticleFamily>
        {
            // batch 33: B33-TENSION (family 500)
            { 958055, (ParticleFamily)500 }, { 1762748, (ParticleFamily)500 }, { 1876825, (ParticleFamily)500 },
            { 1421038, ParticleFamily.Soft },          // ecf4: soft + the deptest band (depdist / depsmax) + a normalised palette
            { 2591871, ParticleFamily.LitNormal },     // cefe: = 698549 (fogamt not ported)
            { 2156157, ParticleFamily.LitStep },       // cdb0: mode 17 without the subsurface
            { 1861725, ParticleFamily.Fade }, { 2237140, ParticleFamily.Fade },   // 602a / 0dfd: family 4 x 2 vc (dyes deferred)
            { 2037851, ParticleFamily.MotionBlur },    // 214b: 831279 with the step fixed at 0.75, no diffade (dye deferred)
            { 1762093, ParticleFamily.LitStep }, { 2199381, ParticleFamily.LitStep },   // 9e8e / b8fd: mode 16 (+ tint / glow, not ported)
            // batch 34
            { 2260300, ParticleFamily.Fade },          // 4135: family 4 x 2 vc, soft 17 (x the normalised palette: white)
            { 1932566, ParticleFamily.Fade },          // fe62: opaque, cut T.a < 0.5, 2 T pal
            { 2270110, ParticleFamily.LitStep },       // b03e: 1009180 (mode 16) x eataway on the clip (not ported: 1 = 1009180)
        };

        /// Round r5's particle families (500-599): the per-family setup (GW2CensusR5Particle.cginc names the constants).
        static void CensusR5Particle(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, ParticleFamily fam)
        {
            switch ((int)fam)
            {
                case 500:   // B33-TENSION: f00c 958055, be13 1762748 (the band: _PtcEdge from the generic setup), 509c 1876825 (+ dye, deferred)
                    Layer(ctx, mat, tag, folder, e.Map("normal") ?? CensusR5Slot(e, 1), "_LayerTex", null);
                    SetVec(mat, "_PtcPert", new Vector4(CX(e, "nfallof", 0.1), CX(e, "surften", 0), CX(e, "opacity", 0), 0));
                    SetVec(mat, "_PtcColor", CV(e, "speccp", new Vector4(0, 0, 0, 32)));
                    SetVec(mat, "_PtcGlowA", CV(e, "envcol", Vector4.zero));
                    SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
                    if (e.Amat == 1876825) ctx.Warnings.Add(tag + ": 1876825's sequential dye is not drawn (census r5; shared:dye-forms, owner r4)");
                    break;
            }
        }

        /// Round r5's options on the read particle families (after the family setup).
        static void CensusR5ParticleTweaks(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, ParticleFamily fam)
        {
            if (!CensusR5Family.ContainsKey(e.Amat)) return;
            switch (e.Amat)
            {
                case 1421038:
                    // ecf4 (batch 33): rgb = 4 p T vc, p = normalize(max(pal(dyedot), 0.001)) (white: 0.577); a = T.a vc.a band(depdist, depsmax)
                    SetF(mat, "_PtcBright", 2f * 0.57735f);
                    SetVec(mat, "_PtcEdge", new Vector4(1, CX(e, "depsmax", 0), 0, 0));
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", CX(e, "depdist", 17) * ctx.UnityScale);
                    ctx.Warnings.Add(tag + ": 1421038's palette (dyedot) is a runtime composite: white stand-in (UNPROVEN)");
                    break;
                case 2156157:
                    // cdb0 (batch 33): mode 17 without the subsurface (sssmult 0); `normals` scales the normal map (not ported: 1); x soft(depdist)
                    // is not in mode 17 (UNPROVEN loss)
                    SetF(mat, "_PtcLitMode", 17f);
                    Layer(ctx, mat, tag, folder, e.Map("normal"), "_LayerTex", null);
                    Layer(ctx, mat, tag, folder, null, "_MaskTex", null);
                    SetVec(mat, "_PtcColor", Vector4.one);
                    SetVec(mat, "_PtcPert", new Vector4(0, CX(e, "normals", 1), 0, 0));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case 1762093: case 2199381: case 2270110:
                    // 9e8e / b8fd / b03e: 1009180's mode 16 (GW2's light pre-pass sprite). Not ported: 9e8e's 2 diffclr tint, diffclr.w cut and
                    // emission (t2 emsvpwr emsvclr vc); b8fd's perturbed uv (t3 difptrb) and glow (t1 glowcm); b03e's x eataway on the clip
                    SetF(mat, "_PtcLitMode", 16f);
                    Layer(ctx, mat, tag, folder, e.Map("normal"), "_LayerTex", null);
                    SetVec(mat, "_PtcColor", CV(e, "speccp", new Vector4(1, 1, 1, 32)));
                    SetF(mat, "_FrameBlend", 0f);
                    SetF(mat, "_AdditiveFog", 0f);
                    SetF(mat, "_ZWrite", 1f);
                    break;
                case 1861725: case 2237140: case 2260300:
                    // 602a / 0dfd (soft over dfade, from the generic chain) / 4135 (soft over the literal 17): c = T vc, rgb x 2
                    SetF(mat, "_PtcVcColour", 1f);
                    if (e.Amat != 2260300) ctx.Warnings.Add(tag + ": " + e.Amat + "'s dye is not drawn (census r5; shared:dye-forms, owner r4)");
                    break;
                case 1932566:
                    // fe62 (batch 34): opaque; discard T.a - 0.5 < 0; rgb = 2 T pal (pal white; no vertex colour: vc is white on its meshes, UNPROVEN)
                    SetF(mat, "_PtcVcColour", 1f);
                    SetF(mat, "_Cutoff", 0.5f);
                    SetF(mat, "_SoftFade", 0f);
                    SetF(mat, "_AdditiveFog", 0f);
                    SetF(mat, "_ZWrite", 1f);
                    break;
                case 2037851:
                    ctx.Warnings.Add(tag + ": 2037851's sequential dye is not drawn (census r5; shared:dye-forms, owner r4)");
                    break;
            }
        }

        // ---------------------------------------------------------------------------------------------------------------------------------
        // Census mesh modes 500-599 (GW2CensusR5Mesh.cginc)

        static readonly Dictionary<long, int> CensusR5FxMode = new Dictionary<long, int>
        {
            { 2485759, 500 }, { 1875309, 500 },   // 36c9 (batch 33) / 9c2d (batch 37): pulse band
            { 989102, 501 },                      // f016 (batch 34): scroll glow
            { 2693475, 502 },                     // dcce (batch 34): hue shift
            { 2508322, 503 },                     // d97f (batch 33): ramp colour + depth rim
            { 2660326, 504 },                     // 4d4d (batch 33): three tinted layers
        };

        /// The material texture slot @p slot (1+) of an AMAT whose extras carry no known role: the exporter writes the extras in texture-slot
        /// order (t1 = the first extra, ...; UNPROVEN when a slot went to maps.normal / maps.decal instead).
        static MaterialsFile.MapRef CensusR5Slot(MaterialsFile.MaterialEntry e, int slot)
        {
            int k = slot - 1;
            return k >= 0 && k < e.Extras.Count ? e.Extras[k].Map : null;
        }

        static void CensusR5Fx(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, int m)
        {
            MaterialsFile.MapRef X(string role) { MaterialsFile.Extra x = e.ExtraOf(role); return x != null ? x.Map : null; }
            void L(MaterialsFile.MapRef mr, string tex) { Layer(ctx, mat, tag, folder, mr, tex, null); }
            switch (m)
            {
                case 500:
                    // t0 noise (.g, the baseColor), t1 ramp by |N.V|, t2 the dye mask (deferred)
                    L(X("ramp") ?? CensusR5Slot(e, 1), "_FrRamp");
                    SetVec(mat, "_R5A", new Vector4(CX(e, "pscale", 1), CX(e, "fscollu", 0), CX(e, "fscollv", 0), CX(e, "perturb", 0)));
                    SetVec(mat, "_R5B", new Vector4(CX(e, "pulse", 0), CX(e, "esize", 1), 0, 0));
                    SetVec(mat, "_R5C", e.Amat == 1875309 ? new Vector4(1, 0, 0, 1) : CV(e, "difcol", Vector4.one));   // 9c2d: difcol folded to (1, 0, 0)
                    ctx.Warnings.Add(tag + ": the pulse band's sequential dye is not drawn (census r5; shared:dye-forms, owner r4)");
                    break;
                case 501:
                    // t0 the palette (white stand-in), t1 the glow colour, t2 perturb
                    L(X("glow") ?? CensusR5Slot(e, 1), "_VdTex");
                    L(X("perturb") ?? e.Map("distortion") ?? CensusR5Slot(e, 2), "_PerturbTex");
                    SetVec(mat, "_R5A", CV(e, "ptscrll", new Vector4(0, 0, 1, 0)));
                    SetVec(mat, "_R5B", CV(e, "mdscrll", Vector4.zero));
                    SetVec(mat, "_R5C", CV(e, "glowcm", Vector4.one));
                    SetVec(mat, "_FireDye", Vector4.one);
                    ctx.Warnings.Add(tag + ": 989102's palette (dyedot) is a runtime composite: white stand-in (UNPROVEN)");
                    break;
                case 502:
                    // t0 the palette (white stand-in: the hue turn acts on grey), t1 perturb, t2 mask, t3 noise
                    L(X("perturb") ?? e.Map("distortion") ?? CensusR5Slot(e, 1), "_PerturbTex");
                    L(X("mask") ?? CensusR5Slot(e, 2), "_MaskTex");
                    L(X("noise") ?? CensusR5Slot(e, 3), "_VdTex");
                    SetVec(mat, "_R5A", new Vector4(CX(e, "hueshif", 0), CX(e, "saturtn", 1), CX(e, "value", 1), CX(e, "mskdist", 0)));
                    SetVec(mat, "_R5B", new Vector4(CX(e, "scrollh", 0), CX(e, "scrollv", 0), CX(e, "nsedist", 1), 0));
                    SetVec(mat, "_FireDye", Vector4.one);
                    ctx.Warnings.Add(tag + ": 2693475's palette (dyedot) is a runtime composite: white stand-in, so the hue shift draws grey (UNPROVEN)");
                    break;
                case 503:
                {
                    // t0 the ramp (the baseColor slot), t1 the dye mask (deferred); colours raw GW2 gamma
                    Vector4 d = CV(e, "diffuse", Vector4.one);
                    float op = CX(e, "opacity", 1);
                    SetVec(mat, "_R5A", CV(e, "rimcol", Vector4.zero));
                    SetVec(mat, "_R5B", new Vector4(d.x * op, d.y * op, d.z * op, op));
                    SetVec(mat, "_R5C", new Vector4(CX(e, "depth", 0), 0, 0, 0));
                    ctx.Warnings.Add(tag + ": 2508322's weighted dye is not drawn (census r5; shared:dye-forms, owner r4)");
                    break;
                }
                case 504:
                    // t0 layer A (uv2), t1 layer B (uv1), t2 layer C (uv0), t3 the ramp, t4 the dye mask (deferred)
                    L(CensusR5Slot(e, 1), "_VdTex");
                    L(CensusR5Slot(e, 2), "_MaskTex");
                    L(X("ramp") ?? CensusR5Slot(e, 3), "_FrRamp");
                    SetVec(mat, "_R5A", CV(e, "difacol", Vector4.one));
                    SetVec(mat, "_R5B", CV(e, "difbcol", Vector4.one));
                    SetVec(mat, "_R5C", CV(e, "difccol", Vector4.one));
                    ctx.Warnings.Add(tag + ": 2660326's weighted dye is not drawn (census r5; shared:dye-forms, owner r4)");
                    break;
            }
        }

        // ---------------------------------------------------------------------------------------------------------------------------------
        // Lit props: the batch-32 cutout, fademod, modxcol, B35-HR

        /// One batch-32 "CUT": discard CUTMAP.ch x K x scale - 0.5 < 0, the map at its UV [+ perturb x cutptrb].
        struct R5Cut
        {
            public int Ch;          // 0-3 r g b a, 500 r x a, 501 g x a (GW2CensusR5.cginc)
            public string Scale;    // the constant (cutfade / opacity); null: 1
            public float K;         // 2 for the dp2(x, x, cutfade) groups (b56e, 467e, 23cf, a5f4)
            public int Pert;        // -1 none, 0 raw rg, 1 rg x 2 - 1 (the perturb map; x cutptrb)
            public string Role;     // the cutout map's role
            public R5Cut(int ch, string scale, float k = 1, int pert = -1, string role = "cutout") { Ch = ch; Scale = scale; K = k; Pert = pert; Role = role; }
        }

        static readonly Dictionary<long, R5Cut> CensusR5CutTable = new Dictionary<long, R5Cut>
        {
            // batch 32
            { 106915, new R5Cut(0, "cutfade", 1, 0) },      // 3c27: t2(uvC + cutptrb P).r, P unsigned (shared with the diffuse perturb)
            { 2270371, new R5Cut(500, "cutfade", 1, 0) },   // 2f39: t2.r t2.a, P unsigned
            { 1999113, new R5Cut(0, "cutfade", 1, 1) },     // 5305: t9.r, P2 = pert(t8)
            { 1769168, new R5Cut(0, "cutfade", 1, 1) },     // 7c27: t7.r, pert(t8)
            { 72113, new R5Cut(0, "cutfade") },             // f879
            { 78486, new R5Cut(0, "cutfade") },             // 7190
            { 57858, new R5Cut(3, "cutfade", 1, -1, "mod") },   // 3e42: the fademod map's alpha
            { 106926, new R5Cut(0, "cutfade", 2) },         // b56e (2 cutfade)
            { 905425, new R5Cut(1, "cutfade", 2) },         // 467e: .g (2 cutfade)
            { 60116, new R5Cut(0, "cutfade") },             // 4b78
            { 296769, new R5Cut(0, "cutfade", 2) },         // 23cf (2 cutfade)
            { 224639, new R5Cut(0, "cutfade", 2) },         // a5f4 (2 cutfade)
            { 242073, new R5Cut(501, "cutfade") },          // d509: t1.g t1.a
            { 232535, new R5Cut(0, "cutfade") },            // dba9
            { 3630158, new R5Cut(1, "opacity", 1, 1) },     // 998a: t5.g, pert(t4)
            { 2256362, new R5Cut(1, "opacity", 1, 1) }, { 3821267, new R5Cut(1, "opacity", 1, 1) },   // 286e
            { 3821143, new R5Cut(1, "opacity", 1, 1) },     // 78b9 (its ripple band A is deferred)
            { 2039432, new R5Cut(0, "opacity", 1, 1) },     // d17a: t4.r, pert(t5)
            { 603637, new R5Cut(0, null) },                 // d309: t5.r
            // batch 36 (_CutMask: opacity x mask channel)
            { 1201339, new R5Cut(1, "opacity") }, { 1792621, new R5Cut(0, "opacity") }, { 930313, new R5Cut(1, "opacity") }, { 1792622, new R5Cut(0, "opacity") },
            // batch 37
            { 1843209, new R5Cut(0, null) },                // d46e: t3.r
        };

        /// The 69623 holes clip x cutfade (sat(2 D.a) cutfade < 0.5): the holes cutoff 0.25 / cutfade (7b83, d68b, 37f1, 595d).
        static readonly HashSet<long> CensusR5HolesCutfade = new HashSet<long> { 70414, 76225, 76732, 57096 };

        /// Albedo x 2 modxcol (no fademod; the fademod groups take it in Surface).
        static readonly HashSet<long> CensusR5Modxcol = new HashSet<long> { 57096, 60116, 87282, 231929, 291457, 189893, 2577378, 680955 };

        /// FADEMOD lerp(c, 2 c mod, k) without modxcol (Surface keys it on modxcol): the one "mod" map at strength k.
        static readonly HashSet<long> CensusR5FadeMod = new HashSet<long>
        {
            57858, 70414, 76225, 76732, 296769, 224639, 1634312, 1634311,            // batch 32
            60631, 76857,                                                             // batch 34
            107076,                                                                   // batch 34 (299b)
            241779, 76731, 56891, 1677050, 296818,                                    // batch 37
        };

        /// B35-HR (owner r5): the hi-res GGX prop body (187794's lighting). Other rounds' HR groups (batches 52 / 54 / 55) join by adding their
        /// AMAT here (or calling CensusR5HiRes); a ripple add-on on top (cf19) is the ripple owner's.
        public static readonly HashSet<long> CensusR5HiResAmats = new HashSet<long>
        {
            2577377, 2602180,
            // census merge 2026-11-08 (r8's shared:hi-res GGX deferrals; exporter row 19910): batch 55's B35-HR stand-ins, batch 54's HR +
            // L-RISE baked (the rise: CensusR4 for 2602183 and, since census phase 3, 3376102's no-hole cut), batch 52's B52-PBR (UNPROVEN as HR)
            3006040, 3006089, 3376887, 3378912, 60285, 2599733, 3374291, 2603183, 2602183, 3376102, 2577380, 2602184,
            // census phase 3: batch 53 / 46's 2581993 (B46-CRYSTAL over B35-HR): the HR body only, the crystal layer is not ported
            2581993,
        };

        /// Warnings for the deferred add-ons on routed bodies (the shared bodies other rounds own; integrate_r5.md).
        static readonly Dictionary<long, string> CensusR5Deferred = new Dictionary<long, string>
        {
            { 3821143, "the B32 ripple overlay (shared:ripple-on-lit, owner r4)" },
            { 2256362, "the hsmnt dye of the decal / diffuse (shared:dye-forms, owner r4)" }, { 3821267, "the hsmnt dye (shared:dye-forms, owner r4)" },
            { 2270371, "the flickering glow and its dye (census merge: the hsmnt dye is wired, CensusR4)" },
            { 1947428, "the ripple overlay and the sequential dye (shared:ripple-on-lit / dye-forms, owner r4)" },
            { 1876410, "the ripple overlay and the dyes (shared:ripple-on-lit / dye-forms, owner r4)" },
            { 1964184, "the dyed glow (census merge: the B14 ripple is wired, CensusR4)" },
            { 1876407, "the dyed glow (census merge: the B14 ripple is wired, CensusR4)" },
            { 1876405, "the dyed glow (census merge: the B14 ripple is wired, CensusR4)" },
            { 2069371, "the dyed glow (census merge: the B14 ripple is wired, CensusR4)" },
            { 1915263, "the dyed glow (census merge: the B14 ripple is wired, CensusR4)" },
            { 1999169, "the B35-RAMPDYE glow (census merge: the B14 ripple and SEQ dye are wired, CensusR4)" },
            { 2351554, "the weighted dye of the decal (census merge: the diffuse dye is wired, CensusR4)" },
            { 2332296, "the weighted dye of the glow (census merge: the albedo dye is wired, CensusR4)" },
        };

        /// Round r5's options on the lit / mesh paths (after the block routing and CensusMeshTweaks).
        static void CensusR5MeshTweaks(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            MaterialsFile.MapRef X(string role) { MaterialsFile.Extra x = e.ExtraOf(role); return x != null ? x.Map : null; }
            SetF(mat, "_R5HiRes", 0f);   // re-imports in place: the round's own switches start off
            SetVec(mat, "_R5Cut", Vector4.zero);
            if (CensusR5Deferred.TryGetValue(e.Amat, out string dw)) ctx.Warnings.Add(tag + ": AMAT " + e.Amat + ": " + dw + " is not drawn (census r5)");

            if (CensusR5CutTable.TryGetValue(e.Amat, out R5Cut cut))
            {
                MaterialsFile.MapRef cm = X(cut.Role) ?? X("cutout");
                if (cm == null) ctx.Warnings.Add(tag + ": AMAT " + e.Amat + "'s cutout map (" + cut.Role + ") is not exported: its dissolve is not drawn (census r5)");
                else
                {
                    // batch 32 CUT (ps read 2026-11-07); the sat(2 D.a) factor some carry is left to the holes clip (UNPROVEN equivalence)
                    SetF(mat, "_UseCutout", 1f);
                    Layer(ctx, mat, tag, folder, cm, "_CutoutTex", "_CutoutUV");
                    SetF(mat, "_CutoutChannel", cut.Ch);
                    SetF(mat, "_CutoutScale", cut.K * (cut.Scale != null ? CX(e, cut.Scale, 1) : 1f));
                    MaterialsFile.MapRef pm = cut.Pert >= 0 ? X("perturb") ?? e.Map("distortion") : null;
                    if (pm != null)
                    {
                        Layer(ctx, mat, tag, folder, pm, "_PerturbTex", null);
                        SetVec(mat, "_R5Cut", new Vector4(CX(e, "cutptrb", 0), cut.Pert, Mathf.Clamp(pm.Uv, 0, 3), 0));
                    }
                }
            }
            if (CensusR5HolesCutfade.Contains(e.Amat) && On(mat, "_AlphaTest"))
                SetF(mat, "_Cutoff", Mathf.Min(0.25f / Mathf.Max(CX(e, "cutfade", 1), 1e-3f), 1.01f));

            if (CensusR5Modxcol.Contains(e.Amat) && FadeModName(e) == null) CensusR5Tint(mat, CV(e, "modxcol", new Vector4(0.5f, 0.5f, 0.5f, 1)));

            if (CensusR5FadeMod.Contains(e.Amat) && !e.Gw2Vectors.ContainsKey("modxcol"))
            {
                // FADEMOD without modxcol (batches 32 / 34 / 37; the fadmodb / fadmodc / fdemodb spellings too): lerp(c, 2 c mod, k) = the
                // detail mod at strength k, when the material has one mod map; a second / third chained fademod or an always-on x 2 mod
                // beside it is not ported (one mod slot)
                string fn = FadeModName(e);
                foreach (string n in new[] { "fadmodb", "fadmodc", "fdemodb" }) if (fn == null && e.Gw2Vectors.ContainsKey(n)) fn = n;
                int mods = e.Extras.FindAll(x => x.Role != null && x.Role.StartsWith("mod")).Count;
                MaterialsFile.MapRef fm = X("mod");
                if (fn != null && fm != null && mods == 1)
                {
                    Layer(ctx, mat, tag, folder, fm, "_DetailMod", "_DetailModUV");
                    SetF(mat, "_UseDetailMod", 1f);
                    SetF(mat, "_DetailModStrength", CX(e, fn, 1));
                }
                else if (fn != null && mods > 1)
                    ctx.Warnings.Add(tag + ": AMAT " + e.Amat + ": " + mods + " mod maps (an always-on x 2 mod and / or chained fademods): only the first is drawn (census r5)");
            }

            if (CensusR5HiResAmats.Contains(e.Amat)) CensusR5HiRes(ctx, mat, tag, e);

            switch (e.Amat)
            {
                case 106915:
                    // 3c27 (batch 32): the diffuse at uvA + difptrb P, P the raw (unsigned) perturb rg
                    if (X("perturb") != null)
                    {
                        Layer(ctx, mat, tag, folder, X("perturb"), "_PerturbTex", "_PerturbUV");
                        SetF(mat, "_PerturbSigned", 0f);
                        SetF(mat, "_BasePtrb", CX(e, "difptrb", 0));
                    }
                    break;
                case 23936: case 3120757:
                {
                    // 2e5d (batch 33): no albedo map (t0 is the normal map): constant dif, constant spec, rim `rim` (rimcp's form); no fog in
                    // GW2 (not ported). UNPROVEN that the export put the normal map in maps.normal and no baseColor
                    if (mat.HasProperty("_MainTex")) mat.SetTexture("_MainTex", null);
                    Vector4 d = CV(e, "dif", Vector4.one), sp = CV(e, "spec", Vector4.one), rim = CV(e, "rim", Vector4.zero);
                    SetColor(mat, "_Color", new Color(d.x, d.y, d.z, 1));
                    SetColor(mat, "_SpecularTint", new Color(sp.x, sp.y, sp.z, 1));
                    SetF(mat, "_UseRim", 1f);
                    SetColor(mat, "_RimColor", new Color(rim.x, rim.y, rim.z, 1));
                    SetF(mat, "_RimPower", rim.w > 0 ? rim.w : 3f);
                    break;
                }
                case 3100416:   // c894 (batch 37): 185120 with the albedo x 2 tinter
                    CensusR5Tint(mat, CV(e, "tinter", new Vector4(0.5f, 0.5f, 0.5f, 1)));
                    break;
                case 1676277:   // ed9f (batch 37): clip x vc.a, albedo x 2 vc.rgb (+ the self glow D glocol gloint: not ported)
                    SetF(mat, "_UseVertexColor", 1f);
                    CensusR5Tint(mat, new Vector4(1, 1, 1, 1));
                    break;
                case 291457: case 189893:   // 10de / 31a7 (batch 33): forward prop-lit, alpha x difade (31a7's step dissolve not ported)
                    SetF(mat, "_AlphaScale", CX(e, "difade", 1));
                    break;
            }
        }

        /// _Color x 2 c (GW2's albedo x 2 modxcol / tinter / vc).
        static void CensusR5Tint(Material mat, Vector4 c)
        {
            Color b = mat.HasProperty("_Color") ? mat.GetColor("_Color") : Color.white;
            SetColor(mat, "_Color", new Color(b.r * 2 * c.x, b.g * 2 * c.y, b.b * 2 * c.z, b.a));
        }

        /// B35-HR (owner r5; e17a 2577377, ps read 2026-11-07): GW2's hi-res prop body. Unity's standard GGX stands in for GW2's (the spec:
        /// "do not hand-port the GGX"); the shine (the packed map's G) goes through GW2's roughness curve per pixel (_R5HiRes 1,
        /// CensusR5HiResSmoothness), metallic 0 (F0 0.04), and the env x envcp.rgb (weight envcp.w) is the reflection tint. The decal / mask /
        /// mod / decal normal are the exporter's prop-decal (decal mask R) row. GW2's SH ambient and vertex SH are Unity's.
        /// Interface for the other rounds' HR groups: add the AMAT to CensusR5HiResAmats, or call this on a lit material with a packed map.
        public static void CensusR5HiRes(MaterialContext ctx, Material mat, string tag, MaterialsFile.MaterialEntry e)
        {
            if (!On(mat, "_UsePacked"))
            {
                ctx.Warnings.Add(tag + ": AMAT " + e.Amat + ": the hi-res body needs the packed shine map (none exported): standard lit (census r5)");
                return;
            }
            // census phase 3: B52-PBR (2577380 / 2602184) = _R5HiRes 2, its own roughness curve + gloss gate (GW2CensusR5.cginc)
            SetF(mat, "_R5HiRes", e.Amat == 2577380 || e.Amat == 2602184 ? 2f : 1f);
            SetF(mat, "_Metallic", 0f);
            Vector4 ec = CV(e, "envcp", new Vector4(1, 1, 1, 1));
            SetColor(mat, "_ReflectionTint", new Color(ec.x, ec.y, ec.z, 1));
            SetF(mat, "_ReflectionStrength", Mathf.Clamp01(ec.w));
        }
    }
}
