// castlemist skill effects -> Musa's fire kit: a hand-picked radial of Guardian fire skills (2026-11-09).
//
// Castlemist > Skill FX > Fire Kit (selected avatar): builds, in place, "GW2 Fire Kit" under the avatar and a
// VRCFury Full Controller on it (its own controller, parameters and menu "GW2 Fire Kit"; synced Bools
// "GW2Fire/<name>", not saved). Radial controls, all one synced bit each:
//   Axe Strike        button: each press plays the next hit of the Firebrand axe chain, Core Cleave ->
//                     Blazing Edge -> Searing Slash, as GW2 chains its auto attack; a pause (the hit's own
//                     length) resets the chain to Core Cleave
//   Cleansing Flame   hold: the torch's flame jet plays while held (at least MinJet s). It leaves the torch's
//                     own FX tip (the lantern rig's "actionpoint:FXTip") and aims where her head faces, so the
//                     torch held to her face breathes fire
//   Zealot's Flame    toggle: the burning aura (9103) stays on
//   Throw Flame       button: Zealot's Flame's thrown fire (9104)
//   Flame Rush        button: Mantra of Flame's cone (45082)
//   Flame Surge       button: Mantra of Flame's burst (42924)
//   Tome of Justice   toggle: the Firebrand fire tome (44364) open beside her
// A one-shot plays to its end however briefly the button is pressed (its length from the effect's own emitter
// cycle, plus the particles' life as a tail), then waits for the button to be let go. The axe and torch skills
// draw the one-handed weapons (VRC Avatar Parameter Driver: GW2Stance = 1, local) when the avatar has GW2's
// locomotion (a GW2Stance Int in its Base controller).
//
// Anchors: the skill prefabs' caster anchors ("Attach <point>", SkillAttach) follow the avatar as
// SkillFxAvatarMenu pins them (position only; aura -> chest, hands, head), except the torch jet's
// ("Attach mouth" / "Attach fxtip") which follows the torch's FX tip in position and her head's facing in
// rotation (a helper under the head bone holding the avatar's forward). Root anchors stay at the avatar root.
// No lights (avatar rule): the effects' own Light components are removed from the instances.
#if CASTLEMIST_VRCFURY && CASTLEMIST_VRC_AVATARS
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;
using UnityEngine.Animations;
using VRC.SDK3.Avatars.Components;
using VRC.SDK3.Avatars.ScriptableObjects;
using VRC.SDKBase;
using com.vrcfury.api;
using Object = UnityEngine.Object;

namespace Castlemist.SkillFx
{
    public static class GW2FireKit
    {
        public const string RootName = "GW2 Fire Kit";
        public const string ParamPrefix = "GW2Fire/";
        public const string DefaultFolder = "Assets/GW2SkillFx/Guardian";
        const string OutDir = "Assets/GW2SkillFx/Fire Kit";
        const string StanceParam = "GW2Stance";
        const int OneHanded = 1;          // GW2Stance 1: axe in the right hand, torch in the left (GW2Weapons)
        const float MinJet = 0.6f;        // s: the shortest flame jet
        const float MaxCycle = 3.5f, MaxTail = 1.5f;

        enum Kind { Chain, Hold, Toggle, Shot }

        sealed class Ability
        {
            public string Name; public Kind Kind; public int[] Skills; public bool Weapon;
            public Ability(string name, Kind kind, bool weapon, params int[] skills) { Name = name; Kind = kind; Weapon = weapon; Skills = skills; }
        }

        static readonly Ability[] Kit =
        {
            new Ability("Axe Strike", Kind.Chain, true, 45047, 45402, 43826),
            new Ability("Cleansing Flame", Kind.Hold, true, 9088),
            new Ability("Zealot's Flame", Kind.Toggle, true, 9103),
            new Ability("Throw Flame", Kind.Shot, true, 9104),
            new Ability("Flame Rush", Kind.Shot, false, 45082),
            new Ability("Flame Surge", Kind.Shot, false, 42924),
            new Ability("Tome of Justice", Kind.Toggle, false, 44364),
        };

        static readonly Dictionary<string, HumanBodyBones> AnchorBones = new Dictionary<string, HumanBodyBones>(StringComparer.Ordinal)
        {
            { "aura", HumanBodyBones.Chest },
            { "righthand", HumanBodyBones.RightHand }, { "rgriphand", HumanBodyBones.RightHand },
            { "wristr", HumanBodyBones.RightHand }, { "fxwristr", HumanBodyBones.RightHand },
            { "lefthand", HumanBodyBones.LeftHand }, { "shield", HumanBodyBones.LeftHand },
            { "head", HumanBodyBones.Head },
        };
        static readonly HashSet<string> TorchAnchors = new HashSet<string>(StringComparer.Ordinal) { "mouth", "fxtip" };

        [MenuItem("Castlemist/Skill FX/Fire Kit (selected avatar)")]
        static void Menu()
        {
            var avatar = Selection.activeGameObject == null ? null : Selection.activeGameObject.GetComponentInParent<VRCAvatarDescriptor>();
            if (avatar == null) { EditorUtility.DisplayDialog("GW2 Fire Kit", "Select the avatar (or anything under it) first.", "OK"); return; }
            string report = Build(avatar);
            Debug.Log("GW2 Fire Kit: " + report);
            EditorUtility.DisplayDialog("GW2 Fire Kit", report, "OK");
        }

        /// Builds (in place) the fire kit on `avatar` from an imported Guardian export; returns a report.
        public static string Build(VRCAvatarDescriptor avatar, string folder = DefaultFolder)
        {
            var notes = new List<string>();
            Animator an = avatar.GetComponent<Animator>();
            if (an == null || !an.isHuman) return "the avatar has no humanoid Animator";

            Transform old = avatar.transform.Find(RootName);
            if (old != null) Undo.DestroyObjectImmediate(old.gameObject);
            var root = new GameObject(RootName);
            root.transform.SetParent(avatar.transform, false);
            Undo.RegisterCreatedObjectUndo(root, "GW2 Fire Kit");

            // the torch's FX tip (GW2Weapons' torch rig) and the head's aim helper
            Transform torchTip = avatar.GetComponentsInChildren<Transform>(true)
                .FirstOrDefault(t => t.name == "actionpoint:FXTip" && t.GetComponentsInParent<Transform>(true).Any(p => p.name.StartsWith("Torch", StringComparison.Ordinal)));
            Transform head = an.GetBoneTransform(HumanBodyBones.Head);
            Transform aim = null;
            if (head != null)
            {
                Transform oldAim = head.Find("GW2 Fire Aim");
                if (oldAim != null) Undo.DestroyObjectImmediate(oldAim.gameObject);
                aim = new GameObject("GW2 Fire Aim").transform;
                aim.SetParent(head, false);
                aim.rotation = avatar.transform.rotation;      // the avatar's forward at rest = where the head faces
                Undo.RegisterCreatedObjectUndo(aim.gameObject, "GW2 Fire Kit");
            }
            notes.Add(torchTip != null ? "flame jet from the torch's FX tip" : "no torch rig (GW2 Weapons) on the avatar: the flame jet leaves her head");

            // the instances
            var holders = new Dictionary<int, (string path, float len)>();
            int systems = 0, sources = 0, lights = 0, pinned = 0, awake = 0;
            foreach (Ability ab in Kit)
            {
                var g = new GameObject(ab.Name);
                g.transform.SetParent(root.transform, false);
                foreach (int id in ab.Skills)
                {
                    GameObject prefab = FindSkill(folder, id);
                    if (prefab == null) { notes.Add("skill " + id + " not imported under " + folder); continue; }
                    var inst = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
                    inst.transform.SetParent(g.transform, false);
                    inst.name = prefab.name;
                    foreach (Light l in inst.GetComponentsInChildren<Light>(true)) { Object.DestroyImmediate(l); ++lights; }
                    pinned += Pin(inst, an, torchTip, aim != null ? aim : head);
                    // the importer loops every emitter (a preview plays forever): a one-shot / chain hit plays its
                    // cycle once from its enable; a toggle or the held jet keeps looping
                    bool loop = ab.Kind == Kind.Toggle || ab.Kind == Kind.Hold;
                    foreach (ParticleSystem ps in inst.GetComponentsInChildren<ParticleSystem>(true))
                    {
                        var m = ps.main;
                        if (!m.playOnAwake) { m.playOnAwake = true; ++awake; }
                        m.loop = loop;
                    }
                    foreach (AudioSource a in inst.GetComponentsInChildren<AudioSource>(true)) a.loop = a.loop && loop;
                    inst.SetActive(false);
                    holders[id] = (ab.Name + "/" + inst.name, Length(inst));
                    systems += inst.GetComponentsInChildren<ParticleSystem>(true).Length;
                    sources += inst.GetComponentsInChildren<AudioSource>(true).Length;
                }
            }
            if (lights > 0) notes.Add(lights + " effect lights removed (no lights on avatars)");
            if (awake > 0) notes.Add(awake + " particle systems set to play on enable");

            // the controller
            Directory.CreateDirectory(OutDir);
            string stem = OutDir + "/" + Safe(avatar.name) + " GW2 Fire Kit";
            AssetDatabase.DeleteAsset(stem + " FX.controller");
            var ac = AnimatorController.CreateAnimatorControllerAtPath(stem + " FX.controller");
            bool stance = HasStance(avatar);
            if (stance) ac.AddParameter(StanceParam, AnimatorControllerParameterType.Int);
            var prms = ScriptableObject.CreateInstance<VRCExpressionParameters>();
            var menu = ScriptableObject.CreateInstance<VRCExpressionsMenu>();
            var plist = new List<VRCExpressionParameters.Parameter>();
            string acPath = AssetDatabase.GetAssetPath(ac);
            bool first = true;
            foreach (Ability ab in Kit)
            {
                int[] ids = ab.Skills.Where(holders.ContainsKey).ToArray();
                if (ids.Length == 0) continue;
                string param = ParamPrefix + ab.Name.Replace("'", "");
                ac.AddParameter(param, AnimatorControllerParameterType.Bool);
                AnimatorStateMachine sm;
                if (first) { sm = ac.layers[0].stateMachine; var ls = ac.layers; ls[0].name = "GW2 Fire " + ab.Name; ac.layers = ls; first = false; }
                else
                {
                    sm = new AnimatorStateMachine { name = "GW2 Fire " + ab.Name, hideFlags = HideFlags.HideInHierarchy };
                    AssetDatabase.AddObjectToAsset(sm, acPath);
                    ac.AddLayer(new AnimatorControllerLayer { name = sm.name, stateMachine = sm, defaultWeight = 1 });
                }
                Layer(ac, acPath, sm, ab, ids, holders, param, stance && ab.Weapon);
                plist.Add(new VRCExpressionParameters.Parameter { name = param, valueType = VRCExpressionParameters.ValueType.Bool, saved = false, networkSynced = true, defaultValue = 0 });
                menu.controls.Add(new VRCExpressionsMenu.Control
                {
                    name = ab.Name,
                    type = ab.Kind == Kind.Toggle ? VRCExpressionsMenu.Control.ControlType.Toggle : VRCExpressionsMenu.Control.ControlType.Button,
                    value = 1,
                    parameter = new VRCExpressionsMenu.Control.Parameter { name = param },
                });
            }
            prms.parameters = plist.ToArray();
            AssetDatabase.DeleteAsset(stem + " Params.asset"); AssetDatabase.DeleteAsset(stem + " Menu.asset");
            AssetDatabase.CreateAsset(prms, stem + " Params.asset");
            AssetDatabase.CreateAsset(menu, stem + " Menu.asset");
            var fury = FuryComponents.CreateFullController(root);
            fury.AddController(ac);
            fury.AddParams(prms);
            fury.AddMenu(menu, "GW2 Fire Kit");
            fury.AddGlobalParam(ParamPrefix + "*");
            if (stance) { fury.AddGlobalParam(StanceParam); notes.Add("axe / torch skills draw the one-handed weapons (GW2Stance 1)"); }
            AssetDatabase.SaveAssets();
            EditorUtility.SetDirty(avatar.gameObject);
            notes.Insert(0, plist.Count + " radial controls (" + plist.Count + " synced bits), " + systems + " particle systems, " + sources +
                            " audio sources, " + pinned + " anchors pinned; lengths " +
                            string.Join(", ", holders.Select(h => h.Key + " " + h.Value.len.ToString("0.0") + " s")));
            return string.Join("\n", notes);
        }

        /// One layer per ability. Clip paths are relative to the Full Controller's object (the kit root).
        static void Layer(AnimatorController ac, string acPath, AnimatorStateMachine sm, Ability ab, int[] ids,
                          Dictionary<int, (string path, float len)> holders, string param, bool drawWeapons)
        {
            string[] all = ids.Select(i => holders[i].path).ToArray();
            AnimationClip Clip(string name, string on, float len)
            {
                var c = new AnimationClip { name = ab.Name + " " + name };
                foreach (string p in all)
                    AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve(p, typeof(GameObject), "m_IsActive"),
                                                    AnimationCurve.Constant(0, len, p == on ? 1 : 0));
                AssetDatabase.AddObjectToAsset(c, acPath);
                return c;
            }
            int row = 0;
            AnimatorState St(string name, Motion m) { var s = sm.AddState(name, new Vector3(300, 70 * row++)); s.motion = m; s.writeDefaultValues = false; return s; }
            AnimatorStateTransition When(AnimatorState a, AnimatorState b, bool pressed)
            {
                var t = a.AddTransition(b); t.hasExitTime = false; t.duration = 0;
                t.AddCondition(pressed ? AnimatorConditionMode.If : AnimatorConditionMode.IfNot, 0, param);
                return t;
            }
            AnimatorStateTransition After(AnimatorState a, AnimatorState b)
            {
                var t = a.AddTransition(b); t.hasExitTime = true; t.exitTime = 1; t.duration = 0; return t;
            }
            void Draw(AnimatorState s)
            {
                if (!drawWeapons) return;
                var d = s.AddStateMachineBehaviour<VRCAvatarParameterDriver>();
                d.localOnly = true;
                d.parameters.Add(new VRC_AvatarParameterDriver.Parameter { type = VRC_AvatarParameterDriver.ChangeType.Set, name = StanceParam, value = OneHanded });
            }
            var idle = St("Idle", Clip("Idle", null, 1f / 60));
            sm.defaultState = idle;
            switch (ab.Kind)
            {
                case Kind.Toggle:
                {
                    var on = St("On", Clip("On", all[0], 1f / 60));
                    Draw(on);
                    When(idle, on, true); When(on, idle, false);
                    break;
                }
                case Kind.Hold:
                {
                    // Jet runs MinJet s whatever the button does, then Jet held lasts while it is held
                    var jet = St("Jet", Clip("Jet", all[0], MinJet));
                    var jetHeld = St("Jet held", Clip("Jet held", all[0], 1f / 60));
                    Draw(jet);
                    When(idle, jet, true); After(jet, jetHeld); When(jetHeld, idle, false);
                    break;
                }
                case Kind.Shot:
                {
                    var play = St("Play", Clip("Play", all[0], holders[ids[0]].len));
                    var done = St("Done", Clip("Done", null, 1f / 60));
                    Draw(play);
                    When(idle, play, true); After(play, done); When(done, idle, false);
                    break;
                }
                case Kind.Chain:
                {
                    // per hit: Held (pressed, playing) -> Window (let go, still playing; a press here is the next hit)
                    // -> Idle when the hit ends unpressed; a hit held to its end waits in Done for the let-go
                    var done = St("Done", Clip("Done", null, 1f / 60));
                    When(done, idle, false);
                    AnimatorState prevWindow = null, firstHeld = null;
                    for (int k = 0; k < ids.Length; k++)
                    {
                        string p = holders[ids[k]].path; float len = holders[ids[k]].len;
                        var held = St("Hit " + (k + 1) + " held", Clip("Hit " + (k + 1), p, len));
                        var window = St("Hit " + (k + 1) + " window", Clip("Hit " + (k + 1) + " window", p, len));
                        Draw(held);
                        When(held, window, false);
                        After(held, done);
                        After(window, idle);
                        if (k == 0) { When(idle, held, true); firstHeld = held; }
                        else When(prevWindow, held, true);
                        prevWindow = window;
                    }
                    When(prevWindow, firstHeld, true);   // after the last hit the chain starts over
                    break;
                }
            }
        }

        /// A one-shot's length: the longest emitter cycle (delay + duration, capped) plus the particles' life as a
        /// tail (persistent stand-ins, life >= 10 s, left out).
        static float Length(GameObject inst)
        {
            float cycle = 0, tail = 0;
            foreach (ParticleSystem ps in inst.GetComponentsInChildren<ParticleSystem>(true))
            {
                var m = ps.main;
                cycle = Mathf.Max(cycle, m.startDelay.constantMax + m.duration);
                float life = m.startLifetime.constantMax;
                if (life < 10) tail = Mathf.Max(tail, life);
            }
            return Mathf.Clamp(Mathf.Min(cycle, MaxCycle) + Mathf.Min(tail, MaxTail), 0.5f, MaxCycle + MaxTail);
        }

        static int Pin(GameObject inst, Animator an, Transform torchTip, Transform aim)
        {
            int n = 0;
            foreach (Transform t in inst.transform)
            {
                if (!t.name.StartsWith("Attach ", StringComparison.Ordinal)) continue;
                string point = t.name.Substring("Attach ".Length);
                Transform posSrc = null, rotSrc = null;
                if (TorchAnchors.Contains(point)) { posSrc = torchTip != null ? torchTip : an.GetBoneTransform(HumanBodyBones.Head); rotSrc = aim; }
                else if (AnchorBones.TryGetValue(point, out HumanBodyBones hb))
                {
                    posSrc = an.GetBoneTransform(hb);
                    if (posSrc == null && hb == HumanBodyBones.Chest) posSrc = an.GetBoneTransform(HumanBodyBones.Spine);
                }
                if (posSrc == null) continue;
                var pc = t.gameObject.GetComponent<PositionConstraint>();   // (Unity's fake null: no ??)
                if (pc == null) pc = t.gameObject.AddComponent<PositionConstraint>();
                while (pc.sourceCount > 0) pc.RemoveSource(0);
                pc.AddSource(new ConstraintSource { sourceTransform = posSrc, weight = 1f });
                pc.translationOffset = Vector3.zero;
                pc.translationAtRest = t.localPosition;
                pc.locked = true;
                pc.constraintActive = true;
                if (rotSrc != null)
                {
                    var rc = t.gameObject.GetComponent<RotationConstraint>();
                    if (rc == null) rc = t.gameObject.AddComponent<RotationConstraint>();
                    while (rc.sourceCount > 0) rc.RemoveSource(0);
                    rc.AddSource(new ConstraintSource { sourceTransform = rotSrc, weight = 1f });
                    rc.rotationOffset = Vector3.zero;
                    rc.rotationAtRest = t.localEulerAngles;
                    rc.locked = true;
                    rc.constraintActive = true;
                }
                ++n;
            }
            return n;
        }

        static GameObject FindSkill(string folder, int id)
        {
            string dir = folder + "/Unity/Skills";
            if (!Directory.Exists(dir)) return null;
            string f = Directory.GetFiles(dir, id + "-*.prefab", SearchOption.AllDirectories).OrderBy(x => x.Length).FirstOrDefault();
            return f == null ? null : AssetDatabase.LoadAssetAtPath<GameObject>(f.Replace('\\', '/'));
        }

        static bool HasStance(VRCAvatarDescriptor avatar) =>
            avatar.baseAnimationLayers.Any(l => l.type == VRCAvatarDescriptor.AnimLayerType.Base && l.animatorController is AnimatorController c &&
                                                c.parameters.Any(p => p.name == StanceParam && p.type == AnimatorControllerParameterType.Int));

        static string Safe(string s)
        {
            foreach (char c in Path.GetInvalidFileNameChars()) s = s.Replace(c, '_');
            return s;
        }
    }
}
#endif
