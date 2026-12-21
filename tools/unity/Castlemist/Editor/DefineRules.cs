// castlemist: which of Castlemist's own Scripting Define Symbols a project should have (2026-12-19, v0.6.1).
// UdonSharp compiles U# scripts itself, with only the project-wide Player defines, not the asmdef's versionDefines.
// So CASTLEMIST_VRC (and CASTLEMIST_GMMENU) must be in Player settings too, or every Castlemist runtime script is
// empty to UdonSharp ("Script with U# program asset referencing it must have an UdonSharpBehaviour definition").
// DefineSync (Unity side) asks Merge for the new list; Merge is plain C# so Tests~ checks it without Unity.
//
// Ownership: Castlemist only removes a symbol it added itself. A symbol the user typed in stays, even when its
// package is gone. DefineSync keeps the "owned" set per build target in ProjectSettings/CastlemistDefines.txt.
//
// Sync is the whole update, as plain C# over IDefineHost (Player settings and the tracking file), so Tests~ can
// interrupt it. Player settings and the file are two stores, so each target goes in three steps:
//   1. the intent ("<target> <symbol> adding|removing") is written to the file (temp file, then replace),
//   2. the target's define list is set,
//   3. the outcome is written ("<target> <symbol>" when owned, nothing when not).
// A setter that returns, or throws, is checked at once against the list it left, and the record follows what is
// there: in that same call nobody else can have added the symbol, so one there after "adding" is Castlemist's.
// A setter that returns without making the change gets a warning; a symbol it did not remove stays Castlemist's, so
// the next sync tries again.
// If the editor stops between 1 and 3, the next Sync settles the intent against Player settings before anything
// else. By then the user may have changed the list by hand, so only what proves itself is acted on:
//   adding   + absent:  dropped        adding   + present: unclear (set before the stop, or added by hand)
//   removing + absent:  dropped        removing + present: unclear (not applied, or put back by hand)
// An unclear symbol is left as the user's and never removed, with a warning saying how to remove it.
// A file that cannot be read or parsed stops Sync with nothing changed; it is never taken as empty.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace Castlemist
{
    public static class DefineRules
    {
        public const string Vrc = "CASTLEMIST_VRC";
        public const string GmMenu = "CASTLEMIST_GMMENU";

        /// The define list @p current with CASTLEMIST_VRC added when @p vrc and CASTLEMIST_GMMENU added when
        /// @p gmMenu. When one is not wanted it is removed only if @p owned has it (Castlemist added it); a symbol
        /// the user set stays. @p owned is updated: what is added goes in, what is removed or already gone comes
        /// out. Every other symbol stays, in its order; a symbol we add goes at the end. Returns null when the list
        /// does not change, so the caller never sets (and recompiles) for nothing. What it adds or removes goes into
        /// @p added and @p removed (left alone when null).
        public static string Merge(string current, bool vrc, bool gmMenu, ICollection<string> owned,
                                   ICollection<string> added = null, ICollection<string> removed = null)
        {
            var symbols = new List<string>();
            foreach (string s in (current ?? "").Split(';'))
            {
                string t = s.Trim();
                if (t.Length > 0 && !symbols.Contains(t)) symbols.Add(t);
            }
            var add = new List<string>();
            var drop = new List<string>();
            Want(symbols, Vrc, vrc, owned, add, drop);
            Want(symbols, GmMenu, gmMenu, owned, add, drop);
            foreach (string a in add) added?.Add(a);
            foreach (string d in drop) removed?.Add(d);
            if (add.Count == 0 && drop.Count == 0) return null;
            return string.Join(";", symbols);
        }

        static void Want(List<string> symbols, string name, bool want, ICollection<string> owned, List<string> add, List<string> drop)
        {
            bool has = symbols.Contains(name);
            bool ours = owned != null && owned.Contains(name);
            if (want && !has)
            {
                symbols.Add(name);
                add.Add(name);
                if (owned != null && !ours) owned.Add(name);
            }
            else if (!want && has && ours)
            {
                symbols.RemoveAll(s => s == name);
                drop.Add(name);
                owned.Remove(name);
            }
            else if (!has && ours)
            {
                owned.Remove(name);      // the user took it out: not ours any more
            }
        }

        /// The symbols in a define list, trimmed, empty ones left out.
        public static HashSet<string> Symbols(string defines)
        {
            return new HashSet<string>((defines ?? "").Split(';').Select(x => x.Trim()).Where(x => x.Length > 0), StringComparer.Ordinal);
        }

        /// Brings Castlemist's two symbols in line with @p vrc and @p gmMenu for each of @p targets, keeping the
        /// tracking file in step (see the top of this file). What it added and removed goes into @p added and
        /// @p removed. Returns false, with a warning and nothing more changed, when the file cannot be read or
        /// the first intent cannot be written; a later failure stops with what was done so far recorded.
        public static bool Sync(IDefineHost host, IEnumerable<string> targets, bool vrc, bool gmMenu,
                                ICollection<string> added = null, ICollection<string> removed = null)
        {
            DefineLedger ledger;
            try
            {
                ledger = DefineLedger.Parse(host.ReadLedger());
            }
            catch (Exception e)
            {
                host.Warn("Castlemist: could not read " + host.LedgerName + " (" + e.Message + "), so it left " + Vrc + " and " + GmMenu +
                          " as they are. Fix the file, or delete it if Player > Scripting Define Symbols are right; then Castlemist " +
                          "treats every symbol already there as yours.");
                return false;
            }
            var unclear = new List<string>();
            bool changed = false;
            try
            {
                // An interrupted run first: its intents against what Player settings now have.
                foreach (string t in ledger.Pending.Select(r => r.Target).Distinct().ToList())
                    ledger.Recover(t, Symbols(host.GetDefines(t)), unclear, removed);   // written below
            }
            catch (Exception e)
            {
                host.Warn("Castlemist: could not check an interrupted define update in " + host.LedgerName + ": " + e.Message +
                          ". Defines left as they are; it tries again after the next compile.");
                return false;
            }
            // Warned now: a later step can stop this run after the settled file is written, and the next run no
            // longer knows the symbol was unclear.
            foreach (string u in unclear)
                host.Warn("Castlemist: an update of the Scripting Define Symbols was interrupted, and " + u + " is still there. Castlemist " +
                          "can't tell whether it is yours, so it leaves it and won't remove it. If that package is not installed, remove " +
                          "the symbol in Edit > Project Settings > Player > Other Settings > Scripting Define Symbols.");

            foreach (string t in targets)
            {
                string current = host.GetDefines(t);
                SortedSet<string> mine = ledger.OwnedSet(t);
                var plan = new HashSet<string>(mine, StringComparer.Ordinal);
                string next = Merge(current, vrc, gmMenu, plan);
                if (next == null)
                {
                    if (!plan.SetEquals(mine)) { mine.Clear(); mine.UnionWith(plan); ledger.Dirty = true; }   // the user took ours out
                    continue;
                }
                HashSet<string> before = Symbols(current), after = Symbols(next);
                mine.RemoveWhere(x => !before.Contains(x));   // the user took ours out
                foreach (string s in after.Except(before)) ledger.Intend(t, s, DefineLedger.Adding);
                foreach (string s in before.Except(after)) ledger.Intend(t, s, DefineLedger.Removing);
                if (!Write(host, ledger, "so it left " + t + "'s defines as they are")) return changed;
                string failure = null;
                try { host.SetDefines(t, next); }
                catch (Exception e) { failure = e.Message; }
                var missed = new List<string>();
                try
                {
                    changed |= ledger.Settle(t, Symbols(host.GetDefines(t)), added, removed, missed);   // what took effect
                }
                catch (Exception e)
                {
                    host.Warn("Castlemist: could not read " + t + "'s defines back (" + e.Message + "); the next sync settles them.");
                    return changed;
                }
                if (!Write(host, ledger, "the next sync settles " + t)) return changed;
                if (failure != null)
                {
                    host.Warn("Castlemist: could not set " + t + "'s Scripting Define Symbols (" + failure + "); it tries again after the next compile.");
                    return changed;
                }
                // The setter returned, but the list it left does not have the change: say so. A symbol that stayed is
                // still Castlemist's, so the next sync (after a compile or a package change) removes it again.
                if (missed.Count > 0)
                    host.Warn("Castlemist: Unity did not apply the change to " + t + "'s Scripting Define Symbols (" + string.Join(", ", missed) +
                              "); it tries again at the next sync. If it stays, change it in Edit > Project Settings > Player > Other Settings.");
            }
            if (ledger.Dirty) Write(host, ledger, "it tries again after the next compile");

            // Left behind by hand (or by an earlier version): name it, since it breaks the compile without its package.
            var stale = new SortedDictionary<string, List<string>>(StringComparer.Ordinal);
            foreach (string t in targets)
            {
                HashSet<string> has;
                try { has = Symbols(host.GetDefines(t)); } catch { continue; }
                foreach (var w in new[] { (Vrc, vrc), (GmMenu, gmMenu) })
                    if (!w.Item2 && has.Contains(w.Item1) && !ledger.OwnedSet(t).Contains(w.Item1))
                    {
                        if (!stale.TryGetValue(w.Item1, out List<string> l)) stale[w.Item1] = l = new List<string>();
                        l.Add(t);
                    }
            }
            foreach (var kv in stale)
                host.Warn("Castlemist: " + kv.Key + " is in Scripting Define Symbols for " + string.Join(", ", kv.Value) + ", but " +
                          (kv.Key == Vrc ? "the VRChat Worlds SDK" : "Sylan's GM Menu") + " is not installed. Castlemist has no record of adding " +
                          "it there, so it leaves it; remove it in Edit > Project Settings > Player > Other Settings if scripts fail to compile.");
            return changed;
        }

        static bool Write(IDefineHost host, DefineLedger ledger, string otherwise)
        {
            try
            {
                host.WriteLedger(ledger.Format());
                ledger.Dirty = false;
                return true;
            }
            catch (Exception e)
            {
                host.Warn("Castlemist: could not write " + host.LedgerName + " (" + e.Message + "), " + otherwise + ".");
                return false;
            }
        }

        /// Replaces @p path with @p text in one step: a new temp file of its own next to it (a unique name, created
        /// only if nothing is there, so no other file is overwritten), then File.Replace (File.Move when there is no
        /// file yet), so a reader sees the old file or the new one, never half of one. On a failure only that temp
        /// file is deleted.
        public static void WriteFileAtomic(string path, string text)
        {
            string tmp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
            bool made = false;
            try
            {
                using (var fs = new FileStream(tmp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                {
                    made = true;
                    byte[] bytes = new System.Text.UTF8Encoding(false).GetBytes(text);
                    fs.Write(bytes, 0, bytes.Length);
                }
                if (File.Exists(path)) File.Replace(tmp, path, null);
                else File.Move(tmp, path);
                made = false;                            // it is the file now
            }
            finally
            {
                if (made)
                    try { File.Delete(tmp); } catch (IOException) { } catch (UnauthorizedAccessException) { }
            }
        }
    }

    /// What DefineRules.Sync reads and changes: Player settings and the tracking file.
    public interface IDefineHost
    {
        /// The tracking file's name, for messages.
        string LedgerName { get; }
        string GetDefines(string target);
        void SetDefines(string target, string defines);
        /// The tracking file's text, or null when there is none. Throws when it is there but cannot be read.
        string ReadLedger();
        /// Replaces the tracking file with @p text in one step, or deletes it when @p text is null. Throws on failure.
        void WriteLedger(string text);
        void Warn(string message);
    }

    /// The tracking file: per target, the symbols Castlemist added (owned) and the changes in progress.
    public sealed class DefineLedger
    {
        public const string Adding = "adding", Removing = "removing";

        public sealed class Record
        {
            public string Target, Symbol, State;
        }

        readonly SortedDictionary<string, SortedSet<string>> owned = new SortedDictionary<string, SortedSet<string>>(StringComparer.Ordinal);
        public readonly List<Record> Pending = new List<Record>();
        public bool Dirty;

        public SortedSet<string> OwnedSet(string target)
        {
            if (!owned.TryGetValue(target, out SortedSet<string> s)) owned[target] = s = new SortedSet<string>(StringComparer.Ordinal);
            return s;
        }

        /// Lines "<target> <symbol>" (owned) or "<target> <symbol> adding|removing"; '#' starts a comment. Null is an
        /// empty ledger. Any other line throws FormatException: a file Castlemist can't read is never taken as empty.
        public static DefineLedger Parse(string text)
        {
            var l = new DefineLedger();
            int n = 0;
            foreach (string line in (text ?? "").Split('\n'))
            {
                ++n;
                string x = line.Trim();
                if (x.Length == 0 || x[0] == '#') continue;
                string[] p = x.Split(new[] { ' ', '\t' }, StringSplitOptions.RemoveEmptyEntries);
                if (p.Length == 2) l.OwnedSet(p[0]).Add(p[1]);
                else if (p.Length == 3 && (p[2] == Adding || p[2] == Removing))
                    l.Pending.Add(new Record { Target = p[0], Symbol = p[1], State = p[2] });
                else throw new FormatException("line " + n + " is not '<target> <symbol> [adding|removing]': " + x);
            }
            return l;
        }

        /// The file's text, or null when there is nothing to keep (the file is then deleted).
        public string Format()
        {
            var lines = new List<string>();
            foreach (var kv in owned)
                foreach (string s in kv.Value)
                    if (!Pending.Any(r => r.Target == kv.Key && r.Symbol == s)) lines.Add(kv.Key + " " + s);
            foreach (Record r in Pending.OrderBy(r => r.Target, StringComparer.Ordinal).ThenBy(r => r.Symbol, StringComparer.Ordinal))
                lines.Add(r.Target + " " + r.Symbol + " " + r.State);
            if (lines.Count == 0) return null;
            return "# Castlemist added these Scripting Define Symbols and may remove them again; symbols you add yourself are\n" +
                   "# not removed, except one listed here that you took out and put back before Castlemist saw it gone.\n" +
                   "# \"adding\"/\"removing\" is a change in progress, checked against Player settings at the next sync.\n" +
                   string.Join("\n", lines) + "\n";
        }

        /// Records that @p symbol is about to be added to or removed from @p target. A symbol being removed stays owned
        /// until it is gone.
        public void Intend(string target, string symbol, string state)
        {
            Pending.RemoveAll(r => r.Target == target && r.Symbol == symbol);
            Pending.Add(new Record { Target = target, Symbol = symbol, State = state });
            Dirty = true;
        }

        /// Settles @p target's intents against the list this run's setter just left (it returned or threw), read back
        /// in the same call, so nothing else changed it in between: an added symbol there is owned, a removed one gone
        /// is no longer owned, and one the setter did not remove stays owned. An intent the list does not show goes
        /// into @p missed ("<symbol> not added|not removed"). True when a change took effect.
        public bool Settle(string target, HashSet<string> has, ICollection<string> added, ICollection<string> removed,
                           ICollection<string> missed = null)
        {
            bool took = false;
            SortedSet<string> mine = OwnedSet(target);
            foreach (Record r in Pending.Where(r => r.Target == target).ToList())
            {
                Pending.Remove(r);
                Dirty = true;
                bool present = has.Contains(r.Symbol);
                if (r.State == Adding)
                {
                    if (present) { mine.Add(r.Symbol); added?.Add(r.Symbol); took = true; }
                    else missed?.Add(r.Symbol + " not added");
                }
                else if (!present)
                {
                    mine.Remove(r.Symbol);
                    removed?.Add(r.Symbol);
                    took = true;
                }
                else missed?.Add(r.Symbol + " not removed");
            }
            return took;
        }

        /// Settles @p target's intents left by an interrupted run, against the symbols it has now. The user may have
        /// edited the list since, so a symbol still there proves nothing: after "adding" or "removing" it goes into
        /// @p unclear and is not owned (never removed by Castlemist). A symbol gone is simply not owned.
        public void Recover(string target, HashSet<string> has, List<string> unclear, ICollection<string> removed)
        {
            SortedSet<string> mine = OwnedSet(target);
            foreach (Record r in Pending.Where(r => r.Target == target).ToList())
            {
                Pending.Remove(r);
                Dirty = true;
                mine.Remove(r.Symbol);
                if (has.Contains(r.Symbol)) unclear.Add(r.Symbol + " in " + target);
                else if (r.State == Removing) removed?.Add(r.Symbol);
            }
        }
    }
}
