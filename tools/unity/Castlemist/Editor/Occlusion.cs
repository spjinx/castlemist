// castlemist: occlusion culling for an imported map (exhaustive-importer WP12, 2026-11-20). What was done by hand on Guildstone
// on 2026-11-20, as one tool:
//   * Resync: every static renderer of the open scene's map roots (GW2_<id>, homestead layers) and every Terrain is an
//     occludee; it is also an occluder unless it is see-through (SceneSetup.SeeThrough: queue >= 2450, cut-outs, missing
//     materials). Moving things (Animator, Animation, particles, skinned meshes, rigidbodies, Udon behaviours, GW2 doors and
//     demolishables) are left out entirely. Props on runtime map layers are never occluders. BatchingStatic is cleared
//     (GPU instancing: [[feedback-gpu-instancing]]). Other static flags (GI, reflection probes) are kept.
//   * Settings: smallestOccluder 5 m (10 m on maps over 2 km across), smallestHole 0.25 m, backfaceThreshold 100.
//     2026-11-21, against reports/Open world VRChat optimisation.md: VRChat's wiki suggests 2-6 m occluders and 0.05-0.5 m
//     holes for player-scale worlds, and the report says start coarse and refine only where the visualiser shows leaks
//     (Umbra cannot fuse small pieces: mountains and buildings occlude, forests do not). 10 m on maps over 2 km keeps the
//     bake time and data down (Guildstone's area-less 5 m bake ran 90 minutes for nothing); 0.25 m holes sit mid-range.
//     Backface 100 keeps every view cell: the areas already hold the camera to walkable space, and GW2's one-sided meshes
//     and reversed colliders would make a lower threshold drop real cells. Still UNPROVEN on bake time / umbraDataSize.
//   * Areas (2026-11-21): occlusion areas over the walkable floors + a cube around each spawn and waypoint (see Areas).
//   * Bake in the background (Unity's baker, never Bakery), and a status line while it runs.
//   * The same rules for a separate target project (no Castlemist scripts there): OcclusionTarget.Write fills
//     TransferTemplates/occlusion_template.cs.txt into snippets the kitwright bridge runs in the target editor.
// Not covered by any of this: shadow casters are never occlusion culled (Unity: Won't Fix), so the sun's cascades still
// draw every caster in shadow range; per-layer cull distances are a runtime setting (Udon, VRCCameraSettings).
// The scene is never saved here: the user saves.
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static class Occlusion
    {
        public const float SmallestOccluder = 5f, SmallestOccluderLarge = 10f, LargeMap = 2000f;
        public const float SmallestHole = 0.25f, BackfaceThreshold = 100f;

        static readonly string[] MovingTypes = { "UdonBehaviour", "GW2Demolishable", "GW2ProximityDoor" };

        static bool Moving(Component c)
        {
            if (c is Animator || c is Animation || c is ParticleSystem || c is SkinnedMeshRenderer || c is Rigidbody) return true;
            string n = c.GetType().Name;
            return MovingTypes.Any(t => n.StartsWith(t, StringComparison.Ordinal));
        }

        // Cell switchers reference renderers elsewhere in the hierarchy. An ancestor-only moving
        // check misses these: their geometry disappears at runtime and cannot be a permanent blocker.
        static HashSet<Renderer> SwitchedRenderers()
        {
            var result = new HashSet<Renderer>();
            Type type = SceneSetup.FindType("Castlemist.GW2CellSwitcher");
            if (type == null) return result;
            var field = type.GetField("renderers");
            if (field == null) return result;
            var scene = EditorSceneManager.GetActiveScene();
            foreach (Component c in Object.FindObjectsByType(type, FindObjectsInactive.Include, FindObjectsSortMode.None))
                if (c.gameObject.scene == scene && field.GetValue(c) is Renderer[] renderers)
                    foreach (Renderer r in renderers) if (r != null) result.Add(r);
            return result;
        }

        /// Never in the bake: the haze box (as an occludee, looking down culled all of it behind the ground, 2026-10-26), cell
        /// proxies (switched at runtime), and anything over BackdropSize across (backdrop ridges, sea planes, sky cards): one
        /// such object stretches the bake volume to its size. 2026-11-20: Guildstone's 15.6 km far ridge and 14 km sea made it
        /// 15.6 x 3.1 x 15.6 km at a 5 m occluder; the bake ran 90 minutes and ended with no data.
        public const float BackdropSize = 4000f;
        static bool LeftOut(Renderer r)
        {
            if (r.name == "GW2 Haze" || r.name == CellProxies.ProxyName) return true;
            Bounds b = r.bounds;
            return Mathf.Max(b.size.x, b.size.z) > BackdropSize;
        }

        /// The open scene's map roots: GW2_<id> roots and homestead layers (by name), and the roots holding Terrains.
        public static List<Transform> MapRoots()
        {
            var scene = EditorSceneManager.GetActiveScene();
            var roots = scene.GetRootGameObjects().Select(g => g.transform)
                             .Where(t => t.name.StartsWith("GW2_", StringComparison.Ordinal) || t.name.StartsWith(HomesteadLayers.Prefix, StringComparison.Ordinal))
                             .ToList();
            foreach (Terrain t in Object.FindObjectsOfType<Terrain>(true)) if (!roots.Contains(t.transform.root)) roots.Add(t.transform.root);
            return roots;
        }

        /// Re-flags every renderer under @p roots (see the header); returns a one-line count.
        public static string Resync(IEnumerable<Transform> roots)
        {
            int occluder = 0, occludeeOnly = 0, moving = 0, terrains = 0, batchCleared = 0, layered = 0;
            var movingObjects = new HashSet<GameObject>();
            var switched = SwitchedRenderers();
            var rootList = roots.ToList();
            foreach (Transform root in rootList)
                foreach (Component c in root.GetComponentsInChildren<Component>(true))
                    if (c != null && Moving(c))
                        foreach (Transform t in c.GetComponentsInChildren<Transform>(true)) movingObjects.Add(t.gameObject);
            const StaticEditorFlags Occ = StaticEditorFlags.OccluderStatic | StaticEditorFlags.OccludeeStatic;
            foreach (Transform root in rootList)
                foreach (Transform t in root.GetComponentsInChildren<Transform>(true))
                {
                    GameObject go = t.gameObject;
                    StaticEditorFlags f = GameObjectUtility.GetStaticEditorFlags(go), nf = f & ~StaticEditorFlags.BatchingStatic;
                    if (nf != f) ++batchCleared;
                    Renderer r = go.GetComponent<Renderer>();
                    if (go.GetComponent<Terrain>() != null) { nf |= Occ; ++terrains; }
                    else if (r != null && !(r is ParticleSystemRenderer) && !(r is SkinnedMeshRenderer) && !(r is TrailRenderer) && !(r is LineRenderer))
                    {
                        if (movingObjects.Contains(go) || LeftOut(r)) { nf &= ~Occ; ++moving; }
                        else if (switched.Contains(r) || SceneSetup.SeeThrough(r)) { nf = (nf | StaticEditorFlags.OccludeeStatic) & ~StaticEditorFlags.OccluderStatic; ++occludeeOnly; }
                        else { nf |= Occ; ++occluder; }
                    }
                    if (nf != f) GameObjectUtility.SetStaticEditorFlags(go, nf);
                }
            // props on runtime map layers (festivals) are switched on and off: never occluders
            Type layerType = SceneSetup.FindType("Castlemist.GW2MapLayer");
            if (layerType != null)
                foreach (Component l in Object.FindObjectsByType(layerType, FindObjectsInactive.Include, FindObjectsSortMode.None))
                    if (layerType.GetField("objects")?.GetValue(l) is GameObject[] objs)
                        foreach (GameObject o in objs.Where(o => o != null))
                            foreach (Transform t in o.GetComponentsInChildren<Transform>(true))
                            {
                                StaticEditorFlags lf = GameObjectUtility.GetStaticEditorFlags(t.gameObject);
                                if ((lf & StaticEditorFlags.OccluderStatic) == 0) continue;
                                GameObjectUtility.SetStaticEditorFlags(t.gameObject, lf & ~StaticEditorFlags.OccluderStatic);
                                ++layered;
                            }
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return "occlusion flags: " + occluder + " occluder+occludee, " + occludeeOnly + " occludee only (see-through), " + terrains +
                   " terrain(s), " + moving + " moving / haze / backdrop renderer(s) left out, " + layered + " layered object(s) not occluders, BatchingStatic cleared on " +
                   batchCleared;
        }

        /// The bake settings for a map @p sizeMetres across; returns them as a line.
        public static string Settings(float sizeMetres)
        {
            StaticOcclusionCulling.smallestOccluder = sizeMetres > LargeMap ? SmallestOccluderLarge : SmallestOccluder;
            StaticOcclusionCulling.smallestHole = SmallestHole;
            StaticOcclusionCulling.backfaceThreshold = BackfaceThreshold;
            return "occlusion settings: smallest occluder " + StaticOcclusionCulling.smallestOccluder + " m, smallest hole " + SmallestHole +
                   " m, backface threshold " + BackfaceThreshold;
        }

        /// The horizontal extent of @p roots' renderers, metres.
        static float SizeOf(IEnumerable<Transform> roots)
        {
            Bounds? b = null;
            foreach (Transform root in roots)
                foreach (Renderer r in root.GetComponentsInChildren<Renderer>(true))
                    if (r is MeshRenderer) { if (b == null) b = r.bounds; else { Bounds x = b.Value; x.Encapsulate(r.bounds); b = x; } }
            foreach (Terrain t in Object.FindObjectsOfType<Terrain>(true))
                if (t.terrainData != null)
                {
                    var tb = new Bounds(t.transform.position + t.terrainData.size * 0.5f, t.terrainData.size);
                    if (b == null) b = tb; else { Bounds x = b.Value; x.Encapsulate(tb); b = x; }
                }
            return b == null ? 0f : Mathf.Max(b.Value.size.x, b.Value.size.z);
        }

        [MenuItem("Castlemist/Occlusion: Resync Flags (in place)")]
        static void ResyncMenu() { Debug.Log("CASTLEMIST " + Resync(MapRoots())); }

        [MenuItem("Castlemist/Occlusion: Prepare and Bake (background)")]
        static void BakeMenu() { Debug.Log("CASTLEMIST " + PrepareAndBake()); }

        /// Resync, settings, and a background bake of the open scene; returns the report line. Unity's own baker.
        public static string PrepareAndBake()
        {
            if (StaticOcclusionCulling.isRunning) return "occlusion: a bake is already running";
            List<Transform> roots = MapRoots();
            if (roots.Count == 0) return "occlusion: no GW2_ map root or Terrain in the open scene";
            string flags = Resync(roots);
            string settings = Settings(SizeOf(roots));
            bool haveAreas = EditorSceneManager.GetActiveScene().GetRootGameObjects().Any(g => g.GetComponentsInChildren<Transform>(true).Any(t => t.name == AreasName));
            if (!haveAreas) settings += " | " + Areas(roots);
            bool started = StaticOcclusionCulling.GenerateInBackground();
            return flags + " | " + settings + " | bake " + (started ? "started in the background (save the scene when it finishes)" : "did not start");
        }

        public const string AreasName = "GW2 Occlusion Areas";
        public const float AreaCell = 24f, AreaHeight = 10f, PointBox = 24f;

        /// WP12 step 3 (2026-11-20): occlusion areas where the camera can be: the walkable floors of the map's colliders and
        /// terrains (ImmersiveLighting.WalkableBoxes, AreaCell cells, per storey, up to AreaHeight over the floor, tiles of at
        /// most 128 m), plus a PointBox cube around every spawn and waypoint no box holds. Without areas Umbra bakes view
        /// cells over the whole scene bounds (sky and sea included); with them, only here. Unity's manual (Occlusion Area, 2022.3)
        /// and reports/Open world VRChat optimisation.md: when the camera leaves every view volume no occlusion culling runs
        /// at all (everything in the frustum draws), so the areas must hold everywhere a player's head can be: the storey
        /// height and the points' cubes are that margin (gliding, mounts and deep swimming are not covered). Replaces the
        /// holder each run. ImportStep runs this on every import: its time on a large map is UNPROVEN (one RaycastAll per
        /// 6 m sample of every collider's bounds).
        public static string Areas(List<Transform> roots)
        {
            var sw = System.Diagnostics.Stopwatch.StartNew();
            var scene = EditorSceneManager.GetActiveScene();
            foreach (GameObject g in scene.GetRootGameObjects()) foreach (Transform t in g.GetComponentsInChildren<Transform>(true).Where(t => t.name == AreasName).ToList()) Object.DestroyImmediate(t.gameObject);
            var colliders = new List<Collider>();
            foreach (Transform root in roots)
                foreach (Collider c in root.GetComponentsInChildren<Collider>(true))
                    if (c.enabled && !c.isTrigger && c.gameObject.activeInHierarchy) colliders.Add(c);
            if (colliders.Count == 0) return "occlusion areas: no colliders under the map roots";
            List<Bounds> boxes = ImmersiveLighting.WalkableBoxes(colliders, AreaCell, AreaHeight);
            List<Vector3> points = Points(roots);
            int added = 0;
            foreach (Vector3 p in points)
                if (!boxes.Any(b => b.Contains(p))) { boxes.Add(new Bounds(p + Vector3.up * (AreaHeight * 0.5f - 2f), new Vector3(PointBox, AreaHeight + 4f, PointBox))); ++added; }
            var holder = new GameObject(AreasName);
            GameObject env = ImmersiveLighting.EnvRoot();
            if (env != null) holder.transform.SetParent(env.transform, false);
            for (int i = 0; i < boxes.Count; ++i)
            {
                var go = new GameObject("Area " + i);
                go.transform.SetParent(holder.transform, false);
                go.transform.position = boxes[i].center;
                var a = go.AddComponent<OcclusionArea>();
                a.center = Vector3.zero;
                a.size = boxes[i].size;
                ViewVolume(a);
            }
            EditorSceneManager.MarkSceneDirty(scene);
            return "occlusion areas: " + boxes.Count + " (" + (boxes.Count - added) + " walkable, " + added + " around spawn / waypoints of " + points.Count + "), from " +
                   colliders.Count + " collider(s) in " + sw.Elapsed.TotalSeconds.ToString("F1") + " s";
        }

        /// An area is a view volume (cells Umbra bakes for the camera) only with m_IsViewVolume, the inspector's "Is View
        /// Volume"; it is set explicitly rather than trusting the component's default (UNPROVEN that the default is on).
        public static void ViewVolume(OcclusionArea a)
        {
            var so = new SerializedObject(a);
            SerializedProperty p = so.FindProperty("m_IsViewVolume");
            if (p != null && !p.boolValue) { p.boolValue = true; so.ApplyModifiedPropertiesWithoutUndo(); }
        }

        /// Where a player starts or arrives: the scene descriptor's spawns (its own position without any) and every waypoint
        /// under @p roots.
        static List<Vector3> Points(List<Transform> roots)
        {
            var points = new List<Vector3>();
            Type sd = SceneSetup.FindType("VRC.SDK3.Components.VRCSceneDescriptor");
            if (sd != null)
                foreach (Component d in Object.FindObjectsByType(sd, FindObjectsInactive.Include, FindObjectsSortMode.None))
                {
                    if (sd.GetField("spawns")?.GetValue(d) is Transform[] sp && sp.Any(s => s != null)) points.AddRange(sp.Where(s => s != null).Select(s => s.position));
                    else points.Add(d.transform.position);
                }
            foreach (Transform root in roots)
            {
                Transform wps = root.Find(Waypoints.GroupName);
                if (wps != null) foreach (Transform p in wps) points.Add(p.position);
            }
            return points;
        }

        /// The spawn and waypoint positions no area holds (0 when there are no areas: Check reports that on its own).
        static int PointsOutside(List<Transform> roots)
        {
            var areas = Object.FindObjectsOfType<OcclusionArea>(true).Select(a => new Bounds(a.transform.TransformPoint(a.center), Vector3.Scale(a.size, a.transform.lossyScale))).ToList();
            if (areas.Count == 0) return 0;
            return Points(roots).Count(p => !areas.Any(b => b.Contains(p)));
        }

        /// WP12 step 6 (2026-11-20): the import's "occlusion" step, last before the save: flags resynced and the bake settings
        /// set (no bake: Prepare and Bake stays the user's), then Check. Returns the report lines.
        public static List<string> ImportStep()
        {
            var lines = new List<string>();
            List<Transform> roots = MapRoots();
            if (roots.Count == 0) { lines.Add("occlusion: no map root"); return lines; }
            lines.Add(Resync(roots));
            lines.Add(Settings(SizeOf(roots)));
            lines.Add(Areas(roots));
            lines.AddRange(Check(roots));
            return lines;
        }

        /// WP12's check: a see-through renderer flagged as an occluder, BatchingStatic anywhere under the roots, the settings
        /// off the chosen values, no areas on a map with colliders, and spawns / waypoints outside every area. One "occlusion check: PASS / FAIL ..." line first.
        public static List<string> Check(IEnumerable<Transform> roots)
        {
            var fails = new List<string>();
            int seeThroughOccluders = 0, batching = 0;
            foreach (Transform root in roots)
                foreach (Transform t in root.GetComponentsInChildren<Transform>(true))
                {
                    StaticEditorFlags f = GameObjectUtility.GetStaticEditorFlags(t.gameObject);
                    if ((f & StaticEditorFlags.BatchingStatic) != 0) ++batching;
                    if ((f & StaticEditorFlags.OccluderStatic) == 0) continue;
                    Renderer r = t.GetComponent<Renderer>();
                    if (r != null && !(r is ParticleSystemRenderer) && SceneSetup.SeeThrough(r)) ++seeThroughOccluders;
                }
            if (seeThroughOccluders > 0) fails.Add(seeThroughOccluders + " see-through renderer(s) flagged as occluders");
            int switchedOccluders = SwitchedRenderers().Count(r => (GameObjectUtility.GetStaticEditorFlags(r.gameObject) & StaticEditorFlags.OccluderStatic) != 0);
            if (switchedOccluders > 0) fails.Add(switchedOccluders + " distance-switched renderer(s) flagged as permanent occluders");
            if (batching > 0) fails.Add(batching + " object(s) with BatchingStatic");
            float size = SizeOf(roots);
            float want = size > LargeMap ? SmallestOccluderLarge : SmallestOccluder;
            if (!Mathf.Approximately(StaticOcclusionCulling.smallestOccluder, want) || !Mathf.Approximately(StaticOcclusionCulling.smallestHole, SmallestHole) ||
                !Mathf.Approximately(StaticOcclusionCulling.backfaceThreshold, BackfaceThreshold))
                fails.Add("bake settings off the chosen values");
            int areas = Object.FindObjectsOfType<OcclusionArea>(true).Length;
            bool colliders = roots.Any(r => r.GetComponentInChildren<Collider>(true) != null);
            if (areas == 0 && colliders) fails.Add("no occlusion areas while the map has colliders");
            int outside = PointsOutside(roots.ToList());
            if (outside > 0) fails.Add(outside + " spawn / waypoint position(s) outside every occlusion area");
            var lines = new List<string> { "occlusion check: " + (fails.Count == 0 ? "PASS" : "FAIL: " + string.Join("; ", fails)) };
            lines.Add("occlusion areas: " + areas);
            lines.Add(Status());
            return lines;
        }

        /// One status line: running or not, and the baked data size.
        public static string Status()
        {
            return "occlusion: " + (StaticOcclusionCulling.isRunning ? "baking" : "idle") + ", data " + StaticOcclusionCulling.umbraDataSize + " bytes";
        }
    }
}
