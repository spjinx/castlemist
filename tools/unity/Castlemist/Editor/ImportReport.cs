// castlemist: the import coverage report (exhaustive-importer WP03, 2026-11-19). Every import, layer
// import and refresh writes <ProjectRoot>/CastlemistReports/<mapFileId>/latest.json and latest.md (outside
// Assets; the previous run is kept as previous.json) with:
//   - one row per step: ok / failed (its exception) / skipped (why), seconds, warnings and errors it added;
//   - the summary counters and the PLAN line;
//   - the warnings bucketed by their prefix (so 300 lines of one kind read as one row);
//   - named sections other systems add rows to (ImportReport.Section), e.g. materials still on the
//     exporter's 'default' profile;
//   - the difference against the previous run of the same map (steps whose status changed, counters).
// A step that throws no longer ends the import silently: non-core steps are caught and reported as
// failed and the import goes on; the core steps (fbxSettings, materials, modelImport, prefabs, scene)
// still stop it, but the report is written either way.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using UnityEngine;

namespace Castlemist
{
    public sealed class ImportReport
    {
        public sealed class StepRow
        {
            public string Name, Status = "ok", Error;
            public double Seconds;
            public int Warnings, Errors;
        }

        public readonly List<StepRow> Steps = new List<StepRow>();
        public readonly SortedDictionary<string, List<string>> Sections = new SortedDictionary<string, List<string>>(StringComparer.Ordinal);
        public string Kind = "import", ShaderMode = "", Root = "";
        public long MapFileId;
        /// The manifest's paths (WorldManifest.AllPaths); when set, Write lists the ones nothing read.
        public HashSet<string> ManifestPaths;

        // Manifest data read outside WorldManifest (raw MiniJson readers) or kept for provenance only
        // (ManifestConsumers in the exhaustive-importer plan, WP02/WP03). Prefix match.
        static readonly string[] ReadElsewhere = {
            "manifest.environment", "manifest.warnings",   // Environment/Clouds/DayNight/SkyCards read the block raw; warnings: bucketed
            "manifest.frame", "manifest.frameProbe.expect", "manifest.light.sun.blenderDirection",
            "manifest.counts", "manifest.castlemist", "manifest.version", "manifest.format",
        };
        static readonly Regex Provenance = new Regex(@"^manifest\.settings\.[^.]+\.(source|status)$");

        /// The topmost manifest paths nothing read (neither them nor anything below them), outside ReadElsewhere.
        public List<string> UnreadManifestPaths()
        {
            var res = new List<string>();
            if (ManifestPaths == null || JObj.Touched == null) return res;
            var touched = JObj.Touched;
            var readPrefix = new HashSet<string>(StringComparer.Ordinal);
            foreach (string t in touched)
            {
                readPrefix.Add(t);
                for (int i = t.Length - 1; i > 0; --i)
                    if (t[i] == '.' || (t[i] == '[' && i + 1 < t.Length && t[i + 1] == ']')) readPrefix.Add(t.Substring(0, i));
            }
            foreach (string p in ManifestPaths.OrderBy(x => x, StringComparer.Ordinal))
            {
                if (readPrefix.Contains(p)) continue;
                if (ReadElsewhere.Any(e => p == e || p.StartsWith(e + ".", StringComparison.Ordinal) || p.StartsWith(e + "[]", StringComparison.Ordinal))) continue;
                if (Provenance.IsMatch(p)) continue;
                // Only the topmost: skip a path whose parent is itself unread.
                string parent = p.Substring(0, p.LastIndexOf('.'));
                if (parent.EndsWith("[]")) parent = parent.Substring(0, parent.Length - 2);
                if (parent != "manifest" && !readPrefix.Contains(parent)) continue;
                res.Add(p);
            }
            return res;
        }

        public static readonly HashSet<string> CoreSteps = new HashSet<string> { "fbxSettings", "materials", "modelImport", "prefabs", "scene" };

        public List<string> Section(string name)
        {
            if (!Sections.TryGetValue(name, out List<string> l)) Sections[name] = l = new List<string>();
            return l;
        }

        public static string ReportDir(long mapFileId)
        {
            string project = Path.GetDirectoryName(Application.dataPath).Replace('\\', '/');
            return project + "/CastlemistReports/" + mapFileId;
        }

        /// The warnings bucketed by what they say once numbers, paths and names are blanked.
        public static List<KeyValuePair<string, int>> Buckets(IEnumerable<string> lines)
        {
            var b = new Dictionary<string, int>(StringComparer.Ordinal);
            foreach (string w in lines)
            {
                string k = w ?? "";
                int colon = k.IndexOf(": ", StringComparison.Ordinal);
                // "<model>/<material>: text" and "<tag>: text" keep the text only.
                if (colon > 0 && colon < 80 && !k.Substring(0, colon).Contains(" ")) k = k.Substring(colon + 2);
                k = Regex.Replace(k, @"Assets/[^\s,;:)]+", "<path>");
                k = Regex.Replace(k, @"-?\d+(\.\d+)?", "#");
                if (k.Length > 160) k = k.Substring(0, 160);
                b[k] = b.TryGetValue(k, out int n) ? n + 1 : 1;
            }
            return b.OrderByDescending(kv => kv.Value).ThenBy(kv => kv.Key, StringComparer.Ordinal).ToList();
        }

        /// Writes latest.json / latest.md (and moves the old latest.json to previous.json). Never throws:
        /// a failure to write is logged and returned.
        public string Write(ImportSummary sum)
        {
            try
            {
                planLine = sum.PlanLine() + " " + sum.CountsLine();   // the diff compares both lines' counters
                if (ManifestPaths != null)
                {
                    List<string> unread = UnreadManifestPaths();
                    List<string> sec = Section("Manifest data the importer did not read");
                    sec.Clear();
                    sec.AddRange(unread);
                }
                string dir = ReportDir(MapFileId);
                Directory.CreateDirectory(dir);
                // G3-T2: the newest perf run per profile, with its tier (PerfBench.cs writes <dir>/perf/*.json).
                if (Directory.Exists(dir + "/perf"))
                {
                    List<string> perf = Section("Perf runs (newest per profile)");
                    perf.Clear();
                    perf.AddRange(PerfReport.RunLines(Directory.GetFiles(dir + "/perf", "*.json").Select(f => new KeyValuePair<string, string>(Path.GetFileName(f), File.ReadAllText(f)))));
                }
                string latest = dir + "/latest.json", prev = dir + "/previous.json";
                string oldJson = File.Exists(latest) ? File.ReadAllText(latest) : null;
                if (oldJson != null) File.Copy(latest, prev, true);
                string stamp = DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss", CultureInfo.InvariantCulture);
                var buckets = Buckets(sum.warnings);
                var errBuckets = Buckets(sum.errors);

                var j = new StringBuilder("{\n");
                j.Append(" \"kind\":").Append(Q(Kind)).Append(",\n \"when\":").Append(Q(stamp)).Append(",\n \"root\":").Append(Q(Root))
                 .Append(",\n \"mapFileId\":").Append(MapFileId).Append(",\n \"shader\":").Append(Q(ShaderMode))
                 .Append(",\n \"plan\":").Append(Q(sum.PlanLine())).Append(",\n \"counts\":").Append(Q(sum.CountsLine())).Append(",\n \"seconds\":").Append(F(sum.seconds))
                 .Append(",\n \"warningCount\":").Append(sum.warnings.Count).Append(",\n \"errorCount\":").Append(sum.errors.Count)
                 .Append(",\n \"steps\":[\n");
                j.Append(string.Join(",\n", Steps.Select(s => "  {\"name\":" + Q(s.Name) + ",\"status\":" + Q(s.Status) + ",\"seconds\":" + F(s.Seconds) +
                                                            ",\"warnings\":" + s.Warnings + ",\"errors\":" + s.Errors + (s.Error != null ? ",\"error\":" + Q(s.Error) : "") + "}")));
                j.Append("\n ],\n \"errors\":[").Append(string.Join(",", sum.errors.Select(Q))).Append("],\n \"warningBuckets\":[\n");
                j.Append(string.Join(",\n", buckets.Select(kv => "  {\"n\":" + kv.Value + ",\"text\":" + Q(kv.Key) + "}")));
                j.Append("\n ],\n \"sections\":{");
                j.Append(string.Join(",", Sections.Select(kv => "\n  " + Q(kv.Key) + ":[" + string.Join(",", kv.Value.Select(Q)) + "]")));
                j.Append("\n }\n}\n");
                File.WriteAllText(latest, j.ToString());

                var md = new StringBuilder();
                md.Append("# Castlemist ").Append(Kind).Append(": map ").Append(MapFileId).Append("\n\n");
                md.Append(stamp).Append(" · ").Append(Root).Append(" · shader ").Append(ShaderMode).Append(" · ")
                  .Append(sum.seconds.ToString("F0", CultureInfo.InvariantCulture)).Append(" s\n\n`").Append(sum.PlanLine()).Append("`\n\n`").Append(sum.CountsLine()).Append("`\n\n");
                md.Append("## Steps\n\n| step | status | s | warnings | errors |\n|---|---|---|---|---|\n");
                foreach (StepRow s in Steps)
                    md.Append("| ").Append(s.Name).Append(" | ").Append(s.Status).Append(s.Error != null ? ": " + Md(s.Error) : "").Append(" | ")
                      .Append(s.Seconds.ToString("F1", CultureInfo.InvariantCulture)).Append(" | ").Append(s.Warnings).Append(" | ").Append(s.Errors).Append(" |\n");
                if (oldJson != null) md.Append("\n## Since the previous run\n\n").Append(Diff(oldJson)).Append('\n');
                if (errBuckets.Count > 0)
                {
                    md.Append("\n## Errors (").Append(sum.errors.Count).Append(")\n\n");
                    foreach (var kv in errBuckets) md.Append("- ").Append(kv.Value).Append(" × ").Append(Md(kv.Key)).Append('\n');
                }
                foreach (var kv in Sections)
                {
                    md.Append("\n## ").Append(kv.Key).Append(" (").Append(kv.Value.Count).Append(")\n\n");
                    foreach (string l in kv.Value.Take(400)) md.Append("- ").Append(Md(l)).Append('\n');
                    if (kv.Value.Count > 400) md.Append("- … ").Append(kv.Value.Count - 400).Append(" more in latest.json\n");
                }
                md.Append("\n## Warnings by kind (").Append(sum.warnings.Count).Append(")\n\n");
                foreach (var kv in buckets) md.Append("- ").Append(kv.Value).Append(" × ").Append(Md(kv.Key)).Append('\n');
                File.WriteAllText(dir + "/latest.md", md.ToString());
                string line = "CASTLEMIST REPORT " + dir + "/latest.md (" + Steps.Count(s => s.Status == "failed") + " failed step(s), " +
                              sum.errors.Count + " error(s), " + buckets.Count + " warning kind(s))";
                Debug.Log(line);
                return line;
            }
            catch (Exception ex)
            {
                string line = "CASTLEMIST REPORT not written: " + ex.Message;
                Debug.LogWarning(line);
                return line;
            }
        }

        // Steps whose status changed, and the PLAN counters that changed, against the previous latest.json.
        string Diff(string oldJson)
        {
            var sb = new StringBuilder();
            var old = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (Match mm in Regex.Matches(oldJson, "\\{\"name\":\"([^\"]*)\",\"status\":\"([^\"]*)\""))
                old[mm.Groups[1].Value] = mm.Groups[2].Value;
            foreach (StepRow s in Steps)
            {
                if (!old.TryGetValue(s.Name, out string was)) sb.Append("- step ").Append(s.Name).Append(": new (").Append(s.Status).Append(")\n");
                else if (was != s.Status) sb.Append("- step ").Append(s.Name).Append(": ").Append(was).Append(" → ").Append(s.Status).Append('\n');
            }
            foreach (var kv in old)
                if (!Steps.Any(s => s.Name == kv.Key)) sb.Append("- step ").Append(kv.Key).Append(": not run this time\n");
            Match op = Regex.Match(oldJson, "\"plan\":\"([^\"]*)\"");
            Match ok = Regex.Match(oldJson, "\"kind\":\"([^\"]*)\"");
            if (op.Success)
            {
                Match oc = Regex.Match(oldJson, "\"counts\":\"([^\"]*)\"");
                var a = Counters(op.Groups[1].Value + (oc.Success ? " " + oc.Groups[1].Value : ""));
                var b = Counters(PlanOf());
                foreach (var kv in b)
                    if (a.TryGetValue(kv.Key, out string av) && av != kv.Value) sb.Append("- ").Append(kv.Key).Append(": ").Append(av).Append(" → ").Append(kv.Value).Append('\n');
            }
            if (ok.Success && ok.Groups[1].Value != Kind) sb.Append("- (previous run was a ").Append(ok.Groups[1].Value).Append(", so steps it does not run show as not run)\n");
            return sb.Length == 0 ? "- nothing changed\n" : sb.ToString();
        }

        string planLine = "";
        string PlanOf() { return planLine; }

        static Dictionary<string, string> Counters(string plan)
        {
            var d = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (Match mm in Regex.Matches(plan ?? "", @"(\w+)=(\S+)")) d[mm.Groups[1].Value] = mm.Groups[2].Value;
            return d;
        }

        static string F(double d) { return d.ToString("0.###", CultureInfo.InvariantCulture); }
        static string Md(string s) { return (s ?? "").Replace("|", "\\|").Replace("\n", " "); }

        static string Q(string s)
        {
            var sb = new StringBuilder("\"");
            foreach (char ch in s ?? "")
            {
                if (ch == '"' || ch == '\\') sb.Append('\\').Append(ch);
                else if (ch < 0x20) sb.Append("\\u").Append(((int)ch).ToString("x4"));
                else sb.Append(ch);
            }
            return sb.Append('"').ToString();
        }
    }
}
