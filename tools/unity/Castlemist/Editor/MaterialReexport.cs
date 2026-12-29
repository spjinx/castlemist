// castlemist: apply a --materials-only side re-export to a live export folder in place (exhaustive-importer WP08 step 5,
// 2026-11-20). A side folder (gw2dat_cli world-export --materials-only --materials-target <live>) holds
// materials_manifest.json, models/<id>/materials.json, textures/ (+gen) and shader_facts.json. Applying it:
//   * compares every model's materials.json with the live one (text, then values) and the manifest fields the side
//     carries (materialKeys, darkDecalMaterials, uvScroll, looks);
//   * plans the Materials/Shared .mat files: a material key that changed changes its variant and maybe its stem
//     ("<first model>_<name>", WorldImporter.SharedMaterialStems). Where one old stem becomes one new stem that nothing
//     else used, the .mat is MOVED to the new name, so its GUID, and every prefab, merged cell and transferred copy that
//     draws it, stays. Where a key now joins another stem, the model's FBX remap is redone (RefreshModelAssetsIn) and
//     anything else still drawing the old .mat is listed (it is deleted when no variant names it any more);
//   * dry run: the plan as a report, nothing written;
//   * apply: the merged shader_facts.json and manifest are checked first (a bad merge writes nothing), then
//     backup to a new <Project>/CastlemistBackup/<folder>_matreexport_<yyyy-MM-dd_HHmmss>[_n] (never an earlier
//     run's folder, overwrite off: T12c-F03) (manifest, shader_facts, each changed
//     materials.json, the .mat/.meta files moved or rebuilt, the prefab and FBX .meta of remapped models), copies the
//     materials.json files and the textures they name that the live folder lacks (a texture that exists with other
//     bytes is kept and reported: it may be drawn by unchanged models), merges shader_facts (union, side wins) and the
//     manifest (those model fields + sharedMaterials), moves the .mat files, rebuilds the materials always in the
//     Castlemist shader mode ([[feedback-import-castlemist-shader]]), and runs BatchEntry.CheckMaterials.
// The report goes to CastlemistReports/<map>/reexport_<backup folder name>.txt (and into that backup folder). The scene is not saved; the stage copy outside the project
// is never touched (mirroring it is the user's decision).
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Castlemist
{
    public static class MaterialReexport
    {
        sealed class ModelChange
        {
            public long FileId;
            public string Id;   // ModelEntry.AssetId: a model with several sets of materials is there once per set
            public string LiveRel, SideRel;   // models/<id>/materials.json, relative to each folder
            public bool Materials, Keys, Dark, Scroll, Looks, Layers;
            public Dictionary<string, object> SideEntry;
        }

        sealed class Plan
        {
            public string Live, Side, Project;
            public long MapFileId;
            public readonly List<string> Lines = new List<string>(), Problems = new List<string>();
            public readonly List<ModelChange> Changes = new List<ModelChange>();
            public readonly List<string> CopyTextures = new List<string>();     // relative to the folders
            public readonly List<string> KeptTextures = new List<string>();
            public readonly Dictionary<string, string> Moves = new Dictionary<string, string>(StringComparer.Ordinal);   // old stem -> new stem
            public readonly HashSet<string> Rebuilt = new HashSet<string>(StringComparer.Ordinal);   // stems (re)built at their path
            public readonly HashSet<string> Deleted = new HashSet<string>(StringComparer.Ordinal);   // old stems no variant names any more
            public readonly HashSet<long> Remap = new HashSet<long>();
            public readonly List<string> Dependents = new List<string>();
            public Dictionary<string, object> LiveMan, SideMan, LiveFacts, SideFacts;
            public int NewFacts;
            public readonly Dictionary<string, object> FactEdits = new Dictionary<string, object>(StringComparer.Ordinal);   // ref -> facts, new or changed
            public bool ManifestChanges, SharedChanged;
            public WorldManifest NewManifest;
        }

        static readonly Regex FileRe = new Regex("\"file\"\\s*:\\s*\"(\\.\\./\\.\\./textures/[^\"]+)\"", RegexOptions.Compiled);

        /// The plan for @p liveRoot (a project-relative or absolute export folder) from @p sideRoot; nothing is written.
        public static string DryRun(string liveRoot, string sideRoot)
        {
            Plan p = MakePlan(liveRoot, sideRoot);
            if (p.Problems.Count == 0)
            {
                // what the splices would write: changed lines, and that each reads back as the merged values
                if (p.ManifestChanges)
                {
                    string before = File.ReadAllText(p.Live + "/manifest.json"), after = SpliceManifest(p, before);
                    p.Lines.Add("manifest splice: " + ChangedLines(before, after) + ", reads back " + (Json.DeepEqual(MiniJson.Parse(after), p.LiveMan) ? "equal" : "NOT EQUAL"));
                }
                if (p.NewFacts > 0 && File.Exists(p.Live + "/shader_facts.json"))
                {
                    string before = File.ReadAllText(p.Live + "/shader_facts.json"), after = SpliceFacts(p, before);
                    p.Lines.Add("shader_facts splice: " + ChangedLines(before, after) + ", reads back " + (Json.DeepEqual(MiniJson.Parse(after), p.LiveFacts) ? "equal" : "NOT EQUAL"));
                }
            }
            string text = Text(p, "dry run");
            Debug.Log("CASTLEMIST material re-export (dry run): " + Summary(p));
            return text;
        }

        /// Plans, backs up, copies, merges, moves and rebuilds (see the header); returns the report text.
        public static string Apply(string liveRoot, string sideRoot)
        {
            Plan p = MakePlan(liveRoot, sideRoot);
            if (p.Problems.Count > 0 || p.Changes.Count == 0)
            {
                string t = Text(p, p.Problems.Count > 0 ? "NOT applied (problems)" : "nothing to apply");
                Debug.Log("CASTLEMIST material re-export: " + Summary(p) + (p.Problems.Count > 0 ? " - not applied" : ""));
                return t;
            }
            // T12c-F03: the merged shader_facts.json and manifest are built and checked before anything is
            // written, so a merge that does not read back equal stops with the live folder untouched.
            string factsPath = p.Live + "/shader_facts.json", factsText = null, manText = null;
            if (p.NewFacts > 0)
            {
                factsText = File.Exists(factsPath) ? SpliceFacts(p, File.ReadAllText(factsPath)) : Json.Write(p.LiveFacts) + "\n";
                if (!Json.DeepEqual(MiniJson.Parse(factsText), p.LiveFacts)) throw new InvalidOperationException("material re-export: the merged shader_facts.json does not read back equal; nothing was written");
            }
            if (p.ManifestChanges)
            {
                manText = SpliceManifest(p, File.ReadAllText(p.Live + "/manifest.json"));
                if (!Json.DeepEqual(MiniJson.Parse(manText), p.LiveMan)) throw new InvalidOperationException("material re-export: the merged manifest does not read back equal; nothing was written");
            }
            // Each run backs up into a folder of its own (stamped to the second, never reused) with overwrite
            // off, so a retry cannot replace the only pre-change copy (T12c-F03).
            string backup = SafeFiles.NewBackupDir(p.Project + "/CastlemistBackup", Path.GetFileName(p.Live) + "_matreexport", DateTime.Now);
            Backup(p, backup);
            p.Lines.Add("backup: " + backup);

            // files, each replaced whole (SafeFiles)
            foreach (ModelChange c in p.Changes.Where(c => c.Materials))
                SafeFiles.Copy(p.Side + "/" + c.SideRel, p.Live + "/" + c.LiveRel);
            // new textures appear whole or not at all (R10): a copy cut short leaves no partial file that the
            // next plan would keep because it exists
            foreach (string t in p.CopyTextures)
            {
                Directory.CreateDirectory(Path.GetDirectoryName(p.Live + "/" + t));
                SafeFiles.CopyNew(p.Side + "/" + t, p.Live + "/" + t);
            }
            if (factsText != null) SafeFiles.WriteAllText(factsPath, factsText);
            if (manText != null) SafeFiles.WriteAllText(p.Live + "/manifest.json", manText);
            AssetDatabase.Refresh();

            // .mat moves keep the GUIDs
            foreach (KeyValuePair<string, string> mv in p.Moves)
            {
                string err = AssetDatabase.MoveAsset(Shared(p, mv.Key), Shared(p, mv.Value));
                if (!string.IsNullOrEmpty(err)) p.Problems.Add("move " + mv.Key + " -> " + mv.Value + ": " + err);
            }

            float scale = 0.0254f;
            GameObject mapRoot = MapRoots.All(EditorSceneManager.GetActiveScene()).FirstOrDefault(g => g.name == "GW2_" + p.MapFileId);
            if (mapRoot != null) scale = mapRoot.transform.localScale.x;
            long[] ids = p.Changes.Select(c => c.FileId).Distinct().ToArray();
            long[] inPlace = ids.Where(i => !p.Remap.Contains(i)).ToArray();
            if (inPlace.Length > 0) Note(p, "materials", WorldImporter.RefreshMaterialsIn(Rel(p, p.Live), scale, ShaderMode.Castlemist, inPlace));
            if (p.Remap.Count > 0)
            {
                ImportSummary s2 = WorldImporter.RefreshModelAssetsIn(Rel(p, p.Live), scale, ShaderMode.Castlemist, p.Remap.ToArray());
                Note(p, "model assets (remap)", s2);
            }
            WorldManifest after = WorldManifest.Parse(File.ReadAllText(p.Live + "/manifest.json"));
            bool ok = BatchEntry.CheckMaterials(Rel(p, p.Live), after);
            p.Lines.Add("CheckMaterials: " + (ok ? "pass" : "FAIL (see the console's MATERIALS line)"));
            p.Lines.Add("stage copy: not touched (" + StageNote(p) + ")");
            string report = Text(p, "applied");
            string dir = ImportReport.ReportDir(p.MapFileId);
            Directory.CreateDirectory(dir);
            // one report name per run, from the backup folder this run reserved (its stamp and any _n suffix),
            // so two runs in the same second never write the same report (R10)
            string reportName = "reexport_" + Path.GetFileName(backup) + ".txt";
            SafeFiles.WriteAllText(dir + "/" + reportName, report);
            SafeFiles.WriteAllText(backup + "/" + reportName, report);
            Debug.Log("CASTLEMIST material re-export applied: " + Summary(p) + ", CheckMaterials " + (ok ? "pass" : "FAIL") + "; report " + dir + "/" + reportName);
            return report;
        }

        static KeyValuePair<KeyValuePair<int, int>, string> Edit(KeyValuePair<int, int> span, string text)
        {
            return new KeyValuePair<KeyValuePair<int, int>, string>(span, text);
        }

        /// The live manifest text with the changed models' fields and sharedMaterials replaced, nothing else touched.
        static string SpliceManifest(Plan p, string text)
        {
            var edits = new List<KeyValuePair<KeyValuePair<int, int>, string>>();
            var byId = p.Changes.Where(c => c.Keys || c.Dark || c.Scroll || c.Looks || c.Layers).ToDictionary(c => c.Id);
            foreach (var top in Json.Members(text, 0))
            {
                if (top.Key == "models")
                    foreach (KeyValuePair<int, int> el in Json.Elements(text, top.Value.Key))
                    {
                        var mem = Json.Members(text, el.Key);
                        var fid = mem.FirstOrDefault(x => x.Key == "fileId");
                        if (fid.Key == null) continue;
                        string id = AssetId(mem.Where(x => x.Key == "fileId" || x.Key == "permutation").ToDictionary(x => x.Key, x => MiniJson.Parse(text.Substring(x.Value.Key, x.Value.Value - x.Value.Key))));
                        if (!byId.TryGetValue(id, out ModelChange c)) continue;
                        foreach (string k in new[] { "materialKeys", "darkDecalMaterials", "uvScroll" })
                            if (!mem.Any(x => x.Key == k)) throw new InvalidOperationException("material re-export: model " + id + " has no " + k + " in the live manifest");
                        // colour layers are newer than the live export may be (0.6.3): written after the last field then
                        if (c.Layers && !mem.Any(x => x.Key == "colorLayers"))
                        {
                            int end = mem[mem.Count - 1].Value.Value, ind = Json.IndentAt(text, mem[0].Value.Key);
                            edits.Add(Edit(new KeyValuePair<int, int>(end, end), ",\n" + new string(' ', ind) + "\"colorLayers\": " + Json.Write(Get(c.SideEntry, "colorLayers"), ind)));
                        }
                        foreach (var x in mem)
                            if ((x.Key == "materialKeys" && c.Keys) || (x.Key == "darkDecalMaterials" && c.Dark) || (x.Key == "uvScroll" && c.Scroll) || (x.Key == "looks" && c.Looks) || (x.Key == "colorLayers" && c.Layers))
                                edits.Add(Edit(x.Value, Json.Write(Get(c.SideEntry, x.Key), Json.IndentAt(text, x.Value.Key))));
                    }
                else if (top.Key == "sharedMaterials" && p.SharedChanged)
                    edits.Add(Edit(top.Value, Json.Write(Get(p.LiveMan, "sharedMaterials"), Json.IndentAt(text, top.Value.Key))));
            }
            return Json.Splice(text, edits);
        }

        /// The live shader_facts.json text with the new and changed entries spliced into its facts object.
        static string SpliceFacts(Plan p, string text)
        {
            var edits = new List<KeyValuePair<KeyValuePair<int, int>, string>>();
            foreach (var top in Json.Members(text, 0))
            {
                if (top.Key != "facts") continue;
                var mem = Json.Members(text, top.Value.Key);
                if (mem.Count == 0) { edits.Add(Edit(top.Value, Json.Write(p.LiveFacts["facts"], Json.IndentAt(text, top.Value.Key)))); break; }
                int ind = Json.IndentAt(text, mem[0].Value.Key);
                var have = new HashSet<string>(mem.Select(x => x.Key), StringComparer.Ordinal);
                foreach (var x in mem)
                    if (p.FactEdits.TryGetValue(x.Key, out object v)) edits.Add(Edit(x.Value, Json.Write(v, ind)));
                var sb = new StringBuilder();
                foreach (KeyValuePair<string, object> kv in p.FactEdits.Where(kv => !have.Contains(kv.Key)))
                    sb.Append(",\n").Append(' ', ind).Append(Json.Write(kv.Key)).Append(": ").Append(Json.Write(kv.Value, ind));
                int end = mem[mem.Count - 1].Value.Value;
                if (sb.Length > 0) edits.Add(Edit(new KeyValuePair<int, int>(end, end), sb.ToString()));
            }
            return Json.Splice(text, edits);
        }

        static void Note(Plan p, string what, ImportSummary s)
        {
            p.Lines.Add(what + ": " + s.errors.Count + " error(s), " + s.warnings.Count(w => !string.IsNullOrEmpty(w)) + " warning line(s), " + s.seconds.ToString("F1", CultureInfo.InvariantCulture) + " s");
            foreach (string e in s.errors) p.Problems.Add(what + ": " + e);
        }

        static string StageNote(Plan p)
        {
            object t;
            return p.SideMan != null && p.SideMan.TryGetValue("target", out t) && t is string ts ? "the side export's target is " + ts : "no target recorded";
        }

        static string Shared(Plan p, string stem) { return Rel(p, p.Live) + "/Materials/Shared/" + stem + ".mat"; }

        static string Rel(Plan p, string abs)
        {
            string a = abs.Replace('\\', '/');
            return a.StartsWith(p.Project + "/", StringComparison.OrdinalIgnoreCase) ? a.Substring(p.Project.Length + 1) : a;
        }

        static string Full(string path)
        {
            return Path.GetFullPath(path).Replace('\\', '/').TrimEnd('/');
        }

        static Plan MakePlan(string liveRoot, string sideRoot)
        {
            var p = new Plan { Project = Full(Path.GetDirectoryName(Application.dataPath)) };
            p.Live = Full(Path.IsPathRooted(liveRoot) ? liveRoot : p.Project + "/" + liveRoot);
            p.Side = Full(sideRoot);
            p.Lines.Add("live: " + p.Live);
            p.Lines.Add("side: " + p.Side);
            if (!p.Live.StartsWith(p.Project + "/Assets/", StringComparison.OrdinalIgnoreCase)) { p.Problems.Add("the live folder is not under this project's Assets"); return p; }
            if (!File.Exists(p.Live + "/manifest.json")) { p.Problems.Add("no manifest.json in the live folder"); return p; }
            if (!File.Exists(p.Side + "/materials_manifest.json")) { p.Problems.Add("no materials_manifest.json in the side folder (not a --materials-only export)"); return p; }
            p.LiveMan = (Dictionary<string, object>)MiniJson.Parse(File.ReadAllText(p.Live + "/manifest.json"));
            p.SideMan = (Dictionary<string, object>)MiniJson.Parse(File.ReadAllText(p.Side + "/materials_manifest.json"));
            if (Str(p.SideMan, "format") != "castlemist-world-materials") { p.Problems.Add("the side manifest's format is " + Str(p.SideMan, "format")); return p; }
            long liveMap = (long)Num(Obj(p.LiveMan, "map"), "fileId"), sideMap = (long)Num(Obj(p.SideMan, "map"), "fileId");
            p.MapFileId = liveMap;
            if (liveMap != sideMap) { p.Problems.Add("map " + sideMap + " re-exported, the live folder is map " + liveMap); return p; }
            WorldManifest liveM = WorldManifest.Parse(File.ReadAllText(p.Live + "/manifest.json"));

            // models
            var liveModels = new Dictionary<string, Dictionary<string, object>>();
            foreach (object o in Arr(p.LiveMan, "models")) if (o is Dictionary<string, object> d) liveModels[AssetId(d)] = d;
            int same = 0, formatOnly = 0;
            foreach (object o in Arr(p.SideMan, "models"))
            {
                var sm = (Dictionary<string, object>)o;
                string id = AssetId(sm);
                if (!liveModels.TryGetValue(id, out Dictionary<string, object> lm)) { p.Problems.Add("model " + id + " is not in the live manifest"); continue; }
                string lrel = Str(lm, "materials"), srel = Str(sm, "materials");
                if (lrel == null || srel == null) continue;
                var c = new ModelChange { FileId = (long)Num(sm, "fileId"), Id = id, LiveRel = lrel, SideRel = srel, SideEntry = sm };
                string a = File.Exists(p.Live + "/" + lrel) ? File.ReadAllText(p.Live + "/" + lrel).Replace("\r\n", "\n") : null;
                string b = File.ReadAllText(p.Side + "/" + srel).Replace("\r\n", "\n");
                if (a != b)
                {
                    if (a != null && Json.DeepEqual(MiniJson.Parse(a), MiniJson.Parse(b))) ++formatOnly;
                    else c.Materials = true;
                }
                c.Keys = !Json.Covers(Get(lm, "materialKeys"), Get(sm, "materialKeys"));
                c.Dark = !Json.Covers(Get(lm, "darkDecalMaterials"), Get(sm, "darkDecalMaterials"));
                c.Scroll = !Json.Covers(Get(lm, "uvScroll"), Get(sm, "uvScroll"));
                // instances[].look counts on them: the same number, in the same order
                List<object> ll = Get(lm, "looks") as List<object>, sl = Get(sm, "looks") as List<object>;
                if ((ll != null ? ll.Count : 0) != (sl != null ? sl.Count : 0))
                {
                    p.Problems.Add("model " + id + ": " + (sl != null ? sl.Count : 0) + " look(s) in the side folder, " + (ll != null ? ll.Count : 0) + " in the live one: export the map again");
                    continue;
                }
                c.Looks = ll != null && !Json.DeepEqual(ll, sl);
                List<object> sc = Get(sm, "colorLayers") as List<object>;
                c.Layers = sc != null && !Json.DeepEqual(Get(lm, "colorLayers"), sc);
                if (c.Materials || c.Keys || c.Dark || c.Scroll || c.Looks || c.Layers) p.Changes.Add(c); else ++same;
            }
            p.Lines.Add("models: " + p.Changes.Count + " changed, " + same + " unchanged" + (formatOnly > 0 ? " (" + formatOnly + " differ in formatting only)" : ""));
            foreach (ModelChange c in p.Changes)
                p.Lines.Add("  " + c.Id + ":" + (c.Materials ? " materials.json" : "") + (c.Keys ? " keys" : "") + (c.Dark ? " darkDecal" : "") + (c.Scroll ? " uvScroll" : "") + (c.Looks ? " looks" : "") + (c.Layers ? " colour layers" : ""));

            // textures the changed materials name
            var tex = new HashSet<string>(StringComparer.Ordinal);
            foreach (ModelChange c in p.Changes.Where(c => c.Materials))
            {
                string dir = Path.GetDirectoryName(c.SideRel).Replace('\\', '/');
                foreach (Match mt in FileRe.Matches(File.ReadAllText(p.Side + "/" + c.SideRel)))
                {
                    string rel = Full(p.Side + "/" + dir + "/" + mt.Groups[1].Value).Substring(p.Side.Length + 1);
                    if (!tex.Add(rel)) continue;
                    if (!File.Exists(p.Side + "/" + rel)) { p.Problems.Add("texture " + rel + " is named by the side materials but not in the side folder"); continue; }
                    if (!File.Exists(p.Live + "/" + rel)) p.CopyTextures.Add(rel);
                    else if (!SameBytes(p.Side + "/" + rel, p.Live + "/" + rel)) p.KeptTextures.Add(rel);
                }
            }
            // and the ones their colour layers name (textures/<fileId>.png; a missing one is the importer's warning)
            foreach (ModelChange c in p.Changes.Where(c => c.Layers))
                foreach (Match mt in Regex.Matches(Json.Write(Get(c.SideEntry, "colorLayers")), "\"texture\"\\s*:\\s*(\\d+)"))
                {
                    string rel = "textures/" + mt.Groups[1].Value + ".png";
                    if (!tex.Add(rel) || !File.Exists(p.Side + "/" + rel)) continue;
                    if (!File.Exists(p.Live + "/" + rel)) p.CopyTextures.Add(rel);
                    else if (!SameBytes(p.Side + "/" + rel, p.Live + "/" + rel)) p.KeptTextures.Add(rel);
                }
            p.Lines.Add("textures: " + tex.Count + " named, " + p.CopyTextures.Count + " to copy, " + p.KeptTextures.Count + " differ (live copy kept)");
            foreach (string t in p.KeptTextures.Take(20)) p.Lines.Add("  kept " + t);

            // shader facts: union, the side wins (refs are content hashes, so a shared ref is the same facts)
            if (File.Exists(p.Side + "/shader_facts.json"))
            {
                p.SideFacts = (Dictionary<string, object>)MiniJson.Parse(File.ReadAllText(p.Side + "/shader_facts.json"));
                p.LiveFacts = File.Exists(p.Live + "/shader_facts.json")
                    ? (Dictionary<string, object>)MiniJson.Parse(File.ReadAllText(p.Live + "/shader_facts.json"))
                    : new Dictionary<string, object> { { "format", Get(p.SideFacts, "format") }, { "version", Get(p.SideFacts, "version") }, { "facts", new Dictionary<string, object>() } };
                var lf = (Dictionary<string, object>)p.LiveFacts["facts"];
                foreach (KeyValuePair<string, object> kv in (Dictionary<string, object>)p.SideFacts["facts"])
                    if (!lf.TryGetValue(kv.Key, out object have) || !Json.DeepEqual(have, kv.Value)) { lf[kv.Key] = kv.Value; p.FactEdits[kv.Key] = kv.Value; ++p.NewFacts; }
                // a sorted table, as the exporter writes it
                p.LiveFacts["facts"] = lf.OrderBy(kv => kv.Key, StringComparer.Ordinal).ToDictionary(kv => kv.Key, kv => kv.Value);
                p.Lines.Add("shader facts: " + p.NewFacts + " entr(ies) added to the live table");
            }

            // manifest merge (in memory)
            foreach (ModelChange c in p.Changes.Where(c => c.Keys || c.Dark || c.Scroll || c.Looks || c.Layers))
            {
                Dictionary<string, object> lm = liveModels[c.Id];
                if (c.Keys) lm["materialKeys"] = Get(c.SideEntry, "materialKeys");
                if (c.Dark) lm["darkDecalMaterials"] = Get(c.SideEntry, "darkDecalMaterials");
                if (c.Scroll) lm["uvScroll"] = Get(c.SideEntry, "uvScroll");
                if (c.Looks) lm["looks"] = Get(c.SideEntry, "looks");
                if (c.Layers) lm["colorLayers"] = Get(c.SideEntry, "colorLayers");
                p.ManifestChanges = true;
            }
            if (p.SideMan.TryGetValue("sharedMaterials", out object ssm) && !Json.DeepEqual(Get(p.LiveMan, "sharedMaterials"), ssm))
            {
                p.LiveMan["sharedMaterials"] = ssm;
                p.ManifestChanges = p.SharedChanged = true;
            }
            p.Lines.Add("manifest: " + (p.ManifestChanges ? "model keys / sharedMaterials merged" : "unchanged"));
            p.NewManifest = WorldManifest.Parse(Json.Write(p.LiveMan));

            PlanStems(p, liveM);
            return p;
        }

        /// The .mat plan: each changed model's slots, old variant stem -> new variant stem.
        static void PlanStems(Plan p, WorldManifest liveM)
        {
            Dictionary<string, string> oldStems = WorldImporter.SharedMaterialStems(p.Live, liveM);
            var changed = new HashSet<string>(p.Changes.Where(c => c.Materials).Select(c => c.Id));
            var sideRel = p.Changes.ToDictionary(c => c.Id, c => c.SideRel);
            Dictionary<string, string> newStems = WorldImporter.SharedMaterialStems(p.NewManifest,
                e => changed.Contains(e.AssetId) ? p.Side + "/" + sideRel[e.AssetId] : p.Live + "/" + e.Materials.Replace('\\', '/'));
            var oldUsed = new HashSet<string>(oldStems.Values, StringComparer.Ordinal);
            var newUsed = new HashSet<string>(newStems.Values, StringComparer.Ordinal);
            var pairs = new List<KeyValuePair<long, KeyValuePair<string, string>>>();
            foreach (ModelChange c in p.Changes)
            {
                WorldManifest.ModelEntry le = liveM.Models.FirstOrDefault(e => e.AssetId == c.Id);
                WorldManifest.ModelEntry ne = p.NewManifest.Models.FirstOrDefault(e => e.AssetId == c.Id);
                if (le == null || ne == null) continue;
                Dictionary<string, string> before = Slots(p.Live + "/" + c.LiveRel, liveM, le, oldStems);
                Dictionary<string, string> after = Slots(c.Materials ? p.Side + "/" + c.SideRel : p.Live + "/" + c.LiveRel, p.NewManifest, ne, newStems);
                foreach (KeyValuePair<string, string> kv in after)
                {
                    before.TryGetValue(kv.Key, out string old);
                    pairs.Add(new KeyValuePair<long, KeyValuePair<string, string>>(c.FileId, new KeyValuePair<string, string>(old, kv.Value)));
                }
            }
            // a move: one old stem to one new stem, the old one named by no variant any more, the new one not on disk yet
            var targets = pairs.Where(x => x.Value.Key != null && x.Value.Key != x.Value.Value).GroupBy(x => x.Value.Key)
                               .ToDictionary(g => g.Key, g => g.Select(x => x.Value.Value).Distinct().ToList());
            var claimed = new Dictionary<string, int>(StringComparer.Ordinal);
            foreach (var t in targets) foreach (string n in t.Value) { claimed.TryGetValue(n, out int k); claimed[n] = k + 1; }
            foreach (var t in targets)
                if (t.Value.Count == 1 && !newUsed.Contains(t.Key) && !oldUsed.Contains(t.Value[0]) && claimed[t.Value[0]] == 1 &&
                    File.Exists(Shared(p, t.Key)))
                    p.Moves[t.Key] = t.Value[0];
            foreach (var x in pairs)
            {
                string old = x.Value.Key, nu = x.Value.Value;
                p.Rebuilt.Add(nu);
                bool stable = old == nu || (old != null && p.Moves.TryGetValue(old, out string to) && to == nu);
                if (!stable) p.Remap.Add(x.Key);
            }
            foreach (string s in oldUsed) if (!newUsed.Contains(s) && !p.Moves.ContainsKey(s)) p.Deleted.Add(s);
            p.Lines.Add(".mat plan: " + p.Rebuilt.Count + " rebuilt, " + p.Moves.Count + " renamed in place (GUID kept), " + p.Deleted.Count +
                        " deleted (no variant names them), " + p.Remap.Count + " model(s) remapped (FBX remap + prefab)");
            foreach (var mv in p.Moves) p.Lines.Add("  rename " + mv.Key + " -> " + mv.Value);
            foreach (long id in p.Remap) p.Lines.Add("  remap model " + id);
            foreach (string s in p.Deleted) p.Lines.Add("  delete " + s);
            Dependents(p);
        }

        /// FBX material name -> stem for one model's materials.json.
        static Dictionary<string, string> Slots(string path, WorldManifest m, WorldManifest.ModelEntry e, Dictionary<string, string> stems)
        {
            var r = new Dictionary<string, string>(StringComparer.Ordinal);
            if (!File.Exists(path)) return r;
            MaterialsFile f = MaterialsFile.Parse(File.ReadAllText(path), path);
            foreach (MaterialsFile.MaterialEntry me in f.Materials)
            {
                if (!me.UsedByMeshes || me.Key == null) continue;
                bool dark = m.DarkDecalRule && e.DarkDecalMaterials.Contains(me.Name);
                WorldManifest.UvScroll sc = e.UvScroll.FirstOrDefault(u => u.Material == me.Name);
                if (stems.TryGetValue(WorldImporter.SharedMaterialVariant(me.Key, dark, sc), out string stem) && !r.ContainsKey(me.Name)) r[me.Name] = stem;
            }
            return r;
        }

        /// Assets in the live folder, other than the remapped models' own prefabs, that reference a .mat about to be deleted
        /// (merged cells, proxies, scenes): they would draw a missing material. The terrain project's transferred copies are not
        /// searched here.
        static void Dependents(Plan p)
        {
            if (p.Deleted.Count == 0) return;
            var guids = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (string s in p.Deleted)
            {
                string g = AssetDatabase.AssetPathToGUID(Shared(p, s));
                if (!string.IsNullOrEmpty(g)) guids[g] = s;
            }
            if (guids.Count == 0) return;
            var own = new HashSet<string>(p.NewManifest.Models.Where(e => p.Remap.Contains(e.FileId)).Select(e => p.Live + "/Prefabs/" + e.AssetId + ".prefab"), StringComparer.OrdinalIgnoreCase);
            foreach (string f in Directory.EnumerateFiles(p.Live, "*.*", SearchOption.AllDirectories))
            {
                string ext = Path.GetExtension(f).ToLowerInvariant();
                if (ext != ".prefab" && ext != ".unity" && ext != ".asset" && ext != ".meta") continue;
                string ff = f.Replace('\\', '/');
                if (own.Contains(ff) || (ext == ".meta" && ff.EndsWith(".fbx.meta", StringComparison.OrdinalIgnoreCase))) continue;
                if (new FileInfo(f).Length > 512L << 20) { p.Dependents.Add(Rel(p, ff) + ": over 512 MB, not searched"); continue; }
                string text = File.ReadAllText(f);
                foreach (KeyValuePair<string, string> g in guids)
                    if (text.Contains(g.Key)) p.Dependents.Add(Rel(p, ff) + " draws " + g.Value + ".mat (to be deleted)");
            }
            p.Lines.Add("other users of deleted .mat files: " + p.Dependents.Count);
            foreach (string d in p.Dependents.Take(40)) p.Lines.Add("  " + d);
        }

        static void Backup(Plan p, string dir)
        {
            var done = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            void Copy(string abs)
            {
                if (!File.Exists(abs) || !done.Add(abs)) return;   // once each
                string rel = abs.Substring(p.Live.Length + 1);
                SafeFiles.BackupCopy(abs, dir + "/" + rel);   // never over an earlier backup
            }
            Copy(p.Live + "/manifest.json");
            Copy(p.Live + "/shader_facts.json");
            foreach (ModelChange c in p.Changes) Copy(p.Live + "/" + c.LiveRel);
            foreach (string s in p.Rebuilt.Concat(p.Moves.Keys).Concat(p.Deleted).Distinct())
            {
                Copy(p.Live + "/Materials/Shared/" + s + ".mat");
                Copy(p.Live + "/Materials/Shared/" + s + ".mat.meta");
            }
            foreach (string id in p.NewManifest.Models.Where(e => p.Remap.Contains(e.FileId)).Select(e => e.AssetId))
            {
                Copy(p.Live + "/Prefabs/" + id + ".prefab");
                Copy(p.Live + "/Prefabs/" + id + ".prefab.meta");
                Copy(p.Live + "/models/" + id + "/" + id + ".fbx.meta");
            }
        }

        /// "<lines before> -> <lines after> lines, <n> outside the common head and tail".
        static string ChangedLines(string a, string b)
        {
            string[] x = a.Split('\n'), y = b.Split('\n');
            int head = 0, tail = 0;
            while (head < x.Length && head < y.Length && x[head] == y[head]) ++head;
            while (tail < x.Length - head && tail < y.Length - head && x[x.Length - 1 - tail] == y[y.Length - 1 - tail]) ++tail;
            return x.Length + " -> " + y.Length + " lines, " + (x.Length - head - tail) + " replaced by " + (y.Length - head - tail) + " between the first and last change";
        }

        static bool SameBytes(string a, string b)
        {
            var fa = new FileInfo(a); var fb = new FileInfo(b);
            if (fa.Length != fb.Length) return false;
            byte[] x = File.ReadAllBytes(a), y = File.ReadAllBytes(b);
            for (int i = 0; i < x.Length; ++i) if (x[i] != y[i]) return false;
            return true;
        }

        static string Summary(Plan p)
        {
            return p.Changes.Count + " model(s) changed, " + p.CopyTextures.Count + " texture(s) to copy, " + p.Moves.Count + " .mat renamed, " +
                   p.Remap.Count + " remapped, " + p.Deleted.Count + " deleted, " + p.Dependents.Count + " other user(s), " + p.Problems.Count + " problem(s)";
        }

        static string Text(Plan p, string what)
        {
            var sb = new StringBuilder();
            sb.Append("castlemist material re-export: ").Append(what).Append('\n');
            foreach (string l in p.Lines) sb.Append(l).Append('\n');
            if (p.Problems.Count > 0) { sb.Append("PROBLEMS:\n"); foreach (string l in p.Problems) sb.Append("  ").Append(l).Append('\n'); }
            return sb.ToString();
        }

        /// A models[] entry's WorldManifest.ModelEntry.AssetId.
        static string AssetId(Dictionary<string, object> d) { return new WorldManifest.ModelEntry { FileId = (long)Num(d, "fileId"), Permutation = string.IsNullOrEmpty(Str(d, "permutation")) ? null : Str(d, "permutation") }.AssetId; }
        static object Get(Dictionary<string, object> d, string k) { return d != null && d.TryGetValue(k, out object v) ? v : null; }
        static string Str(Dictionary<string, object> d, string k) { return Get(d, k) as string; }
        static double Num(Dictionary<string, object> d, string k) { return Get(d, k) is double x ? x : 0; }
        static Dictionary<string, object> Obj(Dictionary<string, object> d, string k) { return Get(d, k) as Dictionary<string, object>; }
        static List<object> Arr(Dictionary<string, object> d, string k) { return Get(d, k) as List<object> ?? new List<object>(); }

        [MenuItem("Castlemist/Material Re-export: Dry Run...")]
        static void DryRunMenu() { Pick(false); }

        [MenuItem("Castlemist/Material Re-export: Apply...")]
        static void ApplyMenu() { Pick(true); }

        static void Pick(bool apply)
        {
            string live = EditorUtility.OpenFolderPanel("Live export folder (in this project)", Application.dataPath + "/Castlemist_Exports", "");
            if (string.IsNullOrEmpty(live)) return;
            string side = EditorUtility.OpenFolderPanel("Side folder (--materials-only export)", "", "");
            if (string.IsNullOrEmpty(side)) return;
            string text = apply ? Apply(live, side) : DryRun(live, side);
            Debug.Log(text);
        }

        /// A JSON writer for MiniJson's values (dictionaries keep their order), two-space indent like the exporter's dump(2).
        /// Numbers: integral values as integers, others round-trip ("R"); a written file reads back value-equal.
        public static class Json
        {
            public static string Write(object v, int indent = 0)
            {
                var sb = new StringBuilder(1 << 16);
                W(sb, v, indent);
                return sb.ToString();
            }

            // --- splicing: replace values inside a JSON text, leaving every other byte as it was (2026-11-20: a whole
            // rewrite of Lowland Shore's manifest respelled 288,600 of its 1,086,076 lines: 5.002048015594482 ->
            // 5.0020480155944824, 0.0 -> 0) ---

            static int Ws(string s, int i) { while (i < s.Length && char.IsWhiteSpace(s[i])) ++i; return i; }

            static int SkipString(string s, int i)
            {
                for (++i; s[i] != '"'; ++i) if (s[i] == '\\') ++i;
                return i + 1;
            }

            /// The end (exclusive) of the value starting at @p i.
            public static int SkipValue(string s, int i)
            {
                i = Ws(s, i);
                char c = s[i];
                if (c == '"') return SkipString(s, i);
                if (c == '{' || c == '[')
                {
                    int depth = 0;
                    while (true)
                    {
                        c = s[i];
                        if (c == '"') { i = SkipString(s, i); continue; }
                        if (c == '{' || c == '[') ++depth;
                        else if ((c == '}' || c == ']') && --depth == 0) return i + 1;
                        ++i;
                    }
                }
                while (i < s.Length && ",}] \n\r\t".IndexOf(s[i]) < 0) ++i;
                return i;
            }

            /// The members of the object starting at @p i: key, value start, value end.
            public static List<KeyValuePair<string, KeyValuePair<int, int>>> Members(string s, int i)
            {
                var r = new List<KeyValuePair<string, KeyValuePair<int, int>>>();
                i = Ws(s, i);
                if (s[i] != '{') throw new FormatException("Json.Members: no object at " + i);
                ++i;
                while (true)
                {
                    i = Ws(s, i);
                    if (s[i] == '}') return r;
                    int ks = i;
                    i = SkipString(s, i);
                    string key = (string)MiniJson.Parse(s.Substring(ks, i - ks));
                    i = Ws(s, i);
                    if (s[i] != ':') throw new FormatException("Json.Members: no ':' at " + i);
                    i = Ws(s, i + 1);
                    int vs = i;
                    i = SkipValue(s, i);
                    r.Add(new KeyValuePair<string, KeyValuePair<int, int>>(key, new KeyValuePair<int, int>(vs, i)));
                    i = Ws(s, i);
                    if (s[i] == ',') ++i;
                }
            }

            /// The elements of the array starting at @p i: start, end.
            public static List<KeyValuePair<int, int>> Elements(string s, int i)
            {
                var r = new List<KeyValuePair<int, int>>();
                i = Ws(s, i);
                if (s[i] != '[') throw new FormatException("Json.Elements: no array at " + i);
                ++i;
                while (true)
                {
                    i = Ws(s, i);
                    if (s[i] == ']') return r;
                    int vs = i;
                    i = SkipValue(s, i);
                    r.Add(new KeyValuePair<int, int>(vs, i));
                    i = Ws(s, i);
                    if (s[i] == ',') ++i;
                }
            }

            /// The indentation (spaces) of the line holding @p i.
            public static int IndentAt(string s, int i)
            {
                int ls = s.LastIndexOf('\n', Math.Max(0, i - 1)) + 1, n = 0;
                while (ls + n < s.Length && s[ls + n] == ' ') ++n;
                return n;
            }

            /// Applies (start, end, text) replacements, latest first.
            public static string Splice(string s, List<KeyValuePair<KeyValuePair<int, int>, string>> edits)
            {
                var sb = new StringBuilder(s);
                foreach (var e in edits.OrderByDescending(e => e.Key.Key))
                {
                    sb.Remove(e.Key.Key, e.Key.Value - e.Key.Key);
                    sb.Insert(e.Key.Key, e.Value);
                }
                return sb.ToString();
            }

            static void W(StringBuilder sb, object v, int ind)
            {
                switch (v)
                {
                    case null: sb.Append("null"); return;
                    case bool b: sb.Append(b ? "true" : "false"); return;
                    case double d:
                        if (Math.Abs(d) < 9e15 && d == Math.Floor(d)) sb.Append(((long)d).ToString(CultureInfo.InvariantCulture));
                        else sb.Append(d.ToString("R", CultureInfo.InvariantCulture));
                        return;
                    case string s: Str(sb, s); return;
                    case List<object> l:
                        if (l.Count == 0) { sb.Append("[]"); return; }
                        sb.Append("[\n");
                        for (int i = 0; i < l.Count; ++i)
                        {
                            sb.Append(' ', ind + 2);
                            W(sb, l[i], ind + 2);
                            sb.Append(i + 1 < l.Count ? ",\n" : "\n");
                        }
                        sb.Append(' ', ind).Append(']');
                        return;
                    case Dictionary<string, object> o:
                        if (o.Count == 0) { sb.Append("{}"); return; }
                        sb.Append("{\n");
                        int k = 0;
                        foreach (KeyValuePair<string, object> kv in o)
                        {
                            sb.Append(' ', ind + 2);
                            Str(sb, kv.Key);
                            sb.Append(": ");
                            W(sb, kv.Value, ind + 2);
                            sb.Append(++k < o.Count ? ",\n" : "\n");
                        }
                        sb.Append(' ', ind).Append('}');
                        return;
                    default: throw new FormatException("Json.Write: " + v.GetType().Name);
                }
            }

            static void Str(StringBuilder sb, string s)
            {
                sb.Append('"');
                foreach (char c in s)
                {
                    switch (c)
                    {
                        case '"': sb.Append("\\\""); break;
                        case '\\': sb.Append("\\\\"); break;
                        case '\n': sb.Append("\\n"); break;
                        case '\r': sb.Append("\\r"); break;
                        case '\t': sb.Append("\\t"); break;
                        case '\b': sb.Append("\\b"); break;
                        case '\f': sb.Append("\\f"); break;
                        default:
                            if (c < 0x20) sb.Append("\\u").Append(((int)c).ToString("x4", CultureInfo.InvariantCulture));
                            else sb.Append(c);
                            break;
                    }
                }
                sb.Append('"');
            }

            /// Every value @p side has, @p live has too (live may carry more keys: the full export's uvScroll "unit" label,
            /// which the materials-only export does not write).
            public static bool Covers(object live, object side)
            {
                if (live is Dictionary<string, object> d && side is Dictionary<string, object> e)
                {
                    foreach (KeyValuePair<string, object> kv in e)
                        if (!d.TryGetValue(kv.Key, out object o) || !Covers(o, kv.Value)) return false;
                    return true;
                }
                if (live is List<object> l && side is List<object> m)
                {
                    if (l.Count != m.Count) return false;
                    for (int i = 0; i < l.Count; ++i) if (!Covers(l[i], m[i])) return false;
                    return true;
                }
                return DeepEqual(live, side);
            }

            /// Value equality; numbers within 1e-12 relative (Mono's double.Parse is not always correctly rounded: two
            /// spellings of one float, 0.436126291751862 in two exports, parsed one ulp apart, 2026-11-20).
            public static bool DeepEqual(object a, object b)
            {
                if (a == null || b == null) return a == null && b == null;
                if (a is double x && b is double y) return x.Equals(y) || Math.Abs(x - y) <= 1e-12 * Math.Max(Math.Abs(x), Math.Abs(y));
                if (a is string s && b is string t) return string.Equals(s, t, StringComparison.Ordinal);
                if (a is bool p && b is bool q) return p == q;
                if (a is List<object> l && b is List<object> m)
                {
                    if (l.Count != m.Count) return false;
                    for (int i = 0; i < l.Count; ++i) if (!DeepEqual(l[i], m[i])) return false;
                    return true;
                }
                if (a is Dictionary<string, object> d && b is Dictionary<string, object> e)
                {
                    if (d.Count != e.Count) return false;
                    foreach (KeyValuePair<string, object> kv in d)
                        if (!e.TryGetValue(kv.Key, out object o) || !DeepEqual(kv.Value, o)) return false;
                    return true;
                }
                return false;
            }
        }
    }
}
