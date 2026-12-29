// castlemist: WorldImporter.Build, the "Demolish" step(s), moved here unchanged from WorldImporter.cs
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
            /// 2026-10-25: the props of every model with a Demolish clip made demolishable
            /// (Demolishables; after the instances, their controllers and the cell colliders).
            public void Demolish(GameObject mapRoot, float unityScale)
            {
                if (Demolishables.NoDemolishMaps.Contains(m.MapFileId)) { sum.warnings.Add("demolish: map " + m.MapFileId + " keeps every prop intact"); return; }
                var models = new Dictionary<int, AnimatorController>();
                var clipNames = new Dictionary<int, string>();
                for (int k = 0; k < m.Models.Count; ++k)
                {
                    WorldManifest.ModelEntry e = m.Models[k];
                    string name = Demolishables.Name(e.Clips);
                    if (name == null || e.Fbx == null) continue;
                    AnimationClip dem = FindClip(P(e.Fbx), name);
                    if (dem == null) { sum.warnings.Add("demolish: model " + e.FileId + ": no " + name + " clip in its FBX"); continue; }
                    clipNames[k] = name;
                    AnimationClip idle = FindClip(P(e.Fbx), "zeropose");
                    EnsureFolder(root + "/Controllers");
                    models[k] = Demolishables.BuildController(root + "/Controllers/" + e.AssetId + "_Demolish.controller",
                                                              idle != null ? WithConstants(k, e, idle, "zeropose") : null,
                                                              WithConstants(k, e, dem, name));
                }
                if (models.Count == 0) return;
                if (!Demolishables.EnsurePrograms(sum.warnings)) return;
                Component permissions = Demolishables.FindPermissions();
                int done = 0;
                foreach (WorldManifest.CellEntry c in m.Cells)
                {
                    Transform cell = mapRoot.transform.Find("Cell_" + c.Id);
                    if (cell == null) continue;
                    Transform props = cell.Find("Props");
                    Transform own = cell.Find(PropCollidersName);
                    foreach (WorldManifest.InstanceEntry i in c.Instances)
                    {
                        AnimatorController ac;
                        if (!models.TryGetValue(i.Model, out ac) || props == null) continue;
                        WorldManifest.ModelEntry e = m.Models[i.Model];
                        Transform inst = props.Find(e.FileId + "_" + i.Prop);
                        if (inst == null) continue;
                        Transform col = own != null ? own.Find("PropCollider_" + i.Prop) : null;
                        if (col == null) col = inst.Find(Demolishables.ColliderName);
                        string sidecar = e.Materials != null
                            ? ParticleEffects.SidecarFor(Path.GetDirectoryName(P(e.Materials)).Replace('\\', '/'), e.AssetId) : null;
                        if (!Demolishables.SetupInstance(inst.gameObject, ac, clipNames[i.Model], sidecar, unityScale, col, permissions, sum.warnings))
                        {
                            sum.warnings.Add("demolish: Castlemist.GW2Demolishable is not compiled yet: refresh again once UdonSharp has compiled");
                            return;
                        }
                        ++done;
                    }
                }
                Demolishables.StartAsPlayer(mapRoot, permissions, sum.warnings);
                sum.demolishables = done;
                if (permissions == null) sum.warnings.Add("demolish: no GMMenu in the scene: anyone can click the " + done + " demolishable prop(s)");
            }
        }
    }
}
