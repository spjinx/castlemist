// Unity-free tests of MiniJson, WorldManifest, MaterialsFile and ImportSummary.
//   dotnet run --project tools/unity/Tests~ -- [<export dir>]
// With an export dir (the cm_world_export_fixture output), the fixture tests
// run too. Prints "ok <name>" per test and "<n> passed, <m> failed".

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace Castlemist.Tests
{
    static class Program
    {
        static int passed, failed;

        static void Check(bool cond, string what)
        {
            if (!cond) throw new Exception("check failed: " + what);
        }

        static void Throws<T>(Action a, string contains) where T : Exception
        {
            try { a(); }
            catch (T e)
            {
                if (contains != null && e.Message.IndexOf(contains, StringComparison.Ordinal) < 0)
                    throw new Exception("message '" + e.Message + "' lacks '" + contains + "'");
                return;
            }
            throw new Exception("expected " + typeof(T).Name);
        }

        static void Run(string name, Action t)
        {
            try { t(); ++passed; Console.WriteLine("ok " + name); }
            catch (Exception e) { ++failed; Console.WriteLine("FAIL " + name + ": " + e.Message); }
        }

        // A minimal valid manifest; `patch` edits the parsed text.
        const string Minimal = @"{""format"":""castlemist-world"",""version"":1,
 ""map"":{""fileId"":7,""bounds"":null},
 ""models"":[],""cells"":[],
 ""light"":null,""water"":null,""frameProbe"":null,""sky"":null,""spawn"":null,
 ""warnings"":[]}";

        // The manifest the Unity EditMode refresh tests write (tools/unity/Castlemist/Tests/Editor/RefreshConfirmTests.cs,
        // kept identical): map 990000007 (no GW2 API map id, no report of a real map), two cells, two terrain tiles, the
        // first with a holes PNG.
        const string EditModeFixtureManifest = @"{""format"":""castlemist-world"",""version"":1,
 ""map"":{""fileId"":990000007,""bounds"":null},
 ""models"":[],
 ""cells"":[{""id"":""0_0"",""origin"":[0,0,0],""instances"":[]},{""id"":""1_0"",""origin"":[1000,0,0],""instances"":[]}],
 ""unityTerrain"":{""tileChunks"":1,""heightmapResolution"":33,""detailResolution"":32,""heightRange"":{""min"":0,""max"":100},
  ""tiles"":[{""id"":""0_0"",""chunks"":[0,0,0,0],""position"":[0,0,0],""size"":[100,100,100],""heights"":""terrain/0_0_heights.raw"",""albedo"":""terrain/0_0_albedo.png"",""holes"":""terrain/0_0_holes.png""},
            {""id"":""1_0"",""chunks"":[1,0,1,0],""position"":[100,0,0],""size"":[100,100,100],""heights"":""terrain/1_0_heights.raw"",""albedo"":""terrain/1_0_albedo.png""}]},
 ""light"":null,""water"":null,""frameProbe"":null,""sky"":null,""spawn"":null,
 ""warnings"":[]}";

        const string MeshPlan = "PLAN materials=4 prefabs=3 controllers=1 cells=1 instances=4 colliders=1 terrainColliders=1 water=1 lights=1 skybox=0 foliageTrees=2 foliagePatches=2 terrains=0 detailPrototypes=0 detailCells=0 treeInstances=0 lodPrefabs=3 lodTreePrefabs=1 lodOverrides=1";

        // A synthetic avatar manifest: GW2's humanoid map (Unity bone -> GW2 joint) with its joint
        // fates, as character-vrchat writes them. Jaw's bone is "JawBone"; Spine02 is folded and
        // Unused pruned. `patch` edits the humanoid map first.
        static string AvatarManifest(Action<Dictionary<string, string>> patch)
        {
            var h = new Dictionary<string, string>
            {
                ["Hips"] = "bone:COG", ["Spine"] = "bone:Spine01", ["Chest"] = "bone:Spine03",
                ["Neck"] = "bone:Neck01", ["Head"] = "bone:Head", ["Jaw"] = "bone:Jaw",
            };
            foreach (string s in new[] { "L", "R" })
            {
                string u = s == "L" ? "Left" : "Right";
                h[u + "Shoulder"] = "bone:Clavicle" + s; h[u + "UpperArm"] = "bone:Shoulder" + s;
                h[u + "LowerArm"] = "bone:Elbow" + s; h[u + "Hand"] = "bone:Wrist" + s;
                h[u + "UpperLeg"] = "bone:Hip" + s; h[u + "LowerLeg"] = "bone:Knee" + s;
                h[u + "Foot"] = "bone:Ankle" + s; h[u + "Toes"] = "bone:Ball" + s; h[u + "Eye"] = "bone:Eye" + s;
                foreach (var f in new[] { ("Thumb", "Thumb"), ("Index", "Index"), ("Middle", "Middle"), ("Ring", "Ring"), ("Pinky", "Little") })
                {
                    h[u + f.Item2 + "Proximal"] = "bone:" + f.Item1 + s + "01";
                    h[u + f.Item2 + "Intermediate"] = "bone:" + f.Item1 + s + "02";
                    h[u + f.Item2 + "Distal"] = "bone:" + f.Item1 + s + "03";
                }
            }
            var joints = h.Select(kv => (kv.Value, kv.Key == "Jaw" ? "JawBone" : kv.Key)).ToList();
            joints.Add(("bone:Spine02", "folded-into:Spine"));
            joints.Add(("bone:Unused", "pruned"));
            patch?.Invoke(h);
            Func<string, string> q = x => "\"" + x + "\"";
            return "{\"format\":\"castlemist-avatar\",\"manifestVersion\":1,\"humanoid\":{" +
                   string.Join(",", h.Select(kv => q(kv.Key) + ":" + q(kv.Value))) + "},\"joints\":[" +
                   string.Join(",", joints.Select(j => "{\"original\":" + q(j.Item1) + ",\"to\":" + q(j.Item2) + "}")) + "]}";
        }

        // The exported model's transforms for AvatarManifest(null): the root, the armature, every
        // humanoid bone (Jaw as "JawBone") and a few others.
        static List<string> AvatarTransforms()
        {
            var names = new List<string> { "Avatar", "Armature", "root", "Hair01", "AP_RightHand", "Body" };
            foreach (string k in Castlemist.Avatar.AvatarHumanoidMap.Known)
                if (k != "UpperChest") names.Add(k == "Jaw" ? "JawBone" : k);
            return names;
        }

        static int Main(string[] args)
        {
            // v0.6.1: CASTLEMIST_VRC / CASTLEMIST_GMMENU in Player defines follow the packages; nothing else moves.
            Run("defines.merge", () =>
            {
                var add = new List<string>();
                var drop = new List<string>();
                var owned = new HashSet<string>();
                Check(DefineRules.Merge("FOO;BAR", true, false, owned, add, drop) == "FOO;BAR;CASTLEMIST_VRC", "add vrc");
                Check(string.Join(",", add) == "CASTLEMIST_VRC" && drop.Count == 0, "added list");
                Check(owned.SetEquals(new[] { "CASTLEMIST_VRC" }), "added is owned");
                Check(DefineRules.Merge("", true, true, new HashSet<string>()) == "CASTLEMIST_VRC;CASTLEMIST_GMMENU", "both into empty");
                Check(DefineRules.Merge(null, false, false, new HashSet<string>()) == null, "null stays");
                // Already right (spaces and order kept): null, so no set and no recompile.
                Check(DefineRules.Merge("CASTLEMIST_GMMENU; X ;CASTLEMIST_VRC", true, true, new HashSet<string>()) == null, "unchanged");
                // Removed only when Castlemist added it.
                var ownBoth = new HashSet<string> { "CASTLEMIST_VRC", "CASTLEMIST_GMMENU" };
                Check(DefineRules.Merge("A;CASTLEMIST_VRC;B;CASTLEMIST_GMMENU", true, false, ownBoth) == "A;CASTLEMIST_VRC;B", "drop owned gm");
                Check(ownBoth.SetEquals(new[] { "CASTLEMIST_VRC" }), "dropped is not owned");
                Check(DefineRules.Merge("CASTLEMIST_VRC;CASTLEMIST_VRC_AVATARS;CASTLEMIST_GMMENU", false, false,
                                        new HashSet<string> { "CASTLEMIST_VRC", "CASTLEMIST_GMMENU" }) == "CASTLEMIST_VRC_AVATARS", "drop both, keep avatars");
                Check(DefineRules.Merge("CASTLEMIST_VRC_AVATARS", false, false, new HashSet<string>()) == null, "lookalike untouched");
                // The user's own symbols stay, even with the package gone.
                var none = new HashSet<string>();
                Check(DefineRules.Merge("A;CASTLEMIST_VRC;CASTLEMIST_GMMENU", false, false, none) == null, "user's defines kept");
                Check(none.Count == 0, "user's defines not owned");
                // Already there by hand: not taken over, so still kept later.
                var mine = new HashSet<string>();
                Check(DefineRules.Merge("CASTLEMIST_VRC", true, false, mine) == null && mine.Count == 0, "present, not owned");
                // The user took ours out: no longer owned; a null owned set never removes.
                var gone = new HashSet<string> { "CASTLEMIST_GMMENU" };
                Check(DefineRules.Merge("A", false, false, gone) == null && gone.Count == 0, "stale ownership dropped");
                Check(DefineRules.Merge("CASTLEMIST_VRC", false, false, null) == null, "no owned set: nothing removed");
                // Idempotent: a second run on the result changes nothing.
                var twice = new HashSet<string>();
                string once = DefineRules.Merge("X", true, true, twice);
                Check(once != null && DefineRules.Merge(once, true, true, twice) == null, "second run is a no-op");
            });
            // Fix round 2: DefineRules.Sync over a fake Player settings + tracking file that can fail on cue.
            string[] targets = { "Standalone", "Android", "iPhone" };
            Run("defines.sync_round_trip", () =>
            {
                var h = new FakeDefineHost(targets);
                h.Defines["Standalone"] = "USER";
                Check(DefineRules.Sync(h, targets, true, false), "added");
                Check(h.All("CASTLEMIST_VRC") && h.Defines["Standalone"] == "USER;CASTLEMIST_VRC", "vrc everywhere " + h.Defines["Standalone"]);
                Check(h.Ledger != null && !h.Ledger.Contains("_VRC adding") && h.Ledger.Contains("Android CASTLEMIST_VRC"), "owned recorded:\n" + h.Ledger);
                int writes = h.Writes;
                Check(!DefineRules.Sync(h, targets, true, false) && h.Writes == writes, "second run changes and writes nothing");
                Check(DefineRules.Sync(h, targets, false, false), "removed");
                Check(h.None("CASTLEMIST_VRC") && h.Defines["Standalone"] == "USER" && h.Ledger == null, "clean: " + h.Ledger);
                Check(h.Warnings.Count == 0, "no warnings: " + string.Join(" | ", h.Warnings));
            });
            Run("defines.sync_interrupted_add", () =>
            {
                // The reviewer's case: the Android setter throws after Standalone got the symbol.
                var h = new FakeDefineHost(targets) { FailSet = "Android" };
                DefineRules.Sync(h, targets, true, false);
                Check(h.Defines["Standalone"] == "CASTLEMIST_VRC" && h.Defines["Android"] == "" && h.Defines["iPhone"] == "", "partial");
                Check(h.Ledger.Contains("Standalone CASTLEMIST_VRC") && !h.Ledger.Contains("_VRC adding"), "Standalone owned:\n" + h.Ledger);
                Check(h.Warnings.Any(w => w.Contains("could not set Android")), "warned");
                h.FailSet = null;                       // retry with the SDK, then uninstall it
                Check(DefineRules.Sync(h, targets, true, false) && h.All("CASTLEMIST_VRC"), "retry");
                Check(DefineRules.Sync(h, targets, false, false) && h.None("CASTLEMIST_VRC") && h.Ledger == null, "uninstall leaves nothing");
                // The editor stops after the intent is written (the outcome write fails, as a crash would leave it).
                var c = new FakeDefineHost(targets) { FailWriteAfter = 1 };
                DefineRules.Sync(c, targets, true, false);
                Check(c.Ledger.Contains("Standalone CASTLEMIST_VRC adding"), "intent left:\n" + c.Ledger);
                Check(c.Defines["Standalone"] == "CASTLEMIST_VRC" && c.Defines["Android"] == "", "stopped after Standalone");
                c.FailWriteAfter = -1;
                // SDK gone before the next run. The set may have happened or the user may have typed it in since: the
                // two look the same, so it is kept as the user's, with a warning, and never removed.
                DefineRules.Sync(c, targets, false, false);
                Check(c.Defines["Standalone"] == "CASTLEMIST_VRC" && c.Ledger == null, "unclear add kept " + c.Ledger);
                Check(c.Warnings.Any(w => w.Contains("interrupted") && w.Contains("CASTLEMIST_VRC in Standalone")), "unclear add warned");
                // An intent whose symbol is not there: dropped, and the retry adds, owns and later removes it.
                var e = new FakeDefineHost(targets) { Ledger = "Standalone CASTLEMIST_VRC adding\n" };
                e.Defines["Standalone"] = "USER";
                Check(DefineRules.Sync(e, targets, true, false) && e.All("CASTLEMIST_VRC") && !e.Ledger.Contains("_VRC adding"), "absent add retried\n" + e.Ledger);
                Check(DefineRules.Sync(e, targets, false, false) && e.None("CASTLEMIST_VRC") && e.Defines["Standalone"] == "USER" && e.Ledger == null,
                      "retried add owned and removed " + e.Ledger);
                Check(e.Warnings.Count == 0, "no warnings: " + string.Join(" | ", e.Warnings));
            });
            Run("defines.sync_interrupted_add_manual", () =>
            {
                // Fix round 3, the reviewer's case: the editor stops inside the setter, before it applies anything,
                // leaving "<target> <symbol> adding". The user then types the symbol in by hand. Whether the package is
                // gone at the next start or removed later, the user's symbol stays. Both symbols, both orders.
                foreach (string sym in new[] { DefineRules.Vrc, DefineRules.GmMenu })
                    foreach (bool presentOnRestart in new[] { false, true })
                    {
                        string what = sym + (presentOnRestart ? " package present on restart" : " package gone on restart");
                        bool vrc = presentOnRestart && sym == DefineRules.Vrc, gm = presentOnRestart && sym == DefineRules.GmMenu;
                        var h = new FakeDefineHost(targets) { Ledger = "Standalone " + sym + " adding\n" };
                        h.Defines["Standalone"] = "USER;" + sym;
                        DefineRules.Sync(h, targets, vrc, gm);
                        Check(h.Defines["Standalone"] == "USER;" + sym, what + ": kept " + h.Defines["Standalone"]);
                        Check(h.Ledger == null || !h.Ledger.Contains("Standalone " + sym), what + ": not owned\n" + h.Ledger);
                        Check(h.Warnings.Any(w => w.Contains("interrupted") && w.Contains(sym + " in Standalone")), what + ": warned");
                        if (presentOnRestart)
                        {
                            Check(DefineRules.Symbols(h.Defines["Android"]).Contains(sym), what + ": other targets added");
                            DefineRules.Sync(h, targets, false, false);      // now uninstall it
                            Check(h.Defines["Standalone"] == "USER;" + sym, what + ": kept after uninstall " + h.Defines["Standalone"]);
                            Check(h.Defines["Android"] == "" && h.Defines["iPhone"] == "", what + ": ours removed elsewhere");
                            Check(h.Warnings.Any(w => w.Contains(sym + " is in Scripting Define Symbols for Standalone")), what + ": told how to remove it");
                        }
                    }
                // The warning is not lost when this run stops at its first write after settling.
                var f = new FakeDefineHost(targets) { Ledger = "Standalone CASTLEMIST_VRC adding\n", FailWriteAfter = 0 };
                f.Defines["Standalone"] = "CASTLEMIST_VRC";
                DefineRules.Sync(f, targets, true, false);
                Check(f.Warnings.Any(w => w.Contains("interrupted") && w.Contains("CASTLEMIST_VRC in Standalone")), "warned before the write");
            });
            Run("defines.sync_interrupted_remove", () =>
            {
                // The reviewer's case: all owned, Android throws while removing; the user puts Standalone's back by hand.
                var h = new FakeDefineHost(targets);
                DefineRules.Sync(h, targets, true, false);
                h.FailSet = "Android";
                DefineRules.Sync(h, targets, false, false);
                Check(h.Defines["Standalone"] == "" && h.Defines["Android"] == "CASTLEMIST_VRC", "partial");
                Check(!h.Ledger.Contains("Standalone") && h.Ledger.Contains("Android CASTLEMIST_VRC\n") && !h.Ledger.Contains("_VRC removing"),
                      "Android still owned, Standalone not:\n" + h.Ledger);
                h.FailSet = null;
                h.Defines["Standalone"] = "CASTLEMIST_VRC";      // the user's own now
                DefineRules.Sync(h, targets, false, false);
                Check(h.Defines["Standalone"] == "CASTLEMIST_VRC" && h.Defines["Android"] == "" && h.Defines["iPhone"] == "", "user's kept, ours removed");
                Check(h.Warnings.Any(w => w.Contains("CASTLEMIST_VRC is in Scripting Define Symbols for Standalone")), "told how to remove it");
                // A crash after "removing" was written, with the symbol still there: unclear, kept as the user's, with a warning.
                var c = new FakeDefineHost(targets) { Ledger = "Android CASTLEMIST_VRC removing\n" };
                c.Defines["Android"] = "X;CASTLEMIST_VRC";
                DefineRules.Sync(c, targets, false, false);
                Check(c.Defines["Android"] == "X;CASTLEMIST_VRC" && c.Ledger == null, "kept " + c.Ledger);
                Check(c.Warnings.Any(w => w.Contains("interrupted") && w.Contains("CASTLEMIST_VRC in Android")), "unclear warned");
                // ... and with it gone, the removal is simply done.
                var d = new FakeDefineHost(targets) { Ledger = "Android CASTLEMIST_VRC removing\n" };
                Check(DefineRules.Sync(d, targets, false, false) == false && d.Ledger == null && d.Warnings.Count == 0, "done");
            });
            Run("defines.sync_setter_ignored", () =>
            {
                // Fix round 4, the reviewer's case: a setter that returns normally but leaves the list as it was.
                var h = new FakeDefineHost(targets);
                foreach (string t in targets) h.Defines[t] = "USER";
                Check(DefineRules.Sync(h, targets, true, false) && h.All("CASTLEMIST_VRC"), "all owned");
                h.Ignore.Add("Android");
                Check(DefineRules.Sync(h, targets, false, false), "the others took effect");
                Check(h.Defines["Standalone"] == "USER" && h.Defines["iPhone"] == "USER" && h.Defines["Android"] == "USER;CASTLEMIST_VRC", "Android kept it");
                Check(h.Ledger != null && h.Ledger.Contains("\nAndroid CASTLEMIST_VRC\n") && !h.Ledger.Contains("_VRC removing"),
                      "still owned, nothing pending:\n" + h.Ledger);
                Check(h.Warnings.Count == 1 && h.Warnings[0].Contains("did not apply") && h.Warnings[0].Contains("Android") &&
                      h.Warnings[0].Contains("CASTLEMIST_VRC not removed") && h.Warnings[0].Contains("tries again"), "warned: " + string.Join(" | ", h.Warnings));
                // Still ignored: nothing took effect, so no change is reported, and it warns again.
                Check(!DefineRules.Sync(h, targets, false, false) && h.Warnings.Count == 2, "no change reported, warned again");
                Check(h.Ledger.Contains("\nAndroid CASTLEMIST_VRC\n"), "still owned");
                // The retry, once the setter works: only ours goes, USER stays.
                h.Ignore.Clear();
                Check(DefineRules.Sync(h, targets, false, false) && h.Defines["Android"] == "USER" && h.Ledger == null, "retried: " + h.Defines["Android"]);
                Check(h.Warnings.Count == 2, "no more warnings");
                // A no-op add: nothing owned, nothing reported, a warning; the next sync adds it.
                var a = new FakeDefineHost(targets);
                a.Defines["Standalone"] = "USER";
                foreach (string t in targets) a.Ignore.Add(t);
                Check(!DefineRules.Sync(a, targets, true, false) && a.None("CASTLEMIST_VRC") && a.Ledger == null, "no-op add: nothing owned");
                Check(a.Warnings.Count(w => w.Contains("did not apply") && w.Contains("CASTLEMIST_VRC not added")) == 3, "no-op add warned per target");
                a.Ignore.Clear();
                Check(DefineRules.Sync(a, targets, true, false) && a.All("CASTLEMIST_VRC") && a.Defines["Standalone"] == "USER;CASTLEMIST_VRC", "add retried");
            });
            Run("defines.sync_file_failures", () =>
            {
                // The first intent can't be written: nothing is set. Writes come back: the retry does it all.
                var h = new FakeDefineHost(targets) { FailWriteAfter = 0 };
                Check(!DefineRules.Sync(h, targets, true, false) && h.None("CASTLEMIST_VRC"), "nothing set without the intent");
                Check(h.Warnings.Any(w => w.Contains("could not write")), "warned");
                h.FailWriteAfter = -1;
                Check(DefineRules.Sync(h, targets, true, false) && h.All("CASTLEMIST_VRC"), "retry");
                Check(DefineRules.Sync(h, targets, false, false) && h.None("CASTLEMIST_VRC"), "and back");
                // A file that can't be read, or doesn't parse, stops it: never taken as empty.
                var r = new FakeDefineHost(targets) { FailRead = true };
                r.Defines["Standalone"] = "CASTLEMIST_VRC";
                Check(!DefineRules.Sync(r, targets, false, true) && r.Defines["Standalone"] == "CASTLEMIST_VRC" && r.Defines["Android"] == "" && r.Writes == 0, "read failure");
                Check(r.Warnings.Any(w => w.Contains("could not read")), "read warned");
                var g = new FakeDefineHost(targets) { Ledger = "Standalone CASTLEMIST_VRC\nhalf a li\n" };
                g.Defines["Standalone"] = "CASTLEMIST_VRC";
                Check(!DefineRules.Sync(g, targets, false, false) && g.Defines["Standalone"] == "CASTLEMIST_VRC" && g.Writes == 0, "garbled");
                // The previous format (owned lines only, CRLF) still reads.
                var o = new FakeDefineHost(targets) { Ledger = "# old\r\nStandalone CASTLEMIST_VRC\r\n" };
                o.Defines["Standalone"] = "A;CASTLEMIST_VRC";
                Check(DefineRules.Sync(o, targets, false, false) && o.Defines["Standalone"] == "A", "old format");
                // The atomic replace, on disk: new file, replaced file, no temp file left.
                string dir = Path.Combine(Path.GetTempPath(), "cm_defines_" + Guid.NewGuid().ToString("N"));
                Directory.CreateDirectory(dir);
                try
                {
                    string f = Path.Combine(dir, "CastlemistDefines.txt");
                    // Someone else's file at the old fixed temp name, and a folder at another .tmp name: never touched.
                    File.WriteAllText(f + ".tmp", "sentinel");
                    Directory.CreateDirectory(f + ".x.tmp");
                    DefineRules.WriteFileAtomic(f, "one\n");
                    DefineRules.WriteFileAtomic(f, "two\n");
                    Check(File.ReadAllText(f) == "two\n" && Directory.GetFiles(dir).Length == 2, "replaced");
                    Check(File.ReadAllText(f + ".tmp") == "sentinel" && Directory.Exists(f + ".x.tmp"), "foreign .tmp kept");
                    if (Path.DirectorySeparatorChar == '\\')
                    {
                        // The file held open (Windows): the replace fails, the old file stays whole, and only this
                        // write's own temp file is cleaned up.
                        using (new FileStream(f, FileMode.Open, FileAccess.Read, FileShare.None))
                            Throws<IOException>(() => DefineRules.WriteFileAtomic(f, "three\n"), null);
                        Check(File.ReadAllText(f) == "two\n", "old kept on failure");
                        Check(Directory.GetFiles(dir).Length == 2 && File.ReadAllText(f + ".tmp") == "sentinel", "only its own temp removed");
                    }
                }
                finally { Directory.Delete(dir, true); }
            });
            // R13-4: Refresh Open World Scene In Place against a repartitioned export.
            Run("manifest.looks", () =>
            {
                WorldManifest m = WorldManifest.Parse(Minimal.Replace(@"""models"":[],""cells"":[]", @"""propLooks"":{""looks"":1,""instances"":1},
 ""models"":[{""index"":0,""fileId"":5,""status"":""ok"",""looks"":[{""materials"":[[0,2],[1,3]],""meshes"":[{""node"":""a:b_LOD1"",""material"":4}]}]}],
 ""cells"":[{""id"":""c"",""origin"":[0,0,0],""instances"":[
  {""prop"":1,""model"":0,""look"":0,""unity"":{""t"":[0,0,0],""r"":[0,0,0,1],""s"":1}},
  {""prop"":2,""model"":0,""blit"":[7],""unity"":{""t"":[0,0,0],""r"":[0,0,0,1],""s"":1}}]}]"));
                Check(m.HasPropLooks, "propLooks read");
                WorldManifest.Look look = m.Models[0].Looks.Single();
                Check(look.Materials[0] == 2 && look.Materials[1] == 3, "material pairs");
                Check(look.Meshes["a_b"] == 4, "a mesh by its object name");
                Check(m.Cells[0].Instances[0].Look == 0 && m.Cells[0].Instances[1].Look == -1, "instances");
                Check(m.Models[0].AssetId == "5", "a model's first set of materials: named after the fileId");
                Check(new WorldManifest.ModelEntry { FileId = 5, Permutation = "Snow Day" }.AssetId == "5_Snow-Day", "another set has its own files");
                Check(m.HasColorMaterials && m.Models[0].ColorMaterials.Count == 0 && m.Models[0].HiddenParts.Count == 0, "an export with looks says which materials take a colour: none here");
                WorldManifest c = WorldManifest.Parse(Minimal.Replace(@"""models"":[]", @"""models"":[{""index"":0,""fileId"":5,""status"":""ok"",
 ""colorMaterials"":[""Leaf""],""hiddenParts"":{"""":[""a:b""],""Idle"":[""x_1"",""y_2""]}}]"));
                Check(c.HasColorMaterials && c.Models[0].ColorMaterials.Single() == "Leaf", "colorMaterials");
                Check(c.Models[0].HiddenParts[""].Contains("a_b") && c.Models[0].HiddenParts["Idle"].Count == 2, "hiddenParts by clip, as object names");
                // an export from before: no looks, nothing refused
                WorldManifest old = WorldManifest.Parse(Minimal);
                Check(!old.HasPropLooks && !old.HasColorMaterials, "an old export has none");
                string text = @"{""poiyomi"":""10"",""materials"":[{""name"":""M"",""mode"":0},{""name"":""M_look1"",""mode"":0,""look"":{""of"":0}}]}";
                MaterialsFile f = MaterialsFile.Parse(text, "t");
                Check(f.Materials[0].LookOf == -1 && f.Materials[1].LookOf == 0, "materials.json look.of");
            });
            Run("manifest.color_layers", () =>
            {
                string one(string layers) => Minimal.Replace(@"""models"":[]", @"""models"":[{""index"":0,""fileId"":5,""status"":""ok"",""colorLayers"":[{""material"":""M"",""key"":""k1"",""layers"":" + layers + "}]}]");
                WorldManifest m = WorldManifest.Parse(one(@"[{""texture"":7,""uv"":0,""weight"":[],""multiply"":[{""texture"":9,""uv"":2,""fade"":0.5}],""color"":[0.5,1,2],""placementColor"":true},
 {""texture"":8,""uv"":1,""uvScale"":2.5,""strength"":0.75,""upFall"":[0.45,0.55],""weight"":[{""texture"":8,""uv"":1,""channel"":""a"",""curve"":""2x""},{""texture"":9,""uv"":3,""channel"":""g"",""curve"":""2-2x""}],""multiply"":[],""placementColor"":false}]"));
                List<WorldManifest.ColorLayer> l = m.Models[0].ColorLayers["k1"];
                Check(l.Count == 2 && l[0].Texture == 7 && l[0].PlacementColor && l[0].Color[2] == 2 && l[0].Strength == 1 && l[0].Scale == 1 && l[0].UpFall == null, "the bottom layer");
                Check(l[0].Mods.Count == 1 && l[0].Mods[0].Texture == 9 && l[0].Mods[0].Uv == 2 && l[0].Mods[0].Fade == 0.5, "its mod");
                Check(l[1].Uv == 1 && l[1].Scale == 2.5 && l[1].Strength == 0.75 && l[1].UpFall[1] == 0.55 && l[1].Color == null && !l[1].PlacementColor, "the second");
                Check(l[1].Weights.Count == 2 && l[1].Weights[0].Channel == 3 && l[1].Weights[0].Curve == 0 && l[1].Weights[1].Channel == 1 && l[1].Weights[1].Curve == 4 && l[1].Weights[1].Uv == 3, "its weights");
                MaterialsFile f = MaterialsFile.Parse(@"{""poiyomi"":""10"",""materials"":[{""name"":""M"",""mode"":0,""key"":""k1""},{""name"":""N"",""mode"":0,""key"":""k2""},{""name"":""O"",""mode"":0}]}", "t").TakeLayers(m.Models[0]);
                Check(f.Materials[0].ColorLayers == l && f.Materials[1].ColorLayers == null && f.Materials[2].ColorLayers == null, "a material takes its own, by its key");
                Check(WorldManifest.Parse(one(@"[{""texture"":7,""uv"":0,""weight"":[{""texture"":7,""uv"":0,""channel"":""a"",""curve"":""new""}],""multiply"":[]}]")).Models[0].ColorLayers.Count == 0, "a curve this version does not know: no layers, nothing refused");
                Check(WorldManifest.Parse(Minimal.Replace(@"""models"":[]", @"""models"":[{""index"":0,""fileId"":5,""status"":""ok""}]")).Models[0].ColorLayers.Count == 0, "an export from before");
            });
            Run("manifest.object_name", () =>
            {
                string n60 = new string('x', 60);
                Check(WorldManifest.ObjectName("101_mesh0_LOD2") == "101_mesh0", "a LOD level");
                Check(WorldManifest.ObjectName("a_LOD") == "a_LOD" && WorldManifest.ObjectName("a_LODx") == "a_LODx", "not a LOD level");
                Check(WorldManifest.ObjectName(n60 + "yyyyy") == WorldManifest.ObjectName(n60.Substring(0, 58) + "_LOD1"), "Blender's cut, with the suffix or without");
            });
            Run("cells.topology", () =>
            {
                Func<string, double, KeyValuePair<string, double[]>> at = (id, x) => new KeyValuePair<string, double[]>(id, new[] { x, 0.0, 0.0 });
                // Old scene: quadrants 0_0 .. 1_1 and 2_0; new export: 0_0 merged with its quadrants into "q0",
                // 2_0 moved, 3_0 new.
                var scene = new List<KeyValuePair<string, double[]>> { at("0_0", 0), at("0_1", 1), at("1_0", 2), at("1_1", 3), at("2_0", 4), at("0_1", 1) };
                var want = new List<KeyValuePair<string, double[]>> { at("q0", 0), at("2_0", 4.5), at("3_0", 6), at("1_1", 3.001) };
                CellTopology d = CellTopology.Diff(scene, want, 0.01);
                Check(d.Changed, "changed");
                Check(string.Join(",", d.Add) == "q0,3_0", "add " + string.Join(",", d.Add));
                Check(string.Join(",", d.Remove) == "0_0,0_1,1_0", "remove " + string.Join(",", d.Remove));
                Check(string.Join(",", d.Moved) == "2_0", "moved " + string.Join(",", d.Moved));
                Check(string.Join(",", d.Keep) == "1_1", "keep " + string.Join(",", d.Keep));
                Check(string.Join(",", d.Duplicate) == "0_1", "duplicate " + string.Join(",", d.Duplicate));
                Check(d.Describe().StartsWith("cells: 1 kept, 2 added (q0, 3_0), 3 removed", StringComparison.Ordinal), d.Describe());
                // Same cells, same places: nothing to do.
                CellTopology same = CellTopology.Diff(new List<KeyValuePair<string, double[]>> { at("a", 1), at("b", 2) },
                                                      new List<KeyValuePair<string, double[]>> { at("b", 2), at("a", 1) }, 0.01);
                Check(!same.Changed && same.Keep.Count == 2, "unchanged");
            });
            // 2026-12-05 (R15): what the refresh would delete, overwrite or replace, before it asks (RefreshPlan), and
            // the record of the last build it tells hand edits apart with (CellRecordData).
            {
                Func<string, double, KeyValuePair<string, double[]>> at = (id, x) => new KeyValuePair<string, double[]>(id, new[] { x, 0.0, 0.0 });
                Func<string, double, RefreshPlan.SceneCell> sc = (id, x) => new RefreshPlan.SceneCell { Id = id, Pos = new[] { x, 0.0, 0.0 }, Node = "node:" + id + "@" + x, Objects = 3 };
                Func<KeyValuePair<string, double[]>[], List<KeyValuePair<string, double[]>>> L = a => a.ToList();
                Func<RefreshPlan.SceneCell[], List<RefreshPlan.SceneCell>> S = a => a.ToList();
                Func<KeyValuePair<string, double[]>[], Dictionary<string, double[]>> Rec = a =>
                {
                    CellRecordData d = CellRecordData.Make(7, a, out string problem);
                    if (d == null) throw new Exception("record: " + problem);
                    return d.Validate(7, out problem);
                };
                Func<List<RefreshPlan.CellItem>, string> ids = l => string.Join(",", l.Select(c => c.Id + "=" + c.Reason));
                Func<int, bool, bool[,]> grid = (n, solid) => { var g = new bool[4, 4]; for (int z = 0; z < 4; ++z) for (int x = 0; x < 4; ++x) g[z, x] = solid; if (n > 0) for (int k = 0; k < n; ++k) g[0, k] = false; return g; };
                Func<RefreshPlan, RefreshChoice> never = p => throw new Exception("asked");
                const double Tol = 0.01;

                Run("refresh.record.roundtrip", () =>
                {
                    CellRecordData d = CellRecordData.Make(7, new[] { at("0_0", -12.5), new KeyValuePair<string, double[]>("q@1|x", new[] { 1.0, 2.25, -3.0001 }) }, out string problem);
                    Check(d != null && problem == null, problem);
                    Check(d.Version == 1 && d.Count == 2 && d.Placed.Length == 6 && d.Digest.Length == 64, "fields");
                    Dictionary<string, double[]> r = d.Validate(7, out problem);
                    Check(r != null && r.Count == 2 && r["q@1|x"][2] == (double)(float)-3.0001 && r["0_0"][0] == -12.5, problem);
                    // The digest is of the values, so the same cells give the same digest; another order does not.
                    Check(CellRecordData.Make(7, new[] { at("0_0", -12.5), new KeyValuePair<string, double[]>("q@1|x", new[] { 1.0, 2.25, -3.0001 }) }, out _).Digest == d.Digest, "stable");
                    Check(CellRecordData.Make(7, new[] { new KeyValuePair<string, double[]>("q@1|x", new[] { 1.0, 2.25, -3.0001 }), at("0_0", -12.5) }, out _).Digest != d.Digest, "ordered");
                    Check(CellRecordData.Make(7, new KeyValuePair<string, double[]>[0], out _).Validate(7, out _).Count == 0, "empty record is a record");
                });
                Run("refresh.record.rejects", () =>
                {
                    Func<CellRecordData> good = () => CellRecordData.Make(7, new[] { at("a", 0), at("b", 1), at("c", 2) }, out _);
                    Func<CellRecordData, string> why = d => { d.Validate(7, out string p); return p ?? "valid"; };
                    CellRecordData d0 = good();
                    Check(why(d0) == "valid", why(d0));
                    var v = good(); v.Version = 2; Check(why(v).StartsWith("record version 2", StringComparison.Ordinal), why(v));
                    Check(good().Validate(8, out string other) == null && other == "record is for map 7, not 8", other);
                    // Lost at a boundary: the last entry dropped, count and digest left: rejected, not a shorter record.
                    var t = good(); t.Ids = t.Ids.Take(2).ToArray(); t.Placed = t.Placed.Take(6).ToArray();
                    Check(why(t).StartsWith("record counts disagree", StringComparison.Ordinal), why(t));
                    t.Count = 2; Check(why(t) == "record integrity check failed (edited, truncated or mixed up)", why(t));
                    var s = good(); s.Placed = s.Placed.Take(8).ToArray(); Check(why(s).StartsWith("record counts disagree", StringComparison.Ordinal), "short vector: " + why(s));
                    var n = good(); n.Placed[4] = float.NaN; Check(why(n) == "record has a non-finite coordinate for cell b", why(n));
                    var i = good(); i.Placed[4] = float.PositiveInfinity; Check(why(i) == "record has a non-finite coordinate for cell b", why(i));
                    var dup = good(); dup.Ids[2] = "a"; Check(why(dup) == "record names cell a twice", why(dup));
                    var e = good(); e.Ids[1] = ""; Check(why(e) == "record has an empty cell id", why(e));
                    var edit = good(); edit.Placed[0] = 5; Check(why(edit) == "record integrity check failed (edited, truncated or mixed up)", why(edit));
                    var nul = good(); nul.Ids = null; Check(why(nul) == "record has no cell list", why(nul));
                    Check(CellRecordData.Make(7, new[] { at("a", 0), at("a", 1) }, out string rep) == null && rep == "record names cell a twice", rep);
                    Check(CellRecordData.Make(7, new[] { new KeyValuePair<string, double[]>("a", new[] { 1.0, 2.0 }) }, out rep) == null && rep == "cell a: not three coordinates", rep);
                    Check(CellRecordData.Make(7, new[] { new KeyValuePair<string, double[]>("a", new[] { 1.0, double.NaN, 0 }) }, out rep) == null, "nan");
                });
                Run("refresh.plan.tolerance_units", () =>
                {
                    // 1 cm in the scene: at the default scale 0.0254 that is 0.3937 map root units, not 0.01.
                    Check(Math.Abs(RefreshPlan.LocalTolerance(0.0254) - 0.01 / 0.0254) < 1e-12, "default scale");
                    Check(Math.Abs(RefreshPlan.LocalTolerance(1) - 0.01) < 1e-12 && Math.Abs(RefreshPlan.LocalTolerance(-0.5) - 0.02) < 1e-12, "other scales");
                    Check(Math.Abs(RefreshPlan.LocalTolerance(0) - 0.01 / 0.0254) < 1e-12, "a zero scale falls back to the default");
                });
                Run("refresh.plan.removed", () =>
                {
                    var rec = Rec(new[] { at("a", 0), at("b", 1), at("c", 2) });
                    RefreshPlan p = RefreshPlan.ForCells(S(new[] { sc("a", 0), sc("b", 1), sc("c", 7) }), L(new[] { at("a", 0) }), rec, null, Tol, "1 cm");
                    Check(ids(p.DeleteCells) == "b=not in the export,c=not in the export, and moved by hand", ids(p.DeleteCells));
                    Check((string)p.DeleteCells[0].Node == "node:b@1" && p.DeleteCells[0].Objects == 3, "the planned node itself");
                    Check(p.Destructive && p.DeletesCells && !p.OverwritesHoles, "destructive");
                    Check(RefreshPlan.Decide(p, false, false, q => RefreshChoice.Cancel, out string why) == RefreshChoice.Cancel && why == "the user cancelled", why);
                });
                Run("refresh.plan.moved", () =>
                {
                    // a: the export moved it; b: moved by hand; c: both; d: the record has no entry for it.
                    var rec = Rec(new[] { at("a", 0), at("b", 10), at("c", 20) });
                    RefreshPlan p = RefreshPlan.ForCells(S(new[] { sc("a", 0), sc("b", 11), sc("c", 21), sc("d", 30) }),
                                                         L(new[] { at("a", 5), at("b", 10), at("c", 25), at("d", 31) }), rec, null, Tol, "1 cm");
                    Check(ids(p.DeleteCells) == "a=moved in the export; rebuilt where the export puts it,b=moved by hand; rebuilt where the export puts it," +
                          "c=moved by hand and in the export; rebuilt where the export puts it,d=moved; cause uncertain: the record has no entry for it; rebuilt where the export puts it", ids(p.DeleteCells));
                    Check(p.Placements.Count == 4 && p.Placements[0] == "Cell_a: (0, 0, 0) -> (5, 0, 0)", string.Join(" | ", p.Placements));
                    Check(p.Summary().Contains("- deletes 4 cell(s) with everything under them (12 object(s); 1 moved in the export, 1 moved by hand, 1 moved by hand and in the export, 1 moved): Cell_a, Cell_b, Cell_c, and 1 more"), p.Summary());
                });
                Run("refresh.plan.uncertain_cause", () =>
                {
                    // R15-6: record 0, scene -0.009, export +0.009: neither change exceeds 0.01, together they do.
                    RefreshPlan p = RefreshPlan.ForCells(S(new[] { sc("a", -0.009) }), L(new[] { at("a", 0.009) }), Rec(new[] { at("a", 0) }), null, Tol, "1 cm");
                    Check(ids(p.DeleteCells) == "a=moved; cause uncertain: the hand move and the export move are each within the tolerance, together beyond it; rebuilt where the export puts it", ids(p.DeleteCells));
                    // No record at all: uncertain too, with why.
                    RefreshPlan q = RefreshPlan.ForCells(S(new[] { sc("a", 0) }), L(new[] { at("a", 1) }), null, "a scene imported before 2026-12-05", Tol, "1 cm");
                    Check(ids(q.DeleteCells) == "a=moved; cause uncertain: a scene imported before 2026-12-05; rebuilt where the export puts it", ids(q.DeleteCells));
                });
                Run("refresh.plan.record_keeps_placement", () =>
                {
                    // R15-6: imported at 0, refreshed to an export at 0.009: the cell stays at 0 and so does the record...
                    RefreshPlan p1 = RefreshPlan.ForCells(S(new[] { sc("a", 0) }), L(new[] { at("a", 0.009) }), Rec(new[] { at("a", 0) }), null, Tol, "1 cm");
                    Check(p1.DeleteCells.Count == 0 && p1.RecordAfterApply.Single().Value[0] == 0 && p1.PlacedOrigins()["a"][0] == 0, "kept at 0");
                    // ... so an export at 0.011 is the export's move, not a hand move.
                    RefreshPlan p2 = RefreshPlan.ForCells(S(new[] { sc("a", 0) }), L(new[] { at("a", 0.011) }), Rec(p1.RecordAfterApply.ToArray()), null, Tol, "1 cm");
                    Check(ids(p2.DeleteCells) == "a=moved in the export; rebuilt where the export puts it", ids(p2.DeleteCells));
                    Check(p2.RecordAfterApply.Single().Value[0] == 0.011, "rebuilt where the export puts it");
                    // A cell nudged by hand within the tolerance keeps its record placement; without a record, its node's.
                    RefreshPlan p3 = RefreshPlan.ForCells(S(new[] { sc("a", 0.004) }), L(new[] { at("a", 0) }), null, "none", Tol, "1 cm");
                    Check(p3.RecordAfterApply.Single().Value[0] == 0.004, "no record: the node");
                    // New and restored cells are recorded where the export puts them; order is the manifest's.
                    RefreshPlan p4 = RefreshPlan.ForCells(S(new[] { sc("a", 0) }), L(new[] { at("n", 3), at("a", 0) }), Rec(new[] { at("a", 0) }), null, Tol, "1 cm");
                    Check(string.Join(",", p4.RecordAfterApply.Select(r => r.Key + "@" + r.Value[0])) == "n@3,a@0", "order");
                });
                Run("refresh.plan.duplicate", () =>
                {
                    RefreshPlan p = RefreshPlan.ForCells(S(new[] { sc("a", 0), sc("a", 0.5) }), L(new[] { at("a", 0) }), Rec(new[] { at("a", 0) }), null, Tol, "1 cm");
                    Check(ids(p.DeleteCells) == "a=duplicate node" && p.Destructive && (string)p.DeleteCells[0].Node == "node:a@0.5", ids(p.DeleteCells));
                });
                Run("refresh.plan.hand_deleted", () =>
                {
                    // b was built and deleted by hand; n is new in the export.
                    RefreshPlan p = RefreshPlan.ForCells(S(new[] { sc("a", 0) }), L(new[] { at("a", 0), at("b", 1), at("n", 2) }),
                                                         Rec(new[] { at("a", 0), at("b", 1) }), null, Tol, "1 cm");
                    Check(ids(p.RestoreCells) == "b=deleted by hand; built again", ids(p.RestoreCells));
                    Check(ids(p.AddCells) == "n=new in the export" && p.Destructive, ids(p.AddCells));
                    Check(p.Summary().Contains("- builds again 1 cell(s) deleted by hand: Cell_b"), p.Summary());
                    // Only new cells and nothing else: nothing lost, no question.
                    RefreshPlan add = RefreshPlan.ForCells(S(new[] { sc("a", 0) }), L(new[] { at("a", 0), at("n", 2) }), Rec(new[] { at("a", 0) }), null, Tol, "1 cm");
                    Check(!add.Destructive && RefreshPlan.Decide(add, false, false, never, out string why) == RefreshChoice.ApplyAll, "adds only");
                    // No trusted record: a missing cell may have been deleted by hand, so it asks.
                    RefreshPlan old = RefreshPlan.ForCells(S(new[] { sc("a", 0) }), L(new[] { at("a", 0), at("b", 1) }), null, "only a name stamp from before 2026-12-05, which is not trusted", Tol, "1 cm");
                    Check(!old.HasRecord && old.RestoreCells.Count == 1 && old.Destructive, "no record");
                    Check(old.Summary().Contains("possibly deleted by hand") && old.Summary().Contains("No trusted record of the last build (only a name stamp"), old.Summary());
                });
                Run("refresh.plan.items_make_it_ask", () =>
                {
                    // R15-1 / R15-2: with the cells unchanged, cell content and asset replacements still ask first.
                    RefreshPlan p = RefreshPlan.ForCells(S(new[] { sc("a", 0) }), L(new[] { at("a", 0) }), Rec(new[] { at("a", 0) }), null, Tol, "1 cm");
                    Check(!p.Destructive, "nothing yet");
                    Check(p.Add("foliage", RefreshScope.CellContent, "objects", 0, null) == null && !p.Destructive, "zero counts add nothing");
                    p.Add("cellColliders", RefreshScope.CellContent, "of them not named by the importer (likely added by hand)", 1, new[] { "GW2_7/Cell_a/Colliders/Mine" });
                    p.Add("controllers", RefreshScope.Assets, "controller(s) rebuilt in place (GUID kept)", 2, new[] { "Controllers/1_idle.controller", "Controllers/2_idle.controller" });
                    p.Add("clouds, waypoints, underwater", RefreshScope.MapWide, "map-wide object(s) deleted and built again", 1, new[] { "GW2_7/GW2 Clouds (4)" });
                    p.KeepSkips.AddRange(new[] { "cells", "foliage", "cellColliders", "terrainHoles" });
                    Check(p.Destructive && RefreshPlan.Decide(p, false, false, q => RefreshChoice.Cancel, out string why) == RefreshChoice.Cancel, "asks");
                    string s = p.Summary();
                    Check(s.Contains("Apply everything:\n- cellColliders: 1 of them not named by the importer (likely added by hand): GW2_7/Cell_a/Colliders/Mine\n"), s);
                    Check(s.Contains("Apply and Keep both refresh the generated assets and map-wide objects:\n- controllers: 2 controller(s) rebuilt in place (GUID kept): Controllers/1_idle.controller, Controllers/2_idle.controller\n- clouds, waypoints, underwater: 1 map-wide object(s)"), s);
                    Check(s.Contains("Keep leaves the cells, everything under them and the terrain holes as they are (skips cells, foliage, cellColliders, terrainHoles); placed instances still follow their rebuilt prefabs."), s);
                    Check(s.EndsWith("Cancel changes nothing. The full list is in the Console (CASTLEMIST refresh plan lines).", StringComparison.Ordinal), s);
                    List<string> lines = p.Lines();
                    Check(lines.Contains("apply only: cellColliders: 1 of them not named by the importer (likely added by hand): GW2_7/Cell_a/Colliders/Mine") &&
                          lines.Contains("apply and keep: controllers: 2 controller(s) rebuilt in place (GUID kept): Controllers/1_idle.controller, Controllers/2_idle.controller"), string.Join("\n", lines));
                    string keep = p.Outcome(RefreshChoice.KeepCellsAndHoles, "x");
                    Check(keep == "kept (x): cells, everything under them and terrain holes left as they are; skipped 0 cell deletion(s), 0 rebuild(s) of missing cells, 0 new cell(s), 0 terrain tile hole overwrite(s), 1 cell content change(s) (steps cells, foliage, cellColliders, terrainHoles); still refreshed: 3 generated asset / map-wide replacement(s)", keep);
                });
                Run("refresh.plan.runs_gate", () =>
                {
                    foreach (RefreshScope sc2 in Enum.GetValues(typeof(RefreshScope)))
                    {
                        Check(RefreshPlan.Runs(RefreshChoice.ApplyAll, sc2) && !RefreshPlan.Runs(RefreshChoice.Cancel, sc2), "apply / cancel " + sc2);
                        bool keep = sc2 == RefreshScope.Assets || sc2 == RefreshScope.MapWide || sc2 == RefreshScope.Report;
                        Check(RefreshPlan.Runs(RefreshChoice.KeepCellsAndHoles, sc2) == keep, "keep " + sc2);
                    }
                });
                Run("refresh.plan.dialog_buttons", () =>
                {
                    // DisplayDialogComplex: 0 = ok "Apply everything", 1 = cancel "Cancel" (also Esc / close), 2 = alt "Keep".
                    Check(RefreshPlan.FromDialogButton(0) == RefreshChoice.ApplyAll && RefreshPlan.FromDialogButton(1) == RefreshChoice.Cancel &&
                          RefreshPlan.FromDialogButton(2) == RefreshChoice.KeepCellsAndHoles && RefreshPlan.FromDialogButton(-1) == RefreshChoice.Cancel, "mapping");
                });
                Run("refresh.plan.holes", () =>
                {
                    var p = new RefreshPlan();
                    p.AddTile("same", null, true, grid(2, true), true, grid(2, true), null);     // export PNG = what it has
                    RefreshPlan.TileItem paint = p.AddTile("paint", "s.unity:T/paint, TerrainData td/paint.asset", true, grid(3, true), true, grid(1, true), null, new string[0], "td:paint");
                    p.AddTile("clear", null, true, grid(2, true), false, null, null);            // export gives none: cleared
                    p.AddTile("solid", null, true, grid(0, true), false, null, null);            // no PNG and already solid
                    p.AddTile("other", null, false, null, false, null, null);                    // not in the manifest
                    p.AddTile("bad", null, true, grid(0, true), true, null, "x.png does not decode");
                    Check(string.Join(",", p.Tiles.Select(t => t.Tile + ":" + t.Differ + ":" + t.HolesNow + ":" + t.HolesExport + ":" + t.Cleared)) ==
                          "paint:2:3:1:False,clear:2:2:0:True", string.Join(",", p.Tiles));
                    Check(p.TilesUnchanged == 2 && p.TilesUnlisted == 1 && p.TilesUnusable.Count == 1 && p.OverwritesHoles && !p.DeletesCells, "counts");
                    // The planned write is the decoded grid, kept with its target, and checked against the holes it saw.
                    Check((string)paint.Target == "td:paint" && !paint.Write[0, 0] && paint.Write[0, 1] && !paint.Have[0, 2], "planned grid");
                    Check(RefreshPlan.SameHoles(paint, grid(3, true)) && !RefreshPlan.SameHoles(paint, grid(4, true)) && !RefreshPlan.SameHoles(paint, new bool[2, 2]), "revalidation");
                    Check(p.Summary().StartsWith("- overwrites the holes of 2 terrain tile(s) (they differ from the export, likely hand-painted): paint (2 cells), clear (2 cells)\n", StringComparison.Ordinal), p.Summary());
                    Check(p.Summary().EndsWith("(CASTLEMIST holes plan lines).", StringComparison.Ordinal), p.Summary());
                    Check(p.Lines()[0] == "terrain holes: 2 tile(s) change, 2 unchanged, 1 not in the export (left as they are), 1 skipped (unusable holes PNG)", p.Lines()[0]);
                    Check(p.Lines()[1].EndsWith("[s.unity:T/paint, TerrainData td/paint.asset]", StringComparison.Ordinal), p.Lines()[1]);
                    Check(p.Outcome(RefreshChoice.KeepCellsAndHoles, "x") == "kept (x): skipped 2 terrain tile hole overwrite(s); holes left as they are", "holes outcome");
                    var q = new RefreshPlan();
                    q.AddTile("same", null, true, grid(2, true), true, grid(2, true), null);
                    Check(!q.Destructive && q.TilesUnchanged == 1, "unchanged holes: nothing to ask, nothing written");
                });
                Run("refresh.plan.holes_shared_terrain_data", () =>
                {
                    // R15-4: a TerrainData another tile or scene also uses is refused, never written.
                    var p = new RefreshPlan();
                    Check(p.AddTile("0_0", "a.unity:T/0_0, TerrainData td.asset", true, grid(1, true), false, null, null, new[] { "terrain b.unity:T/0_0" }, "td") == null, "refused");
                    Check(p.Tiles.Count == 0 && p.TilesRefused.Count == 1 && p.TilesRefused[0].StartsWith("0_0: its TerrainData [a.unity:T/0_0, TerrainData td.asset] is also used by terrain b.unity:T/0_0", StringComparison.Ordinal), p.TilesRefused[0]);
                    Check(!p.Destructive && p.Lines()[0].EndsWith(", 1 refused (shared TerrainData)", StringComparison.Ordinal), p.Lines()[0]);
                    // A shared TerrainData that would not change is simply unchanged.
                    Check(p.AddTile("1_0", null, true, grid(0, true), false, null, null, new[] { "x" }) == null && p.TilesUnchanged == 1, "unchanged shared");
                });
                Run("refresh.plan.empty", () =>
                {
                    RefreshPlan p = RefreshPlan.ForCells(S(new[] { sc("a", 0), sc("b", 1) }), L(new[] { at("b", 1), at("a", 0) }), Rec(new[] { at("a", 0), at("b", 1) }), null, Tol, "1 cm");
                    Check(!p.Destructive && p.DeleteCells.Count + p.AddCells.Count + p.RestoreCells.Count == 0, "empty");
                    Check(RefreshPlan.Decide(p, true, false, never, out string why) == RefreshChoice.ApplyAll && why == "nothing to delete, overwrite or replace", why);
                    Check(RefreshPlan.Decide(p, false, false, never, out why) == RefreshChoice.ApplyAll, "no question");
                    Check(p.Lines()[0] == "record of the last build: yes" && p.Lines()[1] == "move tolerance: 1 cm", p.Lines()[0]);
                });
                Run("refresh.plan.batch_default", () =>
                {
                    RefreshPlan p = RefreshPlan.ForCells(S(new[] { sc("a", 0), sc("gone", 1) }), L(new[] { at("a", 0) }), null, "none", Tol, "1 cm");
                    p.AddTile("t", null, true, grid(1, true), false, null, null);
                    Check(p.Destructive, "destructive");
                    // Batch mode keeps and never asks, even with a question that would apply; so does a script with neither option.
                    Check(RefreshPlan.Decide(p, true, false, never, out string why) == RefreshChoice.KeepCellsAndHoles && why.StartsWith("batch mode"), why);
                    Check(RefreshPlan.Decide(p, false, false, null, out why) == RefreshChoice.KeepCellsAndHoles && why.StartsWith("scripted call"), why);
                    // Only the explicit option runs everything without asking.
                    Check(RefreshPlan.Decide(p, true, true, never, out why) == RefreshChoice.ApplyAll && why == "the caller allowed deletions", why);
                    Check(p.Outcome(RefreshChoice.KeepCellsAndHoles, why).Contains("skipped 1 cell deletion(s), 0 rebuild(s) of missing cells, 0 new cell(s), 1 terrain tile hole overwrite(s)"),
                          p.Outcome(RefreshChoice.KeepCellsAndHoles, why));
                    Check(RefreshPlan.Decide(p, false, false, q => RefreshChoice.KeepCellsAndHoles, out why) == RefreshChoice.KeepCellsAndHoles && why == "the user chose to keep cells and holes", why);
                    Check(p.Outcome(RefreshChoice.Cancel, "c") == "cancelled (c): nothing changed", "cancel");
                });
                Run("refresh.plan.dialog_truncates", () =>
                {
                    var cells = Enumerable.Range(0, 14).Select(k => at("r" + k, k)).ToArray();
                    RefreshPlan p = RefreshPlan.ForCells(S(cells.Select(c => sc(c.Key, c.Value[0])).ToArray()), L(new KeyValuePair<string, double[]>[0]), Rec(cells), null, Tol, "1 cm");
                    string s = p.Summary();
                    Check(s.Contains("Cell_r2, and 11 more") && !s.Contains("Cell_r3"), s);
                    Check(p.Lines().Count(l => l.StartsWith("delete Cell_r", StringComparison.Ordinal)) == 14, "full list");
                });
                Run("refresh.manifest_rejects_duplicate_cell_ids", () =>
                {
                    // R15-7: a repeated cell id is an error before anything changes (import, refresh, holes menu).
                    string two = Minimal.Replace("\"cells\":[]", "\"cells\":[{\"id\":\"0_0\",\"origin\":[0,0,0],\"instances\":[]},{\"id\":\"0_0\",\"origin\":[5,0,0],\"instances\":[]}]");
                    Throws<ManifestException>(() => WorldManifest.Parse(two), "cell id '0_0' appears more than once in manifest.cells");
                    Check(RefreshPlan.Duplicates(new[] { "a", "b", "a", "a", "c", "b" }).SequenceEqual(new[] { "a", "b" }), "duplicates");
                });
                Run("refresh.editmode_fixture_manifest_parses", () =>
                {
                    // The manifest the Unity EditMode tests (Castlemist.Editor.Tests) write.
                    WorldManifest m = WorldManifest.Parse(EditModeFixtureManifest);
                    Check(m.MapFileId == 990000007 && m.Cells.Count == 2 && m.UnityTerrain.Tiles.Count == 2, "parsed");
                    Check(m.UnityTerrain.Tiles[0].Holes == "terrain/0_0_holes.png" && m.UnityTerrain.Tiles[1].Holes == null, "holes");
                    Check(m.MapToUnity(m.Cells[1].Origin)[0] == 1000, "origin");
                });
            }
            // GW2ParticleMath: the same hand values as tests/test_fx.cpp (the C++ originals).
            // ---- SafeFiles (C2 item 3: T06-F01, T07-F12, T12c-F03)
            string sfRoot = Path.Combine(Path.GetTempPath(), "cm_safefiles_" + Guid.NewGuid().ToString("N").Substring(0, 8));
            Directory.CreateDirectory(sfRoot);
            Func<string, string[]> names = d => Directory.GetFileSystemEntries(d).Select(Path.GetFileName).OrderBy(x => x, StringComparer.Ordinal).ToArray();
            Run("safefiles.write_replace_and_bytes", () =>
            {
                string d = Path.Combine(sfRoot, "w"); Directory.CreateDirectory(d);
                string f = Path.Combine(d, "a.json");
                SafeFiles.WriteAllText(f, "one\n");
                SafeFiles.WriteAllText(f, "two, longer\n");
                Check(File.ReadAllText(f) == "two, longer\n", "replaced");
                byte[] b = File.ReadAllBytes(f);
                Check(b[0] == (byte)'t', "no byte-order mark");
                File.WriteAllText(f + ".tmp", "not ours");   // the old fixed temporary name is never used
                SafeFiles.WriteAllBytes(f, new byte[] { 0, 1, 2, 255 });
                Check(File.ReadAllBytes(f).SequenceEqual(new byte[] { 0, 1, 2, 255 }), "bytes");
                Check(File.ReadAllText(f + ".tmp") == "not ours", "foreign temp untouched");
                Check(names(d).SequenceEqual(new[] { "a.json", "a.json.tmp" }), "no temp left: " + string.Join(",", names(d)));
                SafeFiles.Copy(f + ".tmp", f);
                Check(File.ReadAllText(f) == "not ours", "copy");
            });
            Run("safefiles.failed_write_keeps_the_target", () =>
            {
                string d = Path.Combine(sfRoot, "fail"); Directory.CreateDirectory(d);
                string f = Path.Combine(d, "keep.json");
                SafeFiles.WriteAllText(f, "old");
                Directory.CreateDirectory(Path.Combine(d, "dir.json"));
                Throws<Exception>(() => SafeFiles.WriteAllText(Path.Combine(d, "dir.json"), "x"), null);   // a folder at the target
                Throws<FileNotFoundException>(() => SafeFiles.Copy(Path.Combine(d, "missing"), f), null);   // the source fails
                Check(File.ReadAllText(f) == "old", "target kept");
                Check(names(d).SequenceEqual(new[] { "dir.json", "keep.json" }), "no temp left: " + string.Join(",", names(d)));
            });
            Run("safefiles.backup_dirs_are_never_reused", () =>
            {
                string parent = Path.Combine(sfRoot, "Backup");
                var when = new DateTime(2026, 12, 4, 10, 11, 12);
                string a = SafeFiles.NewBackupDir(parent, "map_matreexport", when);
                string b = SafeFiles.NewBackupDir(parent, "map_matreexport", when);   // a retry in the same second
                Check(a.EndsWith("map_matreexport_2026-12-04_101112", StringComparison.Ordinal), a);
                Check(b == a + "_2", b);
                string src = Path.Combine(sfRoot, "src.txt");
                File.WriteAllText(src, "pristine");
                SafeFiles.BackupCopy(src, Path.Combine(a, "sub", "src.txt"));
                File.WriteAllText(src, "modified");
                Throws<IOException>(() => SafeFiles.BackupCopy(src, Path.Combine(a, "sub", "src.txt")), null);
                Check(File.ReadAllText(Path.Combine(a, "sub", "src.txt")) == "pristine", "first backup kept");
                Check(SafeFiles.FreeDirName(a) == a + "_3", "free name skips both");
                Check(!Directory.Exists(a + "_3"), "FreeDirName does not create");
            });
            Run("safefiles.preserve_edited_scene", () =>
            {
                string d = Path.Combine(sfRoot, "scene"); Directory.CreateDirectory(d);
                string s = Path.Combine(d, "GW2_50.unity");
                Check(SafeFiles.PreserveEdited(s) == null, "no scene yet");
                File.WriteAllText(s, "generated 1");
                SafeFiles.StampGenerated(s);
                Check(SafeFiles.PreserveEdited(s) == null, "unchanged since the import: no copy");
                File.WriteAllText(s, "generated 1 + VRChat descriptor");   // the user's work
                string kept = SafeFiles.PreserveEdited(s);
                Check(kept == Path.Combine(d, "GW2_50.prev.unity"), "kept at " + kept);
                Check(File.ReadAllText(kept) == "generated 1 + VRChat descriptor", "the edit is kept");
                File.WriteAllText(s, "generated 2");   // re-import, then a second edit without a stamp
                string kept2 = SafeFiles.PreserveEdited(s);
                Check(kept2 == Path.Combine(d, "GW2_50.prev2.unity"), "second copy " + kept2);
                Check(File.ReadAllText(kept) == "generated 1 + VRChat descriptor", "the first copy is never overwritten");
                Check(names(d).Contains(".GW2_50.unity.generated-sha1"), "stamp is a dot file");
            });
            Run("safefiles.guid_preflight", () =>
            {
                string d = Path.Combine(sfRoot, "meta"); Directory.CreateDirectory(d);
                string m = Path.Combine(d, "a.png.meta");
                File.WriteAllText(m, "fileFormatVersion: 2\nguid: 0123456789abcdef0123456789abcdef\nTextureImporter:\n");
                Check(GuidPreflight.MetaGuid(m) == "0123456789abcdef0123456789abcdef", "meta guid");
                Check(GuidPreflight.MetaGuid(Path.Combine(d, "none.meta")) == null, "missing meta");
                var c = GuidPreflight.Conflicts(new[]
                {
                    new GuidPreflight.Planned("aaaa", "Assets/Kit/a.png", "bbbb"),   // occupied by another asset
                    new GuidPreflight.Planned("cccc", "Assets/Kit/c.png", "cccc"),   // the same asset: fine
                    new GuidPreflight.Planned("dddd", "Assets/Kit/d.png", null),     // new: fine
                });
                Check(c.Count == 1 && c[0].Contains("Assets/Kit/a.png") && c[0].Contains("bbbb"), "one conflict: " + string.Join("; ", c));
            });
            Run("safefiles.copy_new_never_replaces", () =>
            {
                string d = Path.Combine(sfRoot, "copynew"); Directory.CreateDirectory(d);
                string src = Path.Combine(d, "src.png"), dst = Path.Combine(d, "dst.png");
                File.WriteAllBytes(src, new byte[] { 1, 2, 3 });
                SafeFiles.CopyNew(src, dst);
                Check(File.ReadAllBytes(dst).SequenceEqual(new byte[] { 1, 2, 3 }), "copied whole");
                File.WriteAllBytes(src, new byte[] { 9 });
                Throws<IOException>(() => SafeFiles.CopyNew(src, dst), null);   // exists: left alone
                Check(File.ReadAllBytes(dst).SequenceEqual(new byte[] { 1, 2, 3 }), "existing kept");
                Check(names(d).SequenceEqual(new[] { "dst.png", "src.png" }), "no temp left: " + string.Join(",", names(d)));
            });
            Run("safefiles.guid_from_the_exact_meta_text", () =>
            {
                const string A = "0123456789abcdef0123456789abcdef", B = "fedcba9876543210fedcba9876543210";
                Check(GuidPreflight.GuidOf("fileFormatVersion: 2\nguid: " + A + "\n") == A, "parsed");
                Check(GuidPreflight.GuidOf("fileFormatVersion: 2\r\nguid: " + A + "\r\nTextureImporter:\r\n") == A, "CRLF");
                Check(GuidPreflight.GuidOf("fileFormatVersion: 2\nguid: nothex\n") == null, "malformed");
                Check(GuidPreflight.GuidOf("fileFormatVersion: 2\n") == null, "none");
                Check(GuidPreflight.GuidOf(null) == null, "no text");
                // the source .meta on disk changed since the editor cached GUID A: refused
                Check(GuidPreflight.SourceMismatch("Assets/K/a.png", A, "guid: " + A + "\n") == null, "same source guid");
                string sm = GuidPreflight.SourceMismatch("Assets/K/a.png", A, "guid: " + B + "\n");
                Check(sm != null && sm.Contains(B) && sm.Contains(A), "changed source guid: " + sm);
                Check(GuidPreflight.SourceMismatch("Assets/K/a.png", A, "garbage") != null, "unreadable source guid");
                // an existing destination .meta whose GUID cannot be read is refused, not taken for absent
                Check(GuidPreflight.UnreadableDestination("Assets/K/a.png", null) == null, "no destination meta");
                Check(GuidPreflight.UnreadableDestination("Assets/K/a.png", "guid: " + A + "\n") == null, "readable");
                Check(GuidPreflight.UnreadableDestination("Assets/K/a.png", "broken") != null, "unreadable destination");
            });
            Run("safefiles.revalidate_before_apply", () =>
            {
                const string A = "0123456789abcdef0123456789abcdef", B = "fedcba9876543210fedcba9876543210";
                string d = Path.Combine(sfRoot, "revalidate"); Directory.CreateDirectory(d);
                string m = Path.Combine(d, "a.png.meta");
                Check(GuidPreflight.Revalidate("a.png", m, false, A) == null, "still new");
                File.WriteAllText(m, "guid: " + A + "\n");
                Check(GuidPreflight.Revalidate("a.png", m, false, A).Contains("appeared"), "appeared since the plan");
                Check(GuidPreflight.Revalidate("a.png", m, true, A) == null, "unchanged");
                File.WriteAllText(m, "guid: " + B + "\n");
                Check(GuidPreflight.Revalidate("a.png", m, true, A).Contains(B), "another guid since the plan");
                File.WriteAllText(m, "broken");
                Check(GuidPreflight.Revalidate("a.png", m, true, A) != null, "unreadable guid");
                using (new FileStream(m, FileMode.Open, FileAccess.Read, FileShare.None))   // held exclusively: an I/O error
                    Check(GuidPreflight.Revalidate("a.png", m, true, A).Contains("cannot be read"), "read error is not absence");
                File.Delete(m);
                Check(GuidPreflight.Revalidate("a.png", m, true, A).Contains("disappeared"), "vanished since the plan");
            });
            try { Directory.Delete(sfRoot, true); } catch (IOException) { }

            Run("particles.presets", () =>
            {
                Func<float, float, bool> near = (a, b) => Math.Abs(a - b) < 2e-3f;
                Check(near(GW2ParticleMath.CurvePreset(0, 0.3f), 1f), "preset 0");
                Check(near(GW2ParticleMath.CurvePreset(1, 0.3f), 0.3f), "preset 1");
                Check(near(GW2ParticleMath.CurvePreset(9, 0.5f), 0.25f), "preset 9");
                Check(near(GW2ParticleMath.CurvePreset(17, 0.25f), 0.5f), "preset 17");
                float t = 0.5f, a2 = -1.0347f * t + 21.174f * t * t - 40.278f * t * t * t + 20.139f * t * t * t * t;
                Check(near(GW2ParticleMath.CurvePreset(3, t), a2 * 0.75f + 0.25f), "preset 3");
                Check(near(GW2ParticleMath.CurvePreset(11, 1f), 1f), "preset 11 ends at 1");
                Check(near(GW2ParticleMath.CurvePreset(99, 0.5f), 1f), "past the table");
            });
            Run("particles.flags", () =>
            {
                Check(GW2ParticleMath.RuntimeFlags(0x4) == 0x10, "0x4");
                Check(GW2ParticleMath.RuntimeFlags(0x400) == 0x200, "0x400");
                Check(GW2ParticleMath.RuntimeFlags(0x80000) == 0x1, "0x80000");
                Check(Math.Abs(GW2ParticleMath.ScalePreset(9, 0.25f, 0x400) - 0.5625f) < 1e-6f, "reversed");
                Check(Math.Abs(GW2ParticleMath.ScalePreset(9, 0.25f, 0x200) - 0.9375f) < 1e-6f, "inverted");
                Check(Math.Abs(GW2ParticleMath.OpacityPreset(9, 0.25f, 0x80) - 0.9375f) < 1e-6f, "opacity inverted");
            });
            Run("particles.colour_and_alignment", () =>
            {
                Check(Math.Abs(GW2ParticleMath.ColourWeight(0.75f, 0.5f, 0f, 1f) - 0.5f) < 1e-6f, "ping-pong");
                Check(GW2ParticleMath.ColourWeight(0.7f, 0f, 0f, 1f) == 0f, "period 0");
                Check(GW2ParticleMath.ColourWeight(0.6f, 1f, 0.5f, 0.5f) == 1f, "step");
                Check(GW2ParticleMath.ColourWeight(0.4f, 1f, 0.5f, 0.5f) == 0f, "step below");
                int[] expect = { 1, 5, 4, 2, 0, 3 };
                for (int f = 0; f < 6; ++f) Check(GW2ParticleMath.AlignmentCase(f) == expect[f], "alignment " + f);
                Check(GW2ParticleMath.AlignmentCase(6) == -1, "alignment 6");
            });
            Run("minijson.values", () =>
            {
                var d = (Dictionary<string, object>)MiniJson.Parse(
                    "{\"a\":[[1,2],[3,-4.5e1]],\"s\":\"x\\\"\\u00e9\\n\",\"t\":true,\"f\":false,\"n\":null,\"e\":{}}");
                var a = (List<object>)d["a"];
                Check(((List<object>)a[1]).Count == 2, "nested");
                Check((double)((List<object>)a[1])[1] == -45.0, "exponent");
                Check((string)d["s"] == "x\"é\n", "escapes");
                Check((bool)d["t"] && !(bool)d["f"] && d["n"] == null, "literals");
                Check(((Dictionary<string, object>)d["e"]).Count == 0, "empty object");
                Check(((List<object>)MiniJson.Parse(" [ ] ")).Count == 0, "empty array");
                Check((double)MiniJson.Parse("﻿0.5") == 0.5, "BOM");
            });
            Run("minijson.errors", () =>
            {
                Throws<FormatException>(() => MiniJson.Parse("NaN"), "unexpected");
                Throws<FormatException>(() => MiniJson.Parse("[1] x"), "trailing");
                Throws<FormatException>(() => MiniJson.Parse("\"abc"), "unterminated");
                Throws<FormatException>(() => MiniJson.Parse("[1,]"), "unexpected");
                Throws<FormatException>(() => MiniJson.Parse("{\"a\" 1}"), "':'");
                Throws<FormatException>(() => MiniJson.Parse("01"), "trailing");
                Throws<FormatException>(() => MiniJson.Parse("1e999"), "range");
                Throws<FormatException>(() => MiniJson.Parse(""), "end");
            });
            Run("manifest.nulls", () =>
            {
                WorldManifest m = WorldManifest.Parse(Minimal);
                Check(m.MapFileId == 7, "fileId");
                Check(m.Light == null && m.Water == null && m.FrameProbe == null && m.Sky == null && m.SpawnUnity == null, "nulls");
                Check(Math.Abs(m.UnityScale - 0.0254) < 1e-12, "default scale");
                double[] u = m.MapToUnity(new double[] { 1, 2, 3 });
                Check(u[0] == 1 && u[1] == -3 && u[2] == 2, "toUnity default");
            });
            Run("manifest.map_lights", () =>
            {
                string L(int state, string strength, string more) => "{\"unity\":[1,2,3],\"color\":[1,1,1],\"intensity\":-0.5,\"near\":0,\"far\":10,\"flags\":0,\"spot\":true" +
                    (strength != null ? ",\"state\":" + state + ",\"strength\":" + strength : "") + more + "}";
                WorldManifest With(params string[] l) => WorldManifest.Parse(Minimal.Replace("\"warnings\":[]",
                    "\"mapLights\":{\"present\":true,\"lights\":[" + string.Join(",", l) + "]},\"warnings\":[]"));
                // two pairs: dim by day and bright by night; off by day. Then one record without its other half.
                WorldManifest m = With(L(0, "0.5", ",\"unityDirection\":[9,9,9],\"mapDirection\":[1,2,3]"), L(1, "2", ""), L(0, "0", ""), L(1, "1", ""), L(0, "3", ""));
                Check(m.HasLightStrength && m.MapLights[1].Strength == 2 && m.MapLights[1].State == 1, "strength and state");
                Check(string.Join(",", m.ShiningLights(false)) == "0,4", "by day " + string.Join(",", m.ShiningLights(false)));
                Check(string.Join(",", m.ShiningLights(true)) == "1,3,4", "by night " + string.Join(",", m.ShiningLights(true)));
                double[] d = m.MapLights[0].UnityDirection;
                Check(d[0] == 1 && d[1] == -3 && d[2] == 2, "mapDirection through the frame");
                Check(!With(L(0, "1", ""), L(0, null, "")).HasLightStrength, "one without: an older reading");
                m = With(L(0, null, ",\"unityDirection\":[0,-1,0],\"curve\":{\"type\":1,\"noise\":0,\"gust\":0.5}"));
                Check(!m.HasLightStrength && m.MapLights[0].Strength == null && m.MapLights[0].UnityDirection[1] == -1, "an older export");
                Check(!m.MapLights[0].Flickers, "an older export: gusts alone did not count");
                bool Flickers(int flags, string curve) => With(L(0, "1", ",\"curve\":" + curve).Replace("\"flags\":0", "\"flags\":" + flags)).MapLights[0].Flickers;
                Check(!Flickers(0, "{\"type\":1}") && Flickers(0, "{\"type\":1,\"gust\":0.5}") && Flickers(0, "{\"type\":262145}") && Flickers(0, "{\"type\":32}"), "what flickers");
                Check(!Flickers(2, "{\"type\":32}"), "file flag 2: steady");
            });
            Run("lights.curves", () =>
            {
                // the numbers of tests/test_render_world_lights.cpp
                Check(GW2LightMath.CurveIndex(0) == 0 && GW2LightMath.CurveIndex(1) == 0 && GW2LightMath.CurveIndex(0x40001) == 0 &&
                      GW2LightMath.CurveIndex(32) == 5 && GW2LightMath.CurveIndex(0x20000) == 17, "the index is a bit");
                foreach (int i in new[] { 1, 9, 10, 11 }) Check(Math.Abs(GW2LightMath.Curve(i, 0)) < 1e-3 && Math.Abs(GW2LightMath.Curve(i, 1) - 1) < 1e-2, "up " + i);
                foreach (int i in new[] { 15, 16, 17 }) Check(Math.Abs(GW2LightMath.Curve(i, 0.5) - 1) < 1e-3 && Math.Abs(GW2LightMath.Curve(i, 1)) < 1e-3, "up and down " + i);
                Check(GW2LightMath.Curve(0, 0.3) == 1 && GW2LightMath.Curve(99, 0.3) == 1, "steady");
                float[] t = GW2LightMath.Table();
                for (int c = 0; c < GW2LightMath.Curves; ++c)
                    for (int k = 0; k < 100; ++k)
                    {
                        double x = k / 100.0 * GW2LightMath.Steps;
                        int at = c * (GW2LightMath.Steps + 1) + (int)x;
                        double v = t[at] + (t[at + 1] - t[at]) * (x - (int)x);
                        Check(Math.Abs(v - GW2LightMath.Curve(c, k / 100.0)) < 0.02, "table " + c + " at " + k);
                    }
            });
            Run("manifest.version_refused", () =>
            {
                Throws<ManifestException>(() => WorldManifest.Parse(Minimal.Replace("\"version\":1", "\"version\":2")), "major version 2");
                Throws<ManifestException>(() => WorldManifest.Parse(Minimal.Replace("castlemist-world", "other")), "manifest.format");
                Throws<ManifestException>(() => WorldManifest.Parse(Minimal.Replace("\"fileId\":7", "\"fileId\":\"7\"")), "manifest.map.fileId");
                Throws<ManifestException>(() => WorldManifest.Parse("[1"), "manifest.json");
            });
            Run("manifest.model_position", () =>
            {
                // A region export keeps scene.models indices: instances and records name the position instead.
                WorldManifest m = WorldManifest.Parse(Minimal.Replace("\"models\":[]",
                    "\"models\":[{\"index\":5,\"fileId\":11,\"status\":\"ok\"},{\"index\":9,\"fileId\":12,\"status\":\"ok\"}]"));
                Check(m.Models[1].Index == 9 && m.Models[1].Position == 1 && m.Models[0].Position == 0, "position");
            });
            Run("summary.plan_line", () =>
            {
                var s = new ImportSummary { materials = 4, prefabs = 3, controllers = 1, cells = 1, instances = 4, colliders = 1, terrainColliders = 1, water = 1, lights = 1, skybox = 0, foliageTrees = 2, foliagePatches = 2, lodPrefabs = 3, lodTreePrefabs = 1, lodOverrides = 1 };
                // The world_manifest_plan ctest's expected line for the fixture, verbatim.
                Check(s.PlanLine() == MeshPlan, s.PlanLine());
                // v0.6.1: the importer-only counts go on their own line and never change the PLAN line.
                s.riggedStatic = 2;
                s.constantClips = 5;
                Check(s.PlanLine() == MeshPlan, "extra counts in PLAN: " + s.PlanLine());
                Check(s.CountsLine() == "IMPORT riggedStatic=2 constantClips=5", s.CountsLine());
            });
            Run("lods.screen_height", () =>
            {
                // h(d) = size / (2 d tan 30): 2 tan 30 = 1.1547; scale cancels (Task 15b).
                double k = 2 * Math.Tan(Math.PI / 6);
                Check(Math.Abs(ModelLods.ScreenHeight(100, 3500) - 100 / (3500 * k)) < 1e-12, "formula");
                Check(double.IsPositiveInfinity(ModelLods.ScreenHeight(100, 0)) && ModelLods.ScreenHeight(0, 10) == 0, "edges");
                double[] h = ModelLods.TransitionHeights(100, new[] { 1500.0, 7500.0 }, 3, ModelLods.PropCullHeight);
                Check(h.Length == 3 && Math.Abs(h[0] - 100 / (1500 * k)) < 1e-12 && Math.Abs(h[1] - 100 / (7500 * k)) < 1e-12 && h[2] == ModelLods.PropCullHeight, "props");
                Check(ModelLods.PropCull(2) == ModelLods.PropCullHeight / 2 && ModelLods.PropCull(0) == ModelLods.PropCullHeight, "prop cull x Distance");
                // A tree culled (fadeFar 5000) before its LOD2 switch (7500): LOD2 dropped.
                double cull = FoliageRecords.CullHeight(100, 5000);
                h = ModelLods.TransitionHeights(100, new[] { 1500.0, 7500.0 }, 3, cull);
                Check(h.Length == 2 && h[1] == cull && h[0] > h[1], "tree drop");
                // Culled before LOD1 too: LOD0 only.
                h = ModelLods.TransitionHeights(100, new[] { 1500.0, 7500.0 }, 3, FoliageRecords.CullHeight(100, 1000));
                Check(h.Length == 1, "LOD0 only");
                // d1 = d2 and a 0 distance: strictly decreasing, clamped to 1.
                h = ModelLods.TransitionHeights(100, new[] { 0.0, 0.0 }, 3, 0);
                Check(h.Length == 3 && h[0] == 1.0 && h[1] < h[0] && h[1] > 0.99 && h[2] == 0, "clamp");
                h = ModelLods.TransitionHeights(100, new[] { 2000.0, 2000.0 }, 3, 0);
                Check(h[1] < h[0], "equal distances");
                Check(ModelLods.TransitionHeights(100, null, 1, 0.01).Length == 1, "one level");
            });
            Run("lods.assign", () =>
            {
                string b;
                Check(ModelLods.LevelOf("101_mesh0_LOD2", out b) == 2 && b == "101_mesh0", "suffix");
                Check(ModelLods.LevelOf("101_mesh0", out b) == 0 && b == "101_mesh0", "plain");
                Check(ModelLods.LevelOf("x_LOD0", out b) == 0, "LOD0 suffix is a name");
                var orphans = new List<string>();
                List<int>[] a = ModelLods.Assign(new[] { "a_0", "b_1", "a_0_LOD1", "a_0_LOD2", "b_1_LOD2", "c_2" }, 3, orphans);
                Check(string.Join(",", a[0]) == "0,1,5", "LOD0");
                Check(string.Join(",", a[1]) == "2,1,5", "LOD1: b repeats LOD0, c repeats LOD0");
                Check(string.Join(",", a[2]) == "3,4,5", "LOD2");
                Check(orphans.Count == 0, "no orphans");
                ModelLods.Assign(new[] { "z_LOD1", "y_0_LOD3" }, 2, orphans);
                Check(orphans.Count == 3, "orphans: z_LOD1 has no LOD0; y_0_LOD3 has none and is past the levels");
            });
            Run("lods.far", () =>
            {
                var far = new HashSet<string> { "lod_1" };
                bool hasFar;
                // One level: the stand-in is LOD1.
                List<int>[] a = ModelLods.Assign(new[] { "buttress_0", "lod_1" }, 1, far, out hasFar);
                Check(hasFar && a.Length == 2 && string.Join(",", a[0]) == "0" && string.Join(",", a[1]) == "1", "1 level");
                Check(ModelLods.LevelCount(1, true) == 2 && ModelLods.LevelCount(2, true) == 3 && ModelLods.LevelCount(3, true) == 3 &&
                      ModelLods.LevelCount(3, false) == 3, "level counts");
                // Two levels: LOD0, LOD1, then the stand-in.
                a = ModelLods.Assign(new[] { "a_0", "a_0_LOD1", "lod_1" }, 2, far, out hasFar);
                Check(a.Length == 3 && string.Join(",", a[1]) == "1" && string.Join(",", a[2]) == "2", "2 levels");
                // Three levels: the stand-in takes LOD2's place; its own _LOD1 is never drawn.
                a = ModelLods.Assign(new[] { "a_0", "a_0_LOD1", "a_0_LOD2", "lod_1", "lod_1_LOD1" }, 3, far, out hasFar);
                Check(a.Length == 3 && string.Join(",", a[1]) == "1" && string.Join(",", a[2]) == "3", "3 levels");
                Check(ModelLods.IsFar("lod_1_LOD1", far) && !ModelLods.IsFar("a_0", far) && !ModelLods.IsFar("lod_1", null), "IsFar");
                // Only stand-ins: drawn as ordinary meshes.
                a = ModelLods.Assign(new[] { "lod_1" }, 1, far, out hasFar);
                Check(!hasFar && a.Length == 1 && string.Join(",", a[0]) == "0", "stand-ins only");
                // No stand-in present: Assign's own result.
                a = ModelLods.Assign(new[] { "a_0" }, 1, far, out hasFar);
                Check(!hasFar && a.Length == 1, "none present");
            });
            Run("manifest.lods", () =>
            {
                WorldManifest m = WorldManifest.Parse(Minimal.Replace("\"models\":[]",
                    "\"models\":[{\"index\":0,\"fileId\":11,\"status\":\"ok\",\"lods\":{\"levels\":3,\"distances\":[1500,7500]," +
                    "\"distanceSource\":[\"lodOverride\",\"default\"],\"lodOverride\":[1500,0],\"triangles\":[12,8,4]," +
                    "\"farMeshes\":[\"lod_1\"],\"farTriangles\":2}}," +
                    "{\"index\":1,\"fileId\":12,\"status\":\"ok\"}]"));
                Check(m.Models[0].LodLevels == 3 && m.Models[0].LodDistances[1] == 7500, "lods");
                Check(m.Models[0].FarMeshes.Count == 1 && m.Models[0].FarMeshes[0] == "lod_1", "farMeshes");
                Check(m.Models[1].LodLevels == 1 && m.Models[1].LodDistances == null && m.Models[1].FarMeshes.Count == 0, "absent");
                Throws<ManifestException>(() => WorldManifest.Parse(Minimal.Replace("\"models\":[]",
                    "\"models\":[{\"index\":0,\"fileId\":11,\"status\":\"ok\",\"lods\":{\"levels\":4,\"distances\":[1,2]}}]")), "levels");
            });
            Run("foliage.fmix32_keep", () =>
            {
                Check(FoliageRecords.Fmix32(0) == 0 && FoliageRecords.Fmix32(1) == 0x514E28B7u && FoliageRecords.Fmix32(3) == 0x85F0B427u, "vectors");
                Check(!FoliageRecords.Keep(3, 0, 0.5f) && FoliageRecords.Keep(3, 1, 0.5f) && FoliageRecords.Keep(1, 0, 0.5f), "half");
                Check(FoliageRecords.Keep(0xFFFFFFFFu, 0, 0f) && FoliageRecords.Keep(3, 1, 0f) && !FoliageRecords.Keep(0, 0, 0f), "zero");
                Check(FoliageRecords.Keep(0xFFFFFFFEu, 0, 1f), "one");
                Check(FoliageRecords.DensityThreshold(0.3f) == 0.3 * 4294967296.0, "decimal density");
                int kept = 0;
                for (uint i = 0; i < 20000; ++i) if (FoliageRecords.Keep(i, 0, 0.5f)) ++kept;
                Check(kept > 9600 && kept < 10400, "kept " + kept);
            });
            Run("options.quest_and_names", () =>
            {
                ImportOptions q = ImportOptions.Quest();
                Check(q.terrain == TerrainMode.Mesh && q.foliage == FoliageMode.ColliderTrees && q.distance == 0.5f && q.density == 1f, "quest");
                Check(ImportOptions.ParseTerrain("terrain") == TerrainMode.UnityTerrain && ImportOptions.ParseFoliage("colliders") == FoliageMode.ColliderTrees, "parse");
                Throws<ArgumentException>(() => ImportOptions.ParseFoliage("some"), "foliage must be");
                // 2026-11-19: Castlemist is the default shader; Poiyomi is the one left out of the options line
                // (the line as before Castlemist's shaders), Castlemist is spelled out.
                Check(ImportOptions.ParseShader("castlemist") == ShaderMode.Castlemist && ImportOptions.ParseShader("poiyomi") == ShaderMode.Poiyomi &&
                      new ImportOptions().shader == ShaderMode.Castlemist, "shader");
                Check(new ImportOptions().ToString().EndsWith(" shader=castlemist"), "default shader in the options line");
                Check(new ImportOptions { shader = ShaderMode.Castlemist }.ToString().EndsWith(" shader=castlemist"), "castlemist in the options line");
                Check(!new ImportOptions { shader = ShaderMode.Poiyomi }.ToString().Contains("shader"), "poiyomi not in the options line");
                Check(ImportOptions.Name(ShaderMode.Poiyomi) == "poiyomi" && ImportOptions.Name(ShaderMode.Castlemist) == "castlemist", "names");
                Throws<ArgumentException>(() => ImportOptions.ParseShader("toon"), "shader must be");
                var skip = new ImportOptions { skipModels = " 3132765, 12;7\t" }.SkipModelIds();
                Check(skip.SetEquals(new long[] { 3132765, 12, 7 }), "skip models parse");
                Check(new ImportOptions { skipModels = "12,7" }.ToString().EndsWith(" skip=7,12"), "skip in the options line");
                Throws<ArgumentException>(() => new ImportOptions { skipModels = "12,abc" }.Validate(), "skip models");
                Throws<ArgumentException>(() => new ImportOptions { distance = 3f }.Validate(), "distance");
                Throws<ArgumentException>(() => new ImportOptions { density = -0.1f }.Validate(), "density");
                Check(FoliagePlan.PatchCapacity(12) == 1820 && FoliagePlan.PatchCapacity(30000) == 1 && FoliagePlan.PatchCapacity(0) == 21845, "capacity");
            });
            Run("options.environment", () =>
            {
                // 2026-10-22: SceneSetup's toggles; all on is the options line as before.
                var o = new ImportOptions();
                Check(o.fog && o.ambient && o.post && o.lightVolumes && o.reflectionProbes && o.occlusion && !o.ToString().Contains("noEnv"), "defaults");
                ImportOptions q = ImportOptions.Quest();
                Check(!q.post && q.fog && q.lightVolumes && q.reflectionResolution == 128 && q.lightVolumeBudget < o.lightVolumeBudget, "quest");
                Check(!q.haze && q.ToString().EndsWith(" noEnv=post,haze"), "quest line " + q);
                o.DisableEnv("Fog, lightvolumes");
                Check(!o.fog && !o.lightVolumes && o.post && o.ToString().EndsWith(" noEnv=fog,lightvolumes"), "disable " + o);
                ImportOptions c = o.Clone();
                c.post = false;
                Check(o.post && !c.post && !c.fog, "clone");
                o.DisableEnv("all");
                Check(!o.ambient && !o.occlusion && !o.reflectionProbes, "all");
                Throws<ArgumentException>(() => new ImportOptions().DisableEnv("dof"), "environment option");
            });
            Run("manifest.environment", () =>
            {
                WorldManifest none = WorldManifest.Parse(Minimal);
                Check(none.Environment == null, "absent");
                Check(WorldManifest.Parse(Minimal.Replace("\"warnings\":[]", "\"environment\":null,\"warnings\":[]")).Environment == null, "null");
                WorldManifest m = WorldManifest.Parse(Minimal.Replace("\"warnings\":[]",
                    "\"environment\":{\"preset\":1,\"lights\":[{\"color\":[1,0.9,0.8],\"intensity\":1.3,\"unityForward\":[0.7071,-0.7071,0]}," +
                    "{\"color\":[0.2,0.4,0.8],\"intensity\":0.5,\"unityForward\":[0,-1,0]}],\"shadowInfluence\":0.5,\"backlight\":null," +
                    "\"haze\":{\"near\":[0.5,0.6,0.7,0],\"far\":[0.7,0.8,0.9,0.5],\"height\":[0,0,0,0],\"distRange\":[1000,21000]," +
                    "\"heightRange\":[0,-500],\"heightRangeUnity\":[0,500],\"sunDirRange\":[0,1],\"depthCue\":0}," +
                    "\"effect\":{\"glow\":[1,0.5,0.5,1],\"glowLevel\":[0.8,0.6,0.7,1],\"glowAmplify\":1.5,\"saturation\":1.2," +
                    "\"tintColor\":[1,0.5,0,1],\"tintAmount\":0.5,\"ssaoAmount\":0.7,\"flags\":3,\"clutFileId\":null,\"clut\":null,\"clutLayout\":null}," +
                    "\"zones\":[{\"name\":\"z\",\"haze\":null,\"boundsUnity\":[0,0,1,1]}]},\"warnings\":[]"));
                WorldManifest.EnvironmentEntry e = m.Environment;
                Check(e != null && e.Preset == 1 && e.Lights.Count == 2 && e.Lights[0].Intensity == 1.3 && e.Backlight == null, "lights");
                Check(e.Haze.DistRange[1] == 21000 && e.Haze.Far[3] == 0.5 && e.Haze.HeightRangeUnity[1] == 500, "haze");
                Check(e.Effect.GlowAmplify == 1.5 && e.Effect.Saturation == 1.2 && e.Effect.TintFocus == null && e.Effect.Flags == 3 &&
                      e.Effect.ClutFileId == null && e.Effect.Clut == null && e.Effect.ClutLayout == null, "effect, absent fields null");
                Check(e.Zones.Count == 1 && e.Zones[0].Haze == null && e.Zones[0].BoundsUnity[2] == 1, "zones");

                // Fog: alphas 0 -> 0.5 over 1000..21000: the 0 crossing at 1000, the 1 crossing at 41000; colour 0 / 0.5 weighted: far.
                EnvironmentMath.Fog fog = EnvironmentMath.FogFromHaze(e.Haze, 0.0254);
                Check(Math.Abs(fog.Start - 1000 * 0.0254) < 1e-9 && Math.Abs(fog.End - 41000 * 0.0254) < 1e-9, "fog range " + fog.Start + ".." + fog.End);
                Check(Math.Abs(fog.Color[0] - 0.7) < 1e-12 && Math.Abs(fog.Color[2] - 0.9) < 1e-12, "fog colour");
                var flat = new WorldManifest.HazeEntry { Near = new double[] { 0, 0, 0, 1 }, Far = new double[] { 1, 1, 1, 1 }, DistRange = new double[] { 10, 20 } };
                fog = EnvironmentMath.FogFromHaze(flat, 1);
                Check(fog.Start == 10 && fog.End == 20 && Math.Abs(fog.Color[0] - 0.5) < 1e-12, "equal alphas: distRange itself, blended colour");
                Check(EnvironmentMath.FogFromHaze(new WorldManifest.HazeEntry { DistRange = new double[] { 5, 5 } }, 1) == null &&
                      EnvironmentMath.FogFromHaze(null, 1) == null, "no range");

                // Trilight: the fill points straight down (L = up): sky = colour x intensity, equator and ground 0.
                double[][] tri = EnvironmentMath.TrilightFromFills(e.Lights);
                Check(Math.Abs(tri[0][2] - 0.4) < 1e-12 && Math.Abs(tri[1][2]) < 1e-12 && tri[2][2] == 0, "trilight down");
                var side = new List<WorldManifest.EnvLight> { null, new WorldManifest.EnvLight { Color = new double[] { 1, 1, 1 }, Intensity = 1, UnityForward = new double[] { 2, 0, 0 } } };
                tri = EnvironmentMath.TrilightFromFills(side);
                Check(tri[0][0] == 0 && tri[2][0] == 0 && Math.Abs(tri[1][0] - 1 / Math.PI) < 1e-12, "trilight horizontal: ring mean 1/pi");
                Check(EnvironmentMath.TrilightFromFills(e.Lights.GetRange(0, 1)) == null, "sun only: no trilight");

                // The haze volume's heightRange: raw as stored, else from heightRangeUnity (lo, hi) as (-hi, -lo).
                bool fromUnity;
                double[] hr = EnvironmentMath.HazeHeightRange(e.Haze, out fromUnity);
                Check(hr[0] == 0 && hr[1] == -500 && !fromUnity, "raw heightRange");
                hr = EnvironmentMath.HazeHeightRange(new WorldManifest.HazeEntry { HeightRangeUnity = new double[] { 100, 900 } }, out fromUnity);
                Check(hr[0] == -900 && hr[1] == -100 && fromUnity, "from heightRangeUnity");
                Check(EnvironmentMath.HazeHeightRange(new WorldManifest.HazeEntry(), out fromUnity) == null, "none");

                EnvironmentMath.Bloom b = EnvironmentMath.BloomFromEffect(e.Effect);
                Check(b.Intensity == 1.5 && b.Threshold == 1 && b.Color[0] == 1 && b.Color[1] == 0.5, "bloom");
                Check(EnvironmentMath.BloomFromEffect(new WorldManifest.EffectEntry { GlowAmplify = 0 }) == null, "no bloom");
                Check(Math.Abs(EnvironmentMath.Saturation(1.2) - 20) < 1e-9 && EnvironmentMath.Saturation(1) == 0 && EnvironmentMath.Saturation(-5) == -100, "saturation");
                double[] cf = EnvironmentMath.ColorFilter(e.Effect.TintColor, e.Effect.TintAmount);
                Check(cf[0] == 1 && cf[1] == 0.75 && cf[2] == 0.5 && EnvironmentMath.ColorFilter(null, 1)[1] == 1, "colour filter");
                Check(Math.Abs(EnvironmentMath.AoIntensity(2) - 0.3) < 1e-9 && EnvironmentMath.AoIntensity(9) == 0.6 && EnvironmentMath.AoIntensity(null) == 0, "ao");
                Check(EnvironmentMath.IsLutStrip(null, 256, 16) && !EnvironmentMath.IsLutStrip(null, 256, 256) &&
                      !EnvironmentMath.IsLutStrip(new WorldManifest.ClutLayout { Kind = "volume" }, 256, 16), "lut strip");
                double v = EnvironmentMath.VoxelsPerUnit(100, 10, 100, 100000, 1);
                Check(Math.Abs(v - 1) < 1e-12 && Math.Abs(EnvironmentMath.VoxelsPerUnit(300, 50, 300, 131072, 1) - Math.Pow(131072 / 4.5e6, 1 / 3.0)) < 1e-12, "voxels");
            });
            Run("foliage.records", () =>
            {
                var d = new byte[2 * FoliageRecords.RecordBytes];
                BitConverter.GetBytes(7u).CopyTo(d, 100);
                BitConverter.GetBytes((ushort)0xFFFF).CopyTo(d, 104);
                BitConverter.GetBytes((ushort)5).CopyTo(d, 106);
                BitConverter.GetBytes(0xFFFFFFFFu).CopyTo(d, 108);
                BitConverter.GetBytes(-2212f).CopyTo(d, 160);
                BitConverter.GetBytes(0.9486833f).CopyTo(d, 184);
                BitConverter.GetBytes(1.2f).CopyTo(d, 188);
                BitConverter.GetBytes(10f).CopyTo(d, 196);
                var r = FoliageRecords.Parse(d, "x.bin");
                Check(r.Count == 2 && r[1].Model == 7 && r[1].Layer == 0xFFFF && r[1].Collider && r[1].Placement == 0xFFFFFFFF, "header");
                Check(r[1].T[0] == -2212f && r[1].R[3] == 0.9486833f && r[1].S == 1.2f && r[1].TiltDeg == 10f, "unity");
                Check(FoliageRecords.IsTree(r[1], null) && !FoliageRecords.IsTree(r[0], null), "tree rule");
                Throws<ManifestException>(() => FoliageRecords.Parse(new byte[99], "y.bin"), "y.bin: foliage size 99");
                Check(r[0].TintOn == FoliageRecord.TintNone, "an export without plant colours");
                FoliageRecords.SetColors(r, new byte[] { 1, 2, 3, 1, 9, 8, 7, 3 }, "z.bin");
                Check(r[0].TintR == 1 && r[0].TintB == 3 && r[0].TintOn == FoliageRecord.TintSome && r[1].TintG == 8 && r[1].TintOn == FoliageRecord.TintAll, "plant colours");
                Throws<ManifestException>(() => FoliageRecords.SetColors(r, new byte[7], "z.bin"), "z.bin: 7 bytes, 2 plants need 8");
                Throws<ManifestException>(() => FoliageRecords.Read("no/such/foliage.bin"), "missing file no/such/foliage.bin");
            });
            Run("foliage.cull_height", () =>
            {
                // size / (2 fadeFar tan 30): 2 tan 30 = 1.1547.
                Check(Math.Abs(FoliageRecords.CullHeight(1000, 7500) - 1000 / (7500 * 2 * Math.Tan(Math.PI / 6))) < 1e-12, "formula");
                Check(FoliageRecords.CullHeight(1e-3, 7500) == 1e-4 && FoliageRecords.CullHeight(1e6, 10) == 1.0, "clamp");
                Check(FoliageRecords.CullHeight(10, 0) == 1e-4, "no fadeFar");
            });
            Run("materials.blend_and_maps", () =>
            {
                MaterialsFile f = MaterialsFile.Parse(@"{""poiyomi"":""10"",""materials"":[{""name"":""M"",""mode"":5,""exact"":false,
                    ""blend"":{""srcRgb"":4,""dstRgb"":2,""srcA"":2,""dstA"":2,""op"":0,""eqRgb"":0,""eqA"":0},
                    ""maps"":{""baseColor"":{""file"":""Textures/M - BaseColor.png"",""uv"":1},""normal"":null,""extras"":[]},
                    ""emission"":{""color"":[1,0.5,0],""colorSpace"":""sRGB"",""strength"":2},
                    ""specularTint"":null,""rim"":null,""warnings"":[""w""]}]}", "materials.json");
                MaterialsFile.MaterialEntry e = f.Materials[0];
                Check(f.Poiyomi == "10" && e.Mode == 5 && !e.Exact && e.Blend.SrcRgb == 4 && e.Blend.DstRgb == 2, "blend");
                Check(e.Map("baseColor").Uv == 1 && e.Map("normal") == null, "maps");
                Check(e.HasEmission && e.EmissionStrength == 2 && e.EmissionColor[1] == 0.5, "emission");
                Check(e.SpecularTint == null && !e.HasRim && e.Warnings.Count == 1 && e.UsedByMeshes, "rest");
            });

            Run("poiyomi.version", () =>
            {
                Check(PoiyomiShaders.VersionOf("<color=#E75898ff>Poiyomi 11.0.22</color>") == "11.0.22", "11");
                Check(PoiyomiShaders.VersionOf("<color=#E75898ff>Poiyomi 10.0.23</color>") == "10.0.23", "10");
                Check(PoiyomiShaders.VersionOf("Poiyomi 9.0.α18") == "9.0.α18", "9 alpha");
                Check(PoiyomiShaders.VersionOf("Rendering Preset") == null && PoiyomiShaders.VersionOf(null) == null, "none");
                Check(PoiyomiShaders.Major("11.0.22") == 11 && PoiyomiShaders.Major("9.0.α18") == 9 && PoiyomiShaders.Major(null) == -1, "major");
                Check(PoiyomiShaders.IsPro(".poiyomi/Old Versions/10.0/Poiyomi Pro") && !PoiyomiShaders.IsPro(".poiyomi/Poiyomi Toon"), "family");
            });
            Run("poiyomi.choose", () =>
            {
                Func<string, string, bool, PoiyomiShaders.Found> F = (n, v, err) => new PoiyomiShaders.Found { Name = n, Version = v, HasError = err };
                const string Pro = ".poiyomi/Poiyomi Pro", Toon = ".poiyomi/Poiyomi Toon";
                const string Pro10 = ".poiyomi/Old Versions/10.0/Poiyomi Pro", Toon10 = ".poiyomi/Old Versions/10.0/Poiyomi Toon";
                const string Pro9 = ".poiyomi/Old Versions/9.3/Poiyomi Pro", Toon9 = ".poiyomi/Old Versions/9.3/Poiyomi Toon";
                // The names are tried in this order; Choose gets them in it.
                Check(string.Join("|", PoiyomiShaders.Names) == string.Join("|", new[] { Pro, Toon, Pro10, Toon10, Pro9, Toon9 }), "names");
                // Poiyomi Pro 11.0.22: 11 at the plain names, 10.0.23 and 9.3 under Old Versions.
                var p11 = new List<PoiyomiShaders.Found> { F(Pro, "11.0.22", false), F(Toon, "11.0.22", false), F(Pro10, "10.0.23", false),
                                                           F(Toon10, "10.0.23", false), F(Pro9, "9.3.67", false), F(Toon9, "9.3.67", false) };
                Check(PoiyomiShaders.Choose(p11) == 0, "11 Pro first");
                // The same package without Shaders/11.0: the old 10.0 Pro.
                Check(PoiyomiShaders.Choose(p11.GetRange(2, 4)) == 0, "10 Pro when 11 is absent");
                Check(PoiyomiShaders.Choose(new List<PoiyomiShaders.Found> { F(Toon10, "10.0.23", false), F(Toon9, "9.3.67", false) }) == 0, "10 Toon");
                // Poiyomi Pro 10.0.9: 10 at the plain names.
                Check(PoiyomiShaders.Choose(new List<PoiyomiShaders.Found> { F(Pro, "10.0.9", false), F(Toon, "10.0.9", false), F(Pro9, "9.3.67", false) }) == 0, "10.0.9 Pro");
                // Free Poiyomi Toon: Toon only.
                Check(PoiyomiShaders.Choose(new List<PoiyomiShaders.Found> { F(Toon, "10.0.24", false) }) == 0, "Toon only");
                // A newer major beats Pro: 11 Toon over 10 Pro.
                Check(PoiyomiShaders.Choose(new List<PoiyomiShaders.Found> { F(Toon, "11.0.22", false), F(Pro10, "10.0.23", false) }) == 0, "11 Toon over 10 Pro");
                // Pro over Toon of one major, whatever the order given.
                Check(PoiyomiShaders.Choose(new List<PoiyomiShaders.Found> { F(Toon10, "10.0.23", false), F(Pro10, "10.0.23", false) }) == 1, "Pro over Toon");
                // 9 only when nothing newer; a shader with errors never.
                Check(PoiyomiShaders.Choose(new List<PoiyomiShaders.Found> { F(Pro9, "9.3.67", false), F(Toon9, "9.3.67", false) }) == 0, "9");
                Check(PoiyomiShaders.Choose(new List<PoiyomiShaders.Found> { F(Pro, "11.0.22", true), F(Toon, "11.0.22", false) }) == 1, "error skipped");
                Check(PoiyomiShaders.Choose(new List<PoiyomiShaders.Found> { F(Pro, "11.0.22", true) }) == -1, "only errors");
                Check(PoiyomiShaders.Choose(new List<PoiyomiShaders.Found>()) == -1, "none");
                // An unreadable version ranks below every known one.
                Check(PoiyomiShaders.Choose(new List<PoiyomiShaders.Found> { F(Pro, null, false), F(Toon9, "9.3.67", false) }) == 1, "unknown version");
                Check(PoiyomiShaders.Checked(11) && PoiyomiShaders.Checked(10) && !PoiyomiShaders.Checked(9) && !PoiyomiShaders.Checked(12), "checked majors");
            });
            Run("poiyomi.presets", () =>
            {
                // Rows 0 and 3 of _Mode's description, as Poiyomi 10.0.23 and 11.0.22 declare it (identical in both).
                string desc = "Rendering Preset--{on_value_actions:[\n\t\t" +
                    "{value:0,actions:[{type:SET_PROPERTY,data:render_queue=2000},{type:SET_PROPERTY,data:_AlphaForceOpaque=1}, {type:SET_PROPERTY,data:render_type=Opaque},            {type:SET_PROPERTY,data:_BlendOp=0}, {type:SET_PROPERTY,data:_BlendOpAlpha=4}, {type:SET_PROPERTY,data:_Cutoff=0},  {type:SET_PROPERTY,data:_SrcBlend=1}, {type:SET_PROPERTY,data:_DstBlend=0},  {type:SET_PROPERTY,data:_SrcBlendAlpha=1}, {type:SET_PROPERTY,data:_DstBlendAlpha=1},  {type:SET_PROPERTY,data:_AddSrcBlend=1}, {type:SET_PROPERTY,data:_AddDstBlend=1}, {type:SET_PROPERTY,data:_AddSrcBlendAlpha=0}, {type:SET_PROPERTY,data:_AddDstBlendAlpha=1}, {type:SET_PROPERTY,data:_AlphaToCoverage=0},  {type:SET_PROPERTY,data:_ZWrite=1}, {type:SET_PROPERTY,data:_ZTest=4},   {type:SET_PROPERTY,data:_AlphaPremultiply=0}, {type:SET_PROPERTY,data:_OutlineSrcBlend=1}, {type:SET_PROPERTY,data:_OutlineDstBlend=0},  {type:SET_PROPERTY,data:_OutlineSrcBlendAlpha=1}, {type:SET_PROPERTY,data:_OutlineDstBlendAlpha=0}, {type:SET_PROPERTY,data:_OutlineBlendOp=0}, {type:SET_PROPERTY,data:_OutlineBlendOpAlpha=4}]},\n\t\t" +
                    "{value:3,actions:[{type:SET_PROPERTY,data:render_queue=3000},{type:SET_PROPERTY,data:_AlphaForceOpaque=0}, {type:SET_PROPERTY,data:render_type=Transparent},       {type:SET_PROPERTY,data:_BlendOp=0}, {type:SET_PROPERTY,data:_BlendOpAlpha=4}, {type:SET_PROPERTY,data:_Cutoff=.5},  {type:SET_PROPERTY,data:_SrcBlend=1}, {type:SET_PROPERTY,data:_DstBlend=10}, {type:SET_PROPERTY,data:_ZWrite=0}, {type:SET_PROPERTY,data:_AlphaPremultiply=1}]},\n\t\t]}";
                Dictionary<int, PoiyomiShaders.PresetActions> p = PoiyomiShaders.ParsePresets(desc);
                Check(p.Count == 2 && p.ContainsKey(0) && p.ContainsKey(3), "rows " + p.Count);
                Check(p[0].Queue == 2000 && p[0].RenderType == "Opaque" && p[0].Floats.Count == 22, "row 0 " + p[0].Floats.Count);
                Check(p[0].Floats["_OutlineDstBlendAlpha"] == 0f && p[0].Floats["_OutlineBlendOpAlpha"] == 4f && p[0].Floats["_ZWrite"] == 1f, "row 0 floats");
                Check(p[3].Queue == 3000 && p[3].RenderType == "Transparent" && p[3].Floats["_Cutoff"] == 0.5f && p[3].Floats["_AlphaPremultiply"] == 1f, "row 3");
                // The keys stay in the shader's order (the importer applies them in it).
                Check(string.Join(",", p[3].Order) == "_AlphaForceOpaque,_BlendOp,_BlendOpAlpha,_Cutoff,_SrcBlend,_DstBlend,_ZWrite,_AlphaPremultiply", "order");
                Check(PoiyomiShaders.ParsePresets("Rendering Preset").Count == 0 && PoiyomiShaders.ParsePresets(null).Count == 0, "no actions");
                // A row without a queue is not a preset the importer can use.
                Check(PoiyomiShaders.ParsePresets("x--{on_value_actions:[{value:1,actions:[{type:SET_PROPERTY,data:_Cutoff=.5}]}]}").Count == 0, "no queue");
            });

            // ---- skill effects (tools/unity/CastlemistSkillFx): skillfx-export's skill_set.json / skill.json
            Run("skillfx.skill_set", () =>
            {
                SkillFx.SkillSetFile s = SkillFx.SkillFxFiles.ReadSkillSet(
                    @"{""skill_namespace"":""Bp5rI."",""effect_namespace"":""Bmt2N."",""skills"":[
                        {""id"":44364,""label"":""Tome of Justice"",""folder"":""skills/44364-tome-of-justice""}]}");
                Check(s.SkillNamespace == "Bp5rI." && s.EffectNamespace == "Bmt2N.", "namespaces");
                Check(s.Skills.Count == 1 && s.Skills[0].Id == 44364 && s.Skills[0].Label == "Tome of Justice", "skill");
                Check(s.Skills[0].Folder == "skills/44364-tome-of-justice", "folder");
            });
            Run("skillfx.skill", () =>
            {
                SkillFx.SkillFile f = SkillFx.SkillFxFiles.ReadSkill(
                    @"{""id"":44364,""label"":""Tome of Justice"",""codename"":""Bp5rI.Bw99b"",""bundle_item"":0,""bundle_slot"":-1,
                       ""effects"":[{""field"":184,""kind"":6,""codename"":""Bmt2N.a7wVK"",""model"":1764329,""sound"":1764333,
                                     ""guid"":""d573910fdb59434abf6e7433061995bd"",""source"":""content"",""ei_name"":""FirebrandTomeOfJusticeOpen"",
                                     ""count"":0,""folder"":""models/1764329"",""glb"":""models/1764329/1764329.glb""},
                                    {""field"":0,""kind"":6,""codename"":""Bmt2N.xxxxx"",""model"":200,""sound"":0,""guid"":"""",
                                     ""source"":""arcdps"",""ei_name"":"""",""count"":2,""folder"":"""",""glb"":"""",""error"":""bad model""}],
                       ""related_skills"":[68647],""applies"":[737]}");
                Check(f.Id == 44364 && f.Label == "Tome of Justice" && f.Codename == "Bp5rI.Bw99b", "skill");
                Check(f.Effects.Count == 2, "effects");
                SkillFx.EffectRef e = f.Effects[0];
                Check(e.Model == 1764329 && e.Folder == "models/1764329" && e.Source == "content" && e.EiName == "FirebrandTomeOfJusticeOpen", "effect 0");
                Check(f.Effects[1].Error == "bad model" && f.Effects[1].Folder == "" && f.Effects[1].Count == 2, "failed effect");
            });
            Run("skillfx.slug", () =>
            {
                Check(SkillFx.SkillFxFiles.Slug("Chapter 1: Searing Spell") == "chapter-1-searing-spell", "slug");
                Check(SkillFx.SkillFxFiles.Slug("!!") == "skill", "empty slug");
            });
            Run("skillfx.bad_file", () =>
            {
                Throws<ManifestException>(() => SkillFx.SkillFxFiles.ReadSkillSet(@"{""skill_namespace"":""Bp5rI.""}"), "skills");
                Throws<ManifestException>(() => SkillFx.SkillFxFiles.ReadSkill("[]"), "object");
            });
            Run("skillfx.profession", () =>
            {
                SkillFx.ProfessionFile p = SkillFx.SkillFxFiles.ReadProfession(
                    @"{""name"":""Guardian"",""specs"":[{""id"":0,""name"":""Core"",""elite"":false,""skill_namespace"":""haniV."",""skills"":[]},
                       {""id"":27,""name"":""Dragonhunter"",""elite"":true,""skill_namespace"":""Lyg/J."",
                        ""skills"":[{""id"":30377,""label"":""Fragments of Faith"",""folder"":""dragonhunter/skills/30377-fragments-of-faith""}]}]}");
                Check(p.Name == "Guardian" && p.Specs.Count == 2, "specs");
                Check(p.Specs[1].Elite && !p.Specs[0].Elite, "elite");
                Check(p.Specs[1].Skills[0].Folder == "dragonhunter/skills/30377-fragments-of-faith", "folder");
                SkillFx.SkillFile f = SkillFx.SkillFxFiles.ReadSkill(
                    @"{""id"":30377,""label"":""Fragments of Faith"",""effects"":[{""model"":1,""sound"":9,""sound_folder"":""sounds/9"",""group"":""7qs8v.aaaaa"",""class"":""model""}],
                       ""assets"":[{""type"":199,""model"":54111,""folder"":""models/54111"",""sound"":54107,""sound_folder"":""sounds/54107""}],
                       ""api"":{""slot"":""Utility"",""type"":""Utility""}}");
                Check(f.Effects[0].SoundFolder == "sounds/9" && f.Effects[0].Group == "7qs8v.aaaaa", "effect sound/group");
                Check(f.Assets.Count == 1 && f.Assets[0].Model == 54111 && f.Assets[0].SoundFolder == "sounds/54107", "asset");
                Check(SkillFx.SkillFxFiles.MenuGroup(f) == "Utility", "utility group");
                f.Slot = "Weapon_2"; f.WeaponType = "Longbow";
                Check(SkillFx.SkillFxFiles.MenuGroup(f) == "Longbow", "weapon group");
                f.Slot = "Profession_2";
                Check(SkillFx.SkillFxFiles.MenuGroup(f) == "Virtues", "virtues");
                f.Slot = "";
                Check(SkillFx.SkillFxFiles.MenuGroup(f) == "Other", "not in the API");
            });

            // G3-T2 PerfStats: the bench's statistics, poses reader and report writer (PerfStats.cs).
            Run("perf.stats_fixed_array", () =>
            {
                // 1..20 shuffled: avg 10.5, median (10+11)/2, p95 = rank ceil(19) = 19, max 20, 12 values over 8.
                var v = new List<double> { 7, 20, 1, 14, 3, 18, 9, 12, 5, 16, 2, 19, 11, 4, 17, 6, 13, 8, 15, 10 };
                PerfSummary s = PerfStats.Summarize(v, 8.0);
                Check(s.N == 20 && s.Avg == 10.5 && s.Median == 10.5 && s.P95 == 19 && s.Max == 20, "1..20");
                Check(s.OverThreshold == 12 && s.OverBudget == -1, "over 8: " + s.OverThreshold);
                PerfSummary odd = PerfStats.Summarize(new List<double> { 3, 1, 2 }, 8.0, 2.0);
                Check(odd.Median == 2 && odd.P95 == 3 && odd.OverThreshold == 0 && odd.OverBudget == 1, "odd n, budget");
                Check(PerfStats.Summarize(new List<double> { 8.0 }, 8.0).OverThreshold == 0, "strictly greater");
            });
            Run("perf.p95_nearest_rank", () =>
            {
                var a = new double[300];
                for (int i = 0; i < 300; ++i) a[i] = i + 1;
                Check(PerfStats.Percentile(a, 95) == 285, "300 -> 285th: " + PerfStats.Percentile(a, 95));
                Check(PerfStats.Percentile(new double[] { 5 }, 95) == 5, "n = 1");
                Check(PerfStats.Percentile(new double[] { 1, 2 }, 95) == 2 && PerfStats.Percentile(new double[] { 1, 2 }, 50) == 1, "n = 2");
                Check(PerfStats.Median(new double[] { 1, 2, 3, 10 }) == 2.5, "even median");
            });
            Run("perf.unavailable_never_zero", () =>
            {
                Check(PerfStats.Summarize(new List<double>(), 8.0) == null, "empty is null");
                Check(PerfStats.Json(null, true) == "\"unavailable\"", "json unavailable");
                Throws<ArgumentException>(() => PerfStats.Summarize(new List<double> { 1, double.NaN }, 8.0), "non-finite");
                string j = PerfStats.Json(PerfStats.Summarize(new List<double> { 1.25, 2.5 }, 2.0, 2.0), true);
                Check(j == "{\"n\":2,\"avg\":1.875,\"median\":1.875,\"p95\":2.5,\"max\":2.5,\"overThreshold\":1,\"overBudget\":1}", j);
                Check(PerfStats.Json(PerfStats.Summarize(new List<double> { 7 }, 8.0), false) == "{\"n\":1,\"avg\":7,\"median\":7,\"p95\":7,\"max\":7}", "count series");
            });
            const string PosesJson = @"{""format"":""castlemist-perf-poses"",""version"":1,""map"":{""fileId"":3415804,""name"":""Syntri""},
 ""frameBudgetMs"":null,
 ""poses"":[{""name"":""spawn"",""position"":[1,2,3],""yaw"":90,""pitch"":-10,""height"":""player-eye"",""settleSeconds"":8,""frames"":300},
            {""name"":""vista"",""position"":[4,5,6.5],""yaw"":0,""pitch"":0,""height"":""camera"",""settleSeconds"":0,""frames"":450,""note"":""n""}]}";
            Run("perf.poses_parse", () =>
            {
                PerfPoses p = PerfPoses.Parse(PosesJson);
                Check(p.MapFileId == 3415804 && p.MapName == "Syntri" && p.FrameBudgetMs == null && p.Poses.Count == 2, "header");
                Check(p.Poses[0].Name == "spawn" && p.Poses[0].Y == 2 && p.Poses[0].Pitch == -10 && p.Poses[0].Frames == 300, "pose 0");
                Check(p.Poses[1].Height == "camera" && p.Poses[1].Z == 6.5 && p.Poses[1].Note == "n", "pose 1");
                Check(PerfPoses.Parse(PosesJson.Replace("\"frameBudgetMs\":null", "\"frameBudgetMs\":11.1")).FrameBudgetMs == 11.1, "budget");
                Throws<FormatException>(() => PerfPoses.Parse(PosesJson.Replace("\"frames\":300", "\"frames\":299")), "below minimum 300");
                Throws<FormatException>(() => PerfPoses.Parse(PosesJson.Replace("\"vista\"", "\"spawn\"")), "duplicate pose name");
                Throws<FormatException>(() => PerfPoses.Parse(PosesJson.Replace("\"camera\"", "\"eye\"")), "height");
                Throws<FormatException>(() => PerfPoses.Parse(PosesJson.Replace("[1,2,3]", "[1,2]")), "position");
                Throws<FormatException>(() => PerfPoses.Parse(PosesJson.Replace("\"frameBudgetMs\":null,", "")), "frameBudgetMs");
            });
            Run("perf.report_json", () =>
            {
                PerfPoses p = PerfPoses.Parse(PosesJson.Replace("\"frameBudgetMs\":null", "\"frameBudgetMs\":5"));
                var r = new PerfPoseResult { Pose = p.Poses[0], Placement = "clientsim-player", Actual = new double[] { 1, 2.1, 3, 90, -10 }, Frames = 3, VisibleRenderers = 42 };
                var main = new PerfSeries { Key = "mainThreadMs" };
                main.Values.AddRange(new double[] { 4, 6, 9 });
                var gpu = new PerfSeries { Key = "gpuMs", UnavailableReason = "Frame Timing Stats is off" };
                gpu.Values.Add(0);   // a stray sample must not turn into numbers
                var batches = new PerfSeries { Key = "batches", Time = false };
                batches.Values.AddRange(new double[] { 100, 120, 110 });
                r.Series.Add(main); r.Series.Add(gpu); r.Series.Add(batches);
                r.Notes.Add("pitch not applied");
                var r2 = new PerfPoseResult { Pose = p.Poses[1], Placement = "camera", Frames = 0 };
                r2.Series.Add(new PerfSeries { Key = "mainThreadMs" });
                string json = PerfReport.ToJson("A", "{\"fileId\":3415804}", "My Profile/1", new DateTime(2026, 12, 4, 9, 5, 0), 8.0, p.FrameBudgetMs,
                    "{\"unity\":\"x\"}", "{\"mainThreadMs\":{\"source\":\"ProfilerRecorder\"},\"gpuMs\":{\"source\":\"FrameTimingManager.gpuFrameTime\"},\"batches\":{\"source\":\"ProfilerRecorder\"}}",
                    new List<PerfPoseResult> { r, r2 }, new List<string> { "editor" }, PerfStatus.Run(new List<PerfPoseResult> { r, r2 }, 2, null));
                var root = (Dictionary<string, object>)MiniJson.Parse(json);
                Check((string)root["tier"] == "A" && (double)root["thresholdMs"] == 8 && (double)root["frameBudgetMs"] == 5, "header");
                Check((string)root["status"] == "incomplete", "run status " + root["status"]);
                var poses = (List<object>)root["poses"];
                var p0 = (Dictionary<string, object>)poses[0];
                var series = (Dictionary<string, object>)p0["series"];
                var m = (Dictionary<string, object>)series["mainThreadMs"];
                Check((double)m["n"] == 3 && (double)m["median"] == 6 && (double)m["overThreshold"] == 1 && (double)m["overBudget"] == 2, "main stats");
                Check(series["gpuMs"] as string == "unavailable", "gpu unavailable, not 0");
                Check(((Dictionary<string, object>)p0["unavailable"])["gpuMs"] as string == "Frame Timing Stats is off", "reason");
                var counts = (Dictionary<string, object>)p0["counts"];
                Check(!((Dictionary<string, object>)counts["batches"]).ContainsKey("overThreshold"), "counts have no threshold");
                Check((double)p0["visibleRenderers"] == 42 && ((Dictionary<string, object>)p0["actual"])["yaw"] is double, "visible/actual");
                var p1 = (Dictionary<string, object>)poses[1];
                Check(p1["actual"] == null && p1["visibleRenderers"] as string == "unavailable", "pose 1 unknowns");
                Check((string)p0["status"] == "incomplete" && p0["hold"] == null && p0["ftmFrames"] == null, "pose 0 status");
                var problems = ((List<object>)p0["problems"]).Cast<string>().ToList();
                Check(problems.Contains("3 of 300 frames recorded") && problems.Contains("view not tracked"), string.Join("; ", problems));
                Check(((Dictionary<string, object>)p1["series"])["mainThreadMs"] as string == "unavailable", "empty series");
                Check(PerfReport.FileName("My Profile/1", new DateTime(2026, 12, 4, 9, 5, 0)) == "My-Profile-1_2026-12-04-090500.json", "file name");
                Check(PerfReport.FileName("Low", new DateTime(2026, 12, 4, 9, 5, 7), 2) == "Low_2026-12-04-090507_2.json", "suffix");
                Check(PerfReport.SafeProfile("  ") == "default", "empty profile");
                // CASTLEMIST_PERF_SAMPLE=<file>: write this report there, for tools/world/validate_perf.py result <file>.
                string sample = Environment.GetEnvironmentVariable("CASTLEMIST_PERF_SAMPLE");
                if (!string.IsNullOrEmpty(sample)) File.WriteAllText(sample, json);
            });
            Run("perf.report_run_lines", () =>
            {
                Func<string, string, string, string, string> doc = (tier, profile, when, status) =>
                    "{\"format\":\"castlemist-perf\",\"tier\":\"" + tier + "\",\"profile\":\"" + profile + "\",\"when\":\"" + when + "\"" +
                    (status != null ? ",\"status\":\"" + status + "\"" : "") + "}";
                List<string> lines = PerfReport.RunLines(new[]
                {
                    new KeyValuePair<string, string>("Low_1.json", doc("A", "Low", "2026-12-01 10:00:00", "complete")),
                    new KeyValuePair<string, string>("Low_2.json", doc("B", "Low", "2026-12-02 10:00:00", "complete")),
                    new KeyValuePair<string, string>("Low_3.json", doc("A", "Low", "2026-12-03 10:00:00", "incomplete")),   // newer, not used
                    new KeyValuePair<string, string>("Low_0.json", doc("A", "Low", "2026-11-30 10:00:00", "aborted")),      // older: no line
                    new KeyValuePair<string, string>("High_1.json", doc("A", "High", "2026-12-01 09:00:00", "complete")),
                    new KeyValuePair<string, string>("Mid_1.json", doc("A", "Mid", "2026-12-01 09:00:00", "aborted")),
                    new KeyValuePair<string, string>("Old_1.json", doc("A", "Old", "2026-12-01 09:00:00", null)),          // legacy: before status existed
                    new KeyValuePair<string, string>("x.json", "{"),
                    new KeyValuePair<string, string>("y.json", "{\"format\":\"other\"}"),
                });
                Check(lines.Count == 7, "count " + lines.Count + ": " + string.Join(" | ", lines));
                Check(lines[0] == "profile High: tier A, 2026-12-01 09:00:00, High_1.json", lines[0]);
                Check(lines[1] == "profile Low: tier B, 2026-12-02 10:00:00, Low_2.json", lines[1]);
                Check(lines[2] == "profile Low: newer run Low_3.json (2026-12-03 10:00:00) is incomplete, not used", lines[2]);
                Check(lines[3] == "profile Mid: no complete run; newest Mid_1.json (2026-12-01 09:00:00) is aborted, not used", lines[3]);
                Check(lines[4] == "profile Old: no complete run; newest Old_1.json (2026-12-01 09:00:00) is unknown (no status: written before status existed), not used", lines[4]);
                Check(lines[5].StartsWith("x.json: unreadable") && lines[6] == "y.json: not a castlemist-perf file", lines[5] + " | " + lines[6]);
                // Same "when" (two runs in one second): the later file name wins.
                lines = PerfReport.RunLines(new[]
                {
                    new KeyValuePair<string, string>("Low_2026-12-04-090500_2.json", doc("A", "Low", "2026-12-04 09:05:00", "complete")),
                    new KeyValuePair<string, string>("Low_2026-12-04-090500.json", doc("A", "Low", "2026-12-04 09:05:00", "complete")),
                });
                Check(lines.Count == 1 && lines[0].EndsWith("Low_2026-12-04-090500_2.json"), string.Join(" | ", lines));
                // A tier C estimate saved beside its captures is never shown as a plain tier C run.
                lines = PerfReport.RunLines(new[]
                {
                    new KeyValuePair<string, string>("C_1.json", doc("C", "VR", "2026-12-04 09:05:00", "complete")),
                    new KeyValuePair<string, string>("C_2.json", doc("C", "VR", "2026-12-04 09:05:00", "complete").Replace("\"tier\":\"C\"", "\"tier\":\"C\",\"kind\":\"subtractive-estimate\"")),
                });
                Check(lines.Count == 1 && lines[0] == "profile VR: tier C subtractive estimate, 2026-12-04 09:05:00, C_2.json", string.Join(" | ", lines));
            });
            Run("perf.report_create_new", () =>
            {
                string dir = Path.Combine(Path.GetTempPath(), "castlemist-perf-test-" + Guid.NewGuid().ToString("N"));
                Directory.CreateDirectory(dir);
                try
                {
                    var when = new DateTime(2026, 12, 4, 9, 5, 7);
                    string a = PerfReport.CreateNew(dir, "Low", when, "first");
                    string b = PerfReport.CreateNew(dir, "Low", when, "second");
                    Check(Path.GetFileName(a) == "Low_2026-12-04-090507.json" && Path.GetFileName(b) == "Low_2026-12-04-090507_2.json", a + " | " + b);
                    Check(File.ReadAllText(a) == "first" && File.ReadAllText(b) == "second", "the baseline is not overwritten");
                    // A directory where the next name would be is skipped, not written into or over.
                    Directory.CreateDirectory(Path.Combine(dir, "Low_2026-12-04-090507_3.json"));
                    string c = PerfReport.CreateNew(dir, "Low", when, "third");
                    Check(Path.GetFileName(c) == "Low_2026-12-04-090507_4.json" && File.ReadAllText(c) == "third", c);
                    Throws<IOException>(() => PerfReport.CreateNew(Path.Combine(dir, "missing"), "Low", when, "x"), "");
                }
                finally { Directory.Delete(dir, true); }
            });
            Run("perf.hold", () =>
            {
                PerfHold h = PerfHold.ForCamera(1, 2, 3, 90, -10);
                Check(h.Add(new double[] { 1.01, 2, 3.02, 90.5, -10 }, true), "verified frame");
                Check(h.Add(new double[] { 1, 2, 3, -269.5, -10.2 }, true), "-269.5 is 0.5 deg from 90");
                Check(h.Held && h.Frames == 2 && Math.Abs(h.MaxAngleDelta - 0.5) < 1e-9, "held within tolerance: " + h.Json());
                Check(!h.Add(new double[] { 1, 2, 3.2, 90, -10 }, true), "moved frame not verified");
                Check(!h.Held && Math.Abs(h.MaxPositionDelta - 0.2) < 1e-9, "moved 0.2 m");
                var u = new PerfHold();
                u.Add(new double[] { 5, 5, 5, 0, 0 }, true);           // no requested pose: the first view is the reference
                Check(!u.Add(null, false), "uncontrolled is not verified");   // a frame the bench did not control or see
                Check(!u.Held && u.Uncontrolled == 1 && u.Reference[0] == 5, "uncontrolled frame");
                Check(new PerfHold().Held == false, "no frames is not held");
                Check(PerfHold.AngleDelta(359, 1) == 2 && PerfHold.AngleDelta(-180, 180) == 0, "wrap");
                Check(u.Json() == "{\"frames\":2,\"uncontrolled\":1,\"misplaced\":0,\"reference\":\"first-view\",\"maxPositionDeltaM\":0,\"maxAngleDeltaDeg\":0,\"held\":false}", u.Json());
            });
            Run("perf.hold_player_eye", () =>
            {
                // Requested feet (10, 0, 20), yaw 90. ClientSim's eye is 1.6 m above them.
                double[] feet = { 10, 0, 20, 90 }, eye = { 10, 1.6, 20, 90, 0 };
                PerfHold ok = PerfHold.ForPlayer(10, 0, 20, 90);
                for (int i = 0; i < 300; ++i) Check(ok.Add(eye, feet, true), "placed frame " + i);
                Check(ok.Held && ok.Misplaced == 0 && ok.Reference[1] == 1.6, "held at the requested feet: " + ok.Json());
                Check(ok.Json() == "{\"frames\":300,\"uncontrolled\":0,\"misplaced\":0,\"reference\":\"requested-feet\",\"maxPositionDeltaM\":0,\"maxAngleDeltaDeg\":0,\"maxFeetDeltaM\":0,\"maxFeetYawDeltaDeg\":0,\"held\":true}", ok.Json());
                // R4 P10: the teleport was overridden before the first sample. The view is steady from frame one but at the
                // wrong place: with the first frame as the reference this read as held; against the requested feet it is not.
                double[] wrongFeet = { 13, 0, 20, 90 }, wrongEye = { 13, 1.6, 20, 90, 0 };
                PerfHold moved = PerfHold.ForPlayer(10, 0, 20, 90);
                for (int i = 0; i < 300; ++i) Check(!moved.Add(wrongEye, wrongFeet, true), "misplaced frame " + i);
                Check(!moved.Held && moved.Misplaced == 300 && moved.MaxPositionDelta == 0 && Math.Abs(moved.MaxFeetDelta - 3) < 1e-9, "steady but wrong: " + moved.Json());
                // Turned: feet in place, yaw 180 instead of 90 (body and view).
                PerfHold turned = PerfHold.ForPlayer(10, 0, 20, 90);
                Check(!turned.Add(new double[] { 10, 1.6, 20, 180, 0 }, new double[] { 10, 0, 20, 180 }, true) && turned.MaxFeetYawDelta == 90, "wrong yaw");
                // Feet right but the view somewhere else (the camera taken over): not placed either.
                PerfHold cam = PerfHold.ForPlayer(10, 0, 20, 90);
                Check(!cam.Add(new double[] { 30, 1.6, 20, 90, 0 }, feet, true), "eye 20 m from the feet");
                Check(!cam.Add(new double[] { 10, -1, 20, 90, 0 }, feet, true), "eye below the feet");
                Check(!cam.Add(eye, null, true) && cam.Misplaced == 3, "feet unknown");
                // Placed but drifting: the first placed view is the reference for the hold.
                PerfHold drift = PerfHold.ForPlayer(10, 0, 20, 90);
                drift.Add(eye, feet, true);
                Check(!drift.Add(new double[] { 10, 1.6, 20.2, 90, 0 }, feet, true) && !drift.Held, "drift 0.2 m");
                PerfPoses p = PerfPoses.Parse(PosesJson);
                var r = new PerfPoseResult { Pose = p.Poses[0], Placement = "clientsim-player", Frames = 300, Hold = moved };
                Check(PerfStatus.Pose(r) == "incomplete" && r.Problems[0].Contains("300 not at the requested feet and yaw"), string.Join("; ", r.Problems));
            });
            Run("perf.frames_pairing", () =>
            {
                // Post-renders of frames 10, 11, 12, (13 missed), 14; a competing camera in frame 11.
                var f = new PerfFrames();
                double[] v10 = { 10, 0, 0, 0, 0 }, v11 = { 11, 0, 0, 0, 0 }, v12 = { 12, 0, 0, 0, 0 }, v14 = { 14, 0, 0, 0, 0 };
                PerfFrames.Pair a = f.Rendered(10, v10, null);
                Check(a.Frame == 9 && !a.Controlled && a.Why == "missed" && a.View == null, "no previous frame");
                Check(f.Rendered(10, v10, null) == null, "a second callback in one frame is not a sample");
                PerfFrames.Pair b = f.Rendered(11, v11, new double[] { 1, 2, 3, 4 });
                Check(b.Frame == 10 && b.Controlled && b.View == v10 && b.Feet == null, "frame 11's sample is frame 10's, with frame 10's view");
                f.Competing(11);
                PerfFrames.Pair c = f.Rendered(12, v12, null);
                Check(c.Frame == 11 && !c.Controlled && c.Why == "competing" && c.View == v11 && c.Feet[0] == 1, "competing camera in frame 11");
                // R4 P10: frame 13's callback was missed. Frame 14's sample (frame 13's values) must not take frame 12's view.
                PerfFrames.Pair d = f.Rendered(14, v14, null);
                Check(d.Frame == 13 && !d.Controlled && d.Why == "missed" && d.View == null, "missed callback is uncontrolled");
                f.Counted(c);
                f.Counted(d);
                Check(f.Missed == 1 && f.CompetingFrames == 1, "counted");
                PerfHold h = PerfHold.ForCamera(0, 0, 0, 0, 0);
                Check(!h.Add(d.View, d.Feet, d.Controlled) && h.Uncontrolled == 1, "the hold counts it uncontrolled");
                Check(f.Repeated == 1, "R6 PERF4: the second callback of frame 10 is counted: " + f.Repeated);
                f.Reset();
                Check(f.Rendered(15, v14, null).Why == "missed" && f.Missed == 0 && f.Repeated == 0, "reset between poses");
            });
            Run("perf.ftm_window", () =>
            {
                // Post-renders of frames 100..520 at stamps 1000 * frame. Settle to 199, samples of frames 200..499.
                var w = new FtmWindow();
                for (int f = 100; f <= 520; ++f) w.Rendered(f, 1000L * f);
                Check(w.Classify(150500) == FtmWindow.Verdict.Ignore, "a settle frame is ignored");
                for (int f = 200; f <= 499; ++f) w.Sampled(f, f != 300);   // frame 300's view was not verified
                w.LastSample = 499;
                Check(w.FirstSample == 200 && w.DrainLimit == 499 + FtmWindow.MaxDrainFrames, "window");
                Check(w.Classify(199500) == FtmWindow.Verdict.Accept && w.Classify(199000) == FtmWindow.Verdict.Ignore, "frame 200 starts in (199000, 200000]");
                Check(w.Classify(299500) == FtmWindow.Verdict.Unverified, "unverified frame not admitted");
                Check(w.Classify(499500) == FtmWindow.Verdict.Ignore, "a drain frame (500) is not admitted");
                Check(w.Classify(99000) == FtmWindow.Verdict.Ignore && w.Classify(900000) == FtmWindow.Verdict.Ignore, "outside the pose");
                // One record per frame, delivered late and out of the update they belong to: attribution is by start time.
                for (int f = 101; f <= 499; ++f) w.Add(1000L * f - 500);
                Check(w.Accepted == 299 && w.Unverified == 1 && !w.Drained, "as many records as verified samples: " + w.Json());
                w.Add(499600);   // frame 500's record: everything up to frame 499 has arrived
                Check(w.Drained && w.Accepted == 299, "drained by a later record");
                Check(w.Json() == "{\"attribution\":\"capture-timestamp\",\"accepted\":299,\"unverified\":1,\"unattributed\":0,\"drained\":true,\"maxDrainFrames\":30}", w.Json());
                // A gap in the post-renders inside the sampled span: a record there cannot be tied to a frame.
                var g = new FtmWindow();
                foreach (int f in new[] { 10, 11, 12, 15, 16 }) g.Rendered(f, 1000L * f);
                foreach (int f in new[] { 11, 12, 16 }) g.Sampled(f, true);
                Check(g.Add(14000) == FtmWindow.Verdict.Unattributed && g.Add(15500) == FtmWindow.Verdict.Accept && g.Unattributed == 1, "gap");
                // A record of an earlier pose read during the next one is classified by the earlier pose's window only.
                var next = new FtmWindow();
                for (int f = 600; f <= 700; ++f) next.Rendered(f, 1000L * f);
                for (int f = 650; f <= 700; ++f) next.Sampled(f, true);
                Check(next.Add(480500) == FtmWindow.Verdict.Ignore && w.Add(480500) == FtmWindow.Verdict.Accept, "late record goes to its own pose");
                // Unavailable: nothing is admitted, and the JSON says why.
                w.MarkUnavailable("clocks differ");
                Check(w.Add(250500) == FtmWindow.Verdict.Ignore && w.Json().Contains("\"attribution\":\"unavailable\"") && w.Json().Contains("\"unavailableReason\":\"clocks differ\""), w.Json());
            });
            Run("perf.ftm_clock", () =>
            {
                long now = 50_000_000, sw = 10_000_000;
                Check(FtmClock.TryConvert(49_990_000, 10_000_000, sw, now, out long t, out string why) && t == 49_990_000 && why == null, "same clock");
                Check(FtmClock.TryConvert(4_999_000, 1_000_000, sw, now, out t, out why) && t == 49_990_000, "scaled frequency");
                Check(!FtmClock.TryConvert(0, 10_000_000, sw, now, out t, out why) && why.Contains("no frameStartTimestamp"), "no timestamp");
                Check(!FtmClock.TryConvert(60_000_000, 10_000_000, sw, now, out t, out why) && why.Contains("clocks differ"), "in the future");
                Check(FtmClock.TryConvert(1_000, 10_000_000, sw, now, out t, out why) && t == 1_000, "old is not a different clock (a slow frame)");
                Check(!FtmClock.TryConvert(1_000, 0, sw, now, out t, out why), "no frequency");
                // A stale record (a 5 s frame from before the pose) followed by normal ones: nothing becomes unavailable.
                var w = new FtmWindow();
                for (int f = 100; f <= 400; ++f) w.Rendered(f, 1000L * f);
                for (int f = 101; f <= 400; ++f) w.Sampled(f, true);
                w.LastSample = 400;
                Check(FtmClock.TryConvert(50_000, 10_000_000, sw, 405_000, out long stale, out why), "stale converts");
                Check(w.Add(stale, true) == FtmWindow.Verdict.Ignore, "stale record before the pose is ignored");
                for (int f = 101; f <= 401; ++f) w.Add(1000L * f - 500, true);
                w.CheckClock();
                Check(w.UnavailableReason == null && w.Accepted == 300 && w.Drained, "stale then normal: " + w.Json());
                // A clock that runs behind: records read during the pose, none within its frames: unavailable for this pose.
                var behind = new FtmWindow();
                for (int f = 100; f <= 400; ++f) behind.Rendered(f, 1000L * f + 10_000_000);
                for (int f = 101; f <= 400; ++f) behind.Sampled(f, true);
                for (int f = 101; f <= 400; ++f) behind.Add(1000L * f - 500, true);
                behind.CheckClock();
                Check(behind.UnavailableReason != null && behind.UnavailableReason.Contains("none within its rendered frames") && behind.Accepted == 0, behind.Json());
                // Records of a pose read only while it was not current (late, during the next pose) do not trigger it.
                var quiet = new FtmWindow();
                quiet.Rendered(1, 1000);
                quiet.Add(5, false);
                quiet.CheckClock();
                Check(quiet.UnavailableReason == null, "nothing read while current");
            });
            Run("perf.ftm_alignment", () =>
            {
                // R6 PERF2. Frames of 10 ms (100 ticks per ms, stamps in ticks); each frame starts, reaches the view camera's
                // post-render 4 ms in, and its main thread finishes at 6 ms (cpuMainThreadFrameTime). A hitch frame spends
                // 30 ms before its post-render (32 ms main thread, 36 ms long). `offsetMs` shifts the FTM clock.
                Func<int[], double, FtmWindow> pose = (hitches, offsetMs) =>
                {
                    var w = new FtmWindow { TicksPerMs = 100 };
                    var start = new Dictionary<int, long>();
                    var main = new Dictionary<int, double>();
                    long t = 100_000;
                    for (int f = 100; f <= 520; ++f)
                    {
                        bool hitch = Array.IndexOf(hitches, f) >= 0;
                        double pre = hitch ? 30 : 4;
                        start[f] = t;
                        main[f] = pre + 2;
                        w.Rendered(f, t + (long)(pre * 100));
                        t += (long)((hitch ? 36 : 10) * 100);
                    }
                    for (int f = 200; f <= 499; ++f) w.Sampled(f, true);
                    w.LastSample = 499;
                    for (int f = 101; f <= 520; ++f) w.Add(start[f] + (long)(offsetMs * 100), true, main[f]);
                    return w;
                };
                FtmWindow aligned = pose(new[] { 250, 400 }, 0);
                Check(aligned.CheckAlignment() == FtmWindow.AlignShown, "aligned with hitches: " + aligned.AlignmentDetail);
                Check(FtmWindow.AlignRun(new[] { aligned }) == null && aligned.UnavailableReason == null, "shown: attribution kept");
                Check(aligned.Json().Contains("\"alignment\":\"shown\""), aligned.Json());
                // A one-frame offset (FTM clock 10 ms behind) with the same hitches: every record still lands in some frame's
                // interval, but nothing shows the clocks agree: unavailable.
                FtmWindow shifted = pose(new[] { 250, 400 }, -10);
                Check(shifted.CheckAlignment() != FtmWindow.AlignShown, "one-frame shift with hitches: " + shifted.AlignmentDetail);
                string why = FtmWindow.AlignRun(new[] { shifted });
                Check(why != null && shifted.UnavailableReason != null && shifted.Json().Contains("\"attribution\":\"unavailable\""), shifted.Json());
                // A clock 5 ms ahead puts records after their own frame's post-render: the bound is broken (contradicted).
                FtmWindow ahead = pose(new[] { 250, 400 }, 5);
                Check(ahead.CheckAlignment() == FtmWindow.AlignContradicted && ahead.AlignmentDetail.Contains("offset"), ahead.AlignmentDetail);
                // Steady runs cannot tell a shift apart, aligned or not: unavailable either way.
                FtmWindow steady = pose(new int[0], 0), steadyShifted = pose(new int[0], -10);
                Check(steady.CheckAlignment() == FtmWindow.AlignNotShown && steady.AlignmentDetail.Contains("too even"), steady.AlignmentDetail);
                Check(steadyShifted.CheckAlignment() == FtmWindow.AlignNotShown, steadyShifted.AlignmentDetail);
                Check(FtmWindow.AlignRun(new[] { steady }) != null && steady.UnavailableReason != null, "steady: unavailable");
                // Run-wide: shown in one pose, contradicted in none, keeps every pose; a contradiction anywhere drops all.
                FtmWindow a2 = pose(new[] { 300 }, 0), s2 = pose(new int[0], 0);
                Check(FtmWindow.AlignRun(new[] { a2, s2 }) == null && s2.UnavailableReason == null, "shown somewhere, contradicted nowhere");
                FtmWindow a3 = pose(new[] { 300 }, 0), c3 = pose(new[] { 300 }, 5);
                Check(FtmWindow.AlignRun(new[] { a3, c3 }) != null && a3.UnavailableReason != null, "a contradiction anywhere");
                // Too few records, and no records at all.
                var few = new FtmWindow { TicksPerMs = 100 };
                for (int f = 1; f <= 10; ++f) few.Rendered(f, 1000L * f);
                for (int f = 2; f <= 10; ++f) few.Add(1000L * f - 400, true, 6);
                Check(few.CheckAlignment() == FtmWindow.AlignNotShown && few.AlignmentDetail.Contains("only 9"), few.AlignmentDetail);
                var none = new FtmWindow();
                none.Rendered(1, 1000);
                Check(FtmWindow.AlignRun(new[] { none, null }) == null && none.UnavailableReason == null && !none.Json().Contains("alignment"), "nothing to check");
            });
            Run("perf.view_evidence", () =>
            {
                // R6 PERF1 evidence: the rendered view (cameraToWorldMatrix) against the Transform.
                double[] p = { 1, 2, 3 }, fwd = { 0, 0, 1 }, up = { 0, 1, 0 };
                Check(!PerfViewEvidence.Differs(p, fwd, up, p, fwd, up), "same view");
                Check(!PerfViewEvidence.Differs(p, new double[] { 0, 0, 2 }, new double[] { 0, 3, 0 }, p, fwd, up), "a scaled Transform does not count");
                Check(PerfViewEvidence.Differs(new double[] { 1, 2, 3.01 }, fwd, up, p, fwd, up), "moved 1 cm");
                double r = Math.PI / 180;
                Check(PerfViewEvidence.Differs(p, new double[] { Math.Sin(r), 0, Math.Cos(r) }, up, p, fwd, up), "turned 1 degree");
                Check(PerfViewEvidence.Differs(p, fwd, new double[] { Math.Sin(r), Math.Cos(r), 0 }, p, fwd, up), "rolled 1 degree");
            });
            Run("perf.cameras", () =>
            {
                Check(PerfCameras.Role(true, 1, 0, true) == PerfCameras.Competing, "above on the same output, clearing: competing");
                Check(PerfCameras.Role(true, 0, 0, true) == PerfCameras.Competing, "same depth: order undefined, taken as competing");
                Check(PerfCameras.Role(true, 5, 0, false) == PerfCameras.Overlay, "HUD on top, depth clear: overlay");
                Check(PerfCameras.Role(false, 5, 0, true) == PerfCameras.OtherOutput, "another display or a texture");
                Check(PerfCameras.Role(true, -1, 0, true) == PerfCameras.Below, "below");
                var c = new PerfCameras { ViewName = "Main Camera", ViewOutput = "display 1", ViewDepth = 0, ChosenBy = "Camera.main" };
                c.Add("HUD", "display 1", 5, PerfCameras.Overlay);
                c.Add("HUD", "display 1", 5, PerfCameras.Overlay);
                c.Add("Mirror", "texture Mirror #12", 2, PerfCameras.OtherOutput);
                c.Add("Twin", "display 1", 0, PerfCameras.Competing);
                Check(c.Json() == "{\"view\":{\"name\":\"Main Camera\",\"output\":\"display 1\",\"depth\":0,\"chosenBy\":\"Camera.main\"},\"others\":[" +
                      "{\"name\":\"HUD\",\"output\":\"display 1\",\"depth\":5,\"role\":\"overlay\",\"frames\":2}," +
                      "{\"name\":\"Mirror\",\"output\":\"texture Mirror #12\",\"depth\":2,\"role\":\"other-output\",\"frames\":1}," +
                      "{\"name\":\"Twin\",\"output\":\"display 1\",\"depth\":0,\"role\":\"competing\",\"sameDepth\":true,\"frames\":1}]}", c.Json());
                Check(new PerfCameras().Json() == "{\"view\":null,\"others\":[]}", "no camera");
                var byCam = new PerfCameras { ViewName = "Main Camera", ViewOutput = "display 1", ChosenBy = "Camera.main" };
                object hud = new object();
                Check(!byCam.Count(hud, PerfCameras.Overlay), "unknown camera must be added");
                byCam.Add(hud, "HUD", "display 1", 5, PerfCameras.Overlay);
                Check(byCam.Count(hud, PerfCameras.Overlay) && byCam.Count(hud, PerfCameras.Overlay) && !byCam.Count(hud, PerfCameras.Competing), "counted by camera");
                Check(byCam.Json().Contains("\"role\":\"overlay\",\"frames\":3"), byCam.Json());
                // R6 PERF3 evidence: the overlays seen, by name (noted per pose; not verified to leave the view uncovered).
                Check(c.Named(PerfCameras.Overlay).SequenceEqual(new[] { "HUD" }) && c.Named(PerfCameras.Below).Count == 0, "overlay names");
            });
            Run("perf.immobilize_restore", () =>
            {
                Check(!PerfImmobilize.ShouldLock(null) && PerfImmobilize.RestoreTo(null, false) == null, "unknown: not touched");
                Check(!PerfImmobilize.ShouldLock(true) && PerfImmobilize.RestoreTo(true, false) == null, "already immobilised: left as it was");
                Check(PerfImmobilize.ShouldLock(false) && PerfImmobilize.RestoreTo(false, true) == false, "free before: lock, then release");
                Check(PerfImmobilize.RestoreTo(false, false) == null, "lock failed: nothing to release");
                Check(PerfImmobilize.Describe(null, null, false).Contains("unknown") && PerfImmobilize.Describe(null, null, false).Contains("not called"), "unknown recorded");
                Check(PerfImmobilize.Json(null) == "\"unknown\"" && PerfImmobilize.Json(true) == "true", "json");
                // R6 PERF5: only the one controller that belongs to the local player is read; none or several: unknown.
                Check(PerfImmobilize.LocalController(new[] { false, true, false }, out string why) == 1 && why == null, "the local player's controller");
                Check(PerfImmobilize.LocalController(new[] { true, true }, out why) == -1 && why.Contains("ambiguous"), why);
                Check(PerfImmobilize.LocalController(new[] { false, false }, out why) == -1 && why.Contains("none of the 2"), why);
                Check(PerfImmobilize.LocalController(new bool[0], out why) == -1 && why.Contains("no ClientSim player controller"), why);
                Check(PerfImmobilize.LocalController(null, out why) == -1, "no list");
                var done = new List<string>();
                List<string> failed = PerfRestore.All(new List<KeyValuePair<string, Action>>
                {
                    new KeyValuePair<string, Action>("SetWalkSpeed", () => done.Add("walk")),
                    new KeyValuePair<string, Action>("SetGravityStrength", () => { throw new System.Reflection.TargetInvocationException(new InvalidOperationException("no player")); }),
                    new KeyValuePair<string, Action>("TeleportTo", () => done.Add("teleport")),
                });
                Check(done.SequenceEqual(new[] { "walk", "teleport" }), "the steps after a failure still run");
                Check(failed.Count == 1 && failed[0] == "SetGravityStrength: no player", string.Join("; ", failed));
            });
            Run("perf.status", () =>
            {
                PerfPoses p = PerfPoses.Parse(PosesJson);
                Func<PerfPose, string, int, PerfPoseResult> make = (pose, placement, frames) =>
                {
                    var r = new PerfPoseResult { Pose = pose, Placement = placement, Frames = frames, Hold = new PerfHold { Reference = new double[] { 0, 0, 0, 0, 0 } } };
                    for (int i = 0; i < frames; ++i) r.Hold.Add(new double[] { 0, 0, 0, 0, 0 }, true);
                    return r;
                };
                PerfPoseResult ok0 = make(p.Poses[0], "clientsim-player", 300), ok1 = make(p.Poses[1], "camera", 450);
                Check(PerfStatus.Pose(ok0) == PerfStatus.Complete && PerfStatus.Pose(ok1) == PerfStatus.Complete && ok0.Problems.Count == 0, "complete");
                Check(PerfStatus.Run(new List<PerfPoseResult> { ok0, ok1 }, 2, null) == "complete" && PerfStatus.ExitCode("complete") == 0, "run complete, exit 0");
                Check(PerfStatus.Run(new List<PerfPoseResult> { ok0 }, 2, null) == "incomplete", "a pose missing");
                Check(PerfStatus.Run(new List<PerfPoseResult> { ok0, ok1 }, 2, "aborted: x") == "aborted" && PerfStatus.ExitCode("aborted") == 1, "aborted, exit 1");
                PerfPoseResult timedOut = make(p.Poses[0], "clientsim-player", 12);
                Check(PerfStatus.Pose(timedOut) == "incomplete" && timedOut.Problems[0] == "12 of 300 frames recorded", "timed out: " + string.Join("; ", timedOut.Problems));
                Check(PerfStatus.Run(new List<PerfPoseResult> { timedOut, ok1 }, 2, null) == "incomplete" && PerfStatus.ExitCode("incomplete") == 1, "exit 1");
                PerfPoseResult fellBack = make(p.Poses[0], "camera", 300);   // no ClientSim player
                Check(PerfStatus.Pose(fellBack) == "incomplete" && fellBack.Problems[0] == "player-eye pose placed as camera, not clientsim-player", fellBack.Problems[0]);
                PerfPoseResult moved = make(p.Poses[1], "camera", 450);
                moved.Hold.Add(new double[] { 3, 0, 0, 0, 0 }, true);   // ClientSim took the camera back
                Check(PerfStatus.Pose(moved) == "incomplete" && moved.Problems[0].StartsWith("view not held"), moved.Problems[0]);
                PerfPoseResult cut = make(p.Poses[1], "camera", 450);
                cut.Aborted = "aborted: scripts were reloaded";
                Check(PerfStatus.Pose(cut) == "incomplete" && cut.Problems[0].StartsWith("run ended during this pose"), cut.Problems[0]);
            });
            Run("perf.poses_bounds", () =>
            {
                Throws<FormatException>(() => PerfPoses.Parse(PosesJson.Replace("\"frames\":300", "\"frames\":2147483648")), "above maximum 100000");
                Throws<FormatException>(() => PerfPoses.Parse(PosesJson.Replace("\"frames\":300", "\"frames\":100001")), "above maximum 100000");
                Throws<FormatException>(() => PerfPoses.Parse(PosesJson.Replace("\"frames\":300", "\"frames\":300.5")), "not an integer");
                Throws<FormatException>(() => PerfPoses.Parse(PosesJson.Replace("3415804", "4294967296")), "above maximum 4294967295");
                Throws<FormatException>(() => PerfPoses.Parse(PosesJson.Replace("3415804", "0")), "below minimum 1");
                Throws<FormatException>(() => PerfPoses.Parse(PosesJson.Replace("[1,2,3]", "[1,2e7,3]")), "position[1]: out of range");
                Throws<FormatException>(() => PerfPoses.Parse(PosesJson.Replace("\"settleSeconds\":8", "\"settleSeconds\":3601")), "settleSeconds: out of range");
                PerfPoses max = PerfPoses.Parse(PosesJson.Replace("\"frames\":300", "\"frames\":100000").Replace("3415804", "4294967295"));
                Check(max.Poses[0].Frames == 100000 && max.MapFileId == 4294967295L, "upper bounds accepted");
            });
            Run("perf.report_complete", () =>
            {
                PerfPoses p = PerfPoses.Parse(PosesJson);
                var results = new List<PerfPoseResult>();
                foreach (PerfPose pose in p.Poses)
                {
                    bool camera = pose.Height == "camera";
                    var r = new PerfPoseResult { Pose = pose, Placement = camera ? "camera" : "clientsim-player", Frames = pose.Frames,
                                                 Actual = new double[] { pose.X, pose.Y + (camera ? 0 : 1.6), pose.Z, pose.Yaw, camera ? pose.Pitch : 0 },
                                                 Hold = camera ? PerfHold.ForCamera(pose.X, pose.Y, pose.Z, pose.Yaw, pose.Pitch) : PerfHold.ForPlayer(pose.X, pose.Y, pose.Z, pose.Yaw),
                                                 Ftm = new FtmWindow(), VisibleRenderers = 7,
                                                 Cameras = new PerfCameras { ViewName = "Main Camera", ViewOutput = "display 1", ChosenBy = "Camera.main" } };
                    double[] feet = camera ? null : new double[] { pose.X, pose.Y, pose.Z, pose.Yaw };
                    var main = new PerfSeries { Key = "mainThreadMs" };
                    for (int f = 99; f <= 100 + pose.Frames; ++f) r.Ftm.Rendered(f, 1000L * f);
                    for (int i = 0; i < pose.Frames; ++i) { main.Values.Add(5 + i % 7); r.Ftm.Sampled(100 + i, r.Hold.Add(r.Actual, feet, true)); }
                    r.Ftm.LastSample = 99 + pose.Frames;
                    for (int i = 0; i <= pose.Frames; ++i) r.Ftm.Add(1000L * (100 + i) - 500);
                    r.Series.Add(main);
                    r.Series.Add(new PerfSeries { Key = "gpuMs", UnavailableReason = "no GPU timings" });
                    results.Add(r);
                }
                string status = PerfStatus.Run(results, p.Poses.Count, null);
                Check(status == "complete", status + ": " + string.Join("; ", results.SelectMany(r => r.Problems)));
                string json = PerfReport.ToJson("A", "{\"fileId\":3415804}", "Low", new DateTime(2026, 12, 4, 9, 5, 7), 8.0, null, "{}",
                    "{\"mainThreadMs\":{\"source\":\"ProfilerRecorder\"},\"gpuMs\":{\"source\":\"FrameTimingManager.gpuFrameTime\"}}", results, new List<string>(), status);
                var root = (Dictionary<string, object>)MiniJson.Parse(json);
                var p0 = (Dictionary<string, object>)((List<object>)root["poses"])[0];
                Check((string)root["status"] == "complete" && (string)p0["status"] == "complete" && ((List<object>)p0["problems"]).Count == 0, "complete report");
                var ftm0 = (Dictionary<string, object>)p0["ftmFrames"];
                Check((bool)((Dictionary<string, object>)p0["hold"])["held"] && (double)ftm0["accepted"] == 300 && (bool)ftm0["drained"], "hold/ftm");
                Check((string)((Dictionary<string, object>)((Dictionary<string, object>)p0["cameras"])["view"])["output"] == "display 1", "benchmark camera output");
                // CASTLEMIST_PERF_SAMPLE=<file>: also write this one to <file>.complete.json for validate_perf.py.
                string sample = Environment.GetEnvironmentVariable("CASTLEMIST_PERF_SAMPLE");
                if (!string.IsNullOrEmpty(sample)) File.WriteAllText(sample + ".complete.json", json);
            });

            // AvatarHumanoidMap (G2-T3): the HumanDescription bones from a synthetic avatar manifest.
            Run("avatar.humanoid_full_map", () =>
            {
                List<Castlemist.Avatar.HumanoidBone> map = Castlemist.Avatar.AvatarHumanoidMap.FromManifest(AvatarManifest(null));
                Check(map.Count == 54, "count " + map.Count);
                Check(map[0].Human == "Hips" && map[0].Bone == "Hips" && map[0].Gw2 == "bone:COG", "Hips first");
                var jaw = map.Single(b => b.Human == "Jaw");
                Check(jaw.HumanName == "Jaw" && jaw.Bone == "JawBone" && jaw.Gw2 == "bone:Jaw", "Jaw -> JawBone");
                var thumb = map.Single(b => b.Human == "LeftThumbProximal");
                Check(thumb.HumanName == "Left Thumb Proximal" && thumb.Bone == "LeftThumbProximal", "finger trait name");
                Check(map.Single(b => b.Human == "RightLittleDistal").HumanName == "Right Little Distal", "little finger");
                Check(map.Single(b => b.Human == "LeftUpperArm").HumanName == "LeftUpperArm", "body trait name");
                foreach (string r in Castlemist.Avatar.AvatarHumanoidMap.Required)
                    Check(map.Any(b => b.Human == r), "required " + r);
                Check(!map.Any(b => b.Human == "UpperChest"), "no UpperChest in GW2's map");
                // HumanBodyBones order, as Unity lists them.
                var order = map.Select(b => Array.IndexOf(Castlemist.Avatar.AvatarHumanoidMap.Known, b.Human)).ToList();
                Check(order.SequenceEqual(order.OrderBy(i => i)), "enum order");
                Castlemist.Avatar.AvatarHumanoidMap.CheckBones(map, AvatarTransforms());
            });
            // A plain model export's manifest says "kind": "model"; an avatar's has no kind.
            Run("avatar.model_manifest_kind", () =>
            {
                Check(!Castlemist.Avatar.AvatarHumanoidMap.IsModelManifest(AvatarManifest(null)), "an avatar manifest is no model manifest");
                Check(Castlemist.Avatar.AvatarHumanoidMap.IsModelManifest(
                    "{\"format\":\"castlemist-avatar\",\"manifestVersion\":1,\"kind\":\"model\",\"humanoid\":{},\"joints\":[]}"), "kind model");
                Check(!Castlemist.Avatar.AvatarHumanoidMap.IsModelManifest("{\"format\":\"other\",\"kind\":\"model\"}"), "another format");
                Check(!Castlemist.Avatar.AvatarHumanoidMap.IsModelManifest("not json"), "not JSON");
                Check(!Castlemist.Avatar.AvatarHumanoidMap.IsModelManifest("[1]"), "not an object");
                // A model manifest maps bones that keep their GW2 names.
                var map = Castlemist.Avatar.AvatarHumanoidMap.FromManifest(
                    "{\"format\":\"castlemist-avatar\",\"manifestVersion\":1,\"kind\":\"model\",\"humanoid\":{" +
                    string.Join(",", Castlemist.Avatar.AvatarHumanoidMap.Required.Select(r => "\"" + r + "\":\"bone:" + r + "\"")) + "},\"joints\":[" +
                    string.Join(",", Castlemist.Avatar.AvatarHumanoidMap.Required.Select(r => "{\"original\":\"bone:" + r + "\",\"to\":\"bone:" + r + "\"}")) + "]}");
                Check(map.Count == 15 && map[0].Bone == "bone:Hips", "bones keep their GW2 names");
            });
            // The bones a Humanoid holds still: unmapped, between two mapped ones.
            Run("avatar.humanoid_held_still", () =>
            {
                Func<string, string, Castlemist.Avatar.SkeletonEntry> e = (n, p) => new Castlemist.Avatar.SkeletonEntry { Name = n, Parent = p };
                var pose = new List<Castlemist.Avatar.SkeletonEntry>
                    { e("M(Clone)", ""), e("root", "M(Clone)"), e("COG", "root"), e("Pelvis", "COG"), e("HipL", "Pelvis"), e("Tail01", "Pelvis"),
                      e("Cloth", "HipL"), e("Spine01", "COG"), e("Spine02", "Spine01"), e("Mid", "Spine02"), e("Spine03", "Mid"), e("Hair", "Spine03") };
                var map = new[] { "COG", "HipL", "Spine01", "Spine03" }.Select(b => new Castlemist.Avatar.HumanoidBone { Bone = b }).ToList();
                Check(string.Join(" ", Castlemist.Avatar.AvatarHumanoidMap.HeldStill(pose, map)) == "Pelvis Spine02 Mid", "held still");
                Check(Castlemist.Avatar.AvatarHumanoidMap.HeldStill(pose.Take(3).ToList(), map.Take(1)).Count == 0, "nothing above the hips");
            });
            Run("avatar.humanoid_userdata_tags", () =>
            {
                const string mask = Castlemist.Avatar.AvatarHumanoidMap.MaskTag;
                string ud = Castlemist.Avatar.AvatarHumanoidMap.WriteTag(Castlemist.Avatar.AvatarHumanoidMap.WritePoseTag("mine", "p1"), mask, "m1");
                Check(Castlemist.Avatar.AvatarHumanoidMap.ReadPoseTag(ud) == "p1" && Castlemist.Avatar.AvatarHumanoidMap.ReadTag(ud, mask) == "m1", ud);
                ud = Castlemist.Avatar.AvatarHumanoidMap.WriteTag(ud, mask, "m2");
                Check(ud == "mine " + Castlemist.Avatar.AvatarHumanoidMap.PoseTag + "p1 " + mask + "m2", ud);
                string a = Castlemist.Avatar.AvatarHumanoidMap.PathsKey(new[] { "", "a", "a/b" });
                Check(a == Castlemist.Avatar.AvatarHumanoidMap.PathsKey(new[] { "a/b", "", "a" }), "order does not matter");
                Check(a != Castlemist.Avatar.AvatarHumanoidMap.PathsKey(new[] { "", "a", "a/c" }), "another bone");
            });
            Run("avatar.humanoid_trait_names", () =>
            {
                Check(Castlemist.Avatar.AvatarHumanoidMap.TraitName("LeftIndexIntermediate") == "Left Index Intermediate", "index");
                Check(Castlemist.Avatar.AvatarHumanoidMap.TraitName("UpperChest") == "UpperChest", "upper chest");
                Check(Castlemist.Avatar.AvatarHumanoidMap.TraitName("RightToes") == "RightToes", "toes");
                Check(Castlemist.Avatar.AvatarHumanoidMap.Known.Length == 55, "55 HumanBodyBones");
                Check(Castlemist.Avatar.AvatarHumanoidMap.ManifestPath("Assets/GW2/Musa Blossom.fbx") == "Assets/GW2/Musa Blossom.avatar.json", "manifest path");
            });
            Run("avatar.humanoid_fails_naming_the_bone", () =>
            {
                Throws<Castlemist.Avatar.AvatarImportException>(() => Castlemist.Avatar.AvatarHumanoidMap.FromManifest(
                    AvatarManifest(h => h.Remove("LeftFoot"))), "LeftFoot");
                Throws<Castlemist.Avatar.AvatarImportException>(() => Castlemist.Avatar.AvatarHumanoidMap.FromManifest(
                    AvatarManifest(h => { h.Remove("Hips"); h.Remove("RightHand"); })), "Hips, RightHand");
                Throws<Castlemist.Avatar.AvatarImportException>(() => Castlemist.Avatar.AvatarHumanoidMap.FromManifest(
                    AvatarManifest(h => h["LeftWing"] = "bone:WingL")), "'LeftWing'");
                // A joint the export pruned or folded is no bone to map.
                Throws<Castlemist.Avatar.AvatarImportException>(() => Castlemist.Avatar.AvatarHumanoidMap.FromManifest(
                    AvatarManifest(h => h["Chest"] = "bone:Spine02")), "'Chest': GW2 joint 'bone:Spine02' was not exported (folded-into:Spine)");
                Throws<Castlemist.Avatar.AvatarImportException>(() => Castlemist.Avatar.AvatarHumanoidMap.FromManifest(
                    AvatarManifest(h => h["Neck"] = "bone:Unused")), "'Neck': GW2 joint 'bone:Unused' was not exported (pruned)");
                Throws<Castlemist.Avatar.AvatarImportException>(() => Castlemist.Avatar.AvatarHumanoidMap.FromManifest(
                    AvatarManifest(h => h["Neck"] = "bone:Nowhere")), "'Neck': GW2 joint 'bone:Nowhere' is not in");
                Throws<Castlemist.Avatar.AvatarImportException>(() => Castlemist.Avatar.AvatarHumanoidMap.FromManifest(
                    AvatarManifest(h => h["UpperChest"] = "bone:Spine03")), "both map to bone 'Chest'");
                Throws<Castlemist.Avatar.AvatarImportException>(() => Castlemist.Avatar.AvatarHumanoidMap.FromManifest(
                    "{\"format\":\"castlemist-world\",\"manifestVersion\":1}"), "not a castlemist-avatar");
                // The model must carry every mapped bone, once.
                List<Castlemist.Avatar.HumanoidBone> map = Castlemist.Avatar.AvatarHumanoidMap.FromManifest(AvatarManifest(null));
                Throws<Castlemist.Avatar.AvatarImportException>(() => Castlemist.Avatar.AvatarHumanoidMap.CheckBones(
                    map, AvatarTransforms().Where(n => n != "JawBone")), "'Jaw': the model has no transform 'JawBone'");
                Throws<Castlemist.Avatar.AvatarImportException>(() => Castlemist.Avatar.AvatarHumanoidMap.CheckBones(
                    map, AvatarTransforms().Concat(new[] { "LeftHand" })), "'LeftHand': the model has 2 transforms");
            });
            Run("avatar.humanoid_reimport_is_idempotent", () =>
            {
                List<Castlemist.Avatar.HumanoidBone> map = Castlemist.Avatar.AvatarHumanoidMap.FromManifest(AvatarManifest(null));
                // What an importer holds after the first apply, in any order: nothing to write.
                var stored = map.Select(b => new KeyValuePair<string, string>(b.HumanName, b.Bone)).Reverse().ToList();
                Check(Castlemist.Avatar.AvatarHumanoidMap.SameHuman(stored, map), "same");
                Check(Castlemist.Avatar.AvatarHumanoidMap.SameHuman(stored, Castlemist.Avatar.AvatarHumanoidMap.FromManifest(AvatarManifest(null))), "a second read");
                // The auto-mapper's guess (no Jaw), or a bone moved: rewritten.
                Check(!Castlemist.Avatar.AvatarHumanoidMap.SameHuman(stored.Where(p => p.Key != "Jaw"), map), "Jaw missing");
                var moved = stored.Select(p => p.Key == "Chest" ? new KeyValuePair<string, string>("Chest", "Spine02") : p);
                Check(!Castlemist.Avatar.AvatarHumanoidMap.SameHuman(moved, map), "Chest moved");
            });
            // The pose policy (R14-F03): which skeleton values an apply writes, and why.
            Run("avatar.humanoid_pose_choice", () =>
            {
                Func<string, string, float, float, Castlemist.Avatar.SkeletonEntry> e = (n, p, y, rx) =>
                    new Castlemist.Avatar.SkeletonEntry { Name = n, Parent = p, Py = y, Rx = rx, Rw = 1, Sx = 1, Sy = 1, Sz = 1 };
                var file = new List<Castlemist.Avatar.SkeletonEntry>
                    { e("Musa(Clone)", "", 0, 0), e("Armature", "Musa(Clone)", 0, 0), e("root", "Armature", 0, 0), e("Hips", "root", 40, 0),
                      e("Spine", "Hips", 4, 0), e("LeftUpperArm", "Spine", 10, 0), e("Body", "Musa(Clone)", 0, 0) };
                string key = Castlemist.Avatar.AvatarHumanoidMap.PoseKey(file);
                // Configure Avatar's T-pose: the arm turned and the hips moved down to the feet.
                var tpose = new List<Castlemist.Avatar.SkeletonEntry>(file);
                tpose[3] = e("Hips", "root", 39, 0); tpose[5] = e("LeftUpperArm", "Spine", 10, 0.3f);
                Castlemist.Avatar.PoseSource Choose(IList<Castlemist.Avatar.SkeletonEntry> stored, IList<Castlemist.Avatar.SkeletonEntry> f, string k, out string why) =>
                    Castlemist.Avatar.AvatarHumanoidMap.ChoosePose(stored, f, k, "Hips", out why);
                string w;
                // 1. nothing stored: the file pose.
                Check(Choose(new List<Castlemist.Avatar.SkeletonEntry>(), file, null, out w) == Castlemist.Avatar.PoseSource.File, "none stored");
                // 3. the recorded rest pose is the file's: Configure Avatar's pose stays, hips move and all.
                Check(Choose(tpose, file, key, out w) == Castlemist.Avatar.PoseSource.Stored && w.Contains("unchanged"), "kept: " + w);
                var kept = Castlemist.Avatar.AvatarHumanoidMap.PoseFor(Castlemist.Avatar.PoseSource.Stored, tpose, file);
                Check(kept[3].Py == 39 && kept[5].Rx == 0.3f && kept[5].Parent == "Spine", "kept values with the file's parents");
                // 4. a re-export that turns only a bone (same offsets and scales): the file pose, no stale rotation.
                var turned = new List<Castlemist.Avatar.SkeletonEntry>(file);
                turned[4] = e("Spine", "Hips", 4, 0.2f);
                Check(Choose(tpose, turned, key, out w) == Castlemist.Avatar.PoseSource.File && w.Contains("re-export"), "re-export: " + w);
                Check(Castlemist.Avatar.AvatarHumanoidMap.PoseKey(turned) != key, "a rotation changes the key");
                // 2. another hierarchy (a transform added, or a parent changed): the file pose.
                var more = new List<Castlemist.Avatar.SkeletonEntry>(file) { e("Hat", "Musa(Clone)", 0, 0) };
                Check(Choose(tpose, more, key, out w) == Castlemist.Avatar.PoseSource.File && w.Contains("transforms or parents"), "added: " + w);
                var moved = new List<Castlemist.Avatar.SkeletonEntry>(file);
                moved[5] = e("LeftUpperArm", "Hips", 10, 0);
                Check(Choose(tpose, moved, Castlemist.Avatar.AvatarHumanoidMap.PoseKey(moved), out w) == Castlemist.Avatar.PoseSource.File, "reparented");
                // 5. no recorded key (configured before): kept when offsets and scales but the hips' match.
                Check(Choose(tpose, file, null, out w) == Castlemist.Avatar.PoseSource.Stored && w.Contains("no recorded"), "adopted: " + w);
                var longer = new List<Castlemist.Avatar.SkeletonEntry>(tpose);
                longer[4] = e("Spine", "Hips", 4.5f, 0);
                Check(Choose(longer, file, null, out w) == Castlemist.Avatar.PoseSource.File && w.Contains("'Spine'"), "other proportions: " + w);
                // A stored skeleton written without parents (before R14) matches by order and names.
                var noParents = tpose.Select(x => { x.Parent = ""; return x; }).ToList();
                Check(Castlemist.Avatar.AvatarHumanoidMap.SameHierarchy(noParents, file), "no parent records");
                Check(Castlemist.Avatar.AvatarHumanoidMap.PoseFor(Castlemist.Avatar.PoseSource.Stored, noParents, file)[2].Parent == "Armature", "parents filled in");
                // Order may differ when every (name, parent) is unique; a renamed root still matches.
                var reordered = new List<Castlemist.Avatar.SkeletonEntry> { tpose[0], tpose[6], tpose[1], tpose[2], tpose[3], tpose[4], tpose[5] };
                reordered[0] = e("Musa", "", 0, 0);
                for (int i = 1; i < reordered.Count; i++) if (reordered[i].Parent == "Musa(Clone)") { var x = reordered[i]; x.Parent = "Musa"; reordered[i] = x; }
                Check(Castlemist.Avatar.AvatarHumanoidMap.SameHierarchy(reordered, file), "reordered");
                var fromReordered = Castlemist.Avatar.AvatarHumanoidMap.PoseFor(Castlemist.Avatar.PoseSource.Stored, reordered, file);
                Check(fromReordered[5].Rx == 0.3f && fromReordered[5].Name == "LeftUpperArm" && fromReordered[6].Parent == "Musa(Clone)", "values by name");
                // The key: q and -q, float noise and other userData.
                var negated = file.Select(x => { x.Rx = -x.Rx; x.Ry = -x.Ry; x.Rz = -x.Rz; x.Rw = -x.Rw; return x; }).ToList();
                Check(Castlemist.Avatar.AvatarHumanoidMap.PoseKey(negated) == key, "q and -q");
                var noisy = new List<Castlemist.Avatar.SkeletonEntry>(file);
                noisy[3] = e("Hips", "root", 40.000001f, 0);
                Check(Castlemist.Avatar.AvatarHumanoidMap.PoseKey(noisy) == key, "float noise");
                string ud = Castlemist.Avatar.AvatarHumanoidMap.WritePoseTag("castlemist-cap other", key);
                Check(ud == "castlemist-cap other castlemist-humanoid-pose:" + key, ud);
                Check(Castlemist.Avatar.AvatarHumanoidMap.ReadPoseTag(ud) == key, "read back");
                Check(Castlemist.Avatar.AvatarHumanoidMap.WritePoseTag(ud, "abc") == "castlemist-cap other castlemist-humanoid-pose:abc", "replaced");
                Check(Castlemist.Avatar.AvatarHumanoidMap.WritePoseTag("a  castlemist-humanoid-pose:old  b", "new") == "a  castlemist-humanoid-pose:new  b", "in place");
                Check(Castlemist.Avatar.AvatarHumanoidMap.WritePoseTag("", "k") == "castlemist-humanoid-pose:k", "alone");
                Check(Castlemist.Avatar.AvatarHumanoidMap.ReadPoseTag("") == null && Castlemist.Avatar.AvatarHumanoidMap.ReadPoseTag(null) == null, "none");
                // SamePose: the idempotence check of the written values.
                Check(Castlemist.Avatar.AvatarHumanoidMap.SamePose(file, negated), "same pose, q and -q");
                Check(!Castlemist.Avatar.AvatarHumanoidMap.SamePose(file, turned), "turned");
                Check(!Castlemist.Avatar.AvatarHumanoidMap.SamePose(file, noParents), "parents differ");
            });
            // Muscle limits (R14-F04): kept for unchanged pairs on every run, defaults for new ones.
            Run("avatar.humanoid_limits_kept", () =>
            {
                List<Castlemist.Avatar.HumanoidBone> map = Castlemist.Avatar.AvatarHumanoidMap.FromManifest(AvatarManifest(null));
                var current = map.Select(b => (b.HumanName, b.Bone, b.Human == "Jaw" ? "custom-jaw" : "default")).ToList();
                var limits = Castlemist.Avatar.AvatarHumanoidMap.KeepLimits(current, map, "default", out int kept);
                Check(kept == map.Count && limits[map.FindIndex(b => b.Human == "Jaw")] == "custom-jaw", "kept");
                // A remapped bone gets the default; the others keep theirs (an unrelated change does not wipe them).
                var moved = current.Select(c => c.HumanName == "Jaw" ? (c.HumanName, "OtherJaw", c.Item3) : c).ToList();
                limits = Castlemist.Avatar.AvatarHumanoidMap.KeepLimits(moved, map, "default", out kept);
                Check(kept == map.Count - 1 && limits[map.FindIndex(b => b.Human == "Jaw")] == "default", "remapped");
                limits = Castlemist.Avatar.AvatarHumanoidMap.KeepLimits(current.Where(c => c.HumanName != "Neck"), map, "default", out kept);
                Check(kept == map.Count - 1 && limits[map.FindIndex(b => b.Human == "Jaw")] == "custom-jaw", "new bone, jaw kept");
                limits = Castlemist.Avatar.AvatarHumanoidMap.KeepLimits<string>(null, map, "default", out kept);
                Check(kept == 0 && limits.All(l => l == "default"), "nothing stored");
            });

            if (args.Length > 0)
            {
                string dir = args[0];
                Run("fixture.manifest", () =>
                {
                    WorldManifest m = WorldManifest.Parse(File.ReadAllText(Path.Combine(dir, "manifest.json")));
                    Check(m.Models.Count == 3 && m.Models[1].Clips[0] == "TestClip", "models");
                    Check(m.Cells.Count == 1 && m.Cells[0].Instances.Count == 4 && m.Cells[0].HasTerrain, "cells");
                    Check(m.Cells[0].ColliderParts == 1 && m.Cells[0].WaterTexture != null, "collider/water");
                    WorldManifest.InstanceEntry i = m.Cells[0].Instances[3];
                    Check(i.Model == 1 && i.Clip == "TestClip" && i.S == 3.0 && i.T[0] == 2288.0 && i.R.Length == 4, "instance");
                    Check(m.Models[0].LodLevels == 3 && m.Models[0].LodDistances[0] == 1500 && m.Cells[0].Instances[1].Lod[1] == 2000 &&
                          m.Cells[0].Instances[2].Lod == null, "lods");
                    // probe.fbx is recorded once world-fbx (Blender) has run on the export; the ctest fixture has none.
                    Check(m.Light != null && m.Light.Ambient.Length == 3 && m.Sky == null &&
                          (m.FrameProbe.Fbx == null || m.FrameProbe.Fbx == "probe.fbx"), "light/sky/probe");
                    double[] o = m.MapToUnity(m.Cells[0].Origin);
                    Check(o[0] == -12288.0 && o[2] == 36864.0, "origin");
                });
                Run("fixture.foliage", () =>
                {
                    WorldManifest m = WorldManifest.Parse(File.ReadAllText(Path.Combine(dir, "manifest.json")));
                    Check(m.Foliage != null && m.Foliage.Layers.Count == 2 && m.Foliage.Layers[0].Type == 3 && m.Foliage.Layers[1].Type == 1, "layers");
                    Check(m.Foliage.FadeFar(0) == 7500 && m.Foliage.FadeFar(2) == 3000, "fadeFar");
                    WorldManifest.CellEntry c = m.Cells[0];
                    Check(c.FoliageFile == "foliage/c0_0_2x2.bin" && c.FoliageRecords == 4 && c.FoliageColliderTrees == 2, "cell");
                    var recs = FoliageRecords.Read(Path.Combine(dir, c.FoliageFile));
                    int trees = 0;
                    foreach (FoliageRecord r in recs) if (FoliageRecords.IsTree(r, m.Foliage)) ++trees;
                    Check(recs.Count == 4 && trees == 2, "trees " + trees);
                });
                Run("fixture.unity_terrain", () =>
                {
                    WorldManifest m = WorldManifest.Parse(File.ReadAllText(Path.Combine(dir, "manifest.json")));
                    WorldManifest.UnityTerrainBlock ut = m.UnityTerrain;
                    Check(ut != null && ut.Tiles.Count == 1 && ut.HeightmapResolution == 129 && ut.DetailResolution == 256, "block");
                    Check(ut.Check.Count == 32 && ut.FadeQualityScale == 1.5 && m.FadeQualityScale == 1.5, "check / fade");
                    WorldManifest.TerrainTile t = ut.Tiles[0];
                    Check(t.Id == "t0_0" && t.Holes != null && t.TreesRecords == 1 && t.Details.Count == 1, "tile");
                    double[] real = t.Real(ut.TileChunks);
                    Check(real[0] == -15360 && real[2] == -15360 + 6144 && real[3] == 39936 && real[1] == 39936 - 6144, "real");
                    Check(ut.TileOfChunk(1, 1) == t && ut.DetailPrototypeOf(2) == 0 && ut.TreePrototypeOf(0) == 0, "lookups");
                    Check(m.Cells[0].Chunks[2] == 1 && m.Cells[0].Rect[0] == -15360 && m.Models[2].Triangles == 12, "cell / model");
                    Check(m.Foliage.Models.Exists(fm => fm.Model == 2 && fm.TerrainDetail), "terrainDetail");
                });
                Run("fixture.plan_counts", () =>
                {
                    // The foliage counts of the world_manifest_plan / _plan_terrain ctests (validate_manifest.py plan_foliage).
                    WorldManifest m = WorldManifest.Parse(File.ReadAllText(Path.Combine(dir, "manifest.json")));
                    Func<WorldManifest.CellEntry, List<FoliageRecord>> read = c => FoliageRecords.Read(Path.Combine(dir, c.FoliageFile));
                    Func<ImportOptions, string> counts = o =>
                    {
                        var errs = new List<string>();
                        FoliagePlan p = FoliagePlan.Build(m, read, o, errs);
                        Check(errs.Count == 0, string.Join("; ", errs));
                        return p.TreeCount + " " + p.PatchCount + " " + p.Tiles.Count + " " + p.DetailPrototypeCount + " " +
                               p.DetailCellCount + " " + p.TreeInstanceCount;
                    };
                    string got;
                    Check((got = counts(new ImportOptions())) == "2 2 0 0 0 0", "mesh " + got);
                    Check((got = counts(new ImportOptions { terrain = TerrainMode.UnityTerrain })) == "1 0 1 1 2 1", "terrain " + got);
                    Check((got = counts(new ImportOptions { density = 0.5f })) == "2 1 0 0 0 0", "mesh 0.5 " + got);
                    Check((got = counts(new ImportOptions { terrain = TerrainMode.UnityTerrain, density = 0.5f })) == "1 0 1 1 1 1", "terrain 0.5 " + got);
                    Check((got = counts(new ImportOptions { terrain = TerrainMode.UnityTerrain, foliage = FoliageMode.ColliderTrees })) == "1 0 1 0 0 1", "terrain colliders " + got);
                    Check((got = counts(ImportOptions.Quest())) == "2 0 0 0 0 0", "quest " + got);
                    Check((got = counts(new ImportOptions { foliage = FoliageMode.Off })) == "0 0 0 0 0 0", "off " + got);
                    Check((got = counts(new ImportOptions { density = 0f })) == "2 0 0 0 0 0", "density 0 keeps colliders " + got);
                    // The detail cells, row 0 north: (38, 82) and (101, 92).
                    FoliagePlan tp = FoliagePlan.Build(m, read, new ImportOptions { terrain = TerrainMode.UnityTerrain }, new List<string>());
                    int[] d0 = tp.Tiles[0].Details[0];
                    Check(d0[82 * 256 + 38] == 1 && d0[92 * 256 + 101] == 1, "detail cells");
                    Check(tp.Tiles[0].Trees.Count == 1 && tp.Tiles[0].Trees[0].Placement == 0, "terrain tree");
                });
                Run("fixture.materials", () =>
                {
                    // Task 15d: the maps are in the shared pool, named by content and role.
                    MaterialsFile f = MaterialsFile.Parse(File.ReadAllText(Path.Combine(dir, "models/102/materials.json")), "102");
                    string bc = f.Materials.Count == 1 ? f.Materials[0].Map("baseColor").File : "";
                    Check(bc.StartsWith("../../textures/gen/") && bc.EndsWith("_BaseColor.png") && bc.Length == "../../textures/gen/".Length + 40 + "_BaseColor.png".Length, "baseColor " + bc);
                    Check(File.Exists(Path.Combine(dir, "models/102", bc)), "pooled file");
                    Check(f.Materials[0].Map("packed") != null && f.Materials[0].Blend == null, "packed/blend");
                    Check(f.Materials[0].Key != null && f.Materials[0].Key.Length == 40, "key");
                });
                Run("fixture.shared_materials", () =>
                {
                    // Models 102 and 103 have equal materials: one key, one table entry.
                    WorldManifest m = WorldManifest.Parse(File.ReadAllText(Path.Combine(dir, "manifest.json")));
                    Check(m.SharedMaterials.Count == 2, "entries " + m.SharedMaterials.Count);
                    Check(m.Models[1].MaterialKeys.Count == 1 && m.Models[1].MaterialKeys[0] == m.Models[2].MaterialKeys[0], "102 = 103");
                    Check(m.Models[0].MaterialKeys[0] != m.Models[1].MaterialKeys[0], "101 differs");
                    WorldManifest.SharedMaterial e = m.SharedMaterials[1];
                    Check(e.Key == m.Models[1].MaterialKeys[0] && e.Model == 1 && e.Material == 0 && e.Slots == 2 && e.Name == "Mat_58247", "entry");
                    MaterialsFile f = MaterialsFile.Parse(File.ReadAllText(Path.Combine(dir, "models/103/materials.json")), "103");
                    Check(f.Materials[0].Key == e.Key, "materials.json key");
                });
            }
            Console.WriteLine(passed + " passed, " + failed + " failed");
            return failed == 0 ? 0 : 1;
        }
    }
    /// Player settings and the tracking file for DefineRules.Sync, in memory, failing on cue.
    sealed class FakeDefineHost : IDefineHost
    {
        public readonly Dictionary<string, string> Defines = new Dictionary<string, string>();
        public string Ledger;
        public string FailSet;          // this target's setter throws
        public readonly HashSet<string> Ignore = new HashSet<string>();   // these targets' setters do nothing
        public bool FailRead;
        public int FailWriteAfter = -1; // writes after this many succeed fail (-1: never)
        public int Writes;
        public readonly List<string> Warnings = new List<string>();

        public FakeDefineHost(IEnumerable<string> targets) { foreach (string t in targets) Defines[t] = ""; }

        public string LedgerName => "CastlemistDefines.txt";
        public string GetDefines(string target) { return Defines[target]; }
        public void SetDefines(string target, string defines)
        {
            if (target == FailSet) throw new InvalidOperationException("setter failed");
            if (Ignore.Contains(target)) return;       // returns normally, changes nothing
            Defines[target] = defines;
        }
        public string ReadLedger()
        {
            if (FailRead) throw new IOException("access denied");
            return Ledger;
        }
        public void WriteLedger(string text)
        {
            if (FailWriteAfter >= 0 && Writes >= FailWriteAfter) throw new IOException("write denied");
            ++Writes;
            Ledger = text;
        }
        public void Warn(string message) { Warnings.Add(message); }

        public bool All(string s) { return Defines.Values.All(v => DefineRules.Symbols(v).Contains(s)); }
        public bool None(string s) { return Defines.Values.All(v => !DefineRules.Symbols(v).Contains(s)); }
    }
}
