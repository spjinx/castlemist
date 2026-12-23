// castlemist world export: frame-time settings on an imported world without re-importing it
// (2026-10-26). Castlemist > Performance Pass. What new imports already get:
//   particles   every ParticleSystem (model prefabs and the scene) culls by Pause: off screen it
//               stops (ParticleEffects; Automatic kept 5272 non-procedural systems simulating unseen)
//   animators   placed props' Animators cull completely off screen (no state, no events); doors keep
//               CullUpdateTransforms (ProximityDoors), demolishables too (Demolishables)
//   particle LOD a model's particle renderers join every level of its LODGroup: they cull with the
//               prop (a lantern's flame drew on after the lantern culled; ~7 ms of a 46 ms editor frame
//               went to particle renderers)
//   shadows     placed props under SmallShadow metres across cast no shadow (the sun's shadow maps drew
//               8370 such casters in Lion's Arch; at that size their shadows are a few pixels)
//   terrain     heightmap pixel error PixelError, one-sided shadows, grass (details) to DetailDistance
// ScaleCullDistances (not in the pass: it trades distance for frame time) culls props nearer.
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Castlemist
{
    public static class Performance
    {
        [MenuItem("Castlemist/Performance Pass (particles, animators, shadows, terrain)")]
        public static void Menu() { Debug.Log("CASTLEMIST " + Apply()); }

        public const float SmallShadow = 3f;
        public const float PixelError = 10f;
        public const float DetailDistance = 75f;

        public static string Apply()
        {
            string root = Path.GetDirectoryName(EditorSceneManager.GetActiveScene().path)?.Replace('\\', '/');
            if (string.IsNullOrEmpty(root) || !File.Exists(root + "/manifest.json")) return "performance: the open scene is not in a castlemist export folder";
            int prefabs = 0, systems = 0, lods = 0;
            foreach (string g in AssetDatabase.FindAssets("t:Prefab", new[] { root + "/Prefabs" }))
            {
                string path = AssetDatabase.GUIDToAssetPath(g);
                var asset = AssetDatabase.LoadAssetAtPath<GameObject>(path);
                if (asset == null || !asset.GetComponentsInChildren<ParticleSystem>(true).Any()) continue;
                GameObject contents = PrefabUtility.LoadPrefabContents(path);
                try
                {
                    lods += ParticlesInLods(contents);
                    foreach (ParticleSystem p in contents.GetComponentsInChildren<ParticleSystem>(true))
                    {
                        var main = p.main;
                        if (main.cullingMode == ParticleSystemCullingMode.Pause) continue;
                        main.cullingMode = ParticleSystemCullingMode.Pause;
                        ++systems;
                    }
                    PrefabUtility.SaveAsPrefabAsset(contents, path);
                    ++prefabs;
                }
                finally { PrefabUtility.UnloadPrefabContents(contents); }
            }
            int scene = 0;
            foreach (ParticleSystem p in Object.FindObjectsByType<ParticleSystem>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                var main = p.main;
                if (main.cullingMode == ParticleSystemCullingMode.Pause) continue;
                main.cullingMode = ParticleSystemCullingMode.Pause;
                ++scene;
            }
            System.Type demolishable = SceneSetup.FindType("Castlemist.GW2Demolishable");
            int animators = 0;
            System.Type door = SceneSetup.FindType("Castlemist.GW2ProximityDoor");
            foreach (Animator a in Object.FindObjectsByType<Animator>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                if (a.cullingMode == AnimatorCullingMode.CullCompletely) continue;
                if (demolishable != null && a.GetComponent(demolishable) != null) continue;
                if (door != null && a.GetComponentInChildren(door, true) != null) continue;
                if (!a.transform.IsChildOf(MapRoot(a.transform))) continue;
                // 2026-10-26: CullCompletely, not CullUpdateTransforms: that still ran every state machine
                // and fired every sound event off screen (4.9 ms in Lion's Arch).
                a.cullingMode = AnimatorCullingMode.CullCompletely;
                ++animators;
            }
            int shadows = 0;
            foreach (MeshRenderer r in Object.FindObjectsByType<MeshRenderer>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                if (r.shadowCastingMode == UnityEngine.Rendering.ShadowCastingMode.Off || r.bounds.size.magnitude >= SmallShadow) continue;
                Transform t = r.transform;
                while (t.parent != null && t.parent.name != "Props") t = t.parent;
                if (t.parent == null) continue;   // only placed props
                r.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off;
                ++shadows;
            }
            int terrains = 0;
            foreach (Terrain t in Object.FindObjectsByType<Terrain>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                t.heightmapPixelError = Mathf.Max(t.heightmapPixelError, PixelError);
                t.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.On;
                t.detailObjectDistance = Mathf.Min(t.detailObjectDistance, DetailDistance);
                ++terrains;
            }
            AssetDatabase.SaveAssets();
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return "performance: " + shadows + " small prop(s) cast no shadow, " + terrains + " terrain(s) lighter; " + systems + " particle system(s) in " + prefabs + " prefab(s) + " + scene + " in the scene pause off screen, " +
                   lods + " particle renderer(s) put in their prop's LODGroup; " +
                   animators + " animator(s) cull off screen";
        }

        /// The importer's remembered Distance (the window's slider; the cull scale divides it), which
        /// Refresh rebuilds the LOD culls with.
        public const string DistancePref = "Castlemist.ImportWorld.Distance";
        public static float Distance()
        {
            return Mathf.Clamp(EditorPrefs.GetFloat(DistancePref, 1f), ImportOptions.MinDistance, ImportOptions.MaxDistance);
        }

        /// Every LODGroup's transition heights (model prefabs, foliage prefabs, and placements that
        /// override theirs) x @p factor, capped below 1: factor 2 culls and switches LODs at half the
        /// distance, as a lodBias of half would (Lion's Arch, editor render CPU: 44.5 ms -> 33.7 ms at 2,
        /// 22.5 ms at 4). 1 / factor undoes it.
        public static string ScaleCullDistances(float factor)
        {
            string root = Path.GetDirectoryName(EditorSceneManager.GetActiveScene().path)?.Replace('\\', '/');
            if (string.IsNullOrEmpty(root) || !File.Exists(root + "/manifest.json") || !(factor > 0f)) return "cull: the open scene is not in a castlemist export folder";
            bool Scale(LODGroup g)
            {
                LOD[] ls = g.GetLODs();
                if (ls.Length == 0) return false;
                float cap = 0.999f;
                for (int i = 0; i < ls.Length; ++i)
                {
                    ls[i].screenRelativeTransitionHeight = Mathf.Min(ls[i].screenRelativeTransitionHeight * factor, cap);
                    cap = ls[i].screenRelativeTransitionHeight * 0.999f;   // strictly decreasing
                }
                LodGroups.SetLods(g, ls);
                return true;
            }
            int prefabs = 0, overrides = 0;
            foreach (string g in AssetDatabase.FindAssets("t:Prefab", new[] { root + "/Prefabs" }))
            {
                string path = AssetDatabase.GUIDToAssetPath(g);
                var asset = AssetDatabase.LoadAssetAtPath<GameObject>(path);
                if (asset == null || asset.GetComponentInChildren<LODGroup>(true) == null) continue;
                GameObject contents = PrefabUtility.LoadPrefabContents(path);
                try
                {
                    foreach (LODGroup lg in contents.GetComponentsInChildren<LODGroup>(true)) Scale(lg);
                    PrefabUtility.SaveAsPrefabAsset(contents, path);
                    ++prefabs;
                }
                finally { PrefabUtility.UnloadPrefabContents(contents); }
            }
            // Placements whose LODGroup overrides the prefab's (OVERRIDE_LOD) or that are no prefab.
            foreach (LODGroup lg in Object.FindObjectsByType<LODGroup>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                bool own = !PrefabUtility.IsPartOfPrefabInstance(lg) ||
                           PrefabUtility.GetPropertyModifications(lg)?.Any(m => m.target is LODGroup && m.propertyPath.Contains("m_LODs")) == true;
                if (own && Scale(lg)) ++overrides;
            }
            // What a Refresh rebuilds the culls with from now on.
            EditorPrefs.SetFloat(DistancePref, Mathf.Clamp(Distance() / factor, ImportOptions.MinDistance, ImportOptions.MaxDistance));
            AssetDatabase.SaveAssets();
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return "cull: LOD heights x" + factor + " in " + prefabs + " prefab(s) and " + overrides + " placement(s)";
        }

        /// Metres within which every LODGroup still draws, however small (2026-10-26: at a quarter of the
        /// cull distances, small props vanished 5-15 m away).
        // 2026-11-10 (the user: "fewer shadow casters", Comosus Isle at ~1400 casters x 4 cascades): only props at least
        // this many metres across (bounds diagonal) cast the sun's shadows; the terrain always does.
        public const float BigShadow = 12f;

        [MenuItem("Castlemist/Fewer Shadow Casters (only big props)")]
        static void ShadowMenu() { Debug.Log("CASTLEMIST " + ShadowCastersOver(BigShadow)); }

        /// Every prop renderer of the open scene under @p minSize metres across stops casting shadows (props at or above it
        /// cast). Renderers of the castlemist environment (proxies, water, sky) are left as they are. Safe to run again.
        public static string ShadowCastersOver(float minSize)
        {
            var scene = EditorSceneManager.GetActiveScene();
            int off = 0, kept = 0;
            foreach (GameObject root in scene.GetRootGameObjects())
            {
                bool map = (root.name.StartsWith("GW2_") && root.name.Substring(4).All(char.IsDigit)) || root.name == HomesteadLayers.GroupName;
                if (!map) continue;
                foreach (Renderer r in root.GetComponentsInChildren<Renderer>(true))
                {
                    if (r is ParticleSystemRenderer || r.GetComponentInParent<Terrain>() != null) continue;
                    if (r.shadowCastingMode == UnityEngine.Rendering.ShadowCastingMode.Off) continue;
                    if (r.bounds.size.magnitude >= minSize) { ++kept; continue; }
                    r.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off;
                    EditorUtility.SetDirty(r);
                    ++off;
                }
            }
            EditorSceneManager.MarkSceneDirty(scene);
            return "shadows: " + off + " prop renderer(s) under " + minSize + " m stop casting, " + kept + " still cast";
        }

        [MenuItem("Castlemist/Shadows: Not Underwater, Not Ground Cover")]
        static void UnderwaterShadowMenu() { Debug.Log("CASTLEMIST " + NoShadowsUnderwaterOrPatches()); }

        /// 2026-11-10 (Comosus Isle: ~1300 kelp plants casting the sun's shadow under the sea): nothing wholly below the
        /// water plane casts sun shadows, nor the merged ground-cover foliage patches (Foliage/Patches). Safe to run again.
        public static string NoShadowsUnderwaterOrPatches()
        {
            var scene = EditorSceneManager.GetActiveScene();
            Transform water = Object.FindObjectsByType<Transform>(FindObjectsInactive.Include, FindObjectsSortMode.None).FirstOrDefault(t => t.name == "GW2 Water Plane" && t.gameObject.scene == scene);
            float wy = water != null ? water.position.y : float.NegativeInfinity;
            int under = 0, patches = 0;
            foreach (GameObject root in scene.GetRootGameObjects())
                foreach (Renderer r in root.GetComponentsInChildren<Renderer>(true))
                {
                    if (r is ParticleSystemRenderer || r.shadowCastingMode == UnityEngine.Rendering.ShadowCastingMode.Off) continue;
                    bool patch = r.transform.parent != null && r.transform.parent.name == "Patches";
                    bool sub = r.bounds.max.y < wy + 0.5f && r.GetComponentInParent<Terrain>() == null;
                    if (!patch && !sub) continue;
                    r.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off;
                    EditorUtility.SetDirty(r);
                    if (patch) ++patches; else ++under;
                }
            EditorSceneManager.MarkSceneDirty(scene);
            return "shadows: " + under + " underwater renderer(s) and " + patches + " ground-cover patch(es) stop casting";
        }

        [MenuItem("Castlemist/Fast Frame (no depth pass: sun shadows off, haze as fog)")]
        static void FastFrameMenu() { Debug.Log("CASTLEMIST " + FastFrame()); }

        /// 2026-11-11 (the user: "make this run at 90-120fps"): Unity's forward renderer draws the whole visible scene a
        /// second time into the camera depth texture whenever a light casts realtime shadows (the screen-space shadow
        /// pass), and the GW2 Haze volume asks for that texture too. Hearth's Glow: UpdateDepthTexture 6-13 ms, the shadow
        /// maps 1-3 ms more. Off: the directional lights cast no realtime shadow (the bakes keep the static shading), the
        /// GMMenu performance panel's Fog, Sun Shadows and Haze switches start off (GW2Performance.startOff; players can
        /// still turn them on), and Unity's linear fog from the manifest's haze stands in for the haze volume (the GW2
        /// shaders apply it). Soft particles fall back to no fade (the shaders check
        /// for the depth texture). The underwater haze stays: it draws only below the water. Safe to run again.
        /// 2026-11-12 (the user: "i want the map to look beautiful even while having the option to be performant"): the
        /// opposite of FastFrame for the GMMenu performance panel: every switch starts on (fog, Light Volume fog, haze, sun and
        /// avatar shadows); players turn things off themselves or press Lowest. The Sun casts soft shadows again (the panel
        /// keeps that as the "on" shadow type). Rerun the GMMenu tool first so the panel has every switch.
        [MenuItem("Castlemist/Performance Panel: Everything On By Default")]
        static void BeautifulMenu() { Debug.Log("CASTLEMIST " + BeautifulDefaults()); }

        public static string BeautifulDefaults()
        {
            System.Type pt = SceneSetup.FindType("Castlemist.GW2Performance");
            int panels = 0;
            if (pt != null)
                foreach (Object comp in Object.FindObjectsByType(pt, FindObjectsInactive.Include, FindObjectsSortMode.None))
                {
                    SceneSetup.SetField((Component)comp, "startOff", new bool[13]);
                    SceneSetup.CopyProxyToUdon((Component)comp);
                    ++panels;
                }
            Light sun = RenderSettings.sun;
            if (sun != null && sun.shadows == LightShadows.None) { Undo.RecordObject(sun, "Sun shadows"); sun.shadows = LightShadows.Soft; EditorUtility.SetDirty(sun); }
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return "performance panel: everything starts on (" + panels + " panel(s)); sun shadows " + (sun != null ? sun.shadows.ToString() : "-");
        }

        public static string FastFrame()
        {
            var scene = EditorSceneManager.GetActiveScene();
            string root = Path.GetDirectoryName(scene.path)?.Replace('\\', '/');
            var parts = new List<string>();
            // The GMMenu's performance panel puts the sun's shadows back and asks for the depth texture for its Fog / Haze
            // switches on Start: those switches start off instead (the player can still turn them on).
            System.Type pt = SceneSetup.FindType("Castlemist.GW2Performance");
            int panels = 0;
            if (pt != null)
                foreach (Object comp in Object.FindObjectsByType(pt, FindObjectsInactive.Include, FindObjectsSortMode.None))
                {
                    var off = new bool[12];
                    off[0] = true; off[2] = true; off[5] = true;   // Fog, Sun Shadows, Haze
                    SceneSetup.SetField((Component)comp, "startOff", off);
                    SceneSetup.CopyProxyToUdon((Component)comp);
                    ++panels;
                }
            parts.Add(panels > 0 ? "performance panel: Fog, Sun Shadows and Haze start off (" + panels + ")" : "no performance panel");
            int suns = 0;
            foreach (Light l in Object.FindObjectsByType<Light>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                if (l.type != LightType.Directional || l.shadows == LightShadows.None) continue;
                l.shadows = LightShadows.None;
                EditorUtility.SetDirty(l);
                ++suns;
            }
            parts.Add(suns + " directional light(s) without realtime shadows");
            // what an earlier version switched off by hand: back on, the panel switches them now
            foreach (Transform t in Object.FindObjectsByType<Transform>(FindObjectsInactive.Include, FindObjectsSortMode.None))
                if (t.name == "GW2 Shadow Distance" && !t.gameObject.activeSelf) t.gameObject.SetActive(true);
            foreach (Renderer r in Object.FindObjectsByType<Renderer>(FindObjectsInactive.Include, FindObjectsSortMode.None))
                if (!r.enabled && r.sharedMaterial != null && r.sharedMaterial.shader != null && r.sharedMaterial.shader.name == "Castlemist/GW2 Haze" && r.name == "GW2 Haze") { r.enabled = true; EditorUtility.SetDirty(r); }
            string fog = "no manifest";
            if (!string.IsNullOrEmpty(root) && File.Exists(root + "/manifest.json"))
            {
                WorldManifest m = WorldManifest.Parse(File.ReadAllText(root + "/manifest.json"));
                GameObject mapRoot = scene.GetRootGameObjects().FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
                float scale = mapRoot != null ? mapRoot.transform.localScale.x : 0.0254f;
                EnvironmentMath.Fog f = m.Environment != null ? EnvironmentMath.FogFromHaze(m.Environment.Haze, scale) : null;
                if (f != null)
                {
                    RenderSettings.fog = true;
                    RenderSettings.fogMode = FogMode.Linear;
                    RenderSettings.fogColor = new Color((float)f.Color[0], (float)f.Color[1], (float)f.Color[2], 1f);
                    RenderSettings.fogStartDistance = (float)f.Start;
                    RenderSettings.fogEndDistance = (float)f.End;
                    fog = "linear " + f.Start.ToString("F0") + ".." + f.End.ToString("F0") + " m";
                }
                else fog = "the manifest's haze has no distance range: no fog";
            }
            parts.Add("Unity fog " + fog);
            EditorSceneManager.MarkSceneDirty(scene);
            return "fast frame: " + string.Join("; ", parts);
        }

        [MenuItem("Castlemist/Shadows: Not Terrain Grass")]
        static void TerrainGrassShadowMenu() { Debug.Log("CASTLEMIST " + NoShadowsTerrainGrass()); }

        /// 2026-11-11 (the user: "Terrain grass is casting shadows"): the terrains' detail meshes (instanced grass) have no
        /// per-renderer shadow switch, so the materials they draw with get their ShadowCaster pass turned off. Safe to run again.
        public static string NoShadowsTerrainGrass()
        {
            var mats = new HashSet<Material>();
            int terrains = 0;
            foreach (Terrain t in Object.FindObjectsByType<Terrain>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                if (t.terrainData == null) continue;
                ++terrains;
                foreach (DetailPrototype p in t.terrainData.detailPrototypes)
                    if (p.usePrototypeMesh && p.prototype != null)
                        foreach (Renderer r in p.prototype.GetComponentsInChildren<Renderer>(true))
                            foreach (Material m in r.sharedMaterials) if (m != null) mats.Add(m);
            }
            int n = 0;
            foreach (Material m in mats)
            {
                bool sw = m.HasProperty("_NoShadowCast");
                if (!m.GetShaderPassEnabled("ShadowCaster") && (!sw || m.GetFloat("_NoShadowCast") > 0.5f)) continue;
                m.SetShaderPassEnabled("ShadowCaster", false);
                if (sw) m.SetFloat("_NoShadowCast", 1);   // the detail renderer draws the pass anyway: the shader skips it
                EditorUtility.SetDirty(m);
                ++n;
            }
            AssetDatabase.SaveAssets();
            return "shadows: terrain grass on " + terrains + " terrain(s): " + n + " of " + mats.Count + " grass material(s) stop casting";
        }

        [MenuItem("Castlemist/Shadows: Not Ground-Cover Props (grass, flowers)")]
        static void GroundCoverShadowMenu() { Debug.Log("CASTLEMIST " + NoShadowsGroundCoverProps()); }

        static readonly System.Text.RegularExpressions.Regex GroundCoverName =
            new System.Text.RegularExpressions.Regex("grass|flower|weed|clover|wheat|crop|fern|plant", System.Text.RegularExpressions.RegexOptions.IgnoreCase);
        public const float GroundCoverMaxHeight = 8f;   // metres: a part taller than this (tree leaves) keeps casting

        /// 2026-11-11 (Hearth's Glow, the user: "grass foliage to NOT cast shadows"): grass fields placed as map props
        /// (model 3378382: pinkflowers_*, grass_*, and plain polySurface_* field meshes up to 80 m across) cast like any prop.
        /// A placed model (its outermost prefab instance: map props and homestead decorations alike, the merge's hidden
        /// originals too) is ground cover when any of its parts is named like grass/flowers/plants; its alpha-tested parts
        /// under GroundCoverMaxHeight m tall stop casting. Rerun the layout merge (it splits by shadow mode) and Shadow
        /// Distance after. Safe to run again.
        public static string NoShadowsGroundCoverProps()
        {
            var scene = EditorSceneManager.GetActiveScene();
            int props = 0, parts = 0;
            var placed = new HashSet<GameObject>();
            foreach (GameObject root in scene.GetRootGameObjects())
                foreach (Renderer r in root.GetComponentsInChildren<Renderer>(true))
                {
                    GameObject p = PrefabUtility.GetOutermostPrefabInstanceRoot(r.gameObject);
                    if (p != null) placed.Add(p);
                }
            foreach (GameObject prop in placed)
                    {
                        Renderer[] rs = prop.GetComponentsInChildren<Renderer>(true);
                        if (!rs.Any(r => GroundCoverName.IsMatch(r.name))) continue;
                        bool any = false;
                        foreach (Renderer r in rs)
                        {
                            if (r is ParticleSystemRenderer || r.shadowCastingMode == UnityEngine.Rendering.ShadowCastingMode.Off) continue;
                            if (r.bounds.size.y >= GroundCoverMaxHeight) continue;
                            if (!r.sharedMaterials.Any(m => m != null && m.HasProperty("_AlphaTest") && m.GetFloat("_AlphaTest") > 0.5f)) continue;
                            r.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off;
                            EditorUtility.SetDirty(r);
                            ++parts; any = true;
                        }
                        if (any) ++props;
                    }
            EditorSceneManager.MarkSceneDirty(scene);
            return "shadows: " + parts + " ground-cover part(s) of " + props + " prop(s) stop casting";
        }

        /// 2026-11-10: the homestead layout's decorations without a LODGroup (Kraken's Rest: 8069 renderers, 1991 groups)
        /// drew at any distance: each such placement gets a one-level LODGroup culling it below @p cullHeight of the screen
        /// (x lodBias), then KeepNear. Safe to run again.
        public static string CullLooseLayoutProps(float cullHeight, float keepNear)
        {
            GameObject group = EditorSceneManager.GetActiveScene().GetRootGameObjects().FirstOrDefault(g => g.name == HomesteadLayers.GroupName);
            if (group == null) return "layout cull: no " + HomesteadLayers.GroupName;
            int made = 0;
            foreach (Transform props in group.GetComponentsInChildren<Transform>(true).Where(t => t.name == "Props").ToList())
                foreach (Transform inst in props)
                {
                    if (inst.GetComponentInChildren<LODGroup>(true) != null) continue;
                    var rs = inst.GetComponentsInChildren<Renderer>(true).Where(r => !(r is ParticleSystemRenderer)).ToArray();
                    if (rs.Length == 0) continue;
                    var lg = inst.gameObject.AddComponent<LODGroup>();
                    lg.SetLODs(new[] { new LOD(cullHeight, rs) });
                    lg.RecalculateBounds();
                    KeepNear(lg, keepNear);
                    ++made;
                }
            EditorSceneManager.MarkSceneDirty(group.scene);
            return "layout cull: " + made + " decoration(s) given a LODGroup (cull below " + cullHeight + " of the screen, drawn within " + keepNear + " m)";
        }

        /// 2026-11-10: the homestead layouts' own prefab folders (Assets/Castlemist_Exports/homestead_*/Prefabs): their LOD
        /// heights x @p factor (as ScaleCullDistances does the map's), then KeepNear @p keepNear. Layouts that are not in the
        /// open scene are skipped. Safe to run once per factor (a second run scales again).
        public static string ScaleLayoutCullDistances(float factor, float keepNear)
        {
            GameObject group = EditorSceneManager.GetActiveScene().GetRootGameObjects().FirstOrDefault(g => g.name == HomesteadLayers.GroupName);
            if (group == null) return "layout lods: no " + HomesteadLayers.GroupName;
            var folders = new HashSet<string>();
            foreach (LODGroup lg in group.GetComponentsInChildren<LODGroup>(true))
            {
                string src = PrefabUtility.GetPrefabAssetPathOfNearestInstanceRoot(lg);
                if (string.IsNullOrEmpty(src)) continue;
                folders.Add(Path.GetDirectoryName(src).Replace('\\', '/'));
            }
            int prefabs = 0;
            foreach (string folder in folders)
                foreach (string g in AssetDatabase.FindAssets("t:Prefab", new[] { folder }))
                {
                    string path = AssetDatabase.GUIDToAssetPath(g);
                    GameObject contents = PrefabUtility.LoadPrefabContents(path);
                    try
                    {
                        bool any = false;
                        foreach (LODGroup lg in contents.GetComponentsInChildren<LODGroup>(true))
                        {
                            LOD[] ls = lg.GetLODs();
                            if (ls.Length == 0) continue;
                            float cap = 0.999f;
                            for (int i = 0; i < ls.Length; ++i)
                            {
                                ls[i].screenRelativeTransitionHeight = Mathf.Min(ls[i].screenRelativeTransitionHeight * factor, cap);
                                cap = ls[i].screenRelativeTransitionHeight * 0.999f;
                            }
                            LodGroups.SetLods(lg, ls);
                            KeepNear(lg, keepNear);
                            any = true;
                        }
                        if (any) { PrefabUtility.SaveAsPrefabAsset(contents, path); ++prefabs; }
                    }
                    finally { PrefabUtility.UnloadPrefabContents(contents); }
                }
            int keptNear = 0;
            foreach (LODGroup lg in group.GetComponentsInChildren<LODGroup>(true)) if (KeepNear(lg, keepNear)) ++keptNear;
            AssetDatabase.SaveAssets();
            EditorSceneManager.MarkSceneDirty(group.scene);
            return "layout lods: x" + factor + " in " + prefabs + " prefab(s) of " + folders.Count + " folder(s); " + keptNear + " placement(s) kept within " + keepNear + " m";
        }

        public const float KeepNearMetres = 40f;

        [MenuItem("Castlemist/Keep Small Props Visible Nearby (40 m)")]
        public static void KeepNearMenu() { Debug.Log("CASTLEMIST " + KeepNearAll(KeepNearMetres)); }

        /// @p g's cull height capped so it draws within @p metres: a LODGroup culls below
        /// screenRelativeTransitionHeight = size / (2 d tan(fov / 2)) x lodBias; taken at a 90 degree
        /// field of view (VR's is about that or wider) and lodBias 1. Returns whether it changed.
        public static bool KeepNear(LODGroup g, float metres)
        {
            LOD[] ls = g.GetLODs();
            if (ls.Length == 0) return false;
            Vector3 s = g.transform.lossyScale;
            float size = g.size * Mathf.Max(Mathf.Abs(s.x), Mathf.Max(Mathf.Abs(s.y), Mathf.Abs(s.z)));
            float cap = size / (2f * Mathf.Max(metres, 0.01f));
            int last = ls.Length - 1;
            if (!(ls[last].screenRelativeTransitionHeight > cap)) return false;
            // Only the cull height, through its serialized field: on a prefab instance that overrides that
            // one value, not the LOD renderer lists (which a prefab rebuild would leave dangling).
            var so = new SerializedObject(g);
            SerializedProperty h = so.FindProperty("m_LODs.Array.data[" + last + "].screenRelativeHeight");
            if (h == null) { ls[last].screenRelativeTransitionHeight = cap; LodGroups.SetLods(g, ls); return true; }
            h.floatValue = cap;
            so.ApplyModifiedPropertiesWithoutUndo();
            return true;
        }

        /// KeepNear over every LODGroup of the export's prefabs (models, foliage) and the open scene's own.
        public static string KeepNearAll(float metres)
        {
            string root = Path.GetDirectoryName(EditorSceneManager.GetActiveScene().path)?.Replace('\\', '/');
            if (string.IsNullOrEmpty(root) || !File.Exists(root + "/manifest.json")) return "keep near: the open scene is not in a castlemist export folder";
            int prefabs = 0, groups = 0;
            foreach (string g in AssetDatabase.FindAssets("t:Prefab", new[] { root + "/Prefabs" }))
            {
                string path = AssetDatabase.GUIDToAssetPath(g);
                var asset = AssetDatabase.LoadAssetAtPath<GameObject>(path);
                if (asset == null || asset.GetComponentInChildren<LODGroup>(true) == null) continue;
                GameObject contents = PrefabUtility.LoadPrefabContents(path);
                try
                {
                    int n = 0;
                    foreach (LODGroup lg in contents.GetComponentsInChildren<LODGroup>(true)) if (KeepNear(lg, metres)) ++n;
                    if (n > 0) { PrefabUtility.SaveAsPrefabAsset(contents, path); ++prefabs; groups += n; }
                }
                finally { PrefabUtility.UnloadPrefabContents(contents); }
            }
            // Every placement at its placed scale (props are placed smaller than their model: the prefab's
            // size missed 6457 of them), foliage patches and OVERRIDE_LOD placements included.
            int own = 0;
            foreach (LODGroup lg in Object.FindObjectsByType<LODGroup>(FindObjectsInactive.Include, FindObjectsSortMode.None))
                if (KeepNear(lg, metres)) ++own;
            AssetDatabase.SaveAssets();
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return "keep near: " + groups + " LODGroup(s) in " + prefabs + " prefab(s) and " + own + " in the scene now draw within " + metres + " m";
        }

        /// @p root's particle renderers added to every level of its LODGroup (none: nothing); returns how
        /// many were not in it yet.
        [MenuItem("Castlemist/Particles Within 40 m (in place)")]
        static void ParticlesNearMenu() { Debug.Log("CASTLEMIST " + ParticlesNear(ParticleMetres)); }

        public const float ParticleMetres = 40f;

        /// 2026-11-12 (the user: "90-120fps"): a placed prop's particle effects (fires, smoke, embers, glows) culled
        /// beyond @p metres. ParticlesInLods put them in every level of their prop's LODGroup, so they drew as far as the
        /// prop (Hearth's Glow: ~210 effect draws in a homestead view). Each one leaves its prop's levels and gets a
        /// LODGroup of its own (2 m, one level ending at @p metres at a 60 degree view and the quality lodBias). Map props
        /// and homestead decorations; the world's particle fields and the far-tile switching are untouched.
        /// Safe to run again.
        public static string ParticlesNear(float metres)
        {
            float h = 2f / (2f * metres * Mathf.Tan(30f * Mathf.Deg2Rad)) / Mathf.Max(QualitySettings.lodBias, 0.01f);
            int moved = 0, groups = 0;
            foreach (ParticleSystemRenderer pr in Object.FindObjectsByType<ParticleSystemRenderer>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                bool prop = false;
                for (Transform t = pr.transform.parent; t != null; t = t.parent) if (t.name == "Props") { prop = true; break; }
                if (!prop) continue;
                foreach (LODGroup g in pr.GetComponentsInParent<LODGroup>(true))
                {
                    if (g.gameObject == pr.gameObject) continue;
                    LOD[] ls = g.GetLODs();
                    bool ch = false;
                    for (int i = 0; i < ls.Length; ++i)
                        if (ls[i].renderers.Contains(pr)) { ls[i].renderers = ls[i].renderers.Where(r => r != pr).ToArray(); ch = true; }
                    if (ch) { g.SetLODs(ls); EditorUtility.SetDirty(g); ++moved; }
                }
                LODGroup own = pr.GetComponent<LODGroup>();
                if (own == null) { own = pr.gameObject.AddComponent<LODGroup>(); ++groups; }
                own.localReferencePoint = Vector3.zero;
                Vector3 ls2 = pr.transform.lossyScale;
                float sc = Mathf.Max(Mathf.Abs(ls2.x), Mathf.Abs(ls2.y), Mathf.Abs(ls2.z), 1e-6f);
                own.size = 2f / sc;
                own.SetLODs(new[] { new LOD(h, new Renderer[] { pr }) });
                EditorUtility.SetDirty(own);
            }
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return "particles: " + moved + " effect(s) out of their prop's levels, " + groups + " given their own " + metres + " m cull";
        }

        public static int ParticlesInLods(GameObject root)
        {
            LODGroup g = root.GetComponent<LODGroup>();
            if (g == null) return 0;
            LOD[] ls = g.GetLODs();
            if (ls.Length == 0) return 0;
            var ps = root.GetComponentsInChildren<ParticleSystemRenderer>(true);
            int added = 0;
            for (int i = 0; i < ls.Length; ++i)
            {
                var missing = ps.Where(r => !ls[i].renderers.Contains(r)).Cast<Renderer>().ToArray();
                if (missing.Length == 0) continue;
                if (i == 0) added = missing.Length;
                ls[i].renderers = ls[i].renderers.Concat(missing).ToArray();
            }
            if (added > 0) LodGroups.SetLods(g, ls);   // the size stays the meshes'
            return added;
        }

        /// The GW2_<fileId> root @p t sits under (only the map's props are touched, not the world's own rigs).
        static Transform MapRoot(Transform t)
        {
            Transform r = t.root;
            return r.name.StartsWith("GW2_") ? r : t;
        }
    }
}
