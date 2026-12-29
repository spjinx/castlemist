// castlemist world export: one proxy mesh per map cell for distance (2026-10-26). Castlemist > Build Cell
// Proxies. Draw calls, not triangles, held Lion's Arch at 78-85 ms over the city (~12000 per frame,
// twice with the sun's depth pass); fewer triangles per prop would not have changed that.
//   which props    each Cell_<id>/Props placement with no Animator / Animation, at least MinSize across,
//                  active; of it, the MeshRenderers whose every material is a solid castlemist one
//                  (Castlemist/GW2 or GW2 Tessellated, opaque; with cutout, cut-out too: palms, nets,
//                  railings as solid shapes). Transparent (glass, water) and animated props stay real
//   geometry       each such placement's lowest LOD level that has them (its last LOD), in the cell's
//                  frame, one mesh per cell (Meshes/Proxies/<cell>.asset, Medium compression)
//   simplified     vertex clustering on a Cluster-metre grid: the vertices in one grid cell merge
//                  (mean position, normal and colour), triangles that collapse go (Lion's Arch's lowest
//                  LODs were still 8.9M triangles over 96 cells)
//   colour         2026-10-26: per vertex, its material's _MainTex (TexSize px, linear) at the vertex's UV
//                  x _Color (one mean per material read grey); without UVs, per submesh, the mean _MainTex colour (the texture's smallest mip, read
//                  linear) x _Color: vertex colour, drawn by Castlemist/GW2 Proxy
//   tiles          2026-10-26: by Tile-metre XZ tile, not GW2 cell (cells are ~300 m: the one you stood in
//                  drew all its props); proxies under the environment root's "GW2 Proxies"
//   switching      GW2CellSwitcher (under the environment root) turns a tile's merged renderers off and
//                  its proxy on beyond NearDistance, and its ambient Animators off (doors and demolishables
//                  keep theirs); the scene keeps the real props on, proxies off
// Remove (Castlemist > Remove Cell Proxies) deletes the proxies and the switcher.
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
    public static class CellProxies
    {
        public const string ProxyName = "GW2 Proxy";
        public const string SwitcherName = "GW2 Cell Switcher";
        // 2026-11-11 (the user: the large rock proxies are ugly; keep their light, cull the small things instead): a prop
        // at least KeepRealSize across is never proxied or switched off: its own LODs draw it at every distance, its
        // last LOD culled only below FarCullHeight of the screen.
        public const float KeepRealSize = 25f;
        public const float FarCullHeight = 0.004f;
        public const float MinSize = 2f;          // metres (2026-10-27, 4 before: "proxies more present"; a 2 m prop still draws ~170 m out)
        public const float Cluster = 3f;          // metres: vertex clustering grid (Lion's Arch: 8.9M triangles unclustered, 7.9M at 1.5 m)
        public const float NearDistance = 110f;   // 2026-10-27: 150 before ("proxies more present"); at 75 the night's thin haze showed them plainly
        public const float Tile = 64f;            // metres: the switching grid
        // 2026-11-11 (the user: "for each building ... a lower quality version that's there until you get closer"): textured
        // proxies. Each tile's props (their last LODs, unsimplified) become one mesh with one baked atlas: every prop
        // unwrapped (Unity's unwrapper, per source mesh) and its real GW2 materials drawn into the atlas through the
        // shader's Meta pass (base colour with the projector tops, alpha = the cut-out; _CmProxyBake), so the stand-in
        // reads as the real thing and can take over much nearer: TexturedNear. Big props and cut-out trees go in too.
        public static bool Textured = true;
        public const float TexturedNear = 60f;
        public const int AtlasSize = 1024;
        // 2026-11-12 (the user: "8ms max everywhere"; the profiler: 8.2 of 12.4 ms in draw submission, big props ~3.5 ms of
        // it): a second pass for the props of KeepRealSize m and more, which the small pass leaves real. Its own tiles,
        // container, switcher and 2048 px atlases (the cliffs' texel density), switching at BigNear.
        public const float BigNear = 150f;
        public const int BigAtlasSize = 2048;
        static bool bigPass;
        static int Atlas => bigPass ? BigAtlasSize : AtlasSize;
        static string Container => bigPass ? ContainerName + " (big)" : ContainerName;
        static string Switcher => bigPass ? SwitcherName + " (big)" : SwitcherName;

        [MenuItem("Castlemist/Build Big Prop Proxies (25 m+ props, from 150 m)")]
        static void BigMenu() { Debug.Log("CASTLEMIST " + BuildBig(BigNear)); }

        /// The big-prop pass (see BigNear): props KeepRealSize m and more as textured stand-ins beyond @p near.
        public static string BuildBig(float near)
        {
            bigPass = true;
            try { return Build(near, true); }
            finally { bigPass = false; }
        }
        public const float MaxTexelsPerMetre = 24f;
        public const string ContainerName = "GW2 Proxies";

        class Tiled
        {
            public readonly List<MeshRenderer> Geo = new List<MeshRenderer>();
            public readonly List<Renderer> Off = new List<Renderer>();
            public readonly List<Animator> Anims = new List<Animator>();
            public readonly List<GameObject> Particles = new List<GameObject>();
            public Bounds B;
        }

        [MenuItem("Castlemist/Build Cell Proxies (far cells as one mesh)")]
        public static void Menu() { Debug.Log("CASTLEMIST " + Build(NearDistance, true)); }

        [MenuItem("Castlemist/Remove Cell Proxies")]
        public static void RemoveMenu() { Debug.Log("CASTLEMIST " + Remove()); }

        /// @p cutout: cut-out props (palms, nets, railings) go in as solid shapes too (their mean colour over
        /// the texels they keep); without, they stay real at every distance.
        public static string Build(float near, bool cutout)
        {
            if (Textured && !bigPass && near >= NearDistance) near = TexturedNear;
            foreach (Mesh bm in bakeMeshes.Values) if (bm != null) Object.DestroyImmediate(bm);
            bakeMeshes.Clear();
            bakeAreas.Clear();
            string root = Path.GetDirectoryName(EditorSceneManager.GetActiveScene().path)?.Replace('\\', '/');
            if (string.IsNullOrEmpty(root) || !File.Exists(root + "/manifest.json")) return "proxies: the open scene is not in a castlemist export folder";
            GameObject mapRoot = EditorSceneManager.GetActiveScene().GetRootGameObjects()
                .FirstOrDefault(g => g.name.StartsWith("GW2_") && g.name.Substring(4).All(char.IsDigit));
            GameObject envRoot = ImmersiveLighting.EnvRoot();
            Type sw = SceneSetup.FindType("Castlemist.GW2CellSwitcher");
            if (mapRoot == null || envRoot == null) return "proxies: no GW2_<id> map root / environment root";
            if (sw == null) return "proxies: GW2CellSwitcher is not compiled (UdonSharp, CASTLEMIST_VRC)";
            Remove();
            string dir = Folder(root, bigPass ? "Meshes/ProxiesBig" : "Meshes/Proxies");
            var mat = ProxyMaterial(root);
            var colours = new Dictionary<Material, Color>();
            smalls.Clear();
            coverage.Clear();
            int keptReal = 0;

            // Placements by Tile-metre XZ tile (2026-10-26: GW2 cells are ~300 m across; switched per cell,
            // the one you stand in drew all its props). Animated ones contribute their Animators (frozen
            // far away), doors and demolishables excepted.
            Type door = SceneSetup.FindType("Castlemist.GW2ProximityDoor"), demolish = SceneSetup.FindType("Castlemist.GW2Demolishable");
            var tiles = new Dictionary<Vector3Int, Tiled>();   // (x, group, z): group 0 the map, k > 0 the k-th homestead layout
            // Props on map layers (festivals) switch at runtime: never merged, or a hidden festival would
            // still stand in the far tiles.
            var layered = new HashSet<GameObject>();
            Type layerType = SceneSetup.FindType("Castlemist.GW2MapLayer");
            if (layerType != null)
                foreach (Component l in Object.FindObjectsByType(layerType, FindObjectsInactive.Include, FindObjectsSortMode.None))
                    if (layerType.GetField("objects")?.GetValue(l) is GameObject[] objs) foreach (GameObject o in objs) if (o != null) layered.Add(o);
            // 2026-11-10: what an area switch (AreaSwitches: a cave's insides) drives stays out of the proxies and the tiles
            HashSet<Object> areaDriven = AreaSwitches.Driven();
            // 2026-11-12 (the user: "8ms max everywhere"): the homestead layouts' decorations get stand-ins too, per layout
            // (their tiles under the layout, so they show and hide with it). Every layout is switched on while building.
            var cellList = new List<(Transform cell, int group)>();
            foreach (Transform c0 in mapRoot.transform) if (c0.name.StartsWith("Cell_")) cellList.Add((c0, 0));
            var layerRoots = new List<Transform>();
            var layerWasActive = new List<bool>();
            GameObject homes = EditorSceneManager.GetActiveScene().GetRootGameObjects().FirstOrDefault(g => g.name == HomesteadLayers.GroupName);
            if (homes != null)
                foreach (Transform l in homes.transform)
                {
                    if (!l.name.StartsWith(HomesteadLayers.Prefix)) continue;
                    layerRoots.Add(l);
                    layerWasActive.Add(l.gameObject.activeSelf);
                    l.gameObject.SetActive(true);
                    foreach (Transform c0 in l) if (c0.name.StartsWith("Cell_")) cellList.Add((c0, layerRoots.Count));
                }
            try
            {
            foreach (var (cell, gi) in cellList)
            {
                Transform props = cell.Find("Props");
                if (props == null) continue;
                // 2026-11-10: LayoutMerge.MergeCells puts a cell's small props, merged, under its "GW2 Merged" (the originals
                // disabled, so not taken here): its clusters count as placements
                var places = props.Cast<Transform>().ToList();
                Transform merged = cell.Find("GW2 Merged");
                if (merged == null && gi > 0) merged = layerRoots[gi - 1].Find("GW2 Merged");   // LayoutMerge puts a layout's under its root
                if (merged != null) places.AddRange(merged.Cast<Transform>());
                foreach (Transform inst in places)
                {
                    if (!inst.gameObject.activeInHierarchy) continue;
                    // Every placement's particle systems (top ones) switch off with a far tile.
                    var pss = inst.GetComponentsInChildren<ParticleSystem>(true)
                        .Where(ps => ps.transform.parent == null || ps.transform.parent.GetComponentInParent<ParticleSystem>(true) == null)
                        .Select(ps => ps.gameObject).Where(o => !areaDriven.Contains(o)).ToList();
                    if (pss.Count > 0 && !bigPass)
                    {
                        Bounds pb = new Bounds(inst.position, Vector3.one);
                        var pkey = new Vector3Int(Mathf.FloorToInt(pb.center.x / Tile), gi, Mathf.FloorToInt(pb.center.z / Tile));
                        if (!tiles.TryGetValue(pkey, out Tiled pt)) tiles[pkey] = pt = new Tiled { B = pb };
                        pt.B.Encapsulate(pb);
                        pt.Particles.AddRange(pss);
                    }
                    bool animated = inst.GetComponentInChildren<Animator>(true) != null || inst.GetComponentInChildren<Animation>(true) != null;
                    List<MeshRenderer> solid = animated || layered.Contains(inst.gameObject) ? new List<MeshRenderer>()
                        : inst.GetComponentsInChildren<MeshRenderer>(false).Where(r => r.enabled && !areaDriven.Contains(r) && Solid(r, cutout) && r.GetComponent<MeshFilter>() != null && r.GetComponent<MeshFilter>().sharedMesh != null).ToList();
                    bool special = (door != null && inst.GetComponentInChildren(door, true) != null) || (demolish != null && inst.GetComponentInChildren(demolish, true) != null);
                    var anims = animated && !special && !bigPass ? inst.GetComponentsInChildren<Animator>(true).ToList() : new List<Animator>();
                    // Ambient animation can stop evaluating when its renderers are invisible. Keep its
                    // state across distance/parent disable cycles; gameplay doors and demolishables
                    // were excluded above and retain their controller behaviour.
                    foreach (Animator ambient in anims)
                    {
                        Undo.RecordObject(ambient, "Configure ambient distance culling");
                        ambient.keepAnimatorStateOnDisable = true;
                        ambient.cullingMode = AnimatorCullingMode.CullCompletely;
                        EditorUtility.SetDirty(ambient);
                    }
                    if (solid.Count == 0 && anims.Count == 0) continue;
                    var rs = solid.Count > 0 ? solid.Cast<Renderer>().ToList() : inst.GetComponentsInChildren<Renderer>(false).ToList();
                    if (rs.Count == 0) continue;
                    Bounds b = rs[0].bounds;
                    foreach (Renderer r in rs) b.Encapsulate(r.bounds);
                    if (solid.Count > 0 && b.size.magnitude < MinSize) { solid.Clear(); if (anims.Count == 0) continue; }
                    if (bigPass && b.size.magnitude < KeepRealSize) continue;
                    if (!bigPass && solid.Count > 0 && b.size.magnitude >= KeepRealSize)   // 2026-11-11: textured too: a cliff filling the view read blotchy from a 1024 px tile atlas
                    {
                        LODGroup big = inst.GetComponent<LODGroup>();
                        if (big != null)
                        {
                            LOD[] bl = big.GetLODs();
                            if (bl.Length > 0 && bl[bl.Length - 1].screenRelativeTransitionHeight > FarCullHeight)
                            {
                                bl[bl.Length - 1].screenRelativeTransitionHeight = FarCullHeight;
                                for (int k = bl.Length - 2; k >= 0; --k)
                                    if (bl[k].screenRelativeTransitionHeight <= bl[k + 1].screenRelativeTransitionHeight) bl[k].screenRelativeTransitionHeight = bl[k + 1].screenRelativeTransitionHeight * 1.05f;
                                big.SetLODs(bl);
                                ++keptReal;
                            }
                        }
                        solid.Clear();
                        if (anims.Count == 0) continue;
                    }
                    var key = new Vector3Int(Mathf.FloorToInt(b.center.x / Tile), gi, Mathf.FloorToInt(b.center.z / Tile));
                    if (!tiles.TryGetValue(key, out Tiled t)) tiles[key] = t = new Tiled { B = b };
                    t.B.Encapsulate(b);
                    t.Anims.AddRange(anims);
                    if (solid.Count == 0) continue;
                    List<MeshRenderer> src = solid;
                    LODGroup g = inst.GetComponent<LODGroup>();
                    if (g != null)
                    {
                        LOD[] ls = g.GetLODs();
                        for (int i = ls.Length - 1; i >= 0; --i)
                        {
                            var lv = ls[i].renderers.OfType<MeshRenderer>().Where(r => solid.Contains(r)).ToList();
                            if (lv.Count > 0) { src = lv; break; }
                        }
                    }
                    t.Geo.AddRange(src);
                    t.Off.AddRange(solid);
                }
            }
            }
            finally { for (int li = 0; li < layerRoots.Count; ++li) layerRoots[li].gameObject.SetActive(layerWasActive[li]); }

            var container = new GameObject(Container);
            container.transform.SetParent(envRoot.transform, false);
            var proxies = new List<GameObject>();
            var rmin = new List<Vector2>();
            var rmax = new List<Vector2>();
            var start = new List<int>();
            var flat = new List<Renderer>();
            var astart = new List<int>();
            var aflat = new List<Animator>();
            var pstart = new List<int>();
            var pflat = new List<GameObject>();
            long tris = 0;
            int meshes = 0;
            var layerBoxes = new Dictionary<int, Transform>();
            Transform BoxOf(int gi)
            {
                if (gi == 0) return container.transform;
                if (layerBoxes.TryGetValue(gi, out Transform b0)) return b0;
                var lb = new GameObject(Container);
                lb.transform.SetParent(layerRoots[gi - 1], false);
                lb.transform.position = Vector3.zero; lb.transform.rotation = Quaternion.identity;
                lb.transform.localScale = new Vector3(1f / layerRoots[gi - 1].lossyScale.x, 1f / layerRoots[gi - 1].lossyScale.y, 1f / layerRoots[gi - 1].lossyScale.z);
                return layerBoxes[gi] = lb.transform;
            }
            foreach (var kv in tiles.OrderBy(k => k.Key.y).ThenBy(k => k.Key.z).ThenBy(k => k.Key.x))
            {
                Tiled t = kv.Value;
                string tname = "Tile_" + (kv.Key.y > 0 ? "L" + kv.Key.y + "_" : "") + kv.Key.x + "_" + kv.Key.z;
                GameObject go = null;
                if (t.Geo.Count > 0)
                {
                    go = new GameObject(ProxyName);
                    go.transform.SetParent(BoxOf(kv.Key.y), false);
                    go.transform.position = new Vector3((kv.Key.x + 0.5f) * Tile, t.B.center.y, (kv.Key.z + 0.5f) * Tile);
                    Material tileMat = mat;
                    Mesh mesh = Textured ? MergeTextured(t.Geo, go.transform, tname, dir, out tileMat) : Merge(t.Geo, go.transform, colours, tname);
                    if (mesh == null) { Object.DestroyImmediate(go); go = null; }
                    else
                    {
                        string path = dir + "/" + tname + ".asset";
                        if (AssetDatabase.LoadMainAssetAtPath(path) != null) AssetDatabase.DeleteAsset(path);
                        if (!Textured) MeshUtility.SetMeshCompression(mesh, ModelImporterMeshCompression.Medium);   // it quantizes UVs: not for the atlas
                        else SmallBuild.Compact(mesh);   // 20-byte vertex: 8-bit normal, 16-bit atlas UV (2026-11-12)
                        AssetDatabase.CreateAsset(mesh, path);
                        go.AddComponent<MeshFilter>().sharedMesh = mesh;
                        var mr = go.AddComponent<MeshRenderer>();
                        mr.sharedMaterial = tileMat;
                        mr.shadowCastingMode = ShadowCastingMode.Off;
                        mr.receiveShadows = false;
                        mr.lightProbeUsage = LightProbeUsage.Off;
                        mr.reflectionProbeUsage = ReflectionProbeUsage.Off;
                        go.SetActive(false);
                        tris += mesh.triangles.LongLength / 3;
                        ++meshes;
                    }
                }
                if (go == null && t.Anims.Count == 0 && t.Particles.Count == 0) continue;
                proxies.Add(go);
                rmin.Add(new Vector2(t.B.min.x, t.B.min.z));
                rmax.Add(new Vector2(t.B.max.x, t.B.max.z));
                start.Add(flat.Count);
                if (go != null) flat.AddRange(t.Off);
                astart.Add(aflat.Count);
                aflat.AddRange(t.Anims);
                pstart.Add(pflat.Count);
                pflat.AddRange(t.Particles);
            }
            pstart.Add(pflat.Count);
            // The per-cell proxy meshes from before tiles.
            foreach (string g in AssetDatabase.FindAssets("Cell_ t:Mesh", new[] { dir })) AssetDatabase.DeleteAsset(AssetDatabase.GUIDToAssetPath(g));
            astart.Add(aflat.Count);
            start.Add(flat.Count);
            var s = new GameObject(Switcher);
            s.transform.SetParent(envRoot.transform, false);
            Component c = SceneSetup.AddUdonAware(s, sw);
            SceneSetup.SetField(c, "proxies", proxies.ToArray());
            SceneSetup.SetField(c, "rectMin", rmin.ToArray());
            SceneSetup.SetField(c, "rectMax", rmax.ToArray());
            SceneSetup.SetField(c, "cellStart", start.ToArray());
            SceneSetup.SetField(c, "renderers", flat.ToArray());
            SceneSetup.SetField(c, "animStart", astart.ToArray());
            SceneSetup.SetField(c, "animators", aflat.ToArray());
            SceneSetup.SetField(c, "particleStart", pstart.ToArray());
            SceneSetup.SetField(c, "particles", pflat.ToArray());
            SceneSetup.SetField(c, "nearDistance", near);
            SceneSetup.CopyProxyToUdon(c);
            AssetDatabase.SaveAssets();
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return "proxies: " + proxies.Count + " tile(s) of " + Tile + " m (" + meshes + " proxy mesh(es), " + tris + " triangle(s)), " + flat.Count +
                   " renderer(s) stood in for, " + aflat.Count + " animator(s) frozen and " + pflat.Count + " particle system(s) off far away; real props within " + near + " m; " + keptReal + " big prop(s) (" + KeepRealSize + " m+) kept real at every distance";
        }

        public static string Remove()
        {
            int n = 0;
            foreach (MeshRenderer r in Object.FindObjectsByType<MeshRenderer>(FindObjectsInactive.Include, FindObjectsSortMode.None))
                if (r != null && r.name == ProxyName && r.transform.parent != null && r.transform.parent.name.StartsWith("Cell_"))
                {
                    Object.DestroyImmediate(r.gameObject);
                    ++n;
                }
            GameObject envRoot = ImmersiveLighting.EnvRoot();
            Transform box = envRoot != null ? envRoot.transform.Find(Container) : null;
            if (box != null) { n += box.childCount; Object.DestroyImmediate(box.gameObject); }
            // 2026-11-12: the homestead layouts' own stand-in boxes
            foreach (Transform t in Object.FindObjectsByType<Transform>(FindObjectsInactive.Include, FindObjectsSortMode.None).Where(t => t != null && t.name == Container).ToList())
                if (t != null) { n += t.childCount; Object.DestroyImmediate(t.gameObject); }
            Transform s = envRoot != null ? envRoot.transform.Find(Switcher) : null;
            if (s != null) Object.DestroyImmediate(s.gameObject);
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return "proxies: " + n + " removed" + (s != null ? ", switcher removed" : "");
        }

        static bool Solid(Renderer r, bool cutout)
        {
            Material[] ms = r.sharedMaterials;
            if (ms.Length == 0) return false;
            foreach (Material m in ms)
            {
                if (m == null || m.shader == null) return false;
                string n = ShaderLock.BaseShaderName(m);
                if (n != "Castlemist/GW2" && n != "Castlemist/GW2 Tessellated") return false;
                if (m.renderQueue >= (cutout ? (int)RenderQueue.GeometryLast + 1 : (int)RenderQueue.AlphaTest)) return false;
                // 2026-11-21 (the user: water at a distance turns into white squares): the blended-with-clip preset (TransClipping,
                // queue AlphaTest + 10: falls, river sheets, ripples, still water 56168) is see-through, not a cut-out: baked
                // into a proxy it became an opaque white sheet. Only true cut-outs (<= AlphaTest) count as solid.
                if (m.renderQueue > (int)RenderQueue.AlphaTest) return false;
                // 2026-10-26: leaf and branch cards (most of the texture cut away) became solid quads and
                // triangles far away (Mad King's Labyrinth's trees): they stay real, culled by their LODs
                if (!Textured && m.renderQueue >= (int)RenderQueue.AlphaTest && Coverage(m) < SparseCoverage) return false;
            }
            return true;
        }

        const float SparseCoverage = 0.5f;
        static readonly Dictionary<Material, float> coverage = new Dictionary<Material, float>();

        /// The share of @p m's _MainTex (at TexSize px) its alpha test keeps (alpha >= _Cutoff); 1 without one.
        static float Coverage(Material m)
        {
            if (coverage.TryGetValue(m, out float c)) return c;
            c = 1f;
            Texture src = m.HasProperty("_MainTex") ? m.GetTexture("_MainTex") : null;
            if (src != null)
            {
                var rt = RenderTexture.GetTemporary(TexSize, TexSize, 0, RenderTextureFormat.ARGB32, RenderTextureReadWrite.Linear);
                Graphics.Blit(src, rt);
                var prev = RenderTexture.active;
                RenderTexture.active = rt;
                var tex = new Texture2D(TexSize, TexSize, TextureFormat.RGBA32, false, true);
                tex.ReadPixels(new Rect(0, 0, TexSize, TexSize), 0, 0);
                tex.Apply();
                RenderTexture.active = prev;
                RenderTexture.ReleaseTemporary(rt);
                float cut = m.HasProperty("_Cutoff") ? m.GetFloat("_Cutoff") : 0.5f;
                int kept = 0;
                Color[] px = tex.GetPixels();
                foreach (Color p in px) if (p.a >= cut) ++kept;
                c = (float)kept / px.Length;
                Object.DestroyImmediate(tex);
            }
            coverage[m] = c;
            return c;
        }

        static readonly Dictionary<Mesh, Mesh> bakeMeshes = new Dictionary<Mesh, Mesh>();   // source -> its copy with uv2 = a unique unwrap (null: failed)
        static readonly Dictionary<Mesh, float> bakeAreas = new Dictionary<Mesh, float>();

        /// @p src's copy whose TEXCOORD1 is a unique unwrap (Unity's unwrapper; it may split vertices), and its local area.
        static Mesh BakeMesh(Mesh src, float scale, out float area)
        {
            if (bakeMeshes.TryGetValue(src, out Mesh c)) { area = c != null ? bakeAreas[src] : 0f; return c; }
            c = Object.Instantiate(src);
            c.name = src.name + " (bake)";
            // 2026-11-12 (~100 MB build): triangles only, seams and borders locked (MeshSimplify): every channel stays exact
            MeshSimplify.Simplify(c, (bigPass ? SmallBuild.BigError : SmallBuild.SmallError) / Mathf.Max(scale, 1e-4f));   // metres -> mesh units
            bool ok = false;
            try { ok = Unwrapping.GenerateSecondaryUVSet(c); } catch (System.Exception) { ok = false; }
            Vector2[] u = ok ? c.uv2 : null;
            if (u == null || u.Length != c.vertexCount || c.vertexCount == 0) { Object.DestroyImmediate(c); bakeMeshes[src] = null; area = 0f; return null; }
            Vector3[] v = c.vertices;
            double a = 0;
            for (int sub = 0; sub < c.subMeshCount; ++sub)
            {
                if (c.GetTopology(sub) != MeshTopology.Triangles) continue;
                int[] t = c.GetTriangles(sub);
                for (int i = 0; i + 2 < t.Length; i += 3) a += Vector3.Cross(v[t[i + 1]] - v[t[i]], v[t[i + 2]] - v[t[i]]).magnitude * 0.5;
            }
            bakeMeshes[src] = c;
            bakeAreas[src] = area = (float)a;
            return c;
        }

        sealed class BakeItem { public MeshRenderer R; public Mesh M; public float Side; public RectInt Rect; }

        /// Squares of @p items' Side x @p density px (largest first) on shelves in an AtlasSize square; false when they do not fit.
        static bool Pack(List<BakeItem> items, float density)
        {
            const int pad = 2;
            int x = pad, y = pad, row = 0;
            foreach (BakeItem it in items)
            {
                int s = Mathf.Clamp(Mathf.CeilToInt(it.Side * density), 8, Atlas - 2 * pad);
                if (x + s + pad > Atlas) { x = pad; y += row + pad; row = 0; }
                if (y + s + pad > Atlas) return false;
                it.Rect = new RectInt(x, y, s, s);
                x += s + pad;
                row = Mathf.Max(row, s);
            }
            return true;
        }

        /// @p rs as one mesh in @p frame's space with uv0 into a baked atlas (Meshes/Proxies/[name].png), and its material.
        static Mesh MergeTextured(List<MeshRenderer> rs, Transform frame, string name, string dir, out Material mat)
        {
            mat = null;
            var foliage = rs.Where(FoliageProxyBatches.PreserveTextures).ToList();
            FoliageProxyBatches.Build(foliage, frame, dir, name);
            rs = rs.Where(r => !FoliageProxyBatches.PreserveTextures(r)).ToList();
            if (rs.Count == 0 && foliage.Count > 0)
            {
                mat = foliage[0].sharedMaterial;
                return new Mesh { name = "Proxy_" + name }; // The child batches are the entire stand-in.
            }
            var items = new List<BakeItem>();
            foreach (MeshRenderer r in rs)
            {
                MeshFilter mf = r.GetComponent<MeshFilter>();
                Mesh src = mf != null ? mf.sharedMesh : null;
                if (src == null) continue;
                Vector3 ls = r.transform.lossyScale;
                float scale = Mathf.Max(Mathf.Abs(ls.x), Mathf.Abs(ls.y), Mathf.Abs(ls.z));
                Mesh c = BakeMesh(src, scale, out float area);
                if (c == null) continue;
                items.Add(new BakeItem { R = r, M = c, Side = Mathf.Sqrt(Mathf.Max(area, 1e-6f)) * scale });
            }
            if (items.Count == 0)
            {
                if (foliage.Count == 0) return null;
                mat = foliage[0].sharedMaterial;
                return new Mesh { name = "Proxy_" + name };
            }
            items.Sort((a, b) => b.Side.CompareTo(a.Side));
            float lo = 0.01f, hi = MaxTexelsPerMetre;
            if (!Pack(items, hi))
            {
                for (int k = 0; k < 24; ++k) { float mid = (lo + hi) / 2; if (Pack(items, mid)) lo = mid; else hi = mid; }
                if (!Pack(items, lo)) return null;
            }

            // The atlas: each item's materials through the GW2 Meta pass, into its rect (viewport).
            var rt = new RenderTexture(Atlas, Atlas, 0, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            var cmd = new UnityEngine.Rendering.CommandBuffer { name = "castlemist proxy bake" };
            cmd.SetRenderTarget(rt);
            cmd.ClearRenderTarget(false, true, Color.clear);
            cmd.SetViewProjectionMatrices(Matrix4x4.identity, GL.GetGPUProjectionMatrix(Matrix4x4.Ortho(0, 1, 0, 1, -1, 1), true));
            cmd.SetGlobalVector("unity_MetaVertexControl", new Vector4(1, 0, 0, 0));
            cmd.SetGlobalVector("unity_MetaFragmentControl", new Vector4(1, 0, 0, 0));
            cmd.SetGlobalVector("unity_LightmapST", new Vector4(1, 1, 0, 0));
            cmd.SetGlobalFloat("_CmProxyBake", 1f);
            foreach (BakeItem it in items)
            {
                cmd.SetViewport(new Rect(it.Rect.x, it.Rect.y, it.Rect.width, it.Rect.height));
                Material[] ms = it.R.sharedMaterials;
                for (int sub = 0; sub < it.M.subMeshCount; ++sub)
                {
                    Material m = sub < ms.Length ? ms[sub] : null;
                    if (m == null || it.M.GetTopology(sub) != MeshTopology.Triangles) continue;
                    int pass = m.FindPass("META");
                    if (pass < 0) continue;
                    cmd.DrawMesh(it.M, it.R.transform.localToWorldMatrix, m, sub, pass);
                }
            }
            cmd.SetGlobalFloat("_CmProxyBake", 0f);
            Graphics.ExecuteCommandBuffer(cmd);
            cmd.Release();
            var prev = RenderTexture.active;
            RenderTexture.active = rt;
            var atlas = new Texture2D(Atlas, Atlas, TextureFormat.RGBA32, false, false);
            atlas.ReadPixels(new Rect(0, 0, Atlas, Atlas), 0, 0);
            atlas.Apply();
            RenderTexture.active = prev;
            rt.Release();
            Object.DestroyImmediate(rt);
            Color32[] px = atlas.GetPixels32();
            Dilate(px, Atlas, 8);
            atlas.SetPixels32(px);
            string texPath = dir + "/" + name + ".png";
            File.WriteAllBytes(texPath, atlas.EncodeToPNG());
            Object.DestroyImmediate(atlas);
            AssetDatabase.ImportAsset(texPath);
            if (AssetImporter.GetAtPath(texPath) is TextureImporter ti)
            {
                ti.sRGBTexture = true;
                ti.alphaSource = TextureImporterAlphaSource.FromInput;
                ti.alphaIsTransparency = false;
                ti.wrapMode = TextureWrapMode.Clamp;
                ti.mipmapEnabled = true;
                ti.mipMapsPreserveCoverage = true;      // cut-outs (leaves) keep their coverage in the smaller mips
                ti.alphaTestReferenceValue = 0.5f;
                ti.maxTextureSize = Atlas;
                ti.anisoLevel = 4;
                ti.textureCompression = TextureImporterCompression.Compressed;
                ti.crunchedCompression = true;
                ti.compressionQuality = 60;
                ti.SaveAndReimport();
            }
            string matPath = dir + "/" + name + ".mat";
            mat = AssetDatabase.LoadAssetAtPath<Material>(matPath);
            if (mat == null) { mat = new Material(Shader.Find("Castlemist/GW2 Proxy Textured")) { enableInstancing = true }; AssetDatabase.CreateAsset(mat, matPath); }
            mat.shader = Shader.Find("Castlemist/GW2 Proxy Textured");
            mat.SetTexture("_MainTex", AssetDatabase.LoadAssetAtPath<Texture2D>(texPath));
            EditorUtility.SetDirty(mat);

            // The mesh: every item in the frame, uv0 = its unwrap in its atlas rect.
            var v = new List<Vector3>(); var n = new List<Vector3>(); var uv = new List<Vector2>(); var idx = new List<int>();
            Matrix4x4 toFrame = frame.worldToLocalMatrix;
            foreach (BakeItem it in items)
            {
                Matrix4x4 M = toFrame * it.R.transform.localToWorldMatrix;
                Matrix4x4 N = M.inverse.transpose;
                Vector3[] mv = it.M.vertices; Vector3[] mn = it.M.normals; Vector2[] mu = it.M.uv2;
                bool flip = M.determinant < 0;
                var at = new int[mv.Length];   // only the vertices a (simplified) triangle still uses
                for (int i = 0; i < at.Length; ++i) at[i] = -1;
                int Use(int i)
                {
                    if (at[i] >= 0) return at[i];
                    at[i] = v.Count;
                    v.Add(M.MultiplyPoint3x4(mv[i]));
                    n.Add(mn.Length == mv.Length ? N.MultiplyVector(mn[i]).normalized : Vector3.up);
                    uv.Add(new Vector2((it.Rect.x + mu[i].x * it.Rect.width) / Atlas, (it.Rect.y + mu[i].y * it.Rect.height) / Atlas));
                    return at[i];
                }
                for (int sub = 0; sub < it.M.subMeshCount; ++sub)
                {
                    if (it.M.GetTopology(sub) != MeshTopology.Triangles) continue;
                    int[] t = it.M.GetTriangles(sub);
                    for (int i = 0; i + 2 < t.Length; i += 3)
                    {
                        idx.Add(Use(t[i])); idx.Add(Use(t[flip ? i + 2 : i + 1])); idx.Add(Use(t[flip ? i + 1 : i + 2]));
                    }
                }
            }
            if (idx.Count == 0) return null;
            var mesh = new Mesh { name = "Proxy_" + name, indexFormat = IndexFormat.UInt32 };
            mesh.SetVertices(v);
            mesh.SetNormals(n);
            mesh.SetUVs(0, uv);
            mesh.SetTriangles(idx, 0);
            mesh.RecalculateBounds();
            MeshUtility.Optimize(mesh);
            return mesh;
        }

        /// Colour spreads @p passes texels into the texels nothing was drawn on (alpha 0), so mips and bilinear
        /// sampling at a chart's edge read the chart, not black.
        static void Dilate(Color32[] px, int size, int passes)
        {
            var src = new Color32[px.Length];
            for (int pass = 0; pass < passes; ++pass)
            {
                System.Array.Copy(px, src, px.Length);
                for (int y = 0; y < size; ++y)
                    for (int x = 0; x < size; ++x)
                    {
                        int i = y * size + x;
                        if (src[i].a != 0) continue;
                        int r = 0, g = 0, b = 0, a = 0, k = 0;
                        for (int d = 0; d < 4; ++d)
                        {
                            int nx = x + (d == 0 ? 1 : d == 1 ? -1 : 0), ny = y + (d == 2 ? 1 : d == 3 ? -1 : 0);
                            if (nx < 0 || ny < 0 || nx >= size || ny >= size) continue;
                            Color32 c = src[ny * size + nx];
                            if (c.a == 0) continue;
                            r += c.r; g += c.g; b += c.b; a = Mathf.Max(a, c.a); ++k;
                        }
                        if (k > 0) px[i] = new Color32((byte)(r / k), (byte)(g / k), (byte)(b / k), (byte)a);
                    }
            }
            // 2026-11-11 (the user's shredded cliffs): what is still empty becomes opaque, in the atlas's mean colour. Left at
            // alpha 0, the gaps between charts bled into the charts in the smaller mips, the alpha fell under the cut-off
            // and distant rock was cut full of holes. Only real cut-outs (alpha 0.2) stay transparent.
            long sr = 0, sg = 0, sb = 0, n = 0;
            for (int i = 0; i < px.Length; ++i) if (px[i].a > 128) { sr += px[i].r; sg += px[i].g; sb += px[i].b; ++n; }
            var fill = n > 0 ? new Color32((byte)(sr / n), (byte)(sg / n), (byte)(sb / n), 255) : new Color32(128, 128, 128, 255);
            for (int i = 0; i < px.Length; ++i) if (px[i].a == 0) px[i] = fill;
        }

        /// @p rs merged into one mesh in @p frame's space, vertex-coloured per submesh material.
        static Mesh Merge(List<MeshRenderer> rs, Transform frame, Dictionary<Material, Color> colours, string name)
        {
            var v = new List<Vector3>();
            var n = new List<Vector3>();
            var col = new List<Color>();
            var idx = new List<int>();
            Matrix4x4 toFrame = frame.worldToLocalMatrix;
            foreach (MeshRenderer r in rs)
            {
                MeshFilter f = r.GetComponent<MeshFilter>();
                Mesh m = f != null ? f.sharedMesh : null;
                if (m == null) continue;
                Matrix4x4 M = toFrame * r.transform.localToWorldMatrix;
                Matrix4x4 N = M.inverse.transpose;
                Vector3[] mv = m.vertices;
                Vector3[] mn = m.normals;
                if (mv.Length == 0) continue;
                Material[] mats = r.sharedMaterials;
                Vector2[] uv = m.uv;
                bool hasUv = uv != null && uv.Length == mv.Length;
                for (int sub = 0; sub < m.subMeshCount; ++sub)
                {
                    if (m.GetTopology(sub) != MeshTopology.Triangles) continue;
                    Material sm = sub < mats.Length ? mats[sub] : null;
                    Color c = Mean(sm, colours);
                    Tex small = hasUv ? Small(sm) : null;
                    int[] t = m.GetTriangles(sub);
                    // Only the vertices this submesh uses, renumbered.
                    var map = new Dictionary<int, int>();
                    foreach (int i in t)
                    {
                        if (map.TryGetValue(i, out int j)) { idx.Add(j); continue; }
                        j = v.Count;
                        map[i] = j;
                        v.Add(M.MultiplyPoint3x4(mv[i]));
                        n.Add(mn.Length == mv.Length ? N.MultiplyVector(mn[i]).normalized : Vector3.up);
                        col.Add(small != null ? small.At(uv[i]) : c);
                        idx.Add(j);
                    }
                }
            }
            if (idx.Count == 0) return null;
            // The cell's frame is in GW2 units (the map root scales 0.0254): the grid in metres.
            Simplify(v, n, col, idx, Cluster / Mathf.Max(Mathf.Abs(frame.lossyScale.x), 1e-6f));
            if (idx.Count == 0) return null;
            var mesh = new Mesh { name = "Proxy_" + name, indexFormat = IndexFormat.UInt32 };
            mesh.SetVertices(v);
            mesh.SetNormals(n);
            mesh.SetColors(col);
            mesh.SetTriangles(idx, 0);
            mesh.RecalculateBounds();
            MeshUtility.Optimize(mesh);
            return mesh;
        }

        /// Vertex clustering in place: every vertex snaps to the mean of its @p size grid cell; triangles
        /// with two corners in one cell, and repeats, are dropped.
        static void Simplify(List<Vector3> v, List<Vector3> n, List<Color> col, List<int> idx, float size)
        {
            var cellOf = new Dictionary<Vector3Int, int>();
            var remap = new int[v.Count];
            var pos = new List<Vector3>(); var nor = new List<Vector3>(); var c = new List<Color>(); var cnt = new List<int>();
            for (int i = 0; i < v.Count; ++i)
            {
                var k = new Vector3Int(Mathf.FloorToInt(v[i].x / size), Mathf.FloorToInt(v[i].y / size), Mathf.FloorToInt(v[i].z / size));
                if (!cellOf.TryGetValue(k, out int j))
                {
                    j = pos.Count;
                    cellOf[k] = j;
                    pos.Add(Vector3.zero); nor.Add(Vector3.zero); c.Add(Color.clear); cnt.Add(0);
                }
                pos[j] += v[i]; nor[j] += n[i]; c[j] += col[i]; cnt[j]++;
                remap[i] = j;
            }
            var seen = new HashSet<(int, int, int)>();
            var outIdx = new List<int>(idx.Count / 4);
            for (int t = 0; t + 2 < idx.Count; t += 3)
            {
                int a = remap[idx[t]], b = remap[idx[t + 1]], d = remap[idx[t + 2]];
                if (a == b || b == d || a == d) continue;
                // One key per triangle whatever corner it starts at (winding kept).
                (int, int, int) key = a < b && a < d ? (a, b, d) : b < d ? (b, d, a) : (d, a, b);
                if (!seen.Add(key)) continue;
                outIdx.Add(a); outIdx.Add(b); outIdx.Add(d);
            }
            v.Clear(); n.Clear(); col.Clear();
            for (int j = 0; j < pos.Count; ++j)
            {
                v.Add(pos[j] / cnt[j]);
                n.Add(nor[j].sqrMagnitude > 1e-12f ? nor[j].normalized : Vector3.up);
                Color m = c[j] / cnt[j]; m.a = 1f;
                col.Add(m);
            }
            idx.Clear();
            idx.AddRange(outIdx);
        }

        /// A material's _MainTex at TexSize px, read linear (x _Color), sampled per vertex: the proxies keep
        /// their textures' colours (stone, roofs, wood) at no draw cost, not one mean per material.
        const int TexSize = 32;
        static readonly Dictionary<Material, Tex> smalls = new Dictionary<Material, Tex>();

        class Tex
        {
            public Color[] Px;
            public Vector4 St = new Vector4(1, 1, 0, 0);
            public Color At(Vector2 uv)
            {
                float u = uv.x * St.x + St.z, v = uv.y * St.y + St.w;
                int x = (int)((u - Mathf.Floor(u)) * TexSize) % TexSize, y = (int)((v - Mathf.Floor(v)) * TexSize) % TexSize;
                return Px[y * TexSize + x];
            }
        }

        static Tex Small(Material m)
        {
            if (m == null) return null;
            if (smalls.TryGetValue(m, out Tex t)) return t;
            Texture src = m.HasProperty("_MainTex") ? m.GetTexture("_MainTex") : null;
            if (src == null) { smalls[m] = null; return null; }
            var rt = RenderTexture.GetTemporary(TexSize, TexSize, 0, RenderTextureFormat.ARGB32, RenderTextureReadWrite.Linear);
            Graphics.Blit(src, rt);
            var prev = RenderTexture.active;
            RenderTexture.active = rt;
            var tex = new Texture2D(TexSize, TexSize, TextureFormat.RGBA32, false, true);
            tex.ReadPixels(new Rect(0, 0, TexSize, TexSize), 0, 0);
            tex.Apply();
            RenderTexture.active = prev;
            RenderTexture.ReleaseTemporary(rt);
            Color tint = (m.HasProperty("_Color") ? m.GetColor("_Color").linear : Color.white) * CastlemistMaterials.LayerBaseTint(m).linear;
            t = new Tex { Px = tex.GetPixels(), St = m.GetTextureScale("_MainTex") is Vector2 sc && m.GetTextureOffset("_MainTex") is Vector2 of ? new Vector4(sc.x, sc.y, of.x, of.y) : new Vector4(1, 1, 0, 0) };
            for (int i = 0; i < t.Px.Length; ++i) { Color p = t.Px[i] * tint; p.a = 1f; t.Px[i] = p; }
            Object.DestroyImmediate(tex);
            smalls[m] = t;
            return t;
        }

        /// @p m's mean _MainTex colour (linear, the texture's smallest mip by a 4x4 blit) x _Color.
        static Color Mean(Material m, Dictionary<Material, Color> cache)
        {
            if (m == null) return Color.grey;
            if (cache.TryGetValue(m, out Color c)) return c;
            c = Color.white;
            Texture t = m.HasProperty("_MainTex") ? m.GetTexture("_MainTex") : null;
            if (t != null)
            {
                var rt = RenderTexture.GetTemporary(4, 4, 0, RenderTextureFormat.ARGB32, RenderTextureReadWrite.Linear);
                Graphics.Blit(t, rt);
                var prev = RenderTexture.active;
                RenderTexture.active = rt;
                var tex = new Texture2D(4, 4, TextureFormat.RGBA32, false, true);
                tex.ReadPixels(new Rect(0, 0, 4, 4), 0, 0);
                tex.Apply();
                RenderTexture.active = prev;
                RenderTexture.ReleaseTemporary(rt);
                // Cut-out: the texels it keeps (alpha-weighted); solid: all of them.
                bool cut = m.renderQueue >= (int)RenderQueue.AlphaTest;
                Color sum = Color.clear;
                float w = 0f;
                foreach (Color p in tex.GetPixels()) { float a = cut ? p.a : 1f; sum += p * a; w += a; }
                Object.DestroyImmediate(tex);
                c = w > 1e-4f ? sum / w : Color.grey;
            }
            if (m.HasProperty("_Color")) c *= m.GetColor("_Color").linear;
            c *= CastlemistMaterials.LayerBaseTint(m).linear;
            c.a = 1f;
            cache[m] = c;
            return c;
        }

        static Material ProxyMaterial(string root)
        {
            string path = root + "/Materials/GW2_Proxy.mat";
            var m = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (m != null) return m;
            m = new Material(Shader.Find("Castlemist/GW2 Proxy")) { enableInstancing = true };
            AssetDatabase.CreateAsset(m, path);
            return m;
        }

        static string Folder(string root, string rel)
        {
            string cur = root;
            foreach (string part in rel.Split('/'))
            {
                if (!AssetDatabase.IsValidFolder(cur + "/" + part)) AssetDatabase.CreateFolder(cur, part);
                cur += "/" + part;
            }
            return cur;
        }
    }
}
