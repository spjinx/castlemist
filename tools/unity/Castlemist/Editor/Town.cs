// castlemist: Skywatch Refuge as a town (2026-11-14, the user: "make the buildings in skywatch refuge more... town-like?
// the central homestead should stay the same but im having a hard time ... finding them easy to actually traverse and walk
// around to"). Plan v2 (agreed with the user): a main street from the homestead's north gate to the fountain square and on
// to Kraken's Bite; the Library / Building 1 and the Apothecary / Building 2 face each other across it; Building 9 on the
// square's north-east corner; Building 3 (the large house) 22 m inland; side streets to the Church and the Cottage; trees
// in the way replanted at the edges.
//   * Views: a building (or anything) rendered alone on the terrain from its four sides, to find its door
//   * Place: a building group turned about its pivot and moved, kept on the ground: its height changes by the terrain's
//     change under its footprint (the median of the core), so it sits as it sat before
//   * Ground: the Unity terrains' height (the visible ground; the cell colliders follow it)
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Castlemist
{
    public static class Town
    {
        public static Transform Layout(string name = "Skywatch") =>
            GameObject.Find("GW2 Homesteads")?.transform.Cast<Transform>().FirstOrDefault(t => t.name.StartsWith("Homestead: ") && t.name.Contains(name));

        public static Transform Props(Transform layout) => layout.GetComponentsInChildren<Transform>(true).First(t => t.name == "Props");

        public static Transform Building(string name)
        {
            Transform p = Props(Layout());
            return p.Cast<Transform>().FirstOrDefault(t => LayoutMerge.BuildingOf(t) == t && (t.name == name || t.name.StartsWith(name)));
        }

        /// The world bounds of @p root's meshes (mesh bounds through each transform: disabled merged originals included,
        /// anything over 120 m left out).
        public static Bounds MeshBounds(Transform root, bool shownOnly = false)
        {
            Bounds b = default; bool any = false;
            foreach (MeshFilter f in root.GetComponentsInChildren<MeshFilter>(true))
            {
                if (f.sharedMesh == null) continue;
                var r = f.GetComponent<MeshRenderer>();
                if (shownOnly && (r == null || !r.enabled || !f.gameObject.activeInHierarchy)) continue;
                Bounds m = f.sharedMesh.bounds;
                Matrix4x4 w = f.transform.localToWorldMatrix;
                Bounds x = new Bounds(w.MultiplyPoint3x4(m.center), Vector3.zero);
                for (int i = 0; i < 8; ++i)
                    x.Encapsulate(w.MultiplyPoint3x4(m.center + Vector3.Scale(m.extents, new Vector3((i & 1) == 0 ? -1 : 1, (i & 2) == 0 ? -1 : 1, (i & 4) == 0 ? -1 : 1))));
                if (x.size.magnitude > 120f) continue;
                if (!any) { b = x; any = true; } else b.Encapsulate(x);
            }
            return b;
        }

        public static float Ground(float x, float z)
        {
            float best = float.NaN;
            foreach (Terrain t in Terrain.activeTerrains)
            {
                Vector3 o = t.transform.position, s = t.terrainData.size;
                if (x < o.x || z < o.z || x > o.x + s.x || z > o.z + s.z) continue;
                float h = t.SampleHeight(new Vector3(x, 0, z)) + o.y;
                if (float.IsNaN(best) || h > best) best = h;
            }
            return best;
        }

        /// The terrain under the central 60 % of a footprint (centre @p c, half sizes @p hx, @p hz, turned @p yaw): its
        /// median, min and max.
        public static Vector3 GroundStats(Vector3 c, float hx, float hz, float yaw)
        {
            var hs = new List<float>();
            Quaternion q = Quaternion.Euler(0, yaw, 0);
            for (int i = -4; i <= 4; ++i)
                for (int j = -4; j <= 4; ++j)
                {
                    Vector3 p = c + q * new Vector3(hx * 0.6f * i / 4f, 0, hz * 0.6f * j / 4f);
                    float h = Ground(p.x, p.z);
                    if (!float.IsNaN(h)) hs.Add(h);
                }
            if (hs.Count == 0) return new Vector3(float.NaN, float.NaN, float.NaN);
            hs.Sort();
            return new Vector3(hs[hs.Count / 2], hs[0], hs[hs.Count - 1]);
        }

        /// @p b turned to world yaw @p yaw (about its pivot) and moved so its footprint centre is at @p x, @p z; its height
        /// follows the terrain's median change under the footprint. Undoable.
        public static string Place(Transform b, float x, float z, float yaw)
        {
            Bounds before = MeshBounds(b, true);   // what shows: the hidden merged originals reach further (2026-11-14)
            Vector3 g0 = GroundStats(before.center, before.extents.x, before.extents.z, 0);
            Vector3 pivotToCentre = new Vector3(before.center.x - b.position.x, 0, before.center.z - b.position.z);
            Undo.RecordObject(b, "Town: place " + b.name);
            float turn = yaw - b.eulerAngles.y;
            b.rotation = Quaternion.Euler(0, yaw, 0);
            Vector3 off = Quaternion.Euler(0, turn, 0) * pivotToCentre;   // the footprint centre turns with the building
            var target = new Vector3(x, 0, z);
            Vector3 g1 = GroundStats(target, before.extents.x, before.extents.z, turn);
            float dy = (float.IsNaN(g0.x) || float.IsNaN(g1.x)) ? 0 : g1.x - g0.x;
            b.position = new Vector3(x - off.x, b.position.y + dy, z - off.z);
            EditorSceneManager.MarkSceneDirty(b.gameObject.scene);
            return b.name + " -> (" + x.ToString("F0") + ", " + z.ToString("F0") + ") yaw " + yaw.ToString("F0") + ", height " + (dy >= 0 ? "+" : "") + dy.ToString("F1") +
                   " m (ground there " + g1.y.ToString("F1") + ".." + g1.z.ToString("F1") + ", was " + g0.y.ToString("F1") + ".." + g0.z.ToString("F1") + ")";
        }

        /// @p target rendered from four sides (north, east, south, west, 35 degrees down) with only it and the terrain
        /// drawn, to @p stem_N/E/S/W.png. Returns the paths.
        public static string Views(Transform target, string stem, int px = 640)
        {
            Bounds b = MeshBounds(target, true);
            float dist = b.extents.magnitude * 2.2f;
            var outs = new List<string>();
            string[] side = { "N", "E", "S", "W" };
            Vector3[] dir = { Vector3.forward, Vector3.right, Vector3.back, Vector3.left };
            for (int k = 0; k < 4; ++k)
            {
                Vector3 from = b.center + (dir[k] * Mathf.Cos(35 * Mathf.Deg2Rad) + Vector3.up * Mathf.Sin(35 * Mathf.Deg2Rad)) * dist;
                string png = stem + "_" + side[k] + ".png";
                Shot(png, from, b.center, 40f, px, px, target);
                outs.Add(png);
            }
            return string.Join(" ", outs);
        }

        /// A perspective picture from @p from at @p at to @p png; @p only: just it and the terrains drawn (null: all but
        /// the sky, clouds, haze and stand-ins).
        public static void Shot(string png, Vector3 from, Vector3 at, float fov, int w, int h, Transform only)
        {
            var go = new GameObject("_castlemist_townshot") { hideFlags = HideFlags.HideAndDontSave };
            var cam = go.AddComponent<Camera>();
            cam.enabled = false;
            cam.fieldOfView = fov; cam.nearClipPlane = 0.3f; cam.farClipPlane = 3000;
            cam.clearFlags = CameraClearFlags.SolidColor; cam.backgroundColor = new Color(0.55f, 0.65f, 0.8f);
            go.transform.position = from; go.transform.LookAt(at);
            var hidden = new List<Renderer>();
            foreach (Renderer r in Object.FindObjectsByType<Renderer>(FindObjectsSortMode.None))
            {
                if (!r.enabled) continue;
                bool skip = only != null && !r.transform.IsChildOf(only);
                for (Transform t = r.transform; !skip && t != null; t = t.parent)
                    if (t.name.StartsWith("GW2 Proxies") || t.name.StartsWith("GW2 Sky") || t.name.Contains("Cloud") || t.name.StartsWith("GW2 Haze") || t.name.StartsWith("LightVolumeFog")) skip = true;
                if (skip || r.bounds.size.y > 300f) { r.enabled = false; hidden.Add(r); }
            }
            var trees = new List<Terrain>();
            if (only != null) foreach (Terrain t in Terrain.activeTerrains) if (t.drawTreesAndFoliage) { t.drawTreesAndFoliage = false; trees.Add(t); }
            var rt = new RenderTexture(w, h, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            cam.targetTexture = rt;
            float bias = QualitySettings.lodBias; QualitySettings.lodBias = 4f;
            cam.Render();
            QualitySettings.lodBias = bias;
            foreach (Renderer r in hidden) r.enabled = true;
            foreach (Terrain t in trees) t.drawTreesAndFoliage = true;
            var prev = RenderTexture.active; RenderTexture.active = rt;
            var tex = new Texture2D(w, h, TextureFormat.RGB24, false);
            tex.ReadPixels(new Rect(0, 0, w, h), 0, 0); tex.Apply();
            RenderTexture.active = prev;
            System.IO.File.WriteAllBytes(png, tex.EncodeToPNG());
            cam.targetTexture = null;
            Object.DestroyImmediate(tex); Object.DestroyImmediate(go); rt.Release(); Object.DestroyImmediate(rt);
        }

        /// Each loose prop of @p props (not in a building group) whose centre stands inside a building's footprint (what shows,
        /// less @p inset m) is moved straight out of its nearest side to just past it (+ its radius + 1 m), ground kept. Undoable.
        /// @p only: just these buildings (the ones moved; props around a building that stayed are its own decor).
        public static string ClearFootprints(Transform props, ICollection<Transform> only, float inset = 1f)
        {
            var blds = props.Cast<Transform>().Where(t => LayoutMerge.BuildingOf(t) == t && (only == null || only.Contains(t))).Select(t => (t, b: MeshBounds(t, true))).Where(x => x.b.size != Vector3.zero).ToList();
            var moved = new List<string>();
            foreach (Transform p in props.Cast<Transform>().ToList())
            {
                if (LayoutMerge.BuildingOf(p) == p || p.name == "GW2 Merged") continue;
                Bounds pb = MeshBounds(p);
                if (pb.size == Vector3.zero) continue;
                foreach (var (t, b) in blds)
                {
                    float x0 = b.min.x + inset, x1 = b.max.x - inset, z0 = b.min.z + inset, z1 = b.max.z - inset;
                    Vector3 c = pb.center;
                    if (c.x < x0 || c.x > x1 || c.z < z0 || c.z > z1) continue;
                    float r = Mathf.Min(Mathf.Max(pb.extents.x, pb.extents.z), 12f) + 1f;   // a big tree's crown may overhang
                    float[] d = { c.x - b.min.x, b.max.x - c.x, c.z - b.min.z, b.max.z - c.z };
                    int k = System.Array.IndexOf(d, d.Min());
                    Vector3 to = c;
                    if (k == 0) to.x = b.min.x - r; else if (k == 1) to.x = b.max.x + r; else if (k == 2) to.z = b.min.z - r; else to.z = b.max.z + r;
                    float g0 = Ground(c.x, c.z), g1 = Ground(to.x, to.z);
                    Undo.RecordObject(p, "Town: out of " + t.name);
                    p.position += new Vector3(to.x - c.x, (float.IsNaN(g0) || float.IsNaN(g1)) ? 0 : g1 - g0, to.z - c.z);
                    string on = TownStreets.ClearAt(new Vector2(to.x, to.z), 0);
                    moved.Add(p.name + " out of " + t.name + " -> (" + to.x.ToString("F0") + ", " + to.z.ToString("F0") + ")" + (on != null ? " ON " + on : ""));
                    break;
                }
            }
            EditorSceneManager.MarkSceneDirty(props.gameObject.scene);
            return moved.Count + " prop(s) moved out of buildings: " + string.Join("; ", moved);
        }
    }
}
