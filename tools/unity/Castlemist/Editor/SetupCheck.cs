// castlemist: the Start Here window's setup check (2026-12-19, Unity onboarding U2). It names what a project is
// missing for the Castlemist flow and, where it is safe, fixes it in one click. Gather() reads the project;
// Evaluate() turns those facts into the rows the window shows, with no Unity calls of its own (EditMode tests
// feed it made-up facts). The words follow docs/unity/README.md and its style rule: short and plain.
//
// Review fixes (2026-12-19): the export scan walks Assets once, in steps the window spreads over editor updates
// (ScanExportsSteps), reads at most MaxExportFilesRead materials.json files of at most MaxExportFileBytes each, and
// says when it stopped short. "Move it" checks again at click time that the folder is the package itself (it holds
// the package.json with our name), asks first, and validates the move. The light probe fix on a read-only package
// copies it into Temp/ first, edits and checks the copy there, and only then moves it into Packages/. Package
// installs report their errors and run one at a time.
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;
using PackageInfo = UnityEditor.PackageManager.PackageInfo;

namespace Castlemist
{
    /// Ok: nothing to do. Missing: the flow needs it. Optional: not there, and only some steps need it.
    /// Info: worth knowing, nothing is wrong (or a check that has not finished).
    public enum CheckState { Ok, Missing, Optional, Info }

    public sealed class CheckItem
    {
        public string Id, Title, Detail, FixLabel;
        public CheckState State;
        /// The one-click fix, or null when there is none (or it is not safe).
        public Action Fix;
    }

    /// What Gather() read from the project.
    public sealed class SetupFacts
    {
        public string UnityVersion = "";
        public HashSet<string> Packages = new HashSet<string>(StringComparer.Ordinal);
        /// Where the Castlemist and CastlemistAvatar packages are (asset paths), null if not found.
        public string CastlemistRoot, AvatarRoot;
        /// That folder holds the package.json with the package's name, so it is the package alone and safe to move.
        public bool CastlemistIsPackageFolder, AvatarIsPackageFolder;
        /// CastlemistLightVolumes.cginc's CASTLEMIST_NO_LIGHT_VOLUMES switch is on.
        public bool LightVolumesSwitchOn;
        /// Packages/Castlemist (the light probe fix's copy) is there, and the package Unity uses now is read-only
        /// (a tarball or registry install): so the fix ran and Unity has not switched to the copy yet.
        public bool EmbeddedCopyExists, PackageReadOnly;
        public bool PoiyomiFound, BakeryFound;
        /// The export scan is still running (the window fills these in over several editor updates).
        public bool ExportScanRunning;
        /// Export folders found in Assets (materials.json, a world manifest.json, or an .avatar.json).
        public int ExportFolders;
        /// materials.json files found, and how many the texture check read.
        public int ExportFilesFound, ExportFilesRead;
        /// Texture files the exports' materials.json name that are not there, and the first one.
        public int MissingTextures;
        public string FirstMissingTexture;
        /// Castlemist/GW2 and Castlemist/GW2 Particle are there and compile.
        public bool ShadersOk;
    }

    public static class SetupCheck
    {
        public const string RecommendedUnity = "2022.3.22f1";
        public const string UguiPackage = "com.unity.ugui", PostPackage = "com.unity.postprocessing";
        public const string LightVolumesPackage = "red.sim.lightvolumes";
        public const string PackageName = "com.castlemist.unity", AvatarPackageName = "com.castlemist.avatar";
        public const string AssetsRoot = "Assets/Castlemist", AvatarAssetsRoot = "Assets/CastlemistAvatar";
        const string LightVolumesFile = "Shaders/CastlemistLightVolumes.cginc";
        const string EmbeddedFolder = "Castlemist";
        const string SwitchOff = "// #define CASTLEMIST_NO_LIGHT_VOLUMES", SwitchOn = "#define CASTLEMIST_NO_LIGHT_VOLUMES";
        static readonly Regex SwitchOnRx = new Regex(@"^[ \t]*#define[ \t]+CASTLEMIST_NO_LIGHT_VOLUMES\b", RegexOptions.Multiline);
        /// How many materials.json files the missing-texture check reads at most (a big map has thousands), and
        /// the biggest one it reads.
        public const int MaxExportFilesRead = 300;
        public const long MaxExportFileBytes = 4L << 20;

        static readonly string[] VrchatPackages = { "com.vrchat.worlds", "com.vrchat.avatars", "com.vrchat.base" };

        // ---- facts -------------------------------------------------------------------------------------------

        /// Everything, the export scan included (batch mode; the window runs the scan in steps instead).
        public static SetupFacts Gather()
        {
            SetupFacts f = GatherQuick();
            IEnumerator scan = ScanExportsSteps(f);
            while (scan.MoveNext()) { }
            return f;
        }

        /// Everything but the export scan: packages, folders, the switch, shaders. Fast.
        public static SetupFacts GatherQuick()
        {
            var f = new SetupFacts { UnityVersion = Application.unityVersion };
            foreach (PackageInfo p in PackageInfo.GetAllRegisteredPackages()) f.Packages.Add(p.name);
            f.CastlemistRoot = RootOfAssembly("Castlemist.Editor");
            f.AvatarRoot = RootOfAssembly("Castlemist.Avatar.Editor");
            f.CastlemistIsPackageFolder = IsPackageFolder(f.CastlemistRoot, PackageName);
            f.AvatarIsPackageFolder = IsPackageFolder(f.AvatarRoot, AvatarPackageName);
            f.LightVolumesSwitchOn = f.CastlemistRoot != null && IsSwitchOn(ReadOrEmpty(Physical(f.CastlemistRoot + "/" + LightVolumesFile)));
            f.EmbeddedCopyExists = Directory.Exists(Path.Combine(ProjectDir(), "Packages", EmbeddedFolder));
            f.PackageReadOnly = f.CastlemistRoot != null && IsReadOnly(PackageInfo.FindForAssetPath(f.CastlemistRoot + "/package.json"));
            f.PoiyomiFound = PoiyomiShaders.Names.Any(n => Shader.Find(n) != null);
            f.BakeryFound = SceneSetup.FindType("ftRenderLightmap") != null || SceneSetup.FindType("BakeryPointLight") != null;
            Shader lit = Shader.Find(MaterialContext.LitShader), particle = Shader.Find(MaterialContext.ParticleShaderName);
            f.ShadersOk = lit != null && particle != null && !PoiyomiMaterials.HasErrors(lit) && !PoiyomiMaterials.HasErrors(particle);
            return f;
        }

        /// The package folder holding the assembly definition @p asmdefName (its Editor folder's parent), or null.
        public static string RootOfAssembly(string asmdefName)
        {
            foreach (string guid in AssetDatabase.FindAssets(asmdefName + " t:AssemblyDefinitionAsset"))
            {
                string p = AssetDatabase.GUIDToAssetPath(guid);
                if (Path.GetFileNameWithoutExtension(p) != asmdefName) continue;
                string dir = Path.GetDirectoryName(p).Replace('\\', '/');   // .../Editor
                return Path.GetDirectoryName(dir).Replace('\\', '/');
            }
            return null;
        }

        /// An asset path ("Assets/..." or "Packages/<name>/...") as a file path. Packages/ paths may live in
        /// Library/PackageCache or anywhere on disk; Unity's Path.GetFullPath resolves them.
        public static string Physical(string assetPath) { return Path.GetFullPath(assetPath); }

        static string ProjectDir() { return Path.GetDirectoryName(Application.dataPath); }

        static string ReadOrEmpty(string file)
        {
            try { return File.Exists(file) ? File.ReadAllText(file) : ""; }
            catch (IOException) { return ""; }
            catch (UnauthorizedAccessException) { return ""; }
        }

        static readonly Regex NameRx = new Regex("\"name\"\\s*:\\s*\"([^\"]*)\"");

        /// @p root (an asset path) holds a package.json whose name is @p name: the folder is that package alone.
        public static bool IsPackageFolder(string root, string name)
        {
            return root != null && PackageJsonName(ReadOrEmpty(Physical(root + "/package.json"))) == name;
        }

        /// The "name" in a package.json's text, or null.
        public static string PackageJsonName(string packageJson)
        {
            Match m = NameRx.Match(packageJson ?? "");
            return m.Success ? m.Groups[1].Value : null;
        }

        public static bool IsSwitchOn(string cgincText) { return SwitchOnRx.IsMatch(cgincText); }

        /// Export folders under Assets, and the textures their materials.json name that are missing. One walk of
        /// Assets; yields every so often so the window can spread it over editor updates.
        public static IEnumerator ScanExportsSteps(SetupFacts f)
        {
            var folders = new HashSet<string>(StringComparer.Ordinal);
            IEnumerator<string> files = null;
            try { files = Directory.EnumerateFiles("Assets", "*", SearchOption.AllDirectories).GetEnumerator(); }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
            if (files == null) yield break;
            int n = 0;
            while (true)
            {
                string file;
                try
                {
                    if (!files.MoveNext()) break;
                    file = files.Current;
                }
                catch (IOException) { break; }
                catch (UnauthorizedAccessException) { break; }
                if (++n % 500 == 0) yield return null;
                string name = Path.GetFileName(file);
                bool mats = name.Equals("materials.json", StringComparison.OrdinalIgnoreCase);
                if (!mats && !name.EndsWith(".avatar.json", StringComparison.OrdinalIgnoreCase)) continue;
                string dir = Path.GetDirectoryName(file).Replace('\\', '/');
                folders.Add(dir);
                f.ExportFolders = folders.Count;
                if (!mats) continue;
                ++f.ExportFilesFound;
                if (f.ExportFilesRead >= MaxExportFilesRead) continue;
                string text = null;
                try
                {
                    if (new FileInfo(file).Length <= MaxExportFileBytes) text = File.ReadAllText(file);
                }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
                if (text == null) continue;   // too big or unreadable: counted as not checked
                ++f.ExportFilesRead;
                foreach (string tex in TextureFiles(text))
                {
                    if (File.Exists(dir + "/" + tex)) continue;
                    if (f.MissingTextures++ == 0) f.FirstMissingTexture = dir + "/" + tex;
                }
                yield return null;
            }
            f.ExportFolders = folders.Count;
        }

        static readonly Regex FileRx = new Regex("\"file\"\\s*:\\s*\"((?:[^\"\\\\]|\\\\.)*)\"");
        static readonly string[] TextureExtensions = { ".png", ".tga", ".exr", ".dds" };

        /// The texture paths a materials.json names (its maps' and extras' "file" values), relative to its folder.
        public static IEnumerable<string> TextureFiles(string materialsJson)
        {
            foreach (Match m in FileRx.Matches(materialsJson))
            {
                string s = m.Groups[1].Value.Replace("\\/", "/").Replace("\\\\", "\\");
                if (TextureExtensions.Any(e => s.EndsWith(e, StringComparison.OrdinalIgnoreCase)))
                    yield return s;
            }
        }

        // ---- rows --------------------------------------------------------------------------------------------

        /// The rows the window shows, in its order. Fixes are set only where they are safe.
        public static List<CheckItem> Evaluate(SetupFacts f)
        {
            var rows = new List<CheckItem>();

            // Unity version: advice only.
            bool best = f.UnityVersion == RecommendedUnity;
            rows.Add(new CheckItem
            {
                Id = "unity", Title = "Unity " + f.UnityVersion,
                State = best ? CheckState.Ok : CheckState.Info,
                Detail = best ? "The version VRChat uses." : "Fine for plain Unity. VRChat needs Unity " + RecommendedUnity + ".",
            });

            // Where the package sits.
            bool inAssets = f.CastlemistRoot == AssetsRoot, asPackage = f.CastlemistRoot == "Packages/" + PackageName;
            bool movable = !inAssets && !asPackage && f.CastlemistIsPackageFolder && f.CastlemistRoot.StartsWith("Assets/", StringComparison.Ordinal);
            rows.Add(new CheckItem
            {
                Id = "folder", Title = "Castlemist folder",
                State = inAssets || asPackage ? CheckState.Ok : CheckState.Missing,
                Detail = inAssets ? "In " + AssetsRoot + "." : asPackage ? "Installed as a package." :
                         "It must be at " + AssetsRoot + ". Now it is at " + (f.CastlemistRoot ?? "?") + "." +
                         (movable ? "" : " Move it there by hand."),
                FixLabel = movable ? "Move it" : null,
                Fix = movable ? (Action)(() => MoveFolder("Castlemist.Editor", PackageName, f.CastlemistRoot, AssetsRoot)) : null,
            });

            rows.Add(PackageRow(f, "ugui", "Unity UI", UguiPackage, "Needed for maps."));
            rows.Add(PackageRow(f, "post", "Post Processing", PostPackage, "Needed for maps."));

            // Light Volumes, or the switch that lets the shaders go without.
            bool lv = f.Packages.Contains(LightVolumesPackage);
            bool waiting = f.EmbeddedCopyExists && f.PackageReadOnly;
            bool canSwitch = !lv && !f.LightVolumesSwitchOn && f.CastlemistRoot != null && !waiting;
            rows.Add(new CheckItem
            {
                Id = "lightvolumes", Title = "VRC Light Volumes",
                State = lv || f.LightVolumesSwitchOn ? CheckState.Ok : CheckState.Missing,
                Detail = lv ? "Installed." : f.LightVolumesSwitchOn ? "Not installed. The GW2 shaders use Unity's light probes instead." :
                         waiting ? "Not installed. Packages/" + EmbeddedFolder + " is there, but Unity is not using it yet. Restart Unity." :
                         "Not installed, so the GW2 shaders fail and materials turn pink. Install it, or use Unity's light probes instead.",
                FixLabel = canSwitch ? "Use light probes" : null,
                Fix = canSwitch ? (Action)(() => TurnOnNoLightVolumes(f.CastlemistRoot)) : null,
            });

            rows.Add(new CheckItem
            {
                Id = "shaders", Title = "GW2 shaders",
                State = f.ShadersOk ? CheckState.Ok : CheckState.Missing,
                Detail = f.ShadersOk ? "They compile." :
                         !lv && !f.LightVolumesSwitchOn ? "They don't compile. Fix VRC Light Volumes above first." :
                         "Missing or they don't compile. Look in the Console for red shader errors.",
            });

            bool vrc = VrchatPackages.Any(f.Packages.Contains);
            rows.Add(new CheckItem
            {
                Id = "vrchat", Title = "VRChat SDK", State = vrc ? CheckState.Ok : CheckState.Optional,
                Detail = vrc ? "Installed." : "Only for VRChat steps. Get it from the VRChat Creator Companion.",
            });
            bool avatarOk = f.AvatarRoot == AvatarAssetsRoot || f.AvatarRoot == "Packages/" + AvatarPackageName;
            bool avatarMovable = f.AvatarRoot != null && !avatarOk && f.AvatarIsPackageFolder && f.AvatarRoot.StartsWith("Assets/", StringComparison.Ordinal);
            rows.Add(new CheckItem
            {
                Id = "avatar", Title = "CastlemistAvatar folder",
                State = avatarOk ? CheckState.Ok : f.AvatarRoot == null ? CheckState.Optional : CheckState.Missing,
                Detail = f.AvatarRoot == null ? "Only for avatars. Add it the same way you added Castlemist." :
                         f.AvatarRoot == AvatarAssetsRoot ? "In " + AvatarAssetsRoot + "." :
                         f.AvatarRoot == "Packages/" + AvatarPackageName ? "Installed as a package." :
                         "It must be at " + AvatarAssetsRoot + ". Now it is at " + f.AvatarRoot + "." + (avatarMovable ? "" : " Move it there by hand."),
                FixLabel = avatarMovable ? "Move it" : null,
                Fix = avatarMovable ? (Action)(() => MoveFolder("Castlemist.Avatar.Editor", AvatarPackageName, f.AvatarRoot, AvatarAssetsRoot)) : null,
            });
            rows.Add(new CheckItem
            {
                Id = "poiyomi", Title = "Poiyomi", State = f.PoiyomiFound ? CheckState.Ok : CheckState.Optional,
                Detail = f.PoiyomiFound ? "Installed." : "Only if you want it instead of the GW2 shaders.",
            });
            rows.Add(new CheckItem
            {
                Id = "bakery", Title = "Bakery", State = f.BakeryFound ? CheckState.Ok : CheckState.Optional,
                Detail = f.BakeryFound ? "Installed." : "Unity's own light baker works too.",
            });

            // The exports themselves.
            if (f.ExportScanRunning)
            {
                rows.Add(new CheckItem { Id = "exports", Title = "Export folder", State = CheckState.Info, Detail = "Checking..." });
                return rows;
            }
            rows.Add(new CheckItem
            {
                Id = "exports", Title = "Export folder",
                State = f.ExportFolders > 0 ? CheckState.Ok : CheckState.Info,
                Detail = f.ExportFolders > 0 ? f.ExportFolders + " found in Assets." :
                         "None yet. Copy a whole export folder from Castlemist into Assets.",
            });
            if (f.ExportFolders > 0)
            {
                bool complete = f.ExportFilesRead >= f.ExportFilesFound;
                rows.Add(new CheckItem
                {
                    Id = "textures", Title = "Export textures",
                    State = f.MissingTextures > 0 ? CheckState.Missing : complete ? CheckState.Ok : CheckState.Info,
                    Detail = f.MissingTextures > 0 ? f.MissingTextures + " missing, like " + f.FirstMissingTexture + ". Copy the whole export folder again." :
                             complete ? "None missing." :
                             "None missing in the " + f.ExportFilesRead + " models checked. " + (f.ExportFilesFound - f.ExportFilesRead) + " more were not checked.",
                });
            }
            return rows;
        }

        static CheckItem PackageRow(SetupFacts f, string id, string title, string package, string why)
        {
            bool has = f.Packages.Contains(package);
            string err = has ? null : InstallError(package);
            return new CheckItem
            {
                Id = id, Title = title, State = has ? CheckState.Ok : CheckState.Missing,
                Detail = has ? "Installed." : err != null ? "Could not install: " + err : "Not installed. " + why,
                FixLabel = has ? null : "Install",
                Fix = has ? null : (Action)(() => AddPackage(package)),
            };
        }

        /// No row says Missing.
        public static bool Ready(IEnumerable<CheckItem> rows) { return rows.All(r => r.State != CheckState.Missing); }

        // ---- fixes -------------------------------------------------------------------------------------------

        static UnityEditor.PackageManager.Requests.AddRequest pending;
        static string pendingName;
        const string ErrorKey = "Castlemist.SetupCheck.InstallError.";

        /// A package install is running. The window greys out every fix button meanwhile.
        public static bool Installing { get { return pending != null && !pending.IsCompleted; } }

        /// The last install error for @p package in this editor session, or null.
        public static string InstallError(string package)
        {
            string s = SessionState.GetString(ErrorKey + package, "");
            return s.Length > 0 ? s : null;
        }

        public static void AddPackage(string name)
        {
            if (Installing) return;
            SessionState.EraseString(ErrorKey + name);
            pendingName = name;
            pending = UnityEditor.PackageManager.Client.Add(name);
            EditorApplication.update -= WatchInstall;
            EditorApplication.update += WatchInstall;
            Debug.Log("CASTLEMIST setup: installing " + name + ". Unity reloads when it is done.");
        }

        static void WatchInstall()
        {
            if (pending == null) { EditorApplication.update -= WatchInstall; return; }
            if (!pending.IsCompleted) return;
            EditorApplication.update -= WatchInstall;
            if (pending.Status == UnityEditor.PackageManager.StatusCode.Failure)
            {
                string msg = pending.Error != null ? pending.Error.message : "unknown error";
                SessionState.SetString(ErrorKey + pendingName, msg);
                Debug.LogError("CASTLEMIST setup: could not install " + pendingName + ": " + msg);
            }
            pending = null;
        }

        /// Moves the package folder to @p to after checking again, now, that it is still where the scan saw it
        /// and that it is the package alone (its package.json names @p packageName), and asking first.
        static void MoveFolder(string asmdefName, string packageName, string scanned, string to)
        {
            string from = RootOfAssembly(asmdefName);
            if (from == null || from != scanned || !from.StartsWith("Assets/", StringComparison.Ordinal) || !IsPackageFolder(from, packageName))
            {
                EditorUtility.DisplayDialog("Move folder", "The folder changed since the last check. Click Check again first.", "OK");
                return;
            }
            if (AssetDatabase.IsValidFolder(to) || File.Exists(Physical(to)))
            {
                EditorUtility.DisplayDialog("Move folder", to + " is already there. Move or delete one of them by hand.", "OK");
                return;
            }
            string parent = Path.GetDirectoryName(to).Replace('\\', '/');
            if (!AssetDatabase.IsValidFolder(parent))
            {
                EditorUtility.DisplayDialog("Move folder", parent + " is not there. Move the folder by hand.", "OK");
                return;
            }
            string err = AssetDatabase.ValidateMoveAsset(from, to);
            if (!string.IsNullOrEmpty(err))
            {
                EditorUtility.DisplayDialog("Move folder", "Unity can't move it: " + err, "OK");
                return;
            }
            if (!EditorUtility.DisplayDialog("Move folder", "Move " + from + " to " + to + "?\n\nEverything inside " + from + " moves with it.", "Move", "Cancel"))
                return;
            err = AssetDatabase.MoveAsset(from, to);
            Debug.Log("CASTLEMIST setup: " + (string.IsNullOrEmpty(err) ? "moved " + from + " to " + to : "could not move " + from + ": " + err));
        }

        /// The switch in CastlemistLightVolumes.cginc on, so the GW2 shaders use Unity's light probes. A package
        /// installed from a tarball is read-only: it is copied into Packages/Castlemist (Unity's "embedded"
        /// package, found by its package.json name), which then wins over the tarball. Not into
        /// Packages/<package name>: Unity sends file reads and writes there to its read-only cache copy (seen
        /// 2026-12-19). The copy is made and checked in Temp/ first and moved into Packages/ only when it is
        /// whole, so a failure leaves Packages/ as it was. Returns what happened, in a line for the Console.
        public static string TurnOnNoLightVolumes(string root)
        {
            string path = root + "/" + LightVolumesFile;
            PackageInfo pi = root.StartsWith("Packages/", StringComparison.Ordinal) ? PackageInfo.FindForAssetPath(path) : null;
            if (!IsReadOnly(pi))
            {
                string done = SetSwitch(Physical(path), out bool ok);
                if (ok) AssetDatabase.ImportAsset(path);
                return Log(done);
            }

            string embedded = Path.Combine(ProjectDir(), "Packages", EmbeddedFolder);
            if (Directory.Exists(embedded))
                return Log("Packages/" + EmbeddedFolder + " is already there, so nothing changed. If Unity still doesn't use it, restart Unity. " +
                           "If it is not Castlemist's, move it away and try again.");
            string stage = Path.Combine(ProjectDir(), "Temp", "CastlemistEmbed");
            try
            {
                if (Directory.Exists(stage)) Directory.Delete(stage, true);
                FileUtil.CopyFileOrDirectory(pi.resolvedPath, stage);
                string cginc = Path.Combine(stage, LightVolumesFile);
                string msg = SetSwitch(cginc, out bool ok);
                if (!ok) throw new IOException(msg);
                if (PackageJsonName(ReadOrEmpty(Path.Combine(stage, "package.json"))) != pi.name || !IsSwitchOn(ReadOrEmpty(cginc)))
                    throw new IOException("the copy in Temp/ did not check out");
                Directory.Move(stage, embedded);
            }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException)
            {
                try { if (Directory.Exists(stage)) Directory.Delete(stage, true); } catch (IOException) { } catch (UnauthorizedAccessException) { }
                return Log("could not turn on the light probe switch: " + e.Message + ". Packages/ was not changed.");
            }
            UnityEditor.PackageManager.Client.Resolve();
            return Log("copied the package into Packages/" + EmbeddedFolder + " with the light probe switch on. Unity switches to that copy now; " +
                       "if the check still says Missing after it reloads, restart Unity");
        }

        /// A package Unity keeps in its cache (tarball, registry, git): its files must not be changed.
        static bool IsReadOnly(PackageInfo pi)
        {
            return pi != null && pi.source != UnityEditor.PackageManager.PackageSource.Embedded &&
                   pi.source != UnityEditor.PackageManager.PackageSource.Local;
        }

        static string Log(string s) { Debug.Log("CASTLEMIST setup: " + s); return s; }

        static string SetSwitch(string file, out bool ok)
        {
            ok = false;
            if (!File.Exists(file)) return "no " + file;
            string text = File.ReadAllText(file);
            if (IsSwitchOn(text)) { ok = true; return "the light probe switch is already on"; }
            string next = SwitchLine(text);
            if (next == null) return "could not find the switch line in " + file;
            File.WriteAllText(file, next);
            ok = IsSwitchOn(File.ReadAllText(file));
            return ok ? "turned on the light probe switch in " + file + ": the GW2 shaders no longer need VRC Light Volumes"
                      : "could not change " + file;
        }

        /// @p cgincText with the "// #define CASTLEMIST_NO_LIGHT_VOLUMES" line turned on, or null without it.
        public static string SwitchLine(string cgincText)
        {
            int i = cgincText.IndexOf(SwitchOff, StringComparison.Ordinal);
            if (i < 0) return null;
            return cgincText.Substring(0, i) + SwitchOn + cgincText.Substring(i + SwitchOff.Length);
        }

        /// Batch mode: -executeMethod Castlemist.SetupCheck.Batch prints one "SETUP <id> <state>: <detail>" line per row
        /// and "SETUP ready=<bool>". It changes nothing.
        public static void Batch()
        {
            List<CheckItem> rows = Evaluate(Gather());
            foreach (CheckItem r in rows) Debug.Log("SETUP " + r.Id + " " + r.State + ": " + r.Title + ". " + r.Detail);
            Debug.Log("SETUP ready=" + Ready(rows));
        }

        /// Batch mode: the "Use light probes" fix (-executeMethod Castlemist.SetupCheck.BatchUseLightProbes).
        public static void BatchUseLightProbes()
        {
            string root = RootOfAssembly("Castlemist.Editor");
            Debug.Log("SETUP fix: " + (root != null ? TurnOnNoLightVolumes(root) : "no Castlemist folder"));
        }
    }
}
