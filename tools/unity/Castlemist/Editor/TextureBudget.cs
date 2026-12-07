// castlemist: texture / size budget of a transfer kit (2026-11-21, the Guildstone 8-12 ms port). Two parts:
//
//   Report(target, map)   read-only, from the files on disk: the source export's textures the kit carries (PNG headers
//                         and .meta text in GW2Porting), the target kit's (PNG headers and .meta text under the target
//                         project, read with System.IO only), and the kit after the profile's policy (textureBudget in
//                         Editor/TransferTargets/<target>.json), with a cost matrix per category at 256/512/1024 and
//                         normals crunched or not. Writes texture_budget_report.txt into the package folder.
//   Snippet(target, map, apply, start)
//                         fills TransferTemplates/texture_budget_template.cs.txt into the package folder: the snippet the
//                         lead runs through the bridge in the TARGET editor (report or apply, chunked: it keeps its
//                         cursor and totals in EditorPrefs and answers "partial ... run again" until "done").
//
// Crunch reduces the download / build size, not GPU memory: a crunched texture is decompressed to DXT1/DXT5 on load.
// GPU memory follows the max size and the format (DXT1 0.5 B/px, DXT5 1 B/px, +1/3 for mips). Mipmap streaming keeps only
// the mips the camera needs resident, so far stand-in atlases stay small in memory (UNPROVEN how VRChat's client sets
// the streaming budget).
//
// Build-size rates are measured: the 2026-11-19 Guildstone build report (Editor-prev.log, 1,149 SyntriKit textures,
// 73.7 MB, crunched q50 at 512): bytes per pixel, mips included: colour 0.21 (0.22 with an alpha channel), packed 0.21,
// normal 0.32. Atlases were not in that build: 0.28 (opaque) / 0.45 (cut-out) are UNPROVEN (a range of 0.21-0.45).
//
// Nothing here writes into either project. MapTransfer.Copy rewrites a changed texture's .meta from the source through
// CapMeta (caps, streaming off), so the apply snippet must run again after every Copy.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;

namespace Castlemist
{
    public static class TextureBudget
    {
        public static readonly string[] Cats = { "never", "colour", "packed", "normal", "atlasNear", "atlasFar" };
        const double MiB = 1048576.0;

        public sealed class Policy
        {
            public int[] Caps = { 0, 512, 512, 512, 512, 512 };
            public int Quality = 50, NormalQuality = 50, Batch = 60;
            public double Seconds = 12;
            public bool CrunchNormals = true, Streaming = true, AllowRaise;
            public List<string> Never = new List<string>();
            public List<KeyValuePair<string, int>> Overrides = new List<KeyValuePair<string, int>>();

            public static Policy From(TransferTarget t)
            {
                var p = new Policy();
                var tb = TransferTarget.Obj(t.Raw, "textureBudget");
                var caps = TransferTarget.Obj(tb, "caps");
                string[] keys = { null, "colour", "packed", "normal", "atlasNear", "atlasFar" };
                for (int i = 1; i < keys.Length; ++i) p.Caps[i] = (int)TransferTarget.Num(caps, keys[i], 512);
                p.Quality = (int)TransferTarget.Num(tb, "quality", 50);
                p.NormalQuality = (int)TransferTarget.Num(tb, "normalQuality", p.Quality);
                p.CrunchNormals = TransferTarget.Bool(tb, "crunchNormals", true);
                p.Streaming = TransferTarget.Bool(tb, "streaming", true);
                p.AllowRaise = TransferTarget.Bool(tb, "allowRaise", false);
                p.Batch = (int)TransferTarget.Num(tb, "batch", 60);
                p.Seconds = TransferTarget.Num(tb, "seconds", 12);
                p.Never = TransferTarget.Strs(TransferTarget.Obj(t.Raw, "textureCaps"), "never").Select(x => x.ToLowerInvariant()).ToList();
                var ov = TransferTarget.Obj(tb, "overrides");
                if (ov != null) foreach (var kv in ov) if (kv.Value is double d) p.Overrides.Add(new KeyValuePair<string, int>(kv.Key.ToLowerInvariant(), (int)d));
                return p;
            }
        }

        /// One texture as its files on disk say (PNG header + .meta text).
        public sealed class Tex
        {
            public string Path; public long Bytes; public int W, H, Max = 2048, Quality = 50, Type, Cat;
            public bool AlphaChannel, Mips = true, Crunch, Compressed = true, LowQuality = true, Stream, Srgb, Shape2D = true, Override;
        }

        static readonly Regex PlatformBlock = new Regex(@"buildTarget: (\w+)\n((?:    \w.*\n)+)");

        static int MetaInt(string meta, string key, int def)
        {
            var m = Regex.Match(meta, @"\n\s+" + key + @": (-?\d+)");
            return m.Success ? int.Parse(m.Groups[1].Value, CultureInfo.InvariantCulture) : def;
        }

        /// Reads @p file (a PNG; other formats get their size from the .meta only) and its .meta. Null when unreadable.
        public static Tex Read(string file, string logicalPath)
        {
            var t = new Tex { Path = logicalPath };
            try
            {
                var fi = new FileInfo(file);
                t.Bytes = fi.Length;
                if (file.EndsWith(".png", StringComparison.OrdinalIgnoreCase))
                {
                    var b = new byte[33];
                    using (var s = File.OpenRead(file)) if (s.Read(b, 0, 33) < 33) return null;
                    t.W = (b[16] << 24) | (b[17] << 16) | (b[18] << 8) | b[19];
                    t.H = (b[20] << 24) | (b[21] << 16) | (b[22] << 8) | b[23];
                    t.AlphaChannel = b[25] == 4 || b[25] == 6;
                }
                string mf = file + ".meta";
                if (!File.Exists(mf)) return t;
                string meta = File.ReadAllText(mf).Replace("\r\n", "\n");
                t.Type = MetaInt(meta, "textureType", 0);
                t.Shape2D = MetaInt(meta, "textureShape", 1) == 1;
                t.Srgb = MetaInt(meta, "sRGBTexture", 1) == 1;
                t.Mips = MetaInt(meta, "enableMipMap", 1) == 1;
                t.Stream = MetaInt(meta, "streamingMipmaps", 0) == 1;
                Dictionary<string, int> def = null, sa = null;
                foreach (Match m in PlatformBlock.Matches(meta))
                {
                    var d = new Dictionary<string, int>(StringComparer.Ordinal);
                    foreach (Match kv in Regex.Matches(m.Groups[2].Value, @"    (\w+): (-?\d+)")) d[kv.Groups[1].Value] = int.Parse(kv.Groups[2].Value, CultureInfo.InvariantCulture);
                    if (m.Groups[1].Value == "DefaultTexturePlatform") def = d; else if (m.Groups[1].Value == "Standalone") sa = d;
                }
                t.Override = sa != null && sa.TryGetValue("overridden", out int o) && o == 1;
                var eff = t.Override ? sa : def ?? new Dictionary<string, int>();
                t.Max = eff.TryGetValue("maxTextureSize", out int mx) ? mx : MetaInt(meta, "maxTextureSize", 2048);
                int comp = eff.TryGetValue("textureCompression", out int c) ? c : 1;
                t.Compressed = comp != 0; t.LowQuality = comp == 1;   // 0 none, 1 normal (DXT), 2 high (BC7), 3 low
                t.Crunch = eff.TryGetValue("crunchedCompression", out int cr) && cr == 1;
                t.Quality = eff.TryGetValue("compressionQuality", out int q) ? q : 50;
            }
            catch (IOException) { return null; }
            return t;
        }

        /// The snippet's category rule (the copier's never list: path substrings, non-2D, Uncompressed).
        public static int Categorise(Tex t, Policy p)
        {
            string l = t.Path.ToLowerInvariant();
            if (!t.Shape2D || !t.Compressed || p.Never.Any(w => l.Contains(w))) return 0;
            if (l.Contains("/meshes/proxiesbig/")) return 5;
            if (l.Contains("/meshes/proxies/")) return 4;
            if (t.Type == 1 || l.EndsWith("_normal.png")) return 3;
            if (l.EndsWith("_packed.png")) return 2;
            return 1;
        }

        static int Pot(int n) { if (n < 1) return 1; int p = 1; while (p * 2 <= n) p *= 2; return p == n ? n : n - p <= p * 2 - n ? p : p * 2; }

        /// Pixels (mips included) at @p cap.
        static double Pixels(Tex t, int cap)
        {
            int w = Pot(t.W), h = Pot(t.H);
            while (Math.Max(w, h) > cap && Math.Max(w, h) > 1) { w = Math.Max(1, w / 2); h = Math.Max(1, h / 2); }
            return (double)w * h * (t.Mips ? 4.0 / 3.0 : 1.0);
        }

        /// The texture's alpha on the GPU as far as the disk can tell (UNPROVEN per file: an RGBA PNG whose alpha is all
        /// 255 may still import as DXT1; BaseColor/Packed measured DXT1-like in the 11-19 build report).
        static bool GpuAlpha(Tex t, int cat)
        {
            if (!t.AlphaChannel) return false;
            string l = t.Path.ToLowerInvariant();
            return cat >= 4 || !(l.EndsWith("_basecolor.png") || l.EndsWith("_packed.png"));
        }

        /// (GPU bytes, build bytes) of @p t at @p cap, crunched or not, at crunch quality @p q.
        public static void Estimate(Tex t, int cat, int cap, bool crunch, int q, out double gpu, out double build)
        {
            double px = Pixels(t, cap);
            if (cat == 0 || !t.Compressed) { double bpp = !t.Compressed ? 4 : GpuAlpha(t, cat) || t.Type == 1 ? 1 : 0.5; gpu = build = px * bpp; return; }
            bool a = GpuAlpha(t, cat);
            double gb = cat == 3 || a || !t.LowQuality ? 1.0 : 0.5;
            gpu = px * gb;
            if (!crunch || !t.LowQuality) { build = gpu; return; }
            double r = cat == 3 ? 0.32 : cat >= 4 ? (a ? 0.45 : 0.28) : cat == 2 ? 0.21 : a ? 0.22 : 0.21;
            build = px * r * (1.0 + (q - 50) / 125.0);
        }

        sealed class Agg { public int N, Change, Crunched, Stream, Override, Alpha; public double Png, GpuNow, GpuAfter, BuildNow, BuildAfter; }

        static Agg[] Tally(List<Tex> list, Policy p, Func<int, int> capOf, Func<int, bool> crunchOf, Func<int, int> qOf, bool raise)
        {
            var a = Cats.Select(_ => new Agg()).ToArray();
            foreach (Tex t in list)
            {
                var g = a[t.Cat];
                ++g.N; g.Png += t.Bytes;
                if (t.Crunch && t.LowQuality) ++g.Crunched;
                if (t.Stream) ++g.Stream;
                if (t.Override) ++g.Override;
                if (GpuAlpha(t, t.Cat)) ++g.Alpha;
                Estimate(t, t.Cat, t.Max, t.Crunch, t.Quality, out double gn, out double bn);
                g.GpuNow += gn; g.BuildNow += bn;
                int cap = t.Max; bool cr = t.Crunch; int q = t.Quality; bool st = t.Stream;
                if (t.Cat > 0)
                {
                    int pc = capOf(t.Cat);
                    string l = t.Path.ToLowerInvariant();
                    bool byOvr = false;
                    foreach (var kv in p.Overrides) if (l.Contains(kv.Key)) { pc = kv.Value; byOvr = true; break; }
                    cap = raise || byOvr ? pc : Math.Min(t.Max, pc);
                    if (t.LowQuality) { cr = crunchOf(t.Cat); if (cr) q = qOf(t.Cat); }
                    if (p.Streaming && t.Mips) st = true;
                }
                if (t.Cat > 0 && (cap != t.Max || cr != t.Crunch || (cr && q != t.Quality) || st != t.Stream)) ++g.Change;
                Estimate(t, t.Cat, cap, cr, q, out double ga, out double ba);
                g.GpuAfter += ga; g.BuildAfter += ba;
            }
            return a;
        }

        static string M(double b) { return (b / MiB).ToString("F1", CultureInfo.InvariantCulture); }

        static void Table(StringBuilder sb, string title, Agg[] a, bool showAfter, int onlyCat = -1)
        {
            sb.Append("\n== ").Append(title).Append('\n');
            sb.Append(showAfter ? "category      n   change | png MB  | GPU MB now -> after | build MB now -> after | crunched stream ovr alpha\n"
                                : "category      n          | png MB  | GPU MB              | build MB              | crunched stream ovr alpha\n");
            var tot = new Agg();
            for (int c = 0; c < a.Length; ++c)
            {
                if (onlyCat >= 0 && c != onlyCat) continue;
                var g = a[c]; if (g.N == 0) continue;
                tot.N += g.N; tot.Change += g.Change; tot.Png += g.Png; tot.GpuNow += g.GpuNow; tot.GpuAfter += g.GpuAfter; tot.BuildNow += g.BuildNow; tot.BuildAfter += g.BuildAfter;
                Row(sb, Cats[c], g, showAfter);
            }
            if (onlyCat < 0) Row(sb, "TOTAL", tot, showAfter);
        }

        static void Row(StringBuilder sb, string name, Agg g, bool showAfter)
        {
            sb.Append(name.PadRight(10)).Append(g.N.ToString().PadLeft(6)).Append(showAfter ? g.Change.ToString().PadLeft(8) : "        ").Append(" | ").Append(M(g.Png).PadLeft(7))
              .Append(" | ").Append(M(g.GpuNow).PadLeft(7)).Append(showAfter ? " -> " + M(g.GpuAfter).PadLeft(7) : "            ")
              .Append(" | ").Append(M(g.BuildNow).PadLeft(7)).Append(showAfter ? " -> " + M(g.BuildAfter).PadLeft(7) : "            ")
              .Append(" | ").Append(g.Crunched).Append(' ').Append(g.Stream).Append(' ').Append(g.Override).Append(' ').Append(g.Alpha).Append('\n');
        }

        static readonly string[] Exts = { ".png", ".tga", ".jpg", ".jpeg", ".psd", ".tif", ".tiff", ".exr", ".bmp" };

        static List<Tex> ScanFolder(string absFolder, string logicalPrefix, Policy p)
        {
            var res = new List<Tex>();
            if (!Directory.Exists(absFolder)) return res;
            foreach (string f in Directory.EnumerateFiles(absFolder, "*", SearchOption.AllDirectories))
            {
                if (!Exts.Any(e => f.EndsWith(e, StringComparison.OrdinalIgnoreCase))) continue;
                string rel = f.Substring(absFolder.Length).Replace('\\', '/');
                Tex t = Read(f, logicalPrefix + rel);
                if (t == null) continue;
                t.Cat = Categorise(t, p);
                res.Add(t);
            }
            return res;
        }

        static void Paths(TransferTarget t, long mapId, out string exportRoot, out string kit, out string packageDir)
        {
            var map = t.MapBlock(mapId);
            string ids = mapId.ToString(CultureInfo.InvariantCulture);
            string exports = TransferContext.ProjectRoot() + "/Assets/Castlemist_Exports";
            string dir = Directory.Exists(exports) ? Directory.GetDirectories(exports, "map_" + ids + "_*").FirstOrDefault() : null;
            exportRoot = dir != null ? "Assets/Castlemist_Exports/" + Path.GetFileName(dir) : null;
            string mapName = TransferTarget.Str(map, "mapName") ?? (dir != null ? Regex.Replace(Path.GetFileName(dir), @"^map_\d+_", "") : ids);
            kit = (TransferTarget.Str(map, "kitFolder") ?? "Assets/" + t.Name + "/{Map}Kit").Replace("{Map}", mapName);
            packageDir = (t.PackageDir ?? "E:/cm_stage/transfer/{map}_{target}").Replace("{map}", ids).Replace("{target}", t.Name);
        }

        /// The read-only budget report (see the header). Returns a summary; the full report is in the package folder.
        public static string Report(string target = "guildstone", long mapId = 3415804)
        {
            TransferTarget t = TransferTarget.Load(target);
            Policy p = Policy.From(t);
            Paths(t, mapId, out string exportRoot, out string kit, out string pkg);
            string proj = TransferContext.ProjectRoot();
            var kitTex = ScanFolder(t.Project + "/" + kit, kit, p);
            // the export's textures that the kit carries: the same relative path under the export root
            var carried = new HashSet<string>(kitTex.Select(x => x.Path.Substring(kit.Length)), StringComparer.OrdinalIgnoreCase);
            var srcAll = exportRoot != null ? ScanFolder(proj + "/" + exportRoot, exportRoot, p) : new List<Tex>();
            var src = srcAll.Where(x => carried.Contains(x.Path.Substring(exportRoot.Length))).ToList();
            foreach (Tex x in src) x.Path = kit + x.Path.Substring(exportRoot.Length);   // categorise as the kit path
            foreach (Tex x in src) x.Cat = Categorise(x, p);

            int Cap(int c) => p.Caps[c];
            bool Crunch(int c) => c == 3 ? p.CrunchNormals : true;
            int Q(int c) => c == 3 ? p.NormalQuality : p.Quality;
            var sb = new StringBuilder();
            sb.Append("Castlemist texture budget: map ").Append(mapId).Append(" -> ").Append(target).Append(" kit ").Append(kit).Append(" (").Append(t.Project).Append(")\n");
            sb.Append("written ").Append(DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss", CultureInfo.InvariantCulture)).Append(" from the files on disk (read-only)\n");
            sb.Append("policy: caps colour ").Append(p.Caps[1]).Append(" packed ").Append(p.Caps[2]).Append(" normal ").Append(p.Caps[3]).Append(" atlasNear ").Append(p.Caps[4]).Append(" atlasFar ").Append(p.Caps[5])
              .Append("; crunch q").Append(p.Quality).Append(", normals ").Append(p.CrunchNormals ? "crunched q" + p.NormalQuality : "not crunched").Append("; streaming ").Append(p.Streaming).Append("; allowRaise ").Append(p.AllowRaise)
              .Append("; overrides ").Append(p.Overrides.Count).Append('\n');
            sb.Append("Crunch reduces the build/download, not GPU memory; GPU memory follows max size and format. GPU and build MB are estimates\n")
              .Append("(alpha from the PNG colour type, UNPROVEN per file; build rates measured on the 2026-11-19 Guildstone build report, atlases UNPROVEN).\n")
              .Append("The snippet's REPORT mode gives the real Standalone formats from the target's importers.\n");
            Table(sb, "source export: every texture under " + exportRoot + " (" + srcAll.Count + ", as exported, uncapped)", Tally(srcAll.Select(x => { x.Cat = Categorise(x, p); return x; }).ToList(), p, Cap, Crunch, Q, p.AllowRaise), false);
            Table(sb, "source export: the " + src.Count + " textures the kit carries, with their source import settings", Tally(src, p, Cap, Crunch, Q, p.AllowRaise), false);
            Table(sb, "target kit now -> after the policy", Tally(kitTex, p, Cap, Crunch, Q, p.AllowRaise), true);
            Table(sb, "what-if: normals not crunched", Tally(kitTex, p, Cap, c => c != 3, Q, p.AllowRaise), true, 3);
            foreach (int c in new[] { 1, 2, 3, 4, 5 })
                foreach (int s in new[] { 256, 1024 })
                    Table(sb, "what-if: " + Cats[c] + " at " + s + (s > 512 ? " (raised)" : ""), Tally(kitTex, p, x => x == c ? s : p.Caps[x], Crunch, Q, true), true, c);
            Directory.CreateDirectory(pkg);
            string file = pkg + "/texture_budget_report.txt";
            File.WriteAllText(file, sb.ToString());
            var after = Tally(kitTex, p, Cap, Crunch, Q, p.AllowRaise);
            return "texture budget: kit " + kitTex.Count + " textures, GPU " + M(after.Sum(g => g.GpuNow)) + " -> " + M(after.Sum(g => g.GpuAfter)) + " MB, build " +
                   M(after.Sum(g => g.BuildNow)) + " -> " + M(after.Sum(g => g.BuildAfter)) + " MB (estimates), " + after.Sum(g => g.Change) + " to change; report " + file;
        }

        static string Lit(string s) { return "\"" + s.Replace("\\", "\\\\").Replace("\"", "\\\"") + "\""; }

        /// Fills the snippet template into the package folder (texture_budget_report.cs.txt / texture_budget_apply.cs.txt).
        /// @p start: -1 resumes from the target editor's saved cursor (the normal use: run the same file until "done"),
        /// 0 starts over.
        public static string Snippet(string target = "guildstone", long mapId = 3415804, bool apply = false, int start = -1)
        {
            TransferTarget t = TransferTarget.Load(target);
            Policy p = Policy.From(t);
            Paths(t, mapId, out _, out string kit, out string pkg);
            string tpl = File.ReadAllText(TransferTarget.TemplatesFolder() + "/texture_budget_template.cs.txt");
            string s = tpl.Replace("@@KIT@@", kit).Replace("@@APPLY@@", apply ? "true" : "false").Replace("@@START@@", start.ToString(CultureInfo.InvariantCulture))
                .Replace("@@BATCH@@", Math.Max(1, p.Batch).ToString(CultureInfo.InvariantCulture)).Replace("@@SECONDS@@", p.Seconds.ToString("0.0##", CultureInfo.InvariantCulture))
                .Replace("@@CAPS@@", string.Join(",", p.Caps.Skip(1).Select(x => x.ToString(CultureInfo.InvariantCulture))))
                .Replace("@@QUALITY@@", p.Quality.ToString(CultureInfo.InvariantCulture)).Replace("@@NQUALITY@@", p.NormalQuality.ToString(CultureInfo.InvariantCulture))
                .Replace("@@CRUNCHN@@", p.CrunchNormals ? "true" : "false").Replace("@@STREAM@@", p.Streaming ? "true" : "false").Replace("@@RAISE@@", p.AllowRaise ? "true" : "false")
                .Replace("@@NEVER@@", string.Join(",", p.Never.Select(Lit)))
                .Replace("@@OVERRIDES@@", string.Join(";", p.Overrides.Select(kv => kv.Key.Replace("\"", "").Replace(";", "").Replace("\\", "/") + "=" + kv.Value.ToString(CultureInfo.InvariantCulture))));
            if (s.Contains("@@")) throw new InvalidOperationException("texture budget snippet: an unfilled placeholder");
            Directory.CreateDirectory(pkg);
            string file = pkg + "/texture_budget_" + (apply ? "apply" : "report") + ".cs.txt";
            File.WriteAllText(file, s);
            return file + " (run it through the bridge in the target editor until it answers \"done\"" + (apply ? "; again after every MapTransfer.Copy" : "") + ")";
        }
    }
}
