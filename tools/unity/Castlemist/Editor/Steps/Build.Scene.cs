// castlemist: WorldImporter.Build, the "Scene" step(s), moved here unchanged from WorldImporter.cs
// (exhaustive-importer WP03, 2026-11-19: one file per import step; Build is a partial class).
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditor.Animations;
using UnityEditor.SceneManagement;
using UnityEngine;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static partial class WorldImporter
    {
        sealed partial class Build
        {
            // Step 6-7.
            public void Scene(float unityScale)
            {
                mapRoot = new GameObject("GW2_" + m.MapFileId);
                mapRoot.transform.localScale = Vector3.one * unityScale;
                int skipped = 0, skippedByOption = 0;
                HashSet<long> skip = opts.SkipModelIds();
                foreach (WorldManifest.CellEntry c in m.Cells)
                {
                    Transform cell = BuildCell(c, mapRoot.transform, unityScale, skip, ref skipped, ref skippedByOption);
                    if (foliage != null) foliage.PlaceCell(c, cell);
                }
                if (foliage != null) foliage.Finish();
                if (skipped > 0) sum.warnings.Add("instances: " + skipped + " skipped (their model has no prefab)");
                if (skippedByOption > 0) sum.warnings.Add("instances: " + skippedByOption + " not placed (Skip models: " + opts.skipModels + ")");
            }

            /// One cell of Scene: its node Cell_<id> under @p parent at the cell's origin, its terrain, water and
            /// colliders (CellContent) and its placed instances; not its foliage (the caller's).
            Transform BuildCell(WorldManifest.CellEntry c, Transform parent, float unityScale, HashSet<long> skip, ref int skipped, ref int skippedByOption)
            {
                {
                    Vector3 origin = V(m.MapToUnity(c.Origin));
                    Transform cell = Child(parent, "Cell_" + c.Id);
                    cell.localPosition = origin;
                    sum.cells++;
                    CellContent(c, cell, origin);

                    Transform props = Child(cell, "Props");
                    foreach (WorldManifest.InstanceEntry i in c.Instances)
                    {
                        GameObject prefab;
                        if (i.Model < 0 || i.Model >= m.Models.Count || !prefabs.TryGetValue(i.Model, out prefab)) { ++skipped; continue; }
                        WorldManifest.ModelEntry e = m.Models[i.Model];
                        if (skip.Contains(e.FileId)) { ++skippedByOption; continue; }
                        var go = (GameObject)PrefabUtility.InstantiatePrefab(prefab, props);
                        go.name = e.FileId + "_" + i.Prop;
                        go.transform.localPosition = V(i.T);
                        Place(go, prefab, new Quaternion((float)i.R[0], (float)i.R[1], (float)i.R[2], (float)i.R[3]), (float)i.S);
                        // Task 15b: OVERRIDE_LOD placements get their own heights on the instance.
                        if (LodGroups.Placed(go, i.Lod)) sum.lodOverrides++;
                        RuntimeAnimatorController ac;
                        if (i.Clip != null && controllers.TryGetValue(i.Model + "\n" + i.Clip, out ac))
                        {
                            Animator an = go.GetComponent<Animator>();
                            if (an == null) an = go.AddComponent<Animator>();
                            an.runtimeAnimatorController = ac;
                            an.cullingMode = AnimatorCullingMode.CullCompletely;   // 2026-10-26: off screen nothing runs (doors / demolishables set their own)
                            foreach (Transform t in go.GetComponentsInChildren<Transform>(true))
                                GameObjectUtility.SetStaticEditorFlags(t.gameObject, 0);
                            FitSkinnedBounds(go, ac);
                        }
                        // 2026-10-22: its particle systems timed to its clip, at its scale (ParticleEffects.Fit).
                        if (e.Materials != null)
                        {
                            string sidecar = ParticleEffects.SidecarFor(Path.GetDirectoryName(P(e.Materials)).Replace('\\', '/'), e.AssetId);
                            if (sidecar != null) ParticleEffects.Fit(go, sidecar, i.Clip, unityScale);
                        }
                        sum.instances++;
                    }
                    return cell;
                }
            }

            /// R13-4: the open scene's Cell_<id> nodes under @p mapRoot against this manifest's cells (CellTopology),
            /// read before the refresh changes anything.
            /// 2026-12-05 (R15): the plan tells hand edits from the export's changes with the scene's record of its
            /// last build (CellRecords), with the move tolerance in scene metres (RefreshPlan.ToleranceMetres at the
            /// map root's scale), and inventories everything the refresh would delete, overwrite or replace
            /// (PlanInventory: cell content, generated assets, map-wide objects; PlanHoles: terrain holes per
            /// TerrainData), so RefreshOpenScene can ask before it changes anything and then execute exactly this plan.
            public RefreshPlan CellPlan(GameObject mapRoot, float unityScale)
            {
                Dictionary<string, double[]> record = CellRecords.Read(mapRoot, m.MapFileId, out string problem);
                double tol = RefreshPlan.LocalTolerance(unityScale);
                string tolText = (RefreshPlan.ToleranceMetres * 100).ToString("0.##", System.Globalization.CultureInfo.InvariantCulture) +
                                 " cm in the scene = " + tol.ToString("0.####", System.Globalization.CultureInfo.InvariantCulture) +
                                 " map root unit(s) at its scale " + unityScale.ToString("0.#####", System.Globalization.CultureInfo.InvariantCulture);
                RefreshPlan plan = RefreshPlan.ForCells(SceneCells(mapRoot), ManifestCells(), record, problem, tol, tolText);
                PlanInventory(mapRoot, plan);
                PlanHoles(mapRoot, plan);
                return plan;
            }

            /// The map root's Cell_<id> children in order, with their nodes and subtree sizes.
            static List<RefreshPlan.SceneCell> SceneCells(GameObject mapRoot)
            {
                var scene = new List<RefreshPlan.SceneCell>();
                foreach (Transform t in mapRoot.transform)
                    if (t.name.StartsWith("Cell_", StringComparison.Ordinal))
                        scene.Add(new RefreshPlan.SceneCell
                        {
                            Id = t.name.Substring(5), Pos = new double[] { t.localPosition.x, t.localPosition.y, t.localPosition.z },
                            Node = t.gameObject, Objects = t.GetComponentsInChildren<Transform>(true).Length,
                        });
                return scene;
            }

            /// Whether @p mapRoot's Cell_ nodes are still the ones @p plan was made from (the same objects, names and
            /// positions, in order); @p why says what changed.
            public static bool SameCells(GameObject mapRoot, RefreshPlan plan, out string why)
            {
                why = null;
                if (mapRoot == null) { why = "the map root is gone"; return false; }
                List<RefreshPlan.SceneCell> now = SceneCells(mapRoot);
                if (now.Count != plan.SceneCells.Count) { why = "the scene has " + now.Count + " Cell_ node(s), the plan " + plan.SceneCells.Count; return false; }
                for (int i = 0; i < now.Count; ++i)
                {
                    RefreshPlan.SceneCell a = now[i], b = plan.SceneCells[i];
                    if (!ReferenceEquals(a.Node, b.Node) || a.Id != b.Id) { why = "Cell_" + a.Id + " is not the node the plan saw"; return false; }
                    for (int k = 0; k < 3; ++k)
                        if (a.Pos[k] != b.Pos[k]) { why = "Cell_" + a.Id + " moved after the plan"; return false; }
                }
                return true;
            }

            /// The manifest's cells as (id, the local position Scene gives them under the map root).
            public List<KeyValuePair<string, double[]>> ManifestCells()
            {
                var want = new List<KeyValuePair<string, double[]>>();
                foreach (WorldManifest.CellEntry c in m.Cells)
                {
                    Vector3 o = V(m.MapToUnity(c.Origin));
                    want.Add(new KeyValuePair<string, double[]>(c.Id, new double[] { o.x, o.y, o.z }));
                }
                return want;
            }

            /// R13-4, RefreshOpenScene after the prefabs: makes the scene's cells the manifest's. Removed and
            /// moved cells' nodes go, with everything under them (hand edits there too); added and moved ones
            /// are built as Scene builds them (terrain, water, colliders, instances), their foliage left to
            /// RefreshFoliage, which runs after. Kept cells are not touched here.
            /// 2026-12-05 (R15-3): it runs only on Apply, and executes @p plan as planned: it deletes exactly the
            /// planned nodes and builds exactly the planned cells, after checking the Cell_ nodes are still the ones
            /// the plan saw (SameCells); if not, it changes nothing and returns false (the record is not written).
            public bool ReconcileCells(GameObject mapRoot, RefreshPlan plan, float unityScale)
            {
                List<string> lines = sum.report.Section("cells");
                CellTopology topo = plan.Topology;
                lines.Add(topo.Describe());
                if (!SameCells(mapRoot, plan, out string why))
                {
                    string msg = "cells: the scene's cells changed after the plan (" + why + "): nothing deleted or built; refresh again";
                    lines.Add(msg);
                    sum.errors.Add(msg);
                    return false;
                }
                if (!topo.Changed) return true;
                sum.warnings.Add("refresh: the export's cells changed: " + topo.Describe() + "; hand edits under the removed or rebuilt cells are gone");
                // Unity Terrain mode as RefreshFoliage decides it: no Terrain left in the scene -> mesh terrain.
                bool hasTerrain = Object.FindObjectsOfType<Terrain>(true).Any(t => t.gameObject.scene == mapRoot.scene &&
                    (t.transform.root.name == "GW2_" + m.MapFileId + "_Terrain" || t.transform.IsChildOf(mapRoot.transform)));
                if (!hasTerrain) opts.terrain = TerrainMode.Mesh;
                else if (m.UnityTerrain != null) opts.terrain = TerrainMode.UnityTerrain;
                int removed = 0;
                foreach (RefreshPlan.CellItem c in plan.DeleteCells)
                {
                    var g = c.Node as GameObject;
                    if (g == null) continue;
                    Object.DestroyImmediate(g);
                    ++removed;
                }
                int skipped = 0, skippedByOption = 0, built = 0;
                HashSet<long> skip = opts.SkipModelIds();
                var build = new HashSet<string>(topo.Add.Concat(topo.Moved), StringComparer.Ordinal);
                foreach (WorldManifest.CellEntry c in m.Cells)
                {
                    if (!build.Contains(c.Id)) continue;
                    BuildCell(c, mapRoot.transform, unityScale, skip, ref skipped, ref skippedByOption);
                    ++built;
                }
                lines.Add("removed " + removed + " node(s), built " + built + " cell(s)" + (removed > 0 ? "; Cell Proxies made before the refresh need making again" : ""));
                if (skipped > 0) sum.warnings.Add("instances: " + skipped + " skipped (their model has no prefab)");
                if (skippedByOption > 0) sum.warnings.Add("instances: " + skippedByOption + " not placed (Skip models: " + opts.skipModels + ")");
                return true;
            }

            /// RefreshOpenScene, after the instances: each Cell_<id>/Foliage is built again from the
            /// bins (the importer's own node, so it is replaced). Mesh mode when the scene holds no
            /// Terrain (deleted, or a Mesh import), so no record is left to a missing detail layer;
            /// with a Terrain, its details and trees stay as they are and the rest becomes patches.
            public void RefreshFoliage(GameObject mapRoot)
            {
                if (m.Foliage == null) return;
                if (mapRoot.GetComponentsInChildren<Terrain>(true).Length == 0) opts.terrain = TerrainMode.Mesh;
                else if (m.UnityTerrain != null) opts.terrain = TerrainMode.UnityTerrain;
                foliage = new FoliageImporter(root, m, sum, prefabs, opts);
                foliage.Prefabs();
                foreach (WorldManifest.CellEntry c in m.Cells)
                {
                    Transform cell = mapRoot.transform.Find("Cell_" + c.Id);
                    if (cell == null) continue;
                    Transform old = cell.Find("Foliage");
                    if (old != null) UnityEngine.Object.DestroyImmediate(old.gameObject);
                    foliage.PlaceCell(c, cell);
                }
                foliage.Finish();
            }

            /// RefreshOpenScene's last step: every placed instance under @p mapRoot (named
            /// "<fileId>_<prop>" by Scene) gets its clip's controller and particle timing again.
            public void RefreshInstances(GameObject mapRoot, float unityScale)
            {
                var byName = new Dictionary<string, KeyValuePair<int, WorldManifest.InstanceEntry>>(StringComparer.Ordinal);
                foreach (WorldManifest.CellEntry c in m.Cells)
                    foreach (WorldManifest.InstanceEntry i in c.Instances)
                        if (i.Model >= 0 && i.Model < m.Models.Count)
                            byName[m.Models[i.Model].FileId + "_" + i.Prop] = new KeyValuePair<int, WorldManifest.InstanceEntry>(i.Model, i);
                int done = 0;
                foreach (Transform t in mapRoot.GetComponentsInChildren<Transform>(true))
                {
                    KeyValuePair<int, WorldManifest.InstanceEntry> hit;
                    if (t.parent == null || t.parent.name != "Props" || !byName.TryGetValue(t.name, out hit)) continue;
                    WorldManifest.InstanceEntry i = hit.Value;
                    WorldManifest.ModelEntry e = m.Models[hit.Key];
                    if (Skip(e)) continue;
                    // Place() for a model whose prefab root is turned or scaled (only then: other
                    // instances keep any hand edit).
                    GameObject prefab;
                    if (prefabs.TryGetValue(hit.Key, out prefab) &&
                        (prefab.transform.localRotation != Quaternion.identity || prefab.transform.localScale != Vector3.one))
                        Place(t.gameObject, prefab, new Quaternion((float)i.R[0], (float)i.R[1], (float)i.R[2], (float)i.R[3]), (float)i.S);
                    RuntimeAnimatorController ac;
                    if (i.Clip != null && controllers.TryGetValue(hit.Key + "\n" + i.Clip, out ac))
                    {
                        Animator an = t.GetComponent<Animator>();
                        if (an == null) an = t.gameObject.AddComponent<Animator>();
                        an.runtimeAnimatorController = ac;
                        foreach (Transform c in t.GetComponentsInChildren<Transform>(true))
                            GameObjectUtility.SetStaticEditorFlags(c.gameObject, 0);
                        FitSkinnedBounds(t.gameObject, ac);
                    }
                    if (e.Materials != null)
                    {
                        string sidecar = ParticleEffects.SidecarFor(Path.GetDirectoryName(P(e.Materials)).Replace('\\', '/'), e.AssetId);
                        if (sidecar != null) ParticleEffects.Fit(t.gameObject, sidecar, i.Clip, unityScale);
                    }
                    ++done;
                }
                sum.warnings.Add("refresh: " + done + " placed instance(s) given their controllers and particle timing");
            }

            /// Turns cell node @p t into a MeshCollider named @p n under @p parent (its renderer dropped).
            static void MakeCollider(Transform t, Transform parent, string n, bool isRoot, StaticEditorFlags flags)
            {
                if (isRoot) { var keep = t.localPosition; t.SetParent(parent, false); t.localPosition = keep; }
                else t.SetParent(parent, true);
                t.name = n;
                var mf = t.GetComponent<MeshFilter>();
                var mr = t.GetComponent<MeshRenderer>();
                Mesh mesh = mf.sharedMesh;
                if (mr != null) Object.DestroyImmediate(mr);
                Object.DestroyImmediate(mf);
                var mc = t.gameObject.AddComponent<MeshCollider>();
                mc.convex = false;
                mc.sharedMesh = mesh;
                GameObjectUtility.SetStaticEditorFlags(t.gameObject, flags);
            }

            /// RefreshOpenScene (2026-10-25): every cell's Colliders and PropColliders built again from
            /// its .fbx (an export that split props' collision out), the rest of the cell untouched. A
            /// prop collider Demolishables had moved under its prop is replaced too.
            /// 2026-12-05 (R15-1): the colliders go where the cell's content was built: @p origins (RefreshPlan.PlacedOrigins:
            /// a kept cell's last placement, a rebuilt one's export origin), not this export's origin, so they never
            /// shift against the terrain and props of a cell the refresh left in place.
            public void RefreshCellColliders(GameObject mapRoot, Dictionary<string, double[]> origins)
            {
                int cellsDone = 0;
                foreach (WorldManifest.CellEntry c in m.Cells)
                {
                    Transform cell = mapRoot.transform.Find("Cell_" + c.Id);
                    if (cell == null || c.Fbx == null || !File.Exists(P(c.Fbx))) continue;
                    var asset = AssetDatabase.LoadAssetAtPath<GameObject>(P(c.Fbx));
                    if (asset == null) continue;
                    for (int k = cell.childCount - 1; k >= 0; --k)
                    {
                        Transform o = cell.GetChild(k);
                        if (o.name == "Colliders" || o.name == PropCollidersName) Object.DestroyImmediate(o.gameObject);
                    }
                    foreach (Transform t in cell.GetComponentsInChildren<Transform>(true).ToArray())
                        if (t != null && t.name == Demolishables.ColliderName) Object.DestroyImmediate(t.gameObject);
                    Vector3 origin = origins != null && origins.TryGetValue(c.Id, out double[] placed) ? V(placed) : V(m.MapToUnity(c.Origin));
                    var tmp = (GameObject)Object.Instantiate(asset);
                    tmp.transform.SetParent(cell, false);
                    tmp.transform.localPosition = -origin;  // absolute map-space vertices, as CellContent
                    Transform colliders = null;
                    int parts = 0;
                    bool keepRoot = false;
                    foreach (Transform t in tmp.GetComponentsInChildren<Transform>(true).ToArray())
                    {
                        var mf = t.GetComponent<MeshFilter>();
                        if (mf == null || mf.sharedMesh == null) continue;
                        bool isRoot = t == tmp.transform;
                        string n = BaseName(isRoot ? mf.sharedMesh.name : t.name);
                        if (n.StartsWith("Collider_", StringComparison.Ordinal))
                        {
                            if (colliders == null) colliders = Child(cell, "Colliders");
                            MakeCollider(t, colliders, n, isRoot, StaticFlags);
                            keepRoot |= isRoot;
                            ++parts;
                        }
                        else if (n.StartsWith("PropCollider_", StringComparison.Ordinal))
                        {
                            MakeCollider(t, FindOrChild(cell, PropCollidersName), n, isRoot, 0);
                            keepRoot |= isRoot;
                        }
                    }
                    if (!keepRoot) Object.DestroyImmediate(tmp);
                    else
                        for (int k = tmp.transform.childCount - 1; k >= 0; --k)  // leftover nodes of a single-mesh file
                            Object.DestroyImmediate(tmp.transform.GetChild(k).gameObject);
                    if (parts != c.ColliderParts) sum.warnings.Add("cell " + c.Id + ": " + parts + " collider parts, manifest says " + c.ColliderParts);
                    ++cellsDone;
                }
                sum.warnings.Add("refresh: " + cellsDone + " cell(s) given their colliders again");
            }

            void CellContent(WorldManifest.CellEntry c, Transform cell, Vector3 origin)
            {
                string what = "cell " + c.Id;
                if (c.Fbx == null)
                {
                    if (c.Glb != null) sum.warnings.Add(what + ": no .fbx (run gw2dat_cli world-fbx --dir <folder>, or castlemist_world.py --to-fbx <folder>): no terrain, water or colliders");
                    return;
                }
                if (!Exists(c.Fbx, what + " fbx")) return;
                var asset = AssetDatabase.LoadAssetAtPath<GameObject>(P(c.Fbx));
                if (asset == null) { sum.errors.Add(P(c.Fbx) + ": no GameObject"); return; }
                var tmp = (GameObject)Object.Instantiate(asset);
                tmp.transform.SetParent(cell, false);
                tmp.transform.localPosition = -origin;  // absolute map-space vertices
                Transform colliders = null;
                int parts = 0;
                bool terrain = false, water = false;
                bool keepRoot = false;
                foreach (Transform t in tmp.GetComponentsInChildren<Transform>(true).ToArray())
                {
                    if (t == null) continue;  // under a node destroyed above (Terrain mode)
                    var mf = t.GetComponent<MeshFilter>();
                    var mr = t.GetComponent<MeshRenderer>();
                    if (mf == null || mf.sharedMesh == null) continue;
                    // An .fbx with a single mesh imports as one object named after
                    // the file (a cell with terrain only): its role is the mesh's name.
                    bool isRoot = t == tmp.transform;
                    string n = BaseName(isRoot ? mf.sharedMesh.name : t.name);
                    if (isRoot) keepRoot = true;
                    if (n == "Terrain" && UnityTerrainMode)
                    {
                        // Unity Terrain mode: the tile replaces the mesh terrain (and its MeshCollider).
                        if (isRoot) { Object.DestroyImmediate(mr); Object.DestroyImmediate(mf); keepRoot = false; }
                        else Object.DestroyImmediate(t.gameObject);
                        terrain = true;
                        continue;
                    }
                    if (n == "Terrain")
                    {
                        if (!isRoot) t.SetParent(cell, true);
                        t.name = "Terrain";
                        Material mat;
                        if (mr != null && terrainMats.TryGetValue(c.Id, out mat)) mr.sharedMaterial = mat;
                        var mc = t.gameObject.AddComponent<MeshCollider>();
                        mc.sharedMesh = mf.sharedMesh;
                        GameObjectUtility.SetStaticEditorFlags(t.gameObject, StaticFlags);
                        terrain = true;
                        sum.terrainColliders++;
                    }
                    else if (n == "Water")
                    {
                        if (!isRoot) t.SetParent(cell, true);
                        t.name = "Water";
                        Material mat;
                        if (mr != null && waterMats.TryGetValue(c.Id, out mat)) mr.sharedMaterial = mat;
                        water = true;
                        sum.water++;
                    }
                    else if (n.StartsWith("Decal_", StringComparison.Ordinal))
                    {
                        if (!PlaceDecal(c, cell, t, n, mr, isRoot) && isRoot) keepRoot = false;
                    }
                    else if (n.StartsWith("Collider_", StringComparison.Ordinal))
                    {
                        if (colliders == null) colliders = Child(cell, "Colliders");
                        MakeCollider(t, colliders, n, isRoot, StaticFlags);
                        ++parts;
                    }
                    else if (n.StartsWith("PropCollider_", StringComparison.Ordinal))
                    {
                        // 2026-10-25: a demolishable prop's own collision; Demolishables moves it under the prop
                        MakeCollider(t, FindOrChild(cell, PropCollidersName), n, isRoot, 0);
                    }
                }
                if (!keepRoot) Object.DestroyImmediate(tmp);
                else
                    for (int k = tmp.transform.childCount - 1; k >= 0; --k)  // leftover nodes of a single-mesh file
                        Object.DestroyImmediate(tmp.transform.GetChild(k).gameObject);
                if (c.HasTerrain && !terrain) sum.warnings.Add(what + ": no Terrain node in " + P(c.Fbx));
                if (c.WaterTexture != null && !water) sum.warnings.Add(what + ": no Water node in " + P(c.Fbx));
                if (parts != c.ColliderParts) sum.warnings.Add(what + ": " + parts + " collider parts, manifest says " + c.ColliderParts);
                if (parts > 0) sum.colliders++;
                sum.colliderParts += parts;
            }
        }
    }
}
