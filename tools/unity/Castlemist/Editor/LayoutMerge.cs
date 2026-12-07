// castlemist world export: a homestead layout's small props merged into a few meshes per neighbourhood (2026-11-10,
// the user: "yep, go ahead and start doing that", after Comosus Isle's plaza drew 2000 batches / 1000 SetPass with
// GPU instancing grouping only ~1.2 objects per batch: copies of a prop are rarely drawn back to back).
//
// Castlemist > Merge Layout Props (in place) on every child of "GW2 Homesteads" (and Unmerge to undo):
//   * eligible: an enabled MeshRenderer in a LODGroup, one material on Castlemist/GW2, opaque or cutout (queue <= 2460),
//     a mesh of at most MaxVerts vertices, no property block, not named by a Castlemist behaviour (the cave's area
//     switch), and none of the shader features that read the object's own origin or scale (vegetation wind, ley
//     ribbons, mesh particles, volume decals, census / r3d effects, fire / wave)
//   * clusters: the LODGroups with an eligible renderer, keyed by a Cell m grid cell (x, y, z), a size class and their
//     LOD count; a cluster of one group is left alone
//   * per cluster: one object under "<layout>/GW2 Merged" with a LODGroup; LOD i merges each member's LOD min(i, n-1)
//     renderers into meshes split by (shadow mode, receive, layer), one submesh per material; each LOD's switch
//     distance is the members' median (the last, the cull, their 80th percentile), turned into a height for the
//     cluster's own size
//   * the merged originals are disabled, not removed (colliders, LODGroups and everything else stay); the list is kept
//     in Meshes/Merged/<layout>.txt (GlobalObjectIds) so Unmerge turns exactly those back on
// The meshes go to Meshes/Merged/<layout>.asset. Lighting: the GW2 shader reads VRC Light Volumes per pixel; where
// there are none a merged mesh samples one probe (its centre), so clusters stay small.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static class LayoutMerge
    {
        public const float Cell = 32f;
        public static int MaxVerts = 300;
        public const int BuildingMaxVerts = 20000;
        // fewer edge loops on a building's merged LODs (MeshSimplify, metres): LOD0 barely, the far ones more
        public static readonly float[] BuildingLodError = { 0.02f, 0.08f, 0.2f, 0.4f };
        // 2026-11-14 (the user: "seriously compressing" the buildings): a building's level i is built from its pieces' GW2
        // level i + BuildingSkipLevels (GW2's LOD1 is ~26 % of LOD0's triangles; the simplifier alone stalls at 60-70 % on
        // LOD0: seams and piece borders are locked). A piece without that level (or with nothing mergeable there) falls back
        // to its nearest finer one. 0: as before.
        public static int BuildingSkipLevels = 1;   // 2026-11-10: 6000 made a 755 MB asset, 800 ~150 MB of build vertices (every instanced copy becomes real vertices); the user: merge small props
        const string MergedName = "GW2 Merged";
        static readonly string[] Blockers = { "_VegMode", "_SmLift", "_MeshParticle", "_UseVolDecal", "_UseCensusFx", "_CxMode", "_R3DMode", "_UseFire", "_UseWave" };

        [MenuItem("Castlemist/Merge Layout Props (in place)")]
        static void Menu() { Debug.Log("CASTLEMIST " + MergeAll()); }

        [MenuItem("Castlemist/Merge Cell Props (in place, rebuilds proxies)")]
        static void CellMenu() { Debug.Log("CASTLEMIST " + MergeCells()); }

        [MenuItem("Castlemist/Unmerge Layout Props (in place)")]
        static void UnmergeMenu() { Debug.Log("CASTLEMIST " + UnmergeAll()); }

        static string Root(out string err)
        {
            err = null;
            string root = Path.GetDirectoryName(EditorSceneManager.GetActiveScene().path)?.Replace('\\', '/');
            if (string.IsNullOrEmpty(root) || !File.Exists(root + "/manifest.json")) { err = "merge: the open scene is not in a castlemist export folder"; return null; }
            return root;
        }

        static IEnumerable<Transform> Layouts()
        {
            GameObject h = GameObject.Find("GW2 Homesteads");
            if (h == null) yield break;
            foreach (Transform t in h.transform)
                if (t.GetComponentInChildren<LODGroup>(true) != null) yield return t;
        }

        static string FileName(Transform layout)
        {
            string s = new string(layout.name.Select(c => char.IsLetterOrDigit(c) ? c : '_').ToArray());
            return s.Length > 60 ? s.Substring(0, 60) : s;
        }

        public static string MergeAll()
        {
            string root = Root(out string err);
            if (root == null) return err;
            var parts = new List<string>();
            HashSet<Object> held = StaticSkinned.HeldByBehaviours("GW2ShadowDistance", "GW2CellSwitcher");   // rebuilt after (ShadowDistance.Apply; 2026-11-13: the stand-ins' switchers too, CellProxies is rebuilt after a merge)
            foreach (Transform layout in Layouts().ToList())
            {
                Stats st = Merge(layout, root, held, null);
                parts.Add(layout.name + ": " + st.renderers + " renderer(s) in " + st.clusters + " cluster(s) of " + st.members + " LODGroup(s) -> " + st.made +
                          " merged renderer(s), " + st.draws + " submesh draw(s), " + st.verts + " vertices");
            }
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            AssetDatabase.SaveAssets();
            return parts.Count == 0 ? "merge: no homestead layout in the scene" : string.Join("; ", parts);
        }

        static IEnumerable<Transform> Cells()
        {
            GameObject mapRoot = EditorSceneManager.GetActiveScene().GetRootGameObjects()
                .FirstOrDefault(g => g.name.StartsWith("GW2_") && g.name.Substring(4).All(char.IsDigit));
            if (mapRoot == null) yield break;
            foreach (Transform c in mapRoot.transform) if (c.name.StartsWith("Cell_") && c.Find("Props") != null) yield return c;
        }

        /// 2026-11-10: the map's own cells (Cell_*/Props) as the layouts, each cell its own GW2 Merged and asset. The cell
        /// switcher's references are ignored (CellProxies is rebuilt after: it takes the enabled renderers, so the merged
        /// objects and not the hidden originals); placements on map layers (festivals) or animated stay as they are.
        public static string MergeCells()
        {
            string root = Root(out string err);
            if (root == null) return err;
            // the switchers whose lists are rebuilt after a merge (CellProxies, ShadowDistance) do not hold a renderer back
            HashSet<Object> held = StaticSkinned.HeldByBehaviours("GW2CellSwitcher", "GW2ShadowDistance");
            var layered = new HashSet<Transform>();
            Type layerType = SceneSetup.FindType("Castlemist.GW2MapLayer");
            if (layerType != null)
                foreach (Component l in Object.FindObjectsByType(layerType, FindObjectsInactive.Include, FindObjectsSortMode.None))
                    if (layerType.GetField("objects")?.GetValue(l) is GameObject[] objs) foreach (GameObject o in objs) if (o != null) layered.Add(o.transform);
            bool Allow(MeshRenderer r)
            {
                if (r.GetComponentInParent<Animator>(true) != null || r.GetComponentInParent<Animation>(true) != null) return false;
                for (Transform t = r.transform; t != null; t = t.parent) if (layered.Contains(t)) return false;
                return true;
            }
            int renderers = 0, made = 0, draws = 0; long verts = 0; int cells = 0;
            foreach (Transform cell in Cells().ToList())
            {
                Stats st = Merge(cell, root, held, Allow);
                renderers += st.renderers; made += st.made; draws += st.draws; verts += st.verts; if (st.made > 0) ++cells;
            }
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            AssetDatabase.SaveAssets();
            return "merge cells: " + renderers + " renderer(s) in " + cells + " cell(s) -> " + made + " merged renderer(s), " + draws + " submesh draw(s), " + verts +
                   " vertices | " + CellProxies.Build(CellProxies.NearDistance, true);
        }

        public static string UnmergeCells()
        {
            string root = Root(out string err);
            if (root == null) return err;
            int n = 0;
            foreach (Transform cell in Cells().ToList()) { Unmerge(cell, root); ++n; }
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return "unmerge cells: " + n + " cell(s) | " + CellProxies.Build(CellProxies.NearDistance, true);
        }

        /// One layout's merge undone (its record's renderers back on, its GW2 Merged objects removed).
        public static string Unmerge(Transform layout)
        {
            string root = Root(out string err);
            return root == null ? err : Unmerge(layout, root);
        }

        public static string UnmergeAll()
        {
            string root = Root(out string err);
            if (root == null) return err;
            var parts = new List<string>();
            foreach (Transform layout in Layouts().ToList()) parts.Add(Unmerge(layout, root));
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return string.Join("; ", parts);
        }

        static string Unmerge(Transform layout, string root)
        {
            string rec = root + "/Meshes/Merged/" + FileName(layout) + ".txt";
            int on = 0;
            if (File.Exists(rec))
            {
                // one batch lookup (one at a time, each scans the scene: minutes for thousands)
                var ids = new List<GlobalObjectId>();
                foreach (string line in File.ReadAllLines(rec).Select(l => l.Split('	')[0]))
                    if (GlobalObjectId.TryParse(line.Trim(), out GlobalObjectId id)) ids.Add(id);
                var objs = new Object[ids.Count];
                GlobalObjectId.GlobalObjectIdentifiersToObjectsSlow(ids.ToArray(), objs);
                foreach (Object o in objs) if (o is Renderer r && !r.enabled) { r.enabled = true; ++on; }
            }
            // the layout's own GW2 Merged and each building group's (2026-11-12)
            foreach (Transform m in layout.GetComponentsInChildren<Transform>(true).Where(t => t != layout && t.name == MergedName).ToList())
                if (m != null) Object.DestroyImmediate(m.gameObject);
            return layout.name + ": " + on + " renderer(s) back on, merged objects removed";
        }

        static bool Eligible(MeshRenderer r, HashSet<Object> held)
        {
            if (!r.enabled || held.Contains(r) || r.HasPropertyBlock()) return false;
            Mesh mesh = r.GetComponent<MeshFilter>()?.sharedMesh;
            if (mesh == null || mesh.vertexCount == 0 || mesh.subMeshCount < 1) return false;
            bool building = BuildingOf(r.transform) != null;
            // 2026-11-13 (the user: "turn large structures into 1 mesh that can be LOD'd"): a building group's pieces of any
            // size (to BuildingMaxVerts) and with several materials; elsewhere one material and MaxVerts as before
            if (!building && r.sharedMaterials.Length != 1) return false;
            if (r.sharedMaterials.Length != mesh.subMeshCount) return false;
            if (mesh.vertexCount > (building ? BuildingMaxVerts : MaxVerts)) return false;
            foreach (Material m in r.sharedMaterials)
            {
                if (m == null || m.shader == null || ShaderLock.BaseShaderName(m) != "Castlemist/GW2" || m.renderQueue > 2460) return false;
                foreach (string b in Blockers) if (m.HasProperty(b) && Mathf.Abs(m.GetFloat(b)) > 1e-4f) return false;
            }
            return true;
        }

        class Member
        {
            public LODGroup g;
            public List<MeshRenderer>[] levels;   // eligible renderers per LOD
            public float[] dist;                  // per LOD: the distance (x 2tan(fov/2)) where it ends
        }

        struct Stats { public int renderers, clusters, members, made, draws; public long verts; }

        static Stats Merge(Transform layout, string root, HashSet<Object> held, Func<MeshRenderer, bool> allow)
        {
            Unmerge(layout, root);   // a fresh start each run
            var members = new List<Member>();
            foreach (LODGroup g in layout.GetComponentsInChildren<LODGroup>(false))
            {
                if (!g.enabled) continue;
                LOD[] lods = g.GetLODs();
                if (lods.Length == 0) continue;
                Vector3 ls = g.transform.lossyScale;
                float sg = g.size * Mathf.Max(Mathf.Abs(ls.x), Mathf.Abs(ls.y), Mathf.Abs(ls.z));
                var mb = new Member { g = g, levels = new List<MeshRenderer>[lods.Length], dist = new float[lods.Length] };
                bool any = false;
                for (int i = 0; i < lods.Length; ++i)
                {
                    mb.levels[i] = lods[i].renderers.OfType<MeshRenderer>().Where(r => r != null && Eligible(r, held) && (allow == null || allow(r))).Distinct().ToList();
                    any |= mb.levels[i].Count > 0;
                    mb.dist[i] = sg / Mathf.Max(lods[i].screenRelativeTransitionHeight, 1e-4f);
                }
                if (any) members.Add(mb);
            }

            int SizeClass(Member m) { float s = m.dist[0] * m.g.GetLODs()[0].screenRelativeTransitionHeight; return s < 2 ? 0 : s < 6 ? 1 : s < 15 ? 2 : 3; }
            var clusters = members.GroupBy(m =>
            {
                Vector3 c = m.g.transform.TransformPoint(m.g.localReferencePoint);
                Transform bld = BuildingOf(m.g.transform);
                if (bld != null) return (0, 0, 0, 9, Math.Min(m.levels.Length, 3), bld);   // the whole building: one object
                return (Mathf.FloorToInt(c.x / Cell), Mathf.FloorToInt(c.y / Cell), Mathf.FloorToInt(c.z / Cell), SizeClass(m), Math.Min(m.levels.Length, 3), bld);
            }).Where(c => c.Count() > 1).ToList();

            string dir = root + "/Meshes/Merged";
            if (!AssetDatabase.IsValidFolder(root + "/Meshes")) AssetDatabase.CreateFolder(root, "Meshes");
            if (!AssetDatabase.IsValidFolder(dir)) AssetDatabase.CreateFolder(root + "/Meshes", "Merged");
            string assetPath = dir + "/" + FileName(layout) + ".asset";
            if (AssetDatabase.LoadMainAssetAtPath(assetPath) != null) AssetDatabase.DeleteAsset(assetPath);

            var holder = new GameObject(MergedName);
            holder.transform.SetParent(layout, false);
            holder.transform.position = Vector3.zero; holder.transform.rotation = Quaternion.identity; holder.transform.localScale = Vector3.one;
            var disabled = new HashSet<MeshRenderer>();
            var clusterOf = new Dictionary<MeshRenderer, GameObject>();   // 2026-11-12: which merged object each original went into
            var meshes = new List<Mesh>();
            int made = 0, draws = 0; long verts = 0;
            foreach (var cl in clusters)
            {
                var ms = cl.ToList();
                int levels = cl.Key.Item5;
                Bounds all = new Bounds(); bool first = true;
                foreach (var m in ms) foreach (var r in m.levels[0]) { if (first) { all = r.bounds; first = false; } else all.Encapsulate(r.bounds); }
                if (first) continue;
                var go = new GameObject(cl.Key.Item6 != null ? "Merged building l" + levels : "Merged " + cl.Key.Item1 + "_" + cl.Key.Item2 + "_" + cl.Key.Item3 + " s" + cl.Key.Item4 + " l" + levels);
                Transform b = cl.Key.Item6;
                if (b == null) go.transform.SetParent(holder.transform, false);
                else
                {
                    // a building group's clusters live inside it, so moving the building moves them
                    Transform bh = b.Find(MergedName);
                    if (bh == null) { bh = new GameObject(MergedName).transform; bh.SetParent(b, false); }
                    go.transform.SetParent(bh, false);
                }
                go.transform.position = all.center;
                GameObjectUtility.SetStaticEditorFlags(go, GameObjectUtility.GetStaticEditorFlags(ms[0].g.gameObject));
                var lods = new List<LOD>();
                float prevH = 1f;
                bool bldCluster = cl.Key.Item6 != null;
                List<MeshRenderer> Source(Member m, int i)
                {
                    int want = Math.Min(i + (bldCluster ? BuildingSkipLevels : 0), m.levels.Length - 1);
                    for (int k = want; k >= 0; --k) if (m.levels[k].Count > 0) return m.levels[k];
                    return m.levels[Math.Min(i, m.levels.Length - 1)];
                }
                for (int i = 0; i < levels; ++i)
                {
                    var rs = new List<Renderer>();
                    var byKey = ms.SelectMany(m => Source(m, i))
                                  .GroupBy(r => (r.shadowCastingMode, r.receiveShadows, r.gameObject.layer));
                    foreach (var k in byKey)
                    {
                        var list = k.ToList();
                        Mesh mesh = Combine(list, go.transform.worldToLocalMatrix, out Material[] mats);
                        if (mesh == null) continue;
                        if (cl.Key.Item6 != null)
                        {
                            Vector3 gs = go.transform.lossyScale;
                            float gsc = Mathf.Max(Mathf.Abs(gs.x), Mathf.Abs(gs.y), Mathf.Abs(gs.z));
                            MeshSimplify.Simplify(mesh, BuildingLodError[Math.Min(i, BuildingLodError.Length - 1)] / Mathf.Max(gsc, 1e-6f));
                            MeshSimplify.DropUnused(mesh);
                        }
                        // 2026-11-24: only the channels the materials read, normals/tangents SNorm8, UVs Float16 (80 -> ~32 B a vertex)
                        MeshLean.Apply(mesh, mats);
                        mesh.name = go.name + " L" + i + " " + k.Key.shadowCastingMode;
                        meshes.Add(mesh);
                        var part = new GameObject("LOD" + i + " " + k.Key.shadowCastingMode + (k.Key.receiveShadows ? "" : " noreceive"));
                        part.transform.SetParent(go.transform, false);
                        part.layer = k.Key.layer;
                        GameObjectUtility.SetStaticEditorFlags(part, GameObjectUtility.GetStaticEditorFlags(go));
                        part.AddComponent<MeshFilter>().sharedMesh = mesh;
                        var mr = part.AddComponent<MeshRenderer>();
                        mr.sharedMaterials = mats;
                        mr.shadowCastingMode = k.Key.shadowCastingMode;
                        mr.receiveShadows = k.Key.receiveShadows;
                        mr.lightProbeUsage = LightProbeUsage.BlendProbes;
                        // WP12 (2026-11-20): the occluder rule per part, by its own materials (the cluster's first member's
                        // flags were copied: a cutout or glass part of an opaque cluster hid what is behind it); never batched.
                        StaticEditorFlags pf = GameObjectUtility.GetStaticEditorFlags(part) & ~StaticEditorFlags.BatchingStatic;
                        if (SceneSetup.SeeThrough(mr)) pf &= ~StaticEditorFlags.OccluderStatic;
                        GameObjectUtility.SetStaticEditorFlags(part, pf);
                        mr.reflectionProbeUsage = list[0].reflectionProbeUsage;
                        rs.Add(mr);
                        ++made; draws += mats.Length; verts += mesh.vertexCount;
                        foreach (var r in list) { disabled.Add(r); if (!clusterOf.ContainsKey(r)) clusterOf[r] = go; }
                    }
                    // where this level ends: the members' median (the last level: their 80th percentile)
                    var d = ms.Select(m => m.dist[Math.Min(i, m.dist.Length - 1)]).OrderBy(x => x).ToList();
                    float D = i < levels - 1 ? d[d.Count / 2] : d[Mathf.Min(d.Count - 1, (int)(d.Count * 0.8f))];
                    lods.Add(new LOD(D, rs.ToArray()));   // a distance for now, a height below
                }
                // a building's merge stands for all its pieces' levels: the skipped finer ones go off too
                if (bldCluster)
                    foreach (var m in ms) foreach (var lvl in m.levels) foreach (var r in lvl) { disabled.Add(r); if (!clusterOf.ContainsKey(r)) clusterOf[r] = go; }
                var lg = go.AddComponent<LODGroup>();
                lg.localReferencePoint = Vector3.zero;
                float sc = Mathf.Max(all.size.x, all.size.y, all.size.z);
                lg.size = sc;
                var arr = lods.ToArray();
                for (int i = 0; i < arr.Length; ++i)
                {
                    float h = Mathf.Clamp(sc / Mathf.Max(arr[i].screenRelativeTransitionHeight, 1e-3f), 1e-4f, 0.999f);
                    if (h >= prevH) h = prevH * 0.97f;
                    arr[i].screenRelativeTransitionHeight = h;
                    prevH = h;
                }
                lg.SetLODs(arr);
            }
            foreach (var r in disabled) r.enabled = false;
            if (holder.transform.childCount == 0) Object.DestroyImmediate(holder);
            if (meshes.Count > 0)
            {
                AssetDatabase.CreateAsset(meshes[0], assetPath);
                for (int i = 1; i < meshes.Count; ++i) AssetDatabase.AddObjectToAsset(meshes[i], assetPath);
            }
            // id <tab> the merged object's path under the layout (DeleteMerged finds a merged object's originals by it)
            if (disabled.Count > 0) File.WriteAllLines(root + "/Meshes/Merged/" + FileName(layout) + ".txt",
                disabled.Select(r => GlobalObjectId.GetGlobalObjectIdSlow(r).ToString() + "	" + PathUnder(clusterOf[r].transform, layout)));
            return new Stats { renderers = disabled.Count, clusters = clusters.Count, members = members.Count, made = made, draws = draws, verts = verts };
        }

        /// The building group @p t is in (2026-11-12, the user: "make specific buildings have their own respective gameobjects"):
        /// a plain (not prefab) object directly under a Props folder; its props cluster only with each other. Null: none.
        public static Transform BuildingOf(Transform t)
        {
            for (; t != null && t.parent != null; t = t.parent)
                if (t.parent.name == "Props") return PrefabUtility.IsPartOfPrefabInstance(t.gameObject) ? null : t;
            return null;
        }

        /// One layout (or map cell) merged again (Unmerge first), as MergeAll / MergeCells do.
        public static string MergeOne(Transform layout, bool cell)
        {
            string root = Root(out string err);
            if (root == null) return err;
            HashSet<Object> held = StaticSkinned.HeldByBehaviours("GW2CellSwitcher", "GW2ShadowDistance");
            Stats st = Merge(layout, root, held, null);
            AssetDatabase.SaveAssets();
            return layout.name + ": " + st.renderers + " renderer(s) -> " + st.made + " merged renderer(s)";
        }

        /// The originals the merged objects @p clusters (paths under @p layout) were built from (the record), for exact selections.
        public static List<Renderer> MembersOf(Transform layout, ICollection<string> clusters)
        {
            string root = Root(out _);
            var list = new List<Renderer>();
            string rec = root == null ? null : root + "/Meshes/Merged/" + FileName(layout) + ".txt";
            if (rec == null || !File.Exists(rec)) return list;
            var lines = File.ReadAllLines(rec).Select(l => l.Split('	')).Where(x => x.Length == 2 && clusters.Contains(x[1])).ToList();
            var ids = lines.Select(x => GlobalObjectId.TryParse(x[0], out GlobalObjectId id) ? id : default).ToArray();
            var objs = new Object[ids.Length];
            GlobalObjectId.GlobalObjectIdentifiersToObjectsSlow(ids, objs);
            foreach (Object o in objs) if (o is Renderer r) list.Add(r);
            return list;
        }

        public static string ClusterPath(Transform cluster, Transform layout) => PathUnder(cluster, layout);

        /// The renderers merged away under @p layout (its record), for tools that regroup props.
        public static List<Renderer> MergedAway(Transform layout)
        {
            string root = Root(out _);
            var list = new List<Renderer>();
            if (root == null) return list;
            string rec = root + "/Meshes/Merged/" + FileName(layout) + ".txt";
            if (!File.Exists(rec)) return list;
            var ids = File.ReadAllLines(rec).Select(l => GlobalObjectId.TryParse(l.Split('	')[0].Trim(), out GlobalObjectId id) ? id : default).Where(id => !id.Equals(default(GlobalObjectId))).ToArray();
            var objs = new Object[ids.Length];
            GlobalObjectId.GlobalObjectIdentifiersToObjectsSlow(ids, objs);
            foreach (Object o in objs) if (o is Renderer r) list.Add(r);
            return list;
        }

        static string PathUnder(Transform t, Transform stop)
        {
            string p = t.name;
            for (Transform q = t.parent; q != null && q != stop; q = q.parent) p = q.name + "/" + p;
            return p;
        }

        /// 2026-11-12 (the user: "ive been deleting some merged gw2 proxies but they keep coming back"): deleting a merged object
        /// left its originals hidden and the next merge built it again. Each selected merged object (or anything inside one) goes
        /// with the props it was built from (their whole placements), and the layout is merged again.
        [MenuItem("Castlemist/Delete Selected Merged (with their props)")]
        static void DeleteMergedMenu() { Debug.Log("CASTLEMIST " + DeleteMerged(Selection.gameObjects)); }

        public static string DeleteMerged(GameObject[] picked)
        {
            string root = Root(out string err);
            if (root == null) return err;
            var byLayout = new Dictionary<Transform, HashSet<string>>();
            foreach (GameObject g in picked)
            {
                Transform cl = null;
                for (Transform t = g.transform; t != null && t.parent != null; t = t.parent) if (t.parent.name == MergedName) { cl = t; break; }
                if (cl == null) continue;
                Transform layout = cl;
                while (layout.parent != null && layout.parent.name != "GW2 Homesteads" && !(layout.name.StartsWith("Cell_") && layout.parent.parent == null)) layout = layout.parent;
                if (layout.parent == null) continue;
                if (!byLayout.TryGetValue(layout, out var set)) byLayout[layout] = set = new HashSet<string>();
                set.Add(PathUnder(cl, layout));
            }
            if (byLayout.Count == 0) return "delete merged: select merged objects (under a GW2 Merged)";
            int props = 0, clusters = 0; var parts = new List<string>();
            foreach (var kv in byLayout)
            {
                string rec = root + "/Meshes/Merged/" + FileName(kv.Key) + ".txt";
                if (!File.Exists(rec)) continue;
                var lines = File.ReadAllLines(rec).Select(l => l.Split('	')).Where(x => x.Length == 2 && kv.Value.Contains(x[1])).ToList();
                if (lines.Count == 0) { parts.Add(kv.Key.name + ": no record of what those were built from (merge again first)"); continue; }
                var ids = lines.Select(x => GlobalObjectId.TryParse(x[0], out GlobalObjectId id) ? id : default).ToArray();
                var objs = new Object[ids.Length];
                GlobalObjectId.GlobalObjectIdentifiersToObjectsSlow(ids, objs);
                var roots = new HashSet<GameObject>();
                foreach (Object o in objs)
                    if (o is Renderer r)
                    {
                        GameObject top = PrefabUtility.GetOutermostPrefabInstanceRoot(r.gameObject) ?? r.gameObject;
                        roots.Add(top);
                    }
                foreach (GameObject top in roots) if (top != null) { Undo.DestroyObjectImmediate(top); ++props; }
                clusters += kv.Value.Count;
                Merge(kv.Key, root, StaticSkinned.HeldByBehaviours("GW2ShadowDistance", "GW2CellSwitcher"), null);
                parts.Add(kv.Key.name + " merged again");
            }
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            AssetDatabase.SaveAssets();
            return "delete merged: " + clusters + " merged object(s) and the " + props + " prop(s) they were built from deleted; " + string.Join("; ", parts);
        }

        /// The renderers' meshes in @p toLocal space as one mesh, one submesh per material.
        static Mesh Combine(List<MeshRenderer> rs, Matrix4x4 toLocal, out Material[] mats)
        {
            // 2026-11-13: a renderer's every submesh with its own material (whole buildings merge: multi-material pieces)
            var items = rs.SelectMany(r => Enumerable.Range(0, Math.Min(r.sharedMaterials.Length, r.GetComponent<MeshFilter>().sharedMesh.subMeshCount))
                                                  .Select(sm => (r, sm, mat: r.sharedMaterials[sm]))).Where(x => x.mat != null).ToList();
            var byMat = items.GroupBy(x => x.mat).ToList();
            mats = byMat.Select(g => g.Key).ToArray();
            var pos = new List<Vector3>(); var nrm = new List<Vector3>(); var tan = new List<Vector4>(); var col = new List<Color32>();
            // only what a source has (a tangent / colour channel nobody had was 32 bytes a vertex of nothing); colours as
            // 8-bit (the sources' own precision: Float32 x4 before)
            var srcMeshes = rs.Select(r => r.GetComponent<MeshFilter>().sharedMesh).Distinct().ToList();
            bool anyTan = srcMeshes.Any(m => m.HasVertexAttribute(VertexAttribute.Tangent));
            bool anyCol = srcMeshes.Any(m => m.HasVertexAttribute(VertexAttribute.Color));
            // all 8 UV sets (2026-11-11: only 0..3 were kept; the GW2 shader reads uv1 from TEXCOORD4 with _UV1FromUV4, so
            // merged tables and crates drew their second layer at uv 0: the user "the merged is incorrect")
            const int UvSets = 8;
            var uv = new List<Vector4>[UvSets]; for (int c = 0; c < UvSets; ++c) uv[c] = new List<Vector4>();
            var uvDim = new int[UvSets];
            var subs = new List<List<int>>();
            var tmpV = new List<Vector3>(); var tmpN = new List<Vector3>(); var tmpT = new List<Vector4>(); var tmpC = new List<Color32>(); var tmpU = new List<Vector4>();
            foreach (var g in byMat)
            {
                var tris = new List<int>();
                foreach (var it in g)
                {
                    MeshRenderer r = it.r;
                    Mesh m = r.GetComponent<MeshFilter>().sharedMesh;
                    Matrix4x4 M = toLocal * r.localToWorldMatrix;
                    Matrix4x4 N = M.inverse.transpose;
                    bool flip = M.determinant < 0;
                    m.GetVertices(tmpV); m.GetNormals(tmpN); m.GetTangents(tmpT); m.GetColors(tmpC);
                    if (m.GetTopology(it.sm) != MeshTopology.Triangles) continue;
                    int[] idx = m.GetTriangles(it.sm);
                    var remap = new Dictionary<int, int>();
                    int baseCount = pos.Count;
                    foreach (int v in idx)
                    {
                        if (remap.ContainsKey(v)) continue;
                        remap[v] = pos.Count;
                        pos.Add(M.MultiplyPoint3x4(tmpV[v]));
                        nrm.Add(tmpN.Count > v ? N.MultiplyVector(tmpN[v]).normalized : Vector3.up);
                        if (tmpT.Count > v) { Vector3 t = M.MultiplyVector(tmpT[v]).normalized; tan.Add(new Vector4(t.x, t.y, t.z, tmpT[v].w * (flip ? -1 : 1))); }
                        else tan.Add(new Vector4(1, 0, 0, 1));
                        col.Add(tmpC.Count > v ? tmpC[v] : new Color32(255, 255, 255, 255));
                    }
                    var order = remap.OrderBy(kv => kv.Value).Select(kv => kv.Key).ToList();
                    for (int ch = 0; ch < UvSets; ++ch)
                    {
                        m.GetUVs(ch, tmpU);
                        if (tmpU.Count > 0) uvDim[ch] = Math.Max(uvDim[ch], m.GetVertexAttributeDimension(VertexAttribute.TexCoord0 + ch));
                        // pad the channel up to this mesh's first vertex, then its values
                        while (uv[ch].Count < baseCount) uv[ch].Add(Vector4.zero);
                        foreach (int v in order) uv[ch].Add(tmpU.Count > v ? tmpU[v] : Vector4.zero);
                    }
                    for (int k = 0; k + 2 < idx.Length; k += 3)
                    {
                        int a = remap[idx[k]], b = remap[idx[k + 1]], c = remap[idx[k + 2]];
                        if (flip) { tris.Add(a); tris.Add(c); tris.Add(b); } else { tris.Add(a); tris.Add(b); tris.Add(c); }
                    }
                }
                subs.Add(tris);
            }
            if (pos.Count == 0) return null;
            var mesh = new Mesh { indexFormat = pos.Count > 65000 ? IndexFormat.UInt32 : IndexFormat.UInt16 };
            mesh.SetVertices(pos); mesh.SetNormals(nrm);
            if (anyTan) mesh.SetTangents(tan);
            if (anyCol) mesh.SetColors(col);
            for (int ch = 0; ch < UvSets; ++ch)
            {
                if (uvDim[ch] == 0) continue;
                if (uvDim[ch] <= 2) mesh.SetUVs(ch, uv[ch].Select(x => new Vector2(x.x, x.y)).ToList());
                else if (uvDim[ch] == 3) mesh.SetUVs(ch, uv[ch].Select(x => new Vector3(x.x, x.y, x.z)).ToList());
                else mesh.SetUVs(ch, uv[ch]);
            }
            mesh.subMeshCount = subs.Count;
            for (int s = 0; s < subs.Count; ++s) mesh.SetTriangles(subs[s], s, false);
            mesh.RecalculateBounds();
            return mesh;
        }
    }
}
