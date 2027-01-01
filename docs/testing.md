# Testing

Two complementary layers: a unit suite that runs anywhere in under ten seconds,
and headless `GW2_*` hooks in the application itself for the parts that need a
GPU and a window.

## The unit suite

```bash
ctest --preset debug
```

```bash
./build/debug/bin/cm_test_core.exe            # one suite directly
```

```bash
./build/debug/bin/cm_test_core.exe packfile   # filter by "group.name" substring
```

One executable per layer, so a failure names the layer immediately and a
`core` failure can never be caused by a Direct3D device that would not create.

| Suite | Covers |
|-------|--------|
| `native` | method-0 round trips: single-symbol input, incompressible input, payloads crossing the CRC framing stride |
| `core` | `Bytes` bounds behaviour, packfile traversal, pointer width, text conversion, env hooks |
| `format` | DDS header and pitch, chat-link decoding, strs framing |
| `db` | The index SQL, on a fixture DB **and** on the real index |
| `extract` | Signature sniffing, content classification, summary parsers, `parallel_for` |
| `render` | Row-vector matrix convention, projection, quaternion pose maths; `world_view`: camera matrices, pixel rays, prop upload and pick triangles, and a WARP-device render of terrain, streamed props, collision and water |
| `sim` | Cloth pinning, clamping, and that anchors never drift |
| `media` | Audio/video probe and reject paths |
| `ui` | Control-id uniqueness, timer and message ids, theme brush caching; `map_window`: fly-camera and walk-delta maths, key map, model-pool size |
| `world` | `world_walk`: `CollisionIndex` raycasts and the `Walker` (settle, wall slide, step-up, ledge fall, jump, fall safety, ceiling, swept fall); `world_stream`: `model_load_order`, `rank_models`, `ModelQueue` (re-sorting around a new camera, never repeating a taken model) and `chunk_normals` |
| `dat` | End-to-end extraction against a real `Gw2.dat`, and the Spirit Vale world export (see "World export") |

### Tests at the same time

`ctest --preset debug` runs 8 entries at once, the gate as many as `-Jobs` says. One entry is
one process, so a large program is split into several: `castlemist_split_ctest()` in
`tests/CMakeLists.txt`. `ui` and `render` run the groups that no other entry has.

| Program | As one entry | Entries now | The longest |
|---|---|---|---|
| `cm_test_ui` | 125 s | `ui`, `ui_app`, `ui_photo`, `ui_timing`, `ui_windows` | 42 s |
| `cm_test_render` | 86 s | `render`, `render_world`, `render_views` | 47 s |

Release build without game data, at idle priority on 4 processors, December 2026.

### The framework

`tests/framework/test_framework.h` -- about 200 lines, no dependencies beyond
the standard library. GoogleTest or Catch2 would mean one more checkout under
`external/` for very little.

```cpp
CM_TEST(bytes, u32_is_little_endian) {
    const uint8_t raw[] = {0x78, 0x56, 0x34, 0x12};
    castlemist::core::Bytes b(raw, sizeof raw);
    CHECK_EQ(b.u32(0), 0x12345678u);
}
```

`CHECK`, `CHECK_FALSE`, `CHECK_EQ`, `CHECK_NE`, `CHECK_NEAR`, and `SKIP(reason)`
for a missing fixture. A skipped test is not a failure when you run it by hand.

A skip also says why, which the [verification gates](#verification-gates) check:
`SKIP_NO_DATA` (no Gw2.dat, index, template, Bink DLL or arcdps log), `SKIP_OPT_IN` (a run
its own variable must ask for), `SKIP_NO_DEVICE` (no window, or no D3D11 device at all) and
plain `SKIP` (anything else). The Data-free gate accepts only data and opt-in skips; the Real
Data gate only opt-in. A render test whose `WorldView::create` fails after its device was
created fails rather than skips (`tests/render_view_device.h`).

Every executable takes the same command line (`tests/framework/test_main.cpp`):

| Option | Effect |
|---|---|
| `filter ...` | Run the cases whose `group.name` contains any of the filters. |
| `--group=<g>` | Run group `<g>` exactly. |
| `--exclude-group=<g>` | Never run group `<g>`. |
| `--exclude=<s>` | Never run a case whose `group.name` contains `<s>` (a substring, like a filter). |
| `--require-match` | Fail when nothing matches, and when any one selector matches nothing. |
| `--list` | Print every `group.name` and run nothing. |

Two changes from before the gates, made on purpose: a second filter now widens the selection
(it used to be ignored), and an unknown `--option`, an empty filter or an empty `--group=`
value is a usage error with exit 2 (an unknown `--x` used to be taken as a filter). Exit codes:
0 pass, 1 a case or a gate rule failed, 2 usage, 3 the gate could not run, 4 the gate report
could not be written. The report is rewritten after every case, and a virus scanner or the
indexer may hold it or its temporary file for a moment: that (a sharing violation, or a name
still being deleted) is waited out for up to 2 s before it counts as exit 4. What waiting cannot
fix fails at once with the OS's reason: a folder or a read-only file at the report's name, a
report folder that is a file or missing, a full disk. An access denied that could be either a
handle or permissions is probed once; one it cannot explain is retried within the same 2 s. A
failed write removes its `.tmp` (or names it when it cannot), and the first failure stands: a
later report that is written still exits 4, and is tried once, without waiting again.

`cm_test_dat` runs as four CTest entries (`dat_extract`, `dat_world_export`, `dat_bink`,
`dat_index_clues`) and `cm_test_world_dat` as three (`world_dat_zones`,
`world_dat_materials_water`, `world_dat`), so the Real Data gate can run them side by side.

A CTest entry that matches its output with `PASS_REGULAR_EXPRESSION` must also check its
exit code, which that property ignores: register it with `castlemist_add_checked_test`
(`tests/expect_exit.cmake`). Configure fails on one that does not.

### Tests that need real data

The `dat` suite and two `db` tests open real files and **skip** when they are
absent, so the suite stays green on a machine without a game install.

| Variable | Default |
|----------|---------|
| `GW2_TEST_DAT` | `C:\Program Files (x86)\Steam\steamapps\common\Guild Wars 2\Gw2.dat` |
| `GW2_TEST_INDEX_DB` | `dumps/index/gw2_index.db` |
| `GW2_TEST_TEMPLATE` | `dumps/packfile/gw2_packfile.json` |
| `GW2_BINK_DLL` | beside the exe, then `dumps/binaries/bink2w64.dll` climbing from the exe and from the working directory |
| `GW2_TEST_ARCDPS_LOG` | none: `skillfx.evtc_reads_real_zevtc` skips without it (the owner's Standard Kitty Golem `.zevtc` of 2026-10-22) |
| `GW2_TEST_EXE` | none: `template_generator.client_exe` skips without it. The installed `Gw2-64.exe`; any build works |
| `GW2_TEST_ORACLE_EXE`, `GW2_TEST_ORACLE_TEMPLATE` | none, and optional in the Real Data gate: `template_generator.ghidra_oracle` is an opt-in skip without them. A frozen `Gw2-64.exe` and the Ghidra template made from that same exe, kept apart from the live ones so a game patch does not break the comparison; set both or neither |

`CM_EMOTE_CENSUS=1` is an opt-in, not a path: `shell_emote_play_dat.census_of_every_variant`
then loads every emote variant and prints why some do not play (about 7 minutes in debug).

The `dumps/` defaults are found by climbing from `build/<preset>/bin/` to the
repository root, so a normal `ctest --preset debug` picks them up with no setup.
In the Data-free gate none of the defaults is looked at.

The shader tests (`dxbc_ir.*`, `dxbc_slice.*`, `shader_recipe_fixtures.*`) read the
colour, vertex and prepass shaders of 14 real materials from `tests/data/amat/<AMAT>/`
(`tests/amat_fixtures.h`). Those files are extracted from `Gw2.dat`, so the public
repository does not include them. Without them these cases skip as missing data;
`GW2_TEST_AMAT_DIR` points them at a copy of the folder elsewhere (`gw2dat_cli amat
<id> --out-dir` writes the `.bgfxsh` files, one folder per material). A folder that is
there but is missing a file fails the case.

The curated entry ids they assert against are in
`docs/research/curated-test-ids.txt`. They are
**fileIds**, each with the type it must be: a fileId survives game patches,
while a baseId (MFT index + 1) moves with every patch that reorders the archive.
Real-data tests resolve a fixture through `FIXTURE_ROW` in
`tests/framework/gw2_fixture.h`, which fails the test, naming the fileId and
both types, when the fileId is missing or is not the expected type.

## Verification gates

`tools/gate/run_gate.ps1` runs the whole suite at one commit and writes a report
(`gate-report.md` and `gate-report.json`). It exports the commit with `git archive`
into a new folder, configures the `debug` preset in a fresh build tree there, builds
it and runs CTest, so uncommitted changes and ignored files are not tested. The exit
code is 0 for pass, 1 for fail and 2 when the gate could not run.

**Data-free gate** (the default): no game data reachable. The `GW2_TEST_*` variables
are cleared and the fixtures do not look in their default places either, so a run
inside a checkout with a `dumps/` folder stays data-free. Data and opt-in skips are
expected; anything else that skips fails the gate.

```powershell
powershell -ExecutionPolicy Bypass -File tools\setup\fetch_externals.ps1 -Dest C:\path\to\external
powershell -ExecutionPolicy Bypass -File tools\gate\run_gate.ps1 -ExternalDir C:\path\to\external
```

**Real Data gate**: every test against your own data. It needs all five inputs; only
opt-in skips are expected.

```powershell
$env:GW2_TEST_DAT        = 'C:\...\Guild Wars 2\Gw2.dat'
$env:GW2_TEST_INDEX_DB   = 'C:\...\dumps\index\gw2_index.db'
$env:GW2_TEST_TEMPLATE   = 'C:\...\dumps\packfile\gw2_packfile.json'
$env:GW2_BINK_DLL        = 'C:\...\dumps\binaries\bink2w64.dll'
$env:GW2_TEST_ARCDPS_LOG = 'C:\...\arcdps.cbtlogs\<boss>\<log>.zevtc'
$env:GW2_TEST_AMAT_DIR   = 'C:\...\amat'   # only for a tree without tests/data/amat
powershell -ExecutionPolicy Bypass -File tools\gate\run_gate.ps1 -Mode realdata -ExternalDir C:\path\to\external
```

Use a copy of the index, not the one castlemist has open. Close the game: it locks
the archive.

Useful options: `-Rev <commit>` tests another commit, `-OutDir` picks the report
folder (it must not exist; the default is `build/gate/<mode>-<sha>-<time>/`),
`-TempDir` the folder under which the run makes its own `TMP`/`TEMP` (keep it short,
at most 100 characters with the run's own child folder, and outside every castlemist
checkout), `-CleanOnPass` removes the source export and build tree after a pass,
`-Jobs` sets the parallelism, and `-AllowDeviceSkips` accepts "no D3D11 device"
skips on a machine without one. `-InPlace` tests the working tree instead; its
report is marked diagnostic.

Every library in `external/` must match `tools/setup/externals.lock.json`; a
copy fetched with `fetch_externals.ps1 -Dest` into its own folder does. The report
records the commit, the toolchain and MSYS2 packages, each library's digest, the
real-data inputs, and every suite's pass, fail and skip counts with each skip's
reason.

## Headless hooks

Anything needing a device, a window or a sound card is verified by running the
application with an environment variable set, then reading the dump it writes.
The full table is on `castlemist::core::env` in `include/castlemist/core/env.h`; the ones
used most:

```bash
GW2_AUTOLOAD=291977 ./build/debug/bin/castlemist.exe
```

Add `GW2_GAMESHOT=1` to also write `shot_game11.bmp` from the "Game 1:1" bgfx
view; `GW2_ORBIT=yaw,pitch` (radians) turns both views the same way.

Others, same shape: `GW2_GIZMOTEST=1` exercises gizmo hit-testing,
`GW2_CLOTHTEST=1` dumps rest/draped/wind BMPs, `GW2_SCENE=181140
GW2_SCENEGAME=1` loads a map with the game's own shaders, `GW2_AUDIOTEST=2861`
probes and plays an entry into `audiotest.txt`, and
`GW2_PARSETEST=118599,119671` runs the summary parsers into `parsetest.txt`.

### The Map window

`GW2_MAPWIN=<map fileId>` loads the dat (`GW2_DAT`, as `GW2_AUTOLOAD`), opens
the Map window on that map, waits until every model is loaded or has failed and
the collision index is built (at most 600 s), renders one 1280x720 frame, writes
one stats line to `mapwin.txt` in the dump directory, and quits. The line includes
the UI-thread time of each `add_models` batch (`add_batches`, `add_ms_median`,
`add_ms_max`), and the material fields: `shading` (`materials` or `geometry`),
`time` (the material clock, seconds), `textures`, `textureMB` (GPU size, all
mips), `texturesFailed`, `animated` (placements playing a clip),
`unresolvedClips` (placements with an `animSequence` that names no clip of
their model, or whose model has no skin), `chunksUntextured` and
`materialsUntextured` (draws that fell back to the plain look), `waterPreset`
(1 when the water is drawn from an env preset) and `animRect` (see
`GW2_MAPWIN_FOCUS`; `-1,-1,-1,-1` when none). If the window is closed before the
capture, the line says so with `ok=0`. The window is a normal desktop window: input given to it during the
run (a key press, a drag) moves the camera that the capture uses. `GW2_MAPWIN_SHOT=<bmp>` picks where the frame
goes (default `shot_mapwin.bmp` in the dump directory).

Three more hooks steer the capture:

- `GW2_MAPWIN_SHADING=geometry` draws in the plain look (sub-project 2's). The
  default is `materials`.
- `GW2_MAPWIN_TIME=<seconds>` freezes the material clock at that time (0 is
  honoured). Without it the clock runs and the capture is not repeatable.
- `GW2_MAPWIN_RUN=<seconds>` lets the map run on that long, 60 pictures a
  second, before the shot: particles only move while the clock does. With
  `GW2_MAPWIN_TIME` the shot is at the two added. Two shots at the same place
  with different seconds, `GW2_MAPWIN_EFFECTS=on` and
  `GW2_MAPWIN_WIND=on` or `off` show what the wind carries. The stats line has
  `wind=<x>,<y>,<z>`, the way it blew in the shot, units a second.
- `GW2_MAPWIN_EFFECTS_MAX=<n>` times the shot's picture in turns with one that
  has at most that many particles: `bench_most_ms`, `bench_fewer_ms`
  (CPU/GPU/wall), `bench_most_mcycles` (millions of processor cycles of the UI
  thread, with/fewer), `effects_mcycles` (the same of the effects alone, which
  other programs disturb least) and `particles_most`. The shot itself is as
  ever. With `GW2_MAPWIN_WIND=on` written out there is `effects_wind_mcycles`
  too, with and without the wind.
- `GW2_MAPWIN_FOCUS=animated` frames the nearest playing animated placement
  instead of the whole map, and `animRect` is that placement's screen rectangle
  `x0,y0,x1,y1` (conservative when a corner is behind the camera). Two runs
  with different `GW2_MAPWIN_TIME` and the same focus can be compared inside
  that rectangle to prove that something moved. `animatedclear` frames the
  same placement from the same distance, but looking 15 degrees down from one
  of eight headings whose sight line to it hits no collision (as `zonetree`
  chooses). The steep whole-map direction `animated` steps back along often
  puts a roof or a hill in front of the prop.
- `GW2_MAPWIN_FOCUS=prop:<model fileId>[:<n>]` stands where the prop list flies
  to for that model's placement number n (0 = the first in the map's order).
  Good for before/after pictures of one prop. The stats line has
  `swappedProps` (loaded placements drawn with their own textures) and
  `swapSets` (the distinct model + texture sets they make).
- `GW2_MAPWIN_FOG=on|off` sets the map window's Fog toggle (default on). It
  turns off every look's fog: In-game's game-shader fog (`GameFog` zeroed,
  so `VSCalculateFog` weighs nothing) and the Materials and Geometry distance
  fog. A headless run never reads or writes the saved `MapWindowFog`
  preference. The stats line adds `fog=0|1`, and for the animated props on
  their skinned game shaders `shaderSkinned`, `shaderSkinModelsFailed` and
  `shaderSkinModelsUnskinned`.
- `GW2_MAPWIN_FILTER=on|off` sets the map window's Filter toggle (default on):
  the game's colour filter over the In-game look. A headless run never reads
  or writes the saved `MapWindowFilter` preference. The stats line has
  `filter=<draw calls>`, 0 when nothing was filtered.
- `GW2_MAPWIN_WIND=on|off` sets the Wind toggle (default on; the saved
  `MapWindowWind` is not read or written). The stats line has
  `plantsMoved=<n>`, the parts of plants drawn in the wind; 0 when all stand
  still. Two shots at two `GW2_MAPWIN_TIME`s show what moves. With `on` written
  out, `bench_wind_ms` and `bench_nowind_ms` (CPU/GPU/wall medians) time the
  frame with and without the wind in short turns of one run, so other work on
  the PC weighs on both alike.
- `GW2_MAPWIN_EVENT=on|off` sets the Event weather toggle (default off; the
  saved `MapWindowEventWeather` is not read or written). The stats line has
  `eventWeather=0|1`, or -1 on a map without a second kind of weather, and
  `skyMB=<MB>`, the graphics memory of the sky's pictures, cards and clouds.
  `billboards=<n>` counts the placements in the frame with bones that turn to the camera or swing, `springs=<n>` those whose
  bones moved on.
- `GW2_MAPWIN_SHADOWS=on` draws the map's baked sun shadows; the picture is taken once
  they are in. `mapwin.txt` then has `shadows=1`, `shadowMB=` and `shadow_s=` (the reading).
  A headless run never reads or writes the saved `MapWindowShadows` choice.
- `GW2_MAPWIN_MIRROR=off` draws shiny things with the plain grey they mirrored before the map's own pictures were
  used, for a picture to compare with. `bench` times the frame with and without the pictures in short turns
  (`bench_mirror_ms`, `bench_nomirror_ms`: CPU/GPU/wall medians). The stats line has `mirrorPoints=` (points of the
  map with pictures), `mirrorPoint=` (the one used, -1 for none), `mirrorMaterials=`, `mirrorMB=` and `mirrorMs=`.
- `GW2_MAPWIN_FOLIAGE=off|colliders|all` sets the Foliage layer (spec
  `2026-10-16-world-foliage-design.md` D6): off, or on with that sub-mode. The
  default, as in a new window, is `all` with `shader` and `ingame` and
  `colliders` with the other looks. A headless run never reads or writes the
  saved `MapWindowFoliage` preference.
- `GW2_MAPWIN_SIZE=<w>x<h>` sets the frame's size (1280x720 otherwise; at most
  8192 each way), to compare with a picture of the game pixel for pixel.
- `GW2_MAPWIN_FOCUS=zonetree` frames the Collider zone instance nearest the
  start camera (the whole-map view) from 4x its world-sphere radius, turns the
  Collision layer on, and reports the sphere's screen rectangle as `treeRect`
  (`-1,-1,-1,-1` without this focus; `0,0,0,0` when it is off the surface).
  The camera looks 15 degrees below the horizon from the first of eight
  headings, starting at the start view's, whose sight line to the tree hits no
  collision. Stepping back along the steep whole-map view lands behind
  hills and the map-edge walls, whose collision then fills the shot.
  Compare a shot with `GW2_MAPWIN_FOLIAGE=off` against one with `colliders`
  at this focus: off shows the bare trunk colliders, on shows each inside its
  tree.
- `GW2_MAPWIN_FOCUS=foliage` stands 150 units above the ground in the
  foliage tile at the 90th percentile of placed zone instances (a p90 view for
  the budgets), looking 8 degrees down along the densest of eight headings
  (`foliage_focus_view`). `foliagemax` takes the densest tile, and `forest`
  the densest tile of Collider instances (a ground-level view into the trees).
- `GW2_MAPWIN_FOCUS=water` stands 2500 units out over the water, 500 above
  it, looking back 15 degrees down at the shore of the 8000-unit height-grid
  cell nearest half under the water plane (more props break ties;
  `WorldView::focus_water`). `GW2_MAPWIN_WATER=materials` keeps In-game on the
  Materials preset water (the before shot of map-game-look-plan.md §7). The
  stats line adds `waterGame` (last frame drew the water on its game
  material), `waterGameState` (0 none asked, 1 waiting for textures, 2 ready,
  3 failed), `waterReflDraws`, `waterMB` (mesh and targets) and
  `bench_nowater_cpu_ms` / `bench_nowater_gpu_ms` (the bench frames with the
  Water layer off).
- `GW2_MAPWIN_FOLIAGE_SCALE=<x>` sets `foliageDistanceScale`. The cull also
  multiplies every fade range by the client's factor at graphics quality 2
  (1.5, `foliageFadeQuality`), so 0.6667 reproduces the stored ranges.

The foliage fields of the stats line (spec D6 "Stats"): `foliageInstances`
(zone instances in the scene), `foliagePlaced` (those whose model has
arrived), `foliageVisible`, `foliageDraws`, `foliageKtris`, `foliageTiles`
(grid tiles kept by the cull), `foliageCapped` (instances past
`foliageMaxVisible` 20 000), `foliageCullMs` (CPU ms of the cull and
bucketing, last frame), `zoneTrees` (Collider instances), `zoneUnlinked`
(havk zoneModels entries without a model), `shaderFoliage` (foliage drawn in
the Materials look under Shader), `treeRect` (above), and `foliage`
(`off`/`colliders`/`all`), `foliageFadeQuality` (the fade factor above). Also: `set_world_ms` (the UI thread's
`WorldView::set_world`, which takes over the worker-built FoliageGrid and
its draw data),
`foliage_grid_s` (the grid build on the world worker), and
`bench_nofoliage_cpu_ms` / `bench_nofoliage_gpu_ms` (median/max of the same
`GW2_MAPWIN_BENCH` frames with Foliage off; `bench_*_ms` minus these is the
foliage's cost; 0 when Foliage is off).

To see which part of a picture costs what, set `GW2_MAPWIN_PARTS=<file>` too:
a table is added to that text file, with and without the plants. `cpu_ms` is
the processor's time for the part, `gpu_work_ms` the graphics card's own work,
and `gpu_seen_ms` the time from the card's first to last mark, waiting for the
processor included. A part whose `gpu_seen_ms` is far above its `gpu_work_ms`
waits for the processor. Then come draw calls, buffers written, materials set,
triangles (thousands) and how many screens full of pixels were drawn. The times
cost a little themselves, so `bench_cpu_ms` is the number to compare builds by.
Use a release build and the same view, and run old and new in turns.

The dump directory is not created for you; `dumps/mapwin` must already exist.

```bash
GW2_DAT="<Guild Wars 2>\Gw2.dat" GW2_DUMP_DIR=dumps/mapwin \
GW2_MAPWIN=192711 GW2_MAPWIN_SHOT=dumps/mapwin/queensdale.bmp \
  ./build/debug/bin/castlemist.exe
```

The struct template is found by climbing from the exe's directory (up to the
repository's `dumps/packfile/`) and from the working directory, so run it from
the repository root or leave the build tree in place.

Loading dominates the run. Measured 2026-10-14, debug build, against the
2026-10-14 client (the stats line in `mapwin.txt`; "total" is world +
collision + all models):

| map | fileId | models loaded/failed | models s | total s | collision tris (incl. terrain) |
| --- | ------ | -------------------- | -------- | ------- | ------------------------------ |
| Queensdale | 192711 | 2146/35 | 155.7 | 162.6 | 2,078,522 |
| Lion's Arch | 191000 | 1651/48 | 174.8 | 182.6 | 4,939,935 |
| Spirit Vale | 1151420 | 380/12 | 60.0 | 65.0 | 2,529,506 |

Lion's Arch was measured before the loader shared one dat (R13); the other two
rows were measured after. Each prop's dat lookup was a linear MFT scan and its
textures were decoded and then discarded, which is why props streamed in slowly.

Sub-project 3 fixed both (fileId lookup is a binary search over the sorted MFT
lists; models are prepared on the workers and textures decoded once, capped at
512 px). Measured 2026-10-15 at the end of sub-project 3, debug build,
Materials shading, one map at a time (Task 16):

| map | fileId | models s | total s | add_models ms median / max | textures | texture MB | chunksUntextured | animated | unresolvedClips |
| --- | ------ | -------- | ------- | -------------------------- | -------- | ---------- | ---------------- | -------- | --------------- |
| Queensdale | 192711 | 8.08 | 28.05 | 0.74 / 13.08 | 1124 | 624 | 0 | 267 | 2 |
| Queensdale, `GW2_MAPWIN_SHADING=geometry` | 192711 | 9.64 | 27.13 | 0.81 / 14.86 | 1124 | 624 | 423 | 267 | 2 |
| Lion's Arch | 191000 | 8.03 | 21.37 | 0.81 / 48.30 | 1301 | 761 | 0 | 294 | 134 |
| Spirit Vale | 1151420 | 3.65 | 16.92 | 0.81 / 9.68 | 547 | 361 | 0 | 106 | 10 |
| Spirit Vale, `GW2_MAPWIN_TIME=2.5` | 1151420 | 4.29 | 17.57 | 0.83 / 33.12 | 547 | 361 | 0 | 106 | 10 |

`texturesFailed` is 0 on every run. Against the targets: Queensdale models in
8.08 s against the sub-project 2 figure of 155.7 s (target: well under), and
its largest `add_models` batch 13.08 ms against 50 ms (pass; Lion's Arch's
48.30 ms and Spirit Vale's 33.12 spike show batch time is noisy, and nothing
was changed to chase it). Spirit Vale's `animRect` differs between time 0 and
time 2.5 in 10,431 pixels (by more than 8/255), so the props really move.

Two results to read with care. The plan's luma-variance check (Materials
against Geometry on Queensdale, ratio above 1.5) **failed as a metric**: the
ratio was 0.296 (272.5 against 920.4), because the Geometry look's bright white
props on pink-grey terrain against a dark sky have more luma variance than dark
textured terrain. It says nothing about texturing. "Textured" is shown by
`chunksUntextured=0`, the texture counts and the viewed screenshots. And
Lion's Arch has `unresolvedClips=134`, against 2 and 10 on the other maps; the
cause is not found (an open finding).

GPU texture memory is 620 to 760 MB at the 512 px cap on the two big maps
(361 MB on Spirit Vale). Interactive input (fly, walk, pick, the layer
toggles, the Materials and Motion toggles, the prompt) has only been exercised
by this capture and the unit tests, not driven by hand.

Lighting and tone-mapping knobs (`GW2_LIGHT`, `GW2_POSTEXP`, `GW2_POSTGAMMA`,
`GW2_AUTOEXP`, ...) are for eyeballing a change, not for assertions.

## World export

`gw2dat_cli world-export --out-dir <dir>` writes a map as a cell folder
(`manifest.json`, `cells/*.glb`, `models/`, `textures/`, `sky/`), then, when
Blender is found, one `.fbx` per `.glb` (`--no-fbx` skips that step; `world-fbx
--dir <dir>` runs it alone). Spec:
`docs/superpowers/specs/2026-10-15-world-export-design.md`, with its
amendments at the end.

```bash
ctest --preset debug -L blender                 # the Blender ctests (4.1 or newer)
ctest --preset debug -R "world_manifest|world_fixture"   # the Python ones, and the fixture
python tools/world/test_validate_manifest.py    # the validator's own tests
python tools/world/validate_manifest.py <dir> --plan   # schema, files, and the Unity dry-run PLAN line
```

- **Blender ctests** (`blender_probe_*`, `blender_skinned_probe_*`,
  `blender_world_import*`, `blender_world_to_fbx`, `blender_world_fbx_*`) run
  `tools/blender/castlemist_world.py` headless on the synthetic fixture that
  `cm_world_export_fixture` writes. They are skipped when CMake finds no Blender
  4.1 or newer (`$BLENDER`, PATH, then `C:/Program Files/Blender Foundation`).
  `blender_world_import_load` checks that each file is loaded into a scene that
  shows nothing yet; without that a big map takes longer with every model. For
  other work on the importer's speed, `tests/blender/compare_world_import.py`
  dumps everything two imports made and compares them (use the same `-t` for
  both: Blender orders a mesh's edges by its thread count).
- **Python ctests** (`world_manifest_validate`, `world_manifest_plan`,
  `world_manifest_selftest`, `world_manifest_unit`) need Python 3. The C++
  fixture test is `cm_test_exportgltf` (`world_*`).
- **Dat test** (`cm_test_dat world_export_dat.`): exports Spirit Vale (1151420)
  and checks it against the `WorldScene` (about 65 s, 1.7 GB, removed after).
  It needs `GW2_TEST_DAT` and `GW2_TEST_TEMPLATE`, and the game must be closed:
  a running Gw2-64.exe locks the dat. `world_export_dat.measure` prints the
  three-map measurements and runs only with `CM_WORLD_EXPORT_MEASURE=1` (about
  10 GB, 5 minutes).
- **Manual checklists.** Unity: `tools/unity/CHECKLIST.md` (items 1 to 3 run in
  batchmode; items 4 to 11 need the editor in a VRChat 2022.3 project with
  Poiyomi Pro 10 or 11). Blender: `castlemist_world.py --import <dir> --verify
  [--save x.blend]`, then a Cycles render at the spawn and the timeline. The
  results, with dates, are in the spec's amendments.
- Keep the output folder path short: Windows image paths over 260 characters
  fail to write.

## World foliage

Zone foliage (spec `docs/superpowers/specs/2026-10-16-world-foliage-design.md`
and its amendments): the `zon2` decode, the scatter rule, the Map Window's
Foliage layer, the export's `foliage/` records and `terrain/` tiles, and the
importers' foliage options. The Map Window hooks (`GW2_MAPWIN_FOLIAGE`,
`GW2_MAPWIN_FOCUS=zonetree|foliage|foliagemax|forest`, `GW2_MAPWIN_FOLIAGE_SCALE`)
and the stats fields are under [The Map window](#the-map-window).

```bash
ctest --preset debug -j1                       # everything; run it serially
ctest --preset debug -R "world_manifest"       # validator, --plan lines, terrain and density plans
ctest --preset debug -R "blender_world_import" # foliage instances, density, colliders
python tools/world/test_validate_manifest.py   # includes fmix32 vectors and the density rules
dotnet run --project tools/unity/Tests~ -- <export dir>   # Unity-free planner and readers
```

- **Unit tests (no dat).** `cm_test_world` (`zones.*`, `scatter.*`: the flag
  walk, anchor link, scatter rule and tiling tables), `cm_test_render`
  (`foliage_grid.*`: grid, cull, fade, batch), `cm_test_ui` (`map_window.*`
  foliage and control-id tests), `cm_test_exportgltf` (`unity_terrain.*`,
  `world_foliage.*`, `world_lods.*`, `world_materials.*`), and the Python and
  Blender ctests above. The synthetic fixture's PLAN lines are in
  `tools/unity/CHECKLIST.md` item 1.
- **Dat tests** need `GW2_TEST_DAT` and `GW2_TEST_TEMPLATE` and a closed game.
  Beside the existing `world_dat.*`: `world_dat.zon2_reads_three_maps`,
  `zones_phase1_acceptance`, `zones_every_collider_has_a_tree`,
  `zones_hull_in_model`, `zones_hypotheses` (prints), `zones_scatter_samples`
  (writes a CSV to `$CM_ZONE_SAMPLES`, skipped without it), and
  `world_export_dat.spirit_vale_foliage` (284 collider trees, records equal
  instances, 32 check points exact, validator OK). `world_export_dat.measure`
  (`CM_WORLD_EXPORT_MEASURE=1`) also prints the foliage, unityTerrain, LOD and
  shared-material lines; the three maps' numbers are in the spec's 2026-10-18
  amendment.
- **Known failures.** `cm_test_dat` has 11 failures from curated ids that
  predate this work. The ripper ctests need `gw2_packfile.json` next to the
  exes in `build/debug/bin`. Check that no stray `dumps/index/gw2_index.db`
  appears (only `.gitkeep` belongs there).
- **Export flags.** `gw2dat_cli world-export --out-dir <dir> [--foliage
  off|colliders|all] [--no-unity-terrain] [--sky-approx] [--no-fbx]`. Records
  and tiles are checked by `python tools/world/validate_manifest.py <dir>
  [--plan --mode mesh|terrain --foliage off|colliders|trees|all
  --foliage-density 0..1 --foliage-distance 0.1..2]`.
- **Unity batchmode** (2022.3.22f1; see `tools/unity/CHECKLIST.md`):
  `-executeMethod Castlemist.BatchEntry.ImportWorld -castlemistWorld
  Assets/<export> [-castlemistTerrain mesh|terrain] [-castlemistFoliage ...]
  [-castlemistDensity d] [-castlemistDistance D] [-castlemistQuest]
  [-castlemistExpectShader "<name>"] [-castlemistStrict]
  [-castlemistScreenshot <png>]`. The log
  carries `PLAN`, `FOLIAGE_TREES`, `FOLIAGE_PATCHES`, `TERRAIN_CHECK`,
  `TERRAIN_FILES`, `TERRAIN_TREES`, `LODS`, `MATERIALS`, `LOOKS`, `SHADER` and
  `POIYOMI_MATERIALS` lines; `BatchEntry.LockProbe` locks and unlocks a few
  materials with ThryEditor. Items 14 to 18 and the VRChat upload need the
  editor and have not been run.
- **Unity Start Here window** (2022.3.22f1, batchmode):
  `-executeMethod Castlemist.SetupCheck.Batch` prints one `SETUP <id> <state>`
  line per setup row and `SETUP ready=<bool>`;
  `Castlemist.SetupCheck.BatchUseLightProbes` runs the light probe fix;
  `Castlemist.ModelSetup.Batch -castlemistModel Assets/<folder>/<name>.fbx`
  sets up one exported model and ends with `MODEL_SETUP OK` (exit 0) or
  `FAIL` (`slotsMissed` counts .fbx material slots the GW2 materials did not
  reach). The package must compile in a fresh project with nothing else
  installed (copy `Castlemist` into `Assets` first, then add Unity UI and Post
  Processing): Unity UI code needs `CASTLEMIST_UGUI`, Post Processing code
  `CASTLEMIST_PPV2`, both asmdef version defines.
- **Unity package tarballs and VPM zips:** `python tools/unity/make_vpm.py`
  writes `build/release/unity/com.castlemist.unity-<version>.tgz` and `.zip`,
  the same for `com.castlemist.avatar`, and adds the version to the VPM listing
  `docs/vpm.json` (published at `https://spjinx.github.io/castlemist/vpm.json`;
  a released version is never rewritten). Each file gets a `.meta` with a fixed
  GUID. `cmake --build --preset release --target unity_packages` makes the same
  archives without touching the listing; `make_vpm.py --check docs/vpm.json`
  validates the listing (the docs workflow runs it). At release, run
  `make_vpm.py --verify docs/vpm.json build/release/unity`: it passes only on
  complete, consistent outputs. Both zips must be there and match the listing;
  the tarballs may both be missing (a zip-only upload), but one alone fails, and
  each must hold the same files as its zip (same names under `package/`, each
  once, same kind, same bytes). Then upload both `.zip` files by
  hand to the GitHub release `v<version>` (the listing's URLs point there).
  No workflow builds or uploads them. Transfer profiles with your own paths go
  in `<project>/UserSettings/Castlemist/TransferTargets`; only
  `TransferTargets/example.json` ships (nothing else in that folder or its
  subfolders, in any letter case, whatever git ignores). `make_vpm.py` builds
  in a new staging folder and changes `build/release/unity` and the listing
  only when the listing accepts the new archives. A destination that is a
  folder, or one that would change and is read-only or held open, stops it
  first, with nothing changed (the checks only look; no file is renamed, so
  names keep their letter case). Then
  each changed file is replaced in one step, the listing last; files with the
  same bytes are left alone. It never moves or deletes a file it did not make
  (no backups, no `.old` files). This is not all or none: if a replacement
  still fails or you press Ctrl+C, it lists which files are new and which are
  old, and keeps the staging folder. `--verify` fails while the zips, tarballs
  and listing do not agree, and passes again once a rerun completes the set.
  The `make_vpm` ctest checks all of this. The release zip carries the tarballs in `tools/unity/`. Check one with Package Manager's **Add package from
  tarball...** in a fresh project. The avatar package depends on
  `com.castlemist.unity` (same version), so add the Castlemist tarball first;
  added alone, Package Manager refuses it. Install orders to check: core only;
  core + avatar; both with the VRChat Avatars SDK and no VRCFury; core with the
  VRChat Worlds SDK.
- **Blender.** `castlemist_world.py --import <dir> --verify [--foliage
  off|colliders|trees|all] [--foliage-density f]` prints `FOLIAGE_OBJECTS`,
  `FOLIAGE_INSTANCES`, `FOLIAGE_KEPT` and `FOLIAGE_MATRIX_MAX_ERR`. Parallel
  Blender runs on one export no longer collide: the temporary files carry the
  process id (`*.castlemist_tmp<pid>.glb`). The visual check (view the scene, one Cycles frame
  at the spawn) has not been run.
- **Scratch paths and disk.** A Spirit Vale export is about 1.7 GB and a full
  Queensdale one more; a Unity project with Poiyomi is 3 to 4 GB. Keep exports
  under a short path and delete them after.

## The whole game file

`tools/sweep` runs every kind of entry of a real `Gw2.dat` through its reader, and models, NPCs and armor sets
through the `.glb` export. It writes one line per entry: what is wrong, the time, the memory. A crash or a hang
costs one entry. Run it before a release (configure with `-DCASTLEMIST_SWEEP=ON`, build `gw2sweep`):

```
python tools/sweep/sweep.py --exe build/debug/bin/gw2sweep.exe --dat Gw2.dat --index gw2_index.db ^
       --template dumps/packfile/gw2_packfile.json --work <scratch folder> --types MODL --per-type 6000
```

`--mode glb`, `npc` or `armor` does the exports. Codes that are the game's own: `FLAT` (a one-colour picture),
`MATERIAL_RANGE` (a mesh without a material: an editor helper), `MATERIAL_OTHER_SET` (its material is only in another
set of the model), `CLOUD_MATERIAL`, `EMITTER_RANGE`, `HUGE_CLIP` and `BIND_OFF` (stored so), `GLB_zero-normal`,
`NO_PREVIEW` on an empty sound bank or page list.

All 201,165 models take about 3 to 4 hours with `--jobs 6` on a busy PC. The run can be stopped at any time: the same
command goes on where it stopped. `--lods` writes only the last column, how a model stores its levels of detail
and which meshes look like a low-detail copy of others (`tools/sweep/lod_copies.h`): all models in about 5 minutes.

## Adding a test

1. Put it in the suite for the layer that owns the behaviour.
2. If it needs a layer's internal header (`internal.h`, `detail/state.h`,
   `detail/app_state.h`), add the layer to that test's `PRIVATE_HEADERS` in
   `tests/CMakeLists.txt` -- it is already set up for `extract`, `render` and `ui`.
3. Prefer a synthetic fixture built in the test to a captured blob: the
   interesting cases (a 64-bit-pointer packfile, a truncated array, a chunk
   whose declared size runs past the buffer) are hard to find in real data and
   trivial to write by hand.
4. Say **why** in a comment when the assertion encodes a fact about GW2 rather
   than about the code. "Reading a 64-bit blob as 32-bit yields zero-length
   arrays instead of an error" is the reason that test exists.
