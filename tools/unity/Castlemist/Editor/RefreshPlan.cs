// castlemist world export: what Refresh Open World Scene In Place (and Terrain Holes (in place)) would delete,
// overwrite or replace, worked out before anything changes, so the user can be asked first (2026-12-05; R15).
// No UnityEngine dependency (Tests~ runs it): the Unity side hands in plain ids, positions, hole grids and names,
// with the scene objects and TerrainData to act on as opaque Targets, so the refresh executes exactly what was
// planned (the same nodes, the same decoded hole grids) instead of looking things up again.
//
//   * Cells: CellTopology.Diff of the scene's Cell_<id> nodes against the manifest, told apart with the record of
//     the last build (CellRecordData, kept in a CastlemistCellRecord component on the map root's EditorOnly import
//     settings node). With a valid record, a cell moved by hand is told from one the export moved, and a cell
//     deleted by hand from one the export added; when the comparison cannot tell, the plan says "cause uncertain".
//   * Cell content: what the per-cell steps delete or edit under cells that stay (Foliage, Colliders,
//     PropColliders, the instances' generated children) and placement changes.
//   * Terrain holes: per TerrainData, the holes it has now against what the export gives it.
//   * Generated assets and map-wide objects: controllers, prefabs, pruned materials, meshes, named scene subtrees.
//
// Decide says what runs: everything when nothing at all would be deleted, overwritten or replaced; otherwise the
// caller's explicit permission, the user's answer, or (batch mode, scripted calls, no answer possible) Keep, which
// runs only the steps whose scope Runs allows on Keep: generated assets, map-wide objects outside every cell, reports.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Security.Cryptography;
using System.Text;

namespace Castlemist
{
    /// What a refresh does.
    public enum RefreshChoice
    {
        /// Every step, cell deletions and hole overwrites included.
        ApplyAll,
        /// Generated assets, map-wide objects outside the cells, and reports only: cells, everything under them and
        /// terrain holes are left as they are.
        KeepCellsAndHoles,
        /// Nothing at all.
        Cancel,
    }

    /// What a refresh step changes, which decides whether it runs on Keep (RefreshPlan.Runs).
    public enum RefreshScope
    {
        /// Generated assets in the export folder (materials, model import, prefabs, controllers): Apply and Keep.
        Assets,
        /// Named objects outside every Cell_ node that the step owns (clouds, sky cards, waypoints, underwater): Apply and Keep.
        MapWide,
        /// Anything under a Cell_ node, or a step not shown to stay out of them: Apply only.
        CellContent,
        /// The Cell_ nodes themselves and the record of the last build: Apply only.
        Cells,
        /// Terrain hole writes: Apply only.
        Holes,
        /// Read-only report steps: Apply and Keep.
        Report,
    }

    /// The record of the cells the importer last placed (2026-12-05, R15-5): per cell id, the local position under
    /// the map root it put the node at. Stored in a CastlemistCellRecord component (scene-owned, EditorOnly) as these
    /// fields; the digest covers every field, so a truncated, edited or mixed-up record is rejected, and an invalid
    /// or ambiguous record counts as no record (the conservative path).
    public sealed class CellRecordData
    {
        public const int CurrentVersion = 1;
        /// The prefix of the name stamp the record replaced (f80d2e6): not trusted, treated as no record.
        public const string LegacyStampPrefix = "cells=";

        public int Version;
        public long MapFileId;
        public int Count;
        public string[] Ids;
        /// x, y, z per id, as the Transform holds them.
        public float[] Placed;
        public string Digest;

        /// A record of @p cells for map @p mapFileId; null with @p problem when the cells cannot be recorded
        /// (a repeated or empty id, a non-finite position).
        public static CellRecordData Make(long mapFileId, IList<KeyValuePair<string, double[]>> cells, out string problem)
        {
            var r = new CellRecordData { Version = CurrentVersion, MapFileId = mapFileId, Count = cells.Count, Ids = new string[cells.Count], Placed = new float[cells.Count * 3] };
            for (int i = 0; i < cells.Count; ++i)
            {
                r.Ids[i] = cells[i].Key;
                double[] p = cells[i].Value;
                if (p == null || p.Length != 3) { problem = "cell " + cells[i].Key + ": not three coordinates"; return null; }
                for (int k = 0; k < 3; ++k) r.Placed[i * 3 + k] = (float)p[k];
            }
            r.Digest = ComputeDigest(r.Version, r.MapFileId, r.Count, r.Ids, r.Placed);
            if (r.Validate(mapFileId, out problem) == null) return null;
            return r;
        }

        /// SHA-256 (hex) over the fields' raw bytes (the floats' bits, not formatted text, so a YAML round trip that
        /// keeps the float keeps the digest).
        public static string ComputeDigest(int version, long mapFileId, int count, string[] ids, float[] placed)
        {
            var bytes = new List<byte>();
            void Add(byte[] b) { if (!BitConverter.IsLittleEndian) Array.Reverse(b); bytes.AddRange(b); }
            bytes.AddRange(Encoding.UTF8.GetBytes("castlemist-cell-record"));
            Add(BitConverter.GetBytes(version));
            Add(BitConverter.GetBytes(mapFileId));
            Add(BitConverter.GetBytes(count));
            Add(BitConverter.GetBytes(ids != null ? ids.Length : -1));
            if (ids != null)
                foreach (string id in ids)
                {
                    byte[] s = Encoding.UTF8.GetBytes(id ?? "");
                    Add(BitConverter.GetBytes(id == null ? -1 : s.Length));
                    bytes.AddRange(s);
                }
            Add(BitConverter.GetBytes(placed != null ? placed.Length : -1));
            if (placed != null) foreach (float f in placed) Add(BitConverter.GetBytes(f));
            using (SHA256 sha = SHA256.Create())
                return string.Concat(sha.ComputeHash(bytes.ToArray()).Select(b => b.ToString("x2", CultureInfo.InvariantCulture)));
        }

        /// The recorded cells (id -> x, y, z); null with @p problem when the record is not one this importer trusts:
        /// another version or map, counts that disagree, an empty or repeated id, a non-finite coordinate, or a digest
        /// that does not match (edited, truncated or copied in part).
        public Dictionary<string, double[]> Validate(long expectedMapFileId, out string problem)
        {
            problem = null;
            if (Version != CurrentVersion) { problem = "record version " + Version + " (this importer reads " + CurrentVersion + ")"; return null; }
            if (MapFileId != expectedMapFileId) { problem = "record is for map " + MapFileId + ", not " + expectedMapFileId; return null; }
            if (Ids == null || Placed == null) { problem = "record has no cell list"; return null; }
            if (Count != Ids.Length || Placed.Length != 3 * Ids.Length) { problem = "record counts disagree (" + Count + " cells, " + Ids.Length + " ids, " + Placed.Length + " coordinates)"; return null; }
            var res = new Dictionary<string, double[]>(StringComparer.Ordinal);
            for (int i = 0; i < Ids.Length; ++i)
            {
                string id = Ids[i];
                if (string.IsNullOrEmpty(id)) { problem = "record has an empty cell id"; return null; }
                if (res.ContainsKey(id)) { problem = "record names cell " + id + " twice"; return null; }
                var p = new double[3];
                for (int k = 0; k < 3; ++k)
                {
                    float f = Placed[i * 3 + k];
                    if (float.IsNaN(f) || float.IsInfinity(f)) { problem = "record has a non-finite coordinate for cell " + id; return null; }
                    p[k] = f;
                }
                res[id] = p;
            }
            if (!string.Equals(Digest, ComputeDigest(Version, MapFileId, Count, Ids, Placed), StringComparison.Ordinal))
            {
                problem = "record integrity check failed (edited, truncated or mixed up)";
                return null;
            }
            return res;
        }
    }

    public sealed class RefreshPlan
    {
        /// The cell move tolerance, in metres in the scene (the map root's scale applied): 1 cm.
        public const double ToleranceMetres = 0.01;

        /// ToleranceMetres in the map root's local units at @p unityScale (the root's localScale.x).
        public static double LocalTolerance(double unityScale)
        {
            double s = Math.Abs(unityScale);
            return ToleranceMetres / (s > 1e-9 && !double.IsInfinity(s) && !double.IsNaN(s) ? s : 0.0254);
        }

        /// One Cell_<id> node of the scene, in order under the map root.
        public sealed class SceneCell
        {
            public string Id;
            public double[] Pos;
            /// The node (a GameObject on the Unity side); opaque here.
            public object Node;
            /// Objects in its subtree, itself included.
            public int Objects;
        }

        public sealed class CellItem
        {
            public string Id, Reason;
            public int Objects;
            /// The node this item deletes (DeleteCells), or null.
            public object Node;
            public override string ToString() { return "Cell_" + Id + " (" + Reason + (Objects > 0 ? "; " + Objects + " object(s)" : "") + ")"; }
        }

        public sealed class TileItem
        {
            /// The tile id, and its scene path and TerrainData for the full list.
            public string Tile, Where;
            /// Hole cells that change; hole cells now; hole cells the export gives it.
            public int Differ, HolesNow, HolesExport;
            /// The export names no holes PNG for this tile: every hole on it is cleared.
            public bool Cleared;
            /// The holes it has now, and the holes written (decoded once, at planning): [z, x], false = hole.
            public bool[,] Have, Write;
            /// The TerrainData written (Unity side); opaque here.
            public object Target;
            public override string ToString()
            {
                return Tile + " (" + Differ + " cell(s) change: " + HolesNow + " hole cell(s) now, " + HolesExport + " in the export" +
                       (Cleared ? ", cleared" : "") + "; likely hand-painted)" + (Where != null ? " [" + Where + "]" : "");
            }
        }

        /// One thing a step deletes, overwrites, replaces or edits: @p Count of @p What, the first names in Names.
        public sealed class Item
        {
            public string Step, What, Note;
            public RefreshScope Scope;
            public int Count;
            public readonly List<string> Names = new List<string>();
            public bool OnKeep { get { return Runs(RefreshChoice.KeepCellsAndHoles, Scope); } }
            public override string ToString()
            {
                return Step + ": " + Count + " " + What + (Note != null ? " (" + Note + ")" : "") + (Names.Count > 0 ? ": " + string.Join(", ", Names) : "");
            }
        }

        /// The cell diff this plan was made from (null for a holes-only plan).
        public CellTopology Topology;
        /// Whether the scene had a valid record of its last build; why not when it has none (RecordProblem).
        public bool HasRecord;
        public string RecordProblem;
        /// The move tolerance in map root local units, and its explanation.
        public double Tolerance = 0.01;
        public string ToleranceText = "";
        /// The Cell_ nodes as they were planned (revalidated before the cells step).
        public readonly List<SceneCell> SceneCells = new List<SceneCell>();
        /// Cell nodes deleted (removed, moved, duplicate), each with why.
        public readonly List<CellItem> DeleteCells = new List<CellItem>();
        /// Manifest cells built that the scene never had (new in the export).
        public readonly List<CellItem> AddCells = new List<CellItem>();
        /// Manifest cells built again although the user deleted them (or, without a record, may have).
        public readonly List<CellItem> RestoreCells = new List<CellItem>();
        /// Cells placed somewhere else: "Cell_<id>: (x, y, z) -> (x, y, z)".
        public readonly List<string> Placements = new List<string>();
        /// What the record of the last build says after an Apply (id -> where the node is placed): kept cells keep
        /// their last placement, built cells get the export's.
        public readonly List<KeyValuePair<string, double[]>> RecordAfterApply = new List<KeyValuePair<string, double[]>>();
        /// Terrain tiles whose holes would change.
        public readonly List<TileItem> Tiles = new List<TileItem>();
        public int TilesUnchanged, TilesUnlisted;
        /// Tiles skipped because their holes PNG is unusable, and tiles refused because their TerrainData is shared.
        public readonly List<string> TilesUnusable = new List<string>();
        public readonly List<string> TilesRefused = new List<string>();
        /// Cell content, generated assets and map-wide objects, per step.
        public readonly List<Item> Items = new List<Item>();
        /// Steps Keep skips (CellContent, Cells, Holes), for the Keep line.
        public readonly List<string> KeepSkips = new List<string>();

        public bool DeletesCells { get { return DeleteCells.Count + RestoreCells.Count > 0; } }
        public bool OverwritesHoles { get { return Tiles.Count > 0; } }
        /// Anything deleted, overwritten, replaced or edited in place: the user is asked first.
        public bool Destructive { get { return DeletesCells || OverwritesHoles || Items.Any(i => i.Count > 0) || Placements.Count > 0; } }

        /// Whether a step of @p scope runs on @p choice.
        public static bool Runs(RefreshChoice choice, RefreshScope scope)
        {
            if (choice == RefreshChoice.Cancel) return false;
            if (choice == RefreshChoice.ApplyAll) return true;
            return scope == RefreshScope.Assets || scope == RefreshScope.MapWide || scope == RefreshScope.Report;
        }

        /// The refresh dialog's button (EditorUtility.DisplayDialogComplex: 0 ok "Apply everything", 1 cancel
        /// "Cancel" (also Esc and closing the window), 2 alt "Refresh but keep cells and holes") as a choice.
        public static RefreshChoice FromDialogButton(int button)
        {
            return button == 0 ? RefreshChoice.ApplyAll : button == 2 ? RefreshChoice.KeepCellsAndHoles : RefreshChoice.Cancel;
        }

        /// Adds a step's item (nothing when @p count is 0). @p names: all of them (Lines lists them, Summary the first few).
        public Item Add(string step, RefreshScope scope, string what, int count, IEnumerable<string> names, string note = null)
        {
            if (count <= 0) return null;
            var it = new Item { Step = step, Scope = scope, What = what, Count = count, Note = note };
            if (names != null) it.Names.AddRange(names);
            Items.Add(it);
            return it;
        }

        /// Duplicate ids in @p ids (in order of their second appearance), for the manifest check.
        public static List<string> Duplicates(IEnumerable<string> ids)
        {
            var seen = new HashSet<string>(StringComparer.Ordinal);
            var dup = new List<string>();
            foreach (string id in ids) if (!seen.Add(id) && !dup.Contains(id)) dup.Add(id);
            return dup;
        }

        static string Fmt(double[] p)
        {
            return "(" + string.Join(", ", p.Select(v => v.ToString("0.###", CultureInfo.InvariantCulture))) + ")";
        }

        /// The cell part of a plan. @p scene: the map root's Cell_<id> children in order; @p manifest: the export's
        /// cells where Scene places them (unique ids: WorldManifest.Parse rejects repeats); @p record: the validated
        /// record of the last build (CellRecordData.Validate; null: none or not trusted, @p recordProblem says why);
        /// @p tolerance: map root local units (LocalTolerance), @p toleranceText its explanation.
        public static RefreshPlan ForCells(IList<SceneCell> scene, IList<KeyValuePair<string, double[]>> manifest,
                                           Dictionary<string, double[]> record, string recordProblem, double tolerance, string toleranceText)
        {
            var p = new RefreshPlan { HasRecord = record != null, RecordProblem = record != null ? null : recordProblem ?? "no record", Tolerance = tolerance, ToleranceText = toleranceText ?? "" };
            p.SceneCells.AddRange(scene);
            var pairs = scene.Select(s => new KeyValuePair<string, double[]>(s.Id, s.Pos)).ToList();
            CellTopology d = CellTopology.Diff(pairs, manifest, tolerance);
            p.Topology = d;
            var first = new Dictionary<string, SceneCell>(StringComparer.Ordinal);
            var extra = new List<SceneCell>();
            foreach (SceneCell s in scene) { if (first.ContainsKey(s.Id)) extra.Add(s); else first[s.Id] = s; }
            var want = new Dictionary<string, double[]>(StringComparer.Ordinal);
            foreach (KeyValuePair<string, double[]> c in manifest) if (!want.ContainsKey(c.Key)) want[c.Key] = c.Value;
            double[] was;
            string noRecord = "cause uncertain: " + p.RecordProblem;

            foreach (string id in d.Remove)
            {
                SceneCell s = first[id];
                string why = "not in the export";
                if (record != null && record.TryGetValue(id, out was) && Apart(s.Pos, was, tolerance)) why += ", and moved by hand";
                p.DeleteCells.Add(new CellItem { Id = id, Reason = why, Node = s.Node, Objects = s.Objects });
            }
            foreach (string id in d.Moved)
            {
                SceneCell s = first[id];
                string why;
                if (record == null) why = "moved; " + noRecord;
                else if (!record.TryGetValue(id, out was)) why = "moved; cause uncertain: the record has no entry for it";
                else
                {
                    bool byHand = Apart(s.Pos, was, tolerance), byExport = Apart(was, want[id], tolerance);
                    why = byHand && byExport ? "moved by hand and in the export" : byHand ? "moved by hand" : byExport ? "moved in the export"
                        : "moved; cause uncertain: the hand move and the export move are each within the tolerance, together beyond it";
                }
                p.DeleteCells.Add(new CellItem { Id = id, Reason = why + "; rebuilt where the export puts it", Node = s.Node, Objects = s.Objects });
                p.Placements.Add("Cell_" + id + ": " + Fmt(s.Pos) + " -> " + Fmt(want[id]));
            }
            foreach (SceneCell s in extra) p.DeleteCells.Add(new CellItem { Id = s.Id, Reason = "duplicate node", Node = s.Node, Objects = s.Objects });
            foreach (string id in d.Add)
            {
                if (record == null) p.RestoreCells.Add(new CellItem { Id = id, Reason = "no node: new in the export or deleted by hand; " + noRecord });
                else if (record.ContainsKey(id)) p.RestoreCells.Add(new CellItem { Id = id, Reason = "deleted by hand; built again" });
                else p.AddCells.Add(new CellItem { Id = id, Reason = "new in the export" });
            }
            // The record after an Apply: a kept cell stays where it was placed (the record's placement, else where
            // its node is); a built one goes where the export puts it.
            var keep = new HashSet<string>(d.Keep, StringComparer.Ordinal);
            var recorded = new HashSet<string>(StringComparer.Ordinal);
            foreach (KeyValuePair<string, double[]> c in manifest)
            {
                if (!recorded.Add(c.Key)) continue;
                double[] at = c.Value;
                if (keep.Contains(c.Key)) at = record != null && record.TryGetValue(c.Key, out was) && !Apart(was, first[c.Key].Pos, tolerance) ? was : first[c.Key].Pos;
                p.RecordAfterApply.Add(new KeyValuePair<string, double[]>(c.Key, at));
            }
            return p;
        }

        /// Where each kept cell's content was built (its record placement, else its node), for the steps that
        /// rebuild content inside it (the colliders): id -> local position.
        public Dictionary<string, double[]> PlacedOrigins()
        {
            var r = new Dictionary<string, double[]>(StringComparer.Ordinal);
            foreach (KeyValuePair<string, double[]> c in RecordAfterApply) r[c.Key] = c.Value;
            return r;
        }

        static bool Apart(double[] a, double[] b, double tolerance)
        {
            if (a == null || b == null || a.Length != b.Length) return true;
            for (int k = 0; k < a.Length; ++k) if (!(Math.Abs(a[k] - b[k]) <= tolerance)) return true;
            return false;
        }

        /// One TerrainData, as the holes step would treat it. @p tile: its tile id; @p where: scene path and asset
        /// (the full list); @p listed: the manifest lists the tile (else it is left as it is); @p have: its holes now
        /// ([z, x], false = hole); @p export: the holes PNG decoded (null with @p namesPng false: the export gives it
        /// none, so it is made solid); @p problem: the named PNG is unusable (the tile is skipped); @p otherUsers:
        /// the TerrainData's other consumers (another tile, another scene, a TerrainCollider elsewhere): a write
        /// would change them too, so the tile is refused. @p target: the TerrainData written.
        public TileItem AddTile(string tile, string where, bool listed, bool[,] have, bool namesPng, bool[,] export, string problem,
                                IList<string> otherUsers = null, object target = null)
        {
            if (!listed) { ++TilesUnlisted; return null; }
            if (problem != null) { TilesUnusable.Add(tile + ": " + problem); return null; }
            if (have == null) { ++TilesUnchanged; return null; }
            int rz = have.GetLength(0), rx = have.GetLength(1);
            if (namesPng && (export == null || export.GetLength(0) != rz || export.GetLength(1) != rx))
            {
                TilesUnusable.Add(tile + ": its holes PNG does not match the tile's hole resolution");
                return null;
            }
            int differ = 0, now = 0, want = 0;
            var write = new bool[rz, rx];
            for (int z = 0; z < rz; ++z)
                for (int x = 0; x < rx; ++x)
                {
                    bool w = namesPng ? export[z, x] : true;
                    write[z, x] = w;
                    if (!have[z, x]) ++now;
                    if (!w) ++want;
                    if (w != have[z, x]) ++differ;
                }
            if (differ == 0) { ++TilesUnchanged; return null; }
            if (otherUsers != null && otherUsers.Count > 0)
            {
                TilesRefused.Add(tile + ": its TerrainData" + (where != null ? " [" + where + "]" : "") + " is also used by " + string.Join(", ", otherUsers) +
                                 "; writing it would change them too, so it is left as it is (give each tile its own TerrainData)");
                return null;
            }
            var t = new TileItem { Tile = tile, Where = where, Differ = differ, HolesNow = now, HolesExport = want, Cleared = !namesPng,
                                   Have = (bool[,])have.Clone(), Write = write, Target = target };
            Tiles.Add(t);
            return t;
        }

        /// Whether @p now still equals the holes the plan saw on @p t (checked before the write).
        public static bool SameHoles(TileItem t, bool[,] now)
        {
            if (now == null || t.Have == null || now.GetLength(0) != t.Have.GetLength(0) || now.GetLength(1) != t.Have.GetLength(1)) return false;
            for (int z = 0; z < now.GetLength(0); ++z) for (int x = 0; x < now.GetLength(1); ++x) if (now[z, x] != t.Have[z, x]) return false;
            return true;
        }

        /// What runs. Nothing to delete or replace: everything. Otherwise @p allowDestructive (an explicit caller
        /// option) applies it; batch mode or no @p ask keeps (never a silent deletion, and never a question that
        /// cannot be answered); else the user's answer. @p why says which rule decided, for the report.
        public static RefreshChoice Decide(RefreshPlan plan, bool batchMode, bool allowDestructive, Func<RefreshPlan, RefreshChoice> ask, out string why)
        {
            if (plan == null || !plan.Destructive) { why = "nothing to delete, overwrite or replace"; return RefreshChoice.ApplyAll; }
            if (allowDestructive) { why = "the caller allowed deletions"; return RefreshChoice.ApplyAll; }
            if (batchMode) { why = "batch mode: deletions need the caller's explicit option"; return RefreshChoice.KeepCellsAndHoles; }
            if (ask == null) { why = "scripted call without permission to delete"; return RefreshChoice.KeepCellsAndHoles; }
            RefreshChoice c = ask(plan);
            why = c == RefreshChoice.ApplyAll ? "the user chose Apply everything" : c == RefreshChoice.Cancel ? "the user cancelled" : "the user chose to keep cells and holes";
            return c;
        }

        static string Few(IEnumerable<string> items, int count, int max)
        {
            List<string> l = items.Take(max).ToList();
            if (l.Count == 0) return "";
            return ": " + string.Join(", ", l) + (count > l.Count ? ", and " + (count - l.Count) + " more" : "");
        }

        static string Counts(List<CellItem> items)
        {
            return string.Join(", ", items.GroupBy(i => i.Reason.Split(';')[0]).Select(g => g.Count() + " " + g.Key));
        }

        /// The dialog text: counts and the first @p maxNames names of each list (DisplayDialogComplex clips long text;
        /// Lines has everything). Holes-only plans (Terrain Holes (in place)) list the tiles only.
        public string Summary(int maxNames = 3)
        {
            var sb = new StringBuilder();
            if (Topology != null) sb.Append("Apply everything:\n");
            if (DeleteCells.Count > 0)
                sb.Append("- deletes " + DeleteCells.Count + " cell(s) with everything under them (" + DeleteCells.Sum(c => c.Objects) + " object(s); " +
                          Counts(DeleteCells) + ")" + Few(DeleteCells.Select(c => "Cell_" + c.Id), DeleteCells.Count, maxNames) + "\n");
            if (RestoreCells.Count > 0)
                sb.Append("- builds again " + RestoreCells.Count + (HasRecord ? " cell(s) deleted by hand" : " missing cell(s), possibly deleted by hand") +
                          Few(RestoreCells.Select(c => "Cell_" + c.Id), RestoreCells.Count, maxNames) + "\n");
            if (AddCells.Count > 0) sb.Append("- builds " + AddCells.Count + " new cell(s)\n");
            foreach (Item it in Items.Where(i => !i.OnKeep))
                sb.Append("- " + it.Step + ": " + it.Count + " " + it.What + (it.Note != null ? " (" + it.Note + ")" : "") + Few(it.Names, it.Names.Count, maxNames) + "\n");
            if (Tiles.Count > 0)
                sb.Append("- overwrites the holes of " + Tiles.Count + " terrain tile(s) (they differ from the export, likely hand-painted)" +
                          Few(Tiles.Select(t => t.Tile + " (" + t.Differ + " cells)"), Tiles.Count, maxNames) + "\n");
            if (TilesRefused.Count > 0) sb.Append("- leaves " + TilesRefused.Count + " tile(s) whose TerrainData is shared (see the Console)\n");
            List<Item> both = Items.Where(i => i.OnKeep).ToList();
            if (both.Count > 0)
            {
                sb.Append("\nApply and Keep both refresh the generated assets and map-wide objects:\n");
                foreach (Item it in both)
                    sb.Append("- " + it.Step + ": " + it.Count + " " + it.What + (it.Note != null ? " (" + it.Note + ")" : "") + Few(it.Names, it.Names.Count, maxNames) + "\n");
            }
            if (Topology != null)
            {
                sb.Append("\nKeep leaves the cells, everything under them and the terrain holes as they are");
                sb.Append(KeepSkips.Count > 0 ? " (skips " + string.Join(", ", KeepSkips) + ")" : "");
                sb.Append("; placed instances still follow their rebuilt prefabs.\n");
                if (!HasRecord) sb.Append("No trusted record of the last build (" + RecordProblem + "): hand moves and deletions cannot be told apart.\n");
            }
            sb.Append("Cancel changes nothing. The full list is in the Console (CASTLEMIST " + (Topology != null ? "refresh" : "holes") + " plan lines).");
            return sb.ToString();
        }

        /// The full list, one line each, for the Console and the import report.
        public List<string> Lines()
        {
            var l = new List<string>();
            if (Topology != null)
            {
                l.Add("record of the last build: " + (HasRecord ? "yes" : "none trusted (" + RecordProblem + "): hand edits cannot be told apart"));
                l.Add("move tolerance: " + ToleranceText);
                l.Add(Topology.Describe());
                foreach (CellItem c in DeleteCells) l.Add("delete " + c);
                foreach (CellItem c in RestoreCells) l.Add("build again " + c);
                foreach (CellItem c in AddCells) l.Add("add " + c);
                foreach (string s in Placements) l.Add("placement " + s);
            }
            foreach (Item it in Items) l.Add((it.OnKeep ? "apply and keep: " : "apply only: ") + it);
            if (Tiles.Count + TilesUnchanged + TilesUnlisted + TilesUnusable.Count + TilesRefused.Count > 0)
            {
                l.Add("terrain holes: " + Tiles.Count + " tile(s) change, " + TilesUnchanged + " unchanged" +
                      (TilesUnlisted > 0 ? ", " + TilesUnlisted + " not in the export (left as they are)" : "") +
                      (TilesUnusable.Count > 0 ? ", " + TilesUnusable.Count + " skipped (unusable holes PNG)" : "") +
                      (TilesRefused.Count > 0 ? ", " + TilesRefused.Count + " refused (shared TerrainData)" : ""));
                foreach (TileItem t in Tiles) l.Add("overwrite holes of tile " + t);
                foreach (string u in TilesUnusable) l.Add("skip tile " + u);
                foreach (string u in TilesRefused) l.Add("refuse tile " + u);
            }
            if (Topology != null && KeepSkips.Count > 0) l.Add("keep skips: " + string.Join(", ", KeepSkips));
            return l;
        }

        /// The report line for the decision @p choice on this plan (made before any step runs; the steps report what they did).
        public string Outcome(RefreshChoice choice, string why)
        {
            if (choice == RefreshChoice.Cancel) return "cancelled (" + why + "): nothing changed";
            if (Topology == null)
                return choice == RefreshChoice.ApplyAll
                    ? "apply (" + why + "): " + Tiles.Count + " terrain tile(s) to take the export's holes"
                    : "kept (" + why + "): skipped " + Tiles.Count + " terrain tile hole overwrite(s); holes left as they are";
            int assets = Items.Where(i => i.OnKeep).Sum(i => i.Count);
            if (choice == RefreshChoice.ApplyAll)
                return "apply everything (" + why + "): " + DeleteCells.Count + " cell node(s) to delete, " + RestoreCells.Count + " to build again, " +
                       AddCells.Count + " to add, " + Tiles.Count + " terrain tile(s) to take the export's holes, " +
                       Items.Where(i => !i.OnKeep).Sum(i => i.Count) + " cell content change(s), " + assets + " generated asset / map-wide replacement(s)";
            return "kept (" + why + "): cells, everything under them and terrain holes left as they are; skipped " + DeleteCells.Count + " cell deletion(s), " +
                   RestoreCells.Count + " rebuild(s) of missing cells, " + AddCells.Count + " new cell(s), " + Tiles.Count + " terrain tile hole overwrite(s), " +
                   Items.Where(i => !i.OnKeep).Sum(i => i.Count) + " cell content change(s)" + (KeepSkips.Count > 0 ? " (steps " + string.Join(", ", KeepSkips) + ")" : "") +
                   "; still refreshed: " + assets + " generated asset / map-wide replacement(s)";
        }
    }
}
