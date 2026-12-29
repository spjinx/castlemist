// castlemist world export: materials.json -> castlemist's own shaders (ImportOptions.shader =
// ShaderMode.Castlemist; the Shader option of the Import World window).
//
// The property mapping is tools/unity/Castlemist/Shaders/README.md's:
//   Castlemist/GW2           every material but the particle-like ones, one shader whose blocks
//                            are material floats (no keywords): colour, mod, normal, packed,
//                            tints, emission; the GW2 parallax layer, mask, perturb, ramp, step
//                            and fades (IsParallax); lit, or unlit for GW2's unlit effects; every
//                            MODL texTransform as its UV set's animation; the preset's render
//                            state from PoiyomiMaterials.PresetFor, raw bgfx factors where exact
//                            is false
//   Castlemist/GW2 Particle  particle systems (BuildParticleMaterial): the GW2 particle shader
//                            family of the material (FamilyOf; the families are GW2's particle
//                            pixel shaders read from their DXBC, GW2Particle.cginc), its maps and
//                            constants, the AMAT's own blend, unlit
// Every block float is written on every build (ResetBlocks), so a re-import never keeps a block
// a material had before. Blended materials have their ShadowCaster pass off. Existing .mat assets
// are updated in place (stable GUIDs).

using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist
{
    public static partial class CastlemistMaterials
    {
        /// Every mesh material is drawn by Castlemist/GW2 (effects unlit with their blend);
        /// Castlemist/GW2 Particle is for particle systems (BuildParticleMaterial).
        public static Material BuildModelMaterial(MaterialContext ctx, MaterialsFile.MaterialEntry e, string modelFolder,
                                                  bool darkDecal, WorldManifest.UvScroll scroll, string assetPath)
        {
            return BuildGW2(ctx, ctx.Shader, e, modelFolder, darkDecal, scroll, assetPath);
        }

        /// The render queue of the distort surfaces (BuildDistort says why), and AMAT 57644's fixed ivy green.
        public const int DistortQueue = 2900, BumpDecalQueue = (int)RenderQueue.AlphaTest + 30;
        public static readonly Color IvyTint = new Color(0.62f, 0.78f, 0.30f, 1f);

        /// The GW2 parallax-layer effects (shader_profiles.cpp fx-parallax-layer 842652,
        /// fx-parallax-ramp 1507908, fx-parallax-fade 1730340): the parallax block draws them.
        public static bool IsParallax(MaterialsFile.MaterialEntry e)
        {
            return e.Profile == "fx-parallax-layer" || e.Profile == "fx-parallax-ramp" || e.Profile == "fx-parallax-fade";
        }

        /// GW2's void weapons (2577357, ps 26 read 2026-11-03: flowed void-tendril and void-rainbow
        /// layers over the lit colour): the void block of Castlemist/GW2 draws them, in either mode.
        public static bool IsVoid(MaterialsFile.MaterialEntry e)
        {
            return e.ExtraOf("voidtendrils") != null && e.ExtraOf("voidrainbow") != null;
        }

        /// GW2's screen-distortion effects (shader_profiles.cpp fx-distort-opaque 50159,
        /// fx-distort-opaque-mask 339341, fx-distort-mask 47396, fx-distort-soft 709206,
        /// fx-distort-step 592660 / 27304, fx-distort-lit 630598) and the refracting glass and water
        /// (IsGlass): Castlemist/GW2 Distort draws them. So does a material with a distort map and no
        /// colour of its own (2577356, the Void Corrupted Axe's head shell: distort and mask only,
        /// u/v distortion scrolls; the particle path's rule for meshes too, 2026-11-03).
        public static bool IsDistort(MaterialsFile.MaterialEntry e)
        {
            if (CensusR3DistortRoute(e)) return true;   // census r3 (CastlemistCensusR3.cs): batch 21's refractions, profile set
            if (IsCensusR2Distort(e)) return true;   // census round r2 (CastlemistCensusR2.cs)
            switch (e.Profile)
            {
                case "fx-distort-opaque": case "fx-distort-opaque-mask": case "fx-distort-mask":
                case "fx-distort-soft": case "fx-distort-step": case "fx-distort-lit":
                    return true;
            }
            if (e.ExtraOf("distort") != null && e.Map("baseColor") == null && e.Map("emissionMap") == null) return true;
            if (GrabTintMode(e) > 0) return true;
            return IsGlass(e);
        }

        /// A particle material that Castlemist/GW2 Distort draws (BuildParticleMaterial's rule).
        public static bool IsParticleDistort(MaterialsFile.MaterialEntry e)
        {
            return IsDistort(e) || e.Amat == 752360 || e.Amat == 665594 || e.Amat == 54247 || e.Amat == 770842
                || e.Amat == 50670 || e.Amat == 1728689 || e.Amat == 959396 || e.Amat == 2478051   // census A (2026-11-06)
                || e.Amat == 3331595 || e.Amat == 2478083 || e.Amat == 3567191                     // census B (2026-11-06); 3567191 census batch 08
                || e.Amat == 3331294                                                               // census D (2026-11-06)
                || e.ExtraOf("distort") != null && e.Map("baseColor") == null;
        }

        /// The scene behind x a tint, no offset (ps read 2026-11-05): 1 for 52906 (x a cube, cubecol),
        /// 2 for 60670 (x the diffuse, plus the diffuse x its alpha above a half); 0 otherwise.
        public static int GrabTintMode(MaterialsFile.MaterialEntry e)
        {
            return e.Amat == 52906 ? 1 : e.Amat == 60670 ? 2 : e.Amat == 54632 ? 3 : 0;
        }

        /// GW2's lit refractions (glass-refract 49659, glass-refract-mask 63923, water-refract 57026):
        /// the _Glass block of Castlemist/GW2 Distort. 74113 (ps 50 read 2026-10-25, Lion's Arch's
        /// giant jellyfish 1011095): the scene at its UV + ((distort.zw x 2 - 1) + 1) x distort x the
        /// screen fade, x modxcol x 2, a lit decal over it by saturate(2 decal.a); drawn as
        /// glass-refract (its (1 - N.V)^1.5 rim is not mapped). 55669 (ps 46 read 2026-10-25, 80709's
        /// glassware): the same refraction by its distort normal x modxcol, lit, no decal.
        public static bool IsGlass(MaterialsFile.MaterialEntry e)
        {
            return e.Profile == "glass-refract" || e.Profile == "glass-refract-mask" || IsWaterRefract(e) || IsRiver(e) || e.Amat == 74113 || e.Amat == 55669;
        }

        /// River water 3135427 (ps 47 read 2026-11-18, Janthir Syntri's rivers 3193293 / 3415143; was "default", drawn as a bare
        /// normal map): GW2 Distort _Glass 3 (CM_River). normal (uv0) x scalea and addnormal (uv1, raw) x scaleb scrolled by
        /// moveuvs x 0.04, the grab offset by n.xy x dispow x 0.05, lerped to the cube by refpow, overlaid with watcol x the
        /// depth fade (depdist), screen-added speccp sun highlight; alpha watcol.a x the fade. The sun shadow (shadpow) is not mapped.
        static bool IsRiver(MaterialsFile.MaterialEntry e) { return e.Profile == "river-water" || e.Amat == 3135427; }

        /// water-refract 57026, and 500479 (ps 21 read 2026-10-25, Lion's Arch's "tfx_waterfall",
        /// 1010983 / 80319): the scene refracted by normal + decalnormal (scrolled UV0 / UV1) x
        /// distort, specular speccp, alpha mask.R (UV2) discarded below AlphaRef: the same block.
        static bool IsWaterRefract(MaterialsFile.MaterialEntry e)
        {
            // 71900 (ps 34 read 2026-11-10, Comosus Isle's water edges): 57026 with its second normal named decaldistort, the
            // distort the literal 0.025, the spec 0.498 x 2 x sun x pow(N.H, 128), and a height fade (pfades / pfadeht: not mapped)
            // 595536 (ps read 2026-11-10, Comosus Isle 3717876): 71900 with no texture names, exported legacy-untagged (its normal
            // drawn as the diffuse): slot 0 the normal (uv0), 1 the second normal (uv1), 2 the mask (uv0; G weighs both normals,
            // B a modxcol x 2 tint: not mapped)
            // 2298448 (ps 34 read 2026-11-18; Janthir Syntri's streams, 138 models, e.g. 3415345: drawn as their normal map before):
            // 595536's body (untagged slots: 0 the normal uv0, 1 the second normal uv1 (scrolled), 2 the mask: R alpha, G both
            // normals' weight, B a modxcol x 2 tint (not mapped)); the spec from specpow (rgb x 2, power w), the cube x envpow (not mapped: 0.25)
            return e.Profile == "water-refract" || e.Profile == "water-refract-untagged" || e.Amat == 500479 || e.Amat == 71900 || e.Amat == 595536 || e.Amat == 2298448;
        }

        /// A distortion material on Castlemist/GW2 Distort (formulas in its header), in either shader mode.
        public static Material BuildDistort(MaterialContext ctx, MaterialsFile.MaterialEntry e, string folder, string assetPath)
        {
            string tag = Path.GetFileName(folder) + "/" + e.Name;
            Material mat = PoiyomiMaterials.GetOrCreate(ctx.DistortShader, assetPath);
            mat.shaderKeywords = new string[0];
            SetF(mat, "_AdditiveFog", 0f);   // 729391 sets it (fog to black)
            bool opaqueMask = e.Profile == "fx-distort-opaque-mask";
            bool glassOpaque = e.Profile == "glass-refract" || e.Amat == 74113 || e.Amat == 55669;
            bool glass = glassOpaque || e.Profile == "glass-refract-mask";
            bool water = IsWaterRefract(e);
            bool opaque = e.Profile == "fx-distort-opaque" || opaqueMask || glassOpaque;
            bool soft = e.Profile == "fx-distort-soft", lit = e.Profile == "fx-distort-lit";
            // Opaque: the grabbed scene replaces the surface; the others blend it by their alpha.
            SetF(mat, "_SrcBlend", opaque ? (float)BlendMode.One : (float)BlendMode.SrcAlpha);
            SetF(mat, "_DstBlend", opaque ? (float)BlendMode.Zero : (float)BlendMode.OneMinusSrcAlpha);
            SetF(mat, "_ZWrite", opaque ? 1f : 0f);
            SetF(mat, "_Cull", e.Cull == "Off" ? (float)CullMode.Off : (float)CullMode.Back);
            // 2900: after the opaque scene and the sky (the grab sees them), before the transparents.
            // The grab (_CastlemistGrab) is taken once, at the first distort draw: at 3000 a distort
            // surface pasted that snapshot over every particle drawn after it (the Wizard Vault
            // portal's distgeo sheets wiped the particles behind them). Trade-off: transparents behind
            // a distort surface show through unrefracted.
            mat.renderQueue = DistortQueue + e.RenderQueueOffset;
            mat.SetOverrideTag("RenderType", "Transparent");

            // The distortion map: "distort" (50159, 339341, 709206, 592660, 27304, 49659, 63923; 630598's
            // normal map), or "adddistort" + "normal" (47396), or "normal" (57026). A raw x-distort is
            // GW2's RG as stored. Glass and water also take the exporter's "Normal" (a Unity normal map,
            // green flipped): castlemist's role picker makes 63923's distort the normal when the same
            // file is also its decal (75926).
            MaterialsFile.Extra d = water ? null : e.ExtraOf("distort") ?? e.ExtraOf("adddistort");
            MaterialsFile.MapRef dm = d != null ? d.Map : null;
            bool dIsNormal = false;
            if (dm == null && (glass || water))
            {
                dm = e.Map("normal");
                dIsNormal = dm != null;
                if (dm == null) { MaterialsFile.Extra xn = e.ExtraOf("normal"); dm = xn != null ? xn.Map : null; }
            }
            bool untagged = e.Profile == "water-refract-untagged" || e.Amat == 595536 || e.Amat == 2298448;   // its slots by index (IsWaterRefract; the exporter's row since WP08)
            if (untagged) { dm = e.Map("baseColor"); dIsNormal = false; }
            Layer(ctx, mat, tag, folder, dm, "_DistortTex", "_DistortUV");
            SetF(mat, "_DistortIsNormal", dIsNormal ? 1f : 0f);
            MaterialsFile.MapRef n2 = e.Profile == "fx-distort-mask" ? e.Map("normal") : null;
            if (water) { MaterialsFile.Extra dn = e.ExtraOf("decalnormal") ?? e.ExtraOf("decaldistort"); n2 = dn != null ? dn.Map : null; }
            if (untagged) n2 = e.Extras.Count > 0 ? e.Extras[0].Map : null;
            Layer(ctx, mat, tag, folder, n2, "_DistortTex2", "_DistortUV2");
            if (untagged) SetF(mat, "_DistortUV2", 1f);   // the ps reads it at uv1 (the export says 0 for an unnamed slot)
            SetF(mat, "_UseMap2", n2 != null && !water ? 1f : 0f);   // the 47396 blend; water reads map2 itself
            SetF(mat, "_DistortTex2IsNormal", 0f);   // 47396 as before (raw read); 57026's decalnormal ships raw
            // 630598 has no distort uniform: its offset is normal.xy x 0.025 (a literal in the PS).
            SetF(mat, "_Distort", lit || e.Amat == 71900 || untagged ? 0.025f : (float)e.Const("distort", 0, 0.0));
            // 49659 / 63923 / 57026 also add distort: (n.xy + 1) x distort (57026's in the shader).
            SetF(mat, "_DistortBias", e.Profile == "fx-distort-opaque" || glass ? 1f : 0f);
            // 339341's VS has no normal / WorldView: its offset is not scaled by the view reflection.
            SetF(mat, "_ViewReflect", opaqueMask ? 0f : 1f);
            // 709206 and 630598 have no four-tap foreground test.
            SetF(mat, "_DepthReject", soft || lit ? 0f : 1f);
            Color tint = Color.white;
            if (e.Gw2Vectors.ContainsKey("modxcol"))
                tint = new Color((float)(2 * e.Const("modxcol", 0, 0.5)), (float)(2 * e.Const("modxcol", 1, 0.5)), (float)(2 * e.Const("modxcol", 2, 0.5)), 1f);
            else if (e.Amat == 1997186 || e.Amat == 2236615)   // census batch 03 (ps read 2026-11-07): = 47396 x 2 color
                tint = new Color((float)(2 * e.Const("color", 0, 0.5)), (float)(2 * e.Const("color", 1, 0.5)), (float)(2 * e.Const("color", 2, 0.5)), 1f);
            SetColor(mat, "_Tint", tint);
            SetF(mat, "_UseVertexColor", soft ? 1f : 0f);   // 709206: x vertex colour x 2, alpha x vertex alpha

            MaterialsFile.Extra mask = untagged ? (e.Extras.Count > 1 ? e.Extras[1] : null) : e.ExtraOf("mask");
            Layer(ctx, mat, tag, folder, mask != null ? mask.Map : null, "_MaskTex", "_MaskUV");
            // 339341: mask.R scales the offset; the material stays opaque.
            SetF(mat, "_MaskOffset", opaqueMask && mask != null ? 1f : 0f);
            float source = 0f;
            SetF(mat, "_MaskChannel", 0f);
            if ((e.Profile == "fx-distort-mask" || soft || water) && mask != null) source = 1f;   // mask.R
            if (e.Profile == "glass-refract-mask" && mask != null) { source = 1f; SetF(mat, "_MaskChannel", 1f); }   // mask.G
            if ((e.Profile == "glass-refract-mask" || water) && mask == null)
                ctx.Warnings.Add(tag + ": " + e.Profile + " without its mask: drawn fully opaque");
            if (e.Profile == "fx-distort-step" && mask != null)
            {
                source = 2f;
                SetF(mat, "_MaskChannel", 1f);   // mask.G
                SetF(mat, "_StepMin", (float)e.Const("stepmin", 0, 0.75));
                SetVec(mat, "_StepCol", new Vector4((float)e.Const("stepcol", 0, 1.0), (float)e.Const("stepcol", 1, 1.0),
                                                    (float)e.Const("stepcol", 2, 1.0), (float)e.Const("stepcol", 3, 1.0)));
                // 27304 (WvW "rebuild" ghosts): stepmin 0 in every MODL seen, which makes alpha 0;
                // the game presumably drives it with the repair progress.
                if (e.Const("stepmin", 0, 0.75) <= 0.0)
                    ctx.Warnings.Add(tag + ": " + e.Profile + " with stepmin 0 is fully transparent (a runtime-driven step?)");
            }
            SetF(mat, "_TintTex", 0f);
            SetF(mat, "_StepVertexAlpha", 0f);
            SetVec(mat, "_FlowRamp", Vector4.zero);
            SetF(mat, "_ParticleRect", 0f);
            if (e.Amat == 752360)
            {
                // ps 31 read 2026-10-23: offset = (distort map xy x 2 - 1) x distort, no view
                // reflection, bias or foreground test; colour = grab x diffuse x 2; alpha = the step
                // of mask.G with the vertex alpha inside, x vertex red (x the soft fade, off here).
                SetF(mat, "_ViewReflect", 0f);
                SetF(mat, "_DistortBias", 0f);
                SetF(mat, "_DepthReject", 0f);
                SetF(mat, "_UseVertexColor", 0f);
                SetF(mat, "_TintTex", e.Map("baseColor") != null ? 1f : 0f);   // bound with the lit diffuse below
                if (mask != null)
                {
                    source = 2f;
                    SetF(mat, "_MaskChannel", 1f);   // mask.G
                    SetF(mat, "_StepMin", (float)e.Const("stepmin", 0, 0.75));
                    SetF(mat, "_StepVertexAlpha", 1f);
                }
            }
            SetF(mat, "_Map2Mode", 0f);
            SetF(mat, "_RampOffset", 0f);
            int grabTint = GrabTintMode(e);
            SetF(mat, "_GrabTint", grabTint);
            if (e.Amat == 54331)
            {
                // ps read 2026-11-05: 339341's path (mask.R scales the offset; no view reflection, no bias), opaque.
                SetF(mat, "_SrcBlend", (float)BlendMode.One);
                SetF(mat, "_DstBlend", (float)BlendMode.Zero);
                SetF(mat, "_ZWrite", 1f);
                SetF(mat, "_ViewReflect", 0f);
                SetF(mat, "_DistortBias", 0f);
                SetF(mat, "_DepthReject", 1f);
                SetF(mat, "_MaskOffset", mask != null ? 1f : 0f);
                source = 0f;
            }
            if (e.Amat == 57424)
            {
                // ps read 2026-11-05: the normal map (uv0) and the distort map (uv1) screen-blended; the
                // offset x the view reflection x (1 - ramp(N.V)); no test; alpha mask(uv2).R.
                MaterialsFile.MapRef nm = e.Map("normal");
                Layer(ctx, mat, tag, folder, nm, "_DistortTex2", "_DistortUV2");
                SetF(mat, "_UseMap2", nm != null ? 1f : 0f);
                SetF(mat, "_Map2Mode", 1f);
                SetF(mat, "_DistortTex2IsNormal", 1f);   // the exporter's normal map: a Unity normal map
                SetF(mat, "_ViewReflect", 1f);
                SetF(mat, "_DistortBias", 0f);
                SetF(mat, "_DepthReject", 0f);
                SetF(mat, "_RampOffset", e.ExtraOf("ramp") != null ? 1f : 0f);
                if (mask != null) { source = 1f; SetF(mat, "_MaskChannel", 0f); }
            }
            if (grabTint > 0)
            {
                SetF(mat, "_SrcBlend", (float)BlendMode.One);
                SetF(mat, "_DstBlend", (float)BlendMode.Zero);
                SetF(mat, "_ZWrite", 1f);
                SetF(mat, "_DepthReject", 0f);
                SetF(mat, "_LightBufferScale", 1f);
                MaterialsFile.Extra cube = e.Cubemaps.Count > 0 ? e.Cubemaps[0] : null;
                Layer(ctx, mat, tag, folder, cube != null ? cube.Map : null, "_EnvCube", null);
                SetVec(mat, "_CubeCol", Vec2Name(e, "cubecol", "cubecol", Vector4.one));
                if (grabTint == 1 && cube == null) ctx.Warnings.Add(tag + ": 52906 without its cubemap");
                if (grabTint == 3)
                {
                    // 54632: the normal map, the subsurface layer, envcol / envptrb (_CubeCol rgb / w), the probe
                    Layer(ctx, mat, tag, folder, e.Map("normal"), "_DistortTex", "_DistortUV");
                    SetF(mat, "_DistortIsNormal", 1f);
                    MaterialsFile.Extra ss = e.ExtraOf("subsurface");
                    Layer(ctx, mat, tag, folder, ss != null ? ss.Map : null, "_MaskTex", "_MaskUV");
                    Vector4 ec = Vec2Name(e, "envcol", "envcol", Vector4.one);
                    SetVec(mat, "_CubeCol", new Vector4(ec.x, ec.y, ec.z, (float)e.Const("envptrb", 0, 1)));
                    SetF(mat, "_ReflectionStrength", 1f);
                }
            }
            SetF(mat, "_AlphaSource", source);
            SetF(mat, "_Cutoff", 1f / 255f);   // AlphaRef (an engine value; 1/255 also for 63923, 57026)
            MaterialsFile.Extra ramp = e.ExtraOf("ramp");
            Layer(ctx, mat, tag, folder, ramp != null ? ramp.Map : null, "_RampTex", null);
            SetF(mat, "_UseRamp", ramp != null && e.Amat != 57424 ? 1f : 0f);   // 57424's ramp scales the offset
            SetF(mat, "_SoftFade", 0f);   // needs a depth texture; off as in Castlemist/GW2 (592660, 709206 have one)
            SetF(mat, "_DepDist", (float)(e.Const("depdist", 0, 16.0) * ctx.UnityScale));
            if (e.Amat == 710772 || e.Amat == 729279 || e.Amat == 729391 || e.Amat == 217588)
            {
                // particles, ps read 2026-11-05: offset (distort(uv).xy x 2 - 1) x distort, no view reflection, bias
                // or foreground test; colour grab x 2 vc.rgb; alpha mask.R x vc.a. 710772: opaque, discard below
                // 0.5; 729279: SrcAlpha / InvSrcAlpha, x the soft fade over depdist, discard below AlphaRef.
                bool opq = e.Amat == 710772;
                SetF(mat, "_SrcBlend", opq ? (float)BlendMode.One : (float)BlendMode.SrcAlpha);
                // 729391 (census batch 20, ps read 2026-11-07): = 729279 under SrcAlpha / One, fogged to black
                SetF(mat, "_DstBlend", opq ? (float)BlendMode.Zero : e.Amat == 729391 ? (float)BlendMode.One : (float)BlendMode.OneMinusSrcAlpha);
                SetF(mat, "_AdditiveFog", e.Amat == 729391 ? 1f : 0f);
                SetF(mat, "_ZWrite", opq ? 1f : 0f);
                SetF(mat, "_ViewReflect", 0f);
                SetF(mat, "_DistortBias", 0f);
                SetF(mat, "_DepthReject", 0f);
                SetF(mat, "_UseVertexColor", 1f);
                SetF(mat, "_AlphaSource", mask != null ? 1f : 0f);
                SetF(mat, "_MaskChannel", 0f);
                SetF(mat, "_Cutoff", opq ? 0.5f : 1f / 255f);
                SetF(mat, "_SoftFade", opq || e.Amat == 217588 ? 0f : 1f);   // 217588 (census batch 05): 729279 without the depth fade
                SetF(mat, "_DepDist", (float)(e.Const("depdist", 0, 17.0) * ctx.UnityScale));
            }
            if (e.Amat == 45542)
            {
                // census batch 05 (ps read 2026-11-07): 50159 (fx-distort-opaque) with the offset x mask(uv0).r
                SetF(mat, "_MaskOffset", 1f);
                SetF(mat, "_MaskUV", 0f);
            }
            if (e.Amat == 464707)
            {
                // particle refraction (ps 46 / vs 0 read 2026-11-06): off = (distort.rg x 2 - 1) x distort x the view reflection, no foreground
                // test; colour grab x 2 vc.rgb; alpha mask.G x vc.a x the soft fade (literal 17), discard below AlphaRef
                SetF(mat, "_SrcBlend", (float)BlendMode.SrcAlpha);
                SetF(mat, "_DstBlend", (float)BlendMode.OneMinusSrcAlpha);
                SetF(mat, "_ZWrite", 0f);
                SetF(mat, "_DistortUV", 0f);
                SetF(mat, "_DistortIsNormal", 0f);
                SetF(mat, "_UseMap2", 0f);
                SetF(mat, "_ViewReflect", 1f);
                SetF(mat, "_DistortBias", 0f);
                SetF(mat, "_DepthReject", 0f);
                SetF(mat, "_UseVertexColor", 1f);
                SetColor(mat, "_Tint", Color.white);
                SetF(mat, "_AlphaSource", mask != null ? 1f : 0f);
                SetF(mat, "_MaskChannel", 1f);       // mask.G
                SetF(mat, "_MaskUV", 0f);
                SetF(mat, "_Cutoff", 1f / 255f);
                SetF(mat, "_SoftFade", 1f);
                SetF(mat, "_DepDist", (float)(17.0 * ctx.UnityScale));   // the literal (no depth constant)
            }
            if (e.Amat == 797646 || e.Amat == 797215 || e.Amat == 1946875 || e.Amat == 54247 || e.Amat == 50670
                || e.Amat == 2082689 || e.Amat == 2082837 || e.Amat == 2491270)   // census batch 02: mode 3 variants
            {
                // particle refractions (ps read 2026-11-06, ports_particles4.md): _FlowRamp.x modes 2 / 3 / 4
                SetF(mat, "_DistortUV", 0f);
                SetF(mat, "_DistortIsNormal", 0f);
                SetF(mat, "_UseMap2", 0f);
                SetF(mat, "_ViewReflect", 1f);
                SetF(mat, "_DistortBias", 0f);
                SetF(mat, "_DepthReject", 0f);
                SetF(mat, "_UseVertexColor", 0f);
                SetF(mat, "_TintTex", 0f);
                SetF(mat, "_MaskOffset", 0f);
                SetF(mat, "_AlphaSource", 0f);
                SetF(mat, "_UseRamp", 0f);
                SetF(mat, "_GrabTint", 0f);
                SetF(mat, "_MaskUV", 0f);
                SetColor(mat, "_Tint", Color.white);
                SetF(mat, "_SrcBlend", (float)BlendMode.SrcAlpha);
                SetF(mat, "_DstBlend", (float)BlendMode.OneMinusSrcAlpha);
                SetF(mat, "_ZWrite", 0f);
                SetF(mat, "_Cutoff", 1f / 255f);
                if (e.Amat == 797646)
                {
                    SetF(mat, "_Distort", (float)e.Const("distort", 0, 0));
                    SetVec(mat, "_FlowRamp", new Vector4(2f, (float)e.Const("colmin", 0, 0), (float)e.Const("colmax", 0, 1), (float)e.Const("dispow", 0, 1)));
                    SetVec(mat, "_CubeCol", Vec2Name(e, "colorl", "colorl", Vector4.one));   // gamma, raw
                    SetVec(mat, "_StepCol", Vec2Name(e, "colorh", "colorh", Vector4.one));
                    SetF(mat, "_SoftFade", 1f);
                    SetF(mat, "_DepDist", (float)(e.Const("depfade", 0, 17.0) * ctx.UnityScale));
                }
                else if (e.Amat == 797215 || e.Amat == 1946875 || e.Amat == 2082689 || e.Amat == 2082837 || e.Amat == 2491270)
                {
                    // census batch 02 (ps read 2026-11-07): 2082689 / 2082837 = 1946875 with the mask at uv1 (_FlowRamp.w 1); 2491270 = 797215
                    // with a stepped mask(uv1).g alpha and modxcol (_FlowRamp.w 2: stepmin in .z, stepcol.x / .w in _StepCol.zw, _Tint)
                    bool b2 = e.Amat == 2491270;
                    SetF(mat, "_Distort", (float)e.Const("distort", 0, 0));
                    SetVec(mat, "_FlowRamp", new Vector4(3f, e.Amat == 1946875 || e.Amat == 2082689 || e.Amat == 2082837 ? 1f : 0f,
                                                         b2 ? (float)e.Const("stepmin", 0, 0.75) : (float)(10000.0 * ctx.UnityScale),
                                                         b2 ? 2f : e.Amat == 797215 || e.Amat == 1946875 ? 0f : 1f));
                    float K(string n) => (float)e.Const(n, 0, 0);
                    SetVec(mat, "_CubeCol", new Vector4(K("ru"), K("rv"), K("gu"), K("gv")));
                    SetVec(mat, "_StepCol", new Vector4(K("bu"), K("bv"), b2 ? (float)e.Const("stepcol", 0, 1) : 0f, b2 ? (float)e.Const("stepcol", 3, 0) : 0f));
                    if (b2) SetColor(mat, "_Tint", new Color((float)e.Const("modxcol", 0, 0.5), (float)e.Const("modxcol", 1, 0.5), (float)e.Const("modxcol", 2, 0.5), 1f));
                    SetF(mat, "_SoftFade", b2 ? 0f : 1f);
                    SetF(mat, "_DepDist", (float)(e.Const("depdist", 0, 17.0) * ctx.UnityScale));
                }
                else if (e.Amat == 54247 || e.Amat == 50670)
                {
                    Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_DistortTex", "_DistortUV");   // RG offset, A alpha
                    SetF(mat, "_DistortUV", 0f);
                    SetF(mat, "_Distort", (float)e.Const("distort", 0, 0));
                    SetVec(mat, "_FlowRamp", new Vector4(4f, 0f, 0f, 0f));
                    bool fade = e.Amat == 50670;                                                         // 50670: soft over depth.x (ps 31 read 2026-11-06)
                    SetF(mat, "_SoftFade", fade ? 1f : 0f);
                    if (fade) SetF(mat, "_DepDist", (float)(e.Const("depth", 0, 25.0) * ctx.UnityScale));
                }
            }
            if (e.Amat == 770842)
            {
                // ps 39 / vs 3 read 2026-11-06 (see the shader): distort (uv1) offsets the grab and the diffuse; mask R / G / B
                Layer(ctx, mat, tag, folder, (e.ExtraOf("distort") != null ? e.ExtraOf("distort").Map : null), "_DistortTex", "_DistortUV");
                SetF(mat, "_DistortUV", 0f);                      // the branch reads uv0 + uv1's scroll itself
                SetF(mat, "_DistortIsNormal", 0f);
                Layer(ctx, mat, tag, folder, (e.ExtraOf("mask") != null ? e.ExtraOf("mask").Map : null), "_MaskTex", "_MaskUV");
                SetF(mat, "_MaskUV", 0f);
                SetVec(mat, "_FlowRamp", new Vector4(5f, (float)e.Const("modptrb", 0, 0), 0f, 0f));
                SetF(mat, "_Distort", (float)e.Const("distort", 0, 0));
                SetF(mat, "_UseMap2", 0f);
                SetF(mat, "_ViewReflect", 1f);
                SetF(mat, "_DistortBias", 0f);
                SetF(mat, "_DepthReject", 0f);
                SetF(mat, "_MaskOffset", 0f);
                SetF(mat, "_UseVertexColor", 0f);
                SetF(mat, "_TintTex", 0f);
                SetF(mat, "_AlphaSource", 0f);
                SetF(mat, "_UseRamp", 0f);
                SetColor(mat, "_Tint", Color.white);
                SetF(mat, "_SrcBlend", (float)BlendMode.SrcAlpha);
                SetF(mat, "_DstBlend", (float)BlendMode.OneMinusSrcAlpha);
                SetF(mat, "_ZWrite", 0f);
                SetF(mat, "_Cutoff", 1f / 255f);
                SetF(mat, "_SoftFade", 1f);
                SetF(mat, "_DepDist", (float)(e.Const("depdist", 0, 17.0) * ctx.UnityScale));
            }
            if (e.Amat == 1728689)
            {
                // ps 12 / vs 0 read 2026-11-06 (Distort mode 6): normalmap extra = the offset, baseColor.r = the alpha
                Layer(ctx, mat, tag, folder, e.ExtraOf("normalmap") != null ? e.ExtraOf("normalmap").Map : null, "_DistortTex", "_DistortUV");
                SetF(mat, "_DistortUV", 0f);
                SetF(mat, "_DistortIsNormal", 0f);
                SetVec(mat, "_FlowRamp", new Vector4(6f, (float)e.Const("opacity", 0, 1), 0f, 0f));
                SetF(mat, "_Distort", (float)e.Const("distamt", 0, 0));
                SetF(mat, "_UseMap2", 0f);
                SetF(mat, "_ViewReflect", 0f);
                SetF(mat, "_DistortBias", 0f);
                SetF(mat, "_DepthReject", 0f);
                SetF(mat, "_MaskOffset", 0f);
                SetF(mat, "_UseVertexColor", 0f);
                SetF(mat, "_TintTex", 0f);
                SetF(mat, "_AlphaSource", 0f);
                SetF(mat, "_UseRamp", 0f);
                SetF(mat, "_GrabTint", 0f);
                SetColor(mat, "_Tint", Color.white);
                SetF(mat, "_SrcBlend", (float)BlendMode.SrcAlpha);
                SetF(mat, "_DstBlend", (float)BlendMode.OneMinusSrcAlpha);
                SetF(mat, "_ZWrite", 0f);
                SetF(mat, "_Cutoff", 1f / 255f);
                SetF(mat, "_SoftFade", 1f);
                SetF(mat, "_DepDist", (float)(4.0 * ctx.UnityScale));    // the PS's literal (mul_sat x 0.25)
            }
            if (e.Amat == 2478051)
            {
                // ps 12 / vs 0 read 2026-11-06 (Distort mode 7): the "normal" extra is a 7x7 normal + alpha flipbook, "motionvector"
                // its motion vectors, baseColor the macro mask (bound below via `dif`), cubemaps[0] the specular cube
                double K(string n, int i, double fb) => e.Const(n, i, fb);
                Layer(ctx, mat, tag, folder, e.ExtraOf("normal") != null ? e.ExtraOf("normal").Map : null, "_DistortTex", "_DistortUV");
                Layer(ctx, mat, tag, folder, e.ExtraOf("motionvector") != null ? e.ExtraOf("motionvector").Map : null, "_DistortTex2", "_DistortUV2");
                MaterialsFile.Extra cube = e.Cubemaps.Count > 0 ? e.Cubemaps[0] : null;
                Layer(ctx, mat, tag, folder, cube != null ? cube.Map : null, "_EnvCube", null);
                if (cube == null) ctx.Warnings.Add(tag + ": 2478051 without its cube: no specular");
                SetF(mat, "_DistortUV", 0f); SetF(mat, "_DistortUV2", 0f);
                SetF(mat, "_DistortIsNormal", 0f); SetF(mat, "_DistortTex2IsNormal", 0f); SetF(mat, "_UseMap2", 0f);
                SetVec(mat, "_FlowRamp", new Vector4(7f, (float)K("uvmvspd", 2, 0), (float)K("normstr", 0, 0), (float)K("spcnrm", 0, 0)));
                SetF(mat, "_Distort", (float)K("dstnrm", 0, 0));
                SetColor(mat, "_Tint", new Color((float)K("dsttint", 0, 1), (float)K("dsttint", 1, 1), (float)K("dsttint", 2, 1), 1f));   // gamma (the shader undoes Unity's conversion)
                SetVec(mat, "_CubeCol", new Vector4((float)K("spccolr", 0, 0), (float)K("spccolr", 1, 0), (float)K("spccolr", 2, 0), (float)K("dstblnd", 0, 0)));
                SetVec(mat, "_StepCol", new Vector4((float)K("frnta", 0, K("frnt", 0, 0)), (float)K("frnta", 1, K("frnt", 1, 0)), (float)K("frnta", 2, K("frnt", 2, 0)), (float)K("txdstrt", 0, 0)));
                SetVec(mat, "_SmkFront", new Vector4((float)K("frontb", 0, 0), (float)K("frontb", 1, 0), (float)K("frontb", 2, 0), 0f));
                SetVec(mat, "_SmkRange", new Vector4((float)K("bckrnge", 0, -0.9), (float)K("bckrnge", 1, -1), (float)K("bckrnge", 2, -1), (float)K("bckrnge", 3, 1)));
                double mm = K("macrmul", 0, 1) / ctx.UnityScale;                                  // per Unity unit (GW2: per GW2 unit)
                SetVec(mat, "_SmkMacro", new Vector4((float)(K("macrouv", 0, 0) * mm), (float)(K("macrouv", 1, 0) * mm), (float)K("macrouv", 2, 0), (float)K("macrouv", 3, 0)));
                SetVec(mat, "_SmkLit", new Vector4((float)K("backlit", 0, 0), (float)K("backlit", 1, 0), (float)K("backlit", 2, 0), 0f));
                SetF(mat, "_ViewReflect", 0f); SetF(mat, "_DistortBias", 0f); SetF(mat, "_DepthReject", 0f); SetF(mat, "_MaskOffset", 0f);
                SetF(mat, "_UseVertexColor", 0f); SetF(mat, "_TintTex", 0f); SetF(mat, "_AlphaSource", 0f); SetF(mat, "_UseRamp", 0f); SetF(mat, "_GrabTint", 0f);
                SetF(mat, "_SrcBlend", (float)BlendMode.SrcAlpha); SetF(mat, "_DstBlend", (float)BlendMode.OneMinusSrcAlpha); SetF(mat, "_ZWrite", 0f);
                SetF(mat, "_Cutoff", 1f / 255f);
                SetF(mat, "_SoftFade", 1f);
                SetF(mat, "_DepDist", (float)(K("depfade", 0, 17.0) * ctx.UnityScale));
            }
            if (e.Amat == 665594 || e.Amat == 959396)
            {
                // 665594 / 959396 (ps 16 / vs 0 read 2026-11-06): flow, a ramp by vertex colour; 665594: baseColor = the distort map
                // (RG) + alpha (A), the ageramp extra; 959396: its own offset map (distort extra), the baseColor as the ramp, the mask's
                // red as the alpha (_FlowRamp.w 1)
                bool m2 = e.Amat == 959396;
                MaterialsFile.Extra fl = e.ExtraOf("flow"), ar = e.ExtraOf("ageramp"), dx = e.ExtraOf("distort"), mk = e.ExtraOf("mask");
                Layer(ctx, mat, tag, folder, m2 ? (dx != null ? dx.Map : null) : e.Map("baseColor"), "_DistortTex", "_DistortUV");
                SetF(mat, "_DistortUV", 0f);
                SetF(mat, "_DistortIsNormal", 0f);
                Layer(ctx, mat, tag, folder, fl != null ? fl.Map : null, "_DistortTex2", "_DistortUV2");
                SetF(mat, "_UseMap2", 0f);
                Layer(ctx, mat, tag, folder, m2 ? e.Map("baseColor") : (ar != null ? ar.Map : null), "_RampTex", null);
                SetF(mat, "_UseRamp", 0f);
                if (m2) { Layer(ctx, mat, tag, folder, mk != null ? mk.Map : null, "_MaskTex", "_MaskUV"); SetF(mat, "_MaskUV", 0f); }
                SetVec(mat, "_FlowRamp", new Vector4(1f, (float)e.Const("flowuvs", 0, 1), (float)e.Const("flowpow", 0, 0), m2 ? 1f : 0f));
                SetF(mat, "_Distort", (float)e.Const("distort", 0, 0));
                SetF(mat, "_ViewReflect", 1f);
                SetF(mat, "_DistortBias", 0f);
                SetF(mat, "_DepthReject", 0f);
                SetF(mat, "_UseVertexColor", 0f);
                SetF(mat, "_AlphaSource", 0f);
                SetColor(mat, "_Tint", Color.white);
                SetF(mat, "_SrcBlend", (float)BlendMode.SrcAlpha);
                SetF(mat, "_DstBlend", (float)BlendMode.OneMinusSrcAlpha);
                SetF(mat, "_ZWrite", 0f);
                SetF(mat, "_Cutoff", 1f / 255f);
                SetF(mat, "_SoftFade", 1f);
                SetF(mat, "_DepDist", (float)(e.Const("depdist", 0, 17.0) * ctx.UnityScale));
            }

            // 630598: lit glass. Its diffuse slot is fileId 0 on every model seen (a character's
            // runtime composite), so baseColor is usually absent and _LitDiffuse stands in.
            // 49659 / 63923: the same slot carries the decal (A: saturate(2a) coverage, saturate(2a - 1) gloss).
            SetF(mat, "_UseLit", lit ? 1f : 0f);
            MaterialsFile.MapRef dif = lit || e.Amat == 752360 || e.Amat == 770842 || e.Amat == 1728689 || e.Amat == 2478051 || GrabTintMode(e) >= 2 ? e.Map("baseColor") : null;
            MaterialsFile.Extra decal = glass ? e.ExtraOf("decal") : null;
            if (decal != null) dif = decal.Map;
            Layer(ctx, mat, tag, folder, dif, "_MainTex", "_MainUV");
            SetF(mat, "_UseMainTex", dif != null ? 1f : 0f);
            SetColor(mat, "_LitDiffuse", new Color(0.5f, 0.5f, 0.5f, 0.5f));
            SetF(mat, "_LitFadeDist", (float)(ctx.UnityScale / 0.000326));   // the PS's 1 - viewZ x 0.000326
            SetF(mat, "_SunScale", 1f);
            if (lit && dif == null)
                ctx.Warnings.Add(tag + ": fx-distort-lit without its diffuse (GW2 composites it at runtime): a neutral grey stands in");
            if (glass && decal == null)
                ctx.Warnings.Add(tag + ": " + e.Profile + " without its decal: drawn as clear refracting glass");

            // Refracting glass and water (49659, 63923: _Glass 1; 57026: _Glass 2).
            SetF(mat, "_Glass", glass ? 1f : water ? 2f : 0f);
            if (water)
            {
                // speccp: rgb a gamma-space colour (x 2 via unity_ColorSpaceDouble), w the exponent.
                bool lits = e.Amat == 71900 || e.Amat == 595536;   // literals
                double sd = lits ? 0.498039 : 0.0;
                string sp = e.Amat == 2298448 ? "specpow" : "speccp";
                SetColor(mat, "_GlassSpec", new Color((float)e.Const(sp, 0, sd), (float)e.Const(sp, 1, sd),
                                                      (float)e.Const(sp, 2, sd), 1f));
                SetF(mat, "_GlassSpecPower", (float)e.Const(sp, 3, lits ? 128.0 : 256.0));
                SetF(mat, "_GlassSpecDouble", 1f);
            }
            else
            {
                SetColor(mat, "_GlassSpec", Color.white);   // 630598, 49659, 63923: shSunColor x pow(N.H, 256)
                SetF(mat, "_GlassSpecPower", 256f);
                SetF(mat, "_GlassSpecDouble", 0f);
            }
            SetF(mat, "_ReflectionStrength", 1f);
            SetF(mat, "_LightVolumes", 1f);
            if (IsRiver(e))
            {
                SetF(mat, "_Glass", 3f);
                MaterialsFile.MapRef rn = e.Map("normal");
                MaterialsFile.Extra ra = e.ExtraOf("addnormal");
                Layer(ctx, mat, tag, folder, rn, "_DistortTex", "_DistortUV");
                SetF(mat, "_DistortIsNormal", rn != null ? 1f : 0f);
                Layer(ctx, mat, tag, folder, ra != null ? ra.Map : null, "_DistortTex2", "_DistortUV2");
                SetF(mat, "_DistortTex2IsNormal", 0f);   // x-addnormal ships raw
                SetVec(mat, "_RiverCol", new Vector4((float)e.Const("watcol", 0, 0.5), (float)e.Const("watcol", 1, 0.5),
                                                     (float)e.Const("watcol", 2, 0.5), (float)e.Const("watcol", 3, 0.78)));
                SetVec(mat, "_RiverParams", new Vector4((float)(0.05 * e.Const("dispow", 0, 0.5)), (float)e.Const("refpow", 0, 0.1),
                                                        (float)e.Const("shadpow", 0, 0.5), 0f));
                SetVec(mat, "_RiverUV", new Vector4((float)e.Const("scalea", 0, e.Const("scale", 0, 1.0)), (float)e.Const("scaleb", 0, 1.0), 0f, 0f));
                SetVec(mat, "_RiverMove", new Vector4((float)(0.04 * e.Const("moveuvs", 0, 0)), (float)(0.04 * e.Const("moveuvs", 1, 0)),
                                                      (float)(0.04 * e.Const("moveuvs", 2, 0)), (float)(0.04 * e.Const("moveuvs", 3, 0))));
                SetF(mat, "_DepDist", (float)(e.Const("depdist", 0, 64.0) * ctx.UnityScale));
                SetColor(mat, "_GlassSpec", new Color((float)e.Const("speccp", 0, 0.5), (float)e.Const("speccp", 1, 0.5), (float)e.Const("speccp", 2, 0.5), 1f));
                SetF(mat, "_GlassSpecPower", (float)e.Const("speccp", 3, 128.0));
                SetF(mat, "_Cutoff", 0.004f);
                SetF(mat, "_SrcBlend", (float)BlendMode.SrcAlpha);
                SetF(mat, "_DstBlend", (float)BlendMode.OneMinusSrcAlpha);
                SetF(mat, "_ZWrite", 0f);
            }
            if (e.Amat == 2478051)
            {
                // mode 7: backb / backa in the lit-only colours (gamma: the shader undoes Unity's conversion), columns / rows in their w
                SetColor(mat, "_LitDiffuse", new Color((float)e.Const("backb", 0, 0), (float)e.Const("backb", 1, 0), (float)e.Const("backb", 2, 0), (float)e.Const("uvmvspd", 0, 1)));
                SetColor(mat, "_GlassSpec", new Color((float)e.Const("backa", 0, e.Const("back", 0, 0)), (float)e.Const("backa", 1, e.Const("back", 1, 0)),
                                                      (float)e.Const("backa", 2, e.Const("back", 2, 0)), (float)e.Const("uvmvspd", 1, 1)));
            }

            var anim = new Vector4[4];
            foreach (MaterialsFile.TexTransform t in e.TexTransforms)
                if (t.Uv >= 0 && t.Uv < 4)
                    anim[t.Uv] = new Vector4((float)t.Scroll[0], (float)-t.Scroll[1], (float)-t.Rotate, 0f);
            for (int k = 0; k < 4; ++k) SetVec(mat, "_UVAnim" + k, anim[k]);
            // A flat placeholder layer (layerConstants) is no offset, as in the game: nothing to say.
            if (dm == null && !IsRiver(e) && e.Amat != 665594 && e.Amat != 54247 && e.Amat != 50670 && e.Amat != 1728689 && e.Amat != 2478051 && e.Amat != 3331595 && e.Amat != 2478083 &&
                GrabTintMode(e) == 0 && !e.LayerConstants.ContainsKey("distort") && !e.LayerConstants.ContainsKey("adddistort") &&
                !e.LayerConstants.ContainsKey("normal"))
                ctx.Warnings.Add(tag + ": " + e.Profile + " without its distortion map: the scene shows through undistorted");
            if (e.Amat == 3331595 || e.Amat == 3567191)   // 3567191 (census batch 08): front := back colours, x the dye colour (the dye not ported)
            {
                // ps 12 / vs 0 read 2026-11-06 (ports_census_B.md): GW2's motion-vector flipbook refraction, _FlowRamp mode 10. It borrows
                // _Tint / _LitDiffuse / _GlassSpec / _UVAnim1..3 / _SunScale, which no particle refraction reads otherwise; hence after the tail.
                Layer(ctx, mat, tag, folder, e.ExtraOf("motionvector")?.Map, "_DistortTex", "_DistortUV");
                Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", "_MainUV");
                Layer(ctx, mat, tag, folder, e.ExtraOf("normal")?.Map, "_MaskTex", "_MaskUV");
                Layer(ctx, mat, tag, folder, e.ExtraOf("radiation")?.Map, "_RampTex", null);
                Layer(ctx, mat, tag, folder, e.Cubemaps.Count > 0 ? e.Cubemaps[0].Map : null, "_EnvCube", null);
                foreach (string p in new[] { "_DistortUV", "_MainUV", "_MaskUV", "_DistortIsNormal", "_UseMap2", "_UseMainTex", "_UseRamp", "_UseLit",
                                             "_Glass", "_GrabTint", "_DistortBias", "_DepthReject", "_MaskOffset", "_UseVertexColor", "_TintTex", "_AlphaSource" })
                    SetF(mat, p, 0f);
                Vector4 Q(string n, string alt) => Vec2Name(e, n, alt, Vector4.zero);
                float K(string n) => (float)e.Const(n, 0, 0);
                Vector4 mv = Q("uvmvspd", "uvmvspd"), fb = Q("frontb", "frontb"), fa = Q("frnta", "frnt"), bb = Q("backb", "backb"),
                        ba = Q("backa", "back"), bl = Q("backlit", "backlit"), sc = Q("spccolr", "spccolr"), dt = Q("dsttint", "dsttint"), mu = Q("macrouv", "macrouv");
                float mm = (float)(e.Const("macrmul", 0, 1) / ctx.UnityScale);                 // GW2 units -> Unity units
                SetVec(mat, "_FlowRamp", new Vector4(10f, mv.x, mv.y, mv.z));
                SetColor(mat, "_Tint", new Color(fb.x, fb.y, fb.z, K("normstr")));           // gamma rgb (the shader undoes Unity's conversion)
                SetColor(mat, "_LitDiffuse", new Color(fa.x, fa.y, fa.z, K("txdstrt")));
                SetColor(mat, "_GlassSpec", new Color(sc.x, sc.y, sc.z, K("dstblnd")));
                SetVec(mat, "_CubeCol", new Vector4(bb.x, bb.y, bb.z, dt.x));
                SetVec(mat, "_StepCol", new Vector4(ba.x, ba.y, ba.z, dt.y));
                SetVec(mat, "_UVAnim1", new Vector4(bl.x, bl.y, bl.z, dt.z));
                SetVec(mat, "_UVAnim2", Vec2Name(e, "bckrnge", "bckrnge", new Vector4(-0.9f, -1, -1, 1)));
                SetVec(mat, "_UVAnim3", new Vector4(mu.x * mm, mu.y * mm, mu.z, mu.w));
                SetF(mat, "_Distort", K("dstnrm"));
                SetF(mat, "_SunScale", K("spcnrm"));
                SetF(mat, "_SrcBlend", (float)BlendMode.SrcAlpha);
                SetF(mat, "_DstBlend", (float)BlendMode.OneMinusSrcAlpha);
                SetF(mat, "_ZWrite", 0f);
                SetF(mat, "_Cutoff", 1f / 255f);
                SetF(mat, "_SoftFade", 1f);
                SetF(mat, "_DepDist", (float)(e.Const("depfade", 0, 17.0) * ctx.UnityScale));
            }
            if (e.Amat == 2478083)
            {
                // ps 12 / vs 0 read 2026-11-06 (ports_census_B.md): Distort mode 11; baseColor = a normal, the mask, eyevect in _UVAnim1
                Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_DistortTex", "_DistortUV");
                Layer(ctx, mat, tag, folder, e.ExtraOf("mask")?.Map, "_MaskTex", "_MaskUV");
                foreach (string p in new[] { "_DistortUV", "_MaskUV", "_DistortIsNormal", "_UseMap2", "_UseMainTex", "_UseRamp", "_UseLit", "_Glass",
                                             "_GrabTint", "_DistortBias", "_DepthReject", "_MaskOffset", "_UseVertexColor", "_TintTex", "_AlphaSource" })
                    SetF(mat, p, 0f);
                SetVec(mat, "_FlowRamp", new Vector4(11f, (float)e.Const("dispow", 0, 1), (float)(e.Const("distred", 0, 0) / ctx.UnityScale), 0f));
                SetF(mat, "_Distort", (float)e.Const("distort", 0, 0));
                SetVec(mat, "_CubeCol", Vec2Name(e, "falloff", "falloff", new Vector4(0, 1, 0, 1)));
                Vector4 et = Vec2Name(e, "edgetin", "edgetin", Vector4.zero);
                SetVec(mat, "_StepCol", new Vector4(et.x, et.y, et.z, 0f));                   // gamma, raw
                Vector4 ev = Vec2Name(e, "eyevect", "eyevect", new Vector4(0, 0, 1, 0));
                SetVec(mat, "_UVAnim1", new Vector4(ev.x, ev.y, ev.z, 0f));
                SetF(mat, "_SrcBlend", (float)BlendMode.SrcAlpha);
                SetF(mat, "_DstBlend", (float)BlendMode.OneMinusSrcAlpha);
                SetF(mat, "_ZWrite", 0f);
                SetF(mat, "_Cutoff", 1f / 255f);
                SetF(mat, "_SoftFade", 1f);
                SetF(mat, "_DepDist", (float)(e.Const("depfade", 0, 17.0) * ctx.UnityScale));
            }
            if (e.Amat == 3331294 || e.Amat == 740032 || e.Amat == 2247968)
            {
                // census D / E / F (2026-11-06): particle modes 18 / 22 / 26 set every switch they read themselves
                foreach (string p in new[] { "_DistortUV", "_MaskUV", "_DistortIsNormal", "_UseMap2", "_UseMainTex", "_UseRamp", "_UseLit", "_Glass",
                                             "_GrabTint", "_DistortBias", "_DepthReject", "_MaskOffset", "_UseVertexColor", "_TintTex", "_AlphaSource",
                                             "_ViewReflect", "_StepVertexAlpha" })
                    SetF(mat, p, 0f);
                SetColor(mat, "_Tint", Color.white);
            }
            if (e.Amat == 3331294)
            {
                // ps 28 / vs 0 read 2026-11-06 (ports_census_D.md, mode 18): opaque, cut at 0.5; t0 baseColor -> _MainTex, t1 maps.normal (the
                // motion vectors) -> _DistortTex; t14 + LightBuffer: the grab x _LightBufferScale (UNPROVEN: it may be GW2's light buffer)
                SetF(mat, "_SrcBlend", (float)BlendMode.One);
                SetF(mat, "_DstBlend", (float)BlendMode.Zero);
                SetF(mat, "_ZWrite", 1f);
                Layer(ctx, mat, tag, folder, e.Map("normal"), "_DistortTex", "_DistortUV");
                SetF(mat, "_DistortUV", 0f);                        // after Layer, which sets it from the map's UV
                Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
                SetF(mat, "_LightBufferScale", 1f);                 // LightBuffer.y (UNPROVEN: 1, as the grab-tint modes)
                SetF(mat, "_SoftFade", 0f);
                SetF(mat, "_Cutoff", 0.5f);                         // the shader's literal
                Vector4 mv = Vec2Name(e, "uvmvspd", "uvmvspd", new Vector4(1, 1, 0, 0));
                SetVec(mat, "_FlowRamp", new Vector4(18f, mv.x, mv.y, mv.z));
                SetVec(mat, "_CubeCol", new Vector4((float)e.Const("loops", 0, 1), (float)e.Const("emissiv", 0, 0), 0, 0));
                Vector4 tn = Vec2Name(e, "tint", "tint", Vector4.one);
                SetColor(mat, "_Tint", new Color(tn.x, tn.y, tn.z, 1));   // gamma; the shader undoes Unity's conversion
                if (System.Math.Abs(e.Const("fogamt", 0, 1) - 1) > 1e-3) ctx.Warnings.Add(tag + ": 3331294 fogamt != 1: GW2's scaled fog not ported");
            }
            if (e.Amat == 740032)
            {
                // ps 31 / vs 3 read 2026-11-06 (ports_census_E.md, mode 22): off = (distort.rg x 2 - 1) distort x (-viewDir.xy) x sat(1 - NDC z)
                // disdis; colour grab x 2 vc.rgb; alpha mask.R x vc.a x the soft fade over depdist, discard below AlphaRef
                const double Gw2NearPlane = 5.0;                                          // GW2 units, UNPROVEN (not in the dumps)
                SetF(mat, "_SrcBlend", (float)BlendMode.SrcAlpha);
                SetF(mat, "_DstBlend", (float)BlendMode.OneMinusSrcAlpha);
                SetF(mat, "_ZWrite", 0f);
                SetF(mat, "_Distort", (float)e.Const("distort", 0, 0));
                SetVec(mat, "_FlowRamp", new Vector4(22f, (float)e.Const("disdis", 0, 1), (float)(Gw2NearPlane * ctx.UnityScale), 0f));
                SetF(mat, "_Cutoff", 1f / 255f);
                SetF(mat, "_SoftFade", 1f);
                SetF(mat, "_DepDist", (float)(e.Const("depdist", 0, 17.0) * ctx.UnityScale));
            }
            if (e.Amat == 2247968)
            {
                // ps 12 / vs 0 read 2026-11-06 (ports_census_F.md, mode 26): the distort extra (raw RG) and the mask, both at uv0
                Layer(ctx, mat, tag, folder, e.ExtraOf("distort")?.Map, "_DistortTex", "_DistortUV");
                Layer(ctx, mat, tag, folder, e.ExtraOf("mask")?.Map, "_MaskTex", "_MaskUV");
                SetF(mat, "_DistortUV", 0f);
                SetF(mat, "_MaskUV", 0f);
                SetVec(mat, "_FlowRamp", new Vector4(26f, (float)e.Const("dispow", 0, 1), (float)e.Const("fdpwr", 0, 1), 0f));
                SetF(mat, "_Distort", (float)e.Const("distort", 0, 0));
                SetF(mat, "_SrcBlend", (float)BlendMode.SrcAlpha);
                SetF(mat, "_DstBlend", (float)BlendMode.OneMinusSrcAlpha);
                SetF(mat, "_ZWrite", 0f);
                SetF(mat, "_Cutoff", 1f / 255f);
                SetF(mat, "_SoftFade", 1f);
                SetF(mat, "_DepDist", (float)(e.Const("depfade", 0, 17.0) * ctx.UnityScale));
            }
            CensusR3Distort(ctx, mat, tag, folder, e);   // census r3 (CastlemistCensusR3.cs): batch 21's deltas, _R3DMode
            CensusR2Distort(ctx, mat, tag, folder, e);   // census round r2 (CastlemistCensusR2.cs)
            mat.enableInstancing = true;
            EditorUtility.SetDirty(mat);
            ctx.Built++;
            return mat;
        }

        /// A parallax-layer material on Castlemist/GW2 in either shader mode (Poiyomi cannot draw it).
        public static Material BuildParallax(MaterialContext ctx, MaterialsFile.MaterialEntry e, string modelFolder, string assetPath)
        {
            return BuildGW2(ctx, ctx.ParallaxShader, e, modelFolder, false, null, assetPath);
        }

        /// A void material (IsVoid) on Castlemist/GW2, whatever the import's shader mode.
        public static Material BuildVoid(MaterialContext ctx, MaterialsFile.MaterialEntry e, string modelFolder, string assetPath)
        {
            return BuildGW2(ctx, ctx.ParallaxShader, e, modelFolder, false, null, assetPath);
        }

        /// One material on Castlemist/GW2 (`shader`).
        static Material BuildGW2(MaterialContext ctx, Shader shader, MaterialsFile.MaterialEntry e, string modelFolder,
                                 bool darkDecal, WorldManifest.UvScroll scroll, string assetPath)
        {
            string tag = Path.GetFileName(modelFolder) + "/" + e.Name;
            CensusProfileOverride(e);   // census 2026-11-07: AMATs read as variants of a profiled shader take its profile path
            CensusR2Prepare(e);         // census round r2: identical / settings-only twins drawn as the read AMAT
            int mode = darkDecal ? PoiyomiMaterials.Fade : e.Mode;
            Material mat = PoiyomiMaterials.GetOrCreate(shader, assetPath);
            ResetBlocks(mat);
            ApplyPreset(mat, mode);
            if (!darkDecal && !e.Exact && e.Blend != null) ApplyRawBlend(mat, e.Blend);
            SetF(mat, "_Cull", e.Cull == "Off" ? (float)CullMode.Off : (float)CullMode.Back);
            mat.renderQueue = ctx.QueueFor(mode) + e.RenderQueueOffset;
            SetF(mat, "_AlphaPremultiply", mode == PoiyomiMaterials.Transparent ? 1f : 0f);
            if (mode == PoiyomiMaterials.Cutout || mode == PoiyomiMaterials.TransClipping)
            {
                SetF(mat, "_AlphaTest", 1f);
                SetF(mat, "_Cutoff", (float)e.AlphaCutoff);
            }
            SetF(mat, "_UV1FromUV4", ctx.Uv1InUv4 ? 1f : 0f);
            // GW2's effect blends (Additive .. 2x Multiplicative) and unlit shaders apply no lighting.
            SetF(mat, "_Unlit", e.Unlit || PoiyomiMaterials.ParticleLike(mode, false) ? 1f : 0f);
            SetF(mat, "_AdditiveFog", AddsLight(mode) ? 1f : 0f);
            var unmapped = new List<string>();

            if (IsParallax(e)) Parallax(ctx, mat, tag, modelFolder, e);
            else
            {
                Surface(ctx, mat, tag, modelFolder, e);
                LitCoreRim(ctx, mat, tag, modelFolder, e);
                PerturbedGlow(ctx, mat, tag, modelFolder, e);
                WindowGlow(ctx, mat, tag, modelFolder, e);
                DiffuseScaleTint(mat, e);
                // 57644 (ps 71 read 2026-11-18; Janthir Syntri's ivy / leaf clumps 3193343, 81851, 81956, 82234): albedo = leaves x
                // mod (uv1) x 2 x v5.rgb x 2, where v5 is a runtime tint (the mesh's COLOR_0 is black), presumably the ground colour
                // under the plant (grvegp). Drawn grey without it. Stand-in: a fixed ivy green (UNPROVEN, castlemist's pick) in
                // _Color = 2 x tint (gamma). The subsurface ramp (t3) x the sun wrap and the |N.V|^angler clip are not mapped.
                if (e.Amat == 57644) SetColor(mat, "_Color", IvyTint);
                Decal(ctx, mat, tag, modelFolder, e);
                Singletons(ctx, mat, tag, modelFolder, e);
                if (IsVoid(e)) Void(ctx, mat, tag, modelFolder, e);
                FxShaping(ctx, mat, tag, modelFolder, e, mode);
                VertexColourFx(ctx, mat, tag, modelFolder, e);
                MultiplyAndCubeFx(ctx, mat, tag, modelFolder, e);
                MeshFx(ctx, mat, tag, modelFolder, e);
                LanternFx(mat, e);
                LabyrinthFx(ctx, mat, tag, modelFolder, e);
                UvAnimRest(mat, e);
                ClothWave(ctx, mat, e);
                Vegetation(ctx, mat, e);
                if (IsCensusR3(e)) CensusR3Mesh(ctx, mat, tag, modelFolder, e);   // census r3 (CastlemistCensusR3.cs)
                else if (IsCensusVolDecal(e)) CensusVolDecal(ctx, mat, tag, modelFolder, e);   // census 2026-11-07 (CastlemistCensus.cs)
                else if (IsCensusFx(e)) CensusFx(ctx, mat, tag, modelFolder, e);
                else if (IsCensusR8Fx(e)) CensusR8Fx(ctx, mat, tag, modelFolder, e);   // census r8 (CastlemistCensusR8.cs)
                else if (IsCensusR2Fx(e)) CensusR2Fx(ctx, mat, tag, modelFolder, e);   // census round r2 (CastlemistCensusR2.cs)
                else if (e.Profile == "prop-interior") Interior(ctx, mat, tag, modelFolder, e);
                else if (e.Profile == "prop-burn") Burn(ctx, mat, tag, modelFolder, e);
                else if (FresnelMode(e) == 3) Fresnel(ctx, mat, tag, modelFolder, e);   // 574526: profiled fx-perturb-mod-glow
                else if (e.Profile == "fx-ramp-glow" || e.Profile == "fx-perturb-mod-glow" || e.Amat == 2592234 || e.Amat == 3121612)   // census batch 03: = 1998356 (+ fogamt)
                    RampGlow(ctx, mat, tag, modelFolder, e);
                else if (e.Profile == "fx-fire" || IsFireEdge(e) || IsQuickFire(e) || e.Amat == 2038109 || e.Amat == 1840308) Fire(ctx, mat, tag, modelFolder, e);   // 2038109 (census batch 06): = 740364 x ModelColor (white)
                else if (FlowStepMode(e) >= 0) FlowStep(ctx, mat, tag, modelFolder, e);
                else if (IsRipple(e)) Ripple(ctx, mat, tag, modelFolder, e);
                else if (IsModxCut(e)) ModxCut(ctx, mat, tag, modelFolder, e);
                else if (IsFlowEdge(e)) FlowEdge(ctx, mat, tag, modelFolder, e);
                else if (IsIsect(e)) Isect(ctx, mat, tag, modelFolder, e);
                else if (IsVolDecal(e)) VolDecal(ctx, mat, tag, modelFolder, e);
                else if (e.Amat == 1764285 || e.Amat == 48765 || e.Amat == 48841 || e.Amat == 53350 || e.Amat == 1764438 || IsVdAlpha(e)) VolDecalVariant(ctx, mat, tag, modelFolder, e);
                else if (VolDecalMode(e) > 0) VolDecalNew(ctx, mat, tag, modelFolder, e);
                else if (IsStepPremul(e)) StepPremul(ctx, mat, tag, modelFolder, e);
                else if (IsLitSheen(e)) LitSheen(ctx, mat, tag, modelFolder, e);
                else if (IsProjFlow(e)) ProjFlow(ctx, mat, tag, modelFolder, e);
                else if (e.Amat == 57320 || IsGhost(e) || IsRepRim(e)) Rim(ctx, mat, tag, modelFolder, e);
                else if (IsStepMask(e) || CensusStepMask.ContainsKey(e.Amat)) StepMask(ctx, mat, tag, modelFolder, e);
                else if (IsScreenFire(e)) ScreenFire(ctx, mat, tag, modelFolder, e);
                else if (IsTunnel(e)) Tunnel(ctx, mat, tag, modelFolder, e);
                else if (FresnelMode(e) >= 0) Fresnel(ctx, mat, tag, modelFolder, e);
                else if (IsScrollLayer(e)) ScrollLayer(ctx, mat, tag, modelFolder, e);
                else if (IsBlendScroll(e)) BlendScroll(ctx, mat, tag, modelFolder, e);
                else if (IsShieldDome(e)) ShieldDome(ctx, mat, tag, modelFolder, e);
                else if (IsSwirlMesh(e)) SwirlMesh(ctx, mat, tag, modelFolder, e);
                SetTweaks(ctx, mat, tag, modelFolder, e);
                CensusMeshTweaks(ctx, mat, tag, modelFolder, e);   // census 2026-11-07: options on the existing blocks
                CensusR3MeshTweaks(ctx, mat, tag, modelFolder, e);   // census r3
                CensusR4Tweaks(ctx, mat, tag, modelFolder, e);     // census r4 (batches 26-31): dye forms, ripple-on-lit (CastlemistCensusR4.cs)
                CensusR5MeshTweaks(ctx, mat, tag, modelFolder, e);   // census round r5 (CastlemistCensusR5.cs)
                CensusR8MeshTweaks(ctx, mat, tag, modelFolder, e);   // census r8
                CensusR2MeshTweaks(ctx, mat, tag, modelFolder, e);   // census round r2
            }
            CensusR6Material(ctx, mat, tag, modelFolder, e);   // census r6 (CastlemistCensusR6.cs)
            // 2026-11-05: the blocks ported from a GW2 pixel shader write its output as is (rgb, alpha) and need
            // its blend; an "exact" preset can differ (Additive is One / One where GW2 has SrcAlpha / One:
            // Stalwart Stand's rune and Valiant Bulwark's dome drew unscaled by their alpha).
            if (!darkDecal && e.Blend != null)
                foreach (string f in Gw2PortedBlocks)
                    if (On(mat, f)) { ApplyRawBlend(mat, e.Blend); break; }

            // Every texTransform animates its UV set (the game's TexTransform<n>); an export before
            // texTransforms has only the manifest's uvScroll of the base colour's set.
            var anim = new Vector4[5];
            foreach (MaterialsFile.TexTransform t in e.TexTransforms)
                if (t.Uv >= 0 && t.Uv < 5)
                    anim[t.Uv] = new Vector4((float)t.Scroll[0], (float)-t.Scroll[1], (float)-t.Rotate, 0f);
            if (e.TexTransforms.Count == 0 && scroll != null && scroll.UvIndex >= 0 && scroll.UvIndex < 4)
                anim[scroll.UvIndex] = new Vector4((float)scroll.U, (float)-scroll.V, 0f, 0f);
            BaseScroll(mat, e, anim);
            for (int k = 0; k < 5; ++k) SetVec(mat, "_UVAnim" + k, anim[k]);

            // A distortion map that is a perturb layer is read through _PerturbTex; a decal through the
            // interior block's decal mode.
            // 2026-10-25: a perturb layer no block took, with the material's difptrb, offsets the base
            // colour's UV (as 500475 / 43833; 1011602's fires, 23496, drew unperturbed).
            if (e.Map("distortion") != null && !mat.GetTexture("_PerturbTex") && e.Gw2.ContainsKey("difptrb"))
            {
                Layer(ctx, mat, tag, modelFolder, e.Map("distortion"), "_PerturbTex", "_PerturbUV");
                SetF(mat, "_PerturbSigned", 1f);
                SetF(mat, "_BasePtrb", (float)e.Const("difptrb", 0, 0.0));
            }
            if (e.Map("distortion") != null && !mat.GetTexture("_PerturbTex")) unmapped.Add("distortion");
            // the game's own sum of its colour textures, in place of the decal, mod and projector blocks (CastlemistColorLayers.cs)
            bool layered = ColorLayers(ctx, mat, tag, modelFolder, e);
            bool decalUsed = layered || On(mat, "_UseInterior") && mat.GetFloat("_InteriorMode") > 1.5f;
            if (e.Map("decal") != null && !decalUsed) unmapped.Add("decal");
            if (e.Map("decalMask") != null && !decalUsed) unmapped.Add("decalMask");
            if (!IsParallax(e) && e.Map("alphaMask") != null) unmapped.Add("alphaMask");
            if (e.HasRim) unmapped.Add("rim");
            if (e.HasProjector && !layered && !On(mat, "_R6Proj")) unmapped.Add("projector");   // census r6 draws it (_R6Proj)
            if (unmapped.Count > 0)
                ctx.Warnings.Add(tag + ": not mapped by the castlemist shaders: " + string.Join(", ", unmapped));

            mat.enableInstancing = true;  // spec D6 step 7
            EditorUtility.SetDirty(mat);
            ctx.Built++;
            return mat;
        }

        /// The name GW2 gave the mod fade uniform of @p e (fademod and its spellings, census 2026-11-07), or null.
        static string FadeModName(MaterialsFile.MaterialEntry e)
        {
            foreach (string n in new[] { "fademod", "modfade", "fadmod", "modfadb", "modbfde" })
                if (e.Gw2Vectors.ContainsKey(n)) return n;
            return null;
        }

        /// The lit surface blocks: colour, normal, packed, tints, mod, emission.
        static void Surface(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", "_MainTexUV");

            MaterialsFile.MapRef n = e.Map("normal");
            if (n != null)
            {
                Layer(ctx, mat, tag, folder, n, "_BumpMap", "_BumpMapUV");
                SetF(mat, "_BumpScale", 1f);
                SetF(mat, "_UseNormalMap", 1f);
            }
            MaterialsFile.MapRef packed = e.Map("packed");
            if (packed != null)
            {
                Layer(ctx, mat, tag, folder, packed, "_PackedMap", "_PackedMapUV");
                // 2026-11-10 (the user: Magical Nature Grove's floating rocks 3429816 "completely black"): GW2's `conduct`
                // tints the specular / reflection toward the albedo (0.5 + conduct (0.6 albedo - 0.3)) and never darkens
                // the diffuse; as Unity metal (packed R) it blacked lit props with no reflection to show. Exports
                // that still put it in packed R are read as not metal.
                SetF(mat, "_Metallic", packed.MetalSource == "conduct" ? 0f : 1f);
                // 2026-10-27: GW2's specular is Blinn-Phong at speccp.w (32 on most props): a broad, soft
                // highlight. Smoothness 1 made it a mirror-sharp one, and every edge of a coarse shine
                // mask (69887's rocks, 506458) showed under the sun as blocks. Unity's mapping of a
                // Blinn exponent: alpha = sqrt(2 / (p + 2)), smoothness = 1 - sqrt(alpha).
                SetF(mat, "_Glossiness", GlossFromPower(e));
                SetF(mat, "_UsePacked", 1f);
            }
            SetColor(mat, "_ReflectionTint", e.ReflectionTint != null ? Rgb(e.ReflectionTint) : Color.white);
            SetColor(mat, "_SpecularTint", e.SpecularTint != null ? Rgb(e.SpecularTint) : Color.white);

            MaterialsFile.Extra mod = e.Extras.Find(x => x.Use == "detail-multiply2x");
            if (mod != null)
            {
                Layer(ctx, mat, tag, folder, mod.Map, "_DetailMod", "_DetailModUV");
                SetF(mat, "_DetailModStrength", 1f);
                SetF(mat, "_UseDetailMod", 1f);
            }
            // 2026-11-06: the fademod / modxcol family (GW2 57859, ps read: the Sylvari plant gadgets, Seed Turret 60100):
            // c = diffuse; c += fademod.x (2 c mod - c) (mod: the "mod" map at uv1); c x= 2 modxcol.rgb, then lit.
            // The default profile dropped both: the turret's leaves drew red where modxcol (0.20, 0.62, 0.26) makes the
            // game's dark green.
            // 2026-11-07 (census batches 05 / 23 / 39): the same uniform under other names (modfade 59979, fadmod, modfadb, modbfde)
            string fmName = FadeModName(e);
            if (fmName != null && (e.Gw2Vectors.ContainsKey("modxcol") || CensusR3FadeModNoModx.Contains(e.Amat)))   // census r3: batch 23's rows without modxcol
            {
                MaterialsFile.Extra fm = mod ?? e.ExtraOf("mod");
                if (fm != null && mod == null)
                {
                    Layer(ctx, mat, tag, folder, fm.Map, "_DetailMod", "_DetailModUV");
                    SetF(mat, "_UseDetailMod", 1f);
                }
                if (fm != null) SetF(mat, "_DetailModStrength", (float)e.Const(fmName, 0, 1.0));
                Color baseC = mat.HasProperty("_Color") ? mat.GetColor("_Color") : Color.white;
                SetColor(mat, "_Color", new Color(baseC.r * (float)(2 * e.Const("modxcol", 0, 0.5)), baseC.g * (float)(2 * e.Const("modxcol", 1, 0.5)),
                                                  baseC.b * (float)(2 * e.Const("modxcol", 2, 0.5)), baseC.a));
            }

            MaterialsFile.MapRef emap = e.Map("emissionMap"), emask = e.Map("emissionMask");
            if (emap == null && emask == null) emap = e.Map("emissionBaked");
            if (e.HasEmission || emap != null || emask != null)
            {
                Color c = e.HasEmission ? Rgb(e.EmissionColor) : Color.white;
                float strength = e.HasEmission ? (float)e.EmissionStrength : 1f;
                if (strength <= 0f) strength = 1f;
                Layer(ctx, mat, tag, folder, emap, "_EmissionMap", "_EmissionMapUV");
                Layer(ctx, mat, tag, folder, emask, "_EmissionMask", "_EmissionMaskUV");
                SetF(mat, "_EmissionMaskChannel", 0f);
                SetColor(mat, "_EmissionColor", c);
                SetF(mat, "_EmissionStrength", strength);
                SetF(mat, "_UseEmission", 1f);
            }
        }

        /// The parallax block (the GW2 formula is in GW2Core.cginc's header): the parallax layer
        /// (BaseColor), the uv-offset "diffuse", the mask (AlphaMask), the "mskptrb" perturb and the
        /// "ramp" (extras), and the GW2 constants.
        static void Parallax(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_UseParallax", 1f);
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_ParallaxTex", "_ParallaxUV");
            MaterialsFile.Extra x = e.ExtraOf("diffuse");
            Layer(ctx, mat, tag, folder, x != null ? x.Map : null, "_OffsetTex", "_OffsetUV");
            MaterialsFile.MapRef mask = e.Map("alphaMask");
            Layer(ctx, mat, tag, folder, mask, "_MaskTex", "_MaskUV");
            SetF(mat, "_UseMask", mask != null ? 1f : 0f);
            x = e.ExtraOf("mskptrb");
            Layer(ctx, mat, tag, folder, x != null ? x.Map : null, "_PerturbTex", "_PerturbUV");
            x = e.ExtraOf("ramp");
            Layer(ctx, mat, tag, folder, x != null ? x.Map : null, "_RampTex", null);
            SetF(mat, "_UseRamp", x != null ? 1f : 0f);

            SetF(mat, "_ParaPer", (float)e.Const("paraper", 0, 0.0));
            SetF(mat, "_ParDist", (float)e.Const("pardist", 0, 0.0));
            // 842652 offsets the mask by mskptrb x cutptrb (note section 8.2); 1507908 by mskptrb.
            SetF(mat, "_MskPtrb", (float)(e.Const("mskptrb", 0, 0.0) * e.Const("cutptrb", 0, 1.0)));
            bool step = e.Gw2.ContainsKey("stepmin") || e.Gw2Vectors.ContainsKey("stepmin");
            SetF(mat, "_UseStep", step ? 1f : 0f);
            SetF(mat, "_StepMin", (float)e.Const("stepmin", 0, 0.75));
            SetVec(mat, "_StepCol", new Vector4((float)e.Const("stepcol", 0, 1.0), (float)e.Const("stepcol", 1, 1.0),
                                                (float)e.Const("stepcol", 2, 1.0), (float)e.Const("stepcol", 3, 1.0)));
            // Without the step: x parfade (1730340) or x diffade (842652).
            SetF(mat, "_AlphaScale", (float)e.Const("parfade", 0, e.Const("diffade", 0, 1.0)));
            SetF(mat, "_DepDist", (float)(e.Const("depdist", 0, 16.0) * ctx.UnityScale));
            SetF(mat, "_Unlit", 1f);   // the game's parallax shaders apply no lighting
            SetF(mat, "_AlphaTest", 1f);   // and discard below AlphaRef (1 / 255)
            SetF(mat, "_Cutoff", 1f / 255f);
        }

        /// The interior block (GW2 prop-interior 3036412; its formula is in GW2Core.cginc's header and
        /// shader_profiles.cpp): the "interior-parallax" layer lerped with the base colour by mask.G,
        /// both perturbed by the signed "perturb" map (difptrb, mskptrb), and the rim (rimcp).
        static void Interior(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            MaterialsFile.Extra layer = e.Extras.Find(x => x.Use == "interior-parallax");
            if (layer == null || !Mask(ctx, mat, tag, folder, e))
            {
                ctx.Warnings.Add(tag + ": prop-interior without its interior layer or mask: drawn as a plain surface");
                return;
            }
            SetF(mat, "_UseInterior", 1f);
            Layer(ctx, mat, tag, folder, layer.Map, "_InteriorTex", "_InteriorUV");
            SetF(mat, "_MaskChannel", 1f);   // mask.G
            MaterialsFile.Extra perturb = e.ExtraOf("perturb");
            Layer(ctx, mat, tag, folder, perturb != null ? perturb.Map : null, "_PerturbTex", "_PerturbUV");
            SetF(mat, "_PerturbSigned", 1f);
            SetF(mat, "_BasePtrb", perturb != null ? (float)e.Const("difptrb", 0, 0.0) : 0f);
            SetF(mat, "_MskPtrb", perturb != null ? (float)e.Const("mskptrb", 0, 0.0) : 0f);
            SetF(mat, "_ParDist", (float)e.Const("pardist", 0, 0.0));
            SetF(mat, "_InteriorNormalShift", 0.01833f);
            // 2314655 steps the mask (stepmin, decfade) and discards cutout.G x opacity < 0.5.
            StepMix(mat, e);
            Cutout(ctx, mat, tag, folder, e, 1f);
            Glow(mat, e);
            if (e.Gw2Vectors.ContainsKey("rimcp"))
            {
                SetF(mat, "_UseRim", 1f);
                SetColor(mat, "_RimColor", new Color((float)e.Const("rimcp", 0, 0), (float)e.Const("rimcp", 1, 0), (float)e.Const("rimcp", 2, 0), 1f));
                SetF(mat, "_RimPower", (float)e.Const("rimcp", 3, 3.0));
            }
        }

        /// GW2 prop-burn (3122105; formula in shader_profiles.cpp): the decal layer mixed in by the
        /// stepped mask.G x decal alpha, the mod by modfade, the cutout.R x opacity holes and the
        /// burncol edge glow; the glow x glofade.
        static void Burn(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            MaterialsFile.Extra decal = e.ExtraOf("decal");
            if (decal != null && Mask(ctx, mat, tag, folder, e))
            {
                SetF(mat, "_UseInterior", 1f);
                SetF(mat, "_InteriorMode", 1f);
                Layer(ctx, mat, tag, folder, decal.Map, "_InteriorTex", "_InteriorUV");
                SetF(mat, "_MaskChannel", 1f);   // mask.G
                SetF(mat, "_ParDist", 0f);
                SetF(mat, "_InteriorNormalShift", 0f);
                StepMix(mat, e);
            }
            if (e.Gw2.ContainsKey("modfade")) SetF(mat, "_DetailModStrength", (float)e.Const("modfade", 0, 1.0));
            Cutout(ctx, mat, tag, folder, e, 0f);
            SetF(mat, "_BurnOffset", (float)e.Const("burnoff", 0, 0.0));
            SetColor(mat, "_BurnColor", new Color((float)e.Const("burncol", 0, 0), (float)e.Const("burncol", 1, 0), (float)e.Const("burncol", 2, 0), 1f));
            Glow(mat, e);
        }

        /// The prop-metalmask lit core's rim (3576633, 3121869; ps 61 read 2026-10-22): sun x rimcp.rgb x
        /// (1 - shine) x (1 - metalmask.G) x (1 - N.V)^(rimcp.w x (1 - shine)).
        /// 2026-11-19 (exhaustive importer WP05): one rule for every lit material that carries rimcp, from its data, not
        /// its AMAT id (it was 3576633 / 3121869 here, the default profile in LabyrinthFx, an id list in census r6 and a
        /// copy in Interior). With a metalmask layer or constant it is the lit core's masked form above; without one, the
        /// plain rim the other copies drew. RimDeny: bodies whose rimcp term is UNPROVEN (envptrb / ssscol, not read).
        static readonly HashSet<long> RimDeny = new HashSet<long> { 53786, 17485, 24666, 106586 };

        static void LitCoreRim(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            if (!(e.Gw2Vectors.ContainsKey("rimcp") || e.Gw2.ContainsKey("rimcp")) || RimDeny.Contains(e.Amat)) return;
            if (mat.HasProperty("_Unlit") && mat.GetFloat("_Unlit") > 0.5f) return;   // effects and unlit shaders: no sun term
            SetF(mat, "_UseRim", 1f);
            SetColor(mat, "_RimColor", new Color((float)e.Const("rimcp", 0, 0), (float)e.Const("rimcp", 1, 0), (float)e.Const("rimcp", 2, 0), 1f));
            SetF(mat, "_RimPower", (float)e.Const("rimcp", 3, 3.0));
            MaterialsFile.Extra mm = e.ExtraOf("metalmask");
            MaterialsFile.Color32Value c;
            if (mm != null)
            {
                SetF(mat, "_RimShineFade", 1f);
                Layer(ctx, mat, tag, folder, mm.Map, "_MaskTex", "_MaskUV");
                SetF(mat, "_MaskChannel", 1f);
                SetF(mat, "_RimUseMask", 1f);
            }
            else if (e.LayerConstants.TryGetValue("metalmask", out c))
            {
                SetF(mat, "_RimShineFade", 1f);
                SetF(mat, "_UseMaskConstant", 1f);
                SetVec(mat, "_MaskConstant", new Vector4((float)c.R, (float)c.G, (float)c.B, (float)c.A));
                SetF(mat, "_MaskChannel", 1f);
                SetF(mat, "_RimUseMask", 1f);
            }
        }

        /// 2026-11-10, GW2's lit windows (AMATs 2593758, 69633, 80855, 79747, 3217936...): the "windowglow"
        /// layer is the window's own picture (panes, leading, warm light) and the base colour only a grey
        /// slab, so a material built without it drew the windows (stained glass) flat grey. It is the
        /// emission at glowday by day; glonite (night) is kept in _GlowNight for GW2DayNight
        /// (DayNight.AddWindowGlows lerps _EmissionColor). Linear values (SetVector), as GW2DayNight writes them.
        /// The x1 scale (no x2 as the glofade glow) is castlemist's choice (UNPROVEN: the window pixel shader is not read).
        static void WindowGlow(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            MaterialsFile.Extra wg = e.ExtraOf("windowglow");
            if (wg == null || wg.Map == null || !mat.HasProperty("_EmissionMap")) return;
            float day = (float)e.Const("glowday", 0, 0.25), night = (float)e.Const("glonite", 0, day);
            Layer(ctx, mat, tag, folder, wg.Map, "_EmissionMap", "_EmissionMapUV");
            Layer(ctx, mat, tag, folder, null, "_EmissionMask", "_EmissionMaskUV");
            SetF(mat, "_EmissionMaskChannel", 0f);
            SetVec(mat, "_EmissionColor", new Vector4(day, day, day, 1f));
            SetF(mat, "_EmissionStrength", 1f);
            SetF(mat, "_UseEmission", 1f);
            SetF(mat, "_GlowDay", day);
            SetF(mat, "_GlowNight", night);
        }

        /// The glow of the lit glow shaders (3123985, 3132741, 3124730; ps 62 read 2026-10-22):
        /// glow(UV + (perturb x 2 - 1) x gloptrb) x glofade x 2, added.
        static void PerturbedGlow(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            // 2026-11-02: legacy-spec too (Mad King Thorn's body, AMAT 498990, ps 96): it left with the exporter's
            // average-of-the-glow colour, (1, 0.38, 0.03) on an orange fire, which dimmed it to red.
            if (!e.Gw2.ContainsKey("glofade") || (e.Profile != "default" && e.Profile != "legacy-spec")) return;
            Glow(mat, e);
            MaterialsFile.Extra perturb = e.ExtraOf("perturb");
            if (perturb == null || !e.Gw2.ContainsKey("gloptrb")) return;
            Layer(ctx, mat, tag, folder, perturb.Map, "_PerturbTex", "_PerturbUV");
            SetF(mat, "_PerturbSigned", 1f);
            SetF(mat, "_EmissionPtrb", (float)e.Const("gloptrb", 0, 0.0));
        }

        /// The export's decal map (prop-decal, subsurface-decal: RGB the decal, A its coverage; note
        /// section 8.4 and 4) lerped over the colour, x maps.decalMask when present; subsurface-decal
        /// offsets the decal by the view x pardist (decalParallax).
        static void Decal(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            if (Bloodstone(ctx, mat, tag, folder, e)) return;
            MaterialsFile.MapRef decal = e.Map("decal");
            // 2026-11-19 (exhaustive importer WP05): any default-profile material whose decal ships as an extra (with a mask or a
            // second decal), not only 3398800: 74575 and 24474 drew the bare base the same way.
            if (decal == null && !On(mat, "_UseInterior") && e.ExtraOf("decal") != null &&
                (e.Amat == 3398800 || (e.Profile == "default" && (e.ExtraOf("mask") != null || e.ExtraOf("decalmask") != null || e.ExtraOf("decalb") != null || e.LayerConstants.ContainsKey("mask")))))
            {
                // 3398800 (ps 46 read 2026-11-18; Janthir Syntri's mossy rocks; its layers ship as extras, so the default route drew the
                // bare rock): c = lerp(diffuse, decal (uv1), saturate(2 decal.a) x mask.R); c = lerp(c, decalb (uv2), saturate(2 decalb.a)
                // x mask.G); c x 2 mod; the shine lerped the same way. The decal normals are not read by this pass.
                MaterialsFile.Extra d1 = e.ExtraOf("decal"), d2 = e.ExtraOf("decalb");
                bool masked = d1 != null && Mask(ctx, mat, tag, folder, e);
                MaterialsFile.Extra xDecalMask = masked ? null : e.ExtraOf("decalmask");
                if (d1 != null && !masked && xDecalMask != null)
                {
                    // a decalmask layer (74575): its R covers the decal, as maps.decalMask does on the decal profiles
                    Layer(ctx, mat, tag, folder, xDecalMask.Map, "_MaskTex", "_MaskUV");
                    masked = true;
                }
                if (!masked) return;
                SetF(mat, "_UseInterior", 1f);
                SetF(mat, "_InteriorMode", 4f);
                SetF(mat, "_InteriorStep", 0f);
                Layer(ctx, mat, tag, folder, d1.Map, "_InteriorTex", "_InteriorUV");
                SetF(mat, "_MaskChannel", 0f);
                SetF(mat, "_ParDist", 0f);
                SetF(mat, "_InteriorNormalShift", 0f);
                MaterialsFile.Extra xAdd = e.ExtraOf("add");
                if (e.Amat == 74575 && xAdd != null)
                {
                    // 74575 (ps 45 read 2026-11-22; Janthir Syntri's trickling waterfalls 79088; the user: "intended to have
                    // trickling, rushing waterfalls"): colour = lerp(diffuse, decal (uv1 + n.xy x 0.003) + add (uv2 x TexTransform2
                    // + n.xy x 0.005), mask.r); gloss = lerp(sat(2 diffuse.a - 1), add.r + mask.r, mask.r), which carries the sun's
                    // specular and the env reflection (x envcp.w). The scrolling add layer is the water; it was not drawn at all.
                    SetF(mat, "_InteriorMode", 6f);
                    SetF(mat, "_InteriorNormalShift", 0.003f);
                    Layer(ctx, mat, tag, folder, xAdd.Map, "_InteriorAddTex", "_InteriorAddUV");
                    SetF(mat, "_InteriorAddShift", 0.005f);
                    SetF(mat, "_InteriorAddRefl", e.Gw2Vectors != null && e.Gw2Vectors.TryGetValue("envcp", out var envcp) && envcp.Length > 3 ? (float)envcp[3] : 0.545f);
                }
                if (d2 != null)
                {
                    Layer(ctx, mat, tag, folder, d2.Map, "_ScreenTex", "_ScreenUV");
                    SetF(mat, "_UseScreenLayer", 1f);
                    SetF(mat, "_ScreenLayerMode", 1f);
                }
                return;
            }
            if (decal == null || On(mat, "_UseInterior")) return;
            SetF(mat, "_UseInterior", 1f);
            // 69887 (map 506592's rocks; ps 52 read 2026-10-23): GW2's own blend, saturate(2a) x mask.R.
            SetF(mat, "_InteriorMode", e.Amat == 69887 ? 3f : 2f);
            SetF(mat, "_InteriorStep", 0f);
            Layer(ctx, mat, tag, folder, decal, "_InteriorTex", "_InteriorUV");
            MaterialsFile.MapRef dm = e.Map("decalMask");
            if (dm != null)
            {
                Layer(ctx, mat, tag, folder, dm, "_MaskTex", "_MaskUV");
                SetF(mat, "_MaskChannel", 0f);
            }
            else
            {
                SetF(mat, "_UseMaskConstant", 1f);
                SetVec(mat, "_MaskConstant", Vector4.one);
                SetF(mat, "_MaskChannel", 0f);
            }
            SetF(mat, "_ParDist", e.Profile == "subsurface-decal" ? (float)e.Const("pardist", 0, 0.0) : 0f);
            SetF(mat, "_InteriorNormalShift", 0f);
        }

        /// 106586 / 519245 (ps 55 read 2026-11-18; Janthir Syntri's bloodstone rocks 1465839...; they were "default" and drew
        /// texture 0, the grey rock, while the game draws the red crystal): c = lerp(crystal (texture 2, the export's "decal") at
        /// UV - view x pardist + n.xy x 0.01833, rock (texture 0, baseColor), mask.G) x 2 mod. Mapped: the crystal on the
        /// parallax layer, the rock as the interior layer by mask.G (_InteriorMode 5; it takes the parallax shift too, the game's
        /// does not), the mod as usual. Not mapped: the 0.01833 normal shift, the env cube x shine x envptrb, the wrapped sheen,
        /// the subsurface layer.
        static bool Bloodstone(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            if (e.Amat != 106586 && e.Amat != 519245) return false;
            MaterialsFile.Extra crystal = e.ExtraOf("decal");
            if (crystal == null || !mat.HasProperty("_ParallaxTex")) return false;
            SetF(mat, "_UseParallax", 1f);
            Layer(ctx, mat, tag, folder, crystal.Map, "_ParallaxTex", "_ParallaxUV");
            mat.SetTextureScale("_ParallaxTex", Vector2.one);
            mat.SetTextureOffset("_ParallaxTex", Vector2.zero);
            SetF(mat, "_ParaPer", 0f);
            SetF(mat, "_ParDist", (float)e.Const("pardist", 0, 0.04));
            MaterialsFile.MapRef rock = e.Map("baseColor");
            if (rock != null && Mask(ctx, mat, tag, folder, e))
            {
                SetF(mat, "_UseInterior", 1f);
                SetF(mat, "_InteriorMode", 5f);
                SetF(mat, "_InteriorStep", 0f);
                Layer(ctx, mat, tag, folder, rock, "_InteriorTex", "_InteriorUV");
                SetF(mat, "_MaskChannel", 1f);   // mask.G
                SetF(mat, "_InteriorNormalShift", 0f);
            }
            return true;
        }

        static bool On(Material m, string p) { return m.HasProperty(p) && m.GetFloat(p) > 0.5f; }

        /// The smoothness of GW2's Blinn-Phong power (speccp.w; 32 when the material has none): 0.51 at 32.
        static float GlossFromPower(MaterialsFile.MaterialEntry e)
        {
            float p = Mathf.Max((float)e.Const("speccp", 3, 32.0), 1f);
            return Mathf.Clamp01(1f - Mathf.Sqrt(Mathf.Sqrt(2f / (p + 2f))));
        }

        /// The Mists vault's one-material shaders (read 2026-10-22):
        ///   3100353 (ps 82): lit; the diffuse and the normal at their UV + (perturb x 2 - 1) x ptrb
        ///     (x perturbmask, a constant 1 here); discard 2 x diffuse.a < 0.5 (a < 0.25).
        ///   1676989 (ps 30): One / InvSrcAlpha; ramp(|N.V|) x diffuse, stepped by step and color.w
        ///     (color.w 0 here: transparent at rest, an animated reveal), x diffade, rgb x color x 2.
        ///   80417 (ps 11): One / InvSrcColor; screen(diffuse, add) x ramp(N.V) rgba x fadeadd x diffade.
        ///   72806 (ps 30, 2026-11-10): One / InvSrcColor; T premultiplied by T.a x diffade.
        static void Singletons(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            if (e.Amat == 3100353)
            {
                MaterialsFile.Extra perturb = e.ExtraOf("perturb");
                if (perturb != null)
                {
                    Layer(ctx, mat, tag, folder, perturb.Map, "_PerturbTex", "_PerturbUV");
                    SetF(mat, "_PerturbSigned", 1f);
                    MaterialsFile.Color32Value pm;
                    double k = e.LayerConstants.TryGetValue("perturbmask", out pm) ? pm.R : 1.0;
                    SetF(mat, "_BasePtrb", (float)(e.Const("ptrb", 0, 0.0) * k));
                    SetF(mat, "_PerturbNormal", 1f);
                }
                SetF(mat, "_AlphaTest", 1f);
                SetF(mat, "_Cutoff", 0.25f);
            }
            else if (e.Amat == 1676989 || e.Amat == 2502613 || e.Amat == 2659972 || e.Amat == 1465505)   // 2502613 (census batch 03): x mask(uv1).r; 2659972 / 1465505 (batch 09)
            {
                if (e.Amat == 2502613 && e.ExtraOf("mask") != null)
                {
                    Layer(ctx, mat, tag, folder, e.ExtraOf("mask").Map, "_MaskTex", null);
                    SetF(mat, "_UseMask", 1f);
                    SetF(mat, "_MaskUV", 1f);
                    SetF(mat, "_MaskChannel", 0f);
                }
                SetF(mat, "_Unlit", 1f);
                SetF(mat, "_UseEmission", 0f);
                SetF(mat, "_UsePacked", 0f);
                MaterialsFile.Extra ramp = e.ExtraOf("ramp");
                if (ramp != null)
                {
                    Layer(ctx, mat, tag, folder, ramp.Map, "_RampTex", null);
                    SetF(mat, "_UseRamp", 1f);
                    SetF(mat, "_RampRGBA", 1f);
                }
                MaterialsFile.Extra perturb = e.ExtraOf("perturb");
                if (perturb != null)
                {
                    // Bound as GW2 has it; difptrb is 0 on the Mists vault's, so it does not move yet.
                    Layer(ctx, mat, tag, folder, perturb.Map, "_PerturbTex", "_PerturbUV");
                    SetF(mat, "_PerturbSigned", 1f);
                    SetF(mat, "_BasePtrb", (float)e.Const("difptrb", 0, 0.0));
                }
                SetF(mat, "_UseStep", 1f);
                SetF(mat, "_StepMin", (float)e.Const("step", 0, 0.9));
                // 2026-11-07: the ps names cb0[6] colora (census batch 03); the exporter's name table writes it as color
                // (materials.json of 1676989 / 2502613, checked): either is read
                string colN = e.Gw2.ContainsKey("colora") ? "colora" : "color";
                SetVec(mat, "_StepCol", new Vector4((float)e.Const("diffade", 0, 1.0), 1f, 1f, (float)e.Const(colN, 3, 0.0)));
                SetColor(mat, "_Color", new Color((float)(2 * e.Const(colN, 0, 0.5)), (float)(2 * e.Const(colN, 1, 0.5)), (float)(2 * e.Const(colN, 2, 0.5)), 1f));
                SetF(mat, "_AlphaPremultiply", 1f);
            }
            else if (e.Amat == 3121604)
            {
                // The water (see GW2Core.cginc): unlit, its caustics are the diffuse, its flow the "flow" layer.
                SetF(mat, "_UseWater", 1f);
                SetF(mat, "_Unlit", 1f);
                SetF(mat, "_UsePacked", 0f);
                SetF(mat, "_UseEmission", 0f);
                MaterialsFile.Extra flow = e.ExtraOf("flow");
                Layer(ctx, mat, tag, folder, flow != null ? flow.Map : null, "_FlowTex", null);
                MaterialsFile.Extra proj = e.CubeOf("projection"), refl = e.CubeOf("reflect");
                Layer(ctx, mat, tag, folder, proj != null ? proj.Map : null, "_ProjCube", null);
                Layer(ctx, mat, tag, folder, refl != null ? refl.Map : null, "_ReflCube", null);
                SetF(mat, "_UseWaterCubes", proj != null && refl != null ? 1f : 0f);
                SetColor(mat, "_WaterEdge", new Color((float)e.Const("edgcolr", 0, 0), (float)e.Const("edgcolr", 1, 1), (float)e.Const("edgcolr", 2, 1), 1f));
                SetVec(mat, "_WaterFalloff", new Vector4((float)e.Const("falloff", 0, 1), (float)e.Const("falloff", 1, 0.2), (float)e.Const("falloff", 2, 0), (float)e.Const("falloff", 3, 1)));
                SetF(mat, "_CausScale", (float)e.Const("causscl", 0, 0.0025));
                SetF(mat, "_FlowScale", (float)e.Const("flowscl", 0, 0.0075));
                SetF(mat, "_FlowStrength", (float)e.Const("flowstr", 0, 0.15));
                SetVec(mat, "_ScrollSpeed", new Vector4((float)e.Const("scrspd", 0, 0), (float)e.Const("scrspd", 1, 0), (float)e.Const("scrspd", 2, 0), (float)e.Const("scrspd", 3, 0)));
                SetColor(mat, "_WaveColor", new Color((float)e.Const("waveclr", 0, 1), (float)e.Const("waveclr", 1, 1), (float)e.Const("waveclr", 2, 1), 1f));
                SetF(mat, "_UnityScale", ctx.UnityScale);
            }
            else if (e.Amat == 56168 && (e.Profile == null || e.Profile == "default"))
            {
                // GW2 56168 (ps 44, read 2026-11-10): prop-lit (alpha saturate(2a) cut at AlphaRef, shine saturate(2a - 1)); an
                // export from before its exporter row keeps the raw alpha: x 2 here (the UNORM target clamps it)
                SetF(mat, "_AlphaScale", 2f);
            }
            else if (e.Amat == 1261260)
            {
                // 1261260 (ps 42 read 2026-11-10; Comosus Isle's rock streaks 3718341, the user: "weird white decal"):
                // SrcAlpha / InvSrcAlpha; alpha = sat(2 t0.a) x t4(uv2).r x cutfade, discard below AlphaRef. Its t4 is
                // the 4x4 placeholder 2045226 = (129, 128, 255, 255), so the mask is 129/255: the streaks top out at
                // ~0.33 and mostly fall under the cut. The colour (lerp(parallax interior, t0, t2.a) + glowcol x the
                // interior x 2) is not ported.
                SetF(mat, "_AlphaScale", (float)e.Const("cutfade", 0, 1.0) * 129f / 255f);
            }
            else if (e.Amat == 72806)
            {
                // GW2 72806 (ps 30, read 2026-11-10; One / InvSrcColor): rgb T x T.a x diffade, a T.a x diffade; the ramp is not
                // read. FxShaping then puts diffade in _AlphaScale (and its clips animate it there): premultiplied, that is both
                SetF(mat, "_Unlit", 1f);
                SetF(mat, "_UseEmission", 0f);
                SetF(mat, "_UsePacked", 0f);
                SetF(mat, "_UseRamp", 0f);
                SetF(mat, "_PremultipliedBase", 0f);
                SetF(mat, "_AlphaPremultiply", 1f);
                SetColor(mat, "_Color", Color.white);
            }
            else if (e.Amat == 80417)
            {
                SetF(mat, "_Unlit", 1f);
                SetF(mat, "_UseEmission", 0f);
                SetF(mat, "_UsePacked", 0f);
                SetF(mat, "_AlphaPremultiply", 0f);
                SetF(mat, "_PremultipliedBase", 0f);
                MaterialsFile.Extra add = e.ExtraOf("add"), ramp = e.ExtraOf("ramp");
                if (add != null)
                {
                    Layer(ctx, mat, tag, folder, add.Map, "_ScreenTex", "_ScreenUV");
                    SetF(mat, "_UseScreenLayer", 1f);
                }
                if (ramp != null)
                {
                    Layer(ctx, mat, tag, folder, ramp.Map, "_RampTex", null);
                    SetF(mat, "_UseRamp", 1f);
                    SetF(mat, "_RampRGBA", 1f);
                }
                float k = (float)(e.Const("fadeadd", 0, 1.0) * e.Const("diffade", 0, 1.0));
                SetColor(mat, "_Color", new Color(k, k, k, k));
                SetF(mat, "_AlphaScale", 1f);
            }
        }

        /// AMATs read 2026-10-26 (`amat` + fxc /dumpbin; Lion's Arch's Halloween lanterns, 888438), none in
        /// the shader table, so the default profile had read their channels generically:
        ///   72532 (ps 28): lit by the light buffer, discard below diffuse alpha 0.25; + shSunColor x
        ///     saturate(2a - 1) x 2 x the light buffer's w (its specular: the generic shine from the diffuse
        ///     alpha, white; corrected 2026-10-27, it was read as sun translucency and turned off); then
        ///     + tex1 at UV1, raw (the export's emission map at UV1: no tint).
        ///   54818 (ps 28): as 72532 without the glow (the generic reading).
        ///   71203 (ps 30): unlit; rgb = diffuse.rgb x diffuse.a x diffade x (1 - fog), alpha
        ///     diffuse.a x diffade; One / InvSrcColor. It samples only the diffuse: the material's
        ///     ramp (an extra) is not its (the importer had it on as a view-angle ramp).
        ///   23507 (ps 30, fx-alpha) already matched: unlit, alpha x ramp(|N.V|), alpha blend.
        static void LanternFx(Material mat, MaterialsFile.MaterialEntry e)
        {
            if (e.Amat == 72532)
            {
                if (On(mat, "_UseEmission"))
                {
                    SetColor(mat, "_EmissionColor", Color.white);
                    SetF(mat, "_EmissionStrength", 1f);
                }
            }
            else if (e.Amat == 71203)
            {
                SetF(mat, "_Unlit", 1f);
                SetF(mat, "_UseRamp", 0f);
                SetF(mat, "_UseEmission", 0f);
                SetF(mat, "_UsePacked", 0f);
                SetF(mat, "_AlphaPremultiply", 1f);
                SetF(mat, "_AdditiveFog", 1f);   // x (1 - fog)
                float k = (float)e.Const("diffade", 0, 1.0);
                SetColor(mat, "_Color", new Color(1f, 1f, 1f, k));   // alpha x diffade; premultiplying carries it to rgb
            }
        }

        /// AMATs read 2026-10-26 (Mad King's Labyrinth; `amat` + fxc /dumpbin), none in the shader table:
        ///   54038 (ps 43; the castle backdrop 506491, the pumpkin shell 500390): discard below diffuse alpha
        ///     0.25; the decal (tex1 at its UV) lerped over the colour by saturate(2 decal.a), lit; then
        ///     + decal.rgb x saturate(2 decal.a - 1) unlit (lit windows: done as decal.rgb x decal.a);
        ///     saturate(2a - 1) x speccp x 2 x sun x LightBuffer.w is its specular (the generic shine).
        ///   72125, 78363 (ps 61; tree branches): the generic reading (+ a subsurface sun wrap: not done).
        ///   48835: unlit diffuse. 60762: + diffuse x saturate(2a - 1) unlit, no shine (done as diffuse x a).
        ///   242074: the cutout layer x cutfade (the generic cutout takes "opacity").
        ///   23496 (ps 12; 48834's fire perturb mesh): unlit, the diffuse at UV0 + (perturb(UV1).rg x 2 - 1)
        ///     x perturb x saturate(1 - v0), rgb x a x diffade, One / InvSrcColor (the v fade: not done).
        static void LabyrinthFx(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            // 2026-10-27: the prop combine shaders that declare rimcp (45664 candy corn, 22906 / 49609 / 53721
            // doors, 57684, 70282, 73723) add rimcp.rgb x sun x (1 - shine mask) x (1 - N.V)^rimcp.w: the
            // default profile did not turn the rim on.
            if (e.Profile == "default" && e.Gw2.ContainsKey("rimcp") && !On(mat, "_UseRim"))
            {
                SetF(mat, "_UseRim", 1f);
                SetColor(mat, "_RimColor", new Color((float)e.Const("rimcp", 0, 0), (float)e.Const("rimcp", 1, 0), (float)e.Const("rimcp", 2, 0), 1f));
                SetF(mat, "_RimPower", (float)e.Const("rimcp", 3, 3.0));
            }
            if (e.Amat == 23496 || e.Amat == 58687 || e.Amat == 1762095 || e.Amat == 234662)   // 234662 (census batch 07): x 2 ModelColor (neutral)   // 58687 (the pumpkins' candle flame): the same ps; 1762095 (census batch 05) + a ramp
            {
                MaterialsFile.Extra pt = e.ExtraOf("perturb");
                MaterialsFile.MapRef pm = pt != null ? pt.Map : e.Map("distortion");
                SetF(mat, "_Unlit", 1f);
                SetF(mat, "_UseRamp", 0f);
                SetF(mat, "_UseEmission", 0f);
                SetF(mat, "_UsePacked", 0f);
                SetF(mat, "_AlphaPremultiply", 1f);
                SetF(mat, "_AdditiveFog", 1f);
                SetColor(mat, "_Color", new Color(1f, 1f, 1f, (float)e.Const("diffade", 0, 1.0)));
                if (pm != null)
                {
                    Layer(ctx, mat, tag, folder, pm, "_PerturbTex", "_PerturbUV");
                    SetF(mat, "_PerturbNormalMap", 0f);
                    SetF(mat, "_BasePtrb", (float)e.Const("perturb", 0, 0.0));
                }
                if (e.Amat == 1762095 && e.ExtraOf("ramp") != null)
                {
                    // census batch 05 (ps read 2026-11-07): a x ramp(|N.V|).r (the generic ramp alpha)
                    Layer(ctx, mat, tag, folder, e.ExtraOf("ramp").Map, "_RampTex", null);
                    SetF(mat, "_UseRamp", 1f);
                    SetF(mat, "_RampRGBA", 0f);
                }
                return;
            }
            if (e.Amat == 45354 || e.Amat == 49807)   // 49807 (census batch 05): premultiplied, no discard (CensusMeshTweaks)
            {
                // ps 12 (the haunted doors' dark arch fading in, 2026-10-27): the diffuse at UV0 + (perturb x 2 - 1)
                // x difptrb, alpha stepped by stepmin / stepcol, x (1 - fog): no lighting. 648540's diffuse is a
                // 4 x 4 black (643053, not exported): lit, its shine and reflections streaked across it.
                SetF(mat, "_Unlit", 1f);
                SetF(mat, "_UsePacked", 0f);
                return;
            }
            if (e.Amat == 48835)
            {
                // ps: the diffuse only, x (1 - fog): no lighting at all
                SetF(mat, "_Unlit", 1f);
                SetF(mat, "_UsePacked", 0f);
                return;
            }
            if (e.Amat == 60762)
            {
                // ps: diffuse x light + diffuse x saturate(2a - 1), unlit (a glow mask in the alpha, no shine)
                SetF(mat, "_UsePacked", 0f);
                SetF(mat, "_UseEmission", 1f);
                Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_EmissionMap", "_EmissionMapUV");
                Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_EmissionMask", "_EmissionMaskUV");
                SetF(mat, "_EmissionMaskChannel", 3f);   // a, for saturate(2a - 1)
                SetColor(mat, "_EmissionColor", Color.white);
                SetF(mat, "_EmissionStrength", 1f);
                return;
            }
            if (e.Amat == 242074)
            {
                // ps: discard where cutout(UV3).r x cutfade x saturate(2a) < 0.5 (the generic cutout reads "opacity")
                MaterialsFile.Extra cut = e.ExtraOf("cutout");
                if (cut != null)
                {
                    SetF(mat, "_UseCutout", 1f);
                    Layer(ctx, mat, tag, folder, cut.Map, "_CutoutTex", "_CutoutUV");
                    SetF(mat, "_CutoutChannel", 0f);
                    SetF(mat, "_CutoutScale", (float)e.Const("cutfade", 0, 1.0));
                }
                return;
            }
            if (e.Amat != 54038) return;
            MaterialsFile.Extra decal = e.ExtraOf("decal");
            if (decal == null || decal.Map == null) return;
            SetF(mat, "_UseInterior", 1f);
            SetF(mat, "_InteriorMode", 1f);   // w x saturate(2a)
            SetF(mat, "_InteriorStep", 0f);
            SetF(mat, "_ParDist", 0f);
            SetF(mat, "_InteriorNormalShift", 0f);
            Layer(ctx, mat, tag, folder, decal.Map, "_InteriorTex", "_InteriorUV");
            SetF(mat, "_UseMaskConstant", 1f);
            SetVec(mat, "_MaskConstant", Vector4.one);
            SetF(mat, "_MaskChannel", 0f);
            SetF(mat, "_UseEmission", 1f);
            Layer(ctx, mat, tag, folder, decal.Map, "_EmissionMap", "_EmissionMapUV");
            Layer(ctx, mat, tag, folder, decal.Map, "_EmissionMask", "_EmissionMaskUV");
            SetF(mat, "_EmissionMaskChannel", 3f);
            SetColor(mat, "_EmissionColor", Color.white);
            SetF(mat, "_EmissionStrength", 1f);
        }

        /// GW2 mesh effects read 2026-10-23 (map 506592's vortex and portal; AMAT DXBC, `amat --dump-all`):
        ///   55051 (ps 12): the twirl block (GW2Core.cginc); its texmult is animated by the model's
        ///     clip (materials.json constAnims), 0 at rest. 45571 (ps 12 read 2026-10-25, the
        ///     Halloween door's "ColorRemap"): the twirl block's _TwirlRemap form.
        ///   54401 (ps 12): unlit; rgb = diffuse.rgb x fadedif x (1 - fog), alpha diffuse.a. Its blend
        ///     (One / One, reverse subtract) darkens what is behind it.
        ///   500475, 416173 (ps 12): unlit; the diffuse at UV0 + (perturb at UV1 x 2 - 1) x perturb,
        ///     rgb x its alpha (x diffade for 500475), x (1 - fog); the same darkening blend (the ghosts).
        ///   435467 (ps 79): the tar block (lit), its maps the material's extras.
        /// The fades and texmult are what constAnims animate (MaterialConstantAnimation).
        static void MeshFx(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            if (e.Amat == 55051 || e.Amat == 45571 || e.Amat == 1009488 || e.Amat == 2082844 || e.Amat == 2037942)   // 1009488: census batch 03 (45571 x soft(depfade)); 2082844 / 2037942 batch 09
            {
                SetF(mat, "_UseTwirl", 1f);
                SetF(mat, "_TwirlRemap", e.Amat == 45571 || e.Amat == 1009488 || e.Amat == 2082844 ? 1f : 0f);
                SetF(mat, "_SoftFade", e.Amat == 1009488 ? 1f : 0f);
                if (e.Amat == 1009488) SetF(mat, "_DepDist", (float)(e.Const("depfade", 0, 17) * ctx.UnityScale));
                SetF(mat, "_Unlit", 1f);
                SetF(mat, "_UseRamp", 0f);
                SetF(mat, "_UseEmission", 0f);
                SetF(mat, "_AlphaTest", 0f);   // the twirl discards by itself
                SetF(mat, "_Cutoff", 0f);      // GW2's AlphaRef: its runtime value is not in the export (UNPROVEN 0)
                MaterialsFile.Extra ramp = e.ExtraOf("ramp");
                Layer(ctx, mat, tag, folder, ramp != null ? ramp.Map : null, "_TwirlRamp", "_TwirlRampUV");
                SetF(mat, "_TwirlTexMult", (float)e.Const("texmult", 0, 0.0));
                SetColor(mat, "_TwirlColLow", new Color((float)e.Const("collow", 0, 1), (float)e.Const("collow", 1, 1), (float)e.Const("collow", 2, 1), 1f));
                SetColor(mat, "_TwirlColHi", new Color((float)e.Const("colhi", 0, 0), (float)e.Const("colhi", 1, 0), (float)e.Const("colhi", 2, 0), 1f));
            }
            else if (e.Amat == 54401 || e.Amat == 500475 || e.Amat == 416173)
            {
                SetF(mat, "_Unlit", 1f);
                SetF(mat, "_UseEmission", 0f);
                SetF(mat, "_UsePacked", 0f);
                SetF(mat, "_UseRamp", 0f);
                SetF(mat, "_UseStep", 0f);
                SetF(mat, "_UseMask", 0f);
                SetF(mat, "_PremultipliedBase", 0f);
                SetF(mat, "_AlphaScale", 1f);
                SetF(mat, "_AdditiveFog", 1f);   // x (1 - fog): toward no change
                float k = e.Amat == 54401 ? (float)e.Const("fadedif", 0, 1.0) : e.Amat == 500475 ? (float)e.Const("diffade", 0, 1.0) : 1f;
                SetColor(mat, "_Color", new Color(k, k, k, 1f));
                SetF(mat, "_AlphaPremultiply", e.Amat == 54401 ? 0f : 1f);
                if (e.Amat != 54401)
                {
                    MaterialsFile.Extra perturb = e.ExtraOf("perturb");
                    Layer(ctx, mat, tag, folder, perturb != null ? perturb.Map : null, "_PerturbTex", "_PerturbUV");
                    SetF(mat, "_PerturbSigned", 1f);
                    SetF(mat, "_BasePtrb", perturb != null ? (float)e.Const("perturb", 0, 0.0) : 0f);
                }
            }
            else if (e.Amat == 43833)
            {
                // ps 65 read 2026-10-25 (1011602's forge flow, 1768614's beam): the diffuse at its UV
                // + (perturb (UV1) x 2 - 1) x difptrb; its glow (diffuse saturate(2a - 1) x glofade x 2)
                // is the export's emission (prop-glow-alpha).
                MaterialsFile.MapRef perturb = e.Map("distortion");
                if (perturb == null) { MaterialsFile.Extra x = e.ExtraOf("perturb"); perturb = x != null ? x.Map : null; }
                Layer(ctx, mat, tag, folder, perturb, "_PerturbTex", "_PerturbUV");
                SetF(mat, "_PerturbSigned", 1f);
                SetF(mat, "_BasePtrb", perturb != null ? (float)e.Const("difptrb", 0, 0.0) : 0f);
            }
            else if (e.Amat == 45354)
            {
                // ps 12 read 2026-10-25 (the Halloween dark doors' "TESTArch", 648540 / 499261):
                // unlit; the diffuse (a constant placeholder, black here) at UV + perturb x difptrb;
                // alpha = smoothstep01(saturate(stepmin (a + stepcol.w - 1) / (1 - stepmin))) x
                // stepcol.x, discarded below AlphaRef. stepcol.w is 0 at rest (invisible); the
                // Lurk / Unlurk clips animate it (constAnims), fading the darkness in.
                MaterialsFile.Color32Value dc;
                // 2026-10-27: the doors' "vinealpha" vine cards draw their diffuse texture (white tint);
                // "TESTArch", the darkness that creeps over the walls while a door rises or sinks, stays
                // black (its diffuse is a placeholder the game does not draw as such).
                Color c = e.LayerConstants.TryGetValue("diffuse", out dc)
                    ? new Color((float)dc.R, (float)dc.G, (float)dc.B, (float)dc.A)
                    : e.Map("baseColor") != null && e.Name != "TESTArch" ? Color.white : Color.black;
                SetF(mat, "_Unlit", 1f);
                SetF(mat, "_UseEmission", 0f);
                SetF(mat, "_UsePacked", 0f);
                SetF(mat, "_UseNormalMap", 0f);
                if (mat.HasProperty("_MainTex") && e.Map("baseColor") == null) mat.SetTexture("_MainTex", null);
                SetColor(mat, "_Color", c);
                SetF(mat, "_UseStep", 1f);
                SetF(mat, "_StepMin", (float)e.Const("stepmin", 0, 0.75));
                SetVec(mat, "_StepCol", new Vector4((float)e.Const("stepcol", 0, 1.0), (float)e.Const("stepcol", 1, 1.0),
                                                    (float)e.Const("stepcol", 2, 1.0), (float)e.Const("stepcol", 3, 0.0)));
                SetF(mat, "_AlphaTest", 1f);
                SetF(mat, "_Cutoff", 1f / 255f);   // AlphaRef: an engine value (UNPROVEN)
            }
            else if (e.Amat == 87345)
            {
                // ps 12 read 2026-10-25 (Lion's Arch's water sheets, 1400362; One / One): rgb =
                // tex1(UV0 + (tex2(UV1).xy x 2 - 1) x 0.0597) x tex0(UV1) x sun x (1 - fog), alpha
                // tex0.a; UV1 is the texTransform's (scroll). The export calls tex2 "normal" and
                // tex1 an extra, and reads every UV as 0: tex1 is _MainTex at UV0, tex2 the perturb
                // at UV1, tex0 the mod at UV1 (x1: _Color halves what the 2x mod doubles).
                MaterialsFile.Extra t1 = e.Extras.Count > 0 ? e.Extras[0] : null;
                SetF(mat, "_Unlit", 1f);
                SetF(mat, "_UseEmission", 0f);
                SetF(mat, "_UsePacked", 0f);
                SetF(mat, "_UseNormalMap", 0f);
                SetF(mat, "_PremultipliedBase", 0f);
                SetF(mat, "_AdditiveFog", 1f);
                if (t1 != null) Layer(ctx, mat, tag, folder, t1.Map, "_MainTex", "_MainTexUV");
                SetF(mat, "_MainTexUV", 0f);
                Layer(ctx, mat, tag, folder, e.Map("normal"), "_PerturbTex", "_PerturbUV");
                SetF(mat, "_PerturbUV", 1f);
                SetF(mat, "_PerturbNormalMap", 1f);
                SetF(mat, "_BasePtrb", 0.059701f);
                Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_DetailMod", "_DetailModUV");
                SetF(mat, "_DetailModUV", 1f);
                SetF(mat, "_UseDetailMod", 1f);
                SetF(mat, "_DetailModStrength", 1f);
                float half_ = QualitySettings.activeColorSpace == ColorSpace.Linear ? 1f / 4.594794f : 0.5f;
                SetColor(mat, "_Color", new Color(half_, half_, half_, 1f));
            }
            else if (e.Amat == 189632)
            {
                // ps 24 read 2026-10-23 (map 506592's ground cover over the island rocks; forward SH + sun):
                // the grass colour and its RGB normal map (normal.a: specular, power 64 a, x 0.855) at
                // register 0's xy, which the VS fills from UV1; alpha = mask.R (the third texture) at
                // zw = UV0, discarded below AlphaRef. The export's uvIndex says 0 for all three.
                MaterialsFile.Extra n = e.Extras.Count > 0 ? e.Extras[0] : null, mask = e.Extras.Count > 1 ? e.Extras[1] : null;
                SetF(mat, "_MainTexUV", 1f);
                Layer(ctx, mat, tag, folder, n != null ? n.Map : null, "_BumpMap", "_BumpMapUV");
                SetF(mat, "_BumpMapUV", 1f);
                SetF(mat, "_UseNormalMap", n != null ? 1f : 0f);
                SetF(mat, "_BumpMapRawRGB", 1f);
                Layer(ctx, mat, tag, folder, mask != null ? mask.Map : null, "_MaskTex", "_MaskUV");
                SetF(mat, "_MaskUV", 0f);
                SetF(mat, "_MaskChannel", 0f);   // R
                SetF(mat, "_UseMask", mask != null ? 1f : 0f);
                SetF(mat, "_IgnoreBaseAlpha", mask != null ? 1f : 0f);
                SetF(mat, "_UseEmission", 0f);
                SetF(mat, "_UsePacked", 0f);
                // Without the packed map, metallic is _Metallic itself (the packed R's multiplier, 1):
                // the grass drew fully metallic, black (2026-10-23).
                SetF(mat, "_Metallic", 0f);
                SetF(mat, "_Glossiness", 0.55f);
                SetColor(mat, "_SpecularTint", new Color(0.855f, 0.855f, 0.855f, 1f));
            }
            else if (e.Amat == 3100416)
            {
                // ps 24 read 2026-11-21 (Janthir Syntri's 42 m dark ground washes, 23 models, e.g. 3415638: drawn as a black slab
                // before, "a black cube"): alpha = t2.R (the "unnamed" extra, uv0) x fadedif.x, discarded below AlphaRef;
                // rgb = t0 (a grey 128 placeholder: 0.5) x tinter x the lit term (SH + sun x shadow). SrcAlpha / InvSrcAlpha.
                MaterialsFile.Extra mask = e.Extras.Count > 0 ? e.Extras[0] : null;
                Layer(ctx, mat, tag, folder, mask != null ? mask.Map : null, "_MaskTex", "_MaskUV");
                SetF(mat, "_MaskChannel", 0f);   // R
                SetF(mat, "_UseMask", mask != null ? 1f : 0f);
                SetF(mat, "_IgnoreBaseAlpha", 1f);
                SetF(mat, "_AlphaScale", (float)e.Const("fadedif", 0, 1.0));
                SetF(mat, "_UsePacked", 0f);
                SetF(mat, "_UseNormalMap", 0f);
                SetF(mat, "_UseEmission", 0f);
                SetF(mat, "_Metallic", 0f);
                SetF(mat, "_Glossiness", 0f);
                mat.SetTexture("_MainTex", null);
                SetColor(mat, "_Color", new Color(0.5f * (float)e.Const("tinter", 0, 1), 0.5f * (float)e.Const("tinter", 1, 1), 0.5f * (float)e.Const("tinter", 2, 1), 1f));
            }
            else if (e.Amat == 435467)
            {
                SetF(mat, "_UseTar", 1f);
                SetF(mat, "_Unlit", 0f);
                SetF(mat, "_UsePacked", 0f);
                SetF(mat, "_UseEmission", 0f);
                SetF(mat, "_UseMask", 0f);
                MaterialsFile.Extra add = e.ExtraOf("addnormal"), rn = e.ExtraOf("rampnormal"), mask = e.ExtraOf("mask"),
                                    ramp = e.ExtraOf("ramp"), mod = e.ExtraOf("mod");
                Layer(ctx, mat, tag, folder, add != null ? add.Map : null, "_TarAddNormal", "_TarAddNormalUV");
                Layer(ctx, mat, tag, folder, rn != null ? rn.Map : null, "_TarRampNormal", "_TarRampNormalUV");
                Layer(ctx, mat, tag, folder, mask != null ? mask.Map : null, "_TarMask", "_TarMaskUV");
                Layer(ctx, mat, tag, folder, ramp != null ? ramp.Map : null, "_TarRamp", null);
                if (mod != null)
                {
                    Layer(ctx, mat, tag, folder, mod.Map, "_DetailMod", "_DetailModUV");
                    SetF(mat, "_UseDetailMod", 0f);   // the tar block applies it itself
                }
                SetF(mat, "_TarDifPtrb", (float)e.Const("difptrb", 0, 0.0));
                SetF(mat, "_TarVOffset", (float)e.Const("voffset", 0, 0.0));
                SetVec(mat, "_TarSpec", new Vector4((float)e.Const("speccp", 0, 0.5), (float)e.Const("speccp", 1, 0.5),
                                                    (float)e.Const("speccp", 2, 0.5), (float)e.Const("speccp", 3, 32.0)));
                // Its mask is on GW2's UV4, which then holds that set, not the export's copy of UV1.
                if (mask != null && mask.Map != null && mask.Map.Uv == 4) SetF(mat, "_UV1FromUV4", 0f);
            }
        }

        /// The void block (IsVoid; the header of GW2Core.cginc): its five maps and the material's constants.
        /// GW2's glow layer is the emission block, which Surface maps from the glow maps (x glofade).
        static void Void(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_UseVoid", 1f);
            foreach (var kv in new[] { ("flow", "_VoidFlow"), ("flowb", "_VoidFlowB"), ("noise", "_VoidNoise"),
                                       ("voidtendrils", "_VoidTendrils"), ("voidrainbow", "_VoidRainbow") })
            {
                MaterialsFile.Extra x = e.ExtraOf(kv.Item1);
                Layer(ctx, mat, tag, folder, x != null ? x.Map : null, kv.Item2, null);
            }
            float C(string n, double d) { return (float)e.Const(n, 0, d); }
            SetVec(mat, "_VoidBot", new Vector4(C("botscal", 4), C("btptspd", 0.1), C("botdist", 0.4), C("btptstr", 0.38)));
            SetVec(mat, "_VoidBotScroll", new Vector4(C("botscru", 0), C("botscrv", 0), C("botmult", 1), 0f));
            SetVec(mat, "_VoidMid", new Vector4(C("midscal", 0.5), C("midptsp", -0.1), C("middist", 0.2), C("mdptstr", 0.6)));
            SetVec(mat, "_VoidMidScroll", new Vector4(C("midscru", 0), C("midscrv", 0.05), C("midmult", 1), 0f));
            SetVec(mat, "_VoidTop", new Vector4(C("topscal", 1), C("tpptspd", 0.1), C("topdist", -0.06), C("tpptstr", 0)));
            SetVec(mat, "_VoidTopScroll", new Vector4(C("topscru", 0.2), C("topscrv", 0), C("topmult", 2), 0f));
            SetVec(mat, "_VoidFresnel", new Vector4(C("frsbias", -0.35), C("frspowr", 0.2), C("frsmult", 1), C("nrmlstr", 0.01)));
            CensusR7Void(ctx, mat, tag, folder, e);   // census r7: the void family's options (CastlemistCensusR7.cs)
        }

        /// The material properties (with the float4 component each takes) that GW2 constant
        /// @p constant drives on @p e's material, for the clips' constAnims (MeshFx's mapping):
        /// empty when castlemist does not animate it.
        public static List<KeyValuePair<string, int>> AnimatedProperties(MaterialsFile.MaterialEntry e, string constant)
        {
            var r = new List<KeyValuePair<string, int>>();
            void Rgb(string prop, int comp)
            {
                r.Add(new KeyValuePair<string, int>(prop + ".r", comp));
                r.Add(new KeyValuePair<string, int>(prop + ".g", comp));
                r.Add(new KeyValuePair<string, int>(prop + ".b", comp));
            }
            if (CensusAnimatedProperties(e, constant, r)) return r;   // census 2026-11-07 (CastlemistCensus.cs)
            if (CensusR4AnimatedProperties(e, constant, r)) return r; // census r4 (CastlemistCensusR4.cs)
            if (e.Amat == 2478033 && (constant == "frnt" || constant == "frnta" || constant == "prokcol" || constant == "projcol" || constant == "prokmuv" || constant == "projmuv"))
            {
                // census C (2026-11-06): family 54's clip-driven constants, all four components
                string prop = constant.StartsWith("fr") ? "_FireColorH" : constant.EndsWith("col") ? "_PtcColor" : "_LayerScroll";
                r.Add(new KeyValuePair<string, int>(prop + ".x", 0)); r.Add(new KeyValuePair<string, int>(prop + ".y", 1));
                r.Add(new KeyValuePair<string, int>(prop + ".z", 2)); r.Add(new KeyValuePair<string, int>(prop + ".w", 3));
            }
            else if (e.Amat == 58114 && (constant == "upan" || constant == "vpan"))
                r.Add(new KeyValuePair<string, int>(constant == "upan" ? "_PtcPert.x" : "_PtcPert.y", 0));   // LitStep mode 10's emissive pan (scalars)
            else if (e.Amat == 3672407 && constant == "stepmin") r.Add(new KeyValuePair<string, int>("_StepMin", 0));   // family 10 (census E)
            else if (e.Amat == 1009235 && (constant == "upan" || constant == "pertam"))
                // family 10 _PtcSoftPert 1 (census F): each offset alone in its float4 (the 45354 lesson)
                r.Add(new KeyValuePair<string, int>(constant == "upan" ? "_PtcRotUV.x" : "_PtcPert.x", 0));
            else if (e.Amat == 55051 || e.Amat == 45571 || e.Amat == 1009488 || e.Amat == 2082844 || e.Amat == 2037942)
            {
                if (constant == "texmult") r.Add(new KeyValuePair<string, int>("_TwirlTexMult", 0));
                else if (constant == "collow")
                {
                    r.Add(new KeyValuePair<string, int>("_TwirlColLow.r", 0));
                    r.Add(new KeyValuePair<string, int>("_TwirlColLow.g", 1));
                    r.Add(new KeyValuePair<string, int>("_TwirlColLow.b", 2));
                }
                else if (constant == "colhi")
                {
                    r.Add(new KeyValuePair<string, int>("_TwirlColHi.r", 0));
                    r.Add(new KeyValuePair<string, int>("_TwirlColHi.g", 1));
                    r.Add(new KeyValuePair<string, int>("_TwirlColHi.b", 2));
                }
            }
            else if (e.Amat == 45354 && constant == "stepcol")
            {
                // every component: an Animator writing only .w puts the vector in a property block whose
                // other components read 0, and stepcol.x (the alpha's scale) 0 hid the vines (2026-10-27)
                r.Add(new KeyValuePair<string, int>("_StepCol.x", 0));
                r.Add(new KeyValuePair<string, int>("_StepCol.y", 1));
                r.Add(new KeyValuePair<string, int>("_StepCol.z", 2));
                r.Add(new KeyValuePair<string, int>("_StepCol.w", 3));
            }
            else if (IsLitSheen(e) && constant == "diffade") r.Add(new KeyValuePair<string, int>("_LsDiffade.x", 0));
            else if (IsProjFlow(e) && constant == "opacity") r.Add(new KeyValuePair<string, int>("_PfOpacity.x", 0));
            else if (e.Amat == 1764438 && (constant == "admult" || constant == "uvscale" || constant == "volcove"))
            {
                string prop = constant == "admult" ? "_VdAdmult" : constant == "uvscale" ? "_VdUvscale" : "_VdVolcove";
                r.Add(new KeyValuePair<string, int>(prop + ".x", 0));
                r.Add(new KeyValuePair<string, int>(prop + ".y", 1));
                r.Add(new KeyValuePair<string, int>(prop + ".z", 2));
                r.Add(new KeyValuePair<string, int>(prop + ".w", 3));
            }
            else if (IsShieldDome(e) && constant == "tint")
            {
                r.Add(new KeyValuePair<string, int>("_SdTint.x", 0));
                r.Add(new KeyValuePair<string, int>("_SdTint.y", 1));
                r.Add(new KeyValuePair<string, int>("_SdTint.z", 2));
                r.Add(new KeyValuePair<string, int>("_SdTint.w", 3));
            }
            else if (IsBlendScroll(e) && (constant == "color" || constant == "colora" || constant == "colorb" || constant == "scroll"))
            {
                string prop = constant == "scroll" ? "_BsScroll" : constant == "colorb" ? "_SlColorB" : "_SlColorA";
                r.Add(new KeyValuePair<string, int>(prop + ".x", 0));
                r.Add(new KeyValuePair<string, int>(prop + ".y", 1));
                r.Add(new KeyValuePair<string, int>(prop + ".z", 2));
                r.Add(new KeyValuePair<string, int>(prop + ".w", 3));
            }
            else if (e.Amat == 1764443 && constant == "admult") r.Add(new KeyValuePair<string, int>("_PtcMlt.x", 0));
            else if (IsQuickFire(e) && constant == "opacity") r.Add(new KeyValuePair<string, int>("_FireParams.z", 0));
            else if (FlowStepMode(e) == 0 && constant == "diffade") r.Add(new KeyValuePair<string, int>("_FsE.x", 0));
            else if (FlowStepMode(e) == 1 && constant == "smkmult") r.Add(new KeyValuePair<string, int>("_FsE.x", 0));
            else if (IsRampColour(e) && (constant == "diffade" || constant == "fadeadd")) Rgb("_Color", 0);
            else if (IsFireEdge(e) && constant == "firefad") r.Add(new KeyValuePair<string, int>("_FireParams.w", 0));
            else if (IsRipple(e) && (constant == "ripanim" || constant == "diffade"))
                r.Add(new KeyValuePair<string, int>(constant == "ripanim" ? "_RpA.w" : "_RpA.y", 0));
            else if (IsModxCut(e) && constant == "diffade") r.Add(new KeyValuePair<string, int>("_MxDif.y", 0));
            else if (IsStepPremul(e) && (constant == "stepcol" || constant == "stepmin"))
            {
                if (constant == "stepmin") r.Add(new KeyValuePair<string, int>("_StepMin", 0));
                else
                {
                    // every component (the 45354 lesson: a lone .w zeroes the rest in the property block)
                    r.Add(new KeyValuePair<string, int>("_StepCol.x", 0));
                    r.Add(new KeyValuePair<string, int>("_StepCol.y", 1));
                    r.Add(new KeyValuePair<string, int>("_StepCol.z", 2));
                    r.Add(new KeyValuePair<string, int>("_StepCol.w", 3));
                }
            }
            else if (IsVdAlpha(e) && (constant == "volcolo" || constant == "volcove"))
            {
                string prop = constant == "volcolo" ? "_VdVolcolo" : "_VdVolcove";
                r.Add(new KeyValuePair<string, int>(prop + ".x", 0));
                r.Add(new KeyValuePair<string, int>(prop + ".y", 1));
                r.Add(new KeyValuePair<string, int>(prop + ".z", 2));
                r.Add(new KeyValuePair<string, int>(prop + ".w", 3));
            }
            else if (VolDecalMode(e) > 0)
            {
                int vm = VolDecalMode(e);
                string prop = constant == "volcolo" ? "_VdVolcolo" : constant == "volcove" ? "_VdVolcove"
                            : (vm == 5 || vm == 12) && constant == "glowcol" ? "_SwColor" : vm == 6 && constant == "addcol" ? "_PxAdd"
                            : vm == 8 && constant == "stepcol" ? "_VdStepcol" : vm == 13 && constant == "glocol" ? "_SwColor"
                            : vm == 12 && constant == "scaleuv" ? "_VdUvscale" : vm == 12 && constant == "pertuvs" ? "_PxScroll" : null;
                if (prop != null)
                {
                    r.Add(new KeyValuePair<string, int>(prop + ".x", 0));
                    r.Add(new KeyValuePair<string, int>(prop + ".y", 1));
                    r.Add(new KeyValuePair<string, int>(prop + ".z", 2));
                    r.Add(new KeyValuePair<string, int>(prop + ".w", 3));
                }
                else if (constant == "stepmin") r.Add(new KeyValuePair<string, int>("_VdStepmin.x", 0));
                else if (constant == "stepmax" || constant == "stepmas") r.Add(new KeyValuePair<string, int>("_VdStepmin.y", 0));
                else if (vm == 6 && (constant == "uscroll" || constant == "vscroll" || constant == "maskper"))
                    r.Add(new KeyValuePair<string, int>(constant == "uscroll" ? "_PxScroll.x" : constant == "vscroll" ? "_PxScroll.y" : "_PxScroll.z", 0));
                else if (vm == 6 && (constant == "paraper" || constant == "pardist"))
                    r.Add(new KeyValuePair<string, int>(constant == "paraper" ? "_PxPar.x" : "_PxPar.y", 0));
                else if (vm == 9 && (constant == "step" || constant == "scaleuv"))
                {
                    string pp = constant == "step" ? "_VdStepmin" : "_VdUvscale";
                    r.Add(new KeyValuePair<string, int>(pp + ".x", 0));
                    r.Add(new KeyValuePair<string, int>(pp + ".y", 1));
                }
                else if (vm == 10 && (constant == "panimu" || constant == "panimv" || constant == "decptrb"))
                    r.Add(new KeyValuePair<string, int>(constant == "panimu" ? "_PxScroll.x" : constant == "panimv" ? "_PxScroll.y" : "_PxScroll.z", 0));
                else if (vm == 11 && constant == "ptscrll")
                {
                    r.Add(new KeyValuePair<string, int>("_PxScroll.x", 0));
                    r.Add(new KeyValuePair<string, int>("_PxScroll.y", 1));
                }
                else if (vm == 11 && (constant == "perturb" || constant == "decscl"))
                    r.Add(new KeyValuePair<string, int>(constant == "perturb" ? "_PxScroll.z" : "_PxScroll.w", 0));
                else if (vm == 12 && constant == "glow")
                {
                    r.Add(new KeyValuePair<string, int>("_VdStepmin.x", 0));
                    r.Add(new KeyValuePair<string, int>("_VdStepmin.y", 1));
                    r.Add(new KeyValuePair<string, int>("_VdAdmult.x", 2));
                }
                else if (vm == 12 && (constant == "opacity" || constant == "perturb" || constant == "pertrbm"))
                    r.Add(new KeyValuePair<string, int>(constant == "opacity" ? "_VdAdmult.y" : constant == "perturb" ? "_PxPar.x" : "_PxPar.y", 0));
                else if (vm == 13 && (constant == "gloscrl" || constant == "perturb" || constant == "pscale"))
                    r.Add(new KeyValuePair<string, int>(constant == "gloscrl" ? "_PxPar.z" : constant == "perturb" ? "_PxPar.x" : "_PxPar.y", 0));
                else if (vm == 13 && (constant == "gloscl" || constant == "goffset"))
                {
                    string a0 = constant == "gloscl" ? "_PxScroll.x" : "_PxScroll.z", a1 = constant == "gloscl" ? "_PxScroll.y" : "_PxScroll.w";
                    r.Add(new KeyValuePair<string, int>(a0, 0));
                    r.Add(new KeyValuePair<string, int>(a1, 1));
                }
                else if (vm == 14 && (constant == "perturb" || constant == "scalep" || constant == "speedp"))
                    r.Add(new KeyValuePair<string, int>(constant == "perturb" ? "_PxPar.x" : constant == "scalep" ? "_PxPar.y" : "_PxPar.z", 0));
            }
            else if (IsStepMask(e) && constant == "stepmin") r.Add(new KeyValuePair<string, int>("_StepMin", 0));
            else if (IsDistort(e) && constant == "distort") r.Add(new KeyValuePair<string, int>("_Distort", 0));
            else if (IsScreenFire(e) && constant == "fadeadd") r.Add(new KeyValuePair<string, int>("_SfFadeadd.x", 0));
            else if (IsTunnel(e) && constant == "diffade") r.Add(new KeyValuePair<string, int>("_TnDiffade.x", 0));
            else if (FresnelMode(e) >= 0 && constant == "diffade") r.Add(new KeyValuePair<string, int>("_FrDiffade.x", 0));
            else if ((FresnelMode(e) == 0 || FresnelMode(e) == 4) && constant == "perturb") r.Add(new KeyValuePair<string, int>("_FrPerturbAmt.x", 0));
            else if (IsVolDecal(e) && System.Array.IndexOf(VolDecalConstants, constant) >= 0)
            {
                string prop = VolDecalProps[System.Array.IndexOf(VolDecalConstants, constant)];
                r.Add(new KeyValuePair<string, int>(prop + ".x", 0));
                r.Add(new KeyValuePair<string, int>(prop + ".y", 1));
                r.Add(new KeyValuePair<string, int>(prop + ".z", 2));
                r.Add(new KeyValuePair<string, int>(prop + ".w", 3));
            }
            else if (IsIsect(e) && System.Array.IndexOf(IsectConstants, constant) >= 0)
            {
                string prop = constant == "diffade" ? "_IsDiffade" : constant == "glowint" ? "_IsGlowint" : constant == "modxcol" ? "_IsModxcol"
                            : constant == "difptrb" ? "_IsDifptrb" : null;
                if (prop != null)
                {
                    r.Add(new KeyValuePair<string, int>(prop + ".x", 0));
                    r.Add(new KeyValuePair<string, int>(prop + ".y", 1));
                    r.Add(new KeyValuePair<string, int>(prop + ".z", 2));
                    r.Add(new KeyValuePair<string, int>(prop + ".w", 3));
                }
            }
            else if (IsFlowEdge(e) && System.Array.IndexOf(FlowEdgeConstants, constant) >= 0)
            {
                string prop = FlowEdgeProps[System.Array.IndexOf(FlowEdgeConstants, constant)];
                r.Add(new KeyValuePair<string, int>(prop + ".x", 0));
                r.Add(new KeyValuePair<string, int>(prop + ".y", 1));
                r.Add(new KeyValuePair<string, int>(prop + ".z", 2));
                r.Add(new KeyValuePair<string, int>(prop + ".w", 3));
            }
            else if (e.Amat == 54401 && constant == "fadedif") Rgb("_Color", 0);
            else if (e.Amat == 500475 && constant == "diffade") Rgb("_Color", 0);
            // 2026-11-05: the generic effect path (FxShaping) puts diffade in _AlphaScale (21471, ps read:
            // a = ramp(|N.V|).r T.a mask.r diffade): Searing Spell's waves rest at diffade 0 and the clips
            // fade them in. Last, so every block above keeps its own mapping.
            else if (constant == "diffade" && e.Gw2.ContainsKey("diffade")) r.Add(new KeyValuePair<string, int>("_AlphaScale", 0));
            return r;
        }

        /// 2026-10-27: a material whose UVs the clips move (materials.json uvAnims, type 4: V by x) rests at
        /// the end of its Open clip (else its last clip's), where no Animator runs (the editor, a still
        /// prop): 499261's vines sit on their texture's bottom half and read only transparent at offset 0.
        /// Unity's V is 1 - GW2's: the offset is -x. The clips' curves (WorldImporter.WithConstants) set it.
        static void UvAnimRest(Material mat, MaterialsFile.MaterialEntry e)
        {
            PerturbScroll(mat, e);
            MaterialsFile.UvAnim rest = e.UvAnims.FindLast(u => u.Type == 4 && u.Clip == "Open" && u.Values.Length > 0)
                                        ?? e.UvAnims.FindLast(u => u.Type == 4 && u.Values.Length > 0);
            if (rest == null) return;
            float v = -(float)rest.Values[rest.Values.Length - 1][0];
            if (System.Array.IndexOf(rest.Maps, "baseColor") >= 0 && mat.HasProperty("_MainTex"))
                mat.SetTextureOffset("_MainTex", new Vector2(mat.GetTextureOffset("_MainTex").x, v));
            if (System.Array.IndexOf(rest.Maps, "normal") >= 0 && mat.HasProperty("_BumpMapOffset"))
                mat.SetVector("_BumpMapOffset", new Vector4(0f, v, 0f, 0f));
        }

        /// 2026-10-27: a perturb map that the idle clip ("zeropose") scrolls at a steady rate (uvAnims type 3 U / 4 V,
        /// linear over the clip, looping) scrolls by the shader's clock instead (_PerturbScroll, per
        /// second): the prop needs no Animator. 48834 / 72618's fires: V 0 -> -1 over 2 s, so +0.5 in
        /// Unity's V (1 - GW2's).
        static void PerturbScroll(Material mat, MaterialsFile.MaterialEntry e)
        {
            if (!mat.HasProperty("_PerturbScroll")) return;
            // per second: type 3 moves U (43819's fire: +1 over 3 s), type 4 moves V (Unity's V is 1 - GW2's: negated)
            float Rate(int type)
            {
                MaterialsFile.UvAnim a = e.UvAnims.Find(u => u.Type == type && u.Clip == "zeropose" && u.Values.Length > 2 &&
                                                           System.Array.IndexOf(u.Maps, "perturb") >= 0);
                if (a == null) return 0f;
                double v0 = a.Values[0][0], v1 = a.Values[a.Values.Length - 1][0], mid = a.Values[a.Values.Length / 2][0];
                double dur = a.Times[a.Times.Length - 1] - a.Times[0];
                if (!(dur > 0) || System.Math.Abs(mid - (v0 + v1) * 0.5) > 0.05 * System.Math.Abs(v1 - v0) + 1e-4) return 0f;   // not a steady scroll
                return (float)((v1 - v0) / dur);
            }
            mat.SetVector("_PerturbScroll", new Vector4(Rate(3), -Rate(4), 0f, 0f));
        }

        /// 2026-11-09 (the user: "506718_92 anim are rain particle meshes and they look very incorrect"): a base colour
        /// that the idle clip ("zeropose") scrolls at a steady rate (uvAnims type 3 U / 4 V, linear, looping) scrolls by
        /// the shader's clock (_UVAnim<uv> of the base colour's UV set), as PerturbScroll does for perturb maps; else it
        /// stood still at UvAnimRest's offset. 506718's rain sheets: V 0 -> 12 over 2 s, so +6 a second in Unity's V (falls down).
        static void BaseScroll(Material mat, MaterialsFile.MaterialEntry e, Vector4[] anim)
        {
            if (!e.Maps.TryGetValue("baseColor", out MaterialsFile.MapRef bc) || bc == null || bc.Uv < 0 || bc.Uv >= anim.Length) return;
            if (e.TexTransforms.Exists(t => t.Uv == bc.Uv)) return;   // the game's own TexTransform wins
            float Rate(int type)
            {
                MaterialsFile.UvAnim a = e.UvAnims.Find(u => u.Type == type && u.Clip == "zeropose" && u.Values.Length > 2 &&
                                                           System.Array.IndexOf(u.Maps, "baseColor") >= 0);
                if (a == null) return 0f;
                double v0 = a.Values[0][0], v1 = a.Values[a.Values.Length - 1][0], mid = a.Values[a.Values.Length / 2][0];
                double dur = a.Times[a.Times.Length - 1] - a.Times[0];
                if (!(dur > 0) || System.Math.Abs(mid - (v0 + v1) * 0.5) > 0.05 * System.Math.Abs(v1 - v0) + 1e-4) return 0f;   // not a steady scroll
                return (float)((v1 - v0) / dur);
            }
            // V not negated here (2026-11-09, the user: "the rain is falling upward not down"): -x scrolled 506718's rain up
            float u = Rate(3), v = Rate(4);
            if (u == 0f && v == 0f) return;
            anim[bc.Uv] = new Vector4(anim[bc.Uv].x + u, anim[bc.Uv].y + v, anim[bc.Uv].z, anim[bc.Uv].w);
            if (mat.HasProperty("_MainTex")) mat.SetTextureOffset("_MainTex", Vector2.zero);   // the scroll replaces the rest offset
        }

        /// difscal / difcol (2600237, ps 43 read 2026-10-22): the diffuse at UV0 x difscal, x difcol x 2.
        static void DiffuseScaleTint(Material mat, MaterialsFile.MaterialEntry e)
        {
            if (e.Gw2.ContainsKey("difscal"))
            {
                float k = (float)e.Const("difscal", 0, 1.0);
                if (k != 0f) mat.SetTextureScale("_MainTex", new Vector2(k, k));
            }
            if (e.Gw2Vectors.ContainsKey("difcol"))
                SetColor(mat, "_Color", new Color((float)(2 * e.Const("difcol", 0, 0.5)), (float)(2 * e.Const("difcol", 1, 0.5)),
                                                  (float)(2 * e.Const("difcol", 2, 0.5)), 1f));
        }

        /// GW2 effect shaping read from the shaders (2026-10-22): the view-angle "ramp" and diffade on
        /// the alpha (1478777, 882285, 23507, 569376), modxcol x 2 on the colour (569376), and for
        /// 882285 the signed perturb (difptrb on the colour, masptrb on the mask.R). The export's
        /// fx-soft-additive colour is premultiplied by its alpha (_PremultipliedBase).
        static void FxShaping(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, int mode)
        {
            bool fx = e.Unlit || PoiyomiMaterials.ParticleLike(mode, false) || e.Profile == "fx-alpha";
            if (!fx || e.Profile == "fx-ramp-glow" || e.Profile == "fx-perturb-mod-glow") return;
            SetF(mat, "_Unlit", 1f);
            SetF(mat, "_UseEmission", 0f);   // the colour is the effect
            SetF(mat, "_UsePacked", 0f);
            MaterialsFile.Extra ramp = e.ExtraOf("ramp");
            if (ramp != null && e.Amat != 72806)   // 72806 binds a ramp its ps never reads (Singletons)
            {
                Layer(ctx, mat, tag, folder, ramp.Map, "_RampTex", null);
                SetF(mat, "_UseRamp", 1f);
            }
            if (e.Gw2.ContainsKey("diffade")) SetF(mat, "_AlphaScale", (float)e.Const("diffade", 0, 1.0));
            if (e.Gw2Vectors.ContainsKey("modxcol"))
                SetColor(mat, "_Color", new Color((float)(2 * e.Const("modxcol", 0, 0.5)), (float)(2 * e.Const("modxcol", 1, 0.5)), (float)(2 * e.Const("modxcol", 2, 0.5)), 1f));
            if (e.Profile == "fx-soft-additive")
            {
                SetF(mat, "_PremultipliedBase", 1f);
                SetF(mat, "_AlphaPremultiply", 0f);
                MaterialsFile.Extra perturb = e.ExtraOf("perturb"), mask = e.ExtraOf("mask");
                if (perturb != null && e.Gw2.ContainsKey("difptrb"))
                {
                    Layer(ctx, mat, tag, folder, perturb.Map, "_PerturbTex", "_PerturbUV");
                    SetF(mat, "_PerturbSigned", 1f);
                    SetF(mat, "_BasePtrb", (float)e.Const("difptrb", 0, 0.0));
                    SetF(mat, "_MskPtrb", (float)e.Const("masptrb", 0, 0.0));
                }
                if (mask != null)
                {
                    Layer(ctx, mat, tag, folder, mask.Map, "_MaskTex", "_MaskUV");
                    SetF(mat, "_UseMask", 1f);
                    SetF(mat, "_MaskChannel", 0f);   // mask.R
                }
            }
            if (e.Profile == "fx-perturb-glow")
            {
                // 1946706 (ps 31): colour = diffuse(UV0 + (perturb x 2 - 1) x perturb) x color.
                MaterialsFile.Extra perturb = e.ExtraOf("perturb");
                if (perturb != null)
                {
                    Layer(ctx, mat, tag, folder, perturb.Map, "_PerturbTex", "_PerturbUV");
                    SetF(mat, "_PerturbSigned", 1f);
                    SetF(mat, "_BasePtrb", (float)e.Const("perturb", 0, 0.0));
                }
                if (e.Gw2Vectors.ContainsKey("color"))
                    SetColor(mat, "_Color", new Color((float)e.Const("color", 0, 1.0), (float)e.Const("color", 1, 1.0), (float)e.Const("color", 2, 1.0), 1f));
            }
            if (e.Profile == "fx-alpha")
            {
                SetF(mat, "_AlphaTest", 1f);
                SetF(mat, "_Cutoff", 1f / 255f);
            }
        }

        /// GW2 effects that read the vertex colour (read 2026-10-22): 709501 / 2434562 multiply the
        /// colour by it; fx-flow (2591650, 2759298) takes its parameters from it (GW2Core.cginc's
        /// flow block). Their soft depth fade (depfade / dfadevl, GW2 units) sets _DepDist.
        static void VertexColourFx(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            double fade = e.Const("depfade", 0, e.Const("dfadevl", 0, 0));
            if (fade > 0) SetF(mat, "_DepDist", (float)(fade * ctx.UnityScale));
            if (e.Amat == 709501 || e.Amat == 2434562) SetF(mat, "_UseVertexColor", 1f);
            if (e.Profile != "fx-flow") return;
            MaterialsFile.Extra flow = e.ExtraOf("flow");
            if (flow == null) return;
            Layer(ctx, mat, tag, folder, flow.Map, "_FlowTex", null);
            SetF(mat, "_UseFlow", 1f);
            SetVec(mat, "_Flow", new Vector4((float)e.Const("flow", 0, 1), (float)e.Const("flow", 1, 1), (float)e.Const("flow", 2, 1), (float)e.Const("flow", 3, 0)));
            SetColor(mat, "_FlowStart", new Color((float)e.Const("startcl", 0, 1), (float)e.Const("startcl", 1, 1), (float)e.Const("startcl", 2, 1), 1f));
            SetColor(mat, "_FlowEnd", new Color((float)e.Const("endcl", 0, 1), (float)e.Const("endcl", 1, 1), (float)e.Const("endcl", 2, 1), 1f));
            SetVec(mat, "_FlowStep", new Vector4((float)e.Const("stepcol", 0, 0), (float)e.Const("stepcol", 1, 1), 0, 0));
            SetF(mat, "_FlowPremul", e.Amat == 2759298 ? 1f : 0f);
            SetF(mat, "_AlphaScale", 1f);
        }

        /// GW2's multiply decals and the view cubemap (read 2026-10-22; GW2Core.cginc's envcube,
        /// bumpshade and fogneutral blocks). fx-multiply (15206): the colour, fog to white.
        /// fx-multiply-bump (157432, 3718974): the bump shading of the normal map (the "diffuse"
        /// extra, use normal-map), fog to 0.5; 3718974 x its colour map (the BaseColor).
        /// fx-cubemap (221571): the cubemap along the view, perturbed by castlemist's diffuse.
        static void MultiplyAndCubeFx(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            if (e.Profile == "fx-multiply")
            {
                SetF(mat, "_Unlit", 1f);
                SetF(mat, "_AlphaPremultiply", 0f);
                SetF(mat, "_UseFogNeutral", 1f);
                SetF(mat, "_FogNeutral", 1f);
            }
            else if (e.Profile == "fx-multiply-bump")
            {
                // 2026-11-21 (the user: "these decals are overrendering EVERYTHING", 3415711): ground bump decals draped over the
                // terrain, multiplied at Transparent drew over the water (GW2 Water writes no depth) and the other transparents.
                // Drawn right after the opaque / cut-out / blended-clip props instead: the water's grab then sees them on the
                // seabed, and everything see-through draws over them.
                mat.renderQueue = BumpDecalQueue;
                SetF(mat, "_Unlit", 1f);
                SetF(mat, "_UseBumpShade", 1f);
                SetF(mat, "_UseFogNeutral", 1f);
                SetF(mat, "_FogNeutral", 0.5f);
                MaterialsFile.Extra n = e.ExtraOf("diffuse");
                Layer(ctx, mat, tag, folder, n != null ? n.Map : null, "_BumpMap", "_BumpMapUV");
                SetF(mat, "_UseNormalMap", 0f);   // read raw by the bumpshade block
                MaterialsFile.MapRef colour = e.Map("baseColor");
                if (e.Amat == 3718974 && colour != null)
                {
                    Layer(ctx, mat, tag, folder, colour, "_BumpShadeTex", "_BumpShadeUV");
                    SetF(mat, "_UseBumpShadeTex", 1f);
                    SetF(mat, "_BumpShadeOpacity", (float)e.Const("opacity", 0, 1.0));
                }
            }
            else if (e.Profile == "fx-cubemap")
            {
                SetF(mat, "_Unlit", 1f);
                MaterialsFile.Extra cube = e.Cubemaps.Count > 0 ? e.Cubemaps[0] : null;
                Layer(ctx, mat, tag, folder, cube != null ? cube.Map : null, "_EnvCube", null);
                SetF(mat, "_UseEnvCube", cube != null ? 1f : 0f);
                MaterialsFile.MapRef p = e.Map("baseColor");
                if (p != null) Layer(ctx, mat, tag, folder, p, "_PerturbTex", "_PerturbUV");
            }
        }

        /// The export shortens some names (GW2's "colora" / "uva" read "color" / "uv"): either is taken.
        static Vector4 Vec2Name(MaterialsFile.MaterialEntry e, string full, string shortName, Vector4 fb)
        {
            string n = e.Gw2.ContainsKey(full) ? full : shortName;
            return new Vector4((float)e.Const(n, 0, fb.x), (float)e.Const(n, 1, fb.y), (float)e.Const(n, 2, fb.z), (float)e.Const(n, 3, fb.w));
        }

        /// GW2 1728691 / 1728692 (ps read 2026-11-05: Jurisdiction), by its uniforms and layers.
        public static bool IsScrollLayer(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("uvb") && e.Gw2.ContainsKey("uvc") && e.Gw2.ContainsKey("colorb") && e.ExtraOf("scroll") != null;
        }

        /// GW2 1633567 (ps read 2026-11-05: Valiant Bulwark's dome), by its uniforms.
        public static bool IsShieldDome(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("dotfal") && e.Gw2.ContainsKey("deptfal") && e.Gw2.ContainsKey("edgeclr");
        }

        static void ShieldDome(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_UseShieldDome", 1f);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase", "_UseNormalMap" })
                SetF(mat, f, 0f);
            SetF(mat, "_Cutoff", 1f / 255f);   // AlphaRef (an engine value)
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            Layer(ctx, mat, tag, folder, e.Map("normal"), "_BumpMap", null);
            MaterialsFile.Extra m = e.ExtraOf("mask");
            Layer(ctx, mat, tag, folder, m != null ? m.Map : null, "_MaskTex", null);
            SetVec(mat, "_SdTint", Vec2Name(e, "tint", "tint", new Vector4(1, 1, 1, 0)));
            SetVec(mat, "_SdUvtile", Vec2Name(e, "uvtile", "uvtile", new Vector4(3, 3, 0, 0)));
            SetVec(mat, "_SdNscr", Vec2Name(e, "nscrtil", "nscrtil", new Vector4(0, 0, 1, 1)));
            SetVec(mat, "_SdFscr", Vec2Name(e, "fscrll", "fscrll", Vector4.zero));
            SetVec(mat, "_SdDotfal", Vec2Name(e, "dotfal", "dotfal", new Vector4(0.7f, 0.2f, 0.2f, 0.8f)));
            SetVec(mat, "_SdDepth", Vec2Name(e, "depth", "depth", new Vector4(75, 0, 0, 0)));
            SetVec(mat, "_SdDeptfal", Vec2Name(e, "deptfal", "deptfal", new Vector4(0, 0.7f, 1, 0.1f)));
            SetVec(mat, "_SdEdge", Vec2Name(e, "edgeclr", "edgeclr", new Vector4(0.5f, 0.5f, 0.5f, 1)));
        }

        /// GW2 1761021 (ps read 2026-11-05: Igniting Burst's torus), by its uniforms.
        public static bool IsBlendScroll(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("blnduv") || e.Gw2.ContainsKey("blnduva");
        }

        static void BlendScroll(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_UseBlendScroll", 1f);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase" })
                SetF(mat, f, 0f);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            MaterialsFile.Extra sc = e.ExtraOf("scroll");
            Layer(ctx, mat, tag, folder, sc != null ? sc.Map : null, "_SlScroll", null);
            SetVec(mat, "_SlUvA", Vec2Name(e, "uva", "uv", new Vector4(1, 1, 0, 0)));
            SetVec(mat, "_SlUvB", Vec2Name(e, "uvb", "uvb", new Vector4(1, 1, 0, 0)));
            SetVec(mat, "_SlColorA", Vec2Name(e, "colora", "color", Vector4.one));
            SetVec(mat, "_SlColorB", Vec2Name(e, "colorb", "colorb", Vector4.one));
            SetVec(mat, "_BsBlnA", Vec2Name(e, "blnduva", "blnduv", new Vector4(1, 1, 0, 0)));
            SetVec(mat, "_BsBlnB", Vec2Name(e, "blnduvb", "blnduvb", new Vector4(1, 1, 0, 0)));
            SetVec(mat, "_BsScroll", Vec2Name(e, "scroll", "scroll", Vector4.zero));
            SetVec(mat, "_BsFalloff", Vec2Name(e, "falloff", "falloff", new Vector4(0, 0.5f, 0, 0)));
        }

        static void ScrollLayer(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            bool straight = e.Blend != null && e.Blend.SrcRgb == 5;   // 1728692: SrcAlpha / InvSrcAlpha
            SetF(mat, "_UseScrollLayer", 1f);
            SetF(mat, "_SlMode", straight ? 1f : 0f);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase" })
                SetF(mat, f, 0f);
            SetF(mat, "_Cutoff", (float)e.AlphaCutoff);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            MaterialsFile.Extra sc = e.ExtraOf("scroll"), fr = e.ExtraOf("fresnel");
            Layer(ctx, mat, tag, folder, sc != null ? sc.Map : null, "_SlScroll", null);
            Layer(ctx, mat, tag, folder, fr != null ? fr.Map : null, "_SlFresnel", null);
            SetVec(mat, "_SlUvA", Vec2Name(e, "uva", "uv", new Vector4(1, 1, 0, 0)));
            SetVec(mat, "_SlUvB", Vec2Name(e, "uvb", "uvb", new Vector4(1, 1, 0, 0)));
            SetVec(mat, "_SlUvC", Vec2Name(e, "uvc", "uvc", new Vector4(1, 1, 0, 0)));
            SetVec(mat, "_SlColorA", Vec2Name(e, "colora", "color", Vector4.one));
            SetVec(mat, "_SlColorB", Vec2Name(e, "colorb", "colorb", Vector4.one));
            SetVec(mat, "_SlDepth", Vec2Name(e, "depth", "depth", new Vector4(17, 0, 0, 0)));
        }

        /// GW2 3199404 (ps read 2026-11-05: the swirl on a mesh, turning), by its uniforms.
        public static bool IsSwirlMesh(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("mult") && e.Gw2.ContainsKey("rotb") && e.ExtraOf("diffuseb") != null;
        }

        static void SwirlMesh(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_UseSwirlMesh", 1f);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase" })
                SetF(mat, f, 0f);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            MaterialsFile.Extra b = e.ExtraOf("diffuseb");
            Layer(ctx, mat, tag, folder, b != null ? b.Map : null, "_SwB", null);
            SetVec(mat, "_SwRot", Vec2Name(e, "rota", "rot", Vector4.zero));
            SetVec(mat, "_SwRotB", Vec2Name(e, "rotb", "rotb", Vector4.zero));
            SetVec(mat, "_SwColor", Vec2Name(e, "color", "color", Vector4.one));
            SetVec(mat, "_SwMult", Vec2Name(e, "mult", "mult", Vector4.one));
        }

        /// GW2 53745 (0) / 1601741 (1), ps read 2026-11-05: a ramp by |N.V| x a perturbed texture; -1 otherwise.
        public static int FresnelMode(MaterialsFile.MaterialEntry e)
        {
            if (CensusFrMode.TryGetValue(e.Amat, out int cfm)) return cfm;   // census batches 03 / 04
            if (e.ExtraOf("ramp") == null || !e.Gw2.ContainsKey("diffade")) return -1;
            // 1764413: ramp x a scrolled base x mask, no perturb
            if (e.ExtraOf("perturb") == null && e.ExtraOf("mask") != null && e.Gw2.ContainsKey("uvscr") && e.Gw2.Count == 2) return 2;
            if (e.ExtraOf("perturb") == null) return -1;
            // 574526 (read 2026-11-06): perturb uv1, mod uv2, mask uv3
            if (e.Gw2.ContainsKey("modptrb") && e.Gw2.ContainsKey("difptrb") && e.ExtraOf("mod") != null && e.ExtraOf("mask") != null) return 3;
            if (e.Gw2.ContainsKey("masptrb") && e.Gw2.ContainsKey("difptrb") && e.Gw2.ContainsKey("depdist")) return 1;
            if (e.Gw2.ContainsKey("perturb") && e.Gw2.Count == 2) return 0;
            if (e.Gw2.ContainsKey("perturb") && e.Gw2.ContainsKey("depdist") && e.Gw2.Count == 3) return 4;   // 2261284 (ps 11 read 2026-11-06)
            return -1;
        }

        static void Fresnel(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            int mode = FresnelMode(e);
            SetF(mat, "_UseFresnel", 1f);
            SetF(mat, "_FrMode", mode);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase" })
                SetF(mat, f, 0f);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            MaterialsFile.MapRef bc = e.Map("baseColor");
            Layer(ctx, mat, tag, folder, bc, "_MainTex", null);
            SetF(mat, "_FrBaseUV", bc != null ? Mathf.Clamp(bc.Uv, 0, 3) : 0);
            foreach (var kv in new[] { ("ramp", "_FrRamp", (string)null), ("perturb", "_FrPerturb", "_FrPerturbUV"), ("mask", "_FrMask", "_FrMaskUV") })
            {
                MaterialsFile.Extra x = e.ExtraOf(kv.Item1);
                Layer(ctx, mat, tag, folder, x != null ? x.Map : null, kv.Item2, kv.Item3);
            }
            SetVec(mat, "_FrPerturbAmt", new Vector4((float)e.Const(mode == 0 || mode == 4 ? "perturb" : "difptrb", 0, 0), (float)e.Const(mode == 3 ? "modptrb" : "masptrb", 0, 0), 0, 0));
            if (mode == 3)
            {
                MaterialsFile.Extra md = e.ExtraOf("mod");
                Layer(ctx, mat, tag, folder, md != null ? md.Map : null, "_DetailMod", "_FrModUV");
            }
            SetVec(mat, "_FrDiffade", new Vector4((float)e.Const("diffade", 0, 1), 0, 0, 0));
            SetF(mat, "_FrDepdist", (float)e.Const("depdist", 0, 17));
            SetVec(mat, "_FrUvscr", Vec2Name(e, "uvscr", "uvscr", new Vector4(1, 1, 0, 0)));
            CensusFresnelOpts(ctx, mat, tag, folder, e, mode);
        }

        /// GW2 1764285 (a decal box with the turning swirl) and 48765 (a 2x multiply decal), ps read 2026-11-05.
        static void VolDecalVariant(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            bool swirl = e.Amat == 1764285 || e.Amat == 1764438;
            SetF(mat, "_UseVolDecal", 1f);
            SetF(mat, "_VdMode", e.Amat == 1764438 ? 4f : swirl ? 1f : e.Amat == 53350 || IsVdAlpha(e) ? 3f : 2f);
            SetVec(mat, "_VdUvscale", Vec2Name(e, "uvscale", "uvscale", Vector4.one));   // 2: 48765 / 48841, 3: 53350
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase" })
                SetF(mat, f, 0f);
            SetF(mat, "_Cutoff", (float)e.AlphaCutoff);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            SetF(mat, "_ZWrite", 0f);
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            SetVec(mat, "_VdVolcove", Vec2Name(e, "volcove", "volcove", new Vector4(1, 0, 0, 0)));
            SetVec(mat, "_VdVolcolo", Vec2Name(e, "volcolo", "volcolo", Vector4.one));
            if (swirl)
            {
                MaterialsFile.Extra b = e.Extras.Count > 0 ? e.Extras[0] : null;
                Layer(ctx, mat, tag, folder, b != null ? b.Map : null, "_SwB", null);
                SetVec(mat, "_SwRot", Vec2Name(e, "rota", "rot", Vector4.zero));
                SetVec(mat, "_SwRotB", Vec2Name(e, "rotb", "rotb", Vector4.zero));
                SetVec(mat, "_SwColor", Vec2Name(e, "color", "color", Vector4.one));
                SetVec(mat, "_VdAdmult", Vec2Name(e, "admult", "admult", Vector4.one));
            }
        }

        /// GW2 1764334 (ps / vs read 2026-11-05: Blazing Edge), by its uniforms and layers.
        public static bool IsScreenFire(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("fadeadd") && e.ExtraOf("opacitytile") != null && e.ExtraOf("ramp") != null;
        }

        static void ScreenFire(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_UseScreenFire", 1f);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase" })
                SetF(mat, f, 0f);
            SetF(mat, "_Cutoff", (float)e.AlphaCutoff);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            Layer(ctx, mat, tag, folder, e.Map("normal"), "_BumpMap", null);
            foreach (var kv in new[] { ("ramp", "_SfRamp"), ("flow", "_SfFlow"), ("opacitytile", "_SfTile") })
            {
                MaterialsFile.Extra x = e.ExtraOf(kv.Item1);
                Layer(ctx, mat, tag, folder, x != null ? x.Map : null, kv.Item2, null);
            }
            SetVec(mat, "_SfFadeadd", Vec2Name(e, "fadeadd", "fadeadd", Vector4.one));
            SetF(mat, "_SfDepth", (float)e.Const("depthfa", 0, e.Const("depthf", 0, 4)));
        }

        /// GW2 57320 (ps read 2026-11-05: a rim glow coloured by the prop's ModelColor, white here).
        static void Rim(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_UseRimGlow", 1f);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase" })
                SetF(mat, f, 0f);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            bool ghost = IsGhost(e);
            Vector4 ghot = ghost ? Vec2Name(e, "ghotint", "ghotint", Vector4.one) : Vector4.one;
            // 16068 exports ghotint (0, 0, 0, 0): a runtime tint the game sets (as ModelColor); all zero is taken as unset (UNPROVEN)
            if (ghost && ghot == Vector4.zero) ghot = Vector4.one;
            SetVec(mat, "_RimModelColor", ghot);
            SetF(mat, "_RimDepth", ghost ? (float)e.Const("depfade", 0, e.Const("depdist", 0, 17)) : 17f);
            SetF(mat, "_RimOpacity", (float)e.Const("opacpwr", 0, e.Const("repfade", 0, 1)));   // 3331521 opacpwr (census batch 04); 1822663 repfade (06)
            if (IsRepRim(e)) SetVec(mat, "_RimModelColor", Vec2Name(e, "repcolr", "repcolr", Vector4.one));
            // 543769 (ps 58 read 2026-11-06): the strobe; materials.json spells the frequencies stafrev / stbfrev
            bool strobe = e.Gw2.ContainsKey("stafreq") || e.Gw2.ContainsKey("stafrev");
            double C1(string a, string b) => e.Const(e.Gw2.ContainsKey(a) ? a : b, 0, 0);
            SetF(mat, "_RimStrobeOn", strobe ? 1f : 0f);
            SetVec(mat, "_RimStrobe", strobe ? new Vector4((float)C1("stafreq", "stafrev"), (float)e.Const("stnthr", 0, 0), (float)C1("stbfreq", "stbfrev"), (float)e.Const("stint", 0, 0)) : Vector4.zero);
        }

        /// GW2 56081 (ps / vs read 2026-11-05: a lit sheen), by its uniforms.
        public static bool IsLitSheen(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("specscn") && e.Gw2.ContainsKey("spechin") && e.Gw2.ContainsKey("specmod") && e.ExtraOf("ramp") != null;
        }

        static void LitSheen(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_UseLitSheen", 1f);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase" })
                SetF(mat, f, 0f);
            SetF(mat, "_Cutoff", (float)e.AlphaCutoff);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            MaterialsFile.Extra r = e.ExtraOf("ramp");
            Layer(ctx, mat, tag, folder, r != null ? r.Map : null, "_RampTex", null);
            SetVec(mat, "_LsLobeA", new Vector4((float)e.Const("specadd", 0, 0.1), (float)e.Const("spechig", 0, 26), (float)e.Const("specmul", 0, 0.5), 0));
            SetVec(mat, "_LsLobeB", new Vector4((float)e.Const("specscn", 0, 0.1), (float)e.Const("spechin", 0, 26), (float)e.Const("specmut", 0, 0.5), 0));
            SetF(mat, "_LsSpecmod", (float)e.Const("specmod", 0, 1));
            SetVec(mat, "_LsDiffade", new Vector4((float)e.Const("diffade", 0, 1), 0, 0, 0));
        }

        /// GW2 1764470 (ps / vs read 2026-11-05; Firebrand's 1764474), by its uniforms and layers.
        public static bool IsProjFlow(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("macro") && e.Gw2.ContainsKey("modlpos") && e.ExtraOf("projtile") != null;
        }

        static void ProjFlow(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_UseProjFlow", 1f);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase" })
                SetF(mat, f, 0f);
            SetF(mat, "_Cutoff", (float)e.AlphaCutoff);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            // other blocks' slots: the shader is at Unity's 64-texture limit
            foreach (var kv in new[] { ("normalmap", "_PerturbTex"), ("projtile", "_SfTile"), ("flow", "_SfFlow") })
            {
                MaterialsFile.Extra x = e.ExtraOf(kv.Item1);
                Layer(ctx, mat, tag, folder, x != null ? x.Map : null, kv.Item2, null);
            }
            MaterialsFile.Extra cube = e.Cubemaps.Count > 0 ? e.Cubemaps[0] : null;
            Layer(ctx, mat, tag, folder, cube != null ? cube.Map : null, "_EnvCube", null);
            SetVec(mat, "_PfMacro", Vec2Name(e, "macro", "macro", new Vector4(0.002f, 0.005f, 0.05f, -0.02f)));
            SetVec(mat, "_PfOpacity", new Vector4((float)e.Const("opacity", 0, 1), 0, 0, 0));
        }

        public static int FlowStepMode(MaterialsFile.MaterialEntry e)
        {
            if (e.Gw2.ContainsKey("flrmmin") && e.Gw2.ContainsKey("flowamb") && e.Gw2.ContainsKey("lgtptrb") && e.Gw2.ContainsKey("shadlig")
                && e.ExtraOf("flow") != null && e.ExtraOf("flowramp") != null && e.ExtraOf("colramp") != null) return 0;   // 2418820
            if (e.Gw2.ContainsKey("smkmult") && e.Gw2.ContainsKey("gardpwr") && e.Gw2.ContainsKey("mskflow") && e.Gw2.ContainsKey("preflow")
                && e.ExtraOf("noise") != null && e.ExtraOf("flowb") != null) return 1;                                     // 2433047
            return -1;
        }
        
        static void FlowStep(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            int m = FlowStepMode(e);
            SetF(mat, "_UseFlowStep", 1f);
            SetF(mat, "_FsMode", m);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase", "_UseStep", "_UseNormalMap" })
                SetF(mat, f, 0f);
            SetF(mat, "_Cutoff", m == 0 ? (float)e.AlphaCutoff : 0f);   // AlphaRef; mode 1's ps has no discard
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            SetF(mat, "_ZWrite", 0f);
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            void X(string role, string tex) { MaterialsFile.Extra x = e.ExtraOf(role); Layer(ctx, mat, tag, folder, x != null ? x.Map : null, tex, null); }
            Vector4 V(string n, Vector4 fb) => Vec2Name(e, n, n, fb);
            float C(string n) => (float)e.Const(n, 0, 0.0);
            if (m == 0)
            {
                X("flow", "_FlowTex"); X("mask", "_MaskTex"); X("fresnel", "_RampTex"); X("shadow", "_IsRamp");
                X("maskb", "_FrMask"); X("flowramp", "_TwirlRamp"); X("colramp", "_TnRamp");
                Vector4 fl = V("flow", Vector4.one);
                SetVec(mat, "_FsA", new Vector4(C("floscrv"), C("floscru"), C("difscrv"), C("difscru")));
                SetVec(mat, "_FsB", new Vector4(fl.x, fl.y * fl.z, C("flowamb"), C("flowamt")));
                SetVec(mat, "_FsC", new Vector4(C("flrmmin"), C("flrmmax"), C("flomamt"), C("lgtptrb")));
                SetVec(mat, "_FsStep", V("step", new Vector4(0, 1, 0, 1)));
                Vector4 sc = V("stepcol", new Vector4(0, 1, 0, 0));
                SetVec(mat, "_FsD", new Vector4(C("depfade"), sc.x, sc.y, C("shadlig")));
                SetVec(mat, "_FsE", new Vector4(C("diffade"), 0, 0, 0));
                SetVec(mat, "_FsCol0", V("endcl", Vector4.one)); SetVec(mat, "_FsCol1", V("startcl", Vector4.one));
                SetVec(mat, "_FsCol2", V("botcol", Vector4.one)); SetVec(mat, "_FsCol3", V("topcol", Vector4.one));
            }
            else
            {
                X("mask", "_MaskTex"); X("noise", "_FireDetail"); X("flow", "_FlowTex"); X("flowb", "_FireFlowB"); X("ramp", "_RampTex");
                float A(string a, string b) => (float)(e.Gw2.ContainsKey(a) ? e.Const(a, 0, 0.0) : e.Const(b, 0, 0.0));
                SetVec(mat, "_FsA", new Vector4(A("flowtma", "flowtm"), C("flowtmb"), A("nsefla", "nsefl"), C("nseflb")));
                SetVec(mat, "_FsB", new Vector4(C("flbsc"), C("prefltm"), C("mskflow"), C("preflow")));
                SetVec(mat, "_FsC", new Vector4(C("difscrl"), C("light"), C("gardpwr"), C("gradmlt")));
                SetVec(mat, "_FsStep", V("step", new Vector4(0, 1, 0, 1)));
                SetVec(mat, "_FsE", new Vector4(C("smkmult"), 0, 0, 0));
                SetVec(mat, "_FsCol0", V("diffush", Vector4.one)); SetVec(mat, "_FsCol1", V("diffusl", Vector4.one));
            }
        }

        /// GW2 2477493 (ps 1 / vs 7 read 2026-11-06: Quick Retribution's flame): fire mode 5.
        public static bool IsQuickFire(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("shpeflw") && e.Gw2.ContainsKey("noisflw") && e.Gw2.ContainsKey("highpow") && e.Gw2.ContainsKey("maskflw")
                && e.Gw2.ContainsKey("colorl");
        }

        /// GW2 25628 (ps 30 read 2026-11-06): rgb = ramp(V.N).rgba x diffuse x fadeadd x diffade, One / InvSrcColor.
        public static bool IsRampColour(MaterialsFile.MaterialEntry e)
        {
            return e.Profile == "default" && e.ExtraOf("ramp") != null && e.Gw2.ContainsKey("fadeadd") && e.Gw2.ContainsKey("diffade")
                && e.Gw2.Count == 2;
        }

        /// Small per-AMAT corrections on the generic path (ports_meshC, read 2026-11-06).
        static void SetTweaks(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            if (e.Profile == "fx-alpha-glow")
            {
                // 44709 (ps 16): lit, a = ramp(V.N).r sat(2 T.a) diffade; no specular or reflection term
                MaterialsFile.Extra ramp = e.ExtraOf("ramp");
                if (ramp != null)
                {
                    Layer(ctx, mat, tag, folder, ramp.Map, "_RampTex", null);
                    SetF(mat, "_UseRamp", 1f);
                    SetF(mat, "_RampRGBA", 0f);
                }
                SetF(mat, "_SpecularStrength", 0f);
                SetF(mat, "_ReflectionStrength", 0f);
                SetF(mat, "_LightVolumeSpecular", 0f);
            }
            else if (e.Amat == 48835)
            {
                // 48835 (ps 21): the diffuse as it is, fogged; no lighting. Opaque: keeps its shadow pass
                SetF(mat, "_Unlit", 1f);
                SetF(mat, "_UseEmission", 0f);
                SetF(mat, "_UsePacked", 0f);
            }
            else if (IsRampColour(e))
            {
                SetF(mat, "_RampRGBA", 1f);
                float k = (float)(e.Const("fadeadd", 0, 1.0) * e.Const("diffade", 0, 1.0));
                SetColor(mat, "_Color", new Color(k, k, k, 1f));
                SetF(mat, "_AlphaScale", 1f);
            }
        }

        /// GW2 2351649 (ps 0 read 2026-11-06: Resolute / Piercing Stance's flame): fire mode 0 with a fresnel edge.
        public static bool IsFireEdge(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("fresnou") && e.Gw2.ContainsKey("froutpo") && e.Gw2.ContainsKey("firesfl") && e.Gw2.ContainsKey("colorl");
        }

        /// GW2 3670906 (ps 21 / vs 0 read 2026-11-06: Resolute / Piercing Stance's rippling sheath).
        public static bool IsRipple(MaterialsFile.MaterialEntry e)
        {
            // 2026-11-07 (census batches 17 / 31 / 54): 2282019 (the rip term alone) and the lit "rise" ripple models (3098674, 3753721,
            // 3780546/7, 2602183, 3270749, 3376102/3/4: opaque, lit) carry the same three; 3670906's sheath is the one with the flow
            // colour lerp (startcl / endcl) and a transparent blend
            // census phase 3: 2282019 joins as `_RpMode` 1 (_RpScl.w 1; the rip term alone, see Ripple)
            return e.Amat == 2282019 || e.Gw2.ContainsKey("ripanim") && e.Gw2.ContainsKey("sclspdn") && e.Gw2.ContainsKey("prtbrip")
                && e.Gw2.ContainsKey("startcl") && e.Gw2.ContainsKey("endcl") && e.Blend != null && e.Blend.SrcRgb != 0;
        }

        static void Ripple(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_UseRipple", 1f);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase" })
                SetF(mat, f, 0f);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            SetF(mat, "_ZWrite", 0f);
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            MaterialsFile.Extra fl = e.ExtraOf("flow"), tri = e.ExtraOf("perturbulk"), per = e.ExtraOf("flowulk");
            Layer(ctx, mat, tag, folder, fl != null ? fl.Map : null, "_FlowTex", null);
            Layer(ctx, mat, tag, folder, tri != null ? tri.Map : null, "_SfTile", null);
            Layer(ctx, mat, tag, folder, per != null ? per.Map : null, "_PerturbTex", null);
            float X(string n, double fb) => (float)e.Const(n, 0, fb);
            SetVec(mat, "_RpFlow", Vec2Name(e, "flow", "flow", new Vector4(1, 0, 0, 0)));
            SetVec(mat, "_RpA", new Vector4(X("flowamt", 1), X("diffade", 1), X("depfade", 0), X("ripanim", 0)));
            SetVec(mat, "_RpStep", new Vector4(X("stepmin", 0), X("stepmax", 1), (float)e.Const("stepcol", 0, 0), (float)e.Const("stepcol", 1, 1)));
            SetVec(mat, "_RpSclN", Vec2Name(e, "sclspdn", "sclspdn", Vector4.zero));
            SetVec(mat, "_RpSclF", Vec2Name(e, "sclspdf", "sclspdf", Vector4.zero));
            SetVec(mat, "_RpScl", new Vector4(X("minscl", 1), X("maxscl", 1), X("prtbrip", 0), 0));
            SetVec(mat, "_RpStart", Vec2Name(e, "startcl", "startcl", Vector4.one));
            SetVec(mat, "_RpEnd", Vec2Name(e, "endcl", "endcl", Vector4.one));
            if (e.Amat == 2282019)
            {
                // census phase 3 (batch 17 1c55, ps read 2026-11-07; One / InvSrcColor): `_RpMode` 1. t0 base (uv0), t1 mask (uv1 .r), t2 ramp
                // (|N.V|), t3 triplanar, t4 perturb (uv0). Roles by name when exported as 3670906's, else the extras in slot order (UNPROVEN)
                MaterialsFile.MapRef XM(int n) { return n < e.Extras.Count ? e.Extras[n].Map : null; }
                SetVec(mat, "_RpA", new Vector4(0, X("diffade", 1), 0, X("ripanim", 0)));
                SetVec(mat, "_RpScl", new Vector4(X("minscl", 1), X("maxscl", 1), X("prtbrip", 0), 1));
                MaterialsFile.Extra mk = e.ExtraOf("mask"), rp = e.ExtraOf("ramp");
                Layer(ctx, mat, tag, folder, mk != null ? mk.Map : XM(0), "_MaskTex", null);
                Layer(ctx, mat, tag, folder, rp != null ? rp.Map : XM(1), "_RampTex", null);
                if (tri == null) Layer(ctx, mat, tag, folder, XM(2), "_SfTile", null);
                if (per == null) Layer(ctx, mat, tag, folder, XM(3), "_PerturbTex", null);
                if (e.Extras.Count < 4) ctx.Warnings.Add(tag + ": 2282019 (ripple mode 1) with " + e.Extras.Count + " extras (4 maps expected)");
            }
        }

        /// GW2 451041 (read 2026-11-06: Hunter's Ward): an unlit cutout, 2 base x modxcol, perturbed (isect has depdist).
        public static bool IsModxCut(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("modxcol") && e.Gw2.ContainsKey("difptrb") && e.Gw2.ContainsKey("diffade") && !e.Gw2.ContainsKey("depdist")
                && !e.Gw2.ContainsKey("depptrb") && e.ExtraOf("perturb") != null;
        }

        static void ModxCut(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_UseModxCut", 1f);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase" })
                SetF(mat, f, 0f);
            MaterialsFile.MapRef bc = e.Map("baseColor");
            Layer(ctx, mat, tag, folder, bc, "_MainTex", "_MainTexUV");
            MaterialsFile.Extra pt = e.ExtraOf("perturb");
            MaterialsFile.Extra mk = e.ExtraOf("mask");   // t1 (.r)
            Layer(ctx, mat, tag, folder, pt != null ? pt.Map : null, "_PerturbTex", "_PerturbUV");
            Layer(ctx, mat, tag, folder, mk != null ? mk.Map : null, "_MaskTex", "_MaskUV");
            if (mk == null) ctx.Warnings.Add(tag + ": 451041 cutout without its mask layer");
            SetVec(mat, "_MxCol", new Vector4((float)e.Const("modxcol", 0, 0.5), (float)e.Const("modxcol", 1, 0.5), (float)e.Const("modxcol", 2, 0.5), 1));
            SetVec(mat, "_MxDif", new Vector4((float)e.Const("difptrb", 0, 0), (float)e.Const("diffade", 0, 1), 0, 0));
        }

        /// GW2 55890 (read 2026-11-06: Purification): the generic step, premultiplied (One / InvSrcColor), unlit.
        public static bool IsStepPremul(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.Count == 2 && e.Gw2.ContainsKey("stepmin") && e.Gw2.ContainsKey("stepcol") && e.ExtraOf("mask") == null
                && e.Blend != null && e.Blend.SrcRgb == 2 && e.Blend.DstRgb == 4;
        }

        static void StepPremul(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_Unlit", 1f);
            SetF(mat, "_UseStep", 1f);
            SetF(mat, "_StepMin", (float)e.Const("stepmin", 0, 0.75));
            SetVec(mat, "_StepCol", new Vector4((float)e.Const("stepcol", 0, 1), (float)e.Const("stepcol", 1, 1), (float)e.Const("stepcol", 2, 1), (float)e.Const("stepcol", 3, 0)));
            SetF(mat, "_AlphaPremultiply", 1f);
            SetF(mat, "_GammaBlend", 0f);
            SetF(mat, "_SoftFade", 0f);
            SetF(mat, "_AlphaTest", 0f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask" }) SetF(mat, f, 0f);
            SetF(mat, "_AdditiveFog", 1f);
            ApplyRawBlend(mat, e.Blend);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
        }

        /// Volume decals read 2026-11-06: 5 = 849542 (glow stepped by the diffuse alpha), 6 = 1195170 (parallax
        /// scroll), 7 = 54720 / 54721 (53435 without the step: One / InvSrcAlpha, volcolo / volcove alone). 0: none.
        public static int VolDecalMode(MaterialsFile.MaterialEntry e)
        {
            if (!e.Gw2.ContainsKey("volcove")) return 0;
            // ports_voldecal (read 2026-11-06), tested before 5: 958125 has glowcol + stepmax too
            if (e.Gw2.ContainsKey("scalep") && e.Gw2.ContainsKey("speedp") && e.ExtraOf("perturbmask") != null) return 14;   // 779685
            if (e.Gw2.ContainsKey("glocol") && e.Gw2.ContainsKey("gloscrl") && e.Gw2.ContainsKey("goffset")) return 13;      // 957604
            if (e.Gw2.ContainsKey("pertuvs") && e.Gw2.ContainsKey("pertrbm") && e.Gw2.ContainsKey("glow")) return 12;        // 1998302
            if (e.Gw2.ContainsKey("decscl") && e.Gw2.ContainsKey("ptscrll")) return 11;                                       // 958125
            if (e.Gw2.ContainsKey("decptrb") && e.Gw2.ContainsKey("panimu")) return 10;                                       // 544825
            if (e.Gw2.ContainsKey("scaleuv") && e.Gw2.ContainsKey("step") && e.Gw2.ContainsKey("volcolo")) return 9;          // 1009591
            if (e.Gw2.ContainsKey("stepcol") && e.Gw2.ContainsKey("stepmin") && e.Gw2.ContainsKey("volcolo") && e.ExtraOf("tex") == null
                && !e.Gw2.ContainsKey("rot") && !e.Gw2.ContainsKey("uvscale")) return 8;                                       // 54170 / 54693
            if (e.Gw2.ContainsKey("glowcol") && e.Gw2.ContainsKey("stepmax")) return 5;
            if (e.Gw2.ContainsKey("paraper") && e.Gw2.ContainsKey("pardist")) return 6;
            if (e.Gw2.ContainsKey("volcolo") && e.Gw2.Count == 2 && e.ExtraOf("tex") == null
                && e.Blend != null && e.Blend.SrcRgb == 2 && e.Blend.DstRgb == 6) return 7;
            return 0;
        }

        static void VolDecalNew(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            int vm = VolDecalMode(e);
            SetF(mat, "_UseVolDecal", 1f);
            SetF(mat, "_VdMode", vm);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase" })
                SetF(mat, f, 0f);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            SetF(mat, "_ZWrite", 0f);
            bool alphaRef = vm == 6 || vm == 8 || vm == 9 || vm == 10 || vm == 12;   // an AlphaRef discard (.25 in materials.json)
            SetF(mat, "_Cutoff", alphaRef ? (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255) : 1f / 255f);
            SetF(mat, "_UnityScale", ctx.UnityScale);
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            SetVec(mat, "_VdVolcove", Vec2Name(e, "volcove", "volcove", new Vector4(1, 0, 0, 0)));
            SetVec(mat, "_VdVolcolo", Vec2Name(e, "volcolo", "volcolo", Vector4.one));
            float X(string n, double fb) => (float)e.Const(n, 0, fb);
            if (vm == 5)
            {
                Layer(ctx, mat, tag, folder, e.Map("emissionMap"), "_VdTex", null);   // t1: the glow colour
                SetVec(mat, "_VdStepmin", new Vector4(X("stepmin", 0), X("stepmax", 1), 0, 0));
                SetVec(mat, "_SwColor", Vec2Name(e, "glowcol", "glowcol", Vector4.one));
            }
            else if (vm == 6)
            {
                MaterialsFile.Extra pt = e.ExtraOf("perturb"), mk = e.ExtraOf("mask");
                Layer(ctx, mat, tag, folder, pt != null ? pt.Map : null, "_VdTex", null);
                Layer(ctx, mat, tag, folder, mk != null ? mk.Map : null, "_MaskTex", null);
                SetVec(mat, "_VdStepmin", new Vector4(X("stepmin", 0.75), X("stepmas", X("stepmax", 1)), 0, 0));
                SetVec(mat, "_PxScroll", new Vector4(X("uscroll", 0), X("vscroll", 0), X("maskper", 0), 0));
                SetVec(mat, "_PxPar", new Vector4(X("paraper", 0), X("pardist", 0), 0, 0));
                SetVec(mat, "_PxAdd", Vec2Name(e, "addcol", "addcol", Vector4.zero));
            }
            MaterialsFile.MapRef Ex(string role) { MaterialsFile.Extra x = e.ExtraOf(role); return x != null ? x.Map : null; }
            float C(string n, int k, double fb) => (float)e.Const(n, k, fb);
            switch (vm)
            {
                case 8:
                    SetVec(mat, "_VdStepcol", Vec2Name(e, "stepcol", "stepcol", new Vector4(1, 0, 0, 0)));
                    SetVec(mat, "_VdStepmin", new Vector4(X("stepmin", 0.9), 0, 0, 0));
                    if (e.Gw2.ContainsKey("alphoff"))
                    {
                        // 53817 (census batch 01, ps read 2026-11-07): a x sat(mask.r mask.a + alphoff) before the step
                        SetF(mat, "_VdSub", 1f);
                        Layer(ctx, mat, tag, folder, Ex("mask"), "_MaskTex", null);
                        SetVec(mat, "_VdAdmult", new Vector4(0, 0, X("alphoff", 0), 0));
                    }
                    break;
                case 9:
                    Layer(ctx, mat, tag, folder, Ex("mask"), "_MaskTex", null);
                    SetVec(mat, "_VdUvscale", new Vector4(C("scaleuv", 0, 0.005), C("scaleuv", 1, 0.005), 0, 0));
                    SetVec(mat, "_VdStepmin", new Vector4(C("step", 0, 0.2), C("step", 1, 0.75), 0, 0));
                    break;
                case 10:
                    Layer(ctx, mat, tag, folder, Ex("perturb") ?? e.Map("normal"), "_VdTex", null);
                    SetVec(mat, "_PxScroll", new Vector4(X("panimu", 0), X("panimv", 0), X("decptrb", 0), 0));
                    break;
                case 11:
                    Layer(ctx, mat, tag, folder, Ex("mask"), "_MaskTex", null);
                    Layer(ctx, mat, tag, folder, Ex("perturb"), "_VdTex", null);
                    SetVec(mat, "_VdStepmin", new Vector4(X("stepmin", 0.9), X("stepmax", 1), 0, 0));
                    SetVec(mat, "_PxScroll", new Vector4(C("ptscrll", 0, 0), C("ptscrll", 1, 0), X("perturb", 0), X("decscl", 1)));
                    break;
                case 12:
                    Layer(ctx, mat, tag, folder, Ex("mask"), "_MaskTex", null);
                    Layer(ctx, mat, tag, folder, Ex("perturb"), "_VdTex", null);
                    SetVec(mat, "_VdUvscale", Vec2Name(e, "scaleuv", "scaleuv", Vector4.zero));
                    SetVec(mat, "_PxScroll", Vec2Name(e, "pertuvs", "pertuvs", Vector4.zero));
                    SetVec(mat, "_PxPar", new Vector4(X("perturb", 0), X("pertrbm", 0), 0, 0));
                    SetVec(mat, "_VdStepmin", new Vector4(C("glow", 0, 0.78), C("glow", 1, 0.8), 0, 0));
                    SetVec(mat, "_VdAdmult", new Vector4(C("glow", 2, 0), X("opacity", 1), 0, 0));
                    SetVec(mat, "_SwColor", Vec2Name(e, "glowcol", "glowcol", Vector4.one));
                    if (C("glow", 2, 0) == 0 && C("scaleuv", 0, 0) == 0)
                        ctx.Warnings.Add(tag + ": 1998302 decal exported with glow.z 0 and scaleuv 0: it adds nothing as stored");
                    break;
                case 13:
                    Layer(ctx, mat, tag, folder, e.Map("emissionMap"), "_MainTex", null);   // the glow (no baseColor)
                    Layer(ctx, mat, tag, folder, Ex("mask"), "_MaskTex", null);
                    Layer(ctx, mat, tag, folder, Ex("perturb"), "_VdTex", null);
                    Layer(ctx, mat, tag, folder, Ex("smoothstep"), "_SwB", null);
                    SetVec(mat, "_SwColor", Vec2Name(e, "glocol", "glocol", Vector4.one));
                    SetVec(mat, "_PxScroll", new Vector4(C("gloscl", 0, 1), C("gloscl", 1, 1), C("goffset", 0, 0.5), C("goffset", 1, 0.5)));
                    SetVec(mat, "_PxPar", new Vector4(X("perturb", 0), X("pscale", 1), X("gloscrl", 0), 0));
                    SetVec(mat, "_VdAdmult", new Vector4(X("glowbri", 2), X("diffade", 1), 0, 0));   // census batch 07: 2759351 (957604: 2, 1)
                    break;
                case 14:
                    if (e.Amat == 2502999)
                    {
                        // census batch 01 (ps read 2026-11-07): 779685's front end, alpha-blended out (SrcAlpha / InvSrcAlpha, AlphaRef)
                        SetF(mat, "_VdSub", 1f);
                        SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
                    }
                    Layer(ctx, mat, tag, folder, Ex("perturb"), "_VdTex", null);
                    Layer(ctx, mat, tag, folder, Ex("perturbmask"), "_MaskTex", null);
                    SetVec(mat, "_PxPar", new Vector4(X("perturb", 0), X("scalep", 1), X("speedp", 0), 0));
                    break;
            }
        }

        /// GW2 19939 (ps read 2026-11-05): 57320's rim glow coloured by ghotint, faded over depfade.
        public static bool IsGhost(MaterialsFile.MaterialEntry e)
        {
            // 2026-11-07 (census batch 12): 2699910 / 2741450 / 3060625 / 3172275 / 2472089 carry ghotint + a depth constant too but are
            // other shaders (a double rim, dyes, scan lines): only those without drimpow / nrmstr / hsmnta are 57320's rim glow
            if (e.Gw2.ContainsKey("drimpow") || e.Gw2.ContainsKey("nrmstr") || e.Gw2.ContainsKey("hsmnta")) return false;
            // 16068 (census batch 06, ps read 2026-11-07): = 57320 with ModelColor named ghotint, no depth constant (the literal 17)
            if (e.Amat == 16068) return true;
            return e.Gw2.ContainsKey("ghotint") && (e.Gw2.ContainsKey("depfade") || e.Gw2.ContainsKey("depdist"));   // 543769: depdist
        }

        /// GW2 43744 (ps read 2026-11-05): the base, alpha the stepped mask.R x base.a (stepmin / stepcol only).
        public static bool IsStepMask(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("stepmin") && e.Gw2.ContainsKey("stepcol") && e.Gw2.Count == 2 && e.ExtraOf("mask") != null
                && e.Map("baseColor") != null;
        }

        static void StepMask(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            Vector2Int smo = CensusStepMask.TryGetValue(e.Amat, out Vector2Int so) ? so : Vector2Int.zero;
            SetF(mat, "_StepMaskSrc", smo.x);
            SetF(mat, "_StepMaskOut", smo.y);
            SetF(mat, "_UseStepMask", 1f);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase", "_UseStep" })
                SetF(mat, f, 0f);
            SetF(mat, "_Cutoff", 1f / 255f);   // AlphaRef (an engine value)
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            MaterialsFile.Extra m = e.ExtraOf("mask");
            Layer(ctx, mat, tag, folder, m != null ? m.Map : null, "_MaskTex", "_MaskUV");   // the shared mask slot (64-texture limit)
            SetF(mat, "_StepMin", (float)e.Const("stepmin", 0, e.Const("step", 0, 0.5)));   // 57059 names it step
            SetVec(mat, "_StepCol", Vec2Name(e, "stepcol", "stepcol", Vector4.one));
            if (smo.x == 2)
            {
                Layer(ctx, mat, tag, folder, e.Extras.Count > 1 ? e.Extras[1].Map : null, "_VdTex", null);   // the second mask (t2, uv0): UNPROVEN slot
                SetF(mat, "_MaskUV", 1f);
                SetF(mat, "_AlphaScale", (float)e.Const("fadedif", 0, 1));
            }
            if (smo.x == 5)
            {
                // GW2 841306 (see GW2Core.cginc): the diffuse perturbed by the perturb (uv1), alpha x diffade, the depth fade over
                // perturb.x perturb.y x depptrb x depdist (GW2 units) ^ deppow
                // 2026-11-10: difptrb / depptrb are vectors (scale, scroll u, scroll v, strength: the ps's cb4 / cb7), not scalars:
                // their x (the scale, 1) as the strength smeared the ley lines' bolts over the whole texture (invisible). GW2's v
                // runs down, so the v scrolls flip.
                MaterialsFile.Extra pe = e.ExtraOf("perturb");
                Layer(ctx, mat, tag, folder, pe != null ? pe.Map : null, "_PerturbTex", "_PerturbUV");
                SetF(mat, "_PerturbSigned", 1f);
                SetF(mat, "_PerturbUV", 1f);   // uv1 in both ps
                float C(string n, int k, double fb) => (float)e.Const(n, k, fb);
                SetF(mat, "_BasePtrb", C("difptrb", 3, 0.0));
                SetVec(mat, "_PerturbScroll", new Vector4(C("difptrb", 1, 0.0), -C("difptrb", 2, 0.0), C("difptrb", 0, 1.0), 0f));
                SetVec(mat, "_SmDif", e.Gw2.ContainsKey("difscrl")   // 3707542 (cb4): uv0 x xy + zw t
                    ? new Vector4(C("difscrl", 0, 1.0), C("difscrl", 1, 1.0), C("difscrl", 2, 0.0), -C("difscrl", 3, 0.0))
                    : new Vector4(1f, 1f, 0f, 0f));
                SetVec(mat, "_SmDep", new Vector4(C("depptrb", 0, 1.0), C("depptrb", 1, 0.0), -C("depptrb", 2, 0.0), e.Amat == 3707542 ? 0f : 1f));
                SetF(mat, "_AlphaScale", C("diffade", 0, 1.0));
                SetF(mat, "_DepDist", C("depptrb", 3, 1.0) * C("depdist", 0, 34.0) * ctx.UnityScale);
                SetF(mat, "_DepPow", (float)e.Const("deppow", 0, 1.0));
                // castlemist's (2026-11-10, the user: the ley lines are "a major component of the map"): GW2's step over the stored
                // vertex alpha (0.25 / 0) leaves Comosus Isle's ley-line bolts at ~0.13 opacity, yet the game shows them bright
                SetF(mat, "_SmLift", e.Amat == 841306 ? 0.75f : 0f);
                SetF(mat, "_StepMin", (float)e.Const("stepmin", 0, 0.5));
            }
            if (smo.y == 2)
            {
                mat.renderQueue = (int)RenderQueue.AlphaTest + e.RenderQueueOffset;
                mat.SetShaderPassEnabled("ShadowCaster", true);
                mat.SetOverrideTag("RenderType", "TransparentCutout");
                SetF(mat, "_ZWrite", 1f);
            }
        }

        /// GW2 2476898 (ps read 2026-11-05: a symbol's swirling ground pattern), by its uniforms.
        public static bool IsTunnel(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("ntunnel") && e.Gw2.ContainsKey("nscroll") && e.Gw2.ContainsKey("scaleuv");
        }

        static void Tunnel(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_UseTunnel", 1f);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase" })
                SetF(mat, f, 0f);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            MaterialsFile.Extra ramp = e.ExtraOf("ramp");
            Layer(ctx, mat, tag, folder, ramp != null ? ramp.Map : null, "_TnRamp", null);
            float X(string n, double fb) => (float)e.Const(n, 0, fb);
            SetVec(mat, "_TnScale", new Vector4((float)e.Const("scaleuv", 0, 0.0022), (float)e.Const("scaleuv", 1, 0.0022), X("nscroll", 0), X("ntunnel", 0)));
            SetVec(mat, "_TnStep", new Vector4(X("xstplow", 0), X("ystplow", 0), X("pulspee", 0), X("stepmax", 1)));
            SetVec(mat, "_TnFade", new Vector4(X("depdist", 20), X("thickne", 0), X("neardis", 10), X("fardist", 50)));
            SetVec(mat, "_TnEdge", new Vector4(X("edgehar", 1), X("glowint", 1), 0, 0));
            SetVec(mat, "_TnDiffade", new Vector4(X("diffade", 1), 0, 0, 0));
        }

        /// GW2 53435 (ps read 2026-11-05: a symbol's ground rune), by its uniforms.
        static readonly string[] VolDecalConstants = { "volcolo", "volcove", "stepcol", "stepmin" };
        static readonly string[] VolDecalProps = { "_VdVolcolo", "_VdVolcove", "_VdStepcol", "_VdStepmin" };

        public static bool IsVolDecal(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("volcolo") && e.Gw2.ContainsKey("volcove") && e.Gw2.ContainsKey("stepcol")   // 48841 has volcolo / volcove too: a multiply decal
                && !e.Gw2.ContainsKey("uvscale")   // 1764438: the rune swirl (VolDecalVariant mode 4)
                // 2026-11-06: 53435 has its tex extra; 54170 / 54693 (no extras) are mode 8; 1764285 (rot) is mode 1
                && e.ExtraOf("tex") != null && !e.Gw2.ContainsKey("rot");
        }

        /// GW2 53350 / 48371 / 53520 (read 2026-11-05 / -06: instruction-identical alpha decals; 53520 fogs to black,
        /// which _AdditiveFog covers): volcolo / volcove alone under SrcAlpha / InvSrcAlpha or One.
        public static bool IsVdAlpha(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("volcolo") && e.Gw2.ContainsKey("volcove") && e.Gw2.Count == 2 && e.Extras.Count == 0
                && e.Blend != null && e.Blend.SrcRgb == 5 && (e.Blend.DstRgb == 6 || e.Blend.DstRgb == 2);
        }

        static void VolDecal(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_UseVolDecal", 1f);
            SetF(mat, "_VdMode", 0f);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase" })
                SetF(mat, f, 0f);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            SetF(mat, "_ZWrite", 0f);
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            MaterialsFile.Extra tex = e.ExtraOf("tex");
            Layer(ctx, mat, tag, folder, tex != null ? tex.Map : null, "_VdTex", null);
            if (tex == null) ctx.Warnings.Add(tag + ": volume decal without its tex (step masks)");
            for (int k = 0; k < VolDecalConstants.Length; ++k)
            {
                string n = VolDecalConstants[k];
                SetVec(mat, VolDecalProps[k], new Vector4((float)e.Const(n, 0, 1), (float)e.Const(n, 1, 0), (float)e.Const(n, 2, 0), (float)e.Const(n, 3, 0)));
            }
            if (e.Amat == 1821810)
            {
                // census batch 01 (ps read 2026-11-07): a scalar step on tex.r, the pulse constant 0.022472, AlphaRef; rgb not x s
                SetF(mat, "_VdSub", 1f);
                SetVec(mat, "_VdAdmult", new Vector4(0, 0, 0, 0.022472f));
                SetF(mat, "_Cutoff", (float)System.Math.Max(e.AlphaCutoff, 1.0 / 255));
            }
        }

        /// GW2 53672 / 2476899 / 2476900 (ps read 2026-11-05: the Guardian symbols' rings), told apart by
        /// their uniforms. The mode by what colours them: modxcol (0), glowint (1), else the ramp alone (2).
        static readonly string[] IsectConstants = { "diffade", "glowint", "modxcol", "difptrb", "stepmin", "stepmax", "depdist", "depptrb" };

        public static bool IsIsect(MaterialsFile.MaterialEntry e)
        {
            // 2026-11-10: 841306 carries the same four (+ stepmin, deppow) but is a step-mask source (CensusStepMask)
            return e.Gw2.ContainsKey("depdist") && e.Gw2.ContainsKey("depptrb") && e.Gw2.ContainsKey("difptrb") && e.Gw2.ContainsKey("diffade")
                && !CensusStepMask.ContainsKey(e.Amat);
        }

        static void Isect(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            // 2026-11-07 (census batch 03, ps read): 43834 / 54361 / 57535 carry neither modxcol nor glowint and are mode 0 without the
            // tint (rgb = T, no x 2); the ramp (mode 2) needs its step (stepmin / stepmax)
            int mode = e.Gw2.ContainsKey("modxcol") ? 0 : e.Gw2.ContainsKey("glowint") ? 1
                     : e.Gw2.ContainsKey("stepmin") || e.Gw2.ContainsKey("stepmax") ? 2 : 0;
            SetF(mat, "_UseIsect", 1f);
            SetF(mat, "_IsectMode", mode);
            // census batch 03: 57535 / 57918 mask the alpha by mask(uv1).g (_FrMask; 57918 stepped); 1423518 fogs to the fog colour
            SetF(mat, "_IsMaskMode", e.Amat == 57535 ? 1f : e.Amat == 57918 ? 2f : 0f);
            SetF(mat, "_AdditiveFog", e.Amat == 1423518 ? 0f : 1f);
            if (e.Amat == 57535 || e.Amat == 57918)
                Layer(ctx, mat, tag, folder, (e.ExtraOf("mask") ?? e.ExtraOf("tex"))?.Map, "_FrMask", null);
            SetF(mat, "_Unlit", 1f);
            foreach (string f in new[] { "_UseEmission", "_UsePacked", "_UseRamp", "_UseMask", "_UseVertexColor", "_AlphaTest", "_AlphaPremultiply", "_PremultipliedBase" })
                SetF(mat, f, 0f);
            SetF(mat, "_Cutoff", (float)e.AlphaCutoff);
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            MaterialsFile.Extra per = e.ExtraOf("perturb"), ramp = e.ExtraOf("ramp");
            Layer(ctx, mat, tag, folder, per != null ? per.Map : null, "_IsPerturb", null);
            Layer(ctx, mat, tag, folder, ramp != null ? ramp.Map : null, "_IsRamp", null);
            if (per == null) ctx.Warnings.Add(tag + ": intersection fade without its perturb map");
            if (mode > 0 && ramp == null) ctx.Warnings.Add(tag + ": intersection fade (ramp mode) without its ramp");
            Vector4 V(string n, Vector4 fb) => new Vector4((float)e.Const(n, 0, fb.x), (float)e.Const(n, 1, fb.y), (float)e.Const(n, 2, fb.z), (float)e.Const(n, 3, fb.w));
            SetVec(mat, "_IsDepth", new Vector4((float)e.Const("depdist", 0, 25), (float)e.Const("depptrb", 0, 0), 0, 0));
            SetVec(mat, "_IsDifptrb", V("difptrb", Vector4.zero));
            SetVec(mat, "_IsStep", e.Amat == 57918 ? new Vector4((float)e.Const("stepmin", 0, 0.75), 0, (float)e.Const("stepcol", 0, 1), (float)e.Const("stepcol", 3, 0))
                                                   : new Vector4((float)e.Const("stepmin", 0, 0), (float)e.Const("stepmax", 0, 1), 0, 0));
            SetVec(mat, "_IsGlowint", V("glowint", Vector4.one));
            SetVec(mat, "_IsModxcol", e.Gw2.ContainsKey("modxcol") ? V("modxcol", Vector4.one) : new Vector4(0.5f, 0.5f, 0.5f, 1));   // 2 x 0.5: T alone
            SetVec(mat, "_IsDiffade", V("diffade", Vector4.one));
        }

        /// GW2 1601525's constants (ps 35 read 2026-11-05: the Tome of Justice's book), told apart by
        /// its uniforms so an AMAT with the same code gets the same block.
        static readonly string[] FlowEdgeConstants = { "lclflw", "wscoord", "flwamt", "smclrop", "edgclr", "dpthfd", "opacity" };
        static readonly string[] FlowEdgeProps = { "_FeLclflw", "_FeWscoord", "_FeFlwamt", "_FeSmclrop", "_FeEdgclr", "_FeDpthfd", "_FeOpacity" };

        public static bool IsFlowEdge(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("smclrop") && e.Gw2.ContainsKey("edgclr") && e.Gw2.ContainsKey("wscoord") && e.Gw2.ContainsKey("lclflw");
        }

        /// The flow-edge block (GW2Core.cginc's header: _UseFlowEdge): unlit, alpha-blended by the
        /// material's own blend, alpha-tested at AlphaRef inside the block. Textures: the base colour
        /// (t1), "normalmap" (t0, V8U8 kept as s + 128), "projtile" (t2), "flow" (t3); constants raw.
        static void FlowEdge(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_UseFlowEdge", 1f);
            SetF(mat, "_Unlit", 1f);
            SetF(mat, "_UseEmission", 0f);
            SetF(mat, "_UsePacked", 0f);
            SetF(mat, "_UseRamp", 0f);
            SetF(mat, "_UseMask", 0f);
            SetF(mat, "_UseVertexColor", 0f);
            SetF(mat, "_AlphaTest", 0f);          // the block clips at AlphaRef itself
            SetF(mat, "_AlphaPremultiply", 0f);
            SetF(mat, "_PremultipliedBase", 0f);
            SetF(mat, "_Cutoff", (float)e.AlphaCutoff);   // GW2's runtime AlphaRef is not in the export
            // Blended (GW2 draws it in its blended pass): the transparent queue, no depth-texture pass. In
            // the alpha-test range Unity drew the book into _CameraDepthTexture, its own depth fade then
            // compared it with itself and faded it out entirely (2026-11-05).
            mat.renderQueue = Mathf.Max(mat.renderQueue, (int)RenderQueue.Transparent + e.RenderQueueOffset);
            mat.SetShaderPassEnabled("ShadowCaster", false);
            mat.SetOverrideTag("RenderType", "Transparent");
            Layer(ctx, mat, tag, folder, e.Map("baseColor"), "_MainTex", null);
            var missing = new List<string>();
            foreach (var kv in new[] { ("normalmap", "_FeNormal"), ("projtile", "_FeProj"), ("flow", "_FeFlow") })
            {
                MaterialsFile.Extra x = e.ExtraOf(kv.Item1);
                if (x == null) { missing.Add(kv.Item1); continue; }
                Layer(ctx, mat, tag, folder, x.Map, kv.Item2, null);
            }
            if (e.Map("baseColor") == null) missing.Add("diffuse");
            if (missing.Count > 0) ctx.Warnings.Add(tag + ": flow-edge (1601525) missing " + string.Join(", ", missing));
            for (int k = 0; k < FlowEdgeConstants.Length; ++k)
            {
                string n = FlowEdgeConstants[k];
                SetVec(mat, FlowEdgeProps[k], new Vector4((float)e.Const(n, 0, 0), (float)e.Const(n, 1, 0), (float)e.Const(n, 2, 0), (float)e.Const(n, 3, 0)));
            }
            if (e.Const("opacity", 0, 1) <= 0) ctx.Warnings.Add(tag + ": flow-edge opacity is 0 as stored: its clips fade it in");
        }

        /// 2026-10-26: the noise-particle fire's uniforms (977200's code; 740416, Mad King's Labyrinth's
        /// braziers 71674, is not in the shader table: its default profile drew the tiling noise as square
        /// sprites). ps 34 read: mask x noise(scale) x noise(scaleb) x 4, coloured by colorl / colorh.
        static bool IsNoiseFire(MaterialsFile.MaterialEntry e)
        {
            return e.Gw2.ContainsKey("scaleb") && e.Gw2.ContainsKey("colorh") && e.Gw2.ContainsKey("colorl") && e.Gw2.ContainsKey("speedp");
        }

        /// GW2 fx-fire (740364, 965703, 977200, 1171331; port_fire/SPEC.md, formulas in GW2Core.cginc's
        /// fire block): unlit, premultiplied (One / InvSrcAlpha), the colour and alpha computed by the
        /// shader. The shader is told apart by its uniforms (an AMAT with the same code gets the same
        /// mode), else by the AMAT. GW2 constants go in raw (SetVec: no sRGB conversion).
        static void Fire(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e,
                         bool particle = false)
        {
            int mode = CensusFireMode.TryGetValue(e.Amat, out int cfm) ? cfm   // census batches 09 / 10: the read mode they vary
                     : IsQuickFire(e) ? 5 : IsFireEdge(e) ? 4
                     : e.Gw2Vectors.ContainsKey("firesfl") || e.Gw2Vectors.ContainsKey("flowbuv") ? 0
                     : e.Gw2Vectors.ContainsKey("rampstp") ? 1
                     : e.Gw2Vectors.ContainsKey("dyedot") ? 3
                     : e.Gw2Vectors.ContainsKey("scaleb") || IsNoiseFire(e) ? 2
                     : e.Amat == 965703 ? 1 : e.Amat == 977200 ? 2 : e.Amat == 1171331 ? 3 : 0;
            SetF(mat, "_UseFire", 1f);
            SetF(mat, "_FireMode", mode);
            SetF(mat, "_FireNoEdge", e.Amat == 2037995 ? 1f : 0f);   // its vertex shader passes no normal
            SetF(mat, "_Unlit", 1f);
            SetF(mat, "_AlphaPremultiply", 0f);   // the shader's rgb is already x its coverage
            SetF(mat, "_PremultipliedBase", 0f);
            SetF(mat, "_AdditiveFog", 1f);        // premultiplied: fog to black = GW2's x (1 - fog)
            SetF(mat, "_UseEmission", 0f);
            SetF(mat, "_UsePacked", 0f);
            SetF(mat, "_UseRamp", 0f);            // the ramp is read by the fire block, not the alpha shaping
            SetF(mat, "_UseMask", 0f);
            SetF(mat, "_UseVertexColor", 0f);     // modes 2 / 3 apply the vertex colour themselves
            SetF(mat, "_AlphaTest", 0f);

            // The shape / noise: the export's raw "diffuse" extra (linear); older exports: BaseColor
            // (imported sRGB, so slightly darker than GW2). 1171331's noise is the "fire" layer.
            MaterialsFile.Extra diffuse = e.ExtraOf("diffuse");
            MaterialsFile.MapRef shape = diffuse != null ? diffuse.Map : e.Map("baseColor");
            if (mode == 3)
            {
                MaterialsFile.Extra fire = e.ExtraOf("fire");
                shape = fire != null ? fire.Map : null;
            }
            Layer(ctx, mat, tag, folder, shape, "_MainTex", null);   // UVs are fixed by the shader
            MaterialsFile.Extra flow = e.ExtraOf("flow");
            Layer(ctx, mat, tag, folder, flow != null ? flow.Map : null, "_FlowTex", null);
            var missing = new List<string>();
            if (shape == null) missing.Add(mode == 3 ? "fire" : "diffuse");
            if (flow == null) missing.Add("flow");

            Vector4 V(string n, Vector4 fb)
            {
                return new Vector4((float)e.Const(n, 0, fb.x), (float)e.Const(n, 1, fb.y), (float)e.Const(n, 2, fb.z), (float)e.Const(n, 3, fb.w));
            }
            float X(string n, double fb) { return (float)e.Const(n, 0, fb); }
            SetVec(mat, "_FireColorL", V("colorl", Vector4.one));
            SetVec(mat, "_FireColorH", V("colorh", Vector4.one));

            if (mode <= 1 || mode == 4)
            {
                MaterialsFile.Extra detail = e.ExtraOf("firedetail"), ramp = e.ExtraOf("ramp");
                Layer(ctx, mat, tag, folder, detail != null ? detail.Map : null, "_FireDetail", null);
                Layer(ctx, mat, tag, folder, ramp != null ? ramp.Map : null, "_RampTex", null);
                if (detail == null) missing.Add("firedetail");
                // A ramp placeholder (2037995: white) is _RampTex's white default: not missing.
                if (ramp == null && !e.LayerConstants.ContainsKey("ramp")) missing.Add("ramp");
                var still = new Vector4(0, 0, 1, 1);   // no scroll, scale 1
                SetVec(mat, "_FireUV0", V("fireduv", still));
                SetVec(mat, "_FireUV1", V("flowuv", still));
                if (mode == 0 || mode == 4)
                {
                    MaterialsFile.Extra flowb = e.ExtraOf("flowb");
                    Layer(ctx, mat, tag, folder, flowb != null ? flowb.Map : null, "_FireFlowB", null);
                    if (flowb == null) missing.Add("flowb");
                    SetVec(mat, "_FireUV2", V("flowbuv", still));
                    float opacity = X("opacity", 1.0);
                    SetVec(mat, "_FireParams", new Vector4(X("flowspd", 0.0), X("firedfl", 0.0), X("firesfl", 0.0), opacity));
                    SetVec(mat, "_FireParams2", new Vector4((float)e.Const("ramprmp", 0, 1.0), (float)e.Const("ramprmp", 1, 1.0), 0f, 0f));
                    if (opacity <= 0f) ctx.Warnings.Add(tag + ": fx-fire opacity is 0: invisible as stored (the game may animate it)");
                    if (mode == 4)
                    {
                        // 2351649 (ps 0 read 2026-11-06): the edge from fresnou / froutpo, x ovbrt, the bgmask at uv2,
                        // x firefad (its clips animate it), a depth fade over depffir
                        SetVec(mat, "_FireParams", new Vector4(X("flowspd", 0.0), X("firedfl", 0.0), X("firesfl", 0.0), X("firefad", 1.0)));
                        SetVec(mat, "_FireParams2", new Vector4((float)e.Const("ramprmp", 0, 1.0), (float)e.Const("ramprmp", 1, 1.0), X("ovbrt", 1.0), 0f));
                        SetVec(mat, "_FireParams3", new Vector4(X("fresnou", 1.0), X("froutpo", 1.0), 0f, 0f));
                        MaterialsFile.Extra bg = e.ExtraOf("bgmask");
                        Layer(ctx, mat, tag, folder, bg != null ? bg.Map : null, "_MaskTex", null);
                        SetF(mat, "_SoftFade", 1f);
                        SetF(mat, "_DepDist", (float)(e.Const("depffir", 0, 20.0) * ctx.UnityScale));
                    }
                }
                else
                {
                    float fadedif = X("fadedif", 1.0);
                    SetVec(mat, "_FireParams", new Vector4((float)e.Const("rampflw", 0, 0.0), (float)e.Const("rampflw", 1, 0.0), X("detailf", 1.0), fadedif));
                    SetVec(mat, "_FireParams2", V("rampstp", new Vector4(0, 1, 0, 1)));
                    SetVec(mat, "_FireParams3", new Vector4((float)e.Const("stepcol", 0, 0.0), (float)e.Const("stepcol", 1, 1.0), X("premult", 1.0), 0f));
                    if (fadedif <= 0f) ctx.Warnings.Add(tag + ": fx-fire fadedif is 0: invisible as stored (the game may animate it)");
                }
            }
            else if (mode != 5)
            {
                MaterialsFile.Extra mask = e.ExtraOf("mask");
                Layer(ctx, mat, tag, folder, mask != null ? mask.Map : null, "_MaskTex", null);
                if (mask == null) missing.Add("mask");
                SetVec(mat, "_FireParams", new Vector4(X("perturb", 0.0), X("scalep", 1.0), X("speedp", 0.0), X("speed", 0.0)));
                SetVec(mat, "_FireParams2", new Vector4(X("scale", 1.0), X("scaleb", 1.0), 0f, 0f));
                // 1171331's dye palette is a runtime composite (fileId 0): white stands in (UNPROVEN).
                SetVec(mat, "_FireDye", Vector4.one);
                if (!particle)
                    ctx.Warnings.Add(tag + ": fx-fire " + e.Amat + " is a GW2 particle shader: it needs the particle's UV1-3 and colour streams");
            }
            if (mode == 5)
            {
                // 2477493 (ps 1 / vs 7 read 2026-11-06: Quick Retribution)
                MaterialsFile.Extra noise = e.ExtraOf("noise"), mask5 = e.ExtraOf("mask");
                Layer(ctx, mat, tag, folder, noise != null ? noise.Map : null, "_FireDetail", null);
                Layer(ctx, mat, tag, folder, mask5 != null ? mask5.Map : null, "_MaskTex", null);
                missing.Remove("flow");
                if (flow == null) missing.Add("flow");
                if (noise == null) missing.Add("noise");
                if (mask5 == null) missing.Add("mask");
                missing.Remove("firedetail"); missing.Remove("ramp"); missing.Remove("flowb");
                SetVec(mat, "_FireUV0", new Vector4(X("noisscl", 1), X("noisspd", 0), X("noisflw", 0), X("highpow", 0.5)));
                SetVec(mat, "_FireUV1", new Vector4(X("flowscl", 1), X("flowspd", 0), X("maskflw", 0), 0f));
                SetVec(mat, "_FireUV2", new Vector4(X("shpescl", 1), X("shpespd", 0), X("shpanu", 0), X("shpanv", 0)));
                SetVec(mat, "_FireParams", new Vector4(X("shpeflw", 0), X("bright", 1), X("opacity", 1), 0f));
                SetF(mat, "_SoftFade", 1f);
                SetF(mat, "_DepDist", (float)(e.Const("depfade", 0, 2.0) * ctx.UnityScale));
            }
            if (missing.Count > 0)
                ctx.Warnings.Add(tag + ": fx-fire without its " + string.Join(", ", missing) + " layer(s): the flame is incomplete");
        }

        /// GW2 cloth (materials.json cloth): the wave block on, weighted by the export's distance from
        /// the cloth pins (vertex colour R), its amplitude from the cloth's wind susceptibility and
        /// stiffness: (0.4 + 0.8 wind)(1 - 0.5 rigidness) x 30 GW2 units. castlemist's own reading:
        /// GW2 simulates this cloth, it has no wave shader.
        public const string TessellatedShaderName = "Castlemist/GW2 Tessellated";

        static void ClothWave(MaterialContext ctx, Material mat, MaterialsFile.MaterialEntry e)
        {
            if (e.ClothWind == null) return;
            double wind = System.Math.Max(0, System.Math.Min(2, e.ClothWind.Value)), rigid = System.Math.Max(0, System.Math.Min(1, e.ClothRigidness ?? 0));
            SetF(mat, "_UseWave", 1f);
            SetF(mat, "_WaveMask", 0f);
            SetF(mat, "_WaveAmplitude", (float)((0.4 + 0.8 * wind) * (1 - 0.5 * rigid) * 30.0 * ctx.UnityScale));
            // Two-sided (UNPROVEN: GW2's cloth path forcing it is not traced; capes show both faces):
            // map 506592's chains 71804 / 71749 are flat cloth ribbons, invisible from behind when culled.
            SetF(mat, "_Cull", (float)CullMode.Off);
            Shader tess = ctx.TessellateCloth ? Shader.Find(TessellatedShaderName) : null;
            if (tess != null) SwapShader(mat, tess);   // same properties: values kept
        }

        /// @p mat on @p shader with its render queue and RenderType tag kept: Unity drops both when the shader
        /// changes (until 0.6.1 cut-out cloth was drawn in the opaque queue).
        internal static void SwapShader(Material mat, Shader shader)
        {
            if (mat.shader == shader) return;
            int queue = mat.renderQueue;
            string type = mat.GetTag("RenderType", false);
            mat.shader = shader;
            mat.renderQueue = queue;
            mat.SetOverrideTag("RenderType", type);
        }

        /// GW2's vegetation vertex shaders (vs 0 read 2026-10-23; GW2Core.cginc's vegetation block): the
        /// grass variant and the tree variant (vertex colour RGBA bend weights), by AMAT.
        static readonly HashSet<long> VegGrass = new HashSet<long> { 77876, 189570 };
        static readonly HashSet<long> VegTree = new HashSet<long> { 56795, 69668, 47468, 57606, 78966 };

        public static bool IsVegetation(long amat) { return VegGrass.Contains(amat) || VegTree.Contains(amat); }

        /// The sway of the grass jitter and the tree waves (1 = GW2's at castlemist's unproven wind speeds): 0.25 (2026-11-08, the
        /// user: "really intense"), 0.12 (2026-11-10: "still a little too intense").
        public const float VegSway = 0.12f;

        static void Vegetation(MaterialContext ctx, Material mat, MaterialsFile.MaterialEntry e)
        {
            float mode = VegGrass.Contains(e.Amat) ? 1f : VegTree.Contains(e.Amat) ? 2f : 0f;
            SetF(mat, "_VegMode", mode);
            if (mode == 0f) return;
            double[] p;
            // VegPara is the material's grvegp (edge amplitude, branch amplitude, edge frequency, branch
            // frequency); the grass materials have none (their VegPara only scales the noise lookup).
            SetVec(mat, "_VegPara", e.Gw2Vectors.TryGetValue("grvegp", out p) && p != null && p.Length >= 4
                ? new Vector4((float)p[0], (float)p[1], (float)p[2], (float)p[3]) : Vector4.zero);
            SetVec(mat, "_VegWind", ctx.VegWind);
            SetVec(mat, "_VegWindGust", ctx.VegWindGust);
            SetF(mat, "_VegUnityScale", ctx.UnityScale);
            SetF(mat, "_VegSway", VegSway);
            SetF(mat, "_VegNoiseAmount", 0.08f);   // castlemist's choice: the stand-in noise (0.25..0.75, never centred) swung grass ~1 m at 0.35 (2026-10-25: Lion's Arch)
        }

        /// GW2's Wind / WindGust from the map's wind bytes (environment.wind). castlemist's mapping,
        /// UNPROVEN (the client's is not traced): azimuth and elevation bytes as 256ths of a turn, the
        /// azimuth from map +X (east) toward +Y (north), the elevation up (map -Z); Wind = that direction
        /// x speed GW2 units, WindGust = it x gust; w = speed and gustSpeed (else gust), the bytes as
        /// stored (2026-10-23: x 8 on the speeds made the tree VS's wave factor 0.63 and bobbed the
        /// whole of 506570, whose trunk colours are R = G = B = 1; as stored it is 0.1). Unity axes.
        public static void VegWindFrom(WorldManifest.WindEntry w, out Vector4 wind, out Vector4 gust)
        {
            wind = gust = Vector4.zero;
            if (w == null) return;
            double az = w.Azimuth / 256.0 * 2 * System.Math.PI, el = w.Elevation / 256.0 * 2 * System.Math.PI;
            var dir = new Vector3((float)(System.Math.Cos(el) * System.Math.Cos(az)), (float)System.Math.Sin(el),
                                  (float)(System.Math.Cos(el) * System.Math.Sin(az)));   // map (x, y, -up) -> Unity (x, up, y)
            Vector3 a = dir * w.Speed, b = dir * w.Gust;
            wind = new Vector4(a.x, a.y, a.z, w.Speed);
            gust = new Vector4(b.x, b.y, b.z, w.GustSpeed ?? w.Gust);
        }

        /// The "mask" layer: its map, or its placeholder constant (layerConstants). False when neither.
        static bool Mask(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            MaterialsFile.Extra mask = e.ExtraOf("mask");
            if (mask != null)
            {
                Layer(ctx, mat, tag, folder, mask.Map, "_MaskTex", "_MaskUV");
                return true;
            }
            MaterialsFile.Color32Value c;
            if (!e.LayerConstants.TryGetValue("mask", out c)) return false;
            SetF(mat, "_UseMaskConstant", 1f);
            SetVec(mat, "_MaskConstant", new Vector4((float)c.R, (float)c.G, (float)c.B, (float)c.A));
            return true;
        }

        /// GW2's stepped mix (stepmin, decfade) when the material has both constants.
        static void StepMix(Material mat, MaterialsFile.MaterialEntry e)
        {
            bool step = e.Gw2.ContainsKey("stepmin") && e.Gw2.ContainsKey("decfade");
            SetF(mat, "_InteriorStep", step ? 1f : 0f);
            if (!step) return;
            SetF(mat, "_StepMin", (float)e.Const("stepmin", 0, 0.75));
            SetF(mat, "_InteriorStepOffset", (float)e.Const("decfade", 0, 1.0));
        }

        /// The "cutout" layer's holes (channel x opacity < 0.5) when the material has both.
        static void Cutout(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e, float channel)
        {
            MaterialsFile.Extra cut = e.ExtraOf("cutout");
            if (cut == null || !e.Gw2.ContainsKey("opacity")) return;
            SetF(mat, "_UseCutout", 1f);
            Layer(ctx, mat, tag, folder, cut.Map, "_CutoutTex", "_CutoutUV");
            SetF(mat, "_CutoutChannel", channel);
            SetF(mat, "_CutoutScale", (float)e.Const("opacity", 0, 1.0));
        }

        /// The "glow" layer as emission x glofade x 2 (GW2's add of glow x glofade, x 2).
        static void Glow(Material mat, MaterialsFile.MaterialEntry e)
        {
            if (!e.Gw2.ContainsKey("glofade") || !mat.GetTexture("_EmissionMap")) return;
            SetF(mat, "_UseEmission", 1f);
            SetF(mat, "_EmissionStrength", (float)(2.0 * e.Const("glofade", 0, 0.0)));
            // ps 96 (legacy-spec, uniforms named in its bgfx blob): glow x glofade x 2 x repcolr.rgb x 2.
            if (e.Profile == "legacy-spec" && e.Gw2.ContainsKey("repcolr"))
                SetColor(mat, "_EmissionColor", new Color(2f * (float)e.Const("repcolr", 0, 0.5), 2f * (float)e.Const("repcolr", 1, 0.5),
                                                          2f * (float)e.Const("repcolr", 2, 0.5), 1f));
            else
                SetColor(mat, "_EmissionColor", Color.white);
        }

        /// The ramp glows (GW2 fx-ramp-glow 1998356, fx-perturb-mod-glow 574526; formulas in
        /// shader_profiles.cpp): unlit, One / InvSrcColor with the colour premultiplied by the alpha,
        /// alpha x ramp(|N.V|) x diffade; 1998356 tints by `color`, 574526 perturbs the alpha (difptrb)
        /// and the mod (modptrb x mask.R) and multiplies the alpha by mask.G.
        static void RampGlow(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            SetF(mat, "_Unlit", 1f);
            SetF(mat, "_AlphaPremultiply", 1f);
            SetF(mat, "_UseEmission", 0f);   // the colour is the glow: no extra emission
            SetF(mat, "_UsePacked", 0f);
            SetF(mat, "_AlphaScale", (float)e.Const("diffade", 0, 1.0));
            MaterialsFile.Extra ramp = e.ExtraOf("ramp");
            Layer(ctx, mat, tag, folder, ramp != null ? ramp.Map : null, "_RampTex", null);
            SetF(mat, "_UseRamp", ramp != null ? 1f : 0f);
            if (ramp == null) ctx.Warnings.Add(tag + ": " + e.Profile + " without its ramp layer: no view-angle fade");
            SetF(mat, "_DepDist", (float)(e.Const("depdist", 0, 16.0) * ctx.UnityScale));
            if (e.Profile == "fx-ramp-glow")
            {
                SetColor(mat, "_Color", new Color((float)e.Const("color", 0, 1.0), (float)e.Const("color", 1, 1.0),
                                                  (float)e.Const("color", 2, 1.0), 1f));
                return;
            }
            MaterialsFile.Extra perturb = e.ExtraOf("perturb"), mask = e.ExtraOf("mask");
            Layer(ctx, mat, tag, folder, perturb != null ? perturb.Map : null, "_PerturbTex", "_PerturbUV");
            SetF(mat, "_PerturbSigned", 1f);
            SetF(mat, "_PerturbAlphaOnly", 1f);
            SetF(mat, "_BasePtrb", perturb != null ? (float)e.Const("difptrb", 0, 0.0) : 0f);
            SetF(mat, "_ModPtrb", perturb != null && mask != null ? (float)e.Const("modptrb", 0, 0.0) : 0f);
            if (mask != null)
            {
                Layer(ctx, mat, tag, folder, mask.Map, "_MaskTex", "_MaskUV");
                SetF(mat, "_UseMask", 1f);
                SetF(mat, "_MaskChannel", 1f);   // mask.G multiplies the alpha; mask.R scales the mod perturb
            }
        }

        /// Every block of Castlemist/GW2 off, its textures cleared, its scales neutral.
        static void ResetBlocks(Material mat)
        {
            foreach (string f in new[] { "_AlphaTest", "_UseDetailMod", "_UseNormalMap", "_UsePacked", "_UseEmission",
                                         "_UseParallax", "_UseMask", "_UseRamp", "_UseStep", "_SoftFade", "_Unlit",
                                         "_AlphaPremultiply", "_AdditiveFog", "_MskPtrb", "_ParaPer", "_ParDist", "_Metallic",
                                         "_UseInterior", "_UseRim", "_BasePtrb", "_PerturbSigned", "_MaskChannel",
                                         "_PerturbAlphaOnly", "_ModPtrb", "_InteriorStep", "_InteriorMode", "_UseCutout",
                                         "_BurnOffset", "_CutoutChannel", "_UseMaskConstant", "_RimShineFade", "_RimUseMask",
                                         "_PremultipliedBase", "_EmissionPtrb", "_UseScreenLayer", "_ScreenLayerMode", "_RampRGBA", "_PerturbNormal",
                                         "_UseWater", "_UseWaterCubes", "_UseVertexColor", "_UseFlow", "_FlowPremul",
                                         "_UseEnvCube", "_UseBumpShade", "_UseBumpShadeTex", "_UseFogNeutral",
                                         "_UseFire", "_FireMode", "_FireNoEdge", "_UseWave", "_UseTwirl", "_UseTar", "_UseFlowEdge", "_UseIsect", "_UseVolDecal", "_UseTunnel", "_UseFresnel", "_UseScrollLayer", "_UseSwirlMesh", "_UseRimGlow", "_UseScreenFire", "_UseStepMask", "_UseLitSheen", "_UseProjFlow", "_UseBlendScroll", "_UseShieldDome", "_UseRipple", "_UseModxCut", "_RimStrobeOn", "_UseFlowStep",
                                         "_TarDifPtrb", "_TarVOffset", "_BumpMapRawRGB", "_IgnoreBaseAlpha", "_VegMode",
                                         "_TwirlRemap", "_PerturbNormalMap", "_UseVoid", "_VdSub", "_UseCensusFx", "_CxMode", "_StepMaskSrc", "_StepMaskOut", "_CxLoadIn" , "_GlowDay", "_GlowNight" })
                SetF(mat, f, 0f);
            foreach (string t in new[] { "_MainTex", "_DetailMod", "_BumpMap", "_PackedMap", "_EmissionMap", "_EmissionMask",
                                         "_ParallaxTex", "_OffsetTex", "_MaskTex", "_PerturbTex", "_RampTex", "_InteriorTex",
                                         "_CutoutTex", "_ScreenTex", "_FlowTex", "_ProjCube", "_ReflCube", "_EnvCube",
                                         "_BumpShadeTex", "_FireDetail", "_FireFlowB", "_TwirlRamp", "_TarAddNormal",
                                         "_TarRampNormal", "_TarMask", "_TarRamp", "_VoidFlow", "_VoidFlowB", "_VoidNoise",
                                         "_VoidTendrils", "_VoidRainbow" })
                if (mat.HasProperty(t)) mat.SetTexture(t, null);
            ResetColorLayers(mat);
            SetColor(mat, "_BurnColor", Color.black);
            SetF(mat, "_CutoutScale", 1f);
            SetF(mat, "_InteriorStepOffset", 1f);
            SetF(mat, "_AlphaScale", 1f);
            SetF(mat, "_TwirlTexMult", 1f);
            SetF(mat, "_Glossiness", 0.5f);
            if (mat.HasProperty("_MainTex")) { mat.SetTextureScale("_MainTex", Vector2.one); mat.SetTextureOffset("_MainTex", Vector2.zero); }
            SetColor(mat, "_Color", Color.white);
            SetColor(mat, "_ReflectionTint", Color.white);
            SetColor(mat, "_SpecularTint", Color.white);
            mat.shaderKeywords = new string[0];
        }

        /// Castlemist/GW2 Particle's _PtcShader values: GW2's particle pixel-shader families
        /// (GW2Particle.cginc has the formulas and the AMATs each was read from).
        public enum ParticleFamily { Basic = 0, Soft = 1, Premultiplied = 2, Step = 3, Fade = 4, Flow = 5, Fire = 6, FlowLayer = 7, Nebula = 8, FlowScroll = 9, StepAlpha = 10, RotMask = 11, Swirl = 12, FlowDistort = 13, Glyph = 14, PerturbGlow = 15, LitStep = 16, ScrollMask = 17, ProjTile = 18, LitNormal = 19, FlowNoise = 20, FlowCloud = 21, Mul2x = 22, SwirlSpin = 30,
            StepRamp = 31, RadialGlow = 32,                                                          // census A (2026-11-06)
            RangeFade = 40, NoiseMask = 41, MvRamp = 42, MvMacro = 43, SmokeHue = 44,                // census B
            NebulaFlow = 50, PolarScroll = 51, FlowScan = 52, FlowWorldTile = 53, MotionFlip = 54, GradSat = 55,   // census C
            FlashFade = 60, MvTimeOpa = 61, PrismCrystal = 62,                                       // census D
            MvCloud = 70, TileEdge = 71, BounceEnv = 72, MvOpacity = 73, StepEnv = 74,               // census E
            ElecStep = 80, SheenFade = 81, NoiseRemap = 82, FlowWarp = 83,                           // census F
            FlowTint = 90, ViewProjTile = 91, MvTimeBand = 92, PaintFire = 93, AddTint = 94,         // census G
            NrmEdge = 100, DualScroll = 101,                                                         // census batch 01 (CastlemistCensus.cs)
            TripleMask = 110, ScrollNoise = 112, DepthRamp = 113,                                    // census batch 02
            GlowStep = 120, MirrorRibbon = 121,                                                      // census batch 03
            StepSrc = 122, MotionBlur = 123, FlashStrip = 124,                                       // census batch 04
            DyePalette = 125,                                                                        // census batch 07
            FlowRampEdge = 126, PaletteGlow = 127, FlowFacing = 128, PalGlowSprite = 129,            // census batches 11-15
            DyeInvStep = 130, DyeNoiseMask = 131, FlipFlowDye = 132 }

        /// 2026-11-05 (fx-parity): AMATs whose read code puts them in a family their profile / blend
        /// would not pick (53314: premultiplied maths under a soft-additive blend).
        static readonly Dictionary<long, ParticleFamily> FamilyByAmat = new Dictionary<long, ParticleFamily>
        {
            { 53314, ParticleFamily.Premultiplied },
            { 43832, ParticleFamily.Fade }, { 44558, ParticleFamily.Fade },
            { 27302, ParticleFamily.StepAlpha }, { 45993, ParticleFamily.StepAlpha },
            { 56023, ParticleFamily.StepAlpha }, { 23538, ParticleFamily.StepAlpha },
            { 45569, ParticleFamily.Soft },
            { 47938, ParticleFamily.Soft }, { 53452, ParticleFamily.Soft },
            { 52696, ParticleFamily.StepAlpha }, { 2477812, ParticleFamily.Premultiplied },
            { 55967, ParticleFamily.Glyph }, { 1654238, ParticleFamily.PerturbGlow },
            { 339180, ParticleFamily.LitStep }, { 48318, ParticleFamily.LitStep },
            { 1764348, ParticleFamily.RotMask }, { 1764347, ParticleFamily.FlowDistort }, { 1764349, ParticleFamily.Swirl },
            { 24297, ParticleFamily.StepAlpha },
            { 2313770, ParticleFamily.ScrollMask }, { 1764445, ParticleFamily.ProjTile },
            { 698549, ParticleFamily.LitNormal }, { 3670935, ParticleFamily.FlowNoise },
            { 959526, ParticleFamily.Soft }, { 2261285, ParticleFamily.Soft }, { 54649, ParticleFamily.Soft },
            { 959288, ParticleFamily.Fade }, { 959376, ParticleFamily.FlowCloud }, { 50686, ParticleFamily.LitStep },
            { 2490927, ParticleFamily.Fade }, { 1764443, ParticleFamily.SwirlSpin },
            { 43955, ParticleFamily.LitStep }, { 53114, ParticleFamily.LitStep }, { 53182, ParticleFamily.LitStep }, { 53187, ParticleFamily.LitStep },
            { 46315, ParticleFamily.StepAlpha }, { 45435, ParticleFamily.StepAlpha }, { 19796, ParticleFamily.StepAlpha },
            { 53153, ParticleFamily.StepAlpha }, { 53315, ParticleFamily.StepAlpha },
            { 53313, ParticleFamily.Soft }, { 43145, ParticleFamily.Fade }, { 50353, ParticleFamily.Mul2x },
            // the skill census (ports_census_A / B / C, ps read 2026-11-06)
            { 1765674, ParticleFamily.Premultiplied }, { 1765502, ParticleFamily.Premultiplied }, { 57144, ParticleFamily.Fade }, { 53647, ParticleFamily.StepAlpha },
            { 1692678, ParticleFamily.StepRamp }, { 643098, ParticleFamily.LitNormal }, { 665567, ParticleFamily.LitStep }, { 2467787, ParticleFamily.RadialGlow },
            { 2477938, ParticleFamily.Fade }, { 58202, ParticleFamily.StepAlpha }, { 2075373, ParticleFamily.Soft }, { 1760986, ParticleFamily.RangeFade },
            { 543111, ParticleFamily.LitStep }, { 1654239, ParticleFamily.PerturbGlow }, { 919274, ParticleFamily.NoiseMask }, { 2592288, ParticleFamily.MvRamp },
            { 2434561, ParticleFamily.MvMacro }, { 3331524, ParticleFamily.SmokeHue },
            { 75834, ParticleFamily.Soft }, { 45720, ParticleFamily.Fade }, { 56632, ParticleFamily.StepAlpha },
            { 797686, ParticleFamily.NebulaFlow }, { 1009882, ParticleFamily.PolarScroll }, { 1692677, ParticleFamily.FlowScan }, { 1763456, ParticleFamily.FlowWorldTile },
            { 2478033, ParticleFamily.MotionFlip }, { 2343765, ParticleFamily.GradSat }, { 58114, ParticleFamily.LitStep }, { 191522, ParticleFamily.LitStep },
            // census D-G (ports_census_D / E / F / G, ps read 2026-11-06); the ones FamilyOf already picks are pinned too
            { 543153, ParticleFamily.Step }, { 1821105, ParticleFamily.Soft }, { 991037, ParticleFamily.Soft }, { 2591650, ParticleFamily.Flow },
            { 2490954, ParticleFamily.FlowNoise }, { 1765353, ParticleFamily.PerturbGlow }, { 2491255, ParticleFamily.MvMacro },
            { 46939, ParticleFamily.LitStep }, { 560796, ParticleFamily.LitStep }, { 2490926, ParticleFamily.LitStep }, { 56216, ParticleFamily.LitStep },
            { 3331264, ParticleFamily.FlashFade }, { 2502997, ParticleFamily.MvTimeOpa }, { 1377175, ParticleFamily.PrismCrystal },
            { 1998428, ParticleFamily.Flow }, { 2759298, ParticleFamily.Flow }, { 1998236, ParticleFamily.Flow }, { 1938409, ParticleFamily.Step },
            { 664750, ParticleFamily.Soft }, { 2592231, ParticleFamily.Premultiplied }, { 3672407, ParticleFamily.StepAlpha }, { 991036, ParticleFamily.Fade },
            { 2393352, ParticleFamily.MvCloud }, { 1765593, ParticleFamily.TileEdge }, { 3670570, ParticleFamily.BounceEnv },
            { 2502998, ParticleFamily.MvOpacity }, { 24497, ParticleFamily.StepEnv },
            { 1009180, ParticleFamily.LitStep }, { 56002, ParticleFamily.StepAlpha }, { 2292464, ParticleFamily.ScrollMask }, { 2412742, ParticleFamily.ScrollMask },
            { 2502883, ParticleFamily.GradSat }, { 1009235, ParticleFamily.StepAlpha }, { 1763922, ParticleFamily.LitStep }, { 2075349, ParticleFamily.LitStep },
            { 2434562, ParticleFamily.Soft },
            { 49625, ParticleFamily.ElecStep }, { 3121240, ParticleFamily.SheenFade }, { 643096, ParticleFamily.NoiseRemap }, { 560789, ParticleFamily.FlowWarp },
            { 991035, ParticleFamily.LitNormal }, { 2313833, ParticleFamily.MvMacro }, { 3331263, ParticleFamily.MvMacro }, { 1676190, ParticleFamily.Step },
            { 2490884, ParticleFamily.Step }, { 1763157, ParticleFamily.Soft }, { 2247287, ParticleFamily.StepAlpha }, { 339022, ParticleFamily.Fade },
            { 1761997, ParticleFamily.Flow },
            { 618745, ParticleFamily.FlowTint }, { 2491204, ParticleFamily.ViewProjTile }, { 2503163, ParticleFamily.MvTimeBand },
            { 2491254, ParticleFamily.PaintFire }, { 55835, ParticleFamily.AddTint },
            // census batches 01-10 (amat_census/read/batch_NN.md, ps read 2026-11-07): code-identical to a family above
            { 511545, ParticleFamily.LitStep }, { 58224, ParticleFamily.LitStep },   // = 1009180 (mode 16)
            { 2591886, ParticleFamily.LitStep },                                     // = 2490926 (mode 12; fogamt not ported)
            // census batch 01 (ps read 2026-11-07)
            { 56281, ParticleFamily.Premultiplied }, { 1614409, ParticleFamily.Premultiplied },   // = 53314 (alpha fogged too)
            { 2490994, ParticleFamily.Fade },                                                     // + tint mask, no x 2, no soft
            { 3331531, ParticleFamily.NrmEdge }, { 1765604, ParticleFamily.NrmEdge }, { 1676453, ParticleFamily.DualScroll },
            // census batch 02 (ps read 2026-11-07)
            { 59070, ParticleFamily.Soft }, { 2503038, ParticleFamily.PerturbGlow }, { 3670553, ParticleFamily.BounceEnv },
            { 2491268, ParticleFamily.TripleMask }, { 2491269, ParticleFamily.TripleMask }, { 2491360, ParticleFamily.TripleMask }, { 2491361, ParticleFamily.TripleMask },
            { 2477544, ParticleFamily.ScrollNoise }, { 55602, ParticleFamily.DepthRamp },
            // census batch 03 (ps read 2026-11-07)
            { 1997178, ParticleFamily.GlowStep }, { 1998390, ParticleFamily.GlowStep }, { 958315, ParticleFamily.MirrorRibbon },
            { 1764926, ParticleFamily.Flow }, { 2502842, ParticleFamily.Flow }, { 849209, ParticleFamily.Flow }, { 1762755, ParticleFamily.Flow },
            { 2478139, ParticleFamily.Flow }, { 1761757, ParticleFamily.Flow }, { 2198974, ParticleFamily.Flow },
            // census batch 04 (ps read 2026-11-07)
            { 2476500, ParticleFamily.Flow }, { 904569, ParticleFamily.Flow }, { 1009892, ParticleFamily.Flow }, { 1938259, ParticleFamily.Flow },
            { 1111966, ParticleFamily.Soft }, { 1009506, ParticleFamily.Soft }, { 1762901, ParticleFamily.StepAlpha },
            { 2037982, ParticleFamily.Step }, { 543181, ParticleFamily.Step },
            { 1764984, ParticleFamily.StepSrc }, { 831279, ParticleFamily.MotionBlur }, { 2490763, ParticleFamily.FlashStrip },
            // census batch 05 (ps read 2026-11-07)
            { 1977901, ParticleFamily.Step }, { 3670559, ParticleFamily.BounceEnv }, { 3670593, ParticleFamily.BounceEnv }, { 43014, ParticleFamily.StepAlpha },
            { 55700, ParticleFamily.Soft }, { 2038108, ParticleFamily.LitStep },   // census batch 06
            // census batch 07 (ps read 2026-11-07)
            { 2350194, ParticleFamily.DyePalette }, { 2179257, ParticleFamily.DyePalette }, { 2384300, ParticleFamily.DyePalette }, { 2467490, ParticleFamily.DyePalette },
            { 3024504, ParticleFamily.StepAlpha }, { 234797, ParticleFamily.LitStep },
            // census batch 08 (ps read 2026-11-07): the read family; each extra layer is noted in integrate_phase1.md
            { 2236619, ParticleFamily.Flow }, { 2234083, ParticleFamily.Flow }, { 2127754, ParticleFamily.Flow }, { 2191674, ParticleFamily.Flow },
            { 88004, ParticleFamily.LitStep }, { 1377633, ParticleFamily.LitStep }, { 72966, ParticleFamily.LitStep }, { 79057, ParticleFamily.LitStep },
            { 2591622, ParticleFamily.LitStep }, { 2393351, ParticleFamily.MvCloud }, { 3805328, ParticleFamily.MotionFlip },
            { 3601362, ParticleFamily.MvMacro }, { 3745027, ParticleFamily.MvMacro }, { 2502628, ParticleFamily.MvMacro }, { 3331627, ParticleFamily.MvMacro },
            // census batch 10 (ps read 2026-11-07): fire family 6 variants (the read mode, CensusFireMode), flow colorp, noise remap + soft
            { 1820429, ParticleFamily.Fire }, { 2141414, ParticleFamily.Fire }, { 1875133, ParticleFamily.Fire }, { 1876403, ParticleFamily.Fire }, { 2376964, ParticleFamily.Fire }, { 2109950, ParticleFamily.Fire }, { 2191675, ParticleFamily.Fire }, { 740477, ParticleFamily.Fire }, { 643097, ParticleFamily.Fire }, { 2460490, ParticleFamily.Fire }, { 1875606, ParticleFamily.Fire },
            { 1761522, ParticleFamily.Flow }, { 1861862, ParticleFamily.Flow }, { 1972408, ParticleFamily.NoiseRemap },
            // census batches 11-15 (ps read 2026-11-07; integrate_phase2.md): the read family + options (CensusParticleTweaks / CensusPtcDye)
            { 1766541, ParticleFamily.FlowRampEdge }, { 2127072, ParticleFamily.PaletteGlow }, { 2179217, ParticleFamily.PaletteGlow }, { 1699090, ParticleFamily.Flow }, { 1699089, ParticleFamily.Soft }, { 1709899, ParticleFamily.StepRamp },
            { 591286, ParticleFamily.Premultiplied }, { 1998167, ParticleFamily.Mul2x }, { 2432931, ParticleFamily.Premultiplied }, { 2082677, ParticleFamily.MotionBlur }, { 2472088, ParticleFamily.MotionBlur }, { 2671673, ParticleFamily.Step },
            { 2351651, ParticleFamily.Flow }, { 2591870, ParticleFamily.Step }, { 2413052, ParticleFamily.Step }, { 1861654, ParticleFamily.Step }, { 2212563, ParticleFamily.Step }, { 2056070, ParticleFamily.Step },
            { 2109997, ParticleFamily.Step }, { 2453946, ParticleFamily.Soft }, { 2261256, ParticleFamily.Step }, { 1765582, ParticleFamily.Premultiplied }, { 3601632, ParticleFamily.StepAlpha }, { 2009932, ParticleFamily.Soft },
            { 2384299, ParticleFamily.RadialGlow }, { 2074597, ParticleFamily.RadialGlow }, { 2289818, ParticleFamily.RadialGlow }, { 2161976, ParticleFamily.Flow }, { 2348214, ParticleFamily.Flow }, { 3567192, ParticleFamily.Flow },
            { 2236621, ParticleFamily.Flow }, { 2306243, ParticleFamily.DyePalette }, { 2179206, ParticleFamily.DyePalette }, { 1764872, ParticleFamily.FlowFacing }, { 2179208, ParticleFamily.RadialGlow }, { 2127069, ParticleFamily.PalGlowSprite },
            { 2162656, ParticleFamily.Flow }, { 2247310, ParticleFamily.Flow }, { 2406930, ParticleFamily.Flow }, { 2037943, ParticleFamily.Flow }, { 2037980, ParticleFamily.Flow }, { 2056109, ParticleFamily.Flow },
            { 2069819, ParticleFamily.Flow }, { 2063390, ParticleFamily.Flow }, { 2083335, ParticleFamily.Flow }, { 1861863, ParticleFamily.Flow }, { 2127752, ParticleFamily.Flow }, { 1861726, ParticleFamily.Flow },
            { 2270280, ParticleFamily.Flow }, { 2659963, ParticleFamily.Flow }, { 2190875, ParticleFamily.Flow }, { 2237203, ParticleFamily.Flow }, { 2124603, ParticleFamily.Flow }, { 1765661, ParticleFamily.Flow },
            { 3698986, ParticleFamily.Flow }, { 3699260, ParticleFamily.Flow }, { 2245377, ParticleFamily.Flow }, { 1894864, ParticleFamily.Flow }, { 1998251, ParticleFamily.Flow }, { 1716529, ParticleFamily.Flow },
            { 3423453, ParticleFamily.Flow }, { 2591579, ParticleFamily.FlowScroll }, { 797687, ParticleFamily.NebulaFlow }, { 1763125, ParticleFamily.Flow }, { 3800139, ParticleFamily.Soft }, { 1820430, ParticleFamily.Soft },
            { 3800140, ParticleFamily.Soft }, { 2141151, ParticleFamily.Fade }, { 1820428, ParticleFamily.Premultiplied }, { 2069688, ParticleFamily.RadialGlow }, { 2332253, ParticleFamily.RadialGlow }, { 1861766, ParticleFamily.Soft },
            { 2161906, ParticleFamily.Premultiplied }, { 2236497, ParticleFamily.Premultiplied }, { 2286642, ParticleFamily.Premultiplied }, { 1861601, ParticleFamily.Premultiplied }, { 1876404, ParticleFamily.Premultiplied }, { 1876122, ParticleFamily.FlowTint },
            { 1861600, ParticleFamily.Soft }, { 2247616, ParticleFamily.Premultiplied }, { 2570984, ParticleFamily.DyeNoiseMask }, { 2332252, ParticleFamily.DyeInvStep }, { 2659965, ParticleFamily.Fade }, { 1875132, ParticleFamily.Soft },
            { 53784, ParticleFamily.LitStep }, { 2099251, ParticleFamily.Flow }, { 1932565, ParticleFamily.Flow }, { 1913772, ParticleFamily.Flow }, { 1862572, ParticleFamily.Flow }, { 2286641, ParticleFamily.Flow },
            { 3780649, ParticleFamily.FlipFlowDye },
        };

        /// The AMATs whose particle shaders were read from the game's DXBC (2026-10-22); any other
        /// AMAT gets its family from its profile and constants, with a warning.
        static readonly HashSet<long> ReadParticleAmats = new HashSet<long>
        {
            19092, 54360, 25489, 43029,   // soft
            20760, 53260,                 // premultiplied
            19116, 14196, 48767,          // step
            1601524, 19255,               // fade (+ the add layer)
            882183, 1710790,              // flow
            977200, 1171331,              // fire
            1764372,                      // flow layer
            728777,                       // nebula
            2577355, 2672182,             // flow scroll (2026-11-03)
            // 2026-11-05 (fx-parity): the same pixel-shader code (fxc opcode sequence) as a family above
            709501, 1711832, 2478032,     // = 54360 soft
            2292521, 2313818,             // = 882183 / 1710790 flow
            25666, 23408,                 // = 19116 step (23408 without the depth fade: NoSoftFadeAmats)
            46460, 49624,                 // = 19092 soft without the depth fade (ps 12 read 2026-11-05)
            53314,                        // premultiplied maths, soft-additive blend, no depth fade
            43832, 44558,                 // fade x 2 vc (44558 opaque, cut at 0.5), no depth fade
            27302, 45993,                 // step-alpha (45993 without the depth fade, x fadedif)
            56023, 23538,                 // step-alpha (56023 x 2 vc colour, x diffade; 23538 on luminance, alpha x T.a)
            45569,                        // soft x 3, no depth fade
            1764348, 1764347, 1764349,    // rotating mask; flow-distorted sprite; four-way swirl (Firebrand, ps read 2026-11-05)
            55967, 1654238, 339180, 48318, // glyph; perturbed glow; lit step x2 (ps read 2026-11-05)
            710772, 729279,               // particle refraction on Castlemist/GW2 Distort (ps read 2026-11-05)
            665594,                       // particle refraction on Castlemist/GW2 Distort, _FlowRamp (ps 16 read 2026-11-06)
            47938, 53452,                 // soft under One / One (53452 without the depth fade)
            52696,                        // step-alpha, straight alpha (SrcAlpha / InvSrcAlpha), alpha-tested, depfade
            2477812,                      // premultiplied x dfsover
            24297,                        // = 52696 step-alpha straight, depth fade literal 17 (ps 31 read 2026-11-06)
            680919,                       // = 19092 soft + a two-tap perturb (ps 31 read 2026-11-06)
            2313770, 1764445, 698549, 3670935, // ps read 2026-11-06 (Whirling Light; the epilogues' orb; Resolute Stance x2)
            959526, 2261285, 959288,      // soft / soft / fade x 2 vc with GW2's deptest-depthe band (_PtcEdge; ps 12 read 2026-11-06)
            515670,                       // = 19092 soft, without GW2's fog factor (ps 31 read 2026-11-06)
            54649,                        // = 19092 soft, frame-blended, alpha 0, One / One reverse-subtract (ps 34 read 2026-11-06)
            959389,                       // = 882183 flow, premultiplied, no discard (ps 12 read 2026-11-06)
            959376,                       // flow-warped two-octave screen cloud (ps 31 / vs 3 read 2026-11-06)
            50686,                        // opaque lit sprite, alpha test 0.5 (LitStep mode 2; ps 53 / vs 0 read 2026-11-06)
            2490927, 1764443, 740416,     // fade x 2 vc (dfade); swirl spin (family 30); = 977200 fire (ps read 2026-11-06)
            797646, 797215, 1946875, 54247, // particle refractions on Castlemist/GW2 Distort, _FlowRamp modes 2-4 (ps read 2026-11-06)
            // the Sylvari racials (ports_particles3, ps read 2026-11-06)
            43955, 53114,                 // = 50686's lit sprite + ambint, minlum, soft alpha (LitStep mode 3)
            46315, 45435, 19796, 53153,   // = 27302 step-alpha (depfade / literal 3; 19796 / 53153 alpha 0, reverse-subtract)
            53315,                        // = 52696 straight step-alpha, opaque, cut at 0.5
            53313,                        // = 43029 soft (byte-identical), reverse-subtract
            53182, 53187,                 // 339180's lit step / lighting: LitStep modes 4 / 5 (depth literal 3)
            217998, 43145,                // = 19116 step with diffade; = 44558 fade x 2 vc (both frame-blended)
            50353,                        // 2x-multiply grey-centred sprite (Mul2x)
            770842,                       // particle refraction on Castlemist/GW2 Distort, _FlowRamp mode 5
            // census A: Mesmer, Necromancer, racials (ports_census_A.md, ps read 2026-11-06)
            1765674, 1765502,             // = 2477812 (x opacity) / = 20760 premultiplied
            958020, 2478027, 1938714,     // flow: + the deptest band; = 1710790 (fogamt); premultiplied alpha a (_AlphaPremultiply 2)
            57144, 53647,                 // fade x 2 vc x cutout.r; = 23538 step-alpha on luminance + depth fade
            1692678, 2467787,             // step ramp (family 31); radial glow (family 32, template ps 31)
            643098, 665567,               // lit normal _PtcLitMode 7; lit step _PtcLitMode 6
            50670, 1728689, 959396, 2478051, // particle refractions on Castlemist/GW2 Distort (modes 4, 6, 1, 7)
            // census B: Mesmer, Necromancer (ports_census_B.md, ps read 2026-11-06)
            2477938, 54722, 1654239, 3671626,   // = 43145 fade; = 48767 step; = 1654238 perturbed glow (additive fog); = 977200 fire + the depth band
            58202, 2075373,                     // step-alpha x vc.rgb (no x 2); soft x diffade (depth over `depth`); both One / One reverse-subtract
            543111,                             // opaque normal-mapped sprite lit from above (LitStep mode 8)
            1760986, 919274, 2592288, 2434561, 3331524,   // families 40-44
            3331595, 2478083,                   // particle refractions on Castlemist/GW2 Distort, _FlowRamp modes 10 / 11
            // census C: Mesmer, Necromancer, racials (ports_census_C.md, ps read 2026-11-06)
            75834, 45720, 56632, 919283, 2384285,   // = soft (alpha 0: One / One), fade x 2 vc, step-alpha, step + diffade, flow premultiplied
            797686, 1009882, 1692677, 1763456, 2478033, 2343765,   // families 50-55
            58114, 191522,                          // LitStep modes 10 / 11
            464707,                                 // particle refraction on Castlemist/GW2 Distort, generic path
            // census D: Ranger, Revenant, Thief, Warrior, Elementalist, Engineer (ports_census_D.md, ps read 2026-11-06)
            543153, 1821105, 991037,            // = 14196 step; soft x addopct; soft + band + one raw perturb tap (_PtcSoftPert 2)
            2591650, 2490954, 1765353, 2491255, // flow without the uv1 phase; flow noise (ovrb 0.5, uv1 / uv2 scrolls); triplanar perturbed glow; = 2434561 mv macro
            46939, 560796, 2490926, 56216,      // LitStep: mode 3 premultiplied; mode 8 transparent; modes 12 / 13
            3331264, 2502997, 1377175,          // families 60-62
            3331294,                            // particle grab tint on Castlemist/GW2 Distort, _FlowRamp mode 18
            // census E (ports_census_E.md, ps read 2026-11-06)
            1998428, 2759298, 1998236,          // flow: no uv1 phase; premultiplied rgb x T.a (3); premultiplied, inverted colours x optmult
            1938409, 991036,                    // step / fade x 2 vc (+ band) on one perturbed tap (_PtcSoftPert 1)
            664750, 2592231, 3672407,           // = 54360 soft; = 20760 premultiplied (fogamt); straight step-alpha (stepcol)
            2393352, 1765593, 3670570, 2502998, 24497,   // families 70-74
            740032,                             // particle refraction on Castlemist/GW2 Distort, _FlowRamp mode 22
            // census F (ports_census_F.md, ps read 2026-11-06)
            56002, 2434562, 2292464, 2412742,   // = 52696 step-alpha (depthdi); = 19092 soft (dfadevl); = 2313770 scroll mask x2
            1009235, 2502883,                   // step-alpha + perturbed tap; = 2343765 gradient + overdrv / inverted vc / alpha 0
            49625, 3121240, 643096, 560789,     // families 80-83
            1009180, 2075349, 1763922,          // LitStep modes 16 / 17, mode 3 + _PtcFadeVcR
            2247968,                            // particle refraction on Castlemist/GW2 Distort, _FlowRamp mode 26
            // census G (ports_census_G.md, ps read 2026-11-06)
            991035, 2313833, 3331263,           // = 643098 lit normal; = 2434561 mv macro (straight fog); mv macro + flash (_PtcLitMode 18)
            1676190, 2490884, 1763157, 2247287, // step x vc (_PtcVcColour 2); step + perturb tap; soft perturb x mask (_PtcSoftPert 3); step-alpha edge (_PtcStraight 2)
            339022, 1761997,                    // fade x (1 - soft)^deppow (_PtcEdge.x 2); flow lit (_PtcLitMode 19)
            618745, 2491204, 2503163, 2491254, 55835,   // families 90-94
            // census batches 01-10 (amat_census/read, ps read 2026-11-07)
            511545, 58224, 2591886,             // = 1009180 (LitStep 16); = 2490926 (LitStep 12)
            56281, 1614409, 2490994, 3331531, 1765604, 1676453,   // batch 01
            59070, 2503038, 3670553, 2491268, 2491269, 2491360, 2491361, 2477544, 55602,   // batch 02
            2082689, 2082837, 2491270,                            // batch 02: Distort mode 3 variants
            1997178, 1998390, 958315, 1764926, 2502842, 849209, 1762755, 2478139, 1761757, 2198974,   // batch 03
            2476500, 904569, 1009892, 1938259, 1111966, 1009506, 1762901, 2037982, 543181, 1764984, 831279, 2490763,   // batch 04
            1977901, 3670559, 3670593, 43014, 217588, 45542,   // batch 05
            55700, 2038108,                                    // batch 06
            2350194, 2179257, 2384300, 2467490, 3024504, 234797,   // batch 07
            2236619, 2234083, 2127754, 2191674, 88004, 1377633, 72966, 79057, 2591622, 2393351, 3805328, 3601362, 3745027, 2502628, 3331627, 3567191,   // batch 08
            1820429, 2141414, 1875133, 1876403, 2376964, 2109950, 2191675, 740477, 643097, 2460490, 1875606, 1761522, 1861862, 1972408,   // batch 10
            // batches 11-15
            1766541, 2127072, 2179217, 1699090, 1699089, 1709899, 591286, 1998167, 2432931, 2082677, 2472088, 2671673, 2351651, 2591870,
            2413052, 1861654, 2212563, 2056070, 2109997, 2453946, 2261256, 1765582, 3601632, 2009932, 2384299, 2074597, 2289818, 2161976,
            2348214, 3567192, 2236621, 2306243, 2179206, 1764872, 2179208, 2127069, 2162656, 2247310, 2406930, 2037943, 2037980, 2056109,
            2069819, 2063390, 2083335, 1861863, 2127752, 1861726, 2270280, 2659963, 2190875, 2237203, 2124603, 1765661, 3698986, 3699260,
            2245377, 1894864, 1998251, 1716529, 3423453, 2591579, 797687, 1763125, 3800139, 1820430, 3800140, 2141151, 1820428, 2069688,
            2332253, 1861766, 2161906, 2236497, 2286642, 1861601, 1876404, 1876122, 1861600, 2247616, 2570984, 2332252, 2659965, 1875132,
            53784, 2099251, 1932565, 1913772, 1862572, 2286641, 3780649,
        };

        /// Particle AMATs whose pixel shader samples no depth (no soft fade), though the family has one:
        /// 23408 is 19116's step without its 10 depth-fade instructions (ps 12 read 2026-11-05).
        static readonly HashSet<long> NoSoftFadeAmats = new HashSet<long> { 23408, 46460, 49624, 53314, 43832, 44558, 45993, 23538, 45569, 1764348, 1764349, 53452, 55967, 50686, 53315, 43145, 50353,
                                                                            2477938, 58202, 543111, 3331524,     // census B
                                                                            56216, 1377175, 3670570, 24497, 1009180, 643096, 2075349, 55835,   // census D-G
                                                                            511545, 58224,     // census batches 01-10 (2026-11-07)
                                                                            56281, 1614409, 2490994, 3331531, 1765604,
                                                                            59070, 3670553,   // batch 02
                                                                            2490763,          // batch 04
                                                                            1977901, 3670559, 3670593, 43014,   // batch 05
                                                                            55700 };                            // batch 06

        /// Particle AMATs whose depth fade divides by a literal other than 17 (mul_sat by 1/3; ps read 2026-11-06).
        static readonly Dictionary<long, double> SoftFadeLiteral = new Dictionary<long, double> { { 45435, 3 }, { 53182, 3 }, { 53187, 3 }, { 1765593, 50 } };

        /// Particle AMATs whose depth fade divides by a constant of their own name (census B, ps read 2026-11-06): gated per AMAT,
        /// since other materials carry a `depth` / `x` constant that is not a depth fade.
        static readonly Dictionary<long, string> SoftFadeConst = new Dictionary<long, string> { { 2075373, "depth" }, { 1760986, "x" },
            { 56002, "depthdi" }, { 2434562, "dfadevl" }, { 2490884, "depthf" },
            { 3800139, "dfadevl" }, { 1820430, "dfadevl" }, { 3800140, "dfadevl" } };   // census batch 15: = 2434562   // census F / G (the PS's depthfa is exported as depthf)

        /// The GW2 particle shader family of @p e: by its constants (the uniforms its shaders
        /// declare) and profile, then its blend.
        /// 2026-11-19 (exhaustive importer WP08): a particle material on a generic family (Basic / Soft: its AMAT has no
        /// read row) takes what GW2's own shader does from its shader facts. Premultiplied output: GW2 multiplies the
        /// colour by the texture's alpha (2599380, Janthir Syntri's GlowCloud 2599381: t.rgb x t.a x 2 ModelColor x vc under
        /// One / InvSrcColor); drawn without it, the whole texture square added at full strength.
        static void FactsParticleRules(Material mat, MaterialsFile.MaterialEntry e, ParticleFamily fam)
        {
            if (e.Facts == null || (fam != ParticleFamily.Basic && fam != ParticleFamily.Soft)) return;
            if (FamilyByAmat.ContainsKey(e.Amat)) return;   // a read row wins
            if (e.FactStr("alpha", "output") == "premultiplied" && mat.GetFloat("_AlphaPremultiply") < 0.5f)
                SetF(mat, "_AlphaPremultiply", 1f);
        }

        public static ParticleFamily FamilyOf(MaterialsFile.MaterialEntry e)
        {
            if (CensusR3FamilyOf(e, out ParticleFamily r3f)) return r3f;   // census r3 (CastlemistCensusR3.cs)
            if (CensusR5Family.TryGetValue(e.Amat, out ParticleFamily byR5)) return byR5;   // census round r5
            if (CensusR6FamilyOf(e, out ParticleFamily r6Fam)) return r6Fam;   // census r6
            if (CensusR8FamilyOf(e, out ParticleFamily r8f)) return r8f;   // census r8 (CastlemistCensusR8.cs)
            if (CensusR2Family(e, out ParticleFamily r2f)) return r2f;   // census round r2 (CastlemistCensusR2.cs)
            if (FamilyByAmat.TryGetValue(e.Amat, out ParticleFamily byAmat)) return byAmat;
            if (R7FamilyOf(e, out ParticleFamily r7)) return r7;   // census r7 (CastlemistCensusR7.cs)
            if (e.Profile == "fx-fire" || IsNoiseFire(e)) return ParticleFamily.Fire;
            if (e.Gw2.ContainsKey("uvss") && e.ExtraOf("background") != null) return ParticleFamily.Nebula;
            if (e.Gw2.ContainsKey("flowuv") && e.Gw2.ContainsKey("uvscrol")) return ParticleFamily.FlowLayer;
            if (e.Gw2.ContainsKey("pertscl") && e.Gw2.ContainsKey("flow") && e.ExtraOf("scroll") != null) return ParticleFamily.FlowScroll;
            if (e.Gw2.ContainsKey("startcl") && e.Gw2.ContainsKey("flow")) return ParticleFamily.Flow;
            if (e.Gw2.ContainsKey("addcolr") || e.Profile == "fx-alpha") return ParticleFamily.Fade;
            if (e.Gw2.ContainsKey("step")) return ParticleFamily.Step;
            if (e.Profile == "fx-premultiplied") return ParticleFamily.Premultiplied;
            // One / InvSrcColor (bgfx 2 / 4): the soft-additive shaders
            if (e.Profile == "fx-soft-additive" || e.Blend != null && e.Blend.SrcRgb == 2 && e.Blend.DstRgb == 4)
                return ParticleFamily.Soft;
            return ParticleFamily.Basic;
        }

        /// The particle renderer's vertex streams Castlemist/GW2 Particle reads (GW2Particle.cginc):
        /// TEXCOORD0 = UV, UV2; TEXCOORD1 = AnimBlend, StableRandom.xyz.
        public static readonly List<ParticleSystemVertexStream> ParticleStreams = new List<ParticleSystemVertexStream>
        {
            ParticleSystemVertexStream.Position, ParticleSystemVertexStream.Color,
            ParticleSystemVertexStream.UV, ParticleSystemVertexStream.UV2,
            ParticleSystemVertexStream.AnimBlend, ParticleSystemVertexStream.StableRandomXYZ,
        };

        /// Sets @p r up for a Castlemist/GW2 Particle material (the vertex streams above).
        public static void ApplyParticleStreams(ParticleSystemRenderer r)
        {
            r.SetActiveVertexStreams(ParticleStreams);
        }

        /// A material on Castlemist/GW2 Particle, for GW2 particle systems: the GW2 particle shader
        /// family of the material (FamilyOf), its maps and constants, the AMAT's blend (raw factors
        /// whenever materials.json has them: the shaders' colour maths assumes that blend).
        public static Material BuildParticleMaterial(MaterialContext ctx, MaterialsFile.MaterialEntry e, string modelFolder,
                                      bool darkDecal, WorldManifest.UvScroll scroll, string assetPath)
        {
            e.Used.Clear();   // 2026-11-19 (WP05): what this build reads, for its coverage row
            Material built = BuildParticleMaterialRouted(ctx, e, modelFolder, darkDecal, scroll, assetPath);
            ctx.Record(Path.GetFileName(modelFolder) + "/" + e.Name, e, built, "particle");
            return built;
        }

        static Material BuildParticleMaterialRouted(MaterialContext ctx, MaterialsFile.MaterialEntry e, string modelFolder,
                                      bool darkDecal, WorldManifest.UvScroll scroll, string assetPath)
        {
            // Screen distortion (heat haze; 709206, 959502): Castlemist/GW2 Distort, which reads the
            // vertex colour as the particle shaders do.
            // 752360 (the Mad King portal's edge) refracts the scene through its diffuse.
            if (ctx.DistortShader != null && IsParticleDistort(e))
            {
                Material dmat = BuildDistort(ctx, e, modelFolder, assetPath);
                SetF(dmat, "_ParticleRect", 1f);   // GW2's particle UVs carry the cloud's atlas rect
                EditorUtility.SetDirty(dmat);
                return dmat;
            }
            string tag = Path.GetFileName(modelFolder) + "/" + e.Name;
            int mode = darkDecal ? PoiyomiMaterials.Fade : e.Mode;
            Material mat = PoiyomiMaterials.GetOrCreate(ctx.ParticleShader, assetPath);
            ResetBlocks(mat);
            ApplyPreset(mat, mode);
            if (!darkDecal && e.Blend != null) ApplyRawBlend(mat, e.Blend);
            if (e.Amat == 2261285 && e.Blend != null && e.Blend.SrcRgb == 0)
            {
                // exported opaque (no transparent pass), yet its ps premultiplies by its own coverage and writes alpha 0:
                // drawn as 959526 (One / InvSrcColor). UNPROVEN (2026-11-06)
                mode = 5;
                ApplyPreset(mat, mode);
                SetF(mat, "_SrcBlend", (float)BlendMode.One); SetF(mat, "_DstBlend", (float)BlendMode.OneMinusSrcColor);
                SetF(mat, "_SrcBlendAlpha", (float)BlendMode.One); SetF(mat, "_DstBlendAlpha", (float)BlendMode.OneMinusSrcColor);
            }
            if ((e.Amat == 2467787 && e.Blend == null) || (e.Amat == 2343765 && mode != 4))
            {
                // 2467787 / 2343765 (census A / C, 2026-11-06): no transparent effect / no pass selected, exported Opaque (or with no
                // blend); the template's particle ps premultiplies by its coverage: drawn One / OneMinusSrcAlpha (UNPROVEN). 2343765's
                // Additive clouds keep their preset (One / One)
                mode = PoiyomiMaterials.Transparent;
                ApplyPreset(mat, mode);
                SetF(mat, "_SrcBlend", (float)BlendMode.One); SetF(mat, "_DstBlend", (float)BlendMode.OneMinusSrcAlpha);
                SetF(mat, "_SrcBlendAlpha", (float)BlendMode.One); SetF(mat, "_DstBlendAlpha", (float)BlendMode.OneMinusSrcAlpha);
            }
            if (e.Amat == 2502883)
            {
                // census F (2026-11-06): no pass selected, exported Opaque; the template ps writes alpha 0 and sat(1 - vc.rgb): drawn
                // One / One reverse-subtract (UNPROVEN: GW2's draw blend is not in the export; drop the BlendOp lines for a glow)
                mode = PoiyomiMaterials.Transparent;
                ApplyPreset(mat, mode);
                SetF(mat, "_SrcBlend", (float)BlendMode.One); SetF(mat, "_DstBlend", (float)BlendMode.One);
                SetF(mat, "_SrcBlendAlpha", (float)BlendMode.One); SetF(mat, "_DstBlendAlpha", (float)BlendMode.One);
                SetF(mat, "_BlendOp", (float)BlendOp.ReverseSubtract); SetF(mat, "_BlendOpAlpha", (float)BlendOp.ReverseSubtract);
            }
            mat.SetShaderPassEnabled("ShadowCaster", false);
            SetF(mat, "_ZWrite", 0f);
            SetF(mat, "_Cull", e.Cull == "Off" ? (float)CullMode.Off : (float)CullMode.Back);
            mat.renderQueue = ctx.QueueFor(mode) + e.RenderQueueOffset;
            int src = (int)mat.GetFloat("_SrcBlend"), dst = (int)mat.GetFloat("_DstBlend");
            // GW2's fog takes additive and premultiplied colours toward black (x (1 - fog))
            SetF(mat, "_AdditiveFog", src == (int)BlendMode.One || dst == (int)BlendMode.One ? 1f : 0f);
            SetF(mat, "_UnityScale", ctx.UnityScale);
            SetF(mat, "_Cutoff", 1f / 255f);   // AlphaRef: an engine value (as the world import's)
            // 2026-10-25: a cutout particle (Lion's Arch's fish 77157, opaque with a texture discard)
            // drew every texel above 1/255: its alphaCutoff, as the mesh materials.
            if (mode == PoiyomiMaterials.Cutout) SetF(mat, "_Cutoff", (float)e.AlphaCutoff);
            SetF(mat, "_FrameBlend", 1f);
            SetF(mat, "_PtcTexAlphaRgb", 1f);
            SetF(mat, "_PtcVcColour", 1f);
            SetF(mat, "_PtcFadeVcR", 0f);
            SetF(mat, "_UseAddLayer", 0f);
            SetF(mat, "_PtcSoftPert", 0f);
            SetF(mat, "_PtcLitMode", 0f);     // census G: families 5 and 43 read it too (19 / 18); the lit families set their own
            SetF(mat, "_PtcStraight", 0f);
            SetF(mat, "_PtcSub", 0f);
            SetF(mat, "_PtcBright", 1f);
            foreach (string f in new[] { "_PtcDye", "_PtcDyeLum", "_PtcDyeLumSrc", "_PtcDyeMask", "_PtcDyeTarget", "_PtcDyeOver", "_PtcNoFog",
                                         "_PtcFlowOut", "_PtcOpacityPost", "_PtcFlowDiffade", "_PtcFlowRamp", "_PtcScreenTile" })
                SetF(mat, f, 0f);   // census batches 11-15
            SetVec(mat, "_PtcFarFade", Vector4.zero);
            if (mat.HasProperty("_SwB")) mat.SetTexture("_SwB", null);
            foreach (string t in new[] { "_AddTex", "_LayerTex", "_MaskTex", "_FlowTex", "_PerturbTex" }) if (mat.HasProperty(t)) mat.SetTexture(t, null);

            ParticleFamily fam = FamilyOf(e);
            SetF(mat, "_PtcShader", (float)fam);
            if (!ReadParticleAmats.Contains(e.Amat) && !CensusR3Family.ContainsKey(e.Amat) && !CensusR5Family.ContainsKey(e.Amat) && !R7IsReadParticle(e.Amat)
                && !CensusR8ReadParticle(e.Amat))   // census r3 / r5 / r7 / r8: read in batches 21-25 / 32-37 / 44-49 / 50-55
                ctx.Warnings.Add(tag + ": particle AMAT " + e.Amat + " (" + e.Profile + ") not read from the game: drawn as the " +
                                 fam + " family by its profile and constants (UNPROVEN)");
            if ((e.Gw2.ContainsKey("ambint") || e.Gw2.ContainsKey("deppow")) && fam != ParticleFamily.LitStep
                && e.Amat != 339022 && e.Amat != 1761997)   // census G: 339022's deppow is its near fade; 1761997 is lit (flow mode 19)
                ctx.Warnings.Add(tag + ": a lit GW2 particle shader (sun, ambient): drawn unlit");

            // soft depth fade: depfade / depdist / depdis, else the shaders' literal 17; 0 is none
            double lit17 = SoftFadeLiteral.TryGetValue(e.Amat, out double litD) ? litD
                         : SoftFadeConst.TryGetValue(e.Amat, out string dn) ? e.Const(dn, 0, 17.0) : 17.0;
            double d = NoSoftFadeAmats.Contains(e.Amat) ? 0 : e.Const("depfade", 0, e.Const("depdist", 0, e.Const("depdis", 0, e.Const("deptest", 0, e.Const("dfade", 0, e.Const("dfadevl", 0, lit17))))));
            bool edge = e.Gw2.ContainsKey("deptest") && e.Gw2.ContainsKey("depthe");   // 959526 / 2261285 / 959288: the intersection band
            // the band divides by deptest (3671626 also carries an unused depfade 10, which the lookup above takes first)
            if (edge && !NoSoftFadeAmats.Contains(e.Amat)) d = e.Const("deptest", 0, d);
            SetF(mat, "_SoftFade", d > 0 ? 1f : 0f);
            SetVec(mat, "_PtcEdge", edge ? new Vector4(1, (float)e.Const("depthe", 0, 0), 0, 0) : Vector4.zero);
            SetF(mat, "_DepDist", (float)(System.Math.Max(d, 0) * ctx.UnityScale));

            MaterialsFile.MapRef bc = e.Map("baseColor");
            Vector4 V(string n, Vector4 fb)
            {
                return new Vector4((float)e.Const(n, 0, fb.x), (float)e.Const(n, 1, fb.y), (float)e.Const(n, 2, fb.z), (float)e.Const(n, 3, fb.w));
            }
            Color C(string n) { Vector4 v = V(n, Vector4.one); return new Color(v.x, v.y, v.z, v.w); }   // gamma, as GW2's
            MaterialsFile.Extra Ex(string role) { return e.ExtraOf(role); }
            switch (fam)
            {
                case ParticleFamily.Fire:
                    Fire(ctx, mat, tag, modelFolder, e, true);
                    break;
                case ParticleFamily.Flow:
                {
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("flow") != null ? Ex("flow").Map : null, "_FlowTex", null);
                    if (Ex("flow") == null) ctx.Warnings.Add(tag + ": flow particle without its flow layer: undistorted");
                    SetVec(mat, "_Flow", V("flow", new Vector4(1, 1, 1, 0)));
                    // 1998236 (census E, ps 12 / vs 0 read 2026-11-06): GW2 lerps sat(1 - endcl) -> sat(1 - startcl), all four components
                    bool invCol = e.Amat == 1998236;
                    Color Inv(Color cc) => new Color(Mathf.Clamp01(1 - cc.r), Mathf.Clamp01(1 - cc.g), Mathf.Clamp01(1 - cc.b), Mathf.Clamp01(1 - cc.a));
                    SetColor(mat, "_FlowStart", invCol ? Inv(C("startcl")) : C("startcl"));
                    SetColor(mat, "_FlowEnd", invCol ? Inv(C("endcl")) : C("endcl"));
                    SetVec(mat, "_FlowStep", V("stepcol", new Vector4(0, 1, 0, 0)));
                    // 959389 / 2384285 / 1998236: premultiplied, no discard; 1938714 (2): alpha a, the colour step without the soft fade;
                    // 2759298 (3, census E): alpha a, rgb x T.a
                    // 2384285 (4; census batch 14 found its ps writes o.a = a, not the colour lerp's alpha): (c C 2 vc cov(a), a), step on a
                    SetF(mat, "_AlphaPremultiply", e.Amat == 959389 || e.Amat == 1998236 ? 1f : e.Amat == 1938714 ? 2f : e.Amat == 2759298 ? 3f
                                                 : e.Amat == 2384285 ? 4f : 0f);
                    // census D / E (ps 23 / vs 0 read 2026-11-06): no uv1 phase on the flow tap (_PtcSoftPert 1; spec E's _PtcPertSpeed.x 1, unified)
                    SetF(mat, "_PtcSoftPert", e.Amat == 2591650 || e.Amat == 1998428 || e.Amat == 2759298 ? 1f : 0f);
                    SetF(mat, "_AlphaScale", e.Amat == 1998236 ? (float)e.Const("optmult", 0, 1) : 1f);   // x optmult.x on a0
                    // 1761997 (census G, ps 37 / vs 0 read 2026-11-06): lit by 48318's light (_PtcLitMode 19, read by family 5 only)
                    // census batch 08 (ps read 2026-11-07): 2236619 / 2234083 / 2127754 / 2191674 = 1761997 + a dye (the dyes not ported)
                    SetF(mat, "_PtcLitMode", e.Amat == 1761997 || e.Amat == 2236619 || e.Amat == 2234083 || e.Amat == 2127754 || e.Amat == 2191674 ? 19f : 0f);
                    if (e.Amat == 1761997 || e.Amat == 2236619 || e.Amat == 2234083 || e.Amat == 2127754 || e.Amat == 2191674)
                        SetVec(mat, "_PtcLitK", new Vector4(8, (float)e.Const("ambint", 0, 1), (float)e.Const("minlum", 0, 0.1), 0));
                    if (e.Amat == 2591650 && System.Math.Abs(e.Const("fogmod", 0, 1) - 1) > 1e-3)
                        ctx.Warnings.Add(tag + ": 2591650 fogmod " + e.Const("fogmod", 0, 1) + ": GW2's partial fog not ported (fogged fully to black)");
                    break;
                }
                case ParticleFamily.FlowCloud:
                    // 959376 (ps 31 / vs 3 read 2026-11-06)
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("mask") != null ? Ex("mask").Map : null, "_MaskTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("flow") != null ? Ex("flow").Map : null, "_FlowTex", null);
                    SetVec(mat, "_Flow", V("flow", new Vector4(1, 1, 1, 0)));
                    SetVec(mat, "_FlowStep", V("stepcol", new Vector4(0, 1, 0, 0)));
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("dscale", 0, 1), 0, 0, 0));
                    SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("dscroll", 0, 0), 0, 0, 0));
                    SetVec(mat, "_PtcGlowA", V("colorl", Vector4.zero));   // gamma, raw
                    SetVec(mat, "_PtcGlowB", V("colorh", Vector4.one));
                    break;
                case ParticleFamily.Mul2x:
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);   // 50353 (ps 12 read 2026-11-06)
                    break;
                case ParticleFamily.SwirlSpin:
                {
                    // 1764443 (ps 12 / vs 0 read 2026-11-06): voldecal mode 4's turning swirl on a particle
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("diffuseb") != null ? Ex("diffuseb").Map : null, "_LayerTex", null);
                    SetVec(mat, "_PtcRot", new Vector4((float)e.Const("rota", 0, e.Const("rot", 0, 0)), (float)e.Const("rota", 1, e.Const("rot", 1, 0)),
                                                       (float)e.Const("rota", 2, e.Const("rot", 2, 0)), (float)e.Const("rota", 3, e.Const("rot", 3, 0))));
                    SetVec(mat, "_PtcRotUV", V("uvscale", Vector4.one));
                    SetVec(mat, "_PtcColor", V("color", Vector4.one));   // gamma, raw
                    double adm = e.Const("admult", 0, 1);
                    SetVec(mat, "_PtcMlt", new Vector4((float)adm, 0, 0, 0));
                    if (adm <= 0) ctx.Warnings.Add(tag + ": 1764443 admult is 0 at rest: invisible until its clips animate it (_PtcMlt.x)");
                    break;
                }
                case ParticleFamily.FlowScroll:
                {
                    MaterialsFile.Extra fl = Ex("flow"), sc = Ex("scroll");
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, fl != null ? fl.Map : null, "_FlowTex", null);
                    Layer(ctx, mat, tag, modelFolder, sc.Map, "_LayerTex", null);
                    if (fl == null) ctx.Warnings.Add(tag + ": flow-scroll particle without its flow layer: undistorted");
                    SetVec(mat, "_Flow", V("flow", new Vector4(1, 1, 1, 0)));
                    SetF(mat, "_BasePtrb", (float)e.Const("perturb", 0, 0.0));
                    SetF(mat, "_PtcPertScale", (float)e.Const("pertscl", 0, 1.0));
                    break;
                }
                case ParticleFamily.FlowLayer:
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    MaterialsFile.Extra lay = Ex("opacitytile");
                    Layer(ctx, mat, tag, modelFolder, lay != null ? lay.Map : null, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("flow") != null ? Ex("flow").Map : null, "_FlowTex", null);
                    if (lay == null) ctx.Warnings.Add(tag + ": flow-layer particle without its opacitytile layer");
                    if (Ex("flow") == null) ctx.Warnings.Add(tag + ": flow-layer particle without its flow layer (not exported): the layer scrolls undistorted");
                    SetVec(mat, "_LayerScroll", V("uvscrol", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_LayerFlowUV", V("flowuv", Vector4.zero));
                    break;
                case ParticleFamily.Nebula:
                {
                    // 728777: the mask (a puff flipbook) is the shape, the "background" star field the
                    // colour, in screen space; no baseColor. _MainTex holds the mask too (unused by the
                    // family; it keeps the inspector and ParticleEffects' empty-_MainTex fallback quiet).
                    MaterialsFile.Extra mask = Ex("mask"), bg = Ex("background"), pt = Ex("perturb");
                    Layer(ctx, mat, tag, modelFolder, mask != null ? mask.Map : null, "_MaskTex", null);
                    Layer(ctx, mat, tag, modelFolder, mask != null ? mask.Map : bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, bg != null ? bg.Map : null, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, pt != null ? pt.Map : null, "_PerturbTex", null);
                    if (mask == null) ctx.Warnings.Add(tag + ": nebula particle without its mask layer: drawn as full quads");
                    SetF(mat, "_BasePtrb", (float)e.Const("perturb", 0, 0.0));
                    SetVec(mat, "_PtcUVSS", V("uvss", new Vector4(0, 0, 1, 0)));
                    // the PS names it zotile; materials.json has carried it as xotile
                    SetF(mat, "_ScreenTile", (float)e.Const("zotile", 0, e.Const("xotile", 0, 1.0)));
                    break;
                }
                case ParticleFamily.Fade:
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    SetF(mat, "_PtcVcColour", e.Profile == "fx-alpha" || e.Amat == 43832 || e.Amat == 44558 || e.Amat == 959288 || e.Amat == 2490927 || e.Amat == 43145
                                              || e.Amat == 57144 || e.Amat == 2477938 || e.Amat == 45720 || e.Amat == 991036 || e.Amat == 339022
                                              || e.Amat == 2141151 || e.Amat == 2659965 ? 1f : 0f);   // census batch 15: = 2490927   // 19255, 43832, 44558 x 2 vc; 1601524 the texture alone
                    if (e.Amat == 57144) Layer(ctx, mat, tag, modelFolder, Ex("cutout") != null ? Ex("cutout").Map : null, "_MaskTex", null);   // t1, .r (ps 31 read 2026-11-06)
                    if (e.Amat == 991036)
                    {
                        // census E (ps 20 / vs 0 read 2026-11-06): t1 perturb (the extra; maps.distortion is the same file), one tap at uv0 + t ptscrll
                        SetF(mat, "_PtcSoftPert", 1f);
                        Layer(ctx, mat, tag, modelFolder, Ex("perturb") != null ? Ex("perturb").Map : e.Map("distortion"), "_PerturbTex", null);
                        SetVec(mat, "_PtcPert", new Vector4((float)e.Const("perturb", 0, 0), 0, 0, 0));
                        SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("ptscrll", 0, 0), (float)e.Const("ptscrll", 1, 0), 0, 0));
                        SetF(mat, "_FrameBlend", 0f);
                    }
                    if (e.Amat == 339022)
                    {
                        // census G (ps 12 read 2026-11-06): alpha x (1 - soft)^deppow (_PtcEdge.x 2: CM_PtcNearFade); the scene-alpha bit not ported
                        SetVec(mat, "_PtcEdge", new Vector4(2, 0, (float)e.Const("deppow", 0, 1), 0));
                        SetF(mat, "_FrameBlend", 0f);
                    }
                    if (e.Amat == 44558 || e.Amat == 43145 || e.Amat == 2477938)
                    {
                        SetF(mat, "_Cutoff", 0.5f);   // the shaders cut at a literal 0.5
                        SetF(mat, "_AdditiveFog", 0f);   // opaque (2026-11-06): GW2 fogs toward the fog colour (+ fog), not to black
                        SetF(mat, "_ZWrite", 1f);
                    }
                    MaterialsFile.Extra add = Ex("add");
                    bool addLayer = add != null && e.Gw2.ContainsKey("addcolr");
                    if (addLayer)
                    {
                        Layer(ctx, mat, tag, modelFolder, add.Map, "_AddTex", null);
                        SetColor(mat, "_AddColor", C("addcolr"));
                        SetF(mat, "_AddStepMin", (float)e.Const("stepmin", 0, 0.75));
                    }
                    SetF(mat, "_UseAddLayer", addLayer ? 1f : 0f);
                    break;
                case ParticleFamily.StepAlpha:
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    SetF(mat, "_StepMin", (float)e.Const("stepmin", 0, 0.75));
                    SetF(mat, "_AlphaScale", (float)e.Const("fadedif", 0, e.Const("diffade", 0, 1.0)));
                    // 56023 fades by diffade and colours 2 T vc; 27302 / 45993 / 23538 fade by the vertex red
                    SetF(mat, "_PtcFadeVcR", e.Amat == 56023 || e.Amat == 58202 || e.Amat == 3672407 || e.Amat == 2247287 ? 0f : 1f);
                    SetF(mat, "_PtcVcColour", e.Amat == 56023 ? 1f : e.Amat == 58202 ? 2f : 0f);   // 58202: x vc.rgb without the x 2
                    SetF(mat, "_PtcStepLum", e.Amat == 23538 || e.Amat == 53647 ? 1f : 0f);
                    // straight alpha: 1 = 52696's (also 3672407 census E, 56002 census F); 2 = 2247287's edge colour + hard step (census G)
                    SetF(mat, "_PtcStraight", e.Amat == 2247287 ? 2f
                                            : e.Amat == 52696 || e.Amat == 24297 || e.Amat == 53315 || e.Amat == 3672407 || e.Amat == 56002 ? 1f : 0f);
                    if (e.Amat == 3672407)
                    {
                        // census E (ps 12 / vs 0 read 2026-11-06): GW2 reads no vertex colour; stepcol.w stands where vc.a is (white ramp: both 1),
                        // stepcol.x x diffade scales A; the white mask and the ~0 perturb are not ported
                        SetF(mat, "_AlphaScale", (float)(e.Const("diffade", 0, 1.0) * e.Const("stepcol", 0, 1.0)));
                        SetF(mat, "_FrameBlend", 0f);
                    }
                    if (e.Amat == 2247287)
                    {
                        // census G (ps 12 / vs 0 read 2026-11-06): edgecol (gamma, raw; .w mixes the hard step in)
                        SetVec(mat, "_PtcColor", V("edgecol", new Vector4(0, 0, 0, 0)));
                        SetF(mat, "_FrameBlend", 0f);
                    }
                    if (e.Amat == 1009235)
                    {
                        // census F (ps 12 / vs 0 read 2026-11-06): the "multiply" extra perturbs the single tap; upan / pertam are animated offsets
                        Layer(ctx, mat, tag, modelFolder, Ex("multiply")?.Map, "_PerturbTex", null);
                        SetF(mat, "_PtcSoftPert", 1f);
                        SetF(mat, "_FrameBlend", 0f);
                        SetVec(mat, "_PtcPert", new Vector4((float)e.Const("pertam", 0, 0), 0, 0, 0));
                        SetVec(mat, "_PtcRotUV", new Vector4((float)e.Const("upan", 0, 0), 0, 0, 0));
                        SetVec(mat, "_PtcPertSpeed", new Vector4(0, (float)e.Const("vpan", 0, 0), 0, 0));
                    }
                    if (e.Amat == 53315)
                    {
                        SetF(mat, "_Cutoff", 0.5f);           // the shader's literal
                        SetF(mat, "_AdditiveFog", 0f);        // opaque: fogs toward the fog colour
                        SetF(mat, "_ZWrite", 1f);
                    }   // rgb = T, the blend takes alpha
                    break;
                case ParticleFamily.RotMask:
                {
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    MaterialsFile.Extra second = e.Extras.Count > 0 ? e.Extras[0] : null;
                    Layer(ctx, mat, tag, modelFolder, second != null ? second.Map : null, "_LayerTex", null);
                    SetVec(mat, "_PtcRotUV", new Vector4((float)e.Const("uvoffst", 0, 0), (float)e.Const("uvoffst", 1, 0), (float)e.Const("uvoffst", 2, 1), (float)e.Const("uvoffst", 3, 1)));
                    // the export names GW2's "rota" "rot" (its name table), either is read
                    SetVec(mat, "_PtcRot", new Vector4((float)e.Const("rota", 0, e.Const("rot", 0, 0)), (float)e.Const("rota", 1, e.Const("rot", 1, 0)),
                                                       (float)e.Const("rota", 2, e.Const("rot", 2, 0)), (float)e.Const("rota", 3, e.Const("rot", 3, 0))));
                    SetVec(mat, "_PtcColor", new Vector4((float)e.Const("color", 0, 1), (float)e.Const("color", 1, 1), (float)e.Const("color", 2, 1), (float)e.Const("color", 3, 1)));
                    SetVec(mat, "_PtcMlt", new Vector4((float)e.Const("mltblnd", 0, 1), (float)e.Const("mltblnd", 1, 0), 0, 0));
                    break;
                }
                case ParticleFamily.Swirl:
                {
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    MaterialsFile.Extra b2 = e.ExtraOf("diffuseb"), mk = e.ExtraOf("mask");
                    Layer(ctx, mat, tag, modelFolder, b2 != null ? b2.Map : null, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, mk != null ? mk.Map : null, "_MaskTex", null);
                    SetVec(mat, "_PtcRotUV", new Vector4((float)e.Const("uvoffst", 0, 0), (float)e.Const("uvoffst", 1, 0), (float)e.Const("uvoffst", 2, 1), (float)e.Const("uvoffst", 3, 1)));
                    SetVec(mat, "_PtcRot", new Vector4((float)e.Const("rota", 0, e.Const("rot", 0, 0)), (float)e.Const("rota", 1, e.Const("rot", 1, 0)),
                                                       (float)e.Const("rota", 2, e.Const("rot", 2, 0)), (float)e.Const("rota", 3, e.Const("rot", 3, 0))));
                    SetVec(mat, "_PtcRotB", new Vector4((float)e.Const("rotb", 0, 0), (float)e.Const("rotb", 1, 0), 0, 0));
                    SetVec(mat, "_PtcColor", new Vector4((float)e.Const("color", 0, 1), (float)e.Const("color", 1, 1), (float)e.Const("color", 2, 1), (float)e.Const("color", 3, 1)));
                    SetVec(mat, "_PtcMlt", new Vector4((float)e.Const("mltblnd", 0, 1), (float)e.Const("mltblnd", 1, 0), 0, 0));
                    break;
                }
                case ParticleFamily.Glyph:
                {
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    MaterialsFile.Extra ic = Ex("icon"), cu = Ex("cutout");
                    Layer(ctx, mat, tag, modelFolder, ic != null ? ic.Map : null, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, cu != null ? cu.Map : null, "_MaskTex", null);
                    SetF(mat, "_StepMin", (float)e.Const("step", 0, 0.99));
                    SetF(mat, "_PtcCugfade", (float)e.Const("cugfade", 0, 1));
                    SetF(mat, "_AlphaScale", (float)e.Const("diffade", 0, 1));
                    break;
                }
                case ParticleFamily.PerturbGlow:
                {
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    MaterialsFile.Extra pt = Ex("perturb"), pm = Ex("perturbmask");
                    Layer(ctx, mat, tag, modelFolder, pt != null ? pt.Map : null, "_PerturbTex", null);
                    Layer(ctx, mat, tag, modelFolder, pm != null ? pm.Map : null, "_MaskTex", null);
                    Layer(ctx, mat, tag, modelFolder, e.Map("emissionMap"), "_LayerTex", null);   // the glow slot
                    SetF(mat, "_StepMin", (float)e.Const("stepmin", 0, 0.75));
                    SetVec(mat, "_PtcGlowA", V("glowcfb", new Vector4(0, 0, 0, 1)));
                    SetVec(mat, "_PtcGlowB", V("glowcf", Vector4.one));
                    // 1765353 (census D, ps 35 / vs 3 read 2026-11-06): _PtcPert.z 1, the perturb triplanar in world space
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("ptscale", 0, 1), (float)e.Const("ptamnt", 0, 0), e.Amat == 1765353 ? 1f : 0f, 0));
                    SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("xspeed", 0, 0), (float)e.Const("yspeed", 0, 0),
                                                             (float)e.Const("xadd", 0, 0), (float)e.Const("yadd", 0, 0)));
                    break;
                }
                case ParticleFamily.LitStep:
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    SetF(mat, "_StepMin", (float)e.Const("step", 0, e.Const("stepmin", 0, 0.75)));     // 58114 / 191522 name it stepmin
                    SetF(mat, "_AlphaScale", (float)e.Const("diffade", 0, 1));
                    SetF(mat, "_PtcLitMode", e.Amat == 48318 || e.Amat == 2591622 ? 1f : e.Amat == 50686 ? 2f   // 2591622 (census batch 08): = 48318 (fogamt)
                                           : e.Amat == 2038108 ? 1f   // census batch 06: = 48318 x ModelColor (white)
                                           : e.Amat == 43955 || e.Amat == 53114 || e.Amat == 46939 || e.Amat == 1763922
                                             || e.Amat == 72966 || e.Amat == 79057 || e.Amat == 88004 || e.Amat == 1377633 || e.Amat == 53784 ? 3f   // census batch 08 (53784: batch 15)
                                           : e.Amat == 53182 ? 4f : e.Amat == 53187 ? 5f : e.Amat == 665567 ? 6f : e.Amat == 543111 || e.Amat == 560796 ? 8f
                                           : e.Amat == 58114 ? 10f : e.Amat == 191522 || e.Amat == 234797 ? 11f : e.Amat == 2490926 || e.Amat == 2591886 ? 12f : e.Amat == 56216 ? 13f
                                           : e.Amat == 1009180 || e.Amat == 511545 || e.Amat == 58224 ? 16f : e.Amat == 2075349 ? 17f : 0f);
                    // mode 3's options (census D / F); every LitStep material sets them, so stale values cannot leak
                    SetF(mat, "_AlphaPremultiply", e.Amat == 46939 || e.Amat == 72966 || e.Amat == 79057 || e.Amat == 88004 || e.Amat == 53784 ? 1f : 0f);   // 46939: rgb x a3 (One / InvSrcColor); census batch 08 too
                    SetF(mat, "_PtcFadeVcR", e.Amat == 1763922 ? 1f : 0f);                           // 1763922: family 10's step of T.a vc.a x vc.r
                    if (e.Amat == 46939 || e.Amat == 1763922) SetF(mat, "_FrameBlend", 0f);          // GW2 samples t0 once
                    if (e.Amat == 560796)
                    {
                        // census D (ps 16 / vs 0 read 2026-11-06, mode 8 made general): t1 the "normal" role; ambcol; frame-blended, soft 17,
                        // straight alpha at AlphaRef (_FrameBlend 1, _Cutoff 1/255, the transparent path: the defaults)
                        Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_LayerTex", null);
                        SetVec(mat, "_PtcColor", V("ambcol", new Vector4(0, 0, 0, 1)));          // gamma, raw
                    }
                    if (e.Amat == 2490926 || e.Amat == 2591886)
                    {
                        // census D (ps 33 / vs 3 read 2026-11-06, mode 12): t1 a NormalMap import; speccol (.w the power); ambient
                        Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_LayerTex", null);
                        SetVec(mat, "_PtcColor", V("speccol", new Vector4(0.5f, 0.5f, 0.5f, 32)));   // gamma, raw
                        SetVec(mat, "_PtcPert", new Vector4((float)e.Const("ambient", 0, 0), 0, 0, 0));
                        SetF(mat, "_FrameBlend", 0f);
                    }
                    if (e.Amat == 56216)
                    {
                        // census D (ps 31 / vs 0 read 2026-11-06, mode 13): t1 a NormalMap import
                        Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_LayerTex", null);
                        SetF(mat, "_FrameBlend", 0f);
                    }
                    if (e.Amat == 1009180 || e.Amat == 511545 || e.Amat == 58224)
                    {
                        // census F (ps 28 / vs 0 read 2026-11-06, mode 16): GW2 lights it through its light buffer; the port lights maps.normal itself
                        Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_LayerTex", null);
                        SetVec(mat, "_PtcColor", V("speccp", new Vector4(1, 1, 1, 32)));         // rgb gamma (raw), w the power
                        SetF(mat, "_FrameBlend", 0f);
                        SetF(mat, "_AdditiveFog", 0f);        // opaque: fogs toward the fog colour
                        SetF(mat, "_ZWrite", 1f);
                    }
                    if (e.Amat == 2075349)
                    {
                        // census F (ps 16 / vs 0 read 2026-11-06, mode 17): t1 normal -> _LayerTex, t2 subsurface -> _MaskTex
                        Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_LayerTex", null);
                        Layer(ctx, mat, tag, modelFolder, Ex("subsurface")?.Map, "_MaskTex", null);
                        SetVec(mat, "_PtcColor", V("ssscolr", Vector4.one));                     // gamma, raw
                        SetVec(mat, "_PtcPert", new Vector4((float)e.Const("sssmult", 0, 1), (float)e.Const("normals", 0, 1), 0, 0));
                        SetF(mat, "_FrameBlend", 0f);
                    }
                    if (e.Amat == 665567)
                    {
                        // ps 35 / vs 3 read 2026-11-06: flow -> _FlowTex (t1), ageramp -> _LayerTex (t2); _Flow = (flowuvs, flowpow)
                        Layer(ctx, mat, tag, modelFolder, Ex("flow") != null ? Ex("flow").Map : null, "_FlowTex", null);
                        Layer(ctx, mat, tag, modelFolder, Ex("ageramp") != null ? Ex("ageramp").Map : null, "_LayerTex", null);
                        SetVec(mat, "_Flow", new Vector4((float)e.Const("flowuvs", 0, 1), (float)e.Const("flowpow", 0, 0), 0, 0));
                    }
                    if (e.Amat == 543111)
                    {
                        // ps 26 / vs 0 read 2026-11-06 (mode 8): opaque, normal-mapped, lit from above + ambcol
                        Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_LayerTex", null);   // t1, the "normal" role
                        SetVec(mat, "_PtcColor", V("ambcol", new Vector4(0, 0, 0, 1)));          // gamma, raw
                        SetF(mat, "_FrameBlend", 0f);         // one tap, as GW2's
                        SetF(mat, "_Cutoff", 0.5f);           // the shader's literal
                        SetF(mat, "_AdditiveFog", 0f);        // opaque: fogs toward the fog colour
                        SetF(mat, "_ZWrite", 1f);
                    }
                    if (e.Amat == 58114)
                    {
                        // ps 37 / vs 3 read 2026-11-06 (mode 10): emissionMap -> _LayerTex (t1, sRGB), addmask -> _MaskTex (t2, raw); upan, vpan
                        Layer(ctx, mat, tag, modelFolder, e.Map("emissionMap"), "_LayerTex", null);
                        Layer(ctx, mat, tag, modelFolder, Ex("addmask")?.Map, "_MaskTex", null);
                        SetVec(mat, "_PtcPert", new Vector4((float)e.Const("upan", 0, 0), (float)e.Const("vpan", 0, 0), 0, 0));
                    }
                    if (e.Amat == 58114 || e.Amat == 191522) SetF(mat, "_FrameBlend", 0f);              // GW2 samples t0 once
                    if (e.Amat == 50686)
                    {
                        SetF(mat, "_Cutoff", 0.5f);           // the shader's literal
                        SetF(mat, "_AdditiveFog", 0f);        // opaque: fogs toward the fog colour
                        SetF(mat, "_ZWrite", 1f);
                        SetVec(mat, "_PtcLitK", new Vector4(8, 1, 0.1f, 0));   // minlum: the literal 0.1
                    }
                    SetVec(mat, "_PtcLitK", new Vector4((float)e.Const("deppow", 0, 8), (float)e.Const("ambint", 0, 1), (float)e.Const("minlum", 0, 0.1), 0));
                    if (e.Amat == 46939) SetVec(mat, "_PtcLitK", new Vector4(8, 1, 0, 0));   // census D: ambint 1, minlum 0 (GW2's 46939 has neither)
                    if (e.Amat == 72966 || e.Amat == 79057 || e.Amat == 88004 || e.Amat == 1377633 || e.Amat == 53784)   // census batch 08: minint as minlum; height fade (pfades) not ported
                        SetVec(mat, "_PtcLitK", new Vector4(8, (float)e.Const("ambint", 0, 1), (float)e.Const("minint", 0, e.Const("minlum", 0, 0.1)), 0));
                    break;
                case ParticleFamily.FlowDistort:
                {
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    var ex = e.Extras;
                    Layer(ctx, mat, tag, modelFolder, ex.Count > 0 ? ex[0].Map : null, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, ex.Count > 1 ? ex[1].Map : null, "_FlowTex", null);
                    SetVec(mat, "_PtcDistAmt", new Vector4((float)e.Const("distamt", 0, 0), (float)e.Const("distamt", 1, 0), (float)e.Const("distamt", 2, 0), 0));
                    break;
                }
                case ParticleFamily.FlowNoise:
                    // 3670935 (ps 12 / vs 0 read 2026-11-06): t1 noise at uv1, t2 flow at uv2
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("noise")?.Map, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("flow")?.Map, "_FlowTex", null);
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("fscalex", 0, 1), (float)e.Const("fscaley", 0, 1), (float)e.Const("nscalex", 0, 1), (float)e.Const("nscaley", 0, 1)));
                {
                    // 2490954 (census D, ps 12 / vs 0 read 2026-11-06): a = n T.a vc.a soft (no 2 ovrb: ovrb 0.5), and the uv1 / uv2 TexTransform
                    // scrolls (u per second, _PtcPertSpeed.zw; 3670935 has none)
                    double su1 = 0, su2 = 0;
                    foreach (MaterialsFile.TexTransform tt in e.TexTransforms)
                    {
                        if (tt.Uv == 1) su1 = tt.Scroll[0];
                        if (tt.Uv == 2) su2 = tt.Scroll[0];
                        if ((tt.Uv == 1 || tt.Uv == 2) && System.Math.Abs(tt.Scroll[1]) > 1e-6)
                            ctx.Warnings.Add(tag + ": uv" + tt.Uv + " v-scroll not ported (family 20 scrolls u only)");
                    }
                    SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("flow", 0, 0), e.Amat == 2490954 ? 0.5f : (float)e.Const("ovrb", 0, 1), (float)su1, (float)su2));
                    if (e.Amat == 2490954) SetF(mat, "_FrameBlend", 0f);   // GW2 samples t0 once
                    break;
                }
                case ParticleFamily.LitNormal:
                    // 698549 (ps 37 / vs 0 read 2026-11-06): perturbed, normal-mapped, sun specular + rim
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("perturb")?.Map, "_PerturbTex", null);
                    SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("ptscrll", 0, 0), (float)e.Const("ptscrll", 1, 0), 0, 0));
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("perturb", 0, 0), 0, 0, 0));
                    SetVec(mat, "_PtcLitK", new Vector4((float)e.Const("speccp", 0, 0.5), (float)e.Const("speccp", 1, 0.5), (float)e.Const("speccp", 2, 0.5), (float)e.Const("speccp", 3, 32)));
                    SetVec(mat, "_PtcColor", new Vector4((float)e.Const("rimcol", 0, 0), (float)e.Const("rimcol", 1, 0), (float)e.Const("rimcol", 2, 0), 1));
                    SetF(mat, "_PtcLitMode", e.Amat == 643098 || e.Amat == 991035 ? 7f : 0f);   // 991035 (census G): = 643098 byte-identical
                    if (e.Amat == 643098 || e.Amat == 991035)
                    {
                        // ps 11 / vs 0 read 2026-11-06 (_PtcLitMode 7): perturb at t panim (both axes), spec |N.L|^specpow speccol, rim power
                        Layer(ctx, mat, tag, modelFolder, Ex("perturb") != null ? Ex("perturb").Map : e.Map("distortion"), "_PerturbTex", null);   // t2
                        double pa = e.Const("panim", 0, 0);
                        SetVec(mat, "_PtcPertSpeed", new Vector4((float)pa, (float)pa, 0, 0));
                        SetVec(mat, "_PtcLitK", new Vector4((float)e.Const("speccol", 0, 1), (float)e.Const("speccol", 1, 1), (float)e.Const("speccol", 2, 1), (float)e.Const("specpow", 0, 25)));
                        SetVec(mat, "_PtcColor", new Vector4((float)e.Const("rimcol", 0, 0), (float)e.Const("rimcol", 1, 0), (float)e.Const("rimcol", 2, 0), (float)e.Const("rimpow", 0, 1)));
                    }
                    break;
                case ParticleFamily.ProjTile:
                    // 1764445 (ps 12 read 2026-11-06; the epilogues' orb)
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("projtile")?.Map, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("flow")?.Map, "_FlowTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("fademask")?.Map, "_MaskTex", null);
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("perturb", 0, 0), (float)e.Const("pscale", 0, 1), 0, 0));
                    break;
                case ParticleFamily.ScrollMask:
                {
                    // 2313770 (ps 31 / vs 3 read 2026-11-06; Whirling Light); _AddTex is the mask (_UseAddLayer stays 0)
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("scrolla")?.Map, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("scrollb")?.Map, "_MaskTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("scrollc")?.Map, "_FlowTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("mask")?.Map, "_AddTex", null);
                    Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_PerturbTex", null);
                    float K(string n) => (float)e.Const(n, 0, 0);
                    SetVec(mat, "_PtcMlt", new Vector4((float)e.Const("allscl", 0, 1), (float)e.Const("pertscl", 0, 1), K("pertamt"), 0));
                    SetVec(mat, "_PtcPertSpeed", new Vector4(K("difspdu"), K("difspdv"), 0, 0));
                    SetVec(mat, "_PtcRot", new Vector4(K("aspdu"), K("aspdv"), K("bspdu"), K("bspdv")));
                    SetVec(mat, "_PtcRotB", new Vector4(K("cspdu"), K("cspdv"), 0, 0));
                    break;
                }
                case ParticleFamily.Step:
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    SetF(mat, "_StepMin", (float)e.Const("step", 0, 0.75));
                    bool difFade = e.Gw2.ContainsKey("diffade");   // 48767 has none: its fade is the vertex red
                    SetF(mat, "_AlphaScale", (float)e.Const("diffade", 0, 1.0));
                    SetF(mat, "_PtcFadeVcR", difFade ? 0f : 1f);
                    SetF(mat, "_PtcVcColour", difFade ? 1f : 0f);
                    if (e.Amat == 1938409 || e.Amat == 2490884 || e.Amat == 2037982 || e.Amat == 543181 || e.Amat == 1977901)   // census batch 04: = 1938409 (fogmod not ported; 543181 unscrolled)
                    {
                        // census E / G (ps 31 / vs 3 read 2026-11-06): one tap at uv0 + (perturb(uv0 + t (pspedu, pspedv)).rg x 2 - 1) perturb
                        // (_PtcSoftPert 1); t1 the perturb extra (1938409's maps.distortion is the same file)
                        SetF(mat, "_PtcSoftPert", 1f);
                        Layer(ctx, mat, tag, modelFolder, Ex("perturb") != null ? Ex("perturb").Map : e.Map("distortion"), "_PerturbTex", null);
                        SetVec(mat, "_PtcPert", new Vector4((float)e.Const("perturb", 0, 0), 0, 0, 0));
                        SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("pspedu", 0, 0), (float)e.Const("pspedv", 0, 0), 0, 0));
                        SetF(mat, "_FrameBlend", 0f);
                    }
                    if (e.Amat == 1676190)
                    {
                        // census G (ps 34 / vs 0 read 2026-11-06): = 54722 but x vc on all four (no x 2) instead of x vc.r
                        SetF(mat, "_PtcFadeVcR", 0f);
                        SetF(mat, "_AlphaScale", 1f);
                        SetF(mat, "_PtcVcColour", 2f);
                    }
                    break;
                case ParticleFamily.StepRamp:
                {
                    // 1692678 (ps 31 / vs 3 read 2026-11-06)
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("ramp") != null ? Ex("ramp").Map : null, "_MaskTex", null);
                    SetF(mat, "_StepMin", (float)e.Const("step", 0, 0.75));
                    SetF(mat, "_AlphaScale", (float)e.Const("diffade", 0, 1));
                    SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("scrlspd", 0, 0), 0, 0, 0));
                    if (Ex("ramp") == null) ctx.Warnings.Add(tag + ": 1692678 without its ramp: unmasked");
                    break;
                }
                case ParticleFamily.RadialGlow:
                    // 2467787: no texture (the blend is forced above)
                    Layer(ctx, mat, tag, modelFolder, null, "_MainTex", null);
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("gradpwr", 0, 1), 0, 0, 0));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case ParticleFamily.RangeFade:
                    // 1760986 (ps 12 / vs 0 read 2026-11-06); the depth fade divides by the constant x (SoftFadeConst)
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("rnge", 0, 0.2), 0, 0, 0));
                    break;
                case ParticleFamily.NoiseMask:
                    // 919274 (ps 31 / vs 3 read 2026-11-06): t0 is the slot the material names "mask" (643100, the
                    // puff: T, its alpha is the sprite's shape), t1 the one it names "diffuse" (905468 / 831296 /
                    // 643104, seamless noise read in octaves at scale k). Model 1764172's material lists them in
                    // that order (textures[0] token "mask", [1] "diffuse"). Bound the other way round (2026-11-07)
                    // T.a was the noise's solid 1: every steam particle drew as a hard-edged translucent square.
                    Layer(ctx, mat, tag, modelFolder, Ex("mask")?.Map ?? bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, bc, "_MaskTex", null);
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("scale", 0, 1), (float)e.Const("speed", 0, 0), 0, 0));
                    SetVec(mat, "_FlowStep", V("steprm", new Vector4(0, 1, 0, 0)));
                    SetVec(mat, "_PtcGlowA", V("colorl", Vector4.one));   // gamma, raw
                    SetVec(mat, "_PtcGlowB", V("colorh", Vector4.one));
                    break;
                case ParticleFamily.MvRamp:
                    // 2592288 (ps 20 / vs 0 read 2026-11-06): t0 baseColor (R ramp index, A alpha), t1 the motion vectors (maps.normal)
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_FlowTex", null);
                    SetVec(mat, "_Flow", V("uvmvspd", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_PtcGlowA", V("frontb", Vector4.zero));                       // gamma, raw
                    SetVec(mat, "_PtcGlowB", Vec2Name(e, "frnta", "frnt", Vector4.one));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case ParticleFamily.MvMacro:
                {
                    // 2434561 / 2491255 / 2313833 / 3331263 (ps read 2026-11-06). Slots (census G, from the PNGs): t0 = the "normal" extra (the
                    // flipbook: normal rg, backlight mask b, alpha a; Data), t1 = baseColor (the macro weights; sRGB), t2 = motionvector,
                    // t3 = flashflipboo (3331263)
                    Layer(ctx, mat, tag, modelFolder, Ex("normal")?.Map, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, bc, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("motionvector")?.Map, "_FlowTex", null);
                    bool flash = e.Amat == 3331263;
                    Layer(ctx, mat, tag, modelFolder, flash ? Ex("flashflipboo")?.Map : null, "_MaskTex", null);
                    SetF(mat, "_PtcLitMode", flash ? 18f : 0f);                                        // read by family 43 only
                    SetVec(mat, "_Flow", V("uvmvspd", new Vector4(1, 1, 0, 0)));
                    // the colours' names differ by AMAT: frontb / frnt(a) / backb / back(a) (2434561, 2313833), bfront / afrnt / bback / aback
                    // (2491255), bfront / afront / bback / aback (3331263); all at the same cbuffer slots
                    string Nm(params string[] ns) { foreach (string n in ns) if (e.Gw2.ContainsKey(n)) return n; return ns[0]; }
                    SetVec(mat, "_PtcGlowA", V(Nm("frontb", "bfront"), Vector4.zero));                // gamma, raw
                    SetVec(mat, "_PtcGlowB", V(Nm("frnta", "frnt", "afrnt", "afront"), Vector4.zero));
                    SetVec(mat, "_PtcRot", V(Nm("backb", "bback"), Vector4.zero));
                    SetVec(mat, "_PtcRotB", V(Nm("backa", "back", "aback"), Vector4.zero));
                    SetVec(mat, "_PtcRotUV", V("bckrnge", new Vector4(0, 1, 0, 1)));
                    SetVec(mat, "_PtcColor", V("backlit", Vector4.zero));
                    SetVec(mat, "_PtcDistAmt", V("cntrpos", Vector4.zero));                            // GW2 world offset (as family 54); UNPROVEN
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("normstr", 0, 0), (float)e.Const("vwoffst", 0, 0), 0, 0));
                    if (flash)
                    {
                        SetVec(mat, "_FireColorL", V("bflash", Vector4.one));
                        SetVec(mat, "_FireColorH", V("blash", Vector4.one));
                        SetVec(mat, "_PtcMlt", V("bckoff", Vector4.zero));
                        SetVec(mat, "_PtcPertSpeed", V("flshtil", new Vector4(1, 1, 0, 0)));
                    }
                    float mm = (float)(e.Const("macrmul", 0, 1) / ctx.UnityScale);               // GW2 units -> Unity units
                    Vector4 mu = V("macrouv", new Vector4(0, 0, 0.5f, 0.5f));
                    SetVec(mat, "_PtcUVSS", new Vector4(mu.x * mm, mu.y * mm, mu.z, mu.w));
                    SetF(mat, "_FrameBlend", 0f);
                    if (System.Math.Abs(e.Const("fogamt", 0, 1) - 1) > 1e-3) ctx.Warnings.Add(tag + ": MvMacro fogamt != 1: GW2's scaled fog not ported");
                    break;
                }
                case ParticleFamily.SmokeHue:
                {
                    // 3331524 (ps 12 / vs 0 read 2026-11-06): t0 baseColor, t1 diffuseb, t2 smoke, t3 speccolor, t4 flow, t5 gradient
                    // (t13, GW2's engine cube: the reflection probe). _AddTex holds speccolor (_UseAddLayer stays 0)
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("diffuseb")?.Map, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("smoke")?.Map, "_MaskTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("speccolor")?.Map, "_AddTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("flow")?.Map, "_FlowTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("gradient")?.Map, "_PerturbTex", null);
                    float K(string n, double fb) => (float)e.Const(n, 0, fb);
                    SetVec(mat, "_PtcPert", new Vector4(K("smkmult", 0), K("smkscle", 1), K("smkscrl", 0), K("huesatr", 1)));
                    SetVec(mat, "_PtcPertSpeed", new Vector4(K("clrinfl", 0), K("refamt", 0), K("roughns", 0), K("spklmlt", 1)));
                    SetVec(mat, "_PtcMlt", new Vector4(K("ssmin", 0), K("ssmax", 1), K("fde", 1), K("opacity", 1)));
                    SetVec(mat, "_PtcDistAmt", new Vector4(K("gradpwr", 1), 0, 0, 0));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                }
                case ParticleFamily.NebulaFlow:
                {
                    // 797686 (ps 23 / vs 0 read 2026-11-06)
                    MaterialsFile.Extra mask = Ex("mask"), bg = Ex("background"), pt = Ex("perturb"), fl = Ex("flow");
                    Layer(ctx, mat, tag, modelFolder, mask?.Map, "_MaskTex", null);
                    Layer(ctx, mat, tag, modelFolder, mask?.Map, "_MainTex", null);      // unused; keeps ParticleEffects' empty-_MainTex fallback quiet (as Nebula)
                    Layer(ctx, mat, tag, modelFolder, bg?.Map, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, pt?.Map, "_PerturbTex", null);
                    Layer(ctx, mat, tag, modelFolder, fl?.Map, "_FlowTex", null);
                    SetVec(mat, "_Flow", V("flow", new Vector4(1, 1, 1, 0)));
                    SetF(mat, "_StepMin", (float)e.Const("stepmin", 0, 0.75));
                    SetF(mat, "_AlphaScale", (float)e.Const("stepfad", 0, 1.0));
                    SetF(mat, "_BasePtrb", (float)e.Const("perturb", 0, 0.0));
                    SetVec(mat, "_PtcUVSS", V("uvss", new Vector4(0, 0, 1, 0)));
                    SetF(mat, "_ScreenTile", (float)e.Const("zotile", 0, e.Const("xotile", 0, 1.0)));
                    break;
                }
                case ParticleFamily.PolarScroll:
                    // 1009882 (ps 23 / vs 0 read 2026-11-06)
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("scroller")?.Map, "_LayerTex", null);
                    SetVec(mat, "_PtcGlowA", V("colorl", Vector4.zero));    // gamma, raw
                    SetVec(mat, "_PtcGlowB", V("colorh", Vector4.one));
                    SetVec(mat, "_PtcUVSS", V("uvss", new Vector4(0, 0, 1, 1)));
                    SetVec(mat, "_PtcMlt", new Vector4((float)e.Const("uvscpow", 0, 1), 0, 0, 0));
                    break;
                case ParticleFamily.FlowScan:
                {
                    // 1692677 (ps 60 / vs 6 read 2026-11-06); _AddTex is the scanlines (_UseAddLayer stays 0)
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);                        // t0
                    Layer(ctx, mat, tag, modelFolder, Ex("mask")?.Map, "_MaskTex", null);           // t1
                    Layer(ctx, mat, tag, modelFolder, Ex("ramp")?.Map, "_LayerTex", null);          // t2
                    Layer(ctx, mat, tag, modelFolder, Ex("scanlines")?.Map, "_AddTex", null);       // t3
                    Layer(ctx, mat, tag, modelFolder, Ex("flow")?.Map, "_FlowTex", null);           // t4
                    float K(string n, double fb) => (float)e.Const(n, 0, fb);
                    SetVec(mat, "_PtcPert", new Vector4(K("flowscl", 1), K("flowspd", 0), K("dtlscl", 1), K("dtlspd", 0)));
                    SetVec(mat, "_PtcPertSpeed", new Vector4(K("slscale", 1), K("slscrll", 0), K("dtlopct", 1), K("dpthpwr", 0)));
                    SetVec(mat, "_PtcGlowA", V("dpthsst", new Vector4(0, 1, 0, 1)));
                    SetVec(mat, "_PtcColor", V("color", Vector4.one));                              // gamma, raw
                    double dd = e.Const("dpthamt", 0, 17.0);                                         // the soft fade's divisor (not in the lookup)
                    SetF(mat, "_SoftFade", dd > 0 ? 1f : 0f);
                    SetF(mat, "_DepDist", (float)(dd * ctx.UnityScale));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                }
                case ParticleFamily.FlowWorldTile:
                {
                    // 1763456 (ps 12 / vs 0 read 2026-11-06); _AddTex is the mask (_UseAddLayer stays 0)
                    List<MaterialsFile.Extra> ws = e.Extras.FindAll(x => x.Role == "wsmap");        // t2, t3 in export order
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("flow")?.Map, "_FlowTex", null);
                    Layer(ctx, mat, tag, modelFolder, ws.Count > 0 ? ws[0].Map : null, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, ws.Count > 1 ? ws[1].Map : null, "_MaskTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("mask")?.Map, "_AddTex", null);
                    SetVec(mat, "_Flow", V("flow", new Vector4(1, 1, 1, 0)));
                    SetColor(mat, "_FlowStart", C("startcl"));
                    SetColor(mat, "_FlowEnd", C("endcl"));
                    SetVec(mat, "_FlowStep", V("stepcol", new Vector4(0, 1, 0, 0)));
                    SetVec(mat, "_PtcPert", e.Gw2Vectors.ContainsKey("wstilea") ? V("wstilea", new Vector4(1, 1, 0, 0)) : V("wstile", new Vector4(1, 1, 0, 0)));   // exported as "wstile"
                    SetVec(mat, "_PtcPertSpeed", V("wstileb", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_PtcRot", V("dstblnd", Vector4.zero));
                    SetVec(mat, "_PtcRotB", V("crssm", new Vector4(1, 1, 0, 1)));
                    break;
                }
                case ParticleFamily.MotionFlip:
                {
                    // 2478033 (ps 12 / vs 0 read 2026-11-06). GW2's slots: t0 = the "normal" extra (raw RGBA flipbook), t1 = baseColor (macro
                    // weights), t2 motionvector, t3 projectionma (colour atlas), t4 projection (its motion vectors), t5 mask. _AddTex: no add layer
                    Vector4 V2(string a, string b, Vector4 fb) => e.Gw2Vectors.ContainsKey(a) ? V(a, fb) : V(b, fb);   // the export's renamed constants
                    Layer(ctx, mat, tag, modelFolder, Ex("normal")?.Map, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, bc, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("motionvector")?.Map, "_FlowTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("projectionma")?.Map, "_AddTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("projection")?.Map, "_PerturbTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("mask")?.Map, "_MaskTex", null);
                    SetVec(mat, "_PtcRot", V("uvmvspd", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_PtcRotB", V("pruvmvs", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_LayerScroll", V2("projmuv", "prokmuv", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_LayerFlowUV", V("macrouv", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_PtcDistAmt", V("cntrpos", Vector4.zero));                          // GW2 world offset; modlpos (engine-set, 0) -> the object origin
                    SetVec(mat, "_PtcMlt", new Vector4((float)e.Const("prjnstr", 0, e.Const("prknstr", 0, 0)), (float)e.Const("normstr", 0, 0),
                                                       (float)e.Const("fogamt", 0, 1), 0));
                    SetVec(mat, "_PtcColor", V2("projcol", "prokcol", Vector4.zero));                // gamma, raw
                    SetVec(mat, "_FireColorL", V("frontb", Vector4.zero));
                    SetVec(mat, "_FireColorH", V2("frnta", "frnt", Vector4.one));                    // .w scales the alpha
                    SetVec(mat, "_PtcGlowA", V("backb", Vector4.zero));
                    SetVec(mat, "_PtcGlowB", V2("backa", "back", Vector4.one));
                    SetVec(mat, "_PtcPert", V("bckrnge", new Vector4(0, 1, 0, 1)));
                    SetVec(mat, "_PtcPertSpeed", V("backlit", Vector4.zero));
                    SetF(mat, "_FrameBlend", 0f);                                                    // the family builds its own frames
                    if (System.Math.Abs(e.Const("fogamt", 0, 1) - 1) > 1e-3) ctx.Warnings.Add(tag + ": 2478033 fogamt != 1: GW2's scaled fog not ported");
                    break;
                }
                case ParticleFamily.GradSat:
                    // 2343765: no texture (_MainTex stays white); the blend is forced above
                    Layer(ctx, mat, tag, modelFolder, null, "_MainTex", null);
                    // 2502883 (census F): overdrv (z; 2343765's literal 4) and the inverted-vertex-colour / alpha-0 flag (w)
                    SetVec(mat, "_PtcMlt", new Vector4((float)e.Const("gradpwr", 0, 1), (float)e.Const("saturtn", 0, 1),
                                                       (float)e.Const("overdrv", 0, 4), e.Amat == 2502883 ? 1f : 0f));
                    SetF(mat, "_FrameBlend", 0f);
                    SetF(mat, "_AdditiveFog", 1f);                                                    // src One: GW2's x (1 - fog)
                    break;
                // census D (ports_census_D.md, ps read 2026-11-06)
                case ParticleFamily.FlashFade:
                    // 3331264 (ps 31 / vs 3): t0 baseColor, t1 flashflipboo (Data)
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("flashflipboo")?.Map, "_MaskTex", null);
                    SetVec(mat, "_PtcRot", V("flshtil", new Vector4(1, 1, 0, 0)));
                    SetF(mat, "_FrameBlend", 0f);
                    if (Ex("flashflipboo") == null) ctx.Warnings.Add(tag + ": 3331264 without its flash atlas: unflickered (the mask slot's default)");
                    if (System.Math.Abs(e.Const("fogfade", 0, 1) - 1) > 1e-3) ctx.Warnings.Add(tag + ": 3331264 fogfade != 1: GW2's partial fog not ported");
                    break;
                case ParticleFamily.MvTimeOpa:
                    // 2502997 (ps 35 / vs 3): t0 baseColor (R ramp index, A alpha), t1 the motion vectors (maps.normal), t2 opa, t3 flow
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_FlowTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("opa")?.Map, "_MaskTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("flow")?.Map, "_LayerTex", null);
                    SetVec(mat, "_Flow", V("uvmvspd", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_PtcGlowA", V("frontb", Vector4.zero));                                  // gamma, raw
                    SetVec(mat, "_PtcGlowB", Vec2Name(e, "frnta", "frnt", Vector4.one));
                    SetVec(mat, "_PtcPert", V("opatile", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("flowspd", 0, 0), (float)e.Const("flowspd", 1, 0),
                                                             (float)e.Const("flowout", 0, 0), (float)e.Const("flowout", 1, 1)));
                    SetVec(mat, "_PtcRotUV", new Vector4((float)e.Const("efallof", 0, 0), (float)e.Const("efallof", 1, 0), 0, 0));
                    SetF(mat, "_FrameBlend", 0f);                                                         // the family builds its own frames
                    if (System.Math.Abs(e.Const("fogamt", 0, 1) - 1) > 1e-3) ctx.Warnings.Add(tag + ": 2502997 fogamt != 1: GW2's scaled fog not ported");
                    break;
                case ParticleFamily.PrismCrystal:
                {
                    // 1377175 (ps 76 / vs 0): t0 baseColor, t1 maps.normal, t2 parallax (Data), t3 prism (Data, on _AddTex: no add layer)
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("parallax")?.Map, "_MaskTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("prism")?.Map, "_AddTex", null);
                    float K(string n, double fb) => (float)e.Const(n, 0, fb);
                    SetVec(mat, "_PtcPert", new Vector4(K("prsmspd", 0), K("prsmfad", 0), K("parptrb", 0), K("pardist", 0)));
                    SetVec(mat, "_PtcColor", V("parcol", new Vector4(0, 0, 0, 1)));                       // gamma, raw
                    SetVec(mat, "_PtcLitK", V("speccp", new Vector4(0, 0, 0, 1)));                         // gamma, raw; .w the power
                    SetF(mat, "_FrameBlend", 0f);
                    SetF(mat, "_Cutoff", 0.5f);                                                            // the shader's literal
                    SetF(mat, "_AdditiveFog", 0f);                                                         // opaque: fogs toward the fog colour
                    SetF(mat, "_ZWrite", 1f);
                    break;
                }
                // census E (ports_census_E.md, ps read 2026-11-06)
                case ParticleFamily.MvCloud:
                    // 2393352 (ps 20 / vs 0): t0 baseColor (cloud index r, emissive g, rim b, alpha a), t1 the motion vectors (maps.normal)
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_FlowTex", null);
                    SetVec(mat, "_Flow", V("uvmvspd", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_PtcGlowA", Vec2Name(e, "clouda", "cloud", Vector4.zero));   // gamma, raw
                    SetVec(mat, "_PtcGlowB", V("cloudb", Vector4.zero));
                    SetVec(mat, "_PtcColor", V("rimcol", Vector4.zero));
                    SetVec(mat, "_PtcMlt", V("emis", Vector4.zero));
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("rimbrt", 0, 1), (float)e.Const("rimamt", 0, 1), (float)e.Const("rimpow", 0, 1), (float)e.Const("steppow", 0, 1)));
                    SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("emibrt", 0, 1), (float)e.Const("emisam", 0, 1), (float)e.Const("emipow", 0, 1), 0));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case ParticleFamily.TileEdge:
                    // 1765593 (ps 12 / vs 0): t0 baseColor (r band weight, g base weight), t1 mask (tiled in view space); depth literal 50
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("mask")?.Map, "_MaskTex", null);
                    SetVec(mat, "_PtcPert", Vec2Name(e, "wstilea", "wstile", new Vector4(1, 1, 0, 0)));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case ParticleFamily.BounceEnv:
                {
                    // 3670570 (ps 16 / vs 0): t0 baseColor (a normal map, cutout in A), t1 cubemaps[0] (_EnvCube, approved 2026-11-06; GW2 axes, raw),
                    // t2 height (noise), t3 flow; GW2's engine cube (t13): the reflection probe
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("flow")?.Map, "_FlowTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("height")?.Map, "_LayerTex", null);
                    MaterialsFile.MapRef cube = e.Cubemaps.Count > 0 ? e.Cubemaps[0].Map : null;
                    Layer(ctx, mat, tag, modelFolder, cube, "_EnvCube", null);
                    bool hasCube = cube != null && mat.HasProperty("_EnvCube") && mat.GetTexture("_EnvCube") != null;
                    SetVec(mat, "_Flow", V("flow", new Vector4(1, 1, 1, 0)));
                    SetVec(mat, "_PtcRotUV", V("bouncuv", new Vector4(1, 1, 1, 1)));
                    SetVec(mat, "_PtcRot", new Vector4((float)e.Const("bouncrg", 0, 0), (float)e.Const("bouncrg", 1, 1), 0, 0));
                    SetVec(mat, "_PtcColor", V("nrmoff", Vector4.zero));
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("pixeluv", 0, 0), (float)e.Const("pixeluv", 1, 0), (float)e.Const("pixlspd", 0, 0), (float)e.Const("pixlspd", 1, 0)));
                    SetVec(mat, "_PtcMlt", new Vector4((float)e.Const("envamt", 0, 0), hasCube ? 1f : 0f, 0, 0));   // y: the cube is bound
                    SetF(mat, "_FrameBlend", 0f);
                    SetF(mat, "_Cutoff", 0.5f);           // the shader's literal (the Cutout preset set alphaCutoff)
                    SetF(mat, "_AdditiveFog", 0f);        // opaque: fogs toward the fog colour
                    SetF(mat, "_ZWrite", 1f);
                    if (!hasCube) ctx.Warnings.Add(tag + ": 3670570 without its cube: the reflection probe stands in");
                    break;
                }
                case ParticleFamily.MvOpacity:
                    // 2502998 (ps 20 / vs 0): t0 baseColor (R ramp index, A alpha), t1 the motion vectors (maps.normal), t2 opa, t3 flow
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_FlowTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("opa")?.Map, "_MaskTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("flow")?.Map, "_PerturbTex", null);
                    SetVec(mat, "_Flow", V("uvmvspd", new Vector4(1, 1, 0, 1)));
                    SetVec(mat, "_PtcGlowA", V("frontb", new Vector4(0, 0, 0, 1)));                       // gamma, raw
                    SetVec(mat, "_PtcGlowB", Vec2Name(e, "frnta", "frnt", Vector4.one));
                    SetVec(mat, "_PtcPert", V("opatile", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("flowspd", 0, 0), (float)e.Const("flowspd", 1, 0), 0, 0));
                    SetVec(mat, "_FlowStep", V("flowout", new Vector4(0, 1, 0, 0)));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case ParticleFamily.StepEnv:
                    // 24497 (ps 21 / vs 0): t0 baseColor, t1 the "normal" extra (raw), t2 mask; GW2's engine cube: the reflection probe
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("normal")?.Map, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("mask")?.Map, "_MaskTex", null);
                    SetF(mat, "_StepMin", (float)e.Const("stepmin", 0, 0.75));
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("fresnl", 0, 1), (float)e.Const("enmulti", 0, 0), 0, 0));
                    SetF(mat, "_FrameBlend", 0f);
                    SetF(mat, "_Cutoff", 0.5f);           // the shader's literal
                    SetF(mat, "_AdditiveFog", 0f);        // opaque: fogs toward the fog colour
                    SetF(mat, "_ZWrite", 1f);
                    break;
                // census F (ports_census_F.md, ps read 2026-11-06)
                case ParticleFamily.ElecStep:
                    // 49625 (ps 31 / vs 3); the soft fade: the literal 17
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("elecpow", 0, 1), (float)e.Const("negpfiv", 0, -0.5), 0, 0));
                    SetF(mat, "_StepMin", (float)e.Const("stepmin", 0, 0.75));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case ParticleFamily.SheenFade:
                    // 3121240 (ps 33 / vs 0): t1 = maps.normal
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_LayerTex", null);
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("nfallof", 0, 1), (float)e.Const("opacity", 0, 1), 0, 0));
                    SetVec(mat, "_PtcColor", V("speccp", new Vector4(0, 0, 0, 32)));   // rgb gamma (raw; .x also scales the alpha), w the power
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case ParticleFamily.NoiseRemap:
                    // 643096 (ps 12 / vs 0): t1 = the "tex" extra (noise in .a); no depth fade
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("tex")?.Map, "_LayerTex", null);
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("scale", 0, 1), (float)e.Const("scaleb", 0, 1), (float)e.Const("scalec", 0, 1), (float)e.Const("remapal", 0, 1)));
                    SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("speed", 0, 0), 0, 0, 0));
                    SetVec(mat, "_PtcGlowA", V("colorl", Vector4.zero));   // gamma, raw
                    SetVec(mat, "_PtcGlowB", V("colorh", Vector4.one));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case ParticleFamily.FlowWarp:
                    // 560789 (ps 12 / vs 0)
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("flow")?.Map, "_FlowTex", null);
                    SetVec(mat, "_Flow", new Vector4((float)e.Const("flow", 0, 0), (float)e.Const("fpower", 0, 1), (float)e.Const("fadedis", 0, 1), (float)e.Const("fscrlv", 0, 0)));
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("fscale", 0, 1), 0, 0, 0));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                // census G (ports_census_G.md, ps read 2026-11-06)
                case ParticleFamily.FlowTint:
                    // 618745 (ps 31 / vs 3): t0 baseColor, t1 flow, t2 mask (.g)
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("flow")?.Map, "_FlowTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("mask")?.Map, "_MaskTex", null);
                    SetVec(mat, "_PtcPert", new Vector4((float)e.Const("perturb", 0, 0), (float)e.Const("pertpow", 0, 1), (float)e.Const("pscale", 0, 1), (float)e.Const("speedp", 0, 0)));
                    SetVec(mat, "_FlowStep", new Vector4((float)e.Const("min", 0, 0), (float)e.Const("max", 0, 1), 0, 0));
                    SetVec(mat, "_PtcGlowA", V("vcolori", Vector4.one));   // gamma, raw
                    SetVec(mat, "_PtcGlowB", V("vcoloro", Vector4.one));
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case ParticleFamily.ViewProjTile:
                    // 2491204 (ps 12 / vs 0): t0 baseColor, t1 projtile (.g), t2 flow; the depth fade: the literal 17
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("projtile")?.Map, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("flow")?.Map, "_FlowTex", null);
                    SetVec(mat, "_PtcPertSpeed", V("scrlspd", Vector4.zero));
                    SetVec(mat, "_PtcUVSS", V("macrouv", Vector4.zero));                                     // per GW2 unit (d is in GW2 units)
                    SetVec(mat, "_PtcMlt", e.Gw2Vectors.ContainsKey("smtopa") ? V("smtopa", new Vector4(0, 1, 0, 1)) : V("smtop", new Vector4(0, 1, 0, 1)));   // exported as "smtop"
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                case ParticleFamily.MvTimeBand:
                    // 2503163 (ps 12 / vs 0): t0 baseColor (.r), t1 maps.normal (motion vectors), t2 flow, t3 opa
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_FlowTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("flow")?.Map, "_PerturbTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("opa")?.Map, "_MaskTex", null);
                    SetVec(mat, "_PtcRot", V("uvmvspd", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_PtcGlowA", V("dpthrng", new Vector4(0, 1, 0, 1)));
                    SetVec(mat, "_PtcPert", V("opatile", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("flowspd", 0, 0), (float)e.Const("flowspd", 1, 0), (float)e.Const("flowout", 0, 0), (float)e.Const("flowout", 1, 1)));
                    SetVec(mat, "_PtcColor", V("frontb", Vector4.zero));                                     // gamma, raw
                    SetF(mat, "_FrameBlend", 0f);                                                             // the family builds its own frames
                    if (System.Math.Abs(e.Const("fogamt", 0, 1) - 1) > 1e-3) ctx.Warnings.Add(tag + ": 2503163 fogamt != 1: GW2's scaled fog not ported");
                    break;
                case ParticleFamily.PaintFire:
                    // 2491254 (ps 14 / vs 0): t0 baseColor, t1 maps.normal (vectors), t2 albedo, t3 heatramp, t4 flow, t5 painterly
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_FlowTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("albedo")?.Map, "_LayerTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("heatramp")?.Map, "_AddTex", null);     // _UseAddLayer stays 0
                    Layer(ctx, mat, tag, modelFolder, Ex("flow")?.Map, "_PerturbTex", null);
                    Layer(ctx, mat, tag, modelFolder, Ex("painterly")?.Map, "_MaskTex", null);
                    SetVec(mat, "_Flow", V("uvmvspd", new Vector4(1, 1, 0, 0)));
                    SetVec(mat, "_PtcMlt", new Vector4((float)e.Const("opblend", 0, 1), 0, 0, 0));
                    SetF(mat, "_FrameBlend", 0f);
                    if (System.Math.Abs(e.Const("fogamt", 0, 1) - 1) > 1e-3) ctx.Warnings.Add(tag + ": 2491254 fogamt != 1: GW2's scaled fog not ported");
                    break;
                case ParticleFamily.AddTint:
                    // 55835 (ps 18 / vs 0): opaque cutout, rgb = T + vc
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    SetF(mat, "_Cutoff", 0.5f);           // the shader's literal
                    SetF(mat, "_AdditiveFog", 0f);        // opaque: fogs toward the fog colour (the Cutout preset's src One would say 1)
                    SetF(mat, "_ZWrite", 1f);
                    SetF(mat, "_FrameBlend", 0f);
                    break;
                default:
                    if ((int)fam >= 800 && (int)fam < 900) { CensusR8Particle(ctx, mat, tag, modelFolder, e, fam); break; }   // census r8
                    if ((int)fam >= 200 && (int)fam < 300) { CensusR2Particle(ctx, mat, tag, modelFolder, e, fam); break; }   // census round r2
                    if ((int)fam >= 100) { CensusParticle(ctx, mat, tag, modelFolder, e, fam); break; }   // census 2026-11-07
                    Layer(ctx, mat, tag, modelFolder, bc, "_MainTex", null);
                    SetF(mat, "_PtcTexAlphaRgb", e.Amat == 43029 || e.Amat == 53313 || e.Amat == 75834 ? 0f : 1f);
                    SetF(mat, "_PtcBright", e.Amat == 45569 ? 3f : e.Amat == 2075373 ? (float)e.Const("diffade", 0, 1.0)
                                          : e.Amat == 1821105 ? (float)e.Const("addopct", 0, 1.0) : 1f);   // 45569: the soft colour x 3; 2075373 x diffade; 1821105 x addopct
                    SetF(mat, "_AlphaScale", (float)e.Const("dfsover", 0, e.Amat == 1765674 ? e.Const("opacity", 0, 1.0) : 1.0));   // 2477812 dfsover, 1765674 opacity
                    if (e.Amat == 75834)
                    {
                        // GW2 writes alpha 0 under One / InvSrcAlpha: the destination stays x 1, i.e. additive (ps 31 / vs 3 read 2026-11-06)
                        SetF(mat, "_DstBlend", (float)BlendMode.One);
                        SetF(mat, "_DstBlendAlpha", (float)BlendMode.One);
                    }
                    SetF(mat, "_AlphaPremultiply", fam == ParticleFamily.Basic && src == (int)BlendMode.One ? 1f : 0f);
                    if (e.Amat == 680919 || e.Amat == 1763157)
                    {
                        // 680919 (ps 31 read 2026-11-06): t1 (role "normal") perturbs the sprite; 0 perturb = 19092. 1763157 (census G, ps 31 /
                        // vs 3 read 2026-11-06): the same, alpha x mask(uv0).r (t2): _PtcSoftPert 3 (2 is 991037's, a different perturb)
                        SetF(mat, "_PtcSoftPert", e.Amat == 1763157 ? 3f : 1f);
                        SetVec(mat, "_PtcPert", new Vector4((float)e.Const("perturb", 0, 0), (float)e.Const("pscale", 0, 1), (float)e.Const("anim", 0, 0), 0));
                        Layer(ctx, mat, tag, modelFolder, e.Map("normal"), "_PerturbTex", null);
                        if (e.Amat == 1763157) Layer(ctx, mat, tag, modelFolder, Ex("mask")?.Map, "_MaskTex", null);
                    }
                    if (e.Amat == 991037)
                    {
                        // census D (ps 20 / vs 0 read 2026-11-06): one raw tap of the perturb map scrolled by ptscrll (_PtcSoftPert 2, CM_PtcPertTex);
                        // the deptest / depthe band comes from _PtcEdge
                        SetF(mat, "_PtcSoftPert", 2f);
                        SetVec(mat, "_PtcPert", new Vector4((float)e.Const("perturb", 0, 0), 0, 0, 0));
                        SetVec(mat, "_PtcPertSpeed", new Vector4((float)e.Const("ptscrll", 0, 0), (float)e.Const("ptscrll", 1, 0), 0, 0));
                        Layer(ctx, mat, tag, modelFolder, Ex("perturb")?.Map ?? e.Map("distortion"), "_PerturbTex", null);
                    }
                    if (e.Amat == 1821105 || e.Amat == 991037 || e.Amat == 2434562 || e.Amat == 3800139 || e.Amat == 1820430 || e.Amat == 3800140)
                        SetF(mat, "_FrameBlend", 0f);   // GW2 samples t0 once
                    break;
            }
            CensusParticleTweaks(ctx, mat, tag, modelFolder, e, fam);   // census 2026-11-07: options on the existing families
            CensusR3ParticleTweaks(ctx, mat, tag, modelFolder, e, fam);   // census r3
            CensusR6ParticleTweaks(ctx, mat, tag, modelFolder, e, fam);   // census r6
            CensusR8ParticleTweaks(ctx, mat, tag, modelFolder, e, fam);   // census r8
            FactsParticleRules(mat, e, fam);
            if (bc != null && bc.Uv != 0 && fam != ParticleFamily.Fire && fam != ParticleFamily.FlowCloud)
                ctx.Warnings.Add(tag + ": baseColor UV" + bc.Uv + " read as the particle's UV0");
            mat.SetShaderPassEnabled("Always", On(mat, "_UseAddLayer"));

            Vector4 anim = Vector4.zero;
            foreach (MaterialsFile.TexTransform t in e.TexTransforms)
                if (t.Uv == 0) anim = new Vector4((float)t.Scroll[0], (float)-t.Scroll[1], (float)-t.Rotate, 0f);
            if (e.TexTransforms.Count == 0 && scroll != null && scroll.UvIndex == 0)
                anim = new Vector4((float)scroll.U, (float)-scroll.V, 0f, 0f);
            SetVec(mat, "_UVAnim0", anim);
            mat.enableInstancing = true;
            EditorUtility.SetDirty(mat);
            ctx.Built++;
            return mat;
        }

        static void Layer(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MapRef m, string tex, string uvProp)
        {
            if (m == null) { if (mat.HasProperty(tex)) mat.SetTexture(tex, null); return; }
            PoiyomiMaterials.SetTex(ctx, mat, tex, folder, m, tag);
            if (uvProp != null) SetF(mat, uvProp, Mathf.Clamp(m.Uv, 0, 3));
        }

        /// Terrain (Opaque) or water (Fade) material with one main texture, on Castlemist/GW2.
        public static Material BuildSimple(MaterialContext ctx, string assetPath, Texture tex, int mode)
        {
            Material mat = PoiyomiMaterials.GetOrCreate(ctx.Shader, assetPath);
            ResetBlocks(mat);
            ApplyPreset(mat, mode);
            mat.renderQueue = ctx.QueueFor(mode);
            if (mat.HasProperty("_MainTex")) mat.SetTexture("_MainTex", tex);
            SetF(mat, "_MainTexUV", 0f);
            for (int k = 0; k < 4; ++k) SetVec(mat, "_UVAnim" + k, Vector4.zero);
            SetF(mat, "_Cull", (float)CullMode.Back);
            EditorUtility.SetDirty(mat);
            ctx.Built++;
            return mat;
        }

        /// The destination adds light (dst One): Additive and Soft Additive.
        static bool AddsLight(int mode) { return mode == 4 || mode == 5; }

        /// The render mode `mode` (Poiyomi's _Mode numbering) on a Castlemist/GW2 or GW2 Particle
        /// material: the preset's blend, ZWrite, RenderType tag, queue, the shadow pass, and the
        /// mode's own switches (_AlphaTest, _AlphaPremultiply, _AdditiveFog). The importer and GW2ShaderGUI.
        public static void ApplyRenderMode(Material mat, int mode)
        {
            ApplyPreset(mat, mode);
            mat.renderQueue = PoiyomiMaterials.FallbackQueue(mode);
            bool clip = mode == PoiyomiMaterials.Cutout || mode == PoiyomiMaterials.TransClipping;
            SetF(mat, "_AlphaTest", clip ? 1f : 0f);
            SetF(mat, "_AlphaPremultiply", mode == PoiyomiMaterials.Transparent ? 1f : 0f);
            SetF(mat, "_AdditiveFog", AddsLight(mode) ? 1f : 0f);
        }

        static void ApplyPreset(Material mat, int mode)
        {
            PoiyomiMaterials.Preset p = PoiyomiMaterials.PresetFor(mode);
            mat.SetOverrideTag("RenderType", p.RenderType);
            SetF(mat, "_Mode", mode);
            SetF(mat, "_SrcBlend", p.Src);
            SetF(mat, "_DstBlend", p.Dst);
            SetF(mat, "_BlendOp", (float)BlendOp.Add);
            SetF(mat, "_SrcBlendAlpha", p.Src);
            SetF(mat, "_DstBlendAlpha", p.Dst);
            SetF(mat, "_BlendOpAlpha", (float)BlendOp.Add);
            SetF(mat, "_ZWrite", p.ZWrite);
            SetF(mat, "_ZTest", (float)CompareFunction.LessEqual);
            // The shadow pass clips only with _AlphaTest: a blended material casts none.
            mat.SetShaderPassEnabled("ShadowCaster", p.ZWrite == 1);
        }

        /// The blocks transcribed from one GW2 pixel shader each (2026-11-05): they take the game's raw blend.
        static readonly string[] Gw2PortedBlocks = { "_UseCensusFx", "_UseFlowEdge", "_UseIsect", "_UseVolDecal", "_UseTunnel", "_UseFresnel", "_UseScrollLayer",
            "_UseSwirlMesh", "_UseRimGlow", "_UseScreenFire", "_UseStepMask", "_UseLitSheen", "_UseProjFlow", "_UseBlendScroll", "_UseShieldDome", "_UseRipple", "_UseModxCut", "_UseFlowStep" };

        static void ApplyRawBlend(Material mat, MaterialsFile.BlendRaw b)
        {
            int src = PoiyomiMaterials.UnityFactor(b.SrcRgb), dst = PoiyomiMaterials.UnityFactor(b.DstRgb);
            int srcA = PoiyomiMaterials.UnityFactor(b.SrcA), dstA = PoiyomiMaterials.UnityFactor(b.DstA);
            if (src >= 0) SetF(mat, "_SrcBlend", src);
            if (dst >= 0) SetF(mat, "_DstBlend", dst);
            if (srcA >= 0) SetF(mat, "_SrcBlendAlpha", srcA);
            if (dstA >= 0) SetF(mat, "_DstBlendAlpha", dstA);
            SetF(mat, "_BlendOp", PoiyomiMaterials.UnityOp(b.EqRgb));
            SetF(mat, "_BlendOpAlpha", PoiyomiMaterials.UnityOp(b.EqA));
        }

        static void SetF(Material m, string p, float v) { if (m.HasProperty(p)) m.SetFloat(p, v); }
        static void SetColor(Material m, string p, Color c) { if (m.HasProperty(p)) m.SetColor(p, c); }
        static void SetVec(Material m, string p, Vector4 v) { if (m.HasProperty(p)) m.SetVector(p, v); }

        /// materials.json colours are sRGB / 255, as Unity material colours are authored.
        static Color Rgb(double[] c) { return new Color((float)c[0], (float)c[1], (float)c[2], 1f); }
    }
}
