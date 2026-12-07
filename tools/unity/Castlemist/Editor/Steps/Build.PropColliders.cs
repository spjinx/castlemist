// castlemist: WorldImporter.Build, the "propColliders" step (exhaustive-importer WP09 step 5, 2026-11-20). The exporter splits a
// prop's own collision out of the cell (PropColliders/PropCollider_<prop>). Left there, hiding the prop does not hide its
// collision: a festival layer switched off (GW2MapLayer.SetActive on the instance) left invisible walls. This moves the
// collider of every prop that can be hidden or moved under the prop itself, as "GW2 Prop Collider" (Demolishables' name and
// place for its own), so it goes with the prop:
//   * props on a map layer (manifest instances[].layers), the layer toggles' objects;
//   * props with an Animator or Animation (their root may move; their collision is still the export's rest pose).
// Doors (a GW2 Door Trigger child) keep theirs where they are (their own open/close logic; counted). Door cuts are unaffected: they
// cut only the cells' map collision (Colliders), never PropColliders. Idempotent: a refresh rebuilds PropColliders and
// destroys moved ones first (RefreshCellColliders).
using UnityEngine;

namespace Castlemist
{
    public static partial class WorldImporter
    {
        sealed partial class Build
        {
            public void PropColliders(GameObject mapRoot)
            {
                if (mapRoot == null) return;
                int layered = 0, animated = 0, doors = 0, missing = 0;
                foreach (WorldManifest.CellEntry c in m.Cells)
                {
                    Transform cell = mapRoot.transform.Find("Cell_" + c.Id);
                    Transform props = cell != null ? cell.Find("Props") : null;
                    Transform own = cell != null ? cell.Find(PropCollidersName) : null;
                    if (props == null || own == null) continue;
                    foreach (WorldManifest.InstanceEntry i in c.Instances)
                    {
                        if (i.Model < 0 || i.Model >= m.Models.Count) continue;
                        Transform col = own.Find("PropCollider_" + i.Prop);
                        if (col == null) continue;
                        Transform inst = props.Find(m.Models[i.Model].FileId + "_" + i.Prop);
                        if (inst == null) { ++missing; continue; }
                        bool onLayer = i.Layers != null && i.Layers.Length > 0;
                        bool moves = inst.GetComponentInChildren<Animator>(true) != null || inst.GetComponentInChildren<Animation>(true) != null;
                        if (!onLayer && !moves) continue;
                        if (inst.Find(ProximityDoors.TriggerName) != null) { ++doors; continue; }
                        Transform old = inst.Find(Demolishables.ColliderName);
                        if (old != null && old != col) UnityEngine.Object.DestroyImmediate(old.gameObject);
                        col.SetParent(inst, true);
                        col.name = Demolishables.ColliderName;
                        if (onLayer) ++layered; else ++animated;
                    }
                }
                sum.report.Section("collision").Add("prop colliders moved under their prop: " + layered + " on map layers, " + animated +
                    " animated" + (doors > 0 ? "; " + doors + " door(s) kept in PropColliders" : "") +
                    (missing > 0 ? "; " + missing + " collider(s) whose prop instance is missing" : ""));
            }
        }
    }
}
