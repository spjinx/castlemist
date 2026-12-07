// castlemist skill FX: where each effect of a skill sits (2026-11-05).
//
// A GW2 effect names an attach point (cntc kind 6, token64 at +96: root, aura, lefthand, righthand,
// rgriphand, fxtip, mouth, projectile, infobar, or none) and a clip (+136). The game resolves the point
// on the character or the target at runtime; a skill prefab has neither, so each point is an anchor
// under the skill root:
//   * caster anchors at a standing human's proportions (metres, x right, y up, z forward), for the lab
//     and as the place an avatar setup retargets to its own bones (Attach <name>);
//   * hit effects (clips hit*, crit*, impact*) on a target anchor 4 m ahead (Target <name>): the
//     game plays them on the struck foe;
//   * "projectile" effects on an anchor that flies from the right hand to the target's chest
//     (an Animator with a one-shot clip: no scripts, as VRChat avatars need). GW2's missile speed and
//     path are not read yet (statechanges 57-59 / 78): 0.4 s in a straight line, UNPROVEN.
// GW2's "mouth" point faces along its X axis (Cleansing Flame's jet ran sideways): turned to forward.

using System.Collections.Generic;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;

namespace Castlemist.SkillFx
{
    public static class SkillAttach
    {
        /// Metres from the caster's feet: x right, y up, z forward.
        static readonly Dictionary<string, Vector3> Caster = new Dictionary<string, Vector3>
        {
            { "root", Vector3.zero },
            { "aura", new Vector3(0f, 1.0f, 0f) },
            { "righthand", new Vector3(0.28f, 1.0f, 0.2f) },
            { "rgriphand", new Vector3(0.28f, 1.0f, 0.2f) },
            { "wristr", new Vector3(0.27f, 1.05f, 0.15f) },
            { "fxwristr", new Vector3(0.27f, 1.05f, 0.15f) },
            { "lefthand", new Vector3(-0.28f, 1.0f, 0.2f) },
            { "shield", new Vector3(-0.3f, 1.1f, 0.3f) },
            { "head", new Vector3(0f, 1.65f, 0f) },
            { "fxtip", new Vector3(0.3f, 1.3f, 0.9f) },
            { "mouth", new Vector3(0f, 1.55f, 0.15f) },
            { "infobar", new Vector3(0f, 2.15f, 0f) },
            { "projectile", new Vector3(0.28f, 1.0f, 0.2f) },
        };

        /// The struck foe, this far ahead (metres).
        public const float TargetDistance = 4f;
        /// The projectile's flight (seconds), UNPROVEN.
        public const float ProjectileTime = 0.4f;

        static bool OnTarget(string clip)
        {
            if (string.IsNullOrEmpty(clip)) return false;
            return clip.StartsWith("hit") || clip.StartsWith("crit") || clip.StartsWith("impact");
        }

        /// The anchor the effect goes under, made on first use. `skill` is the skill root (unit scale x
        /// UnityScale, turned 180 degrees about Y: its local -Z is the caster's forward).
        public static Transform AnchorFor(GameObject skill, Dictionary<string, Transform> made, string attach, string clip,
                                          long skillId, List<string> warnings, bool onTarget = false)
        {
            string point = string.IsNullOrEmpty(attach) ? "root" : attach;
            if (!Caster.ContainsKey(point))
            {
                warnings.Add("skill " + skillId + ": attach point '" + point + "' not mapped: at the root");
                point = "root";
            }
            // a hit clip, or an effect the logs saw played on the foe (onTarget)
            bool target = (OnTarget(clip) || onTarget) && point != "projectile";
            string key = (target ? "Target " : "Attach ") + point;
            Transform t;
            if (made.TryGetValue(key, out t)) return t;
            var go = new GameObject(key);
            go.transform.SetParent(skill.transform, false);
            Vector3 m = Caster[point];
            if (target) m = new Vector3(0f, m.y, TargetDistance);   // the foe stands ahead, facing the caster
            go.transform.localPosition = Local(skill, m);
            if (point == "mouth") go.transform.localRotation = Quaternion.Euler(0f, 90f, 0f);   // its X along forward
            if (target) go.transform.localRotation = go.transform.localRotation * Quaternion.Euler(0f, 180f, 0f);
            made[key] = go.transform;
            return go.transform;
        }

        /// Caster metres (x right, y up, z forward) in the skill root's local space (GW2 units, turned).
        public static Vector3 Local(GameObject skill, Vector3 metres)
        {
            float s = skill.transform.localScale.x;
            return Quaternion.Inverse(skill.transform.localRotation) * metres / Mathf.Max(s, 1e-6f);
        }

        /// 2026-11-05: an effect the logs saw played on the ground (Wall of Reflection, Purging Flames'
        /// ring) takes the logged scale (the game sizes it to the skill's radius) and, when it hangs on
        /// the caster's root, the logged origin from the caster (a wall ahead). Hit effects stay on the target.
        public static void PlaceGround(GameObject skill, GameObject inst, EffectRef e)
        {
            if (e.GroundUses <= 0) return;
            if (Mathf.Abs(e.GroundScale - 1f) > 1e-3f) inst.transform.localScale *= e.GroundScale;
            Transform anchor = inst.transform.parent;
            if (anchor == null || anchor.name != "Attach root") return;
            const float InchesToMetres = 0.0254f;
            Vector3 m = new Vector3(e.GroundOffset[0], 0f, e.GroundOffset[1]) * InchesToMetres;   // on the ground: up dropped
            if (m.magnitude < 0.3f) return;   // under the caster: GW2's ground position jitter
            inst.transform.localPosition += Local(skill, m);
        }

        /// The projectile anchor flies from the hand to the target's chest once (an Animator on the root).
        public static void AnimateProjectile(GameObject skill, Dictionary<string, Transform> made, string prefabPath, List<string> warnings)
        {
            Transform p;
            if (!made.TryGetValue("Attach projectile", out p)) return;
            Vector3 a = Local(skill, Caster["projectile"]);
            Vector3 b = Local(skill, new Vector3(0f, 1.0f, TargetDistance));
            var clip = new AnimationClip { name = "projectile" };
            string path = p.name;
            for (int k = 0; k < 3; ++k)
            {
                var c = AnimationCurve.Linear(0f, a[k], ProjectileTime, b[k]);
                clip.SetCurve(path, typeof(Transform), "m_LocalPosition." + "xyz"[k], c);
            }
            var settings = AnimationUtility.GetAnimationClipSettings(clip);
            settings.loopTime = false;
            AnimationUtility.SetAnimationClipSettings(clip, settings);
            string basePath = prefabPath.Substring(0, prefabPath.Length - ".prefab".Length);
            clip = SkillFxAssets.Clip(clip, basePath + "_projectile.anim");
            var ctrl = SkillFxAssets.Sequence(basePath + "_projectile.controller", new[] { clip }, false);
            var an = skill.GetComponent<Animator>();   // no ??: Unity's fake null
            if (an == null) an = skill.AddComponent<Animator>();
            an.runtimeAnimatorController = ctrl;
        }
    }
}
