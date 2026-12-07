// castlemist: the ley lines' continuous coordinate (2026-11-10). GW2's ley props (Comosus Isle's 1262405, 2146419, ...;
// AMAT 841306, GW2Core step-mask source 5) draw each line as a chain of short crossed-plane segments (2.5-7.6 m), every
// segment mapping the same slice of one atlas row (uv0 u from 1.0 / 0.0 up by 0.04-0.16), so the pattern repeats every
// few metres. Here the segments (connected islands of a step-mask-5 submesh) are chained end to start into lines and
// each vertex gets uv3 = (the u run so far along its line, 2 + the line's whole u run): the same stretch as GW2's, but
// continuous, so the shader can slide the texture, run long pulses and fade the line's real ends. 841306 / 3707542
// read uv0 (texture) and uv1 (= uv4, perturb) only, so uv3 is free there.
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace Castlemist
{
    public static class LeyStrips
    {
        static bool IsLey(Material m) =>
            m != null && m.HasProperty("_StepMaskSrc") && m.GetFloat("_StepMaskSrc") > 4.5f && m.HasProperty("_UseStepMask") && m.GetFloat("_UseStepMask") > 0.5f;

        class Seg
        {
            public List<int> verts = new List<int>();
            public float u0, u1;
            public Vector3 start, end;
            public int prev = -1, next = -1;
            public float before = float.NaN, total = float.NaN;
        }

        /// Writes uv3 on the vertices of every step-mask-5 submesh of `mesh`; false when it has none.
        public static bool BakeAlong(Mesh mesh, Material[] mats, bool smooth = true)
        {
            if (mesh == null || mats == null) return false;
            var subs = Enumerable.Range(0, Mathf.Min(mesh.subMeshCount, mats.Length)).Where(s => IsLey(mats[s])).ToList();
            if (subs.Count == 0) return false;
            var uv0 = new List<Vector2>();
            mesh.GetUVs(0, uv0);
            Vector3[] pos = mesh.vertices;
            int n = mesh.vertexCount;
            if (uv0.Count != n) return false;
            var uv3 = new List<Vector2>();
            mesh.GetUVs(3, uv3);
            if (uv3.Count != n) uv3 = new List<Vector2>(uv0);

            // islands = segments
            var parent = Enumerable.Range(0, n).ToArray();
            int Find(int x) { while (parent[x] != x) x = parent[x] = parent[parent[x]]; return x; }
            var used = new HashSet<int>();
            foreach (int s in subs)
            {
                int[] t = mesh.GetIndices(s);
                for (int i = 0; i + 2 < t.Length; i += 3)
                {
                    used.Add(t[i]); used.Add(t[i + 1]); used.Add(t[i + 2]);
                    parent[Find(t[i + 1])] = Find(t[i]);
                    parent[Find(t[i + 2])] = Find(t[i]);
                }
            }
            var byRoot = new Dictionary<int, Seg>();
            foreach (int v in used)
            {
                int r = Find(v);
                if (!byRoot.TryGetValue(r, out Seg g)) byRoot[r] = g = new Seg();
                g.verts.Add(v);
            }
            var segs = byRoot.Values.ToList();
            foreach (Seg g in segs)
            {
                g.u0 = g.verts.Min(v => uv0[v].x);
                g.u1 = g.verts.Max(v => uv0[v].x);
                float eps = Mathf.Max((g.u1 - g.u0) * 0.02f, 1e-5f);
                Vector3 Mean(IEnumerable<int> vs) { var l = vs.ToList(); return l.Aggregate(Vector3.zero, (a, v) => a + pos[v]) / Mathf.Max(l.Count, 1); }
                g.start = Mean(g.verts.Where(v => uv0[v].x <= g.u0 + eps));
                g.end = Mean(g.verts.Where(v => uv0[v].x >= g.u1 - eps));
            }

            // chain: a segment's end meets the next one's start (the crossed twin shares both ends, never end-to-start)
            for (int a = 0; a < segs.Count; ++a)
            {
                float len = (segs[a].end - segs[a].start).magnitude;
                float tol = Mathf.Max(len * 0.05f, 0.5f);
                for (int b = 0; b < segs.Count; ++b)
                {
                    if (a == b || segs[b].prev >= 0) continue;
                    if ((segs[a].end - segs[b].start).magnitude > tol) continue;
                    if (segs[a].next >= 0 && segs[segs[a].next].prev == a)
                    {
                        // a second candidate: the crossed twin of the one taken; keep the one in the same plane
                        continue;
                    }
                    segs[a].next = b;
                    segs[b].prev = a;
                }
            }
            // twins: each crossed pair chains separately; a segment left without prev starts a line
            var lines = new List<List<Seg>>();
            foreach (Seg g in segs)
            {
                if (!float.IsNaN(g.before) || g.prev >= 0) continue;
                var line = new List<Seg>();
                lines.Add(line);
                var seen = new HashSet<Seg>();
                float run = 0;
                for (Seg c = g; c != null && seen.Add(c); c = c.next >= 0 ? segs[c.next] : null)
                {
                    c.before = run;
                    run += c.u1 - c.u0;
                    line.Add(c);
                }
                foreach (Seg c in line) c.total = run;
            }
            foreach (Seg g in segs)
            {
                if (float.IsNaN(g.before)) { g.before = 0; g.total = g.u1 - g.u0; }   // a loop: no start found
                foreach (int v in g.verts) uv3[v] = new Vector2(g.before + (uv0[v].x - g.u0), 2f + g.total);
            }
            mesh.SetUVs(3, uv3);
            if (smooth) Smooth(mesh, pos, uv0, lines);
            return true;
        }

        /// 2026-11-10 (the user: GW2's ley lines are smooth curves; ours kinked at every segment joint): every vertex pair
        /// (the two vertices at one u of a segment) is moved so its centre sits on a Catmull-Rom curve through the line's
        /// joints, at the pair's fraction along its segment; width and orientation are kept. The target is the curve itself
        /// (centre := curve), so running it again changes nothing.
        static void Smooth(Mesh mesh, Vector3[] pos, List<Vector2> uv0, List<List<Seg>> lines)
        {
            foreach (List<Seg> line in lines)
            {
                if (line.Count < 2) continue;
                var P = new List<Vector3> { line[0].start };
                foreach (Seg g in line) P.Add(g.end);
                for (int j = 0; j < line.Count; ++j)
                {
                    Seg g = line[j];
                    Vector3 p0 = P[Mathf.Max(j - 1, 0)], p1 = P[j], p2 = P[j + 1], p3 = P[Mathf.Min(j + 2, P.Count - 1)];
                    if (j == 0) p0 = p1 - (p2 - p1);
                    if (j + 2 >= P.Count) p3 = p2 + (p2 - p1);
                    float span = Mathf.Max(g.u1 - g.u0, 1e-6f);
                    foreach (var grp in g.verts.GroupBy(v => Mathf.Round((uv0[v].x - g.u0) / span * 4096f)))
                    {
                        float t = Mathf.Clamp01(grp.Key / 4096f);
                        Vector3 centre = grp.Aggregate(Vector3.zero, (acc, v) => acc + pos[v]) / grp.Count();
                        float t2 = t * t, t3 = t2 * t;
                        Vector3 c = 0.5f * (2f * p1 + (p2 - p0) * t + (2f * p0 - 5f * p1 + 4f * p2 - p3) * t2 + (3f * p1 - p0 - 3f * p2 + p3) * t3);
                        Vector3 d = c - centre;
                        foreach (int v in grp) pos[v] += d;
                    }
                }
            }
            mesh.vertices = pos;
            mesh.RecalculateBounds();
        }

        /// In place on the open scene: every MeshRenderer with a step-mask-5 material whose mesh is a .asset (the static
        /// bakes; an FBX's meshes are left to the importer). Saves the assets.
        public static string BakeScene()
        {
            int meshes = 0, skipped = 0;
            var done = new HashSet<Mesh>();
            foreach (MeshRenderer r in Object.FindObjectsByType<MeshRenderer>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                var mf = r.GetComponent<MeshFilter>();
                Mesh mesh = mf != null ? mf.sharedMesh : null;
                if (mesh == null || !r.sharedMaterials.Any(IsLey) || !done.Add(mesh)) continue;
                if (!AssetDatabase.GetAssetPath(mesh).EndsWith(".asset")) { ++skipped; continue; }
                if (BakeAlong(mesh, r.sharedMaterials)) { EditorUtility.SetDirty(mesh); ++meshes; }
            }
            AssetDatabase.SaveAssets();
            return "ley strips: " + meshes + " mesh(es) baked, " + skipped + " not .asset (left)";
        }

        /// The chains of one mesh, for checking: "lines / segments / longest line's segment count".
        public static string Describe(Mesh mesh)
        {
            var uv3 = new List<Vector2>();
            mesh.GetUVs(3, uv3);
            var totals = uv3.Where(u => u.y >= 1.5f).Select(u => System.Math.Round(u.y - 2f, 4)).Distinct().OrderByDescending(x => x).ToList();
            return mesh.name + ": line runs " + string.Join(",", totals.Take(8));
        }
    }
}
