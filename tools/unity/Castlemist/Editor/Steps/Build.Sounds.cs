// castlemist: WorldImporter.Build, the "Sounds" step(s), moved here unchanged from WorldImporter.cs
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
            public void Sounds(GameObject mapRoot)
            {
                try { ModelSounds(mapRoot); }
                finally
                {
                    // The map's prop sounds and weather sounds, after the models' own (a prop whose model
                    // already plays the same script keeps that one). They are built even when the models'
                    // own sounds failed (UdonSharp still compiling on a first import).
                    try { sum.warnings.Add(MapSounds.Setup(mapRoot, root, opts.propSounds, sum.warnings).ToString()); }
                    catch (Exception ex) { sum.warnings.Add("map sounds: " + (ex.InnerException ?? ex).Message); }
                }
            }

            void ModelSounds(GameObject mapRoot)
            {
                bool any = false;
                foreach (WorldManifest.ModelEntry e in m.Models) any |= e.Sounds != null;
                if (!any) return;
                if (!Demolishables.EnsurePrograms(sum.warnings)) return;
                if (!Demolishables.ProgramCompiled("GW2SoundPlayer"))
                {
                    sum.warnings.Add("sounds: UdonSharp has not compiled Castlemist's scripts yet: refresh the map again when it has");
                    return;
                }
                int done = 0;
                foreach (WorldManifest.CellEntry c in m.Cells)
                {
                    Transform props = mapRoot.transform.Find("Cell_" + c.Id + "/Props");
                    if (props == null) continue;
                    foreach (WorldManifest.InstanceEntry i in c.Instances)
                    {
                        if (i.Model < 0 || i.Model >= m.Models.Count) continue;
                        WorldManifest.ModelEntry e = m.Models[i.Model];
                        if (e.Sounds == null) continue;
                        Transform inst = props.Find(e.FileId + "_" + i.Prop);
                        if (inst == null) continue;
                        var an = inst.GetComponent<Animator>();
                        bool animated = an != null && an.runtimeAnimatorController != null;
                        string folder = Path.GetDirectoryName(P(e.Sounds)).Replace('\\', '/');
                        if (!GW2Sounds.SetupInstance(inst.gameObject, GW2Sounds.Load(P(e.Sounds)), folder, animated, i.Clip, sum.warnings))
                        {
                            sum.warnings.Add("sounds: Castlemist.GW2SoundPlayer is not compiled yet: refresh again once UdonSharp has compiled");
                            return;
                        }
                        ++done;
                    }
                }
                sum.soundProps = done;
            }
        }
    }
}
