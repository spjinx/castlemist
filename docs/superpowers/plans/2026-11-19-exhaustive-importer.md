---
id: plan-2026-11-19-exhaustive-importer
type: plan
title: "Exhaustive importer/exporter: build plan (2026-11-19)"
topics:
  - binary-formats
status: active
---

# Exhaustive importer/exporter: build plan (2026-11-19)

Build plan for the exhaustive GW2 -> VRChat importer/exporter: 19 work packages in 7 waves. File ownership in each wave is disjoint, and every path is spelled repo-relative.

**How the plan avoids file conflicts.** WP03, the orchestration WP in wave 1, does all the pure moves that the later areas would otherwise fight over:
- `WorldImporter.cs` step bodies move into one file per step under `tools/unity/Castlemist/Editor/Steps/`. A new step registers itself with an `[ImportStep]` attribute (order, modes) read by `ImportPipeline`, so nobody edits a shared step list. After WP03, `WorldImporter.cs` is frozen except for WP19's final integration.
- `WorldManifest`, `MaterialEntry`, `ModelEntry`, `Cell` and `Instance` become partial classes that expose a touch-tracked `Raw` JObj. Each area parses its own block in its own `WorldManifest.<Area>.cs` file.
- `ImportSummary` gets one `ImportReport.Section` API. No area adds counters to it.
- `EnsurePrograms` moves into `UdonPrograms.cs`, fed by `[RequiresUdon]` attributes.
- `SceneSetup`'s occlusion and flags code, and `MapLayers`' occluder strip, move into `Occlusion.cs`.
- Light Volume Manager onboarding moves into `LightVolumeUtil.cs`.
- Transfer to the terrain project is one framework (WP06). Each area adds a contributor file under `Editor/Transfer/`.

**The ordering the user asked for.**
1. Material recipe first. WP01 builds the DXBC decoder, dataflow slicer, ShaderRecipe and the schema contract. WP02 captures the baselines in the same wave, before any behaviour change.
2. Single import and coverage report (WP03).
3. Exporter material harness and the materials-only export (WP04), Unity material phase 1 (WP05), transfer framework (WP06).
4. Exporter world data I (WP07) and Unity material phase 2 with the in-place re-export (WP08).
5. Holes, water and collision (WP09). Lights (WP10). Light volumes, cube probes, fog and the single "Bake Everything" (WP11). Occlusion (WP12).
6. Exporter world data II (WP13), then particles, doors and destructibles (WP14).
7. Interactables (WP15), audio (WP16), the rest of scene setup (WP17), and the optimise stage with foliage (WP18).
8. Re-run Syntri 3415804 and Lowland Shore 3414888, then the one whole-branch review (WP19).

**Critic conflicts and who resolves each:**
- **Name clash in materials.json:**
  - Exporter-derived shader facts are written as `shaderFacts` (WP01 defines it, WP04 writes it).
  - Routing data is written as `route` and `drawnAs` (WP08).
  - All three are erased from `key_input`, so the Unity material cache does not churn.
- **`profile_for`, `envScalar` and the provenance tiers:** WP04 only. Hand-table rows always win. Derived values apply only to Default and DefaultCutout matches, and only for fields that reach about 100% audit agreement on Read-tier rows.
- **The `shaderDiscards` meaning change:** gated on that same audit.
- **`Build.Timed` and the report schema:** WP03.
- **Deferred Udon steps:** WP03, one mechanism: `SessionState` plus `afterAssemblyReload`, limited to the scene the import created under `Assets/Castlemist_Exports`, with a hard deny on `Guildstone_Assets.unity`.
- **Map lights and `GW2Realtime.Apply`:** WP10 only, in the lights step.
- **Sun extras, `ProbesAndOcclusion` and the single bake:**
  - WP11 owns the sun extras, the probe half of `ProbesAndOcclusion` and the single "Bake Everything".
  - WP12 owns `Occlusion.Areas`, the bake settings and the before/after-bake hooks that WP11 calls.
- **`DayNight`:**
  - WP10 adds the listener and night-weight API.
  - WP17 makes the day values come from the manifest.
  - Others only call `LinkLightVolumes`.
- **`WetGrid`/`ApplyHoles`:** WP09.
- **Scatter changes:** WP07, behind default-off flags with before/after counts.
- **The MapDef read:** read once in WP13, feeding the API map id, the ambience AMSP and music.
- **Demolishable detection:** WP14.
- **On/Off props:** WP15, report-only unless research says otherwise.
- **The shader-mode stamp:** WP03.
- **"Is the head underwater":** `GW2Underwater` is the only source (WP09); audio reads it.

**Missing areas, placed:**

| Area | Placed in |
|---|---|
| `dcal` decals | WP13 export, WP17 import |
| `cube` probes | WP07 export, WP11 import |
| Collision | WP09 (prop colliders are already imported; this adds layered/animated props, reporting and transfer) |
| Foliage | WP07 scatter, WP18 wind and the grass transfer |
| Optimise stage | WP18 |
| PropBlits, the clip-choice rule, VRC descriptor/spawn/respawn, homestead layers | WP17 |
| `kRead`/chunk coverage (`lght` and `laye` are read, so the "not read" lines are false) | WP07 |
| Cloth (report the anchor-by-guess) | WP14 |
| Gadgets, env spawns | WP15, report-only |

**Corrected claims, not carried forward:**
- prp2 per-placement `flags` and `guid` need a re-export only, no game research.
- The AMAT-branch counts differ between reports because they measure different things: 420 occurrences, 178 lines in `CastlemistMaterials.cs`, 241 lines across the files.

**Hard rules written into the WPs:**
- VR: run `check_shader_stereo.py` whenever a shader is touched; particles never `allowRoll`.
- Static batching stays off; WP03 adds an assert.
- No mesh compression on `.asset` meshes.
- `ShaderMode.Castlemist` is the import default.
- Never start Bakery: no automation calls `RenderButton`, and the Bakery path stays a human button.
- Never save `Guildstone_Assets.unity`.
- Verification runs in scratch scene copies and uses the user's Scene view camera for renders.
- `E:/cm_stage` is read-only. Re-exports go to `E:/cm_stage/scratch_<date>/...`.
- The dat is opened only by castlemist tools.
- The terrain project gets no Editor scripts: WP06's closure asserts no Editor folder, `InitializeOnLoad` or `AssetPostprocessor` is copied.
- Work on a branch, not master, because the working tree has uncommitted WIP: the `shader_profiles` likeHoles fix, shader edits, `main.cpp`, and the untracked `world_splats`.

## Defaults taken for open decisions

- The working tree has uncommitted work: shader_profiles.cpp (the likeHoles fix), main.cpp, CastlemistMaterials.cs, 5 shader files, check_shader_stereo.py, and the untracked world_splats.* and terrain_swap.py. Default: branch 'exhaustive-import' from the current tree and leave the WIP for the user to commit. Nothing is committed without asking.
- Material keys: should the new 'shaderFacts', 'route' and 'drawnAs' fields change materials.json keys? Default: no. All three are left out of key_input, so Unity's material cache does not churn.
- A material matched by a derived rule: does it keep profile 'default', so the Unity Profile=="default" routes such as the rimcp rim still fire, or take the matched row's name? Default: it keeps 'default' and the derived row goes into shaderFacts.derivedProfile.
- Scatter water test: once zone scatter runs after water, about 31,116 Syntri and 2,252 Lowland Shore scatter instances change. Default: off behind --scatter-water-test, until the user has seen the before/after MapShots.
- Terrain holes: Syntri's two cut chunks (t4_12, t0_16) look like painting noise, not caves. Default: keep cutting them in GW2Porting with an UNPROVEN label, and do not carry them to Guildstone until the Ghidra rule or the user confirms them.
- Terrain-project placement: is running a generated one-shot snippet through the kitwright bridge in 2019WorldUDON-Migrated acceptable? It is never saved under Assets. Default: yes, as on 2026-11-18. The fallback is drag-in plus a listed set of hand bindings.
- Transfer layout: should the kit keep its source paths (Assets/Castlemist_Exports/<map>) or be remapped to Assets/Guildstone/<Map>Kit? Default: remap, as on 11-18, with the GUIDs kept.
- Guildstone's own Sea, haze material, sky (Beautiful Sky port) and MicroSplat terrain: the default is to keep them and re-point the GW2 water, haze and day/night values onto them through a role-override table. MicroSplat gets no point lights unless the user wants its shader patched.
- Baker for 'Bake Everything': default Unity Progressive for automation and checks. Bakery stays a human button.
- Light volumes: default is to merge to about 12 coarse tiles (1.2M voxels), plus interiors capped so the total stays at 32 or fewer. Open maps with fewer than 3 interiors fall back to walkable Detail. Hearth's Glow (102 volumes) is fixed in place only when the user asks.
- Lamps: map lights stay steady all day, and On/Off props (839 on Lowland Shore) keep their placed clip and are only reported. This holds unless research shows they follow time of day.
- Doors that GW2 places open ('Open'/'OpenCol', 31 on Lowland Shore): default is to start open and still close and reopen by proximity.
- Layered props as occluders: default keeps today's rule, so no layered prop occludes. Optionally, layers that are on by default may occlude.
- Server-spawned content (NPCs, hearts, chests, resource nodes, haunted doors, races): default is report-only, with no placeholders and no procedural scatter. Existing per-map tables become data files.
- Network at import: is fetching api.guildwars2.com (waypoints, hearts, map_rect fallback) acceptable? Default: yes, cached in Library/, with a report line when offline.
- GMMenu: should every import add it? Default: on for standalone map scenes, and off when the map is marked as a transfer source such as Syntri for Guildstone.
- Reports live in GW2Porting/CastlemistReports/<map>/ (outside Assets), not in the export folder. Default: yes.
- Terrain project's vpm-manifest declares red.sim.lightvolumes 2.1.2 while 3.0.1 is installed. It is the user's file; the plan only reports it. Should the user correct it?

## Wave 1

### WP01: Automatic material recipe: native DXBC decoder, dataflow slicer, ShaderRecipe, shaderFacts schema contract

**Goal:** Derive each material's real behaviour from the AMAT's compiled colour PS/VS and prepass shaders, and carry it on the export model. The derived facts are: texture/stipple/fade discard kinds with their source channel, diffuse alpha use (opacity/shine/holes/glow), unlit emission addends, envcr components, vertex colour and UV set per sampler, pass flags, and twin hashes. Fix the stable interfaces the harness and Unity build against.

**Depends on:** none. Re-export: False. Game-data research: False.

**Owns:**
- `include/castlemist/native/dxbc_ir.hpp`
- `include/castlemist/native/dxbc_slice.hpp`
- `include/castlemist/native/gw2model.hpp`
- `include/castlemist/extract/shader_recipe.h`
- `src/extract/shader_recipe.cpp`
- `src/extract/game_shader.cpp`
- `include/castlemist/extract/model_types.h`
- `src/extract/model_preview.cpp`
- `include/castlemist/exportgltf/shader_profiles.h`
- `docs/research/gw2-shader-facts.md`
- `tests/test_native_dxbc_ir.cpp`
- `tests/test_native_amat.cpp`
- `tests/data/amat/`
- `tests/CMakeLists.txt`
- `CMakeLists.txt`

**Steps:**
1. Header-only SM4/SM5 decoder in dxbc_ir.hpp, generalising dxbcHasDiscard (gw2model.hpp:1021), dxbcHasTextureDiscard (:1055) and dxbcAlphaIsConstant (:1124). It provides the ISGN/OSGN elements, the dcl_* declarations and an instruction list with full operands. Any unknown opcode stops decoding and goes into an 'unhandled' list; it is never skipped.
2. Rewrite classifyShader (gw2model.hpp:1172-1206) on top of the decoder, keeping the old scanners as a reference. The new decoder must agree with them exactly, with zero disagreements.
3. Slicer in dxbc_slice.hpp: per-component SSA, with if/else/loop taken as the union of branches and the loop flagged. Leaves are Tex(slot,ch), CB(uniform name via the bgfx table), In(semantic) and Lit. Sinks are o0.rgb/a, each discard, and the VS outputs. Lighting leaves come from kEngineGlobalUniforms (game_shader.cpp:93-110) plus isShLightingUniform. An addend with unknown leaves is marked 'unclassified', never 'emission'.
4. Idiom matchers for the alpha curves: add_sat(a,a)-0.5 clip, sat(2a-1) shine, sat(2a) opacity, lerp by a. Discard kinds: texture with threshold, stipple (t12/StippleDensity), fade (fxclr/AlphaRef).
5. Add the ShaderRecipe struct and build_shader_recipe(...). Call it at the end of extract_game_material (game_shader.cpp, before out.ok at :280). Cache it in a mutex-guarded map keyed by the FNV-64 of the PS+VS blobs plus the constant-name set. Keep legacyTextureDiscard. Do not change the meaning of shaderDiscards yet: that switch is gated on the WP04 audit.
6. Add shared_ptr<const ShaderRecipe> recipe and passFlags to ModelMaterialCPU (model_types.h), copied at model_preview.cpp:388-397.
7. Twin hashes on the recipe: psHash, the raw-blob FNV used by amat-census (main.cpp:1041-1049), so it joins existing census output; and psNormHash, with temps renumbered, cb operands as (uniform, component), t#/s# as texture roles and v# as semantics.
8. Fix the contract in shader_profiles.h, declarations only: ProfileSource {Read, Alias, Signature}; ProfileRow; ProfileMatch {p, how: ById/ByTrait/DefaultCutout/Default}; FieldDiff with Agree/DerivedSuperset/Conflict/NotDerivable; DerivedProfile derive_profile(const AmatSet&, const ModelMaterialCPU&) with per-field evidence and known flags. WP04 implements them.
9. Write docs/research/gw2-shader-facts.md: the materials.json 'shaderFacts' v1 schema, i.e. the area-1 schema renamed from 'recipe'. It includes source, psHash/psNormHash/vsHash, effect flags (depth, cull unknown), lighting, inputs, samplers with per-channel uses, alpha, discard[], emission[], unhandled[] and confidence. It also declares 'route' and 'drawnAs' as reserved for WP08, and states that none of the three enter key_input.
10. Fixtures: copy ps_N.dxbc/.bgfxsh from the cached dumps in E:/cm_stage/amat (19 folders) for 19910, 69623, 53858, 13822, 2449347, 54122 and 1261260 into tests/data/amat. Where a needed AMAT is missing, regenerate it with `gw2dat_cli amat --out-dir`, run as a castlemist tool. Add synthetic D3DCompile snippets in a target that already links d3dcompiler (tests/CMakeLists.txt:359): clip+shine, stipple-after-sample (must not be a texture discard), vertex COLOR, TEXCOORD1 with TexTransform1, an unlit glow addend, envcr .x only, and a premultiplied output.

**Verification:** Headless:
- ctest passes the synthetic snippet tests and the fixture tests.
- Decoder parity over the census .bgfxsh folders (cmd_amat_census output): hasDiscard, writesNormalEncode and alphaIsConstant equal the old scanners, with 0 disagreements, as in the earlier 999- and 2198-shader validations.
- Spot checks against the research notes:
  - 561567/13843: clip plus sat(2a-1) shine.
  - 13822/54632/57634: shine with no texture discard.
  - 57224: premultiplied output.
  - 3576632/3576633/3121869: envcr components 'x'.
  - 3398800 and the dead-fir cards: texture discard on the diffuse alpha.
  - 46230 and 1465535: report psIndex -1 as not derivable.
- No dat reads occur in the tests.

**Risks:** SM5 has a wide opcode surface (gather4, sample_c, switch, indexable temps). Anything unknown must surface as 'unhandled'. The lit/unlit addend split depends on recognising every lighting leaf; anything unclassified stays unclassified. Memory cost is small because the recipe is shared per shader hash.

### WP02: Baselines before any behaviour change: golden material dump, manifest coverage predictor, census fixtures

**Goal:** Freeze today's behaviour so every later WP can diff against it: every built material property, the manifest keys the importer reads, and the expected counts per system on Lowland Shore and Syntri.

**Depends on:** none. Re-export: False. Game-data research: False.

**Owns:**
- `tools/unity/Castlemist/Editor/MaterialGolden.cs`
- `tools/unity/Castlemist/Editor/ManifestConsumers.json`
- `tools/world/validate_manifest.py`
- `tools/world/test_validate_manifest.py`
- `tools/world/census_baseline.py`
- `tools/world/fixtures/`

**Steps:**
1. Add MaterialGolden.Dump, an Editor batch method. It parses every models/*/materials.json of E:/cm_stage/map_3414888_LowlandShore and map_3415804_JanthirSyntri (read-only) and builds each material with BuildModelMaterial/BuildParticleMaterial into Temp/ with ShaderMode.Castlemist. It writes every float, vector, colour, texture role and renderQueue to scratchpad JSON. It creates no scene and saves no scene. Run it before WP03, WP05 or WP08 change any material code.
2. Add ManifestConsumers.json, mapping the raw-reader paths to their consumers: clouds, skyCards, skyDistance, skyHaze, skyLightIntensity, night and particleFields. It also lists the provenance-only paths that are intentionally unread (frame.*, settings.*.source/status, frameProbe.expect, light.sun.blenderDirection).
3. Add a --coverage mode to validate_manifest.py. It reports unread paths, exporter-default AMATs from materials.json, warning buckets, UNPROVEN settings, and a COVERAGE-manifest line. Add tests in test_validate_manifest.py on a synthetic manifest.
4. census_baseline.py writes fixtures/<map>.json with these counts:
- clip signatures × placements.
- door, demolish and destroy placements.
- map lights: unique positive after twins, subtractive, zero, layered, flicker curves, and those at sentinel z=999999.
- holes: map-hole tiles versus padding.
- water props per AMAT.
- particle sidecars with drawable emitters.
- sound models.
- blit instances.
- profile counts.

**Verification:** Expected fixture values:

| Measure | Lowland Shore 3414888 | Syntri 3415804 |
|---|---|---|
| Materials | 4834 | 1355 |
| AMATs | 330 | 159 |
| 'default' materials (AMATs) | 519 (98) | 132 (51) |
| Map lights | 1048: 552 negative, 48 zero, 314 unique positive, 8 layered, 304 flickering positive | 326: 254 unique positive, 2 at z=999999 |
| Door / demolish placements | 133 / 73 | 20 / 25 |
| Drawable particle models | 122 (845011 is distortion-only) | 42 |
| Sound models | 31 | 4 |
| Blit instances | 5419 | 11480 |
| Map-hole tiles | 0 | 517 + 536 |

The golden dump yields one JSON per map. A second run is byte-identical, which proves it is deterministic.

**Risks:** The golden dump needs the GW2Porting editor: batch mode cannot open a project that is already open. Run it through the open editor into Temp only, without touching the user's scene or Scene view. The counts are taken from the 11-17/11-18 exports, so a later re-export shifts them; record the export fingerprint with them.

### WP03: Single-import orchestration, step registry, coverage report core, shader-mode stamp, deferred Udon resume

**Goal:** One import (plus Refresh and Complete-In-Place) that runs every registered step. Each step reports ran / zero / skipped(reason) / deferred / failed, and the run writes CastlemistReports/<map>/<mode>_<time>.json/.md with a diff against the previous run. All shared code is moved apart so later WPs never collide in one file.

**Depends on:** none. Re-export: False. Game-data research: False.

**Owns:**
- `tools/unity/Castlemist/Editor/WorldImporter.cs`
- `tools/unity/Castlemist/Editor/ImportSummary.cs`
- `tools/unity/Castlemist/Editor/ImportReport.cs`
- `tools/unity/Castlemist/Editor/ImportPipeline.cs`
- `tools/unity/Castlemist/Editor/SceneContext.cs`
- `tools/unity/Castlemist/Editor/UdonPrograms.cs`
- `tools/unity/Castlemist/Editor/SceneComplete.cs`
- `tools/unity/Castlemist/Editor/WorldManifest.cs`
- `tools/unity/Castlemist/Editor/BatchEntry.cs`
- `tools/unity/Castlemist/Editor/FoliagePlan.cs`
- `tools/unity/Castlemist/Editor/PoiyomiMaterials.cs`
- `tools/unity/Castlemist/Editor/Demolishables.cs`
- `tools/unity/Castlemist/Editor/SceneSetup.cs`
- `tools/unity/Castlemist/Editor/MapLayers.cs`
- `tools/unity/Castlemist/Editor/Occlusion.cs`
- `tools/unity/Castlemist/Editor/LightVolumeUtil.cs`
- `tools/unity/Castlemist/Editor/Steps/`

**Steps:**
1. ImportPipeline.cs runs the steps. Each step is declared as [ImportStep(name, order, modes: Import|Layer|Refresh|RefreshModels|RefreshMaterials|Complete, core: bool)] and found through TypeCache.
- Every step runs inside try/catch. Core steps rethrow: fbxSettings, materials, modelImport, prefabs, scene.
- An optional skipReason lets a step report itself as skipped.
- Warning/error index ranges and counter deltas are attributed to the step's row.
- A step that runs and builds nothing gets status 'zero', which distinguishes it from 'never ran'.
- The step list in Import/ImportLayer/RefreshOpenScene/RefreshModels comes from the registry: no hand-copied lists in WorldImporter.cs.
2. Extract Build step bodies from WorldImporter.cs into one file each under Steps/:
- StepPrefabs: particles via ParticleEffects.AddTo, AttachCloth.
- StepScene: cells, Collider_k/PropCollider_k, instances and ClipOverrides at WorldImporter.cs:390-410.
- StepInstances: RefreshInstances.
- One file each for Terrain, Sky (SkyAndLight), Environment, Demolish, Water, Doors, Sounds, Lights, DayNight, Layers, Waypoints, StaticSkinned, PropColours.
The extraction is behaviour-identical, and Build stops being a nested sealed class: it becomes an internal context type the step files can use.
3. Make WorldManifest, MaterialEntry, ModelEntry, Cell, Instance and MapLight partial. Expose a touch-tracked Raw JObj: every accessor records its normalised path, and the manual Raw.TryGetValue sites at WorldManifest.cs:576-586, 755, 758, 855 and 910 are marked as touched. Parse the manifest once and share the raw MiniJson with the Environment, Clouds and DayNight readers, instead of the 3 extra parses of the 25 MB file. Add m.Counts, m.Settings and the parse of shaderFacts/psHash/drawnAs/route on MaterialEntry, following the schema in docs/research/gw2-shader-facts.md (WP01).
4. ImportReport.cs holds SystemRow, MaterialCoverage, ManifestCoverage, ToolRow and Diff, plus an ImportReport.Section(name) API that areas add rows to. The writer is called from a finally block in every entry point.
- It writes into <ProjectRoot>/CastlemistReports/<mapFileId>/ (outside Assets), with a COVERAGE line in the PLAN style.
- It buckets exporter warnings by prefix.
- It marks Poiyomi-only warnings when the mode is Castlemist.
- It lists unread manifest paths, using ManifestConsumers.json from WP02.
- It lists the StandaloneTools registry as not-in-pipeline.
- Its diff is gated on the mode family and the export fingerprint.
- ImportReport.MergeTool lets menu tools mark themselves as built.
- ImportSummary.PlanLine stays byte-identical.
5. UdonPrograms.cs: move EnsurePrograms out of Demolishables.cs (:353-391) and leave a forwarding stub. The program list is built from [RequiresUdon("GW2Xxx")] attributes on step classes, plus the existing 43 names plus GW2ClickTeleport. It returns made/ready/missing. EnsurePrograms is called first thing in Import.
6. SceneComplete.cs, the single deferred-Udon mechanism. A SessionState key 'castlemist.completePending' holds the scene path. On afterAssemblyReload plus delayCall, it re-runs only the deferred steps and saves. It acts only on a scene that is open, lives under Assets/Castlemist_Exports/, and was created by this import. It never acts on Guildstone_Assets.unity, which is hard-denied by name.
- 'Castlemist/Complete Scene In Place' runs the registry in Complete mode: steps detect what is already present and add only what is missing.
7. Shader mode:
- Persist opts.shader in EditorPrefs with default Castlemist.
- Stamp the mode used on the map root as a hidden child 'GW2 Import Settings'.
- Refresh paths read the stamp. When there is no stamp, they decide by majority of non-particle materials (replacing the Any() at WorldImporter.cs:269-275, 326-328 and 362-364).
- PoiyomiMaterials.MaterialContext.Create resolves ParticleShader in every mode (PoiyomiMaterials.cs:103-131), so particles are always built.
- Add the MaterialContext.Amats and Unmapped dictionaries for route accounting.
- Relax BatchEntry.CheckShader to accept the particle shader on ParticleSystemRenderers.
8. Pure moves to remove contention, with no behaviour change:
- SceneSetup.Flags/StaticFlagsFor/Occlusion (SceneSetup.cs:117-135, 382-435) and the MapLayers occluder strip (MapLayers.cs:83-93) move into Occlusion.cs. It also gets stubs PrepareBake() (no-op) and AfterBake() (StaticOcclusionCulling.GenerateInBackground).
- The LightVolumeManager onboarding (SceneSetup.cs:690-705) moves into LightVolumeUtil.EnsureManager().
- Remove the dead BatchingStatic clear and add an assert that no object gets BatchingStatic. Fix the WorldImporter.cs:58 comment.
9. Add SceneContext {Root, M, MapRoot, EnvRoot, UnityScale, Report, Opts} with FromOpenScene(). It replaces scene.path lookups for steps that must run before the first save.
10. BatchEntry: add -castlemistReport and print the report path. ImportOptions (FoliagePlan.cs) gains toggles for the later steps (zones, sunExtras, underwater, shadowDistance, gmMenu, lightsMode, transferTarget), all defaulting on except gmMenu, which follows the user decision.

**Verification:** Without the user, in GW2Porting, on scratch copies of the export folders placed under Assets/Castlemist_Exports/_verify_*:
1. Import Lowland Shore and Syntri with ShaderMode.Castlemist.
   - CastlemistReports/<id>/latest.json and latest.md exist.
   - The COVERAGE line is in the log, and the PLAN line is byte-identical to before.
   - The material golden diff (WP02) is empty.
   - Syntri particles are built for 42 of 42 drawable models. Lowland Shore: 121 of 122, with 845011 reported as distortion-only.
2. Run again with the Poiyomi mode. Particles are still built.
3. Rename one model FBX in the scratch copy. The report is still written, that step is 'failed' and the later steps are present.
4. Run RefreshOpenScene. The diff shows environment/probe/terrain as not-run-in-this-mode, not as regressions.
5. Delete the Castlemist program assets in a scratch project and import. The steps show as 'deferred' and then complete after the reload.
6. The unread-path list in the report text-matches validate_manifest.py --coverage.
7. Static batching assert: no object has BatchingStatic.
The user's Guildstone_Assets.unity is never opened or saved.

**Risks:** This is a large, mechanical refactor of WorldImporter.cs. The golden diff and identical PLAN lines are the guard. Catching exceptions lets non-core steps continue on partial state, so each must null-check. Reload hooks fire only when the editor has focus, so the report must say 'pending' clearly.

## Wave 2

### WP04: Exporter material harness: provenance tiers, profile_match, diff_profiles, derive_profile, audit CLIs, shaderFacts in materials.json, --materials-only, gated use for default AMATs

**Goal:** Prove the derivation against the hand table, then apply derived facts only where the table falls to default. Every material carries a shaderFacts block. A materials-only side export makes re-applying materials cheap.

**Depends on:** WP01. Re-export: True. Game-data research: True.

**Owns:**
- `include/castlemist/exportgltf/shader_profiles.h`
- `src/exportgltf/shader_profiles.cpp`
- `src/exportgltf/shader_profiles_census_r6.inc`
- `src/exportgltf/vrchat_maps.cpp`
- `src/exportgltf/material_export.cpp`
- `src/exportgltf/vrchat_export.cpp`
- `src/exportgltf/world_folder.cpp`
- `include/castlemist/exportgltf/world_folder.h`
- `tools/gw2dat_cli/main.cpp`
- `tests/test_exportgltf_vrchat.cpp`
- `tools/world/profile_audit_report.py`
- `tools/world/castlemist-world.schema.json`

**Steps:**
1. Start from the working tree, where shader_profiles.cpp and main.cpp carry uncommitted WIP.
- Tag Entry rows with ProfileSource and refAmat, derived from the helper each row goes through: like/likeHoles/census_r4/the r2 loop/the r6 .inc give Alias, r8 gives Signature, and everything else gives Read.
- Implement profile_table_rows(), and profile_match() with profile_for wrapping it.
2. Implement derive_profile: the projection from ShaderRecipe to ShaderProfile, with evidence per field.
- Implement diff_profiles with a guard test listing every ShaderProfile field.
- name and supported are scored separately.
3. CLI commands, all run as castlemist tools:
- amat-recipe --file-id N [--token T] [--asm], where --asm loads d3dcompiler_47.dll D3DDisassemble at runtime and is for humans only.
- amat-recipe-audit over profile_table_rows.
- profile-audit --map-dir/--ids/--table, emitting JSONL rows {model, material, amat, token, tokenMatched, psIndex, how, source, refAmat, fields[]}.
Also add tools/world/profile_audit_report.py, which writes per-field agreement by tier and by triangles, a Conflict list and the derived profiles of the default AMATs.
4. Write materials.json 'shaderFacts' (schema from WP01), psHash and passFlags in vrchat_export.cpp:519-563.
- Erase 'shaderFacts', 'route' and 'drawnAs' in key_input (:298-306), so material keys stay the same.
- Write a per-export rollup into export.log and manifest 'materialFacts': counts by source, and the default AMATs with their unhandled lists.
5. Twin tier: build a lazily-filled psNormHash → tabled-AMAT index over all candidate colour shaders of the tabled AMATs, cached per run in the export folder.
- On an id miss, profile_match returns the twin row with how=Twin.
- Measure the hit rate on both maps before relying on it.
6. Gated use, only after the audit gate passes, which requires 0 Read-tier conflicts per field. Each enabled field is logged as a warning with source 'shaderFacts'.
- classify_default_alpha (vrchat_maps.cpp:287-313) takes diffuseAlpha from the facts.
- clips and cutoutRole come from the discard kind 'texture' on its real role.
- envScalar (:159-160) becomes 'envcr components == x' when facts exist, with the three ids kept as a fallback for exports without facts. This single rule replaces area 2's metalmask rule.
- Emission comes from classified unlit addends.
- Hand rows always win. Rule matches keep the profile name 'default' and record derivedProfile in shaderFacts.
- Switch shaderDiscards to the dataflow texture-discard only once the audit agrees.
7. Add --materials-only. WorldFolderOptions.materialsOnly writes models/*/materials.json, textures/ and textures/gen/, and a reduced manifest (models[].fileId/materials/materialKeys/darkDecalMaterials/uvScroll plus sharedMaterials). It skips cells, terrain, foliage, sky, sounds, water, lights, glb and FBX. Settings that change material output are read from the target's manifest settings. It asserts that the material count per model matches the target.
8. Update castlemist-world.schema.json with the new fields.

**Verification:** Headless:
1. ctest: the comparator tests and the field-list guard pass.
2. Run profile-audit --map-dir on both stage folders (read-only).
   - Counts: 4834/1355 materials and 330/159 AMATs.
   - The id/trait/default split is near 227/5/98 on Lowland Shore and 105/3/51 on Syntri.
   - The cross-check of materials.json profile against profile_match holds, or the report names the stale rows. The 28 Syntri rows changed on 11-18 are expected to match the current table.
   - Seed check: the 11-18 likeHoles AMATs (930313, 931317, 2602180, 2599733, 3374291, 2602183, 3376102, 2577380, 2602184, 2581993) derive clip=true.
   - Read-tier conflicts must be 0 for every field that is switched on.
3. Run world-export --materials-only of Syntri into E:/cm_stage/scratch_<date>/syntri_mat. All 864 materials.json must deep-equal the live GW2Porting folder, ignoring the new keys. Every material key is unchanged.
4. Run a full re-export of both maps into scratch.
   - Non-default materials are identical apart from shaderFacts.
   - The default-material changes are listed.
   - The source counts are reported.

**Risks:** The twin hit rate is UNPROVEN: the mount survey found 2 of 147. A wrong rule match changes materials that look acceptable today, so the per-field gate and the 'default' name are kept. Loading about 900 tabled AMATs per run takes unknown time, which is why it is cached. Runtime-loading the d3dcompiler DLL keeps exportgltf CPU-only.

### WP05: Unity materials phase 1: id gates to data rules, route recorder, per-material coverage rows

**Goal:** Replace the add-on id gates whose data is already in materials.json. Record which route built each material and which constants and roles it left unread, so the report lists the true unknown AMATs.

**Depends on:** WP02, WP03. Re-export: False. Game-data research: True.

**Owns:**
- `tools/unity/Castlemist/Editor/CastlemistMaterials.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensus.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensusR2.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensusR3.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensusR4.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensusR5.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensusR6.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensusR7.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensusR8.cs`
- `tools/unity/Castlemist/Editor/MaterialRouteAudit.cs`

**Steps:**
1. Start from the working-tree CastlemistMaterials.cs, which has 108 uncommitted lines. Read the whole of BuildGW2 (CastlemistMaterials.cs:732-860) and CensusProfileOverride to find the real generic fall-through.
2. Add a route tag in every BuildGW2, BuildParticleMaterial and BuildDistort branch: parallax, census-*, interior, burn, ramp-glow, fire, distort, glass, river, amat-special, profile:<name> and generic. Write it to ctx.Amats (added by WP03). The recorder only records and must not change any output.
3. Track reads: MaterialEntry.UsedConsts and UsedRoles are recorded by Const/Map/ExtraOf/ExtraNth/CubeOf/R4DyeRows. At the end of each build, report the unread gw2 keys, extras/cubemap/layerConstant roles and maps.* roles. Constants the exporter has already consumed (speccp, envcr through specularTint/reflectionTint) count as used. Report through ImportReport.Section('materials').
4. Add one Rim(e) add-on after Surface for every lit profile with rimcp. It uses the metalmask form when extras or layerConstants has metalmask. It replaces LitCoreRim (:1041-1063), the LabyrinthFx generic rim (:1371-1379; LabyrinthFx keeps its name), R6Rim (R6.cs:99,162) and Interior's copy (:1008-1013). A small deny list covers the UNPROVEN envptrb/ssscol bodies (53786, 17485, 24666, 106586) until they are read.
5. Add one ModTint(e) rule for modxcol and fademod. It deletes R6ModxcolTint, CensusR5Modxcol, CensusR5FadeMod, CensusR3FadeModNoModx and 53349, keeping a deny list for consumers such as ModxCut (:2519).
6. Decal in extras: when maps.decal is absent but extras have decal (plus mask or decalb), run the 3398800 path (:1108-1129). This covers 74575 and 24474.
7. MaterialRouteAudit.cs: a batch ledger per map of AMAT → routes fired. It never ships to the terrain project.

**Verification:** Run MaterialGolden.Dump and diff against the WP02 baseline.
- The route recorder alone must give zero diffs.
- The rule steps may diff only on the listed beneficiaries:
  - 3124730 gains _RimShineFade/_RimUseMask.
  - Non-default rimcp materials (75080, 22905) gain _UseRim.
  - 74575 and 24474 gain _UseInterior mode 4.
  - 3576632 stays rim-less.
  - Any other diff fails the step.
- The report's 'default-only with unread data' list for Lowland Shore plus Syntri (46 AMATs / 296 materials unreferenced today) must appear with their unread names.
- 55669 and 3135427 are routed, not unknown.
- Visual check of 3576633 props, the Syntri bloodstone rocks and the Lowland Shore windows, only if a diff is intended, through SceneView.lastActiveSceneView without toggling the user's objects.

**Risks:** rimcp may mean a different rim term in unread shaders; the deny list covers that. This touches 241 id-gate lines, so the edits must stay mechanical. Renaming nothing user-visible (LabyrinthFx stays).

### WP06: Terrain-project transfer framework (MapTransfer) with contributor interface; props, merged meshes and colliders as the first contributor

**Goal:** One way to carry a GW2Porting map into C:/UnityProjects/2019WorldUDON-Migrated with no Castlemist Editor scripts installed there. The pieces are: an inventory, a target profile, an automatic keep test, nested prefabs, GUID closure, a copier with a manifest, a bridge-run placement snippet, verification, and a transfer report. It replaces xfer2.cs, xextra.cs, deps.cs, kit_copy3.py, place.cs and kit_sync.py.

**Depends on:** WP03. Re-export: False. Game-data research: False.

**Owns:**
- `tools/unity/Castlemist/Editor/MapTransfer.cs`
- `tools/unity/Castlemist/Editor/Transfer/ITransferContributor.cs`
- `tools/unity/Castlemist/Editor/Transfer/PropsTransfer.cs`
- `tools/unity/Castlemist/Editor/TransferTargets/guildstone.json`
- `tools/unity/Castlemist/Editor/TransferTemplates/place_template.cs.txt`
- `tools/unity/verify_transfer.py`

**Steps:**
1. The ITransferContributor interface has Inventory(), Build(TransferContext) and Bindings(), with TransferItem rules Carry, CarryRebind, CarryNeedsBake, Drop and NotApplicable. Later areas add contributors: water and holes (WP09), lights (WP10), lighting (WP11), occlusion (WP12), destructibles and particles (WP14), interactables (WP15), audio (WP16), scene look (WP17) and foliage (WP18).
2. guildstone.json holds:
- the target project, scene, kit folder and root name;
- the placement (-39.35,0,0) plus yaw;
- the ground: syntri_full_height.png R16 4096, 3072 m, origin -80, height 520, 4×4 'Terrain x_z' tiles, sea Y 0;
- target object names: Directional Light, Main Camera, Guildstone Sea, gw2_haze.mat;
- the texture caps for each kind.
ReadTargetLayers parses the target's TagManager.asset (read-only), and ReadTargetGuids scans its .meta files.
3. TargetGround sampler and Keep(renderer): 3×3 footprint samples, with at least 7 of 9 needed within tolerance. The test runs on members before LayoutMerge.MergeOne re-merges, on a duplicate and never on the user's open scene. keep_mask.png is written for audit.
4. PropsTransfer carries Props, GW2 Merged and Colliders (Collider_k MeshColliders). Collider triangles that coincide with GW2 terrain are dropped by the raycast idea in SmallBuild.DropCellColliders. Each cell becomes a nested prefab under 'GW2_<id> Transfer/Cells'.
5. Closure by GUID with AssetDatabase.GetDependencies, including .cs files. Paths are copied as follows:
- Export folder: copied to the kit folder with GUIDs kept.
- Shaders: copied when their sha1 differs, which catches the GW2 Water.shader drift; never Shaders/Locked.
- Runtime .cs: copied with its program .asset, Castlemist.Runtime.asmdef and UdonSharp asset.
- Packages: checked, not copied.
- Assert: no path under Editor/, and no InitializeOnLoad or AssetPostprocessor, may be copied.
- MonoBehaviours are stripped only when their script GUID will not exist in the target, which replaces keepT.
6. Copier, run from GW2Porting with System.IO:
- backs up replaced files to <target>/GuildstoneBackup/<date>;
- re-copies only changed files, by sha1;
- writes texture .meta overrides with SmallBuild's caps per kind, never capping LUTs, CLUTs, WaterDepth or masks;
- writes transfer_manifest.json into E:/cm_stage/transfer/<map>_<target>/;
- warns before a Runtime script copy, which triggers an UdonSharp reload.
7. The placement snippet template is filled from scene_bindings.json and run once through kitwright execute_code in the target. It is never saved under Assets. It removes the previous root, instantiates the root prefab, applies the contributors' bindings and prints counts. It never deletes assets.
8. verify_transfer.py checks every copied guid against the target's .meta set. MapTransfer.SelfTest counts missing scripts, null references on Castlemist behaviours, error shaders and unnamed layers. A TransferReport (json/txt) goes next to the package and into ImportReport.

**Verification:** Build the Syntri package with guildstone.json from the GW2Porting Syntri scene; the scene is not modified, and the build runs on a duplicate.
- SelfTest reports 0 missing scripts and 0 error shaders.
- Every kept cell that had Colliders has at least 1 MeshCollider.
- The kept-prop count is close to the 11-18 baseline: 14,575 before the mask and 14,464 after. The report gives the difference.
- verify_transfer.py reports 0 unresolved GUIDs and flags the GW2 Water.shader drift.
- The placement snippet runs against a COPY of Guildstone.unity, never the live scene, and its post-check counts equal the package counts.
- Raycasts down at kept prop positions hit prop colliders.
- No file under the terrain project's Assets/**/Editor is added.
- Repeat with a Lowland Shore building subset with yaw, to prove nothing is Syntri-specific.

**Risks:** The heightmap PNG may differ from the baked MicroVerse TerrainData; offer a bridge dump of GetHeights to .r16. Nested-prefab UdonBehaviour program references are UNPROVEN for variants. Copying while the target editor is open triggers a long import. Never edit the target scene YAML while it is open.

## Wave 3

### WP07: Exporter world data I: holes diagnostics, scatter fixes behind flags, water data, light fields, chunk coverage, prp2 flags/guid, cube chunk

**Goal:** Export the remaining map data needed by holes, water, lights, light probes and occlusion. Fix the false 'not read' lines.

**Depends on:** WP01, WP04. Re-export: True. Game-data research: True.

**Owns:**
- `include/castlemist/native/gw2model.hpp`
- `include/castlemist/world/world_scene.h`
- `include/castlemist/world/load_world.h`
- `src/world/load_world.cpp`
- `src/world/terrain.cpp`
- `include/castlemist/world/terrain.h`
- `src/world/zone_scatter.cpp`
- `src/exportgltf/world_unity_terrain.cpp`
- `include/castlemist/exportgltf/world_unity_terrain.h`
- `src/exportgltf/world_export.cpp`
- `src/exportgltf/world_manifest.cpp`
- `src/exportgltf/world_cell.cpp`
- `src/exportgltf/world_folder.cpp`
- `src/exportgltf/sky_export.cpp`
- `tools/gw2dat_cli/main.cpp`
- `docs/research/gw2-terrain-to-unity.md`
- `tests/test_world_chunks.cpp`

**Steps:**
1. Chunk coverage:
- Add lght and laye to kRead (load_world.cpp:193); they are already parsed at :295-300.
- Add a manifest 'chunks' block {fourcc, version, status read|counted|unread, ownerWP}.
2. Holes:
- load_terrain stats: chunkFlags histogram, tile-code histogram, hole chunks and hole tiles.
- Warn when gridOk or the size check fails (terrain.cpp:146), instead of staying silent.
- Write manifest terrain.holes {rule 'UNPROVEN', chunks, tiles, histogram}.
- Per tile, write mapHoles and <tile>_maphole.png, which holds map holes only, without padding.
- Fix the stale comment at world_unity_terrain.h:13-14.
- Ghidra (%USERPROFILE%/gw2re, headless): find the chunkFlags or surface-flag reader. Document it in gw2-terrain-to-unity.md; only then mark the rule READ.
3. terrain_is_hole(), next to terrain_height_at.
- write_terrain_chunk in the legacy glb path (world_export.cpp:~96) skips hole quads.
- zone_scatter drops placements in holes only behind --scatter-skip-holes, which defaults off. The drops are counted and reported either way.
4. Water:
- Behind --scatter-water-test (default off), move section('water') above section('zones') (load_world.cpp:287-292).
- Read havk waterVolumes by field name: guid, name, flags, verticalRange, vertices.
- Keep the rive properties raw.
- water_json gains rivers, volumes and shore, all marked UNPROVEN.
5. Lights: write the spot upDirection. Read and count portal/volume light records. Log the colour byte order as UNPROVEN.
6. prp2: write instance 'flags' when non-zero, and 'guid' (world_manifest.cpp:906-931). They are already parsed (world_scene.h:89-94), so this needs a re-export only.
7. cube v4: add parseMapCubeMaps (PackMapCubeMapSampleV4 position, day/night default/script/hi-res files, envID, plus params). Export each cube's faces through the sky_export cube writer into environment/cubemaps/, plus manifest environment.cubemaps[].
8. Unit tests use hand-built chunk bytes, with no dat.

**Verification:** Re-export both maps into E:/cm_stage/scratch_<date>/ with the flags off.
- export.log has no 'chunk lght/laye not read' lines.
- terrain.holes:
  - Syntri: chunks (4,14) and (3,17), 517 + 536 tiles.
  - Lowland Shore: 0.
- water.volumes has 16 per map, and water.rivers has 7 per map.
- Python checks:
  - A pass with the maphole PNG and .r16 finds that the map holes equal the hole PNG minus the padding.
  - Each surface centroid is tested against the volume polygons and their verticalRange (8 Lowland Shore surfaces, 2 on Syntri). Agreement is the evidence that volumes are swim zones.
- environment.cubemaps count and files are present.
- Instance flags and guid are present.
- Apart from the new keys, the manifest diffs equal the old one.
- A second export with --scatter-water-test gives the before/after scatter counts (Syntri 1,169,107 today), plus a MapShot of a shoreline cell for the user decision.

**Risks:** The waterVolumes and cube struct fields rely on gw2_packfile.json templates. The hole rule may stay UNPROVEN if Ghidra does not find the reader. Scatter behaviour changes only behind the flags.

### WP08: Unity materials phase 2: shaderFacts-driven default path, psHash twin collapse, route table, water AMATs, in-place material re-export

**Goal:** Unknown AMATs on new maps build from shader facts rather than a generic guess. Hand-listed twins collapse automatically. Materials-only re-exports apply in place without breaking the manifest or prefabs.

**Depends on:** WP04, WP05. Re-export: True. Game-data research: True.

**Owns:**
- `tools/unity/Castlemist/Editor/CastlemistMaterials.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensus.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensusR2.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensusR3.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensusR4.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensusR5.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensusR6.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensusR7.cs`
- `tools/unity/Castlemist/Editor/CastlemistCensusR8.cs`
- `tools/unity/Castlemist/Editor/MaterialReexport.cs`
- `tools/unity/Castlemist/Editor/BatchEntry.cs`
- `tools/unity/Castlemist/Shaders/GW2 Distort.shader`
- `tools/unity/Castlemist/Shaders/GW2.shader`
- `tools/unity/Castlemist/Shaders/GW2Core.cginc`
- `src/exportgltf/shader_profiles.cpp`
- `src/exportgltf/vrchat_export.cpp`
- `src/exportgltf/material_routes.cpp`
- `data/amat_routes.json`

**Steps:**
1. Default path: when the profile is 'default' and shaderFacts is present, drive the existing über-shader floats from the facts.
- _AlphaTest/cutoff from discard kind 'texture'.
- Shine versus opacity from alpha.diffuseAlpha.
- _UseEmission from classified unlit addends.
- _UseVertexColor from inputs.vertexColor.
- UV sets per sampler.
No new shader switches are needed.
2. Exporter writes 'drawnAs' when psHash equals the psHash of an AMAT in the routing tables (material_routes.cpp, cached per run). Unity sets e.Amat := e.DrawnAs before routing. This replaces CensusR2Prepare (R2.cs:80) and R6As (R6.cs:275). Every R2Alias row is checked to map to an equal psHash; any mismatch stays an explicit row.
3. 'route' block from data/amat_routes.json, keyed by psHash with an AMAT fallback: shader, route, floats, textures, constBindings, animMap and flags. Add a generic ApplyRecipe in Unity. Migrate the pure-data dictionaries first: CensusVdMode, the FxMode tables, the families, SoftFadeLiteral, VegGrass/Tree and so on. Ternaries and switch blocks come later. A C# branch is deleted only when its golden diff is empty.
4. Water AMATs:
- In shader_profiles.cpp, add 3135427 → 'river-water' and 2298448/595536/500479 → 'water-refract'. Keep the slot order for untagged materials.
- Check that no rimcp 'default' route is lost.
- Decompile the 54122 and 74575 PS in the FxLab workflow and port them. Until then, report them as 'water material not ported' (54122: 54 Lowland Shore instances; 74575: 25).
5. MaterialReexport.ApplyMaterialReexport(liveRoot, sideRoot, ShaderMode.Castlemist):
- deep-compares old and new, then backs up to CastlemistBackup/<map>_matreexport_<date>;
- copies the changed materials.json and the textures/gen files they need;
- merges manifest materialKeys, darkDecalMaterials, uvScroll and sharedMaterials;
- detects stem splits and merges, sending those models to RefreshModels and the rest to RefreshMaterialsIn (always Castlemist);
- finds renderers about to lose stems, including merged cells and the transfer prefabs;
- runs CheckMaterials, writes reexport_<date>.json, and mirrors to the stage copy only on the user decision.
Add a dry-run mode.
6. Run check_shader_stereo.py on every touched shader.

**Verification:** Golden diff:
- Zero diffs for re-keyed AMATs (alias → psHash, table → route).
- For the default AMATs, intended diffs only, listed for review.
- The report's importerUnrouted list shrinks from 98/51 exporter-default AMATs.

Dry run of ApplyMaterialReexport on the live Syntri folder against the 11-18 side export: it names the 28 stale materialKeys and the stale sharedMaterials. A real apply then runs on a scratch copy: CheckMaterials passes, no renderer has a missing material, and .mat GUIDs are stable for in-place stems.

The stereo check passes. A visual check of 3135427 and 2298448 water uses the user's Scene view camera.

**Risks:** A wrong default-path decision changes materials that look acceptable today, so it is gated on the WP04 audit fields. About 1,400 ids and 380 switch cases make migration long, so this WP does the tables only and the rest is incremental. Merged-cell and transfer prefab material references are UNPROVEN to follow stem changes.

## Wave 4

### WP09: Holes, water and collision in the import, plus their transfer contributor

**Goal:** Holes, water surfaces and volumes, water-prop tagging and collision become reported import steps in every mode. Holes and water reach Guildstone through the transfer framework.

**Depends on:** WP03, WP06, WP07. Re-export: False. Game-data research: False.

**Owns:**
- `tools/unity/Castlemist/Editor/TerrainBuilder.cs`
- `tools/unity/Castlemist/Editor/GW2Water.cs`
- `tools/unity/Castlemist/Editor/Underwater.cs`
- `tools/unity/Castlemist/Runtime/GW2Underwater.cs`
- `tools/unity/Castlemist/Shaders/GW2 Water.shader`
- `tools/unity/Castlemist/Editor/Steps/StepTerrain.cs`
- `tools/unity/Castlemist/Editor/Steps/StepWater.cs`
- `tools/unity/Castlemist/Editor/Steps/StepScene.cs`
- `tools/unity/Castlemist/Editor/WorldManifest.Terrain.cs`
- `tools/unity/Castlemist/Editor/WorldManifest.Water.cs`
- `tools/unity/Castlemist/Editor/Transfer/WaterHolesTransfer.cs`

**Steps:**
1. Change ApplyHoles to (root, m, report).
- Clear tiles that have no PNG.
- Report size mismatches.
- Count padding cells and map-hole cells separately.
- Factor out HoleMosaic.
- A step runs in Import/Refresh/Complete whenever Terrain tiles exist. In Mesh mode, it checks each cell Terrain mesh's triangle count against (quads - holes) × 2.
Report the mode and the UNPROVEN rule.
2. Split GW2Water into BuildMaterial, Sea and Surfaces.
- Surfaces run even with no sea plane or bake.
- They use GW2_WaterSurface.mat with their own small depth bake.
- WetGrid takes a Func<x,z,ground>, used both for the source scene and for the transfer.
- Report each surface as drawn or dropped, with reasons.
3. Water volumes (WorldManifest.Water.cs) become trigger prisms. GW2Underwater is the ONE 'head underwater' source: sea plane or any volume, exposed for audio to read. Call Underwater from the step, not the menu. If the volumes' verticalRange does not match the surfaces, keep them as gizmos only.
4. Tag water props by profile or AMAT (river-water, water-refract, 56168, 54122, 74575) and count them per kind. The flow comes from the meshes and UV scroll; nothing is generated from rive centrelines.
5. Collision step:
- Count cells with colliders, and parts against the manifest.
- Report prop colliders attached or orphaned, and doorway cuts done or skipped (over MaxDoorSize 12 m).
- Move PropCollider_k under its prop for every animated or layered prop, not only demolishables, so layer toggles also hide collision. Check MapLayers' behaviour first; this is UNPROVEN.
- Report the foliage.colliders linkage (1088 entries on Lowland Shore).
6. WaterHolesTransfer:
- GW2_Water/Surface materials and their textures.
- Surfaces rebuilt against TargetGround.
- Water props carried with PropsTransfer.
- Per-target-tile holes_<tile>.png, resampled and ANDed with the keep test, applied in the placement snippet with SetHoles.
- Syntri holes are carried only when the user decides to.
7. Run check_shader_stereo.py on GW2 Water.shader.

**Verification:** Import the WP07 scratch exports in a scratch scene.
- Water report:
  - plane z 0.
  - Surfaces drawn 8/8 on Lowland Shore and 2/2 on Syntri.
  - Water props per kind match the WP02 fixture: 2298448 is 112/138, 3135427 is 3/16, and so on.
  - '54122: 54 / 74575: 25 not ported' until WP08 ports them.
- A raycast from each surface centroid hits the surface 0 to a few metres above the Terrain.
- With _UdonGW2NoDepth=1, the pool shows its own depth, not the sea's.
- The holes report lists 1053 Syntri map-hole cells and 0 on Lowland Shore.
- Mesh-mode raycasts over the Syntri hole rects pass through the terrain collider.
- A TerrainData.GetHoles comparison in a scratch UnityTerrain scene matches the PNGs.
- Transfer to a COPY of Guildstone: GetHoles shows holes only at X -663..-585, Z -234..-156 and X -741..-663, Z -468..-390, and only if the user has decided to carry them.
- No Editor files reach the target.
- The stereo check passes.

**Risks:** WetGrid needs the terrain first; the registry order puts terrain before water. Whether MicroVerse bakes or MicroSplat honour holes is UNPROVEN, so re-apply after a bake. Moving prop colliders may break door cuts; run the doors check.

### WP10: Map lights that work without a bake: point Light Volumes by default, flicker, layer-light fix, DayNight listener API, light report and transfer

**Goal:** Every import ends with lit map lights (PointLightVolumeInstance plus a streamer) and no bake. Refreshing does not destroy them. Flicker data is used. Layered lights group correctly.

**Depends on:** WP03, WP06, WP07. Re-export: False. Game-data research: True.

**Owns:**
- `tools/unity/Castlemist/Editor/GW2Lights.cs`
- `tools/unity/Castlemist/Editor/MapLayers.cs`
- `tools/unity/Castlemist/Editor/GW2Realtime.cs`
- `tools/unity/Castlemist/Editor/DayNight.cs`
- `tools/unity/Castlemist/Runtime/GW2DayNight.cs`
- `tools/unity/Castlemist/Runtime/GW2LightFlicker.cs`
- `tools/unity/Castlemist/Runtime/GW2Streamer.cs`
- `tools/unity/Castlemist/Editor/Steps/StepLights.cs`
- `tools/unity/Castlemist/Editor/WorldManifest.Lights.cs`
- `tools/unity/Castlemist/Editor/Transfer/LightsTransfer.cs`

**Steps:**
1. Tag each light with its manifest index. GW2Lights.Names(m) replays the TwinKey logic exactly; MapLayers.GroupMapLights uses it, which fixes the 8 misplaced Lowland Shore layer lights.
2. Parse curve, colorBytes, portal/volume counts and upDirection in WorldManifest.Lights.cs. MapLights:
- skips out-of-bounds lights (the far distance is padding);
- counts zero, subtractive and twin lights;
- reports portal/volume records as not handled.
ModelLights uses the sidecar 'pos' when there is no bone, and keeps near/far.
3. GW2Realtime.Apply(scopeRoot, envRoot, exportRoot, m, report):
- converts only the map and homestead layer roots;
- reads near/far by index;
- calls LightVolumeUtil.EnsureManager (WP03);
- updates in place by index on refresh, so streamer items never dangle.
ImportOptions.lights is Auto, PointVolumes or Baked. Auto gives PointVolumes when the types are compiled; the Light component stays disabled with BakeType Baked so an optional bake still works. UnityRealtime is never chosen automatically. Budget 64, using an intensity × falloff priority.
4. GW2Realtime.Apply is invoked only from StepLights, which runs after the layers step. ImportLayer re-runs it scene-wide.
5. GW2LightFlicker, a Runtime U# script, is attached to lights whose curve type is not 1 or whose noise is above 0: 304 on Lowland Shore, 0 on Syntri.
- It updates only active lights, staggered at 15-30 Hz.
- The curve mapping is UNPROVEN and must be judged against footage.
- It is idle when the Performance tab's Point Lights switch is off.
- It is declared with [RequiresUdon].
6. Add a GW2DayNight runtime listener API: a listeners array plus _OnDayNight(weight) events. DayNight.Setup collects the listeners. No lamp night factor unless research shows lamps follow time of day.
7. Receiver check: report the shaders within light reach that cannot sample point light volumes (Poiyomi UNPROVEN, Standard, MicroSplat, GW2 Water, particles).
8. LightsTransfer carries the converted lights with their PLV proxies, the streamer (origin rewritten through the placement transform), GW2LightFlicker and the LUT .exr files. If the package editor in the target does not rebuild CustomTextures unattended, offer parametric falloff (no LUT).

**Verification:** Python fixtures:
- Lowland Shore: 314 unique positive, 8 layered, 304 flickering, 1 portal light.
- Syntri: 254 positive minus 2 out of bounds = 252, 0 flickering.

After a scripted import in a scratch scene, the scene YAML contains:
- PointLightVolumeInstance GUID 064ede0c... = expected count (+7 model lights on Lowland Shore);
- a LightVolumeManager GUID a4c164fb...;
- one GW2Streamer GUID 28b47c7c...;
- converted Lights with m_Enabled 0.

The report lists subtractive 552, zero 48, twins 182, out of bounds 0 and portal 1 for Lowland Shore, and out of bounds 2 for Syntri. Syntri's streamer grid is about 60×60 or smaller, not 239×820, and its busiest cell holds at most 20 lights.

Layer children equal the manifest's 8 layered lights, matched by position. Two refreshes on a copy of the Hearth's Glow scene keep at least 133 PLVs with no null streamer items. Night render at GW2DayNight weight 0 shows the light pools with no bake. The play-mode bench measures flicker cost (kw_playcam.json).

**Risks:** UdonSharp must compile first; the WP03 deferral covers that. Flicker semantics are unknown. Syntri's 240 flag-8 spots may over-light. SetIntensity may cost more than expected. Hand-tuned Hearth's Glow lights are kept by in-place matching.

### WP11: Light Volumes, GW2 cube probes, fog and the single 'Bake Everything' (no Bakery automation)

**Goal:** Fold the hand lighting chain into one lightingPass step: volume roles, a 32-cap budget planner, GW2's authored cubemaps as reflection probes (no bake), fog tiles, sun extras and the manager settings. Add one bake button whose after-bake chain completes itself.

**Depends on:** WP03, WP06, WP07. Re-export: False. Game-data research: True.

**Owns:**
- `tools/unity/Castlemist/Editor/ImmersiveLighting.cs`
- `tools/unity/Castlemist/Editor/SceneSetup.cs`
- `tools/unity/Castlemist/Editor/SunGlow.cs`
- `tools/unity/Castlemist/Editor/SmallBuild.cs`
- `tools/unity/Castlemist/Editor/BuildSize.cs`
- `tools/unity/Castlemist/Editor/LightingPass.cs`
- `tools/unity/Castlemist/Editor/LightVolumeUtil.cs`
- `tools/unity/Castlemist/Editor/Steps/StepEnvironment.cs`
- `tools/unity/Castlemist/Editor/WorldManifest.Cubemaps.cs`
- `tools/unity/Castlemist/Editor/Transfer/LightingTransfer.cs`

**Steps:**
1. VolumeRole enum and RoleOf(); all filters use it.
- MergeCoarse never destroys Interior or HomeInterior volumes.
- GrowCoarse is made idempotent with a stored original size.
- FitReflectionProbes finds its parent through EnvRoot().
2. PlanVolumes(opts), applied in this order:
1. Trim.
2. Merge to coarseTiles (12) when there are more cells.
3. Grow 1.1 XZ.
4. Interior boxes capped at 32 minus coarse, merging neighbours when the union adds under 30% volume, otherwise dropping the smallest with a report line.
5. Walkable Detail fallback when there are fewer than 3 interiors.
This replaces the three budgets with ImportOptions fields. The Quest preset uses 300k voxels with no interiors.
3. Cube probes: build Custom ReflectionProbes at the WP07 environment.cubemaps samples using GW2's day cubemaps, with no bake. Box size comes from envVolume or nearest-neighbour spacing. Night swap goes through a GW2DayNight listener; if Udon cannot swap customBakedTexture (UNPROVEN), use two probes with intensity weights. Probes from volumes or cells (Fit, at opts.reflectionResolution) stay as the fallback for maps with no cube chunk.
4. LightingPass.Run, registered as a step after 'lights' and before 'dayNight'. It runs, in order:
1. DoubleSidedGI, HideHelpers, SkinnedProbesOnly.
2. PlanVolumes.
3. The probe half of ProbesAndOcclusion; areas go to Occlusion.Areas.
4. Light probes when the chosen baker is Bakery.
5. GlowLights only in Baked lights mode.
6. Sun extras, owned here: SplitSun, SoftShade 0.7, SunGlow (made context-aware, keeping the old material path when it exists).
7. Cube or fit probes.
8. Fog tile geometry with needsRetune.
9. BakingMode set through LightVolumeUtil.
Each sub-step reports a line and never throws out of the import.
5. SceneSetup splits Apply into idempotent Ensure* parts: EnsureEnvRoot (no destroy), Haze, Ambient, Reflections (only if no probe exists), LightVolumes, and Post with its marker. The stale zone warning at :210-211 is removed. StaticFlagsFor already lives in Occlusion.cs (WP03).
6. 'Castlemist/Bake Everything' is defined once, in SceneSetup.
- It saves the scene, links the reference camera, calls Occlusion.PrepareBake() and runs the Unity bake.
- It polls until the atlas and Texture0 exist, with a timeout.
- It then bakes the reflection probes as Custom .exr, retunes auto fog, downscales, sorts, refreshes the manager, calls DayNight.LinkLightVolumes and Occlusion.AfterBake(), and writes <scene>_lighting_report.txt.
- The Bakery path stays the existing human button routed through the same after-chain. No automation ever calls ftRenderLightmap.RenderButton.
- It refuses to run on Guildstone_Assets.unity.
7. Package version guard: check red.sim.lightvolumes is 3.0.x and list any internal entry points that failed to resolve in the report.
8. LightingTransfer carries volume placements, probes with .exr, fog tiles and their material, marked CarryNeedsBake for a re-bake in the target. Copying an atlas is offered only when the geometry is identical.

**Verification:** Import both maps into scratch scenes.
- LightVolumeInstance count is 32 or fewer (from 108 on Syntri and 217 on Lowland Shore), with roles reported.
- No Interior volume is destroyed.
- Probe count equals the cube samples, or the planned volumes when there is no cube chunk.
- At least 1 fog tile.
- GW2DayNight.lightVolumes length equals the volume count.
- The registry is sorted, and the package version reads 3.0.1.

Run the pass twice: the transforms are identical (idempotent).

Dry-run RoleOf on GW2_3399578 and GW2_2499169: 44 Cell + 58 Interior, and 13 Cell + 17 Detail.

Bake Everything with the Unity baker on a scratch copy only, optional for time:
- the atlas exists;
- probes are Custom .exr;
- the fog _LightIntensity is retuned;
- occlusion data exists.
Bakery is never started. Seams are checked with the user's Scene view camera.

**Risks:** Merged tiles lose per-cell height fitting. Interior merges can cross floors. Udon probe swapping is UNPROVEN. The interior raycast grid on large maps is slow. Bakery in batch mode is not attempted.

### WP12: Occlusion: flag rule, walkable areas, bake settings, merge-flag fixes, resync after every pass

**Goal:** Occlusion is set up automatically and kept consistent after every pass that moves or merges geometry: correct occluder/occludee flags, areas around walkable regions, spawn and waypoints, the bake settings, and a report.

**Depends on:** WP03, WP06. Re-export: False. Game-data research: False.

**Owns:**
- `tools/unity/Castlemist/Editor/Occlusion.cs`
- `tools/unity/Castlemist/Editor/LayoutMerge.cs`
- `tools/unity/Castlemist/Editor/Buildings.cs`
- `tools/unity/Castlemist/Editor/LowerLods.cs`
- `tools/unity/Castlemist/Editor/Town.cs`
- `tools/unity/Castlemist/Editor/CellProxies.cs`
- `tools/unity/Castlemist/Editor/AreaSwitches.cs`
- `tools/unity/Castlemist/Editor/HomesteadLayers.cs`
- `tools/unity/Castlemist/Editor/Steps/StepOcclusion.cs`
- `tools/unity/Castlemist/Editor/Transfer/OcclusionTransfer.cs`

**Steps:**
1. Occlusion.FlagsFor applies the queue rule whatever the toggle: Occludee always, Occluder only when MaxQueue is below 2450, plus an optional occluder size threshold. It returns a reason code. It fixes the occlusion-off path, which today makes every renderer an occluder (Lowland Shore: 21,312 overrides at value 18).
2. Resync(scene): re-flags all map, homestead and terrain roots. Layered props lose occluder status by the decided rule (default: as today). HomesteadLayers.NotOccluders is also applied.
3. Areas(envRoot): walkable boxes from ImmersiveLighting.WalkableBoxes (read-only call), plus boxes around spawn, each waypoint and each zone, merged and capped. The fallback map-wide box is clipped to the water plane and the collider tops, not the terrain asset.
4. Settings: smallestOccluder 5 (up to 10 on maps over 2 km), smallestHole 0.25 and backfaceThreshold 100. These are UNPROVEN and tuned on bake time and umbraDataSize. Fill PrepareBake (resync, settings, areas if missing) and AfterBake (wait for !isRunning, save only the scene that is open and not Guildstone_Assets.unity, log umbraDataSize).
5. Merge flags: LayoutMerge applies ApplyStatic per merged part (LayoutMerge.cs:272/304), or optionally splits clusters by occluder class. Buildings.cs:89 gets the same fix. LowerLods' generated LODs become occludee-only. LayoutMerge, Buildings, Town, CellProxies and AreaSwitches call Resync at their end.
6. StepOcclusion runs last before the final save in Import, Refresh and Complete.
7. OcclusionTransfer carries the flags with the prefabs and a 'GW2 Occlusion Areas' prefab in the target frame. Bake settings appear in the transfer report for the user to enter, or are set by the placement snippet through StaticOcclusionCulling in the target editor. Terrain tiles drop 'Everything' in favour of Occluder | Occludee | ContributeGI, so BatchingStatic stays off.

**Verification:** Add a BatchEntry CheckOcclusion line, printed via the report section. It fails if:
- any renderer with MaxQueue of 2450 or more is an occluder;
- any object has BatchingStatic;
- any cutout material under 'GW2 Merged' is an occluder;
- there are 0 areas while colliders exist;
- spawn or a waypoint lies outside every area;
- the settings differ from the chosen values.

Compute() runs synchronously in a scratch copy and logs size and time. The YAML then has m_OcclusionCullingData set and more than 1 OcclusionArea on both maps. A culling check at spawn and 3 waypoints shows fewer renderers drawn, and no visible renderer is culled (direct ray test). A Refresh run twice produces the same OCCLUSION line.

**Risks:** Umbra's behaviour when the camera leaves every area is UNPROVEN; vertical margins and a coarse box alongside help. Splitting clusters by occluder class adds draw calls. Saving after a background job must not overwrite edits made meanwhile, so check isDirty.

## Wave 5

### WP13: Exporter world data II: MapDef (one read), msn, area, audi and audio settings, music playlists, map-level sounds, dcal decals, env spawn lists

**Goal:** Export everything interactables, audio and decals need, from one MapDef read and the unread map chunks. One re-export then feeds waves 6-7.

**Depends on:** WP07. Re-export: True. Game-data research: True.

**Owns:**
- `include/castlemist/native/gw2model.hpp`
- `include/castlemist/world/world_scene.h`
- `include/castlemist/world/load_world.h`
- `src/world/load_world.cpp`
- `src/exportgltf/world_manifest.cpp`
- `src/exportgltf/world_folder.cpp`
- `src/exportgltf/world_cell.cpp`
- `src/exportgltf/sound_export.cpp`
- `include/castlemist/exportgltf/sound_export.h`
- `include/castlemist/format/content_map.h`
- `src/format/content_map.cpp`
- `tools/gw2dat_cli/main.cpp`
- `tests/test_world_audio.cpp`
- `docs/research/gw2-map-audio.md`

**Steps:**
1. One MapDef read: load the cntc type-45 objects, either through the content map extended to keep field ids or through the index DB, which needs --cmap. Each type-45 object referencing the map file gives manifest map.apiMapIds[] and its field 56/64 ambience AMSPs. If MapDef names the map only by a string (UNPROVEN), warn and accept --api-map-id. The map ids still come from the user, per the memory rule.
2. msn v2: write interestPoints [{map, unity, forward, description}]. area v4: write areas [{token, type, floor, flags, polygon, volume, portals}].
3. audi v8 → manifest.audio: ambient day/night × surface/underwater, regions with shapes and scripts, and deps. An empty chunk falls back to the MapDef fields.
4. Port sound-folder from the particle-browser worktree. write_script_sounds writes audio/<script>/ for every map-level AMSP, following scriptRef[].
5. Add parseAudioSettings (AudioSettingsDataV31: distanceScale, musicPlaylist[]) with a --audio-settings override (184774 since the 11-10 patch). Resolve the map's playlist from musicCue, then the playlist tokens in the map's own scripts, then day/night name pairs, otherwise warn. Export the music files to music/<playlist>/.
6. dcal v10: parseMapDecals. Decal meshes come from the stored vertices and indices, falling back to an extents box. They go into the cell FBX as 'Decal_<id>' nodes with materials through the normal materials.json path. Write manifest cells[].decals {id, propIds, projection, flags, anim*}.
7. env spawn lists, optional: manifest environment.spawns {modelFile, animSequence, ranges, zone}. surf is optional and report-only. Record which chunks were read in the 'chunks' block.
8. Unit tests use synthetic audi chunks and AMSP settings, with no dat.

**Verification:** Re-export both maps into scratch.
- map.apiMapIds is non-empty, or there is an explicit warning plus the CLI value.
- interestPoints and areas are present with their counts logged.
- audio:
  - The 'chunk audi v8 not read' warning is gone.
  - The ambient slots are filled, or the contentObject fallback is recorded.
  - music[] has files on disk, or the warning 'music: no playlist found'.
  - Every audio/<script>/*.json listed exists, and its files have size above 0.
- Labyrinth 2499169 regression: the data path reproduces Ambience.cs (888745, 2666519 underwater) and Music.cs (madkingmaze 77539, 274721...).
- dcal decal counts are logged.
- The chunk coverage block marks dcal, msn, area and audi as read.

**Risks:** MapDef→file linkage, region semantics, playlist resolution and decal projection modes are all UNPROVEN. It needs the content map or index DB at export time. The audio settings AMSP id moves with patches.

### WP14: Particles, doors and destructibles: in-place particle rebuild, demolish idle clip and ambient emitters, wider detection, door start state, permissions, refresh safety, cloth report

**Goal:** Particles survive any shader switch or refresh. Destructibles and doors behave as placed. Nothing is silently skipped.

**Depends on:** WP03, WP06, WP12. Re-export: False. Game-data research: True.

**Owns:**
- `tools/unity/Castlemist/Editor/ParticleEffects.cs`
- `tools/unity/Castlemist/Editor/ProximityDoors.cs`
- `tools/unity/Castlemist/Editor/Demolishables.cs`
- `tools/unity/Castlemist/Runtime/GW2ProximityDoor.cs`
- `tools/unity/Castlemist/Runtime/GW2Demolishable.cs`
- `tools/unity/Castlemist/Editor/Steps/StepPrefabs.cs`
- `tools/unity/Castlemist/Editor/Steps/StepInstances.cs`
- `tools/unity/Castlemist/Editor/Steps/StepDemolish.cs`
- `tools/unity/Castlemist/Editor/Steps/StepDoors.cs`
- `tools/unity/Castlemist/Editor/Steps/StepParticles.cs`
- `tools/unity/Castlemist/Editor/Performance.cs`
- `tools/unity/Castlemist/Editor/CellProxies.cs`
- `tools/unity/Castlemist/Editor/GW2MenuLook.cs`
- `tools/unity/Castlemist/Editor/Transfer/DestructiblesTransfer.cs`

**Steps:**
1. StepParticles / 'Rebuild Particles (in place)':
- Load each prefab, then update the existing 'GW2 FX' systems by name rather than destroying them, so fileIDs survive.
- Run ParticlesInLods, cull Pause and NoRoll (allowRoll false), then save.
- Re-Fit placements, then re-run demolish and doors.
It runs on shader-mode change and in Refresh.
2. Demolish:
- One controller per (model, placement clip), with Idle = the placement clip ('On', 'psdefault') or zeropose.
- RepairVisibility takes the idle name.
- Emitters visible in idle stay ambient; only emitters hidden in idle become dust with onDemand. This needs a Fit predicate overload.
- Widen detection with aliases 'destroy'/'destroyed' and staged 'breakone..three': on Syntri, 3378923 x62, 2202416 x50 and 1634752 x13, plus 3378587 x9 on Lowland Shore.
- NoDemolishMaps still applies.
3. RefreshModels and RefreshInstances skip the controller and Fit for demolishable and door placements and re-run their setup. These steps declare the RefreshModels mode in their attribute.
4. Doors:
- Pass the placement clip in.
- Open/OpenCol gets a startOpen field on GW2ProximityDoor (Runtime; the terrain project copy follows through the closure).
- Lowercase 'close' maps to Close.
- Unknown clips are reported.
5. GW2MenuLook adds Demolishables.Rewire(permissions) after it creates the GMMenu. It is also called from the import's menu step.
6. Particle post-passes (ParticlesNear 40 m and cull Pause) run in the import. When 'GW2 Proxies' exists, CellProxies relinks its switcher lists to the current particle objects.
7. The report lists:
- particle models expected, built and skipped, with reasons (distortion-only, no shader, missing bone);
- streaks, effectWinds and obstacles not imported, with model ids;
- demolishables and doors set or skipped;
- cloth meshes attached by a guessed bone (AttachCloth, now in StepPrefabs).
8. DestructiblesTransfer carries prefabs with GW2 FX, Materials/Particles, the Door/Demolish controllers, the visibility anims and the cut collider meshes. Runtime scripts go through the closure.

**Verification:** Scratch imports:
- Poiyomi mode still gives 42/42 Syntri and 121/122 Lowland Shore models with 'GW2 FX'.
- RefreshMaterialsIn to Castlemist plus a rebuild keeps those counts, with no null dust and no stale switcher entries.
- GW2Demolishable: 73 on Lowland Shore and 25 on Syntri, plus the newly detected destroy placements, minus the report's skips. All their controllers end in '_Demolish'.
- None of the 24 Lowland Shore and 12 Syntri clip-placed demolishables loops dust after RefreshModels.
- 'GW2 Door Trigger': 133 on Lowland Shore and 20 on Syntri. The 31 Open/OpenCol doors start open.
- import_report lists 845011 as distortion-only, and Syntri's 3 streak models and 4 obstacle models.
- RefreshOpenScene run twice gives the same component counts.

**Risks:** Updating systems in place is needed because a destroy-and-recreate fileID survival is UNPROVEN. Splitting dust from ambient emitters relies on reading the clip visibility; verify on 1018797, 3378963 and 713896. Wider demolish detection may be unwanted for Guildstone (user decision via NoDemolishMaps).

## Wave 6

### WP15: Interactables: clip-signature classifier, chests, click-teleports, races, data-file content tables, waypoints from MapDef, report-only server content

**Goal:** Detect every interactable kind from map data during the import. Set up the ones the data supports, and list everything else with a reason.

**Depends on:** WP13, WP14, WP06. Re-export: False. Game-data research: True.

**Owns:**
- `tools/unity/Castlemist/Editor/Interactables.cs`
- `tools/unity/Castlemist/Editor/Chests.cs`
- `tools/unity/Castlemist/Editor/ClickTeleports.cs`
- `tools/unity/Castlemist/Editor/RaceCourses.cs`
- `tools/unity/Castlemist/Editor/Dialogues.cs`
- `tools/unity/Castlemist/Editor/DialoguesBoatmaster.cs`
- `tools/unity/Castlemist/Editor/DialoguesBanter.cs`
- `tools/unity/Castlemist/Editor/HauntedDoors.cs`
- `tools/unity/Castlemist/Editor/Pumpkins.cs`
- `tools/unity/Castlemist/Editor/GatherNodes.cs`
- `tools/unity/Castlemist/Editor/FloatingPlatforms.cs`
- `tools/unity/Castlemist/Editor/MapMarkers.cs`
- `tools/unity/Castlemist/Editor/WikiMaps.cs`
- `tools/unity/Castlemist/Editor/Waypoints.cs`
- `tools/unity/Castlemist/Editor/Steps/StepInteractables.cs`
- `tools/unity/Castlemist/Editor/Steps/StepWaypoints.cs`
- `tools/unity/Castlemist/Editor/WorldManifest.Content.cs`
- `tools/unity/Castlemist/Runtime/GW2ClickTeleport.cs`
- `tools/unity/Castlemist/Runtime/GW2Chest.cs`
- `tools/unity/Castlemist/Editor/Transfer/InteractablesTransfer.cs`

**Steps:**
1. Interactables.Classify(model clips): case-insensitive with numeric suffixes stripped. Kinds: Door and Demolish (already set by WP14), Chest (open without close, or an 'open' sound), Seat ('chaira'), AmbientLoop (spin), and Stateful (on/off, empty/half/full, active/recharge, launch/reload), which is report-only. Size caps and a per-model override table apply.
2. Chests.Setup builds the Open trigger controller, the 'open' sound and Interact, generalised from the Mad realm build for model 499306. ClickTeleports.Setup is called for each waypoint shrine and vista. GW2ClickTeleport gets [RequiresUdon]. RaceCourses stays data-driven.
3. Waypoints use manifest map.apiMapIds first (WP13), then the ApiMapIds table, then a map_rect match against manifest map.bounds via the cached API. Hearts, hero points and sectors from the API are report-only by default. WikiMaps entries come from the API's map_rect/continent_rect.
4. Move the per-map tables (Dialogues, HauntedDoors, Pumpkins, FloatingPlatforms, GatherNodes constants) into Castlemist/Content/<mapId>.json. They run when the file exists, and otherwise give a 'server-spawned: no content table' row. GatherNodes does no procedural scatter on maps without a table. DialoguesBanter takes its paths from the manifest rather than hard-coded map_2499169 paths.
5. Report-only rows:
- interestPoints and areas by description and type;
- On/Off props (839 on Lowland Shore), unless research shows they are night lamps, in which case wire the GW2DayNight listener;
- gadget traversal props (updrafts, jump pads, mushrooms) from a known-model table;
- env spawn groups;
- banter and voice, which are map-specific (scrambled banks).
6. InteractablesTransfer carries the built objects with their controllers, sounds and program assets. Every Runtime script they need goes through the closure.

**Verification:** Batch import of the WP13 scratch exports.
- The per-kind counts and the unclassified list equal the WP02 clip census, so every placement is either set up or listed:
  - Lowland Shore: doors 123+18, chaira 24, on/off 839.
  - Syntri: destroy 62+50+9, staged break 13, doors 20.
- The GW2ClickTeleport program asset exists, and every GW2Chest and GW2ClickTeleport has a backing UdonBehaviour.
- Waypoints are placed on both maps with no 'no API map id' warning.
- Labyrinth 2499169 regression through the table files: 8 Mad Spirits, the doors, 28 pumpkins, 10 nodes and 1 platform, with counts equal to the current scene.
- The transfer package has no Editor paths.

**Risks:** Misclassification is held back by report-first defaults. MapDef linkage, the meaning of the msn and area data, and 'chaira' as a seat are UNPROVEN. Server content cannot be derived.

### WP16: Audio: data-driven ambience and music, day/night and underwater beds, audio regions, prop-sound fixes, audio transfer

**Goal:** Prop sounds, map ambience, music and regions are built from manifest.audio during the import, with no per-map tables and no hand extraction.

**Depends on:** WP13, WP09, WP10, WP06. Re-export: False. Game-data research: True.

**Owns:**
- `tools/unity/Castlemist/Editor/Music.cs`
- `tools/unity/Castlemist/Editor/Ambience.cs`
- `tools/unity/Castlemist/Editor/GW2Sounds.cs`
- `tools/unity/Castlemist/Editor/Steps/StepSounds.cs`
- `tools/unity/Castlemist/Editor/Steps/StepAudio.cs`
- `tools/unity/Castlemist/Runtime/GW2Ambience.cs`
- `tools/unity/Castlemist/Runtime/GW2AudioRegion.cs`
- `tools/unity/Castlemist/Runtime/GW2MusicPlayer.cs`
- `tools/unity/Castlemist/Runtime/GW2SoundPlayer.cs`
- `tools/unity/Castlemist/Editor/WorldManifest.Audio.cs`
- `tools/unity/Castlemist/Editor/Transfer/AudioTransfer.cs`

**Steps:**
1. Parse manifest.audio. StepAudio runs after water and dayNight and builds GW2 Ambience and GW2 Music from the data. The Maps/Scripts dictionaries stay only as overrides for old exports. Import settings: Streaming/Vorbis for music, Decompress-on-load for short clips.
2. GW2Ambience gets four beds (day/night × surface/underwater), switched by the GW2DayNight listener (WP10) and by GW2Underwater, which is the single underwater source (WP09). Pools and volumes count as water.
3. GW2AudioRegion (Runtime): a prism or sphere with fadeBand. On enter it fades in by priority and lowers the exterior bed to exteriorVolume. The semantics are UNPROVEN and reported as defaults.
4. GW2MusicPlayer gets a settings field, so volume works without rebuilding the GMMenu, and switches day/night playlists.
5. Prop sounds:
- Build.Sounds searches the whole map root, not just Cell_*/Props.
- No early return on the first failure.
- Skipped instances are listed.
- 'handlers' is parsed.
- Untriggered loops start only on unanimated props or 'autoambience' handlers; this is UNPROVEN and flagged.
- distanceScale is read from the manifest.
6. The report lists props with and without sounds, sound caps, beds, regions, music and how it was resolved, plus not-handled items: surf footsteps, banter/voice and MusicCondition.
7. AudioTransfer carries a 'GW2 Audio' prefab with its clips, and GW2Ambience and GW2AudioRegion through the closure. The volume links are serialised before export.

**Verification:** Batch import of the WP13 scratch exports.
- GW2SoundPlayer count equals the instances of sound models (31 and 4 models), with skips listed.
- 519415 has 'drone' in startSounds.
- GW2AudioRegion count equals the manifest regions.
- GW2MusicPlayer.clips is longer than 0, or the report says 'not found'.
- A ClientSim play-mode check: entering a region or going below water fades the beds. The GW2DayNight hour swaps the beds.
- Labyrinth regression: the generated fields equal the hand-built GW2Ambience and GW2MusicPlayer.
- After transfer, a COPY of Guildstone has the GW2 Ambience/Music AudioSources and only the Runtime scripts.

**Risks:** Region and playlist semantics are UNPROVEN. Untriggered loops may add noise; the user judges against footage. Cross-project UdonSharp GUIDs are handled by the closure.

### WP17: Scene setup remainder: sky bake, idempotent sun/env, zones (haze and night too), DayNight from the manifest, GMMenu, descriptor/spawn/respawn, PropBlits, clip choice, decals, homestead layers, scene-look transfer

**Goal:** Every scene-level tool done by hand for Syntri → Guildstone runs in the import, or in Complete-In-Place, idempotently.

**Depends on:** WP11, WP12, WP14, WP15, WP16. Re-export: False. Game-data research: True.

**Owns:**
- `tools/unity/Castlemist/Editor/SceneSetup.cs`
- `tools/unity/Castlemist/Editor/DayNight.cs`
- `tools/unity/Castlemist/Runtime/GW2DayNight.cs`
- `tools/unity/Castlemist/Runtime/GW2ZoneHaze.cs`
- `tools/unity/Castlemist/Editor/Steps/StepSky.cs`
- `tools/unity/Castlemist/Editor/Steps/StepEnvironment.cs`
- `tools/unity/Castlemist/Editor/Steps/StepDayNight.cs`
- `tools/unity/Castlemist/Editor/Steps/StepLayers.cs`
- `tools/unity/Castlemist/Editor/Steps/StepScene.cs`
- `tools/unity/Castlemist/Editor/Steps/StepSceneExtras.cs`
- `tools/unity/Castlemist/Editor/SceneComplete.cs`
- `tools/unity/Castlemist/Editor/GW2MenuLook.cs`
- `tools/unity/Castlemist/Editor/ShadowDistance.cs`
- `tools/unity/Castlemist/Editor/PropBlits.cs`
- `tools/unity/Castlemist/Editor/HomesteadLayers.cs`
- `tools/unity/Castlemist/Editor/AreaSwitches.cs`
- `tools/unity/Castlemist/Editor/Transfer/SceneLookTransfer.cs`

**Steps:**
1. StepSky:
- Bake the equirect from the cube faces when equirect is null. This is Lowland Shore's case: it has only sky/day/skybox faces today.
- A missing equirect becomes a 'skipped' line, not an error.
- EnsureSun and Spawn reuse the existing objects.
2. Zones: BuildZoneVolumes(ctx) is a step after environment.
- Prisms for every zone with shapes, including haze-only zones (Syntri 3 and 4).
- A shared ClutLinear per clut fileId.
- effectNight is a second volume whose weight GW2DayNight blends.
- GW2ZoneHaze (Runtime) blends the haze and HazeCopy materials on enter; the blend rule is UNPROVEN.
- Atmospheres are built only when overrides exist. Cave AreaSwitches are opt-in.
3. DayNight.Setup takes its day values from the manifest (haze, cloud and card attributes, sun, Trilight), not from the scene's current state. It takes Light sun and volumes as parameters, which is the refactor the transfer needs. Post-volume night weights are added to GW2DayNight.
4. StepSceneExtras:
- PropBlits.Apply(root, m) after scene and instances, regenerating the Blit variants when their source material changed.
- The clip-choice rule for unclipped animated props: one looping clip or *loop/on08/idle. ClipOverrides become overrides, and unclipped models are reported.
- Decal_<id> nodes from WP13: decal queue, surfaceBias offset, and visibility tied to their propIds.
- Homestead layer exports found next to the map run ImportLayer plus HomesteadLayers.Rebuild.
- VRC descriptor: find or add it (SDK prefab path UNPROVEN), spawns from spawn plus waypoints, RespawnHeightY from terrain min / water minus a margin, and link the ReferenceCamera.
5. GMMenu step (per the user decision) runs last and lists what exists. ShadowDistance runs after the optimise stage, triggered by WP18's call.
6. Complete Scene In Place detects each piece by name and adds only what is missing. It always finishes with DayNight.Setup, LinkLightVolumes, window glows, ShadowDistance and GW2MenuLook. It is refused on Guildstone_Assets.unity.
7. SceneLookTransfer:
- RenderSettings: Trilight colours, skybox GUID, fog.
- Post layer mapped by name (22 'PostProcessing' → 26 'PostProcess').
- A PostProcessLayer on the descriptor camera.
- DayNight bindings by role, through the target override table (sky → SyntriSky.mat, waterHaze → FX/ocean.mat).
- Global and zone volumes with their profiles and CLUTs.
All of it is applied by the placement snippet.

**Verification:** Scratch imports of both maps:
- RenderSettings.sun is 'Sun', with a 'Sun (avatars)' child and shadowStrength 0.7.
- ambient is Trilight and the skybox is SkyBlend.mat.
- The Lowland Shore equirect exists, with no sky error.
- Zones: Syntri 6 (4 effect + 2 haze-only), sharing one ClutLinear. Lowland Shore 13.
- GW2 Day Night has avatarSun set, and its lightVolumes length equals the volumes.
- Blit variants are applied to 5419 Lowland Shore and 11480 Syntri instances.
- The descriptor has RespawnHeightY set.

Complete-In-Place run twice keeps the object counts, one Sun and the profile GUIDs, and vecDay is identical even after a play-mode night preview. A PostLook.Shot from the user's Scene view inside and outside a Syntri zone shows the blend. The scene-look apply runs on a COPY of Guildstone.unity and matches the 11-18 hand result: layer 26 volume, Main Camera PostProcessLayer, Trilight colours.

**Risks:** Hand-tuned profiles could be overwritten; Ensure* runs with rebuild off in place. Whether Udon can set PostProcessVolume.weight is UNPROVEN. The GMMenu prefab unpack is third-party. The descriptor prefab path is UNPROVEN.

### WP18: Optimise stage (PC / Quest / Small Build profiles) plus foliage wind and the terrain-project grass input

**Goal:** The roughly 25 performance and size menu tools become one ordered, idempotent, reported stage that keeps the memory rules. Foliage uses its per-model wind, and the Guildstone grass is derived from GW2's scatter.

**Depends on:** WP12, WP14, WP11. Re-export: False. Game-data research: False.

**Owns:**
- `tools/unity/Castlemist/Editor/Performance.cs`
- `tools/unity/Castlemist/Editor/LayoutMerge.cs`
- `tools/unity/Castlemist/Editor/LowerLods.cs`
- `tools/unity/Castlemist/Editor/CellProxies.cs`
- `tools/unity/Castlemist/Editor/BuildSize.cs`
- `tools/unity/Castlemist/Editor/SmallBuild.cs`
- `tools/unity/Castlemist/Editor/ShaderLock.cs`
- `tools/unity/Castlemist/Editor/VrRules.cs`
- `tools/unity/Castlemist/Editor/FoliageImporter.cs`
- `tools/unity/Castlemist/Editor/FoliagePatches.cs`
- `tools/unity/Castlemist/Editor/Steps/StepOptimise.cs`
- `tools/unity/Castlemist/Editor/Transfer/FoliageTransfer.cs`

**Steps:**
1. StepOptimise runs with a target profile, in this order:
1. Merges.
2. Proxies.
3. LODs.
4. Textures (caps per kind, never LUTs or masks).
5. Audio.
6. Shadow flags (small-prop cut, ground cover).
7. Terrain pixel error and detail distance.
8. ShadowDistance.Apply.
9. Occlusion.Resync.
10. GMMenu relink.
Every pass is idempotent and reports its row.
2. Hard rules:
- Never set MeshCompression on .asset meshes; assert it.
- GPU instancing on.
- No BatchingStatic; assert it.
- VrRules: no particle allowRoll; single-pass instanced stereo checked for any touched shader.
- The size report gives before/after per category against the Small Build budget (100 MB or less).
3. Foliage: read foliage.models[].wind and zoneTypes for per-model wind. _VegMode moves from the 7 AMAT id sets to data, keeping those ids as a fallback.
4. FoliageTransfer exports GW2 scatter density maps as input to Guildstone's RED_SIM GPU grass, replacing the hand syntri_grass.py. It is opt-in by user decision.

**Verification:** Scratch Hearth's Glow and Syntri copies with the Small Build profile:
- The size report shows the per-category deltas.
- The asserts pass: no compressed .asset meshes and no BatchingStatic.
- Running the stage twice gives the same sizes and counts.
- ShadowDistance is rebuilt after the merges.
- The play-mode bench (kw_playcam.json) frame time is not worse than today's hand-optimised Hearth's Glow.
- Mesh compression is checked with the existing verify scripts from the mesh-compression memory.

**Risks:** Proxy and atlas builds are slow, so they are opt-in when proxies already exist. Merges change flags, which is covered by the WP12 resync. Texture caps on already hand-capped maps must not stack.

## Wave 7

### WP19: Re-run Syntri and Lowland Shore end to end, compare, transfer to a Guildstone copy, then one whole-branch review

**Goal:** Prove the exhaustive pipeline on both maps with no hand steps, and give the user one report of what is still not handled.

**Depends on:** WP08, WP09, WP10, WP11, WP12, WP14, WP15, WP16, WP17, WP18. Re-export: True. Game-data research: False.

**Owns:**
- `tools/unity/Castlemist/Editor/WorldImporter.cs`
- `tools/world/rerun_compare.py`

**Steps:**
1. Re-export 3414888 and 3415804 with the final exporter (castlemist tools only) into E:/cm_stage/scratch_<date>/.
2. Import each in GW2Porting into new scenes under Assets/Castlemist_Exports/_rerun_*, with ShaderMode.Castlemist and default options.
- No Bakery.
- Never open or save Guildstone_Assets.unity.
- Leave the user's open scene and Scene view untouched; renders use SceneView.lastActiveSceneView.
3. Run Complete-In-Place, then the Unity-baker Bake Everything on the scratch scenes, optional and timed.
4. rerun_compare.py diffs the new reports against the WP02 fixtures and against the hand-built GW2_3415804.unity and GW2_3414888.unity: object counts per system, materials golden, lights, volumes, zones, sounds and interactables.
5. Build the Syntri transfer package and apply it to a COPY of Guildstone.unity through the placement snippet. Compare against the 11-18 hand result.
6. Any final integration edits to WorldImporter.cs entry points happen here. Run check_shader_stereo.py over all shaders.
7. Run one whole-branch code review, per the memory note: no per-WP reviews. Publish the coverage reports as an artifact for the user.

**Verification:** Both maps import with no failed core step. Every system row is built, zero, or skipped with a reason, with no unhandled exceptions. The counts match the expected values cited in WP02 and WP04-WP17. The remaining 'not handled' list is explicit: server-spawned content, UNPROVEN semantics, and unported AMATs. The Guildstone copy shows no Editor files added. The stereo check passes. The review findings are fixed or listed.

**Risks:** Full re-exports cost time: about 259 s per map for Syntri alone, plus terrain output. Disk use on E: grows. Any UNPROVEN rule that was switched on by a user decision must be visible in the report.

## Critic: areas added

- **Map projected decals (dcal chunk)**: GW2's map-level decals (ground dirt, road marks, painted ground, prop-attached decals) are a whole visual layer that no report covers. The exporter does not read the chunk at all. (Both export logs say 'chunk dcal v10 not read' (E:/cm_stage/map_3415804_JanthirSyntri/export.log, same for Lowland Shore). load_world.cpp:193 kRead = {parm,trn,prp2,havk,watr,shor,rive,env,zon2}. dumps/packfile/gw2_packfile.json PackMapDecalV10 holds position, extents, rotation, textureScale/OffsetUV0/1, gridSize, materialFilename (AMAT), textureFilenames[], flags, animTranslation/ScaleRange/ScaleSpeed/Rotation, surfaceBias, constantTokens/Values, vertices[], indices[], propIds[], projection, surfaceId and id. The vertices and indices mean the decal mesh is stored and can be exported as-is.). Plan: Exporter: add parseMapDecals to gw2model.hpp (template-driven), and add 'dcal' to kRead. Export each decal as a mesh (the stored vertices and indices, else a projected box built from extents) into its cell's FBX as 'Decal_<id>' nodes. Its material goes through the normal materials.json path (the AMAT plus textures and constants), and the manifest gets cells[].decals {id, propIds, projection, flags, anim*}. Unity: put the decal renderers on a decal queue with depth bias from surfaceBias. Animated UV goes to _UVAnim. Props named in propIds hide and show the decal with the prop (layers and demolish). Report the count and any decals whose material is unhandled. UNPROVEN: the projection modes and the flag meanings.
- **GW2's own placed cubemaps (cube chunk) as the reflection-probe source**: The light-volume/probe report builds one box probe per cell, or one per light volume, and bakes them in Unity. GW2 ships authored probe positions with day and night cubemaps, which would give GW2-faithful reflections with no bake. This also removes the 108-217 probe problem. ('chunk cube v4 not read' in both export logs. PackMapCubeMapV4 = {sampleArray[PackMapCubeMapSampleV4 {position, filenameDay/NightDefault, filenameDay/NightScript, *HiRes, envID}], paramsArray[{modulateColor, brightness, contrast, blurPasses, envVolume}]}. SceneSetup.Reflections (SceneSetup.cs:439-476) makes one baked probe per Cell_.). Plan: Exporter: read cube and export each sample's day and night cubemap (the sky_export cube path already writes cube faces), plus position/params, into manifest.environment.cubemaps. Unity: build Custom ReflectionProbes at the sample positions using the GW2 cubes (no bake), with box size taken from the nearest-neighbour Voronoi or from the envVolume. GW2DayNight swaps or lerps day and night (UNPROVEN that Udon can swap a probe's customBakedTexture; the fallback is two probes with intensity weighting). The light-volume area should use these as its default and keep the Unity-baked probes as an option.
- **Collision (as a system, not only as transfer data)**: No report owns collision. Colliders are built automatically from Collider_k and PropCollider_k nodes, but several things are missing: collider layers and walkability, foliage-tree colliders, collision for animated or moved props, collision surface types (surf), a report of collider mismatches, and the transfer. The report area even depends on a 'Collision area' that does not exist. (WorldImporter.cs:1707-1716 and 1788-1797 (Collider_ -> cell/Colliders with StaticFlags; PropCollider_ -> PropColliders, moved under the prop only by Demolish, WorldImporter.cs:1588-1597). Only a free-text warning when parts != c.ColliderParts (WorldImporter.cs:1804). The manifest foliage.colliders on Lowland Shore = {entries 1088, linkedByAnchor 1088}, and the only readers are FoliageImporter comments (FoliageImporter.cs:21). MapTransfer report: transferred prefabs have 0 MeshColliders. A PropCollider of a non-demolishable animated prop (e.g. doors are cut by CutCellColliders, ProximityDoors.cs:45) stays static.). Plan: Add an import step 'collision' with summary counters: cells with colliders, parts against the manifest, prop colliders attached or orphaned, foliage colliders built or skipped, doorway cuts done or skipped (> MaxDoorSize 12 m). Put prop colliders under their prop for every animated or layered prop, not only demolishables, so MapLayers toggling hides the collision too. Today layered props keep their collision when switched off (UNPROVEN; check MapLayers). Expose the foliage collider linkage in WorldManifest. Feed collision into the transfer package (see the transfer report).
- **Foliage and zone scatter (trees, grass, ground cover, wind)**: About 1.17M scatter instances on Syntri come from a transcribed but UNPROVEN rule. Three plans (water ordering, terrain holes, interactables) edit zone_scatter.cpp, and no area owns foliage correctness, the terrain-project grass, or foliage wind. (Syntri export.log: 'zone: UNPROVEN: the tiling path ... 1169101 instances from 970605 cells, graphics quality 2 (a setting; getter 0x140c58c10 not read)'. The water report finds that the scatter runs before water (load_world.cpp:287-292). The holes report finds that scatter places foliage in hole tiles (zone_scatter.cpp:633). Vegetation wind comes from env.wind only through CastlemistMaterials.VegWindFrom (WorldImporter.cs:712), and _VegMode is keyed on 7 AMAT ids (CastlemistMaterials.cs:3098-3109). The terrain project grows its own grass (memory project-guildstone-gw2-look: RED_SIM GPU grass).). Plan: One foliage area owns zone_scatter.cpp changes (water-test ordering, hole test, scatter rule research) and reports scatter counts before and after each change. Read foliage.models[].wind and zoneTypes (listed unread by the report area) for per-model wind. Decide how terrain-project grass is derived from the GW2 scatter density (an export of the detail maps into the RED_SIM grass input), rather than the hand syntri_grass.py.
- **LOD, performance and build-size passes (one automatic optimisation stage)**: About 25 menu tools (Lower LODs, Cell/Big Prop Proxies, Merge Layout/Cell Props, Performance Pass, Particles Within 40 m, Fewer Shadow Casters, Shadows: Not Ground-Cover, Small Build/*, Optimize Build Size, Cap/Crunch/Size Textures, Deduplicate Textures, Smaller Sound Effects, Mesh Compression Low, GPU Instancing, Clean Materials, Lock GW2 Materials) decide the VRChat build size and frame time. No area plans their automation, order or safety rules. (MenuItem list in tools/unity/Castlemist/Editor (BuildSize.cs, SmallBuild.cs, LayoutMerge.cs, CellProxies.cs, LowerLods.cs, Performance.cs, ShaderLock.cs). The import calls only LodGroups.Build, LowerLods.Extend, Performance.KeepNear and ParticlesInLods (WorldImporter.cs:964-984). Memory rules that the automation must encode: mesh compression is lossy on disk (never set on .asset meshes); GPU instancing on, static batching off; Hearth's Glow target is 100 MB or less; ShadowDistance must be rebuilt after merges (LayoutMerge.cs:83).). Plan: Add an 'optimise' stage with a target profile (PC / Quest / Small Build) that runs the passes in a fixed order: merges -> proxies -> LODs -> textures -> audio -> shadow flags -> ShadowDistance -> occlusion resync -> GMMenu relink. Hard-ban MeshCompression on .asset meshes. Report sizes before and after, per category, in the end report. Every pass must be idempotent and report itself.
- **Map-level texture swaps (prp2 blitTextures) are not applied by the import**: Thousands of placements depend on per-placement texture swaps (sand or grass rock tops), but only a menu tool applies them. A fresh import or a refresh shows the wrong textures, and materials refreshes do not rebuild the Materials/Blit variants. (PropBlits.Apply is reached only from its MenuItem (PropBlits.cs:28-38); grep finds no caller in WorldImporter.cs. Instances with 'blit': Lowland Shore 5419, Syntri 11480 (manifest cells[].instances). PropBlits.cs:12-13 makes shared variant materials under Materials/Blit/ and does not rebuild the baked Packed map. RefreshMaterialsIn (WorldImporter.cs:369-388) and the materials-reexport plan's ApplyMaterialReexport do not touch these variants.). Plan: Add b.Timed("blits", PropBlits.Apply) after 'scene' in Import and after 'instances' in RefreshOpenScene and RefreshModels. Make it take the root and manifest instead of the active scene path. Have RefreshMaterialsIn and ApplyMaterialReexport regenerate the Blit variants whose source material changed. Report swaps applied, missing textures and unmatched slots.
- **Animation and sequence choice for placed props**: Which clip a prop plays when the map places it without one is a hard-coded per-model table. Every new map's frozen airships, bats or ley lines need a code edit, which goes against the no-hand-steps goal. (WorldImporter.cs:390-410 ClipOverrides {1768614 Docked, 81562/73012 zeropose, 8 ley models on08}. ApplyClipOverrides runs at import. Nothing reports props left at a rest pose with only non-zeropose clips.). Plan: Add a data rule: when a placement has no clip and the model has exactly one looping clip longer than 0 s, or one named *loop/on08/idle, use it. Report every un-clipped animated model with its clip list so the remaining cases appear in the end report. Keep the table as overrides.
- **NPCs, ambient creatures and the env spawn lists**: NpcImporter is menu-only ('Import NPC Model Folder (at the Scene view)'). The env chunk's spawn groups (ambient critters, birds, fish) are neither exported nor planned. The interactables report mentions them only in passing. (NpcImporter.cs (MenuItem 'Import NPC Model Folder'). The interactables report cites PackMapEnvDataSpawnList {modelFile, animSequence, ranges}. No manifest key carries them (environment keys: backlight, clouds, effect, haze, ..., zones).). Plan: Exporter: export the env spawn lists (model fileIds through model-export, anim sequence, spawn ranges and zone) into manifest.environment.spawns. Unity: place a few animated instances per spawn group (or a GW2-style flock/fish runtime later) and report spawn groups not built. Keep NPC import from the NPC catalogue as a separate opt-in step, never procedural.
- **Exporter chunk coverage: stale 'not read' list, plus shex/trni/exp/octm**: The coverage report plans to surface exporter warnings, but the exporter's own unread-chunk list is wrong for lght and laye, which are read. Several other chunks are not owned by any area: shex (map shadow texture), trni (terrain paged image, possibly the real terrain colour/splat atlas) and exp. (load_world.cpp:193 kRead omits lght and laye, yet load_world.cpp:295-300 parses them (parseMapLayers and the lights), so both export logs falsely say 'chunk lght v19 not read' and 'chunk laye v1 not read'. Packfile types: shex = PackMapShadowExtV1 {filename, shadowDims}; trni = MapTerrainImg {PagedImageTableDataV3, PagedImageEmbeddedPagesDataV3}; exp = MapExpansionProperties. docs/research/gw2-map-scene.md:34 lists trni as the real terrain splat source, 'not yet done'.). Plan: Add lght and laye to kRead (and keep the presence warnings at :296/:300). Add a manifest 'chunks' coverage block {fourcc, version, status read|counted|unread, owner area}. Research shex: if it is a baked shadow or AO texture, it can feed terrain darkening. Research trni against the current terrain albedo bake.
- **Homestead layers and map layers/festivals as part of the one import**: Homestead decoration layers need a separate world-export (--homestead <xml>) and a menu import into the open scene, and HomesteadLayers' switch is rebuilt by hand. MapLayers runs, but layers[].lightGroups and meta are unread. No area plans to fold these into the single import. (WorldImporter.ImportLayer (WorldImporter.cs:171-201; no demolish, doors, environment or occlusion). Menu 'Homestead Layers/Import Layer Into Open Scene...' and 'Rebuild Switch'. The report area lists layers[] {id, lightGroups, meta, props} as unread (77 entries on Lowland Shore, 33 on Syntri).). Plan: The import discovers the homestead layer exports next to the map export (or the manifest names them) and runs ImportLayer + HomesteadLayers.Rebuild automatically. Use layers[].lightGroups so layer lights switch with the layer, instead of MapLayers.GroupMapLights replaying light numbering (which the lights report found buggy).
- **Cloth**: Cloth meshes are attached to a guessed bone, and GW2's ModelClothData is unread. No area covers cloth correctness or reporting. (WorldImporter.cs:1063-1067 AttachCloth: 'Which bone GW2's cloth hangs from (ModelClothData) is not read'. materials.json carries 'cloth' (WorldManifest.cs:1153 ClothWind).). Plan: Export ModelClothData (the anchor bone, the constraints if readable) per model. Attach by it, and report the cloth meshes attached by guess.
- **Gadget traversal props: updrafts, jump pads, bounce mushrooms, mounts, ley-line gliding**: The task names them. The repo has no code for any of them, and no report checks whether these maps contain them. (grep in tools/unity/Castlemist/Editor for updraft/mushroom/jumppad/Mount finds nothing. They are gadgets with server logic (UNPROVEN that the map file marks them). Candidate signals are model ids, clip signatures (the interactables census), and area v4 / msn chunks.). Plan: Report-only first. Extend the interactables clip/model census with a known-gadget model table, and list the matched placements in the end report. Later, a Runtime U# updraft volume (player velocity) and a bounce pad, built from those placements.
- **VRChat world essentials (descriptor, respawn height, spawn)**: The scene report notes that the descriptor is added by hand. Nobody derives the respawn height or spawn points from the map data. (SceneSetup.cs:723-767 (LinkReferenceCamera only if a descriptor exists). The manifest has spawn.unity, map.bounds and water.plane, which are enough for RespawnHeightY = lowest terrain - margin.). Plan: An import step that adds or finds VRC_SceneDescriptor, sets spawns from spawn plus waypoints, sets RespawnHeightY from terrain min / water, and links the ReferenceCamera. Report it.
