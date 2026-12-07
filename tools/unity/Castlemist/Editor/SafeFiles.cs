// SafeFiles: the Unity editor scripts' file replacement and backup rules (C2 item 3, contract K8a/c).
// Unity-free, so tools/unity/Tests~ runs it with dotnet.
//
//  - WriteAllBytes / WriteAllText / Copy replace a file all at once: the bytes go to a temporary file
//    beside it, created exclusively under a unique name, written and flushed, then swapped in with
//    File.Replace (or moved, when there was no file). A reader sees the old file or the new one, and a
//    failure leaves the old one and removes the temporary file.
//  - CopyNew publishes a file that must not exist yet the same way, never replacing one (R10: a
//    texture copy cut short leaves no partial file under the real name for the next plan to keep).
//  - NewBackupDir makes a backup folder that did not exist before (stamped to the second, then _2, _3 ...),
//    so a retry never writes into, or over, an earlier backup (T12c-F03, T07-F12). Backups are copied with
//    overwrite off.
//  - PreserveEdited keeps a copy of a generated file the user has changed since it was generated
//    (T06-F01: the imported scene), under a name that is never reused.
//  - GuidPreflight finds the copies that would put an asset where another GUID already lives (T07-F12),
//    reading each GUID from the exact .meta text the copy plans with, and checks again before applying
//    that no destination .meta changed since (R10).

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text;

namespace Castlemist
{
    public static class SafeFiles
    {
        static readonly UTF8Encoding Utf8 = new UTF8Encoding(false);   // File.WriteAllText's default

        /// Replace @p path with @p bytes atomically (see the header). The folder must exist.
        public static void WriteAllBytes(string path, byte[] bytes)
        {
            Publish(path, o => o.Write(bytes, 0, bytes.Length));
        }

        /// WriteAllBytes of @p text in UTF-8 without a byte-order mark (File.WriteAllText's bytes).
        public static void WriteAllText(string path, string text)
        {
            WriteAllBytes(path, Utf8.GetBytes(text));
        }

        /// Replace @p dst with a copy of @p src atomically.
        public static void Copy(string src, string dst)
        {
            using (var i = new FileStream(src, FileMode.Open, FileAccess.Read, FileShare.Read))
                Publish(dst, o => i.CopyTo(o), true);
        }

        /// Copy @p src to @p dst, which must not exist (IOException when it does, and it is left alone):
        /// the bytes are complete under a temporary name before @p dst appears.
        public static void CopyNew(string src, string dst)
        {
            using (var i = new FileStream(src, FileMode.Open, FileAccess.Read, FileShare.Read))
                Publish(dst, o => i.CopyTo(o), false);
        }

        // The temporary file is created exclusively (FileMode.CreateNew: an existing name, anyone's, is never
        // opened; another is tried), written through @p fill, flushed to disk and closed, then swapped in
        // (@p replace) or moved to a name that must be free (File.Move never overwrites).
        static void Publish(string path, Action<Stream> fill, bool replace = true)
        {
            string dir = Path.GetDirectoryName(path) ?? "";
            string name = Path.GetFileName(path);
            string tmp = null;
            for (int attempt = 0; tmp == null; ++attempt)
            {
                string tag = ".tmp-" + Guid.NewGuid().ToString("N").Substring(0, 12);
                string cand = Path.Combine(dir, name.Length + tag.Length <= 255 ? name + tag : "." + Guid.NewGuid().ToString("N") + ".tmp");
                FileStream o;
                try { o = new FileStream(cand, FileMode.CreateNew, FileAccess.Write, FileShare.None); }
                catch (IOException) when (attempt < 8 && File.Exists(cand)) { continue; }   // taken: not ours, untouched
                try
                {
                    using (o)
                    {
                        fill(o);
                        o.Flush(true);
                    }
                }
                catch { TryDelete(cand); throw; }
                tmp = cand;
            }
            try
            {
                if (replace && File.Exists(path)) File.Replace(tmp, path, null);
                else File.Move(tmp, path);
            }
            catch { TryDelete(tmp); throw; }
        }

        static void TryDelete(string p)
        {
            try { if (File.Exists(p)) File.Delete(p); } catch (IOException) { } catch (UnauthorizedAccessException) { }
        }

        /// A new, empty backup folder `<parent>/<stem>_<yyyy-MM-dd_HHmmss>` (then `_2`, `_3` ...), created
        /// now; never one that already existed.
        public static string NewBackupDir(string parent, string stem, DateTime when)
        {
            string baseName = parent + "/" + stem + "_" + when.ToString("yyyy-MM-dd_HHmmss", CultureInfo.InvariantCulture);
            Directory.CreateDirectory(parent);
            for (int n = 1; ; ++n)
            {
                string d = n == 1 ? baseName : baseName + "_" + n.ToString(CultureInfo.InvariantCulture);
                if (Directory.Exists(d) || File.Exists(d)) continue;
                Directory.CreateDirectory(d);
                return d;
            }
        }

        /// The first of `<path>`, `<path>_2`, `<path>_3` ... that does not exist (not created).
        public static string FreeDirName(string path)
        {
            for (int n = 1; ; ++n)
            {
                string d = n == 1 ? path : path + "_" + n.ToString(CultureInfo.InvariantCulture);
                if (!Directory.Exists(d) && !File.Exists(d)) return d;
            }
        }

        /// Copy @p src to @p dst for a backup: the folder is made, an existing @p dst is never overwritten
        /// (IOException).
        public static void BackupCopy(string src, string dst)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(dst));
            File.Copy(src, dst, false);
        }

        /// SHA-1 of a file's bytes, lowercase hex.
        public static string Sha1(string path)
        {
            using (var s = SHA1.Create())
            using (var f = File.OpenRead(path))
                return BitConverter.ToString(s.ComputeHash(f)).Replace("-", "").ToLowerInvariant();
        }

        /// The stamp file that records the hash of @p generated as last written by the generator: a dot
        /// name beside it, which Unity does not import.
        public static string StampPath(string generated)
        {
            return Path.Combine(Path.GetDirectoryName(generated) ?? "", "." + Path.GetFileName(generated) + ".generated-sha1");
        }

        /// Before a generator overwrites @p generated (T06-F01): when it exists and is not byte for byte what
        /// the generator last wrote (no stamp, or a different hash: the user changed it), copy it to the first
        /// free `<stem>.prev<ext>`, `<stem>.prev2<ext>` ... and return that path; else null. An earlier copy is
        /// never overwritten.
        public static string PreserveEdited(string generated)
        {
            if (!File.Exists(generated)) return null;
            string stamp = StampPath(generated);
            if (File.Exists(stamp) && File.ReadAllText(stamp).Trim() == Sha1(generated)) return null;
            string dir = Path.GetDirectoryName(generated) ?? "";
            string stem = Path.GetFileNameWithoutExtension(generated), ext = Path.GetExtension(generated);
            for (int n = 1; ; ++n)
            {
                string to = Path.Combine(dir, stem + ".prev" + (n == 1 ? "" : n.ToString(CultureInfo.InvariantCulture)) + ext);
                if (File.Exists(to)) continue;
                File.Copy(generated, to, false);
                return to;
            }
        }

        /// After the generator wrote @p generated: record its hash, so PreserveEdited can tell a later edit.
        public static void StampGenerated(string generated)
        {
            WriteAllText(StampPath(generated), Sha1(generated) + "\n");
        }
    }

    /// T07-F12: a copy must not land on a destination that holds another asset (another GUID).
    public static class GuidPreflight
    {
        /// The GUID in a .meta file (its first lines), or null (also when it cannot be read).
        public static string MetaGuid(string metaFile)
        {
            try { return GuidOf(File.ReadAllText(metaFile)); }
            catch (IOException) { }
            return null;
        }

        /// The GUID in .meta text (one of its first four lines, "guid: " and 32 hex digits), or null when
        /// there is none or it is not a well-formed GUID.
        public static string GuidOf(string metaText)
        {
            if (metaText == null) return null;
            using (var r = new StringReader(metaText))
                for (int i = 0; i < 4; ++i)
                {
                    string l = r.ReadLine();
                    if (l == null) break;
                    if (!l.StartsWith("guid: ", StringComparison.Ordinal)) continue;
                    string g = l.Substring(6).Trim();
                    if (g.Length != 32) return null;
                    foreach (char c in g)
                        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return null;
                    return g;
                }
            return null;
        }

        /// R10: why the source .meta text a copy publishes does not carry the GUID the plan checked
        /// (@p cachedGuid, the editor's), or null when it does. A .meta changed on disk since the editor last
        /// imported it must not publish a GUID the preflight never saw.
        public static string SourceMismatch(string src, string cachedGuid, string srcMetaText)
        {
            string g = GuidOf(srcMetaText);
            if (g == null) return src + ".meta has no readable GUID; not copied";
            if (!string.Equals(g, cachedGuid, StringComparison.OrdinalIgnoreCase))
                return src + ".meta holds GUID " + g + " on disk but the editor has " + cachedGuid + " (refresh the source project first); not copied";
            return null;
        }

        /// R10: why an existing destination .meta text (@p dstMetaText; null when there is none) cannot be
        /// planned against, or null. One with no readable GUID is another file's identity we cannot check.
        public static string UnreadableDestination(string dst, string dstMetaText)
        {
            return dstMetaText != null && GuidOf(dstMetaText) == null ? dst + ".meta exists in the target without a readable GUID; not replaced" : null;
        }

        /// R10, just before applying: why the destination .meta at @p dstMetaFile is no longer what the plan
        /// saw (@p hadMeta: it existed then, with GUID @p guid, the one being copied), or null. Appeared,
        /// vanished, unreadable or another GUID: the copy is not applied.
        public static string Revalidate(string dst, string dstMetaFile, bool hadMeta, string guid)
        {
            bool exists = File.Exists(dstMetaFile);
            if (exists != hadMeta) return dst + ".meta " + (exists ? "appeared" : "disappeared") + " in the target since the plan; nothing applied";
            if (!exists) return null;
            string text;
            try { text = File.ReadAllText(dstMetaFile); }
            catch (IOException e) { return dst + ".meta cannot be read in the target (" + e.Message + "); nothing applied"; }
            catch (UnauthorizedAccessException e) { return dst + ".meta cannot be read in the target (" + e.Message + "); nothing applied"; }
            string g = GuidOf(text);
            if (g == null) return dst + ".meta in the target has no readable GUID any more; nothing applied";
            if (guid != null && !string.Equals(g, guid, StringComparison.OrdinalIgnoreCase))
                return dst + " belongs to GUID " + g + " in the target since the plan (the copy is GUID " + guid + "); nothing applied";
            return null;
        }

        /// One planned copy: the asset's GUID, its destination (for messages) and the GUID in the
        /// destination's existing .meta (null when there is none).
        public struct Planned
        {
            public string Guid, Dst, DstGuid;
            public Planned(string guid, string dst, string dstGuid) { Guid = guid; Dst = dst; DstGuid = dstGuid; }
        }

        /// Every planned copy whose destination already belongs to a different GUID, as a message.
        public static List<string> Conflicts(IEnumerable<Planned> rows)
        {
            var res = new List<string>();
            foreach (Planned r in rows)
                if (r.Guid != null && r.DstGuid != null && r.DstGuid != r.Guid)
                    res.Add(r.Dst + " belongs to GUID " + r.DstGuid + " in the target; the copy (GUID " + r.Guid + ") would replace that asset's identity");
            return res;
        }
    }
}
