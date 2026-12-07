// castlemist: a map's upright trees as Unity Terrain tree instances on the target's terrain tiles (2026-11-21, Guildstone
// port: the frame is CPU-bound on draw submission, Syntri's props ~95% of it). A terrain draws and culls its trees in
// native code with no GameObject per tree; whether the Built-in RP also GPU-instances LODGroup mesh trees (their
// materials have GPU instancing on) is UNPROVEN: check it in the Frame Debugger ("Draw Mesh (instanced)").
//
// What converts (per placed unit under a cell's Props, after the props contributor's keep decision, read from the live
// source scene, never from the manifest: 11,480 placements carry blit texture swaps and 1,663 a placement colour, both
// as per-placement material variants):
//   candidate   a material with GW2's tree wind (_VegMode 2: AMATs 56795 69668 47468 57606 78966, CastlemistMaterials
//               Vegetation()) on one of its renderers, or the model in terrainTrees.extraModels; not in excludeModels;
//   shape       a LODGroup on the unit's root, nothing in it but Transform / MeshFilter / MeshRenderer / LODGroup, every
//               renderer on and active (a renderer merged away by LayoutMerge is off in the source: the unit stays);
//   upright     TreeInstance holds a position, a yaw, widthScale / heightScale and a colour: no X/Z tilt. Units tilted
//               more than maxTiltDeg stay props (GW2 tilts its trees: Syntri's median tree tilt is ~20 degrees, only ~79
//               of 1,748 tree-AMAT placements are within 2). The tilt under the limit is dropped (the top moves);
//   uniform     a uniform world scale (within uniformScaleTolerance): width = height = that scale;
//   ground      the pivot against the target's ground (profile ground dump): from groundBelow m below it (GW2 sinks tree
//               pivots into the ground: most Syntri trees sit 0.5-5 m under it) to groundAbove m above it. Higher means
//               the tree stands on a rock or a building prop, which a terrain tree cannot follow: it stays a prop. Over
//               no target ground (outside the tiles): stays a prop. The tree keeps its source height (no snapping).
// Prototypes: one prefab per distinct unit (its prefab model + every renderer's mesh and materials, which carries the
// placement colours and the blit swaps, + its LOD transitions + child transforms): <export>/Transfer/<target>/
// TreePrototypes/<model>_<hash>.prefab, the converted unit copied with its transform reset. TreeInstance.color is not
// used: GW2.shader does not read _TreeInstanceColor (grep: no Castlemist shader does), so a tint is its own prototype.
// No colliders: the kit prefabs have none (FBX addColliders 0); GW2's collision stays in the cells' Colliders meshes.
// They are held in the package by an inactive "GW2 Terrain Tree Prototypes" under Systems (so Copy's GUID closure
// carries them); it never draws.
//
// Outputs (package folder): terrain_trees.json (prototypes as target asset paths, trees in target world space, the units
// they replace) and the target snippets filled from TransferTemplates/terrain_trees_template.cs.txt: terrain_trees_dry
// (counts only), _compare (trees placed, the live props left on: check that they overlap), _apply (trees placed, any live
// prop unit they replace switched off) and _remove (our prototypes and trees taken off every tile, the units switched back
// on). removeFromPackage is off by default: the units stay in the cell prefabs, so _compare can show both and _apply /
// _remove are reversible; turn it on (and rebuild the package) only once _compare matched, after which a fresh placement
// no longer carries them. yawSign (profile, 1 / -1) flips the TreeInstance yaw if _compare shows it mirrored.
// Units of maxSize m and more (default CellProxies.KeepRealSize) stay props: the big proxy pass keeps them real to 150 m.
//
// Far stand-ins: the proxies (ProxiesTransfer) were baked with these trees in them and the switcher's references to the
// removed renderers become null (skipped). The snippet sets the terrains' treeDistance (profile, default 60 m, the
// textured proxies' near distance; read from the source's switcher when the profile has none): beyond it the proxy draws the tree, nearer the terrain does. Trees of a 64 m tile that
// is still real but more than treeDistance away are not drawn (a gap of at most a tile's diagonal); a larger treeDistance
// trades that gap for trees drawn twice (tree + proxy). UNPROVEN which reads better; a tree-free proxy bake would end it.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public sealed class TerrainTreesTransfer : ITransferContributor
    {
        public string Name => "terrain-trees";
        public int Order => 10;   // after the props' keep decision (0), before water (20) and the proxies' switcher rebuild (30)
        public IEnumerable<string> CellChildren => new string[0];

        public const string HolderName = "GW2 Terrain Tree Prototypes";

        sealed class Proto { public string Key, AssetPath; public long Model; public int Count; public float LodSize; }
        sealed class Tree { public int Proto; public Vector3 P; public float Yaw, Scale, GroundY, Tilt; public string Unit; }

        // ---- settings (profile: maps.<id>.terrainTrees)
        bool loaded, enabled, removeFromPackage;
        float maxTilt, below, above, scaleTol, treeDistance, crossFade, yawSign, bigSize;
        int fullLod;
        HashSet<long> extra, exclude;
        TargetGround ground;

        readonly List<Proto> protos = new List<Proto>();
        readonly Dictionary<string, int> protoOf = new Dictionary<string, int>(StringComparer.Ordinal);
        readonly List<Tree> trees = new List<Tree>();
        readonly int[] tiltHist = new int[6];          // candidates by tilt: <=1, <=2, <=3, <=5, <=10, more
        readonly int[] dyHist = new int[7];            // candidates by pivot - ground: <-5, -5..-2, -2..-0.5, +-0.5, 0.5..2, 2..5, >5

        static List<long> Longs(Dictionary<string, object> d, string k)
        {
            return d != null && d.TryGetValue(k, out object v) && v is List<object> l ? l.Select(x => Convert.ToInt64(x, CultureInfo.InvariantCulture)).ToList() : new List<long>();
        }

        void Load(TransferContext ctx)
        {
            if (loaded) return;
            loaded = true;
            var s = TransferTarget.Obj(ctx.Map, "terrainTrees");
            enabled = s != null && TransferTarget.Bool(s, "enabled", false);
            removeFromPackage = TransferTarget.Bool(s, "removeFromPackage", false);
            yawSign = (float)TransferTarget.Num(s, "yawSign", 1.0) < 0 ? -1f : 1f;
            bigSize = (float)TransferTarget.Num(s, "maxSize", CellProxies.KeepRealSize);
            maxTilt = (float)TransferTarget.Num(s, "maxTiltDeg", 2.0);
            below = (float)TransferTarget.Num(s, "groundBelow", 6.0);
            above = (float)TransferTarget.Num(s, "groundAbove", 1.0);
            scaleTol = (float)TransferTarget.Num(s, "uniformScaleTolerance", 0.01);
            treeDistance = (float)TransferTarget.Num(s, "treeDistance", -1.0);
            if (treeDistance <= 0f)
            {
                // the source's small-prop switcher near distance (the textured proxies take the trees over beyond it)
                treeDistance = CellProxies.TexturedNear;
                Type sw = SceneSetup.FindType("Castlemist.GW2CellSwitcher");
                if (sw != null && ctx.EnvRoot != null)
                    foreach (Transform t in ctx.EnvRoot.transform)
                        if (t.name == CellProxies.SwitcherName && t.GetComponent(sw) is Component c && sw.GetField("nearDistance")?.GetValue(c) is float nd && nd > 0f) treeDistance = nd;
                ctx.Lines.Add("terrain trees: treeDistance " + F(treeDistance) + " m from the source's " + CellProxies.SwitcherName + " (the GMMenu near slider changes the switcher at runtime, not the terrains)");
            }
            crossFade = (float)TransferTarget.Num(s, "treeCrossFadeLength", 5.0);
            fullLod = (int)TransferTarget.Num(s, "treeMaximumFullLODCount", 2000);
            extra = new HashSet<long>(Longs(s, "extraModels"));
            exclude = new HashSet<long>(Longs(s, "excludeModels"));
            if (!enabled) return;
            ground = TargetGround.Load(TransferTarget.Obj(ctx.Map, "ground") ?? TransferTarget.Obj(ctx.Target.Raw, "ground"));
            if (ground == null) { ctx.Lines.Add("terrain trees: no target ground dump (profile ground.dump): nothing converted"); enabled = false; }
            if (Mathf.Abs(ctx.Yaw) > 0.01f) ctx.Lines.Add("terrain trees: placement yaw " + ctx.Yaw + " added to each tree's yaw (UNPROVEN sign)");
        }

        static long ModelOf(string unitName)
        {
            int u = unitName.IndexOf('_');
            return long.TryParse(u > 0 ? unitName.Substring(0, u) : unitName, NumberStyles.Integer, CultureInfo.InvariantCulture, out long id) ? id : -1;
        }

        static bool TreeWind(Renderer r)
        {
            foreach (Material m in r.sharedMaterials)
                if (m != null && m.HasProperty("_VegMode") && m.GetFloat("_VegMode") > 1.5f) return true;
            return false;
        }

        bool Candidate(Transform su)
        {
            long model = ModelOf(su.name);
            if (exclude.Contains(model)) return false;
            if (extra.Contains(model)) return true;
            return su.GetComponentsInChildren<Renderer>(true).Any(TreeWind);
        }

        public IEnumerable<TransferItem> Inventory(TransferContext ctx)
        {
            Load(ctx);
            int n = 0;
            foreach (Transform c in ctx.SourceCells)
            {
                Transform p = c.Find("Props");
                if (p != null) foreach (Transform u in p) if (Candidate(u)) ++n;
            }
            yield return new TransferItem("cell", "Cell_*/Props (tree-wind units)", n, enabled ? TransferRule.CarryRebind : TransferRule.Carry,
                enabled ? "upright ones on the target's ground become Unity Terrain trees (terrain_trees snippet); the rest stay props" : "terrainTrees off in the profile: all stay props", Name);
        }

        public IEnumerable<TransferBinding> Bindings(TransferContext ctx) { yield break; }

        static readonly Type[] Allowed = { typeof(Transform), typeof(MeshFilter), typeof(MeshRenderer), typeof(LODGroup) };

        /// Null when @p su can be a terrain tree, else why not (a counter name).
        string Why(TransferContext ctx, Transform su, out Vector3 tgt, out float g, out float tilt)
        {
            tgt = ctx.ToTarget(su.position); g = float.NaN;
            tilt = Vector3.Angle(su.up, Vector3.up);
            if (!su.gameObject.activeInHierarchy) return "inactive in the source";
            LODGroup lg = su.GetComponent<LODGroup>();
            if (lg == null) return "no LODGroup on the unit's root";
            foreach (Component c in su.GetComponentsInChildren<Component>(true))
                if (c == null || !Allowed.Contains(c.GetType())) return "other components (" + (c == null ? "missing script" : c.GetType().Name) + ")";
            foreach (Transform t in su.GetComponentsInChildren<Transform>(true)) if (!t.gameObject.activeSelf) return "an inactive child";
            MeshRenderer[] rs = su.GetComponentsInChildren<MeshRenderer>(true);
            if (rs.Length == 0) return "no renderer";
            if (rs.Any(r => !r.enabled)) return "a renderer off (merged away / hidden)";
            if (rs.Any(r => r.GetComponent<MeshFilter>()?.sharedMesh == null)) return "a renderer without a mesh";
            Vector3 ls = su.lossyScale;
            if (ls.x <= 0 || ls.y <= 0 || ls.z <= 0) return "mirrored or zero scale";
            if (Mathf.Abs(ls.x / ls.y - 1f) > scaleTol || Mathf.Abs(ls.z / ls.y - 1f) > scaleTol) return "non-uniform scale";
            // CellProxies' big pass (KeepRealSize m and more) keeps these real to BigNear (150 m): as terrain trees cut at the
            // small pass's treeDistance they would vanish between the two
            Bounds bb = rs[0].bounds; foreach (MeshRenderer r in rs) bb.Encapsulate(r.bounds);
            if (bb.size.magnitude >= bigSize) return "big (" + F(bigSize) + " m+: the big proxy pass keeps it real further out)";
            g = ground.Sample(tgt.x, tgt.z);
            if (float.IsNaN(g)) return "outside the target's ground";
            float dy = tgt.y - g;
            dyHist[dy < -5 ? 0 : dy < -2 ? 1 : dy < -0.5f ? 2 : dy <= 0.5f ? 3 : dy <= 2 ? 4 : dy <= 5 ? 5 : 6]++;
            tiltHist[tilt <= 1 ? 0 : tilt <= 2 ? 1 : tilt <= 3 ? 2 : tilt <= 5 ? 3 : tilt <= 10 ? 4 : 5]++;
            if (tilt > maxTilt) return "tilted more than " + F(maxTilt) + " deg";
            if (dy > above) return "pivot more than " + F(above) + " m above the target ground (on a rock / prop)";
            if (dy < -below) return "pivot more than " + F(below) + " m under the target ground";
            return null;
        }

        static string F(float f) { return f.ToString("0.###", CultureInfo.InvariantCulture); }

        static string Rel(Transform t, Transform root)
        {
            var parts = new List<string>();
            for (Transform x = t; x != null && x != root; x = x.parent) parts.Add(x.name);
            parts.Reverse();
            return string.Join("/", parts);
        }

        static string IdOf(Object o)
        {
            if (o == null) return "-";
            return AssetDatabase.TryGetGUIDAndLocalFileIdentifier(o, out string g, out long l) ? g + ":" + l : "i" + o.GetInstanceID();
        }

        /// What makes two units draw the same: the prefab model, every renderer's mesh, materials and settings, the
        /// children's local transforms (the unit's root excluded) and the LOD transitions.
        static string KeyOf(Transform cu, long model)
        {
            var sb = new StringBuilder().Append(model);
            foreach (Transform t in cu.GetComponentsInChildren<Transform>(true))
            {
                if (t != cu) sb.Append('|').Append(Rel(t, cu)).Append('@').Append(t.localPosition.ToString("F4")).Append(t.localRotation.ToString("F4")).Append(t.localScale.ToString("F4"));
                MeshRenderer r = t.GetComponent<MeshRenderer>();
                if (r == null) continue;
                sb.Append("#m").Append(IdOf(t.GetComponent<MeshFilter>()?.sharedMesh)).Append(" s").Append((int)r.shadowCastingMode).Append(r.receiveShadows ? 'r' : 'n')
                  .Append(" p").Append((int)r.lightProbeUsage).Append(" l").Append(t.gameObject.layer);
                foreach (Material m in r.sharedMaterials) sb.Append(' ').Append(IdOf(m));
            }
            LODGroup lg = cu.GetComponent<LODGroup>();
            // not lg.size / localReferencePoint: placements override them by fractions (89185_9724's reference point z 4.6225 vs the
            // prefab's 4.6263), which would split identical trees into one prototype each; the first unit's are kept
            sb.Append("|lod ").Append((int)lg.fadeMode);
            foreach (LOD l in lg.GetLODs())
            {
                sb.Append(' ').Append(l.screenRelativeTransitionHeight.ToString("R", CultureInfo.InvariantCulture)).Append(':');
                foreach (Renderer r in l.renderers) sb.Append(r != null ? Rel(r.transform, cu) : "null").Append(',');
            }
            using (var sha = SHA1.Create())
            {
                byte[] h = sha.ComputeHash(Encoding.UTF8.GetBytes(sb.ToString()));
                return model + "_" + BitConverter.ToString(h, 0, 4).Replace("-", "").ToLowerInvariant();
            }
        }

        int ProtoFor(TransferContext ctx, Transform cu, long model)
        {
            string key = KeyOf(cu, model);
            if (protoOf.TryGetValue(key, out int i)) return i;
            string dir = ctx.AssetDir + "/TreePrototypes";
            ctx.EnsureFolder(dir);
            string path = dir + "/" + key + ".prefab";
            GameObject copy = Object.Instantiate(cu.gameObject);
            copy.name = key;
            copy.transform.SetParent(null, false);
            copy.transform.localPosition = Vector3.zero;
            copy.transform.localRotation = Quaternion.identity;
            copy.transform.localScale = Vector3.one;
            MapTransfer.Finalise(ctx, copy);
            foreach (Transform t in copy.GetComponentsInChildren<Transform>(true)) GameObjectUtility.SetStaticEditorFlags(t.gameObject, 0);
            PrefabUtility.SaveAsPrefabAsset(copy, path, out bool ok);
            float lodSize = copy.GetComponent<LODGroup>().size;
            Object.DestroyImmediate(copy);
            if (!ok) { ctx.Errors.Add("terrain trees: prototype not saved: " + path); return -1; }
            protos.Add(new Proto { Key = key, AssetPath = path, Model = model, LodSize = lodSize });
            protoOf[key] = protos.Count - 1;
            ctx.Add("terrain trees: prototypes");
            return protos.Count - 1;
        }

        public void BuildCell(TransferContext ctx, Transform src, Transform clone)
        {
            Load(ctx);
            if (!enabled) return;
            Transform sProps = src.Find("Props"), cProps = clone.Find("Props");
            if (sProps == null || cProps == null) return;
            var byName = new Dictionary<string, Transform>(StringComparer.Ordinal);
            var dup = new HashSet<string>(StringComparer.Ordinal);
            foreach (Transform su in sProps) { if (byName.ContainsKey(su.name)) dup.Add(su.name); else byName[su.name] = su; }
            int removed = 0;
            for (int i = cProps.childCount - 1; i >= 0; --i)
            {
                Transform cu = cProps.GetChild(i);
                if (!byName.TryGetValue(cu.name, out Transform su) || !Candidate(su)) continue;
                ctx.Add("terrain trees: candidates (kept tree-wind units)");
                if (dup.Contains(cu.name)) { ctx.Add("terrain trees: stays a prop (a unit name used twice in the cell)"); continue; }
                string why = Why(ctx, su, out Vector3 tgt, out float g, out float tilt);
                if (why != null) { ctx.Add("terrain trees: stays a prop (" + why + ")"); continue; }
                long model = ModelOf(su.name);
                int p = ProtoFor(ctx, cu, model);
                if (p < 0) continue;
                Vector3 f = su.rotation * Vector3.forward;
                float yaw = Mathf.Atan2(f.x, f.z) + ctx.Yaw * Mathf.Deg2Rad;
                trees.Add(new Tree { Proto = p, P = tgt, Yaw = yaw, Scale = su.lossyScale.y, GroundY = g, Tilt = tilt, Unit = src.name + "/Props/" + cu.name });
                protos[p].Count++;
                ctx.Add("terrain trees: converted");
                if (removeFromPackage) { Object.DestroyImmediate(cu.gameObject); ++removed; }
            }
            if (removed > 0)
            {
                ctx.Add("props: units kept", -removed);   // the placement snippet's expected prop count
                ctx.Add("terrain trees: units left out of the package", removed);
            }
        }

        static string J(string s)
        {
            var sb = new StringBuilder("\"");
            foreach (char ch in s ?? "")
            {
                if (ch == '"' || ch == '\\') sb.Append('\\').Append(ch);
                else if (ch < 0x20) sb.Append("\\u").Append(((int)ch).ToString("x4"));
                else sb.Append(ch);
            }
            return sb.Append('"').ToString();
        }

        static string G(float f) { return f.ToString("0.#####", CultureInfo.InvariantCulture); }

        public void Build(TransferContext ctx)
        {
            Load(ctx);
            if (!enabled) { ctx.Lines.Add("terrain trees: off (profile maps." + ctx.MapId + ".terrainTrees.enabled)"); return; }
            // the prototypes in the package, so the GUID closure carries them (inactive: never drawn)
            if (protos.Count > 0)
            {
                var holder = new GameObject(HolderName);
                holder.transform.SetParent(ctx.Systems, false);
                holder.SetActive(false);
                foreach (Proto p in protos)
                {
                    var asset = AssetDatabase.LoadAssetAtPath<GameObject>(p.AssetPath);
                    if (asset == null) { ctx.Errors.Add("terrain trees: prototype missing " + p.AssetPath); continue; }
                    var go = (GameObject)PrefabUtility.InstantiatePrefab(asset, holder.scene);
                    go.transform.SetParent(holder.transform, false);
                }
            }
            string json = ctx.PackageDir + "/terrain_trees.json";
            var sb = new StringBuilder("{\n \"map\":").Append(ctx.MapId).Append(",\n \"root\":").Append(J(ctx.RootName))
                .Append(",\n \"package\":").Append(J("GW2_" + ctx.MapId + " Transfer"))
                .Append(",\n \"treeDistance\":").Append(G(treeDistance)).Append(",\n \"treeCrossFadeLength\":").Append(G(crossFade))
                .Append(",\n \"treeMaximumFullLODCount\":").Append(fullLod)
                .Append(",\n \"comment\":").Append(J("trees: stride 7 = prototype, target world x, y, z, yaw (radians, about +Y), scale (width = height), target ground y; units[i] is the package path (under Cells) of trees[i]"))
                .Append(",\n \"prototypes\":[");
            sb.Append(string.Join(",", protos.Select(p => "\n  {\"path\":" + J(MapTransfer.KitPath(ctx, p.AssetPath)) + ",\"model\":" + p.Model + ",\"count\":" + p.Count + ",\"lodSize\":" + G(p.LodSize) + "}")));
            sb.Append("\n ],\n \"trees\":[");
            sb.Append(string.Join(",", trees.Select(t => "\n  " + t.Proto + "," + G(t.P.x) + "," + G(t.P.y) + "," + G(t.P.z) + "," + G(t.Yaw) + "," + G(t.Scale) + "," + G(t.GroundY))));
            sb.Append("\n ],\n \"units\":[");
            sb.Append(string.Join(",", trees.Select(t => "\n  " + J(t.Unit))));
            sb.Append("\n ]\n}\n");
            File.WriteAllText(json, sb.ToString());

            string tpl = File.ReadAllText(TransferTarget.TemplatesFolder() + "/terrain_trees_template.cs.txt");
            var snippets = new List<string>();
            foreach (string mode in new[] { "dry", "compare", "apply", "remove" })
            {
                string s = tpl.Replace("@@JSON@@", json).Replace("@@SCENE@@", ctx.Target.Scene).Replace("@@MODE@@", mode).Replace("@@YAWSIGN@@", yawSign < 0 ? "-1f" : "1f").Replace("@@ASSETJSON@@", ctx.KitFolder + "/Transfer/terrain_trees.json");
                string f = ctx.PackageDir + "/terrain_trees_" + mode + ".cs.txt";
                File.WriteAllText(f, s);
                snippets.Add(f);
            }
            string[] tl = { "<=1", "<=2", "<=3", "<=5", "<=10", ">10" };
            string[] dl = { "<-5", "-5..-2", "-2..-0.5", "-0.5..0.5", "0.5..2", "2..5", ">5" };
            ctx.Lines.Add("terrain trees: " + trees.Count + " unit(s) as terrain trees over " + protos.Count + " prototype(s) (max tilt " + F(maxTilt) + " deg, pivot " + F(-below) + ".." + F(above) +
                          " m from the target ground" + (removeFromPackage ? ", left out of the package" : ", still in the package: run the apply snippet to switch them off") + ")");
            ctx.Lines.Add("terrain trees: prototypes per model " + string.Join(" ", protos.GroupBy(p => p.Model).OrderByDescending(g => g.Sum(p => p.Count)).Select(g => g.Key + ":" + g.Count() + "/" + g.Sum(p => p.Count) + " trees")));
            ctx.Lines.Add("terrain trees: candidates past the shape checks, by tilt (deg) " + string.Join(" ", tl.Select((l, i) => l + ":" + tiltHist[i])) + "; by pivot - target ground (m) " + string.Join(" ", dl.Select((l, i) => l + ":" + dyHist[i])));
            ctx.Lines.Add("terrain trees: " + json + "; snippets " + string.Join(", ", snippets.Select(Path.GetFileName)) + " (run after the placement snippet; back up the tile assets first)");
        }
    }
}
