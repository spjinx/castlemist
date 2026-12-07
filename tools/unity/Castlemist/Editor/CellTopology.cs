// castlemist world export: the open scene's Cell_<id> nodes against a new export's manifest cells, for
// Refresh Open World Scene In Place (R13-4, 2026-12-04). No UnityEngine dependency (Tests~ runs it).
//
// A re-export can repartition the cells (a corrected budget merges four quadrant cells into one, so ids
// disappear and new ones appear) and can move a cell's origin under the same id. The refresh used to look
// each manifest cell up by name and skip the ones it did not find, leaving the old nodes (their props,
// foliage and colliders) in place. Diff says which nodes to keep, which to build, which to remove and which
// to rebuild, before the refresh touches the scene.
using System;
using System.Collections.Generic;
using System.Linq;

namespace Castlemist
{
    public sealed class CellTopology
    {
        /// Cell ids in both, at the same place: refreshed in place.
        public readonly List<string> Keep = new List<string>();
        /// Manifest cells with no scene node: built (WorldImporter Build.BuildCell).
        public readonly List<string> Add = new List<string>();
        /// Scene nodes with no manifest cell: removed with everything under them.
        public readonly List<string> Remove = new List<string>();
        /// In both, but the node is not where the manifest puts the cell: removed and built again.
        public readonly List<string> Moved = new List<string>();
        /// Scene Cell_ nodes whose name appears more than once (all but the first are removed).
        public readonly List<string> Duplicate = new List<string>();

        public bool Changed { get { return Add.Count + Remove.Count + Moved.Count + Duplicate.Count > 0; } }

        /// @p scene: the map root's Cell_<id> children in order, as (id, local position); @p manifest: the
        /// manifest's cells as (id, the local position Scene gives them). Positions further apart than
        /// @p tolerance on any axis count as moved. Lists keep the manifest's order (Remove: the scene's).
        public static CellTopology Diff(IList<KeyValuePair<string, double[]>> scene,
                                        IList<KeyValuePair<string, double[]>> manifest, double tolerance)
        {
            var d = new CellTopology();
            var have = new Dictionary<string, double[]>(StringComparer.Ordinal);
            foreach (KeyValuePair<string, double[]> s in scene)
            {
                if (have.ContainsKey(s.Key)) { d.Duplicate.Add(s.Key); continue; }
                have[s.Key] = s.Value;
            }
            var want = new HashSet<string>(StringComparer.Ordinal);
            foreach (KeyValuePair<string, double[]> c in manifest)
            {
                if (!want.Add(c.Key)) continue;
                double[] at;
                if (!have.TryGetValue(c.Key, out at)) d.Add.Add(c.Key);
                else if (Apart(at, c.Value, tolerance)) d.Moved.Add(c.Key);
                else d.Keep.Add(c.Key);
            }
            foreach (KeyValuePair<string, double[]> s in scene)
                if (!want.Contains(s.Key) && !d.Remove.Contains(s.Key)) d.Remove.Add(s.Key);
            return d;
        }

        static bool Apart(double[] a, double[] b, double tolerance)
        {
            if (a == null || b == null || a.Length != b.Length) return true;
            for (int k = 0; k < a.Length; ++k) if (!(Math.Abs(a[k] - b[k]) <= tolerance)) return true;
            return false;
        }

        /// One line for the import report.
        public string Describe()
        {
            Func<List<string>, string> few = l => l.Count == 0 ? "" : " (" + string.Join(", ", l.Take(8)) + (l.Count > 8 ? ", ..." : "") + ")";
            return "cells: " + Keep.Count + " kept, " + Add.Count + " added" + few(Add) + ", " + Remove.Count + " removed" + few(Remove) +
                   ", " + Moved.Count + " moved and rebuilt" + few(Moved) + (Duplicate.Count > 0 ? ", " + Duplicate.Count + " duplicate node(s) removed" + few(Duplicate) : "");
        }
    }
}
