// castlemist: keeps CASTLEMIST_VRC and CASTLEMIST_GMMENU in Player > Scripting Define Symbols in step with the
// installed packages (2026-12-19, v0.6.1). A user's VRChat world (Worlds SDK + UdonSharp, no GM Menu) got 51
// UdonSharp errors: UdonSharp compiles U# scripts with only the Player defines, and the asmdef's versionDefines
// never reach it, so every runtime script was empty to it. See DefineRules for the rule itself.
//
//   CASTLEMIST_VRC     on with the VRChat Worlds SDK (com.vrchat.worlds, or UdonSharp + Udon in Assets), else off
//   CASTLEMIST_GMMENU  on with Sylan's GM Menu (com.sylan.gmmenu), else off
//
// Only these two symbols are touched, for Standalone, Android and iOS (VRChat's platforms); everything else in the
// list stays. It removes a symbol only if it added it: what it added is kept per target in
// ProjectSettings/CastlemistDefines.txt (next to the defines, so it travels with the project). A symbol the user set
// by hand while Castlemist did not own it is never removed. One limit: once Castlemist owns a symbol, the file only
// says that it added it, not who put it back. If the user removes it and adds it again between two syncs (or a
// sync sees it gone but cannot save that), it still looks like Castlemist's and a later removal takes it out; set it
// again after that. It sets a list only when it changes, so the recompile it causes finds nothing more to do. It runs
// after each domain reload, and also after a failed compile and after a package change: removing the Worlds SDK
// breaks the runtime scripts while the define is still on, the domain does not reload then, and this takes it off.
// The update itself (intent written before each change, an interrupted one settled at the next run, a file that
// can't be read stops it) is DefineRules.Sync; this file is its Unity side.
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.Build;
using UnityEditor.Compilation;
using UnityEngine;
using PackageInfo = UnityEditor.PackageManager.PackageInfo;

namespace Castlemist
{
    [InitializeOnLoad]
    public static class DefineSync
    {
        static readonly NamedBuildTarget[] Targets = { NamedBuildTarget.Standalone, NamedBuildTarget.Android, NamedBuildTarget.iOS };
        const string OwnedFile = "ProjectSettings/CastlemistDefines.txt";
        static bool queued;

        static DefineSync()
        {
            Queue();
            CompilationPipeline.compilationFinished -= OnCompiled;
            CompilationPipeline.compilationFinished += OnCompiled;
            UnityEditor.PackageManager.Events.registeredPackages -= OnPackages;
            UnityEditor.PackageManager.Events.registeredPackages += OnPackages;
        }

        static void OnCompiled(object _) { Queue(); }
        static void OnPackages(UnityEditor.PackageManager.PackageRegistrationEventArgs _) { Queue(); }

        static void Queue()
        {
            if (queued) return;
            queued = true;
            EditorApplication.delayCall += () => { queued = false; Sync(); };
        }

        /// Sets the two defines for the installed packages; true when a list changed.
        public static bool Sync()
        {
            if (EditorApplication.isPlayingOrWillChangePlaymode) return false;
            HashSet<string> packages, assemblies;
            try
            {
                packages = new HashSet<string>(PackageInfo.GetAllRegisteredPackages().Select(p => p.name));
                assemblies = new HashSet<string>(CompilationPipeline.GetAssemblies(AssembliesType.PlayerWithoutTestAssemblies).Select(a => a.name));
            }
            catch (System.Exception e)
            {
                Debug.LogWarning("Castlemist: could not check the installed packages, defines left as they are: " + e.Message);
                return false;
            }
            bool vrc = packages.Contains("com.vrchat.worlds") || (assemblies.Contains("UdonSharp.Runtime") && assemblies.Contains("VRC.Udon"));
            bool gm = packages.Contains("com.sylan.gmmenu") || assemblies.Contains("com.sylan.gmmenu");

            var added = new SortedSet<string>();
            var removed = new SortedSet<string>();
            DefineRules.Sync(new Host(), Targets.Select(t => t.TargetName).ToList(), vrc, gm, added, removed);
            if (added.Count == 0 && removed.Count == 0) return false;
            var parts = new List<string>();
            if (added.Count > 0) parts.Add("added " + string.Join(" and ", added));
            if (removed.Count > 0) parts.Add("removed " + string.Join(" and ", removed));
            Debug.Log("Castlemist: " + string.Join(", ", parts) + " in Player > Scripting Define Symbols, for UdonSharp.");
            return true;
        }

        static readonly HashSet<string> warned = new HashSet<string>();

        /// Player settings and ProjectSettings/CastlemistDefines.txt for DefineRules.Sync.
        sealed class Host : IDefineHost
        {
            public string LedgerName => OwnedFile;

            static NamedBuildTarget Target(string name) => Targets.First(t => t.TargetName == name);

            public string GetDefines(string target) { return PlayerSettings.GetScriptingDefineSymbols(Target(target)); }

            public void SetDefines(string target, string defines) { PlayerSettings.SetScriptingDefineSymbols(Target(target), defines); }

            public string ReadLedger() { return File.Exists(OwnedFile) ? File.ReadAllText(OwnedFile) : null; }

            public void WriteLedger(string text)
            {
                if (text == null) { if (File.Exists(OwnedFile)) File.Delete(OwnedFile); }
                else DefineRules.WriteFileAtomic(OwnedFile, text);
            }

            public void Warn(string message)
            {
                if (warned.Add(message)) Debug.LogWarning(message);   // once per domain: Sync runs after every compile
            }
        }
    }
}
