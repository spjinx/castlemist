// castlemist world export: the Unity world importer.
//
// Spec docs/superpowers/specs/2026-10-15-world-export-design.md, D6 "Unity"
// steps 1-10 and "Unity mapping". Menu Castlemist > Import World... picks an
// export folder that has been copied under Assets/. Batchmode:
// BatchEntry.ImportWorld.
//
// What it builds, all under <folder>/ (re-import updates in place: .mat,
// .prefab and .controller assets keep their GUIDs; the scene is rebuilt, and a
// scene changed since the last import is first copied to GW2_<id>.prev.unity,
// SafeFiles.PreserveEdited, T06-F01):
//   Materials/Shared/<fileId>_<name>.mat  one per material key (Task 15d: sharedMaterials; every model's
//                                    slots of that key, LOD renderers included, remap to it), built
//                                    from and named after the key's first used materials.json entry
//                                    (its model's fileId and the entry's fileName; SharedMaterialStems);
//                                    a slot the manifest gives another dark decal or uvScroll gets its
//                                    own .mat, named after its own first entry. Shared .mat files no
//                                    variant names (an earlier import's) are deleted
//   Materials/<fileId>/<Mat>.mat     from models/<fileId>/materials.json, for an export without keys
//   Materials/terrain/<id>.mat       Poiyomi Opaque, _MainTex = cells/<id>_albedo.png
//   Materials/water/<id>.mat         Poiyomi Fade, _MainTex = cells/<id>_water.png
//   Materials/Skybox.mat             Skybox/Panoramic from sky.equirect
//   Prefabs/<fileId>.prefab          a variant of models/<fileId>/<fileId>.fbx, materials
//                                    remapped with ModelImporter.AddRemap
//   Controllers/<fileId>_<clip>.controller   one looping state, per (model, clip) used
//                                    with a LODGroup LOD0..LODn when models[].lods.levels > 1
//                                    (Task 15b, LodGroups / ModelLods: heights from the switch distances)
//   Prefabs/Foliage/<fileId>.prefab  the model prefab + a LODGroup culled at fadeFar: LOD0 only,
//                                    or the model's levels (FoliageImporter)
//   GW2_<fileId>.unity               the scene:
//     GW2_<fileId>    localScale = unityScale (the only scale; ruling W7)
//       Cell_<id>     localPosition = frame.toUnity * cell.origin
//         Terrain     MeshRenderer + MeshCollider
//         Water       MeshRenderer
//         Colliders/Collider_k   MeshCollider only (no renderer)
//         Props/<fileId>_<prop>  prefab instance, unity.t / r / s as given;
//                                Animator + controller when the instance has a clip;
//                                instances[].lod: its own LODGroup heights (Task 15b)
//         Foliage/Trees/<fileId>_<placement>  tree prefab instance per foliage tree
//                                record (FoliageImporter; world-foliage spec D8)
//         Foliage/Patches/<fileId>_<k>  type 1-2 records combined (FoliagePatches)
//       Sun           Directional Light (light.sun raw), ambient Flat
//       Spawn         at spawn.unity (when present)
//     GW2_<fileId>_Environment   SceneSetup (2026-10-22), unscaled: the post-processing
//                    volume and camera, a light volume and a reflection probe per cell,
//                    the OcclusionArea; fog / ambient in RenderSettings; the profile
//                    GW2_<fileId>_PostProcess.asset and GW2_<fileId>_Lighting.lighting
//       FrameProbe    probe.fbx at frameProbe.unity, checked by FrameProbe, then disabled
//     GW2_<fileId>_Terrain   Unity Terrain mode only (TerrainBuilder): the tiles, with
//                    the terrain frame check; the cells' mesh terrain and its
//                    MeshCollider are then not instantiated (the .fbx keeps them)
// Options (world-foliage D8, D9; ImportOptions): Terrain Mesh / Unity Terrain,
// Foliage Off / Collider trees / Trees / All, Density 0..1, Distance x0.1..2
// (on top of the manifest's fadeQualityScale, ruling S5), and the Quest preset
// (Mesh, Collider trees, Distance 0.5). No wind sway is added (D10).
// The importer does no frame maths beyond frame.toUnity on the cell origin.
// Cell .fbx files hold absolute map-space vertices (castlemist_world.py
// --to-fbx bakes every node transform), so their content is placed at
// -origin inside the cell.
// Static flags (BatchingStatic | OccluderStatic | OccludeeStatic) go on
// terrain, colliders and the prop prefabs (with Occlusion on, per renderer:
// SceneSetup.StaticFlagsFor); an animated instance has them
// cleared (a moving object must not be static). Prop materials get
// enableInstancing. Which of static batching and GPU instancing wins in
// VRChat is UNPROVEN (spec D2): CHECKLIST.md reads the Frame Debugger.
// Never locks Poiyomi materials, never adds a VRChat scene descriptor.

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
        // 2026-11-10 (the user: "turn off batching statics and turn on gpu instancing"): no BatchingStatic: GPU
        // instancing instead (every castlemist material is instanced; static batching's combined copies bloat the upload).
        public const StaticEditorFlags StaticFlags = StaticEditorFlags.OccluderStatic | StaticEditorFlags.OccludeeStatic;

        [MenuItem("Castlemist/Import World...")]
        static void Menu()
        {
            ImportWorldWindow.Open();
        }

        /// Reads <assetFolder>/manifest.json, builds the assets and a new scene,
        /// saves it as <assetFolder>/GW2_<fileId>.unity and returns what was
        /// built. Throws ManifestException for a missing or unknown manifest;
        /// everything else is a warning or an error in the summary.
        public static ImportSummary Import(string assetFolder, float unityScale)
        {
            return Import(assetFolder, unityScale, new ImportOptions());
        }

        /// Import with the window's options (world-foliage D8, D9).
        public static ImportSummary Import(string assetFolder, float unityScale, ImportOptions opts)
        {
            if (opts == null) opts = new ImportOptions();
            opts.Validate();
            var sw = Stopwatch.StartNew();
            var sum = new ImportSummary();
            string root = assetFolder.Replace('\\', '/').TrimEnd('/');
            string manPath = root + "/manifest.json";
            if (!File.Exists(manPath)) throw new ManifestException(manPath + ": missing");
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(manPath));
            ApplyClipOverrides(m);
            if (!(unityScale > 0f) || float.IsInfinity(unityScale))
                throw new ArgumentException("unityScale must be a positive number, not " + unityScale);
            CastlemistPostprocessor.ClearCache();
            // The mode in force: Terrain mode needs the export's unityTerrain block.
            ImportOptions eff = opts.Clone();
            if (eff.terrain == TerrainMode.UnityTerrain && m.UnityTerrain == null)
            {
                sum.errors.Add("unityTerrain: missing: Terrain mode needs the export's unityTerrain block " +
                               "(world-export without --no-unity-terrain); mesh terrain is built");
                eff.terrain = TerrainMode.Mesh;
            }
            sum.warnings.Add("options: " + eff);

            var b = new Build(root, m, sum, eff);
            sum.report.Kind = "import"; sum.report.Root = root; sum.report.MapFileId = m.MapFileId; sum.report.ShaderMode = eff.shader.ToString();
            sum.report.ManifestPaths = m.AllPaths;
            try
            {
            GW2Sounds.ClearCache();
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            b.Timed("fbxSettings", b.FbxBaseSettings);
            b.UnityScale = unityScale;
            b.Timed("materials", b.Materials);
            b.Timed("modelImport", b.ModelImport);
            b.Timed("prefabs", b.Prefabs);
            b.Timed("controllers", b.Controllers);
            b.Timed("foliagePrefabs", b.FoliagePrefabs);
            b.Timed("scene", () => b.Scene(unityScale));
            b.Timed("terrain", () => b.UnityTerrain(unityScale));
            b.Timed("skyLight", b.SkyAndLight);
            b.Timed("probe", b.Probe);
            b.Timed("environment", () => b.Environment(unityScale));
            b.Timed("demolish", () => b.Demolish(b.MapRootObject, unityScale));
            if (eff.water == WaterMode.Mochie && MochieWater.Find() == null) sum.warnings.Add("water: Mochie's water shader is not in this project: Castlemist's own water is used");
            else if (eff.water == WaterMode.Mochie) MochieWater.Stamp(b.MapRootObject, true);
            b.Timed("water", () => sum.waterGW2 = GW2Water.Apply(b.MapRootObject, m, root, unityScale, sum.warnings));
            b.Timed("holes", () => b.Holes(b.MapRootObject));   // WP09: the holes report
            b.Timed("waterReport", b.WaterReport);   // WP09: water props per kind
            b.Timed("doors", () => b.Doors(b.MapRootObject));
            b.Timed("propColliders", () => b.PropColliders(b.MapRootObject));   // WP09: layered / animated props carry their collision
            b.Timed("collisionReport", () => b.CollisionReport(b.MapRootObject));   // WP09
            b.Timed("sounds", () => b.Sounds(b.MapRootObject));
            b.Timed("lights", () => b.Lights(b.MapRootObject, unityScale));
            b.Timed("dayNight", () => { try { if (Demolishables.EnsurePrograms(sum.warnings)) DayNight.Setup(b.MapRootObject, root, m.MapFileId, unityScale, sum.warnings); } catch (Exception ex) { sum.warnings.Add("day/night: " + (ex.InnerException ?? ex).Message + " (refresh again once UdonSharp has compiled)"); } });
            b.Timed("layers", () => { try { if (Demolishables.EnsurePrograms(sum.warnings)) MapLayers.Setup(b.MapRootObject, m, sum.warnings); } catch (Exception ex) { sum.warnings.Add("layers: " + (ex.InnerException ?? ex).Message + " (refresh again once UdonSharp has compiled)"); } });
            b.Timed("realtimeLights", () => b.RealtimeLights(b.MapRootObject));   // WP10: map lights lit without a bake
            b.Timed("waypoints", () => { try { if (Demolishables.EnsurePrograms(sum.warnings)) Waypoints.Setup(b.MapRootObject, m, root, unityScale, sum.warnings); } catch (Exception ex) { sum.warnings.Add("waypoints: " + (ex.InnerException ?? ex).Message); } });
            b.Timed("underwater", () => { try { if (Demolishables.EnsurePrograms(sum.warnings)) sum.warnings.Add(Underwater.Apply(root, m, b.MapRootObject)); } catch (Exception ex) { sum.warnings.Add("underwater: " + (ex.InnerException ?? ex).Message + " (refresh again once UdonSharp has compiled)"); } });   // WP09: sea plane + water volumes

            if (eff.weather) b.Timed("weather", () => sum.warnings.Add(RedSimWeather.Apply()));
            b.Timed("occlusion", () => sum.report.Section("occlusion").AddRange(Occlusion.ImportStep()));   // WP12: last before the save
            StampShaderMode(b.MapRootObject, eff.shader);
            sum.report.Section("cells").Add(CellRecords.Write(b.MapRootObject, m.MapFileId, b.ManifestCells(), "import"));   // 2026-12-05: the refresh tells hand edits apart with it
            MaterialCoverage(b.Context, sum.report);
            string scenePath = root + "/GW2_" + m.MapFileId + ".unity";
            // T06-F01: the scene is regenerated, so work added to it after the last import (the VRChat
            // descriptor, spawns, bakes) would be lost. Such a scene is copied aside first (GW2_<id>.prev.unity,
            // then .prev2 ...; never overwritten); one this importer wrote and nobody changed is not.
            string kept = SafeFiles.PreserveEdited(scenePath);
            if (kept != null)
            {
                sum.warnings.Add("scene: " + scenePath + " was changed after the last import; it is regenerated, and the changed copy is kept at " + kept);
                Debug.LogWarning("CASTLEMIST import: " + scenePath + " had changes since the last import; kept a copy at " + kept);
            }
            // R10: a save Unity refuses (an edited read-only scene, say) is a failed import at that path, and
            // the scene is stamped as generated only after the final save wrote it: never an old or
            // intermediate scene.
            if (!EditorSceneManager.SaveScene(EditorSceneManager.GetActiveScene(), scenePath))
            {
                sum.errors.Add("scene: Unity did not save " + scenePath + "; the file there is not this import (not stamped as generated)");
                Debug.LogError("CASTLEMIST import: could not save " + scenePath);
                return sum;
            }
            // Mochie's sea makes its waves in the saved scene's folder.
            if (MochieWater.Uses(b.MapRootObject)) b.Timed("waterWaves", () => sum.warnings.Add(MochieWater.Keep(b.MapRootObject, m, root) ?? "water: this map has no water"));
            // 2026-10-26: unanimated skinned meshes as plain ones (needs the saved scene's folder).
            b.Timed("staticSkinned", () => sum.warnings.Add(StaticSkinned.Convert()));
            b.Timed("propLooks", () => sum.warnings.Add(PropLooks.Apply()));   // 2026-12-22: the placements' textures and shader values
            b.Timed("propParts", () => HideParts(m, sum));
            b.Timed("propColours", () => sum.warnings.Add(PropColors.Apply()));   // 2026-10-27: ModelColor
            if (!EditorSceneManager.SaveScene(EditorSceneManager.GetActiveScene(), scenePath))
            {
                sum.errors.Add("scene: Unity did not save the final " + scenePath + "; the file there is the import before staticSkinned / propLooks / propColours (not stamped as generated)");
                Debug.LogError("CASTLEMIST import: could not save the final " + scenePath);
                return sum;
            }
            SafeFiles.StampGenerated(scenePath);   // so the next import can tell later edits (T06-F01)
            AssetDatabase.SaveAssets();
            sum.seconds = sw.Elapsed.TotalSeconds;
            Debug.Log("CASTLEMIST import " + root + " -> " + scenePath + " in " + sum.seconds.ToString("F1") + " s (" +
                      string.Join(", ", b.Times) + ")");
            }
            finally { sum.seconds = sw.Elapsed.TotalSeconds; sum.report.Write(sum); }
            return sum;
        }

        /// 2026-11-10, homestead layers: an export folder made with `world-export --homestead <xml>
        /// --homestead-only` placed INTO THE OPEN SCENE (no new scene, no sky, light, environment,
        /// terrain, water, day/night, waypoints or map layers: the base map's scene has them). Runs the
        /// asset steps (FBX settings, materials, models, prefabs, controllers) and the instances, then
        /// renames the "GW2_<map>" root the instances step made to @p rootName. HomesteadLayers.cs
        /// groups and switches the result.
        public static GameObject ImportLayer(string assetFolder, float unityScale, ImportOptions opts, string rootName, ImportSummary sum)
        {
            if (opts == null) opts = new ImportOptions();
            opts.Validate();
            var sw = Stopwatch.StartNew();
            string root = assetFolder.Replace('\\', '/').TrimEnd('/');
            string manPath = root + "/manifest.json";
            if (!File.Exists(manPath)) throw new ManifestException(manPath + ": missing");
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(manPath));
            ApplyClipOverrides(m);
            if (!(unityScale > 0f) || float.IsInfinity(unityScale))
                throw new ArgumentException("unityScale must be a positive number, not " + unityScale);
            CastlemistPostprocessor.ClearCache();
            ImportOptions eff = opts.Clone();
            eff.terrain = TerrainMode.Mesh;   // a layer has no terrain
            var b = new Build(root, m, sum, eff);
            sum.report.Kind = "layer " + rootName; sum.report.Root = root; sum.report.MapFileId = m.MapFileId; sum.report.ShaderMode = eff.shader.ToString();
            try
            {
            b.Timed("fbxSettings", b.FbxBaseSettings);
            b.UnityScale = unityScale;
            b.Timed("materials", b.Materials);
            b.Timed("modelImport", b.ModelImport);
            b.Timed("prefabs", b.Prefabs);
            b.Timed("controllers", b.Controllers);
            b.Timed("scene", () => b.Scene(unityScale));
            b.Timed("sounds", () => b.Sounds(b.MapRootObject));
            // 2026-11-11 (the user: homestead decorations "should be importing their lights"): a layer had no lights
            // step, so no decoration ever got its effect lights.
            b.Timed("lights", () => b.Lights(b.MapRootObject, unityScale));
            b.Timed("propLooks", () => { if (b.MapRootObject != null) sum.warnings.Add(PropLooks.ApplyTo(b.MapRootObject, m, root)); });
            b.Timed("propParts", () => HideParts(m, sum, b.MapRootObject));
            // WP14 (2026-11-20): a layer's placements carry ModelColor too; the layer import never applied it
            b.Timed("propColours", () => { if (b.MapRootObject != null) sum.warnings.Add(PropColors.ApplyTo(b.MapRootObject, m)); });
            GameObject go = b.MapRootObject;
            if (go != null) go.name = rootName;
            sum.seconds = sw.Elapsed.TotalSeconds;
            Debug.Log("CASTLEMIST layer " + root + " -> " + rootName + " in " + sum.seconds.ToString("F1") + " s (" + string.Join(", ", b.Times) + ")");
            return go;
            }
            finally { sum.seconds = sw.Elapsed.TotalSeconds; sum.report.Write(sum); }
        }

        /// The open world scene's assets rebuilt from its export folder (the scene's own folder) and
        /// applied to the instances already in it, without a new scene (2026-10-23: the user edits
        /// the imported scenes by hand). Re-runs the asset steps: FBX settings, materials, model
        /// import (rigs, clips), prefabs (their particle systems and LOD groups; the scene's instances
        /// follow them as prefab instances), particle materials and controllers; then gives each
        /// placed instance (found by its "<fileId>_<prop>" name) its clip's controller and particle
        /// timing again. Environment, lights, light volumes and probes are left as they are; the terrain
        /// too, except its holes (R13-4: each Unity terrain tile of the map takes this export's holes,
        /// replacing hand-painted ones). R13-4: the scene's Cell_<id> nodes are made the manifest's first
        /// (Build.ReconcileCells): a removed, moved or duplicated cell is deleted with any hand edits under
        /// it, a new or moved one built; a cell moved or deleted by hand is put back where the export has it.
        /// 2026-10-26: then StaticSkinned (the rebuilt prefabs are skinned again); the window's Distance
        /// (Performance.Distance, which the cull scale keeps) sets the LOD culls. The scene is marked
        /// dirty, not saved.
        /// 2026-12-05 (R15): everything it would delete, overwrite or replace is planned before anything changes
        /// (RefreshPlan: the cells, the content of the cells it keeps, terrain holes per TerrainData, generated assets,
        /// map-wide objects) and listed in the Console; when anything would be, the menu asks: Apply everything,
        /// Refresh but keep cells and holes (generated assets and map-wide objects outside the cells only), or Cancel
        /// (nothing changes). Batch mode never asks and keeps.
        [MenuItem("Castlemist/Refresh Open World Scene In Place")]
        public static void RefreshOpenSceneMenu()
        {
            // The dialog only outside batch mode (RefreshDialogs.BatchMode): in batch mode the cells and holes are kept.
            ImportSummary sum = RefreshOpenScene(null, false, RefreshDialogs.RefreshProvider, RefreshDialogs.BatchMode());
            Log(sum);
        }

        [MenuItem("Castlemist/Demolishables (in place)")]
        public static void DemolishInPlaceMenu() { Debug.Log("CASTLEMIST " + DemolishInPlace()); }

        /// Only the refresh's demolish step on the open scene (2026-10-27); returns a one-line report.
        public static string DemolishInPlace()
        {
            var sum = new ImportSummary();
            var scene = EditorSceneManager.GetActiveScene();
            string root = Path.GetDirectoryName(scene.path).Replace('\\', '/');
            string manPath = root + "/manifest.json";
            if (string.IsNullOrEmpty(scene.path) || !File.Exists(manPath)) return "demolish: the open scene is not in a castlemist world export folder";
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(manPath));
            ApplyClipOverrides(m);
            GameObject mapRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            if (mapRoot == null) return "demolish: no GW2_" + m.MapFileId + " root in the open scene";
            ImportOptions eff = new ImportOptions { skipModels = EditorPrefs.GetString("Castlemist.ImportWorld.SkipModels", ""), distance = Performance.Distance() };
            eff.Validate();
            float unityScale = mapRoot.transform.localScale.x;
            new Build(root, m, sum, eff) { UnityScale = unityScale }.Demolish(mapRoot, unityScale);
            EditorSceneManager.MarkSceneDirty(scene);
            return "demolish: " + sum.demolishables + " demolishable prop(s)" + (sum.warnings.Count > 0 ? "; " + string.Join("; ", sum.warnings) : "");
        }

        /// Test seam (2026-12-05, the EditMode tests): when set, a refresh step it returns false for is left out and
        /// reported as excluded; the Apply / Keep / Cancel gate is applied first either way. Null in normal use.
        public static Func<string, bool> RefreshStepFilter;
        /// What the last RefreshOpenScene did with each step, in order: "<step>=ran", "=kept" (Keep or batch: not
        /// run), "=excluded" (RefreshStepFilter); empty after a Cancel or an error before the plan.
        public static readonly List<string> LastRefreshSteps = new List<string>();

        /// @p allowDestructive: a script's explicit permission to run everything without asking. @p ask: the question to
        /// put when the plan deletes, overwrites or replaces anything (the menu's dialog). Without either, and always in
        /// batch mode (@p batchMode, default Application.isBatchMode), the refresh keeps: it runs only the steps that stay
        /// out of the cells (generated assets, map-wide objects outside the cells, reports), logs what those replace, and
        /// leaves cells, everything under them and terrain holes as they are.
        public static ImportSummary RefreshOpenScene(ImportOptions opts, bool allowDestructive = false, Func<RefreshPlan, RefreshChoice> ask = null, bool? batchMode = null)
        {
            LastRefreshSteps.Clear();
            var sw = Stopwatch.StartNew();
            var sum = new ImportSummary();
            var scene = EditorSceneManager.GetActiveScene();
            if (string.IsNullOrEmpty(scene.path))
            {
                sum.errors.Add("refresh: the open scene is not saved in a castlemist world export folder");
                return sum;
            }
            string root = Path.GetDirectoryName(scene.path).Replace('\\', '/');
            string manPath = root + "/manifest.json";
            if (!File.Exists(manPath))
            {
                sum.errors.Add("refresh: the open scene (" + scene.path + ") is not in a castlemist world export folder");
                return sum;
            }
            WorldManifest m;
            try { m = WorldManifest.Parse(File.ReadAllText(manPath)); }
            catch (ManifestException ex)
            {
                // R15-7: e.g. a cell id twice; nothing has changed yet.
                sum.errors.Add("refresh: " + manPath + ": " + ex.Message + ": nothing changed");
                return sum;
            }
            ApplyClipOverrides(m);
            // R15-4: the selected map in the active scene only.
            GameObject mapRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            if (mapRoot == null)
            {
                sum.errors.Add("refresh: no GW2_" + m.MapFileId + " root in the open scene");
                return sum;
            }
            float unityScale = mapRoot.transform.localScale.x;
            CastlemistPostprocessor.ClearCache();
            if (opts == null)
            {
                // As imported: the shader mode the scene's materials use (the default is Poiyomi),
                // the window's skipped models.
                opts = new ImportOptions { skipModels = EditorPrefs.GetString("Castlemist.ImportWorld.SkipModels", ""), distance = Performance.Distance() };
                opts.shader = ShaderModeOf(mapRoot, out string how);
                sum.warnings.Add("refresh: shader mode " + opts.shader + " (" + how + ")");
            }
            ImportOptions eff = opts.Clone();
            eff.Validate();
            var b = new Build(root, m, sum, eff) { UnityScale = unityScale };
            sum.report.Kind = "refresh"; sum.report.Root = root; sum.report.MapFileId = m.MapFileId; sum.report.ShaderMode = eff.shader.ToString();
            sum.report.ManifestPaths = m.AllPaths;
            // R13-4 / R15: the whole plan is read before any step changes the scene or an asset, and asked about.
            RefreshPlan plan = b.CellPlan(mapRoot, unityScale);
            List<string> planLines = plan.Lines();
            foreach (string line in planLines) Debug.Log("CASTLEMIST refresh plan: " + line);
            RefreshChoice choice = RefreshPlan.Decide(plan, batchMode ?? Application.isBatchMode, allowDestructive, ask, out string why);
            string outcome = plan.Outcome(choice, why);
            Debug.Log("CASTLEMIST refresh: " + outcome);
            if (choice == RefreshChoice.Cancel)
            {
                // Nothing changes: no step, no asset, no report file (the plan is in the Console only).
                sum.warnings.Add("refresh: " + outcome + "; the plan is in the Console only (no import report written)");
                return sum;
            }
            List<string> planSection = sum.report.Section("refresh plan");
            planSection.AddRange(planLines);
            planSection.Add(outcome);
            if (choice != RefreshChoice.ApplyAll)
            {
                sum.warnings.Add("refresh: " + outcome);
                // Batch and scripted runs too: what Keep still replaces, one line each.
                foreach (RefreshPlan.Item it in plan.Items.Where(i => i.OnKeep)) Debug.Log("CASTLEMIST refresh (keep) still replaces: " + it);
            }
            // The gate: a step runs when its scope runs on the choice (RefreshPlan.Runs). If the cells step finds the
            // scene changed after the plan, the rest goes on as Keep (no cell content or holes written on a stale plan).
            RefreshChoice gate = choice;
            void Step(string name, Action a)
            {
                if (!RefreshPlan.Runs(gate, ScopeOf(name))) { b.Skipped(name, "kept: " + (gate == choice ? why : "the cells changed after the plan")); LastRefreshSteps.Add(name + "=kept"); return; }
                if (RefreshStepFilter != null && !RefreshStepFilter(name)) { b.Skipped(name, "excluded (RefreshStepFilter)"); LastRefreshSteps.Add(name + "=excluded"); return; }
                LastRefreshSteps.Add(name + "=ran");
                b.Timed(name, a);
            }
            bool cellsOk = false;
            try
            {
            GW2Sounds.ClearCache();
            Step("fbxSettings", b.FbxBaseSettings);
            Step("materials", b.Materials);
            Step("modelImport", b.ModelImport);
            Step("prefabs", b.Prefabs);
            Step("controllers", b.Controllers);
            // R13-4: a re-export may have repartitioned the cells; the scene's Cell_<id> nodes become the
            // manifest's (removed, built, or rebuilt where moved) before anything is refreshed per cell.
            // R15-3: exactly the planned nodes, after checking the cells are still the planned ones.
            Step("cells", () => cellsOk = b.ReconcileCells(mapRoot, plan, unityScale));
            if (choice == RefreshChoice.ApplyAll && !cellsOk) gate = RefreshChoice.KeepCellsAndHoles;
            Step("instances", () => b.RefreshInstances(mapRoot, unityScale));
            Step("foliage", () => b.RefreshFoliage(mapRoot));
            Step("clouds", () => b.Clouds(mapRoot, unityScale));
            Step("cellColliders", () => b.RefreshCellColliders(mapRoot, plan.PlacedOrigins()));   // R15-1: where each cell's content was built
            Step("demolish", () => b.Demolish(mapRoot, unityScale));
            Step("water", () => sum.waterGW2 = GW2Water.Apply(mapRoot, m, root, unityScale, sum.warnings));
            Step("terrainHoles", () => b.ApplyHoles(plan));   // R13-4 / R15-3: exactly the planned hole writes
            Step("holes", () => b.Holes(mapRoot));   // WP09: the holes report
            Step("waterReport", b.WaterReport);   // WP09: water props per kind
            Step("doors", () => b.Doors(mapRoot));
            Step("propColliders", () => b.PropColliders(mapRoot));   // WP09: layered / animated props carry their collision
            Step("collisionReport", () => b.CollisionReport(mapRoot));   // WP09
            Step("sounds", () => b.Sounds(mapRoot));
            Step("lights", () => b.Lights(mapRoot, unityScale));
            Step("dayNight", () => { try { if (Demolishables.EnsurePrograms(sum.warnings)) DayNight.Setup(mapRoot, root, m.MapFileId, unityScale, sum.warnings); } catch (Exception ex) { sum.warnings.Add("day/night: " + (ex.InnerException ?? ex).Message + " (refresh again once UdonSharp has compiled)"); } });
            Step("layers", () => { try { if (Demolishables.EnsurePrograms(sum.warnings)) MapLayers.Setup(mapRoot, m, sum.warnings); } catch (Exception ex) { sum.warnings.Add("layers: " + (ex.InnerException ?? ex).Message + " (refresh again once UdonSharp has compiled)"); } });
            Step("realtimeLights", () => b.RealtimeLights(mapRoot));   // WP10: map lights lit without a bake
            Step("waypoints", () => { try { if (Demolishables.EnsurePrograms(sum.warnings)) Waypoints.Setup(mapRoot, m, root, unityScale, sum.warnings); } catch (Exception ex) { sum.warnings.Add("waypoints: " + (ex.InnerException ?? ex).Message); } });
            Step("underwater", () => { try { if (Demolishables.EnsurePrograms(sum.warnings)) sum.warnings.Add(Underwater.Apply(root, m, mapRoot)); } catch (Exception ex) { sum.warnings.Add("underwater: " + (ex.InnerException ?? ex).Message + " (refresh again once UdonSharp has compiled)"); } });   // WP09: sea plane + water volumes
            // 2026-10-26: the prefabs were rebuilt skinned: unanimated ones back to plain meshes (R15-1: the
            // placements under the cells only on Apply).
            Step("staticSkinned", () => sum.warnings.Add(StaticSkinned.Convert(gate == RefreshChoice.ApplyAll)));
            Step("propLooks", () => sum.warnings.Add(PropLooks.Apply()));   // 2026-12-22: the placements' textures and shader values
            Step("propParts", () => HideParts(m, sum));
            Step("propColours", () => sum.warnings.Add(PropColors.Apply()));   // 2026-10-27: ModelColor
            Step("occlusion", () => sum.report.Section("occlusion").AddRange(Occlusion.ImportStep()));   // WP12: last before the save
            // R15-5 / R15-6: the record of where the cells are placed, only when the cells were made the plan's.
            Step("cellRecord", () => sum.report.Section("cells").Add(cellsOk
                ? CellRecords.Write(mapRoot, m.MapFileId, plan.RecordAfterApply, "refresh")
                : "cell record: not written (the cells step did not run as planned)"));
            StampShaderMode(mapRoot, eff.shader);
            MaterialCoverage(b.Context, sum.report);
            EditorSceneManager.MarkSceneDirty(scene);
            AssetDatabase.SaveAssets();
            sum.seconds = sw.Elapsed.TotalSeconds;
            Debug.Log("CASTLEMIST refresh " + root + " in " + sum.seconds.ToString("F1") + " s (" + string.Join(", ", b.Times) + ")");
            }
            finally { sum.seconds = sw.Elapsed.TotalSeconds; sum.report.Write(sum); }
            return sum;
        }

        /// RefreshOpenScene for @p fileIds only (2026-10-25): their FBX settings, materials, model import,
        /// prefabs, controllers and placed instances; nothing map-wide (no other model's material,
        /// terrain, foliage, water, sky, sounds, doors or lights). The scene is marked dirty, not saved.
        public static ImportSummary RefreshModels(params long[] fileIds)
        {
            var sw = Stopwatch.StartNew();
            var sum = new ImportSummary();
            var scene = EditorSceneManager.GetActiveScene();
            string root = Path.GetDirectoryName(scene.path).Replace('\\', '/');
            string manPath = root + "/manifest.json";
            if (!File.Exists(manPath)) { sum.errors.Add("refresh: the open scene is not in a castlemist world export folder"); return sum; }
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(manPath));
            ApplyClipOverrides(m);
            GameObject mapRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            if (mapRoot == null) { sum.errors.Add("refresh: no GW2_" + m.MapFileId + " root in the open scene"); return sum; }
            float unityScale = mapRoot.transform.localScale.x;
            CastlemistPostprocessor.ClearCache();
            var opts = new ImportOptions { skipModels = EditorPrefs.GetString("Castlemist.ImportWorld.SkipModels", ""), distance = Performance.Distance() };
            opts.shader = ShaderModeOf(mapRoot, out string how);
            ImportOptions eff = opts.Clone();
            eff.Validate();
            var b = new Build(root, m, sum, eff) { UnityScale = unityScale, Only = new HashSet<long>(fileIds) };
            sum.report.Kind = "refresh models " + string.Join(",", fileIds); sum.report.Root = root; sum.report.MapFileId = m.MapFileId; sum.report.ShaderMode = eff.shader + " (" + how + ")";
            b.Timed("fbxSettings", b.FbxBaseSettings);
            b.Timed("materials", b.Materials);
            b.Timed("modelImport", b.ModelImport);
            b.Timed("prefabs", b.Prefabs);
            b.Timed("controllers", b.Controllers);
            b.Timed("instances", () => b.RefreshInstances(mapRoot, unityScale));
            // 2026-10-27: after the instances, which put the manifest clip's controller back on the doors
            b.Timed("doorClips", () => b.RelinkDoors(mapRoot));   // their clips' material and UV curves
            b.Timed("staticSkinned", () => sum.warnings.Add(StaticSkinned.Convert()));
            b.Timed("propLooks", () => sum.warnings.Add(PropLooks.Apply()));
            b.Timed("propParts", () => HideParts(m, sum));
            b.Timed("propColours", () => sum.warnings.Add(PropColors.Apply()));   // 2026-10-27: ModelColor
            EditorSceneManager.MarkSceneDirty(scene);
            AssetDatabase.SaveAssets();
            sum.seconds = sw.Elapsed.TotalSeconds;
            Debug.Log("CASTLEMIST refresh models " + string.Join(",", fileIds) + " in " + sum.seconds.ToString("F1") + " s (" + string.Join(", ", b.Times) + ")");
            sum.report.Write(sum);
            return sum;
        }

        /// RefreshModels without the open scene (2026-11-20, MaterialReexport): the FBX settings, materials, model import
        /// (its material remaps), prefabs and controllers of @p fileIds in the export folder @p root. Placed instances are not
        /// touched: prefab instances follow their prefab.
        public static ImportSummary RefreshModelAssetsIn(string root, float unityScale, ShaderMode shader, params long[] fileIds)
        {
            var sw = Stopwatch.StartNew();
            var sum = new ImportSummary();
            root = root.Replace('\\', '/').TrimEnd('/');
            string manPath = root + "/manifest.json";
            if (!File.Exists(manPath)) { sum.errors.Add("refresh: no manifest.json in " + root); return sum; }
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(manPath));
            ApplyClipOverrides(m);
            CastlemistPostprocessor.ClearCache();
            var opts = new ImportOptions { skipModels = EditorPrefs.GetString("Castlemist.ImportWorld.SkipModels", ""), distance = Performance.Distance() };
            opts.shader = shader;
            ImportOptions eff = opts.Clone();
            eff.Validate();
            var b = new Build(root, m, sum, eff) { UnityScale = unityScale, Only = new HashSet<long>(fileIds) };
            sum.report.Kind = "refresh model assets " + string.Join(",", fileIds); sum.report.Root = root;
            sum.report.MapFileId = m.MapFileId; sum.report.ShaderMode = shader.ToString();
            try
            {
                b.Timed("fbxSettings", b.FbxBaseSettings);
                b.Timed("materials", b.Materials);
                b.Timed("modelImport", b.ModelImport);
                b.Timed("prefabs", b.Prefabs);
                b.Timed("controllers", b.Controllers);
                MaterialCoverage(b.Context, sum.report);
            }
            finally
            {
                AssetDatabase.SaveAssets();
                sum.seconds = sw.Elapsed.TotalSeconds;
                Debug.Log("CASTLEMIST refresh model assets " + string.Join(",", fileIds) + " in " + root + " in " + sum.seconds.ToString("F1") + " s");
                sum.report.Write(sum);
            }
            return sum;
        }

        [MenuItem("Castlemist/Prop Colliders under Props (in place)")]
        static void PropCollidersMenu() { Debug.Log("CASTLEMIST " + PropCollidersInPlace()); }

        /// WP09 step 5 on the open scene (Build.PropColliders): layered and animated props' colliders moved under the prop.
        public static string PropCollidersInPlace()
        {
            var scene = EditorSceneManager.GetActiveScene();
            string root = Path.GetDirectoryName(scene.path).Replace('\\', '/');
            string manPath = root + "/manifest.json";
            if (!File.Exists(manPath)) return "prop colliders: the open scene is not in a castlemist world export folder";
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(manPath));
            GameObject mapRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            if (mapRoot == null) return "prop colliders: no GW2_" + m.MapFileId + " root in the open scene";
            var sum = new ImportSummary();
            var b = new Build(root, m, sum, new ImportOptions { shader = ShaderModeOf(mapRoot, out string how) });
            b.PropColliders(mapRoot);
            EditorSceneManager.MarkSceneDirty(scene);
            return string.Join("; ", sum.report.Section("collision"));
        }

        [MenuItem("Castlemist/Report: Light Receivers")]
        static void ReceiversMenu() { Debug.Log("CASTLEMIST " + ReceiversInPlace()); }

        /// WP10 step 7 on the open scene (read only): which shaders in reach of the map lights cannot take Light Volumes point lights.
        public static string ReceiversInPlace()
        {
            var scene = EditorSceneManager.GetActiveScene();
            string root = Path.GetDirectoryName(scene.path).Replace('\\', '/');
            if (!File.Exists(root + "/manifest.json")) return "receivers: the open scene is not in a castlemist world export folder";
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(root + "/manifest.json"));
            GameObject mapRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            var b = new Build(root, m, new ImportSummary(), new ImportOptions());
            return b.Receivers(mapRoot);
        }

        /// Only the material assets of @p fileIds rebuilt (2026-10-26): they are updated in place at their
        /// paths, so the prefabs and placements that use them follow; nothing else is touched (RefreshModels
        /// also rebuilds the prefabs, which the cell proxies and switchers reference).
        public static ImportSummary RefreshMaterials(params long[] fileIds)
        {
            var sum = new ImportSummary();
            var scene = EditorSceneManager.GetActiveScene();
            string root = Path.GetDirectoryName(scene.path).Replace('\\', '/');
            string manPath = root + "/manifest.json";
            if (!File.Exists(manPath)) { sum.errors.Add("refresh: the open scene is not in a castlemist world export folder"); return sum; }
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(manPath));
            GameObject mapRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            float unityScale = mapRoot != null ? mapRoot.transform.localScale.x : 0.0254f;
            ShaderMode mode = mapRoot == null ? ShaderMode.Castlemist : ShaderModeOf(mapRoot, out string how);
            return RefreshMaterialsIn(root, unityScale, mode, fileIds);
        }

        /// RefreshMaterials for an export folder that is not the open scene's (2026-11-10: a homestead layer's, which is
        /// imported into the map's scene and has no scene of its own).
        public static ImportSummary RefreshMaterialsIn(string root, float unityScale, ShaderMode shader, params long[] fileIds)
        {
            var sw = Stopwatch.StartNew();
            var sum = new ImportSummary();
            root = root.Replace('\\', '/').TrimEnd('/');
            string manPath = root + "/manifest.json";
            if (!File.Exists(manPath)) { sum.errors.Add("refresh: no manifest.json in " + root); return sum; }
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(manPath));
            CastlemistPostprocessor.ClearCache();
            var opts = new ImportOptions { skipModels = EditorPrefs.GetString("Castlemist.ImportWorld.SkipModels", ""), distance = Performance.Distance() };
            opts.shader = shader;
            ImportOptions eff = opts.Clone();
            eff.Validate();
            var b = new Build(root, m, sum, eff) { UnityScale = unityScale, Only = new HashSet<long>(fileIds) };
            sum.report.Kind = "refresh materials" + (fileIds.Length > 0 ? " (" + fileIds.Length + " models)" : ""); sum.report.Root = root;
            sum.report.MapFileId = m.MapFileId; sum.report.ShaderMode = shader.ToString();
            try { b.Timed("materials", b.Materials); MaterialCoverage(b.Context, sum.report); }
            finally
            {
                AssetDatabase.SaveAssets();
                sum.seconds = sw.Elapsed.TotalSeconds;
                Debug.Log("CASTLEMIST refresh materials " + string.Join(",", fileIds) + " in " + root + " in " + sum.seconds.ToString("F1") + " s");
                sum.report.Write(sum);
            }
            return sum;
        }

        /// Clips for props the map places without one, where that leaves the model where the game
        /// never shows it (castlemist's choice, 2026-10-25): Lion's Arch's Pact airship 1768614 has no
        /// sequence and sits at its flight pose 390 m up (the game shows it docked after Path of
        /// Fire's story); "Docked" parks it by the harbour.
        /// 2026-10-27: Mad King's Labyrinth's bats 81562 (and 73012, the same) have one clip, "zeropose", 10 s long on 6 joints: their
        /// flight loop, not an edit pose (placed without a clip, they were frozen and made static).
        static readonly Dictionary<long, string> ClipOverrides = new Dictionary<long, string> { { 1768614, "Docked" }, { 81562, "zeropose" }, { 73012, "zeropose" },
            // 2026-11-10: Comosus Isle's ley lines (the user: "MASSIVE ley lines"; placed up to 6x, 130-315 m up): placed without a
            // clip they were baked at rest, their joints (LineIn, Signal, Rainbow, ChShift, Embers) and emitters folded in. on08 is
            // their running loop (on04 is a 0 s intro).
            { 1262405, "on08" }, { 1214485, "on08" }, { 3124258, "on08" }, { 3124246, "on08" }, { 1223111, "on08" }, { 1215728, "on08" },
            { 1465907, "on08" }, { 2146419, "on08" } };

        /// 2026-11-19 (exhaustive importer WP03): the shader mode an import used, kept on the map root as an
        /// EditorOnly child "GW2 Import Settings/shader=<mode>", so refreshes and later passes build with the
        /// same mode. Before, they guessed "Castlemist if ANY material is Castlemist/GW2", so one parallax
        /// material turned a Poiyomi scene's refresh to Castlemist.

        /// 2026-11-19 (exhaustive importer WP05): the material coverage sections of the import report, from the
        /// rows every material build records (MaterialContext.Record).
        public static void MaterialCoverage(MaterialContext ctx, ImportReport report)
        {
            if (ctx == null || ctx.Rows.Count == 0) return;
            var byAmat = ctx.Rows.GroupBy(r => r.Amat).OrderByDescending(g => g.Count()).ToList();
            List<string> def = report.Section("Materials: AMATs on the exporter's default profile");
            List<string> unread = report.Section("Materials: data the material builder left unread");
            def.Clear(); unread.Clear();
            foreach (var g in byAmat)
            {
                var names = g.SelectMany(r => r.Unread).GroupBy(n => n).OrderByDescending(x => x.Count()).Select(x => x.Key + (x.Count() > 1 ? " x" + x.Count() : "")).ToList();
                string routes = string.Join(" | ", g.GroupBy(r => r.Route).OrderByDescending(x => x.Count()).Take(3).Select(x => x.Key + (x.Count() > 1 ? " x" + x.Count() : "")));
                string line = "AMAT " + g.Key + " (" + string.Join("/", g.Select(r => r.Profile).Distinct()) + "): " + g.Count() + " material(s), drawn as " + routes +
                              (names.Count > 0 ? "; unread: " + string.Join(", ", names.Take(16)) + (names.Count > 16 ? ", ..." : "") : "");
                if (g.Any(r => r.Profile == "default")) def.Add(line);
                else if (names.Count > 0) unread.Add(line);
            }
        }

        public const string ImportSettingsName = "GW2 Import Settings";

        /// The map root's "GW2 Import Settings" child, made when missing.
        internal static Transform ImportSettings(GameObject mapRoot)
        {
            Transform st = mapRoot.transform.Find(ImportSettingsName);
            if (st != null) return st;
            var g = new GameObject(ImportSettingsName) { tag = "EditorOnly" };
            g.SetActive(false);
            g.transform.SetParent(mapRoot.transform, false);
            return g.transform;
        }

        public static void StampShaderMode(GameObject mapRoot, ShaderMode mode)
        {
            if (mapRoot == null) return;
            Transform st = ImportSettings(mapRoot);
            foreach (Transform c in st.Cast<Transform>().Where(c => c.name.StartsWith("shader=", StringComparison.Ordinal)).ToList())
                Object.DestroyImmediate(c.gameObject);
            var s = new GameObject("shader=" + mode) { tag = "EditorOnly" };
            s.transform.SetParent(st, false);
        }

        /// The stamped mode, else the mode most of the map's mesh materials (not particles) use.
        public static ShaderMode ShaderModeOf(GameObject mapRoot, out string how)
        {
            Transform st = mapRoot != null ? mapRoot.transform.Find(ImportSettingsName) : null;
            if (st != null)
                foreach (Transform c in st)
                {
                    if (c.name == "shader=" + ShaderMode.Castlemist) { how = "stamped at import"; return ShaderMode.Castlemist; }
                    if (c.name == "shader=" + ShaderMode.Poiyomi) { how = "stamped at import"; return ShaderMode.Poiyomi; }
                }
            int gw2 = 0, other = 0;
            if (mapRoot != null)
                foreach (Renderer r in mapRoot.GetComponentsInChildren<Renderer>(true))
                {
                    if (r is ParticleSystemRenderer) continue;
                    foreach (Material x in r.sharedMaterials)
                        if (x != null && x.shader != null)
                        {
                            if (x.shader.name.StartsWith("Castlemist/GW2", StringComparison.Ordinal)) ++gw2;
                            else ++other;
                        }
                }
            how = "no stamp: " + gw2 + " Castlemist/GW2 vs " + other + " other mesh material slot(s)";
            return gw2 >= other && gw2 > 0 ? ShaderMode.Castlemist : ShaderMode.Poiyomi;
        }

        static void ApplyClipOverrides(WorldManifest m)
        {
            foreach (WorldManifest.CellEntry c in m.Cells)
                foreach (WorldManifest.InstanceEntry i in c.Instances)
                    if (i.Clip == null && i.Model >= 0 && i.Model < m.Models.Count &&
                        ClipOverrides.TryGetValue(m.Models[i.Model].FileId, out string clip) && m.Models[i.Model].Clips.Contains(clip))
                        i.Clip = clip;
        }

        /// Task 15d: what one shared .mat is built for -- the key, and the dark
        /// decal and uvScroll the manifest gives the slot (validate_manifest.py
        /// material_variant counts the same).
        public static string SharedMaterialVariant(string key, bool dark, WorldManifest.UvScroll sc)
        {
            string v = key;
            if (dark) v += "|dark";
            if (sc != null)
                v += "|scroll:" + sc.UvIndex + ":" + sc.U.ToString("R", System.Globalization.CultureInfo.InvariantCulture) +
                     ":" + sc.V.ToString("R", System.Globalization.CultureInfo.InvariantCulture);
            return v;
        }

        /// The Materials/Shared .mat file names: variant (SharedMaterialVariant) -> "<fileId>_<fileName>"
        /// of the variant's first used, keyed materials.json entry, models in manifest order (the
        /// entry its .mat is built from). One entry has one variant, so the names are unique. A
        /// model whose materials.json is missing or unreadable is skipped (the import reports it).
        public static Dictionary<string, string> SharedMaterialStems(string root, WorldManifest m)
        {
            return SharedMaterialStems(m, e => root + "/" + e.Materials.Replace('\\', '/'));
        }

        /// SharedMaterialStems with each model's materials.json at @p materialsPath (MaterialReexport: the stems a side
        /// re-export would give, before its files are copied in).
        public static Dictionary<string, string> SharedMaterialStems(WorldManifest m, Func<WorldManifest.ModelEntry, string> materialsPath)
        {
            var stems = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (WorldManifest.ModelEntry e in m.Models)
            {
                if (!e.Ok || e.Materials == null) continue;
                string path = materialsPath(e);
                if (!File.Exists(path)) continue;
                MaterialsFile f;
                try { f = MaterialsFile.Parse(File.ReadAllText(path), path); }
                catch (ManifestException) { continue; }
                foreach (MaterialsFile.MaterialEntry me in f.Materials)
                {
                    if (!me.UsedByMeshes || me.Key == null) continue;
                    bool dark = m.DarkDecalRule && e.DarkDecalMaterials.Contains(me.Name);
                    WorldManifest.UvScroll sc = e.UvScroll.FirstOrDefault(u => u.Material == me.Name);
                    string variant = SharedMaterialVariant(me.Key, dark, sc);
                    if (!stems.ContainsKey(variant)) stems[variant] = Build.Safe(e.AssetId + "_" + me.FileName);
                }
            }
            return stems;
        }

        /// The .mat of @p e's materials.json entry @p me in the export folder @p folder (@p stems: SharedMaterialStems);
        /// null for one no mesh uses, which has none.
        public static string MaterialPath(string folder, WorldManifest m, WorldManifest.ModelEntry e, MaterialsFile.MaterialEntry me, Dictionary<string, string> stems)
        {
            if (!me.UsedByMeshes) return null;
            if (me.Key == null) return folder + "/Materials/" + e.AssetId + "/" + Build.Safe(me.FileName) + ".mat";
            bool dark = m.DarkDecalRule && e.DarkDecalMaterials.Contains(me.Name);
            WorldManifest.UvScroll sc = e.UvScroll.FirstOrDefault(u => u.Material == me.Name);
            return stems.TryGetValue(SharedMaterialVariant(me.Key, dark, sc), out string stem) ? folder + "/Materials/Shared/" + stem + ".mat" : null;
        }

        /// PropParts on @p mapRoot, or on the open scene's root of @p m.
        static void HideParts(WorldManifest m, ImportSummary sum, GameObject mapRoot = null)
        {
            if (mapRoot == null) mapRoot = MapRoots.All(EditorSceneManager.GetActiveScene()).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            string line = mapRoot != null ? PropParts.ApplyTo(mapRoot, m) : null;
            if (line != null) sum.warnings.Add(line);
        }

        /// True when every mesh material of @p e is one the game never draws (Build.UndrawnAmats: the import drops those meshes).
        internal static bool NeverDrawn(string folder, WorldManifest.ModelEntry e)
        {
            string path = folder + "/" + e.Materials;
            if (e.Materials == null || !File.Exists(path)) return false;
            List<MaterialsFile.MaterialEntry> used = MaterialsFile.Parse(File.ReadAllText(path), path).Materials.Where(x => x.UsedByMeshes).ToList();
            return used.Count > 0 && used.All(x => Build.UndrawnAmats.Contains(x.Amat));
        }

        internal static Dictionary<string, List<int>> GlbNodeMaterials(string glbPath) { return Build.GlbNodeMaterials(glbPath); }

        /// Writes the summary to the log: warnings, errors, PLAN and PROBE lines.
        public static void Log(ImportSummary sum)
        {
            foreach (string w in sum.warnings) Debug.Log("CASTLEMIST warning: " + w);
            foreach (string e in sum.errors) Debug.LogError("CASTLEMIST error: " + e);
            Debug.Log("CASTLEMIST colliderParts=" + sum.colliderParts + " warnings=" + sum.warnings.Count +
                      " errors=" + sum.errors.Count + " seconds=" + sum.seconds.ToString("F1"));
            if (sum.shaderLine != null) Debug.Log(sum.shaderLine);
            if (sum.probeLine != null) Debug.Log(sum.probeLine);
            if (sum.terrainCheckLine != null) Debug.Log(sum.terrainCheckLine);
            if (sum.envLine != null) Debug.Log(sum.envLine);
            if (sum.particleSystems > 0) Debug.Log("CASTLEMIST particleSystems=" + sum.particleSystems);
            if (sum.particleFields > 0) Debug.Log("CASTLEMIST particleFields=" + sum.particleFields);
            if (sum.decals > 0) Debug.Log("CASTLEMIST decals=" + sum.decals);
            if (sum.clouds > 0) Debug.Log("CASTLEMIST clouds=" + sum.clouds);
            if (sum.skyCards > 0) Debug.Log("CASTLEMIST skyCards=" + sum.skyCards);
            if (sum.stars > 0) Debug.Log("CASTLEMIST stars=" + sum.stars);
            if (sum.demolishables > 0) Debug.Log("CASTLEMIST demolishables=" + sum.demolishables);
            if (sum.soundProps > 0) Debug.Log("CASTLEMIST soundProps=" + sum.soundProps);
            if (sum.doors > 0) Debug.Log("CASTLEMIST doors=" + sum.doors);
            if (sum.mapLights + sum.modelLights > 0) Debug.Log("CASTLEMIST mapLights=" + sum.mapLights + " modelLights=" + sum.modelLights);
            Debug.Log(sum.PlanLine());
            Debug.Log(sum.CountsLine());
        }

        /// An instance's rotation and scale, on top of its prefab root's own: Unity leaves the
        /// axis conversion (90 degrees about X) on the root of some .fbx files instead of baking
        /// it (map 506592's cloth ropes 71804 / 71749, rooted at an armature that deforms no mesh),
        /// and setting the rotation alone laid them flat. Identity for every other model there.
        public static void Place(GameObject go, GameObject prefab, Quaternion r, float s)
        {
            go.transform.localRotation = r * prefab.transform.localRotation;
            go.transform.localScale = prefab.transform.localScale * s;
        }

        /// Each SkinnedMeshRenderer's localBounds set to what @p ac's clips sweep, sampled on a
        /// hidden copy: the bind-pose box frustum-culled a mesh its clip carries far from it
        /// (506586_158's "On" swings ~21500 units around a ~1900 unit box, 2026-10-25).
        public static void FitSkinnedBounds(GameObject go, RuntimeAnimatorController ac)
        {
            SkinnedMeshRenderer[] orig = go.GetComponentsInChildren<SkinnedMeshRenderer>(true);
            if (orig.Length == 0 || ac == null || ac.animationClips.Length == 0) return;
            GameObject copy = Object.Instantiate(go);
            copy.hideFlags = HideFlags.HideAndDontSave;
            try
            {
                SkinnedMeshRenderer[] smrs = copy.GetComponentsInChildren<SkinnedMeshRenderer>(true);
                var box = new Bounds[smrs.Length];
                var seen = new bool[smrs.Length];
                var baked = new Mesh();
                foreach (AnimationClip clip in ac.animationClips.Distinct())
                {
                    int steps = Mathf.Clamp(Mathf.CeilToInt(clip.length * 10f), 30, 600);
                    for (int k = 0; k <= steps; ++k)
                    {
                        clip.SampleAnimation(copy, clip.length * k / steps);
                        for (int j = 0; j < smrs.Length; ++j)
                        {
                            SkinnedMeshRenderer s = smrs[j];
                            if (s.sharedMesh == null) continue;
                            s.BakeMesh(baked, true);
                            // localBounds is in the root bone's space (the renderer's own without one).
                            Matrix4x4 m = (s.rootBone != null ? s.rootBone : s.transform).worldToLocalMatrix * s.transform.localToWorldMatrix;
                            foreach (Vector3 v in baked.vertices)
                            {
                                Vector3 p = m.MultiplyPoint3x4(v);
                                if (!seen[j]) { box[j] = new Bounds(p, Vector3.zero); seen[j] = true; }
                                else box[j].Encapsulate(p);
                            }
                        }
                    }
                }
                Object.DestroyImmediate(baked);
                for (int j = 0; j < orig.Length && j < smrs.Length; ++j)
                {
                    if (!seen[j]) continue;
                    box[j].Encapsulate(orig[j].localBounds);
                    box[j].Expand(box[j].size * 0.02f);
                    if (orig[j].localBounds != box[j]) { Undo.RecordObject(orig[j], "Fit skinned bounds"); orig[j].localBounds = box[j]; }
                }
            }
            finally { Object.DestroyImmediate(copy); }
        }

        sealed partial class Build
        {
            readonly string root;
            readonly WorldManifest m;
            readonly ImportSummary sum;
            public readonly List<string> Times = new List<string>();
            public float UnityScale = 0.0254f;   // the import's unityScale (materials: depth distances)
            MaterialContext ctx;
            // Per model position in models[] (what instances and records name): name -> material, the prefab.
            readonly Dictionary<int, Dictionary<string, Material>> modelMats = new Dictionary<int, Dictionary<string, Material>>();
            // Per model: each built material's materials.json entry (its constAnims, for the clips).
            readonly Dictionary<int, Dictionary<Material, MaterialsFile.MaterialEntry>> modelEntries =
                new Dictionary<int, Dictionary<Material, MaterialsFile.MaterialEntry>>();
            // Per model: the material of each materials.json entry, by index (= the glb's material index;
            // null for a particle-only entry), for AssignByGlb.
            readonly Dictionary<int, List<Material>> modelByIndex = new Dictionary<int, List<Material>>();
            readonly Dictionary<int, GameObject> prefabs = new Dictionary<int, GameObject>();
            readonly Dictionary<string, RuntimeAnimatorController> controllers = new Dictionary<string, RuntimeAnimatorController>();
            readonly Dictionary<string, Material> terrainMats = new Dictionary<string, Material>();
            readonly Dictionary<string, Material> waterMats = new Dictionary<string, Material>();
            GameObject mapRoot;
            FoliageImporter foliage;
            readonly ImportOptions opts;
            bool UnityTerrainMode { get { return opts.terrain == TerrainMode.UnityTerrain; } }

            public Build(string root, WorldManifest m, ImportSummary sum, ImportOptions opts)
            {
                this.root = root; this.m = m; this.sum = sum; this.opts = opts;
            }

            // World-foliage D8: the bins read and planned, the tree prefabs saved.
            public void FoliagePrefabs()
            {
                foliage = new FoliageImporter(root, m, sum, prefabs, opts);
                foliage.Prefabs();
            }

            // World-foliage D8, Unity Terrain mode: the tiles and the terrain frame check.
            public void UnityTerrain(float unityScale)
            {
                if (!UnityTerrainMode) return;
                TerrainBuilder.Result r = TerrainBuilder.Build(root, m, unityScale, opts, foliage.Plan, foliage.TreePrefabs, prefabs, sum);
                Debug.Log(r.FilesLine);
                string line;
                sum.terrainCheckOk = TerrainBuilder.CheckFrame(r.Tiles, m.UnityTerrain.Check, unityScale, out line);
                sum.terrainCheckLine = line;
                if (!sum.terrainCheckOk) sum.errors.Add("terrain frame check failed: " + line);
                if (opts.ground == GroundMode.MicroSplat)
                {
                    var notes = new List<string>();
                    string done = WorldTools.MicroSplat != null ? WorldTools.MicroSplat.Apply(root, m, r.Tiles, notes) : null;
                    if (WorldTools.MicroSplat == null) notes.Add("MicroSplat is not in this project");
                    sum.warnings.Add("ground: " + (done ?? "kept Castlemist's own ground"));
                    foreach (string n in notes) sum.warnings.Add("ground: " + n);
                }
            }

            /// Runs one step and records its report row (ImportReport). 2026-11-19 (exhaustive importer WP03): a
            /// non-core step that throws is reported as failed and the import goes on; a core step (fbxSettings,
            /// materials, modelImport, prefabs, scene) still stops it, after its row is recorded.
            /// The material context the materials step made (its coverage rows), or null before it ran.
            public MaterialContext Context { get { return ctx; } }

            public void Timed(string name, Action a)
            {
                var sw = Stopwatch.StartNew();
                var row = new ImportReport.StepRow { Name = name };
                int w0 = sum.warnings.Count, e0 = sum.errors.Count;
                sum.report.Steps.Add(row);
                try { a(); }
                catch (Exception ex)
                {
                    row.Status = "failed";
                    Exception inner = ex.InnerException ?? ex;
                    row.Error = inner.GetType().Name + ": " + inner.Message;
                    if (ImportReport.CoreSteps.Contains(name)) throw;
                    sum.errors.Add(name + ": step failed: " + row.Error);
                    Debug.LogException(ex);
                }
                finally
                {
                    row.Seconds = sw.Elapsed.TotalSeconds;
                    row.Warnings = sum.warnings.Count - w0;
                    row.Errors = sum.errors.Count - e0;
                    Times.Add(name + "=" + sw.Elapsed.TotalSeconds.ToString("F1") + "s");
                }
            }

            /// A step this run leaves out, with why (it shows in the report instead of silently missing).
            public void Skipped(string name, string why)
            {
                sum.report.Steps.Add(new ImportReport.StepRow { Name = name, Status = "skipped", Error = why });
            }

            string P(string rel) { return root + "/" + rel.Replace('\\', '/'); }

            bool Exists(string rel, string what)
            {
                if (rel != null && File.Exists(P(rel))) return true;
                sum.errors.Add(what + ": missing file " + (rel == null ? "(none named)" : P(rel)));
                return false;
            }

            static void EnsureFolder(string path)
            {
                if (AssetDatabase.IsValidFolder(path)) return;
                int slash = path.LastIndexOf('/');
                EnsureFolder(path.Substring(0, slash));
                AssetDatabase.CreateFolder(path.Substring(0, slash), path.Substring(slash + 1));
            }

            /// True when a skin joint of the model's .glb has a scale other than 1 (TRS or matrix):
            /// GW2 binds many static props to one scaled joint (map 506592's rock 90608: 3280.66)
            /// that the inverse bind matrix cancels. Blender cannot keep that scale in the bone's
            /// rest, so the .fbx mesh sits at 1 / scale and only the rig restores it; imported
            /// without the rig (None) such a model is that small. False when the .glb is unreadable.
            bool NeedsRig(WorldManifest.ModelEntry e)
            {
                if (e.Glb == null || !File.Exists(P(e.Glb))) return false;
                try
                {
                    using (var br = new BinaryReader(File.OpenRead(P(e.Glb))))
                    {
                        if (br.ReadUInt32() != 0x46546C67) return false;   // "glTF"
                        br.ReadUInt32(); br.ReadUInt32();
                        int len = (int)br.ReadUInt32();
                        if (br.ReadUInt32() != 0x4E4F534A) return false;   // "JSON"
                        var gltf = MiniJson.Parse(System.Text.Encoding.UTF8.GetString(br.ReadBytes(len))) as Dictionary<string, object>;
                        var nodes = gltf != null && gltf.TryGetValue("nodes", out object n) ? n as List<object> : null;
                        var skins = gltf != null && gltf.TryGetValue("skins", out object s) ? s as List<object> : null;
                        if (nodes == null || skins == null) return false;
                        foreach (object sk in skins)
                        {
                            if (!(sk is Dictionary<string, object> skin) || !skin.TryGetValue("joints", out object j) || !(j is List<object> joints))
                                continue;
                            foreach (object ji in joints)
                            {
                                int k = Convert.ToInt32(ji);
                                if (k < 0 || k >= nodes.Count || !(nodes[k] is Dictionary<string, object> node)) continue;
                                // A placeholder joint ("Invalid": scale 0, rotation (0, 0, 0, 0); map 506592's
                                // ground covers 1391982-1391988) is no rig: skinned through it every vertex collapses.
                                if (node.TryGetValue("rotation", out object ro) && ro is List<object> rv && rv.Count == 4 &&
                                    rv.All(c => Math.Abs(Convert.ToDouble(c)) < 1e-9)) continue;
                                if (node.TryGetValue("scale", out object sc) && sc is List<object> sv)
                                {
                                    if (sv.Any(c => Math.Abs(Convert.ToDouble(c)) < 1e-6)) continue;
                                    foreach (object c in sv) if (Math.Abs(Convert.ToDouble(c) - 1.0) > 1e-3) return true;
                                }
                                if (node.TryGetValue("matrix", out object mx) && mx is List<object> mv && mv.Count == 16)
                                    for (int col = 0; col < 3; ++col)
                                    {
                                        double x = Convert.ToDouble(mv[col * 4]), y = Convert.ToDouble(mv[col * 4 + 1]), z = Convert.ToDouble(mv[col * 4 + 2]);
                                        if (Math.Abs(Math.Sqrt(x * x + y * y + z * z) - 1.0) > 1e-3) return true;
                                    }
                            }
                        }
                    }
                }
                catch (Exception ex) when (ex is IOException || ex is FormatException || ex is InvalidCastException || ex is OverflowException)
                {
                    sum.warnings.Add("model " + e.FileId + ": .glb not read for its rig (" + ex.Message + "): imported without it");
                }
                return false;
            }

            public static string Safe(string s)
            {
                char[] bad = Path.GetInvalidFileNameChars();
                var c = s.Select(ch => bad.Contains(ch) || ch == '|' ? '_' : ch).ToArray();
                return new string(c);
            }

            /// RefreshModels (2026-10-25): only these model fileIds' assets and instances; null: all.
            public HashSet<long> Only;
            bool Skip(WorldManifest.ModelEntry e) { return Only != null && !Only.Contains(e.FileId); }

            IEnumerable<string> AllFbx()
            {
                foreach (WorldManifest.ModelEntry e in m.Models) if (e.Ok && e.Fbx != null && !Skip(e)) yield return P(e.Fbx);
                if (Only != null) yield break;
                foreach (WorldManifest.CellEntry c in m.Cells) if (c.Fbx != null) yield return P(c.Fbx);
                if (m.FrameProbe != null && m.FrameProbe.Fbx != null) yield return P(m.FrameProbe.Fbx);
            }

            /// GW2 helper shapes left out on purpose: AMAT 46230 ("PlacementDiffuse", the placement shells of
            /// fish schools and emitters, 81370 / 343537) paints one flat lit colour and has no texture. Whether
            /// the client hides those meshes is not read (gw2-proofs-materials.md, "Materials without a pass").
            internal static readonly HashSet<long> UndrawnAmats = new HashSet<long> { 46230 };

            /// Each renderer's materials from the glb it came from (2026-10-25): the node of its name lists a
            /// material index per primitive (= Blender's material slots, in order). Name remapping cannot
            /// tell apart materials of one name: Blender suffixes ".001" in the order meshes first use
            /// them, not the material list's (81433's hull "Mat_20041" took the props atlas of its namesake).
            /// Returns how many renderers changed. A node not found, or a slot count that differs, is left.
            public static int AssignByGlb(GameObject inst, string glbPath, List<Material> byIndex)
            {
                var nodes = GlbNodeMaterials(glbPath);
                if (nodes == null) return 0;
                int n = 0;
                foreach (Renderer r in inst.GetComponentsInChildren<Renderer>(true))
                {
                    if (r is ParticleSystemRenderer || !nodes.TryGetValue(r.name, out List<int> idx)) continue;
                    Material[] cur = r.sharedMaterials;
                    if (cur.Length != idx.Count) continue;
                    var want = new Material[cur.Length];
                    bool differs = false;
                    for (int k = 0; k < cur.Length; ++k)
                    {
                        int mi = idx[k];
                        want[k] = mi >= 0 && mi < byIndex.Count && byIndex[mi] != null ? byIndex[mi] : cur[k];
                        differs |= want[k] != cur[k];
                    }
                    if (!differs) continue;
                    r.sharedMaterials = want;
                    ++n;
                }
                return n;
            }

            /// The glb's node name -> the material index of each primitive of its mesh (-1: none); null
            /// when the file does not read.
            public static Dictionary<string, List<int>> GlbNodeMaterials(string glbPath)
            {
                try
                {
                    byte[] b = File.ReadAllBytes(glbPath);
                    if (b.Length < 20 || BitConverter.ToUInt32(b, 0) != 0x46546C67) return null;   // "glTF"
                    int len = (int)BitConverter.ToUInt32(b, 12);
                    var j = MiniJson.Parse(System.Text.Encoding.UTF8.GetString(b, 20, len)) as Dictionary<string, object>;
                    if (j == null || !(j.TryGetValue("nodes", out object no) && no is List<object> nodes) ||
                        !(j.TryGetValue("meshes", out object mo) && mo is List<object> meshes)) return null;
                    var r = new Dictionary<string, List<int>>(StringComparer.Ordinal);
                    foreach (object o in nodes)
                    {
                        if (!(o is Dictionary<string, object> node) || !node.TryGetValue("mesh", out object mi) || !node.TryGetValue("name", out object nm)) continue;
                        int mesh = Convert.ToInt32(mi);
                        if (mesh < 0 || mesh >= meshes.Count || !(meshes[mesh] is Dictionary<string, object> md) ||
                            !(md.TryGetValue("primitives", out object po) && po is List<object> prims)) continue;
                        var idx = new List<int>();
                        foreach (object p in prims)
                            idx.Add(p is Dictionary<string, object> pd && pd.TryGetValue("material", out object mat) ? Convert.ToInt32(mat) : -1);
                        r[nm as string ?? ""] = idx;
                    }
                    return r;
                }
                catch (Exception) { return null; }
            }

            /// GW2 cloth (2026-10-25): the export writes a model's "cloth_<k>" meshes unskinned, so they
            /// stayed put while the rig animated (231336's sails while the ship is demolished). Each is
            /// moved under the skin bone nearest its bounds' centre at the bind pose (world kept): it
            /// follows that bone. Which bone GW2's cloth hangs from (ModelClothData) is not read.
            public static int AttachCloth(GameObject inst)
            {
                var bones = new HashSet<Transform>();
                foreach (SkinnedMeshRenderer s in inst.GetComponentsInChildren<SkinnedMeshRenderer>(true))
                    foreach (Transform b in s.bones) if (b != null) bones.Add(b);
                if (bones.Count == 0) return 0;
                int n = 0;
                foreach (MeshRenderer r in inst.GetComponentsInChildren<MeshRenderer>(true))
                {
                    if (!r.name.StartsWith("cloth", StringComparison.OrdinalIgnoreCase)) continue;
                    Vector3 c = r.bounds.center;
                    Transform best = null;
                    float bd = float.MaxValue;
                    foreach (Transform b in bones)
                    {
                        float d = (b.position - c).sqrMagnitude;
                        if (d < bd) { bd = d; best = b; }
                    }
                    if (best == null || r.transform.IsChildOf(best)) continue;
                    r.transform.SetParent(best, true);
                    ++n;
                }
                return n;
            }

            /// Removes @p inst's renderers whose every material is in UndrawnAmats.
            public static int RemoveUndrawn(GameObject inst, Dictionary<Material, MaterialsFile.MaterialEntry> entries)
            {
                if (entries == null) return 0;
                int n = 0;
                foreach (Renderer r in inst.GetComponentsInChildren<Renderer>(true))
                {
                    if (r is ParticleSystemRenderer) continue;
                    Material[] ms = r.sharedMaterials;
                    if (ms.Length == 0 || !ms.All(mt => mt != null && entries.TryGetValue(mt, out var me) && UndrawnAmats.Contains(me.Amat))) continue;
                    Object.DestroyImmediate(r, true);
                    ++n;
                }
                return n;
            }

            static AnimationClip FindClip(string fbx, string clip)
            {
                foreach (AnimationClip c in AssetDatabase.LoadAllAssetsAtPath(fbx).OfType<AnimationClip>())
                {
                    if (c.name.StartsWith("__preview__", StringComparison.Ordinal)) continue;
                    if (c.name == clip || c.name.EndsWith("|" + clip, StringComparison.Ordinal)) return c;
                }
                return null;
            }

            public GameObject MapRootObject { get { return mapRoot; } }

            /// The door models' controllers (Controllers/<fileId>_Door.controller, from their Open / Close clips
            /// with the material curves), by model index; RefreshModels rebuilds them for its models alone.
            public Dictionary<int, AnimatorController> DoorControllers()
            {
                var models = new Dictionary<int, AnimatorController>();
                for (int k = 0; k < m.Models.Count; ++k)
                {
                    WorldManifest.ModelEntry e = m.Models[k];
                    if (Skip(e) || !ProximityDoors.Has(e.Clips) || Demolishables.Has(e.Clips) || e.Fbx == null) continue;
                    AnimationClip open = FindClip(P(e.Fbx), ProximityDoors.OpenClip), close = FindClip(P(e.Fbx), ProximityDoors.CloseClip);
                    if (open == null || close == null) { sum.warnings.Add("doors: model " + e.FileId + ": no Open / Close clip in its FBX"); continue; }
                    EnsureFolder(root + "/Controllers");
                    models[k] = ProximityDoors.BuildController(root + "/Controllers/" + e.AssetId + "_Door.controller",
                                                               WithConstants(k, e, open, ProximityDoors.OpenClip),
                                                               WithConstants(k, e, close, ProximityDoors.CloseClip));
                    // 2026-10-27: a haunted door's Lurk / Unlurk too (Controllers/<fileId>_<clip>.anim, which
                    // HauntedDoors takes over the FBX's): 499261's vines grow in by Unlurk's UV animation.
                    foreach (string part in new[] { "Lurk", "Unlurk" })
                    {
                        AnimationClip c = FindClip(P(e.Fbx), part);
                        if (c != null) WithConstants(k, e, c, part);
                    }
                }
                return models;
            }

            const string PropCollidersName = "PropColliders";

        }
    }

    public sealed class ImportWorldWindow : EditorWindow
    {
        DefaultAsset folder;
        float unityScale = (float)WorldManifest.DefaultUnityScale;
        const string SkipModelsPref = "Castlemist.ImportWorld.SkipModels";
        ImportOptions opts;   // made in OnEnable: EditorPrefs cannot be read from a field initializer
        string loadedFor;
        string status = "";
        Vector2 scroll;

        // A normal (dockable, resizable) window with its options in a scroll view: as a fixed-size
        // utility window the options ran past its bottom edge and the Import button could not be
        // reached on a small screen (2026-10-23). It opens inside the main editor window.
        public static void Open()
        {
            var w = GetWindow<ImportWorldWindow>(false, "Castlemist: Import World", true);
            w.minSize = new Vector2(360, 240);
            w.maxSize = new Vector2(4000, 4000);   // a stored 0 x 0 maximum pinned it to its minimum, unresizable
            if (w.docked) return;
            Place(w);
            EditorApplication.delayCall += () => { if (w != null && !w.docked) Place(w); };   // a new window's first layout resets it
        }

        /// At least 460 x 520, inside the main editor window.
        static void Place(EditorWindow w)
        {
            Rect main = EditorGUIUtility.GetMainWindowPosition();
            Rect r = w.position;
            r.width = Mathf.Min(Mathf.Max(r.width, 460f), main.width - 40f);
            r.height = Mathf.Min(Mathf.Max(r.height, 520f), main.height - 80f);
            r.x = Mathf.Clamp(r.x, main.x + 20f, main.xMax - r.width - 20f);
            r.y = Mathf.Clamp(r.y, main.y + 40f, main.yMax - r.height - 20f);
            w.position = r;
        }

        // A window left open across a script reload can come back without its options
        // (not serialized): make them again rather than throw on every repaint.
        void OnEnable()
        {
            if (opts == null) opts = new ImportOptions { skipModels = EditorPrefs.GetString(SkipModelsPref, ""), distance = Performance.Distance() };
            if (status == null) status = "";
        }

        void OnGUI()
        {
            OnEnable();
            scroll = EditorGUILayout.BeginScrollView(scroll);
            Body();
            EditorGUILayout.EndScrollView();
        }

        void Body()
        {
            EditorGUILayout.HelpBox("Pick a castlemist world export folder (it must hold manifest.json) that has been copied under Assets/.", MessageType.None);
            folder = (DefaultAsset)EditorGUILayout.ObjectField("Export folder", folder, typeof(DefaultAsset), false);
            string path = folder != null ? AssetDatabase.GetAssetPath(folder) : null;
            if (path != loadedFor)
            {
                loadedFor = path;
                status = "";
                if (path != null && File.Exists(path + "/manifest.json"))
                {
                    try { unityScale = (float)WorldManifest.Parse(File.ReadAllText(path + "/manifest.json")).UnityScale; }
                    catch (ManifestException e) { status = e.Message; }
                }
            }
            unityScale = EditorGUILayout.FloatField(new GUIContent("Unity scale",
                "Unity units per map unit, on the GW2_<fileId> root. Default from the manifest: 0.0254, which is real size: one map unit is one inch."), unityScale);
            bool ms = WorldTools.MicroSplat != null;
            int ground = EditorGUILayout.Popup(new GUIContent("Terrain",
                "Mesh: the cells' terrain meshes and MeshColliders. Unity Terrain: one Terrain per 4 x 4-chunk tile with the baked " +
                "albedo as its one layer, Unity details and Terrain trees (world-foliage D8). Quest stays on Mesh." +
                (ms ? " MicroSplat: the same Unity Terrain with the game's own ground textures, sharp up close. PC only." : "")),
                opts.terrain == TerrainMode.UnityTerrain && ms && opts.ground == GroundMode.MicroSplat ? 2 : (int)opts.terrain,
                ms ? new[] { "Mesh", "Unity Terrain (baked layer)", "Unity Terrain (MicroSplat)" } : new[] { "Mesh", "Unity Terrain (baked layer)" });
            opts.terrain = ground == 0 ? TerrainMode.Mesh : TerrainMode.UnityTerrain;
            opts.ground = ground == 2 ? GroundMode.MicroSplat : GroundMode.Castlemist;
            if (MochieWater.Find() != null)
                opts.water = (WaterMode)EditorGUILayout.Popup(new GUIContent("Water",
                    "Castlemist: the map's water, made to look like the game. Mochie: the same water on Mochie's water shader, in the map's colours. PC only."),
                    (int)opts.water, new[] { "Castlemist", "Mochie" });
            opts.foliage = (FoliageMode)EditorGUILayout.Popup(new GUIContent("Foliage",
                "Off; Collider trees (the zone trees that have a havk collider); Trees (every tree); All (trees, grass and plants)."),
                (int)opts.foliage, new[] { "Off", "Collider trees", "Trees", "All" });
            opts.density = EditorGUILayout.Slider(new GUIContent("Density",
                "Keeps a placement when fmix32(placement) < density x 2^32; trees with a collider are always kept (D9)."), opts.density, 0f, 1f);
            EditorGUI.BeginChangeCheck();
            opts.distance = EditorGUILayout.Slider(new GUIContent("Distance",
                "Multiplies every fade distance (fadeFar x the manifest's fadeQualityScale), for the LODGroup culls and the Terrain distances (D9). Remembered: Refresh uses it too."),
                opts.distance, ImportOptions.MinDistance, ImportOptions.MaxDistance);
            if (EditorGUI.EndChangeCheck()) EditorPrefs.SetFloat(Performance.DistancePref, opts.distance);
            EditorGUI.BeginChangeCheck();
            opts.skipModels = EditorGUILayout.TextField(new GUIContent("Skip models",
                "Model fileIds not to place, comma separated (e.g. 3132765: the Mists vault's slabs over the walkway). Remembered."),
                opts.skipModels ?? "");
            if (EditorGUI.EndChangeCheck()) EditorPrefs.SetString(SkipModelsPref, opts.skipModels);
            opts.shader = (ShaderMode)EditorGUILayout.Popup(new GUIContent("Shader",
                "Poiyomi: Poiyomi Pro / Toon (Realistic lighting; Flat for particle-like materials). " +
                "Castlemist GW2: castlemist's own Castlemist/GW2 (one shader, no keywords) and GW2 Particle (VRC Light Volumes; tools/unity/Castlemist/Shaders)."),
                (int)opts.shader, new[] { "Poiyomi", "Castlemist GW2" });
            EditorGUILayout.LabelField("Scene look (manifest.environment; UNPROVEN readings)", EditorStyles.boldLabel);
            opts.tessellateCloth = EditorGUILayout.Toggle(new GUIContent("Tessellate cloth (PC)",
                "GW2 cloth (banners) on Castlemist/GW2 Tessellated: the wave subdivided on the GPU, smoother. Not on Quest."), opts.tessellateCloth);
            if (RedSimWeather.Found())
                opts.weather = EditorGUILayout.Toggle(new GUIContent("RedSim rain and snow",
                    "Puts your RED_SIM rain, snow and fog over the whole map, with Castlemist's weather controls. PC only."), opts.weather);
            opts.propSounds = EditorGUILayout.Toggle(new GUIContent("Prop and weather sounds",
                "Torches, waterfalls, machines and rain play their sound where they stand. Turn off for a quiet map."), opts.propSounds);
            opts.haze = EditorGUILayout.Toggle(new GUIContent("Haze volume (GW2 height fog)",
                "The Castlemist/GW2 Haze cube: GW2's distance + height haze per pixel (needs the camera depth texture; Unity fog off). Not on Quest."), opts.haze);
            opts.fog = EditorGUILayout.Toggle(new GUIContent("Fog (fallback)", "Unity Linear fog from environment.haze (distRange x Unity scale, one colour; no height fog), " +
                "when the haze volume is off or cannot be made."), opts.fog);
            opts.ambient = EditorGUILayout.Toggle(new GUIContent("Ambient", "Trilight sky / equator / ground from the fill lights environment.lights[1..]."), opts.ambient);
            opts.post = EditorGUILayout.Toggle(new GUIContent("Post-processing",
                "Post Processing Stack v2 (com.unity.postprocessing): global volume on the PostProcessing layer, Bloom, Color Grading " +
                "(saturation, tint, the clut LUT), MSVO ambient occlusion; a PostProcessLayer on the reference camera. Not on Quest."), opts.post);
            opts.lightVolumes = EditorGUILayout.Toggle(new GUIContent("Light Volumes",
                "VRC Light Volumes (red.sim.lightvolumes): one volume per cell; needs Castlemist > Bake Lighting and Occlusion (Unity / Bakery)."), opts.lightVolumes);
            opts.reflectionProbes = EditorGUILayout.Toggle(new GUIContent("Reflection probes",
                "A baked box-projected reflection probe per cell (" + opts.reflectionResolution + " px); default reflection from the sky."), opts.reflectionProbes);
            opts.occlusion = EditorGUILayout.Toggle(new GUIContent("Occlusion and GI flags",
                "Occluder on opaque, occludee on everything static, ContributeGI with Light Probes GI on opaque and cutout; an OcclusionArea over the map."), opts.occlusion);
            if (GUILayout.Button(new GUIContent("Quest preset", "Terrain Mesh, Foliage Collider trees, Distance 0.5 (D9); no post-processing, " +
                                                                "128 px reflection probes, a smaller light volume budget; keeps the Shader.")))
            {
                ShaderMode keep = opts.shader;
                string skipKeep = opts.skipModels;
                opts = ImportOptions.Quest();
                opts.shader = keep;
                opts.skipModels = skipKeep;
            }
            using (new EditorGUI.DisabledScope(path == null))
            {
                if (GUILayout.Button("Import"))
                {
                    if (!EditorSceneManager.SaveCurrentModifiedScenesIfUserWantsTo()) return;
                    try
                    {
                        ImportSummary s = WorldImporter.Import(path, unityScale, opts);
                        WorldImporter.Log(s);
                        status = s.PlanLine() + "\n" + s.CountsLine() + "\n" + (s.probeLine ?? "no probe") + "\n" + (s.terrainCheckLine ?? "") + "\n" + (s.envLine ?? "") + "\n" + s.warnings.Count + " warnings, " + s.errors.Count + " errors (see the Console)";
                    }
                    catch (Exception e)
                    {
                        status = "Import failed: " + e.Message;
                        Debug.LogException(e);
                    }
                }
            }
            if (status.Length > 0) EditorGUILayout.HelpBox(status, MessageType.Info);
        }
    }
}
