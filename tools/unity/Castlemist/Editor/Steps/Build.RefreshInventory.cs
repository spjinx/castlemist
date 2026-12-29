// castlemist: WorldImporter.Build, what Refresh Open World Scene In Place's steps would delete, overwrite, replace
// or edit, read before anything changes (2026-12-05, R15-1, R15-2). Each entry names the step, what it does to
// what, how many, and the first names; RefreshPlan.Summary puts it in the dialog and RefreshPlan.Lines in the Console
// and the import report. The step table says which steps Keep skips (RefreshPlan.Runs by RefreshScope).
//
// Kept cells are the Cell_ nodes the plan leaves in place; cells it deletes are counted whole in the cells part.
// Names here are the ones the steps themselves look for, so the inventory matches what they touch.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static partial class WorldImporter
    {
        /// Refresh Open World Scene In Place's steps in the order they run, with what each changes. A step not shown
        /// to stay out of the cells counts as CellContent, so Keep skips it.
        public static readonly KeyValuePair<string, RefreshScope>[] RefreshSteps =
        {
            new KeyValuePair<string, RefreshScope>("fbxSettings", RefreshScope.Assets),
            new KeyValuePair<string, RefreshScope>("materials", RefreshScope.Assets),
            new KeyValuePair<string, RefreshScope>("modelImport", RefreshScope.Assets),
            new KeyValuePair<string, RefreshScope>("prefabs", RefreshScope.Assets),
            new KeyValuePair<string, RefreshScope>("controllers", RefreshScope.Assets),
            new KeyValuePair<string, RefreshScope>("cells", RefreshScope.Cells),
            new KeyValuePair<string, RefreshScope>("instances", RefreshScope.CellContent),
            new KeyValuePair<string, RefreshScope>("foliage", RefreshScope.CellContent),
            new KeyValuePair<string, RefreshScope>("clouds", RefreshScope.MapWide),
            new KeyValuePair<string, RefreshScope>("cellColliders", RefreshScope.CellContent),
            new KeyValuePair<string, RefreshScope>("demolish", RefreshScope.CellContent),
            new KeyValuePair<string, RefreshScope>("water", RefreshScope.CellContent),          // turns the cells' water planes off
            new KeyValuePair<string, RefreshScope>("terrainHoles", RefreshScope.Holes),
            new KeyValuePair<string, RefreshScope>("holes", RefreshScope.Report),
            new KeyValuePair<string, RefreshScope>("waterReport", RefreshScope.Report),
            new KeyValuePair<string, RefreshScope>("doors", RefreshScope.CellContent),
            new KeyValuePair<string, RefreshScope>("propColliders", RefreshScope.CellContent),
            new KeyValuePair<string, RefreshScope>("collisionReport", RefreshScope.Report),
            new KeyValuePair<string, RefreshScope>("sounds", RefreshScope.CellContent),
            new KeyValuePair<string, RefreshScope>("lights", RefreshScope.CellContent),         // the instances' effect lights too
            new KeyValuePair<string, RefreshScope>("dayNight", RefreshScope.CellContent),       // looks through every renderer
            new KeyValuePair<string, RefreshScope>("layers", RefreshScope.CellContent),         // switches placed props on and off
            new KeyValuePair<string, RefreshScope>("realtimeLights", RefreshScope.CellContent), // converts every light, the instances' too
            new KeyValuePair<string, RefreshScope>("waypoints", RefreshScope.MapWide),
            new KeyValuePair<string, RefreshScope>("underwater", RefreshScope.MapWide),
            new KeyValuePair<string, RefreshScope>("staticSkinned", RefreshScope.Assets),       // its prefabs; its placements part only on Apply
            new KeyValuePair<string, RefreshScope>("propLooks", RefreshScope.CellContent),
            new KeyValuePair<string, RefreshScope>("propParts", RefreshScope.CellContent),
            new KeyValuePair<string, RefreshScope>("propColours", RefreshScope.CellContent),
            new KeyValuePair<string, RefreshScope>("occlusion", RefreshScope.CellContent),      // resets the static flags under the map root
            new KeyValuePair<string, RefreshScope>("cellRecord", RefreshScope.Cells),
        };

        public static RefreshScope ScopeOf(string step)
        {
            foreach (KeyValuePair<string, RefreshScope> s in RefreshSteps) if (s.Key == step) return s.Value;
            throw new ArgumentException("not a refresh step: " + step);
        }

        sealed partial class Build
        {
            static string PathOf(Transform t) { return AnimationUtility.CalculateTransformPath(t, null); }

            static int Objects(Transform t) { return t != null ? t.GetComponentsInChildren<Transform>(true).Length : 0; }

            /// Existing asset files under @p folder (recursively) matching @p pattern.
            static List<string> Files(string folder, string pattern)
            {
                if (!Directory.Exists(folder)) return new List<string>();
                return Directory.GetFiles(folder, pattern, SearchOption.AllDirectories).Select(f => f.Replace('\\', '/')).OrderBy(f => f, StringComparer.Ordinal).ToList();
            }

            string Rel(string path) { return path.StartsWith(root + "/", StringComparison.Ordinal) ? path.Substring(root.Length + 1) : path; }

            /// The plan's inventory of cell content, generated assets and map-wide objects (see the file comment).
            public void PlanInventory(GameObject mapRoot, RefreshPlan plan)
            {
                foreach (KeyValuePair<string, RefreshScope> s in RefreshSteps)
                    if (!RefreshPlan.Runs(RefreshChoice.KeepCellsAndHoles, s.Value)) plan.KeepSkips.Add(s.Key);
                PlanCellContent(mapRoot, plan);
                PlanAssets(plan);
                PlanMapWide(mapRoot, plan);
            }

            void PlanCellContent(GameObject mapRoot, RefreshPlan plan)
            {
                var kept = new List<KeyValuePair<WorldManifest.CellEntry, Transform>>();
                var byId = m.Cells.ToDictionary(c => c.Id, StringComparer.Ordinal);
                var keepIds = new HashSet<string>(plan.Topology.Keep, StringComparer.Ordinal);
                foreach (RefreshPlan.SceneCell s in plan.SceneCells)
                {
                    var go = s.Node as GameObject;
                    if (go == null || !keepIds.Contains(s.Id) || kept.Any(k => k.Key.Id == s.Id)) continue;   // the first node of an id is the kept one
                    kept.Add(new KeyValuePair<WorldManifest.CellEntry, Transform>(byId[s.Id], go.transform));
                }
                // foliage: each kept cell's Foliage node is deleted and built again from the bins.
                if (m.Foliage != null)
                {
                    var fol = kept.Select(k => k.Value.Find("Foliage")).Where(f => f != null).ToList();
                    plan.Add("foliage", RefreshScope.CellContent, "object(s) deleted and built again under the kept cells' Foliage (hand-placed ones too)",
                             fol.Sum(Objects), fol.Select(f => f.parent.name + "/Foliage (" + Objects(f) + ")"));
                }
                // cellColliders: Colliders, PropColliders and the prop colliders moved under props, rebuilt from the cell .fbx.
                var cols = new List<Transform>();
                foreach (KeyValuePair<WorldManifest.CellEntry, Transform> k in kept)
                {
                    if (k.Key.Fbx == null || !File.Exists(P(k.Key.Fbx))) continue;
                    foreach (Transform o in k.Value) if (o.name == "Colliders" || o.name == PropCollidersName) cols.Add(o);
                    cols.AddRange(k.Value.GetComponentsInChildren<Transform>(true).Where(t => t.name == Demolishables.ColliderName));
                }
                plan.Add("cellColliders", RefreshScope.CellContent, "collider object(s) deleted and built again in the kept cells (Colliders, PropColliders, prop colliders)",
                         cols.Sum(Objects), cols.Select(c => PathOf(c) + " (" + Objects(c) + ")"));
                var foreign = cols.SelectMany(c => c.GetComponentsInChildren<Transform>(true))
                    .Where(t => t.name != "Colliders" && t.name != PropCollidersName && t.name != Demolishables.ColliderName &&
                                !t.name.StartsWith("Collider_", StringComparison.Ordinal) && !t.name.StartsWith("PropCollider_", StringComparison.Ordinal))
                    .ToList();
                plan.Add("cellColliders", RefreshScope.CellContent, "of them not named by the importer (likely added by hand)", foreign.Count, foreign.Select(PathOf));
                // The steps that edit the placed instances of kept cells in place.
                var props = kept.Select(k => k.Value.Find("Props")).Where(p => p != null).ToList();
                var placed = props.SelectMany(p => p.Cast<Transform>()).ToList();
                var children = placed.SelectMany(p => p.GetComponentsInChildren<Transform>(true)).ToList();
                var lights = children.Where(t => t.name.StartsWith(GW2Lights.ModelLightPrefix, StringComparison.Ordinal)).ToList();
                plan.Add("lights", RefreshScope.CellContent, "effect light(s) under placed instances deleted and built again", lights.Count, lights.Select(PathOf));
                var made = children.Where(t => t.name == GW2Sounds.GroupName || t.name.StartsWith(GW2Sounds.BonePrefix, StringComparison.Ordinal) || t.name == ProximityDoors.TriggerName || t.name == Demolishables.ClickName).ToList();
                plan.Add("sounds, doors, demolish", RefreshScope.CellContent, "generated child object(s) under placed instances deleted and built again", made.Count, made.Select(PathOf));
                plan.Add("instances, demolish, doors, sounds, lights, layers, propLooks, propColours, occlusion, dayNight, realtimeLights", RefreshScope.CellContent,
                         "placed instance(s) in the kept cells edited in place (controllers, particle timing, components, materials, colours, static flags, on/off)",
                         placed.Count, props.Select(p => PathOf(p) + " (" + p.childCount + ")"));
                // Placement changes: RefreshInstances turns and scales again an instance whose prefab root is turned or scaled.
                var turned = new Dictionary<string, bool>();
                var replaced = new List<string>();
                var inst = new Dictionary<string, Transform>(StringComparer.Ordinal);
                foreach (Transform p in placed) if (!inst.ContainsKey(PathOf(p))) inst[PathOf(p)] = p;
                foreach (KeyValuePair<WorldManifest.CellEntry, Transform> k in kept)
                {
                    Transform pr = k.Value.Find("Props");
                    if (pr == null) continue;
                    foreach (WorldManifest.InstanceEntry i in k.Key.Instances)
                    {
                        if (i.Model < 0 || i.Model >= m.Models.Count) continue;
                        WorldManifest.ModelEntry e = m.Models[i.Model];
                        if (Skip(e)) continue;
                        Transform t = pr.Find(e.FileId + "_" + i.Prop);
                        if (t == null) continue;
                        if (!turned.TryGetValue(e.AssetId, out bool tr))
                        {
                            var asset = AssetDatabase.LoadAssetAtPath<GameObject>(root + "/Prefabs/" + e.AssetId + ".prefab");
                            turned[e.AssetId] = tr = asset != null && (asset.transform.localRotation != Quaternion.identity || asset.transform.localScale != Vector3.one);
                        }
                        if (tr) replaced.Add(PathOf(t));
                    }
                }
                plan.Add("instances", RefreshScope.CellContent, "placed instance(s) turned and scaled again to the export's placement (their prefab root is turned or scaled; a hand rotation or scale on them is lost)",
                         replaced.Count, replaced);
                // water: the kept cells' own water planes are switched off for the map's water plane.
                var cellWater = kept.Select(k => k.Value.Find("Water")).Where(w => w != null && w.gameObject.activeSelf).ToList();
                if (m.Water != null)
                    plan.Add("water", RefreshScope.CellContent, "cell water plane(s) switched off", cellWater.Count, cellWater.Select(PathOf));
            }

            /// Controllers' (model, clip) pairs, as Controllers makes them.
            SortedSet<string> ControllerPairs()
            {
                var pairs = new SortedSet<string>(StringComparer.Ordinal);
                foreach (WorldManifest.CellEntry c in m.Cells)
                    foreach (WorldManifest.InstanceEntry i in c.Instances)
                        if (i.Clip != null && i.Model >= 0 && i.Model < m.Models.Count && !Skip(m.Models[i.Model])) pairs.Add(i.Model + "\n" + i.Clip);
                return pairs;
            }

            void PlanAssets(RefreshPlan plan)
            {
                // materials: every model's .mat files are rebuilt in place; Materials/Shared files no material names go.
                var mats = new List<string>();
                foreach (WorldManifest.ModelEntry e in m.Models)
                    if (e.Ok && e.Materials != null && !Skip(e)) mats.AddRange(Files(root + "/Materials/" + e.AssetId, "*.mat"));
                var stems = SharedMaterialStems(root, m);
                var keep = new HashSet<string>(stems.Values, StringComparer.Ordinal);
                List<string> shared = Files(root + "/Materials/Shared", "*.mat");
                List<string> stale = m.Models.Any(e => e.Ok && e.Materials != null && e.MaterialKeys.Count > 0)
                    ? shared.Where(f => !keep.Contains(Path.GetFileNameWithoutExtension(f))).ToList() : new List<string>();
                mats.AddRange(shared.Except(stale));
                plan.Add("materials", RefreshScope.Assets, "material(s) rebuilt from the export in place (GUID kept; edits made to them are lost)", mats.Count, mats.Select(Rel));
                plan.Add("materials", RefreshScope.Assets, "Materials/Shared material(s) no material names any more deleted (cannot be kept: nothing builds them)", stale.Count, stale.Select(Rel));
                // prefabs: saved over the existing asset, so its GUID and the placed instances' links stay.
                var prefabPaths = m.Models.Where(e => e.Ok && !Skip(e) && e.Fbx != null && File.Exists(P(e.Fbx)))
                    .Select(e => root + "/Prefabs/" + e.AssetId + ".prefab").Where(File.Exists).ToList();
                plan.Add("prefabs", RefreshScope.Assets, "prefab(s) overwritten (GUID kept; edits made to the prefab assets are lost; placed instances follow)",
                         prefabPaths.Count, prefabPaths.Select(Rel));
                // controllers and their clips: rebuilt inside the existing asset (GUID kept).
                var ctl = new List<string>();
                var clips = new List<string>();
                foreach (string key in ControllerPairs())
                {
                    int model = int.Parse(key.Substring(0, key.IndexOf('\n')));
                    string clipName = key.Substring(key.IndexOf('\n') + 1);
                    WorldManifest.ModelEntry e = m.Models[model];
                    string path = root + "/Controllers/" + e.AssetId + "_" + Safe(clipName) + ".controller";
                    if (File.Exists(path)) ctl.Add(path);
                    foreach (string part in clipName.Split('+'))
                    {
                        string anim = root + "/Controllers/" + e.AssetId + "_" + Safe(part) + ".anim";
                        if (File.Exists(anim) && !clips.Contains(anim)) clips.Add(anim);
                    }
                }
                plan.Add("controllers", RefreshScope.Assets, "controller(s) rebuilt in place (GUID kept, so references stay; states, parameters and layers added by hand are lost)", ctl.Count, ctl.Select(Rel));
                plan.Add("controllers", RefreshScope.Assets, "clip(s) rebuilt in place (GUID kept; curves and events added by hand are lost)", clips.Count, clips.Select(Rel));
                // staticSkinned: the baked meshes of the clipless prefabs are deleted and created again.
                List<string> baked = Files(root + "/Meshes/Static", "*.asset").Where(f => !Path.GetFileName(f).StartsWith("_placements", StringComparison.Ordinal)).ToList();
                plan.Add("staticSkinned", RefreshScope.Assets, "baked mesh asset(s) deleted and created again (new GUID: Unity cannot re-bake into the old asset cheaply; only the prefabs it rebuilds use them)",
                         baked.Count, baked.Select(Rel));
                // Apply only: the demolish and door steps make their controllers anew, the doors cut the cell colliders again.
                List<string> made = Files(root + "/Controllers", "*_Demolish.controller").Concat(Files(root + "/Controllers", "*_Door.controller")).ToList();
                plan.Add("demolish, doors", RefreshScope.CellContent, "controller(s) deleted and created again (new GUID: their placed props are pointed at the new ones)", made.Count, made.Select(Rel));
                List<string> cut = Files(root + "/Meshes/Colliders", "*.asset");
                plan.Add("doors", RefreshScope.CellContent, "doorway collider mesh(es) deleted and created again (new GUID)", cut.Count, cut.Select(Rel));
                if (m.Water != null)
                {
                    List<string> water = Files(root + "/Materials/water", "*_gw2.mat").Concat(Files(root + "/Materials/water", "GW2_Water*.asset")).ToList();
                    plan.Add("water", RefreshScope.CellContent, "water asset(s) deleted (old per-cell materials) or deleted and created again (plane and surface meshes, new GUID)",
                             water.Count, water.Select(Rel));
                }
            }

            void PlanMapWide(GameObject mapRoot, RefreshPlan plan)
            {
                GameObject env = ImmersiveLighting.EnvRoot();
                var both = new List<Transform>();
                foreach (string n in new[] { GW2Clouds.GroupName, GW2SkyCards.GroupName, GW2Stars.GroupName, Waypoints.GroupName })
                {
                    Transform t = mapRoot.transform.Find(n);
                    if (t != null) both.Add(t);
                }
                if (env != null)
                    foreach (string n in new[] { Underwater.SwitchName })
                    {
                        Transform t = env.transform.Find(n);
                        if (t != null) both.Add(t);
                    }
                both.AddRange(Object.FindObjectsOfType<Transform>(true).Where(t => t.gameObject.scene == mapRoot.scene && t.name == Underwater.HazeName));
                plan.Add("clouds, waypoints, underwater", RefreshScope.MapWide, "map-wide object(s) deleted and built again (with everything under them)",
                         both.Count, both.Select(t => PathOf(t) + " (" + Objects(t) + ")"));
                var apply = new List<Transform>();
                foreach (string n in new[] { GW2Water.PlaneName, GW2Lights.MapLightsName, DayNight.Name, MapLayers.GroupName, Demolishables.StartAsPlayerName })
                {
                    Transform t = mapRoot.transform.Find(n);
                    if (t != null) apply.Add(t);
                }
                apply.AddRange(mapRoot.transform.Cast<Transform>().Where(t => t.name.StartsWith(GW2Water.SurfacePrefix, StringComparison.Ordinal)));
                if (env != null)
                    foreach (string n in new[] { FlickerName, GW2Realtime.StreamerName })
                    {
                        Transform t = env.transform.Find(n);
                        if (t != null) apply.Add(t);
                    }
                foreach (GameObject g in mapRoot.scene.GetRootGameObjects())
                    apply.AddRange(g.GetComponentsInChildren<Transform>(true).Where(t => t.name == Occlusion.AreasName));
                plan.Add("water, lights, dayNight, layers, demolish, realtimeLights, occlusion", RefreshScope.CellContent,
                         "map-wide object(s) deleted and built again (with everything under them)", apply.Count, apply.Select(t => PathOf(t) + " (" + Objects(t) + ")"));
            }
        }
    }
}
