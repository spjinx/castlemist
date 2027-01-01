// castlemist: WorldImporter.Build, the "Models" step(s), moved here unchanged from WorldImporter.cs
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
            // Step 0: every world .fbx imported with bakeAxisConversion (the
            // postprocessor sets it on first import; this catches .fbx files
            // imported before the importer's scripts were in the project).
            public void FbxBaseSettings()
            {
                int fixedCount = 0;
                AssetDatabase.StartAssetEditing();
                try
                {
                    foreach (string path in AllFbx())
                    {
                        var mi = AssetImporter.GetAtPath(path) as ModelImporter;
                        if (mi == null) continue;
                        if (CastlemistPostprocessor.ApplyModelSettings(mi, path.Substring(root.Length + 1)))
                        {
                            mi.SaveAndReimport();
                            ++fixedCount;
                        }
                    }
                }
                finally { AssetDatabase.StopAssetEditing(); }
                if (fixedCount > 0)
                    sum.warnings.Add("fbx: " + fixedCount + " file(s) were imported without the castlemist settings " +
                                     "(bakeAxisConversion and the rest; copy tools/unity/Castlemist in first): re-imported");
            }

            // Step 4a: remap, rig and clip settings, re-imported in one batch.
            public void ModelImport()
            {
                AssetDatabase.StartAssetEditing();
                try
                {
                    foreach (WorldManifest.ModelEntry e in m.Models)
                    {
                        if (!e.Ok || Skip(e)) continue;
                        if (e.Fbx == null)
                        {
                            sum.warnings.Add("model " + e.FileId + ": no .fbx (run gw2dat_cli world-fbx --dir <folder>, or castlemist_world.py --to-fbx <folder>): no prefab");
                            continue;
                        }
                        if (!Exists(e.Fbx, "model " + e.FileId + " fbx")) continue;
                        var mi = AssetImporter.GetAtPath(P(e.Fbx)) as ModelImporter;
                        if (mi == null) { sum.errors.Add(P(e.Fbx) + ": not imported as a model"); continue; }
                        mi.bakeAxisConversion = FrameProbe.BakeAxisConversion;
                        mi.importCameras = false;
                        mi.importLights = false;
                        Dictionary<string, Material> mats;
                        if (modelMats.TryGetValue(e.Position, out mats))
                        {
                            foreach (KeyValuePair<string, Material> kv in mats)
                                mi.AddRemap(new AssetImporter.SourceAssetIdentifier(typeof(Material), kv.Key), kv.Value);
                            // 2026-10-25: Blender suffixes a material whose name it has seen (".001") even
                            // when materials.json lists it once (81028's cloth "BannerTEX.001" stayed on
                            // Unity's default material and drew nothing): an FBX material left unmapped
                            // by the last import takes the entry its name minus ".NNN" names.
                            foreach (Object sub in AssetDatabase.LoadAllAssetRepresentationsAtPath(P(e.Fbx)))
                            {
                                if (!(sub is Material fm) || mats.ContainsKey(fm.name)) continue;
                                var mm = System.Text.RegularExpressions.Regex.Match(fm.name, @"^(.*)\.\d{3}$");
                                if (mm.Success && mats.TryGetValue(mm.Groups[1].Value, out Material target))
                                    mi.AddRemap(new AssetImporter.SourceAssetIdentifier(typeof(Material), fm.name), target);
                            }
                        }
                        if (e.Clips.Count == 0 && NeedsRig(e))
                        {
                            // Skinned to a scaled joint (map 506592's rock 90608: 3280.66): only the rig
                            // puts the mesh at its size, so it keeps the rig and plays nothing.
                            mi.animationType = ModelImporterAnimationType.Generic;
                            mi.importAnimation = false;
                            sum.riggedStatic++;
                        }
                        else if (e.Clips.Count == 0)
                        {
                            mi.animationType = ModelImporterAnimationType.None;
                            mi.importAnimation = false;
                        }
                        else
                        {
                            mi.animationType = ModelImporterAnimationType.Generic;
                            mi.importAnimation = true;
                            ModelImporterClipAnimation[] clips = mi.clipAnimations;
                            if (clips == null || clips.Length == 0) clips = mi.defaultClipAnimations;
                            foreach (ModelImporterClipAnimation ca in clips) ca.loopTime = true;  // clipPhase: a map prop's clip loops unless its instance says "once"
                            mi.clipAnimations = clips;
                        }
                        mi.SaveAndReimport();
                    }
                }
                finally { AssetDatabase.StopAssetEditing(); }
            }
        }
    }
}
