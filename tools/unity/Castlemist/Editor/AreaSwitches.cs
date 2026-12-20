// castlemist world import: enclosed GW2 env zones (caves) drawn only while the player is in or near them (2026-11-10,
// the user: "we should have the underground cave area also be an occlusion area, it only makes sense since it won't
// be seen most times"). Castlemist > Cave Areas (draw insides only nearby). For each zone volume SceneSetup made
// ("GW2 Zone <n>", its convex trigger pieces): its interior = every renderer of the map and the homestead layers
// whose bounds lie wholly inside the zone with something solid above it (a roof: the mountain over the cave; open
// ground in the zone's footprint has sky above and stays), and every particle system placed there. A
// Runtime/GW2AreaSwitch on "GW2 Area <zone>" switches them, its trigger boxes the zone pieces' bounds grown by
// Margin (the mouths count as near). Zones with fewer than MinInterior insides, or wholly under the water plane, get none. The proxies (CellProxies)
// leave these out, so rebuild them afterwards. Safe to run again.

using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static class AreaSwitches
    {
        public const string Prefix = "GW2 Area ";
        public static readonly Vector3 KeyTint = new Vector3(0.8f, 1.3f, 1f);
        public const float KeyIntensity = 1.6f;
        // the zone's post profile once it has a real key light: no colour filter / exposure stand-in for it (SceneSetup
        // .ZoneProfile made those from the key light), gentler saturation, more bloom on the glows
        public const float LitZoneExposure = 0.35f, LitZoneSaturation = 5f, LitZoneBloom = 1.3f;
        const float Margin = 35f, VerticalMargin = 10f, RoofReach = 150f, MaxSize = 80f;
        const int MinInterior = 20;

        [MenuItem("Castlemist/Cave Areas (draw insides only nearby)")]
        static void Menu() { Debug.Log("CASTLEMIST " + Build()); }

        public static string Build()
        {
            var made = new List<string>();
            if (!Demolishables.EnsurePrograms(made)) return "areas: UdonSharp is not in this project";
            if (made.Count > 0) return "areas: UdonSharp program assets made: run again once UdonSharp has compiled";
            Type at = SceneSetup.FindType("Castlemist.GW2AreaSwitch");
            if (at == null) return "areas: GW2AreaSwitch is not compiled yet (run again)";
            var scene = EditorSceneManager.GetActiveScene();
            GameObject envRoot = ImmersiveLighting.EnvRoot();
            if (envRoot == null) return "areas: no environment root";
            var roots = scene.GetRootGameObjects().Where(g => (g.name.StartsWith("GW2_") && g.name.Substring(4).All(char.IsDigit)) || g.name == HomesteadLayers.GroupName).ToList();
            foreach (Transform t in envRoot.transform.Cast<Transform>().Where(t => t.name.StartsWith(Prefix)).ToList()) Object.DestroyImmediate(t.gameObject);

            var parts = new List<string>();
            foreach (Transform zone in envRoot.transform.Cast<Transform>().Where(t => t.name.StartsWith("GW2 Zone ")).ToList())
            {
                MeshCollider[] pieces = zone.GetComponents<MeshCollider>();
                if (pieces.Length == 0) continue;
                // a zone wholly under the water plane (Comosus Isle's UnderwaterFissure) is seen from above through the
                // water: no area (its "roof" is the island's cliffs far overhead)
                float top = pieces.Max(c => c.bounds.max.y);
                Transform water = Object.FindObjectsByType<Transform>(FindObjectsInactive.Include, FindObjectsSortMode.None).FirstOrDefault(t => t.name == "GW2 Water Plane");
                if (water != null && top <= water.position.y + 1f) { parts.Add(zone.name + ": under the water, no area"); continue; }
                bool Inside(Vector3 p) => pieces.Any(c => (c.ClosestPoint(p) - p).sqrMagnitude < 1e-4f);
                bool Roofed(Vector3 from) => Physics.Raycast(from, Vector3.up, RoofReach, ~0, QueryTriggerInteraction.Ignore);
                bool Interior(Bounds b)
                {
                    if (b.size.x > MaxSize || b.size.z > MaxSize) return false;   // the shell (mountain rock) stays
                    for (int k = 0; k < 8; ++k)
                    {
                        var p = new Vector3((k & 1) == 0 ? b.min.x : b.max.x, (k & 2) == 0 ? b.min.y : b.max.y, (k & 4) == 0 ? b.min.z : b.max.z);
                        if (!Inside(p)) return false;
                    }
                    return Roofed(new Vector3(b.center.x, b.max.y + 0.25f, b.center.z));
                }

                var rends = new List<Renderer>();
                var objs = new List<GameObject>();
                foreach (GameObject root in roots)
                {
                    foreach (Renderer r in root.GetComponentsInChildren<Renderer>(true))
                    {
                        if (r is ParticleSystemRenderer || !(r is MeshRenderer || r is SkinnedMeshRenderer)) continue;
                        if (!r.enabled || r.GetComponentInParent<Terrain>() != null) continue;
                        if (Interior(r.bounds)) rends.Add(r);
                    }
                    foreach (ParticleSystem ps in root.GetComponentsInChildren<ParticleSystem>(true))
                    {
                        if (ps.transform.parent != null && ps.transform.parent.GetComponentInParent<ParticleSystem>(true) != null) continue;   // top systems only
                        Vector3 p = ps.transform.position;
                        if (Inside(p) && Roofed(p + Vector3.up * 0.25f)) objs.Add(ps.gameObject);
                    }
                }
                if (rends.Count + objs.Count < MinInterior) { parts.Add(zone.name + ": " + (rends.Count + objs.Count) + " inside, no area"); continue; }

                var go = new GameObject(Prefix + zone.name.Substring("GW2 Zone ".Length));
                go.transform.SetParent(envRoot.transform, false);
                foreach (MeshCollider c in pieces)
                {
                    Bounds b = c.bounds;
                    b.Expand(new Vector3(2f * Margin, 2f * VerticalMargin, 2f * Margin));
                    var bc = go.AddComponent<BoxCollider>();
                    bc.isTrigger = true;
                    bc.center = go.transform.InverseTransformPoint(b.center);
                    bc.size = b.size;
                }
                Component sw = SceneSetup.AddUdonAware(go, at);
                SceneSetup.SetField(sw, "renderers", rends.ToArray());
                SceneSetup.SetField(sw, "objects", objs.ToArray());
                SceneSetup.CopyProxyToUdon(sw);
                parts.Add(go.name + ": " + rends.Count + " renderer(s), " + objs.Count + " particle system(s), " + pieces.Length + " trigger box(es)");
                // its core (the zone's exact shape): the suns off inside
                var suns = Object.FindObjectsByType<Light>(FindObjectsInactive.Include, FindObjectsSortMode.None)
                    .Where(l => l.type == LightType.Directional && l.gameObject.scene == scene).ToArray();
                if (suns.Length > 0)
                {
                    var core = new GameObject(go.name + " Core");
                    core.transform.SetParent(envRoot.transform, false);
                    foreach (MeshCollider c in pieces)
                    {
                        var mc = core.AddComponent<MeshCollider>();
                        mc.sharedMesh = c.sharedMesh;
                        mc.convex = true;
                        mc.isTrigger = true;
                    }
                    core.transform.SetPositionAndRotation(zone.position, zone.rotation);
                    core.transform.localScale = zone.lossyScale;
                    Component cs = SceneSetup.AddUdonAware(core, at);
                    SceneSetup.SetField(cs, "renderers", new Renderer[0]);
                    SceneSetup.SetField(cs, "objects", new GameObject[0]);
                    SceneSetup.SetField(cs, "lightsOffInside", suns);
                    SceneSetup.SetField(cs, "hideDelay", 0f);   // the suns come back the moment you step out
                    string look = ZoneLook(go.name, zone.name, out Renderer zoneHaze, out Renderer mapHaze, out Light key);
                    SceneSetup.SetField(cs, "renderers", zoneHaze != null ? new[] { zoneHaze } : new Renderer[0]);
                    SceneSetup.SetField(cs, "renderersOffInside", mapHaze != null && zoneHaze != null ? new[] { mapHaze } : new Renderer[0]);
                    SceneSetup.SetField(cs, "lightsOnInside", key != null ? new[] { key } : new Light[0]);
                    SceneSetup.CopyProxyToUdon(cs);
                    parts.Add(core.name + ": " + suns.Length + " sun(s) off inside; " + look);
                }
            }
            EditorSceneManager.MarkSceneDirty(scene);
            return "areas: " + (parts.Count > 0 ? string.Join("; ", parts) : "no zone volumes (run GW2 Zone Volumes first)") +
                   " (rebuild Cell Proxies so they leave these out)";
        }

        /// 2026-11-11 (the user's GW2 cave screenshots: soft lavender air, purple light; ours was dark): the zone's own haze
        /// (manifest environment.zones[i].haze, as SceneSetup.HazeVolume reads the map's) on a copy of the map's GW2 Haze
        /// cube, shown inside in place of the map's, and an unshadowed directional key light from the zone's lights[0]
        /// (with the suns off inside it is the main light). @p areaName "GW2 Area <i>", @p zoneName "GW2 Zone <i> ...".
        static string ZoneLook(string areaName, string zoneName, out Renderer zoneHaze, out Renderer mapHaze, out Light key)
        {
            zoneHaze = null; mapHaze = null; key = null;
            var scene = EditorSceneManager.GetActiveScene();
            string root = System.IO.Path.GetDirectoryName(scene.path)?.Replace(System.IO.Path.DirectorySeparatorChar, '/');
            string idx = new string(zoneName.Substring("GW2 Zone ".Length).TakeWhile(char.IsDigit).ToArray());
            if (!int.TryParse(idx, out int zi) || root == null || !System.IO.File.Exists(root + "/manifest.json")) return "no zone look (no manifest / zone index)";
            var m = WorldManifest.Parse(System.IO.File.ReadAllText(root + "/manifest.json"));
            if (m.Environment == null || zi >= m.Environment.Zones.Count) return "no zone look (zone " + zi + " not in the manifest)";
            WorldManifest.EnvZone z = m.Environment.Zones[zi];
            GameObject envRoot = ImmersiveLighting.EnvRoot();
            var parts = new List<string>();

            Transform haze = Object.FindObjectsByType<Transform>(FindObjectsInactive.Include, FindObjectsSortMode.None)
                .FirstOrDefault(t => t.name == "GW2 Haze" && t.GetComponent<MeshRenderer>() != null);
            WorldManifest.HazeEntry h = z.Haze;
            if (haze != null && h != null && h.DistRange != null)
            {
                Material src = haze.GetComponent<MeshRenderer>().sharedMaterial;
                string path = root + "/GW2_" + m.MapFileId + "_Zone" + zi + "_Haze.mat";
                var mat = AssetDatabase.LoadAssetAtPath<Material>(path);
                if (mat == null) { mat = new Material(src) { name = "GW2_" + m.MapFileId + "_Zone" + zi + "_Haze" }; AssetDatabase.CreateAsset(mat, path); }
                else mat.CopyPropertiesFromMaterial(src);
                Color C4(double[] v) => v == null ? new Color(0, 0, 0, 0) : new Color((float)v[0], (float)v[1], (float)v[2], (float)v[3]);
                mat.SetColor("_HazeNear", C4(h.Near ?? h.Far));
                mat.SetColor("_HazeFar", C4(h.Far ?? h.Near));
                mat.SetColor("_HazeHeight", C4(h.Height));
                mat.SetVector("_DistRange", new Vector4((float)h.DistRange[0], (float)h.DistRange[1], 0, 0));
                double[] hr = EnvironmentMath.HazeHeightRange(h, out bool _);
                if (hr == null) { hr = new double[] { 0, -1 }; mat.SetColor("_HazeHeight", new Color(0, 0, 0, 0)); }
                mat.SetVector("_HeightRange", new Vector4((float)hr[0], (float)hr[1], 0, 0));
                mat.SetFloat("_DepthCue", (float)h.DepthCue);
                mat.renderQueue = src.renderQueue;
                EditorUtility.SetDirty(mat);
                GameObject copy = Object.Instantiate(haze.gameObject, envRoot.transform, true);
                copy.name = areaName + " Haze";
                var r = copy.GetComponent<MeshRenderer>();
                r.sharedMaterial = mat;
                r.enabled = false;   // the switch shows it inside
                zoneHaze = r;
                mapHaze = haze.GetComponent<MeshRenderer>();
                parts.Add("zone haze");
            }

            WorldManifest.EnvLight kl = z.Lights.FirstOrDefault(l => l.UnityForward != null && l.Color != null);
            if (kl != null)
            {
                Light sun = Object.FindObjectsByType<Light>(FindObjectsInactive.Include, FindObjectsSortMode.None)
                    .FirstOrDefault(l => l.type == LightType.Directional && l.shadows != LightShadows.None);
                var lg = new GameObject(areaName + " Key Light");
                lg.transform.SetParent(envRoot.transform, false);
                lg.transform.rotation = Quaternion.LookRotation(new Vector3((float)kl.UnityForward[0], (float)kl.UnityForward[1], (float)kl.UnityForward[2]));
                key = lg.AddComponent<Light>();
                key.type = LightType.Directional;
                // the zone's whole rig in one light: the lights' colours summed by intensity (Comosus's cave: magenta key,
                // deep blue fill, blue bounce, cyan rim -> lavender blue), nudged bluer (KeyTint; the rock textures are warm
                // and read pink under it), normalised; KeyIntensity. Tuned 2026-11-11 against the user's GW2 screenshots.
                Vector3 sum = Vector3.zero;
                foreach (WorldManifest.EnvLight l in z.Lights)
                    if (l.Color != null) sum += new Vector3((float)l.Color[0], (float)l.Color[1], (float)l.Color[2]) * (float)l.Intensity;
                sum = Vector3.Scale(sum, KeyTint);
                float mx = Mathf.Max(sum.x, Mathf.Max(sum.y, sum.z), 1e-4f);
                key.color = new Color(sum.x / mx, sum.y / mx, sum.z / mx);
                key.intensity = KeyIntensity;
                key.shadows = LightShadows.None;
                key.renderMode = LightRenderMode.ForcePixel;
                key.lightmapBakeType = LightmapBakeType.Realtime;
                if (sun != null) key.cullingMask = sun.cullingMask;
                key.enabled = false;   // the switch turns it on inside
                parts.Add("key light " + ColorUtility.ToHtmlStringRGB(key.color) + " x" + key.intensity.ToString("F2"));
                // the zone volume's profile, now that the light is real
#if CASTLEMIST_PPV2   // 2026-12-19: only with Post Processing installed
                var vol = Object.FindObjectsByType<UnityEngine.Rendering.PostProcessing.PostProcessVolume>(FindObjectsInactive.Include, FindObjectsSortMode.None)
                    .FirstOrDefault(v => v.name == zoneName);
                var prof = vol != null ? vol.sharedProfile : null;
                if (prof != null && prof.TryGetSettings(out UnityEngine.Rendering.PostProcessing.ColorGrading cg))
                {
                    cg.colorFilter.Override(Color.white);
                    cg.postExposure.Override(LitZoneExposure);
                    cg.saturation.Override(LitZoneSaturation);
                    if (prof.TryGetSettings(out UnityEngine.Rendering.PostProcessing.Bloom bl)) bl.intensity.Override(LitZoneBloom);
                    EditorUtility.SetDirty(prof);
                    parts.Add("zone profile for a lit zone");
                }
#endif
            }
            return parts.Count > 0 ? string.Join(", ", parts) : "no zone look (no haze / lights)";
        }

        /// Every renderer and object any area switch in the open scene drives (CellProxies leaves them out).
        public static HashSet<Object> Driven()
        {
            var set = new HashSet<Object>();
            Type at = SceneSetup.FindType("Castlemist.GW2AreaSwitch");
            if (at == null) return set;
            foreach (Component c in Object.FindObjectsByType(at, FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                if (at.GetField("renderers")?.GetValue(c) is Renderer[] rs) foreach (Renderer r in rs) if (r != null) set.Add(r);
                if (at.GetField("objects")?.GetValue(c) is GameObject[] os) foreach (GameObject o in os) if (o != null) set.Add(o);
            }
            return set;
        }
    }
}
