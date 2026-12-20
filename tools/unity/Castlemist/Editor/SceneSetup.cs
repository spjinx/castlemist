// castlemist world export: the map's look after the import (2026-10-22).
//
// WorldImporter calls SceneSetup.Apply after the sky, the sun and the frame
// probe. It reads manifest.environment (the env chunk: lights, haze, effect;
// WorldManifest.EnvironmentEntry; every block may be null) and sets up, each
// behind an ImportOptions toggle (default on; the Quest preset turns post off):
//   haze             the default fog path: "GW2 Haze", a Unity cube under the map root with
//                    Castlemist/GW2 Haze (Shaders/GW2 Haze.shader, after Silent's SkyProbe
//                    Fog): GW2's own distance + height haze per pixel from the camera depth
//                    texture, environment.haze as raw data (_DistRange in GW2 units,
//                    _HeightRange as stored: map z, up = -Z), material
//                    <folder>/GW2_<fileId>_Haze.mat. RenderSettings.fog goes off (no double
//                    fog; the volume fogs avatars too). Needs the depth texture (in VRChat the
//                    sun's shadows give it); transparents drawn after queue Transparent-216
//                    are not fogged by it. No haze block or no shader: the fog fallback
//   fog              RenderSettings Linear fog from environment.haze
//                    (EnvironmentMath.FogFromHaze: start / end from distRange x
//                    unityScale and the near / far alphas, one colour). Unity's
//                    built-in fog has one colour and no height term: haze.height
//                    and heightRange are not mapped, nor environment.zones.
//                    Castlemist/GW2 and Poiyomi apply it (multi_compile_fog); the
//                    Skybox/Panoramic sky is not fogged
//   ambient          RenderSettings Trilight from the fills environment.lights[1..]
//                    (EnvironmentMath.TrilightFromFills). Trilight, not a custom
//                    SphericalHarmonicsL2: Unity re-derives RenderSettings.ambientProbe
//                    from the ambient mode whenever it updates the environment (and
//                    on a bake), so a hand-set probe does not survive; Trilight does
//                    and is baked into the probes and light volumes. No fills (or no
//                    environment): the Flat light.ambient SkyAndLight set, as before
//                    (light.ambient is fill x min(intensity, 1) of the same fill, so
//                    the two are not added)
//   post             Post Processing Stack v2 (com.unity.postprocessing; compiled
//                    only with the asmdef's
//                    CASTLEMIST_PPV2 version define): a global PostProcessVolume on
//                    the "PostProcessing" layer (created in the first free user layer,
//                    22.. first: VRChat's own are 0-21) with the profile
//                    <folder>/GW2_<fileId>_PostProcess.asset -- Bloom
//                    (EnvironmentMath.BloomFromEffect), ColorGrading LDR (saturation,
//                    colour filter, and effect.clut as the LDR lookup strip when it is
//                    width = height^2; imported linear, uncompressed, no mips, clamp),
//                    AmbientOcclusion MSVO (ssaoAmount) left off and Bloom fast (VR cost);
//                    no depth of field (VR). With Silent's Custom Tonemap in the
//                    project, the grading then goes External through it (Tony
//                    McMapface; UseCustomTonemap, also Castlemist > Use Custom Tonemap). A
//                    PostProcessLayer goes on the reference camera: the VRC scene
//                    descriptor's ReferenceCamera (VRChat SDK3; one is made and linked
//                    when the descriptor has none), else Camera.main, else a new
//                    "Main Camera" at the spawn. Every mapping is UNPROVEN
//   lightVolumes     VRC Light Volumes (red.sim.lightvolumes 3.x, found by
//                    reflection: VRCLightVolumes.LightVolumeInstance; 3.x's
//                    LightVolumeSetup / LightVolume are migration-only legacy types):
//                    one volume per cell over the cell's renderer bounds, adaptive
//                    resolution at EnvironmentMath.VoxelsPerUnit (opts.lightVolumeBudget
//                    voxels a cell, <= 1 per unit), registered with the scene's
//                    LightVolumeManager (the package's own onboarding). The sun turns
//                    Mixed (Baked Indirect) so the bake carries its bounce. Needs a bake
//   reflectionProbes a baked, box-projected ReflectionProbe per cell (the cell's
//                    bounds; captured 2 units above the ground at the centre),
//                    opts.reflectionResolution px; the default reflection is the
//                    skybox. Needs a bake
//   occlusion        static flags on the map's renderers (StaticFlagsFor): opaque
//                    (every material's queue < 2450) Occluder + Occludee, cutout and
//                    transparent Occludee only; ContributeGI on queue < 2500 with
//                    MeshRenderer.receiveGI = Light Probes (GW2's UV1 is no lightmap
//                    UV, so nothing is lightmapped); ReflectionProbeStatic with
//                    reflectionProbes. Animated props (an Animator above them: the
//                    instances WorldImporter gave a clip and cleared), foliage
//                    (FoliageImporter's Occludee-only trees and patches), particle and
//                    skinned renderers are left alone. One OcclusionArea over the map
//   (lighting)       with lightVolumes, reflectionProbes or occlusion: the scene's
//                    LightingSettings <folder>/GW2_<fileId>_Lighting.lighting: baked
//                    GI on, realtime GI off, Progressive GPU, Baked Indirect, no
//                    auto-generate
// Everything goes under the unscaled root GW2_<fileId>_Environment (a light
// volume's and a probe's size is the transform's world scale; the map root is
// scaled by unityScale). Menu Castlemist > Bake Lighting and Occlusion (Unity / Bakery) bakes
// lighting (probes, reflection probes, light volumes) with Lightmapping.BakeAsync
// and then computes occlusion with StaticOcclusionCulling.GenerateInBackground.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
#if CASTLEMIST_PPV2
using UnityEngine.Rendering.PostProcessing;
#endif
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static class SceneSetup
    {
        public const string PostLayerName = "PostProcessing";
        /// The capture point of a cell's reflection probe above the ground under its centre (Unity units).
        public const float ProbeEyeHeight = 2f;

        public sealed class Context
        {
            public string Root;           // the export folder under Assets/
            public WorldManifest M;
            public ImportSummary Sum;
            public ImportOptions Opts;
            public float UnityScale;
            public GameObject MapRoot;    // GW2_<fileId>
        }

        static string F(double v) { return v.ToString("0.###", CultureInfo.InvariantCulture); }
        static Color C(double[] c) { return new Color((float)c[0], (float)c[1], (float)c[2]); }

        /// The static flags for one object of a model prefab or the scene (see the header);
        /// with occlusion off, WorldImporter.StaticFlags as before (+ ReflectionProbeStatic).
        public static StaticEditorFlags StaticFlagsFor(GameObject go, ImportOptions o)
        {
            StaticEditorFlags f = WorldImporter.StaticFlags;
            Renderer r = go.GetComponent<Renderer>();
            // WP12 (2026-11-20): the occluder rule holds with occlusion off too. That path gave every renderer
            // Occluder | Occludee, so glass, water and leaf cards hid what is behind them once a bake ran
            // (Lowland Shore: 21,312 such overrides).
            if (r != null && !o.occlusion)
                f = SeeThrough(r) ? StaticEditorFlags.OccludeeStatic : WorldImporter.StaticFlags;
            if (r != null && o.occlusion)
            {
                int q = MaxQueue(r);
                f = StaticEditorFlags.OccludeeStatic;   // no BatchingStatic: GPU instancing (2026-11-10)
                if (!SeeThrough(r)) f |= StaticEditorFlags.OccluderStatic;
                // Not a skinned mesh: Unity's baker skips them, but Bakery lightmaps a static one through
                // GW2's UV1 (no lightmap UV), which baked 3560849's platform discs dark (2026-10-22).
                if (q < 2500 && !(r is SkinnedMeshRenderer)) f |= StaticEditorFlags.ContributeGI;
                // The vegetation wind works in the plant's object space, which static batching merges away.
                foreach (Material m in r.sharedMaterials)
                    if (m != null && m.HasProperty("_VegMode") && m.GetFloat("_VegMode") > 0.5f) { f &= ~StaticEditorFlags.BatchingStatic; break; }
            }
            if (r != null && o.reflectionProbes) f |= StaticEditorFlags.ReflectionProbeStatic;
            return f;
        }

        /// Sets StaticFlagsFor on go, and Light Probes GI on a contributing MeshRenderer.
        public static void ApplyStatic(GameObject go, ImportOptions o)
        {
            StaticEditorFlags f = StaticFlagsFor(go, o);
            if (GameObjectUtility.GetStaticEditorFlags(go) != f) GameObjectUtility.SetStaticEditorFlags(go, f);
            var mr = go.GetComponent<MeshRenderer>();
            if (mr != null && (f & StaticEditorFlags.ContributeGI) != 0 && mr.receiveGI != ReceiveGI.LightProbes)
                mr.receiveGI = ReceiveGI.LightProbes;
            var smr = go.GetComponent<SkinnedMeshRenderer>();
            if (smr != null) ProbesOnly(smr);
        }

        /// A renderer that takes its GI from probes / Light Volumes and never gets a lightmap, by its
        /// serialized fields (SkinnedMeshRenderer has no receiveGI API): receive GI Light Probes,
        /// scale in lightmap 0 (Bakery skips a 0-scale renderer), and no lightmap assigned now.
        public static bool ProbesOnly(Renderer r)
        {
            var so = new SerializedObject(r);
            SerializedProperty recv = so.FindProperty("m_ReceiveGI"), scale = so.FindProperty("m_ScaleInLightmap");
            bool changed = false;
            if (recv != null && recv.intValue != (int)ReceiveGI.LightProbes) { recv.intValue = (int)ReceiveGI.LightProbes; changed = true; }
            if (scale != null && scale.floatValue != 0f) { scale.floatValue = 0f; changed = true; }
            if (changed) so.ApplyModifiedPropertiesWithoutUndo();
            if (r.lightmapIndex >= 0 && r.lightmapIndex < 65534) { r.lightmapIndex = -1; changed = true; }
            return changed;
        }

        static int MaxQueue(Renderer r)
        {
            int q = 2000;
            foreach (Material m in r.sharedMaterials) if (m != null) q = Math.Max(q, m.renderQueue);
            return q;
        }

        /// WP12: a renderer occlusion culling must not treat as solid: any material at the AlphaTest queue (2450) or later,
        /// a missing material, or a cut-out drawn earlier (_AlphaTest on, the _ALPHATEST_ON keyword, or a Standard-style
        /// _Mode above Opaque). It is still an occludee (it can be hidden), never an occluder (it hides nothing).
        public static bool SeeThrough(Renderer r)
        {
            if (MaxQueue(r) >= 2450) return true;
            foreach (Material m in r.sharedMaterials)
            {
                if (m == null) return true;
                if (m.IsKeywordEnabled("_ALPHATEST_ON")) return true;
                if (m.HasProperty("_AlphaTest") && m.GetFloat("_AlphaTest") > 0.5f) return true;
                if (m.HasProperty("_Mode") && m.GetFloat("_Mode") > 0.5f) return true;
            }
            return false;
        }

        public static void Apply(Context c)
        {
            WorldManifest.EnvironmentEntry env = c.M.Environment;
            if (ImportOptions.EnvNames.All(n => !c.Opts.Env(n))) { c.Sum.envLine = "ENV off"; return; }   // the scene as before 2026-10-22
            var line = new List<string>();
            if (env == null)
                c.Sum.warnings.Add("environment: null in the manifest (an export before 2026-10-22, or a map without an env chunk): " +
                                   "no fog, Flat ambient, post-processing without the GW2 effect values");
            string envName = "GW2_" + c.M.MapFileId + "_Environment";
            GameObject old = GameObject.Find(envName);
            if (old != null) Object.DestroyImmediate(old);
            var envRoot = new GameObject(envName);

            Bounds mapBounds;
            List<KeyValuePair<string, Bounds>> cells = CellBounds(c, out mapBounds);
            bool any = mapBounds.size.sqrMagnitude > 0;
            if (!any) c.Sum.warnings.Add("environment: the scene has no renderers: no probes, light volumes or occlusion area");

            if (env != null && c.M.Light == null && env.Lights.Count > 0 && RenderSettings.sun != null && env.Lights[0].UnityForward != null)
            {
                // The manifest's light block is null but the env chunk has a sun: use it (same frame, raw intensity).
                Light sun = RenderSettings.sun;
                Vector3 fwd = new Vector3((float)env.Lights[0].UnityForward[0], (float)env.Lights[0].UnityForward[1], (float)env.Lights[0].UnityForward[2]);
                if (fwd.sqrMagnitude > 1e-12f) sun.transform.rotation = Quaternion.LookRotation(fwd.normalized);
                sun.color = C(env.Lights[0].Color);
                sun.intensity = (float)env.Lights[0].Intensity;
                c.Sum.warnings.Add("light: null in the manifest: the sun is environment.lights[0]");
            }

            string haze = c.Opts.haze ? HazeVolume(c, env, mapBounds, any) : null;
            if (haze != null) line.Add("haze=" + haze);
            else if (c.Opts.fog) line.Add("fog=" + Fog(c, env));
            if (c.Opts.ambient) line.Add("ambient=" + Ambient(c, env));
            if (c.Opts.occlusion) line.Add("static=" + Occlusion(c, envRoot, mapBounds, any));
            else if (c.Opts.reflectionProbes) Flags(c);
            if (c.Opts.reflectionProbes) line.Add("reflectionProbes=" + Reflections(c, envRoot, cells, mapBounds));
            if (c.Opts.lightVolumes) line.Add("lightVolumes=" + LightVolumes(c, envRoot, cells));
            if (c.Opts.lightVolumes || c.Opts.reflectionProbes || c.Opts.occlusion) Lighting(c);
            if (c.Opts.post) line.Add("post=" + Post(c, env, envRoot, mapBounds));
            if (env != null && env.Zones.Count > 0)
                c.Sum.warnings.Add("environment: " + env.Zones.Count + " zone haze override(s) not mapped (Unity fog is one global setting)");
            if (env != null && env.Backlight != null && env.Backlight.Intensity > 0)
                c.Sum.warnings.Add("environment: backlight (intensity " + F(env.Backlight.Intensity) + ") not mapped");
            c.Sum.envLine = "ENV " + (line.Count == 0 ? "off" : string.Join(" ", line));
        }

        // ---- bounds ----------------------------------------------------------------------------

        static bool Skip(Renderer r)
        {
            if (r is ParticleSystemRenderer || r is TrailRenderer || r is LineRenderer) return true;
            if (!r.enabled || !r.gameObject.activeInHierarchy) return true;
            return false;
        }

        /// Each Cell_<id>'s renderer bounds (Unity Terrain tiles added where they overlap the
        /// cell's XZ), world space; mapBounds their union (size 0 when there is nothing).
        /// Metres below the water plane a cell's light volume / reflection probe box stops (CellBounds).
        public const float FloorBelowWater = 10f;

        static List<KeyValuePair<string, Bounds>> CellBounds(Context c, out Bounds mapBounds)
        {
            var res = new List<KeyValuePair<string, Bounds>>();
            mapBounds = new Bounds();
            bool anyMap = false;
            var terrains = Object.FindObjectsOfType<Terrain>().Where(t => t.terrainData != null)
                .Select(t => new Bounds(t.transform.position + t.terrainData.size * 0.5f, t.terrainData.size)).ToList();
            foreach (Transform cell in c.MapRoot.transform)
            {
                if (!cell.name.StartsWith("Cell_", StringComparison.Ordinal)) continue;
                Bounds b = new Bounds();
                bool anyCell = false;
                foreach (Renderer r in cell.GetComponentsInChildren<Renderer>())
                {
                    if (Skip(r)) continue;
                    if (!anyCell) { b = r.bounds; anyCell = true; } else b.Encapsulate(r.bounds);
                }
                if (anyCell)
                    foreach (Bounds t in terrains)
                    {
                        if (t.max.x < b.min.x || t.min.x > b.max.x || t.max.z < b.min.z || t.min.z > b.max.z) continue;
                        b.Encapsulate(new Vector3(b.center.x, t.min.y, b.center.z));
                        b.Encapsulate(new Vector3(b.center.x, t.max.y, b.center.z));
                    }
                if (!anyCell) continue;
                // 2026-10-25: the terrain asset's floor (heightRange min, -10000 map units: ~254 m
                // under Lion's Arch's sea) dragged every cell's volume and probe down; nothing is
                // seen below the water plane, so FloorBelowWater metres under it is the bottom.
                if (c.M.Water != null && c.M.Water.Plane)
                {
                    float floor = c.MapRoot.transform.position.y - (float)c.M.Water.Z * c.UnityScale - FloorBelowWater;
                    if (b.min.y < floor && b.max.y > floor) b.SetMinMax(new Vector3(b.min.x, floor, b.min.z), b.max);
                }
                res.Add(new KeyValuePair<string, Bounds>(cell.name.Substring(5), b));
                if (!anyMap) { mapBounds = b; anyMap = true; } else mapBounds.Encapsulate(b);
            }
            foreach (Bounds t in terrains)
            {
                if (!anyMap) { mapBounds = t; anyMap = true; } else mapBounds.Encapsulate(t);
            }
            return res;
        }

        /// The haze volume, or null (then Unity fog is the fallback).
        static string HazeVolume(Context c, WorldManifest.EnvironmentEntry env, Bounds map, bool any)
        {
            WorldManifest.HazeEntry h = env != null ? env.Haze : null;
            if (h == null || h.DistRange == null || !any) return null;
            Shader sh = Shader.Find("Castlemist/GW2 Haze");
            if (sh == null)
            {
                c.Sum.warnings.Add("haze: shader Castlemist/GW2 Haze not found (copy tools/unity/Castlemist/Shaders): Unity fog instead");
                return null;
            }
            string path = c.Root + "/GW2_" + c.M.MapFileId + "_Haze.mat";
            var mat = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (mat == null) { mat = new Material(sh) { name = "GW2_" + c.M.MapFileId + "_Haze" }; AssetDatabase.CreateAsset(mat, path); }
            else mat.shader = sh;
            double[] near = h.Near ?? h.Far, far = h.Far ?? h.Near;
            Func<double[], Color> C4 = v => v == null ? new Color(0, 0, 0, 0) : new Color((float)v[0], (float)v[1], (float)v[2], (float)v[3]);
            mat.SetColor("_HazeNear", C4(near));
            mat.SetColor("_HazeFar", C4(far));
            mat.SetColor("_HazeHeight", C4(h.Height));
            mat.SetVector("_DistRange", new Vector4((float)h.DistRange[0], (float)h.DistRange[1], 0, 0));
            bool fromUnity;
            double[] hr = EnvironmentMath.HazeHeightRange(h, out fromUnity);
            if (hr == null) { hr = new double[] { 0, -1 }; mat.SetColor("_HazeHeight", new Color(0, 0, 0, 0)); c.Sum.warnings.Add("haze: no heightRange: height haze off"); }
            else if (fromUnity) c.Sum.warnings.Add("haze: heightRange (raw) absent: (-hi, -lo) of heightRangeUnity used (UNPROVEN order)");
            mat.SetVector("_HeightRange", new Vector4((float)hr[0], (float)hr[1], 0, 0));
            mat.SetFloat("_DepthCue", (float)h.DepthCue);
            mat.SetFloat("_UnityScale", c.UnityScale);
            mat.SetFloat("_MapOriginY", c.MapRoot.transform.position.y);
            mat.SetFloat("_ApplySkybox", 1f);
            EditorUtility.SetDirty(mat);

            // A cube well beyond the map (the camera must stay inside it: the shader draws its back
            // faces, ZTest Always), under the map root: world size -> local size / unityScale.
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = "GW2 Haze";
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.transform.SetParent(c.MapRoot.transform, false);
            go.transform.position = map.center;
            float side = Mathf.Max(map.size.x, Mathf.Max(map.size.y, map.size.z)) * 2f + 200f;
            go.transform.localScale = Vector3.one * (side / Mathf.Max(c.UnityScale, 1e-6f));
            go.layer = 0;
            var r = go.GetComponent<MeshRenderer>();
            r.sharedMaterial = mat;
            r.shadowCastingMode = ShadowCastingMode.Off;
            r.receiveShadows = false;
            r.lightProbeUsage = LightProbeUsage.Off;
            r.reflectionProbeUsage = ReflectionProbeUsage.Off;
            r.allowOcclusionWhenDynamic = false;
            GameObjectUtility.SetStaticEditorFlags(go, 0);
            RenderSettings.fog = false;
            c.Sum.warnings.Add("haze: GW2 Haze volume (" + F(side) + " units; distRange " + F(h.DistRange[0]) + ".." + F(h.DistRange[1]) +
                               " GW2 units): Unity fog off; needs the camera depth texture (the sun's shadows in VRChat); " +
                               "transparents after queue Transparent-216 are not fogged by it");
            return "volume";
        }

        // ---- fog and ambient ---------------------------------------------------------------------

        static string Fog(Context c, WorldManifest.EnvironmentEntry env)
        {
            EnvironmentMath.Fog fog = env != null ? EnvironmentMath.FogFromHaze(env.Haze, c.UnityScale) : null;
            if (fog == null)
            {
                RenderSettings.fog = false;
                if (env != null) c.Sum.warnings.Add("fog: environment.haze has no usable distRange: no fog");
                return "off";
            }
            RenderSettings.fog = true;
            RenderSettings.fogMode = FogMode.Linear;
            RenderSettings.fogColor = C(fog.Color);
            RenderSettings.fogStartDistance = (float)fog.Start;
            RenderSettings.fogEndDistance = (float)fog.End;
            c.Sum.warnings.Add("fog: Linear " + F(fog.Start) + ".." + F(fog.End) + " (UNPROVEN reading of haze distRange and alphas; " +
                               "height haze not mapped)");
            return "linear:" + F(fog.Start) + ".." + F(fog.End);
        }

        static string Ambient(Context c, WorldManifest.EnvironmentEntry env)
        {
            // The fills as GW2 shades them, each by N.L (the summed flat ambient lit every surface by
            // all of them: ~3x the game's level on the Mists vault, 2026-10-22).
            double[][] tri = env != null ? EnvironmentMath.TrilightFromFills(env.Lights) : null;
            if (tri == null)
            {
                if (env != null) c.Sum.warnings.Add("ambient: environment.lights has no fill with a direction: Flat light.ambient as before");
                return RenderSettings.ambientMode == AmbientMode.Flat ? "flat" : RenderSettings.ambientMode.ToString().ToLowerInvariant();
            }
            RenderSettings.ambientMode = AmbientMode.Trilight;
            RenderSettings.ambientSkyColor = C(tri[0]);
            RenderSettings.ambientEquatorColor = C(tri[1]);
            RenderSettings.ambientGroundColor = C(tri[2]);
            DynamicGI.UpdateEnvironment();   // the ambient probe from the Trilight now, not at the next bake
            c.Sum.warnings.Add("ambient: Trilight from " + (env.Lights.Count - 1) + " fill(s) (UNPROVEN: Lambert of the fills as unshadowed lights)");
            return "trilight";
        }

        // ---- static flags and occlusion -----------------------------------------------------------

        static bool Animated(Transform t) { return t.GetComponentInParent<Animator>(true) != null; }

        static bool UnderNamed(Transform t, Transform stop, string name)
        {
            for (Transform p = t; p != null && p != stop; p = p.parent) if (p.name == name) return true;
            return false;
        }

        /// The static flags pass over the map's renderers; returns "opaque/other/left".
        static string Flags(Context c)
        {
            int opaque = 0, other = 0, left = 0;
            var roots = new List<Transform> { c.MapRoot.transform };
            foreach (Terrain t in Object.FindObjectsOfType<Terrain>()) if (!roots.Contains(t.transform.root)) roots.Add(t.transform.root);
            foreach (Transform root in roots)
                foreach (Renderer r in root.GetComponentsInChildren<Renderer>(true))
                {
                    Transform t = r.transform;
                    if (r is ParticleSystemRenderer || r is SkinnedMeshRenderer || r is TrailRenderer || r is LineRenderer ||
                        Animated(t) || UnderNamed(t, root, "Foliage") || UnderNamed(t, root, "FrameProbe") ||
                        // 2026-10-26: the haze box is never static: as an occludee, looking down put all of it
                        // behind the ground and occlusion culling dropped the haze. Cell proxies switch at runtime.
                        t.name == "GW2 Haze" || t.name == CellProxies.ProxyName) { ++left; continue; }
                    ApplyStatic(r.gameObject, c.Opts);
                    if ((GameObjectUtility.GetStaticEditorFlags(r.gameObject) & StaticEditorFlags.OccluderStatic) != 0) ++opaque; else ++other;
                }
            // 2026-10-26: props on map layers (festivals) are switched at runtime: never occluders.
            Type layerType = FindType("Castlemist.GW2MapLayer");
            if (layerType != null)
                foreach (Component l in Object.FindObjectsByType(layerType, FindObjectsInactive.Include, FindObjectsSortMode.None))
                    if (layerType.GetField("objects")?.GetValue(l) is GameObject[] objs)
                        foreach (GameObject o in objs)
                            if (o != null)
                                foreach (Transform t in o.GetComponentsInChildren<Transform>(true))
                                {
                                    StaticEditorFlags lf = GameObjectUtility.GetStaticEditorFlags(t.gameObject);
                                    if ((lf & StaticEditorFlags.OccluderStatic) != 0) GameObjectUtility.SetStaticEditorFlags(t.gameObject, lf & ~StaticEditorFlags.OccluderStatic);
                                }
            foreach (Terrain t in Object.FindObjectsOfType<Terrain>())
            {
                // Unity Terrain tiles: occluder and occludee; no ContributeGI (a Terrain would be lightmapped).
                StaticEditorFlags f = WorldImporter.StaticFlags | (c.Opts.reflectionProbes ? StaticEditorFlags.ReflectionProbeStatic : 0);
                if (GameObjectUtility.GetStaticEditorFlags(t.gameObject) != f) GameObjectUtility.SetStaticEditorFlags(t.gameObject, f);
            }
            return opaque + "/" + other + "/" + left;
        }

        static string Occlusion(Context c, GameObject envRoot, Bounds map, bool any)
        {
            string s = Flags(c);
            if (any)
            {
                var go = new GameObject("OcclusionArea");
                go.transform.SetParent(envRoot.transform, false);
                go.transform.position = map.center;
                var oa = go.AddComponent<OcclusionArea>();
                oa.center = Vector3.zero;
                oa.size = map.size + Vector3.one * 2f;
            }
            c.Sum.warnings.Add("occlusion: static flags set (opaque/other/left alone " + s + "); occlusion data needs " +
                               "Castlemist > Bake Lighting and Occlusion (Unity / Bakery)");
            return s;
        }

        // ---- reflection probes ---------------------------------------------------------------------

        static string Reflections(Context c, GameObject envRoot, List<KeyValuePair<string, Bounds>> cells, Bounds map)
        {
            RenderSettings.defaultReflectionMode = DefaultReflectionMode.Skybox;
            RenderSettings.defaultReflectionResolution = c.Opts.reflectionResolution;
            if (cells.Count == 0) return "0";
            var parent = new GameObject("ReflectionProbes");
            parent.transform.SetParent(envRoot.transform, false);
            Physics.SyncTransforms();
            float far = Mathf.Max(100f, map.size.magnitude * 1.1f);
            foreach (KeyValuePair<string, Bounds> kv in cells)
            {
                Bounds b = kv.Value;
                var go = new GameObject("ReflectionProbe_" + kv.Key);
                go.transform.SetParent(parent.transform, false);
                // Capture from just above the ground under the cell's centre (a raycast on the
                // terrain / prop colliders), not from inside a hill at the bounds' centre.
                Vector3 eye = b.center;
                RaycastHit hit;
                if (Physics.Raycast(new Vector3(b.center.x, b.max.y + 1f, b.center.z), Vector3.down, out hit, b.size.y + 2f))
                    eye = hit.point + Vector3.up * ProbeEyeHeight;
                go.transform.position = eye;
                var p = go.AddComponent<ReflectionProbe>();
                p.mode = ReflectionProbeMode.Baked;
                p.boxProjection = true;
                p.center = b.center - eye;
                p.size = b.size;
                p.resolution = c.Opts.reflectionResolution;
                p.hdr = true;
                p.blendDistance = 4f;
                p.nearClipPlane = 0.1f;
                p.farClipPlane = far;
                p.clearFlags = ReflectionProbeClearFlags.Skybox;
                GameObjectUtility.SetStaticEditorFlags(go, StaticEditorFlags.ReflectionProbeStatic);
            }
            c.Sum.warnings.Add("reflection probes: " + cells.Count + " baked box probe(s) at " + c.Opts.reflectionResolution +
                               " px: they render black / the sky until Castlemist > Bake Lighting and Occlusion (Unity / Bakery)");
            return cells.Count.ToString(CultureInfo.InvariantCulture);
        }

        /// One baked box probe per VRC Light Volume of the open scene, on the volume's world box
        /// (the user's hand-placed volumes cover the map better than the import's per-cell boxes,
        /// 2026-10-23), then baked (BakeReflectionProbes). The volume covering the most space gets
        /// importance 1, the others 2, so a local box wins inside it. Earlier castlemist probes and
        /// stray probes on the volumes' own objects are replaced. Returns the probes made.
        [MenuItem("Castlemist/Fit Reflection Probes to Light Volumes")]
        public static void FitReflectionProbesMenu()
        {
            int n = FitReflectionProbesToLightVolumes(256, true);
            Debug.Log("CASTLEMIST reflection probes fitted to " + n + " light volume(s)");
        }

        public static int FitReflectionProbesToLightVolumes(int resolution, bool bake)
        {
            var volumes = new List<Transform>();
            foreach (MonoBehaviour mb in Object.FindObjectsByType<MonoBehaviour>(FindObjectsInactive.Exclude, FindObjectsSortMode.None))
                if (mb != null && mb.GetType().Name == "LightVolumeInstance") volumes.Add(mb.transform);
            if (volumes.Count == 0) return 0;

            // A volume is its transform's unit cube; a rotated one becomes its world AABB (probes are axis-aligned).
            Bounds BoxOf(Transform t)
            {
                var b = new Bounds(t.position, Vector3.zero);
                for (int i = 0; i < 8; ++i)
                    b.Encapsulate(t.TransformPoint(new Vector3((i & 1) - 0.5f, ((i >> 1) & 1) - 0.5f, ((i >> 2) & 1) - 0.5f)));
                return b;
            }
            float largest = 0f;
            foreach (Transform t in volumes) { Vector3 s = BoxOf(t).size; largest = Mathf.Max(largest, s.x * s.y * s.z); }

            // Replace earlier probes: castlemist's, and any sitting on a light volume's own object.
            Transform parent = null;
            foreach (ReflectionProbe old in Object.FindObjectsByType<ReflectionProbe>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                if (old.transform.parent != null && old.transform.parent.name == "ReflectionProbes")
                {
                    parent = old.transform.parent;
                    Undo.DestroyObjectImmediate(old.gameObject);
                }
                else if (volumes.Contains(old.transform))
                    Undo.DestroyObjectImmediate(old);
            }
            if (parent == null)
            {
                Transform env = volumes[0].parent != null ? volumes[0].parent.parent : null;   // <Environment>/LightVolumes/<volume>
                var go = new GameObject("ReflectionProbes");
                Undo.RegisterCreatedObjectUndo(go, "Fit reflection probes");
                if (env != null) go.transform.SetParent(env, false);
                parent = go.transform;
            }

            Physics.SyncTransforms();
            int made = 0;
            foreach (Transform t in volumes)
            {
                Bounds b = BoxOf(t);
                var go = new GameObject("ReflectionProbe_" + t.name);
                Undo.RegisterCreatedObjectUndo(go, "Fit reflection probes");
                go.transform.SetParent(parent, false);
                Vector3 eye = b.center;
                RaycastHit hit;
                if (Physics.Raycast(new Vector3(b.center.x, b.max.y - 0.01f, b.center.z), Vector3.down, out hit, b.size.y))
                    eye = hit.point + Vector3.up * ProbeEyeHeight;
                go.transform.position = eye;
                var p = go.AddComponent<ReflectionProbe>();
                p.mode = ReflectionProbeMode.Baked;
                p.boxProjection = true;
                p.center = b.center - eye;
                p.size = b.size;
                p.resolution = resolution;
                p.hdr = true;
                p.importance = b.size.x * b.size.y * b.size.z >= largest * 0.999f ? 1 : 2;
                p.blendDistance = Mathf.Clamp(Mathf.Min(b.size.x, b.size.y, b.size.z) * 0.05f, 1f, 8f);
                p.nearClipPlane = 0.1f;
                p.farClipPlane = Mathf.Max(100f, b.size.magnitude * 2f);
                p.clearFlags = ReflectionProbeClearFlags.Skybox;
                GameObjectUtility.SetStaticEditorFlags(go, StaticEditorFlags.ReflectionProbeStatic);
                ++made;
            }
            EditorSceneManager.MarkSceneDirty(UnityEngine.SceneManagement.SceneManager.GetActiveScene());
            if (bake) BakeReflectionProbes();
            return made;
        }

        // ---- lighting settings -----------------------------------------------------------------------

        static void Lighting(Context c)
        {
            string path = c.Root + "/GW2_" + c.M.MapFileId + "_Lighting.lighting";
            var ls = AssetDatabase.LoadAssetAtPath<LightingSettings>(path);
            if (ls == null)
            {
                ls = new LightingSettings { name = "GW2_" + c.M.MapFileId + "_Lighting" };
                AssetDatabase.CreateAsset(ls, path);
            }
            ls.bakedGI = true;
            ls.realtimeGI = false;
            ls.autoGenerate = false;
            ls.lightmapper = LightingSettings.Lightmapper.ProgressiveGPU;
            ls.mixedBakeMode = MixedLightingMode.IndirectOnly;
            ls.lightmapResolution = 2f;   // nothing is lightmapped (Light Probes GI); kept small
            ls.lightmapPadding = 2;
            EditorUtility.SetDirty(ls);
            Lightmapping.lightingSettings = ls;
            if (c.Opts.lightVolumes && RenderSettings.sun != null) RenderSettings.sun.lightmapBakeType = LightmapBakeType.Mixed;
        }

        // ---- VRC Light Volumes (reflection: the package is optional) ----------------------------------

        internal static Type FindType(string fullName)
        {
            foreach (Assembly a in AppDomain.CurrentDomain.GetAssemblies())
            {
                Type t = a.GetType(fullName, false);
                if (t != null) return t;
            }
            return null;
        }

        internal static void SetField(object o, string name, object v)
        {
            FieldInfo f = o.GetType().GetField(name, BindingFlags.Public | BindingFlags.Instance);
            if (f != null) f.SetValue(o, v);
        }

        internal static Component AddUdonAware(GameObject go, Type t)
        {
            // In a VRChat world (UdonSharp) LightVolumeInstance is an UdonSharpBehaviour: add it the
            // UdonSharp way (a proxy and its backing UdonBehaviour), as the package does.
            Type undo = FindType("UdonSharpEditor.UdonSharpUndo");
            Type usb = FindType("UdonSharp.UdonSharpBehaviour");
            if (undo != null && usb != null && usb.IsAssignableFrom(t))
            {
                MethodInfo add = undo.GetMethod("AddComponent", BindingFlags.Public | BindingFlags.Static, null, new[] { typeof(GameObject), typeof(Type) }, null);
                if (add != null)
                {
                    var comp = (Component)add.Invoke(null, new object[] { go, t });
                    ApplySyncMode(comp);
                    return comp;
                }
            }
            return go.AddComponent(t);
        }

        /// 2026-10-27: the backing UdonBehaviour's sync method as the script's [UdonBehaviourSyncMode]
        /// declares it. A behaviour added before UdonSharp compiled its program kept the default,
        /// Continuous: the carving pumpkins (local, nothing synced) took network ownership for nothing.
        internal static void ApplySyncMode(Component c)
        {
            if (c == null) return;
            Type attr = FindType("UdonSharp.UdonBehaviourSyncModeAttribute");
            Type util = FindType("UdonSharpEditor.UdonSharpEditorUtility");
            object a = attr != null ? c.GetType().GetCustomAttributes(attr, true).FirstOrDefault() : null;
            if (a == null || util == null) return;
            string mode = attr.GetProperty("behaviourSyncMode")?.GetValue(a)?.ToString();
            MethodInfo backing = util.GetMethod("GetBackingUdonBehaviour", BindingFlags.Public | BindingFlags.Static);
            var ub = backing?.Invoke(null, new object[] { c }) as Component;
            PropertyInfo sync = ub != null ? ub.GetType().GetProperty("SyncMethod") : null;
            if (sync == null || mode == null) return;
            string target = mode == "None" || mode == "NoVariableSync" ? "None" : mode == "Manual" ? "Manual" : mode == "Continuous" ? "Continuous" : null;
            if (target == null) return;
            sync.SetValue(ub, Enum.Parse(sync.PropertyType, target));
            EditorUtility.SetDirty(ub);
        }

        internal static void CopyProxyToUdon(Component c)
        {
            Type u = FindType("UdonSharpEditor.UdonSharpEditorUtility");
            if (u == null) return;
            MethodInfo m = u.GetMethods(BindingFlags.Public | BindingFlags.Static)
                .FirstOrDefault(x => x.Name == "CopyProxyToUdon" && x.GetParameters().Length == 1);
            if (m != null) m.Invoke(null, new object[] { c });
        }

        static string LightVolumes(Context c, GameObject envRoot, List<KeyValuePair<string, Bounds>> cells)
        {
            Type lv = FindType("VRCLightVolumes.LightVolumeInstance");
            if (lv == null)
            {
                c.Sum.warnings.Add("light volumes: VRC Light Volumes (red.sim.lightvolumes) is not in the project: none placed");
                return "absent";
            }
            if (cells.Count == 0) return "0";
            var parent = new GameObject("LightVolumes");
            parent.transform.SetParent(envRoot.transform, false);
            Type tools = FindType("VRCLightVolumes.LightVolumeTools");
            long voxels = 0;
            foreach (KeyValuePair<string, Bounds> kv in cells)
            {
                Bounds b = kv.Value;
                var go = new GameObject("LightVolume_" + kv.Key);
                go.transform.SetParent(parent.transform, false);
                go.transform.position = b.center;
                go.transform.localScale = b.size;
                double vpu = EnvironmentMath.VoxelsPerUnit(b.size.x, b.size.y, b.size.z, c.Opts.lightVolumeBudget, 1.0);
                Component comp = AddUdonAware(go, lv);
                SetField(comp, "AdaptiveResolution", true);
                SetField(comp, "VoxelsPerUnit", (float)vpu);
                SetField(comp, "Bake", true);
                SetField(comp, "IsDynamic", false);
                SetField(comp, "SmoothBlending", 0.25f);
                voxels += (long)(Math.Ceiling(b.size.x * vpu) * Math.Ceiling(b.size.y * vpu) * Math.Ceiling(b.size.z * vpu));
                try
                {
                    MethodInfo rec = tools != null ? tools.GetMethod("Recalculate", BindingFlags.Public | BindingFlags.Static, null, new[] { lv }, null) : null;
                    if (rec != null) rec.Invoke(null, new object[] { comp });
                }
                catch (Exception e) { c.Sum.warnings.Add("light volumes: LightVolumeTools.Recalculate failed: " + (e.InnerException ?? e).Message); }
                CopyProxyToUdon(comp);
            }
            // The package's own onboarding (internal; what its editor updater runs when a volume
            // appears): migrate, create the scene's LightVolumeManager, register the volumes.
            string manager = "pending";
            try
            {
                Type setup = FindType("VRCLightVolumes.LightVolumeSceneSetup");
                MethodInfo onboard = setup != null ? setup.GetMethods(BindingFlags.NonPublic | BindingFlags.Public | BindingFlags.Static)
                    .FirstOrDefault(x => x.Name == "OnboardHierarchy" && x.GetParameters().Length == 3) : null;
                if (onboard != null)
                {
                    var args = new object[] { parent, null, false };
                    onboard.Invoke(null, args);
                    manager = args[1] != null ? "registered" : "pending";
                }
            }
            catch (Exception e) { c.Sum.warnings.Add("light volumes: onboarding failed: " + (e.InnerException ?? e).Message); }
            if (manager == "pending")
                c.Sum.warnings.Add("light volumes: no LightVolumeManager yet: the package adds one when the scene is next edited or opened");
            c.Sum.warnings.Add("light volumes: " + cells.Count + " volume(s), ~" + voxels + " voxels (manager " + manager +
                               "): unlit until Castlemist > Bake Lighting and Occlusion (Unity / Bakery)");
            return cells.Count + ":" + manager;
        }

        // ---- reference camera ---------------------------------------------------------------------------

        /// The VRC scene descriptor (VRChat SDK3, by reflection) or null.
        static Component Descriptor()
        {
#if VRC_SDK_VRCSDK3
            Type t = FindType("VRC.SDKBase.VRC_SceneDescriptor");
            if (t != null) return Object.FindObjectOfType(t) as Component;
#endif
            return null;
        }

        static Camera ReferenceCamera(Context c, GameObject envRoot, Bounds map)
        {
            Component desc = Descriptor();
            FieldInfo refField = desc != null ? desc.GetType().GetField("ReferenceCamera") : null;
            if (refField != null)
            {
                var go = refField.GetValue(desc) as GameObject;
                if (go != null && go.GetComponent<Camera>() != null) return go.GetComponent<Camera>();
            }
            bool vrc = false;
#if VRC_SDK_VRCSDK3
            vrc = true;
#endif
            if (!vrc && Camera.main != null) return Camera.main;
            var camGo = new GameObject(vrc ? "ReferenceCamera" : "Main Camera");
            camGo.transform.SetParent(envRoot.transform, false);
            if (c.M.SpawnUnity != null)
                camGo.transform.position = c.MapRoot.transform.TransformPoint(new Vector3((float)c.M.SpawnUnity[0], (float)c.M.SpawnUnity[1], (float)c.M.SpawnUnity[2])) + Vector3.up * 1.7f;
            Camera cam = camGo.AddComponent<Camera>();
            cam.nearClipPlane = 0.05f;
            // Far enough for the haze volume's back faces (2x the map's largest side + 200, seen from the map).
            cam.farClipPlane = Mathf.Max(1000f, Mathf.Max(map.size.x, Mathf.Max(map.size.y, map.size.z)) * 3f + 400f);
            cam.allowHDR = true;
            if (vrc)
            {
                cam.enabled = false;   // VRChat copies its settings and components; it renders nothing itself
                if (refField != null) { refField.SetValue(desc, camGo); EditorUtility.SetDirty(desc); }
            }
            else camGo.tag = "MainCamera";
            return cam;
        }

        /// Links GW2_<id>_Environment/ReferenceCamera to a VRC scene descriptor that has no reference
        /// camera (the descriptor is added by hand after the import; CHECKLIST 11).
        public static void LinkReferenceCamera()
        {
            Component desc = Descriptor();
            FieldInfo refField = desc != null ? desc.GetType().GetField("ReferenceCamera") : null;
            if (refField == null || refField.GetValue(desc) as GameObject != null) return;
            Camera cam = Object.FindObjectsOfType<Camera>(true).FirstOrDefault(x => x.name == "ReferenceCamera");
            if (cam == null) return;
            refField.SetValue(desc, cam.gameObject);
            EditorUtility.SetDirty(desc);
            Debug.Log("CASTLEMIST the VRC scene descriptor's Reference Camera is now " + cam.name);
        }

        // ---- post-processing ----------------------------------------------------------------------------

        /// The "PostProcessing" layer, made in the first free user layer (22..31, then 8..21 in a
        /// project without VRChat's layers); -1 when none is free.
        public static int PostLayer()
        {
            int l = LayerMask.NameToLayer(PostLayerName);
            if (l >= 0) return l;
            Object[] tmAssets = AssetDatabase.LoadAllAssetsAtPath("ProjectSettings/TagManager.asset");
            if (tmAssets == null || tmAssets.Length == 0) return -1;
            var tm = new SerializedObject(tmAssets[0]);
            SerializedProperty layers = tm.FindProperty("layers");
            if (layers == null) return -1;
            bool vrcLayers = LayerMask.NameToLayer("PlayerLocal") >= 0 || LayerMask.NameToLayer("MirrorReflection") >= 0;
            var order = Enumerable.Range(22, 10).Concat(vrcLayers ? Enumerable.Empty<int>() : Enumerable.Range(8, 14));
            foreach (int i in order)
            {
                if (i >= layers.arraySize) continue;
                SerializedProperty p = layers.GetArrayElementAtIndex(i);
                if (!string.IsNullOrEmpty(p.stringValue)) continue;
                p.stringValue = PostLayerName;
                tm.ApplyModifiedPropertiesWithoutUndo();
                return i;
            }
            return -1;
        }

        static string Post(Context c, WorldManifest.EnvironmentEntry env, GameObject envRoot, Bounds map)
        {
#if CASTLEMIST_PPV2
            WorldManifest.EffectEntry fx = env != null ? env.Effect : null;
            string path = c.Root + "/GW2_" + c.M.MapFileId + "_PostProcess.asset";
            var profile = AssetDatabase.LoadAssetAtPath<PostProcessProfile>(path);
            if (profile == null)
            {
                profile = ScriptableObject.CreateInstance<PostProcessProfile>();
                AssetDatabase.CreateAsset(profile, path);
            }
            var parts = new List<string>();

            // Bloom (UNPROVEN: EnvironmentMath.BloomFromEffect).
            EnvironmentMath.Bloom bl = EnvironmentMath.BloomFromEffect(fx);
            Bloom bloom = Effect<Bloom>(profile);
            bloom.enabled.Override(bl != null);
            bloom.fastMode.Override(true);   // VR: the 4-tap filter, half the bloom passes' cost
            if (bl != null)
            {
                bloom.intensity.Override((float)bl.Intensity);
                bloom.threshold.Override((float)bl.Threshold);
                bloom.color.Override(C(bl.Color));
                PostLook.Soften(bloom, (float)bl.Threshold);   // 2026-11-11: GW2's wide, soft bloom
                parts.Add("bloom:" + F(bl.Intensity) + "@" + F(bl.Threshold));
            }

            // Colour grading, LDR (GW2's grading is a LDR strip; UNPROVEN): saturation, colour filter, LUT.
            ColorGrading cg = Effect<ColorGrading>(profile);
            cg.enabled.Override(true);
            cg.gradingMode.Override(GradingMode.LowDefinitionRange);
            double sat = fx != null && fx.Saturation != null ? EnvironmentMath.Saturation(fx.Saturation.Value) : 0;
            cg.saturation.Override((float)sat);
            double[] filt = EnvironmentMath.ColorFilter(fx != null ? fx.TintColor : null, fx != null ? fx.TintAmount : null);
            cg.colorFilter.Override(C(filt));
            Texture2D lut = fx != null && fx.Clut != null ? Lut(c, fx) : null;
            cg.ldrLut.Override(lut);
            cg.ldrLutContribution.Override(1f);
            parts.Add("grading:sat" + F(sat) + (lut != null ? "+lut" : ""));

            // Ambient occlusion, MSVO (UNPROVEN: ssaoAmount as the intensity), left off: full-resolution
            // MSVO per eye cost the Wizard Vault most of its VR frame (2026-10-23). The intensity is
            // kept for a desktop world to turn on.
            double ao = EnvironmentMath.AoIntensity(fx != null ? fx.SsaoAmount : null);
            AmbientOcclusion aoS = Effect<AmbientOcclusion>(profile);
            aoS.enabled.Override(false);
            aoS.mode.Override(AmbientOcclusionMode.MultiScaleVolumetricObscurance);
            aoS.intensity.Override((float)ao);
            if (ao > 0) parts.Add("ao:" + F(ao) + " off (VR)");

            // No depth of field in VR (an earlier profile's is turned off).
            DepthOfField dof;
            if (profile.TryGetSettings(out dof)) dof.enabled.Override(false);
            EditorUtility.SetDirty(profile);
            if (Shader.Find(CustomTonemapShader) != null)
            {
                c.Sum.warnings.Add("post: " + UseCustomTonemap(profile));
                parts.Add("tonemap:tony-mcmapface");
            }

            int layer = PostLayer();
            if (layer < 0) c.Sum.warnings.Add("post: no free layer for '" + PostLayerName + "': the volume is on Default");
            var vol = new GameObject("PostProcessVolume");
            vol.transform.SetParent(envRoot.transform, false);
            vol.layer = Math.Max(0, layer);
            var v = vol.AddComponent<PostProcessVolume>();
            v.isGlobal = true;
            v.priority = 0f;
            v.weight = 1f;
            v.sharedProfile = profile;

            Camera cam = ReferenceCamera(c, envRoot, map);
            var ppl = cam.GetComponent<PostProcessLayer>();
            if (ppl == null) ppl = cam.gameObject.AddComponent<PostProcessLayer>();
            var res = AssetDatabase.LoadAssetAtPath<PostProcessResources>("Packages/com.unity.postprocessing/PostProcessing/PostProcessResources.asset");
            if (res == null)
            {
                string g = AssetDatabase.FindAssets("t:PostProcessResources").FirstOrDefault();
                if (g != null) res = AssetDatabase.LoadAssetAtPath<PostProcessResources>(AssetDatabase.GUIDToAssetPath(g));
            }
            if (res == null) c.Sum.errors.Add("post: PostProcessResources asset not found: the PostProcessLayer will not render");
            ppl.Init(res);
            ppl.volumeTrigger = cam.transform;
            ppl.volumeLayer = 1 << Math.Max(0, layer);
            ppl.antialiasingMode = PostProcessLayer.Antialiasing.None;
            EditorUtility.SetDirty(ppl);
            c.Sum.warnings.Add("post: " + (parts.Count > 0 ? string.Join(", ", parts) : "neutral") + " on " + cam.name +
                               " (UNPROVEN mappings of environment.effect; no depth of field)" + (fx == null ? "; environment.effect is null: neutral values" : ""));
            return string.Join(",", parts);
#else
            c.Sum.warnings.Add("post: Post Processing Stack v2 (com.unity.postprocessing) is not in the project: no post-processing");
            return "absent";
#endif
        }

#if CASTLEMIST_PPV2
        /// A zone's / preset's own post profile at @p path (2026-11-10): @p fx's bloom, saturation and clut as Post reads
        /// them, a colour filter + exposure for its light rig against the map's key (UNPROVEN, by eye), no AO / DOF, then
        /// the custom tonemap like the global profile.
        static PostProcessProfile ZoneProfile(Context c, string path, WorldManifest.EffectEntry fx, List<WorldManifest.EnvLight> lights,
                                              WorldManifest.EnvLight mapKey, out string desc)
        {
            var profile = AssetDatabase.LoadAssetAtPath<PostProcessProfile>(path);
            if (profile == null) { profile = ScriptableObject.CreateInstance<PostProcessProfile>(); AssetDatabase.CreateAsset(profile, path); }
            EnvironmentMath.Bloom bl = EnvironmentMath.BloomFromEffect(fx);
            Bloom bloom = Effect<Bloom>(profile);
            bloom.enabled.Override(bl != null);
            bloom.fastMode.Override(true);
            if (bl != null) { bloom.intensity.Override((float)bl.Intensity); bloom.threshold.Override((float)bl.Threshold); bloom.color.Override(C(bl.Color)); PostLook.Soften(bloom, (float)bl.Threshold); }
            ColorGrading cg = Effect<ColorGrading>(profile);
            cg.enabled.Override(true);
            cg.gradingMode.Override(GradingMode.LowDefinitionRange);
            double sat = fx != null && fx.Saturation != null ? EnvironmentMath.Saturation(fx.Saturation.Value) : 0;
            cg.saturation.Override((float)sat);
            Color tint = C(EnvironmentMath.ColorFilter(fx != null ? fx.TintColor : null, fx != null ? fx.TintAmount : null));
            // the rig's key light against the map's: its hue on the screen (60 %, the brightest channel 1)
            WorldManifest.EnvLight key = lights != null ? lights.FirstOrDefault(l => l.Intensity > 0) : null;
            if (key != null && mapKey != null)
            {
                var r = new Vector3((float)(key.Color[0] * key.Intensity / Math.Max(mapKey.Color[0] * mapKey.Intensity, 1e-3)),
                                    (float)(key.Color[1] * key.Intensity / Math.Max(mapKey.Color[1] * mapKey.Intensity, 1e-3)),
                                    (float)(key.Color[2] * key.Intensity / Math.Max(mapKey.Color[2] * mapKey.Intensity, 1e-3)));
                float mx = Mathf.Max(r.x, Mathf.Max(r.y, r.z), 1e-3f);
                tint *= Color.Lerp(Color.white, new Color(r.x / mx, r.y / mx, r.z / mx), 0.6f);
            }
            cg.colorFilter.Override(tint);
            // the filter darkens (its luminance) and the rig's key may be brighter than the map's: exposure gives both
            // back (Comosus's cave: key 1.4 x, filter lum 0.66 -> +1.1 stops; UNPROVEN, matched by eye)
            float keyRatio = key != null && mapKey != null && mapKey.Intensity > 1e-3 ? (float)(key.Intensity / mapKey.Intensity) : 1f;
            float lum = Mathf.Max(0.05f, tint.r * 0.3f + tint.g * 0.59f + tint.b * 0.11f);
            cg.postExposure.Override(Mathf.Clamp(Mathf.Log(Mathf.Max(keyRatio, 1e-3f), 2f) - Mathf.Log(lum, 2f), -2f, 2f));
            Texture2D lut = fx != null && fx.Clut != null ? Lut(c, fx) : null;
            cg.ldrLut.Override(lut);
            cg.ldrLutContribution.Override(1f);
            AmbientOcclusion ao = Effect<AmbientOcclusion>(profile);
            ao.enabled.Override(false);
            DepthOfField dof;
            if (profile.TryGetSettings(out dof)) dof.enabled.Override(false);
            EditorUtility.SetDirty(profile);
            float exposure = cg.postExposure.value;
            if (Shader.Find(CustomTonemapShader) != null) UseCustomTonemap(profile);
            desc = "sat " + F(sat) + (lut != null ? ", lut" : "") + ", tint " + ColorUtility.ToHtmlStringRGB(tint) + ", exposure " + F(exposure);
            return profile;
        }
#endif

        // 2026-12-19: ConvexPieces and its helpers need no Post Processing (GW2Water uses them), so they sit outside
        // the guard and the package compiles without it.
        /// @p poly (any winding, simple) as convex pieces: ear-clipped triangles, merged greedily across shared edges
        /// while the merged polygon stays convex (Hertel-Mehlhorn).
        internal static List<List<Vector2>> ConvexPieces(List<Vector2> poly)
        {
            var P = new List<Vector2>(poly);
            float area = 0;
            for (int i = 0; i < P.Count; ++i) { Vector2 a = P[i], b = P[(i + 1) % P.Count]; area += a.x * b.y - b.x * a.y; }
            if (area < 0) P.Reverse();   // counter-clockwise
            var idx = Enumerable.Range(0, P.Count).ToList();
            var tris = new List<List<Vector2>>();
            int guard = 0;
            while (idx.Count > 3 && guard++ < 10000)
            {
                bool cut = false;
                for (int k = 0; k < idx.Count; ++k)
                {
                    Vector2 a = P[idx[(k + idx.Count - 1) % idx.Count]], b = P[idx[k]], c = P[idx[(k + 1) % idx.Count]];
                    if (Cross(b - a, c - b) <= 1e-6f) continue;   // reflex
                    bool inside = false;
                    for (int j = 0; j < idx.Count && !inside; ++j)
                    {
                        Vector2 q = P[idx[j]];
                        if (q == a || q == b || q == c) continue;
                        inside = Cross(b - a, q - a) > 0 && Cross(c - b, q - b) > 0 && Cross(a - c, q - c) > 0;
                    }
                    if (inside) continue;
                    tris.Add(new List<Vector2> { a, b, c });
                    idx.RemoveAt(k);
                    cut = true;
                    break;
                }
                if (!cut) break;
            }
            if (idx.Count == 3) tris.Add(idx.Select(i => P[i]).ToList());
            // merge: two pieces sharing an edge (b, a) / (a, b) become one when the result is convex
            bool merged = true;
            while (merged)
            {
                merged = false;
                for (int i = 0; i < tris.Count && !merged; ++i)
                    for (int j = i + 1; j < tris.Count && !merged; ++j)
                    {
                        List<Vector2> u = MergeAcrossEdge(tris[i], tris[j]);
                        if (u == null || !IsConvex(u)) continue;
                        tris[i] = u;
                        tris.RemoveAt(j);
                        merged = true;
                    }
            }
            return tris;
        }

        static float Cross(Vector2 a, Vector2 b) { return a.x * b.y - a.y * b.x; }

        static bool IsConvex(List<Vector2> p)
        {
            for (int i = 0; i < p.Count; ++i)
                if (Cross(p[(i + 1) % p.Count] - p[i], p[(i + 2) % p.Count] - p[(i + 1) % p.Count]) < -1e-4f) return false;
            return true;
        }

        /// The union of two CCW polygons sharing one edge, or null.
        static List<Vector2> MergeAcrossEdge(List<Vector2> a, List<Vector2> b)
        {
            for (int i = 0; i < a.Count; ++i)
            {
                Vector2 p = a[i], q = a[(i + 1) % a.Count];
                for (int j = 0; j < b.Count; ++j)
                {
                    if ((b[j] - q).sqrMagnitude > 1e-6f || (b[(j + 1) % b.Count] - p).sqrMagnitude > 1e-6f) continue;
                    var u = new List<Vector2>();
                    for (int k = 0; k <= i; ++k) u.Add(a[k]);                                  // a up to p
                    for (int k = 2; k < b.Count; ++k) u.Add(b[(j + k) % b.Count]);             // b's other vertices, after p
                    for (int k = i + 1; k < a.Count; ++k) u.Add(a[k]);                         // q and the rest of a
                    return u;
                }
            }
            return null;
        }

        /// The homestead atmospheres' root and switch names (BuildAtmospheres, below).
        public const string AtmosphereRoot = "GW2 Atmospheres", AtmosphereSwitch = "GW2 Atmosphere Switch";

#if CASTLEMIST_PPV2
        /// A closed prism over the convex polygon @p poly (x, z) from @p y0 to @p y1.
        static Mesh Prism(List<Vector2> poly, float y0, float y1)
        {
            int n = poly.Count;
            var v = new List<Vector3>();
            foreach (Vector2 p in poly) v.Add(new Vector3(p.x, y0, p.y));
            foreach (Vector2 p in poly) v.Add(new Vector3(p.x, y1, p.y));
            var t = new List<int>();
            for (int i = 1; i + 1 < n; ++i) { t.Add(0); t.Add(i + 1); t.Add(i); t.Add(n); t.Add(n + i); t.Add(n + i + 1); }
            for (int i = 0; i < n; ++i) { int j = (i + 1) % n; t.Add(i); t.Add(j); t.Add(n + j); t.Add(i); t.Add(n + j); t.Add(n + i); }
            var m = new Mesh { name = "GW2 zone prism" };
            m.SetVertices(v);
            m.SetTriangles(t, 0);
            m.RecalculateBounds();
            m.RecalculateNormals();   // PPv2's volume gizmo (Gizmos.DrawMesh) logs an error every repaint without them
            return m;
        }

        // ---- Homestead atmospheres (2026-11-10) -------------------------------------------------------------
        // The user: "yes please set those up" (the map's dataOverrideArray presets: Comosus Isle's Foggy Forest, Mad
        // King, Aurora, Blazing Lands, Rainbow). Each is a global PostProcessVolume (priority 5: over the map's 0, under
        // the zones' 10+, so the cave keeps its own) with its own profile (ZoneProfile); a synced GW2Festival
        // ("GW2 Atmosphere Switch": Default + the presets, one GW2MapLayer each) picks one for everyone, and the
        // GMMenu gets an Atmosphere row (GW2MenuLook). The presets' haze, sky and clouds are not applied.
        // (AtmosphereRoot and AtmosphereSwitch are above the guard: GW2MenuLook needs them without Post Processing.)

        [MenuItem("Castlemist/GW2 Atmospheres (homestead presets, GM switch)")]
        public static void AtmospheresMenu() { Debug.Log("CASTLEMIST " + BuildAtmospheres()); }

        public static string BuildAtmospheres()
        {
            var made = new List<string>();
            if (!Demolishables.EnsurePrograms(made)) return "atmospheres: UdonSharp is not in this project";
            if (made.Count > 0) return "atmospheres: UdonSharp program assets made: run again once UdonSharp has compiled";
            Type ft = FindType("Castlemist.GW2Festival"), lt = FindType("Castlemist.GW2MapLayer");
            if (ft == null || lt == null) return "atmospheres: GW2Festival / GW2MapLayer not compiled yet (run again)";
            var scene = UnityEditor.SceneManagement.EditorSceneManager.GetActiveScene();
            string root = System.IO.Path.GetDirectoryName(scene.path).Replace('\\', '/');
            string manPath = root + "/manifest.json";
            if (!System.IO.File.Exists(manPath)) return "atmospheres: the open scene is not in a castlemist world export folder";
            WorldManifest m = WorldManifest.Parse(System.IO.File.ReadAllText(manPath));
            WorldManifest.EnvironmentEntry env = m.Environment;
            if (env == null || env.Overrides.Count == 0) return "atmospheres: the export has no environment overrides (re-export with castlemist from 2026-11-10 on)";
            GameObject mapRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            GameObject envRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId + "_Environment");
            if (mapRoot == null || envRoot == null) return "atmospheres: no GW2_" + m.MapFileId + " / _Environment root";
            var c = new Context { Root = root, M = m, Sum = new ImportSummary(), UnityScale = mapRoot.transform.localScale.x, MapRoot = mapRoot };
            int layer = Math.Max(0, PostLayer());
            WorldManifest.EnvLight mapKey = env.Lights.FirstOrDefault(l => l.Intensity > 0);

            Transform old = envRoot.transform.Find(AtmosphereRoot);
            if (old != null) UnityEngine.Object.DestroyImmediate(old.gameObject);
            var group = new GameObject(AtmosphereRoot);
            group.transform.SetParent(envRoot.transform, false);
            var names = new List<string> { "Default" };
            var comps = new List<Component>();
            var of = new List<int>();
            var parts = new List<string>();
            for (int i = 0; i < env.Overrides.Count; ++i)
            {
                WorldManifest.EnvZone o = env.Overrides[i];
                if (o.Effect == null && o.Lights.Count == 0) continue;
                string nm = string.IsNullOrWhiteSpace(o.Name) ? "Preset " + i : o.Name.Trim();
                string path = root + "/GW2_" + m.MapFileId + "_Atmosphere" + i + "_PostProcess.asset";
                PostProcessProfile profile = ZoneProfile(c, path, o.Effect ?? env.Effect, o.Lights, mapKey, out string desc);
                var go = new GameObject(nm);
                go.transform.SetParent(group.transform, false);
                go.layer = layer;
                var v = go.AddComponent<PostProcessVolume>();
                v.isGlobal = true;
                v.priority = 5f;
                v.weight = 1f;
                v.sharedProfile = profile;
                go.SetActive(false);
                var sw = new GameObject(nm + " Layer");
                sw.transform.SetParent(group.transform, false);
                Component lc = AddUdonAware(sw, lt);
                SetField(lc, "objects", new[] { go });
                SetField(lc, "on", false);
                comps.Add(lc);
                names.Add(nm);
                of.Add(names.Count - 1);
                parts.Add(nm + " (" + desc + ")");
            }
            if (comps.Count == 0) { UnityEngine.Object.DestroyImmediate(group); return "atmospheres: no preset has an effect or lights"; }
            Array arr = Array.CreateInstance(lt, comps.Count);
            for (int k = 0; k < comps.Count; ++k) arr.SetValue(comps[k], k);
            foreach (Component lc in comps) { SetField(lc, "others", arr); CopyProxyToUdon(lc); }
            var swGo = new GameObject(AtmosphereSwitch);
            swGo.transform.SetParent(group.transform, false);
            Component fest = AddUdonAware(swGo, ft);
            SetField(fest, "names", names.ToArray());
            SetField(fest, "layers", arr);
            SetField(fest, "festivalOf", of.ToArray());
            SetField(fest, "current", 0);
            CopyProxyToUdon(fest);
            UnityEditor.SceneManagement.EditorSceneManager.MarkSceneDirty(scene);
            AssetDatabase.SaveAssets();
            return "atmospheres: " + string.Join("; ", parts) + " (switch: " + string.Join(", ", names) +
                   "; GMMenu > Options > Atmosphere: rerun the GMMenu tool or Castlemist > GMMenu: Atmosphere Row)";
        }

#endif

        // ---- Zone volumes (2026-11-10) -------------------------------------------------------------------
        // The user: "where's all the purple lighting in the cave? It should also get its own post process volume
        // and the LUTs we had in the Labyrinth". GW2 swaps the env block inside a dataLocalArray zone's shapes:
        // Comosus Isle's cave has its own rig (a purple key, intensity 1.4) and its own effect (clut 2092430,
        // saturation 1.2). Each zone with an effect or a rig becomes a local PostProcessVolume over its shapes
        // (a few convex MeshCollider prisms per polygon over its vertical band; blend distance its inner fade) with its own profile:
        // the zone's bloom, saturation and clut as the global profile reads them (Post), and a colour filter for its
        // light rig (the zone's key light against the map's, UNPROVEN: the lights themselves light the scene in GW2;
        // here they tint the screen). Then the custom tonemap like the global profile. Safe to run again.
        [MenuItem("Castlemist/GW2 Zone Volumes (post + lighting per zone)")]
        public static void ZonesMenu() { Debug.Log("CASTLEMIST " + BuildZoneVolumes()); }

        public static string BuildZoneVolumes()
        {
#if CASTLEMIST_PPV2
            var scene = UnityEditor.SceneManagement.EditorSceneManager.GetActiveScene();
            string root = System.IO.Path.GetDirectoryName(scene.path).Replace('\\', '/');
            string manPath = root + "/manifest.json";
            if (!System.IO.File.Exists(manPath)) return "zones: the open scene is not in a castlemist world export folder";
            WorldManifest m = WorldManifest.Parse(System.IO.File.ReadAllText(manPath));
            WorldManifest.EnvironmentEntry env = m.Environment;
            if (env == null || env.Zones.Count == 0) return "zones: the export has no environment zones";
            GameObject mapRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            GameObject envRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId + "_Environment");
            if (mapRoot == null || envRoot == null) return "zones: no GW2_" + m.MapFileId + " / _Environment root";
            float s = mapRoot.transform.localScale.x;
            var c = new Context { Root = root, M = m, Sum = new ImportSummary(), UnityScale = s, MapRoot = mapRoot };
            int layer = Math.Max(0, PostLayer());
            // the map's key light (the first lit one), for the zones' tint
            WorldManifest.EnvLight mapKey = env.Lights.FirstOrDefault(l => l.Intensity > 0);
            var parts = new List<string>();
            for (int zi = 0; zi < env.Zones.Count; ++zi)
            {
                WorldManifest.EnvZone z = env.Zones[zi];
                if (z.Shapes.Count == 0 || (z.Effect == null && z.Lights.Count == 0)) continue;
                string label = "GW2 Zone " + zi + (string.IsNullOrEmpty(z.Name) ? "" : " " + z.Name);
                Transform old = envRoot.transform.Find(label);
                if (old != null) UnityEngine.Object.DestroyImmediate(old.gameObject);
                var go = new GameObject(label);
                go.transform.SetParent(envRoot.transform, false);
                go.layer = layer;
                int boxes = 0;
                double fade = 0;
                foreach (WorldManifest.ZoneShape sh in z.Shapes)
                {
                    if (sh.Points.Count < 3) continue;
                    fade = Math.Max(fade, sh.FadeInner);
                    float y0 = sh.YRange != null ? (float)sh.YRange[0] * s : -1000f, y1 = sh.YRange != null ? (float)sh.YRange[1] * s : 1000f;
                    var pts = sh.Points.Select(p => new Vector2((float)p[0] * s, (float)p[1] * s)).ToList();
                    // 2026-11-10 (the user: "not 500 box colliders"): the polygon split into a few convex pieces
                    // (ear clipping, then triangles merged while the union stays convex), each a convex MeshCollider
                    // prism over the band: Comosus Isle's cave zone is 2-4 colliders, not 159 strips.
                    foreach (List<Vector2> piece in ConvexPieces(pts))
                    {
                        Mesh prism = Prism(piece, y0, y1);
                        string meshPath = root + "/GW2_" + m.MapFileId + "_Zone" + zi + "_Piece" + boxes + ".asset";
                        AssetDatabase.DeleteAsset(meshPath);
                        AssetDatabase.CreateAsset(prism, meshPath);
                        var mc = go.AddComponent<MeshCollider>();
                        mc.sharedMesh = prism;
                        mc.convex = true;
                        mc.isTrigger = true;
                        ++boxes;
                    }
                }
                if (boxes == 0) { UnityEngine.Object.DestroyImmediate(go); continue; }

                string path = root + "/GW2_" + m.MapFileId + "_Zone" + zi + "_PostProcess.asset";
                PostProcessProfile profile = ZoneProfile(c, path, z.Effect ?? env.Effect, z.Lights, mapKey, out string desc);

                var v = go.AddComponent<PostProcessVolume>();
                v.isGlobal = false;
                v.priority = 10f + zi;
                v.weight = 1f;
                v.blendDistance = Mathf.Max(2f, (float)fade * s);
                v.sharedProfile = profile;
                parts.Add(label + ": " + boxes + " convex collider(s), blend " + F(v.blendDistance) + " m, " + desc);
            }
            UnityEditor.SceneManagement.EditorSceneManager.MarkSceneDirty(scene);
            AssetDatabase.SaveAssets();
            return "zones: " + (parts.Count > 0 ? string.Join("; ", parts) : "none with an effect or lights") +
                   (c.Sum.warnings.Count > 0 ? " (" + string.Join("; ", c.Sum.warnings) + ")" : "");
#else
            return "zones: Post Processing Stack v2 is not in the project";
#endif
        }

#if CASTLEMIST_PPV2
        static T Effect<T>(PostProcessProfile p) where T : PostProcessEffectSettings
        {
            T s;
            if (p.TryGetSettings(out s)) return s;
            s = p.AddSettings<T>();
            AssetDatabase.AddObjectToAsset(s, p);
            return s;
        }

        /// effect.clut as a PPv2 LDR lookup strip: imported linear, uncompressed, no mips, clamp,
        /// bilinear (PPv2's own LUT check); null with a warning when it is not width = height^2.
        static Texture2D Lut(Context c, WorldManifest.EffectEntry fx)
        {
            string p = c.Root + "/" + fx.Clut.Replace('\\', '/');
            var ti = AssetImporter.GetAtPath(p) as TextureImporter;
            if (ti == null) { c.Sum.warnings.Add("post: effect.clut " + p + " is not an imported texture: no LUT"); return null; }
            if (CastlemistPostprocessor.ApplyLutSettings(ti)) ti.SaveAndReimport();
            var tex = AssetDatabase.LoadAssetAtPath<Texture2D>(p);
            if (tex == null || !EnvironmentMath.IsLutStrip(fx.ClutLayout, tex.width, tex.height))
            {
                c.Sum.warnings.Add("post: effect.clut " + p + " is not a PPv2 lookup strip (width = height^2" +
                                   (fx.ClutLayout != null ? ", layout " + fx.ClutLayout.Kind : "") + "): no LUT");
                return null;
            }
            c.Sum.warnings.Add("post: LUT " + p + " (" + tex.width + "x" + tex.height + "; UNPROVEN: GW2's strip read with PPv2's slice order and v up)");
            return tex;
        }

        // ---- Custom Tonemap (2026-10-28) ------------------------------------------------------------------
        // Silent's Custom Tonemap (com.s-ilent.customtonemap, MIT): a 3D custom render texture baked by
        // its shader, used as PPv2's External grading LUT, so HDR highlights (lanterns, bloom, the
        // additive Light Volume fog) roll off instead of clipping. Tony McMapface: on Mad King's Labyrinth
        // (a night map, most pixels under 0.08 linear) it keeps the LDR look's mean (30.6 vs 31.3 of 255);
        // Khronos Neutral's toe (x < 0.08 -> 6.25 x^2) crushed it to 13.1, GT7 9.1, GT 18.9, AgX 25.3.
        // The profile's LDR grading moves into the tonemap material: saturation -> _AdjSaturation (PPv2's s / 100 + 1), colour filter ->
        // _AdjBrightness (PPv2 LDR multiplies sRGB values; x filter in sRGB = x filter.linear in linear),
        // the GW2 strip -> _CustomLUT1, re-baked as a 3D LUT from linear to linear (the tonemap samples
        // its LUT slots with linear colour; PPv2 LDR samples the strip in sRGB). PPv2 LDR applies the
        // strip before saturation and filter; here it comes after them and after the tonemap (UNPROVEN
        // as close enough: GW2's grading is near neutral). The LDR values stay on the profile, so
        // switching the mode back to Low Definition Range restores the old look. Rerunning rebuilds.

        const string CustomTonemapShader = "Silent/CustomRenderTexture/CustomTonemap";
        const int ClutLinearSize = 33;

        [MenuItem("Castlemist/Use Custom Tonemap (Tony McMapface)")]
        public static void CustomTonemapMenu()
        {
            var vol = Object.FindObjectsByType<PostProcessVolume>(FindObjectsInactive.Include, FindObjectsSortMode.None)
                            .FirstOrDefault(v => v.isGlobal && v.sharedProfile != null);
            Debug.Log("CASTLEMIST " + (vol == null ? "custom tonemap: no global PostProcessVolume with a profile in the open scene"
                                                    : UseCustomTonemap(vol.sharedProfile)));
        }

        /// Switches @p profile's ColorGrading to Custom Tonemap (see above); its assets go next to the
        /// profile (<profile>_Tonemap.mat, _Tonemap-LUT.asset, _ClutLinear.asset).
        public static string UseCustomTonemap(PostProcessProfile profile)
        {
            if (Shader.Find(CustomTonemapShader) == null) return "custom tonemap: Custom Tonemap (com.s-ilent.customtonemap) is not in the project";
            string exampleGuid = AssetDatabase.FindAssets("Tony-LUT t:CustomRenderTexture").FirstOrDefault();
            string exampleMatGuid = AssetDatabase.FindAssets("Tony-Settings t:Material").FirstOrDefault();
            if (exampleGuid == null || exampleMatGuid == null) return "custom tonemap: the package's Tony McMapface example (Tony-LUT, Tony-Settings) is missing";

            string stem = System.IO.Path.ChangeExtension(AssetDatabase.GetAssetPath(profile), null);
            string matPath = stem + "_Tonemap.mat", crtPath = stem + "_Tonemap-LUT.asset";
            // The package's own example assets, copied: they carry the CRT settings its manual asks for
            // (3D, RGBA half, clamp, trilinear, OnLoad init and update, pass Tonemap).
            if (AssetDatabase.LoadAssetAtPath<Material>(matPath) == null) AssetDatabase.CopyAsset(AssetDatabase.GUIDToAssetPath(exampleMatGuid), matPath);
            if (AssetDatabase.LoadAssetAtPath<CustomRenderTexture>(crtPath) == null) AssetDatabase.CopyAsset(AssetDatabase.GUIDToAssetPath(exampleGuid), crtPath);
            var mat = AssetDatabase.LoadAssetAtPath<Material>(matPath);
            var crt = AssetDatabase.LoadAssetAtPath<CustomRenderTexture>(crtPath);
            crt.material = mat;
            EditorUtility.SetDirty(crt);

            ColorGrading cg = Effect<ColorGrading>(profile);
            float sat = cg.saturation.overrideState ? cg.saturation.value : 0f;
            Color filt = cg.colorFilter.overrideState ? cg.colorFilter.value : Color.white;
            mat.SetFloat("_TonemapperType", 3f);   // Tony McMapface
            mat.SetFloat("_AdjSaturation", sat / 100f + 1f);
            Color fl = filt.linear;
            mat.SetVector("_AdjBrightness", new Vector4(fl.r, fl.g, fl.b, 1f));

            Texture2D strip = cg.ldrLut.overrideState ? cg.ldrLut.value as Texture2D : null;
            float lutAmount = strip != null ? cg.ldrLutContribution.value : 0f;
            Texture3D lut3 = strip != null ? LinearClut(strip, stem + "_ClutLinear.asset") : null;
            mat.SetTexture("_CustomLUT1", lut3);
            mat.SetFloat("_CustomLUT1Intensity", lut3 != null ? lutAmount : 0f);
            EditorUtility.SetDirty(mat);

            cg.enabled.Override(true);
            cg.gradingMode.Override(GradingMode.External);
            cg.externalLut.Override(crt);
            EditorUtility.SetDirty(profile);
            AssetDatabase.SaveAssets();
            // OnLoad: rendered once when created; release it so the editor re-renders it on its next tick.
            crt.Release();
            crt.Initialize();
            crt.Update();

            return "custom tonemap: Tony McMapface on " + profile.name + " (saturation " + (sat / 100f + 1f).ToString("F2") +
                   ", filter " + ColorUtility.ToHtmlStringRGB(filt) + (lut3 != null ? ", GW2 LUT " + strip.name + " as " + ClutLinearSize + "^3" : ", no GW2 LUT") +
                   "); tune it on " + matPath + "; back to the old look: ColorGrading mode Low Definition Range";
        }

        /// PPv2's LDR @p strip (sRGB in, sRGB out, ApplyLut2D's layout) re-baked as a linear-in,
        /// linear-out 3D LUT at @p path.
        static Texture3D LinearClut(Texture2D strip, string path)
        {
            // A readable copy (the imported strip is not readable): blit, then read back.
            var rt = RenderTexture.GetTemporary(strip.width, strip.height, 0, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear);
            Graphics.Blit(strip, rt);
            var prev = RenderTexture.active;
            RenderTexture.active = rt;
            var src = new Texture2D(strip.width, strip.height, TextureFormat.RGBAFloat, false, true);
            src.ReadPixels(new Rect(0, 0, strip.width, strip.height), 0, 0);
            src.Apply();
            RenderTexture.active = prev;
            RenderTexture.ReleaseTemporary(rt);
            src.wrapMode = TextureWrapMode.Clamp;
            src.filterMode = FilterMode.Bilinear;

            int n = ClutLinearSize;
            float sx = 1f / strip.width, sy = 1f / strip.height, sz = strip.height - 1f;
            var cols = new Color[n * n * n];
            for (int b = 0; b < n; ++b)
                for (int g = 0; g < n; ++g)
                    for (int r = 0; r < n; ++r)
                    {
                        var lin = new Color(r / (n - 1f), g / (n - 1f), b / (n - 1f));
                        Color s = lin.gamma;
                        // ApplyLut2D
                        float z = s.b * sz, shift = Mathf.Floor(z);
                        float u = s.r * sz * sx + sx * 0.5f + shift * sy, v = s.g * sz * sy + sy * 0.5f;
                        Color a = src.GetPixelBilinear(u, v), c2 = src.GetPixelBilinear(u + sy, v);
                        Color o = Color.Lerp(a, c2, z - shift).linear;
                        cols[r + g * n + b * n * n] = new Color(o.r, o.g, o.b, 1f);
                    }
            Object.DestroyImmediate(src);

            var tex = new Texture3D(n, n, n, TextureFormat.RGBAHalf, false) { wrapMode = TextureWrapMode.Clamp, filterMode = FilterMode.Bilinear, name = System.IO.Path.GetFileNameWithoutExtension(path) };
            tex.SetPixels(cols);
            tex.Apply(false);
            var old = AssetDatabase.LoadAssetAtPath<Texture3D>(path);
            if (old != null) { EditorUtility.CopySerialized(tex, old); Object.DestroyImmediate(tex); tex = old; EditorUtility.SetDirty(tex); }
            else AssetDatabase.CreateAsset(tex, path);
            return tex;
        }
#endif

        // ---- bake ----------------------------------------------------------------------------------------

        [MenuItem("Castlemist/Bake Lighting and Occlusion (Unity)")]
        public static void BakeMenu()
        {
            if (Lightmapping.isRunning || StaticOcclusionCulling.isRunning) { Debug.LogWarning("CASTLEMIST a bake is already running"); return; }
            LinkReferenceCamera();
            SetLightVolumeBakingMode(0);
            Lightmapping.bakeCompleted -= AfterLighting;
            Lightmapping.bakeCompleted += AfterLighting;
            if (!Lightmapping.BakeAsync())
            {
                Lightmapping.bakeCompleted -= AfterLighting;
                Debug.LogError("CASTLEMIST Lightmapping.BakeAsync did not start (save the scene first)");
                return;
            }
            Debug.Log("CASTLEMIST baking lighting (probes, reflection probes, light volumes); occlusion follows");
        }

        static void AfterLighting()
        {
            Lightmapping.bakeCompleted -= AfterLighting;
            // Occlusion after lighting: both are long editor jobs, and occlusion only needs the static flags.
            if (StaticOcclusionCulling.GenerateInBackground()) Debug.Log("CASTLEMIST lighting baked; computing occlusion");
            else Debug.LogError("CASTLEMIST StaticOcclusionCulling.GenerateInBackground did not start");
        }

        // ---- light volume fog (2026-10-22) -------------------------------------------------------------------
        // BakedVolumetrics' VRC Light Volumes fog (Assets/BakedVolumetrics/VRC/VolumetricFog.prefab:
        // BakedVolumetrics/SceneVolumetricFog_VRCLV, a ray-marched box lit by the Light Volumes, sized by
        // its VRCFogVolume from the transform's scale). Boxes over the Light Volumes of the open scene,
        // reaching at least GW2's height haze top (heightRange's smaller map z, h0: the haze grows with
        // z, i.e. downward), read from the scene's GW2 Haze material, so the lit fog pools where GW2
        // draws its height haze (the Wizard Vault: the void under the walkways). Rerunning replaces them.
        //
        // The shader marches from the camera and stops at the first sample outside its box
        // (_KEEP_RAYS_ONLY_IN_VOLUME + _TERMINATE_RAYS_OUTSIDE_VOLUME), over ~15 m: a box only shows
        // while the viewer is inside it. So each box also reaches GroundFogDepth above its footprint's
        // floor, else a haze top under the walkable ground (Mad King's Labyrinth: haze top y 76, floor
        // ~185) fogs only the pit, invisible from the paths (2026-10-28). The material has no jitter
        // (2026-10-29). Since 2026-11-02 the boxes are a grid of FogTile tiles from where the terrain
        // starts (see AddLightVolumeFog), not one per volume cut apart.

        const string LightVolumeFogName = "LightVolumeFog";
        const float GroundFogDepth = 6f;
        /// Additive fog brightness wanted, L0 x _LightIntensity (Mad King's Labyrinth, L0 0.14: 1.0 is a
        /// lit ground mist, 2.1 a wall of green). Clamped to at least the Mists vaults' 0.3.
        const float FogTargetGlow = 0.15f;

        /// Mean baked L0 (Texture0's rgb) over @p volumes, or null when none is readable.
        static float? MeanLightVolumeL0(IEnumerable<Component> volumes)
        {
            double sum = 0; long n = 0;
            foreach (Component v in volumes)
            {
                var t = new SerializedObject(v).FindProperty("Texture0")?.objectReferenceValue as Texture3D;
                if (t == null) continue;
                try { foreach (Color c in t.GetPixels()) { sum += (c.r + c.g + c.b) / 3f; ++n; } }
                catch (Exception) { }   // not readable
            }
            return n > 0 ? (float)(sum / n) : (float?)null;
        }

        /// Fog tiles' side, metres (2026-11-02): ~16-30 boxes over a GW2 map, none overlapping.
        const float FogTile = 160f;
        /// A tile whose fog would be thinner than this is left out.
        const float MinFogPiece = 2f;

        /// The highest floor under the box (x, z) +- half, raycast down from @p fromY on a 16 x 16 grid: the
        /// 95th percentile, so one tower or tree top does not lift a whole tile's fog; null without a hit.
        static float? FootprintTop(Vector3 c, Vector3 size, float fromY)
        {
            var hits = new List<float>();
            for (int i = 0; i < 16; ++i)
                for (int j = 0; j < 16; ++j)
                {
                    var o = new Vector3(c.x + size.x * ((i + 0.5f) / 16f - 0.5f), fromY, c.z + size.z * ((j + 0.5f) / 16f - 0.5f));
                    if (Physics.Raycast(o, Vector3.down, out RaycastHit h, size.y + 1f)) hits.Add(h.point.y);
                }
            if (hits.Count == 0) return null;
            hits.Sort();
            return hits[Mathf.Min(hits.Count - 1, hits.Count * 95 / 100)];
        }

        static Vector3 Abs(Vector3 v) { return new Vector3(Mathf.Abs(v.x), Mathf.Abs(v.y), Mathf.Abs(v.z)); }

        /// True when @p b overlaps the box at @p c of @p size on X and Z.
        static bool Overlaps(Bounds b, Vector3 c, Vector3 size)
        {
            return b.min.x < c.x + size.x * 0.5f && b.max.x > c.x - size.x * 0.5f && b.min.z < c.z + size.z * 0.5f && b.max.z > c.z - size.z * 0.5f;
        }

        [MenuItem("Castlemist/Add Light Volume Fog")]
        public static void AddLightVolumeFogMenu()
        {
            string msg = AddLightVolumeFog();
            Debug.Log("CASTLEMIST " + msg);
        }

        /// The fog shader's sample count (its KeywordEnum _Samples: 0 = 8, 1 = 16, 2 = 24 ...). Every box
        /// the view crosses marches this many samples per pixel; the boxes span hundreds of metres and
        /// overlap, so 8 (jittered, as the shader animates) keeps it affordable in VR (2026-10-23).
        static void SetFogSamples(Material m, int index)
        {
            if (!m.HasProperty("_Samples")) return;
            string[] keys = { "_SAMPLES__8", "_SAMPLES__16", "_SAMPLES__24", "_SAMPLES__32", "_SAMPLES__48", "_SAMPLES__64", "_SAMPLES__128" };
            m.SetFloat("_Samples", index);
            for (int i = 0; i < keys.Length; ++i)
                if (i == index) m.EnableKeyword(keys[i]); else m.DisableKeyword(keys[i]);
        }

        public static string AddLightVolumeFog()
        {
            GameObject prefab = AssetDatabase.FindAssets("VolumetricFog t:Prefab")
                .Select(g => AssetDatabase.LoadAssetAtPath<GameObject>(AssetDatabase.GUIDToAssetPath(g)))
                .FirstOrDefault(p => p != null && p.GetComponents<Component>().Any(c => c != null && c.GetType().Name == "VRCFogVolume"));
            if (prefab == null) return "light volume fog: no VolumetricFog prefab with a VRCFogVolume (import BakedVolumetrics' VRC folder)";
            Type lvt = FindType("VRCLightVolumes.LightVolumeInstance");
            if (lvt == null) return "light volume fog: VRC Light Volumes is not in the project";
            var volumes = Object.FindObjectsByType(lvt, FindObjectsInactive.Exclude, FindObjectsSortMode.None)
                                .Cast<Component>().OrderBy(v => v.name).ToList();
            if (volumes.Count == 0) return "light volume fog: no Light Volumes in the open scene (import with Light Volumes on)";

            // GW2's height haze top, in world Y.
            float? top = null;
            var haze = Object.FindObjectsByType<Renderer>(FindObjectsInactive.Include, FindObjectsSortMode.None)
                             .FirstOrDefault(r => r.sharedMaterial != null && r.sharedMaterial.shader != null &&
                                                  r.sharedMaterial.shader.name == "Castlemist/GW2 Haze");
            if (haze != null)
            {
                Material hm = haze.sharedMaterial;
                Vector4 hr = hm.GetVector("_HeightRange");
                float s = hm.GetFloat("_UnityScale"), oy = hm.GetFloat("_MapOriginY");
                if (s > 0 && hm.GetColor("_HazeHeight").a > 0) top = oy - Mathf.Min(hr.x, hr.y) * s;
            }

            // Under the scene's environment root (else the first Light Volume's parent).
            GameObject envRoot = UnityEngine.SceneManagement.SceneManager.GetActiveScene().GetRootGameObjects()
                                     .FirstOrDefault(g => g.name.EndsWith("_Environment"));
            Transform parentOf = envRoot != null ? envRoot.transform : volumes[0].transform.parent;
            Transform old = parentOf != null ? parentOf.Find(LightVolumeFogName) : null;
            if (old != null) Undo.DestroyObjectImmediate(old.gameObject);
            var group = new GameObject(LightVolumeFogName);
            Undo.RegisterCreatedObjectUndo(group, "Add Light Volume Fog");
            if (parentOf != null) group.transform.SetParent(parentOf, false);

            // The fog's own material, per scene: the shader is additive and runs every ray to full
            // opacity, so it adds ~ L0 x _LightIntensity - _LightThreshold to the screen. The sample
            // material's 3.76 / 0.79 on the Mists vaults' bright warm volumes (L0 ~1) was an orange
            // glare (2026-10-22); 0.3 / 0 is a soft lit mist. A darker map gets FogTargetGlow / its mean
            // L0 (Mad King's Labyrinth, L0 ~0.14: 0.3 added ~0.02, unseen). Made once, then left to the
            // user's tuning.
            float? meanL0 = MeanLightVolumeL0(volumes);
            float intensity = meanL0.HasValue ? Mathf.Clamp(FogTargetGlow / Mathf.Max(meanL0.Value, 1e-3f), 0.3f, 4f) : 0.3f;
            Material fogMat = null;
            var srcRenderer = prefab.GetComponent<Renderer>();
            string scenePath = UnityEngine.SceneManagement.SceneManager.GetActiveScene().path;
            if (srcRenderer != null && srcRenderer.sharedMaterial != null && !string.IsNullOrEmpty(scenePath))
            {
                string matPath = System.IO.Path.ChangeExtension(scenePath, null) + "_LightVolumeFog.mat";
                fogMat = AssetDatabase.LoadAssetAtPath<Material>(matPath);
                if (fogMat == null)
                {
                    fogMat = new Material(srcRenderer.sharedMaterial);
                    if (fogMat.HasProperty("_LightIntensity")) fogMat.SetFloat("_LightIntensity", intensity);
                    if (fogMat.HasProperty("_LightThreshold")) fogMat.SetFloat("_LightThreshold", 0f);
                    SetFogSamples(fogMat, 0);
                    AssetDatabase.CreateAsset(fogMat, matPath);
                }
                // No GPU instancing: the fragment reads unity_ObjectToWorld and the instanced _VolumeSize
                // without the instance id (none is passed to it), so instanced boxes all test against the
                // first one's box and the rays stop at once: no fog unless you stand in that box (2026-10-28).
                if (fogMat.enableInstancing) { fogMat.enableInstancing = false; EditorUtility.SetDirty(fogMat); }
                // No jitter (2026-10-29): the animated per-pixel start offset read as crawling grain.
                if (fogMat.HasProperty("_JitterStrength") && (fogMat.GetFloat("_JitterStrength") != 0f || fogMat.IsKeywordEnabled("_ANIMATED_NOISE")))
                {
                    fogMat.SetFloat("_JitterStrength", 0f);
                    fogMat.SetFloat("_EnableAnimatedJitter", 0f);
                    fogMat.DisableKeyword("_ANIMATED_NOISE");
                    EditorUtility.SetDirty(fogMat);
                }
            }

            // 2026-11-02: one box per FogTile-metre tile of the Light Volumes' footprint, not per volume. Cut
            // apart, the overlapping cell volumes left slabs 2-3 m thick that covered little of
            // the map (Mad King's Labyrinth: 22 boxes, several 2.3 m bars). Each tile runs from the Y the
            // terrain starts at (the lowest terrain's position; else the volumes' bottom) to GroundFogDepth
            // over its highest floor (FootprintTop), at least the haze top, at most the volumes' top.
            var cellVolumes = volumes.Where(v => v.transform.parent == null || v.transform.parent.name != "Detail").ToList();   // not ImmersiveLighting's fine volumes
            Bounds all = default;
            for (int i = 0; i < cellVolumes.Count; ++i)
            {
                var vb = new Bounds(cellVolumes[i].transform.position, Abs(cellVolumes[i].transform.lossyScale));   // a Light Volume is a unit box scaled by its transform
                if (i == 0) all = vb; else all.Encapsulate(vb);
            }
            Terrain[] terrains = Object.FindObjectsByType<Terrain>(FindObjectsSortMode.None);
            float bottom = terrains.Length > 0 ? terrains.Min(t => t.transform.position.y) : all.min.y;
            var boxes = new List<KeyValuePair<string, Bounds>>();
            int skipped = 0;
            int nx = Mathf.Max(1, Mathf.CeilToInt(all.size.x / FogTile)), nz = Mathf.Max(1, Mathf.CeilToInt(all.size.z / FogTile));
            float tx = all.size.x / nx, tz = all.size.z / nz;
            for (int ix = 0; ix < nx; ++ix)
                for (int iz = 0; iz < nz; ++iz)
                {
                    var c = new Vector3(all.min.x + (ix + 0.5f) * tx, all.max.y, all.min.z + (iz + 0.5f) * tz);
                    var size = new Vector3(tx, all.max.y - bottom, tz);
                    if (!cellVolumes.Any(v => Overlaps(new Bounds(v.transform.position, Abs(v.transform.lossyScale)), c, size))) { ++skipped; continue; }
                    float cap = top ?? bottom;
                    float? floor = FootprintTop(c, size, all.max.y);
                    if (floor.HasValue) cap = Mathf.Max(cap, floor.Value + GroundFogDepth);
                    cap = Mathf.Min(cap, all.max.y);
                    if (cap <= bottom + MinFogPiece) { ++skipped; continue; }   // no floor in it, above the haze
                    boxes.Add(new KeyValuePair<string, Bounds>("Tile_" + ix + "_" + iz,
                        new Bounds(new Vector3(c.x, (bottom + cap) * 0.5f, c.z), new Vector3(tx, cap - bottom, tz))));
                }

            int made = 0;
            foreach (KeyValuePair<string, Bounds> kv in boxes)
            {
                var go = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
                go.name = "Fog_" + kv.Key;
                go.transform.SetParent(group.transform, false);
                go.transform.position = kv.Value.center;
                go.transform.rotation = Quaternion.identity;   // VRCFogVolume keeps it axis-aligned
                go.transform.localScale = kv.Value.size;
                if (fogMat != null) go.GetComponent<Renderer>().sharedMaterial = fogMat;
                foreach (MonoBehaviour b in go.GetComponents<MonoBehaviour>())
                {
                    MethodInfo upd = b != null ? b.GetType().GetMethod("UpdateVolumeSize") : null;
                    if (upd != null) upd.Invoke(b, null);
                }
                ++made;
            }
            EditorSceneManager.MarkSceneDirty(group.scene);
            return "light volume fog: " + made + " box(es) of ~" + FogTile + " m over " + cellVolumes.Count + " Light Volume(s), " + skipped + " empty tile(s); from y = " +
                   bottom.ToString("F1") + (terrains.Length > 0 ? " (where the terrain starts)" : " (the volumes' bottom)") + " to " + GroundFogDepth +
                   " m over each tile's highest floor" + (top.HasValue ? ", at least the GW2 height haze top y = " + top.Value.ToString("F1") : "") +
                   "; mean L0 " + (meanL0.HasValue ? meanL0.Value.ToString("F2") : "?") +
                   " (new material's intensity " + intensity.ToString("F2") + "; lit by the Light Volumes: bake them)";
        }

        // ---- bake with Bakery (2026-10-22) -----------------------------------------------------------------
        // Bakery is an Asset Store package, so it is found by reflection, as red.sim.lightvolumes'
        // BakeryEditorBridge does (ftRenderLightmap in BakeryEditorAssembly or Assembly-CSharp-Editor).
        // The scene's LightVolumeManager goes to BakingMode 1 through the package's own
        // HandleBakingModeChanged (it adds each volume's BakeryVolume); then Bakery's full render
        // (ftRenderLightmap.instance.RenderButton, Bakery's scripting entry), and on its
        // OnFinishedFullRender the reflection probes (Unity's bake, now lit by Bakery's probes) and
        // occlusion. The map's renderers receive GI from probes / Light Volumes, not lightmaps, so
        // no lightmap UVs are needed (GW2's UV1 stays in UV4 for the castlemist shaders).

        static Type BakeryRenderer()
        {
            return FindType("ftRenderLightmap");
        }

        [MenuItem("Castlemist/Bake Lighting and Occlusion (Bakery)")]
        public static void BakeBakeryMenu()
        {
            Type rt = BakeryRenderer();
            if (rt == null)
            {
                EditorUtility.DisplayDialog("Castlemist", "Bakery is not in this project (no ftRenderLightmap). Install Bakery, " +
                                            "or use Castlemist/Bake Lighting and Occlusion (Unity).", "OK");
                return;
            }
            if (Lightmapping.isRunning || StaticOcclusionCulling.isRunning) { Debug.LogWarning("CASTLEMIST a bake is already running"); return; }
            LinkReferenceCamera();
            SetLightVolumeBakingMode(1);

            const BindingFlags S = BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;
            const BindingFlags I = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;
            // Bakery's renderer is ftRenderLightmap.instance (not "main", which no Bakery version has:
            // the 2026-10-22 error). It is its EditorWindow; LoadRenderSettings sets the static.
            Func<object> current = () =>
            {
                FieldInfo f = rt.GetField("instance", S) ?? rt.GetField("main", S);
                return f != null ? f.GetValue(null) : null;
            };
            object bakery = current();
            if (bakery == null && typeof(EditorWindow).IsAssignableFrom(rt)) bakery = EditorWindow.GetWindow(rt);
            if (bakery == null) { Debug.LogError("CASTLEMIST Bakery: could not get its ftRenderLightmap window"); return; }

            EventInfo finished = rt.GetEvent("OnFinishedFullRender", S);
            if (finished != null && finished.EventHandlerType == typeof(EventHandler))
            {
                finished.RemoveEventHandler(null, s_afterBakery);
                finished.AddEventHandler(null, s_afterBakery);
            }
            else Debug.LogWarning("CASTLEMIST Bakery has no OnFinishedFullRender: run Castlemist/Bake Reflection Probes and Occlusion after it");

            MethodInfo load = rt.GetMethod("LoadRenderSettings", I, null, Type.EmptyTypes, null);
            if (load != null) load.Invoke(bakery, null);
            MethodInfo render = rt.GetMethod("RenderButton", I, null, new[] { typeof(bool) }, null);
            if (render != null) render.Invoke(bakery, new object[] { false });
            else
            {
                render = rt.GetMethod("RenderButton", I, null, Type.EmptyTypes, null);
                if (render == null) { Debug.LogError("CASTLEMIST Bakery: no ftRenderLightmap.RenderButton in this version"); return; }
                render.Invoke(bakery, null);
            }
            Debug.Log("CASTLEMIST baking with Bakery (light volumes, probes); reflection probes and occlusion follow");
        }

        static readonly EventHandler s_afterBakery = AfterBakery;

        static void AfterBakery(object sender, EventArgs args)
        {
            EventInfo finished = BakeryRenderer()?.GetEvent("OnFinishedFullRender", BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic);
            if (finished != null) finished.RemoveEventHandler(null, s_afterBakery);
            // Bakery's completion runs inside its own update: start the Unity jobs on the next one.
            EditorApplication.delayCall += BakeReflectionsAndOcclusion;
        }

        [MenuItem("Castlemist/Bake Reflection Probes and Occlusion")]
        public static void BakeReflectionsAndOcclusion()
        {
            int n = BakeReflectionProbes();
            if (n > 0) Debug.Log("CASTLEMIST " + n + " reflection probe(s) baked");
            else Debug.LogWarning("CASTLEMIST reflection probes: nothing baked (no probes, or the scene is unsaved)");
            if (StaticOcclusionCulling.GenerateInBackground()) Debug.Log("CASTLEMIST computing occlusion");
            else Debug.LogError("CASTLEMIST StaticOcclusionCulling.GenerateInBackground did not start");
        }

        /// Every reflection probe of the open scene baked into its own cubemap asset beside the scene
        /// (<scene>/ReflectionProbe-<name>.exr) and set as the probe's Custom texture. Baked-mode probes
        /// keep their result in Unity's lighting data, which a Bakery bake never writes: after one,
        /// every probe had no texture and metal reflected the black Mists sky (2026-10-22).
        public static int BakeReflectionProbes()
        {
            string scene = UnityEngine.SceneManagement.SceneManager.GetActiveScene().path;
            if (string.IsNullOrEmpty(scene)) return 0;
            string dir = System.IO.Path.ChangeExtension(scene, null);
            System.IO.Directory.CreateDirectory(dir);
            int n = 0;
            foreach (ReflectionProbe p in Object.FindObjectsByType<ReflectionProbe>(FindObjectsSortMode.None))
            {
                if (p.mode == ReflectionProbeMode.Realtime) continue;
                string path = dir + "/ReflectionProbe-" + p.name + ".exr";
                if (!Lightmapping.BakeReflectionProbe(p, path)) continue;
                AssetDatabase.ImportAsset(path);
                var cube = AssetDatabase.LoadAssetAtPath<Texture>(path);
                if (cube == null) continue;
                Undo.RecordObject(p, "Bake reflection probe");
                p.mode = ReflectionProbeMode.Custom;
                p.customBakedTexture = cube;
                EditorUtility.SetDirty(p);
                ++n;
            }
            if (n > 0) EditorSceneManager.MarkSceneDirty(UnityEngine.SceneManagement.SceneManager.GetActiveScene());
            return n;
        }

        /// The scene's LightVolumeManager to @p mode (0 Unity, 1 Bakery) through the package's own
        /// HandleBakingModeChanged, so its Bakery helpers are added or removed as when edited by hand.
        static void SetLightVolumeBakingMode(int mode)
        {
            Type mt = FindType("VRCLightVolumes.LightVolumeManager");
            if (mt == null) return;
            FieldInfo bm = mt.GetField("BakingMode", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic);
            if (bm == null) return;
            Type backend = FindType("VRCLightVolumes.LightVolumeManagerEditorBackend");
            MethodInfo changed = backend != null
                ? backend.GetMethod("HandleBakingModeChanged", BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic)
                : null;
            foreach (UnityEngine.Object o in UnityEngine.Object.FindObjectsByType(mt, FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                int prev = (int)bm.GetValue(o);
                if (prev == mode) continue;
                Undo.RecordObject(o, "Light Volumes baking mode");
                bm.SetValue(o, mode);
                if (changed != null)
                {
                    try { changed.Invoke(null, new object[] { o, prev }); }
                    catch (Exception e) { Debug.LogWarning("CASTLEMIST Light Volumes: HandleBakingModeChanged failed: " + (e.InnerException ?? e).Message); }
                }
                EditorUtility.SetDirty(o);
                Debug.Log("CASTLEMIST Light Volumes baking mode " + prev + " -> " + mode);
            }
        }
    }
}
