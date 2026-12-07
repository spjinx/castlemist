// castlemist world: a shadow distance in VRChat (2026-11-11, the user: "shadows should cut off at the earliest that
// you can make them while still looking okay for nearby objects"). Castlemist > Shadow Distance (in place) files every
// shadow-casting renderer of the map roots (GW2_<id>, the homestead group; terrain left out) by Tile m XZ tile on its
// bounds' centre and puts Runtime/GW2ShadowDistance on "GW2 Shadow Distance" under the environment root: tiles
// farther than Distance from the local player stop casting. Run it again after anything that changes renderers
// (merges, proxies, homestead layers).
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static class ShadowDistance
    {
        public const float Tile = 32f;
        public const float Distance = 30f;
        const string ObjectName = "GW2 Shadow Distance";

        [MenuItem("Castlemist/Shadow Distance (in place)")]
        static void Menu() { Debug.Log("CASTLEMIST " + Apply(Distance)); }

        public static string Apply(float distance)
        {
            var scene = EditorSceneManager.GetActiveScene();
            GameObject env = ImmersiveLighting.EnvRoot();
            if (env == null) return "shadow distance: no environment root";
            var made = new List<string>();
            if (!Demolishables.EnsurePrograms(made)) return "shadow distance: UdonSharp is not in this project";
            if (made.Count > 0) return "shadow distance: UdonSharp program assets made: run again once UdonSharp has compiled";
            System.Type t = SceneSetup.FindType("Castlemist.GW2ShadowDistance");
            if (t == null) return "shadow distance: GW2ShadowDistance is not compiled yet (run again)";

            var roots = scene.GetRootGameObjects().Where(g => (g.name.StartsWith("GW2_") && g.name.Substring(4).All(char.IsDigit)) || g.name == HomesteadLayers.GroupName);
            var tiles = new Dictionary<Vector2Int, List<Renderer>>();
            var rect = new Dictionary<Vector2Int, Rect>();
            foreach (GameObject root in roots)
                foreach (Renderer r in root.GetComponentsInChildren<Renderer>(true))
                {
                    if (!(r is MeshRenderer || r is SkinnedMeshRenderer) || r.shadowCastingMode == ShadowCastingMode.Off) continue;
                    if (r.GetComponentInParent<Terrain>() != null) continue;
                    Bounds b = r.bounds;
                    var k = new Vector2Int(Mathf.FloorToInt(b.center.x / Tile), Mathf.FloorToInt(b.center.z / Tile));
                    if (!tiles.TryGetValue(k, out var l)) { tiles[k] = l = new List<Renderer>(); rect[k] = Rect.MinMaxRect(b.min.x, b.min.z, b.max.x, b.max.z); }
                    l.Add(r);
                    Rect q = rect[k];
                    rect[k] = Rect.MinMaxRect(Mathf.Min(q.xMin, b.min.x), Mathf.Min(q.yMin, b.min.z), Mathf.Max(q.xMax, b.max.x), Mathf.Max(q.yMax, b.max.z));
                }
            var mins = new List<Vector2>(); var maxs = new List<Vector2>(); var start = new List<int>();
            var flat = new List<Renderer>(); var modes = new List<int>();
            foreach (var kv in tiles.OrderBy(k => k.Key.y).ThenBy(k => k.Key.x))
            {
                start.Add(flat.Count);
                mins.Add(rect[kv.Key].min); maxs.Add(rect[kv.Key].max);
                foreach (Renderer r in kv.Value) { flat.Add(r); modes.Add((int)r.shadowCastingMode); }
            }
            start.Add(flat.Count);

            Transform old = env.transform.Find(ObjectName);
            if (old != null) Object.DestroyImmediate(old.gameObject);
            var go = new GameObject(ObjectName);
            go.transform.SetParent(env.transform, false);
            Component c = SceneSetup.AddUdonAware(go, t);
            SceneSetup.SetField(c, "distance", distance);
            SceneSetup.SetField(c, "rectMin", mins.ToArray());
            SceneSetup.SetField(c, "rectMax", maxs.ToArray());
            SceneSetup.SetField(c, "tileStart", start.ToArray());
            SceneSetup.SetField(c, "renderers", flat.ToArray());
            SceneSetup.SetField(c, "modes", modes.ToArray());
            SceneSetup.CopyProxyToUdon(c);
            EditorSceneManager.MarkSceneDirty(scene);
            return "shadow distance: " + flat.Count + " caster(s) in " + tiles.Count + " tile(s) of " + Tile + " m cast only within " + distance + " m of the player";
        }
    }
}
