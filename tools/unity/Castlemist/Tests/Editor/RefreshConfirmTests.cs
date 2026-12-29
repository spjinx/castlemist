// castlemist world import, Unity EditMode tests (2026-12-05, R15-8): Refresh Open World Scene In Place and
// Terrain Holes (in place) driven through their menus and entry points with an injected decision provider
// (RefreshDialogs), with batch mode switched on and off. Window > General > Test Runner > EditMode >
// Castlemist.Editor.Tests.
//
// Each test writes a small export into a temporary Assets folder: manifest.json (map 990000007, which no GW2 API
// map id and no real map uses; the same text as Tests~ EditModeFixtureManifest), a holes PNG for tile 0_0, two
// TerrainData assets, and a saved scene with the map root, its cells, its record of the last build and the
// terrain tiles. The refresh's asset, lighting and UdonSharp steps are excluded with WorldImporter.RefreshStepFilter
// (they would write into the project); the Apply / Keep / Cancel gate is applied before the filter, and the tests
// assert which steps ran, were kept or were excluded. The folder, the test's report folder and the scene setup are
// put back afterwards; a test is skipped (Inconclusive) when an open scene has unsaved changes, so nothing is lost.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace Castlemist.Tests
{
    public class RefreshConfirmTests
    {
        const long MapId = 990000007;
        const string RootName = "GW2_990000007";
        const int Res = 32;   // heightmapResolution 33

        // Kept identical to tools/unity/Tests~/Tests.cs EditModeFixtureManifest (checked there by dotnet).
        const string Manifest = @"{""format"":""castlemist-world"",""version"":1,
 ""map"":{""fileId"":990000007,""bounds"":null},
 ""models"":[],
 ""cells"":[{""id"":""0_0"",""origin"":[0,0,0],""instances"":[]},{""id"":""1_0"",""origin"":[1000,0,0],""instances"":[]}],
 ""unityTerrain"":{""tileChunks"":1,""heightmapResolution"":33,""detailResolution"":32,""heightRange"":{""min"":0,""max"":100},
  ""tiles"":[{""id"":""0_0"",""chunks"":[0,0,0,0],""position"":[0,0,0],""size"":[100,100,100],""heights"":""terrain/0_0_heights.raw"",""albedo"":""terrain/0_0_albedo.png"",""holes"":""terrain/0_0_holes.png""},
            {""id"":""1_0"",""chunks"":[1,0,1,0],""position"":[100,0,0],""size"":[100,100,100],""heights"":""terrain/1_0_heights.raw"",""albedo"":""terrain/1_0_albedo.png""}]},
 ""light"":null,""water"":null,""frameProbe"":null,""sky"":null,""spawn"":null,
 ""warnings"":[]}";

        // The steps that stay inside the test folder and scene.
        static readonly HashSet<string> Allowed = new HashSet<string> { "cells", "instances", "foliage", "cellColliders", "terrainHoles", "holes", "cellRecord" };

        string folder, scenePath, pngPath, reportDir;
        bool reportExisted;
        UnityEditor.SceneManagement.SceneSetup[] setup;   // not Castlemist.SceneSetup
        Scene scene;
        GameObject root;
        TerrainData td0, td1;
        readonly List<Scene> extraScenes = new List<Scene>();
        int asked;
        RefreshPlan lastPlan;

        // ---- fixture

        // The export's holes for tile 0_0: four hole cells in row 0.
        static bool[,] PngGrid()
        {
            var g = Solid();
            for (int x = 0; x < 4; ++x) g[0, x] = false;
            return g;
        }

        // Hand-painted holes: @p n hole cells in row @p row.
        static bool[,] Painted(int row, int n)
        {
            var g = Solid();
            for (int x = 0; x < n; ++x) g[row, x] = false;
            return g;
        }

        static bool[,] Solid()
        {
            var g = new bool[Res, Res];
            for (int z = 0; z < Res; ++z) for (int x = 0; x < Res; ++x) g[z, x] = true;
            return g;
        }

        static void WritePng(string path, bool[,] g)
        {
            var tex = new Texture2D(Res, Res, TextureFormat.RGBA32, false);
            var px = new Color32[Res * Res];
            for (int y = 0; y < Res; ++y) for (int x = 0; x < Res; ++x) px[y * Res + x] = g[y, x] ? new Color32(255, 255, 255, 255) : new Color32(0, 0, 0, 255);
            tex.SetPixels32(px);
            tex.Apply();
            File.WriteAllBytes(path, tex.EncodeToPNG());
            Object.DestroyImmediate(tex);
        }

        static bool Same(bool[,] a, bool[,] b)
        {
            if (a.GetLength(0) != b.GetLength(0) || a.GetLength(1) != b.GetLength(1)) return false;
            for (int z = 0; z < a.GetLength(0); ++z) for (int x = 0; x < a.GetLength(1); ++x) if (a[z, x] != b[z, x]) return false;
            return true;
        }

        static bool[,] Holes(TerrainData td) { return td.GetHoles(0, 0, Res, Res); }

        TerrainData MakeTerrainData(string name, bool[,] holes)
        {
            var td = new TerrainData { heightmapResolution = Res + 1 };
            td.size = new Vector3(100, 100, 100);
            td.SetHoles(0, 0, holes);
            AssetDatabase.CreateAsset(td, folder + "/" + name + ".asset");
            return td;
        }

        static GameObject Tile(string name, TerrainData td, Transform parent)
        {
            GameObject go = Terrain.CreateTerrainGameObject(td);
            go.name = name;
            go.transform.SetParent(parent, false);
            return go;
        }

        static Transform Node(Transform parent, string name, Vector3 at)
        {
            var go = new GameObject(name);
            go.transform.SetParent(parent, false);
            go.transform.localPosition = at;
            return go.transform;
        }

        [SetUp]
        public void SetUp()
        {
            for (int i = 0; i < SceneManager.sceneCount; ++i)
                if (SceneManager.GetSceneAt(i).isDirty) Assert.Inconclusive("save or close the open scenes first: these tests replace them for a while");
            setup = EditorSceneManager.GetSceneManagerSetup();
            reportDir = ImportReport.ReportDir(MapId);
            reportExisted = Directory.Exists(reportDir);
            string name = "CastlemistRefreshTest_" + Guid.NewGuid().ToString("N").Substring(0, 8);
            AssetDatabase.CreateFolder("Assets", name);
            folder = "Assets/" + name;
            Directory.CreateDirectory(folder + "/terrain");
            File.WriteAllText(folder + "/manifest.json", Manifest);
            pngPath = folder + "/terrain/0_0_holes.png";
            WritePng(pngPath, PngGrid());

            scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            td0 = MakeTerrainData("Tile_0_0", Painted(5, 3));   // hand-painted: differs from its PNG
            td1 = MakeTerrainData("Tile_1_0", Painted(7, 2));   // hand-painted: the export gives it none
            root = new GameObject(RootName);
            root.transform.localScale = Vector3.one * 0.0254f;
            Transform c00 = Node(root.transform, "Cell_0_0", Vector3.zero);
            Node(Node(c00, "Colliders", Vector3.zero), "MyCollider", Vector3.zero);
            Node(Node(c00, "Foliage", Vector3.zero), "HandTree", Vector3.zero);
            Node(Node(c00, "Props", Vector3.zero), "Mine", Vector3.zero);
            Transform c99 = Node(root.transform, "Cell_9_9", new Vector3(5000, 0, 0));
            Node(c99, "HandEdit", Vector3.zero);
            // The last build placed 0_0, 1_0 (since deleted by hand) and 9_9 (no longer in the export).
            CellRecords.Write(root, MapId, new List<KeyValuePair<string, double[]>>
            {
                new KeyValuePair<string, double[]>("0_0", new double[] { 0, 0, 0 }),
                new KeyValuePair<string, double[]>("1_0", new double[] { 1000, 0, 0 }),
                new KeyValuePair<string, double[]>("9_9", new double[] { 5000, 0, 0 }),
            }, "test");
            var terrain = new GameObject(RootName + "_Terrain");
            Tile("Tile_0_0", td0, terrain.transform);
            Tile("Tile_1_0", td1, terrain.transform);
            scenePath = folder + "/" + RootName + ".unity";
            Assert.That(EditorSceneManager.SaveScene(scene, scenePath), "scene saved");
            Assert.That(scene.isDirty, Is.False);

            asked = 0;
            lastPlan = null;
            WorldImporter.RefreshStepFilter = s => Allowed.Contains(s);
            RefreshDialogs.BatchMode = () => false;
            RefreshDialogs.RefreshProvider = p => throw new AssertionException("the refresh asked without a provider set by the test");
            RefreshDialogs.HolesProvider = p => throw new AssertionException("the holes menu asked without a provider set by the test");
        }

        [TearDown]
        public void TearDown()
        {
            WorldImporter.RefreshStepFilter = null;
            RefreshDialogs.Reset();
            foreach (Scene s in extraScenes) if (s.IsValid() && s.isLoaded) EditorSceneManager.CloseScene(s, true);
            extraScenes.Clear();
            if (setup != null && setup.Length > 0) EditorSceneManager.RestoreSceneManagerSetup(setup);
            else EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects, NewSceneMode.Single);
            if (folder != null) AssetDatabase.DeleteAsset(folder);
            if (folder != null && Directory.Exists(folder)) Directory.Delete(folder, true);
            if (reportDir != null && !reportExisted && Directory.Exists(reportDir)) Directory.Delete(reportDir, true);
        }

        Func<RefreshPlan, RefreshChoice> Answer(RefreshChoice c, Action before = null)
        {
            return p => { ++asked; lastPlan = p; before?.Invoke(); return c; };
        }

        static Func<RefreshPlan, RefreshChoice> NeverAsk(string why)
        {
            return p => throw new AssertionException("asked: " + why);
        }

        Transform Cell(string id) { return root.transform.Find("Cell_" + id); }

        CastlemistCellRecord Record() { return root.GetComponentsInChildren<CastlemistCellRecord>(true).Single(); }

        // Everything as SetUp left it: cells and their content, holes, the record (the same object, the same data).
        void AssertUntouched(CastlemistCellRecord rec, string digest)
        {
            Assert.That(Cell("9_9"), Is.Not.Null, "Cell_9_9 kept");
            Assert.That(Cell("9_9").Find("HandEdit"), Is.Not.Null, "its hand edit kept");
            Assert.That(Cell("1_0"), Is.Null, "Cell_1_0 not built again");
            Assert.That(Cell("0_0").Find("Colliders/MyCollider"), Is.Not.Null);
            Assert.That(Cell("0_0").Find("Foliage/HandTree"), Is.Not.Null);
            Assert.That(Cell("0_0").Find("Props/Mine"), Is.Not.Null);
            Assert.That(Same(Holes(td0), Painted(5, 3)), "tile 0_0's painted holes kept");
            Assert.That(Same(Holes(td1), Painted(7, 2)), "tile 1_0's painted holes kept");
            CastlemistCellRecord now = Record();
            Assert.That(now == rec && now.digest == digest, "the record is the same object with the same data");
            Assert.That(CellRecords.Read(root, MapId, out string problem), Is.Not.Null, problem);
        }

        // ---- the refresh

        [Test]
        public void RefreshApplyRunsThePlan()
        {
            ImportSummary sum = WorldImporter.RefreshOpenScene(null, false, Answer(RefreshChoice.ApplyAll), false);
            Assert.That(asked, Is.EqualTo(1));
            Assert.That(lastPlan.DeleteCells.Select(c => c.Id), Is.EqualTo(new[] { "9_9" }));
            Assert.That(lastPlan.RestoreCells.Select(c => c.Id + ": " + c.Reason), Is.EqualTo(new[] { "1_0: deleted by hand; built again" }));
            Assert.That(lastPlan.Tiles.Select(t => t.Tile), Is.EquivalentTo(new[] { "0_0", "1_0" }));
            Assert.That(lastPlan.HasRecord, lastPlan.RecordProblem);
            Assert.That(Cell("9_9"), Is.Null, "the removed cell is deleted");
            Assert.That(Cell("1_0"), Is.Not.Null, "the cell deleted by hand is built again");
            Assert.That(Cell("1_0").localPosition, Is.EqualTo(new Vector3(1000, 0, 0)));
            Assert.That(Cell("0_0").Find("Props/Mine"), Is.Not.Null, "a kept cell's content is not deleted by the cells step");
            Assert.That(Same(Holes(td0), PngGrid()), "tile 0_0 takes its PNG");
            Assert.That(Same(Holes(td1), Solid()), "tile 1_0 is cleared");
            Dictionary<string, double[]> rec = CellRecords.Read(root, MapId, out string problem);
            Assert.That(rec, Is.Not.Null, problem);
            Assert.That(rec.Keys, Is.EquivalentTo(new[] { "0_0", "1_0" }));
            Assert.That(rec["1_0"][0], Is.EqualTo(1000));
            Assert.That(scene.isDirty, Is.True);
            Assert.That(WorldImporter.LastRefreshSteps, Is.SupersetOf(new[] { "cells=ran", "foliage=ran", "cellColliders=ran", "terrainHoles=ran", "cellRecord=ran", "materials=excluded", "occlusion=excluded" }));
            Assert.That(sum.errors, Is.Empty, string.Join("; ", sum.errors));
            Assert.That(File.Exists(reportDir + "/latest.json"), "the import report is written");
        }

        [Test]
        public void RefreshKeepLeavesCellsContentHolesAndRecord()
        {
            CastlemistCellRecord rec = Record();
            string digest = rec.digest;
            WorldImporter.RefreshOpenScene(null, false, Answer(RefreshChoice.KeepCellsAndHoles), false);
            Assert.That(asked, Is.EqualTo(1));
            AssertUntouched(rec, digest);
            Assert.That(scene.isDirty, Is.True, "the steps Keep runs mark the scene dirty");
            Assert.That(WorldImporter.LastRefreshSteps, Is.SupersetOf(new[]
            {
                "cells=kept", "instances=kept", "foliage=kept", "cellColliders=kept", "terrainHoles=kept", "cellRecord=kept",
                "demolish=kept", "doors=kept", "propColliders=kept", "sounds=kept", "lights=kept", "propLooks=kept", "propColours=kept", "occlusion=kept",
                "holes=ran", "materials=excluded", "prefabs=excluded", "controllers=excluded",
            }));
            // Every step, not only the ones this fixture lets run: each one whose scope Keep leaves out was kept.
            Assert.That(WorldImporter.LastRefreshSteps.Count, Is.EqualTo(WorldImporter.RefreshSteps.Length), "every refresh step is in the scope table");
            foreach (KeyValuePair<string, RefreshScope> s in WorldImporter.RefreshSteps)
                if (!RefreshPlan.Runs(RefreshChoice.KeepCellsAndHoles, s.Value))
                    Assert.That(WorldImporter.LastRefreshSteps, Does.Contain(s.Key + "=kept"));
        }

        [Test]
        public void RefreshCancelChangesNothing()
        {
            CastlemistCellRecord rec = Record();
            string digest = rec.digest;
            ImportSummary sum = WorldImporter.RefreshOpenScene(null, false, Answer(RefreshChoice.Cancel), false);
            Assert.That(asked, Is.EqualTo(1));
            AssertUntouched(rec, digest);
            Assert.That(scene.isDirty, Is.False, "nothing marked dirty");
            Assert.That(WorldImporter.LastRefreshSteps, Is.Empty, "no step ran");
            Assert.That(sum.warnings.Any(w => w.Contains("cancelled") && w.Contains("no import report written")), string.Join("; ", sum.warnings));
            if (!reportExisted) Assert.That(Directory.Exists(reportDir), Is.False, "no report written");
        }

        [Test]
        public void RefreshMenuAsksThroughTheProvider()
        {
            RefreshDialogs.RefreshProvider = Answer(RefreshChoice.KeepCellsAndHoles);
            CastlemistCellRecord rec = Record();
            string digest = rec.digest;
            WorldImporter.RefreshOpenSceneMenu();
            Assert.That(asked, Is.EqualTo(1), "the menu asked once");
            Assert.That(RefreshDialogs.RefreshMessage(lastPlan), Does.StartWith("Nothing has changed yet. This refresh would delete, overwrite or replace:"));
            AssertUntouched(rec, digest);
        }

        [Test]
        public void RefreshMenuInBatchModeNeverAsksAndKeeps()
        {
            RefreshDialogs.BatchMode = () => true;
            RefreshDialogs.RefreshProvider = NeverAsk("batch mode");
            CastlemistCellRecord rec = Record();
            string digest = rec.digest;
            WorldImporter.RefreshOpenSceneMenu();
            AssertUntouched(rec, digest);
            Assert.That(WorldImporter.LastRefreshSteps, Does.Contain("cells=kept"));
            // A scripted call without permission keeps the same way; only the explicit option applies.
            WorldImporter.RefreshOpenScene(null, false, null, false);
            AssertUntouched(rec, digest);
            WorldImporter.RefreshOpenScene(null, true, NeverAsk("allowDestructive"), true);
            Assert.That(Cell("9_9"), Is.Null, "allowDestructive applies without asking");
        }

        [Test]
        public void RefreshSkipsCellsThatChangedAfterThePlan()
        {
            CastlemistCellRecord rec = Record();
            string digest = rec.digest;
            // While the question is open, a script adds a node with a planned cell's name.
            ImportSummary sum = WorldImporter.RefreshOpenScene(null, false, Answer(RefreshChoice.ApplyAll, () => Node(root.transform, "Cell_9_9", Vector3.zero)), false);
            Assert.That(root.transform.Cast<Transform>().Count(t => t.name == "Cell_9_9"), Is.EqualTo(2), "neither Cell_9_9 deleted");
            Assert.That(Cell("1_0"), Is.Null, "nothing built");
            Assert.That(Same(Holes(td0), Painted(5, 3)), "the holes are not written on a stale plan");
            Assert.That(Record() == rec && Record().digest == digest, "the record is not rewritten");
            Assert.That(sum.errors.Any(e => e.Contains("changed after the plan")), string.Join("; ", sum.errors));
            Assert.That(WorldImporter.LastRefreshSteps, Is.SupersetOf(new[] { "cells=ran", "terrainHoles=kept", "foliage=kept", "cellRecord=kept" }));
        }

        [Test]
        public void RefreshWritesThePlannedHolesNotALaterPng()
        {
            // The PNG changes while the question is open (a re-export still copying): the planned grid is written.
            WorldImporter.RefreshOpenScene(null, false, Answer(RefreshChoice.ApplyAll, () => WritePng(pngPath, Solid())), false);
            Assert.That(Same(Holes(td0), PngGrid()), "the grid decoded at planning");
        }

        [Test]
        public void RefreshRejectsRepeatedManifestCellIds()
        {
            File.WriteAllText(folder + "/manifest.json", Manifest.Replace(@"{""id"":""1_0"",""origin"":[1000,0,0]", @"{""id"":""0_0"",""origin"":[1000,0,0]"));
            CastlemistCellRecord rec = Record();
            string digest = rec.digest;
            ImportSummary sum = WorldImporter.RefreshOpenScene(null, false, NeverAsk("a broken manifest"), false);
            Assert.That(sum.errors.Any(e => e.Contains("appears more than once")), string.Join("; ", sum.errors));
            AssertUntouched(rec, digest);
            Assert.That(scene.isDirty, Is.False);
        }

        [Test]
        public void RefreshLeavesAnotherLoadedScenesTiles()
        {
            Scene other = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Additive);
            extraScenes.Add(other);
            TerrainData td2 = MakeTerrainData("Other_0_0", Painted(9, 1));
            var r2 = new GameObject(RootName + "_Terrain");
            SceneManager.MoveGameObjectToScene(r2, other);
            Tile("Tile_0_0", td2, r2.transform);
            SceneManager.SetActiveScene(scene);
            WorldImporter.RefreshOpenScene(null, false, Answer(RefreshChoice.ApplyAll), false);
            Assert.That(lastPlan.Tiles.Select(t => t.Tile), Is.EquivalentTo(new[] { "0_0", "1_0" }), "only the active scene's tiles");
            Assert.That(Same(Holes(td2), Painted(9, 1)), "the other scene's tile is untouched");
            Assert.That(Same(Holes(td0), PngGrid()));
        }

        // ---- Terrain Holes (in place)

        [Test]
        public void HolesMenuApply()
        {
            RefreshDialogs.HolesProvider = Answer(RefreshChoice.ApplyAll);
            TerrainBuilder.HolesMenu();
            Assert.That(asked, Is.EqualTo(1));
            Assert.That(RefreshDialogs.HolesMessage(lastPlan), Does.StartWith("Nothing has changed yet. Terrain Holes (in place) would:"));
            Assert.That(Same(Holes(td0), PngGrid()) && Same(Holes(td1), Solid()), "both tiles take the export's holes");
            Assert.That(Cell("9_9"), Is.Not.Null, "the holes menu leaves the cells");
            Assert.That(scene.isDirty, Is.True);
        }

        [Test]
        public void HolesMenuCancel()
        {
            RefreshDialogs.HolesProvider = Answer(RefreshChoice.Cancel);
            TerrainBuilder.HolesMenu();
            Assert.That(asked, Is.EqualTo(1));
            Assert.That(Same(Holes(td0), Painted(5, 3)) && Same(Holes(td1), Painted(7, 2)), "unchanged");
            Assert.That(scene.isDirty, Is.False);
        }

        [Test]
        public void HolesMenuInBatchModeNeverAsksAndKeeps()
        {
            RefreshDialogs.BatchMode = () => true;
            RefreshDialogs.HolesProvider = NeverAsk("batch mode");
            TerrainBuilder.HolesMenu();
            Assert.That(Same(Holes(td0), Painted(5, 3)) && Same(Holes(td1), Painted(7, 2)), "unchanged");
            Assert.That(scene.isDirty, Is.False);
            string r = TerrainBuilder.ApplyHoles(true, NeverAsk("allowOverwrite"), true);
            Assert.That(Same(Holes(td0), PngGrid()), r);
        }

        [Test]
        public void HolesMenuRefusesASharedTerrainData()
        {
            // Another terrain in the scene draws from tile 0_0's TerrainData: writing it would change that one too.
            var elsewhere = new GameObject("Elsewhere");
            Tile("Copy", td0, elsewhere.transform);
            RefreshDialogs.HolesProvider = Answer(RefreshChoice.ApplyAll);
            string r = TerrainBuilder.ApplyHoles(false, RefreshDialogs.HolesProvider, false);
            Assert.That(lastPlan.TilesRefused.Count, Is.EqualTo(1), r);
            Assert.That(Same(Holes(td0), Painted(5, 3)), "refused, not written");
            Assert.That(Same(Holes(td1), Solid()), "the unshared tile is written");
        }

        // ---- the record of the last build

        [Test]
        public void RecordSurvivesSaveAndReopen()
        {
            Assert.That(EditorSceneManager.SaveScene(scene), "saved");
            scene = EditorSceneManager.OpenScene(scenePath, OpenSceneMode.Single);
            root = scene.GetRootGameObjects().Single(g => g.name == RootName);
            Dictionary<string, double[]> rec = CellRecords.Read(root, MapId, out string problem);
            Assert.That(rec, Is.Not.Null, problem);
            Assert.That(rec["9_9"], Is.EqualTo(new double[] { 5000, 0, 0 }));
            Assert.That(Record().gameObject.CompareTag("EditorOnly") && Record().transform.parent.CompareTag("EditorOnly"), "stripped from builds");
        }

        [Test]
        public void RecordThatDoesNotCheckOutIsNoRecord()
        {
            CastlemistCellRecord rec = Record();
            rec.placed[0] = 1;
            Assert.That(CellRecords.Read(root, MapId, out string problem), Is.Null);
            Assert.That(problem, Does.Contain("integrity"));
            rec.placed[0] = 0;
            Assert.That(CellRecords.Read(root, MapId, out problem), Is.Not.Null, problem);
            Assert.That(CellRecords.Read(root, MapId + 1, out problem), Is.Null, "another map's");
            rec.mapRoot = Cell("0_0").gameObject;
            Assert.That(CellRecords.Read(root, MapId, out problem), Is.Null);
            Assert.That(problem, Does.Contain("another map root"));
            rec.mapRoot = root;
            Object.Instantiate(rec.gameObject, rec.transform.parent);
            Assert.That(CellRecords.Read(root, MapId, out problem), Is.Null);
            Assert.That(problem, Does.Contain("2 records"));
            // A holder left without its component (its script lost its GUID: shown as a missing script) is no record.
            foreach (CastlemistCellRecord r in root.GetComponentsInChildren<CastlemistCellRecord>(true).ToList()) Object.DestroyImmediate(r);
            Assert.That(CellRecords.Read(root, MapId, out problem), Is.Null);
            Assert.That(problem, Does.Contain("missing script"));
            // The next write replaces it rather than adding a second holder beside it.
            CellRecords.Write(root, MapId, new List<KeyValuePair<string, double[]>> { new KeyValuePair<string, double[]>("0_0", new double[] { 0, 0, 0 }) }, "test");
            Assert.That(root.GetComponentsInChildren<Transform>(true).Count(t => t.name == CellRecords.HolderName), Is.EqualTo(1));
            Assert.That(CellRecords.Read(root, MapId, out problem), Is.Not.Null, problem);
            // Without one, the plan says so and treats every missing cell as possibly deleted by hand.
            foreach (CastlemistCellRecord r in root.GetComponentsInChildren<CastlemistCellRecord>(true).ToList()) Object.DestroyImmediate(r.gameObject);
            Node(root.transform.Find(WorldImporter.ImportSettingsName), "cells=0_0@0,0,0|1_0@1000,0,0", Vector3.zero);
            Assert.That(CellRecords.Read(root, MapId, out problem), Is.Null);
            Assert.That(problem, Does.Contain("name stamp"));
            WorldImporter.RefreshOpenScene(null, false, Answer(RefreshChoice.Cancel), false);
            Assert.That(lastPlan.HasRecord, Is.False);
            Assert.That(lastPlan.RestoreCells.Single().Reason, Does.Contain("cause uncertain: only a name stamp"));
            // The next write replaces the stamp.
            CellRecords.Write(root, MapId, new List<KeyValuePair<string, double[]>> { new KeyValuePair<string, double[]>("0_0", new double[] { 0, 0, 0 }) }, "test");
            Assert.That(root.GetComponentsInChildren<Transform>(true).Any(t => t.name.StartsWith("cells=")), Is.False);
            Assert.That(CellRecords.Read(root, MapId, out problem), Is.Not.Null, problem);
        }

        [Test]
        public void RecordInheritedFromAPrefabIsNotTrusted()
        {
            PrefabUtility.SaveAsPrefabAssetAndConnect(root, folder + "/Root.prefab", InteractionMode.AutomatedAction);
            Assert.That(CellRecords.Read(root, MapId, out string problem), Is.Null);
            Assert.That(problem, Does.Contain("inherited from the prefab asset"));
            CellRecords.Write(root, MapId, new List<KeyValuePair<string, double[]>> { new KeyValuePair<string, double[]>("0_0", new double[] { 0, 0, 0 }) }, "test");
            Assert.That(CellRecords.Read(root, MapId, out problem)?.Keys, Is.EquivalentTo(new[] { "0_0" }), problem);
            Assert.That(root.GetComponentsInChildren<CastlemistCellRecord>(true).Length, Is.EqualTo(2), "the inherited one stays, ignored");
        }
    }
}
