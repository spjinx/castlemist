// castlemist: RED_SIM's rain, snow and fog in an imported map, when the project has them. The user's own prefabs are
// placed, never copied, and connected to Castlemist's weather controls (Runtime/GW2Weather) and to RED_SIM's Weather
// Controller, which changes the weather by itself. All under one root object, "GW2 Weather":
//   Rain, Medium Snowfall, Volumetric Fog, Weather Controller   the prefabs, as large as the map
//   GW2 Weather Control   the script a menu or button talks to (needs the VRChat Worlds SDK)
//   Rain Blockers         unseen copies of the water for the rain's surface capture, so drops land on the water, not under it
// Nothing here needs RED_SIM's code to compile: prefabs are looked up by GUID, then by name, components by type name.
// Safe to run again: only what is missing is added and only empty links are filled. What is there keeps its settings.
// Delete "GW2 Weather" to take it all out.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static class RedSimWeather
    {
        public const string RootName = "GW2 Weather", ControlName = "GW2 Weather Control", BlockersName = "Rain Blockers", BlockerPrefix = "Water ";
        /// The snow and fog boxes reach at least from here to there (metres above sea level), as in the scene the settings come from.
        const float Low = -180f, High = 580f, AboveTop = 200f;

        sealed class Part
        {
            public string Name, Guid, Folder, Component;
        }
        const string Again = "; UdonSharp is still compiling: click Castlemist > Weather: RedSim Rain and Snow (in place) again when it is done";
        static bool compiling;
        static readonly Part Rain = new Part { Name = "Rain", Guid = "b8e97f6a91b94956bf90677868214646", Folder = "GPU Rain", Component = "RainParticleManager" };
        static readonly Part Snow = new Part { Name = "Medium Snowfall", Guid = "a721d6aa419d1eb48b1cbd680c7179d1", Folder = "Snow Particles", Component = "GPUParticleVolumes.ParticleVolumeManager" };
        static readonly Part Fog = new Part { Name = "Volumetric Fog", Guid = "09886a25948b6314183ad7298a5c2c20", Folder = "VRCLV Fog", Component = "VolumetricFogManager" };
        static readonly Part Auto = new Part { Name = "Weather Controller", Guid = "247daad9971510d4397620fac035eba6", Folder = "GPU Rain", Component = "WeatherController" };

        /// RED_SIM's rain or snow is in this project.
        public static bool Found() { return Prefab(Rain) != null || Prefab(Snow) != null; }

        static GameObject Prefab(Part p)
        {
            var at = AssetDatabase.LoadAssetAtPath<GameObject>(AssetDatabase.GUIDToAssetPath(p.Guid));
            if (at != null) return at;
            string path = AssetDatabase.FindAssets(p.Name + " t:Prefab").Select(AssetDatabase.GUIDToAssetPath)
                .Where(x => System.IO.Path.GetFileNameWithoutExtension(x) == p.Name && x.Contains("/" + p.Folder + "/") && !x.Contains("/Avatars/"))
                .OrderBy(x => x, StringComparer.Ordinal).FirstOrDefault();
            return path != null ? AssetDatabase.LoadAssetAtPath<GameObject>(path) : null;
        }

        [MenuItem("Castlemist/Weather: RedSim Rain and Snow (in place)", true)]
        static bool CanUse() { return Found(); }
        [MenuItem("Castlemist/Weather: RedSim Rain and Snow (in place)")]
        static void Menu() { Debug.Log("CASTLEMIST " + Apply()); }

        /// Adds what is missing to the open scene; one line of what was done.
        public static string Apply()
        {
            if (!Found()) return "weather: RED_SIM's GPU Rain and Snow Particles are not in this project";
            Scene scene = EditorSceneManager.GetActiveScene();
            Bounds area;
            if (!Area(scene, out area)) return "weather: no imported map in the open scene";
            GameObject root = scene.GetRootGameObjects().FirstOrDefault(g => g.name == RootName);
            if (root == null) { root = new GameObject(RootName); SceneManager.MoveGameObjectToScene(root, scene); }
            var done = new List<string>();
            compiling = false;

            Component rain = Place(scene, root, Rain, done, null);
            Component fog = Place(scene, root, Fog, done, c => SetFog(c, area));
            Component snow = Place(scene, root, Snow, done, c => SetSnow(c, area));
            Component auto = rain != null || fog != null ? Place(scene, root, Auto, done, null) : null;
            if (auto != null)
            {
                Link(auto, "rainManager", rain);
                Link(auto, "fogManager", fog);
                Store(auto);
            }
            int waters = Blockers(scene, root);
            if (waters > 0) done.Add(waters + " water blocker(s)");
            string control = Control(root, rain, fog, snow, auto);
            EditorSceneManager.MarkSceneDirty(scene);
            return "weather: " + (done.Count > 0 ? "added " + string.Join(", ", done) : "everything was there") + control + (compiling ? Again : "");
        }

        /// The map's ground and props, or all Unity Terrains of a scene that is not an import.
        static bool Area(Scene scene, out Bounds area)
        {
            var parts = new List<Bounds>();
            foreach (GameObject map in MapRoots.All(scene))
            {
                foreach (Terrain t in map.GetComponentsInChildren<Terrain>(true)) parts.Add(new Bounds(t.transform.position + t.terrainData.size * 0.5f, t.terrainData.size));
                if (!map.name.StartsWith("GW2_", StringComparison.Ordinal)) continue;
                foreach (Transform cell in map.transform)
                    if (cell.name.StartsWith("Cell_", StringComparison.Ordinal))
                        foreach (MeshRenderer r in cell.GetComponentsInChildren<MeshRenderer>()) if (r.bounds.size.magnitude < 4000f) parts.Add(r.bounds);
            }
            area = parts.Count > 0 ? parts[0] : new Bounds();
            foreach (Bounds b in parts) area.Encapsulate(b);
            return parts.Count > 0;
        }

        /// The box the snow and the fog fill: the map's width and length, and the air above it.
        public static Bounds Box(Bounds area)
        {
            float low = Mathf.Min(Low, area.min.y), high = Mathf.Max(High, area.max.y + AboveTop);
            return new Bounds(new Vector3(area.center.x, (low + high) * 0.5f, area.center.z), new Vector3(area.size.x, high - low, area.size.z));
        }

        /// The scene's own one when it has it, else the prefab, set up by @p setup; null when the project lacks it.
        static Component Place(Scene scene, GameObject root, Part p, List<string> done, Action<Component> setup)
        {
            Type t = SceneSetup.FindType(p.Component);
            if (t == null) return null;
            Component there = scene.GetRootGameObjects().SelectMany(g => g.GetComponentsInChildren(t, true)).FirstOrDefault(c0 => p != Snow || IsSnow(c0));
            if (there != null) return there;
            GameObject prefab = Prefab(p);
            if (prefab == null) return null;
            var go = (GameObject)PrefabUtility.InstantiatePrefab(prefab, scene);
            go.transform.SetParent(root.transform, false);
            go.transform.localPosition = Vector3.zero;
            go.transform.localRotation = Quaternion.identity;
            Component c = go.GetComponentInChildren(t, true);
            if (c == null) { Object.DestroyImmediate(go); return null; }
            if (setup != null) { setup(c); Store(c); }
            done.Add(p.Name);
            return c;
        }

        /// Particle volumes draw other things too (leaves, dust): only a snow one counts.
        static bool IsSnow(Component c)
        {
            return c.name.IndexOf("snow", StringComparison.OrdinalIgnoreCase) >= 0 ||
                   PrefabUtility.GetPrefabAssetPathOfNearestInstanceRoot(c.gameObject).Contains("/" + Snow.Folder + "/");
        }

        static void SetSnow(Component c, Bounds area)
        {
            Bounds box = Box(area);
            var inside = c.GetType().GetField("ParticleVolumesIncluders")?.GetValue(c) as Transform[];
            if (inside != null && inside.Length > 0 && inside[0] != null) { inside[0].position = box.center; inside[0].localScale = box.size; }
            c.GetType().GetMethod("UpdateVolumes", Type.EmptyTypes)?.Invoke(c, null);
            var r = c.GetComponent<MeshRenderer>();   // no snow until someone asks for it
            if (r != null) r.enabled = false;
        }

        static void SetFog(Component c, Bounds area)
        {
            Bounds box = Box(area);
            Transform cube = c.transform;
            cube.position = box.center;
            cube.localScale = box.size;
            // the helper light and camera below the box keep their own size
            foreach (Transform child in cube) child.localScale = new Vector3(1f / box.size.x, 1f / box.size.y, 1f / box.size.z);
            // The look of a finished map: thin fog that is thickest near the sea and gone 460 m up.
            Set(c, "Atmosphere", true); Set(c, "AtmosphereLayers", 1); Set(c, "AtmosphereFalloff", 1f);
            Set(c, "BottomColor", new Color(0.3936f, 0.4646f, 0.5755f)); Set(c, "BottomDensity", 0.00937f);
            Set(c, "BetweenHeight", 12f); Set(c, "BetweenFade", 40f);
            Set(c, "TopColor", new Color(0.2648f, 0.3337f, 0.4717f)); Set(c, "TopDensity", 0.0055f);
            Set(c, "TopHeight", 260f); Set(c, "TopFade", 200f);
            Set(c, "NoiseTiling", new Vector3(0.08f, 0.08f, 0.08f)); Set(c, "NoiseScrolling", new Vector3(0.01f, 0.02f, 0f));
            Set(c, "UnityLights", false); Set(c, "LightRenderDistance", 40f);
        }

        static void Set(Component c, string field, object value)
        {
            FieldInfo f = c.GetType().GetField(field, BindingFlags.Public | BindingFlags.Instance);
            if (f != null && f.FieldType == value.GetType()) f.SetValue(c, value);   // another version may lack it
        }

        /// Fills an empty link.
        static void Link(Component c, string field, Object value)
        {
            FieldInfo f = c.GetType().GetField(field, BindingFlags.Public | BindingFlags.Instance);
            if (f == null || value == null || (f.GetValue(c) as Object) != null) return;
            if (!f.FieldType.IsInstanceOfType(value)) value = Backing(value as Component);   // some links go to the Udon behind the script
            if (value != null && f.FieldType.IsInstanceOfType(value)) f.SetValue(c, value);
        }

        /// Keeps a changed component: as a prefab override, and in the Udon program behind it.
        static void Store(Component c)
        {
            EditorUtility.SetDirty(c);
            PrefabUtility.RecordPrefabInstancePropertyModifications(c);
            Type usb = SceneSetup.FindType("UdonSharp.UdonSharpBehaviour");
            if (usb == null || !usb.IsInstanceOfType(c)) return;
            try { SceneSetup.CopyProxyToUdon(c); }
            catch (TargetInvocationException) { compiling = true; return; }   // its Udon program is not there yet
            Component u = Backing(c);
            if (u == null) return;
            EditorUtility.SetDirty(u);
            PrefabUtility.RecordPrefabInstancePropertyModifications(u);
        }

        static Component Backing(Component proxy)
        {
            Type u = SceneSetup.FindType("UdonSharpEditor.UdonSharpEditorUtility");
            MethodInfo m = u?.GetMethods(BindingFlags.Public | BindingFlags.Static).FirstOrDefault(x => x.Name == "GetBackingUdonBehaviour" && x.GetParameters().Length == 1);
            return m != null && proxy != null ? m.Invoke(null, new object[] { proxy }) as Component : null;
        }

        /// GW2Weather, linked to the parts; a note for the result line.
        static string Control(GameObject root, Component rain, Component fog, Component snow, Component auto)
        {
            Type t = SceneSetup.FindType("Castlemist.GW2Weather");
            if (t == null) return "; no weather controls (they need the VRChat Worlds SDK)";
            var notes = new List<string>();
            if (!Demolishables.EnsurePrograms(notes, "GW2Weather")) return "; no weather controls (they need UdonSharp)";
            if (!Demolishables.ProgramCompiled("GW2Weather")) { compiling = true; return ""; }
            Component c = root.scene.GetRootGameObjects().SelectMany(g => g.GetComponentsInChildren(t, true)).FirstOrDefault();
            bool made = c == null;
            if (made)
            {
                var go = new GameObject(ControlName);
                go.transform.SetParent(root.transform, false);
                c = SceneSetup.AddUdonAware(go, t);
            }
            Link(c, "rainManager", rain);
            Link(c, "fogManager", fog);
            Link(c, "autoWeather", auto != null ? auto.gameObject : null);
            Link(c, "snowRenderer", snow != null ? snow.GetComponent<MeshRenderer>() : null);
            Link(c, "permissions", Demolishables.FindPermissions());
            if (made) SceneSetup.SetField(c, "autoDrivesFog", auto != null && fog != null);
            Store(c);
            return made ? ", " + ControlName : "";
        }

        /// One unseen copy of each water for the rain's surface capture; how many were added. A copy whose water got a new
        /// mesh or place follows it.
        static int Blockers(Scene scene, GameObject root)
        {
            Shader shader = Shader.Find("Castlemist/GW2 Rain Blocker");
            if (shader == null) return 0;
            var waters = new List<MeshRenderer>();
            foreach (GameObject map in MapRoots.All(scene))
                if (map.name.StartsWith("GW2_", StringComparison.Ordinal))
                    foreach (Transform w in map.transform)
                        if (w.name == GW2Water.PlaneName || w.name.StartsWith(GW2Water.SurfacePrefix, StringComparison.Ordinal) || w.name.StartsWith(GW2Rivers.Prefix, StringComparison.Ordinal))
                        {
                            var r = w.GetComponent<MeshRenderer>();
                            if (r != null && w.GetComponent<MeshFilter>()?.sharedMesh != null) waters.Add(r);
                        }
            if (waters.Count == 0) return 0;
            Transform all = root.transform.Find(BlockersName);
            if (all == null) { all = new GameObject(BlockersName).transform; all.SetParent(root.transform, false); }
            Material mat = all.GetComponentsInChildren<MeshRenderer>(true).Select(r => r.sharedMaterial).FirstOrDefault(m => m != null && m.shader == shader);
            if (mat == null) mat = new Material(shader) { name = "GW2 Rain Blocker" };   // kept in the scene
            int added = 0;
            foreach (MeshRenderer w in waters)
            {
                string name = BlockerPrefix + w.name;
                Transform b = all.Find(name);
                if (b == null)
                {
                    b = new GameObject(name, typeof(MeshFilter), typeof(MeshRenderer)).transform;
                    b.SetParent(all, false);
                    var r = b.GetComponent<MeshRenderer>();
                    r.sharedMaterial = mat;
                    r.shadowCastingMode = ShadowCastingMode.Off;
                    r.receiveShadows = false;
                    r.lightProbeUsage = LightProbeUsage.Off;
                    r.reflectionProbeUsage = ReflectionProbeUsage.Off;
                    ++added;
                }
                b.SetPositionAndRotation(w.transform.position, w.transform.rotation);
                b.localScale = w.transform.lossyScale;
                b.GetComponent<MeshFilter>().sharedMesh = w.GetComponent<MeshFilter>().sharedMesh;
            }
            return added;
        }
    }
}
