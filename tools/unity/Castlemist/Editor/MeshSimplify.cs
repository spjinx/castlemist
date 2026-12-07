// castlemist: triangle-only mesh simplification for the stand-ins (2026-11-12, the ~100 MB build). Quadric half-edge
// collapse onto an existing vertex: no vertex is added or moved, so every channel the GW2 Meta pass bakes from (uv0..uv4,
// colour, tangent) stays exact; only triangles go. A collapse on a UV / normal seam runs along the seam with each side mapped to
// its own vertex (so no chart tears); open borders are held by constraint planes; positions shared by two submeshes or on a
// non-manifold edge are locked. A collapse that would flip
// a triangle or break the link condition (non-manifold) is refused. The error is the largest distance (metres, mesh space)
// from the moved corner to the planes of the triangles it touched (summed plane quadrics: conservative).
using System.Collections.Generic;
using System.Linq;
using UnityEngine;

namespace Castlemist
{
    public static class MeshSimplify
    {
        struct Quadric
        {
            public double a2, ab, ac, ad, b2, bc, bd, c2, cd, d2;
            public static Quadric Plane(Vector3 n, double d)
            {
                double a = n.x, b = n.y, c = n.z;
                return new Quadric { a2 = a * a, ab = a * b, ac = a * c, ad = a * d, b2 = b * b, bc = b * c, bd = b * d, c2 = c * c, cd = c * d, d2 = d * d };
            }
            public void Add(in Quadric q) { a2 += q.a2; ab += q.ab; ac += q.ac; ad += q.ad; b2 += q.b2; bc += q.bc; bd += q.bd; c2 += q.c2; cd += q.cd; d2 += q.d2; }
            public double Eval(Vector3 p)
            {
                double x = p.x, y = p.y, z = p.z;
                return a2 * x * x + 2 * ab * x * y + 2 * ac * x * z + 2 * ad * x + b2 * y * y + 2 * bc * y * z + 2 * bd * y + c2 * z * z + 2 * cd * z + d2;
            }
        }

        /// @p mesh's triangles (every submesh) simplified in place to @p maxError mesh units; returns the triangle count kept.
        public static int Simplify(Mesh mesh, float maxError)
        {
            Vector3[] vpos = mesh.vertices;
            int vc = vpos.Length;
            if (vc == 0) return 0;
            // positions (welded) and their vertices
            var pidOf = new int[vc];
            var map = new Dictionary<Vector3, int>(vc);
            var P = new List<Vector3>();
            var vertsOf = new List<List<int>>();
            for (int i = 0; i < vc; ++i)
            {
                if (!map.TryGetValue(vpos[i], out int p)) { p = P.Count; map[vpos[i]] = p; P.Add(vpos[i]); vertsOf.Add(new List<int>(1)); }
                pidOf[i] = p;
                vertsOf[p].Add(i);
            }
            int pc = P.Count;
            // triangles
            var tv = new List<int>(); var tsub = new List<int>();
            int subs = mesh.subMeshCount;
            for (int s = 0; s < subs; ++s)
            {
                if (mesh.GetTopology(s) != MeshTopology.Triangles) continue;
                int[] t = mesh.GetTriangles(s);
                for (int i = 0; i + 2 < t.Length; i += 3) { tv.Add(t[i]); tv.Add(t[i + 1]); tv.Add(t[i + 2]); tsub.Add(s); }
            }
            int tc = tsub.Count;
            var alive = new bool[tc];
            var adj = new List<int>[pc];
            for (int p = 0; p < pc; ++p) adj[p] = new List<int>(6);
            var locked = new bool[pc];
            var Q = new Quadric[pc];
            var subOf = new int[pc];
            for (int p = 0; p < pc; ++p) subOf[p] = -1;
            for (int t = 0; t < tc; ++t)
            {
                int a = pidOf[tv[t * 3]], b = pidOf[tv[t * 3 + 1]], c = pidOf[tv[t * 3 + 2]];
                if (a == b || b == c || a == c) continue;   // degenerate: dropped
                alive[t] = true;
                Vector3 n = Vector3.Cross(P[b] - P[a], P[c] - P[a]);
                if (n.sqrMagnitude > 1e-20f)
                {
                    n.Normalize();
                    var q = Quadric.Plane(n, -Vector3.Dot(n, P[a]));
                    Q[a].Add(q); Q[b].Add(q); Q[c].Add(q);
                }
                foreach (int p in new[] { a, b, c })
                {
                    adj[p].Add(t);
                    if (subOf[p] == -1) subOf[p] = tsub[t]; else if (subOf[p] != tsub[t]) locked[p] = true;
                }
            }
            // open borders: an edge in exactly one triangle gets a constraint plane (through the edge, square to its triangle) so
            // its ends slide along it, not inwards; an edge in more than two (non-manifold) locks both ends
            var edgeCount = new Dictionary<long, int>(tc * 3);
            for (int t = 0; t < tc; ++t)
            {
                if (!alive[t]) continue;
                for (int k = 0; k < 3; ++k)
                {
                    long key = Key(pidOf[tv[t * 3 + k]], pidOf[tv[t * 3 + (k + 1) % 3]]);
                    edgeCount[key] = edgeCount.TryGetValue(key, out int e) ? e + 1 : 1;
                }
            }
            foreach (var kv in edgeCount)
                if (kv.Value > 2) { locked[(int)(kv.Key >> 32)] = true; locked[(int)(kv.Key & 0xffffffff)] = true; }
            for (int t = 0; t < tc; ++t)
            {
                if (!alive[t]) continue;
                int a = pidOf[tv[t * 3]], b = pidOf[tv[t * 3 + 1]], c = pidOf[tv[t * 3 + 2]];
                Vector3 n = Vector3.Cross(P[b] - P[a], P[c] - P[a]);
                if (n.sqrMagnitude < 1e-20f) continue;
                n.Normalize();
                for (int k = 0; k < 3; ++k)
                {
                    int e0 = pidOf[tv[t * 3 + k]], e1 = pidOf[tv[t * 3 + (k + 1) % 3]];
                    if (edgeCount[Key(e0, e1)] != 1) continue;
                    Vector3 bn = Vector3.Cross(P[e1] - P[e0], n);
                    if (bn.sqrMagnitude < 1e-20f) continue;
                    bn.Normalize();
                    var q = Quadric.Plane(bn, -Vector3.Dot(bn, P[e0]));
                    for (int w = 0; w < 4; ++w) { Q[e0].Add(q); Q[e1].Add(q); }   // x4: borders hold
                }
            }

            var stamp = new int[pc];
            var removed = new bool[pc];
            var heap = new Heap();
            double maxCost = (double)maxError * maxError;
            void Push(int a, int b)
            {
                if (locked[a] || removed[a] || removed[b]) return;
                Quadric q = Q[a]; q.Add(Q[b]);
                double cost = q.Eval(P[b]);
                if (cost <= maxCost) heap.Push(cost, a, b, stamp[a], stamp[b]);
            }
            for (int t = 0; t < tc; ++t)
            {
                if (!alive[t]) continue;
                for (int k = 0; k < 3; ++k) { int a = pidOf[tv[t * 3 + k]], b = pidOf[tv[t * 3 + (k + 1) % 3]]; Push(a, b); Push(b, a); }
            }

            var nbA = new HashSet<int>(); var nbB = new HashSet<int>(); var vmap = new Dictionary<int, int>();
            while (heap.Pop(out double cost, out int pa, out int pb, out int sa, out int sb))
            {
                if (removed[pa] || removed[pb] || stamp[pa] != sa || stamp[pb] != sb || locked[pa]) continue;
                // each of a's vertices (one per side of a seam) goes to the b vertex it shares a triangle with: the collapse
                // runs along the seam and both sides follow; a side that does not touch b, or touches two b vertices, refuses it
                vmap.Clear(); bool ok = true; int shared = 0;
                foreach (int t in adj[pa])
                {
                    if (!alive[t]) continue;
                    int ca = -1, cb = -1;
                    for (int k = 0; k < 3; ++k) { int pk = pidOf[tv[t * 3 + k]]; if (pk == pa) ca = tv[t * 3 + k]; else if (pk == pb) cb = tv[t * 3 + k]; }
                    if (cb < 0) continue;
                    ++shared;
                    if (vmap.TryGetValue(ca, out int e) && e != cb) { ok = false; break; }
                    vmap[ca] = cb;
                }
                if (!ok || shared == 0 || shared > 2) continue;
                foreach (int t in adj[pa])
                {
                    if (!alive[t]) continue;
                    for (int k = 0; k < 3; ++k) { int v = tv[t * 3 + k]; if (pidOf[v] == pa && !vmap.ContainsKey(v)) { ok = false; break; } }
                    if (!ok) break;
                }
                if (!ok) continue;
                // link condition: common neighbours of a and b = the opposite corners of the shared triangles
                nbA.Clear(); nbB.Clear();
                foreach (int t in adj[pa]) if (alive[t]) for (int k = 0; k < 3; ++k) nbA.Add(pidOf[tv[t * 3 + k]]);
                foreach (int t in adj[pb]) if (alive[t]) for (int k = 0; k < 3; ++k) nbB.Add(pidOf[tv[t * 3 + k]]);
                nbA.Remove(pa); nbA.Remove(pb);
                int common = 0; foreach (int x in nbA) if (nbB.Contains(x)) ++common;
                if (common != shared) continue;
                // no flips, no slivers
                foreach (int t in adj[pa])
                {
                    if (!alive[t]) continue;
                    int a0 = pidOf[tv[t * 3]], a1 = pidOf[tv[t * 3 + 1]], a2 = pidOf[tv[t * 3 + 2]];
                    if (a0 == pb || a1 == pb || a2 == pb) continue;
                    Vector3 p0 = P[a0], p1 = P[a1], p2 = P[a2];
                    Vector3 before = Vector3.Cross(p1 - p0, p2 - p0);
                    if (a0 == pa) p0 = P[pb]; if (a1 == pa) p1 = P[pb]; if (a2 == pa) p2 = P[pb];
                    Vector3 after = Vector3.Cross(p1 - p0, p2 - p0);
                    if (after.sqrMagnitude < 1e-12f || Vector3.Dot(before.normalized, after.normalized) < 0.3f) { ok = false; break; }
                }
                if (!ok) continue;
                // collapse a -> b
                foreach (int t in adj[pa])
                {
                    if (!alive[t]) continue;
                    bool hasB = pidOf[tv[t * 3]] == pb || pidOf[tv[t * 3 + 1]] == pb || pidOf[tv[t * 3 + 2]] == pb;
                    if (hasB) { alive[t] = false; continue; }
                    for (int k = 0; k < 3; ++k) { int v = tv[t * 3 + k]; if (pidOf[v] == pa) tv[t * 3 + k] = vmap[v]; }
                    adj[pb].Add(t);
                }
                removed[pa] = true;
                Q[pb].Add(Q[pa]);
                ++stamp[pb];   // b's quadric grew: its old candidate edges are stale and pushed again below
                adj[pb].RemoveAll(t => !alive[t]);
                foreach (int t in adj[pb])
                    for (int k = 0; k < 3; ++k) { int q = pidOf[tv[t * 3 + k]]; if (q == pb) continue; Push(pb, q); Push(q, pb); }
            }

            var outIdx = new List<int>[subs];
            for (int s = 0; s < subs; ++s) outIdx[s] = new List<int>();
            int kept = 0;
            for (int t = 0; t < tc; ++t)
            {
                if (!alive[t]) continue;
                outIdx[tsub[t]].Add(tv[t * 3]); outIdx[tsub[t]].Add(tv[t * 3 + 1]); outIdx[tsub[t]].Add(tv[t * 3 + 2]);
                ++kept;
            }
            for (int s = 0; s < subs; ++s) if (mesh.GetTopology(s) == MeshTopology.Triangles) mesh.SetTriangles(outIdx[s], s, false);
            return kept;
        }

        /// The vertices no triangle uses dropped from @p mesh (every channel, every submesh's indices remapped): after Simplify
        /// the buffer still held them. Returns the vertex count kept.
        public static int DropUnused(Mesh mesh)
        {
            int vc = mesh.vertexCount;
            var used = new int[vc];
            for (int i = 0; i < vc; ++i) used[i] = -1;
            var subs = new List<int[]>();
            int n = 0;
            for (int s = 0; s < mesh.subMeshCount; ++s)
            {
                int[] t = mesh.GetIndices(s);
                subs.Add(t);
                foreach (int v in t) if (used[v] < 0) used[v] = n++;
            }
            if (n == vc) return vc;
            var order = new int[n];
            for (int i = 0; i < vc; ++i) if (used[i] >= 0) order[used[i]] = i;
            Vector3[] pos = mesh.vertices, nrm = mesh.normals; Vector4[] tan = mesh.tangents; Color32[] col = mesh.colors32;
            var uvs = new List<Vector4>[8]; var dims = new int[8];
            for (int c = 0; c < 8; ++c)
            {
                if (!mesh.HasVertexAttribute(UnityEngine.Rendering.VertexAttribute.TexCoord0 + c)) continue;
                dims[c] = mesh.GetVertexAttributeDimension(UnityEngine.Rendering.VertexAttribute.TexCoord0 + c);
                uvs[c] = new List<Vector4>(); mesh.GetUVs(c, uvs[c]);
            }
            var topo = Enumerable.Range(0, mesh.subMeshCount).Select(s => mesh.GetTopology(s)).ToArray();
            mesh.Clear();
            mesh.indexFormat = n > 65535 ? UnityEngine.Rendering.IndexFormat.UInt32 : UnityEngine.Rendering.IndexFormat.UInt16;
            mesh.SetVertices(order.Select(i => pos[i]).ToList());
            if (nrm.Length == vc) mesh.SetNormals(order.Select(i => nrm[i]).ToList());
            if (tan.Length == vc) mesh.SetTangents(order.Select(i => tan[i]).ToList());
            if (col.Length == vc) mesh.SetColors(order.Select(i => col[i]).ToList());
            for (int c = 0; c < 8; ++c)
            {
                if (uvs[c] == null || uvs[c].Count != vc) continue;
                if (dims[c] <= 2) mesh.SetUVs(c, order.Select(i => new Vector2(uvs[c][i].x, uvs[c][i].y)).ToList());
                else if (dims[c] == 3) mesh.SetUVs(c, order.Select(i => new Vector3(uvs[c][i].x, uvs[c][i].y, uvs[c][i].z)).ToList());
                else mesh.SetUVs(c, order.Select(i => uvs[c][i]).ToList());
            }
            mesh.subMeshCount = subs.Count;
            for (int s = 0; s < subs.Count; ++s) mesh.SetIndices(subs[s].Select(v => used[v]).ToArray(), topo[s], s, false);
            mesh.RecalculateBounds();
            return n;
        }

        static long Key(int a, int b) => a < b ? ((long)a << 32) | (uint)b : ((long)b << 32) | (uint)a;

        sealed class Heap
        {
            struct E { public double c; public int a, b, sa, sb; }
            readonly List<E> h = new List<E>();
            public void Push(double c, int a, int b, int sa, int sb)
            {
                h.Add(new E { c = c, a = a, b = b, sa = sa, sb = sb });
                int i = h.Count - 1;
                while (i > 0) { int p = (i - 1) / 2; if (h[p].c <= h[i].c) break; (h[p], h[i]) = (h[i], h[p]); i = p; }
            }
            public bool Pop(out double c, out int a, out int b, out int sa, out int sb)
            {
                c = 0; a = b = sa = sb = 0;
                if (h.Count == 0) return false;
                E top = h[0]; c = top.c; a = top.a; b = top.b; sa = top.sa; sb = top.sb;
                E last = h[h.Count - 1]; h.RemoveAt(h.Count - 1);
                if (h.Count > 0)
                {
                    h[0] = last;
                    int i = 0;
                    while (true)
                    {
                        int l = 2 * i + 1, r = l + 1, m = i;
                        if (l < h.Count && h[l].c < h[m].c) m = l;
                        if (r < h.Count && h[r].c < h[m].c) m = r;
                        if (m == i) break;
                        (h[m], h[i]) = (h[i], h[m]); i = m;
                    }
                }
                return true;
            }
        }
    }
}
