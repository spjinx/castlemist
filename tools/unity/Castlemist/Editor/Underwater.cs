// castlemist world: the underwater look (2026-11-11, the user: "under the water ... it's blue so you can see the
// leviathans under it"). Castlemist > Underwater Look (in place): a copy of the map's "GW2 Haze" cube named
// "GW2 Underwater Haze" (off) with its own material: distance fog toward the map's water colours (manifest water
// .shallow near, .deep far), the sky fogged too, no height haze, half-way at HalfMetres; and "GW2 Underwater"
// (Runtime/GW2Underwater) under the environment root, switching it on while the local head is below the water
// plane. UNPROVEN: GW2's own underwater fog values are not read (castlemist's choice from the water colours).
// WP09 (2026-11-20): an import step too (WorldImporter "underwater"), and the switch also tests the map's water volumes
// (manifest water.data.volumes, as world-space prisms), so raised lakes and rivers count; a map without a sea plane
// still gets it when it has volumes.
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static class Underwater
    {
        public const float HalfMetres = 30f;      // the fog is half way at this distance (75 % at twice it)
        public const float NearBoost = 0.45f;     // near colour = shallow x this
        public const float FarBoost = 1.6f;       // far colour = deep x this (GW2's deep is near black)
        public const string HazeName = "GW2 Underwater Haze", SwitchName = "GW2 Underwater";

        [MenuItem("Castlemist/Underwater Look (in place)")]
        static void Menu() { Debug.Log("CASTLEMIST " + Apply()); }

        public static string Apply()
        {
            var scene = EditorSceneManager.GetActiveScene();
            string root = Path.GetDirectoryName(scene.path)?.Replace('\\', '/');
            if (string.IsNullOrEmpty(root) || !File.Exists(root + "/manifest.json")) return "underwater: the open scene is not in a castlemist export folder";
            var m = WorldManifest.Parse(File.ReadAllText(root + "/manifest.json"));
            GameObject mapRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            return Apply(root, m, mapRoot);
        }

        /// The import step and the menu: @p mapRoot places the volumes (map space -> world); null = the sea plane only.
        public static string Apply(string root, WorldManifest m, GameObject mapRoot)
        {
            var scene = EditorSceneManager.GetActiveScene();
            var all = Object.FindObjectsByType<Transform>(FindObjectsInactive.Include, FindObjectsSortMode.None);
            Transform haze = all.FirstOrDefault(t => t.name == "GW2 Haze" && t.GetComponent<MeshRenderer>() != null);
            Transform water = all.FirstOrDefault(t => t.name == "GW2 Water Plane");
            GameObject env = ImmersiveLighting.EnvRoot();
            if (m.Water == null || m.Water.Shallow == null || m.Water.Deep == null) return "underwater: the manifest has no water colours";
            int vols = mapRoot != null ? m.Water.Volumes.Count(v => v.Points != null && v.Points.Length >= 6) : 0;
            if (haze == null || env == null || (water == null && vols == 0))
                return "underwater: needs the map's GW2 Haze, the environment root and a GW2 Water Plane or water volumes (haze " + (haze != null) +
                       ", env " + (env != null) + ", plane " + (water != null) + ", volumes " + vols + ")";

            var made = new List<string>();
            if (!Demolishables.EnsurePrograms(made)) return "underwater: UdonSharp is not in this project";
            if (made.Count > 0) return "underwater: UdonSharp program assets made: run again once UdonSharp has compiled";
            System.Type uw = SceneSetup.FindType("Castlemist.GW2Underwater");
            if (uw == null) return "underwater: GW2Underwater is not compiled yet (run again)";

            Material src = haze.GetComponent<MeshRenderer>().sharedMaterial;
            string path = root + "/GW2_" + m.MapFileId + "_UnderwaterHaze.mat";
            var mat = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (mat == null) { mat = new Material(src) { name = "GW2_" + m.MapFileId + "_UnderwaterHaze" }; AssetDatabase.CreateAsset(mat, path); }
            else mat.CopyPropertiesFromMaterial(src);
            Color sh = new Color((float)m.Water.Shallow[0], (float)m.Water.Shallow[1], (float)m.Water.Shallow[2]);
            Color dp = new Color((float)m.Water.Deep[0], (float)m.Water.Deep[1], (float)m.Water.Deep[2]);
            Color near = sh * NearBoost; near.a = 1f;
            Color far = dp * FarBoost; far.a = 1f;
            mat.SetColor("_HazeNear", near);
            mat.SetColor("_HazeFar", far);
            mat.SetColor("_HazeHeight", new Color(0, 0, 0, 0));
            float us = Mathf.Max(mat.GetFloat("_UnityScale"), 1e-6f);
            mat.SetVector("_DistRange", new Vector4(0f, HalfMetres / us, 0, 0));
            mat.SetFloat("_DepthCue", 0f);
            mat.SetFloat("_ApplySkybox", 1f);
            mat.renderQueue = src.renderQueue + 1;
            EditorUtility.SetDirty(mat);

            Transform old = haze.parent != null ? haze.parent.Find(HazeName) : null;
            if (old != null) Object.DestroyImmediate(old.gameObject);
            GameObject copy = Object.Instantiate(haze.gameObject, haze.parent);
            copy.name = HazeName;
            copy.GetComponent<MeshRenderer>().sharedMaterial = mat;
            copy.SetActive(false);

            Transform oldSw = env.transform.Find(SwitchName);
            if (oldSw != null) Object.DestroyImmediate(oldSw.gameObject);
            var go = new GameObject(SwitchName);
            go.transform.SetParent(env.transform, false);
            Component c = SceneSetup.AddUdonAware(go, uw);
            SceneSetup.SetField(c, "useWaterHeight", water != null);
            SceneSetup.SetField(c, "waterHeight", water != null ? water.position.y : 0f);
            SceneSetup.SetField(c, "onUnderwater", new[] { copy });
            string vnote = vols > 0 ? Volumes(c, m, mapRoot.transform) : "no water volumes";
            SceneSetup.CopyProxyToUdon(c);
            EditorSceneManager.MarkSceneDirty(scene);
            return "underwater: haze toward the water colours (half way at " + HalfMetres + " m, sky included) " +
                   (water != null ? "below y " + water.position.y.ToString("F1") : "(no sea plane)") + "; " + vnote;
        }

        /// The volumes as world prisms on the switch: map (x, y, z down) -> the map root's local (x, -z, y) -> world.
        static string Volumes(Component c, WorldManifest m, Transform mapRoot)
        {
            var xs = new List<float>(); var zs = new List<float>(); var start = new List<int>(); var count = new List<int>();
            var top = new List<float>(); var bottom = new List<float>();
            var minX = new List<float>(); var maxX = new List<float>(); var minZ = new List<float>(); var maxZ = new List<float>();
            float lowest = float.MaxValue, highest = float.MinValue;
            foreach (WorldManifest.WaterVolume v in m.Water.Volumes)
            {
                if (v.Points == null || v.Points.Length < 6) continue;
                int s = xs.Count;
                float x0 = float.MaxValue, x1 = float.MinValue, z0 = float.MaxValue, z1 = float.MinValue;
                for (int k = 0; k + 1 < v.Points.Length; k += 2)
                {
                    Vector3 w = mapRoot.TransformPoint(new Vector3((float)v.Points[k], -(float)v.Top, (float)v.Points[k + 1]));
                    xs.Add(w.x); zs.Add(w.z);
                    x0 = Mathf.Min(x0, w.x); x1 = Mathf.Max(x1, w.x); z0 = Mathf.Min(z0, w.z); z1 = Mathf.Max(z1, w.z);
                }
                start.Add(s); count.Add(xs.Count - s);
                float yt = mapRoot.TransformPoint(new Vector3(0, -(float)v.Top, 0)).y, yb = mapRoot.TransformPoint(new Vector3(0, -(float)v.Bottom, 0)).y;
                top.Add(Mathf.Max(yt, yb)); bottom.Add(Mathf.Min(yt, yb));
                minX.Add(x0); maxX.Add(x1); minZ.Add(z0); maxZ.Add(z1);
                lowest = Mathf.Min(lowest, Mathf.Min(yt, yb)); highest = Mathf.Max(highest, Mathf.Max(yt, yb));
            }
            SceneSetup.SetField(c, "volX", xs.ToArray()); SceneSetup.SetField(c, "volZ", zs.ToArray());
            SceneSetup.SetField(c, "volStart", start.ToArray()); SceneSetup.SetField(c, "volCount", count.ToArray());
            SceneSetup.SetField(c, "volTop", top.ToArray()); SceneSetup.SetField(c, "volBottom", bottom.ToArray());
            SceneSetup.SetField(c, "volMinX", minX.ToArray()); SceneSetup.SetField(c, "volMaxX", maxX.ToArray());
            SceneSetup.SetField(c, "volMinZ", minZ.ToArray()); SceneSetup.SetField(c, "volMaxZ", maxZ.ToArray());
            return start.Count + " water volume(s) as prisms, y " + lowest.ToString("F1") + " .. " + highest.ToString("F1") + " (UNPROVEN as GW2's swim volumes)";
        }
    }
}
