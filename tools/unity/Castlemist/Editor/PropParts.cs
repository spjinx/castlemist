// castlemist world import: the parts of a placed prop its clip never shows (2026-12-23). GW2's clips have a key per
// mesh that says when it is drawn: broken pieces, other states of a machine. models[].hiddenParts lists, per clip name
// ("" = no clip), the meshes a placement with that clip hides all the time. They are switched off, on every LOD level.
//
// A prop with several clips (a demolishable, a door) shows other parts in each and its own import step handles them:
// left alone. An export without hiddenParts changes nothing. Safe to run again.
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Castlemist
{
    public static class PropParts
    {
        /// Switches off the hidden parts of @p m's placements under @p root; the line for the import's summary, null: none.
        public static string ApplyTo(GameObject root, WorldManifest m)
        {
            var hiddenOf = new Dictionary<string, HashSet<string>>(StringComparer.Ordinal);
            foreach (WorldManifest.CellEntry c in m.Cells)
                foreach (WorldManifest.InstanceEntry i in c.Instances)
                    if (i.Model >= 0 && i.Model < m.Models.Count && m.Models[i.Model].HiddenParts.TryGetValue(i.Clip ?? "", out HashSet<string> h))
                        hiddenOf[m.Models[i.Model].FileId + "_" + i.Prop] = h;
            if (hiddenOf.Count == 0) return null;
            int props = 0, parts = 0, several = 0;
            foreach (Transform t in root.GetComponentsInChildren<Transform>(true))
            {
                if (!hiddenOf.TryGetValue(t.name, out HashSet<string> hidden)) continue;
                if (t.GetComponentsInChildren<Animator>(true).Any(a => a.runtimeAnimatorController != null && a.runtimeAnimatorController.animationClips.Distinct().Count() > 1)) { ++several; continue; }
                int n = SwitchOff(t.gameObject, hidden);
                parts += n;
                if (n > 0) ++props;
            }
            if (parts > 0) EditorSceneManager.MarkSceneDirty(root.scene);
            return "prop parts: " + parts + " part(s) of " + props + " placed prop(s) switched off, which their clip never shows" +
                   (several > 0 ? "; " + several + " prop(s) with several clips left alone" : "");
        }

        /// Switches off the mesh objects of @p go named in @p hidden (WorldManifest.ObjectName); how many were on.
        public static int SwitchOff(GameObject go, HashSet<string> hidden)
        {
            int n = 0;
            foreach (Renderer r in go.GetComponentsInChildren<Renderer>(true))
            {
                if (r is ParticleSystemRenderer || r.gameObject == go || !r.gameObject.activeSelf || !hidden.Contains(WorldManifest.ObjectName(r.name))) continue;
                r.gameObject.SetActive(false);
                if (PrefabUtility.IsPartOfPrefabInstance(r)) PrefabUtility.RecordPrefabInstancePropertyModifications(r.gameObject);
                ++n;
            }
            return n;
        }
    }
}
