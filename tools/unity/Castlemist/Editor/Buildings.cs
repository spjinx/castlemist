// castlemist: building groups (2026-11-12, the user on Hearth's Glow: "please make specific buildings have their own respective
// gameobjects to grab so its easier to move and work with"). Castlemist > Group Selection As Building: select a building's
// props roughly (clicking merged pieces is fine) and run it.
//   * the props: each selected object's prop (the object directly under the Props folder, or under a building group), plus the
//     small props the merge had hidden (not clickable) whose mesh centre lies inside the selected props' footprint
//   * the group: a plain object under the same Props folder, pivot at the footprint's centre on its lowest point, the props
//     moved into it (positions kept)
//   * the layout (or map cell) is merged again: LayoutMerge clusters a building's props only with each other and puts their
//     merged meshes inside the building, so moving the building moves everything it shows
// The stand-ins (GW2 Proxies) still show the old placement far away: Castlemist > Small Build > Rebuild Stand-ins when done.
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Castlemist
{
    public static class Buildings
    {
        [MenuItem("Castlemist/Group Selection As Building (in place)")]
        static void Menu() { Debug.Log("CASTLEMIST " + GroupSelection(null)); }

        [MenuItem("Castlemist/Group Selection As Building (in place)", true)]
        static bool MenuValid() => Selection.gameObjects.Length > 0;

        /// The object a prop placement starts at: directly under a Props folder, or directly under a building group in one.
        static Transform PropRoot(Transform t)
        {
            for (; t != null && t.parent != null; t = t.parent)
            {
                if (t.parent.name == "Props") return t;
                if (t.parent.parent != null && t.parent.parent.name == "Props" && LayoutMerge.BuildingOf(t.parent) == t.parent) return t;
            }
            return null;
        }

        static Transform PropsFolder(Transform root) => root.parent.name == "Props" ? root.parent : root.parent.parent;

        public static string GroupSelection(string name)
        {
            var roots = new HashSet<Transform>();
            foreach (GameObject g in Selection.gameObjects)
            {
                Transform r = PropRoot(g.transform);
                if (r != null && LayoutMerge.BuildingOf(r) != r) roots.Add(r);   // a whole building selected: its props, not it
                else if (r != null) foreach (Transform c in r) if (c.name != "GW2 Merged") roots.Add(c);
            }
            if (roots.Count == 0) return "building: select some of the building's props first";
            Transform props = roots.Select(PropsFolder).GroupBy(p => p).OrderByDescending(x => x.Count()).First().Key;
            roots.RemoveWhere(r => PropsFolder(r) != props);

            // the layout (homestead) or map cell that owns the Props folder
            Transform layout = null; bool cell = false;
            for (Transform t = props.parent; t != null; t = t.parent)
            {
                if (t.parent != null && t.parent.name == "GW2 Homesteads") { layout = t; break; }
                if (t.name.StartsWith("Cell_") && t.parent != null && t.parent.parent == null) { layout = t; cell = true; break; }
            }
            if (layout == null) return "building: the selection is not under a homestead layout or a map cell";

            // the merged meshes are rebuilt from scratch: none of them may be shared from outside (the lossless dedupe folds copies)
            var ownMerged = new HashSet<Mesh>(layout.GetComponentsInChildren<MeshFilter>(true).Where(f => f.sharedMesh != null && HasMergedParent(f.transform, layout)).Select(f => f.sharedMesh));
            var ownPaths = new HashSet<string>(ownMerged.Select(m => AssetDatabase.GetAssetPath(m)).Where(p => p.Contains("/Meshes/Merged/")));
            foreach (MeshFilter f in Object.FindObjectsByType<MeshFilter>(FindObjectsInactive.Include, FindObjectsSortMode.None))
                if (f.sharedMesh != null && !f.transform.IsChildOf(layout) && ownPaths.Contains(AssetDatabase.GetAssetPath(f.sharedMesh)))
                    return "building: " + f.name + " outside " + layout.name + " uses this layout's merged meshes; nothing changed";

            // 2026-11-12: the selected merged objects bring exactly the props they were built from (the merge record), no guessing
            var clusters = new HashSet<string>();
            foreach (GameObject g in Selection.gameObjects)
                for (Transform t = g.transform; t != null && t.parent != null; t = t.parent)
                    if (t.parent.name == "GW2 Merged") { if (t.IsChildOf(layout)) clusters.Add(LayoutMerge.ClusterPath(t, layout)); break; }
            int extra = 0;
            foreach (Renderer r in LayoutMerge.MembersOf(layout, clusters))
            {
                Transform pr = r != null ? PropRoot(r.transform) : null;
                if (pr == null || roots.Contains(pr) || PropsFolder(pr) != props) continue;
                roots.Add(pr); ++extra;
            }
            Bounds foot = Footprint(roots);

            int n = props.Cast<Transform>().Count(t => LayoutMerge.BuildingOf(t) == t);
            var go = new GameObject(string.IsNullOrEmpty(name) ? "Building " + (n + 1) : name);
            Undo.RegisterCreatedObjectUndo(go, "Group building");
            go.transform.SetParent(props, false);
            go.transform.position = new Vector3(foot.center.x, foot.min.y + 0.5f, foot.center.z);
            go.transform.rotation = Quaternion.identity;
            GameObjectUtility.SetStaticEditorFlags(go, GameObjectUtility.GetStaticEditorFlags(props.gameObject) & ~StaticEditorFlags.BatchingStatic);
            foreach (Transform r in roots.OrderBy(r => r.GetSiblingIndex())) Undo.SetTransformParent(r, go.transform, "Group building");

            string merge = LayoutMerge.MergeOne(layout, cell);
            EditorSceneManager.MarkSceneDirty(layout.gameObject.scene);
            Selection.activeGameObject = go;
            return "building: " + go.name + " in " + layout.name + " with " + roots.Count + " prop(s) (" + extra + " from the " + clusters.Count + " selected merged object(s)), footprint " +
                   foot.size.ToString("F0") + " | merged again: " + merge + " | stand-ins still show the old placement until Rebuild Stand-ins";
        }

        /// 2026-11-12 (the user: "ADD IT to SKYWATCH REFUGE. ALL OF THE BUILDINGS. AS THEIR OWN BUILDING. INSIDE SKYWATCH"):
        /// each layout named like one of @p guests becomes a building group (named after it) under @p host's Props: everything it
        /// placed moves in (positions kept), its merged meshes and stand-ins go, its now empty object is removed, the host is
        /// merged again and the homestead switch rebuilt on the host's tab. Stand-ins: Rebuild Stand-ins afterwards.
        public static string Absorb(string host, params string[] guests)
        {
            Transform homes = GameObject.Find("GW2 Homesteads")?.transform;
            if (homes == null) return "absorb: no GW2 Homesteads";
            Transform h = homes.Cast<Transform>().FirstOrDefault(t => t.name.StartsWith("Homestead: ") && t.name.Contains(host));
            Transform hp = h != null ? h.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name == "Props") : null;
            if (hp == null) return "absorb: no " + host + " layout with a Props folder";
            var parts = new List<string>();
            foreach (Transform g in homes.Cast<Transform>().Where(t => t != h && t.name.StartsWith("Homestead: ") && guests.Any(x => t.name.Contains(x))).ToList())
            {
                LayoutMerge.Unmerge(g);   // its hidden originals back on, its GW2 Merged gone
                foreach (Transform t in g.Cast<Transform>().Where(t => t.name.StartsWith("GW2 Proxies")).ToList()) Undo.DestroyObjectImmediate(t.gameObject);
                var b = new GameObject(g.name.Substring("Homestead: ".Length));
                Undo.RegisterCreatedObjectUndo(b, "Absorb layout");
                b.transform.SetParent(hp, false);
                Bounds foot = Footprint(g.GetComponentsInChildren<Transform>(true).Where(t => t.parent != null && t.parent.name == "Props"));
                b.transform.position = new Vector3(foot.center.x, foot.min.y + 0.5f, foot.center.z);
                b.transform.rotation = Quaternion.identity;
                int n = 0;
                // the props, then whatever else the layout held (lights, sounds...), all with their world positions
                foreach (Transform pf in g.GetComponentsInChildren<Transform>(true).Where(t => t.name == "Props").ToList())
                    foreach (Transform c in pf.Cast<Transform>().ToList()) { Undo.SetTransformParent(c, b.transform, "Absorb layout"); ++n; }
                foreach (Transform c in g.GetComponentsInChildren<Transform>(true).Where(t => t.parent != null && t != g && t.childCount == 0 && t.GetComponents<Component>().Length > 1).ToList())
                    if (!c.IsChildOf(b.transform)) { Undo.SetTransformParent(c, b.transform, "Absorb layout"); ++n; }
                string name = g.name;
                Undo.DestroyObjectImmediate(g.gameObject);
                parts.Add(name + " -> " + b.name + " (" + n + " object(s))");
            }
            if (parts.Count == 0) return "absorb: no layout named like " + string.Join(", ", guests);
            string merge = LayoutMerge.MergeOne(h, false);
            var tabs = homes.Cast<Transform>().Where(t => t.name.StartsWith("Homestead: ")).ToList();
            string sw = HomesteadLayers.RebuildSwitch(tabs.IndexOf(h) + 1);
            EditorSceneManager.MarkSceneDirty(h.gameObject.scene);
            return "absorb: " + string.Join("; ", parts) + " | merged again: " + merge + " | " + sw;
        }

        /// A top-down orthographic picture of the world rect @p xz (min x, min z, width, depth) at @p px pixels per metre to
        /// @p png (no post, the sky cleared to grey): to plan a layout. North (+z) is up.
        public static string MapShot(string png, Rect xz, float px) => MapShot(png, xz, px, null);

        /// ... with @p only set: just the Unity terrains and the renderers under @p only (no trees or map props over them).
        public static string MapShot(string png, Rect xz, float px, Transform only)
        {
            int w = Mathf.Clamp(Mathf.RoundToInt(xz.width * px), 16, 4096), h = Mathf.Clamp(Mathf.RoundToInt(xz.height * px), 16, 4096);
            var go = new GameObject("_castlemist_mapshot") { hideFlags = HideFlags.HideAndDontSave };
            var cam = go.AddComponent<Camera>();
            cam.enabled = false;
            cam.orthographic = true;
            cam.orthographicSize = xz.height / 2;
            cam.aspect = xz.width / xz.height;
            cam.clearFlags = CameraClearFlags.SolidColor;
            cam.backgroundColor = new Color(0.5f, 0.5f, 0.5f);
            cam.nearClipPlane = 0.3f; cam.farClipPlane = 400;
            go.transform.SetPositionAndRotation(new Vector3(xz.center.x, 150, xz.center.y), Quaternion.Euler(90, 0, 0));
            // nothing above the town: the sky dome, clouds, haze and stand-ins
            var hidden = new List<Renderer>();
            foreach (Renderer r in Object.FindObjectsByType<Renderer>(FindObjectsSortMode.None))
            {
                if (!r.enabled) continue;
                bool skip = false;
                for (Transform t = r.transform; t != null; t = t.parent)
                    if (t.name.StartsWith("GW2 Proxies") || (t.name.Contains("Sky") && !t.name.Contains("Skywatch")) || t.name.Contains("Cloud") || t.name.StartsWith("GW2 Haze") || t.name.StartsWith("LightVolumeFog")) { skip = true; break; }
                if (only != null && !r.transform.IsChildOf(only)) skip = true;
                if (skip || r.bounds.size.y > 300f) { r.enabled = false; hidden.Add(r); }
            }
            var trees = new List<Terrain>();
            if (only != null)
                foreach (Terrain t in Terrain.activeTerrains) if (t.drawTreesAndFoliage) { t.drawTreesAndFoliage = false; trees.Add(t); }
            var rt = new RenderTexture(w, h, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            cam.targetTexture = rt;
            float bias = QualitySettings.lodBias;
            QualitySettings.lodBias = 100f;   // a building is a few % of a town-wide ortho view: its LODs would cull it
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
            return "map shot " + w + "x" + h + ": " + png;
        }

        static bool HasMergedParent(Transform t, Transform stop)
        {
            for (; t != null && t != stop; t = t.parent) if (t.name == "GW2 Merged") return true;
            return false;
        }

        /// The props' mesh bounds (particle systems and anything over 80 m left out: their bounds are not the building's).
        static Bounds Footprint(IEnumerable<Transform> roots)
        {
            Bounds b = default; bool any = false;
            foreach (Transform r in roots)
                foreach (MeshRenderer m in r.GetComponentsInChildren<MeshRenderer>(true))
                {
                    Bounds x = m.bounds;
                    if (x.size.magnitude > 80f) continue;
                    if (!any) { b = x; any = true; } else b.Encapsulate(x);
                }
            if (!any) foreach (Transform r in roots) { if (!any) { b = new Bounds(r.position, Vector3.zero); any = true; } else b.Encapsulate(r.position); }
            return b;
        }
    }
}
