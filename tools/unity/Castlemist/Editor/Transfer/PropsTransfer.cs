// castlemist: the first transfer contributor (exhaustive-importer WP06, 2026-11-19): each cell's Props,
// GW2 Merged and Colliders.
//
//   Props        one unit per child of Props (a placed prop, or a building group). Dropped when nothing of it is
//                shown (no enabled renderer and none merged away: hidden map-layer / event props, as on 2026-11-18)
//                or when it no longer stands on the target's ground (TransferContext.KeepFootprint: a 3x3 grid over
//                its footprint, at least 7 of 9 within the tolerance). A unit whose renderers were all merged away
//                is dropped after the cluster pass when its cluster stays (the merged mesh draws it).
//   GW2 Merged   LayoutMerge's clusters, matched to their members through the merge record
//                (Meshes/Merged/<cell>.txt, read only). A cluster whose members all stay is kept; one whose members
//                all go is dropped; a cluster that straddles changed ground is dropped and its kept members are
//                turned back on one by one, so only the off-ground members go. Nothing is merged again (that would
//                rewrite the source's merged meshes and record).
//   Colliders    GW2's collision (Collider_k MeshColliders). Triangles lying on the GW2 terrain (all three corners
//                within terrainColliderTolerance of the source ground, the idea of SmallBuild.DropCellColliders) are
//                dropped because the target has its own terrain; triangles over ground that changed are dropped as
//                the props there are. The rest is saved as new meshes in <export>/Transfer/<target>/Colliders
//                (stable paths, so GUIDs stay the same across runs).
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public sealed class PropsTransfer : ITransferContributor
    {
        public string Name => "props";
        public int Order => 0;
        public IEnumerable<string> CellChildren => new[] { "Props", "GW2 Merged", "Colliders" };

        public IEnumerable<TransferItem> Inventory(TransferContext ctx)
        {
            int props = 0, merged = 0, colliders = 0;
            foreach (Transform c in ctx.SourceCells)
            {
                props += c.Find("Props")?.childCount ?? 0;
                merged += c.Find("GW2 Merged")?.childCount ?? 0;
                colliders += c.Find("Colliders")?.GetComponentsInChildren<MeshCollider>(true).Length ?? 0;
            }
            yield return new TransferItem("cell", "Cell_*/Props", props, TransferRule.Carry, "kept where they stand on the target's ground; hidden ones dropped", Name);
            yield return new TransferItem("cell", "Cell_*/GW2 Merged", merged, TransferRule.Carry, "kept, dropped or split with their members", Name);
            yield return new TransferItem("cell", "Cell_*/Colliders", colliders, TransferRule.Carry, "terrain triangles and triangles over changed ground dropped", Name);
        }

        public IEnumerable<TransferBinding> Bindings(TransferContext ctx) { yield break; }

        public void Build(TransferContext ctx) { }

        static string FileName(string layout)
        {
            string s = new string(layout.Select(c => char.IsLetterOrDigit(c) ? c : '_').ToArray());
            return s.Length > 60 ? s.Substring(0, 60) : s;
        }

        static List<int> IndexPath(Transform t, Transform stop)
        {
            var p = new List<int>();
            for (; t != null && t != stop; t = t.parent) p.Add(t.GetSiblingIndex());
            p.Reverse();
            return p;
        }

        static Transform Follow(Transform root, List<int> path)
        {
            Transform t = root;
            foreach (int i in path) { if (i >= t.childCount) return null; t = t.GetChild(i); }
            return t;
        }

        /// World bounds from the mesh (also right for a renderer that is disabled).
        static bool WorldBounds(Renderer r, out Bounds b)
        {
            b = default;
            Mesh m = (r as MeshRenderer)?.GetComponent<MeshFilter>()?.sharedMesh ?? (r as SkinnedMeshRenderer)?.sharedMesh;
            if (m == null) { b = r.bounds; return b.size != Vector3.zero; }
            Bounds lb = m.bounds; Matrix4x4 M = r.localToWorldMatrix; bool first = true;
            for (int i = 0; i < 8; ++i)
            {
                Vector3 c = lb.center + Vector3.Scale(lb.extents, new Vector3((i & 1) == 0 ? -1 : 1, (i & 2) == 0 ? -1 : 1, (i & 4) == 0 ? -1 : 1));
                Vector3 w = M.MultiplyPoint3x4(c);
                if (first) { b = new Bounds(w, Vector3.zero); first = false; } else b.Encapsulate(w);
            }
            return true;
        }

        static bool UnionBounds(IEnumerable<Renderer> rs, out Bounds b)
        {
            b = default; bool any = false;
            foreach (Renderer r in rs)
            {
                if (!WorldBounds(r, out Bounds rb)) continue;
                if (!any) { b = rb; any = true; } else b.Encapsulate(rb);
            }
            return any;
        }

        public void BuildCell(TransferContext ctx, Transform src, Transform clone)
        {
            Transform sProps = src.Find("Props"), cProps = clone.Find("Props");
            // the merge record: which source renderers went into which cluster (path under the cell)
            var clusterOf = new Dictionary<Renderer, string>();
            string rec = ctx.ExportRoot + "/Meshes/Merged/" + FileName(src.name) + ".txt";
            if (File.Exists(rec))
            {
                var lines = File.ReadAllLines(rec).Select(l => l.Split('\t')).Where(x => x.Length == 2).ToList();
                var ids = lines.Select(x => GlobalObjectId.TryParse(x[0].Trim(), out GlobalObjectId id) ? id : default).ToArray();
                var objs = new Object[ids.Length];
                GlobalObjectId.GlobalObjectIdentifiersToObjectsSlow(ids, objs);
                for (int i = 0; i < objs.Length; ++i) if (objs[i] is Renderer r && r.transform.IsChildOf(src)) clusterOf[r] = lines[i][1];
                if (objs.Count(o => o == null) > 0) ctx.Add("merged: record entries not found", objs.Count(o => o == null));
            }

            // ---- props: the keep decision per unit
            int n = sProps != null ? sProps.childCount : 0;
            var keep = new bool[n];
            var visible = new bool[n];
            var srcUnits = new Transform[n];
            var cloneUnits = new Transform[n];
            var unitBounds = new Bounds[n];
            for (int i = 0; i < n; ++i)
            {
                Transform su = sProps.GetChild(i);
                srcUnits[i] = su; cloneUnits[i] = cProps.GetChild(i);
                Renderer[] rs = su.GetComponentsInChildren<Renderer>(true);
                bool vis = su.gameObject.activeSelf && rs.Any(r => r.enabled && r.gameObject.activeInHierarchy);
                bool mergedAway = rs.Any(r => r.gameObject.activeInHierarchy && clusterOf.ContainsKey(r));
                visible[i] = vis;
                ctx.Add("props: units in source");
                if (vis) ctx.Add("props: visible units in source");
                if (!vis && !mergedAway) { ctx.Add("props: dropped (hidden: map layer / event / no renderer)"); continue; }
                var shown = rs.Where(r => r.gameObject.activeInHierarchy).ToList();
                if (!UnionBounds(shown.Count > 0 ? shown : rs.ToList(), out Bounds b)) b = new Bounds(su.position, Vector3.zero);
                unitBounds[i] = b;
                if (!ctx.InSubset(src, b)) { ctx.Add("props: outside the subset"); continue; }
                keep[i] = ctx.KeepFootprint(b, out int good);
                bool? old = ctx.OldMaskKeeps(b.center);
                if (vis && old != null) ctx.Add("compare (visible units): auto " + (keep[i] ? "keep" : "drop") + " / 11-18 mask " + (old.Value ? "keep" : "drop"));
                if (!keep[i]) ctx.Add(vis ? "props: dropped (visible, off the target's ground)" : "props: dropped (merged away, off the target's ground)");
            }

            // 2026-11-19: the kept units' footprints (0.5 m margin), so mask-mode collision keeps what stands on kept props
            ctx.KeptBounds.Clear();
            for (int i = 0; i < n; ++i) if (keep[i]) { Bounds kb = unitBounds[i]; kb.Expand(0.5f); ctx.KeptBounds.Add(kb); }

            // ---- merged clusters
            int UnitOf(Renderer r)
            {
                Transform t = r.transform;
                while (t != null && t.parent != sProps) t = t.parent;
                return t == null ? -1 : t.GetSiblingIndex();
            }
            var members = clusterOf.GroupBy(kv => kv.Value).ToDictionary(g => g.Key, g => g.Select(kv => kv.Key).ToList());
            var reenable = new List<Renderer>();
            foreach (var kv in members)
            {
                Transform cc = clone.Find(kv.Key);
                if (cc == null) continue;   // inside a unit that went, or not there
                var units = kv.Value.Select(UnitOf).Where(u => u >= 0).Distinct().ToList();
                if (units.Count == 0) continue;
                int kept = units.Count(u => keep[u]);
                bool inUnit = kv.Key.StartsWith("Props/", StringComparison.Ordinal);   // a building's own cluster goes with the building
                if (inUnit) continue;
                ctx.Add("merged: clusters in source");
                if (kept == units.Count) { ctx.Add("merged: clusters kept"); continue; }
                Object.DestroyImmediate(cc.gameObject);
                if (kept == 0) { ctx.Add("merged: clusters dropped (all members off the target's ground)"); continue; }
                ctx.Add("merged: clusters split (members on both sides)");
                foreach (Renderer r in kv.Value)
                {
                    int u = UnitOf(r);
                    if (u < 0 || !keep[u]) continue;
                    Transform cr = Follow(cloneUnits[u], IndexPath(r.transform, srcUnits[u]));
                    Renderer c = cr != null ? cr.GetComponent<Renderer>() : null;
                    if (c != null) reenable.Add(c);
                }
            }
            // clusters with no record (merged by hand, or the record is missing): their own footprint
            Transform cm = clone.Find("GW2 Merged"), sm = src.Find("GW2 Merged");
            if (cm != null && sm != null)
                for (int i = cm.childCount - 1; i >= 0; --i)
                {
                    string path = "GW2 Merged/" + cm.GetChild(i).name;
                    if (members.ContainsKey(path)) continue;
                    Transform s = sm.Find(cm.GetChild(i).name);
                    ctx.Add("merged: clusters in source");
                    if (s != null && UnionBounds(s.GetComponentsInChildren<Renderer>(true), out Bounds b) && ctx.InSubset(src, b) && ctx.KeepFootprint(b, out _)) { ctx.Add("merged: clusters kept"); ctx.Add("merged: clusters without a record (own footprint)"); continue; }
                    Object.DestroyImmediate(cm.GetChild(i).gameObject);
                    ctx.Add("merged: clusters dropped (no record, own footprint off the ground)");
                }
            foreach (Renderer r in reenable) r.enabled = true;
            ctx.Add("merged: renderers turned back on (split clusters)", reenable.Count);

            // ---- apply the props decisions on the clone
            int scriptsGone = 0;
            for (int i = 0; i < n; ++i)
            {
                Transform cu = cloneUnits[i];
                if (cu == null) continue;
                bool drop = !keep[i];
                if (!drop && !visible[i] && !cu.GetComponentsInChildren<Renderer>(true).Any(r => r.enabled))
                {
                    drop = true;   // all of it is drawn by a kept cluster
                    ctx.Add("props: merged-away units removed (their cluster draws them)");
                }
                if (!drop) continue;
                scriptsGone += cu.GetComponentsInChildren<MonoBehaviour>(true).Count(m => m != null);
                Object.DestroyImmediate(cu.gameObject);
            }
            if (scriptsGone > 0) ctx.Add("props: behaviours on removed units", scriptsGone);
            if (cProps != null)
            {
                ctx.Add("props: units kept", cProps.childCount);
                ctx.Add("props: visible units kept", Enumerable.Range(0, n).Count(i => keep[i] && visible[i]));
            }

            // ---- colliders
            Transform cCol = clone.Find("Colliders");
            if (cCol != null)
            {
                var mcs = cCol.GetComponentsInChildren<MeshCollider>(true);
                if (mcs.Length > 0) ctx.CellsWithColliders.Add(src.name);
                string dir = ctx.AssetDir + "/Colliders";
                ctx.EnsureFolder(dir);
                for (int k = 0; k < mcs.Length; ++k)
                {
                    MeshCollider mc = mcs[k];
                    if (mc.sharedMesh == null) continue;
                    var twF = System.Diagnostics.Stopwatch.StartNew();
                    Mesh m = FilterCollider(ctx, mc, src);
                    ctx.Add("time ms: collider filter + weld", twF.ElapsedMilliseconds);
                    var twS = System.Diagnostics.Stopwatch.StartNew();
                    if (m == null) { Object.DestroyImmediate(mc.gameObject); ctx.Add("colliders: mesh colliders emptied (all terrain / changed ground)"); continue; }
                    string path = dir + "/" + src.name + "_" + k + ".asset";
                    Mesh existing = AssetDatabase.LoadAssetAtPath<Mesh>(path);
                    if (existing != null)
                    {
                        existing.Clear();
                        existing.indexFormat = m.indexFormat;
                        existing.SetVertices(m.vertices);
                        existing.SetTriangles(m.triangles, 0, true);
                        existing.name = m.name;
                        EditorUtility.SetDirty(existing);
                        Object.DestroyImmediate(m);
                        m = existing;
                    }
                    else AssetDatabase.CreateAsset(m, path);
                    ctx.Add("time ms: collider asset write", twS.ElapsedMilliseconds);
                    mc.sharedMesh = m;
                    ctx.Add("colliders: mesh colliders kept");
                }
                if (cCol.GetComponentsInChildren<MeshCollider>(true).Length == 0) Object.DestroyImmediate(cCol.gameObject);
            }

            // ---- rays for the placement check: kept props that have collision under them, dropped props
            Transform cCol2 = clone.Find("Colliders");
            var kept2 = cCol2 != null ? cCol2.GetComponentsInChildren<MeshCollider>(true).Where(c => c.sharedMesh != null).ToList() : new List<MeshCollider>();
            int hits = 0, misses = 0;
            for (int i = 0; i < n && (hits < 4 || misses < 4); ++i)
            {
                if (!visible[i] || unitBounds[i].size == Vector3.zero) continue;
                Bounds b = unitBounds[i];
                if (keep[i] && hits < 4 && kept2.Count > 0 && b.size.x > 1f && b.size.z > 1f)
                {
                    var ray = new Ray(new Vector3(b.center.x, b.max.y + 2f, b.center.z), Vector3.down);
                    float best = float.NegativeInfinity;
                    foreach (MeshCollider c in kept2) if (c.Raycast(ray, out RaycastHit h, b.size.y + 4f) && h.point.y > best) best = h.point.y;
                    if (best >= b.min.y - 0.5f)
                    {
                        Vector3 t = ctx.ToTarget(new Vector3(b.center.x, b.max.y + 2f, b.center.z));
                        ctx.HitRays.Add(new Vector4(t.x, t.y, t.z, best + ctx.Position.y));
                        ++hits;
                    }
                }
                else if (!keep[i] && misses < 4 && b.size.x > 1f)
                {
                    Vector3 t = ctx.ToTarget(new Vector3(b.center.x, b.max.y + 2f, b.center.z));
                    ctx.MissRays.Add(t);
                    ++misses;
                }
            }
        }

        /// Height of source-space point @p p over the target ground, in metres; NaN where the target has no ground.
        static float Over(TransferContext ctx, Vector3 p)
        {
            Vector3 t = ctx.ToTarget(p);
            return t.y - ctx.BuriedGround.Sample(t.x, t.z);
        }

        /// The collider's triangles without the terrain ones and without those over changed ground; null when none stay.
        static Mesh FilterCollider(TransferContext ctx, MeshCollider mc, Transform srcCell)
        {
            Mesh src = mc.sharedMesh;
            Vector3[] v = src.vertices;
            Matrix4x4 M = mc.transform.localToWorldMatrix;
            var w = new Vector3[v.Length];
            for (int i = 0; i < v.Length; ++i) w[i] = M.MultiplyPoint3x4(v[i]);
            var hug = new bool[v.Length];
            for (int i = 0; i < v.Length; ++i)
            {
                float s = ctx.Src != null ? ctx.Src.Sample(w[i].x, w[i].z) : float.NaN;
                hug[i] = !float.IsNaN(s) && Mathf.Abs(w[i].y - s) < ctx.HugTolerance;
            }
            // keep.buriedMargin (2026-11-24): height over the target ground per vertex. 44% of Syntri's kept collision in
            // Guildstone (4.1M of 9.4M triangles) lay 1 m or more under the Unity Terrain, where no player gets (no holes).
            float[] over = null;
            if (ctx.BuriedGround != null && ctx.BuriedMargin > 0f)
            {
                over = new float[v.Length];
                for (int i = 0; i < v.Length; ++i) over[i] = Over(ctx, w[i]);
            }
            var tris = new List<int>();
            int total = 0, terrain = 0, changed = 0, outside = 0, buried = 0;
            for (int sm = 0; sm < src.subMeshCount; ++sm)
            {
                if (src.GetTopology(sm) != MeshTopology.Triangles) continue;
                int[] idx = src.GetTriangles(sm);
                for (int k = 0; k + 2 < idx.Length; k += 3)
                {
                    int a = idx[k], b = idx[k + 1], c = idx[k + 2];
                    ++total;
                    if (hug[a] && hug[b] && hug[c]) { ++terrain; continue; }
                    Vector3 cen = (w[a] + w[b] + w[c]) / 3f;
                    if (ctx.SourceRect != null && !ctx.InSubset(srcCell, new Bounds(cen, Vector3.zero))) { ++outside; continue; }
                    if (!ctx.KeepAll && ctx.GroundAgrees(cen.x, cen.z) == false) { ++changed; continue; }
                    // keep mode "mask": the mask's removed ground loses its collision too, except under a kept prop
                    // (2026-11-19: 181,786 Syntri triangles stood where the hand mask had removed their props)
                    if (ctx.KeepByMask && ctx.OldMaskKeeps(cen) == false && !ctx.KeptBounds.Any(kb => kb.Contains(cen))) { ++changed; continue; }
                    if (over != null)
                    {
                        float mg = -ctx.BuriedMargin;   // NaN (no target ground there) fails every test: the triangle stays
                        if (over[a] < mg && over[b] < mg && over[c] < mg && Over(ctx, (w[a] + w[b]) * 0.5f) < mg && Over(ctx, (w[b] + w[c]) * 0.5f) < mg
                            && Over(ctx, (w[a] + w[c]) * 0.5f) < mg && Over(ctx, cen) < mg) { ++buried; continue; }
                    }
                    tris.Add(a); tris.Add(b); tris.Add(c);
                }
            }
            if (buried > 0) ctx.Add("colliders: triangles dropped (under the target ground)", buried);
            ctx.Add("colliders: triangles in source", total);
            ctx.Add("colliders: triangles dropped (on the GW2 terrain)", terrain);
            ctx.Add("colliders: triangles dropped (over changed ground)", changed);
            if (outside > 0) ctx.Add("colliders: triangles dropped (outside the subset)", outside);
            ctx.Add("colliders: triangles kept", tris.Count / 3);
            if (tris.Count == 0) return null;
            // compact and weld the vertices (the exported collision is unindexed: 3 vertices a triangle). 2026-11-19: with a
            // colliderGrid (metres, target profile) the vertices are clustered on that grid (in the mesh's own units) and the
            // triangles that collapse or repeat are dropped: GW2's collision is far denser than a player can feel (Syntri's
            // kept collision was 8.56M triangles); without one, only equal positions are merged (lossless).
            float sc = Mathf.Max(M.GetColumn(0).magnitude, 1e-6f);
            float g = ctx.ColliderGrid > 0f ? ctx.ColliderGrid / sc : 0f;
            var map = new Dictionary<long, int>();
            var exact = new Dictionary<Vector3Int, int>();
            var nv = new List<Vector3>();
            for (int i = 0; i < tris.Count; ++i)
            {
                Vector3 p = v[tris[i]];
                int j;
                if (g > 0f)
                {
                    long qx = Mathf.FloorToInt(p.x / g) & 0x1FFFFF, qy = Mathf.FloorToInt(p.y / g) & 0x1FFFFF, qz = Mathf.FloorToInt(p.z / g) & 0x1FFFFF;
                    long key = (qx << 42) | (qy << 21) | qz;
                    if (!map.TryGetValue(key, out j)) { j = nv.Count; map[key] = j; nv.Add(p); }
                }
                else
                {
                    var key = new Vector3Int(BitConverter.SingleToInt32Bits(p.x), BitConverter.SingleToInt32Bits(p.y), BitConverter.SingleToInt32Bits(p.z));
                    if (!exact.TryGetValue(key, out j)) { j = nv.Count; exact[key] = j; nv.Add(p); }
                }
                tris[i] = j;
            }
            if (g > 0f)
            {
                var seen = new HashSet<long>();
                var kept = new List<int>(tris.Count);
                int collapsed = 0;
                for (int k = 0; k + 2 < tris.Count; k += 3)
                {
                    int a = tris[k], b = tris[k + 1], c = tris[k + 2];
                    if (a == b || b == c || a == c) { ++collapsed; continue; }
                    int lo = Mathf.Min(a, Mathf.Min(b, c)), hi = Mathf.Max(a, Mathf.Max(b, c)), mid = a + b + c - lo - hi;
                    long tk = ((long)lo << 42) | ((long)mid << 21) | (long)hi;
                    if (!seen.Add(tk)) { ++collapsed; continue; }
                    kept.Add(a); kept.Add(b); kept.Add(c);
                }
                ctx.Add("colliders: triangles collapsed by the collider grid", collapsed);
                tris = kept;
                if (tris.Count == 0) return null;
            }
            ctx.Add("colliders: triangles after welding", tris.Count / 3);
            ctx.Add("colliders: vertices kept (welded)", nv.Count);
            var m = new Mesh { name = src.name + " (transfer)", indexFormat = nv.Count > 65535 ? IndexFormat.UInt32 : IndexFormat.UInt16 };
            m.SetVertices(nv);
            m.SetTriangles(tris, 0, true);
            return m;
        }
    }
}
