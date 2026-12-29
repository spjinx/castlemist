// castlemist: WorldImporter.Build, the "Controllers" step(s), moved here unchanged from WorldImporter.cs
// (exhaustive-importer WP03, 2026-11-19: one file per import step; Build is a partial class).
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditor.Animations;
using UnityEditor.SceneManagement;
using UnityEngine;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static partial class WorldImporter
    {
        sealed partial class Build
        {
            // Step 5.
            public void Controllers()
            {
                SortedSet<string> pairs = ControllerPairs();
                if (pairs.Count > 0) EnsureFolder(root + "/Controllers");
                foreach (string key in pairs)
                {
                    int model = int.Parse(key.Substring(0, key.IndexOf('\n')));
                    string clipName = key.Substring(key.IndexOf('\n') + 1);
                    WorldManifest.ModelEntry e = m.Models[model];
                    if (!prefabs.ContainsKey(model)) continue;
                    // "a+b": a sequence (world/anim.h resolve_prop_sequence: intro, then loop).
                    var clips = new List<AnimationClip>();
                    foreach (string part in clipName.Split('+'))
                    {
                        AnimationClip c = FindClip(P(e.Fbx), part);
                        if (c == null) { clips = null; break; }
                        clips.Add(WithConstants(model, e, c, part));
                    }
                    if (clips == null || clips.Count == 0) { sum.warnings.Add("model " + e.FileId + ": clip '" + clipName + "' not in its FBX: instances stay still"); continue; }
                    string path = root + "/Controllers/" + e.AssetId + "_" + Safe(clipName) + ".controller";
                    // 2026-12-05 (R15-2): an existing controller is rebuilt inside its asset, so its GUID (and every
                    // reference to it, hand-authored objects' included) stays.
                    AnimatorController ac = AssetDatabase.LoadAssetAtPath<AnimatorController>(path);
                    if (ac == null) ac = AnimatorController.CreateAnimatorControllerAtPathWithClip(path, clips[0]);
                    else ResetInPlace(ac, clips[0]);
                    AnimatorStateMachine sm = ac.layers[0].stateMachine;
                    AnimatorState prev = sm.defaultState;
                    for (int k = 1; k < clips.Count; ++k)
                    {
                        AnimatorState st = sm.AddState(clips[k].name);
                        st.motion = clips[k];
                        AnimatorStateTransition tr = prev.AddTransition(st);
                        tr.hasExitTime = true;
                        tr.exitTime = 1f;
                        tr.duration = 0f;
                        prev = st;
                    }
                    EditorUtility.SetDirty(ac);
                    controllers[key] = ac;
                    sum.controllers++;
                }
            }

            /// @p ac made what AnimatorController.CreateAnimatorControllerAtPathWithClip makes with @p clip (one layer, one
            /// default state playing it, no parameters), in place: states, layers, parameters and behaviours added by hand go.
            static void ResetInPlace(AnimatorController ac, AnimationClip clip)
            {
                foreach (AnimatorControllerParameter p in ac.parameters.ToArray()) ac.RemoveParameter(p);
                while (ac.layers.Length > 1) ac.RemoveLayer(ac.layers.Length - 1);
                if (ac.layers.Length == 0) ac.AddLayer("Base Layer");
                AnimatorControllerLayer[] layers = ac.layers;
                layers[0].avatarMask = null;
                layers[0].blendingMode = AnimatorLayerBlendingMode.Override;
                layers[0].iKPass = false;
                layers[0].syncedLayerIndex = -1;
                ac.layers = layers;
                AnimatorStateMachine sm = ac.layers[0].stateMachine;
                foreach (ChildAnimatorState s in sm.states.ToArray()) sm.RemoveState(s.state);
                foreach (ChildAnimatorStateMachine s in sm.stateMachines.ToArray()) sm.RemoveStateMachine(s.stateMachine);
                foreach (AnimatorStateTransition t in sm.anyStateTransitions.ToArray()) sm.RemoveAnyStateTransition(t);
                foreach (AnimatorTransition t in sm.entryTransitions.ToArray()) sm.RemoveEntryTransition(t);
                foreach (StateMachineBehaviour b in sm.behaviours) if (b != null) Object.DestroyImmediate(b, true);
                sm.behaviours = new StateMachineBehaviour[0];
                AnimatorState st = sm.AddState(clip.name);
                st.motion = clip;
                sm.defaultState = st;
                EditorUtility.SetDirty(sm);
                EditorUtility.SetDirty(ac);
            }

            /// @p src with the material constants model @p model animates over clip @p part
            /// (materials.json constAnims, CastlemistMaterials.AnimatedProperties) added as material
            /// curves on the renderers using each material; @p src itself when there are none.
            /// Saved as Controllers/<fileId>_<part>.anim.
            AnimationClip WithConstants(int model, WorldManifest.ModelEntry e, AnimationClip src, string part)
            {
                Dictionary<Material, MaterialsFile.MaterialEntry> entries;
                GameObject prefab;
                if (!modelEntries.TryGetValue(model, out entries) || !prefabs.TryGetValue(model, out prefab)) return src;
                var curves = new List<KeyValuePair<EditorCurveBinding, AnimationCurve>>();
                foreach (Renderer r in prefab.GetComponentsInChildren<Renderer>(true))
                {
                    string rpath = AnimationUtility.CalculateTransformPath(r.transform, prefab.transform);
                    var done = new HashSet<string>(StringComparer.Ordinal);
                    foreach (Material sm in r.sharedMaterials)
                    {
                        MaterialsFile.MaterialEntry me;
                        if (sm == null || !entries.TryGetValue(sm, out me)) continue;
                        foreach (MaterialsFile.ConstAnim ca in me.ConstAnims)
                        {
                            if (SuppressedConstAnim(e.FileId, me.Name)) continue;
                            if (ca.Clip != part || ca.Times.Length == 0) continue;
                            foreach (KeyValuePair<string, int> prop in CastlemistMaterials.AnimatedProperties(me, ca.Constant))
                            {
                                if (!done.Add(prop.Key)) continue;   // the renderer's first material with it
                                var keys = new List<Keyframe>();
                                for (int i = 0; i < ca.Times.Length; ++i)
                                    keys.Add(new Keyframe((float)ca.Times[i], (float)ca.Values[i][prop.Value]));
                                if (keys.Count == 1) keys.Add(new Keyframe(Mathf.Max(src.length, 1f / 30f), keys[0].value));   // held
                                var curve = new AnimationCurve(keys.ToArray());
                                for (int i = 0; i < curve.length; ++i)
                                {
                                    AnimationUtility.SetKeyLeftTangentMode(curve, i, AnimationUtility.TangentMode.Linear);
                                    AnimationUtility.SetKeyRightTangentMode(curve, i, AnimationUtility.TangentMode.Linear);
                                }
                                curves.Add(new KeyValuePair<EditorCurveBinding, AnimationCurve>(
                                    EditorCurveBinding.FloatCurve(rpath, r.GetType(), "material." + prop.Key), curve));
                            }
                        }
                        // 2026-10-27: GW2's UV animations (materials.json uvAnims). Type 4 moves V by x: haunted
                        // door 499261's vines sit on their texture's bottom half and grow in over Unlurk (0 ->
                        // -0.5). Unity's V is 1 - GW2's, so the offset is -x. _MainTex_ST takes all four
                        // components (one alone leaves the others 0 in the Animator's property block: scale 0);
                        // the normal map has no transform, so _BumpMapOffset.
                        foreach (MaterialsFile.UvAnim ua in me.UvAnims)
                        {
                            if (ua.Clip != part || ua.Type != 4 || ua.Times.Length == 0) continue;
                            Vector2 sc = sm.HasProperty("_MainTex") ? sm.GetTextureScale("_MainTex") : Vector2.one;
                            Vector2 of = sm.HasProperty("_MainTex") ? sm.GetTextureOffset("_MainTex") : Vector2.zero;
                            var props = new List<KeyValuePair<string, Func<double, float>>>();
                            if (Array.IndexOf(ua.Maps, "baseColor") >= 0 && sm.HasProperty("_MainTex"))
                            {
                                props.Add(new KeyValuePair<string, Func<double, float>>("_MainTex_ST.x", v => sc.x));
                                props.Add(new KeyValuePair<string, Func<double, float>>("_MainTex_ST.y", v => sc.y));
                                props.Add(new KeyValuePair<string, Func<double, float>>("_MainTex_ST.z", v => of.x));
                                props.Add(new KeyValuePair<string, Func<double, float>>("_MainTex_ST.w", v => -(float)v));   // absolute: the material rests at Open's (CastlemistMaterials.UvAnimRest)
                            }
                            if (Array.IndexOf(ua.Maps, "normal") >= 0 && sm.HasProperty("_BumpMapOffset"))
                                props.Add(new KeyValuePair<string, Func<double, float>>("_BumpMapOffset.y", v => -(float)v));
                            foreach (KeyValuePair<string, Func<double, float>> prop in props)
                            {
                                if (!done.Add(prop.Key)) continue;
                                var keys = new List<Keyframe>();
                                for (int i = 0; i < ua.Times.Length; ++i)
                                    keys.Add(new Keyframe((float)ua.Times[i], prop.Value(ua.Values[i][0])));
                                if (keys.Count == 1) keys.Add(new Keyframe(Mathf.Max(src.length, 1f / 30f), keys[0].value));   // held
                                var curve = new AnimationCurve(keys.ToArray());
                                for (int i = 0; i < curve.length; ++i)
                                {
                                    AnimationUtility.SetKeyLeftTangentMode(curve, i, AnimationUtility.TangentMode.Linear);
                                    AnimationUtility.SetKeyRightTangentMode(curve, i, AnimationUtility.TangentMode.Linear);
                                }
                                curves.Add(new KeyValuePair<EditorCurveBinding, AnimationCurve>(
                                    EditorCurveBinding.FloatCurve(rpath, r.GetType(), "material." + prop.Key), curve));
                            }
                        }
                    }
                }
                // 2026-10-25: mesh visibility (the sidecar's meshVis and clips[].boneVis): a mesh is
                // visible at the start of each clip and toggles at each key of its visBone (84108's
                // zeropose hides its "demolish" pieces, Demolish its "good" ones). Every clip writes
                // every such mesh, a constant "on" when its bone has no keys there: a renderer saved
                // off (the idle pose) would otherwise come back off through write-defaults, and
                // demolished buildings vanished.
                Dictionary<string, string> meshVis;
                Dictionary<string, List<float>> boneKeys;
                if (MeshVisibility(e, part, out meshVis, out boneKeys))
                    foreach (Renderer r in prefab.GetComponentsInChildren<Renderer>(true))
                    {
                        string bone;
                        List<float> keys;
                        if (r is ParticleSystemRenderer || !meshVis.TryGetValue(Regex.Replace(r.name, "_LOD[0-9]+$", ""), out bone)) continue;
                        if (!boneKeys.TryGetValue(bone, out keys)) keys = new List<float>();
                        var steps = new List<Keyframe> { new Keyframe(0f, 1f) };
                        float v = 1f;
                        foreach (float t in keys)
                        {
                            v = 1f - v;
                            if (steps[steps.Count - 1].time >= t - 1e-5f) steps[steps.Count - 1] = new Keyframe(steps[steps.Count - 1].time, v);
                            else steps.Add(new Keyframe(t, v));
                        }
                        float end = Mathf.Max(src.length, steps[steps.Count - 1].time + 1f / 30f);
                        steps.Add(new Keyframe(end, v));
                        var curve = new AnimationCurve(steps.ToArray());
                        for (int i = 0; i < curve.length; ++i)
                        {
                            AnimationUtility.SetKeyLeftTangentMode(curve, i, AnimationUtility.TangentMode.Constant);
                            AnimationUtility.SetKeyRightTangentMode(curve, i, AnimationUtility.TangentMode.Constant);
                        }
                        curves.Add(new KeyValuePair<EditorCurveBinding, AnimationCurve>(
                            EditorCurveBinding.FloatCurve(AnimationUtility.CalculateTransformPath(r.transform, prefab.transform), r.GetType(), "m_Enabled"), curve));
                    }
                // 2026-10-25: the model's sound triggers for this clip (GW2Sounds: Animation Events
                // calling GW2SoundPlayer's numbered entry points).
                List<AnimationEvent> soundEvents = GW2Sounds.ClipEvents(e.Sounds != null ? GW2Sounds.Load(P(e.Sounds)) : null, part);
                if (curves.Count == 0 && soundEvents.Count == 0) return src;
                var clip = new AnimationClip { name = src.name, frameRate = src.frameRate };
                foreach (EditorCurveBinding b in AnimationUtility.GetCurveBindings(src))
                    AnimationUtility.SetEditorCurve(clip, b, AnimationUtility.GetEditorCurve(src, b));
                foreach (KeyValuePair<EditorCurveBinding, AnimationCurve> kv in curves)
                    AnimationUtility.SetEditorCurve(clip, kv.Key, kv.Value);
                AnimationUtility.SetAnimationClipSettings(clip, AnimationUtility.GetAnimationClipSettings(src));
                if (soundEvents.Count > 0) AnimationUtility.SetAnimationEvents(clip, soundEvents.ToArray());
                string path = root + "/Controllers/" + e.AssetId + "_" + Safe(part) + ".anim";
                // 2026-12-05 (R15-2): an existing clip asset takes the new content in place (GUID kept).
                AnimationClip existing = AssetDatabase.LoadAssetAtPath<AnimationClip>(path);
                sum.constantClips++;
                if (existing == null) { AssetDatabase.CreateAsset(clip, path); return clip; }
                EditorUtility.CopySerialized(clip, existing);
                Object.DestroyImmediate(clip);
                EditorUtility.SetDirty(existing);
                return existing;
            }

            /// 2026-10-27: the haunted doors' green aura planes (499261 / 648540 "ColorRemap", AMAT 45571 twirl): their
            /// clips raise collow / colhi to GW2's greens, which our reading of the twirl shader draws as 22 m
            /// streaky curtains (the user: "weird"); unanimated they stay black, invisible additively, as before
            /// the door clips carried material curves. Until a game reference shows how GW2 bounds them.
            static bool SuppressedConstAnim(long fileId, string material)
            {
                return (fileId == 499261 || fileId == 648540) && material != null && material.StartsWith("ColorRemap", StringComparison.Ordinal);
            }

            /// The model's sidecar meshVis (mesh node -> visBone) and clip @p part's boneVis keys; false
            /// without either.
            bool MeshVisibility(WorldManifest.ModelEntry e, string part, out Dictionary<string, string> meshVis,
                                out Dictionary<string, List<float>> boneKeys)
            {
                meshVis = new Dictionary<string, string>(StringComparer.Ordinal);
                boneKeys = new Dictionary<string, List<float>>(StringComparer.Ordinal);
                if (e.Materials == null) return false;
                string sidecar = ParticleEffects.SidecarFor(Path.GetDirectoryName(P(e.Materials)).Replace('\\', '/'), e.AssetId);
                if (sidecar == null) return false;
                var doc = MiniJson.Parse(File.ReadAllText(sidecar)) as Dictionary<string, object>;
                object mv, cl;
                if (doc == null || !doc.TryGetValue("meshVis", out mv) || !(mv is Dictionary<string, object> mvd) || mvd.Count == 0) return false;
                foreach (KeyValuePair<string, object> kv in mvd) if (kv.Value is string b) meshVis[kv.Key] = b;
                if (!doc.TryGetValue("clips", out cl) || !(cl is List<object> clips)) return false;
                foreach (object o in clips)
                {
                    if (!(o is Dictionary<string, object> c) || !(c.TryGetValue("name", out object n) && (n as string) == part)) continue;
                    if (c.TryGetValue("boneVis", out object bv) && bv is Dictionary<string, object> bvd)
                        foreach (KeyValuePair<string, object> kv in bvd)
                            if (kv.Value is List<object> ks) boneKeys[kv.Key] = ks.OfType<double>().Select(x => (float)x).ToList();
                }
                return meshVis.Count > 0;
            }

            static Transform Child(Transform parent, string name)
            {
                var go = new GameObject(name);
                go.transform.SetParent(parent, false);
                return go.transform;
            }

            /// @p parent's child @p name, made when it has none.
            static Transform FindOrChild(Transform parent, string name)
            {
                Transform t = parent.Find(name);
                return t != null ? t : Child(parent, name);
            }

            static string BaseName(string n)
            {
                int dot = n.LastIndexOf('.');
                return dot > 0 && n.Substring(dot + 1).All(char.IsDigit) ? n.Substring(0, dot) : n;
            }

            static Vector3 V(double[] a) { return new Vector3((float)a[0], (float)a[1], (float)a[2]); }
        }
    }
}
