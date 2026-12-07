// castlemist: the water transfer contributor (exhaustive-importer WP09 step 6, 2026-11-20).
//
//   Raised water surfaces   the source map's "GW2 Water Surface <i>" (GW2Water.Surfaces: watr waterSurfaces as wet-grid
//                           sheets) are rebuilt for the target as a GW2Water.WetCell grid over the source sheet: a cell stays where the target ground (TargetGround,
//                           at the placed position) lies below the water there, and inside the subset rect when there is
//                           one. Meshes are saved at stable paths (<export>/Transfer/<target>/Water/), so GUIDs survive
//                           a re-run. They draw with a copy of the surface material without the source sea's depth bake
//                           (_MainTex / _MapRect index the source map's coordinates): with the camera depth texture the
//                           water colours by real depth, without it the GW2 Water shader draws its deep colour.
//   Water props             water props (river-water, water-refract, 54122 / 74575 ...): PropsTransfer carries them with
//                           the rest of each cell's Props.
//   Rivers                  GW2Rivers' "GW2 River *" ribbons (Issue 7, the rive rivers; on Syntri most river water is
//                           these, not props): not carried yet, listed as dropped.
//   Holes                   dropped: the user decided on 2026-11-20 that Guildstone keeps its ground solid (Syntri's
//                           two hole areas there are not cut).
//   Sea plane               not applicable: the target has its own sea.
//   Underwater switch       not carried yet (its volumes are map-space prisms; the target's own audio / look first).
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist
{
    public sealed class WaterTransfer : ITransferContributor
    {
        public string Name => "water";
        public int Order => 20;
        public IEnumerable<string> CellChildren => new string[0];

        static List<MeshRenderer> Surfaces(TransferContext ctx)
        {
            return ctx.MapRoot.transform.Cast<Transform>()
                      .Where(t => t.name.StartsWith(GW2Water.SurfacePrefix, System.StringComparison.Ordinal))
                      .Select(t => t.GetComponent<MeshRenderer>()).Where(r => r != null && r.GetComponent<MeshFilter>()?.sharedMesh != null)
                      .OrderBy(r => r.name, System.StringComparer.Ordinal).ToList();
        }

        public IEnumerable<TransferItem> Inventory(TransferContext ctx)
        {
            yield return new TransferItem("water", GW2Water.SurfacePrefix + "*", Surfaces(ctx).Count, TransferRule.CarryRebind,
                                          "rebuilt where the target's ground is below the water; no source sea bake", Name);
            yield return new TransferItem("water", "Cell_*/Props (water props)", 0, TransferRule.Carry, "carried by props", Name);
            yield return new TransferItem("water", "terrain holes", 0, TransferRule.Drop, "the user's decision (2026-11-20): the target keeps its ground solid", Name);
            int rivers = ctx.MapRoot.transform.Cast<Transform>().Count(t => t.name.StartsWith(GW2Rivers.Prefix, System.StringComparison.Ordinal));
            yield return new TransferItem("water", GW2Rivers.Prefix + "*", rivers, ctx.KeepAll ? TransferRule.Carry : TransferRule.Drop,
                                          ctx.KeepAll ? "carried whole (keep all: the source ground comes along)"
                                                      : "not carried on a foreign ground (rebuild with Castlemist > Rivers on the target's ground)", Name);
            bool plane = ctx.MapRoot.transform.Find(GW2Water.PlaneName) != null;
            yield return new TransferItem("water", GW2Water.PlaneName, plane ? 1 : 0, TransferRule.NotApplicable, "the target has its own sea", Name);
            yield return new TransferItem("water", "GW2 Underwater", 0, TransferRule.Drop, "not carried yet (WP16 audio / look first)", Name);
        }

        public void BuildCell(TransferContext ctx, Transform src, Transform clone) { }

        public IEnumerable<TransferBinding> Bindings(TransferContext ctx) { yield break; }

        public void Build(TransferContext ctx)
        {
            if (ctx.KeepAll) CarryRivers(ctx);
            List<MeshRenderer> surfaces = Surfaces(ctx);
            if (surfaces.Count == 0) { ctx.Lines.Add("water: no raised surfaces in the source"); return; }
            string dir = ctx.AssetDir + "/Water";
            ctx.EnsureFolder(dir);
            Material mat = TargetMaterial(ctx, surfaces[0].sharedMaterial, dir);
            var parent = new GameObject("GW2 Water");
            parent.transform.SetParent(ctx.Systems, false);
            int kept = 0, dropped = 0;
            long trisIn = 0, trisOut = 0;
            foreach (MeshRenderer r in surfaces)
            {
                Mesh src = r.GetComponent<MeshFilter>().sharedMesh;
                Transform st = r.transform;
                Vector3[] v = src.vertices;
                int[] tri = src.triangles;
                trisIn += tri.Length / 3;
                // The source sheet in world XZ (its triangles: an outline laid whole, or the source's own wet grid), then a
                // WetCell grid over it: a cell is kept where its centre is on the sheet and the target's ground under it
                // (a corner or the centre, at the placed position) is below the water.
                var wx = new Vector2[v.Length];
                float waterY = 0f;
                for (int k = 0; k < v.Length; ++k) { Vector3 w = st.TransformPoint(v[k]); wx[k] = new Vector2(w.x, w.z); waterY += w.y; }
                waterY /= Mathf.Max(v.Length, 1);
                float minX = wx.Min(p => p.x), maxX = wx.Max(p => p.x), minZ = wx.Min(p => p.y), maxZ = wx.Max(p => p.y);
                float step = GW2Water.WetCell;
                int nx = Mathf.CeilToInt((maxX - minX) / step), nz = Mathf.CeilToInt((maxZ - minZ) / step);
                bool OnSheet(float x, float z)
                {
                    var p = new Vector2(x, z);
                    for (int k = 0; k + 2 < tri.Length; k += 3)
                        if (InTri(p, wx[tri[k]], wx[tri[k + 1]], wx[tri[k + 2]])) return true;
                    return false;
                }
                float Wet(float x, float z)   // target ground minus the water there (negative: under water); NaN outside the target
                {
                    Vector3 t = ctx.ToTarget(new Vector3(x, waterY, z));
                    if (ctx.Ground != null) return ctx.Ground.Sample(t.x, t.z) - t.y;
                    // keep all without a target ground dump: the source ground decides (the map is placed whole)
                    float sg = ctx.Src != null ? ctx.Src.Sample(x, z) : float.NaN;
                    return float.IsNaN(sg) ? -1f : sg - waterY;
                }
                var nv = new List<Vector3>(); var nuv = new List<Vector2>(); var ntl = new List<int>();
                var index = new Dictionary<long, int>();
                int V(int i, int j)
                {
                    long key = (long)i * (nz + 1) + j;
                    if (!index.TryGetValue(key, out int idx))
                    {
                        idx = nv.Count; index[key] = idx;
                        float x = minX + i * step, z = minZ + j * step;
                        nv.Add(st.InverseTransformPoint(new Vector3(x, waterY, z)));
                        nuv.Add(new Vector2(nv[idx].x, nv[idx].z));   // as GW2Water.Surfaces: uv = local (x, z)
                    }
                    return idx;
                }
                for (int i = 0; i < nx; ++i)
                    for (int j = 0; j < nz; ++j)
                    {
                        float x0 = minX + i * step, z0 = minZ + j * step, cx = x0 + step * 0.5f, cz = z0 + step * 0.5f;
                        if (ctx.SourceRect.HasValue && !ctx.SourceRect.Value.Contains(new Vector2(cx, cz))) continue;
                        if (!OnSheet(cx, cz)) continue;
                        float c = Wet(cx, cz);
                        if (float.IsNaN(c)) continue;
                        float low = Mathf.Min(c, Mathf.Min(Mathf.Min(Wet(x0, z0), Wet(x0 + step, z0)), Mathf.Min(Wet(x0, z0 + step), Wet(x0 + step, z0 + step))));
                        if (!(low < 0f)) continue;
                        int a = V(i, j), b = V(i + 1, j), d = V(i + 1, j + 1), e = V(i, j + 1);
                        ntl.Add(a); ntl.Add(e); ntl.Add(d); ntl.Add(a); ntl.Add(d); ntl.Add(b);
                    }
                if (ntl.Count == 0) { ++dropped; continue; }
                trisOut += ntl.Count / 3;
                int[] nt = ntl.ToArray();
                string path = dir + "/GW2_WaterSurface_" + r.name.Substring(GW2Water.SurfacePrefix.Length) + ".asset";
                Mesh mesh = AssetDatabase.LoadAssetAtPath<Mesh>(path);
                bool fresh = mesh == null;
                if (fresh) mesh = new Mesh();
                mesh.Clear();
                mesh.name = Path.GetFileNameWithoutExtension(path);   // the asset file's name (Unity warns otherwise)
                mesh.indexFormat = nv.Count > 65000 ? IndexFormat.UInt32 : IndexFormat.UInt16;
                mesh.SetVertices(nv);
                mesh.SetUVs(0, nuv);
                mesh.SetTriangles(nt, 0);
                mesh.RecalculateNormals();
                if (mesh.normals.Length > 0 && st.TransformDirection(mesh.normals[0]).y < 0) { System.Array.Reverse(nt); mesh.SetTriangles(nt, 0); mesh.RecalculateNormals(); }
                mesh.RecalculateBounds();
                if (fresh) AssetDatabase.CreateAsset(mesh, path); else EditorUtility.SetDirty(mesh);
                var go = new GameObject(r.name);
                go.transform.SetParent(parent.transform, false);
                go.transform.SetPositionAndRotation(st.position, st.rotation);
                go.transform.localScale = st.lossyScale;
                go.AddComponent<MeshFilter>().sharedMesh = mesh;
                var mr = go.AddComponent<MeshRenderer>();
                mr.sharedMaterial = mat;
                mr.shadowCastingMode = ShadowCastingMode.Off;
                mr.receiveShadows = false;
                mr.lightProbeUsage = LightProbeUsage.Off;
                ++kept;
            }
            ctx.Add("water surfaces carried", kept);
            ctx.Add("water surfaces dropped (no wet target ground)", dropped);
            ctx.Lines.Add("water: " + kept + " of " + surfaces.Count + " raised surface(s) carried, " + trisOut + " of " + trisIn +
                          " triangle(s) kept (target ground below the water); material " + (mat != null ? mat.name : "none"));
        }

        static bool InTri(Vector2 p, Vector2 a, Vector2 b, Vector2 c)
        {
            float d1 = (p.x - b.x) * (a.y - b.y) - (a.x - b.x) * (p.y - b.y);
            float d2 = (p.x - c.x) * (b.y - c.y) - (b.x - c.x) * (p.y - c.y);
            float d3 = (p.x - a.x) * (c.y - a.y) - (c.x - a.x) * (p.y - a.y);
            bool neg = d1 < 0 || d2 < 0 || d3 < 0, pos = d1 > 0 || d2 > 0 || d3 > 0;
            return !(neg && pos);
        }

        /// The surface material for the target: the source's look without the source sea's depth bake.
        /// Keep all: the river ribbons lie on the source ground, which comes along whole, so each is carried as it is
        /// (its mesh copied into the package, its material once per source material).
        static void CarryRivers(TransferContext ctx)
        {
            var rivers = ctx.MapRoot.transform.Cast<Transform>().Where(t => t.name.StartsWith(GW2Rivers.Prefix, System.StringComparison.Ordinal))
                            .Select(t => t.GetComponent<MeshRenderer>()).Where(r => r != null && r.GetComponent<MeshFilter>()?.sharedMesh != null).ToList();
            if (rivers.Count == 0) return;
            string dir = ctx.AssetDir + "/Water";
            ctx.EnsureFolder(dir);
            var parent = new GameObject("GW2 Rivers");
            parent.transform.SetParent(ctx.Systems, false);
            var mats = new Dictionary<Material, Material>();
            int n = 0;
            foreach (MeshRenderer r in rivers)
            {
                Mesh src = r.GetComponent<MeshFilter>().sharedMesh;
                string path = dir + "/GW2_River_" + n + ".asset";
                var mesh = AssetDatabase.LoadAssetAtPath<Mesh>(path);
                if (mesh != null) { EditorUtility.CopySerialized(src, mesh); }
                else { mesh = Object.Instantiate(src); AssetDatabase.CreateAsset(mesh, path); }
                mesh.name = Path.GetFileNameWithoutExtension(path);
                Material sm = r.sharedMaterial;
                if (sm != null && !mats.TryGetValue(sm, out Material tm))
                {
                    string mp = dir + "/GW2_River_" + mats.Count + ".mat";
                    tm = AssetDatabase.LoadAssetAtPath<Material>(mp);
                    if (tm == null) { tm = new Material(sm); AssetDatabase.CreateAsset(tm, mp); }
                    else { tm.shader = sm.shader; tm.CopyPropertiesFromMaterial(sm); }
                    tm.name = Path.GetFileNameWithoutExtension(mp);
                    tm.renderQueue = sm.renderQueue;
                    tm.enableInstancing = true;
                    EditorUtility.SetDirty(tm);
                    mats[sm] = tm;
                }
                var go = new GameObject(r.name);
                go.transform.SetParent(parent.transform, false);
                Transform st = r.transform;
                go.transform.SetPositionAndRotation(st.position, st.rotation);   // the package is in source space (as the surfaces below)
                go.transform.localScale = st.lossyScale;
                go.AddComponent<MeshFilter>().sharedMesh = mesh;
                var mr = go.AddComponent<MeshRenderer>();
                mr.sharedMaterial = sm != null ? mats[sm] : null;
                mr.shadowCastingMode = ShadowCastingMode.Off;
                mr.receiveShadows = false;
                mr.lightProbeUsage = LightProbeUsage.Off;
                ++n;
            }
            ctx.Add("rivers carried", n);
            ctx.Lines.Add("water: " + n + " river ribbon(s) carried whole (keep all)");
        }

        static Material TargetMaterial(TransferContext ctx, Material src, string dir)
        {
            if (src == null) return null;
            string path = dir + "/GW2_WaterSurface_" + ctx.Target.Name + ".mat";
            var mat = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (mat == null) { mat = new Material(src); AssetDatabase.CreateAsset(mat, path); }
            else { mat.shader = src.shader; mat.CopyPropertiesFromMaterial(src); }
            mat.name = Path.GetFileNameWithoutExtension(path);
            if (mat.HasProperty("_MainTex")) mat.SetTexture("_MainTex", null);
            if (mat.HasProperty("_MapRect")) mat.SetVector("_MapRect", Vector4.zero);
            mat.renderQueue = src.renderQueue;
            mat.enableInstancing = true;
            EditorUtility.SetDirty(mat);
            return mat;
        }
    }
}
