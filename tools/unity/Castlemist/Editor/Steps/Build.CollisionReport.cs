// castlemist: WorldImporter.Build, the "collisionReport" step (exhaustive-importer WP09, 2026-11-20). Collision was built
// with only a per-cell warning on a part-count mismatch. This counts, from the scene as built: cells with map collision and
// their parts against the manifest, mesh-collider triangles, and the props' own colliders (the exporter's PropCollider_<prop>
// split): attached under their prop (Demolishables moves a demolishable's there, as "GW2 Prop Collider") or left in the
// cell's PropColliders, where hiding the prop (a layer toggle, a demolish) does not hide its collision. Report only: moving
// more of them is WP09's UNPROVEN step (MapLayers' behaviour first).
using System.Collections.Generic;
using System.Linq;
using UnityEngine;

namespace Castlemist
{
    public static partial class WorldImporter
    {
        sealed partial class Build
        {
            public void CollisionReport(GameObject mapRoot)
            {
                List<string> lines = sum.report.Section("collision");
                if (mapRoot == null) { lines.Add("no map root"); return; }
                int cells = 0, withCol = 0, parts = 0, want = 0, mismatch = 0, attached = 0, inCell = 0;
                long tris = 0;
                foreach (WorldManifest.CellEntry c in m.Cells)
                {
                    Transform cell = mapRoot.transform.Find("Cell_" + c.Id);
                    if (cell == null) continue;
                    ++cells;
                    want += c.ColliderParts;
                    Transform col = cell.Find("Colliders");
                    MeshCollider[] mcs = col != null ? col.GetComponentsInChildren<MeshCollider>(true) : new MeshCollider[0];
                    if (mcs.Length > 0) ++withCol;
                    parts += mcs.Length;
                    if (mcs.Length != c.ColliderParts) ++mismatch;
                    foreach (MeshCollider mc in mcs)
                        if (mc.sharedMesh != null)
                            for (int sm = 0; sm < mc.sharedMesh.subMeshCount; ++sm) tris += (long)mc.sharedMesh.GetIndexCount(sm) / 3;
                    Transform pc = cell.Find(PropCollidersName);
                    if (pc != null) inCell += pc.GetComponentsInChildren<Collider>(true).Length;
                    attached += cell.GetComponentsInChildren<Transform>(true).Count(t => t.name == Demolishables.ColliderName);
                }
                lines.Add("map collision: " + withCol + " of " + cells + " cell(s), " + parts + " part(s) (manifest " + want + ")" +
                          (mismatch > 0 ? ", " + mismatch + " cell(s) off the manifest's count" : "") + ", " + tris + " triangle(s)");
                lines.Add("prop colliders: " + attached + " under their prop, " + inCell + " left in the cells' " + PropCollidersName +
                          " (these stay solid when the prop is hidden)");
                if (m.Cells.Count > 0 && withCol == 0) sum.warnings.Add("collision: no cell has map collision");
            }
        }
    }
}
