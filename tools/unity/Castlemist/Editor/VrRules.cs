// castlemist: two VR rules held everywhere Castlemist is installed (the world, avatar and skill-FX projects all
// reference this assembly). 2026-11-11, the user: "no particle that gets imported should ever have 'roll' on, as
// well as enforce shaders to have stereoscopic which is what vr uses".
//
//   particles  ParticleSystemRenderer.allowRoll off: with it on, camera-facing particles roll with the head in VR
//              (tilt your head and the sprites turn with it). Forced off whenever a scene or a prefab (prefab mode)
//              is saved, and by Castlemist > VR Rules (in place) on the open scene and every prefab in the project.
//   shaders    single-pass instanced stereo (VRChat's VR path): a shader imported under a Castlemist folder that
//              has a vertex program but none of the stereo macros (UNITY_VERTEX_OUTPUT_STEREO, ...) logs an error;
//              the menu also lists the open scene's materials whose shader is not stereo safe (third-party ones
//              too). tools/unity/check_shader_stereo.py is the strict, per-pass check of the Castlemist shaders.
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace Castlemist
{
    [InitializeOnLoad]
    public static class VrRules
    {
        static VrRules()
        {
            EditorSceneManager.sceneSaving -= OnSceneSaving;
            EditorSceneManager.sceneSaving += OnSceneSaving;
            PrefabStage.prefabSaving -= OnPrefabSaving;
            PrefabStage.prefabSaving += OnPrefabSaving;
        }

        static void OnSceneSaving(Scene scene, string path)
        {
            int n = 0;
            foreach (GameObject root in scene.GetRootGameObjects()) n += NoRoll(root);
            if (n > 0) Debug.Log("CASTLEMIST VR rules: particle roll off on " + n + " renderer(s) in " + scene.name);
            // 2026-11-11: a VRCWorld added after the scene setup had no ReferenceCamera, so VRChat ran with no post
            // processing at all (no bloom, no GW2 LUTs, no zone looks). Link ours whenever it is missing.
            try { SceneSetup.LinkReferenceCamera(); } catch (System.Exception e) { Debug.LogWarning("CASTLEMIST VR rules: reference camera not linked: " + e.Message); }
        }

        static void OnPrefabSaving(GameObject root) { NoRoll(root); }

        /// allowRoll off on every particle renderer under @p root; returns how many changed.
        public static int NoRoll(GameObject root)
        {
            int n = 0;
            foreach (ParticleSystemRenderer r in root.GetComponentsInChildren<ParticleSystemRenderer>(true))
            {
                if (!r.allowRoll) continue;
                r.allowRoll = false;
                EditorUtility.SetDirty(r);
                ++n;
            }
            return n;
        }

        [MenuItem("Castlemist/VR Rules: No Particle Roll, Stereo Shader Audit (in place)")]
        static void Menu() { Debug.Log("CASTLEMIST " + Apply()); }

        /// Particle roll off in the open scene(s) and every prefab under Assets; the stereo audit of the open scene.
        public static string Apply()
        {
            int scene = 0;
            for (int i = 0; i < SceneManager.sceneCount; ++i)
            {
                Scene s = SceneManager.GetSceneAt(i);
                if (!s.isLoaded) continue;
                int n = 0;
                foreach (GameObject root in s.GetRootGameObjects()) n += NoRoll(root);
                if (n > 0) EditorSceneManager.MarkSceneDirty(s);
                scene += n;
            }
            int prefabs = 0, inPrefabs = 0;
            foreach (string g in AssetDatabase.FindAssets("t:Prefab", new[] { "Assets" }))
            {
                string p = AssetDatabase.GUIDToAssetPath(g);
                var asset = AssetDatabase.LoadAssetAtPath<GameObject>(p);
                if (asset == null || !asset.GetComponentsInChildren<ParticleSystemRenderer>(true).Any(r => r.allowRoll)) continue;
                GameObject contents = PrefabUtility.LoadPrefabContents(p);
                try
                {
                    int n = NoRoll(contents);
                    if (n > 0) { PrefabUtility.SaveAsPrefabAsset(contents, p); ++prefabs; inPrefabs += n; }
                }
                finally { PrefabUtility.UnloadPrefabContents(contents); }
            }
            return "VR rules: particle roll off on " + scene + " scene renderer(s) and " + inPrefabs + " in " + prefabs + " prefab(s); " + StereoAudit();
        }

        // ---- stereo ----

        static readonly Regex Include = new Regex("#include\\s+\"([^\"]+)\"");

        /// The shader source at @p path with the includes that resolve next to it (recursively), or null.
        static string Source(string path, HashSet<string> seen = null)
        {
            if (string.IsNullOrEmpty(path) || !File.Exists(path)) return null;
            seen = seen ?? new HashSet<string>();
            if (!seen.Add(Path.GetFullPath(path))) return "";
            string text = File.ReadAllText(path);
            var all = new System.Text.StringBuilder(text);
            foreach (Match m in Include.Matches(text))
            {
                string inc = Path.Combine(Path.GetDirectoryName(path) ?? "", m.Groups[1].Value);
                string s = Source(inc, seen);
                if (s != null) all.Append('\n').Append(s);
            }
            return all.ToString();
        }

        /// Null when the shader at @p path looks single-pass-instanced safe, else why not. Surface shaders and shaders
        /// with no vertex program (Unity generates theirs) pass; a vertex program needs the stereo output + init.
        public static string StereoProblem(string path)
        {
            string src = Source(path);
            if (src == null) return null;   // built-in / compiled: not ours to read
            if (!src.Contains("#pragma vertex")) return null;
            if (!src.Contains("UNITY_VERTEX_OUTPUT_STEREO")) return "no UNITY_VERTEX_OUTPUT_STEREO";
            if (!src.Contains("UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO")) return "no UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO";
            if (!src.Contains("UNITY_SETUP_INSTANCE_ID")) return "no UNITY_SETUP_INSTANCE_ID";
            if (Regex.IsMatch(src, "\\bsampler2D\\s+(_CameraDepthTexture|_GrabTexture|_CameraDepthNormalsTexture)\\b"))
                return "a screen texture declared as sampler2D (use UNITY_DECLARE_DEPTH_TEXTURE / UNITY_DECLARE_SCREENSPACE_TEXTURE)";
            return null;
        }

        /// The open scene's materials whose shader is not stereo safe, as one line.
        public static string StereoAudit()
        {
            var bad = new Dictionary<string, (string why, int mats)>();
            var mats = new HashSet<Material>();
            foreach (Renderer r in Object.FindObjectsByType<Renderer>(FindObjectsInactive.Include, FindObjectsSortMode.None))
                foreach (Material m in r.sharedMaterials) if (m != null) mats.Add(m);
            if (RenderSettings.skybox != null) mats.Add(RenderSettings.skybox);
            var checkedShaders = new Dictionary<Shader, string>();
            foreach (Material m in mats)
            {
                if (m.shader == null) continue;
                if (!checkedShaders.TryGetValue(m.shader, out string why))
                    checkedShaders[m.shader] = why = StereoProblem(AssetDatabase.GetAssetPath(m.shader));
                if (why == null) continue;
                bad.TryGetValue(m.shader.name, out var b);
                bad[m.shader.name] = (why, b.mats + 1);
            }
            if (bad.Count == 0) return "stereo: all " + checkedShaders.Count + " shader(s) of " + mats.Count + " material(s) in the scene are stereo safe";
            foreach (var kv in bad) Debug.LogError("CASTLEMIST VR rules: shader '" + kv.Key + "' (" + kv.Value.mats + " material(s) in the scene) is not single-pass instanced stereo safe: " + kv.Value.why);
            return "stereo: " + bad.Count + " shader(s) NOT stereo safe (see the errors): " + string.Join(", ", bad.Keys);
        }
    }

    /// A shader imported under a Castlemist folder without stereo support is an error at import.
    public sealed class VrRulesShaderCheck : AssetPostprocessor
    {
        static void OnPostprocessAllAssets(string[] imported, string[] deleted, string[] moved, string[] movedFrom)
        {
            foreach (string p in imported)
            {
                if (!p.EndsWith(".shader") || !p.Replace('\\', '/').Contains("/Castlemist")) continue;
                string why = VrRules.StereoProblem(p);
                if (why != null) Debug.LogError("CASTLEMIST VR rules: " + p + " is not single-pass instanced stereo safe: " + why);
            }
        }
    }
}
