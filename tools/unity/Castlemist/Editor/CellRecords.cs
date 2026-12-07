// castlemist world import: reading and writing the record of the cells the importer last placed (2026-12-05,
// R15-5). The data is a CastlemistCellRecord component (Castlemist.Records) on an EditorOnly holder,
// "GW2 Cell Record", under the map root's EditorOnly "GW2 Import Settings" node; CellRecordData (RefreshPlan.cs)
// validates it. Anything ambiguous counts as no record, which makes the refresh ask about every missing cell.
//
// Prefab instances (a map root saved as a prefab and placed again):
//   * A record inherited from the prefab asset is never trusted: it describes the asset, not this scene, and
//     Unity 2022.3 cannot remove an inherited child as an instance override. It is reported and ignored.
//   * The importer writes its record as a scene-owned object: under a prefab instance that is an added
//     GameObject override, which belongs to the scene. Exactly one scene-owned record must exist under the map
//     root; two or more (a copied holder) count as no record.
//   * Records written before 2026-12-05 were a GameObject named "cells=..." (f80d2e6): not trusted (no
//     integrity check), reported as unavailable, and deleted (when scene-owned) on the next record write.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static class CellRecords
    {
        public const string HolderName = "GW2 Cell Record";

        static bool SceneOwned(GameObject go)
        {
            return !PrefabUtility.IsPartOfPrefabInstance(go) || PrefabUtility.IsAddedGameObjectOverride(go);
        }

        /// The validated record under @p mapRoot for map @p mapFileId (id -> local x, y, z); null with @p problem
        /// when there is none or it is not trusted.
        public static Dictionary<string, double[]> Read(GameObject mapRoot, long mapFileId, out string problem)
        {
            problem = null;
            if (mapRoot == null) { problem = "no map root"; return null; }
            CastlemistCellRecord[] all = mapRoot.GetComponentsInChildren<CastlemistCellRecord>(true);
            List<CastlemistCellRecord> own = all.Where(r => SceneOwned(r.gameObject)).ToList();
            int inherited = all.Length - own.Count;
            if (own.Count == 0)
            {
                // A holder whose component is gone: almost always the record's script lost its GUID (the
                // Castlemist.Records folder copied into Assets without its .meta files), shown as a missing script.
                if (Holders(mapRoot).Any())
                {
                    problem = "a " + HolderName + " holder without its record (a missing script: was Castlemist/Records copied without its .meta files?)";
                    return null;
                }
                bool legacy = mapRoot.GetComponentsInChildren<Transform>(true).Any(t => t.name.StartsWith(CellRecordData.LegacyStampPrefix, StringComparison.Ordinal));
                problem = legacy ? "only a name stamp from before 2026-12-05, which is not trusted"
                        : inherited > 0 ? "only a record inherited from the prefab asset, which is not trusted"
                        : "a scene imported before 2026-12-05, or a record removed";
                return null;
            }
            if (own.Count > 1) { problem = own.Count + " records under the map root (a copied holder?)"; return null; }
            CastlemistCellRecord rec = own[0];
            if (rec.mapRoot != mapRoot) { problem = "the record belongs to another map root (copied or pasted)"; return null; }
            var data = new CellRecordData
            {
                Version = rec.version, MapFileId = rec.mapFileId, Count = rec.count, Ids = rec.ids, Placed = rec.placed, Digest = rec.digest,
            };
            Dictionary<string, double[]> cells = data.Validate(mapFileId, out problem);
            if (cells != null && inherited > 0) Debug.Log("CASTLEMIST cell record: " + inherited + " record(s) inherited from the prefab asset ignored");
            return cells;
        }

        // Scene-owned holders by name, with or without a readable record component.
        static List<GameObject> Holders(GameObject mapRoot)
        {
            return mapRoot.GetComponentsInChildren<Transform>(true)
                .Where(t => t.name == HolderName && SceneOwned(t.gameObject)).Select(t => t.gameObject).ToList();
        }

        /// Replaces @p mapRoot's record with @p cells (id -> local position the node is placed at). Scene-owned
        /// records, holders whose script is missing and legacy name stamps go; inherited ones cannot and are left (Read ignores them). Returns a
        /// report line; nothing is written when the cells cannot be recorded.
        public static string Write(GameObject mapRoot, long mapFileId, IList<KeyValuePair<string, double[]>> cells, string writer)
        {
            if (mapRoot == null) return "cell record: no map root";
            CellRecordData data = CellRecordData.Make(mapFileId, cells, out string problem);
            if (data == null) return "cell record: not written (" + problem + ")";
            foreach (CastlemistCellRecord r in mapRoot.GetComponentsInChildren<CastlemistCellRecord>(true).ToList())
                if (r != null && SceneOwned(r.gameObject)) Object.DestroyImmediate(r.gameObject);
            foreach (GameObject h in Holders(mapRoot)) if (h != null) Object.DestroyImmediate(h);   // missing-script holders
            foreach (Transform t in mapRoot.GetComponentsInChildren<Transform>(true)
                         .Where(t => t.name.StartsWith(CellRecordData.LegacyStampPrefix, StringComparison.Ordinal)).ToList())
                if (t != null && SceneOwned(t.gameObject)) Object.DestroyImmediate(t.gameObject);
            Transform st = mapRoot.transform.Find(WorldImporter.ImportSettingsName);
            if (st == null)
            {
                var g = new GameObject(WorldImporter.ImportSettingsName) { tag = "EditorOnly" };
                g.SetActive(false);
                g.transform.SetParent(mapRoot.transform, false);
                st = g.transform;
            }
            var holder = new GameObject(HolderName) { tag = "EditorOnly" };
            holder.transform.SetParent(st, false);
            CastlemistCellRecord c = holder.AddComponent<CastlemistCellRecord>();
            c.version = data.Version;
            c.mapFileId = data.MapFileId;
            c.mapRoot = mapRoot;
            c.count = data.Count;
            c.ids = data.Ids;
            c.placed = data.Placed;
            c.digest = data.Digest;
            c.written = DateTime.UtcNow.ToString("yyyy-MM-dd'T'HH:mm:ss'Z'", CultureInfo.InvariantCulture) + " " + writer;
            EditorUtility.SetDirty(c);
            return "cell record: " + data.Count + " cell(s) recorded";
        }
    }
}
