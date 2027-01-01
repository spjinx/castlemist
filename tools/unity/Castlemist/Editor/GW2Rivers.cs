// GW2Rivers (Issue 7, 2026-11-20; Janthir Syntri: "entire river systems are missing"): the map's `rive` rivers
// (manifest water.data.rivers, WP07) as level water ribbons along their centrelines, one mesh per river, under the map
// root as "GW2 River <i> <name>" (map units, (x, -z, y) like GW2Water's plane and surfaces), on GW2_River.mat: the raised
// surfaces' material (GW2Water.SurfaceMaterial, the sea plane's look) with GW2 Water's _FlowUV on, so the bump scrolls
// downstream along uv1 = (distance along, offset across) in map units.
//
// What the data shows (docs/research/gw2-world-frame.md §6.3, Issue 7 notes):
//   points   map-space float3 centreline, z down. Measured on Syntri's colliders (2026-11-20, all 144 reach midpoints of
//            the three named rivers): the ground is below the centreline z at 111, and above it on both sides at 0.75
//            width at 125 (both at 92); where the bed is below, typically by 15-35 units. Read as the WATER LEVEL, not
//            the bed (strong evidence, still UNPROVEN): each cross-section is level (no draping) and the ground hides
//            the ribbon past the banks.
//   flow     point order is downhill (Syntri: Western River z -2393 -> -919, 30 of 35 steps down; Southern Story -1736 ->
//            -32, 34/38; SW Giant -2123 -> 4, 60/71), so the flow runs from the first point to the last. Inferred from
//            the heights; the game's own flow direction is UNPROVEN.
//   reaches  points - 1 bags, one per segment. Reach key 3491751234 read as the full width: measured wet width (left +
//            right to where the ground rises above the water) / this value over the 110 reaches with a bed below and both
//            banks found: median 0.93, quartiles 0.68-1.14, 93 of 110 within 0.5-1.5x; Coastline 1500. UNPROVEN as a
//            name (v4's MapRiverReach had `width` among
//            curveLength / curvePercent / tessellation fields; v5+ keys are unnamed hashes). A point's width is the mean
//            of its two reaches.
//   kind     river key 3024587102: 3 on the three named Syntri rivers (material fileId 1261910, 59-entry bags whose
//            texture maps scroll along v), 2 on Coastline and the three 2-point "Unnamed River"s (material 980466, maps
//            scrolling across u = waves onto a shore), 0 on Lowland Shore's seven (widths 2000-9500). Only kind 3 is
//            built: that 3 means "river surface" is UNPROVEN; Coastline is read as a shoreline wave strip (z -1..-25
//            against the sea at 0, 1500 wide), not a river surface, and is skipped by kind and by the sea rule.
//   not used the river bag's material (key 1513445702), textures (3606461710), constant tokens (1217373924, each
//            followed by a float4 as four key-0 entries) and the texture maps' scales / speeds: the river AMAT is not
//            ported; the look is GW2 Water's (castlemist's look, UNPROVEN against the game).
// Dry trim: a ribbon quad is dropped where the scene's colliders put ground above the water at all four corners (a ray
// down from DryWindow m above the water to DryMargin m above it): it would sit inside the bank anyway. Without
// colliders nothing is trimmed.
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist
{
    public static class GW2Rivers
    {
        public const string Prefix = "GW2 River ";
        public const uint KeyKind = 3024587102u;         // river bag: 3 river, 2 shore strip, 0 Lowland Shore's (which textures the material takes, gw2-proofs-maps.md §5)
        public const uint KeyReachWidth = 3491751234u;   // reach bag: full width, map units (as the game reads it)
        public const uint KeyMaterial = 1513445702u;     // river bag: strVal = the material's fileId (reported only)
        public const long RiverKind = 3;
        public const float SampleStep = 64f;     // map units between cross-sections and across (a look; 64 is also river key 2473653175 on Syntri)
        public const int MaxPerSegment = 64, MaxAcross = 16;
        public const float DryWindow = 2f;       // metres above the water a dry-trim ray starts
        public const float DryMargin = 0.05f;    // metres: ground this far above the water counts as dry

        [MenuItem("Castlemist/Rivers (in place)")]
        static void RiversMenu()
        {
            var scene = UnityEditor.SceneManagement.EditorSceneManager.GetActiveScene();
            string root = Path.GetDirectoryName(scene.path)?.Replace(Path.DirectorySeparatorChar, '/');
            string other = null;
            if (!string.IsNullOrEmpty(root) && File.Exists(root + "/manifest.json") && !HasRivers(root + "/manifest.json"))
                other = EditorUtility.OpenFilePanel("This export's manifest has no water.data.rivers: pick a newer export's manifest.json of the same map (read only)", "", "json");
            Debug.Log("CASTLEMIST " + RiversInPlace(root, string.IsNullOrEmpty(other) ? null : other));
        }

        static bool HasRivers(string manifestPath)
        {
            try { return ReadRivers(manifestPath, out _) != null; } catch { return false; }
        }

        /// water.data.rivers of the manifest at @p path (null when it has none), and its map fileId.
        static List<WorldManifest.WaterRiver> ReadRivers(string path, out long mapFileId)
        {
            JObj r = JObj.Root(MiniJson.Parse(File.ReadAllText(path)), "manifest");
            JObj map = r.OptObj("map");
            mapFileId = map != null ? (long)map.OptNum("fileId", 0) : 0;
            JObj wd = r.OptObj("water")?.OptObj("data");
            return wd != null && wd.Has("rivers") && !wd.IsNull("rivers") ? WorldManifest.ParseRivers(wd) : null;
        }

        /// The open scene's export, rivers built in place. @p riversManifest: another export's manifest.json to take
        /// water.data.rivers from when this export's has none (read only; it must be the same map).
        public static string RiversInPlace(string root, string riversManifest = null)
        {
            if (string.IsNullOrEmpty(root) || !File.Exists(root + "/manifest.json")) return "rivers: the open scene is not in a castlemist export folder";
            var m = WorldManifest.Parse(File.ReadAllText(root + "/manifest.json"));
            if (m.Water == null) return "rivers: the manifest has no water block";
            if (m.Water.Rivers == null && riversManifest != null)
            {
                m.Water.Rivers = ReadRivers(riversManifest, out long other);
                if (m.Water.Rivers == null) return "rivers: " + riversManifest + " has no water.data.rivers either";
                if (other != m.MapFileId) return "rivers: " + riversManifest + " is map " + other + ", not " + m.MapFileId;
            }
            var scene = UnityEditor.SceneManagement.EditorSceneManager.GetActiveScene();
            GameObject mapRoot = scene.GetRootGameObjects().FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            if (mapRoot == null) return "rivers: no GW2_" + m.MapFileId + " root";
            string res = Build(mapRoot, m, root);
            MochieWater.Keep(mapRoot, m, root);
            UnityEditor.SceneManagement.EditorSceneManager.MarkSceneDirty(scene);
            return res;
        }

        static float F(ulong v) { return System.BitConverter.ToSingle(System.BitConverter.GetBytes((uint)(v & 0xffffffffu)), 0); }

        static WorldManifest.RiverProp Find(List<WorldManifest.RiverProp> bag, uint key)
        {
            return bag?.FirstOrDefault(p => p.Type == key);
        }

        /// Builds every kind-3 river under @p mapRoot (the old "GW2 River *" go first); returns a report line.
        public static string Build(GameObject mapRoot, WorldManifest m, string root)
        {
            foreach (Transform t in mapRoot.transform.Cast<Transform>().Where(t => t.name.StartsWith(Prefix, System.StringComparison.Ordinal)).ToList())
                Object.DestroyImmediate(t.gameObject);
            if (m.Water == null || m.Water.Rivers == null) return "rivers: the manifest has no water.data.rivers (an export before WP07; re-export the water block): none built";
            if (m.Water.Rivers.Count == 0) return "rivers: none stored";
            Transform plane = mapRoot.transform.Find(GW2Water.PlaneName);
            Material mat = RiverMaterial(mapRoot, m, root, plane, out string matNote);
            if (mat == null) return "rivers: " + m.Water.Rivers.Count + " stored, none drawn: " + matNote;

            float scale = mapRoot.transform.lossyScale.x;
            if (!(scale > 0)) scale = 1;
            float seaH = m.Water.Plane ? -(float)m.Water.Z : float.NegativeInfinity;   // map z is down
            Physics.SyncTransforms();
            var made = new List<string>(); var skipped = new List<string>();
            int trimmed = 0;
            for (int i = 0; i < m.Water.Rivers.Count; ++i)
            {
                WorldManifest.WaterRiver rv = m.Water.Rivers[i];
                string label = i + " \"" + rv.Name + "\"";
                int n = rv.Points.Length / 3;
                WorldManifest.RiverProp kind = Find(rv.Properties, KeyKind);
                if (kind == null) { skipped.Add(label + " (no kind, key " + KeyKind + ")"); continue; }
                if ((long)kind.Val != RiverKind) { skipped.Add(label + " (kind " + kind.Val + (kind.Val == 2 ? ": shore strip" : "") + ")"); continue; }
                if (n < 3) { skipped.Add(label + " (" + n + " points)"); continue; }
                var pts = new Vector3[n];
                for (int k = 0; k < n; ++k) pts[k] = new Vector3((float)rv.Points[3 * k], -(float)rv.Points[3 * k + 2], (float)rv.Points[3 * k + 1]);
                if (pts.Max(p => p.y) <= seaH + GW2Water.SeaMargin / scale) { skipped.Add(label + " (at the sea)"); continue; }
                // per-segment widths -> per-point widths
                var seg = new float[n - 1];
                bool widths = rv.Reaches.Count >= n - 1;
                for (int k = 0; k < n - 1 && widths; ++k)
                {
                    WorldManifest.RiverProp w = Find(rv.Reaches[k], KeyReachWidth);
                    seg[k] = w != null ? F(w.Val) : float.NaN;
                    if (!(seg[k] > 0 && seg[k] < 1e5f)) widths = false;
                }
                if (!widths) { skipped.Add(label + " (no usable reach width, key " + KeyReachWidth + ")"); continue; }
                var wid = new float[n];
                for (int k = 0; k < n; ++k) wid[k] = k == 0 ? seg[0] : k == n - 1 ? seg[n - 2] : 0.5f * (seg[k - 1] + seg[k]);

                var verts = new List<Vector3>(); var flow = new List<Vector2>(); var tris = new List<int>();
                int rows = Ribbon(pts, wid, SampleStep, verts, flow, out int across);
                bool[] dry = DryCorners(mapRoot.transform, verts);
                int dropped = 0;
                for (int r = 0; r + 1 < rows; ++r)
                    for (int j = 0; j < across; ++j)
                    {
                        int a = r * (across + 1) + j, b = a + 1, c = a + across + 1, d = c + 1;
                        if (dry[a] && dry[b] && dry[c] && dry[d]) { ++dropped; continue; }
                        tris.Add(a); tris.Add(c); tris.Add(d); tris.Add(a); tris.Add(d); tris.Add(b);
                    }
                trimmed += dropped;
                if (tris.Count == 0) { skipped.Add(label + " (all dry)"); continue; }
                // compact the vertices the trim left unused
                var remap = new Dictionary<int, int>(); var v2 = new List<Vector3>(); var f2 = new List<Vector2>();
                for (int k = 0; k < tris.Count; ++k)
                {
                    if (!remap.TryGetValue(tris[k], out int nv)) { nv = v2.Count; remap[tris[k]] = nv; v2.Add(verts[tris[k]]); f2.Add(flow[tris[k]]); }
                    tris[k] = nv;
                }
                var mesh = new Mesh { name = "GW2 River " + i, indexFormat = v2.Count > 65000 ? IndexFormat.UInt32 : IndexFormat.UInt16 };
                mesh.SetVertices(v2);
                mesh.SetUVs(0, v2.Select(v => new Vector2(v.x, v.z)).ToList());   // as GW2Water.Surfaces: uv = local (x, z)
                mesh.SetUVs(1, f2);                                               // the flow frame (GW2 Water _FlowUV)
                mesh.SetTriangles(tris, 0);
                mesh.RecalculateNormals();
                if (mesh.normals.Length > 0 && mesh.normals.Average(nm => nm.y) < 0) { tris.Reverse(); mesh.SetTriangles(tris, 0); mesh.RecalculateNormals(); }
                mesh.RecalculateBounds();
                string meshPath = root + "/Materials/water/GW2_River" + i + ".asset";
                if (AssetDatabase.LoadAssetAtPath<Mesh>(meshPath) != null) AssetDatabase.DeleteAsset(meshPath);
                AssetDatabase.CreateAsset(mesh, meshPath);
                var go = new GameObject(Prefix + i + " " + rv.Name);
                go.transform.SetParent(mapRoot.transform, false);
                go.AddComponent<MeshFilter>().sharedMesh = mesh;
                var mr = go.AddComponent<MeshRenderer>();
                mr.sharedMaterial = mat;
                mr.shadowCastingMode = ShadowCastingMode.Off;
                mr.receiveShadows = false;
                mr.lightProbeUsage = LightProbeUsage.Off;
                GameObjectUtility.SetStaticEditorFlags(go, 0);   // no BatchingStatic (GPU instancing, 2026-11-10)
                WorldManifest.RiverProp amat = Find(rv.Properties, KeyMaterial);
                made.Add(label + " " + n + " pts, " + v2.Count + " verts" + (dropped > 0 ? ", " + dropped + " dry quads trimmed" : "") +
                         (amat != null && amat.StrVal != 0 ? ", game material " + amat.StrVal + " not ported" : ""));
            }
            return "rivers: " + made.Count + " of " + m.Water.Rivers.Count + " built as level water ribbons on " + mat.name + " (" + matNote + "): " +
                   string.Join("; ", made) + (skipped.Count > 0 ? " | skipped: " + string.Join(", ", skipped) : "") +
                   " | widths, kind and flow direction from the rive bags UNPROVEN (GW2Rivers header)";
        }

        /// The ribbon's vertices (rows of @p across + 1, left to right looking downstream) along the Catmull-Rom curve
        /// through @p p (map units, Unity axes) in xz, the height linear per segment (no overshoot at drops), level
        /// across, @p w wide (per point, linear between); @p flow = (distance along, offset across) in map units.
        /// Returns the row count. Pure: no scene access.
        public static int Ribbon(Vector3[] p, float[] w, float step, List<Vector3> verts, List<Vector2> flow, out int across)
        {
            int n = p.Length;
            across = Mathf.Clamp(Mathf.CeilToInt(w.Max() / step), 1, MaxAcross);
            Vector3 P(int k) => p[Mathf.Clamp(k, 0, n - 1)];
            int rows = 0;
            float along = 0;
            Vector3 prev = p[0];
            for (int k = 0; k < n - 1; ++k)
            {
                Vector3 p0 = P(k - 1), p1 = p[k], p2 = p[k + 1], p3 = P(k + 2);
                if (k == 0) p0 = p1 - (p2 - p1);
                if (k == n - 2) p3 = p2 + (p2 - p1);
                float len = new Vector2(p2.x - p1.x, p2.z - p1.z).magnitude;
                int steps = Mathf.Clamp(Mathf.CeilToInt(len / step), 1, MaxPerSegment);
                for (int s = 0; s <= steps; ++s)
                {
                    if (s == steps && k < n - 2) break;   // the next segment's first row
                    float t = (float)s / steps;
                    Vector3 c = CatmullRom(p0, p1, p2, p3, t);
                    c.y = Mathf.Lerp(p1.y, p2.y, t);
                    Vector3 tan = CatmullRomTangent(p0, p1, p2, p3, t); tan.y = 0;
                    if (tan.sqrMagnitude < 1e-6f) { tan = p2 - p1; tan.y = 0; }
                    tan.Normalize();
                    Vector3 right = new Vector3(tan.z, 0, -tan.x);   // Unity is left-handed: right of the flow, seen from above
                    float width = Mathf.Lerp(w[k], w[k + 1], t);
                    if (rows > 0) along += Vector3.Distance(prev, c);
                    prev = c;
                    for (int j = 0; j <= across; ++j)
                    {
                        float off = (j / (float)across - 0.5f) * width;
                        verts.Add(c + right * off);
                        flow.Add(new Vector2(along, off));
                    }
                    ++rows;
                }
            }
            return rows;
        }

        static Vector3 CatmullRom(Vector3 p0, Vector3 p1, Vector3 p2, Vector3 p3, float t)
        {
            float t2 = t * t, t3 = t2 * t;
            return 0.5f * (2f * p1 + (p2 - p0) * t + (2f * p0 - 5f * p1 + 4f * p2 - p3) * t2 + (3f * p1 - p0 - 3f * p2 + p3) * t3);
        }

        static Vector3 CatmullRomTangent(Vector3 p0, Vector3 p1, Vector3 p2, Vector3 p3, float t)
        {
            return 0.5f * ((p2 - p0) + 2f * (2f * p0 - 5f * p1 + 4f * p2 - p3) * t + 3f * (3f * p1 - p0 - 3f * p2 + p3) * t * t);
        }

        /// Per vertex: true where a collider puts ground between DryMargin and DryWindow metres above the water there.
        static bool[] DryCorners(Transform mapRoot, List<Vector3> verts)
        {
            var dry = new bool[verts.Count];
            for (int k = 0; k < verts.Count; ++k)
            {
                Vector3 w = mapRoot.TransformPoint(verts[k]);
                dry[k] = Physics.Raycast(w + Vector3.up * DryWindow, Vector3.down, DryWindow - DryMargin, Physics.DefaultRaycastLayers, QueryTriggerInteraction.Ignore);
            }
            return dry;
        }

        /// Materials/water/GW2_River.mat: GW2Water's raised-surface material (the sea plane's look, or the preset) with
        /// the flow frame on, both bump layers along the flow (angles 0, speeds positive: downstream).
        static Material RiverMaterial(GameObject mapRoot, WorldManifest m, string root, Transform plane, out string note)
        {
            Material surface = GW2Water.SurfaceMaterial(mapRoot, m, root, plane, out note);
            if (surface == null) return null;
            string path = root + "/Materials/water/GW2_River.mat";
            var mat = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (mat == null) { mat = new Material(surface.shader) { name = "GW2_River", enableInstancing = true }; AssetDatabase.CreateAsset(mat, path); }
            mat.shader = surface.shader;
            mat.CopyPropertiesFromMaterial(surface);
            mat.renderQueue = surface.renderQueue;
            // 2026-11-21 (the user: river planes turn into white squares at a distance): the sea's depth bake (_MainTex / _MapRect)
            // is the fallback when the depth check fails (far away, or no depth texture), and over land it reads as white
            // shallows. Rivers have no bake of their own: without it the fallback is the opaque deep colour.
            mat.SetTexture("_MainTex", null);
            mat.SetVector("_MapRect", Vector4.zero);
            if (!mat.HasProperty("_FlowUV")) { note += "; GW2 Water has no _FlowUV (old shader): the bump does not follow the flow"; }
            else
            {
                mat.SetFloat("_FlowUV", 1f);
                mat.SetVector("_BumpAngle", Vector4.zero);
                Vector4 sp = mat.GetVector("_BumpSpeed");
                mat.SetVector("_BumpSpeed", new Vector4(Mathf.Abs(sp.x), Mathf.Abs(sp.y), 0, 0));
            }
            mat.enableInstancing = true;
            EditorUtility.SetDirty(mat);
            return mat;
        }
    }
}
