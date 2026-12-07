// castlemist: WorldImporter.Build, the "Doors" step(s), moved here unchanged from WorldImporter.cs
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
            /// 2026-10-25: every placed instance of a model with a sounds sidecar gets its AudioSources
            /// and GW2SoundPlayer (GW2Sounds; after the controllers, which carry the clip events).
            /// 2026-10-25: props whose model has Open and Close clips open while a player is near
            /// (ProximityDoors; a demolishable model is left to Demolish).
            public void Doors(GameObject mapRoot)
            {
                Dictionary<int, AnimatorController> models = DoorControllers();
                if (models.Count == 0 || !Demolishables.EnsurePrograms(sum.warnings)) return;
                int done = 0;
                foreach (WorldManifest.CellEntry c in m.Cells)
                {
                    Transform props = mapRoot.transform.Find("Cell_" + c.Id + "/Props");
                    if (props == null) continue;
                    foreach (WorldManifest.InstanceEntry i in c.Instances)
                    {
                        AnimatorController ac;
                        if (!models.TryGetValue(i.Model, out ac)) continue;
                        Transform inst = props.Find(m.Models[i.Model].FileId + "_" + i.Prop);
                        if (inst == null) continue;
                        if (!ProximityDoors.SetupInstance(inst.gameObject, ac))
                        {
                            sum.warnings.Add("doors: Castlemist.GW2ProximityDoor is not compiled yet: refresh again once UdonSharp has compiled");
                            return;
                        }
                        ++done;
                    }
                }
                sum.doors = done;
                if (done > 0) sum.warnings.Add(ProximityDoors.CutCellColliders(root));   // 2026-10-26: doorways open in the map collision
            }

            /// DoorControllers rebuilt, and the placed doors already set up (their ProximityDoors trigger)
            /// pointed at them again: the controller asset is made anew, and RefreshInstances gave them
            /// their manifest clip's.
            public void RelinkDoors(GameObject mapRoot)
            {
                Dictionary<int, AnimatorController> models = DoorControllers();
                foreach (WorldManifest.CellEntry c in m.Cells)
                {
                    Transform props = mapRoot.transform.Find("Cell_" + c.Id + "/Props");
                    if (props == null) continue;
                    foreach (WorldManifest.InstanceEntry i in c.Instances)
                    {
                        AnimatorController ac;
                        if (!models.TryGetValue(i.Model, out ac)) continue;
                        Transform inst = props.Find(m.Models[i.Model].FileId + "_" + i.Prop);
                        Animator an = inst != null && inst.Find(ProximityDoors.TriggerName) != null ? inst.GetComponent<Animator>() : null;
                        if (an != null) an.runtimeAnimatorController = ac;
                    }
                }
            }
        }
    }
}
