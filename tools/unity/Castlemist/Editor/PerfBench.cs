// castlemist: G3-T2 Tier A world-only frame-time bench (Editor play mode, ClientSim, mono).
//
//   Castlemist ▸ Perf ▸ Run Tier A Bench (play mode)      the open scene, profile = the QualitySettings level name
//   Castlemist ▸ Perf ▸ Write Spawn Pose Template           writes CastlemistReports/<mapFileId>/perf-poses.template.json
//     (outside Assets: copy it to <export>/perf/poses.json yourself; the export folder is never written)
//   Unity.exe -batchmode -projectPath <project> -executeMethod Castlemist.BatchEntry.RunPerfBench
//     -castlemistScene Assets/<export>/<scene>.unity [-castlemistPerfProfile <label>] -logFile -
//     (no -quit: the bench exits the editor itself, 0 only for a complete run; no -nographics: nothing renders
//     without a graphics device. Play mode in batchmode is UNVERIFIED for this project.)
//
// It reads <export>/perf/poses.json (tools/world/castlemist-perf-poses.schema.json) beside the open scene's
// manifest.json, enters Play mode, and for each pose places the view (the ClientSim local player through
// VRCPlayerApi by reflection, or the main camera), waits settleSeconds, then records `frames` frames (>= 300):
//   CPU   ProfilerRecorder on the markers of Diagnostics/guildstone-profiler-marker-inventory.json (Markers below),
//         resolved by name in this session; a marker that does not resolve is "unavailable", never 0.
//   FTM   FrameTimingManager: CPU frame, main thread, render thread, present wait and GPU frame time. Only frames
//         with a non-zero value count; none at all is "unavailable" with the reason (GPU time in the Editor on
//         Unity 2022.3 / D3D11 is UNVERIFIED; Frame Timing Stats is read, never switched on here). Records arrive
//         frames late and carry no frame index: they are polled every update and attributed by their own capture
//         timestamp to the rendered frame they belong to (PerfStats.cs FtmWindow, FtmClock); only a frame that was
//         sampled with a verified view counts. When the timestamps cannot be compared with the bench's clock the
//         attribution is "unavailable", never guessed. The pose is held through a drain after its last CPU sample
//         so its own records arrive before the next pose is placed.
//   counts batches, SetPass calls, triangles, draw calls, GC bytes per frame; visible renderers once per pose,
//         after recording (Renderer.isVisible: any camera, Scene view and shadow casters included).
// The benchmark camera (Camera.main, else "PlayerCamera", else the first camera; the report names it and its output,
// the screen display or a render texture) is the one whose view is read. The view is held from placement to the end of
// the drain: a camera pose is re-applied to the benchmark camera at its pre-cull (after ClientSim's own camera update)
// on every frame; the ClientSim player gets movement speeds 0 and gravity 0 while the bench runs, and Immobilize only
// when its prior state could be read (PerfImmobilize); each setting is restored on its own after. CPU samples are taken
// at the benchmark camera's post-render and paired with the rendered frame they describe (PerfFrames): that frame's
// view (and, player-eye, the player's feet) is checked (PerfHold) against the requested pose. A frame with no
// post-render, with another camera replacing the same output (PerfCameras), off the requested placement, or with a view
// that moved makes the pose incomplete.
// It writes CastlemistReports/<mapFileId>/perf/<profile>_<yyyy-MM-dd-HHmmss>[_<k>].json (created new, never over an
// existing report) with "tier":"A" and a run "status": complete only when every pose recorded all its frames with
// the view held; otherwise incomplete, or aborted (Play mode ended, a timeout, a domain reload). A batch run exits 0
// only for a complete run. The next import report lists the newest complete run per profile. Nothing here names a
// project path or a scene. The pending request survives the domain reload of entering Play mode through
// SessionState; a domain reload during a run aborts it (recorders disposed, player restored, partial report
// written as aborted) and the next domain leaves Play mode and, in batch, exits 1.
//
// Editor tooling only (Castlemist.Editor, Editor platform): nothing here ships in a world or on an avatar.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using Unity.Profiling;
using Unity.Profiling.LowLevel.Unsafe;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static class PerfBench
    {
        /// Series key, marker name and category as the inventory lists them, and whether the frame's samples are summed.
        sealed class Marker
        {
            public string Key, Name, Category;
            public bool Time, Sum;
            public Marker(string key, string name, string category, bool time, bool sum) { Key = key; Name = name; Category = category; Time = time; Sum = sum; }
        }

        // Every name and category below is in tools/unity/Diagnostics/guildstone-profiler-marker-inventory.json (the
        // owner's, not in git; listed from a VRChat 2022.3 world project,
        // ClientSim play mode). The inventory has no render-thread total and no visible-renderer counter, so the render
        // thread comes from FrameTimingManager and visible renderers are counted once per pose.
        static readonly Marker[] Markers =
        {
            new Marker("mainThreadMs", "Main Thread", "Internal", true, false),
            new Marker("playerLoopMs", "PlayerLoop", "PlayerLoop", true, false),
            new Marker("cameraRenderMs", "Camera.Render", "Render", true, true),
            new Marker("lodMs", "LOD.ComputeLOD", "Render", true, true),
            new Marker("gfxWaitForPresentMs", "Gfx.WaitForPresentOnGfxThread", "Render", true, true),
            new Marker("waitForTargetFpsMs", "WaitForTargetFPS", "VSync", true, true),
            new Marker("udonManagedUpdateMs", "UdonBehaviour.ManagedUpdate()", "Scripts", true, true),
            new Marker("udonManagedLateUpdateMs", "UdonBehaviour.ManagedLateUpdate()", "Scripts", true, true),
            new Marker("udonManagedFixedUpdateMs", "UdonBehaviour.ManagedFixedUpdate()", "Scripts", true, true),
            new Marker("udonPostLateUpdateMs", "UdonBehaviour.PostLateUpdate()", "Scripts", true, true),
            new Marker("batches", "Batches Count", "Render", false, false),
            new Marker("setPassCalls", "SetPass Calls Count", "Render", false, false),
            new Marker("triangles", "Triangles Count", "Render", false, false),
            new Marker("drawCalls", "Draw Calls Count", "Render", false, false),
            new Marker("gcAllocBytes", "GC Allocated In Frame", "Memory", false, false),
        };

        static readonly string[] FtmKeys = { "ftmCpuFrameMs", "ftmMainThreadMs", "renderThreadMs", "ftmPresentWaitMs", "gpuMs" };
        static readonly string[] FtmFields = { "cpuFrameTime", "cpuMainThreadFrameTime", "cpuRenderThreadFrameTime", "cpuMainThreadPresentWaitTime", "gpuFrameTime" };

        const string KeyPending = "Castlemist.PerfBench.Pending";     // scene|poses|profile|batch|time while waiting for Play mode
        const string KeyActive = "Castlemist.PerfBench.Active";       // scene|profile|batch while a run is in progress
        const string KeyInterrupted = "Castlemist.PerfBench.Interrupted"; // set before a domain reload aborts a run
        const string KeyBatchExit = "Castlemist.PerfBench.BatchExit"; // exit code to leave the editor with, batch only
        const string KeyDeadline = "Castlemist.PerfBench.Deadline";   // timeSinceStartup after which a batch run gives up
        const string KeyLast = "Castlemist.PerfBench.Last";           // the last report path or error
        /// Seconds to wait for ClientSim's local player after entering Play mode.
        const double PlayerWaitSeconds = 60;
        /// A pending run older than this when Play mode starts is dropped (Play mode failed to start, e.g. compile
        /// errors, and the user entered it by hand later).
        const double PendingMaxAgeSeconds = 600;
        /// After a batch run has finished (or been aborted), the editor is left at most this long to reach Edit mode.
        const double ExitGraceSeconds = 60;

        [MenuItem("Castlemist/Perf/Run Tier A Bench (play mode)")]
        static void Menu()
        {
            string err = Begin(null, false);
            if (err != null) Debug.LogError("CASTLEMIST PERF " + err);
        }

        [MenuItem("Castlemist/Perf/Write Spawn Pose Template (CastlemistReports)")]
        static void SpawnPoseMenu() { Debug.Log("CASTLEMIST PERF " + WriteSpawnPose()); }

        /// The open scene's export folder (Assets/...; the folder that holds manifest.json), or null.
        public static string ExportRoot()
        {
            string root = Path.GetDirectoryName(EditorSceneManager.GetActiveScene().path)?.Replace('\\', '/');
            return !string.IsNullOrEmpty(root) && File.Exists(root + "/manifest.json") ? root : null;
        }

        /// Starts a run on the open scene. profile null: the QualitySettings level name. Returns null or why not.
        public static string Begin(string profile, bool batch)
        {
            string root = ExportRoot();
            if (root == null) return "the open scene is not in a castlemist export folder (no manifest.json beside it)";
            string posesPath = root + "/perf/poses.json";
            if (!File.Exists(posesPath)) return "no " + posesPath + " (Castlemist ▸ Perf ▸ Write Spawn Pose Template writes one under CastlemistReports to copy there; schema tools/world/castlemist-perf-poses.schema.json)";
            PerfPoses poses;
            try { poses = PerfPoses.Parse(File.ReadAllText(posesPath)); }
            catch (FormatException e) { return posesPath + ": " + e.Message; }
            long manifestId = WorldManifest.Parse(File.ReadAllText(root + "/manifest.json")).MapFileId;
            if (manifestId != poses.MapFileId) return posesPath + ": map.fileId " + poses.MapFileId + " is not the manifest's " + manifestId;
            if (string.IsNullOrEmpty(profile)) profile = QualitySettings.names[QualitySettings.GetQualityLevel()];
            if (EditorApplication.isPlaying) return "stop Play mode first: the bench enters it itself";
            if (run != null || SessionState.GetString(KeyActive, "").Length > 0) return "a bench run is already in progress";
            if (!batch && !EditorSceneManager.SaveCurrentModifiedScenesIfUserWantsTo()) return "cancelled";
            SessionState.EraseString(KeyInterrupted);
            SessionState.SetString(KeyPending, string.Join("|", EditorSceneManager.GetActiveScene().path, posesPath, profile.Replace("|", "-"), batch ? "1" : "0",
                EditorApplication.timeSinceStartup.ToString("R", CultureInfo.InvariantCulture)));
            if (batch)
            {
                double limit = poses.Poses.Sum(p => PoseLimitSeconds(p)) + PlayerWaitSeconds + 300;
                SessionState.SetString(KeyDeadline, (EditorApplication.timeSinceStartup + limit).ToString("R", CultureInfo.InvariantCulture));
                // Hook() registers it again after a domain reload; this covers Enter Play Mode Options without one.
                EditorApplication.update -= Watchdog;
                EditorApplication.update += Watchdog;
            }
            Debug.Log("CASTLEMIST PERF entering Play mode: " + poses.Poses.Count + " pose(s) from " + posesPath + ", profile " + profile);
            EditorApplication.isPlaying = true;
            return null;
        }

        /// The longest a pose may take: its settle time, 120 s, and 0.1 s a frame (10 fps). A guard, not a target.
        static double PoseLimitSeconds(PerfPose p) { return p.SettleSeconds + 120 + p.Frames * 0.1; }

        /// Writes CastlemistReports/<mapFileId>/perf-poses.template.json with one "spawn" pose at the scene's Spawn
        /// object, for the owner to copy to <export>/perf/poses.json and extend. It never writes under Assets and
        /// never overwrites a template.
        public static string WriteSpawnPose()
        {
            string root = ExportRoot();
            if (root == null) return "spawn pose: the open scene is not in a castlemist export folder";
            Transform spawn = Object.FindObjectsByType<Transform>(FindObjectsInactive.Include, FindObjectsSortMode.None)
                .Where(t => t.name == "Spawn" && t.gameObject.scene == EditorSceneManager.GetActiveScene()).OrderBy(t => t.GetInstanceID()).FirstOrDefault();
            if (spawn == null) return "spawn pose: no Spawn object in the scene";
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(root + "/manifest.json"));
            Vector3 p = spawn.position;
            // 8 s settle: the value the owner's CpuHotspotBench used. 300 frames: the minimum the schema allows.
            string json = "{\n  \"format\": \"castlemist-perf-poses\",\n  \"version\": 1,\n  \"map\": { \"fileId\": " + m.MapFileId +
                          " },\n  \"frameBudgetMs\": null,\n  \"poses\": [\n    { \"name\": \"spawn\", \"position\": [" +
                          PerfStats.Num(p.x) + ", " + PerfStats.Num(p.y) + ", " + PerfStats.Num(p.z) + "], \"yaw\": " + PerfStats.Num(Yaw(spawn.eulerAngles.y)) +
                          ", \"pitch\": 0, \"height\": \"player-eye\", \"settleSeconds\": 8, \"frames\": " + PerfPoses.MinFrames +
                          ", \"note\": \"the scene's Spawn object\" }\n  ]\n}\n";
            string dir = ImportReport.ReportDir(m.MapFileId);
            Directory.CreateDirectory(dir);
            string path = dir + "/perf-poses.template.json";
            try
            {
                using (var fs = new FileStream(path, FileMode.CreateNew, FileAccess.Write))
                {
                    byte[] bytes = new UTF8Encoding(false).GetBytes(json);
                    fs.Write(bytes, 0, bytes.Length);
                }
            }
            catch (IOException) when (File.Exists(path)) { return "spawn pose: " + path + " exists (it is never overwritten); copy it to " + root + "/perf/poses.json"; }
            return "spawn pose template written: " + path + "; copy it to " + root + "/perf/poses.json and add poses by hand";
        }

        static float Yaw(float y) { return y > 180 ? y - 360 : y; }

        // ------------------------------------------------------------------ Play mode side

        [InitializeOnLoadMethod]
        static void Hook()
        {
            EditorApplication.playModeStateChanged -= OnPlayMode;
            EditorApplication.playModeStateChanged += OnPlayMode;
            AssemblyReloadEvents.beforeAssemblyReload -= OnBeforeAssemblyReload;
            AssemblyReloadEvents.beforeAssemblyReload += OnBeforeAssemblyReload;
            if (!string.IsNullOrEmpty(SessionState.GetString(KeyDeadline, "")))
            {
                EditorApplication.update -= Watchdog;
                EditorApplication.update += Watchdog;
            }
            // A run the previous domain was in the middle of: its state died with that domain. The reload handler
            // aborted it (report marked aborted) when it could; either way leave Play mode and fail a batch run.
            string active = SessionState.GetString(KeyActive, "");
            string interrupted = SessionState.GetString(KeyInterrupted, "");
            if (run == null && (active.Length > 0 || interrupted.Length > 0))
            {
                SessionState.EraseString(KeyActive);
                SessionState.EraseString(KeyInterrupted);
                string why = "a bench run was interrupted by a domain reload (" + (interrupted.Length > 0 ? interrupted : "no abort handler ran; no report") + ")";
                Debug.LogError("CASTLEMIST PERF " + why);
                SessionState.SetString(KeyLast, why);
                if (active.EndsWith("|1", StringComparison.Ordinal) || SessionState.GetString(KeyDeadline, "").Length > 0) SessionState.SetString(KeyBatchExit, "1");
                else if (EditorApplication.isPlaying) EditorApplication.delayCall += () => { if (EditorApplication.isPlaying) EditorApplication.isPlaying = false; };
            }
            // A finished or aborted batch run whose editor is already back in Edit mode: exit now.
            if (SessionState.GetString(KeyBatchExit, "").Length > 0)
                EditorApplication.delayCall += () =>
                {
                    if (EditorApplication.isPlaying) EditorApplication.isPlaying = false;   // EnteredEditMode exits
                    else ExitBatch();
                };
            // Domain reload off (Enter Play Mode Options): EnteredPlayMode may already have happened.
            if (EditorApplication.isPlaying && run == null && !string.IsNullOrEmpty(SessionState.GetString(KeyPending, "")))
                EditorApplication.delayCall += StartRun;
        }

        static void OnPlayMode(PlayModeStateChange s)
        {
            if (s == PlayModeStateChange.EnteredPlayMode && !string.IsNullOrEmpty(SessionState.GetString(KeyPending, ""))) StartRun();
            else if (s == PlayModeStateChange.ExitingPlayMode && run != null) Finish("aborted: Play mode ended before the last pose");
            else if (s == PlayModeStateChange.EnteredEditMode)
            {
                SessionState.EraseString(KeyPending);   // a pending run whose Play mode never started is dropped
                ExitBatch();
            }
        }

        static void ExitBatch()
        {
            string code = SessionState.GetString(KeyBatchExit, "");
            if (code.Length == 0) return;
            SessionState.EraseString(KeyBatchExit);
            SessionState.EraseString(KeyDeadline);
            EditorApplication.Exit(code == "0" ? 0 : 1);
        }

        /// Scripts are about to reload (a recompile, or an asset refresh): everything this run holds dies with the
        /// domain. Abort it now, synchronously: recorders disposed, player restored, partial report written.
        static void OnBeforeAssemblyReload()
        {
            if (run == null) return;
            SessionState.SetString(KeyInterrupted, "scripts reloaded during the run; the partial report is marked aborted");
            Finish("aborted: scripts were reloaded (domain reload) during the run");
        }

        static void Watchdog()
        {
            string d = SessionState.GetString(KeyDeadline, "");
            if (d.Length == 0) { EditorApplication.update -= Watchdog; return; }
            if (EditorApplication.timeSinceStartup < double.Parse(d, CultureInfo.InvariantCulture)) return;
            if (run != null)
            {
                // Through the one finish path: recorders, player, partial report; then a short grace to reach Edit mode.
                Debug.LogError("CASTLEMIST PERF batch run timed out");
                SessionState.SetString(KeyDeadline, (EditorApplication.timeSinceStartup + ExitGraceSeconds).ToString("R", CultureInfo.InvariantCulture));
                Finish("aborted: the batch deadline passed");
                return;
            }
            Debug.LogError("CASTLEMIST PERF batch run timed out" + (SessionState.GetString(KeyBatchExit, "").Length > 0 ? " leaving Play mode" : ""));
            SessionState.EraseString(KeyDeadline);
            EditorApplication.Exit(1);
        }

        sealed class Run
        {
            public string Scene, PosesPath, Profile, Root;
            public bool Batch;
            public PerfPoses Poses;
            public int Stage = -1;          // -1: waiting for the player
            public double Phase;            // timeSinceStartup when the current phase began
            public bool Recording, Draining;
            public int LastFrame = -1;
            public object Player;           // VRCPlayerApi, by reflection; null in camera placement
            public float Gravity = float.NaN;
            public Vector3 OriginalPos;
            public Quaternion OriginalRot;
            public readonly Dictionary<string, float> Speeds = new Dictionary<string, float>();   // getter name -> original value
            public bool? ImmobilizedBefore;   // null: not readable (PerfImmobilize)
            public string ImmobilizedSource;
            public bool Locked;               // the bench called Immobilize(true)
            public bool PlayerSaved;          // OriginalPos/Rot read
            public MethodInfo GetPosition, GetRotation;   // looked up once, called at every post-render
            public readonly List<string> Limits = new List<string>();   // run-wide limitations (movement locks missing, ...)
            public readonly List<PerfPoseResult> Results = new List<PerfPoseResult>();
            public PerfPoseResult Current;
            public readonly Dictionary<string, ProfilerRecorder> Recorders = new Dictionary<string, ProfilerRecorder>();
            public readonly Dictionary<string, string> Sources = new Dictionary<string, string>();   // key -> JSON object
            public readonly Dictionary<string, string> Missing = new Dictionary<string, string>();   // key -> reason
            public readonly FrameTiming[] Timing = new FrameTiming[16];
            public ulong LastFtmStart, FtmFrequency;
            public int ViewMatrixFrames;   // R6 PERF1 evidence for the current pose (PerfViewEvidence)
            public bool FtmEnabled, FtmSeen;
            public string FtmUnavailable;   // why records cannot be attributed in this run
            // The hold: the benchmark camera the view is read from, the camera pose to re-apply (player-eye: none), and the
            // rendered frames of the current pose (PerfFrames). Samples are taken from RecordFrom on.
            public Camera ViewCam;
            public bool HoldCamera;
            public Vector3 HoldPos;
            public Quaternion HoldRot;
            public readonly PerfFrames Frames = new PerfFrames();
            public int RecordFrom = int.MaxValue;
            public bool CameraHooks;
            public string CallbackError;    // an exception in a camera callback; Step ends the run with it
        }

        static Run run;

        static void StartRun()
        {
            string[] a = SessionState.GetString(KeyPending, "").Split('|');
            SessionState.EraseString(KeyPending);
            if (a.Length != 5 || run != null) return;
            if (EditorApplication.timeSinceStartup - double.Parse(a[4], CultureInfo.InvariantCulture) > PendingMaxAgeSeconds)
            {
                string why = "a pending run from " + PerfStats.Num(EditorApplication.timeSinceStartup - double.Parse(a[4], CultureInfo.InvariantCulture)) + " s ago was dropped; start it again";
                if (a[3] == "1") Fail(why);   // batch: give up and exit
                else Debug.LogWarning("CASTLEMIST PERF " + why);   // the user's own Play session: leave it running
                return;
            }
            run = new Run { Scene = a[0], PosesPath = a[1], Profile = a[2], Batch = a[3] == "1", Phase = EditorApplication.timeSinceStartup };
            run.Root = Path.GetDirectoryName(run.PosesPath).Replace('\\', '/');
            run.Root = run.Root.Substring(0, run.Root.Length - "/perf".Length);
            try { run.Poses = PerfPoses.Parse(File.ReadAllText(run.PosesPath)); }
            catch (Exception e) { run = null; Fail("poses: " + e.Message); return; }
            SessionState.SetString(KeyActive, string.Join("|", run.Scene, run.Profile, run.Batch ? "1" : "0"));
            Camera.onPreCull -= OnPreCull;
            Camera.onPreCull += OnPreCull;
            RenderPipelineManager.beginCameraRendering -= OnBeginCameraRendering;
            RenderPipelineManager.beginCameraRendering += OnBeginCameraRendering;
            Camera.onPostRender -= OnPostRender;
            Camera.onPostRender += OnPostRender;
            RenderPipelineManager.endCameraRendering -= OnEndCameraRendering;
            RenderPipelineManager.endCameraRendering += OnEndCameraRendering;
            run.CameraHooks = true;
            EditorApplication.update -= Tick;
            EditorApplication.update += Tick;
        }

        static void Tick()
        {
            if (run == null) { EditorApplication.update -= Tick; return; }
            try { Step(); }
            catch (Exception e) { Finish("aborted: error: " + e); }
        }

        static void Step()
        {
            double now = EditorApplication.timeSinceStartup;
            if (run.Stage < 0)
            {
                bool any = run.Poses.Poses.Any(p => p.Height == "player-eye");
                run.Player = any ? LocalPlayer() : null;
                if (any && run.Player == null && now - run.Phase < PlayerWaitSeconds) return;
                if (run.Player != null)
                {
                    run.OriginalPos = (Vector3)Call(run.Player, "GetPosition");
                    run.OriginalRot = (Quaternion)Call(run.Player, "GetRotation");
                    run.PlayerSaved = true;
                    run.Gravity = (float)Call(run.Player, "GetGravityStrength");
                    Call(run.Player, "SetGravityStrength", 0f);
                    LockPlayer();
                }
                StartRecorders();
                NextPose(now);
                return;
            }
            if (run.CallbackError != null) { Finish("aborted: error in a camera callback: " + run.CallbackError); return; }
            PollFtm();
            PerfPoseResult r = run.Current;
            if (run.Player != null) TryCall(run.Player, "SetVelocity", Vector3.zero);   // nothing drifts while held
            if (run.HoldCamera) Place(r);   // also re-applied at the camera's pre-cull, after ClientSim's update
            if (now - run.Phase > PoseLimitSeconds(r.Pose))
            {
                r.Notes.Add("timed out after " + PerfStats.Num(now - run.Phase) + " s with " + r.Frames + " of " + r.Pose.Frames + " frames");
                EndPose(now);
                return;
            }
            if (run.Draining)
            {
                // FrameTimingManager records arrive frames late: hold the pose until one starting after its last sampled
                // frame has arrived. Nothing to wait for when FTM has delivered no record or cannot be attributed.
                if (run.FtmSeen && run.FtmUnavailable == null && !r.Ftm.Drained && Time.frameCount <= r.Ftm.DrainLimit) return;
                EndPose(now);
                return;
            }
            if (!run.Recording && now - run.Phase >= r.Pose.SettleSeconds)
            {
                // Samples are taken at the benchmark camera's post-render (OnPostRender), from this frame on.
                run.RecordFrom = Time.frameCount;
                run.Recording = true;
            }
        }

        static void NextPose(double now)
        {
            run.Stage++;
            run.Recording = false;
            run.Draining = false;
            run.RecordFrom = int.MaxValue;
            run.Phase = now;
            if (run.Stage >= run.Poses.Poses.Count) { Finish(null); return; }
            PerfPose p = run.Poses.Poses[run.Stage];
            var ftm = new FtmWindow { TicksPerMs = System.Diagnostics.Stopwatch.Frequency / 1000.0 };
            if (run.FtmUnavailable != null) ftm.MarkUnavailable(run.FtmUnavailable);
            run.Frames.Reset();
            run.Current = new PerfPoseResult { Pose = p, Hold = new PerfHold(), Ftm = ftm };
            foreach (Marker m in Markers) run.Current.Series.Add(new PerfSeries { Key = m.Key, Time = m.Time });
            foreach (string k in FtmKeys) run.Current.Series.Add(new PerfSeries { Key = k });
            Place(run.Current);
        }

        static void EndPose(double now)
        {
            PerfPoseResult r = run.Current;
            if (run.Frames.LastView != null) r.Actual = (double[])run.Frames.LastView.Clone();
            else
            {
                Camera cam = run.ViewCam != null ? run.ViewCam : ViewCamera(out _);
                if (cam != null) r.Actual = View(cam);
                else r.Notes.Add("no camera found: actual view unknown");
            }
            r.Ftm.CheckClock();
            if (run.Frames.Missed > 0) r.Notes.Add(run.Frames.Missed + " sampled frame(s) had no post-render of the benchmark camera: not controlled");
            if (run.Frames.CompetingFrames > 0) r.Notes.Add(run.Frames.CompetingFrames + " sampled frame(s) had another camera replace the benchmark output: not controlled");
            Evidence(run, r);
            // Counted after recording, so the scan does not land in the recorded frames.
            r.VisibleRenderers = Object.FindObjectsByType<Renderer>(FindObjectsSortMode.None).LongCount(x => x.isVisible);
            PerfStatus.Pose(r);
            run.Results.Add(r);
            Debug.Log("CASTLEMIST PERF pose " + r.Pose.Name + ": " + r.Frames + " frames, placement " + r.Placement + ", " + r.Status +
                      (r.Problems.Count > 0 ? " (" + string.Join("; ", r.Problems) + ")" : ""));
            NextPose(now);
        }

        /// R6 PERF1/3/4: what the bench saw but does not verify, as pose notes (evidence for the owner's Play-mode check; the
        /// pose's status is not changed by it).
        static void Evidence(Run rn, PerfPoseResult r)
        {
            if (rn.ViewMatrixFrames > 0)
                r.Notes.Add(rn.ViewMatrixFrames + " recorded frame(s) where the benchmark camera's cameraToWorldMatrix (position or axes) differed from its Transform: " +
                            "the rendered view may not be the one the hold checked (an overridden worldToCameraMatrix; not verified)");
            if (rn.Frames.Repeated > 0)
                r.Notes.Add(rn.Frames.Repeated + " extra post-render(s) of the benchmark camera in a frame it had already rendered: only the first was checked " +
                            "(a later render to the same output may show another view; not verified)");
            List<string> overlays = r.Cameras != null ? r.Cameras.Named(PerfCameras.Overlay) : new List<string>();
            if (overlays.Count > 0)
                r.Notes.Add("overlay camera(s) on the benchmark output, drawn after it without clearing colour: " + string.Join(", ", overlays) +
                            "; assumed to draw on top (a HUD), whether one covers the view is not verified");
            rn.ViewMatrixFrames = 0;
        }

        /// At the end of the run (late FrameTimingManager records may still reach a pose until then): why a series has no
        /// numbers. An FTM series whose attribution was unavailable is unavailable even if records had been accepted.
        static void FinishSeries(Run run, PerfPoseResult r)
        {
            foreach (PerfSeries s in r.Series)
            {
                int ftm = Array.IndexOf(FtmKeys, s.Key);
                if (run.Missing.TryGetValue(s.Key, out string why)) s.UnavailableReason = why;
                else if (ftm >= 0 && r.Ftm != null && r.Ftm.UnavailableReason != null)
                    s.UnavailableReason = "FrameTimingManager records could not be attributed to verified frames: " + r.Ftm.UnavailableReason;
                else if (s.Values.Count == 0 && ftm >= 0)
                    s.UnavailableReason = "FrameTimingManager reported no non-zero " + FtmFields[ftm] +
                                          " for this pose's verified frames (IsFeatureEnabled=" + (run.FtmEnabled ? "true" : "false") + ", enableFrameTimingStats=" +
                                          (PlayerSettings.enableFrameTimingStats ? "true" : "false") + ", " + SystemInfo.graphicsDeviceType + ")";
            }
        }

        static void StartRecorders()
        {
            var handles = new List<ProfilerRecorderHandle>();
            ProfilerRecorderHandle.GetAvailable(handles);
            var byName = new Dictionary<string, ProfilerRecorderDescription>(StringComparer.Ordinal);
            foreach (ProfilerRecorderHandle h in handles)
            {
                ProfilerRecorderDescription d = ProfilerRecorderHandle.GetDescription(h);
                string key = d.Category.Name + "\n" + d.Name;
                if (!byName.ContainsKey(key)) byName[key] = d;
            }
            foreach (Marker m in Markers)
            {
                bool found = byName.TryGetValue(m.Category + "\n" + m.Name, out ProfilerRecorderDescription d);
                string src = "{\"source\":\"ProfilerRecorder\",\"marker\":" + PerfStats.Q(m.Name) + ",\"category\":" + PerfStats.Q(m.Category) +
                             ",\"sumInFrame\":" + (m.Sum ? "true" : "false");
                if (!found)
                {
                    run.Missing[m.Key] = "marker " + m.Category + "/" + m.Name + " not registered in this session";
                    run.Sources[m.Key] = src + ",\"resolved\":false}";
                    continue;
                }
                ProfilerRecorderOptions o = ProfilerRecorderOptions.Default;
                if (m.Sum) o = ProfilerRecorderOptions.StartImmediately | ProfilerRecorderOptions.SumAllSamplesInFrame | ProfilerRecorderOptions.WrapAroundWhenCapacityReached;
                ProfilerRecorder rec = ProfilerRecorder.StartNew(d.Category, m.Name, 1, o);
                if (!rec.Valid)
                {
                    rec.Dispose();
                    run.Missing[m.Key] = "recorder for " + m.Category + "/" + m.Name + " is not valid";
                    run.Sources[m.Key] = src + ",\"resolved\":false}";
                    continue;
                }
                run.Recorders[m.Key] = rec;
                run.Sources[m.Key] = src + ",\"resolved\":true,\"unit\":" + PerfStats.Q(d.UnitType.ToString()) + "}";
            }
            run.FtmEnabled = FrameTimingManager.IsFeatureEnabled();
            run.FtmFrequency = FrameTimingManager.GetCpuTimerFrequency();
            for (int i = 0; i < FtmKeys.Length; ++i)
                run.Sources[FtmKeys[i]] = "{\"source\":\"FrameTimingManager." + FtmFields[i] + "\",\"nonZeroFramesOnly\":true,\"attribution\":" +
                                          "\"capture timestamp: frameStartTimestamp within a verified sampled frame's post-render interval\"}";
        }

        /// One CPU sample, taken at the benchmark camera's post-render: the recorders' last values, which are the frame
        /// `pair` names (the one before the frame in progress), with that frame's view, feet and control (PerfFrames).
        static void Sample(PerfPoseResult r, PerfFrames.Pair pair)
        {
            r.Frames++;
            foreach (PerfSeries s in r.Series)
            {
                if (!run.Recorders.TryGetValue(s.Key, out ProfilerRecorder rec)) continue;
                long v = rec.LastValue;
                s.Values.Add(s.Time ? v * 1e-6 : v);   // ns -> ms for times; counts and bytes as they are
            }
            run.Frames.Counted(pair);
            bool verified = r.Hold.Add(pair.View, pair.Feet, pair.Controlled);
            r.Ftm.Sampled(pair.Frame, verified);
            if (r.Frames >= r.Pose.Frames)
            {
                r.Ftm.LastSample = pair.Frame;
                run.Draining = true;
            }
        }

        /// Every update of the run: new FrameTimingManager records (deduped by frame start), each attributed by its own
        /// start time to the pose window holding that frame (PerfStats.cs FtmWindow); the current pose's and every
        /// earlier one's, so a late record never lands in the wrong pose. Records whose time cannot be compared with
        /// the bench clock make attribution unavailable for the rest of the run.
        static void PollFtm()
        {
            FrameTimingManager.CaptureFrameTimings();
            uint n = FrameTimingManager.GetLatestTimings((uint)run.Timing.Length, run.Timing);
            if (n == 0) return;
            run.FtmSeen = true;
            if (run.FtmUnavailable != null) return;
            var fresh = new List<FrameTiming>();
            for (int i = 0; i < n; ++i)
                if (run.Timing[i].frameStartTimestamp == 0 || run.Timing[i].frameStartTimestamp > run.LastFtmStart) fresh.Add(run.Timing[i]);
            fresh.Sort((x, y) => x.frameStartTimestamp.CompareTo(y.frameStartTimestamp));
            if (fresh.Count == 0) return;
            run.LastFtmStart = fresh[fresh.Count - 1].frameStartTimestamp;
            long now = System.Diagnostics.Stopwatch.GetTimestamp();
            var windows = new List<PerfPoseResult>(run.Results);
            if (run.Current != null && !windows.Contains(run.Current)) windows.Add(run.Current);
            foreach (FrameTiming t in fresh)
            {
                if (!FtmClock.TryConvert(t.frameStartTimestamp, run.FtmFrequency, System.Diagnostics.Stopwatch.Frequency, now, out long start, out string why))
                {
                    run.FtmUnavailable = why;
                    run.Limits.Add("FrameTimingManager attribution unavailable: " + why + "; no FTM series of this run has numbers");
                    foreach (PerfPoseResult w in windows) w.Ftm?.MarkUnavailable(why);
                    return;
                }
                double[] f = { t.cpuFrameTime, t.cpuMainThreadFrameTime, t.cpuRenderThreadFrameTime, t.cpuMainThreadPresentWaitTime, t.gpuFrameTime };
                foreach (PerfPoseResult w in windows)
                {
                    if (w.Ftm == null || w.Ftm.Add(start, w == run.Current, t.cpuMainThreadFrameTime) != FtmWindow.Verdict.Accept) continue;
                    for (int i = 0; i < FtmKeys.Length; ++i)
                        if (f[i] > 0 && !double.IsNaN(f[i]) && !double.IsInfinity(f[i])) w.Series.First(s => s.Key == FtmKeys[i]).Values.Add(f[i]);
                }
            }
        }

        static void Place(PerfPoseResult r)
        {
            PerfPose p = r.Pose;
            var pos = new Vector3((float)p.X, (float)p.Y, (float)p.Z);
            if (p.Height == "player-eye" && run.Player != null)
            {
                if (r.Placement == null)
                {
                    MethodInfo tp = run.Player.GetType().GetMethod("TeleportTo", new[] { typeof(Vector3), typeof(Quaternion) });
                    tp.Invoke(run.Player, new object[] { pos, Quaternion.Euler(0, (float)p.Yaw, 0) });
                    TryCall(run.Player, "SetVelocity", Vector3.zero);
                    r.Placement = "clientsim-player";
                    run.HoldCamera = false;
                    // Checked on every sampled frame against the requested feet and yaw, not against the first frame.
                    r.Hold = PerfHold.ForPlayer(pos.x, pos.y, pos.z, p.Yaw);   // what TeleportTo was given (float)
                    run.ViewCam = ViewCamera(out string how);
                    r.Cameras = Describe(run.ViewCam, how);
                    if (p.Pitch != 0) r.Notes.Add("pitch " + PerfStats.Num(p.Pitch) + " not applied: the ClientSim player keeps its head pitch");
                }
                return;
            }
            if (r.Placement == null)
            {
                run.ViewCam = ViewCamera(out string how);
                r.Cameras = Describe(run.ViewCam, how);
                if (run.ViewCam == null) { r.Placement = "none"; r.Notes.Add("no camera to place"); run.HoldCamera = false; return; }
                r.Placement = "camera";
                if (p.Height == "player-eye") r.Notes.Add("no ClientSim local player within " + PlayerWaitSeconds + " s: the position was used as the camera position");
                run.HoldPos = pos;
                run.HoldRot = Quaternion.Euler((float)p.Pitch, (float)p.Yaw, 0);
                run.HoldCamera = true;
                Vector3 e = run.HoldRot.eulerAngles;
                r.Hold = PerfHold.ForCamera(pos.x, pos.y, pos.z, Yaw(e.y), Yaw(e.x));   // the requested pose, not the first frame
            }
            if (run.ViewCam != null) run.ViewCam.transform.SetPositionAndRotation(run.HoldPos, run.HoldRot);
        }

        static PerfCameras Describe(Camera c, string how)
        {
            var d = new PerfCameras();
            if (c != null) { d.ViewName = c.name; d.ViewOutput = Output(c); d.ViewDepth = c.depth; d.ChosenBy = how; }
            return d;
        }

        /// Where a camera's image goes: a render texture, or a display (the screen; the Game view is display 1).
        static string Output(Camera c)
        {
            return c.targetTexture != null ? "texture " + c.targetTexture.name + " #" + c.targetTexture.GetInstanceID()
                                           : "display " + (c.targetDisplay + 1).ToString(CultureInfo.InvariantCulture);
        }

        static bool SameOutput(Camera a, Camera b)
        {
            if (a.targetTexture != null || b.targetTexture != null) return a.targetTexture == b.targetTexture;
            return a.targetDisplay == b.targetDisplay;
        }

        /// Every camera's pre-cull (built-in pipeline; beginCameraRendering under a scriptable one): re-apply a camera
        /// pose to the benchmark camera after anything else (ClientSim) moved it this frame. Every other game camera is
        /// recorded with its role (PerfCameras); one that replaces the benchmark camera's output marks the frame as not
        /// controlled. Never throws: an error is kept for Step, which ends the run.
        static void OnPreCull(Camera c)
        {
            if (run == null || run.Current == null || c == null || c.cameraType != CameraType.Game) return;
            try
            {
                if (c != run.ViewCam)
                {
                    if (run.ViewCam == null || !c.enabled) return;
                    bool clearsColor = c.clearFlags == CameraClearFlags.Skybox || c.clearFlags == CameraClearFlags.SolidColor;
                    string role = PerfCameras.Role(SameOutput(c, run.ViewCam), c.depth, run.ViewCam.depth, clearsColor);
                    PerfCameras cams = run.Current.Cameras;
                    if (cams != null && !cams.Count(c, role)) cams.Add(c, c.name, Output(c), c.depth, role);
                    if (role == PerfCameras.Competing) run.Frames.Competing(Time.frameCount);
                    return;
                }
                if (run.HoldCamera) c.transform.SetPositionAndRotation(run.HoldPos, run.HoldRot);
            }
            catch (Exception e) { if (run.CallbackError == null) run.CallbackError = e.ToString(); }
        }

        /// The benchmark camera's post-render of frame f: its view read after every pre-cull handler (the bench's re-apply
        /// and anything after it), and the player's feet, kept for frame f. While recording, the CPU sample of frame f-1
        /// is taken here, at a fixed point of the frame (the recorders' last values are f-1's), and paired with f-1's view
        /// by frame number (PerfFrames). Never throws: an error is kept for Step, which ends the run.
        static void OnPostRender(Camera c)
        {
            if (run == null || run.Current == null || c == null || c != run.ViewCam) return;
            try
            {
                int frame = Time.frameCount;
                long stamp = System.Diagnostics.Stopwatch.GetTimestamp();
                PerfPoseResult r = run.Current;
                double[] feet = r.Placement == "clientsim-player" && run.Player != null ? Feet(run.Player) : null;
                PerfFrames.Pair pair = run.Frames.Rendered(frame, View(c), feet);
                if (pair == null) return;   // a second callback in this frame (counted: PerfFrames.Repeated)
                if (run.Recording && !run.Draining && MatrixDiffers(c)) ++run.ViewMatrixFrames;
                r.Ftm.Rendered(frame, stamp);
                if (run.Recording && !run.Draining && r.Frames < r.Pose.Frames && pair.Frame >= run.RecordFrom) Sample(r, pair);
            }
            catch (Exception e) { if (run.CallbackError == null) run.CallbackError = e.ToString(); }
        }

        /// R6 PERF1 evidence: the camera renders a view (cameraToWorldMatrix) other than its Transform's.
        static bool MatrixDiffers(Camera c)
        {
            Matrix4x4 m = c.cameraToWorldMatrix;
            Vector3 mp = m.GetColumn(3), mf = -(Vector3)m.GetColumn(2), mu = m.GetColumn(1);   // camera space looks down -z
            Transform t = c.transform;
            Vector3 tp = t.position, tf = t.forward, tu = t.up;
            return PerfViewEvidence.Differs(new double[] { mp.x, mp.y, mp.z }, new double[] { mf.x, mf.y, mf.z }, new double[] { mu.x, mu.y, mu.z },
                                            new double[] { tp.x, tp.y, tp.z }, new double[] { tf.x, tf.y, tf.z }, new double[] { tu.x, tu.y, tu.z });
        }

        static void OnBeginCameraRendering(ScriptableRenderContext ctx, Camera c) { OnPreCull(c); }

        static void OnEndCameraRendering(ScriptableRenderContext ctx, Camera c) { OnPostRender(c); }

        static double[] View(Camera c)
        {
            Vector3 e = c.transform.eulerAngles;
            Vector3 p = c.transform.position;
            return new double[] { p.x, p.y, p.z, Yaw(e.y), Yaw(e.x) };
        }

        /// The player's feet in this frame: VRCPlayerApi GetPosition and GetRotation's yaw; null when unreadable. The two
        /// methods are looked up once per run.
        static double[] Feet(object player)
        {
            if (run.GetPosition == null) run.GetPosition = player.GetType().GetMethod("GetPosition", Type.EmptyTypes);
            if (run.GetRotation == null) run.GetRotation = player.GetType().GetMethod("GetRotation", Type.EmptyTypes);
            if (run.GetPosition == null || run.GetRotation == null) return null;
            if (!(run.GetPosition.Invoke(player, null) is Vector3 p) || !(run.GetRotation.Invoke(player, null) is Quaternion q)) return null;
            return new double[] { p.x, p.y, p.z, Yaw(q.eulerAngles.y) };
        }

        /// The benchmark camera, and how it was chosen.
        static Camera ViewCamera(out string how)
        {
            if (Camera.main != null) { how = "Camera.main"; return Camera.main; }
            Camera c = Camera.allCameras.FirstOrDefault(x => x.name == "PlayerCamera");
            if (c != null) { how = "named PlayerCamera"; return c; }
            c = Camera.allCameras.FirstOrDefault();
            how = c != null ? "first enabled camera" : "none";
            return c;
        }

        static object LocalPlayer()
        {
            Type net = SceneSetup.FindType("VRC.SDKBase.Networking");
            PropertyInfo lp = net?.GetProperty("LocalPlayer", BindingFlags.Public | BindingFlags.Static);
            try { return lp?.GetValue(null); }
            catch (TargetInvocationException) { return null; }
        }

        static readonly string[] SpeedNames = { "WalkSpeed", "RunSpeed", "StrafeSpeed", "JumpImpulse" };

        /// The player cannot walk, run, strafe or jump while the bench runs (the VRCPlayerApi speed setters, by
        /// reflection). Immobilize is called only when the player's prior immobilisation could be read and was false
        /// (PerfImmobilize): with no readable state it is left alone, so a lock the world holds is never released. A
        /// missing method is a limitation in the report, not an error; the per-frame placement check catches any movement.
        static void LockPlayer()
        {
            run.ImmobilizedBefore = ReadImmobilized(run.Player, out run.ImmobilizedSource);
            if (PerfImmobilize.ShouldLock(run.ImmobilizedBefore) && TryCall(run.Player, "Immobilize", true, out _)) run.Locked = true;
            run.Limits.Add(PerfImmobilize.Describe(run.ImmobilizedBefore, run.ImmobilizedSource, run.Locked));
            foreach (string s in SpeedNames)
            {
                if (TryCall(run.Player, "Get" + s, out object v) && v is float f && TryCall(run.Player, "Set" + s, 0f, out _)) run.Speeds[s] = f;
                else run.Limits.Add("VRCPlayerApi.Get/Set" + s + " not available: not set to 0");
            }
        }

        /// Best effort: VRCPlayerApi has no getter for immobilisation. A bool member of the player object, then of the
        /// local player's ClientSim player controller, under the names below is used when present; these names are
        /// guesses, not a known API (UNVERIFIED), and a non-bool member is not used. R6 PERF5: the controller must be the
        /// only one in the scene on the local player's GameObject (VRCPlayerApi.gameObject) or in its hierarchy
        /// (PerfImmobilize.LocalController); with none or several the state is unknown, nothing is read and Immobilize is
        /// not touched. How ClientSim ties a controller to its player is UNVERIFIED (owner's Play-mode check). Null
        /// (unknown) otherwise.
        static bool? ReadImmobilized(object player, out string source)
        {
            string[] names = { "IsImmobilized", "Immobilized", "immobilized", "_immobilized", "isImmobilized" };
            var targets = new List<object>();
            Type ctl = SceneSetup.FindType("VRC.SDK3.ClientSim.ClientSimPlayerController");
            var controllers = ctl != null && typeof(Component).IsAssignableFrom(ctl)
                ? Object.FindObjectsByType(ctl, FindObjectsSortMode.None).OfType<Component>().ToList()
                : new List<Component>();
            GameObject own = null;
            try { own = player?.GetType().GetProperty("gameObject", BindingFlags.Public | BindingFlags.Instance)?.GetValue(player) as GameObject; }
            catch (TargetInvocationException) { }
            var owned = controllers.Select(c => own != null && (c.gameObject == own || c.transform.IsChildOf(own.transform) || own.transform.IsChildOf(c.transform))).ToList();
            int pick = PerfImmobilize.LocalController(owned, out string notLocal);
            if (pick < 0)
            {
                source = notLocal + (own == null && controllers.Count > 0 ? " (the local player's GameObject could not be read)" : "") + "; immobilisation not read";
                return null;
            }
            targets.Add(player);
            targets.Add(controllers[pick]);
            const BindingFlags all = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance;
            foreach (object t in targets)
                foreach (string n in names)
                {
                    try
                    {
                        object v = null;
                        bool has = false;
                        MethodInfo m = t.GetType().GetMethod(n, all, null, Type.EmptyTypes, null);
                        if (m != null && m.ReturnType == typeof(bool)) { v = m.Invoke(t, null); has = true; }
                        PropertyInfo pr = has ? null : t.GetType().GetProperty(n, all);
                        if (pr != null && pr.PropertyType == typeof(bool) && pr.GetIndexParameters().Length == 0) { v = pr.GetValue(t); has = true; }
                        FieldInfo fi = has ? null : t.GetType().GetField(n, all);
                        if (fi != null && fi.FieldType == typeof(bool)) { v = fi.GetValue(t); has = true; }
                        if (has && v is bool b) { source = t.GetType().Name + "." + n; return b; }
                    }
                    catch (Exception) { }   // unreadable is unknown
                }
            source = "VRCPlayerApi has no immobilisation getter and no readable ClientSim member was found";
            return null;
        }

        static object Call(object target, string method, params object[] args)
        {
            MethodInfo mi = target.GetType().GetMethod(method, args.Select(x => x.GetType()).ToArray());
            if (mi == null) throw new MissingMethodException(target.GetType().Name, method);
            return mi.Invoke(target, args);
        }

        static bool TryCall(object target, string method, object arg)
        {
            return TryCall(target, method, arg, out _);
        }

        static bool TryCall(object target, string method, out object result)
        {
            result = null;
            MethodInfo mi = target?.GetType().GetMethod(method, Type.EmptyTypes);
            if (mi == null) return false;
            try { result = mi.Invoke(target, null); return true; }
            catch (TargetInvocationException) { return false; }
        }

        static bool TryCall(object target, string method, object arg, out object result)
        {
            result = null;
            MethodInfo mi = target?.GetType().GetMethod(method, new[] { arg.GetType() });
            if (mi == null) return false;
            try { result = mi.Invoke(target, new[] { arg }); return true; }
            catch (TargetInvocationException) { return false; }
        }

        /// The one way a run ends (done, Play mode left, timeout, error, domain reload, batch deadline): idempotent.
        /// Disposes the recorders, drops the camera hooks, restores the player, writes the report (also for an
        /// aborted run, with what it has) and leaves Play mode.
        static void Finish(string abort)
        {
            Run r = run;
            if (r == null) return;
            run = null;
            EditorApplication.update -= Tick;
            SessionState.EraseString(KeyActive);
            if (r.CameraHooks)
            {
                Camera.onPreCull -= OnPreCull;
                RenderPipelineManager.beginCameraRendering -= OnBeginCameraRendering;
                Camera.onPostRender -= OnPostRender;
                RenderPipelineManager.endCameraRendering -= OnEndCameraRendering;
            }
            foreach (ProfilerRecorder rec in r.Recorders.Values) rec.Dispose();
            r.Recorders.Clear();
            if (r.Current != null && !r.Results.Contains(r.Current) && abort != null)
            {
                r.Current.Aborted = abort;
                r.Current.Ftm?.CheckClock();
                if (r.Frames.LastView != null) r.Current.Actual = (double[])r.Frames.LastView.Clone();
                Evidence(r, r.Current);
                PerfStatus.Pose(r.Current);
                r.Results.Add(r.Current);
            }
            // R6 PERF2: every record has arrived; the run must show the FTM and bench clocks agree, or no FTM series has numbers.
            string unaligned = FtmWindow.AlignRun(r.Results.Select(x => x.Ftm));
            if (unaligned != null && r.FtmUnavailable == null)
                r.Limits.Add("FrameTimingManager attribution unavailable: " + unaligned + "; no FTM series of this run has numbers");
            foreach (PerfPoseResult pr in r.Results) FinishSeries(r, pr);
            if (r.Player != null)
            {
                // Each setting the bench changed is restored on its own: one that fails does not stop the others.
                Run run0 = r;
                object player = r.Player;
                var steps = new List<KeyValuePair<string, Action>>();
                bool? immobilize = PerfImmobilize.RestoreTo(r.ImmobilizedBefore, r.Locked);
                if (immobilize.HasValue) steps.Add(new KeyValuePair<string, Action>("Immobilize(" + (immobilize.Value ? "true" : "false") + ")", () => Call(player, "Immobilize", immobilize.Value)));
                foreach (KeyValuePair<string, float> kv in r.Speeds)
                {
                    KeyValuePair<string, float> speed = kv;
                    steps.Add(new KeyValuePair<string, Action>("Set" + speed.Key, () => Call(player, "Set" + speed.Key, speed.Value)));
                }
                if (!float.IsNaN(r.Gravity)) steps.Add(new KeyValuePair<string, Action>("SetGravityStrength", () => Call(player, "SetGravityStrength", run0.Gravity)));
                if (r.PlayerSaved)
                    steps.Add(new KeyValuePair<string, Action>("TeleportTo", () =>
                    {
                        MethodInfo tp = player.GetType().GetMethod("TeleportTo", new[] { typeof(Vector3), typeof(Quaternion) });
                        if (tp == null) throw new MissingMethodException(player.GetType().Name, "TeleportTo");
                        tp.Invoke(player, new object[] { run0.OriginalPos, run0.OriginalRot });
                    }));
                foreach (string failed in PerfRestore.All(steps))
                {
                    Debug.LogWarning("CASTLEMIST PERF could not restore the player: " + failed);
                    r.Limits.Add("player not restored after the run: " + failed);
                }
            }
            string status = PerfStatus.Run(r.Results, r.Poses != null ? r.Poses.Poses.Count : 1, abort);
            string path = null;
            if (r.Results.Count == 0) abort = (abort ?? "no pose recorded") + "; no report written (it would hold no pose)";
            else
            {
                try { path = Write(r, abort, status); }
                catch (Exception e) { abort = (abort ?? "") + "; report not written: " + e.Message; }
            }
            bool ok = path != null && status == PerfStatus.Complete;
            string line = path != null ? "CASTLEMIST PERF report " + path + " (" + status + (abort != null ? ": " + abort : "") + ")" : "CASTLEMIST PERF failed: " + abort;
            if (ok) Debug.Log(line); else Debug.LogError(line);
            SessionState.SetString(KeyLast, line);
            if (r.Batch) SessionState.SetString(KeyBatchExit, (ok ? PerfStatus.ExitCode(status) : 1).ToString(CultureInfo.InvariantCulture));
            if (EditorApplication.isPlaying) EditorApplication.isPlaying = false;
        }

        static void Fail(string why)
        {
            Debug.LogError("CASTLEMIST PERF " + why);
            SessionState.SetString(KeyLast, why);
            SessionState.EraseString(KeyActive);
            if (SessionState.GetString(KeyDeadline, "").Length > 0) SessionState.SetString(KeyBatchExit, "1");
            if (EditorApplication.isPlaying) EditorApplication.isPlaying = false;
        }

        static string Write(Run r, string abort, string status)
        {
            DateTime when = DateTime.Now;
            string dir = ImportReport.ReportDir(r.Poses.MapFileId) + "/perf";
            Directory.CreateDirectory(dir);
            string map = "{\"fileId\":" + r.Poses.MapFileId + (r.Poses.MapName != null ? ",\"name\":" + PerfStats.Q(r.Poses.MapName) : "") +
                         ",\"scene\":" + PerfStats.Q(r.Scene) + ",\"exportFolder\":" + PerfStats.Q(r.Root) + ",\"poses\":" + PerfStats.Q(r.PosesPath) + "}";
            string sources = "{" + string.Join(",", r.Sources.Select(kv => PerfStats.Q(kv.Key) + ":" + kv.Value)) + "}";
            var limits = new List<string>
            {
                "Tier A: Unity Editor play mode (ClientSim), mono view; not a headset, standalone or VRChat client measurement",
                "Editor overhead (inspector, Scene view, Game view) is inside the CPU series; close other windows for comparable runs",
                "FrameTimingManager series count only frames with a non-zero value; n says how many. A record counts only when its frameStartTimestamp falls in the post-render interval of a sampled frame whose view was verified; " +
                    "the FTM and Stopwatch clocks are checked per record and attribution is unavailable when they disagree (whether they share an epoch in Unity is UNVERIFIED)",
                "CPU samples are read at the benchmark camera's post-render and taken as the previous frame's values (ProfilerRecorder.LastValue mid-frame; UNVERIFIED in Unity)",
                "the bench's per-frame bookkeeping (camera callbacks, two reflective player reads, a few small allocations) runs inside the measured frames: gcAllocBytes, cameraRenderMs and playerLoopMs are not like-for-like with reports written before it moved sampling to the post-render",
                "visibleRenderers: Renderer.isVisible after recording, true for any camera (Scene view and shadow casters included)",
                "thresholdMs is a reporting threshold, not a budget; frameBudgetMs comes from poses.json",
                "FrameTimingManager attribution also needs the run to show the two clocks agree (R6): every record tied to a rendered frame must start within its cpuMainThreadFrameTime (+" +
                    PerfStats.Num(FtmWindow.AlignToleranceMs) + " ms) before that frame's post-render, and the frame times must be uneven enough that a shift of 1.." + FtmWindow.MaxAlignLag +
                    " frames would have broken that; otherwise (a uniformly steady run included) the FTM series are unavailable. Whether the post-render always lies inside cpuMainThreadFrameTime in the Editor is UNVERIFIED",
                "the hold checks the benchmark camera's Transform; a script that overrides worldToCameraMatrix can render another viewpoint while the Transform holds. Frames whose cameraToWorldMatrix differs from the Transform are counted in the pose notes as evidence only (not a failure); UNVERIFIED in Play mode",
                "a later camera on the benchmark output that clears depth only or nothing (an overlay) is taken as drawing on top; one that draws a full-screen opaque quad or another view is not detected. Overlays are listed in cameras.others and noted per pose; the owner's Play-mode check must confirm they do not cover the view",
                "only the benchmark camera's first post-render in a frame is checked; when it renders again in the same frame (for example another view to the same output) that image is not verified. Repeated renders are counted in the pose notes as evidence only",
            };
            limits.AddRange(r.Limits);
            if (abort != null) limits.Insert(0, abort);
            string json = PerfReport.ToJson("A", map, r.Profile, when, PerfStats.DefaultThresholdMs, r.Poses.FrameBudgetMs,
                                            EnvironmentJson(r), sources, r.Results, limits, status);
            return PerfReport.CreateNew(dir, r.Profile, when, json);
        }

        static string EnvironmentJson(Run r)
        {
            var e = new StringBuilder("{");
            Action<string, string> add = (k, v) => e.Append(e.Length > 1 ? "," : "").Append(PerfStats.Q(k)).Append(':').Append(v);
            Func<string, string> q = PerfStats.Q;
            add("unity", q(Application.unityVersion));
            add("editor", "true");
            add("batchmode", Application.isBatchMode ? "true" : "false");
            add("platform", q(Application.platform.ToString()));
            add("os", q(SystemInfo.operatingSystem));
            add("cpu", q(SystemInfo.processorType));
            add("cpuCount", SystemInfo.processorCount.ToString(CultureInfo.InvariantCulture));
            add("cpuMHz", SystemInfo.processorFrequency.ToString(CultureInfo.InvariantCulture));
            add("systemMemoryMB", SystemInfo.systemMemorySize.ToString(CultureInfo.InvariantCulture));
            add("gpu", q(SystemInfo.graphicsDeviceName));
            add("gpuVendor", q(SystemInfo.graphicsDeviceVendor));
            add("gpuMemoryMB", SystemInfo.graphicsMemorySize.ToString(CultureInfo.InvariantCulture));
            add("graphicsApi", q(SystemInfo.graphicsDeviceType.ToString()));
            add("graphicsApiVersion", q(SystemInfo.graphicsDeviceVersion));
            add("renderPipeline", q(GraphicsSettings.currentRenderPipeline != null ? GraphicsSettings.currentRenderPipeline.name : "built-in"));
            add("gameView", "[" + Screen.width + "," + Screen.height + "]");
            object xr = SceneSetup.FindType("UnityEngine.XR.XRSettings")?.GetProperty("enabled", BindingFlags.Public | BindingFlags.Static)?.GetValue(null);
            add("xrEnabled", xr is bool b ? (b ? "true" : "false") : q("unknown"));
            add("frameTimingStats", "{\"playerSettings\":" + (PlayerSettings.enableFrameTimingStats ? "true" : "false") +
                                    ",\"isFeatureEnabled\":" + (r.FtmEnabled ? "true" : "false") + "}");
            add("targetFrameRate", Application.targetFrameRate.ToString(CultureInfo.InvariantCulture));
            if (r.Player != null) add("playerImmobilizedBefore", PerfImmobilize.Json(r.ImmobilizedBefore));
            var qs = new StringBuilder("{");
            qs.Append("\"name\":").Append(q(QualitySettings.names[QualitySettings.GetQualityLevel()]))
              .Append(",\"level\":").Append(QualitySettings.GetQualityLevel())
              .Append(",\"vSyncCount\":").Append(QualitySettings.vSyncCount)
              .Append(",\"antiAliasing\":").Append(QualitySettings.antiAliasing)
              .Append(",\"anisotropicFiltering\":").Append(q(QualitySettings.anisotropicFiltering.ToString()))
              .Append(",\"pixelLightCount\":").Append(QualitySettings.pixelLightCount)
              .Append(",\"shadows\":").Append(q(QualitySettings.shadows.ToString()))
              .Append(",\"shadowResolution\":").Append(q(QualitySettings.shadowResolution.ToString()))
              .Append(",\"shadowCascades\":").Append(QualitySettings.shadowCascades)
              .Append(",\"shadowDistance\":").Append(PerfStats.Num(QualitySettings.shadowDistance))
              .Append(",\"lodBias\":").Append(PerfStats.Num(QualitySettings.lodBias))
              .Append(",\"maximumLODLevel\":").Append(QualitySettings.maximumLODLevel)
#if UNITY_2022_2_OR_NEWER
              .Append(",\"globalTextureMipmapLimit\":").Append(QualitySettings.globalTextureMipmapLimit)
#endif
              .Append(",\"softParticles\":").Append(QualitySettings.softParticles ? "true" : "false")
              .Append(",\"realtimeReflectionProbes\":").Append(QualitySettings.realtimeReflectionProbes ? "true" : "false")
              .Append('}');
            add("quality", qs.ToString());
            return e.Append('}').ToString();
        }
    }
}
