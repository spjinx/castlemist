// castlemist skill effects -> a VRCFury toggle menu on an avatar (stage B, 2026-11-04).
//
// Castlemist > Skill FX > Avatar Menu...: pick the avatar (its VRCAvatarDescriptor) and an imported
// profession export (the folder holding profession.json, already run through Import Skill Effects).
// Under the avatar it builds (rebuilding in place each time; nothing else on the avatar changes):
//   GW2 Skill FX/<Profession>/<Spec>/<Group>/<Skill>   active holder with a VRCFury Toggle
//       <skill prefab instance>                         inactive; the toggle turns it on
// Menu path "GW2 FX/<Profession>/<Spec>/<Group>/<Skill>"; groups from SkillFxFiles.MenuGroup (weapon,
// Heal, Utility, Elite, Virtues, Mechanic, Other). VRCFury builds the menu, parameters and FX layer
// at upload; this writes no animator. Toggles are not saved. "One at a time" puts every toggle
// under one exclusive tag. Only skills whose prefab holds something (particles, meshes, sounds).
// Placement: the avatar root (feet); per-skill attach points (hands, weapon, target) are not known
// yet. The report counts toggles (one synced bool each, of VRChat's 256 bits), particle systems and
// audio sources, per spec.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using VRC.SDK3.Avatars.Components;
using com.vrcfury.api;
using com.vrcfury.api.Components;
using Object = UnityEngine.Object;

namespace Castlemist.SkillFx
{
    public sealed class SkillFxAvatarMenu : EditorWindow
    {
        public const string RootName = "GW2 Skill FX";
        const int BoolBudget = 256;

        VRCAvatarDescriptor avatar;
        string folder = "";
        ProfessionFile prof;
        readonly Dictionary<string, bool> specOn = new Dictionary<string, bool>();
        bool oneAtATime = true;
        bool includeUnnamed;
        string report = "";
        Vector2 scroll;

        [MenuItem("Castlemist/Skill FX/Avatar Menu...")]
        static void Open()
        {
            var w = GetWindow<SkillFxAvatarMenu>("GW2 Skill FX Menu");
            if (Selection.activeGameObject != null)
                w.avatar = Selection.activeGameObject.GetComponentInParent<VRCAvatarDescriptor>();
        }

        void OnGUI()
        {
            avatar = (VRCAvatarDescriptor)EditorGUILayout.ObjectField("Avatar", avatar, typeof(VRCAvatarDescriptor), true);
            EditorGUILayout.BeginHorizontal();
            EditorGUILayout.TextField("Profession export", folder);
            if (GUILayout.Button("...", GUILayout.Width(28)))
            {
                string abs = EditorUtility.OpenFolderPanel("Profession export (holds profession.json)", Application.dataPath, "");
                string rel = ToAssetPath(abs);
                if (rel != null) { folder = rel; prof = null; }
            }
            EditorGUILayout.EndHorizontal();
            if (prof == null && (File.Exists(folder + "/profession.json") || File.Exists(folder + "/skill_set.json")))
                try { prof = ReadExport(folder); }
                catch (Exception ex) { report = ex.Message; }
            if (prof != null)
            {
                EditorGUILayout.LabelField(prof.Name, EditorStyles.boldLabel);
                foreach (SpecRef sp in prof.Specs)
                {
                    bool on;
                    if (!specOn.TryGetValue(sp.Name, out on)) on = true;
                    specOn[sp.Name] = EditorGUILayout.ToggleLeft(sp.Name + " (" + sp.Skills.Count + " skills)", on);
                }
            }
            oneAtATime = EditorGUILayout.ToggleLeft("One effect at a time (exclusive)", oneAtATime);
            includeUnnamed = EditorGUILayout.ToggleLeft("Include unnamed helper skills (codenames: trait procs, sub-skills)", includeUnnamed);
            using (new EditorGUI.DisabledScope(avatar == null || prof == null))
                if (GUILayout.Button("Build / rebuild menu")) report = Build(avatar, folder, prof, specOn, oneAtATime, includeUnnamed);
            scroll = EditorGUILayout.BeginScrollView(scroll);
            EditorGUILayout.HelpBox(report, MessageType.None);
            EditorGUILayout.EndScrollView();
        }

        /// A profession export (profession.json), or a skill-set export (skill_set.json, e.g. a race's
        /// skills: 2026-11-05) as one spec named "Racial" under the folder's name, prefabs in Unity/Skills/.
        public static ProfessionFile ReadExport(string folder)
        {
            if (File.Exists(folder + "/profession.json")) return SkillFxFiles.ReadProfession(File.ReadAllText(folder + "/profession.json"));
            SkillSetFile set = SkillFxFiles.ReadSkillSet(File.ReadAllText(folder + "/skill_set.json"));
            string name = Path.GetFileName(folder.TrimEnd('/'));
            if (name.Length > 0) name = char.ToUpperInvariant(name[0]) + name.Substring(1);
            var sp = new SpecRef { Name = "Racial" };
            sp.Skills.AddRange(set.Skills);
            var p = new ProfessionFile { Name = name };
            p.Specs.Add(sp);
            return p;
        }

        /// 2026-11-05: a skill the game data, the API and the logs leave unnamed (its label is the content
        /// codename, "haniV.psekh", or "<item> slot <n>"): a trait proc or sub-skill, skipped unless asked.
        public static bool Unnamed(SkillFile skill)
        {
            string l = skill.Label ?? "";
            if (l.Length == 0 || l == skill.Codename) return true;
            if (l.Contains(".") && !l.Contains(" ")) return true;
            return System.Text.RegularExpressions.Regex.IsMatch(l, @"^\d+( slot \d+)?$");
        }

        /// Builds the menu under @p avatar; returns the report. @p keepGroup (spec, menu group), when
        /// given, keeps only the groups it accepts (e.g. Core's Torch/Axe/Greatsword and all of Firebrand).
        public static string Build(VRCAvatarDescriptor avatar, string folder, ProfessionFile prof,
                                   IDictionary<string, bool> specOn, bool oneAtATime, bool includeUnnamed = false,
                                   Func<string, string, bool> keepGroup = null)
        {
            Transform root = avatar.transform.Find(RootName);
            if (root == null)
            {
                root = new GameObject(RootName).transform;
                root.SetParent(avatar.transform, false);
                Undo.RegisterCreatedObjectUndo(root.gameObject, "GW2 Skill FX menu");
            }
            Transform old = root.Find(prof.Name);
            if (old != null) Undo.DestroyObjectImmediate(old.gameObject);
            var profGo = new GameObject(prof.Name);
            profGo.transform.SetParent(root, false);
            Undo.RegisterCreatedObjectUndo(profGo, "GW2 Skill FX menu");

            bool flat = !File.Exists(folder + "/profession.json");   // a skill-set export: no spec folders
            var lines = new List<string>();
            int toggles = 0, systems = 0, sources = 0, pinned = 0, skipped = 0;
            foreach (SpecRef sp in prof.Specs)
            {
                bool on;
                if (specOn != null && specOn.TryGetValue(sp.Name, out on) && !on) continue;
                int st = 0, ss = 0, sa = 0;
                var specGo = new GameObject(sp.Name);
                specGo.transform.SetParent(profGo.transform, false);
                var groups = new Dictionary<string, Transform>(StringComparer.Ordinal);
                foreach (SkillRef sr in sp.Skills)
                {
                    string skillJson = folder + "/" + sr.Folder + "/skill.json";
                    if (!File.Exists(skillJson)) continue;
                    SkillFile skill = SkillFxFiles.ReadSkill(File.ReadAllText(skillJson));
                    if (!includeUnnamed && Unnamed(skill)) { ++skipped; continue; }
                    string prefabPath = folder + "/Unity/Skills/" + (flat ? "" : Safe(sp.Name) + "/") + sr.Id + "-" + SkillFxFiles.Slug(skill.Label) + ".prefab";
                    var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(prefabPath);
                    if (prefab == null || prefab.transform.childCount == 0) continue;   // nothing to show
                    string group = SkillFxFiles.MenuGroup(skill);
                    // 2026-11-05: (spec, group) -> kept; a smaller menu builds faster in Play mode
                    if (keepGroup != null && !keepGroup(sp.Name, group)) continue;
                    Transform g;
                    if (!groups.TryGetValue(group, out g))
                    {
                        g = new GameObject(group).transform;
                        g.SetParent(specGo.transform, false);
                        groups[group] = g;
                    }
                    string label = string.IsNullOrEmpty(skill.Label) ? sr.Id.ToString() : skill.Label;
                    // two skills of one name in a group (a tome's variants): "Name 2", "Name 3"
                    string baseLabel = label;
                    for (int k = 2; g.Find(label) != null; ++k) label = baseLabel + " " + k;
                    var holder = new GameObject(label);
                    holder.transform.SetParent(g, false);
                    var inst = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
                    inst.transform.SetParent(holder.transform, false);
                    pinned += PinAnchors(inst, avatar);
                    inst.SetActive(false);
                    FuryToggle t = FuryComponents.CreateToggle(holder);
                    t.SetMenuPath("GW2 FX/" + prof.Name + "/" + sp.Name + "/" + group + "/" + MenuSafe(label));
                    t.GetActions().AddTurnOn(inst);
                    if (oneAtATime) t.AddExclusiveTag("GW2FX");
                    ++st;
                    ss += inst.GetComponentsInChildren<ParticleSystem>(true).Length;
                    sa += inst.GetComponentsInChildren<AudioSource>(true).Length;
                }
                if (st == 0) { Object.DestroyImmediate(specGo); continue; }
                lines.Add(sp.Name + ": " + st + " toggles, " + ss + " particle systems, " + sa + " audio sources");
                toggles += st; systems += ss; sources += sa;
            }
            EditorUtility.SetDirty(avatar.gameObject);
            lines.Insert(0, prof.Name + ": " + toggles + " toggles (" + toggles + " of " + BoolBudget +
                            " synced bits before the avatar's own), " + systems + " particle systems, " + sources + " audio sources, " +
                            pinned + " attach anchors pinned to bones" +
                            (skipped > 0 ? ", " + skipped + " unnamed helper skills left out" : ""));
            if (toggles > BoolBudget / 2)
                lines.Insert(1, "Many toggles: untick specs, or let VRCFury's parameter compressor pack them at upload.");
            return string.Join("\n", lines);
        }

        /// 2026-11-05: the skill prefab's caster anchors (SkillAttach: "Attach <point>") follow the avatar's
        /// humanoid bones by position (a PositionConstraint; the SDK converts it to a VRC constraint at upload).
        /// Rotation stays the avatar's, so cones and jets keep facing forward. The root, the over-head bar, the
        /// projectile (an Animator flies it to the target) and the Target anchors stay where the prefab puts them.
        static readonly Dictionary<string, HumanBodyBones> AnchorBones = new Dictionary<string, HumanBodyBones>(StringComparer.Ordinal)
        {
            { "aura", HumanBodyBones.Chest },
            { "righthand", HumanBodyBones.RightHand }, { "rgriphand", HumanBodyBones.RightHand },
            { "wristr", HumanBodyBones.RightHand }, { "fxwristr", HumanBodyBones.RightHand },
            { "fxtip", HumanBodyBones.RightHand },
            { "lefthand", HumanBodyBones.LeftHand }, { "shield", HumanBodyBones.LeftHand },
            { "head", HumanBodyBones.Head }, { "mouth", HumanBodyBones.Head },
        };

        static int PinAnchors(GameObject inst, VRCAvatarDescriptor avatar)
        {
            Animator an = avatar.GetComponent<Animator>();
            if (an == null || !an.isHuman) return 0;
            int n = 0;
            foreach (Transform t in inst.transform)
            {
                if (!t.name.StartsWith("Attach ", StringComparison.Ordinal)) continue;
                HumanBodyBones hb;
                if (!AnchorBones.TryGetValue(t.name.Substring("Attach ".Length), out hb)) continue;
                Transform bone = an.GetBoneTransform(hb);
                if (bone == null && hb == HumanBodyBones.Chest) bone = an.GetBoneTransform(HumanBodyBones.Spine);
                if (bone == null) continue;
                var pc = t.gameObject.GetComponent<UnityEngine.Animations.PositionConstraint>();
                if (pc == null) pc = t.gameObject.AddComponent<UnityEngine.Animations.PositionConstraint>();
                while (pc.sourceCount > 0) pc.RemoveSource(0);
                pc.AddSource(new UnityEngine.Animations.ConstraintSource { sourceTransform = bone, weight = 1f });
                pc.translationOffset = Vector3.zero;
                pc.translationAtRest = t.localPosition;
                pc.locked = true;
                pc.constraintActive = true;
                ++n;
            }
            return n;
        }

        /// '/' would split the VRCFury menu path.
        static string MenuSafe(string s) => s.Replace('/', '-');

        static string Safe(string s)
        {
            foreach (char c in Path.GetInvalidFileNameChars()) s = s.Replace(c, '_');
            return s;
        }

        static string ToAssetPath(string abs)
        {
            if (string.IsNullOrEmpty(abs)) return null;
            string a = abs.Replace('\\', '/'), data = Application.dataPath.Replace('\\', '/');
            return a.StartsWith(data, StringComparison.OrdinalIgnoreCase) ? "Assets" + a.Substring(data.Length) : null;
        }
    }
}
