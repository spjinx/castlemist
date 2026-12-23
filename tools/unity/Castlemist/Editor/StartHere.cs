// castlemist: Castlemist > Start Here (2026-12-19, Unity onboarding U2). One small window that walks a new user
// through the five steps of docs/unity/, in order: Setup check, Import, Avatar, Shaders, Upload prep. Each step
// shows done or not yet, and its buttons run the existing menu commands (they stay in the menu as they are).
// Owner-only flows (warclaw, weapon fitting, bodyfit, map transfer) are left out on purpose. The words follow the
// guide's style rule: short, plain, about a 6th-grade reading level.
//
// Review fixes (2026-12-19): the window never walks the project or the scene in one go. The export scan and the
// scene scan run a few milliseconds per editor update (EditorApplication.update) and say "Checking..." until done.
// The Import and Avatar steps judge the model selected now (cached when the selection changes), not any model in
// the project. The scene's numbers are scanned again when the scene changes, and the exports when the project
// changes. Shaders counts what Lock really locks (ShaderLock.IsLockable / LockSkips); its Unlock button unlocks
// this scene's materials only. Shrink Map changes Player Settings only when its box is ticked.
using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public class StartHere : EditorWindow
    {
        // The commands the steps run (their menu paths, unchanged).
        const string ImportWorld = "Castlemist/Import World...";
        const string ImportNpc = "Castlemist/Import NPC Model Folder (at the Scene view)...";
        const string Humanoid = "Castlemist/Avatar/Import Humanoid from Manifest (selected avatar .fbx)";
        const string Locomotion = "Castlemist/Avatar/Build GW2 Locomotion (selected avatar .fbx)";
        const string VrcMenu = "Castlemist/Avatar/Make GW2 Parameters and Menu (selected avatar .fbx)";
        const string AddToAvatar = "Castlemist/Avatar/Add GW2 to Selected Avatar";
        const string Lock = "Castlemist/Lock GW2 Materials (open scene)";
        const string Compress = "Castlemist/Avatar/Compress Selected Avatar for Upload";
        const string VrcPanel = "VRChat SDK/Show Control Panel";
        const int MaxTexture = 2048;
        const string NeedsVrchat = "Needs the VRChat SDK.";
        const double BudgetMs = 8, SceneSettleSeconds = 1.5, ProjectSettleSeconds = 3;

        SetupFacts facts = new SetupFacts();
        List<CheckItem> rows = new List<CheckItem>();
        HashSet<string> menus = new HashSet<string>(StringComparer.Ordinal);
        IEnumerator exportJob, sceneJob;
        double sceneDirtyAt = -1, projectDirtyAt = -1;

        // The selection, read when it changes.
        string selFbx;
        bool selSetUp, selIsAvatar, selHumanoid;

        // The open scene, filled in by sceneJob.
        bool sceneDone, mapOpen;
        int lockable, locked, bigTextures, sceneTextures;

        bool shrinkStaticBatching;
        readonly bool[] open = { true, false, false, false, false };
        Vector2 scroll;
        GUIStyle wrap, small, bold;

        [MenuItem("Castlemist/Start Here", false, -100)]
        public static void Open()
        {
            var w = GetWindow<StartHere>(false, "Castlemist", true);
            w.minSize = new Vector2(360, 300);
        }

        void OnEnable()
        {
            menus = new HashSet<string>(TypeCache.GetMethodsWithAttribute<MenuItem>()
                .SelectMany(m => m.GetCustomAttributes(typeof(MenuItem), false).Cast<MenuItem>())
                .Where(a => !a.validate).Select(a => a.menuItem), StringComparer.Ordinal);
            Selection.selectionChanged += OnSelection;
            EditorSceneManager.activeSceneChangedInEditMode += OnSceneSwitched;
            EditorSceneManager.sceneOpened += OnSceneOpened;
            EditorSceneManager.sceneClosed += OnSceneClosed;
            EditorApplication.hierarchyChanged += OnHierarchy;
            EditorApplication.projectChanged += OnProject;
            EditorApplication.update += Tick;
            Refresh();
            OnSelection();
            open[0] = !SetupCheck.Ready(rows);
            if (!open[0]) open[1] = true;
        }

        void OnDisable()
        {
            Selection.selectionChanged -= OnSelection;
            EditorSceneManager.activeSceneChangedInEditMode -= OnSceneSwitched;
            EditorSceneManager.sceneOpened -= OnSceneOpened;
            EditorSceneManager.sceneClosed -= OnSceneClosed;
            EditorApplication.hierarchyChanged -= OnHierarchy;
            EditorApplication.projectChanged -= OnProject;
            EditorApplication.update -= Tick;
            exportJob = sceneJob = null;
        }

        void OnSceneSwitched(UnityEngine.SceneManagement.Scene a, UnityEngine.SceneManagement.Scene b) { ScanScene(); }
        void OnSceneOpened(UnityEngine.SceneManagement.Scene s, OpenSceneMode m) { ScanScene(); }
        void OnSceneClosed(UnityEngine.SceneManagement.Scene s) { ScanScene(); }
        void OnHierarchy() { sceneDirtyAt = EditorApplication.timeSinceStartup; }
        void OnProject() { projectDirtyAt = EditorApplication.timeSinceStartup; }

        // A big project has tens of thousands of export files: on focus, scan again only every 30 s, unless the
        // project changed. Opening the window, its buttons and Check again always scan.
        double lastRefresh;
        void OnFocus()
        {
            if (EditorApplication.timeSinceStartup - lastRefresh > 30) Refresh();
            else OnSelection();
        }

        /// The setup facts now, and the export and scene scans started again.
        void Refresh()
        {
            lastRefresh = EditorApplication.timeSinceStartup;
            projectDirtyAt = -1;
            facts = SetupCheck.GatherQuick();
            facts.ExportScanRunning = true;
            rows = SetupCheck.Evaluate(facts);
            exportJob = ExportScan(facts);
            ScanScene();
        }

        IEnumerator ExportScan(SetupFacts f)
        {
            IEnumerator steps = SetupCheck.ScanExportsSteps(f);
            while (steps.MoveNext()) yield return null;
            f.ExportScanRunning = false;
            if (f == facts) rows = SetupCheck.Evaluate(f);
        }

        void ScanScene()
        {
            sceneDirtyAt = -1;
            sceneDone = false;
            sceneJob = SceneScan();
            Repaint();
        }

        /// Runs the scans a few milliseconds per editor update, and starts them again once the scene or the
        /// project has been quiet for a moment after a change.
        void Tick()
        {
            double now = EditorApplication.timeSinceStartup;
            if (projectDirtyAt >= 0 && now - projectDirtyAt > ProjectSettleSeconds) Refresh();
            else if (sceneDirtyAt >= 0 && now - sceneDirtyAt > SceneSettleSeconds) ScanScene();
            if (exportJob == null && sceneJob == null) return;
            var sw = Stopwatch.StartNew();
            while (sw.Elapsed.TotalMilliseconds < BudgetMs)
            {
                if (exportJob != null) { if (!exportJob.MoveNext()) exportJob = null; }
                else if (sceneJob != null) { if (!sceneJob.MoveNext()) sceneJob = null; }
                else break;
            }
            Repaint();
        }

        /// The selected .fbx and whether it is set up (cheap: one importer and its folder's file names).
        void OnSelection()
        {
            selFbx = ModelSetup.SelectedFbx();
            selSetUp = selIsAvatar = selHumanoid = false;
            if (selFbx != null)
            {
                selSetUp = ModelSetup.LooksSetUp(selFbx);
                selIsAvatar = ModelSetup.IsAvatarManifest(selFbx.Substring(0, selFbx.Length - 4) + ".avatar.json");
                selHumanoid = AssetImporter.GetAtPath(selFbx) is ModelImporter mi && mi.animationType == ModelImporterAnimationType.Human;
            }
            Repaint();
        }

        /// The open scene: a GW2 map? its lockable GW2 materials locked? its textures small enough? In steps.
        IEnumerator SceneScan()
        {
            mapOpen = ImmersiveLighting.EnvRoot() != null;
            Renderer[] renderers = Object.FindObjectsByType<Renderer>(FindObjectsInactive.Include, FindObjectsSortMode.None);
            yield return null;
            ShaderLock.ForgetClips();
            var lockMats = new HashSet<Material>();
            var animated = new HashSet<Material>();
            var seen = new HashSet<Material>();
            var texs = new HashSet<Texture>();
            for (int i = 0; i < renderers.Length; ++i)
            {
                if (i % 50 == 49) yield return null;
                Renderer r = renderers[i];
                if (r == null) continue;
                bool particle = r is ParticleSystemRenderer;
                bool skip = !particle && ShaderLock.LockSkips(r);
                foreach (Material m in r.sharedMaterials)
                {
                    if (m == null) continue;
                    if (!particle && ShaderLock.IsLockable(m)) (skip ? animated : lockMats).Add(m);
                    if (!seen.Add(m)) continue;
                    foreach (int id in m.GetTexturePropertyNameIDs())
                    {
                        Texture t = m.GetTexture(id);
                        if (t != null) texs.Add(t);
                    }
                }
            }
            // As Lock: a material shared by static and animated objects stays unlocked.
            lockMats.ExceptWith(animated);
            int nLocked = lockMats.Count(m => m != null && !string.IsNullOrEmpty(m.GetTag(ShaderLock.Tag, false, "")));
            int nBig = 0, nTex = 0, k = 0;
            foreach (Texture t in texs)
            {
                if (++k % 100 == 0) yield return null;
                if (t == null || !(AssetImporter.GetAtPath(AssetDatabase.GetAssetPath(t)) is TextureImporter ti)) continue;
                ++nTex;
                if (ti.maxTextureSize > MaxTexture && Mathf.Max(t.width, t.height) > MaxTexture) ++nBig;
            }
            lockable = lockMats.Count;
            locked = nLocked;
            bigTextures = nBig;
            sceneTextures = nTex;
            sceneDone = true;
        }

        void OnGUI()
        {
            wrap = wrap ?? new GUIStyle(EditorStyles.wordWrappedLabel);
            small = small ?? new GUIStyle(EditorStyles.wordWrappedMiniLabel);
            scroll = EditorGUILayout.BeginScrollView(scroll);
            EditorGUILayout.LabelField("Bring Castlemist exports into Unity, one step at a time.", wrap);
            EditorGUILayout.Space(4);

            bool ready = SetupCheck.Ready(rows);
            if (Step(0, "1. Setup check", ready, ready ? (facts.ExportScanRunning ? "Checking..." : "Ready") : "Something is missing"))
            {
                foreach (CheckItem r in rows) CheckRow(r);
                using (new EditorGUILayout.HorizontalScope())
                {
                    GUILayout.FlexibleSpace();
                    if (SetupCheck.Installing) GUILayout.Label("Installing...", EditorStyles.miniLabel);
                    using (new EditorGUI.DisabledScope(SetupCheck.Installing))
                        if (GUILayout.Button("Check again", GUILayout.Width(100))) Refresh();
                }
            }

            bool importDone = selFbx != null ? selSetUp : mapOpen;
            string importStatus = selFbx != null ? (selSetUp ? "This model is set up" : "This model is not set up") :
                                  !sceneDone ? "Checking..." : mapOpen ? "A map is open" : "Not yet";
            if (Step(1, "2. Import", importDone, importStatus))
            {
                Note("First copy the whole export folder into Assets.");
                Action(ModelSetup.MenuPath, "Set Up Selected Model",
                       selFbx != null ? "A model or prop: " + Path.GetFileName(selFbx) : "A model or prop. Click its .fbx in the Project window first.", selFbx != null);
                Action(ImportWorld, "Import World...", "A whole map. Always use this for a map: dragging its models into the scene leaves props white.");
                Action(ImportNpc, "Import NPC Folder...", "An NPC.", mapOpen, mapOpen ? null : "Open its map's scene first.");
            }

            bool hasAvatar = menus.Contains(Humanoid);
            bool avatarDone = selIsAvatar && selHumanoid;
            string avatarStatus = !selIsAvatar ? "Select your avatar's .fbx" : selHumanoid ? "Humanoid" : "Not humanoid yet";
            if (Step(2, "3. Avatar", avatarDone, avatarStatus))
            {
                if (!hasAvatar) Note("Add CastlemistAvatar first, the same way you added Castlemist.");
                else
                {
                    Note("Click your avatar's .fbx in the Project window. Then click these in order.");
                    Action(Humanoid, "1. Make Humanoid", "Sets up the bones from the export.");
                    Action(Locomotion, "2. Add GW2 Moves", "Makes the GW2 animator.");
                    Action(VrcMenu, "3. Make VRChat Menu", "VRChat only.", missing: NeedsVrchat);
                    Action(AddToAvatar, "4. Add GW2 to Avatar", "VRChat only. Also select the avatar in the scene.", missing: NeedsVrchat);
                }
            }

            bool allLocked = sceneDone && lockable > 0 && locked == lockable;
            string lockStatus = !sceneDone ? "Checking..." : lockable == 0 ? "No GW2 materials to lock in this scene" : locked + " of " + lockable + " locked";
            if (Step(3, "4. Shaders", allLocked, lockStatus))
            {
                Note("Lock the GW2 materials before you upload. It removes the parts they don't use, so they draw faster.");
                Action(Lock, "Lock GW2 Materials", "This scene's.", sceneDone && lockable > locked);
                Button("Unlock", "This scene's. To change a locked material: unlock, change it, then lock again.", sceneDone && locked > 0, () =>
                {
                    Debug.Log("CASTLEMIST " + ShaderLock.Unlock(ShaderLock.SceneMaterials()));
                });
            }

            bool smallEnough = sceneDone && sceneTextures > 0 && bigTextures == 0;
            string sizeStatus = !sceneDone ? "Checking..." : sceneTextures == 0 ? "Nothing in this scene" : bigTextures == 0 ? "No big textures" : bigTextures + " big textures";
            if (Step(4, "5. Upload prep", smallEnough, sizeStatus))
            {
                Note("Make the upload smaller, then check its size.");
                Button("Shrink Map", "A map: smaller textures and meshes in its folder.", mapOpen, () =>
                {
                    Debug.Log("CASTLEMIST " + BuildSize.Optimize(shrinkStaticBatching, true, true));
                }, mapOpen ? null : "Open a map's scene first.");
                using (new EditorGUILayout.HorizontalScope())
                {
                    GUILayout.Space(14);
                    shrinkStaticBatching = EditorGUILayout.ToggleLeft(
                        new GUIContent("Also turn off static batching", "Changes Player Settings for the whole project, not just this map."),
                        shrinkStaticBatching, small);
                }
                if (menus.Contains(Compress)) Action(Compress, "Compress Avatar", "VRChat only. Select the avatar first.");
                if (menus.Contains(VrcPanel)) Action(VrcPanel, "Check Size", "VRChat only. The Builder tab shows the size and any limit you are over.");
                else Note("Size: the VRChat SDK's Builder tab shows it.");
            }
            EditorGUILayout.EndScrollView();
        }

        bool Step(int i, string title, bool done, string status)
        {
            EditorGUILayout.Space(2);
            using (new EditorGUILayout.HorizontalScope(EditorStyles.helpBox))
            {
                GUILayout.Label(EditorGUIUtility.IconContent(done ? "TestPassed" : "TestNormal"), GUILayout.Width(18), GUILayout.Height(18));
                open[i] = EditorGUILayout.Foldout(open[i], title, true, bold ?? (bold = new GUIStyle(EditorStyles.foldout) { fontStyle = FontStyle.Bold }));
                GUILayout.FlexibleSpace();
                GUILayout.Label(status, EditorStyles.miniLabel);
            }
            return open[i];
        }

        void CheckRow(CheckItem r)
        {
            string icon = r.State == CheckState.Ok ? "TestPassed" : r.State == CheckState.Missing ? "TestFailed" :
                          r.State == CheckState.Info ? "console.infoicon.sml" : "TestNormal";
            using (new EditorGUILayout.HorizontalScope())
            {
                GUILayout.Space(14);
                GUILayout.Label(EditorGUIUtility.IconContent(icon), GUILayout.Width(18), GUILayout.Height(18));
                using (new EditorGUILayout.VerticalScope())
                {
                    EditorGUILayout.LabelField(r.Title, EditorStyles.miniBoldLabel);
                    EditorGUILayout.LabelField(r.Detail, small);
                }
                if (r.Fix != null)
                    using (new EditorGUI.DisabledScope(SetupCheck.Installing))
                        if (GUILayout.Button(r.FixLabel, GUILayout.Width(110)))
                        {
                            r.Fix();
                            Refresh();
                            GUIUtility.ExitGUI();
                        }
            }
        }

        void Note(string text)
        {
            using (new EditorGUILayout.HorizontalScope())
            {
                GUILayout.Space(14);
                EditorGUILayout.LabelField(text, small);
            }
        }

        /// A button for one menu command, with a short line under it. Greyed out when @p enabled is false or the
        /// command is not in this project; @p why (or @p missing, for a missing command) then says why.
        void Action(string menu, string label, string text, bool enabled = true, string why = null, string missing = null)
        {
            bool exists = menus.Contains(menu);
            Button(label, !exists ? missing ?? "Not in this project." : text, exists && enabled, () => EditorApplication.ExecuteMenuItem(menu), exists ? why : null);
        }

        /// A button that runs @p run, then scans again.
        void Button(string label, string text, bool enabled, Action run, string why = null)
        {
            using (new EditorGUILayout.HorizontalScope())
            {
                GUILayout.Space(14);
                bool clicked;
                using (new EditorGUI.DisabledScope(!enabled))
                    clicked = GUILayout.Button(label, GUILayout.Width(170));
                string line = why != null ? (text != null ? text + " " + why : why) : text;
                if (line != null) EditorGUILayout.LabelField(line, small);
                if (clicked)
                {
                    run();
                    OnSelection();
                    Refresh();
                    GUIUtility.ExitGUI();
                }
            }
        }
    }
}
