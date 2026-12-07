// castlemist skill FX: drag-and-drop copies of the skill prefabs (2026-11-06).
//
// A skill prefab already plays by itself when enabled (each effect's Animator plays its GW2 clip,
// particles and sounds play on awake), but GW2's loop phases hold forever: the HUD switches the
// effect off after the skill's length. A standalone copy does that itself, with no HUD and no scripts:
//
//   <Skill> (Standalone)          an Animator: one non-looping state ("Play") whose clip keeps the
//     <Skill>                     nested skill prefab active for the skill's length, then off. The
//                                 Animator restarts whenever the root is re-enabled, so any toggle
//                                 (an avatar menu, a world button, a Timeline) replays it.
//
// The length: the API's Duration fact, else the longest logged ground duration, else 3 s, clamped to
// 0.5..20 s (the HUD's rule without its layout overrides). The skill prefab is nested, not copied:
// a re-import updates every standalone copy.
//
// Castlemist > Skill FX > Make Standalone Copies...      one copy per skill prefab of a folder, under
//                                                        <that folder>/../Standalone/<sub-folder>
// Castlemist > Skill FX > Bind Selected To Avatar Bones  for copies dropped under an avatar: each
//                                                        "Attach <point>" anchor follows its humanoid bone
//                                                        (position only: the effect keeps the avatar's
//                                                        facing). Unity Position Constraints, which the
//                                                        VRChat SDK converts to VRC constraints on upload.
// Ground-placed skills (walls, symbols, traps) follow the avatar here; freezing them in the world is
// the HUD's job (VRC FreezeToWorld) or a world's (place the copy where it should play).

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;
using UnityEngine.Animations;

namespace Castlemist.SkillFx
{
    public static class SkillFxStandalone
    {
        public const float DefaultLength = 3f, MinLength = 0.5f, MaxLength = 20f;

        [MenuItem("Castlemist/Skill FX/Make Standalone Copies...")]
        static void MakeMenu()
        {
            string abs = EditorUtility.OpenFolderPanel("Skill prefab folder (e.g. .../Unity/Skills)", Application.dataPath, "");
            if (string.IsNullOrEmpty(abs)) return;
            string root = ToAssetPath(abs);
            if (root == null) { EditorUtility.DisplayDialog("Standalone skill FX", "Pick a folder inside this project's Assets.", "OK"); return; }
            string report = Make(root);
            Debug.Log(report);
            EditorUtility.DisplayDialog("Standalone skill FX", report, "OK");
        }

        /// Batch mode: -castlemistStandaloneRoot Assets/.../Unity/Skills
        public static void Batch()
        {
            string root = Arg("-castlemistStandaloneRoot") ?? "Assets/GW2SkillFx/Guardian/Unity/Skills";
            Debug.Log("CASTLEMIST standalone: " + Make(root).Replace("\n", " | "));
        }

        /// One standalone copy per skill prefab under @p skillsRoot. Returns a report.
        public static string Make(string skillsRoot)
        {
            skillsRoot = skillsRoot.TrimEnd('/');
            string outRoot = Path.GetDirectoryName(skillsRoot).Replace('\\', '/') + "/Standalone";
            Dictionary<string, string> skillJson = SkillJsons(skillsRoot);
            string[] guids = AssetDatabase.FindAssets("t:Prefab", new[] { skillsRoot });
            int made = 0, noJson = 0;
            var lengths = new List<float>();
            try
            {
                for (int i = 0; i < guids.Length; ++i)
                {
                    string p = AssetDatabase.GUIDToAssetPath(guids[i]);
                    if (!Application.isBatchMode && i % 10 == 0 &&
                        EditorUtility.DisplayCancelableProgressBar("Standalone skill FX", p, (float)i / guids.Length)) break;
                    var skill = AssetDatabase.LoadAssetAtPath<GameObject>(p);
                    if (skill == null) continue;
                    string json;
                    float len = skillJson.TryGetValue(skill.name, out json) ? Length(json) : DefaultLength;
                    if (json == null) noJson++;
                    string sub = Path.GetDirectoryName(p).Replace('\\', '/').Substring(skillsRoot.Length).TrimStart('/');
                    string dir = string.IsNullOrEmpty(sub) ? outRoot : outRoot + "/" + sub;
                    Directory.CreateDirectory(dir);
                    MakeOne(skill, len, dir);
                    lengths.Add(len);
                    made++;
                }
            }
            finally
            {
                if (!Application.isBatchMode) EditorUtility.ClearProgressBar();
                AssetDatabase.SaveAssets();
            }
            return "standalone copies: " + made + " in " + outRoot + (noJson > 0 ? " (" + noJson + " without a skill.json: " + DefaultLength + " s)" : "") +
                   (lengths.Count > 0 ? "; lengths " + lengths.Min().ToString("0.0") + "-" + lengths.Max().ToString("0.0") + " s, median " +
                    lengths.OrderBy(x => x).ElementAt(lengths.Count / 2).ToString("0.0") + " s" : "");
        }

        static void MakeOne(GameObject skill, float length, string dir)
        {
            string name = skill.name + " (Standalone)";
            string prefabPath = dir + "/" + name + ".prefab";
            string clipPath = dir + "/" + skill.name + " Play.anim", ctrlPath = dir + "/" + skill.name + " Play.controller";

            var clip = new AnimationClip { name = skill.name + " Play", frameRate = 60 };
            var curve = new AnimationCurve(new Keyframe(0f, 1f), new Keyframe(length, 0f));
            for (int k = 0; k < curve.length; ++k)
            {
                AnimationUtility.SetKeyLeftTangentMode(curve, k, AnimationUtility.TangentMode.Constant);
                AnimationUtility.SetKeyRightTangentMode(curve, k, AnimationUtility.TangentMode.Constant);
            }
            AnimationUtility.SetEditorCurve(clip, EditorCurveBinding.FloatCurve(skill.name, typeof(GameObject), "m_IsActive"), curve);
            AnimationClipSettings st = AnimationUtility.GetAnimationClipSettings(clip);
            st.loopTime = false;
            AnimationUtility.SetAnimationClipSettings(clip, st);
            clip = SkillFxAssets.Clip(clip, clipPath);
            AnimatorController ctrl = SkillFxAssets.Sequence(ctrlPath, new[] { clip }, false, writeDefaults: false);
            ctrl.layers[0].stateMachine.defaultState.name = "Play";

            var root = new GameObject(name);
            try
            {
                var inst = (GameObject)PrefabUtility.InstantiatePrefab(skill);
                inst.transform.SetParent(root.transform, false);
                inst.name = skill.name;
                var an = root.AddComponent<Animator>();
                an.runtimeAnimatorController = ctrl;
                an.applyRootMotion = false;
                an.cullingMode = AnimatorCullingMode.AlwaysAnimate;
                PrefabUtility.SaveAsPrefabAsset(root, prefabPath);
            }
            finally { UnityEngine.Object.DestroyImmediate(root); }
        }

        /// The skill's length (seconds) from its skill.json: the API's Duration fact, else the longest
        /// arcdps ground duration, else DefaultLength; clamped.
        public static float Length(string json)
        {
            float best = 0f;
            // the API object's facts: {"type": "Duration", "duration": 8, ...} in either key order
            foreach (Match m in Regex.Matches(json, "\\{[^{}]*\"type\"\\s*:\\s*\"Duration\"[^{}]*\\}"))
            {
                Match d = Regex.Match(m.Value, "\"duration\"\\s*:\\s*([0-9.]+)");
                if (d.Success && float.TryParse(d.Groups[1].Value, System.Globalization.NumberStyles.Float,
                                                System.Globalization.CultureInfo.InvariantCulture, out float s)) best = Math.Max(best, s);
            }
            if (best <= 0f)
                foreach (Match m in Regex.Matches(json, "\"duration_ms\"\\s*:\\s*([0-9.]+)"))
                    if (float.TryParse(m.Groups[1].Value, System.Globalization.NumberStyles.Float,
                                       System.Globalization.CultureInfo.InvariantCulture, out float ms)) best = Math.Max(best, ms / 1000f);
            if (best <= 0f) best = DefaultLength;
            return Mathf.Clamp(best, MinLength, MaxLength);
        }

        /// skill.json text by skill folder name (= the skill prefab's name), for the export holding
        /// @p skillsRoot (<export>/Unity/Skills): <export>/<spec>/skills/<id-name>/skill.json.
        static Dictionary<string, string> SkillJsons(string skillsRoot)
        {
            var d = new Dictionary<string, string>();
            int u = skillsRoot.IndexOf("/Unity/", StringComparison.Ordinal);
            string export = u > 0 ? skillsRoot.Substring(0, u) : Path.GetDirectoryName(skillsRoot);
            string abs = Path.Combine(Path.GetDirectoryName(Application.dataPath), export);
            if (!Directory.Exists(abs)) return d;
            foreach (string f in Directory.GetFiles(abs, "skill.json", SearchOption.AllDirectories))
            {
                string folder = Path.GetFileName(Path.GetDirectoryName(f));
                if (!d.ContainsKey(folder)) d[folder] = File.ReadAllText(f);
            }
            return d;
        }

        // ------------------------------------------------------------------ binding to an avatar

        /// The humanoid bone each GW2 attach point follows.
        static readonly Dictionary<string, HumanBodyBones> Bones = new Dictionary<string, HumanBodyBones>
        {
            { "aura", HumanBodyBones.Hips }, { "righthand", HumanBodyBones.RightHand }, { "rgriphand", HumanBodyBones.RightHand },
            { "wristr", HumanBodyBones.RightLowerArm }, { "fxwristr", HumanBodyBones.RightLowerArm }, { "lefthand", HumanBodyBones.LeftHand },
            { "shield", HumanBodyBones.LeftLowerArm }, { "head", HumanBodyBones.Head }, { "mouth", HumanBodyBones.Head },
            { "infobar", HumanBodyBones.Head }, { "fxtip", HumanBodyBones.RightHand }, { "projectile", HumanBodyBones.RightHand },
        };

        [MenuItem("Castlemist/Skill FX/Bind Selected To Avatar Bones")]
        static void BindMenu()
        {
            int bound = 0, skipped = 0;
            var notes = new List<string>();
            foreach (GameObject sel in Selection.gameObjects)
            {
                Animator avatar = sel.GetComponentsInParent<Animator>(true).LastOrDefault(a => a.isHuman && a.avatar != null);
                if (avatar == null) { notes.Add(sel.name + ": not under a humanoid avatar"); continue; }
                foreach (Transform t in sel.GetComponentsInChildren<Transform>(true))
                {
                    if (!t.name.StartsWith("Attach ", StringComparison.Ordinal)) continue;
                    string point = t.name.Substring(7);
                    HumanBodyBones hb;
                    if (point == "root" || !Bones.TryGetValue(point, out hb)) { skipped++; continue; }   // root: the avatar's feet already
                    Transform bone = avatar.GetBoneTransform(hb);
                    if (bone == null) { notes.Add(t.name + ": the avatar has no " + hb); continue; }
                    Undo.RegisterCompleteObjectUndo(t.gameObject, "Bind skill FX");
                    var pc = t.GetComponent<PositionConstraint>() ?? Undo.AddComponent<PositionConstraint>(t.gameObject);
                    while (pc.sourceCount > 0) pc.RemoveSource(0);
                    pc.AddSource(new ConstraintSource { sourceTransform = bone, weight = 1f });
                    pc.translationOffset = Vector3.zero;
                    pc.translationAtRest = t.localPosition;
                    pc.constraintActive = true;
                    pc.locked = true;
                    bound++;
                }
            }
            string msg = "bound " + bound + " attach point(s) to avatar bones" + (skipped > 0 ? ", " + skipped + " left on the avatar root" : "") +
                         (notes.Count > 0 ? "\n" + string.Join("\n", notes) : "");
            Debug.Log("CASTLEMIST standalone: " + msg);
            EditorUtility.DisplayDialog("Bind skill FX", msg, "OK");
        }

        [MenuItem("Castlemist/Skill FX/Bind Selected To Avatar Bones", true)]
        static bool BindValidate() => Selection.gameObjects.Length > 0;

        static string ToAssetPath(string abs)
        {
            string data = Application.dataPath.Replace('\\', '/');
            abs = abs.Replace('\\', '/');
            if (!abs.StartsWith(data, StringComparison.OrdinalIgnoreCase)) return null;
            return "Assets" + abs.Substring(data.Length);
        }

        static string Arg(string name)
        {
            string[] a = Environment.GetCommandLineArgs();
            for (int i = 0; i < a.Length - 1; ++i) if (a[i] == name) return a[i + 1];
            return null;
        }
    }
}
