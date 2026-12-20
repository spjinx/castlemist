// castlemist world: GW2's soft, wide bloom (2026-11-11, the user: "that beautiful soft bloom watercolor look ... gw2
// has in game", choosing the wide bloom, the haze, the tonemap / grading and the emissive glow; no depth of field).
// PPv2's defaults (diffusion 7, knee 0.5, and fast mode on here for VR) gave a tight halo round the hot spots; GW2's
// spreads far and starts on moderately bright surfaces. Soften() is applied by SceneSetup to every profile it makes
// (the map's, each zone's, each atmosphere's); Castlemist > Post: Soft Bloom (in place) applies it to the open
// scene's export folder's profiles. UNPROVEN: GW2's bloom kernel is not read; these are castlemist's choices, tuned
// against in-game screenshots.
#if CASTLEMIST_PPV2   // 2026-12-19: needs Post Processing (com.unity.postprocessing), like SceneSetup's post code
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering.PostProcessing;

namespace Castlemist
{
    public static class PostLook
    {
        public const float Diffusion = 9.5f;      // PPv2's spread, 1..10 (each step doubles the radius)
        public const float SoftKnee = 0.85f;      // bloom eases in well below the threshold
        public const float ThresholdScale = 0.8f; // GW2's threshold x this (glow starts on less bright surfaces)

        /// @p b made soft and wide (high-quality filter: fast mode's 4 taps made it blocky).
        public static void Soften(Bloom b, float gw2Threshold)
        {
            b.diffusion.Override(Diffusion);
            b.softKnee.Override(SoftKnee);
            b.fastMode.Override(false);
            b.anamorphicRatio.Override(0f);
            b.threshold.Override(Mathf.Max(0.1f, gw2Threshold * ThresholdScale));
        }

        [MenuItem("Castlemist/Post: Soft Bloom (in place)")]
        static void Menu() { Debug.Log("CASTLEMIST " + SoftenAll()); }

        /// Every PostProcessProfile under the open scene's export folder with bloom on, softened. Not idempotent on
        /// the threshold (each run scales it again), so it records the GW2 value in the profile's name-keyed EditorPrefs.
        public static string SoftenAll()
        {
            string root = Path.GetDirectoryName(EditorSceneManager.GetActiveScene().path)?.Replace('\\', '/');
            if (string.IsNullOrEmpty(root)) return "post: no open scene";
            int n = 0;
            foreach (string g in AssetDatabase.FindAssets("t:PostProcessProfile", new[] { root }))
            {
                string p = AssetDatabase.GUIDToAssetPath(g);
                var prof = AssetDatabase.LoadAssetAtPath<PostProcessProfile>(p);
                if (prof == null || !prof.TryGetSettings(out Bloom b) || !b.enabled.value) continue;
                string key = "castlemist.gw2bloom." + g;
                float gw2 = EditorPrefs.HasKey(key) ? EditorPrefs.GetFloat(key) : b.threshold.value;
                EditorPrefs.SetFloat(key, gw2);
                Soften(b, gw2);
                EditorUtility.SetDirty(prof);
                ++n;
            }
            AssetDatabase.SaveAssets();
            return "post: soft bloom on " + n + " profile(s) (diffusion " + Diffusion + ", knee " + SoftKnee + ", threshold x" + ThresholdScale + ")";
        }

        // ---- 2026-11-13 (the user: "add that really nice guild wars 2 postprocessing we had on the isle onto the homestead") ----
        // Comosus Isle's global profile carries GW2's own colour grading strip (environment clut_1150829) at full strength,
        // saturation +20 and a golden bloom at 0.6; Hearth's Glow's environment has no clut, saturation -4.5 and a faint
        // white bloom (0.13). IsleLook copies the Isle's look onto every profile of the open scene's export folder:
        //   * the Isle's strip (copied next to the scene) on every profile, saturation at least the Isle's
        //   * bloom at least the Isle's intensity (profiles with bloom off stay off); white bloom becomes the Isle's gold
        //   * the profiles in the map's own grade (its filter) take the Isle's neutral filter; tinted atmospheres (night,
        //     dusk, storm) keep their tint
        // then the custom tonemap is rebaked per profile, all sharing one 3D LUT (one 33^3 texture in the build, not one each).

        public const string IsleProfile = "GW2_3718508_PostProcess";

        [MenuItem("Castlemist/Post: Comosus Isle Look (in place)")]
        static void IsleMenu() { Debug.Log("CASTLEMIST " + IsleLook()); }

        public static string IsleLook()
        {
            string root = Path.GetDirectoryName(EditorSceneManager.GetActiveScene().path)?.Replace('\\', '/');
            if (string.IsNullOrEmpty(root)) return "isle look: no open scene";
            string ig = AssetDatabase.FindAssets(IsleProfile + " t:PostProcessProfile").FirstOrDefault(
                g => Path.GetFileNameWithoutExtension(AssetDatabase.GUIDToAssetPath(g)) == IsleProfile);
            var isle = ig != null ? AssetDatabase.LoadAssetAtPath<PostProcessProfile>(AssetDatabase.GUIDToAssetPath(ig)) : null;
            if (isle == null || !isle.TryGetSettings(out Bloom ib) || !isle.TryGetSettings(out ColorGrading icg)) return "isle look: Comosus Isle's profile (" + IsleProfile + ") not found";
            if (AssetDatabase.GetAssetPath(isle).StartsWith(root + "/")) return "isle look: the open scene is the Isle";
            var strip = icg.ldrLut.value as Texture2D;
            if (strip == null) return "isle look: the Isle's profile has no grading strip";

            // the strip next to this scene (the export stays self-contained)
            string envDir = root + "/environment";
            if (!AssetDatabase.IsValidFolder(envDir)) AssetDatabase.CreateFolder(root, "environment");
            string sp = envDir + "/" + Path.GetFileName(AssetDatabase.GetAssetPath(strip));
            if (AssetDatabase.LoadAssetAtPath<Texture2D>(sp) == null) AssetDatabase.CopyAsset(AssetDatabase.GetAssetPath(strip), sp);
            var myStrip = AssetDatabase.LoadAssetAtPath<Texture2D>(sp);

            float iSat = icg.saturation.value, iBloom = ib.intensity.value;
            Color iBloomCol = ib.color.value, iFilter = icg.colorFilter.value;

            var profiles = new System.Collections.Generic.List<PostProcessProfile>();
            foreach (string g in AssetDatabase.FindAssets("t:PostProcessProfile", new[] { root }))
            {
                var p = AssetDatabase.LoadAssetAtPath<PostProcessProfile>(AssetDatabase.GUIDToAssetPath(g));
                if (p != null && p.TryGetSettings(out ColorGrading _)) profiles.Add(p);
            }
            if (profiles.Count == 0) return "isle look: no post profiles under " + root;
            // the map's own grade: its global profile's filter
            var main = profiles.Find(p => !p.name.Contains("Atmosphere") && !p.name.Contains("Zone")) ?? profiles[0];
            main.TryGetSettings(out ColorGrading mcg);
            Color mapFilter = mcg.colorFilter.value;

            var parts = new System.Collections.Generic.List<string>();
            Texture3D shared = null;
            foreach (PostProcessProfile p in profiles.OrderBy(p => p == main ? 0 : 1))
            {
                p.TryGetSettings(out ColorGrading cg);
                bool own = Near(cg.colorFilter.value, mapFilter);
                cg.saturation.Override(Mathf.Max(cg.saturation.value, iSat));
                if (own) cg.colorFilter.Override(iFilter);
                cg.ldrLut.Override(myStrip);
                cg.ldrLutContribution.Override(icg.ldrLutContribution.value);
                string bl = "off";
                if (p.TryGetSettings(out Bloom b) && b.enabled.value)
                {
                    b.intensity.Override(Mathf.Max(b.intensity.value, iBloom));
                    if (Near(b.color.value, Color.white)) b.color.Override(iBloomCol);
                    bl = b.intensity.value.ToString("F2");
                }
                EditorUtility.SetDirty(p);
                SceneSetup.UseCustomTonemap(p);
                // one 3D LUT for all: the main's
                string stem = Path.ChangeExtension(AssetDatabase.GetAssetPath(p), null);
                var mat = AssetDatabase.LoadAssetAtPath<Material>(stem + "_Tonemap.mat");
                if (shared == null) shared = AssetDatabase.LoadAssetAtPath<Texture3D>(stem + "_ClutLinear.asset");
                else if (mat != null)
                {
                    mat.SetTexture("_CustomLUT1", shared);
                    EditorUtility.SetDirty(mat);
                    AssetDatabase.DeleteAsset(stem + "_ClutLinear.asset");
                    var crt = AssetDatabase.LoadAssetAtPath<CustomRenderTexture>(stem + "_Tonemap-LUT.asset");
                    if (crt != null) { crt.Release(); crt.Initialize(); crt.Update(); }
                }
                parts.Add(p.name.Replace("GW2_", "") + " sat " + cg.saturation.value.ToString("F0") + (own ? " neutral" : " tinted") + " bloom " + bl);
            }
            AssetDatabase.SaveAssets();
            return "isle look: Comosus Isle's grading strip " + myStrip.name + " on " + profiles.Count + " profile(s): " + string.Join("; ", parts);
        }

        /// The Scene view's pose rendered through the scene's post stack (a hidden copy of its PostProcessLayer camera) to
        /// @p png, @p w x @p h: to judge a look change without touching the user's objects.
        public static string Shot(string png, int w = 1280, int h = 720)
        {
            SceneView sv = SceneView.lastActiveSceneView;
            var ppl0 = Object.FindObjectsByType<PostProcessLayer>(FindObjectsInactive.Include, FindObjectsSortMode.None).FirstOrDefault();
            if (sv == null || ppl0 == null) return "shot: no Scene view or no PostProcessLayer camera";
            var go = new GameObject("_castlemist_postshot") { hideFlags = HideFlags.HideAndDontSave };
            go.transform.SetPositionAndRotation(sv.camera.transform.position, sv.camera.transform.rotation);
            var cam = go.AddComponent<Camera>();
            cam.CopyFrom(ppl0.GetComponent<Camera>());
            go.transform.SetPositionAndRotation(sv.camera.transform.position, sv.camera.transform.rotation);
            cam.fieldOfView = sv.camera.fieldOfView;
            cam.enabled = false;
            var ppl = go.AddComponent<PostProcessLayer>();
            ppl.Init(ppl0.GetType().GetField("m_Resources", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)?.GetValue(ppl0) as PostProcessResources);
            ppl.volumeTrigger = go.transform; ppl.volumeLayer = ppl0.volumeLayer; ppl.antialiasingMode = PostProcessLayer.Antialiasing.None;
            var rt = new RenderTexture(w, h, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            cam.targetTexture = rt;
            cam.Render(); cam.Render();
            var prev = RenderTexture.active; RenderTexture.active = rt;
            var t = new Texture2D(w, h, TextureFormat.RGB24, false);
            t.ReadPixels(new Rect(0, 0, w, h), 0, 0); t.Apply();
            RenderTexture.active = prev;
            File.WriteAllBytes(png, t.EncodeToPNG());
            cam.targetTexture = null;
            Object.DestroyImmediate(t); Object.DestroyImmediate(go); rt.Release(); Object.DestroyImmediate(rt);
            return "shot: " + png;
        }

        static bool Near(Color a, Color b) => Mathf.Abs(a.r - b.r) < 0.02f && Mathf.Abs(a.g - b.g) < 0.02f && Mathf.Abs(a.b - b.b) < 0.02f;
    }
}
#endif
