// castlemist: carries a GW2Porting map's content into a separate target project (exhaustive-importer WP06,
// 2026-11-19). Replaces the 2026-11-18 scratch scripts (xfer2.cs, xextra.cs, deps.cs, kit_copy3.py,
// out_copy.py, place.cs, kit_sync.py) with one tool:
//
//   1. a target profile (Editor/TransferTargets/<target>.json): the target project, its scene, the kit folder,
//      the placement, the target's ground (a height dump of its baked Unity Terrain), the keep test, texture caps;
//   2. the target read from disk only: its layer table (TagManager.asset) and every .meta GUID it has
//      (Assets, Packages, Library/PackageCache), so behaviours whose script will not exist there are stripped
//      (and reported) instead of a fixed keep-list;
//   3. a work copy: each cell is cloned into a temporary scene (the source map scene is never modified), the
//      contributors (ITransferContributor, Editor/Transfer/*) carry their part, and the cell is saved as a
//      prefab under <export>/Transfer/<target>/Cells; the root prefab "GW2_<id> Transfer" nests them;
//   4. a GUID closure (AssetDatabase.GetDependencies) and a System.IO copier into the target: the export folder
//      remapped to the kit folder with GUIDs kept, changed files only (sha1), replaced files backed up, texture
//      caps per kind (never on LUTs, CLUTs, water depth or masks), shaders only when their sha1 differs, nothing
//      under an Editor/ folder and no InitializeOnLoad / AssetPostprocessor script (asserted); every row is decided
//      before any is written, and a destination whose .meta holds another GUID refuses the whole copy (T07-F12);
//      each file is replaced whole and backups go to a folder of the run's own, overwrite off (SafeFiles.cs);
//   5. a placement snippet (TransferTemplates/place_template.cs.txt filled in) to run once through the kitwright
//      bridge in the target editor; it is never saved under the target's Assets;
//   6. SelfTest and a transfer report (json + txt next to the package; ImportReport section on request).
//
// Nothing here writes into the target project except Copy (and only files from the closure). The target
// scene is touched only by the generated snippet.
//
// Bridge use (each call is short; the work scene and the state stay in this editor between calls):
//   MapTransfer.Begin("guildstone", 3415804)   (the map's scene must be the active scene)
//   MapTransfer.BuildCells(60)                 (repeat until it answers "cells done")
//   MapTransfer.Finish()                       (root prefab, report, snippet, self test; closes the work scene)
//   MapTransfer.Copy(true) / Copy(false)       (dry run first: read the change list)
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace Castlemist
{
    /// The destination of a transfer, read from <project>/UserSettings/Castlemist/TransferTargets/<name>.json (your
    /// own profiles: per user, kept out of version control) or else from Editor/TransferTargets/<name>.json. The
    /// package ships only example.json, with placeholder paths, to copy from.
    public sealed class TransferTarget
    {
        public string Name, Project, Scene, TestScene, PackageDir, BackupDir;
        public Dictionary<string, object> Raw;

        /// Where a package goes when the profile has no packageDir: under the project folder.
        public const string DefaultPackageDir = "CastlemistTransfer/{map}_{target}";
        public const string UserTargetsFolder = "UserSettings/Castlemist/TransferTargets";

        /// The profile file for @p name, or null when there is none.
        public static string FindProfile(string name)
        {
            if (string.IsNullOrEmpty(name) || name.IndexOfAny(new[] { '/', '\\', ':' }) >= 0 || name.Contains("..")) return null;
            foreach (string dir in new[] { UserTargetsFolder, TargetsFolder() })
            {
                string path = dir + "/" + name + ".json";
                if (File.Exists(path)) return path;
            }
            return null;
        }

        public static bool Exists(string name) { return FindProfile(name) != null; }

        /// The package folder for map @p map, as a full path ({map} and {target} filled in; a relative packageDir is
        /// under the project folder), so snippets run in the target project still find it.
        public string PackageFolder(string map)
        {
            string dir = (PackageDir ?? DefaultPackageDir).Replace("{map}", map).Replace("{target}", Name);
            return Path.GetFullPath(dir).Replace('\\', '/');
        }

        public static string MissingMessage(string name)
        {
            return "No transfer profile named \"" + name + "\". Copy " + TargetsAssetFolder() + "/example.json (on disk: " + TargetsFolder() +
                   "/example.json) to " + UserTargetsFolder + "/" + name + ".json and put in your own paths. The occlusion snippets also " +
                   "need its ground block: tiles (Unity Terrain tiles per side) and tileSize (metres), both above 0.";
        }

        public static TransferTarget Load(string name)
        {
            string path = FindProfile(name);
            if (path == null) throw new FileNotFoundException(MissingMessage(name));
            var raw = MiniJson.Parse(File.ReadAllText(path)) as Dictionary<string, object>;
            if (raw == null) throw new FormatException(path + ": not a JSON object");
            var t = new TransferTarget { Name = name, Raw = raw };
            t.Project = Str(raw, "targetProject").Replace('\\', '/').TrimEnd('/');
            t.Scene = Str(raw, "scene");
            t.TestScene = Str(raw, "testScene");
            t.PackageDir = Str(raw, "packageDir");
            t.BackupDir = Str(raw, "backupDir");
            return t;
        }

        /// The shipped Editor folder as the Project window shows it: Packages/com.castlemist.unity/Editor, or the
        /// Assets copy's.
        static string EditorAssetFolder()
        {
            string guid = AssetDatabase.FindAssets("MapTransfer t:MonoScript").FirstOrDefault(g => AssetDatabase.GUIDToAssetPath(g).EndsWith("/MapTransfer.cs"));
            if (guid != null) return Path.GetDirectoryName(AssetDatabase.GUIDToAssetPath(guid)).Replace('\\', '/');
            var pkg = UnityEditor.PackageManager.PackageInfo.FindForAssembly(typeof(TransferTarget).Assembly);
            return pkg != null ? pkg.assetPath + "/Editor" : "Assets/Castlemist/Editor";
        }

        /// The folder on disk for an AssetDatabase path. A package from a tarball, git or the VPM sits in
        /// Library/PackageCache/<name>@<hash>, not under Packages/, so System.IO needs its resolvedPath; an Assets
        /// copy (or anything not in a package) is under the project folder.
        public static string DiskPath(string assetPath)
        {
            var pkg = UnityEditor.PackageManager.PackageInfo.FindForAssetPath(assetPath);
            if (pkg != null && !string.IsNullOrEmpty(pkg.resolvedPath) && assetPath.StartsWith(pkg.assetPath, StringComparison.Ordinal))
                return (pkg.resolvedPath + assetPath.Substring(pkg.assetPath.Length)).Replace('\\', '/');
            return Path.GetFullPath(assetPath).Replace('\\', '/');
        }

        static string TargetsAssetFolder() { return EditorAssetFolder() + "/TransferTargets"; }

        /// The shipped profiles (example.json) on disk.
        public static string TargetsFolder() { return DiskPath(TargetsAssetFolder()); }

        /// The snippet templates on disk, for File.ReadAllText.
        public static string TemplatesFolder() { return DiskPath(EditorAssetFolder() + "/TransferTemplates"); }

        /// The per-map block ("maps": {"<id>": {...}}), falling back to "defaults".
        public Dictionary<string, object> MapBlock(long mapId)
        {
            var res = new Dictionary<string, object>(StringComparer.Ordinal);
            if (Raw.TryGetValue("defaults", out object d) && d is Dictionary<string, object> dd) foreach (var kv in dd) res[kv.Key] = kv.Value;
            if (Raw.TryGetValue("maps", out object m) && m is Dictionary<string, object> mm && mm.TryGetValue(mapId.ToString(CultureInfo.InvariantCulture), out object b) && b is Dictionary<string, object> bb)
                foreach (var kv in bb) res[kv.Key] = kv.Value;
            return res;
        }

        public static string Str(Dictionary<string, object> d, string k, string def = null) { return d != null && d.TryGetValue(k, out object v) && v != null ? Convert.ToString(v, CultureInfo.InvariantCulture) : def; }
        public static double Num(Dictionary<string, object> d, string k, double def) { return d != null && d.TryGetValue(k, out object v) && v is double x ? x : def; }
        public static bool Bool(Dictionary<string, object> d, string k, bool def) { return d != null && d.TryGetValue(k, out object v) && v is bool x ? x : def; }
        public static Dictionary<string, object> Obj(Dictionary<string, object> d, string k) { return d != null && d.TryGetValue(k, out object v) ? v as Dictionary<string, object> : null; }
        public static List<string> Strs(Dictionary<string, object> d, string k) { return d != null && d.TryGetValue(k, out object v) && v is List<object> l ? l.Select(x => Convert.ToString(x, CultureInfo.InvariantCulture)).ToList() : new List<string>(); }

        /// ProjectSettings/TagManager.asset of the target (read-only): layer name -> index.
        public Dictionary<string, int> ReadLayers()
        {
            var res = new Dictionary<string, int>(StringComparer.Ordinal);
            string f = Project + "/ProjectSettings/TagManager.asset";
            if (!File.Exists(f)) return res;
            bool inLayers = false; int i = 0;
            foreach (string line in File.ReadAllLines(f))
            {
                if (line.StartsWith("  layers:")) { inLayers = true; continue; }
                if (!inLayers) continue;
                if (!line.StartsWith("  -")) break;
                string n = line.Substring(3).Trim();
                if (n.Length > 0 && !res.ContainsKey(n)) res[n] = i;
                ++i;
            }
            return res;
        }

        /// Every GUID the target has (its .meta files under Assets, Packages and Library/PackageCache) -> path
        /// relative to the project. Read-only.
        public Dictionary<string, string> ReadGuids()
        {
            var res = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (string top in new[] { "Assets", "Packages", "Library/PackageCache" })
            {
                string dir = Project + "/" + top;
                if (!Directory.Exists(dir)) continue;
                foreach (string meta in Directory.EnumerateFiles(dir, "*.meta", SearchOption.AllDirectories))
                {
                    string g = MetaGuid(meta);
                    if (g == null) continue;
                    string rel = meta.Substring(Project.Length + 1, meta.Length - Project.Length - 6).Replace('\\', '/');
                    if (!res.ContainsKey(g)) res[g] = rel;
                }
            }
            return res;
        }

        public static string MetaGuid(string metaFile) { return GuidPreflight.MetaGuid(metaFile); }
    }

    /// Heights of the target's ground: a raw little-endian 16-bit grid (row = z) dumped from its Unity Terrain
    /// tiles through the bridge (TransferTemplates/ground_dump_template.cs.txt + verify_transfer.py ground).
    public sealed class TargetGround
    {
        public int Res; public float OriginX, OriginZ, Step, Y0, Height;
        ushort[] h;

        public static TargetGround Load(Dictionary<string, object> g)
        {
            string f = TransferTarget.Str(g, "dump");
            if (f == null || !File.Exists(f)) return null;
            var t = new TargetGround
            {
                Res = (int)TransferTarget.Num(g, "res", 0),
                OriginX = (float)TransferTarget.Num(g, "originX", 0), OriginZ = (float)TransferTarget.Num(g, "originZ", 0),
                Y0 = (float)TransferTarget.Num(g, "y0", 0), Height = (float)TransferTarget.Num(g, "height", 1),
            };
            t.Step = (float)TransferTarget.Num(g, "size", 1) / (t.Res - 1);
            byte[] b = File.ReadAllBytes(f);
            if (b.Length != t.Res * t.Res * 2) throw new InvalidDataException(f + ": " + b.Length + " bytes, expected " + (t.Res * t.Res * 2));
            t.h = new ushort[t.Res * t.Res];
            Buffer.BlockCopy(b, 0, t.h, 0, b.Length);
            return t;
        }

        /// Bilinear height at target world (x, z); NaN outside.
        public float Sample(float x, float z)
        {
            float fx = (x - OriginX) / Step, fz = (z - OriginZ) / Step;
            if (fx < 0 || fz < 0 || fx > Res - 1 || fz > Res - 1) return float.NaN;
            int ix = Math.Min((int)fx, Res - 2), iz = Math.Min((int)fz, Res - 2);
            float ax = fx - ix, az = fz - iz;
            float H(int a, int c) => h[c * Res + a] / 65535f * Height + Y0;
            return Mathf.Lerp(Mathf.Lerp(H(ix, iz), H(ix + 1, iz), ax), Mathf.Lerp(H(ix, iz + 1), H(ix + 1, iz + 1), ax), az);
        }
    }

    /// Heights of the source map's ground, from the cells' "Terrain" MeshColliders (mesh-terrain imports) or the
    /// scene's Unity Terrains, on a regular grid (cached in the package folder).
    public sealed class SourceGround
    {
        public float MinX, MinZ, Step; public int Nx, Nz;
        float[] h;

        public static SourceGround Build(GameObject mapRoot, float step, string cacheFile)
        {
            var cols = mapRoot.transform.Cast<Transform>().Where(c => c.name.StartsWith("Cell_"))
                .Select(c => c.Find("Terrain")?.GetComponent<MeshCollider>()).Where(m => m != null && m.sharedMesh != null).ToList();
            var terrains = Terrain.activeTerrains.Where(t => t.gameObject.scene == mapRoot.scene).ToList();
            Bounds all = default; bool first = true;
            foreach (var m in cols) { if (first) { all = m.bounds; first = false; } else all.Encapsulate(m.bounds); }
            foreach (var t in terrains)
            {
                var b = new Bounds(t.transform.position + t.terrainData.size / 2, t.terrainData.size);
                if (first) { all = b; first = false; } else all.Encapsulate(b);
            }
            if (first) return null;
            var g = new SourceGround { MinX = all.min.x, MinZ = all.min.z, Step = step };
            g.Nx = Mathf.CeilToInt(all.size.x / step) + 1; g.Nz = Mathf.CeilToInt(all.size.z / step) + 1;
            string key = g.MinX.ToString("R", CultureInfo.InvariantCulture) + " " + g.MinZ.ToString("R", CultureInfo.InvariantCulture) + " " + step.ToString("R", CultureInfo.InvariantCulture) + " " + g.Nx + " " + g.Nz + " " + cols.Count + " " + terrains.Count;
            if (cacheFile != null && File.Exists(cacheFile) && File.Exists(cacheFile + ".key") && File.ReadAllText(cacheFile + ".key") == key)
            {
                byte[] b = File.ReadAllBytes(cacheFile);
                if (b.Length == g.Nx * g.Nz * 4) { g.h = new float[g.Nx * g.Nz]; Buffer.BlockCopy(b, 0, g.h, 0, b.Length); return g; }
            }
            g.h = Enumerable.Repeat(float.NaN, g.Nx * g.Nz).ToArray();
            float top = all.max.y + 20, len = all.size.y + 60;
            foreach (MeshCollider mc in cols)
            {
                Bounds b = mc.bounds;
                int x0 = Mathf.Max(0, Mathf.FloorToInt((b.min.x - g.MinX) / step)), x1 = Mathf.Min(g.Nx - 1, Mathf.CeilToInt((b.max.x - g.MinX) / step));
                int z0 = Mathf.Max(0, Mathf.FloorToInt((b.min.z - g.MinZ) / step)), z1 = Mathf.Min(g.Nz - 1, Mathf.CeilToInt((b.max.z - g.MinZ) / step));
                for (int iz = z0; iz <= z1; ++iz)
                    for (int ix = x0; ix <= x1; ++ix)
                    {
                        var ray = new Ray(new Vector3(g.MinX + ix * step, top, g.MinZ + iz * step), Vector3.down);
                        if (!mc.Raycast(ray, out RaycastHit hit, len)) continue;
                        int k = iz * g.Nx + ix;
                        if (float.IsNaN(g.h[k]) || hit.point.y > g.h[k]) g.h[k] = hit.point.y;
                    }
            }
            foreach (Terrain t in terrains)
            {
                Vector3 o = t.transform.position, sz = t.terrainData.size;
                for (int iz = 0; iz < g.Nz; ++iz)
                    for (int ix = 0; ix < g.Nx; ++ix)
                    {
                        float x = g.MinX + ix * step, z = g.MinZ + iz * step;
                        if (x < o.x || z < o.z || x > o.x + sz.x || z > o.z + sz.z) continue;
                        g.h[iz * g.Nx + ix] = t.SampleHeight(new Vector3(x, 0, z)) + o.y;
                    }
            }
            if (cacheFile != null)
            {
                var bytes = new byte[g.h.Length * 4];
                Buffer.BlockCopy(g.h, 0, bytes, 0, bytes.Length);
                SafeFiles.WriteAllBytes(cacheFile, bytes);
                SafeFiles.WriteAllText(cacheFile + ".key", key);
            }
            return g;
        }

        /// Bilinear; NaN where any corner has no ground (outside, holes).
        public float Sample(float x, float z)
        {
            float fx = (x - MinX) / Step, fz = (z - MinZ) / Step;
            if (fx < 0 || fz < 0 || fx > Nx - 1 || fz > Nz - 1) return float.NaN;
            int ix = Math.Min((int)fx, Nx - 2), iz = Math.Min((int)fz, Nz - 2);
            float ax = fx - ix, az = fz - iz;
            float a = h[iz * Nx + ix], b = h[iz * Nx + ix + 1], c = h[(iz + 1) * Nx + ix], d = h[(iz + 1) * Nx + ix + 1];
            return Mathf.Lerp(Mathf.Lerp(a, b, ax), Mathf.Lerp(c, d, ax), az);
        }
    }

    /// Everything one transfer run shares between MapTransfer and the contributors.
    public sealed class TransferContext
    {
        public TransferTarget Target;
        public Dictionary<string, object> Map;          // the per-map block of the profile
        public long MapId;
        public string ExportRoot;                        // Assets/Castlemist_Exports/map_<id>_<name>
        public string AssetDir;                          // <export>/Transfer/<target>
        public string PackageDir;                        // <packageDir>, default CastlemistTransfer/<map>_<target> in the project
        public string KitFolder, RootName;
        public Vector3 Position; public float Yaw;
        public Scene SourceScene, WorkScene;
        public GameObject MapRoot, EnvRoot, PackageRoot;
        public Transform Cells, Systems;
        public TargetGround Ground;
        public SourceGround Src;
        public Dictionary<string, string> TargetGuids;
        public Dictionary<string, int> TargetLayers;
        public HashSet<string> WillCopyGuids = new HashSet<string>(StringComparer.Ordinal);
        public bool KeepAll;                             // keep mode "all": no ground test (a subset placed on purpose)
        public bool KeepByMask;                          // keep mode "mask": the compareMask decides (content already placed by hand stays as it is)
        public float ColliderGrid;                       // collision vertex clustering grid in metres (0: exact weld only)
        public float BuriedMargin;                       // keep.buriedMargin, metres: collision triangles wholly this far under the target ground are dropped (0: off)
        public TargetGround BuriedGround;                // the target ground for that test (loaded in every keep mode; Ground stays null in keep-all)
        public readonly List<Bounds> KeptBounds = new List<Bounds>();   // the current cell's kept props (mask-mode collision)
        public float Tolerance = 1f; public int Need = 7; public float HugTolerance = 0.35f;
        public HashSet<string> CellFilter;               // subset: only these cells (null: all)
        public Rect? SourceRect;                         // subset: source world XZ rectangle (null: all)
        public readonly List<TransferItem> Items = new List<TransferItem>();
        public readonly List<TransferBinding> Bindings = new List<TransferBinding>();
        public readonly SortedDictionary<string, long> Counts = new SortedDictionary<string, long>(StringComparer.Ordinal);
        public readonly SortedDictionary<string, int> Stripped = new SortedDictionary<string, int>(StringComparer.Ordinal);
        public readonly List<string> Lines = new List<string>();
        public readonly List<string> Errors = new List<string>();
        public readonly List<Vector4> HitRays = new List<Vector4>();     // target x, ray top y, z, expected hit y (kept props with collision)
        public readonly List<Vector3> MissRays = new List<Vector3>();    // target x, ray top y, z (dropped props)
        public readonly HashSet<string> CellsWithColliders = new HashSet<string>(StringComparer.Ordinal);
        public Color32[] OldMask; public int OldMaskW; public float OldMaskOrigin, OldMaskSize;
        public List<ITransferContributor> Contributors;
        public int NextCell; public List<Transform> SourceCells;

        public void Add(string counter, long n = 1) { Counts[counter] = (Counts.TryGetValue(counter, out long v) ? v : 0) + n; }
        public long Get(string counter) { return Counts.TryGetValue(counter, out long v) ? v : 0; }

        public Vector3 ToTarget(Vector3 src) { return Position + Quaternion.Euler(0, Yaw, 0) * src; }
        public Vector3 ToSource(Vector3 dst) { return Quaternion.Euler(0, -Yaw, 0) * (dst - Position); }

        /// |target ground - source ground| < Tolerance at source world (x, z). NaN source: null (unknown).
        public bool? GroundAgrees(float x, float z)
        {
            if (Src == null || Ground == null) return null;
            float s = Src.Sample(x, z);
            if (float.IsNaN(s)) return null;
            Vector3 t = ToTarget(new Vector3(x, s, z));
            float g = Ground.Sample(t.x, t.z);
            if (float.IsNaN(g)) return false;
            return Mathf.Abs(g - t.y) < Tolerance;   // t.y: the source ground moved by the placement
        }

        /// The keep test: a 3x3 grid over the footprint, at least Need samples on ground that agrees.
        public bool KeepFootprint(Bounds b, out int good)
        {
            good = 9;
            if (KeepAll) return true;
            if (KeepByMask && OldMask != null) { bool k = OldMaskKeeps(b.center) == true; good = k ? 9 : 0; return k; }
            good = 0;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                {
                    float x = b.min.x + b.size.x * (i + 0.5f) / 3f, z = b.min.z + b.size.z * (j + 0.5f) / 3f;
                    if (GroundAgrees(x, z) == true) ++good;
                }
            return good >= Need;
        }

        /// The 2026-11-18 hand mask at a source position (null: no mask configured).
        public bool? OldMaskKeeps(Vector3 src)
        {
            if (OldMask == null) return null;
            Vector3 p = ToTarget(src);
            int x = Mathf.Clamp((int)((p.x - OldMaskOrigin) / OldMaskSize * OldMaskW), 0, OldMaskW - 1);
            int y = Mathf.Clamp((int)((p.z - OldMaskOrigin) / OldMaskSize * OldMaskW), 0, OldMaskW - 1);
            return OldMask[y * OldMaskW + x].r > 127;
        }

        public bool InSubset(Transform cell, Bounds b)
        {
            if (CellFilter != null && !CellFilter.Contains(cell.name)) return false;
            if (SourceRect is Rect r && !(b.center.x >= r.xMin && b.center.x <= r.xMax && b.center.z >= r.yMin && b.center.z <= r.yMax)) return false;
            return true;
        }

        public static string ProjectRoot() { return Path.GetDirectoryName(Application.dataPath).Replace('\\', '/'); }

        public void EnsureFolder(string assetFolder)
        {
            string[] parts = assetFolder.Split('/');
            string cur = parts[0];
            for (int i = 1; i < parts.Length; ++i)
            {
                string next = cur + "/" + parts[i];
                if (!AssetDatabase.IsValidFolder(next)) AssetDatabase.CreateFolder(cur, parts[i]);
                cur = next;
            }
        }
    }

    public static class MapTransfer
    {
        public static TransferContext Current;
        static string startedAt;

        [MenuItem("Castlemist/Transfer/Build Package For Guildstone (open map scene)")]
        static void MenuBuild()
        {
            string id = EditorSceneManager.GetActiveScene().GetRootGameObjects().Select(g => g.name).FirstOrDefault(n => n.StartsWith("GW2_") && n.Substring(4).All(char.IsDigit));
            if (id == null) { Debug.LogWarning("CASTLEMIST transfer: open a map scene first"); return; }
            if (!TransferTarget.Exists("guildstone")) { Debug.LogWarning("CASTLEMIST transfer: " + TransferTarget.MissingMessage("guildstone")); return; }
            Debug.Log("CASTLEMIST transfer " + BuildPackage("guildstone", long.Parse(id.Substring(4))));
        }

        [MenuItem("Castlemist/Transfer/Copy Package To Target (dry run)")]
        static void MenuDry() { Debug.Log("CASTLEMIST transfer " + Copy(true)); }

        [MenuItem("Castlemist/Transfer/Copy Package To Target")]
        static void MenuCopy() { Debug.Log("CASTLEMIST transfer " + Copy(false)); }

        /// All of it in one go (menu use).
        public static string BuildPackage(string target, long mapId)
        {
            string b = Begin(target, mapId);
            if (b.StartsWith("ERROR")) return b;
            string r;
            do { r = BuildCells(1e9); } while (!r.StartsWith("cells done") && !r.StartsWith("ERROR"));
            return b + " | " + r + " | " + Finish();
        }

        static string Fmt(Vector3 v) { return v.x.ToString("0.###", CultureInfo.InvariantCulture) + "," + v.y.ToString("0.###", CultureInfo.InvariantCulture) + "," + v.z.ToString("0.###", CultureInfo.InvariantCulture); }

        /// Starts a run: reads the profile and the target, finds the map in the active scene, opens a work scene.
        public static string Begin(string target, long mapId)
        {
            try
            {
                if (Current != null && Current.WorkScene.IsValid() && Current.WorkScene.isLoaded) EditorSceneManager.CloseScene(Current.WorkScene, true);
                // a work scene left over from before a domain reload (untitled, holding only a "... Transfer" root)
                for (int i = EditorSceneManager.sceneCount - 1; i >= 0; --i)
                {
                    Scene s = EditorSceneManager.GetSceneAt(i);
                    if (s.path == "" && s.isLoaded && s.rootCount > 0 && s.GetRootGameObjects().All(g => g.name.EndsWith(" Transfer"))) EditorSceneManager.CloseScene(s, true);
                }
                Current = null;
                startedAt = DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss", CultureInfo.InvariantCulture);
                var ctx = new TransferContext { Target = TransferTarget.Load(target), MapId = mapId };
                ctx.Map = ctx.Target.MapBlock(mapId);
                Scene src = EditorSceneManager.GetActiveScene();
                ctx.MapRoot = src.GetRootGameObjects().FirstOrDefault(g => g.name == "GW2_" + mapId);
                if (ctx.MapRoot == null) return "ERROR: the active scene has no root GW2_" + mapId;
                if (src.path.EndsWith("Guildstone_Assets.unity")) return "ERROR: never on Guildstone_Assets.unity";
                ctx.SourceScene = src;
                ctx.EnvRoot = src.GetRootGameObjects().FirstOrDefault(g => g.name == "GW2_" + mapId + "_Environment");
                ctx.ExportRoot = Path.GetDirectoryName(src.path).Replace('\\', '/');
                if (!File.Exists(ctx.ExportRoot + "/manifest.json")) return "ERROR: " + src.path + " is not in a castlemist export folder";
                string mapName = TransferTarget.Str(ctx.Map, "mapName") ?? Regex.Replace(Path.GetFileName(ctx.ExportRoot), @"^map_\d+_", "");
                ctx.AssetDir = ctx.ExportRoot + "/Transfer/" + target;
                ctx.PackageDir = ctx.Target.PackageFolder(mapId.ToString(CultureInfo.InvariantCulture));
                ctx.KitFolder = (TransferTarget.Str(ctx.Map, "kitFolder") ?? "Assets/" + target + "/{Map}Kit").Replace("{Map}", mapName);
                ctx.RootName = (TransferTarget.Str(ctx.Map, "rootName") ?? target + " {Map} Props").Replace("{Map}", mapName);
                var pl = TransferTarget.Obj(ctx.Map, "placement");
                var pos = pl != null && pl.TryGetValue("position", out object po) && po is List<object> pp && pp.Count == 3 ? pp.Select(x => (float)(double)x).ToArray() : new float[3];
                ctx.Position = new Vector3(pos[0], pos[1], pos[2]);
                ctx.Yaw = (float)TransferTarget.Num(pl, "yaw", 0);
                var keep = TransferTarget.Obj(ctx.Map, "keep");
                ctx.KeepAll = TransferTarget.Str(keep, "mode", "ground") == "all";
                ctx.KeepByMask = TransferTarget.Str(keep, "mode", "ground") == "mask";
                ctx.ColliderGrid = (float)TransferTarget.Num(keep, "colliderGrid", 0.0);
                ctx.BuriedMargin = (float)TransferTarget.Num(keep, "buriedMargin", 0.0);
                if (ctx.BuriedMargin > 0f)
                {
                    ctx.BuriedGround = TargetGround.Load(TransferTarget.Obj(ctx.Map, "ground") ?? TransferTarget.Obj(ctx.Target.Raw, "ground"));
                    if (ctx.BuriedGround == null) return "ERROR: keep.buriedMargin needs the target ground dump (profile ground.dump)";
                }
                ctx.Tolerance = (float)TransferTarget.Num(keep, "tolerance", 1.0);
                ctx.Need = (int)TransferTarget.Num(keep, "need", 7);
                ctx.HugTolerance = (float)TransferTarget.Num(keep, "terrainColliderTolerance", 0.35);
                var sub = TransferTarget.Obj(ctx.Map, "subset");
                var cellList = TransferTarget.Strs(sub, "cells");
                if (cellList.Count > 0) ctx.CellFilter = new HashSet<string>(cellList, StringComparer.Ordinal);
                if (sub != null && sub.TryGetValue("rect", out object ro) && ro is List<object> rl && rl.Count == 4)
                {
                    float x0 = (float)(double)rl[0], z0 = (float)(double)rl[1], x1 = (float)(double)rl[2], z1 = (float)(double)rl[3];
                    ctx.SourceRect = Rect.MinMaxRect(x0, z0, x1, z1);
                }
                Directory.CreateDirectory(ctx.PackageDir);
                ctx.TargetLayers = ctx.Target.ReadLayers();
                ctx.TargetGuids = ctx.Target.ReadGuids();
                if (!ctx.KeepAll)
                {
                    ctx.Ground = TargetGround.Load(TransferTarget.Obj(ctx.Map, "ground") ?? TransferTarget.Obj(ctx.Target.Raw, "ground"));
                    if (ctx.Ground == null) return "ERROR: no target ground dump (profile ground.dump); run TransferTemplates/ground_dump_template.cs.txt in the target and verify_transfer.py ground";
                    ctx.Src = SourceGround.Build(ctx.MapRoot, (float)TransferTarget.Num(keep, "sourceStep", 2.0), ctx.PackageDir + "/source_ground.f32");
                    if (ctx.Src == null) return "ERROR: the source map has no ground (no cell Terrain colliders, no Unity Terrains)";
                }
                else ctx.Src = SourceGround.Build(ctx.MapRoot, (float)TransferTarget.Num(keep, "sourceStep", 2.0), ctx.PackageDir + "/source_ground.f32");
                var cmp = TransferTarget.Obj(ctx.Map, "compareMask");
                string maskFile = cmp != null ? ctx.Target.Project + "/" + TransferTarget.Str(cmp, "path") : null;
                if (maskFile != null && File.Exists(maskFile))
                {
                    var tex = new Texture2D(2, 2);
                    if (tex.LoadImage(File.ReadAllBytes(maskFile)))
                    {
                        ctx.OldMask = tex.GetPixels32(); ctx.OldMaskW = tex.width;
                        ctx.OldMaskOrigin = (float)TransferTarget.Num(cmp, "origin", -1536); ctx.OldMaskSize = (float)TransferTarget.Num(cmp, "size", 3072);
                    }
                    Object.DestroyImmediate(tex);
                }
                ctx.Contributors = TypeCache.GetTypesDerivedFrom<ITransferContributor>().Where(t => !t.IsAbstract && t.GetConstructor(Type.EmptyTypes) != null)
                    .Select(t => (ITransferContributor)Activator.CreateInstance(t)).OrderBy(c => c.Order).ToList();
                ctx.SourceCells = ctx.MapRoot.transform.Cast<Transform>().Where(c => c.name.StartsWith("Cell_")).OrderBy(c => c.name, StringComparer.Ordinal).ToList();
                if (ctx.CellFilter != null) ctx.SourceCells = ctx.SourceCells.Where(c => ctx.CellFilter.Contains(c.name)).ToList();

                Inventory(ctx);

                // the work scene: everything is built here, the source scene is only read
                ctx.WorkScene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Additive);
                ctx.PackageRoot = new GameObject("GW2_" + mapId + " Transfer");
                SceneManager.MoveGameObjectToScene(ctx.PackageRoot, ctx.WorkScene);
                var cells = new GameObject("Cells");
                cells.transform.SetParent(ctx.PackageRoot.transform, false);
                cells.transform.localPosition = ctx.MapRoot.transform.position;
                cells.transform.localRotation = ctx.MapRoot.transform.rotation;
                cells.transform.localScale = ctx.MapRoot.transform.lossyScale;
                ctx.Cells = cells.transform;
                var sys = new GameObject("Systems");
                sys.transform.SetParent(ctx.PackageRoot.transform, false);
                ctx.Systems = sys.transform;
                SceneManager.SetActiveScene(ctx.SourceScene);
                ctx.EnsureFolder(ctx.AssetDir + "/Cells");
                // 2026-11-20: the previous run's root prefab nests every cell prefab, so saving each cell re-imported it:
                // 96% of the cell time (Syntri: ~50 s per cell, 108 cells ~90 min; ~5.5 s per cell without it). Finish makes
                // a new one; the copy already in the target is not touched.
                string oldRoot = RootPrefabPath(ctx);
                if (File.Exists(oldRoot)) AssetDatabase.DeleteAsset(oldRoot);
                Current = ctx;
                return "begun: map " + mapId + " -> " + target + " (" + ctx.RootName + " at " + Fmt(ctx.Position) + " yaw " + ctx.Yaw + ", kit " + ctx.KitFolder + "), " +
                       ctx.SourceCells.Count + " cell(s), contributors " + string.Join(",", ctx.Contributors.Select(c => c.Name)) + ", target guids " + ctx.TargetGuids.Count +
                       ", layers " + ctx.TargetLayers.Count + (ctx.KeepAll ? ", keep all" : ", keep tol " + ctx.Tolerance + " m need " + ctx.Need + "/9") + (ctx.OldMask != null ? ", comparing to the old mask" : "");
            }
            catch (Exception e) { Debug.LogException(e); return "ERROR: " + e.Message; }
        }

        /// A context for Copy / WritePlacement over a package built earlier (after a domain reload), without
        /// building anything: the profile, the paths and the target's GUIDs. The map's scene must be active.
        public static string Resume(string target, long mapId)
        {
            try
            {
                var ctx = new TransferContext { Target = TransferTarget.Load(target), MapId = mapId };
                ctx.Map = ctx.Target.MapBlock(mapId);
                Scene src = EditorSceneManager.GetActiveScene();
                if (src.GetRootGameObjects().All(g => g.name != "GW2_" + mapId)) return "ERROR: the active scene has no root GW2_" + mapId;
                ctx.SourceScene = src;
                ctx.ExportRoot = Path.GetDirectoryName(src.path).Replace('\\', '/');
                string mapName = TransferTarget.Str(ctx.Map, "mapName") ?? Regex.Replace(Path.GetFileName(ctx.ExportRoot), @"^map_\d+_", "");
                ctx.AssetDir = ctx.ExportRoot + "/Transfer/" + target;
                ctx.PackageDir = ctx.Target.PackageFolder(mapId.ToString(CultureInfo.InvariantCulture));
                ctx.KitFolder = (TransferTarget.Str(ctx.Map, "kitFolder") ?? "Assets/" + target + "/{Map}Kit").Replace("{Map}", mapName);
                ctx.RootName = (TransferTarget.Str(ctx.Map, "rootName") ?? target + " {Map} Props").Replace("{Map}", mapName);
                ctx.TargetLayers = ctx.Target.ReadLayers();
                ctx.TargetGuids = new Dictionary<string, string>(StringComparer.Ordinal);   // Copy reads them again
                ctx.MapRoot = src.GetRootGameObjects().First(g => g.name == "GW2_" + mapId);
                ctx.SourceCells = ctx.MapRoot.transform.Cast<Transform>().Where(c => c.name.StartsWith("Cell_")).OrderBy(c => c.name, StringComparer.Ordinal).ToList();
                foreach (Transform c in ctx.SourceCells) if (c.Find("Colliders")?.GetComponentInChildren<MeshCollider>(true) != null) ctx.CellsWithColliders.Add(c.name);
                ctx.NextCell = ctx.SourceCells.Count;
                Current = ctx;
                return File.Exists(RootPrefabPath(ctx)) ? "resumed: " + RootPrefabPath(ctx) : "resumed, but there is no root prefab yet: " + RootPrefabPath(ctx);
            }
            catch (Exception e) { Debug.LogException(e); return "ERROR: " + e.Message; }
        }

        /// Builds cells until @p seconds have passed. Answers "cells i/n" or "cells done".
        public static string BuildCells(double seconds)
        {
            TransferContext ctx = Current;
            if (ctx == null) return "ERROR: call Begin first";
            var sw = System.Diagnostics.Stopwatch.StartNew();
            try
            {
                while (ctx.NextCell < ctx.SourceCells.Count && sw.Elapsed.TotalSeconds < seconds)
                {
                    var twC = System.Diagnostics.Stopwatch.StartNew();
                    BuildCell(ctx, ctx.SourceCells[ctx.NextCell]);
                    ctx.Add("time ms: cells (total)", twC.ElapsedMilliseconds);
                    ++ctx.NextCell;
                }
                var twA = System.Diagnostics.Stopwatch.StartNew();
                AssetDatabase.SaveAssets();
                ctx.Add("time ms: SaveAssets after cells", twA.ElapsedMilliseconds);
            }
            catch (Exception e) { Debug.LogException(e); ctx.Errors.Add("cell " + ctx.SourceCells[ctx.NextCell].name + ": " + e.Message); ++ctx.NextCell; return "ERROR: " + e.Message + " (cell skipped; call again)"; }
            finally { if (ctx.SourceScene.IsValid()) SceneManager.SetActiveScene(ctx.SourceScene); }
            return (ctx.NextCell >= ctx.SourceCells.Count ? "cells done " : "cells ") + ctx.NextCell + "/" + ctx.SourceCells.Count + " in " + sw.Elapsed.TotalSeconds.ToString("F0") + " s";
        }

        static void BuildCell(TransferContext ctx, Transform src)
        {
            SceneManager.SetActiveScene(ctx.WorkScene);
            GameObject clone = Object.Instantiate(src.gameObject);
            clone.name = src.name;
            clone.transform.SetParent(ctx.Cells, false);
            clone.transform.localPosition = src.localPosition;
            clone.transform.localRotation = src.localRotation;
            clone.transform.localScale = src.localScale;
            clone.SetActive(src.gameObject.activeSelf);

            var claimed = new HashSet<string>(ctx.Contributors.SelectMany(c => c.CellChildren), StringComparer.Ordinal);
            foreach (ITransferContributor c in ctx.Contributors) c.BuildCell(ctx, src, clone.transform);
            for (int i = clone.transform.childCount - 1; i >= 0; --i)
            {
                Transform ch = clone.transform.GetChild(i);
                if (claimed.Contains(ch.name)) continue;
                ctx.Add("cell child not carried: " + ch.name);
                Object.DestroyImmediate(ch.gameObject);
            }
            Finalise(ctx, clone);
            string path = ctx.AssetDir + "/Cells/" + src.name + ".prefab";
            var twP = System.Diagnostics.Stopwatch.StartNew();
            PrefabUtility.SaveAsPrefabAssetAndConnect(clone, path, InteractionMode.AutomatedAction, out bool ok);
            ctx.Add("time ms: cell prefab save", twP.ElapsedMilliseconds);
            if (!ok) ctx.Errors.Add(src.name + ": prefab not saved");
            ctx.Add("cells built");
        }

        /// What every carried object needs before it is saved: behaviours whose script (or Udon program) will not
        /// exist in the target stripped, layers renumbered by name, static batching off.
        public static void Finalise(TransferContext ctx, GameObject root)
        {
            StripUnavailable(ctx, root);
            foreach (Transform t in root.GetComponentsInChildren<Transform>(true))
            {
                GameObject go = t.gameObject;
                string ln = LayerMask.LayerToName(go.layer);
                if (string.IsNullOrEmpty(ln)) { ctx.Add("objects on an unnamed source layer " + go.layer); go.layer = 0; }
                else if (ctx.TargetLayers.TryGetValue(ln, out int ti)) { if (ti != go.layer) { ctx.Add("layer renumbered " + ln + " " + go.layer + "->" + ti); go.layer = ti; } }
                else { ctx.Add("layer missing in target: " + ln + " (to Default)"); go.layer = 0; }
                var f = GameObjectUtility.GetStaticEditorFlags(go);
                if ((f & StaticEditorFlags.BatchingStatic) != 0) GameObjectUtility.SetStaticEditorFlags(go, f & ~StaticEditorFlags.BatchingStatic);
            }
        }

        static string GuidOf(Object o)
        {
            if (o == null) return null;
            return AssetDatabase.TryGetGUIDAndLocalFileIdentifier(o, out string g, out long _) ? g : null;
        }

        public static bool Available(TransferContext ctx, string guid)
        {
            return guid != null && (ctx.TargetGuids.ContainsKey(guid) || ctx.WillCopyGuids.Contains(guid) || guid.StartsWith("0000000000000000"));
        }

        /// Behaviours whose script GUID (or, for an UdonBehaviour, whose program asset) will not exist in the target.
        public static void StripUnavailable(TransferContext ctx, GameObject root)
        {
            bool copyRuntime = TransferTarget.Bool(ctx.Target.Raw, "copyRuntimeScripts", false);
            for (int pass = 0; pass < 3; ++pass)
            {
                var gone = new List<MonoBehaviour>();
                foreach (MonoBehaviour mb in root.GetComponentsInChildren<MonoBehaviour>(true))
                {
                    if (mb == null) continue;
                    MonoScript ms = MonoScript.FromMonoBehaviour(mb);
                    string g = GuidOf(ms);
                    string sp = ms != null ? AssetDatabase.GetAssetPath(ms) : null;
                    bool ok = Available(ctx, g) || (copyRuntime && sp != null && sp.StartsWith("Assets/Castlemist/Runtime/"));
                    string why = ok ? null : "script " + (sp ?? "?") + " not in the target";
                    if (ok && mb.GetType().Name == "UdonBehaviour")
                    {
                        var so = new SerializedObject(mb);
                        Object prog = so.FindProperty("programSource")?.objectReferenceValue;
                        string pg = GuidOf(prog);
                        string pp = prog != null ? AssetDatabase.GetAssetPath(prog) : null;
                        if (prog != null && !Available(ctx, pg) && !(copyRuntime && pp != null && pp.StartsWith("Assets/Castlemist/Runtime/"))) { ok = false; why = "Udon program " + pp + " not in the target"; }
                    }
                    if (!ok) { gone.Add(mb); ctx.Stripped[mb.GetType().Name + " (" + why + ")"] = (ctx.Stripped.TryGetValue(mb.GetType().Name + " (" + why + ")", out int n) ? n : 0) + 1; }
                }
                if (gone.Count == 0) break;
                // proxies before their UdonBehaviours (a RequireComponent keeps the latter alive)
                foreach (MonoBehaviour mb in gone.OrderBy(m => m.GetType().Name == "UdonBehaviour" ? 1 : 0)) if (mb != null) Object.DestroyImmediate(mb);
            }
            // an UdonBehaviour left without its U# proxy (the proxy was stripped above)
            Type usb = SceneSetup.FindType("UdonSharp.UdonSharpBehaviour");
            foreach (MonoBehaviour ub in root.GetComponentsInChildren<MonoBehaviour>(true).Where(m => m != null && m.GetType().Name == "UdonBehaviour").ToList())
            {
                var so = new SerializedObject(ub);
                Object prog = so.FindProperty("programSource")?.objectReferenceValue;
                bool usharp = prog != null && prog.GetType().Name == "UdonSharpProgramAsset";
                if (!usharp || usb == null) continue;
                bool hasProxy = ub.GetComponents<MonoBehaviour>().Any(m => m != null && usb.IsAssignableFrom(m.GetType()));
                if (hasProxy) continue;
                string key = "UdonBehaviour (its U# proxy was stripped)";
                ctx.Stripped[key] = (ctx.Stripped.TryGetValue(key, out int n) ? n : 0) + 1;
                Object.DestroyImmediate(ub);
            }
            int missing = 0;
            foreach (Transform t in root.GetComponentsInChildren<Transform>(true)) missing += GameObjectUtility.RemoveMonoBehavioursWithMissingScript(t.gameObject);
            if (missing > 0) { const string key = "(missing script in the source)"; ctx.Stripped[key] = (ctx.Stripped.TryGetValue(key, out int n) ? n : 0) + missing; }
        }

        /// The inventory: every cell child kind, every object under the map and environment roots, every behaviour
        /// type, each with the contributor that carries it or the rule from the profile ("rules": name -> rule|reason).
        public static void Inventory(TransferContext ctx)
        {
            foreach (ITransferContributor c in ctx.Contributors)
                try { ctx.Items.AddRange(c.Inventory(ctx)); }
                catch (Exception e) { ctx.Errors.Add("inventory " + c.Name + ": " + e.Message); }
            var claimed = new HashSet<string>(ctx.Contributors.SelectMany(c => c.CellChildren), StringComparer.Ordinal);
            var rules = TransferTarget.Obj(ctx.Target.Raw, "rules") ?? new Dictionary<string, object>();
            (TransferRule, string) RuleFor(string name)
            {
                foreach (var kv in rules.OrderByDescending(k => k.Key.Length))
                    if (name.StartsWith(kv.Key, StringComparison.Ordinal))
                    {
                        string v = Convert.ToString(kv.Value, CultureInfo.InvariantCulture);
                        int bar = v.IndexOf('|');
                        string r = bar < 0 ? v : v.Substring(0, bar);
                        return (Enum.TryParse(r, out TransferRule tr) ? tr : TransferRule.Drop, bar < 0 ? "" : v.Substring(bar + 1));
                    }
                return (TransferRule.Drop, "unclassified: no contributor carries it yet");
            }
            var cellKinds = new SortedDictionary<string, int>(StringComparer.Ordinal);
            foreach (Transform cell in ctx.SourceCells) foreach (Transform ch in cell) cellKinds[ch.name] = (cellKinds.TryGetValue(ch.name, out int n) ? n : 0) + 1;
            foreach (var kv in cellKinds)
            {
                if (claimed.Contains(kv.Key)) continue;
                var (r, why) = RuleFor(kv.Key);
                ctx.Items.Add(new TransferItem("cell", "Cell_*/" + kv.Key, kv.Value, r, why));
            }
            foreach (GameObject root in new[] { ctx.MapRoot, ctx.EnvRoot })
            {
                if (root == null) continue;
                var kinds = new SortedDictionary<string, int>(StringComparer.Ordinal);
                foreach (Transform ch in root.transform)
                {
                    if (ch.name.StartsWith("Cell_")) continue;
                    string k = Regex.Replace(ch.name, @"[_ ]?\d+$", "*");
                    kinds[k] = (kinds.TryGetValue(k, out int n) ? n : 0) + 1;
                }
                foreach (var kv in kinds)
                {
                    var (r, why) = RuleFor(kv.Key);
                    ctx.Items.Add(new TransferItem(root == ctx.MapRoot ? "map root" : "environment", root.name + "/" + kv.Key, kv.Value, r, why));
                }
            }
            var types = new SortedDictionary<string, int>(StringComparer.Ordinal);
            var typeGuid = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (GameObject root in new[] { ctx.MapRoot, ctx.EnvRoot })
                if (root != null)
                    foreach (MonoBehaviour mb in root.GetComponentsInChildren<MonoBehaviour>(true))
                    {
                        if (mb == null) continue;
                        string tn = mb.GetType().FullName;
                        types[tn] = (types.TryGetValue(tn, out int n) ? n : 0) + 1;
                        if (!typeGuid.ContainsKey(tn)) typeGuid[tn] = GuidOf(MonoScript.FromMonoBehaviour(mb));
                    }
            foreach (var kv in types)
            {
                string g = typeGuid[kv.Key];
                bool inTarget = g != null && ctx.TargetGuids.ContainsKey(g);
                ctx.Items.Add(new TransferItem("behaviour", kv.Key, kv.Value, inTarget ? TransferRule.Carry : TransferRule.Drop,
                    inTarget ? "script present in the target (carried where its object is carried)" : "script not in the target: stripped where its object is carried"));
            }
        }

        /// Root prefab, keep mask, bindings, placement snippet, self test and report. Closes the work scene.
        public static string Finish()
        {
            TransferContext ctx = Current;
            if (ctx == null) return "ERROR: call Begin first";
            if (ctx.NextCell < ctx.SourceCells.Count) return "ERROR: cells not done (" + ctx.NextCell + "/" + ctx.SourceCells.Count + ")";
            try
            {
                SceneManager.SetActiveScene(ctx.WorkScene);
                foreach (ITransferContributor c in ctx.Contributors)
                    try { c.Build(ctx); ctx.Bindings.AddRange(c.Bindings(ctx)); }
                    catch (Exception e) { Debug.LogException(e); ctx.Errors.Add(c.Name + ": " + e.Message); }
                Finalise(ctx, ctx.Systems.gameObject);
                string rootPath = RootPrefabPath(ctx);
                PrefabUtility.SaveAsPrefabAsset(ctx.PackageRoot, rootPath, out bool ok);
                if (!ok) ctx.Errors.Add("root prefab not saved: " + rootPath);
                AssetDatabase.SaveAssets();
                if (!ctx.KeepAll) WriteKeepMask(ctx);
                WriteBindings(ctx);
                string snippet = WritePlacement(ctx, ctx.Target.TestScene, true);
                WritePlacement(ctx, ctx.Target.Scene, false);   // the live one: never saves, the user saves
                // the work scene is untitled: close it before the self test opens its own (Unity allows one untitled additive scene)
                EditorSceneManager.CloseScene(ctx.WorkScene, true);
                if (ctx.SourceScene.IsValid()) SceneManager.SetActiveScene(ctx.SourceScene);
                string self = SelfTest();
                string rep = WriteReport(ctx, self, null);
                return "finished: " + rootPath + " | " + self + " | snippet " + snippet + " | " + rep;
            }
            catch (Exception e) { Debug.LogException(e); return "ERROR: " + e.Message; }
        }

        public static string RootPrefabPath(TransferContext ctx) { return ctx.AssetDir + "/GW2_" + ctx.MapId + " Transfer.prefab"; }

        public static string KitPath(TransferContext ctx, string assetPath)
        {
            return assetPath.StartsWith(ctx.ExportRoot + "/", StringComparison.Ordinal) ? ctx.KitFolder + assetPath.Substring(ctx.ExportRoot.Length) : assetPath;
        }

        /// keep_mask.png over the target ground's frame: white = the target ground agrees with the source's, black =
        /// it differs, grey = no source ground there.
        static void WriteKeepMask(TransferContext ctx)
        {
            int W = 1024;
            float size = ctx.Ground.Step * (ctx.Ground.Res - 1);
            var px = new Color32[W * W];
            long agree = 0, differ = 0;
            for (int y = 0; y < W; ++y)
                for (int x = 0; x < W; ++x)
                {
                    var t = new Vector3(ctx.Ground.OriginX + (x + 0.5f) / W * size, 0, ctx.Ground.OriginZ + (y + 0.5f) / W * size);
                    Vector3 s = ctx.ToSource(t);
                    bool? a = ctx.GroundAgrees(s.x, s.z);
                    byte v = a == null ? (byte)96 : a.Value ? (byte)255 : (byte)0;
                    if (a == true) ++agree; else if (a == false) ++differ;
                    px[y * W + x] = new Color32(v, v, v, 255);
                }
            var tex = new Texture2D(W, W, TextureFormat.RGB24, false);
            tex.SetPixels32(px);
            SafeFiles.WriteAllBytes(ctx.PackageDir + "/keep_mask.png", tex.EncodeToPNG());
            Object.DestroyImmediate(tex);
            ctx.Lines.Add("keep_mask.png: " + (100.0 * agree / Math.Max(1, agree + differ)).ToString("F1", CultureInfo.InvariantCulture) + "% of the source ground agrees within " + ctx.Tolerance + " m");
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

        static string F(float f) { return f.ToString("0.###", CultureInfo.InvariantCulture); }

        static void WriteBindings(TransferContext ctx)
        {
            var sb = new StringBuilder("{\n \"map\":").Append(ctx.MapId).Append(",\n \"target\":").Append(J(ctx.Target.Name))
                .Append(",\n \"root\":").Append(J(ctx.RootName)).Append(",\n \"prefab\":").Append(J(KitPath(ctx, RootPrefabPath(ctx))))
                .Append(",\n \"position\":[").Append(F(ctx.Position.x)).Append(',').Append(F(ctx.Position.y)).Append(',').Append(F(ctx.Position.z)).Append("],\n \"yaw\":").Append(F(ctx.Yaw))
                .Append(",\n \"bindings\":[");
            sb.Append(string.Join(",", ctx.Bindings.Select(b => "\n  {\"kind\":" + J(b.Kind) + ",\"target\":" + J(b.Target) + ",\"value\":" + J(b.Value) + ",\"owner\":" + J(b.Owner) + "}")));
            sb.Append("\n ]\n}\n");
            SafeFiles.WriteAllText(ctx.PackageDir + "/scene_bindings.json", sb.ToString());
        }

        /// Fills TransferTemplates/place_template.cs.txt for @p scenePath and writes it into the package folder.
        public static string WritePlacement(TransferContext ctx, string scenePath, bool save)
        {
            string tpl = File.ReadAllText(TransferTarget.TemplatesFolder() + "/place_template.cs.txt");
            var rays = new StringBuilder();
            foreach (Vector4 r in ctx.HitRays.Take(400)) rays.Append(F(r.x)).Append("f,").Append(F(r.y)).Append("f,").Append(F(r.z)).Append("f,").Append(F(r.w)).Append("f,");
            var miss = new StringBuilder();
            foreach (Vector3 r in ctx.MissRays.Take(400)) miss.Append(F(r.x)).Append("f,").Append(F(r.y)).Append("f,").Append(F(r.z)).Append("f,");
            string binds = string.Join(";", ctx.Bindings.Where(b => b.Kind == "layer").Select(b => b.Target + "=" + b.Value));
            string s = tpl.Replace("@@SCENE@@", scenePath).Replace("@@ROOT@@", ctx.RootName).Replace("@@PREFAB@@", KitPath(ctx, RootPrefabPath(ctx)))
                .Replace("@@PX@@", F(ctx.Position.x) + "f").Replace("@@PY@@", F(ctx.Position.y) + "f").Replace("@@PZ@@", F(ctx.Position.z) + "f").Replace("@@YAW@@", F(ctx.Yaw) + "f")
                .Replace("@@SAVE@@", save ? "true" : "false").Replace("@@RAYS@@", rays.ToString()).Replace("@@MISS@@", miss.ToString())
                .Replace("@@E_CELLS@@", ctx.Get("cells built").ToString(CultureInfo.InvariantCulture))
                .Replace("@@E_PROPS@@", ctx.Get("props: units kept").ToString(CultureInfo.InvariantCulture))
                .Replace("@@E_MERGED@@", ctx.Get("merged: clusters kept").ToString(CultureInfo.InvariantCulture))
                .Replace("@@E_COLLIDERS@@", ctx.Get("colliders: mesh colliders kept").ToString(CultureInfo.InvariantCulture))
                .Replace("@@BINDINGS@@", binds);
            string name = scenePath == ctx.Target.Scene ? "place_live.cs.txt" : "place_test.cs.txt";
            SafeFiles.WriteAllText(ctx.PackageDir + "/" + name, s);
            return ctx.PackageDir + "/" + name;
        }

        /// The root prefab instantiated in a temporary scene and counted: missing scripts, broken references on
        /// Castlemist behaviours, error shaders, objects on layers the target does not name, cells that had colliders
        /// and have none now.
        public static string SelfTest()
        {
            TransferContext ctx = Current;
            if (ctx == null) return "self test: no run";
            var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(RootPrefabPath(ctx));
            if (prefab == null) return "self test: no root prefab";
            Scene prev = SceneManager.GetActiveScene();
            Scene tmp = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Additive);
            try
            {
                var go = (GameObject)PrefabUtility.InstantiatePrefab(prefab, tmp);
                int missing = 0, broken = 0, unset = 0, errShader = 0, badLayer = 0, cellsNoCol = 0;
                var targetLayerIdx = new HashSet<int>(ctx.TargetLayers.Values);
                foreach (Transform t in go.GetComponentsInChildren<Transform>(true))
                {
                    missing += GameObjectUtility.GetMonoBehavioursWithMissingScriptCount(t.gameObject);
                    if (!targetLayerIdx.Contains(t.gameObject.layer)) ++badLayer;
                }
                foreach (MonoBehaviour mb in go.GetComponentsInChildren<MonoBehaviour>(true))
                {
                    if (mb == null || mb.GetType().Namespace != "Castlemist") continue;
                    var it = new SerializedObject(mb).GetIterator();
                    while (it.NextVisible(true))
                    {
                        if (it.propertyType != SerializedPropertyType.ObjectReference) continue;
                        if (it.objectReferenceValue == null) { if (it.objectReferenceInstanceIDValue != 0) ++broken; else ++unset; }
                    }
                }
                foreach (Renderer r in go.GetComponentsInChildren<Renderer>(true))
                    foreach (Material m in r.sharedMaterials)
                        if (m == null || m.shader == null || m.shader.name == "Hidden/InternalErrorShader" || !m.shader.isSupported) ++errShader;
                Transform cells = go.transform.Find("Cells");
                int meshCols = 0;
                if (cells != null)
                    foreach (Transform c in cells)
                    {
                        int n = c.GetComponentsInChildren<MeshCollider>(true).Count(m => m.sharedMesh != null);
                        meshCols += n;
                        bool content = (c.Find("Props")?.childCount ?? 0) + (c.Find("GW2 Merged")?.childCount ?? 0) > 0;   // a cell all of whose props went is not a kept cell
                        if (n == 0 && content && ctx.CellsWithColliders.Contains(c.name)) ++cellsNoCol;
                    }
                ctx.Counts["selftest: missing scripts"] = missing;
                ctx.Counts["selftest: broken references on Castlemist behaviours"] = broken;
                ctx.Counts["selftest: unset references on Castlemist behaviours"] = unset;
                ctx.Counts["selftest: error shaders"] = errShader;
                ctx.Counts["selftest: objects on layers the target does not name"] = badLayer;
                ctx.Counts["selftest: kept cells that had colliders and have none"] = cellsNoCol;
                ctx.Counts["selftest: mesh colliders"] = meshCols;
                return "self test: " + missing + " missing script(s), " + errShader + " error shader(s), " + broken + " broken / " + unset + " unset reference(s) on Castlemist behaviours, " +
                       badLayer + " object(s) on unnamed target layers, " + meshCols + " mesh collider(s), " + cellsNoCol + " kept cell(s) that had colliders and have none";
            }
            finally
            {
                EditorSceneManager.CloseScene(tmp, true);
                if (prev.IsValid() && prev.isLoaded) SceneManager.SetActiveScene(prev);
            }
        }

        // ---- closure and copier ---------------------------------------------------------------------------

        sealed class CopyRow
        {
            public string Src, Dst, Guid, Kind, Action, Sha1, Cap; public long Bytes;
            // the decision, kept for the write pass (T07-F12: every row is decided before any is written)
            public byte[] Rewritten; public string Meta; public bool Exists, DataSame, WriteMeta, HadMeta;
        }

        /// A path Windows' 260-character limit does not stop (some GW2 material names are very long).
        static string LP(string path)
        {
            const string Long = "\\\\?\\";
            if (path.Length < 240 || Application.platform != RuntimePlatform.WindowsEditor || path.StartsWith(Long)) return path;
            return Long + Path.GetFullPath(path).Replace('/', '\\');
        }

        static string Sha1Bytes(byte[] b)
        {
            using (var s = SHA1.Create()) return BitConverter.ToString(s.ComputeHash(b)).Replace("-", "").ToLowerInvariant();
        }

        static string Sha1(string file)
        {
            using (var s = SHA1.Create())
            using (var f = File.OpenRead(LP(file)))
                return BitConverter.ToString(s.ComputeHash(f)).Replace("-", "").ToLowerInvariant();
        }

        static readonly Regex MaxSize = new Regex(@"maxTextureSize: (\d+)");

        static bool NeverCap(TransferContext ctx, string path, TextureImporter ti)
        {
            if (ti.textureShape != TextureImporterShape.Texture2D) return true;
            if (ti.textureCompression == TextureImporterCompression.Uncompressed) return true;
            string lower = path.ToLowerInvariant();
            var caps = TransferTarget.Obj(ctx.Target.Raw, "textureCaps");
            foreach (string w in TransferTarget.Strs(caps, "never")) if (lower.Contains(w.ToLowerInvariant())) return true;
            return false;
        }

        static string CapMeta(string meta, int cap, int quality)
        {
            meta = MaxSize.Replace(meta, m => "maxTextureSize: " + Math.Min(int.Parse(m.Groups[1].Value, CultureInfo.InvariantCulture), cap).ToString(CultureInfo.InvariantCulture));
            meta = meta.Replace("crunchedCompression: 0", "crunchedCompression: 1");
            meta = Regex.Replace(meta, @"compressionQuality: \d+", "compressionQuality: " + quality.ToString(CultureInfo.InvariantCulture));
            return meta;
        }

        static int MinCap(string meta) { int m = int.MaxValue; foreach (Match x in MaxSize.Matches(meta)) m = Math.Min(m, int.Parse(x.Groups[1].Value, CultureInfo.InvariantCulture)); return m; }

        /// The GUID closure of the root prefab copied into the target (see the header). @p dryRun: decide and report,
        /// write nothing into the target.
        public static string Copy(bool dryRun)
        {
            TransferContext ctx = Current;
            if (ctx == null) return "ERROR: call Begin (and build) first";
            string rootPath = RootPrefabPath(ctx);
            if (!File.Exists(rootPath)) return "ERROR: no root prefab (Finish first)";
            string proj = TransferContext.ProjectRoot();
            string tgt = ctx.Target.Project;
            // A backup folder of this run's own (stamped to the second, then _2 ...), never an earlier run's (T07-F12).
            string date = DateTime.Now.ToString("yyyy-MM-dd_HHmmss", CultureInfo.InvariantCulture);
            string backup = SafeFiles.FreeDirName(tgt + "/" + (ctx.Target.BackupDir ?? "GuildstoneBackup/{what}_{date}").Replace("{what}", "transfer_" + ctx.MapId).Replace("{date}", date));
            var caps = TransferTarget.Obj(ctx.Target.Raw, "textureCaps");
            int capColour = (int)TransferTarget.Num(caps, "colour", 512), capNormal = (int)TransferTarget.Num(caps, "normal", 512), quality = (int)TransferTarget.Num(caps, "quality", 50);
            bool copyRuntime = TransferTarget.Bool(ctx.Target.Raw, "copyRuntimeScripts", false);
            ctx.TargetGuids = ctx.Target.ReadGuids();

            string[] deps = AssetDatabase.GetDependencies(new[] { rootPath }, true);
            var rows = new List<CopyRow>();
            var problems = new List<string>();
            var packagesMissing = new SortedSet<string>(StringComparer.Ordinal);
            var remap = new Dictionary<string, string>(StringComparer.Ordinal);   // source GUID -> the target's GUID
            int nConflict = 0;   // rows that block the whole copy (T07-F12, R10)
            foreach (string p in deps.OrderBy(x => x, StringComparer.Ordinal))
            {
                string guid = AssetDatabase.AssetPathToGUID(p);
                var row = new CopyRow { Src = p, Guid = guid };
                string lower = p.ToLowerInvariant();
                if (p.StartsWith("Packages/", StringComparison.Ordinal))
                {
                    string pkg = p.Split('/')[1];
                    bool has = Directory.Exists(tgt + "/Packages/" + pkg) || (Directory.Exists(tgt + "/Library/PackageCache") && Directory.EnumerateDirectories(tgt + "/Library/PackageCache", pkg + "@*").Any());
                    row.Kind = "package"; row.Action = has ? "present" : "missing package";
                    if (!has) packagesMissing.Add(pkg);
                    rows.Add(row); continue;
                }
                if (p.StartsWith(ctx.ExportRoot + "/", StringComparison.Ordinal)) { row.Kind = "kit"; row.Dst = KitPath(ctx, p); }
                else if (p.StartsWith("Assets/Castlemist/Shaders/", StringComparison.Ordinal))
                {
                    row.Kind = "shader"; row.Dst = p;
                    if (p.Contains("/Locked/"))
                    {
                        // a locked copy (ShaderLock.cs) is never carried: its materials are re-pointed to the shader it was locked
                        // from (first line "... locked shader (ShaderLock.cs) of <name>:"), so they do not arrive pink
                        string head = File.ReadLines(LP(proj + "/" + p)).FirstOrDefault() ?? "";
                        int a = head.IndexOf(") of ", StringComparison.Ordinal), b = head.IndexOf(':', Math.Max(a, 0));
                        Shader orig = a > 0 && b > a ? Shader.Find(head.Substring(a + 5, b - a - 5).Trim()) : null;
                        string og = orig != null ? AssetDatabase.AssetPathToGUID(AssetDatabase.GetAssetPath(orig)) : null;
                        if (!string.IsNullOrEmpty(og)) { remap[guid] = og; row.Action = "re-pointed to " + orig.name + " (Shaders/Locked)"; }
                        else { problems.Add("a material uses a locked shader copy (never carried): " + p); row.Action = "refused (Shaders/Locked)"; }
                        rows.Add(row); continue;
                    }
                }
                else if (p.StartsWith("Assets/Castlemist/", StringComparison.Ordinal))
                {
                    row.Kind = "runtime"; row.Dst = p;
                    if (!ctx.TargetGuids.ContainsKey(guid) && !copyRuntime) { problems.Add("runtime asset not in the target and copyRuntimeScripts is off: " + p); row.Action = "missing in target"; rows.Add(row); continue; }
                }
                else if (lower.EndsWith(".cs") || lower.EndsWith(".dll"))
                {
                    row.Kind = "script"; row.Dst = p;
                    if (!ctx.TargetGuids.ContainsKey(guid)) { problems.Add("script not in the target: " + p); row.Action = "missing in target"; rows.Add(row); continue; }
                }
                else if (p.StartsWith("Assets/SerializedUdonPrograms/", StringComparison.Ordinal))
                {
                    // generated by UdonSharp in each project under the same file name but its own GUID: never
                    // copied over the target's; references to it are re-pointed at the target's copy instead
                    row.Kind = "generated"; row.Dst = p;
                    string tm = tgt + "/" + p + ".meta";
                    string tg = File.Exists(tm) ? TransferTarget.MetaGuid(tm) : null;
                    if (tg != null)
                    {
                        if (tg != guid) remap[guid] = tg;
                        row.Action = tg == guid ? "present" : "remapped to the target's own (" + tg + ")";
                        rows.Add(row); continue;
                    }
                }
                else row.Kind = "other";
                if (row.Dst == null) row.Dst = p;
                if (row.Dst.Contains("/Editor/") || p.Contains("/Editor/")) throw new InvalidOperationException("refusing to copy an Editor path into the target: " + p);
                if (lower.EndsWith(".cs"))
                {
                    string code = File.ReadAllText(LP(proj + "/" + p));
                    if (code.Contains("InitializeOnLoad") || code.Contains("AssetPostprocessor")) throw new InvalidOperationException("refusing to copy a script with InitializeOnLoad / AssetPostprocessor: " + p);
                }
                if (ctx.TargetGuids.TryGetValue(guid, out string at) && at != row.Dst)
                {
                    if (row.Kind == "other" || row.Kind == "runtime" || row.Kind == "script") { row.Action = "present (" + at + ")"; rows.Add(row); continue; }
                    // R10: blocking, like a destination holding another GUID: copying the rest would publish
                    // a closure whose copy of this asset is the target's older one at another path
                    problems.Add("GUID " + guid + " of " + p + " is already in the target at " + at + " (wanted " + row.Dst + "): nothing copied");
                    row.Action = "guid conflict"; ++nConflict; rows.Add(row); continue;
                }
                if ((row.Kind == "other" || row.Kind == "runtime" || row.Kind == "script") && ctx.TargetGuids.ContainsKey(guid)) { row.Action = "present"; rows.Add(row); continue; }
                rows.Add(row);
            }

            // decide each copy
            long bytes = 0; int nNew = 0, nChanged = 0, nSame = 0, nMeta = 0, nUncapped = 0;
            var shaderCopies = new List<string>();
            foreach (CopyRow r in rows.Where(x => x.Action == null))
            {
                string sa = proj + "/" + r.Src, da = tgt + "/" + r.Dst;
                if (!File.Exists(LP(sa)) || !File.Exists(LP(sa + ".meta"))) { r.Action = "no source file"; problems.Add("no source file or .meta: " + r.Src); continue; }
                // R10: the GUID checked is the one in the .meta text this copy publishes, not the editor's cache
                string meta = File.ReadAllText(LP(sa + ".meta"));
                string srcBad = GuidPreflight.SourceMismatch(r.Src, r.Guid, meta);
                if (srcBad != null) { r.Action = "identity conflict"; problems.Add(srcBad); ++nConflict; continue; }
                r.Sha1 = Sha1(sa); r.Bytes = new FileInfo(LP(sa)).Length;
                byte[] rewritten = null;
                if (remap.Count > 0 && (r.Src.EndsWith(".prefab") || r.Src.EndsWith(".asset") || r.Src.EndsWith(".unity") || r.Src.EndsWith(".mat")))
                {
                    string text = File.ReadAllText(LP(sa));
                    if (text.StartsWith("%YAML"))
                    {
                        string t2 = text;
                        foreach (var kv in remap) if (t2.Contains(kv.Key)) t2 = t2.Replace("guid: " + kv.Key, "guid: " + kv.Value);
                        if (t2 != text) { rewritten = new UTF8Encoding(false).GetBytes(t2); r.Sha1 = Sha1Bytes(rewritten); r.Bytes = rewritten.Length; r.Kind += " (guids re-pointed)"; }
                    }
                }
                bool never = true;
                if (AssetImporter.GetAtPath(r.Src) is TextureImporter ti)
                {
                    never = NeverCap(ctx, r.Src, ti);
                    if (!never && r.Kind == "kit")
                    {
                        int cap = ti.textureType == TextureImporterType.NormalMap ? capNormal : capColour;
                        meta = CapMeta(meta, cap, quality);
                        // Keep the target's streaming policy when copying source import settings.
                        // Otherwise a re-copy silently resets the TextureBudget pass back to off.
                        if (ti.mipmapEnabled && TransferTarget.Bool(TransferTarget.Obj(ctx.Target.Raw, "textureBudget"), "streaming", false))
                            meta = meta.Replace("streamingMipmaps: 0", "streamingMipmaps: 1");
                        r.Cap = cap.ToString(CultureInfo.InvariantCulture);
                    }
                    else r.Cap = "none";
                }
                bool exists = File.Exists(LP(da));
                bool dataSame = exists && Sha1(da) == r.Sha1;
                string oldMeta = File.Exists(LP(da + ".meta")) ? File.ReadAllText(LP(da + ".meta")) : null;
                // T07-F12: a destination whose .meta holds another GUID is another asset; copying over it would
                // change the identity every reference to it uses. Refused, and it blocks the whole copy below.
                // R10: its GUID comes from the text just read (one read: an error stops the copy, it is never
                // taken for "no .meta"); an existing .meta without a readable GUID is refused too.
                string dstBad = GuidPreflight.UnreadableDestination(r.Dst, oldMeta);
                if (dstBad != null) { r.Action = "identity conflict"; problems.Add(dstBad); ++nConflict; continue; }
                List<string> clash = GuidPreflight.Conflicts(new[] { new GuidPreflight.Planned(r.Guid, r.Dst, GuidPreflight.GuidOf(oldMeta)) });
                if (clash.Count > 0) { r.Action = "identity conflict"; problems.AddRange(clash); ++nConflict; continue; }
                bool writeMeta;
                if (oldMeta == null) writeMeta = true;
                else if (r.Cap != null)
                    // a texture whose data did not change: its meta is rewritten only when the cap policy differs
                    // (an uncapped kind that an older copy capped), never for import-setting noise
                    writeMeta = !dataSame || (r.Cap == "none" && MinCap(oldMeta) < MinCap(meta));
                else writeMeta = Norm(oldMeta) != Norm(meta);
                if (r.Cap == "none" && oldMeta != null && dataSame && writeMeta) ++nUncapped;
                if (dataSame && !writeMeta) { r.Action = "same"; ++nSame; continue; }
                r.Action = !exists ? "new" : !dataSame ? "changed" : "meta";
                if (r.Action == "new") ++nNew; else if (r.Action == "changed") ++nChanged; else ++nMeta;
                if (r.Kind == "shader") shaderCopies.Add(r.Dst);
                if (dryRun) { if (r.Action != "meta") bytes += r.Bytes; continue; }
                r.Rewritten = rewritten; r.Meta = meta; r.Exists = exists; r.DataSame = dataSame; r.WriteMeta = writeMeta; r.HadMeta = oldMeta != null;
            }

            // write, only once every row is decided and none would replace another asset's identity (T07-F12);
            // each file is replaced whole (SafeFiles), and backups go to this run's own folder, overwrite off
            // R10: and only if no destination .meta changed since it was planned (appeared, vanished, another GUID)
            if (!dryRun && nConflict == 0)
                foreach (CopyRow r in rows.Where(x => x.Action == "new" || x.Action == "changed" || x.Action == "meta"))
                {
                    string why = GuidPreflight.Revalidate(r.Dst, LP(tgt + "/" + r.Dst + ".meta"), r.HadMeta, r.Guid);
                    if (why != null) { problems.Add(why); ++nConflict; }
                }
            bool refused = !dryRun && nConflict > 0;
            if (!dryRun && !refused)
                foreach (CopyRow r in rows.Where(x => x.Action == "new" || x.Action == "changed" || x.Action == "meta"))
                {
                    string sa = proj + "/" + r.Src, da = tgt + "/" + r.Dst;
                    Directory.CreateDirectory(LP(Path.GetDirectoryName(da)));
                    if (r.Exists && !r.DataSame) SafeFiles.BackupCopy(LP(da), LP(backup + "/" + r.Dst));
                    if (r.HadMeta && r.WriteMeta) SafeFiles.BackupCopy(LP(da + ".meta"), LP(backup + "/" + r.Dst + ".meta"));
                    if (!r.DataSame) { if (r.Rewritten != null) SafeFiles.WriteAllBytes(LP(da), r.Rewritten); else SafeFiles.Copy(LP(sa), LP(da)); bytes += r.Bytes; }
                    if (r.WriteMeta) SafeFiles.WriteAllText(LP(da + ".meta"), r.Meta);
                    if (r.Guid != null) ctx.TargetGuids[r.Guid] = r.Dst;
                }
            // folder metas for new kit folders are left to the target editor (it makes them on import)

            // shader drift over the whole shader folder (copied only when in the closure)
            var drift = new List<string>();
            string sdir = proj + "/Assets/Castlemist/Shaders";
            if (Directory.Exists(sdir))
                foreach (string f in Directory.EnumerateFiles(sdir, "*", SearchOption.AllDirectories))
                {
                    string rel = f.Substring(proj.Length + 1).Replace('\\', '/');
                    if (rel.EndsWith(".meta") || rel.Contains("/Locked/")) continue;
                    string d = tgt + "/" + rel;
                    if (!File.Exists(d)) continue;
                    if (Sha1(f) != Sha1(d)) drift.Add(rel + (rows.Any(x => x.Src == rel) ? " (in the closure)" : " (not in this closure: not copied)"));
                }

            // manifest
            var sb = new StringBuilder("{\n \"map\":").Append(ctx.MapId).Append(",\n \"target\":").Append(J(ctx.Target.Name)).Append(",\n \"sourceProject\":").Append(J(proj))
                .Append(",\n \"targetProject\":").Append(J(tgt)).Append(",\n \"when\":").Append(J(DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss", CultureInfo.InvariantCulture)))
                .Append(",\n \"dryRun\":").Append(dryRun ? "true" : "false").Append(",\n \"backup\":").Append(J(backup)).Append(",\n \"kit\":").Append(J(ctx.KitFolder))
                .Append(",\n \"rootPrefab\":").Append(J(KitPath(ctx, rootPath))).Append(",\n \"shaderDrift\":[").Append(string.Join(",", drift.Select(J))).Append("]")
                .Append(",\n \"problems\":[").Append(string.Join(",", problems.Select(J))).Append("]")
                .Append(",\n \"files\":[");
            sb.Append(string.Join(",", rows.Select(r => "\n  {\"guid\":" + J(r.Guid) + ",\"src\":" + J(r.Src) + ",\"dst\":" + J(r.Dst) + ",\"kind\":" + J(r.Kind) + ",\"action\":" + J(r.Action) +
                                                    ",\"sha1\":" + J(r.Sha1) + ",\"bytes\":" + r.Bytes + ",\"cap\":" + J(r.Cap) + "}")));
            sb.Append("\n ]\n}\n");
            SafeFiles.WriteAllText(ctx.PackageDir + (dryRun ? "/transfer_manifest_dryrun.json" : "/transfer_manifest.json"), sb.ToString());

            string summary = (dryRun ? "copy (dry run): " : refused ? "copy REFUSED, nothing written (" + nConflict + " identity conflict(s)): " : "copy: ") + rows.Count + " dependencies; " + nNew + " new, " + nChanged + " changed, " + nMeta + " meta only (" + nUncapped + " texture(s) uncapped), " +
                             nSame + " same; " + (bytes / 1048576.0).ToString("F1", CultureInfo.InvariantCulture) + " MB " + (dryRun ? "would be written" : "written") +
                             "; present in target: " + rows.Count(r => r.Action != null && r.Action.StartsWith("present")) + "; shaders copied: " + shaderCopies.Count +
                             (shaderCopies.Count > 0 ? " (" + string.Join(", ", shaderCopies) + "; run check_shader_stereo.py)" : "") +
                             "; shader drift: " + drift.Count + (drift.Count > 0 ? " [" + string.Join("; ", drift) + "]" : "") +
                             "; missing packages: " + packagesMissing.Count + (packagesMissing.Count > 0 ? " [" + string.Join(", ", packagesMissing) + "]" : "") +
                             "; problems: " + problems.Count + (problems.Count > 0 ? " [" + string.Join("; ", problems.Take(10)) + "]" : "") +
                             (dryRun || refused ? "" : "; backups in " + backup);
            ctx.Lines.Add(summary);
            if (!dryRun)
            {
                // appended, so a copy after a Resume (no build counts in memory) keeps the build's report (an
                // append log, so not replaced whole: a failed append leaves the earlier entries)
                File.AppendAllText(ctx.PackageDir + "/transfer_report.txt", "\n== copy " + DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss", CultureInfo.InvariantCulture) + "\n" + summary + "\n");
                SafeFiles.WriteAllText(ctx.PackageDir + "/copy_report.json", "{\"when\":" + J(DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss", CultureInfo.InvariantCulture)) + ",\"summary\":" + J(summary) + "}\n");
                Debug.Log("CASTLEMIST transfer " + summary);
            }
            return summary;
        }

        static string Norm(string s) { return s.Replace("\r\n", "\n").Trim(); }

        // ---- report -------------------------------------------------------------------------------------

        /// transfer_report.json / .txt in the package folder. Rewritten by Finish and by Copy.
        public static string WriteReport(TransferContext ctx, string selfTest, string copyLine)
        {
            string txtFile = ctx.PackageDir + "/transfer_report.txt";
            var t = new StringBuilder();
            t.Append("Castlemist transfer: map ").Append(ctx.MapId).Append(" -> ").Append(ctx.Target.Name).Append(" (").Append(ctx.Target.Project).Append(")\n");
            t.Append("started ").Append(startedAt).Append(", written ").Append(DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss", CultureInfo.InvariantCulture)).Append('\n');
            t.Append("root prefab ").Append(RootPrefabPath(ctx)).Append(" -> ").Append(KitPath(ctx, RootPrefabPath(ctx))).Append('\n');
            t.Append("placement: ").Append(ctx.RootName).Append(" at ").Append(Fmt(ctx.Position)).Append(" yaw ").Append(F(ctx.Yaw)).Append('\n');
            if (selfTest != null) t.Append(selfTest).Append('\n');
            if (copyLine != null) t.Append(copyLine).Append('\n');
            t.Append("\n== counts\n");
            foreach (var kv in ctx.Counts) t.Append(kv.Key).Append(": ").Append(kv.Value).Append('\n');
            t.Append("\n== stripped behaviours (script or program not in the target)\n");
            if (ctx.Stripped.Count == 0) t.Append("(none)\n");
            foreach (var kv in ctx.Stripped) t.Append(kv.Value).Append(" x ").Append(kv.Key).Append('\n');
            t.Append("\n== inventory\n");
            foreach (TransferItem i in ctx.Items) t.Append(i.Rule).Append("  ").Append(i.Category).Append("  ").Append(i.Path).Append("  x").Append(i.Count).Append(i.Owner != null ? "  [" + i.Owner + "]" : "").Append(string.IsNullOrEmpty(i.Reason) ? "" : "  - " + i.Reason).Append('\n');
            t.Append("\n== notes\n");
            foreach (string l in ctx.Lines) t.Append(l).Append('\n');
            t.Append("\n== errors\n");
            if (ctx.Errors.Count == 0) t.Append("(none)\n");
            foreach (string e in ctx.Errors) t.Append(e).Append('\n');
            SafeFiles.WriteAllText(txtFile, t.ToString());

            var j = new StringBuilder("{\n \"map\":").Append(ctx.MapId).Append(",\n \"target\":").Append(J(ctx.Target.Name)).Append(",\n \"rootPrefab\":").Append(J(KitPath(ctx, RootPrefabPath(ctx))))
                .Append(",\n \"selfTest\":").Append(J(selfTest)).Append(",\n \"copy\":").Append(J(copyLine)).Append(",\n \"counts\":{");
            j.Append(string.Join(",", ctx.Counts.Select(kv => "\n  " + J(kv.Key) + ":" + kv.Value)));
            j.Append("\n },\n \"stripped\":{").Append(string.Join(",", ctx.Stripped.Select(kv => "\n  " + J(kv.Key) + ":" + kv.Value))).Append("\n },\n \"inventory\":[");
            j.Append(string.Join(",", ctx.Items.Select(i => "\n  {\"rule\":" + J(i.Rule.ToString()) + ",\"category\":" + J(i.Category) + ",\"path\":" + J(i.Path) + ",\"count\":" + i.Count + ",\"owner\":" + J(i.Owner) + ",\"reason\":" + J(i.Reason) + "}")));
            j.Append("\n ],\n \"notes\":[").Append(string.Join(",", ctx.Lines.Select(J))).Append("],\n \"errors\":[").Append(string.Join(",", ctx.Errors.Select(J))).Append("]\n}\n");
            SafeFiles.WriteAllText(ctx.PackageDir + "/transfer_report.json", j.ToString());
            Debug.Log("CASTLEMIST transfer report " + txtFile);
            return "report " + txtFile;
        }

        /// Adds the last transfer of @p mapId to @p report (a section of the import report) from the package's
        /// transfer_report.txt.
        public static void AddToImportReport(ImportReport report, string target, long mapId)
        {
            TransferTarget t = TransferTarget.Load(target);
            string dir = t.PackageFolder(mapId.ToString(CultureInfo.InvariantCulture));
            List<string> sec = report.Section("Transfer to " + target);
            sec.Clear();
            string f = dir + "/transfer_report.txt";
            if (!File.Exists(f)) { sec.Add("no transfer report at " + f); return; }
            foreach (string l in File.ReadAllLines(f)) if (l.Length > 0 && !l.StartsWith("==")) sec.Add(l);
        }
    }
}
