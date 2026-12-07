// castlemist: WorldImporter.Build, the "Prefabs" step(s), moved here unchanged from WorldImporter.cs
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
            // Step 4b.
            public void Prefabs()
            {
                EnsureFolder(root + "/Prefabs");
                foreach (WorldManifest.ModelEntry e in m.Models)
                {
                    if (!e.Ok || Skip(e) || e.Fbx == null || !File.Exists(P(e.Fbx))) continue;
                    var asset = AssetDatabase.LoadAssetAtPath<GameObject>(P(e.Fbx));
                    if (asset == null) { sum.errors.Add(P(e.Fbx) + ": no GameObject"); continue; }
                    Dictionary<string, Material> mats;
                    modelMats.TryGetValue(e.Position, out mats);
                    var ours = mats != null ? new HashSet<Material>(mats.Values) : new HashSet<Material>();
                    var notRemapped = new SortedSet<string>();
                    bool noMaterial = false;
                    foreach (Renderer r in asset.GetComponentsInChildren<Renderer>(true))
                        foreach (Material sm in r.sharedMaterials)
                        {
                            // A glTF primitive with no material (seen in the export's
                            // own .glb) imports with Unity's built-in Default-Material.
                            if (sm == null || sm.name == "Default-Material") noMaterial = true;
                            else if (!ours.Contains(sm)) notRemapped.Add(sm.name);
                        }
                    if (noMaterial)
                        sum.warnings.Add("model " + e.FileId + ": a mesh has no material in the export: Unity's Default-Material is left on it");
                    if (notRemapped.Count > 0)
                        sum.warnings.Add("model " + e.FileId + ": FBX materials not remapped from materials.json: " + string.Join(", ", notRemapped));

                    var inst = (GameObject)PrefabUtility.InstantiatePrefab(asset);
                    try
                    {
                        inst.name = e.FileId.ToString();
                        // 2026-10-22: per renderer (SceneSetup.StaticFlagsFor): occluder only when opaque,
                        // ContributeGI with Light Probes GI, ReflectionProbeStatic; StaticFlags with Occlusion off.
                        foreach (Transform t in inst.GetComponentsInChildren<Transform>(true))
                            SceneSetup.ApplyStatic(t.gameObject, opts);
                        RemoveUndrawn(inst, modelEntries.TryGetValue(e.Position, out var drawnEntries) ? drawnEntries : null);
                        AttachCloth(inst);
                        if (modelByIndex.TryGetValue(e.Position, out var byIdx) && e.Glb != null)
                        {
                            int fixedR = AssignByGlb(inst, P(e.Glb), byIdx);
                            if (fixedR > 0) sum.warnings.Add("model " + e.FileId + ": " + fixedR + " renderer(s) given their glb material (a name remap had another)");
                        }
                        // Task 15b: LOD0..LODn from the model's LOD objects and its "lod" stand-ins
                        // (LodGroups, ModelLods); every model culls at ModelLods.PropCull.
                        int built = LodGroups.Build(inst, e.LodLevels, e.FarMeshes, e.LodDistances,
                                                    size => ModelLods.PropCull(opts.distance), sum.warnings, "model " + e.FileId,
                                                    e.HiddenMeshes);
                        if (built > 1) sum.lodPrefabs++;
                        LowerLods.Extend(inst, root);   // 2026-10-27: a simplified level after the model's own
                        foreach (LODGroup klg in inst.GetComponentsInChildren<LODGroup>(true)) Performance.KeepNear(klg, Performance.KeepNearMetres);   // 2026-10-26
                        // 2026-10-22: the model's particle clouds as particle systems (ParticleEffects).
                        string modelFolder = e.Materials != null ? Path.GetDirectoryName(P(e.Materials)).Replace('\\', '/') : null;
                        string sidecar = modelFolder != null ? ParticleEffects.SidecarFor(modelFolder, e.FileId) : null;
                        if (sidecar != null)
                        {
                            try
                            {
                                MaterialsFile mf = MaterialsFile.Parse(File.ReadAllText(P(e.Materials)), P(e.Materials));
                                // Per model: material names repeat across models for different textures.
                                string pmat = root + "/Materials/Particles/" + e.FileId;
                                EnsureFolder(pmat);
                                sum.particleSystems += ParticleEffects.AddTo(inst, sidecar, mf, modelFolder, ctx,
                                                                             pmat, sum.warnings);
                                Performance.ParticlesInLods(inst);   // 2026-10-26: they cull with the prop
                            }
                            catch (ManifestException ex) { sum.errors.Add(ex.Message); }
                        }
                        string path = root + "/Prefabs/" + e.FileId + ".prefab";
                        bool ok;
                        GameObject saved = PrefabUtility.SaveAsPrefabAsset(inst, path, out ok);
                        if (!ok || saved == null) { sum.errors.Add(path + ": prefab not saved"); continue; }
                        prefabs[e.Position] = saved;
                        sum.prefabs++;
                    }
                    finally { Object.DestroyImmediate(inst); }
                }
            }
        }
    }
}
