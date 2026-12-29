// GW2Lights (2026-10-25): the map's own lights and its models' effect lights as Unity lights.
//
//   map lights     manifest mapLights (the lght chunk's point and spot lights) under the map root's
//                  "GW2 Map Lights": position map units (the root scales them), range = far x
//                  unityScale, colour as the export reads it. Spot: forward = where it shines, spotAngle =
//                  2 x outerAngle (the half angle, radians), innerSpotAngle likewise.
//                  2026-12-29 (docs/research/gw2-map-lighting.md, "The light maths"): intensity = the export's
//                  strength, and one light per pair of records, in its day state (night on the maps that
//                  start at night: DayNight.NightByDefault). The stored intensity is one below the strength,
//                  so the lights once skipped as "subtractive" are just dim.
//                  An export without strength imports as before: the stored intensity, <= 0 skipped, both
//                  records of a pair kept unless they are the same.
//   model lights   each placed prop's sidecar effectLights (ModelLightData) as a point light at its
//                  bone (else the prop's origin), "GW2 Light <k>" (colour as the sidecar reads it, range
//                  far model units x the prop's scale).
//
// Every light is Baked (1742 in Lion's Arch: realtime would not run in VRChat); a bake (Unity,
// Bakery, VRC Light Volumes, Castlemist > Setup Immersive Lighting) turns them into light.
// Intensities and the falloff are castlemist's choices. Rerunning replaces what it made.
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace Castlemist
{
    public static class GW2Lights
    {
        public const string MapLightsName = "GW2 Map Lights";
        public const string ModelLightPrefix = "GW2 Light ";

        /// Rebuilds "GW2 Map Lights" under @p mapRoot from @p m; returns the lights made.
        public static int MapLights(GameObject mapRoot, WorldManifest m, float unityScale, List<string> warnings)
        {
            Transform old = mapRoot.transform.Find(MapLightsName);
            if (old != null) Object.DestroyImmediate(old.gameObject);
            if (m.MapLights.Count == 0) return 0;
            var parent = new GameObject(MapLightsName);
            parent.transform.SetParent(mapRoot.transform, false);
            int made = 0, subtractive = 0, zero = 0, twins = 0, outside = 0;
            Dictionary<int, string> names = Names(m);
            double[] bounds = MapBounds(m);
            for (int idx = 0; idx < m.MapLights.Count; ++idx)
            {
                WorldManifest.MapLight l = m.MapLights[idx];
                if (!names.TryGetValue(idx, out string name))
                {
                    if (m.HasLightStrength) continue;
                    if (l.Intensity < 0) ++subtractive;
                    else if (!(l.Intensity > 0) || l.Far <= 0) ++zero;
                    else ++twins;
                    continue;
                }
                if (OutOfBounds(l, bounds)) { ++outside; continue; }   // keeps its name: the numbering (layers) is unchanged
                var go = new GameObject(name);
                go.transform.SetParent(LayerParent(parent.transform, l.Layers), false);
                go.transform.localPosition = new Vector3((float)l.Unity[0], (float)l.Unity[1], (float)l.Unity[2]);
                var light = go.AddComponent<Light>();
                light.type = l.Spot ? LightType.Spot : LightType.Point;
                if (l.Spot && l.UnityDirection != null)
                {
                    var d = new Vector3((float)l.UnityDirection[0], (float)l.UnityDirection[1], (float)l.UnityDirection[2]);
                    if (d.sqrMagnitude > 1e-8f) go.transform.rotation = Quaternion.LookRotation(d.normalized);
                    light.spotAngle = Mathf.Clamp((float)l.OuterAngle * 2f * Mathf.Rad2Deg, 1f, 179f);
                    light.innerSpotAngle = Mathf.Clamp((float)l.InnerAngle * 2f * Mathf.Rad2Deg, 0f, light.spotAngle);
                }
                Setup(light, new Color((float)l.Color[0], (float)l.Color[1], (float)l.Color[2]), (float)(l.Strength ?? l.Intensity), (float)l.Far * unityScale);
                ++made;
            }
            if (subtractive > 0)
                warnings.Add("lights: " + subtractive + " subtractive map light(s) skipped (negative intensity: no Unity counterpart)");
            if (twins > 0) warnings.Add("lights: " + twins + " map light(s) stored twice in the map file: placed once");
            if (zero > 0) warnings.Add("lights: " + zero + " map light(s) with zero intensity or reach skipped");
            if (outside > 0) warnings.Add("lights: " + outside + " map light(s) whose reach ends before the map's cells skipped");
            return made;
        }

        /// WP10 (2026-11-20): the map's cells in map-root-local Unity space (the MapLight.Unity frame): x0, z0, x1, z1; null without
        /// cell rects. Syntri stores 2 lights far outside its map (its light streamer grid was 239 x 820 cells because of them).
        public static double[] MapBounds(WorldManifest m)
        {
            double x0 = double.MaxValue, z0 = double.MaxValue, x1 = double.MinValue, z1 = double.MinValue;
            foreach (WorldManifest.CellEntry c in m.Cells)
            {
                if (c.Rect == null) continue;
                foreach (double[] corner in new[] { new[] { c.Rect[0], c.Rect[1], 0.0 }, new[] { c.Rect[2], c.Rect[3], 0.0 } })
                {
                    double[] u = m.MapToUnity(corner);
                    x0 = System.Math.Min(x0, u[0]); x1 = System.Math.Max(x1, u[0]); z0 = System.Math.Min(z0, u[2]); z1 = System.Math.Max(z1, u[2]);
                }
            }
            return x1 > x0 ? new[] { x0, z0, x1, z1 } : null;
        }

        /// True when @p l's reach (its far distance) ends before the map's cells.
        public static bool OutOfBounds(WorldManifest.MapLight l, double[] b)
        {
            if (b == null || l.Unity == null) return false;
            double x = l.Unity[0], z = l.Unity[2], r = System.Math.Max(l.Far, 0);
            return x < b[0] - r || x > b[2] + r || z < b[1] - r || z > b[3] + r;
        }

        /// The name MapLights gives each manifest light it places, by its index in m.MapLights: "Point <k>" / "Spot <k>", k
        /// counting the lights placed. An export with strengths: the lights that shine (WorldManifest.ShiningLights). Before that
        /// one, skipped: subtractive / zero lights, and twins (2026-10-27: Mad King's Labyrinth's lght
        /// stores every light twice; each of its 108 groups is two lights identical in every field). WP10 (2026-11-20): the
        /// one numbering; MapLayers replayed it without the twin skip, so on a map with twins every layered light after the
        /// first twin was looked up under the wrong name (Lowland Shore: 8 layer lights in the wrong group).
        public static Dictionary<int, string> Names(WorldManifest m)
        {
            var names = new Dictionary<int, string>();
            if (m.HasLightStrength)
            {
                foreach (int i in m.ShiningLights(DayNight.NightByDefault.Contains(m.MapFileId))) names[i] = LightName(m.MapLights[i], names.Count);
                return names;
            }
            var seen = new HashSet<string>();
            int made = 0;
            for (int idx = 0; idx < m.MapLights.Count; ++idx)
            {
                WorldManifest.MapLight l = m.MapLights[idx];
                if (!(l.Intensity > 0) || l.Far <= 0) continue;
                if (!seen.Add(TwinKey(l))) continue;
                names[idx] = LightName(l, made++);
            }
            return names;
        }

        static string TwinKey(WorldManifest.MapLight l)
        {
            string V(double[] v) { return v == null ? "-" : string.Join(",", System.Array.ConvertAll(v, x => x.ToString("R"))); }
            return V(l.Unity) + "|" + V(l.Color) + "|" + l.Intensity.ToString("R") + "|" + l.Far.ToString("R") + "|" + l.Spot + "|" + V(l.UnityDirection) +
                   "|" + (l.Layers == null ? "-" : string.Join(",", l.Layers));
        }

        /// 2026-11-11: the decorations' effect lights on every homestead layer already in the open scene (layers
        /// imported before ImportLayer had a lights step). The layer's export folder is found by its homestead.json
        /// name. Returns a one-line report. Safe to run again (ModelLights replaces).
        [MenuItem("Castlemist/Homestead Decoration Lights (in place)")]
        static void LayerLightsMenu() { Debug.Log("CASTLEMIST " + HomesteadLayerLights()); }

        public static string HomesteadLayerLights()
        {
            var parts = new List<string>();
            var folderOf = new Dictionary<string, string>();
            foreach (string f in AssetDatabase.GetSubFolders("Assets/Castlemist_Exports"))
            {
                string hj = f + "/homestead.json";
                if (!File.Exists(hj)) continue;
                if (MiniJson.Parse(File.ReadAllText(hj)) is Dictionary<string, object> d && d.TryGetValue("name", out object n) && n is string ns)
                    folderOf[HomesteadLayers.Prefix + ns] = f;
            }
            var layers = Object.FindObjectsByType<Transform>(FindObjectsInactive.Include, FindObjectsSortMode.None)
                .Where(t => t.name.StartsWith(HomesteadLayers.Prefix, System.StringComparison.Ordinal) && t.parent != null).ToList();   // before ModelLights destroys old lights
            foreach (Transform layer in layers)
            {
                if (layer == null || !layer.name.StartsWith(HomesteadLayers.Prefix, System.StringComparison.Ordinal) || layer.parent == null) continue;
                if (!folderOf.TryGetValue(layer.name, out string root) || !File.Exists(root + "/manifest.json")) { parts.Add(layer.name + ": no export folder"); continue; }
                WorldManifest m = WorldManifest.Parse(File.ReadAllText(root + "/manifest.json"));
                int made = 0;
                foreach (WorldManifest.CellEntry c in m.Cells)
                {
                    Transform props = layer.Find("Cell_" + c.Id + "/Props");
                    if (props == null) continue;
                    foreach (WorldManifest.InstanceEntry i in c.Instances)
                    {
                        if (i.Model < 0 || i.Model >= m.Models.Count) continue;
                        WorldManifest.ModelEntry e = m.Models[i.Model];
                        if (e.Materials == null) continue;
                        Transform inst = props.Find(e.FileId + "_" + i.Prop);
                        if (inst == null) continue;
                        string dir = Path.GetDirectoryName(root + "/" + e.Materials).Replace(Path.DirectorySeparatorChar, (char)47);
                        made += ModelLights(inst.gameObject, ParticleEffects.SidecarFor(dir, e.AssetId));
                    }
                }
                parts.Add(layer.name.Substring(HomesteadLayers.Prefix.Length) + " " + made);
            }
            UnityEditor.SceneManagement.EditorSceneManager.MarkSceneDirty(UnityEditor.SceneManagement.EditorSceneManager.GetActiveScene());
            return "homestead decoration lights: " + string.Join(", ", parts);
        }

        /// Adds @p inst's effect lights from its particle sidecar at their bones (replacing earlier
        /// ones); returns the lights made.
        public static int ModelLights(GameObject inst, string sidecar)
        {
            foreach (Light old in inst.GetComponentsInChildren<Light>(true))
                if (old.name.StartsWith(ModelLightPrefix, System.StringComparison.Ordinal)) Object.DestroyImmediate(old.gameObject);
            if (sidecar == null || !File.Exists(sidecar)) return 0;
            var doc = MiniJson.Parse(File.ReadAllText(sidecar)) as Dictionary<string, object>;
            if (doc == null || !(doc.TryGetValue("effectLights", out object lo) && lo is List<object> lights)) return 0;
            var bones = new Dictionary<string, Transform>();
            foreach (Transform t in inst.GetComponentsInChildren<Transform>(true))
                if (!bones.ContainsKey(t.name)) bones[t.name] = t;
            int made = 0;
            foreach (object o in lights)
            {
                var e = o as Dictionary<string, object>;
                if (e == null) continue;
                Transform at = inst.transform;
                if (e.TryGetValue("bone", out object b) && b is string bn && bones.TryGetValue(bn, out Transform bt)) at = bt;
                var go = new GameObject(ModelLightPrefix + made);
                go.transform.SetParent(at, false);
                var c = e.TryGetValue("color", out object co) && co is List<object> cl && cl.Count == 3 ? new Color(F(cl[0]), F(cl[1]), F(cl[2])) : Color.white;
                float far = e.TryGetValue("farDistance", out object fo) ? F(fo) : 1f;
                float intensity = e.TryGetValue("intensity", out object io) ? F(io) : 1f;
                if (!(intensity > 0)) { Object.DestroyImmediate(go); continue; }
                Setup(go.AddComponent<Light>(), c, intensity, far * inst.transform.lossyScale.x);
                ++made;
            }
            return made;
        }

        /// The name a map light gets: "Point <k>" / "Spot <k>", k counting the lights made (MapLights' order).
        public static string LightName(WorldManifest.MapLight l, int made) { return (l.Spot ? "Spot " : "Point ") + made; }

        /// The layer ids that are layers (below 1024; larger values have bit 31 set or are flags), sorted.
        public static long[] RealLayers(long[] layers)
        {
            if (layers == null) return new long[0];
            var r = new List<long>();
            foreach (long id in layers) if (id >= 0 && id < 1024 && !r.Contains(id)) r.Add(id);
            r.Sort();
            return r.ToArray();
        }

        /// 2026-10-26: a light on map layers goes under "GW2 Map Lights/Layer <a>+<b>" (made on demand), which
        /// MapLayers switches with the layer: its point light volume streams under it, never past it.
        public static Transform LayerParent(Transform group, long[] layers)
        {
            long[] ids = RealLayers(layers);
            if (ids.Length == 0) return group;
            string name = "Layer " + string.Join("+", ids);
            Transform t = group.Find(name);
            if (t != null) return t;
            var go = new GameObject(name);
            go.transform.SetParent(group, false);
            return go.transform;
        }

        static void Setup(Light light, Color c, float intensity, float range)
        {
            light.color = c;
            light.intensity = intensity;
            light.range = Mathf.Max(range, 0.01f);
            light.lightmapBakeType = LightmapBakeType.Baked;
            light.shadows = LightShadows.None;   // GW2's map and model lights cast no shadows (GW2LightingLook)
            light.renderMode = LightRenderMode.ForceVertex;
            GameObjectUtility.SetStaticEditorFlags(light.gameObject, StaticEditorFlags.ContributeGI);
        }

        static float F(object o) { return o is double d ? (float)d : o is long l ? l : 0f; }
    }
}
