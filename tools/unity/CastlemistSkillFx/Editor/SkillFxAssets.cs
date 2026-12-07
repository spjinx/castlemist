// castlemist skill FX: generated clips and controllers, rebuilt in place (2026-11-06).
//
// The importer used to DeleteAsset + recreate each controller / clip at the same path. In batch mode
// that works; in a live editor (AV2024 imports through Kitwright) the prefabs saved right after held
// null controllers: Healing Seed's plant, the Seed Turret and its attack lost their Animator
// controllers (6 of 8), so their GW2 clips never played. Rebuilding the existing asset keeps its
// GUID (and every reference to it), the "apply in place" rule.

using System.Collections.Generic;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;

namespace Castlemist.SkillFx
{
    public static class SkillFxAssets
    {
        /// @p clip's content saved at @p path: the existing asset updated (same GUID), else created.
        /// Returns the asset to reference.
        public static AnimationClip Clip(AnimationClip clip, string path)
        {
            var existing = AssetDatabase.LoadAssetAtPath<AnimationClip>(path);
            if (existing == null)
            {
                AssetDatabase.CreateAsset(clip, path);
                return clip;
            }
            if (existing == clip) return existing;
            string name = existing.name;
            EditorUtility.CopySerialized(clip, existing);
            existing.name = name;
            EditorUtility.SetDirty(existing);
            return existing;
        }

        /// A controller at @p path whose one layer plays @p sequence in order (each to the next at its
        /// end), back to the first after the last when @p loopAll. The existing asset is rebuilt (same GUID).
        public static AnimatorController Sequence(string path, IList<AnimationClip> sequence, bool loopAll, bool writeDefaults = true)
        {
            var ctrl = AssetDatabase.LoadAssetAtPath<AnimatorController>(path) ?? AnimatorController.CreateAnimatorControllerAtPath(path);
            if (ctrl.layers.Length == 0) ctrl.AddLayer("Base Layer");
            AnimatorStateMachine sm = ctrl.layers[0].stateMachine;
            foreach (ChildAnimatorState s in sm.states) sm.RemoveState(s.state);
            foreach (ChildAnimatorStateMachine s in sm.stateMachines) sm.RemoveStateMachine(s.stateMachine);
            foreach (AnimatorStateTransition t in sm.anyStateTransitions) sm.RemoveAnyStateTransition(t);
            AnimatorState first = null, prev = null;
            for (int k = 0; k < sequence.Count; ++k)
            {
                AnimatorState st = sm.AddState(sequence[k].name, new Vector3(250 + 220 * k, 100, 0));
                st.motion = sequence[k];
                st.writeDefaultValues = writeDefaults;   // true: as CreateAnimatorControllerAtPathWithClip made them
                if (first == null) first = st;
                if (prev != null) Chain(prev, st);
                prev = st;
            }
            if (first != null) sm.defaultState = first;
            if (loopAll && sequence.Count > 1) Chain(prev, first);
            EditorUtility.SetDirty(ctrl);
            return ctrl;
        }

        static void Chain(AnimatorState from, AnimatorState to)
        {
            AnimatorStateTransition tr = from.AddTransition(to);
            tr.hasExitTime = true;
            tr.exitTime = 1f;
            tr.duration = 0f;
        }
    }
}
