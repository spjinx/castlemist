// castlemist: AMAT census round r6 (batches 38-43, amat_census/read/batch_NN.md, ps read 2026-11-07; ledger integrate_r6.md).
// Routes those AMATs onto GW2CensusR6.cginc (Castlemist/GW2: _R6Proj, _R6Lit, _R6HoloMode, _CxMode 600-699) and
// GW2CensusR6Particle.cginc (Castlemist/GW2 Particle families 600-699), and onto existing families / blocks. None of these
// AMATs is in an export the lab holds (p1/matidx.json), so every role name below is a guess with fallbacks: UNPROVEN until an
// export carries them. No Unity light is added.
//
// Shared bodies owned by r6 (other rounds call these): R6Projector (any material whose materials.json has a projector),
// R6Wrap (the 72125 sun wrap), R6Hair (B38-HAIR / 16128), R6IceUnlit / R6IceLit (B43-ICE), R6HoloScan (1709900 mode 600).

using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist
{
    public static partial class CastlemistMaterials
    {
        /// Particle AMATs whose family r6 sets (FamilyOf asks first).
        static readonly Dictionary<long, ParticleFamily> R6Family = new Dictionary<long, ParticleFamily>
        {
            // batch 38: family 62 / 4 / 1 bodies (their dyes need _PtcDye, batch 15: not applied)
            { 2179522, ParticleFamily.PrismCrystal }, { 1875571, ParticleFamily.PrismCrystal },
            { 1862456, ParticleFamily.Fade }, { 3107322, ParticleFamily.Fade },
            { 1861861, (ParticleFamily)600 }, { 2659982, (ParticleFamily)601 }, { 3441915, (ParticleFamily)601 },
            // batch 39
            { 1875415, ParticleFamily.Soft }, { 633417, ParticleFamily.LitStep }, { 712117, ParticleFamily.LitStep },
        };

        public static bool CensusR6FamilyOf(MaterialsFile.MaterialEntry e, out ParticleFamily f) { return R6Family.TryGetValue(e.Amat, out f); }

        static MaterialsFile.MapRef R6X(MaterialsFile.MaterialEntry e, params string[] roles)
        {
            foreach (string r in roles)
            {
                MaterialsFile.Extra x = e.ExtraOf(r);
                if (x != null && x.Map != null) return x.Map;
            }
            return null;
        }

        /// Options on the particle families for r6's AMATs (after CensusParticleTweaks).
        static void CensusR6ParticleTweaks(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, ParticleFamily fam)
        {
            if (!R6Family.ContainsKey(e.Amat)) return;
            switch (e.Amat)
            {
                case 1861861:   // 600: the colour lookup map (t1) -> _VdTex; soft 17 (literal)
                    Layer(ctx, mat, tag, folder, R6X(e, "lut", "ramp", "color", "colour", "remap") ?? (e.Extras.Count > 0 ? e.Extras[0].Map : null), "_VdTex", null);
                    SetF(mat, "_FrameBlend", 0f);
                    ctx.Warnings.Add(tag + ": 1861861 (census r6): the lookup role is UNPROVEN (its sequential dye: _PtcDye 1, census phase 3)");
                    break;
                case 2659982: case 3441915:   // 601: no soft fade; 3441915's sprite is t1 and its dye mask t0 (slot swap)
                    SetF(mat, "_SoftFade", 0f);
                    SetF(mat, "_FrameBlend", 0f);
                    if (e.Amat == 3441915)
                    {
                        MaterialsFile.MapRef spr = R6X(e, "diffuse", "texture", "sprite");
                        if (spr != null) Layer(ctx, mat, tag, folder, spr, "_MainTex", null);
                        else ctx.Warnings.Add(tag + ": 3441915 (census r6): its sprite is t1 (the baseColor is its dye mask): UNPROVEN role, drawn from the baseColor");
                        // census phase 3: its dye mask is t0 (the baseColor)
                        if (spr != null && DyeMaskMap(e) == null) Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_SwB", null);
                    }
                    break;
                case 1862456:   // = 602a (batch 33) with the soft fade a literal 17: family 4, x 2 vc (its sequential dye: not applied)
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", 17f * ctx.UnityScale);
                    break;
                case 3107322:   // 1862456 + the frame blend (family 4 reads CM_PtcTex, frame-blended)
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", 17f * ctx.UnityScale);
                    SetF(mat, "_FrameBlend", 1f);
                    break;
                case 1875415:   // = 1875132 (batch 15) without the depth tap
                    SetF(mat, "_SoftFade", 0f);
                    break;
                case 633417:    // = 50686 (LitStep mode 2); _PtcTodTint (2 T modxcol by TimeOfDay) not ported
                    SetF(mat, "_PtcLitMode", 2f);
                    break;
                case 712117:    // = 2600136 (batch 23) without the MC multiply: mode 17 with the subsurface off (sssmult 0)
                    SetF(mat, "_PtcLitMode", 17f);
                    Layer(ctx, mat, tag, folder, e.Map("normal"), "_LayerTex", null);
                    SetVec(mat, "_PtcColor", Vector4.one);
                    // GW2 scales the WORLD-space normal's xy by normals.x (batch 39's correction to batch 23); family 16 mode 17 scales the
                    // tangent xy: UNPROVEN difference
                    SetVec(mat, "_PtcPert", new Vector4(0f, (float)e.Const("normals", 0, 1), 0, 0));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
            }
            // census merge 2026-11-08: 1862456 / 3107322 / 1875415's sequential dye is r1's _PtcDye (CensusPtcDyeTab); census phase 3: the
            // families 62 / 600 / 601 call it too (2179522 / 1875571 / 1861861 / 2659982 / 3441915 in CensusPtcDyeTab)
        }

        // ---------------------------------------------------------------------------------------------------------------------------
        // Mesh materials

        /// Lit AMATs that tint the albedo by 2 modxcol with no fademod (batch 39 e72c / 957c / 5222 / 5eef / 9e88 / 53c8 / dc50, batch 38 5061).
        static readonly HashSet<long> R6ModxcolTint = new HashSet<long> { 56725, 62511, 76889, 865441, 88794, 88719, 88051, 2453942 };
        /// Lit AMATs routed off the default profile that keep the rimcp rim (batch 39 RIM, batch 40 PR with a decal).
        static readonly HashSet<long> R6Rim = new HashSet<long> { 88794, 88719, 88051, 60349, 75080, 62275, 88147 };

        /// The 72125 sun wrap: AMAT -> _R6Lit (600 plain, 601 _WrapFalloff8).
        static readonly Dictionary<long, int> R6WrapMode = new Dictionary<long, int>
        {
            // the read bodies (72125 / 78363 tree branches; 58654 / 57685 / 60319 foliage)
            { 72125, 600 }, { 78363, 600 }, { 58654, 600 }, { 57685, 600 }, { 60319, 600 },
            // batch 39: the 58654 SSS body (60350 + a decal, 3711640 + a cutout)
            { 60350, 600 }, { 3711640, 600 },
            // batch 40: the B08-translucent term (1019546 under a projector, 339282 with a decal)
            { 1019546, 600 }, { 339282, 600 },
            // batch 41: 506618 (forward, batch 32's _SunWrap), 70982 / 88841 (72125 without the vertex colour)
            { 506618, 600 }, { 70982, 600 }, { 88841, 600 },
            // batch 42: tree-wrap
            { 19986, 601 }, { 85647, 601 }, { 75220, 601 }, { 75775, 601 }, { 84777, 601 },
            { 70946, 600 }, { 58653, 600 }, { 79783, 600 }, { 230233, 600 },
            // batch 43: FOL
            { 83225, 600 }, { 529834, 600 }, { 835820, 600 }, { 1792821, 600 }, { 1766917, 600 }, { 3378615, 600 },
            // census merge 2026-11-08 (integrate_merge.md): the other rounds' shared:sunwrap deferrals. r4 batch 31: SW-A 2051614 (the
            // normal-mapped N) and SW-B 2593732 / 1894881 / 3796557 (geometric N, x sat(alb M + S)) both read as the 72125 wrap
            // (UNPROVEN: the SW-B shadow factor and SW-A's mapped normal are not separate options); r5: 603637 (M = t4 x t5.g: only
            // the subsurface map), 1843209 (M = t2)
            { 2051614, 600 }, { 2593732, 600 }, { 1894881, 600 }, { 3796557, 600 }, { 603637, 600 }, { 1843209, 600 },
            // r2 batch 19: the 19093 subsurface-decal aliases with SLD's wrap sun (the SW-B form; the same caveat)
            { 1915265, 600 }, { 18917, 600 }, { 1726793, 600 }, { 2289696, 600 },
            // census phase 3: batch 37 4f0a, SL-S + WRAP + `_WrapRemap` (R9WrapForm). The SL-S body itself rides the default profile
            { 3185819, 600 },
        };

        /// Census phase 3 (integrate_merge.md "Shared bodies, phase 3"): the wrap forms on _R6C / _R6D. 'A' = SW-A (batch 31 11fe: the
        /// mapped normal, no shadow factor); 'B' = SW-B / SLD (batch 31 32fd / 9506 / 0c5b, batch 19, batch 37 d46e: the geometric
        /// normal, x sat(A M + S)); 'R' = 4f0a's geometric normal + the sssmin / sssmax remap. The 72125 bodies keep the mapped normal +
        /// shadow factor (their own read).
        static readonly Dictionary<long, char> R9WrapForm = new Dictionary<long, char>
        {
            { 2051614, 'A' },
            { 2593732, 'B' }, { 1894881, 'B' }, { 3796557, 'B' }, { 1915265, 'B' }, { 18917, 'B' }, { 1726793, 'B' }, { 2289696, 'B' },
            { 3185819, 'R' },
        };

        /// B38-HAIR / 16128 hair: AMAT -> (dither, hard cut, haircol tint) and the lobes.
        static readonly HashSet<long> R6HairIds = new HashSet<long> { 2564225, 499161, 104626, 3372504, 3600789, 3627408,
            16000 };   // census phase 3: batch 55 4774 (16128 without the VSM / sheen, 104626's KK constants)

        /// The census r6 hook (BuildGW2, after the block routing): resets r6's switches, then routes r6's AMATs.
        static void CensusR6Material(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_R6Proj", 0f);
            SetF(mat, "_R6Lit", 0f);
            SetF(mat, "_R6HoloMode", 0f);
            foreach (string v in new[] { "_R6A", "_R6B", "_R6C", "_R6D" }) SetVec(mat, v, Vector4.zero);
            if (IsParallax(e)) return;

            if (e.Map("projector") != null) R6Projector(ctx, mat, tag, folder, e);
            if (R6WrapMode.TryGetValue(e.Amat, out int wm)) R6Wrap(ctx, mat, tag, folder, e, wm);
            if (R6HairIds.Contains(e.Amat)) R6Hair(ctx, mat, tag, folder, e);

            if (R6ModxcolTint.Contains(e.Amat) && FadeModName(e) == null && e.Gw2Vectors.ContainsKey("modxcol"))
            {
                Color c = mat.HasProperty("_Color") ? mat.GetColor("_Color") : Color.white;
                SetColor(mat, "_Color", new Color(c.r * 2 * CV(e, "modxcol", Vector4.one * 0.5f).x, c.g * 2 * CV(e, "modxcol", Vector4.one * 0.5f).y,
                                                  c.b * 2 * CV(e, "modxcol", Vector4.one * 0.5f).z, c.a));
            }
            if (R6Rim.Contains(e.Amat) && e.Gw2Vectors.ContainsKey("rimcp") && !On(mat, "_UseRim"))
            {
                SetF(mat, "_UseRim", 1f);
                SetColor(mat, "_RimColor", new Color((float)e.Const("rimcp", 0, 0), (float)e.Const("rimcp", 1, 0), (float)e.Const("rimcp", 2, 0), 1f));
                SetF(mat, "_RimPower", (float)e.Const("rimcp", 3, 3.0));
            }

            switch (e.Amat)
            {
                case 2316802:
                    // batch 41 539b: 189632's ground cover + albedo x 2 tinter (gamma)
                    R6As(e, 189632, () => MeshFx(ctx, mat, tag, folder, e));
                    {
                        Vector4 ti = CV(e, "tinter", Vector4.one * 0.5f);
                        Color c = mat.GetColor("_Color");
                        SetColor(mat, "_Color", new Color(c.r * 2 * ti.x, c.g * 2 * ti.y, c.b * 2 * ti.z, c.a));
                    }
                    break;
                case 75079:
                    // batch 42 ce3b: code-identical to 54038 (the decal with its unlit upper half)
                    R6As(e, 54038, () => LabyrinthFx(ctx, mat, tag, folder, e));
                    break;
                case 1891695:
                    // batch 38 75b0: opaque, unlit, c = 2 D vc, clip D.a vc.a < 0.5 (its sequential dye: shared:dye-forms (owner r4))
                    SetF(mat, "_Unlit", 1f);
                    SetF(mat, "_UsePacked", 0f);
                    SetF(mat, "_UseEmission", 0f);
                    SetF(mat, "_UseVertexColor", 1f);
                    SetF(mat, "_AlphaTest", 1f);
                    SetF(mat, "_Cutoff", 0.5f);
                    SetColor(mat, "_Color", new Color(2f, 2f, 2f, 1f));
                    break;
                case 16058: case 216950:
                    R6IceUnlit(ctx, mat, tag, folder, e, new Vector4(0.203922f, 0.290196f, 0.337254f, 0), new Vector4(0.054902f, 0.149020f, 0.211766f, 0),
                               new Vector4(0.830981f, 1.009412f, 1.3f, 0), new Vector4(1, 0, 1, 0));
                    break;
                case 16061: case 216952:
                    R6IceUnlit(ctx, mat, tag, folder, e, new Vector4(0.772549f, 0.901961f, 1f, 0), Vector4.zero,
                               new Vector4(0.670588f, 0.764706f, 0.956863f, 0), new Vector4(0, 1.5f, 1, 0));
                    break;
                case 16059: case 216949:
                    R6IceLit(ctx, mat, e, 610, new Vector4(0.611764f, 0.901960f, 1.152942f, 0), 0.6f);
                    break;
                // census merge 2026-11-08 (r8's shared:ice deferrals, batches 53 / 55; constants as integrate_r6.md lists them)
                case 15205: case 3074830:
                    // ccb8 / 1b04: 16059 with the rim 2 rimcol (1b04: rimcolr)
                    R6IceLit(ctx, mat, e, 610, 2 * CV(e, e.Amat == 3074830 ? "rimcolr" : "rimcol", new Vector4(0.305882f, 0.450980f, 0.576471f, 0)), 0.6f);
                    break;
                case 15973:
                    // census phase 3: batch 55 43b0, B43-ICE mode 4 (_R6Lit 611: the m-lerped probe, the shadowed sun rim x 0.098 (1 - g)) + the
                    // 2 rimcol rim at ^0.6. GW2's spec g (1 + S) sunC^2 is left to Unity's BRDF (UNPROVEN match)
                    R6IceLit(ctx, mat, e, 611, 2 * CV(e, "rimcol", new Vector4(0.305882f, 0.450980f, 0.576471f, 0)), 0.6f);
                    break;
                case 1767750: case 3074831:
                    // 7c5c / 4b83: mode 1 (06c8) with uniforms: rgb = ghotint + max(1 - |V.N|^1.5, 0) rimcol (4b83: ghsttnt / rimcolr)
                    R6IceUnlit(ctx, mat, tag, folder, e, CV(e, e.Amat == 3074831 ? "ghsttnt" : "ghotint", new Vector4(0.772549f, 0.901961f, 1f, 0)), Vector4.zero,
                               CV(e, e.Amat == 3074831 ? "rimcolr" : "rimcol", new Vector4(0.670588f, 0.764706f, 0.956863f, 0)), new Vector4(0, 1.5f, 1, 0));
                    break;
                case 15207:
                    // 5922: rgb = 2 t0 ghotint + max(1 - |V.N|^1.5, 0) rimcol (normal t1)
                    R6IceUnlit(ctx, mat, tag, folder, e, CV(e, "ghotint", new Vector4(0.772549f, 0.901961f, 1f, 0)), Vector4.zero,
                               CV(e, "rimcol", new Vector4(0.670588f, 0.764706f, 0.956863f, 0)), new Vector4(1, 1.5f, 2, 0));
                    break;
                case 3074833:
                    // 46cd (_IceMode 3): rgb = 0.337254 C + 1.3 (1 - sat(V.N)) rimcolr
                    R6IceUnlit(ctx, mat, tag, folder, e, new Vector4(0.337254f, 0.337254f, 0.337254f, 0), Vector4.zero,
                               1.3f * CV(e, "rimcolr", Vector4.one), new Vector4(1, 0, 1, 0));
                    break;
                case 2659967: case 2660226:
                    R6RampLum(ctx, mat, tag, folder, e);
                    break;
                case 757308: case 947510:
                    R6HoloScan(ctx, mat, tag, folder, e);
                    break;
                // census phase 3 (batch 52, ps read 2026-11-07; One / InvSrcColor): the B39-SCANHOLO deltas and B52-REPHOLO
                case 643373: case 620274:
                    {
                        // fbbd / d9f8: rim ^0.6 x holtint, C = (2 D holtint.w + rimb rim)(N.V) (d9f8: rim x 1), no opacity; height fade
                        // fbbd (P.z - ffades) / ffadeht, d9f8 (P.z - e) / (ffades - e), e = ffades + ffadeht
                        R6HoloScan(ctx, mat, tag, folder, e);
                        Vector4 ht = CV(e, "holtint", Vector4.one);
                        SetVec(mat, "_R6A", new Vector4(ht.x, ht.y, ht.z, 0.6f));
                        SetVec(mat, "_R6B", new Vector4(e.Amat == 643373 ? CX(e, "rimb", 1) : 1f, CX(e, "slscale", 1), CX(e, "slscrol", 0), 1f));
                        SetVec(mat, "_R6C", new Vector4(1f, 2f * ht.w, 0, 0));
                        float fs = CX(e, "ffades", 0), fh = CX(e, "ffadeht", 1);
                        SetVec(mat, "_R6D", e.Amat == 643373 ? new Vector4(fs, fh, 1, 0) : new Vector4(fs + fh, -fh, 1, 0));
                    }
                    break;
                case 1730008:
                    {
                        // 4a74: rim ^153 x repcolr, rim x 6, scan 0.255 scanscl / scanspd, x opacity; height fade (P.z + 255 fadezst) / (-255 fadezht)
                        R6HoloScan(ctx, mat, tag, folder, e);
                        Vector4 rc = CV(e, "repcolr", Vector4.one);
                        SetVec(mat, "_R6A", new Vector4(rc.x, rc.y, rc.z, 153f));
                        SetVec(mat, "_R6B", new Vector4(6f, 255f * CX(e, "scanscl", 1), CX(e, "scanspd", 0), CX(e, "opacity", 1)));
                        SetVec(mat, "_R6D", new Vector4(-255f * CX(e, "fadezst", 0), -255f * CX(e, "fadezht", 1), 1, 0));
                    }
                    break;
                case 2602178:
                    {
                        // 2262 B52-REPHOLO (_R6HoloMode 900): t0, normal t1; e = min(36 - 72 fadist, 1), hz = (P.z - e) / (-72 fadist - e)
                        R6HoloScan(ctx, mat, tag, folder, e);
                        SetF(mat, "_R6HoloMode", 900f);
                        SetVec(mat, "_R6A", CV(e, "repcolr", Vector4.one));
                        float fd = CX(e, "fadist", 0), e0 = Mathf.Min(36f - 72f * fd, 1f);
                        SetVec(mat, "_R6B", new Vector4(CX(e, "repfade", 1), fd, 0, 1));
                        SetVec(mat, "_R6D", new Vector4(e0, -72f * fd - e0, 1, 0));
                    }
                    break;
            }
        }

        /// Runs @p f with e.Amat taken as @p asAmat (a code-identical AMAT's id-keyed route).
        static void R6As(MaterialsFile.MaterialEntry e, long asAmat, System.Action f)
        {
            long a = e.Amat;
            e.Amat = asAmat;
            try { f(); }
            finally { e.Amat = a; }
        }

        /// The projector layer (owner r6): the materials.json projector map on _ParallaxTex, prjfall (or prkfall) the falloff.
        static void R6Projector(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            MaterialsFile.MapRef p = e.Map("projector");
            Layer(ctx, mat, tag, folder, p, "_ParallaxTex", "_ParallaxUV");
            if (mat.HasProperty("_ParallaxTex")) { mat.SetTextureScale("_ParallaxTex", Vector2.one); mat.SetTextureOffset("_ParallaxTex", Vector2.zero); }
            string fn = e.Gw2Vectors.ContainsKey("prjfall") || e.Gw2.ContainsKey("prjfall") ? "prjfall" : "prkfall";
            // batch 40 7e6c (512092): the final shine is the decal-lerped one, not lerped toward the projector
            SetVec(mat, "_R6ProjFall", new Vector4((float)e.Const(fn, 0, 0), (float)e.Const(fn, 1, 1), e.Amat == 512092 ? 0f : 1f, 0f));
            SetF(mat, "_R6Proj", 1f);
        }

        /// The 72125 sun wrap (owner r6): @p mode 600 / 601; the subsurface map (role "subsurface"; UNPROVEN fallbacks) on _OffsetTex.
        static void R6Wrap(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, int mode)
        {
            MaterialsFile.MapRef m = R6X(e, "subsurface", "translucency", "transmission", "sss", "subsurf");
            Layer(ctx, mat, tag, folder, m, "_OffsetTex", null);
            SetF(mat, "_R6Lit", mode);
            SetVec(mat, "_R6A", new Vector4(m != null ? 1f : 0f, m != null ? Mathf.Clamp(m.Uv, 0, 3) : 0f, 1f, e.Map("projector") != null ? 1f : 0f));
            SetVec(mat, "_R6B", new Vector4(1, 1, 1, 0));
            if (R9WrapForm.TryGetValue(e.Amat, out char wf))
            {
                SetVec(mat, "_R6C", new Vector4(wf == 'A' ? 1 : 0, wf != 'A' ? 1 : 0, 0, 0));
                if (wf == 'R') SetVec(mat, "_R6D", new Vector4(CX(e, "sssmin", 0), CX(e, "sssmax", 1), 1, 0));
            }
            if (m == null) ctx.Warnings.Add(tag + ": sun wrap (census r6, AMAT " + e.Amat + ") without a subsurface layer: M = 1 (UNPROVEN)");
        }

        /// B38-HAIR / 16128 (owner r6). Character textures are runtime composites (gw2-material-channels.md 8.3): UNPROVEN routing.
        static void R6Hair(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            bool dither = e.Amat != 3627408;
            bool hard = e.Amat == 2564225 || e.Amat == 3600789 || e.Amat == 3627408;
            MaterialsFile.MapRef hm = e.Amat == 2564225 ? R6X(e, "mask", "hairmask", "haircolmask", "colormask") : null;
            if (hm != null)
            {
                Layer(ctx, mat, tag, folder, hm, "_MaskTex", "_MaskUV");
                SetVec(mat, "_R6A", CV(e, "haircol", new Vector4(0.5f, 0.5f, 0.5f, 1)));
            }
            SetVec(mat, "_R6B", new Vector4(dither ? 1 : 0, hard ? 1 : 0, hm != null ? 1 : 0, 0));
            if (e.Amat == 104626 || e.Amat == 16000)
            {
                // forward hair: lobe 1 exponent 256 tinted (0.776, 0.537, 0.525); no rim / sheen
                SetVec(mat, "_R6C", new Vector4(1f, 0.192157f, 256f, 32f));
                SetVec(mat, "_R6D", new Vector4(0.776471f, 0.537255f, 0.525490f, 0f));
            }
            else
            {
                SetVec(mat, "_R6C", new Vector4(0.749f, 0.192f, 128f, 32f));
                SetVec(mat, "_R6D", new Vector4(1, 1, 1, 1));
            }
            SetF(mat, "_UnityScale", ctx.UnityScale);
            SetF(mat, "_R6Lit", 602f);
            if (e.Amat == 499161) ctx.Warnings.Add(tag + ": 499161 (census r6): its modlpos height clip is not ported");
        }

        /// The census fx preamble (CensusFx's) for an r6 _CxMode.
        static void R6CxSetup(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, int mode)
        {
            SetF(mat, "_UseCensusFx", 1f);
            SetF(mat, "_CxMode", mode);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase", "_UseDetailMod" })
                SetF(mat, f, 0f);
            if (e.Blend != null && e.Blend.SrcRgb != 0)
            {
                mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
                mat.SetShaderPassEnabled("ShadowCaster", false);
                mat.SetOverrideTag("RenderType", "Transparent");
                SetF(mat, "_ZWrite", 0f);
            }
            SetF(mat, "_UnityScale", ctx.UnityScale);
            SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", "_MainTexUV");
        }

        /// B43-ICE unlit (_CxMode 600, owner r6): rgb = T a + 3 sat(Nts.V')^4 T b + R c; d = (texture on, rim power (0: 1 - sat(V.N)),
        /// texture scale). Colours gamma.
        static void R6IceUnlit(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, Vector4 a, Vector4 b, Vector4 c, Vector4 d)
        {
            R6CxSetup(ctx, mat, tag, folder, e, 600);
            MaterialsFile.MapRef n = e.Map("normal");
            Layer(ctx, mat, tag, folder, n, "_BumpMap", "_BumpMapUV");
            SetF(mat, "_UseNormalMap", n != null ? 1f : 0f);
            SetF(mat, "_BumpScale", 1f);
            SetVec(mat, "_CxA", a);
            SetVec(mat, "_CxB", b);
            SetVec(mat, "_CxC", c);
            SetVec(mat, "_CxD", d);
            if (n == null) ctx.Warnings.Add(tag + ": B43-ICE (census r6) without its normal map: the rim from the vertex normal");
        }

        /// B43-ICE lit (_R6Lit 610 mode 2 / 611 mode 4, owner r6): @p rim the rim colour (gamma), @p rimPow its power (0.6).
        static void R6IceLit(MaterialContext ctx, Material mat, MaterialsFile.MaterialEntry e, int mode, Vector4 rim, float rimPow)
        {
            SetF(mat, "_R6Lit", mode);
            SetVec(mat, "_R6C", rim);
            SetVec(mat, "_R6D", new Vector4(rimPow, 0, 0, 0));
        }

        /// Batch 38 62aa (2659967) / d7d6 (2660226): _CxMode 601.
        static void R6RampLum(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            R6CxSetup(ctx, mat, tag, folder, e, 601);
            Layer(ctx, mat, tag, folder, R6X(e, "ramp", "fresnel"), "_FrRamp", null);
            bool d7 = e.Amat == 2660226;
            Vector4 tint = d7 ? CV(e, "repcolr", Vector4.one * 0.5f) : CV(e, "modxcol", Vector4.one * 0.5f);
            SetVec(mat, "_CxA", tint);
            bool dye = false;
            // census phase 3: 2659967's sequential dye too (_CxB.w 2), the same rows / mask lookup
            {
                MaterialsFile.MapRef dm = R6X(e, "dyemask", "mask", "dye");
                string[] rows = { "hsmnta", "hsmntb", "hsmntc", "hsmntd", "hsmnte", "hsmntf", "hsmntg", "hsmnth", "hsmnti", "hsmntl", "hsmntm", "hsmntn" };
                if (dm != null && e.Gw2Vectors.ContainsKey(CN(e, "hsmnta")))
                {
                    dye = true;
                    Layer(ctx, mat, tag, folder, dm, "_DyeMask", "_DyeMaskUV");
                    for (int k = 0; k < 12; ++k)
                        SetVec(mat, "_Dye" + (k / 3 + 1) + "RGB"[k % 3], CV(e, rows[k], new Vector4(k % 3 == 0 ? 1 : 0, k % 3 == 1 ? 1 : 0, k % 3 == 2 ? 1 : 0, 0)));
                }
            }
            SetVec(mat, "_CxB", new Vector4(d7 ? 4f : 10f, d7 ? 1f : 0f, d7 ? CX(e, "repfade", 1) : 1f, dye ? (d7 ? 1f : 2f) : 0f));
        }

        /// B39-SCANHOLO (757308 / 947510; _UseHolo + _R6HoloMode 600, owner r6 of the 1709900 family). The scanline maps' roles are
        /// UNPROVEN (the first two extras that are not the normal map stand in).
        static void R6HoloScan(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_UseHolo", 1f);
            SetF(mat, "_R6HoloMode", 600f);
            SetF(mat, "_Unlit", 1f);
            SetF(mat, "_UnityScale", ctx.UnityScale);
            SetF(mat, "_SoftFade", 1f);
            SetF(mat, "_DepDist", 17f * ctx.UnityScale);
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", "_MainTexUV");
            MaterialsFile.MapRef n = e.Map("normal");
            Layer(ctx, mat, tag, folder, n, "_BumpMap", "_BumpMapUV");
            SetF(mat, "_UseNormalMap", n != null ? 1f : 0f);
            var scans = new List<MaterialsFile.MapRef>();
            foreach (MaterialsFile.Extra x in e.Extras) if (x.Map != null && x.Role != "normal") scans.Add(x.Map);
            Layer(ctx, mat, tag, folder, scans.Count > 0 ? scans[0] : null, "_HoloScan", null);
            Layer(ctx, mat, tag, folder, scans.Count > 1 ? scans[1] : (scans.Count > 0 ? scans[0] : null), "_HoloDetail", null);
            SetVec(mat, "_R6A", CV(e, "rimcp", new Vector4(0, 0, 0, 1)));
            SetVec(mat, "_R6B", new Vector4(CX(e, "rimfade", 0), CX(e, "slscale", 1), CX(e, "slscrll", 0), CX(e, "opacity", 1)));
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            SetF(mat, "_ZWrite", 0f);
            if (e.Blend != null) ApplyRawBlend(mat, e.Blend);
            ctx.Warnings.Add(tag + ": B39-SCANHOLO (census r6): the scanline maps' roles are UNPROVEN");
        }
    }
}
