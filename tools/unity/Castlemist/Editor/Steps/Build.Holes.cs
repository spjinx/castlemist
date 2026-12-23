// castlemist: WorldImporter.Build, the "holes" step (exhaustive-importer WP09, 2026-11-20). Terrain holes were applied
// silently (Unity terrain: TerrainBuilder.Build from each tile's _holes.png; Mesh terrain: cut by the exporter), so nobody
// could tell a map with GW2 cave mouths from one whose holes went missing. This step reports, for every import mode:
//   * the exporter's diagnostics (manifest.terrain.holes: the rule, map-hole tiles / chunks, each chunk's status);
//   * Unity terrain: each tile's hole cells against its _holes.png (padding = outside the map's chunks, map = GW2's own);
//   * Mesh terrain: nothing to measure here (the cut is in the cell meshes); it says so.
// The hole rule (a whole chunk flagged 2|4, read from the client 2026-12-21) comes from the manifest, with its status.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static partial class WorldImporter
    {
        sealed partial class Build
        {
            /// 2026-12-05: which of the map's Unity terrain tiles ApplyHoles would change (RefreshPlan.AddTile), per
            /// TerrainData, read before the refresh changes anything (R15-4: the open scene's tiles only).
            public void PlanHoles(GameObject mapRoot, RefreshPlan plan)
            {
                TerrainBuilder.PlanManifestHoles(root, m, MapTerrainTiles(mapRoot), plan);
            }

            /// R13-4, RefreshOpenScene: the map's Unity terrain tiles take this export's holes, before the holes report
            /// measures them. 2026-12-05 (R15-3): only on Apply, and exactly the planned writes (the grids decoded at
            /// planning, each TerrainData checked unchanged first: TerrainBuilder.ApplyPlannedHoles).
            public void ApplyHoles(RefreshPlan plan)
            {
                if (plan.Tiles.Count + plan.TilesUnchanged + plan.TilesUnusable.Count + plan.TilesRefused.Count == 0) return;   // mesh terrain: the cell meshes carry the cut
                sum.report.Section("holes").Add(TerrainBuilder.ApplyPlannedHoles(plan, sum.warnings));
            }

            /// The map's Unity terrain tiles in the map root's scene: under GW2_<id>_Terrain (TerrainBuilder.Build) or
            /// the map root. The root's name is matched whole (GW2_<id> or GW2_<id>_...), so map 1234 does not take map
            /// 12345's tiles. R15-4: another loaded scene's tiles of the same names are not this map's.
            Terrain[] MapTerrainTiles(GameObject mapRoot)
            {
                string prefix = "GW2_" + m.MapFileId;
                return Object.FindObjectsOfType<Terrain>(true)
                    .Where(t => mapRoot == null || t.gameObject.scene == mapRoot.scene)
                    .Where(t => t.transform.root.name == prefix || t.transform.root.name.StartsWith(prefix + "_", StringComparison.Ordinal) ||
                                (mapRoot != null && t.transform.IsChildOf(mapRoot.transform)))
                    .ToArray();
            }

            public void Holes(GameObject mapRoot)
            {
                List<string> lines = sum.report.Section("holes");
                if (m.HoleTiles < 0) lines.Add("manifest: no terrain.holes diagnostics (an export before WP07)");
                else
                {
                    lines.Add("manifest: " + m.HoleTiles + " map-hole tile(s) in " + m.HoleChunks + " chunk(s); rule: " +
                              (m.HoleRule ?? "?") + " (" + (m.HoleRuleStatus ?? "UNPROVEN") + ")");
                    lines.AddRange(m.HoleChunkLines);
                }
                // Unity terrain tiles sit under their own scene root, GW2_<id>_Terrain (TerrainBuilder.Build), not the map root
                Terrain[] tiles = MapTerrainTiles(mapRoot);
                if (tiles.Length == 0)
                {
                    lines.Add("mode: mesh terrain (or none): holes are cut into the cell meshes by the exporter; nothing to apply here");
                    return;
                }
                lines.Add("mode: Unity terrain, " + tiles.Length + " tile(s)");
                int total = 0;
                foreach (HoleCount c in TerrainBuilder.CountHoles(root, tiles))
                {
                    total += c.Cells;
                    if (c.Problem != null) sum.warnings.Add("holes: tile " + c.Tile + ": " + c.Problem);
                    if (c.Cells > 0 || c.Problem != null)
                        lines.Add("tile " + c.Tile + ": " + c.Cells + " hole cell(s)" + (c.Png != c.Cells && c.Png >= 0 ? " (its _holes.png has " + c.Png + ")" : "") +
                                  (c.Problem != null ? " - " + c.Problem : ""));
                }
                lines.Add("total hole cells on the tiles: " + total);
            }
        }
    }

    /// One Unity terrain tile's holes: what TerrainData has, what its _holes.png says (-1: no PNG), and any mismatch.
    public struct HoleCount
    {
        public string Tile, Problem;
        public int Cells, Png;
    }

    public static partial class TerrainBuilder
    {
        /// The holes mosaic of @p root's terrain/<id>_holes.png (white = surface): true = surface, [z, x] with z 0 south; null
        /// without the file, @p problem says why when it is unusable.
        public static bool[,] HoleMosaic(string root, string tileId, int res, out string problem, out bool hasFile)
        {
            problem = null;
            string path = root + "/terrain/" + tileId + "_holes.png";
            hasFile = File.Exists(path);
            if (!hasFile) return null;
            var tex = new Texture2D(2, 2, TextureFormat.RGBA32, false);
            try
            {
                if (!tex.LoadImage(File.ReadAllBytes(path))) { problem = path + " does not decode"; return null; }
                if (tex.width != res || tex.height != res) { problem = path + " is " + tex.width + "x" + tex.height + ", the tile's holes are " + res + "x" + res; return null; }
                Color32[] px = tex.GetPixels32();
                var holes = new bool[res, res];
                for (int y = 0; y < res; ++y)   // texture rows bottom-up: y 0 = south = Unity z 0
                    for (int x = 0; x < res; ++x) holes[y, x] = px[y * res + x].r > 127;
                return holes;
            }
            finally { Object.DestroyImmediate(tex); }
        }

        static string TileId(Terrain t) { return t.name.StartsWith("Tile_", StringComparison.Ordinal) ? t.name.Substring(5) : t.name; }

        /// Where @p t is and what it draws from, for the plan: its scene, its hierarchy path, its TerrainData asset.
        static string Where(Terrain t)
        {
            TerrainData td = t.terrainData;
            string asset = td != null ? AssetDatabase.GetAssetPath(td) : null;
            return t.gameObject.scene.path + ":" + AnimationUtility.CalculateTransformPath(t.transform, null) +
                   ", TerrainData " + (string.IsNullOrEmpty(asset) ? (td != null ? td.name + " (not an asset)" : "none") : asset);
        }

        /// Everything else that draws from or collides with @p td (Terrain and TerrainCollider in every loaded scene),
        /// apart from @p t itself and a TerrainCollider on its own GameObject: a SetHoles on @p td changes them too.
        /// Scenes that are not loaded cannot be seen (a limitation the docs state).
        static List<string> OtherUsers(Terrain t, TerrainData td)
        {
            var l = new List<string>();
            foreach (Terrain o in Object.FindObjectsOfType<Terrain>(true))
                if (o != t && o.terrainData == td) l.Add("terrain " + o.gameObject.scene.path + ":" + AnimationUtility.CalculateTransformPath(o.transform, null));
            foreach (TerrainCollider c in Object.FindObjectsOfType<TerrainCollider>(true))
                if (c.gameObject != t.gameObject && c.terrainData == td) l.Add("terrain collider " + c.gameObject.scene.path + ":" + AnimationUtility.CalculateTransformPath(c.transform, null));
            return l;
        }

        /// 2026-12-05 (R15-3, R15-4): what the export @p m gives each of @p tiles, added to @p plan per TerrainData: its
        /// unityTerrain.tiles[].holes PNG (padding and map holes, decoded here, once) or, when the manifest names none, no
        /// hole at all (holes an earlier export cut are cleared). The manifest decides, not the folder. A tile the manifest
        /// does not list is left as it is; an unusable PNG skips the tile; a TerrainData another terrain or collider also
        /// uses is refused. Hand-painted holes are replaced when the plan is applied (ApplyPlannedHoles).
        public static void PlanManifestHoles(string root, WorldManifest m, IEnumerable<Terrain> tiles, RefreshPlan plan)
        {
            var byId = new Dictionary<string, WorldManifest.TerrainTile>(StringComparer.Ordinal);
            if (m.UnityTerrain != null) foreach (WorldManifest.TerrainTile tt in m.UnityTerrain.Tiles) byId[tt.Id] = tt;
            foreach (Terrain t in tiles)
            {
                TerrainData td = t.terrainData;
                if (td == null) continue;
                string id = TileId(t);
                WorldManifest.TerrainTile tile;
                if (!byId.TryGetValue(id, out tile)) { plan.AddTile(id, Where(t), false, null, false, null, null); continue; }
                int r = td.holesResolution;
                bool[,] have = td.GetHoles(0, 0, r, r);
                if (tile.Holes == null) { plan.AddTile(id, Where(t), true, have, false, null, null, OtherUsers(t, td), td); continue; }
                bool[,] want = HolesPng(root + "/" + tile.Holes.Replace('\\', '/'), r, out string problem);
                plan.AddTile(id, Where(t), true, have, true, want, problem, OtherUsers(t, td), td);
            }
        }

        /// The same without a manifest (Terrain Holes (in place) on an older export): each tile's
        /// terrain/<id>_holes.png; a tile without one is left.
        public static void PlanFolderHoles(string root, IEnumerable<Terrain> tiles, RefreshPlan plan)
        {
            foreach (Terrain t in tiles)
            {
                TerrainData td = t.terrainData;
                if (td == null) continue;
                int r = td.holesResolution;
                bool[,] want = HoleMosaic(root, TileId(t), r, out string problem, out bool hasFile);
                plan.AddTile(TileId(t), Where(t), hasFile, hasFile ? td.GetHoles(0, 0, r, r) : null, true, want, problem, OtherUsers(t, td), td);
            }
        }

        /// Writes @p plan's tiles: exactly the planned grids to exactly the planned TerrainData, each only when its holes
        /// are still what the plan saw (else it is skipped and @p warnings says so). Nothing is read from disk here, so a
        /// PNG that appeared or changed after the plan writes nothing. Returns a one-line report.
        public static string ApplyPlannedHoles(RefreshPlan plan, List<string> warnings)
        {
            int written = 0, cut = 0, cleared = 0;
            var changed = new List<string>();
            foreach (RefreshPlan.TileItem t in plan.Tiles)
            {
                var td = t.Target as TerrainData;
                if (td == null) { changed.Add(t.Tile + " (its TerrainData is gone)"); continue; }
                int rz = t.Write.GetLength(0), rx = t.Write.GetLength(1);
                if (td.holesResolution != rz || rz != rx) { changed.Add(t.Tile + " (its hole resolution changed)"); continue; }
                if (!RefreshPlan.SameHoles(t, td.GetHoles(0, 0, rx, rz))) { changed.Add(t.Tile + " (its holes changed after the plan)"); continue; }
                td.SetHoles(0, 0, t.Write);
                EditorUtility.SetDirty(td);
                ++written;
                cut += t.HolesExport;
                if (t.Cleared) ++cleared;
            }
            if (changed.Count > 0) warnings.Add("terrain holes: not written, changed since the plan: " + string.Join(", ", changed));
            return "terrain holes: " + written + " tile(s) written as planned (" + cut + " hole cell(s); " + cleared + " cleared, the export gives them none), " +
                   plan.TilesUnchanged + " already as the export has them" +
                   (plan.TilesUnlisted > 0 ? ", " + plan.TilesUnlisted + " not in the export left as they are" : "") +
                   (plan.TilesUnusable.Count > 0 ? "; unusable: " + string.Join("; ", plan.TilesUnusable) : "") +
                   (plan.TilesRefused.Count > 0 ? "; refused (shared TerrainData): " + string.Join("; ", plan.TilesRefused) : "") +
                   (changed.Count > 0 ? "; skipped (changed since the plan): " + string.Join(", ", changed) : "");
        }

        /// A holes PNG at @p path (white = surface) as TerrainData holes [z, x], z 0 south; null with @p problem.
        static bool[,] HolesPng(string path, int res, out string problem)
        {
            problem = null;
            if (!File.Exists(path)) { problem = path + " is missing (the manifest names it)"; return null; }
            var tex = new Texture2D(2, 2, TextureFormat.RGBA32, false);
            try
            {
                if (!tex.LoadImage(File.ReadAllBytes(path))) { problem = path + " does not decode"; return null; }
                if (tex.width != res || tex.height != res) { problem = path + " is " + tex.width + "x" + tex.height + ", the tile's holes are " + res + "x" + res; return null; }
                Color32[] px = tex.GetPixels32();
                var holes = new bool[res, res];
                for (int y = 0; y < res; ++y)   // texture rows bottom-up: y 0 = south = Unity z 0
                    for (int x = 0; x < res; ++x) holes[y, x] = px[y * res + x].r > 127;
                return holes;
            }
            finally { Object.DestroyImmediate(tex); }
        }

        /// Each tile's hole cells (TerrainData.GetHoles: false = hole) against its _holes.png.
        public static IEnumerable<HoleCount> CountHoles(string root, IEnumerable<Terrain> tiles)
        {
            foreach (Terrain t in tiles)
            {
                TerrainData td = t.terrainData;
                var c = new HoleCount { Tile = TileId(t), Png = -1 };
                if (td == null) { c.Problem = "no TerrainData"; yield return c; continue; }
                int r = td.holesResolution;
                bool[,] have = td.GetHoles(0, 0, r, r);
                for (int z = 0; z < r; ++z) for (int x = 0; x < r; ++x) if (!have[z, x]) ++c.Cells;
                bool[,] want = HoleMosaic(root, c.Tile, r, out string problem, out bool hasFile);
                c.Problem = problem;
                if (want != null)
                {
                    c.Png = 0;
                    int differ = 0;
                    for (int z = 0; z < r; ++z) for (int x = 0; x < r; ++x) { if (!want[z, x]) ++c.Png; if (want[z, x] != have[z, x]) ++differ; }
                    if (differ > 0) c.Problem = differ + " cell(s) differ from the _holes.png (hand-painted, or applied before a bake? re-run Terrain Holes (in place))";
                }
                yield return c;
            }
        }
    }
}
