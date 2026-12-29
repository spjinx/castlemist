// castlemist world export: what one Unity import built (spec D6 step 10).
//
// PlanLine() has the format of tools/world/validate_manifest.py --plan, and
// each count follows the same rule, so the two lines can be compared as text
// (CHECKLIST item 1):
//   materials        model materials built (usedByMeshes != false): one per
//                    distinct (key, dark decal, uvScroll) -- Task 15d, the
//                    shared Materials/Shared/<fileId>_<name>.mat; an entry without a key
//                    (an older export) is its own -- + one per terrain cell +
//                    one per water cell
//   prefabs          prefabs saved, one per model with status ok
//   controllers      AnimatorControllers, one per distinct (model, clip) used
//   cells            Cell_<id> objects
//   instances        prefab instances placed
//   colliders        cells that got at least one Collider_k MeshCollider
//                    (the plan's rule: cells with colliderParts > 0;
//                    colliderParts is the total of parts, logged apart)
//   terrainColliders terrain MeshColliders
//   water            Water renderers
//   lights           Directional lights (always 1: a default sun when the
//                    manifest's light is null)
//   skybox           1 when RenderSettings.skybox was set from the sky
//   foliageTrees     foliage tree prefab instances placed (world-foliage D8):
//                    records whose layer has type 3 or is 0xFFFF and whose
//                    model is ok, shown and kept (FoliagePlan; validate_manifest.py
//                    plan_foliage), not Terrain trees
//   foliagePatches   foliage patch meshes (type 1-2 records not made details)
//   terrains         Unity Terrain tiles (Terrain mode)
//   detailPrototypes detail layers set, summed over the tiles
//   detailCells      non-zero 48-unit detail cells, summed over tiles and layers
//   treeInstances    Terrain TreeInstances (bit-3 records, Terrain mode)
//   lodPrefabs       model prefabs given a LODGroup (Task 15b): models with
//                    lods.levels > 1 whose prefab was saved
//   lodTreePrefabs   foliage tree prefabs of such models (their LODGroup has the
//                    model's levels, less any its cull drops)
//   lodOverrides     prop instances of such models with instances[].lod: their own
//                    LODGroup transition heights
// Counts the dry run does not make (riggedStatic, constantClips) are not in it: CountsLine()
// gives them on their own IMPORT line, so the PLAN line stays comparable (v0.6.1).
// In Terrain mode the cells' mesh terrain is not built: terrainColliders is 0
// and materials has no terrain cell materials but one shared terrain template.
// No UnityEngine dependency.

using System.Collections.Generic;

namespace Castlemist
{
    public sealed class ImportSummary
    {
        public int materials, prefabs, controllers, cells, instances, colliders, terrainColliders, water, lights, skybox;
        /// Collider_k parts in all cells (not part of the PLAN line).
        public int colliderParts;
        /// Foliage tree instances placed (in the PLAN line).
        public int foliageTrees;
        /// The map's decals (cells[].decals).
        public int decals;
        /// Patches, Terrain tiles, detail layers and cells, Terrain trees (in the PLAN line).
        public int foliagePatches, terrains, detailPrototypes, detailCells, treeInstances;
        /// Task 15b (in the PLAN line).
        public int lodPrefabs, lodTreePrefabs, lodOverrides;
        /// Models with no clip kept rigged: skinned to a scaled joint (WorldImporter.NeedsRig); IMPORT line.
        public int riggedStatic;
        /// Clips given GW2's animated material constants (WorldImporter.WithConstants); IMPORT line.
        public int constantClips;
        /// Particle systems built in model prefabs (ParticleEffects); not in the PLAN line, which
        /// the dry run must match and which cannot count them without the sidecars.
        public int particleSystems;
        /// Ambient particle fields built (ParticleFields); not in the PLAN line.
        public int particleFields;
        /// Cloud layers built (GW2Clouds); not in the PLAN line.
        public int clouds;
        /// Texture sky cards built (GW2SkyCards); not in the PLAN line.
        public int skyCards;
        /// Stars on the live star dome (GW2Stars, the export's 3D stars option); not in the PLAN line.
        public int stars;
        /// Props made demolishable (Demolishables); not in the PLAN line.
        public int demolishables;
        /// Placed props given their GW2 sounds (GW2Sounds); not in the PLAN line.
        public int soundProps;
        /// Map lights and prop effect lights made (GW2Lights); not in the PLAN line.
        public int mapLights, modelLights;
        /// Props given a proximity door (ProximityDoors); not in the PLAN line.
        public int doors;
        /// Cell water planes on Castlemist/GW2 Water (GW2Water); not in the PLAN line.
        public int waterGW2;
        /// Foliage records not placed (not in the PLAN line): skipped because their
        /// model failed or has no prefab or mesh.
        public int foliageSkipped;
        /// The TERRAIN_CHECK line (the terrain frame check), or null when not run.
        public string terrainCheckLine;
        public bool terrainCheckOk = true;
        public List<string> warnings = new List<string>();
        public List<string> errors = new List<string>();
        /// The SHADER line (Task 15c): the Poiyomi shader the materials use, or Standard; null before step 3.
        public string shaderLine;
        /// The ENV line (SceneSetup, 2026-10-22): what fog, ambient, static flags, probes, light
        /// volumes and post-processing were set up from manifest.environment; null before it ran.
        public string envLine;
        /// The frame probe's PROBE line, or null when there was no probe.
        public string probeLine;
        public bool probeOk;
        public double seconds;
        /// The coverage report this run writes (ImportReport, exhaustive-importer WP03): one row per step.
        public readonly ImportReport report = new ImportReport();

        public string PlanLine()
        {
            return "PLAN materials=" + materials + " prefabs=" + prefabs + " controllers=" + controllers +
                   " cells=" + cells + " instances=" + instances + " colliders=" + colliders +
                   " terrainColliders=" + terrainColliders + " water=" + water + " lights=" + lights +
                   " skybox=" + skybox + " foliageTrees=" + foliageTrees + " foliagePatches=" + foliagePatches +
                   " terrains=" + terrains + " detailPrototypes=" + detailPrototypes + " detailCells=" + detailCells +
                   " treeInstances=" + treeInstances + " lodPrefabs=" + lodPrefabs + " lodTreePrefabs=" + lodTreePrefabs +
                   " lodOverrides=" + lodOverrides;
        }

        /// The importer's own counts, which validate_manifest.py --plan does not make: logged next to the
        /// PLAN line, never in it.
        public string CountsLine()
        {
            return "IMPORT riggedStatic=" + riggedStatic + " constantClips=" + constantClips;
        }
    }
}
