# Unity world importer: checklist

The checks for `tools/unity/Castlemist/Editor/` (spec
`docs/superpowers/specs/2026-10-15-world-export-design.md`, D6 and Testing,
"Manual checklists, Unity"). CI cannot compile or run the C#. Items 1 to 3 can
be run in batchmode. The rest need the editor, in a VRChat Unity 2022.3 project
with Poiyomi Pro 11 or 10 (or Poiyomi Toon 10/11), importing the Spirit Vale export (1151420; 66 cells at the default budget of 500 000 triangles a cell).

## Setup

Lighting comes out dark on some maps, by the spec's own choices (review M9):
the ambient is `fill x min(fillIntensity, 1)`, and Spirit Vale's
`fillIntensity` is 0, so Unity's Flat ambient is black; Blender's sun energy is
the raw intensity (1.3 on Spirit Vale). Both are labelled castlemist's choice.
Raise the ambient (Lighting window) or the sun's intensity to taste; nothing in
the manifest changes.

1. Export the map with `gw2dat_cli world-export --out-dir <dir>`. The export
   needs its `.fbx` files: the CLI writes them when Blender is found. If it did
   not, run `gw2dat_cli world-fbx --dir <dir>` or
   `blender -b --factory-startup -P tools/blender/castlemist_world.py -- --to-fbx <dir>`.
   Either one records the `.fbx` paths in `manifest.json`, which is where the
   importer looks for them.

   Path length: castlemist writes the folder through extended-length paths, so
   a deep output folder loses nothing (relative paths inside it reach about 125
   characters). Blender and Unity are not castlemist: unless Windows long paths
   are enabled (the `LongPathsEnabled` registry switch), keep the export's
   absolute path, and the project's `Assets/<export>` path, under about 130
   characters, or Blender's `--to-fbx` and Unity's import can fail on the
   deepest files.
2. Copy `tools/unity/Castlemist` into the project's `Assets/`. Then copy the
   export folder into `Assets/`. Do it in that order, so the postprocessor
   sets the texture roles and `bakeAxisConversion` on the first import. The
   importer re-imports any `.fbx` it finds with the wrong axis setting, and
   warns when it does.
3. **Castlemist ▸ Import World…**: pick the export folder. Keep or change
   **Unity scale**, which defaults to the manifest's 0.0254. That is real
   size: one map unit is one inch. Click **Import**. The Console
   then shows the warnings, the `PROBE` line and the `PLAN` line.
4. Batchmode, the same import:

   ```
   Unity.exe -batchmode -nographics -quit -projectPath <project>
     -executeMethod Castlemist.BatchEntry.ImportWorld -castlemistWorld Assets/<export>
     [-castlemistScale <s>] -logFile <log>
   ```

   The exit code is 0 when there are no errors, the probe passed, and the
   `CELL` and `INSTANCES` checks passed. The world-foliage options
   (spec D8, D9) are `-castlemistTerrain mesh|terrain`,
   `-castlemistFoliage off|colliders|trees|all`, `-castlemistDensity <0..1>`,
   `-castlemistDistance <0.1..2>` and `-castlemistQuest` (the Quest preset:
   Mesh, Collider trees, Distance 0.5; the other flags apply on top). The
   window has the same fields and a **Quest preset** button. The dry run takes
   them as `--plan --mode mesh|terrain --foliage … --foliage-density d
   --foliage-distance D`. Two other entry points exist:
   - `BatchEntry.CheckProbe -castlemistFile Assets/probe.fbx [-castlemistNoBakeAxis]`
     is the Task 1 axis probe.
   - `BatchEntry.CheckSkinnedProbe -castlemistFile Assets/<dir>/skinned_probe.fbx`
     checks the skinned probe. It reads the output of
     `cm_world_export_fixture <dir> --skinned-probe`, followed by `--to-fbx`.
5. Unity-free reader tests, which run locally and not in CI:
   `dotnet run --project tools/unity/Tests~ -- <export dir>`.
6. EditMode tests (`-runTests -testPlatform EditMode`): in a new project with
   the VRChat SDK, run them twice. The first run makes the UdonSharp programs,
   so some tests can fail or come out as inconclusive. The second run counts.

## Items

1. **The summary equals the dry run.** The importer's `PLAN …` line must equal
   `python tools/world/validate_manifest.py <export> --plan` character for
   character. For the fixture (`cm_world_export_fixture`), that line is
   `PLAN materials=4 prefabs=3 controllers=1 cells=1 instances=4 colliders=1 terrainColliders=1 water=1 lights=1 skybox=0 foliageTrees=2 foliagePatches=2 terrains=0 detailPrototypes=0 detailCells=0 treeInstances=0 lodPrefabs=3 lodTreePrefabs=1 lodOverrides=1`
   in mesh mode, and with `--mode terrain` / `-castlemistTerrain terrain`
   `PLAN materials=4 prefabs=3 controllers=1 cells=1 instances=4 colliders=1 terrainColliders=0 water=1 lights=1 skybox=0 foliageTrees=1 foliagePatches=0 terrains=1 detailPrototypes=1 detailCells=2 treeInstances=1 lodPrefabs=3 lodTreePrefabs=1 lodOverrides=1`
   (before the world-foliage work the line ended at `skybox`; Task 8 added
   `foliageTrees`; Task 15b added the three `lod` counts; Task 15d made
   `materials` one per material key, so the fixture's 5 became 4). `LODS ... OK` checks
   every model prefab, tree prefab and `instances[].lod` instance's LODGroup, and
   `MATERIALS ... OK` (Task 15d) one `Materials/Shared/<fileId>_<name>.mat` per key and
   variant, never two, with every prefab renderer on its model's shared material. Compare the line for the same options on both sides. In
   batchmode, `FOLIAGE_TREES checked=<n> ... OK` also checks every foliage tree
   instance against its record's `m`, `FOLIAGE_PATCHES` the patches, and in
   Terrain mode `TERRAIN_TREES` every TreeInstance against its record and
   `TERRAIN_FILES` the details and trees against the export's `_d<k>.png` and
   `_trees.bin` (at density 1 with every kind shown).
2. **The compile is clean.** No `error CS` and no `warning CS` from
   `Assets/Castlemist`.
3. **The frame probe passes.** It prints
   `PROBE east=(1,0,0) north=(0,0,1) up=(0,1,0) negScale=0 OK`. With
   `CheckSkinnedProbe`, the skinned probe also passes: un-mirrored, with the
   clip moving East +X, turning North to −X, and moving Up +Y.
4. **Terrain lines up with the props**, as in the Map window shot of the same
   place: the paths, the props on them, and the cliffs.
5. **Animated props play** in Play mode, looping, all starting at t = 0
   (the game starts every clip at time 0 when its prop is made).
6. **The colliders work.** Walk in Play mode with a CharacterController. You
   should stand on the terrain and on the havk floors, such as the raid
   platforms. Things to note:
   - Unity's or VRChat's triangle limit on a non-convex static MeshCollider,
     if one is hit;
   - which layers VRChat's player collides with. The colliders are on Default.
7. **The water sits at the shore.** Spirit Vale has no water plane, so check
   this on a map that has one.
8. **The sky and the sun look right.** `sun.unityForward` is the direction
   the light travels, so it points down (y < 0) on a lit map; the importer
   warns if a manifest's points up.
9. **Poiyomi materials.** Opaque, cutout and blended props look right. Packed
   maps give metal and shine. Emission glows. Dark decals are Fade. Nothing
   is pink. The `SHADER` line names the shader used (Task 15c: the newest
   Poiyomi major found, Pro before Toon: `.poiyomi/Poiyomi Pro` is 11 in
   Poiyomi Pro 11 and 10 in Poiyomi Pro 10;
   `.poiyomi/Old Versions/10.0/Poiyomi Pro` is 10 inside Poiyomi Pro 11).
   In batchmode, `POIYOMI_MATERIALS … OK` reads every shared material back
   (main texture, colour, cutoff, cull, queue, preset, pan, keywords) and
   checks the shader has no compile errors; `-castlemistExpectShader "<name>"`
   fails the run on any other shader, and `-castlemistScreenshot <png>` (not
   with `-nographics`) renders a few props (`SCREENSHOT … OK`: no shader
   errors, no magenta). On a Castlemist shader, a colour, cutoff or main texture
   the check does not expect is a `CASTLEMIST warning:` line and counts in
   `unexpected=`; add `-castlemistStrict` to fail the run on it.
   `LOOKS … OK` says every placed prop draws the textures and shader values its
   placement asks for (`models[].looks`). `BatchEntry.LockProbe -castlemistWorld Assets/<export>`
   locks a few materials with ThryEditor (by reflection), checks the locked
   shaders compile, and unlocks them. The importer never locks: the VRChat
   SDK's world build locks every material in the scene (ThryEditor's
   `LockMaterialsOnWorldUpload`). Do not drop in the Poiyomi Pro package's
   installer stub (`com.poiyomi.pro/Editor`) for a scratch test project: it
   starts a Patreon login on every load.
10. **Draw calls and import time.**
    - Read the draw calls off the Frame Debugger at the spawn point.
    - Static batching and GPU instancing are both set. Which one wins is
      UNPROVEN, so record what the Frame Debugger shows.
    - Record the import time from the `CASTLEMIST import … in N s` line.
    - Frame time is item 25 (Tier A bench), not this item: the Frame Debugger
      counts draws, it does not time them.
11. **VRChat.** Add the scene descriptor by hand at `Spawn`; the importer does
    not add it. Then build and test once. Upload size is UNPROVEN and not
    enforced.

### World foliage (spec `docs/superpowers/specs/2026-10-16-world-foliage-design.md`, D8-D10, Testing "Unity")

12. **Both modes, both maps.** Spirit Vale and Queensdale, in Mesh and Unity
    Terrain mode: a clean compile, the `PLAN` line equal to the dry run with
    the same options, and in Terrain mode
    `TERRAIN_CHECK points=32 … OK` (the terrain frame check: `Terrain.SampleHeight`
    at the manifest's 32 heightmap sample vertices, tolerance 0.5 units ×
    unityScale; a failure names the axis).
13. **Density and the Quest preset.** At `-castlemistDensity 0.5` the counts
    equal `--plan --foliage-density 0.5`, and the collider trees are all still
    placed (`foliageTrees` + `treeInstances` ≥ the colliderTrees count). The Quest
    preset places exactly the collider trees (`--plan --foliage colliders`), in
    mesh terrain.
14. **Trees stand on their colliders.** In Play mode walk into trees with a
    CharacterController: every tree you bump into is drawn.
15. **Terrain tree yaw.** Place a Terrain tree beside a GameObject copy of the
    same record (Mesh mode): they face the same way (`terrainTreeYawSign`,
    UNPROVEN).
16. **Detail density** against the Map Window at the same place.
17. **Frame Debugger draws and import time** per mode, at the spawn; the
    `CASTLEMIST import … in N s` line.
18. **No sway.** Foliage stands still; `foliage.models[].wind` stays in the
    manifest only (spec D10).

### Scene look (2026-10-22: `manifest.environment`, `Editor/SceneSetup.cs`, Shaders/README "Scene look")

19. **The ENV line.** An export with `environment` logs
    `ENV haze=volume ambient=trilight static=<opaque>/<other>/<left> reflectionProbes=<cells> lightVolumes=<cells>:registered post=bloom:…`;
    (`fog=linear:<start>..<end>` instead of `haze=volume` with the haze volume off or in the
    Quest preset). `environment: null` gives a warning, no fog and the Flat ambient. `-castlemistNoEnv all`
    gives `ENV off` and the scene as before 2026-10-22 (no `GW2_<fileId>_Environment`).
20. **Fog and ambient against the game.** The haze volume needs the depth texture: with
    the sun's shadows off it draws nothing useful. Check that avatars are hazed and that
    transparent props after queue Transparent-216 are not (accepted). At the spawn, compare the haze distance and colour
    and the shade of walls facing away from the sun with a game screenshot at the same time of
    day (preset). Every mapping is UNPROVEN; record what differs.
21. **Post-processing.** With com.unity.postprocessing in the project: a global volume on the
    `PostProcessing` layer, the profile beside the scene, a `PostProcessLayer` on the reference
    camera (VRChat: the descriptor's Reference Camera; run the bake menu once after adding the
    descriptor to link it). The clut LUT imports linear / uncompressed / no mips / clamp (the
    Color Grading inspector shows no "Invalid LUT import settings"). Without the package: a
    warning, and the importer compiles.
22. **Bake.** Save the scene, run **Castlemist ▸ Bake Lighting and Occlusion (Unity / Bakery)**: the light
    volumes, reflection probes and light probes bake, then occlusion computes (Occlusion window,
    Visualization). Record the bake time.
23. **Static flags.** Animated props have no static flags; transparent props are Occludee only;
    prop instances carry no StaticEditorFlags override (the flags are on the prefabs).
24. **Quest preset.** No post-processing objects; 128 px probes.

### Frame time, world only (capability task G3-T2)

Three tiers measure the same poses. A number is only ever quoted with its tier:
an editor number (A) is not a headset number (B) and neither is a client
number (C). The poses are `<export>/perf/poses.json`
(`tools/world/castlemist-perf-poses.schema.json`; `python -I
tools/world/validate_perf.py poses <file>` checks one). Each run writes or is
written up as `CastlemistReports/<mapFileId>/perf/<profile>_<yyyy-MM-dd-HHmmss>.json`
(`tools/world/castlemist-perf.schema.json`; a name already taken gets `_2`,
`_3`, ...: a report, a baseline included, is never overwritten). Its
`"status"` is `complete` only when every pose recorded all its frames with the
view held where it was asked; `incomplete` and `aborted` reports keep what was
measured for diagnosis but are not results (the import report never takes one
as a profile's newest run, and a batch run exits 1). `python -I
tools/world/perf_compare.py <before.json> <after.json>` prints per-pose deltas
with both tiers and statuses, warning when they differ, and refuses (exit 1) a
pose whose requested pose, placement or actual view differs between the runs:
those deltas would compare two viewpoints. `frameBudgetMs` in poses.json is the
owner's to set; nothing here sets or assumes one. A value that was not
measured is `"unavailable"`, never 0.

25. **Tier A: editor bench (scriptable, mono).**
    - Open the map's scene (the one beside its `manifest.json`). With no
      `perf/poses.json` yet, run **Castlemist ▸ Perf ▸ Write Spawn Pose
      Template**: it writes
      `CastlemistReports/<mapFileId>/perf-poses.template.json` (never under
      Assets, never over an existing template). Copy it to
      `<export>/perf/poses.json` yourself and add more poses by hand (3 to 6:
      spawn, densest prop area, vista, interior, water). Validate the file
      with `validate_perf.py poses`.
    - Pick the quality profile to measure (the GW2Performance panel, or the
      QualitySettings level), close the Profiler, Frame Debugger and other
      heavy windows, then **Castlemist ▸ Perf ▸ Run Tier A Bench (play
      mode)**. It enters Play mode, visits each pose (the ClientSim player is
      teleported and held: gravity off, walk/run/strafe speed and jump 0, and
      Immobilize only when its prior state could be read (otherwise left
      alone, recorded in `limitations` and `environment.playerImmobilizedBefore`);
      each setting is restored on its own after; a camera pose is re-applied
      to the benchmark camera at every pre-cull), settles, records at least
      300 frames at the benchmark camera's post-render, waits for the pose's
      late FrameTimingManager records, leaves Play mode and logs
      `CASTLEMIST PERF report <path> (<status>)`. The pose is held from
      placement to the end of that wait; the report's per-pose `hold` says
      whether each sampled frame's rendered view stayed within 0.05 m and
      1 degree of the requested pose (player-eye: the player's feet at the
      requested position and yaw), `cameras` names the benchmark camera, its
      output and every other camera seen with its role, `ftmFrames` says how
      FrameTimingManager records were attributed (by capture timestamp, or
      `unavailable`), and `problems` says why a pose is not complete.
    - Leaving Play mode, a script reload (recompile) during the run, a pose
      timeout or an error ends the run through one path: recorders disposed,
      player restored, and the poses reached written with `"status":
      "aborted"` (nothing is written when no pose was reached).
    - Batchmode: `-executeMethod Castlemist.BatchEntry.RunPerfBench
      -castlemistScene Assets/<export>/<scene>.unity
      [-castlemistPerfProfile <label>]`, without `-quit` and without
      `-nographics`. Exit code 0 only for a `complete` report; 1 for an
      incomplete or aborted run, no report, or the batch deadline. UNVERIFIED:
      Play mode and ClientSim in batchmode.
    - Check in the report: every ProfilerRecorder entry in `sources` has
      `"resolved":true` (the marker names come from the owner's marker
      inventory, `Diagnostics/guildstone-profiler-marker-inventory.json`, not
      in git);
      `actual` is where `requested` asked (a ClientSim player cannot pitch:
      pitch is noted, not applied); `gpuMs` and `renderThreadMs` are numbers
      or `"unavailable"` with a reason. Whether FrameTimingManager reports GPU
      time inside the Editor on Unity 2022.3 / D3D11 is UNVERIFIED, and the
      bench never switches Player Settings ▸ Frame Timing Stats on: record
      what the report says either way.
    - Tier A includes Udon (the `udon*Ms` series) and the editor's own cost.
      It has no stereo, no VR compositor and no VRChat client.
    - Owner's Play-mode checks (R6; the bench records evidence for these but
      does not fail the run on them):
      - **Overridden view matrix (PERF1).** The hold checks the benchmark
        camera's Transform. A script that sets `worldToCameraMatrix` can
        render another viewpoint while the Transform stays put. The pose
        notes count the recorded frames whose `cameraToWorldMatrix`
        (position or axes) differed from the Transform. Confirm that note
        is absent, or that the override is intended.
      - **Depth-only cameras that cover the view (PERF3).** A later camera
        on the same output that clears depth only, or nothing, is classed as
        an `overlay` (a HUD) and the frame stays controlled. One that draws
        a full-screen opaque quad or another view is not detected. Each
        overlay is listed in `cameras.others` and named in the pose notes.
        Look at the Game view during the run and confirm none of them
        covers the scene.
      - **The benchmark camera rendering twice (PERF4).** Only the first
        post-render of the benchmark camera in a frame is checked. The pose
        notes count further renders in the same frame. If the count is not
        zero, confirm with the Frame Debugger that the later render does not
        replace the image with another view.
      - **FrameTimingManager clock agreement (PERF2).** `ftmFrames.alignment`
        must be `shown` for the FTM series to have numbers. The check assumes
        the benchmark camera's post-render falls inside its frame's
        `cpuMainThreadFrameTime` in the Editor (UNVERIFIED). A uniformly
        steady run reports `not-shown`, and its FTM series are then
        unavailable. Record what `alignment` and `alignmentDetail` say.
      - **The local player's controller (PERF5).** Immobilisation is read
        only from the single ClientSim player controller on the local
        player's GameObject (`VRCPlayerApi.gameObject`) or in its hierarchy.
        With none or several, it is left alone and the reason is recorded in
        `limitations`. Confirm in the report which source was used, and that
        the local player ends the run as mobile as it started.

26. **Tier B: render-only standalone stereo build (world only, headset).**
    Prerequisite: the Tier B pose stepper and the `Castlemist ▸ Perf ▸ Build
    Render Proxy` command (G3-T2 step 3) are NOT written yet. Until they are,
    this item cannot produce a per-pose JSON; the steps are what they will do.
    - Make an inert copy of the map scene: the same renderers, lights,
      probes, occlusion data and quality profile, with every UdonBehaviour and
      VRChat component removed (Udon cost is Tier A's `udon*Ms` series, not
      this tier's).
    - Build a Development standalone player of that copy with OpenXR,
      single-pass instanced, on the reference PC (7950X3D + RTX 4090). Record
      the headset, its refresh rate and the render resolution.
    - In the headset, the stepper visits the same poses (same names), settles
      and records FrameTimingManager CPU main thread, render thread and GPU
      frame time for at least 300 frames each, and writes the same JSON shape
      with `"tier":"B"`.
    - Cross-check the GPU column with a PresentMon capture of the same run:
      its per-frame GPU busy time. The column names differ between PresentMon
      versions; take them from the installed version's documentation, not
      from this file.
    - Shaders in stereo (SHD-10): note any eye-only artefact per pose.

27. **Tier C: in the VRChat client (human).**
    - Local Build & Test of the world, alone in the instance, wearing a
      minimal own avatar. Move to each pose by hand (or with a debug-only
      in-world pose stepper, not written yet) and hold still.
    - Capture each pose with PresentMon (CPU busy and GPU busy per frame, for
      as many frames as Tier A recorded) and keep the SteamVR frame timing
      view open as a second reading.
    - Repeat the same captures in an empty reference world that holds only
      the scene descriptor (and the stepper, if used), same avatar, same
      settings.
    - Write each capture up as a raw tier C report (a normal castlemist-perf
      file, `"tier":"C"`), one for this world and one for the empty world,
      with the same pose names and requested poses. Both must pass
      `validate_perf.py result`.
    - World-only cost = this world minus the empty world, per pose and per
      statistic: `python -I tools/world/perf_compare.py --subtract
      <world.json> <empty.json> -o <estimate.json>` writes it as
      `"kind":"subtractive-estimate"` with `subtractedFrom` naming both
      captures. Its numbers are signed differences, not a distribution (a
      median above the p95, or a negative value, is legal there and nowhere
      else), and it has no frame counts. Label it "Tier C, subtractive
      estimate": the client, the avatar and the compositor are in both
      captures and cancel only approximately. Keep the two captures: they
      are the measurements.
    - Avatar overhead: once, repeat one pose with a second player or a heavy
      avatar and report it separately; it is not world cost.
    - UNVERIFIED: whether PresentMon (ETW, no injection) runs alongside
      VRChat's EasyAntiCheat. Check it once before relying on it, and record
      the PresentMon version and the result in the table below. Whether
      RenderDoc can attach to the client is also unverified.

## Results

| date | editor | export | item | result |
|---|---|---|---|---|
| 2026-12-29 | 2022.3.22f1 batchmode with graphics, bare project; VRChat SDK 3.10.4 + Light Volumes 3.0.1 for the flicker (particle fields and map lights) | regions of maps 1666233 (rain), 2224545 (snow), 3560860 (stars), 969663 | - | PASS. Rain, snow and the always-on stars show, nothing did before. The fields that blink: the same picture as before at 6 times on 3560860 (at most 2 pixels off by 1). Map lights: 106 instead of 90 on 1666233, 197 instead of 239 on 969663 (one per pair of records), each at the export's strength; 969663 without `strength`, `state` and `mapDirection` gives the same lights as before. Thin paint on the Standard fallback (969663): Fade, no depth write, queue 3000; the other TransClipping materials stay cut out. `GW2LightFlicker` compiles in UdonSharp; its lights average to the export's strength within 6 %. Not tried: inside VRChat, a light bake |
| 2026-12-29 | 2022.3.22f1 batchmode with graphics, bare project (`colorLayers`) | regions of maps 2645519, 191265 and 1839188 | - | PASS. Every layer of a map object is drawn: 631, 249 and 343 layered materials, none kept back, no import errors. Shader variants unchanged (GW2 781, Tessellated 1562); texture memory 554 to 565, 310 to 309 and 413 to 426 MB. An export without `colorLayers` gives the same 530 `.mat` files as before. `ColorLayerTests` reads the shader's sum back and compares it with the CPU sum, tilted, upside down and tinted. Not tried: inside VRChat, a full lightmap bake |
| 2026-10-15 | 2022.3.22f1 batchmode, no Poiyomi (Standard fallback) | fixture | 1 | PASS: `PLAN materials=4 prefabs=2 controllers=1 cells=1 instances=4 colliders=1 terrainColliders=1 water=1 lights=1 skybox=0`, equal to the dry run |
| 2026-10-15 | 2022.3.22f1 batchmode | fixture | 2 | PASS: no `error CS` or `warning CS` from Assets/Castlemist |
| 2026-10-15 | 2022.3.22f1 batchmode | fixture | 3 | PASS: `PROBE east=(1.000,0.000,0.000) north=(0.000,0.000,1.000) up=(0.000,1.000,0.000) negScale=0 OK`; skinned probe OK (rest, start, end) |
| 2026-10-15 | 2022.3.22f1 batchmode, Poiyomi Pro 9.0.α18 copied in (not 10) | fixture | 1-3, 9 (properties only) | PASS: shader found; preset, MOCHIE_PBR and multipliers set; the same PLAN line; probe OK |
| 2026-10-15 | 2022.3.22f1 batchmode, no Poiyomi | Spirit Vale, 36-cell export (before the 500 000 budget; the 66-cell export has not been imported) | 1-3 | PASS: `PLAN materials=1027 prefabs=380 controllers=37 cells=36 instances=2354 colliders=25 terrainColliders=36 water=0 lights=1 skybox=1`, equal to the dry run; probe OK; 36 cells centred; 2354 instance matrices within 2.7e-5 of `m`. First import 75 s in the importer (234 s wall, with Unity's import of 7 300 files); re-import 29 s |
| 2026-10-15 | 2022.3.22f1 batchmode, Poiyomi Pro 9.0.α18 | Spirit Vale, 36-cell export | 1-3 | PASS: the same PLAN line; probe OK; importer 59 s |
| 2026-10-15 | 6000.0.42f1 batchmode | fixture | 1-3 | PASS: the same PLAN line; probe OK; skinned probe OK |
| 2026-10-15 | dry run | Spirit Vale, 66-cell export (budget 500 000) | 1 | `python tools/world/validate_manifest.py <dir> --plan` prints `PLAN materials=1057 prefabs=380 controllers=37 cells=66 instances=2354 colliders=52 terrainColliders=66 water=0 lights=1 skybox=1`; the Unity importer was not run on it |
| 2026-10-16 | 2022.3.22f1 batchmode, no Poiyomi (Standard fallback) | fixture (with model 103 and foliage) | 1-3 | PASS: `PLAN materials=5 prefabs=3 controllers=1 cells=1 instances=4 colliders=1 terrainColliders=1 water=1 lights=1 skybox=0 foliageTrees=2`, equal to the dry run; no `error CS` / `warning CS`; probe OK; `FOLIAGE_TREES checked=2 records=2 maxRelErr=1.19E-007 OK`; the 2 type-1 records counted as deferred in a warning |
| 2026-10-16 | 2022.3.22f1 batchmode, no Poiyomi | Spirit Vale, 66-cell export with foliage (world-foliage Task 8) | 1-3 | PASS: `PLAN materials=1061 prefabs=381 controllers=37 cells=66 instances=2354 colliders=52 terrainColliders=66 water=0 lights=1 skybox=1 foliageTrees=284`, equal to the dry run; probe OK; 66 cells centred; 2354 instances within 3.95e-6 and 284 foliage trees within 9.42e-7 of `m`. Importer 91 s (280 s wall, first import) |
| 2026-10-17 | 2022.3.22f1 batchmode, no Poiyomi | fixture (world-fbx run) | 1-3, 12-13 | PASS in both modes: mesh `… foliageTrees=2 foliagePatches=2 terrains=0 detailPrototypes=0 detailCells=0 treeInstances=0`, terrain `… terrainColliders=0 … foliageTrees=1 foliagePatches=0 terrains=1 detailPrototypes=1 detailCells=2 treeInstances=1`, each equal to the dry run, also at density 0.5 and with the Quest preset; `TERRAIN_CHECK points=32 tiles=1 maxErr=2.457E-05 tol=0.0127 OK`; `TERRAIN_FILES checked=2 OK`; the fixture's one Terrain tree stands above the height range (h 1.19) and is clamped by Unity (warned; `TERRAIN_TREES … yClamped=1 OK`); no `error CS` / `warning CS` |
| 2026-10-17 | 2022.3.22f1 batchmode, no Poiyomi | Spirit Vale, 66 cells, 21 tiles (world-foliage Task 13 export) | 1-3, 12-13 | PASS. Mesh: `… foliageTrees=284 foliagePatches=357 terrains=0 …` (357 patches hold all 21 060 type 1-2 records, at most 10 032 vertices); terrain: `materials=998 … terrainColliders=0 … foliageTrees=284 foliagePatches=0 terrains=21 detailPrototypes=20 detailCells=17568 treeInstances=0` (no Terrain trees: every type-3 record leans 27-99°); density 0.5: patches 320 / detailCells 9324, trees 284 in both; Quest preset: trees 284, nothing else. All equal to the dry run. `TERRAIN_CHECK points=32 tiles=21 maxErr=0.01025 tol=0.0127 OK` (0.40 map units of the 0.5 allowed: the 19 466-unit height range in Unity's 15-bit heightmap); `TERRAIN_FILES checked=41 OK`. Importer 91 s mesh (287 s wall, first import), 48 s terrain, 34-51 s for the variants |
| 2026-10-17 | 2022.3.22f1 batchmode, no Poiyomi | Queensdale region 8,4,15,11 (4 cells, 4 tiles) | 1-3, 12-13 | PASS. Mesh: `materials=846 prefabs=431 controllers=29 cells=4 instances=1385 … foliageTrees=1090 foliagePatches=1506 …`; terrain: `materials=843 … foliageTrees=98 foliagePatches=0 terrains=4 detailPrototypes=100 detailCells=31685 treeInstances=992`; density 0.5: mesh trees 704 / patches 1285, terrain trees 80 + 624 Terrain trees, detail layers 97 / cells 16322; Quest preset: `foliageTrees=318` (the 318 collider trees) and nothing else. All equal to the dry run. `TERRAIN_CHECK points=32 tiles=4 maxErr=0.003709 tol=0.0127 OK`, `TERRAIN_FILES checked=104 OK`, `TERRAIN_TREES checked=992 maxRelErr=1.39E-007 OK`. Importer 99 s mesh (239 s wall, first import), 63 s mesh re-import, 50 s terrain, 37-60 s for the variants. A region export's `models[].index` is not its position: the importer now keys prefabs by position (before, 1010 of 1385 props had no prefab) |
| — | VRChat 2022.3 + Poiyomi 10, editor | Spirit Vale, Queensdale | 14-18 | not tried (no editor session) |
| — | VRChat 2022.3 + Poiyomi Pro 10 or 11, editor | Spirit Vale | 4-11 | not tried (no editor session; items 4 to 11 need one). Poiyomi Pro 11.0.22 and its bundled 10.0.23 were exercised in batchmode only (Task 15c rows below) |
| 2026-10-17 | 2022.3.22f1 batchmode, no Poiyomi | fixture, Spirit Vale, Queensdale region 8,4,15,11 (world-foliage Task 15d, shared materials) | 1-3 | PASS. Fixture `PLAN materials=4 …` (mesh and terrain) equal to the dry run, `MATERIALS keyed=3 keys=2 shared=2 … OK`, Shared .mat GUIDs unchanged on re-import. Spirit Vale `materials=1063` → `754`, `MATERIALS keyed=383 keys=688 shared=688 … OK`, importer 85 → 60 s first import (242 → 162 s wall), 40 → 34 s re-import. Queensdale region `materials=846` → `482`, `MATERIALS … keys=474 … OK`, importer 103 → 78 s (233 → 158 s wall), 58 → 56 s re-import. Every prefab renderer's resolved material identical before and after (1294 and 1199 slots) |
| 2026-10-17 | 2022.3.22f1 batchmode (graphics on), Poiyomi Pro 11.0.22 package copied in (installer stub left out) | fixture; Spirit Vale 66 cells (world-foliage Task 15c) | 1-3, 9 (batchmode part) | PASS. `SHADER poiyomi=found name=.poiyomi/Poiyomi Pro version=11.0.22 family=Pro presets=9`; PLAN equal to the dry run (Spirit Vale `materials=754 …`); `POIYOMI_MATERIALS … checked=997 mats=754 shaders=1 mainTex=970 cutout=413 cullOff=77 panned=10 packed=955 emission=34 OK`; `SCREENSHOT … magentaPixels=0 shaderErrors=0 OK`; `LOCK_PROBE materials=6 locked=6 … OK`; re-import OK, 85 s import (first 138 s) |
| 2026-10-17 | the same, with `Shaders/11.0` removed (only `Old Versions/10.0` and 9.3) | fixture; Spirit Vale | 1-3, 9 (batchmode part) | PASS. `SHADER … name=.poiyomi/Old Versions/10.0/Poiyomi Pro version=10.0.23 family=Pro`; the same PLAN, POIYOMI_MATERIALS, SCREENSHOT and LOCK_PROBE results. With `10.0/Pro` also removed, the fixture uses `.poiyomi/Old Versions/10.0/Poiyomi Toon` (OK) |
| 2026-10-17 | 2022.3.22f1 batchmode, no Poiyomi | fixture (Task 15c) | 1-3 | PASS. `SHADER poiyomi=absent name=Standard`, one warning, the same PLAN, `POIYOMI_MATERIALS shader=Standard … OK` |
| 2026-10-17 | 2022.3.22f1 batchmode, no Poiyomi | fixture, Spirit Vale, Queensdale region 8,4,15,11 (world-foliage Task 15b, LODs) | 1-3 | PASS in mesh and Terrain mode: PLAN equal to the dry run with the `lodPrefabs`, `lodTreePrefabs` and `lodOverrides` counts (Spirit Vale `lodPrefabs=72 lodTreePrefabs=0 lodOverrides=32`; region `38 / 3 / 6`); `LODS ... OK`; LOD levels share their LOD0 material |
| 2026-10-17 | `dat` test, debug CLI | Spirit Vale, Lion's Arch, Queensdale full exports (world-foliage Task 15) | 1 (dry run) | PASS: `validate_manifest.py` schema and `--plan --mode terrain --foliage all` on all three; `FOLIAGE records` equal to kept (21 344, 73 467, 369 061). Measurements are in the spec's 2026-10-18 amendment. Not imported into Unity (Queensdale was imported as the 4-cell region only) |
| 2026-10-16 to 17 (recorded 2026-10-18) | Blender 4.5 | Spirit Vale and Queensdale (Tasks 8, 14) | Blender `--verify` | PASS: `VERIFY OK`, kept instances equal the validator's `kept` in 7 runs. Viewing the scene and a Cycles frame at the spawn: not run |
| — | editor in a VRChat 2022.3 project | Spirit Vale, Queensdale | 14-18 | not tried (see above): walk into trees, Terrain tree yaw, detail density, Frame Debugger draws and import time, no sway; also the VRChat upload and the world-build material lock |
