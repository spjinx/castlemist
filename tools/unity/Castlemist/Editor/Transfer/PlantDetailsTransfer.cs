// castlemist: small plant props as the target's Unity Terrain detail meshes (port/plant-details, 2026-11-21).
//
// Why: Guildstone's frame is CPU-bound on draw submission (Syntri's props ~95% of it). A placed prop is a renderer the CPU
// culls, sorts and submits; a terrain detail is drawn by the terrain per 32x32-cell patch as one instanced batch per
// prototype (GPU instancing, up to 1,023 a batch), culled per patch and faded at the terrain's detail distance.
//
// What converts (all of it, per placed unit "<fileId>_<prop>" under a cell's Props; profile block "plantDetails"):
//   plant       every material the model's meshes use (materials.json, usedByMeshes) is a plant AMAT: the profile's
//               plantAmats, or CastlemistMaterials.IsVegetation; or the model is in plantModels; never excludeModels
//   one draw    exactly one shown mesh renderer (the LODGroup's LOD0 when there is one), one material, one submesh, the
//               material drawn before the blended queue (renderQueue < 2450: opaque or cut-out), no particle systems,
//               lights, audio or behaviours under the unit (those keep their prop). A multi-material detail mesh is
//               UNPROVEN in Unity's instanced detail path, so it stays a prop.
//   small       its shown bounds at most maxHeight tall and maxWidth across (metres); bigger is the trees' business
//   upright     its up axis within maxTilt degrees of vertical (a detail only turns about Y), uniform scale
//   grounded    its pivot within groundTolerance m of the TARGET's ground (the profile's ground dump): a detail sits on
//               the terrain, so a plant on a rock, a ledge or a roof stays a prop
//   enough      at least minPerPrototype placements share its prototype (one more prototype is one more instanced draw
//               per patch that holds it: a lone plant gains nothing)
//   kept        still on the work copy after PropsTransfer (a unit drawn by a merged cluster has no enabled renderer of
//               its own and never converts: the cluster mesh would still draw it)
//
// Prototype: one per (mesh, material asset). The material is the renderer's own, so a placement colour (PropColors' tint
// variant, Materials/Tint/*_c<rrggbb>) and a PropBlits variant come along: per the Unity 2022.3 manual (Grass and other
// details) an instanced detail draws with the prefab's material and shader and ignores Healthy / Dry colour, so the
// variant is the only way the bloodstone reds survive. The mesh is baked into metres relative to the unit (its own yaw,
// tilt and scale removed); Unity gives each instance a random yaw and a width / height between the prototype's min and
// max (the placements' own scale range; Unity draws width and height independently, so a range wider than ~25% can
// stretch a plant: reported per prototype). Prefab + mesh under <export>/Transfer/<target>/PlantDetails/, carried to the
// target through inactive instances under Systems/"GW2 Plant Detail Prototypes" (the copy is the root prefab's GUID
// closure).
//
// Fidelity: Unity places detail instances inside a detail cell (tile size / detailResolution: 768 m / 1024 = 0.75 m on a
// 1024 tile, UNPROVEN for Guildstone until the dry run prints the tile's resolution) at a random spot, random yaw, at the
// terrain's height; the exact position (error up to one cell diagonal), yaw, tilt and per-placement scale are lost, and
// the plant disappears beyond the terrain's detailObjectDistance (Unity caps it at 250 m) instead of at its GW2 fade.
// Instanced details get no light-probe or lightmap lighting (manual); the GW2 shader's own lighting (sun, ambient, VRC
// Light Volumes in the shader) still applies.
//
// Output (Finish): <package>/plant_details.json (prototypes, per tile per prototype the instances as tile UV and the
// counts on the profile's expected detail grid, the converted and the kept-as-prop placements with reasons) and per
// tile two snippets from TransferTemplates/plant_details_template.cs.txt (plant_details_<x>_<z>_dry.cs.txt,
// _apply.cs.txt) that add the prototypes to that tile's TerrainData (append only, matched by prefab), write their layers
// (exclusively theirs: zeroed and re-counted, so a rerun is the same), verify every existing layer is untouched, and turn
// the converted units off under the placed root (they are gone from a package built with this contributor).
// Survey(target, mapId) counts the same on the open map scene without building anything.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public sealed class PlantDetailsTransfer : ITransferContributor
    {
        public string Name => "plantdetails";
        public int Order => 5;   // after PropsTransfer (0): it indexes the clone's units by position, so nothing may go before it
        public IEnumerable<string> CellChildren => new string[0];
        public const string HolderName = "GW2 Plant Detail Prototypes";

        // ---------------------------------------------------------------- settings

        public sealed class Settings
        {
            public bool Enabled;
            public float MaxHeight = 3f, MaxWidth = 8f, MaxTilt = 25f, GroundTolerance = 0.75f;
            public int MinPerPrototype = 3, ExpectedDetailResolution = 1024;
            public HashSet<long> PlantAmats = new HashSet<long>(), PlantModels = new HashSet<long>(), ExcludeModels = new HashSet<long>();
            public string TileName = "Terrain {x}_{z}";

            static long Id(string x) { return (long)double.Parse(x, NumberStyles.Float, CultureInfo.InvariantCulture); }

            public static Settings From(Dictionary<string, object> map)
            {
                var b = TransferTarget.Obj(map, "plantDetails");
                var s = new Settings();
                if (b == null) return s;
                s.Enabled = TransferTarget.Bool(b, "enabled", false);
                s.MaxHeight = (float)TransferTarget.Num(b, "maxHeight", s.MaxHeight);
                s.MaxWidth = (float)TransferTarget.Num(b, "maxWidth", s.MaxWidth);
                s.MaxTilt = (float)TransferTarget.Num(b, "maxTilt", s.MaxTilt);
                s.GroundTolerance = (float)TransferTarget.Num(b, "groundTolerance", s.GroundTolerance);
                s.MinPerPrototype = (int)TransferTarget.Num(b, "minPerPrototype", s.MinPerPrototype);
                s.ExpectedDetailResolution = (int)TransferTarget.Num(b, "detailResolution", s.ExpectedDetailResolution);
                s.TileName = TransferTarget.Str(b, "tileName", s.TileName);
                foreach (string x in TransferTarget.Strs(b, "plantAmats")) s.PlantAmats.Add(Id(x));
                foreach (string x in TransferTarget.Strs(b, "plantModels")) s.PlantModels.Add(Id(x));
                foreach (string x in TransferTarget.Strs(b, "excludeModels")) s.ExcludeModels.Add(Id(x));
                return s;
            }
        }

        // ---------------------------------------------------------------- the plan (source scene, read only)

        public sealed class Candidate
        {
            public string Cell, Unit, Key, Reason;   // Reason null: converts
            public long FileId;
            public Renderer Renderer;
            public Vector3 Target;                   // the unit's pivot in the target's world
            public float Scale, GroundOffset;
            public int TileX, TileZ;
            public float U, V;                       // in the tile, 0..1 (U east, V north)
            public Matrix4x4 Rel;                    // the renderer relative to the unit (model units)
        }

        public sealed class Prototype
        {
            public string Key, Name, SourcePrefab, Material;
            public long FileId;
            public Mesh SourceMesh; public Material Mat; public Matrix4x4 Bake;
            public readonly List<Candidate> Members = new List<Candidate>();
            public GameObject Prefab;
            /// A flat card (a leaf pile: 3193372 is one 5 m quad): it follows the terrain's slope (alignToGround 1) and is lifted by
            /// its placements' median height over the target's ground (clamped 0..groundTolerance), so it does not z-fight the ground.
            public bool Flat; public float Lift;
        }

        public sealed class Plan
        {
            public Settings S;
            public readonly List<Candidate> All = new List<Candidate>();
            public readonly Dictionary<string, Prototype> Protos = new Dictionary<string, Prototype>(StringComparer.Ordinal);
            public readonly SortedDictionary<string, int> Reasons = new SortedDictionary<string, int>(StringComparer.Ordinal);
            public readonly Dictionary<string, Candidate> ByUnit = new Dictionary<string, Candidate>(StringComparer.Ordinal);
            public float OriginX, OriginZ, TileSize; public int Tiles; public string TileAsset;
            public int PlantPlacements;
            public string Error;
        }

        /// Classifies every placed unit under @p mapRoot. @p ground: the target's ground (null: nothing converts).
        public static Plan MakePlan(TransferContext ctx, Settings s, TargetGround ground)
        {
            var plan = new Plan { S = s };
            var g = TransferTarget.Obj(ctx.Map, "ground") ?? TransferTarget.Obj(ctx.Target.Raw, "ground");
            plan.OriginX = (float)TransferTarget.Num(g, "originX", -1536); plan.OriginZ = (float)TransferTarget.Num(g, "originZ", -1536);
            plan.TileSize = (float)TransferTarget.Num(g, "tileSize", 768); plan.Tiles = (int)TransferTarget.Num(g, "tiles", 4);
            plan.TileAsset = TransferTarget.Str(g, "tileAsset", "Assets/Guildstone/Terrain/tile_{x}_{z}.asset");
            if (ground == null) { plan.Error = "no target ground dump (profile ground.dump): nothing converts"; return plan; }

            string manPath = ctx.ExportRoot + "/manifest.json";
            if (!File.Exists(manPath)) { plan.Error = "no manifest.json in " + ctx.ExportRoot; return plan; }
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(manPath));
            // By placement: one fileId can be in the manifest once per material set.
            var modelOf = new Dictionary<string, WorldManifest.ModelEntry>(StringComparer.Ordinal);
            foreach (WorldManifest.CellEntry mc in m.Cells)
                foreach (WorldManifest.InstanceEntry i in mc.Instances)
                    if (i.Model >= 0 && i.Model < m.Models.Count) modelOf[m.Models[i.Model].FileId + "_" + i.Prop] = m.Models[i.Model];
            var isPlant = new Dictionary<string, bool>(StringComparer.Ordinal);
            bool PlantModel(string name, long fid)
            {
                if (!modelOf.TryGetValue(name, out WorldManifest.ModelEntry me)) me = m.Models.FirstOrDefault(x => x.FileId == fid);
                string id = me != null ? me.AssetId : fid.ToString();
                if (isPlant.TryGetValue(id, out bool b)) return b;
                b = false;
                if (s.ExcludeModels.Contains(fid)) b = false;
                else if (s.PlantModels.Contains(fid)) b = true;
                else if (me != null && me.Materials != null)
                {
                    string f = ctx.ExportRoot + "/" + me.Materials.Replace('\\', '/');
                    MaterialsFile mf = null;
                    if (File.Exists(f)) try { mf = MaterialsFile.Parse(File.ReadAllText(f), f); } catch (ManifestException) { mf = null; }
                    var amats = mf == null ? new List<long>() : mf.Materials.Where(x => x.UsedByMeshes).Select(x => x.TwinOf != 0 ? x.TwinOf : x.Amat).ToList();
                    b = amats.Count > 0 && amats.All(a => s.PlantAmats.Contains(a) || CastlemistMaterials.IsVegetation(a));
                }
                isPlant[id] = b;
                return b;
            }

            float mapScale = ctx.MapRoot.transform.lossyScale.x;
            foreach (Transform cell in ctx.MapRoot.transform)
            {
                if (!cell.name.StartsWith("Cell_", StringComparison.Ordinal)) continue;
                if (ctx.CellFilter != null && !ctx.CellFilter.Contains(cell.name)) continue;
                Transform props = cell.Find("Props");
                if (props == null) continue;
                foreach (Transform unit in props)
                {
                    int us = unit.name.IndexOf('_');
                    if (us <= 0 || !long.TryParse(unit.name.Substring(0, us), out long fid) || !PlantModel(unit.name, fid)) continue;
                    var c = new Candidate { Cell = cell.name, Unit = unit.name, FileId = fid };
                    plan.PlantPlacements++;
                    c.Reason = Classify(ctx, s, ground, plan, unit, mapScale, c);
                    plan.All.Add(c);
                    plan.ByUnit[c.Unit] = c;
                    if (c.Reason == null)
                    {
                        if (!plan.Protos.TryGetValue(c.Key, out Prototype p))
                        {
                            MeshFilter mf = c.Renderer.GetComponent<MeshFilter>();
                            p = new Prototype
                            {
                                Key = c.Key, FileId = fid, SourceMesh = mf.sharedMesh, Mat = c.Renderer.sharedMaterial,
                                Material = AssetDatabase.GetAssetPath(c.Renderer.sharedMaterial),
                                Bake = Matrix4x4.Scale(Vector3.one * mapScale) * c.Rel,
                            };
                            plan.Protos[c.Key] = p;
                        }
                        p.Members.Add(c);
                    }
                }
            }
            // a prototype for one or two plants costs about what they did: they stay props
            foreach (Prototype p in plan.Protos.Values.ToList())
                if (p.Members.Count < s.MinPerPrototype)
                {
                    foreach (Candidate c in p.Members) c.Reason = "too few placements share its prototype (< " + s.MinPerPrototype + ")";
                    plan.Protos.Remove(p.Key);
                }
            foreach (Prototype p in plan.Protos.Values)
            {
                Bounds mb = p.SourceMesh.bounds;
                Vector3 sz = p.Bake.MultiplyVector(mb.size);
                sz = new Vector3(Mathf.Abs(sz.x), Mathf.Abs(sz.y), Mathf.Abs(sz.z));
                p.Flat = sz.y < 0.05f * Mathf.Max(sz.x, sz.z);
                if (p.Flat)
                {
                    var offs = p.Members.Select(c => c.GroundOffset).OrderBy(x => x).ToList();
                    p.Lift = Mathf.Clamp(offs[offs.Count / 2], 0f, s.GroundTolerance);
                }
            }
            // stable names: <fileId>_<material>, numbered when two prototypes would share one
            var used = new HashSet<string>(StringComparer.Ordinal);
            foreach (Prototype p in plan.Protos.Values.OrderBy(x => x.FileId).ThenBy(x => x.Key, StringComparer.Ordinal))
            {
                string n = p.FileId + "_" + Safe(p.Mat.name);
                string b = n; for (int k = 2; !used.Add(n); ++k) n = b + "_" + k;
                p.Name = n;
            }
            foreach (Candidate c in plan.All) { string r = c.Reason ?? "converts"; plan.Reasons[r] = (plan.Reasons.TryGetValue(r, out int v) ? v : 0) + 1; }
            return plan;
        }

        static string Classify(TransferContext ctx, Settings s, TargetGround ground, Plan plan, Transform unit, float mapScale, Candidate c)
        {
            if (!unit.gameObject.activeSelf) return "hidden (map layer / event)";
            foreach (Component k in unit.GetComponentsInChildren<Component>(true))
            {
                if (k is ParticleSystem) return "has particle systems";
                if (k is Light) return "has lights";
                if (k is AudioSource) return "has audio";
                if (k is MonoBehaviour) return "has behaviours";
            }
            var shown = new List<Renderer>();
            LODGroup lg = unit.GetComponent<LODGroup>();
            if (lg != null && lg.lodCount > 0) shown.AddRange(lg.GetLODs()[0].renderers.Where(r => r != null));
            else shown.AddRange(unit.GetComponentsInChildren<Renderer>(true).Where(r => !LodGroups.IsLodObject(r.gameObject)));
            shown = shown.Where(r => r.enabled && r.gameObject.activeInHierarchy).ToList();
            if (shown.Count == 0) return "no renderer of its own (drawn by a merged cluster, or hidden)";
            if (shown.Count > 1) return "more than one renderer";
            Renderer rd = shown[0];
            MeshFilter mf = rd.GetComponent<MeshFilter>();
            if (!(rd is MeshRenderer) || mf == null || mf.sharedMesh == null) return "not a mesh renderer";
            if (mf.sharedMesh.subMeshCount != 1 || rd.sharedMaterials.Length != 1 || rd.sharedMaterial == null) return "more than one material / submesh";
            // CellProxies' rule (21d0b80): a cut-out sits AT AlphaTest (2450; Syntri's leaf pile tint variants do), only above it is blended
            if (rd.sharedMaterial.renderQueue > (int)UnityEngine.Rendering.RenderQueue.AlphaTest) return "blended material (not opaque or cut-out)";
            if (string.IsNullOrEmpty(AssetDatabase.GetAssetPath(rd.sharedMaterial)) || string.IsNullOrEmpty(AssetDatabase.GetAssetPath(mf.sharedMesh))) return "mesh or material is not an asset";
            Bounds b = WorldBounds(mf.sharedMesh, rd.localToWorldMatrix);
            if (b.size.y > s.MaxHeight || Mathf.Max(b.size.x, b.size.z) > s.MaxWidth) return "too big (> " + s.MaxHeight + " m tall or > " + s.MaxWidth + " m across)";
            Vector3 ls = unit.lossyScale;
            if (Mathf.Max(ls.x, Mathf.Max(ls.y, ls.z)) > 1.02f * Mathf.Min(ls.x, Mathf.Min(ls.y, ls.z))) return "non-uniform scale";
            if (Vector3.Angle(unit.up, Vector3.up) > s.MaxTilt) return "tilted (> " + s.MaxTilt + " degrees)";
            c.Renderer = rd;
            c.Scale = ls.x / mapScale;
            c.Target = ctx.ToTarget(unit.position);
            float gy = ground.Sample(c.Target.x, c.Target.z);
            if (float.IsNaN(gy)) return "off the target's terrain";
            c.GroundOffset = c.Target.y - gy;
            if (Mathf.Abs(c.GroundOffset) > s.GroundTolerance) return "pivot off the target's ground (> " + s.GroundTolerance + " m: on a rock, ledge or roof)";
            float fx = (c.Target.x - plan.OriginX) / plan.TileSize, fz = (c.Target.z - plan.OriginZ) / plan.TileSize;
            c.TileX = Mathf.FloorToInt(fx); c.TileZ = Mathf.FloorToInt(fz);
            if (c.TileX < 0 || c.TileZ < 0 || c.TileX >= plan.Tiles || c.TileZ >= plan.Tiles) return "off the target's terrain";
            c.U = Mathf.Clamp01(fx - c.TileX); c.V = Mathf.Clamp01(fz - c.TileZ);
            Matrix4x4 bake = Relative(rd.transform, unit);
            c.Rel = bake;
            var sb = new StringBuilder(AssetDatabase.GetAssetPath(mf.sharedMesh)).Append('|').Append(mf.sharedMesh.name).Append('|').Append(AssetDatabase.GetAssetPath(rd.sharedMaterial));
            for (int i = 0; i < 16; ++i) sb.Append('|').Append(Math.Round(bake[i], 3).ToString(CultureInfo.InvariantCulture));
            c.Key = sb.ToString();
            return null;
        }

        /// @p t's matrix relative to its ancestor @p top from the local transforms (exact for every placement of the same model,
        /// unlike worldToLocal x localToWorld, whose float error at ~1 km would split one prototype into many).
        static Matrix4x4 Relative(Transform t, Transform top)
        {
            Matrix4x4 m = Matrix4x4.identity;
            for (; t != null && t != top; t = t.parent) m = Matrix4x4.TRS(t.localPosition, t.localRotation, t.localScale) * m;
            return m;
        }

        static Bounds WorldBounds(Mesh m, Matrix4x4 M)
        {
            Bounds lb = m.bounds, b = default;
            for (int i = 0; i < 8; ++i)
            {
                Vector3 w = M.MultiplyPoint3x4(lb.center + Vector3.Scale(lb.extents, new Vector3((i & 1) == 0 ? -1 : 1, (i & 2) == 0 ? -1 : 1, (i & 4) == 0 ? -1 : 1)));
                if (i == 0) b = new Bounds(w, Vector3.zero); else b.Encapsulate(w);
            }
            return b;
        }

        static string Safe(string s)
        {
            var sb = new StringBuilder();
            foreach (char ch in s ?? "") sb.Append(char.IsLetterOrDigit(ch) || ch == '_' || ch == '-' ? ch : '_');
            return sb.Length > 60 ? sb.ToString(0, 60) : sb.ToString();
        }

        // ---------------------------------------------------------------- contributor

        Settings settings;
        Plan plan;
        readonly List<Candidate> converted = new List<Candidate>();

        bool Ready(TransferContext ctx)
        {
            if (settings == null) settings = Settings.From(ctx.Map);
            if (!settings.Enabled) return false;
            if (plan == null)
            {
                TargetGround ground = ctx.Ground ?? TargetGround.Load(TransferTarget.Obj(ctx.Map, "ground") ?? TransferTarget.Obj(ctx.Target.Raw, "ground"));
                plan = MakePlan(ctx, settings, ground);
                if (plan.Error != null) ctx.Errors.Add("plant details: " + plan.Error);
            }
            return plan.Error == null;
        }

        public IEnumerable<TransferItem> Inventory(TransferContext ctx)
        {
            if (!Ready(ctx)) yield break;
            yield return new TransferItem("cell", "Cell_*/Props (small plants)", plan.Protos.Values.Sum(p => p.Members.Count), TransferRule.CarryRebind,
                "small plant props become Unity Terrain detail meshes on the target's tiles (" + plan.Protos.Count + " prototype(s)); the rest of the " + plan.PlantPlacements + " plant placements stay props", Name);
        }

        public void BuildCell(TransferContext ctx, Transform src, Transform clone)
        {
            if (!Ready(ctx)) return;
            Transform props = clone.Find("Props");
            if (props == null) return;
            int removed = 0;
            for (int i = props.childCount - 1; i >= 0; --i)
            {
                Transform u = props.GetChild(i);
                if (!plan.ByUnit.TryGetValue(u.name, out Candidate c) || c.Reason != null || c.Cell != src.name) continue;
                Object.DestroyImmediate(u.gameObject);
                converted.Add(c);
                ++removed;
            }
            if (removed > 0)
            {
                ctx.Add("plant details: units converted (removed from Props)", removed);
                ctx.Add("props: units kept", -removed);   // the placement check counts the Props children
            }
        }

        public IEnumerable<TransferBinding> Bindings(TransferContext ctx) { yield break; }

        public void Build(TransferContext ctx)
        {
            if (!Ready(ctx)) return;
            var conv = new HashSet<string>(converted.Select(c => c.Unit), StringComparer.Ordinal);
            // only what this run took out of the package (a unit PropsTransfer dropped never converts)
            foreach (Prototype p in plan.Protos.Values) p.Members.RemoveAll(c => !conv.Contains(c.Unit));
            string dir = ctx.AssetDir + "/PlantDetails";
            ctx.EnsureFolder(dir);
            var holder = new GameObject(HolderName);
            holder.transform.SetParent(ctx.Systems, false);
            holder.SetActive(false);
            int instancingOn = 0;
            foreach (Prototype p in plan.Protos.Values.Where(x => x.Members.Count > 0).OrderBy(x => x.Name, StringComparer.Ordinal))
            {
                if (!p.Mat.enableInstancing) { p.Mat.enableInstancing = true; EditorUtility.SetDirty(p.Mat); ++instancingOn; }
                p.Prefab = SavePrototype(dir, p);
                if (p.Prefab == null) { ctx.Errors.Add("plant details: prototype not saved: " + p.Name); continue; }
                var inst = (GameObject)PrefabUtility.InstantiatePrefab(p.Prefab, ctx.WorkScene);
                inst.transform.SetParent(holder.transform, false);
                ctx.Add("plant details: prototypes");
            }
            if (instancingOn > 0) ctx.Add("plant details: materials given GPU instancing", instancingOn);
            AssetDatabase.SaveAssets();
            ctx.Lines.Add("plant details: " + WriteOutputs(ctx, plan, true));
        }

        static GameObject SavePrototype(string dir, Prototype p)
        {
            Mesh mesh = Object.Instantiate(p.SourceMesh);
            mesh.name = p.Name + "_detail";
            // a flat card's lift is in metres at scale 1; the detail scales it with the instance (its placements' scale is ~1)
            Matrix4x4 bk = Matrix4x4.Translate(new Vector3(0f, p.Flat ? p.Lift : 0f, 0f)) * p.Bake, nm = p.Bake.inverse.transpose;
            Vector3[] v = mesh.vertices;
            for (int i = 0; i < v.Length; ++i) v[i] = bk.MultiplyPoint3x4(v[i]);
            mesh.vertices = v;
            Vector3[] n = mesh.normals;
            if (n != null && n.Length == v.Length) { for (int i = 0; i < n.Length; ++i) n[i] = nm.MultiplyVector(n[i]).normalized; mesh.normals = n; }
            Vector4[] t = mesh.tangents;
            if (t != null && t.Length == v.Length)
            {
                for (int i = 0; i < t.Length; ++i) { Vector3 x = bk.MultiplyVector(new Vector3(t[i].x, t[i].y, t[i].z)).normalized; t[i] = new Vector4(x.x, x.y, x.z, t[i].w); }
                mesh.tangents = t;
            }
            mesh.RecalculateBounds();
            // stable asset paths, refilled in place, so the GUIDs in the target stay the same across runs
            string meshPath = dir + "/" + p.Name + ".asset";
            Mesh have = AssetDatabase.LoadAssetAtPath<Mesh>(meshPath);
            if (have != null)
            {
                EditorUtility.CopySerialized(mesh, have);
                have.name = mesh.name;
                EditorUtility.SetDirty(have);
                Object.DestroyImmediate(mesh);
                mesh = have;
            }
            else AssetDatabase.CreateAsset(mesh, meshPath);
            var go = new GameObject(p.Name);
            try
            {
                go.AddComponent<MeshFilter>().sharedMesh = mesh;
                var mr = go.AddComponent<MeshRenderer>();
                mr.sharedMaterial = p.Mat;
                mr.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off;   // ground cover (Performance.NoShadowsGroundCoverProps); the terrain decides for details anyway
                GameObject saved = PrefabUtility.SaveAsPrefabAsset(go, dir + "/" + p.Name + ".prefab", out bool ok);
                if (!ok) return null;
                p.SourcePrefab = dir + "/" + p.Name + ".prefab";
                return saved;
            }
            finally { Object.DestroyImmediate(go); }
        }

        // ---------------------------------------------------------------- outputs

        static string F(float f) { return f.ToString("0.#####", CultureInfo.InvariantCulture); }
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

        /// The placement colour a material carries in its name (PropColors' Materials/Tint/<base>_c<rrggbb>), or null.
        static string TintOf(string matPath)
        {
            if (matPath == null || !matPath.Contains("/Materials/Tint/")) return null;
            string n = Path.GetFileNameWithoutExtension(matPath);
            int i = n.LastIndexOf("_c", StringComparison.Ordinal);
            return i >= 0 && n.Length - i == 8 ? "#" + n.Substring(i + 2) : null;
        }

        /// plant_details.json (or, without @p snippets, plant_details_survey.json) and the per-tile snippets, from the
        /// prototypes' members (after Build: the units this run took out of the package).
        static string WriteOutputs(TransferContext ctx, Plan plan, bool snippets)
        {
            Settings s = plan.S;
            var protos = plan.Protos.Values.Where(p => p.Members.Count > 0).OrderBy(p => p.Name, StringComparer.Ordinal).ToList();
            var sb = new StringBuilder();
            sb.Append("{\n\"map\":").Append(ctx.MapId).Append(",\"target\":").Append(J(ctx.Target.Name)).Append(",\"when\":").Append(J(DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss", CultureInfo.InvariantCulture)));
            sb.Append(",\n\"settings\":{\"maxHeight\":").Append(F(s.MaxHeight)).Append(",\"maxWidth\":").Append(F(s.MaxWidth)).Append(",\"maxTilt\":").Append(F(s.MaxTilt))
              .Append(",\"groundTolerance\":").Append(F(s.GroundTolerance)).Append(",\"minPerPrototype\":").Append(s.MinPerPrototype)
              .Append(",\"expectedDetailResolution\":").Append(s.ExpectedDetailResolution).Append(",\"tileSize\":").Append(F(plan.TileSize))
              .Append(",\"cellMetres\":").Append(F(plan.TileSize / Mathf.Max(1, s.ExpectedDetailResolution))).Append("}");
            sb.Append(",\n\"counts\":{\"plantPlacements\":").Append(plan.PlantPlacements).Append(",\"converted\":").Append(protos.Sum(p => p.Members.Count)).Append(",\"prototypes\":").Append(protos.Count)
              .Append(",\"reasons\":{").Append(string.Join(",", plan.Reasons.Select(kv => J(kv.Key) + ":" + kv.Value))).Append("}}");
            sb.Append(",\n\"prototypes\":[");
            for (int i = 0; i < protos.Count; ++i)
            {
                Prototype p = protos[i];
                float lo = p.Members.Min(c => c.Scale), hi = p.Members.Max(c => c.Scale);
                sb.Append(i > 0 ? ",\n" : "\n").Append("{\"index\":").Append(i).Append(",\"name\":").Append(J(p.Name)).Append(",\"fileId\":").Append(p.FileId)
                  .Append(",\"material\":").Append(J(p.Material)).Append(",\"tint\":").Append(J(TintOf(p.Material)))
                  .Append(",\"prefab\":").Append(J(p.SourcePrefab)).Append(",\"targetPrefab\":").Append(J(p.SourcePrefab != null ? MapTransfer.KitPath(ctx, p.SourcePrefab) : null))
                  .Append(",\"placements\":").Append(p.Members.Count).Append(",\"scaleMin\":").Append(F(lo)).Append(",\"scaleMax\":").Append(F(hi))
                  .Append(",\"stretchRisk\":").Append(hi > 1.25f * lo ? "true" : "false").Append(",\"flat\":").Append(p.Flat ? "true" : "false").Append(",\"lift\":").Append(F(p.Lift))
                  .Append(",\"tiles\":[").Append(string.Join(",", p.Members.Select(c => "\"" + c.TileX + "_" + c.TileZ + "\"").Distinct())).Append("]}");
            }
            sb.Append("],\n\"tiles\":[");
            var tiles = protos.SelectMany(p => p.Members).Select(c => new Vector2Int(c.TileX, c.TileZ)).Distinct().OrderBy(t => t.y).ThenBy(t => t.x).ToList();
            int res = Mathf.Max(1, s.ExpectedDetailResolution), maxCell = 0;
            for (int ti = 0; ti < tiles.Count; ++ti)
            {
                Vector2Int t = tiles[ti];
                sb.Append(ti > 0 ? ",\n" : "\n").Append("{\"x\":").Append(t.x).Append(",\"z\":").Append(t.y).Append(",\"asset\":").Append(J(TileAsset(plan, t)))
                  .Append(",\"terrain\":").Append(J(s.TileName.Replace("{x}", t.x.ToString(CultureInfo.InvariantCulture)).Replace("{z}", t.y.ToString(CultureInfo.InvariantCulture)))).Append(",\"layers\":[");
                bool first = true;
                for (int pi = 0; pi < protos.Count; ++pi)
                {
                    var mem = protos[pi].Members.Where(c => c.TileX == t.x && c.TileZ == t.y).ToList();
                    if (mem.Count == 0) continue;
                    var cells = mem.GroupBy(c => new Vector2Int(Mathf.Min(res - 1, (int)(c.U * res)), Mathf.Min(res - 1, (int)(c.V * res)))).ToList();
                    maxCell = Math.Max(maxCell, cells.Max(gc => gc.Count()));
                    sb.Append(first ? "" : ",").Append("\n {\"prototype\":").Append(pi).Append(",\"instances\":").Append(mem.Count)
                      .Append(",\"uv\":[").Append(string.Join(",", mem.Select(c => "[" + F(c.U) + "," + F(c.V) + "]")))
                      .Append("],\"cells\":[").Append(string.Join(",", cells.Select(gc => "[" + gc.Key.x + "," + gc.Key.y + "," + gc.Count() + "]"))).Append("]}");
                    first = false;
                }
                sb.Append("]}");
            }
            sb.Append("],\n\"converted\":[");
            var conv = protos.SelectMany(p => p.Members.Select(c => new { p, c })).OrderBy(x => x.c.Unit, StringComparer.Ordinal).ToList();
            for (int i = 0; i < conv.Count; ++i)
            {
                var c = conv[i].c;
                sb.Append(i > 0 ? "," : "").Append("\n{\"unit\":").Append(J(c.Unit)).Append(",\"cell\":").Append(J(c.Cell)).Append(",\"prototype\":").Append(J(conv[i].p.Name))
                  .Append(",\"tile\":\"").Append(c.TileX).Append('_').Append(c.TileZ).Append("\",\"target\":[").Append(F(c.Target.x)).Append(',').Append(F(c.Target.y)).Append(',').Append(F(c.Target.z))
                  .Append("],\"groundOffset\":").Append(F(c.GroundOffset)).Append(",\"scale\":").Append(F(c.Scale)).Append('}');
            }
            sb.Append("],\n\"stayProps\":[");
            var stay = plan.All.Where(c => c.Reason != null).OrderBy(c => c.Reason, StringComparer.Ordinal).ThenBy(c => c.Unit, StringComparer.Ordinal).ToList();
            for (int i = 0; i < stay.Count; ++i)
                sb.Append(i > 0 ? "," : "").Append("\n{\"unit\":").Append(J(stay[i].Unit)).Append(",\"cell\":").Append(J(stay[i].Cell)).Append(",\"reason\":").Append(J(stay[i].Reason)).Append('}');
            sb.Append("]\n}\n");
            Directory.CreateDirectory(ctx.PackageDir);
            string file = ctx.PackageDir + (snippets ? "/plant_details.json" : "/plant_details_survey.json");
            File.WriteAllText(file, sb.ToString());

            int written = 0;
            if (snippets)
            {
                string tpl = File.ReadAllText(TransferTarget.TemplatesFolder() + "/plant_details_template.cs.txt");
                foreach (Vector2Int t in tiles)
                {
                    var tp = new StringBuilder(); var pts = new StringBuilder(); var names = new StringBuilder();
                    int k = 0;
                    for (int pi = 0; pi < protos.Count; ++pi)
                    {
                        var mem = protos[pi].Members.Where(c => c.TileX == t.x && c.TileZ == t.y).ToList();
                        if (mem.Count == 0) continue;
                        Prototype p = protos[pi];
                        float lo = p.Members.Min(c => c.Scale), hi = p.Members.Max(c => c.Scale);
                        tp.Append("\"").Append(MapTransfer.KitPath(ctx, p.SourcePrefab)).Append("|").Append(F(lo)).Append("|").Append(F(hi)).Append("|").Append(p.Flat ? "1" : "0").Append("\",");
                        foreach (Candidate c in mem) { pts.Append(k).Append("f,").Append(F(c.U)).Append("f,").Append(F(c.V)).Append("f,"); names.Append(c.Unit).Append(';'); }
                        ++k;
                    }
                    foreach (bool dry in new[] { true, false })
                    {
                        string body = tpl.Replace("@@TILE@@", TileAsset(plan, t)).Replace("@@ROOT@@", ctx.RootName).Replace("@@DRY@@", dry ? "true" : "false")
                            .Replace("@@PROTOS@@", tp.ToString()).Replace("@@POINTS@@", pts.ToString()).Replace("@@UNITS@@", names.ToString())
                            .Replace("@@EXPECTRES@@", s.ExpectedDetailResolution.ToString(CultureInfo.InvariantCulture))
                            .Replace("@@OX@@", F(plan.OriginX + t.x * plan.TileSize) + "f").Replace("@@OZ@@", F(plan.OriginZ + t.y * plan.TileSize) + "f");
                        File.WriteAllText(ctx.PackageDir + "/plant_details_" + t.x + "_" + t.y + (dry ? "_dry" : "_apply") + ".cs.txt", body);
                        ++written;
                    }
                }
            }
            return protos.Sum(p => p.Members.Count) + " placement(s) as " + protos.Count + " prototype(s) on " + tiles.Count + " tile(s), most in one detail cell " + maxCell +
                   ", of " + plan.PlantPlacements + " plant placement(s); " + file + (snippets ? ", " + written + " snippet(s)" : "");
        }

        static string TileAsset(Plan plan, Vector2Int t)
        {
            return plan.TileAsset.Replace("{x}", t.x.ToString(CultureInfo.InvariantCulture)).Replace("{z}", t.y.ToString(CultureInfo.InvariantCulture));
        }

        // ---------------------------------------------------------------- survey (nothing built)

        /// Counts what would convert on the open map scene (the active scene, root GW2_<mapId>) and writes
        /// <package>/plant_details_survey.json. Builds no asset and touches no scene. Ignores "enabled".
        public static string Survey(string target, long mapId)
        {
            try
            {
                var ctx = new TransferContext { Target = TransferTarget.Load(target), MapId = mapId };
                ctx.Map = ctx.Target.MapBlock(mapId);
                var scene = UnityEditor.SceneManagement.EditorSceneManager.GetActiveScene();
                ctx.MapRoot = scene.GetRootGameObjects().FirstOrDefault(g => g.name == "GW2_" + mapId);
                if (ctx.MapRoot == null) return "ERROR: the active scene has no root GW2_" + mapId;
                ctx.ExportRoot = Path.GetDirectoryName(scene.path).Replace('\\', '/');
                ctx.PackageDir = ctx.Target.PackageFolder(mapId.ToString(CultureInfo.InvariantCulture));
                string mapName = TransferTarget.Str(ctx.Map, "mapName") ?? System.Text.RegularExpressions.Regex.Replace(Path.GetFileName(ctx.ExportRoot), @"^map_\d+_", "");
                ctx.AssetDir = ctx.ExportRoot + "/Transfer/" + target;
                ctx.KitFolder = (TransferTarget.Str(ctx.Map, "kitFolder") ?? "Assets/" + target + "/{Map}Kit").Replace("{Map}", mapName);
                ctx.RootName = (TransferTarget.Str(ctx.Map, "rootName") ?? target + " {Map} Props").Replace("{Map}", mapName);
                var pl = TransferTarget.Obj(ctx.Map, "placement");
                var pos = pl != null && pl.TryGetValue("position", out object po) && po is List<object> pp && pp.Count == 3 ? pp.Select(x => (float)(double)x).ToArray() : new float[3];
                ctx.Position = new Vector3(pos[0], pos[1], pos[2]);
                ctx.Yaw = (float)TransferTarget.Num(pl, "yaw", 0);
                Settings s = Settings.From(ctx.Map);
                TargetGround ground = TargetGround.Load(TransferTarget.Obj(ctx.Map, "ground") ?? TransferTarget.Obj(ctx.Target.Raw, "ground"));
                Plan plan = MakePlan(ctx, s, ground);
                if (plan.Error != null) return "ERROR: " + plan.Error;
                foreach (Prototype p in plan.Protos.Values) p.SourcePrefab = ctx.AssetDir + "/PlantDetails/" + p.Name + ".prefab";   // where a build would put it
                return "plant details survey" + (s.Enabled ? "" : " (plantDetails not enabled in the profile)") + ": " + WriteOutputs(ctx, plan, false) +
                       " | " + string.Join("; ", plan.Reasons.Select(kv => kv.Key + " " + kv.Value));
            }
            catch (Exception e) { Debug.LogException(e); return "ERROR: " + e.Message; }
        }
    }
}
