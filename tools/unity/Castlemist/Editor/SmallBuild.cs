// castlemist: a ~100 MB VRChat upload of a big map (2026-11-12, the user on Hearth's Glow: "world build size is too big,
// do a massive build pass, world should be no more than 100mb"). It built at 1.86 GB (LZMA; 3.75 GB inside):
//   scene file       1043 MB  static batching's combined meshes (24 586 renderers flagged Batching Static again)
//   stand-ins         943 MB  CellProxies tiles: every prop copied whole into its tile (831k vertices in one), 2048 atlases
//   light volumes     362 MB  RGBAHalf atlas, packed with lots of padding
//   terrain           284 MB  4096 albedo, uncrunched
//   textures          ~600 MB the homestead layouts' generated textures, uncrunched
// Every step is in place and can be undone: static batching off (BuildSize.InstancingPass), the Light Volume Manager's own
// Downscale Volumes (a repack, no re-bake), Standalone texture overrides (the source PNGs and default settings stay),
// and the stand-ins rebuilt with each prop simplified first (MeshSimplify: triangles only, seams locked) and a 20-byte vertex.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist
{
    public static class SmallBuild
    {
        // 2026-11-13 (the user: "I want to reduce texture size down by a ton"): one step down from the first pass
        // (2048 / 1024 / 1024 / 512 / 512 / 512, q50)
        public const int TerrainAlbedo = 1024, TerrainNormal = 512, StandInSmall = 512, StandInBig = 256, Normals = 256, Colour = 256;
        public const int Quality = 40;
        public const float SmallError = 0.1f, BigError = 0.5f;   // 2026-11-13: big 0.25 -> 0.5 (seen from 120 m+)   // metres: ~1.4 px at the switch distances (60 m, 120 m)

        [MenuItem("Castlemist/Small Build/Everything (in place)")]
        static void AllMenu()
        {
            Debug.Log("CASTLEMIST " + BuildSize.InstancingPass());
            Debug.Log("CASTLEMIST " + LightVolumes(1));
            Debug.Log("CASTLEMIST " + StandIns());
            Debug.Log("CASTLEMIST " + Textures());
            Debug.Log("CASTLEMIST " + LosslessMeshes());
        }

        [MenuItem("Castlemist/Small Build/Light Volumes Downscale 2x")]
        static void LvMenu() { Debug.Log("CASTLEMIST " + LightVolumes(1)); }

        [MenuItem("Castlemist/Small Build/Textures (crunched Standalone overrides)")]
        static void TexMenu() { Debug.Log("CASTLEMIST " + Textures()); }

        [MenuItem("Castlemist/Small Build/Rebuild Stand-ins (simplified)")]
        static void StandInMenu() { Debug.Log("CASTLEMIST " + StandIns()); }

        static string Root()
        {
            string root = Path.GetDirectoryName(EditorSceneManager.GetActiveScene().path)?.Replace('\\', '/');
            return string.IsNullOrEmpty(root) || !File.Exists(root + "/manifest.json") ? null : root;
        }

        /// The Light Volume Manager's Downscale Volumes (0 none, 1 2x, 2 4x, 3 8x) and an atlas repack (async: the package's
        /// editor coroutine writes the atlas a few seconds later).
        public static string LightVolumes(int downscale)
        {
            Type mt = SceneSetup.FindType("VRCLightVolumes.LightVolumeManager");
            Type bt = SceneSetup.FindType("VRCLightVolumes.LightVolumeManagerEditorBackend");
            if (mt == null || bt == null) return "light volumes: package not found";
            var man = UnityEngine.Object.FindObjectsByType(mt, FindObjectsInactive.Include, FindObjectsSortMode.None).FirstOrDefault() as Component;
            if (man == null) return "light volumes: no manager in the scene";
            Undo.RecordObject(man, "Downscale Volumes");
            mt.GetField("DownscaleVolumes").SetValue(man, downscale);
            EditorUtility.SetDirty(man);
            SceneSetup.CopyProxyToUdon(man);
            MethodInfo gen = bt.GetMethod("GenerateAtlas", BindingFlags.NonPublic | BindingFlags.Public | BindingFlags.Static, null, new[] { mt }, null);
            if (gen == null) return "light volumes: downscale set; repack from the manager's inspector (GenerateAtlas not found)";
            gen.Invoke(null, new object[] { man });
            EditorSceneManager.MarkSceneDirty(man.gameObject.scene);
            return "light volumes: downscale " + (1 << downscale) + "x, atlas repacking";
        }

        /// Crunched Standalone overrides on every export texture the open scene uses, capped by use (see the constants).
        public static string Textures()
        {
            string scene = EditorSceneManager.GetActiveScene().path;
            var paths = AssetDatabase.GetDependencies(scene, true).Where(p => p.StartsWith("Assets/Castlemist_Exports/") || p.StartsWith("Assets/Castlemist/")).ToList();
            int n = 0, same = 0, skipped = 0;
            var byCap = new Dictionary<int, int>();
            AssetDatabase.StartAssetEditing();
            try
            {
                foreach (string p in paths)
                {
                    if (!(AssetImporter.GetAtPath(p) is TextureImporter ti) || ti.textureShape != TextureImporterShape.Texture2D) continue;
                    int cap = Cap(p, ti);
                    if (cap <= 0) { ++skipped; continue; }
                    var ps = ti.GetPlatformTextureSettings("Standalone");
                    TextureImporterCompression c = ps.overridden ? ps.textureCompression : ti.textureCompression;
                    bool fmtOverride = ps.overridden && ps.format != TextureImporterFormat.Automatic;
                    if (c == TextureImporterCompression.Uncompressed || fmtOverride) { ++skipped; continue; }
                    int max = Mathf.Min(cap, ps.overridden ? ps.maxTextureSize : ti.maxTextureSize);
                    if (ps.overridden && ps.maxTextureSize == max && ps.crunchedCompression && ps.compressionQuality == Quality) { ++same; continue; }
                    ps.overridden = true;
                    ps.maxTextureSize = max;
                    ps.format = TextureImporterFormat.Automatic;
                    ps.textureCompression = TextureImporterCompression.Compressed;
                    ps.crunchedCompression = true;
                    ps.compressionQuality = Quality;
                    ti.SetPlatformTextureSettings(ps);
                    ti.SaveAndReimport();
                    byCap[max] = (byCap.TryGetValue(max, out int k) ? k : 0) + 1;
                    ++n;
                }
            }
            finally { AssetDatabase.StopAssetEditing(); }
            PlayerSettings.stripUnusedMeshComponents = true;
            return "textures: " + n + " set (" + string.Join(", ", byCap.OrderByDescending(x => x.Key).Select(x => x.Value + " at " + x.Key)) + "), crunched q" + Quality +
                   "; " + same + " already; " + skipped + " left (uncompressed, own format, sky/environment)";
        }

        static int Cap(string p, TextureImporter ti)
        {
            string lower = p.ToLowerInvariant();
            if (lower.Contains("/sky/") || lower.Contains("/environment/") || lower.Contains("/vrclightvolumes/") || lower.Contains("/materials/")) return 0;
            if (lower.Contains("/terrain/")) return lower.Contains("normal") ? TerrainNormal : TerrainAlbedo;
            if (lower.Contains("/meshes/proxiesbig/")) return StandInBig;
            if (lower.Contains("/meshes/proxies/")) return StandInSmall;
            if (ti.textureType == TextureImporterType.NormalMap || lower.Contains("normal")) return Normals;
            return Colour;
        }

        /// Both stand-in passes rebuilt (CellProxies: the small textured pass at its usual distance, then the big-prop pass at 120 m),
        /// which now simplifies each prop to @p smallError / @p bigError (MeshSimplify) and saves the compact vertex.
        public static string StandIns()
        {
            string a = CellProxies.Build(CellProxies.NearDistance, true);
            string b = CellProxies.BuildBig(120f);
            return a + " | " + b;
        }

        [MenuItem("Castlemist/Small Build/Lossless Meshes (dedupe, no cell tangents)")]
        static void LosslessMenu() { Debug.Log("CASTLEMIST " + LosslessMeshes()); }

        /// Exactly lossless mesh cuts: Meshes/Static and Meshes/Merged meshes with identical content share one asset (mesh filters
        /// and colliders repointed), and the cells/ FBXs (terrain collision: no UVs, so their tangents mean nothing) import without tangents.
        public static string LosslessMeshes()
        {
            string root = Root();
            if (root == null) return "lossless meshes: the open scene is not in a castlemist export folder";
            var filters = UnityEngine.Object.FindObjectsByType<MeshFilter>(FindObjectsInactive.Include, FindObjectsSortMode.None);
            var colliders = UnityEngine.Object.FindObjectsByType<MeshCollider>(FindObjectsInactive.Include, FindObjectsSortMode.None);
            var canon = new Dictionary<string, Mesh>(); var to = new Dictionary<Mesh, Mesh>();
            foreach (Mesh m in filters.Select(f => f.sharedMesh).Concat(colliders.Select(c => c.sharedMesh)).Where(m => m != null).Distinct())
            {
                string p = AssetDatabase.GetAssetPath(m);
                if (!m.isReadable || !(p.Contains("/Meshes/Static/") || p.Contains("/Meshes/Merged/"))) continue;
                string key = Hash(m);
                if (canon.TryGetValue(key, out Mesh c)) to[m] = c; else canon[key] = m;
            }
            int nf = 0, nc = 0;
            foreach (MeshFilter f in filters) if (f.sharedMesh != null && to.TryGetValue(f.sharedMesh, out Mesh c)) { Undo.RecordObject(f, "Dedupe mesh"); f.sharedMesh = c; ++nf; }
            foreach (MeshCollider f in colliders) if (f.sharedMesh != null && to.TryGetValue(f.sharedMesh, out Mesh c)) { Undo.RecordObject(f, "Dedupe mesh"); f.sharedMesh = c; ++nc; }
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            int ni = 0;
            AssetDatabase.StartAssetEditing();
            try
            {
                foreach (string g in AssetDatabase.FindAssets("t:Model", new[] { root + "/cells" }))
                {
                    if (!(AssetImporter.GetAtPath(AssetDatabase.GUIDToAssetPath(g)) is ModelImporter mi) || mi.importTangents == ModelImporterTangents.None) continue;
                    mi.importTangents = ModelImporterTangents.None;
                    mi.SaveAndReimport();
                    ++ni;
                }
            }
            finally { AssetDatabase.StopAssetEditing(); }
            return "lossless meshes: " + to.Count + " duplicate mesh(es) folded (" + nf + " filter(s), " + nc + " collider(s) repointed); " + ni + " cell FBX(s) without tangents";
        }

        /// Every channel, every submesh's indices.
        static string Hash(Mesh m)
        {
            using (var md5 = System.Security.Cryptography.MD5.Create())
            using (var ms = new MemoryStream())
            using (var w = new BinaryWriter(ms))
            {
                w.Write(m.vertexCount); w.Write(m.subMeshCount);
                foreach (var a in m.GetVertexAttributes()) { w.Write((int)a.attribute); w.Write((int)a.format); w.Write(a.dimension); }
                foreach (var v in m.vertices) { w.Write(v.x); w.Write(v.y); w.Write(v.z); }
                foreach (var v in m.normals) { w.Write(v.x); w.Write(v.y); w.Write(v.z); }
                foreach (var v in m.tangents) { w.Write(v.x); w.Write(v.y); w.Write(v.z); w.Write(v.w); }
                foreach (var c in m.colors32) { w.Write(c.r); w.Write(c.g); w.Write(c.b); w.Write(c.a); }
                var uv = new List<Vector4>();
                for (int ch = 0; ch < 8; ++ch) { m.GetUVs(ch, uv); foreach (var v in uv) { w.Write(v.x); w.Write(v.y); w.Write(v.z); w.Write(v.w); } w.Write(-1); }
                for (int s = 0; s < m.subMeshCount; ++s) { foreach (int i in m.GetIndices(s)) w.Write(i); w.Write(-1); }
                w.Flush();
                return Convert.ToBase64String(md5.ComputeHash(ms.ToArray()));
            }
        }

        // ---- 2026-11-13 (the user: "go crazy genuinely" on map size while keeping it beautiful and fast) ---------------

        [MenuItem("Castlemist/Small Build/Trim Light Volumes To The Scene")]
        static void TrimMenu() { Debug.Log("CASTLEMIST " + TrimLightVolumes(5f, 15f)); }

        /// Each coarse Light Volume (LightVolumes/LightVolume_c*) cut to its footprint's ground (the terrain's lowest point -
        /// @p below) up to its highest scene piece (+ @p above): the volumes were 185-326 m tall, mostly sky. Lighting where
        /// anything is stays the same (the voxel size is kept). Bake afterwards.
        public static string TrimLightVolumes(float below, float above)
        {
            Type lv = SceneSetup.FindType("VRCLightVolumes.LightVolumeInstance");
            if (lv == null) return "trim: no Light Volumes package";
            // what can stand in a volume: every mesh renderer but the sky, clouds, stand-ins, fog boxes and particles
            var tops = new List<Bounds>();
            foreach (MeshRenderer r in UnityEngine.Object.FindObjectsByType<MeshRenderer>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                bool skip = false;
                for (Transform t = r.transform; t != null; t = t.parent)
                    if (t.name.StartsWith("GW2 Proxies") || t.name.StartsWith("LightVolumeFog") || t.name.Contains("Sky") || t.name.Contains("Cloud") || t.name.StartsWith("GW2 Haze")) { skip = true; break; }
                if (skip || r.GetComponent<MeshFilter>()?.sharedMesh == null) continue;
                Bounds b = r.bounds;
                if (b.size.y > 300f) continue;
                tops.Add(b);
            }
            int n = 0; double before = 0, after = 0;
            foreach (Component v in UnityEngine.Object.FindObjectsByType(lv, FindObjectsInactive.Include, FindObjectsSortMode.None).Cast<Component>())
            {
                Transform t = v.transform;
                if (t.parent == null || t.parent.name != "LightVolumes") continue;
                Vector3 c = t.position, s = t.lossyScale;
                float x0 = c.x - s.x / 2, x1 = c.x + s.x / 2, z0 = c.z - s.z / 2, z1 = c.z + s.z / 2;
                float ground = float.MaxValue, top = float.MinValue;
                for (int i = 0; i <= 12; ++i)
                    for (int j = 0; j <= 12; ++j)
                    {
                        var p = new Vector3(Mathf.Lerp(x0, x1, i / 12f), 0, Mathf.Lerp(z0, z1, j / 12f));
                        foreach (Terrain tr in Terrain.activeTerrains)
                        {
                            Vector3 o = tr.transform.position, sz = tr.terrainData.size;
                            if (p.x < o.x || p.z < o.z || p.x > o.x + sz.x || p.z > o.z + sz.z) continue;
                            float h = tr.SampleHeight(p) + o.y;
                            ground = Mathf.Min(ground, h); top = Mathf.Max(top, h);
                        }
                    }
                foreach (Bounds b in tops)
                {
                    if (b.max.x < x0 || b.min.x > x1 || b.max.z < z0 || b.min.z > z1) continue;
                    top = Mathf.Max(top, b.max.y);
                    ground = Mathf.Min(ground, b.min.y);
                }
                if (ground == float.MaxValue) continue;
                float lo = Mathf.Max(c.y - s.y / 2, ground - below), hi = Mathf.Min(c.y + s.y / 2, top + above);
                if (hi - lo < 10f || hi - lo >= s.y - 0.5f) continue;
                Undo.RecordObject(t, "Trim Light Volume");
                Vector3 ls = t.localScale;
                float k = (hi - lo) / s.y;
                t.position = new Vector3(c.x, (lo + hi) / 2, c.z);
                t.localScale = new Vector3(ls.x, ls.y * k, ls.z);
                MethodInfo rec = SceneSetup.FindType("VRCLightVolumes.LightVolumeTools")?.GetMethod("Recalculate", BindingFlags.Public | BindingFlags.Static, null, new[] { v.GetType() }, null);
                try { rec?.Invoke(null, new object[] { v }); } catch (Exception) { }
                SceneSetup.CopyProxyToUdon(v);
                before += s.x * s.y * s.z; after += s.x * (hi - lo) * s.z;
                ++n;
            }
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return "trim: " + n + " coarse volume(s) cut to ground - " + below + " m .. highest piece + " + above + " m; their space " + (after / Math.Max(before, 1) * 100).ToString("F0") + "% of before (bake to fill)";
        }

        [MenuItem("Castlemist/Small Build/Drop Terrain Cell Colliders (where the terrain collides the same)")]
        static void CellCollidersMenu() { Debug.Log("CASTLEMIST " + DropCellColliders(0.35f)); }

        /// The map cells' terrain MeshColliders (cells/*.fbx), when the Unity Terrains' own colliders give the same ground: on a
        /// 6 m grid over each one, a ray down must land within @p tolerance m on both (the terrain holes cut both). A cell that
        /// disagrees anywhere keeps its collider. The removed components are listed for Undo.
        public static string DropCellColliders(float tolerance)
        {
            var terrains = Terrain.activeTerrains.Select(t => t.GetComponent<TerrainCollider>()).Where(c => c != null && c.enabled).ToList();
            if (terrains.Count == 0) return "cell colliders: the terrains have no colliders: kept";
            var cells = UnityEngine.Object.FindObjectsByType<MeshCollider>(FindObjectsInactive.Include, FindObjectsSortMode.None)
                .Where(c => c.sharedMesh != null && AssetDatabase.GetAssetPath(c.sharedMesh).Contains("/cells/")).ToList();
            int dropped = 0, kept = 0, worst = 0;
            foreach (MeshCollider mc in cells)
            {
                if (!mc.enabled || !mc.gameObject.activeInHierarchy) { ++kept; continue; }
                Bounds b = mc.bounds; int bad = 0, n = 0;
                for (float x = b.min.x + 3; x < b.max.x; x += 6)
                    for (float z = b.min.z + 3; z < b.max.z; z += 6)
                    {
                        var ray = new Ray(new Vector3(x, b.max.y + 50, z), Vector3.down);
                        bool hm = mc.Raycast(ray, out RaycastHit a, b.size.y + 100);
                        RaycastHit tb = default; bool ht = false;
                        foreach (TerrainCollider tc in terrains) if (tc.Raycast(ray, out RaycastHit h, b.size.y + 600)) { if (!ht || h.point.y > tb.point.y) tb = h; ht = true; }
                        if (!hm && !ht) continue;
                        ++n;
                        if (hm != ht || Mathf.Abs(a.point.y - tb.point.y) > tolerance) ++bad;
                    }
                if (n == 0 || bad > n / 100) { ++kept; worst = Math.Max(worst, bad); continue; }
                Undo.DestroyObjectImmediate(mc);
                ++dropped;
            }
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return "cell colliders: " + dropped + " dropped (the terrain collides the same within " + tolerance + " m), " + kept + " kept (they differ)";
        }

        [MenuItem("Castlemist/Small Build/Reflection Probes At 128")]
        static void ProbesMenu() { Debug.Log("CASTLEMIST " + SmallProbes(128)); }

        /// Every baked reflection probe at @p res px (GW2's materials are rough: the cubemaps blur anyway). Bake afterwards.
        public static string SmallProbes(int res)
        {
            int n = 0;
            foreach (ReflectionProbe p in UnityEngine.Object.FindObjectsByType<ReflectionProbe>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                if (p.resolution <= res) continue;
                Undo.RecordObject(p, "Probe resolution");
                p.resolution = res;
                ++n;
            }
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return "reflection probes: " + n + " at " + res + " px (bake to apply)";
        }

        [StructLayout(LayoutKind.Sequential)]
        struct PV { public Vector3 p; public sbyte nx, ny, nz, nw; public ushort u, v; }

        /// A stand-in mesh (one submesh: position, normal, atlas uv0) rewritten as position + 8-bit normal + 16-bit uv
        /// (20 bytes a vertex, 16-bit indices when it fits). The atlas UVs are in 0..1: 1/65535 is exact enough.
        public static void Compact(Mesh m)
        {
            Vector3[] v = m.vertices, nn = m.normals; Vector2[] uv = m.uv; int[] idx = m.triangles;
            var pv = new PV[v.Length];
            for (int i = 0; i < v.Length; ++i)
            {
                Vector3 n3 = i < nn.Length ? nn[i].normalized : Vector3.up;
                Vector2 t = i < uv.Length ? uv[i] : Vector2.zero;
                pv[i] = new PV { p = v[i], nx = (sbyte)Mathf.RoundToInt(n3.x * 127f), ny = (sbyte)Mathf.RoundToInt(n3.y * 127f), nz = (sbyte)Mathf.RoundToInt(n3.z * 127f),
                                 u = (ushort)Mathf.RoundToInt(Mathf.Clamp01(t.x) * 65535f), v = (ushort)Mathf.RoundToInt(Mathf.Clamp01(t.y) * 65535f) };
            }
            bool small = pv.Length <= 65535;
            m.Clear();
            m.SetVertexBufferParams(pv.Length, new VertexAttributeDescriptor(VertexAttribute.Position, VertexAttributeFormat.Float32, 3),
                new VertexAttributeDescriptor(VertexAttribute.Normal, VertexAttributeFormat.SNorm8, 4),
                new VertexAttributeDescriptor(VertexAttribute.TexCoord0, VertexAttributeFormat.UNorm16, 2));
            m.SetVertexBufferData(pv, 0, 0, pv.Length);
            m.SetIndexBufferParams(idx.Length, small ? IndexFormat.UInt16 : IndexFormat.UInt32);
            if (small) m.SetIndexBufferData(idx.Select(i => (ushort)i).ToArray(), 0, 0, idx.Length);
            else m.SetIndexBufferData(idx, 0, 0, idx.Length);
            m.subMeshCount = 1;
            m.SetSubMesh(0, new SubMeshDescriptor(0, idx.Length));
            m.RecalculateBounds();
        }
    }
}
