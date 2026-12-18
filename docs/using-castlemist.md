# Using castlemist

A tour of the window, the menus and the command line, for after
[getting-started.md](getting-started.md). Each section says which data file
(if any) the feature needs.

## The window

```
+----------------------+------------------------------------+------------------+
| search + filters     | Compressed | Decompressed |         | archive info     |
|                      | Structure  | Preview              | selected entry   |
| file list            |                                    | index record     |
|  # Base ID File IDs  |   preview of the selected entry    | model details    |
|  ... Type  Name      |   (image, 3D view, audio, text)    | Game content     |
+----------------------+------------------------------------+------------------+
| status bar                                                                    |
+-------------------------------------------------------------------------------+
```

Drag the splitters between panes to resize them; drag column edges in the list
to resize or hide columns.

### The file list (left)

One row per asset in the archive.

| column | meaning |
| ------ | ------- |
| **Base ID** | the asset's number in the archive. Most ids you'll see quoted are base ids |
| **File ID(s)** | the other numbers the game uses to reach the same asset |
| Offset, Size, Uncompressed, Comp | where and how it's stored |
| **Type**, **Container** | what it is, e.g. `texture`, `packfile / MODL` *(needs the index)* |
| **Name** | the in-game name of what uses it, `(+N)` if more things share it *(needs the content map; fills in fully after **Download all game names**)*. A grey name starting with `~` is a guess (below) |

Click a column header to sort by it; click again to reverse. Guessed names sort
after real ones and before blank rows.

### Guessed names

Most models are not the asset of any item, skin or other object the API names,
so a real name would leave their row blank. For those, castlemist guesses a
short label from the model itself and draws it in grey with a `~` in front.
The first clue that gives something wins:

| guess | based on |
| ----- | -------- |
| `~ bow` | an artist's material or mesh label inside the file (tool names like `polySurface` or `lod` are ignored) |
| `~ like: Verdant Bow` | another model that shares textures few other models use, and that a skin or mount skin names |
| `~ bow (like: Verdant Bow)` | both: the label, and the model it looks like |
| `~ prop from Lion's Arch`, `~ prop in 4 maps` | the maps that place the model |
| `~ worn piece (female body rig)`, `~ rigged model (146 bones)`, `~ large prop` | its rig and size |

A model with no clue gets no guess rather than filler. Select a model to see
its guess in the info panel's **Name guess** section, with what it was based
on, or why there is none.

Guesses are hints, never names: they are not saved in `content_names.tsv`, not
found by the name search, and not written into exports. The list guesses only
rows the index says are models, and nothing while the content map is being
built.

The "like:" and "prop" clues come from the index. An index built before 0.5.0
does not have them; the status bar says so once, and the info panel says it
for the selected model. Build the index again over the same file (**File >
Build Index DB from .dat...**) with the struct template loaded, or run
`gw2index --template ...`: only models and maps are read again, which took
about a minute and a half on a fast SSD.

### Searching

The box at the top left:

| type | finds |
| ---- | ----- |
| a name or part of one (`astralaria`, `20 slot`) | every asset used by something with that in its name |
| a number (`477426`) | that base id |
| a number with **By File ID** ticked | that file id |

Press **Search** or Enter; **Clear** resets the search and the filters.

With the index loaded, three boxes under it filter by **type**, **container**
and **content** (e.g. "Rigged - has SKEL" for models with a skeleton). They combine with the search
box.

### The middle tabs

| tab | shows |
| --- | ----- |
| **Compressed** / **Decompressed** | the raw bytes, before and after decompression, as hex |
| **Structure** | the parsed fields of a packfile, named *(needs the struct template)* |
| **Preview** | the entry itself: image, 3D model, map, sound, video or text |

### Previews

- **Textures:** zoom with the wheel; toggle the alpha channel.
- **Models** *(struct template)*: drag to orbit, wheel to zoom. The toolbar
  switches between shaded, plain and wireframe, shows the skeleton, plays
  embedded animations, picks LODs and submeshes, toggles cloth, and moves the
  model with the gizmo (**Move / Rotate / Scale**). **Textures** lists every
  texture the model uses. **UV Map** shows a submesh's UV layout. **Game 1:1**
  renders with the game's own shaders (in the prebuilt release; a build from
  source needs the bgfx libraries from `fetch_externals.ps1 -WithBgfx`).
- **LOD levels:** with **All submeshes** picked, the LOD box lists the model's
  levels (**LOD 0**, **LOD 1**, ..., and **Far stand-in** / **Far stand-in 2**,
  the simple meshes the game swaps in at a distance) and shows one at a time.
  **Side by side** draws every level in a row, spaced by size, to compare
  them. With one submesh picked, the box lists that submesh's own levels.
  **Game 1:1** has no level picker: it hides the stand-ins that would sit on
  top of the full-detail meshes, and its status line says how many it hid.
- **Materials** (model toolbar): an editor-style window for the materials
  **Shader** mode draws with, using only the game's own shaders and textures.
  Previews are spheres drawn with each material's real shader.
  - **Mesh Renderer**: one slot per material. Drag a material from the
    browser onto a slot, or press the slot's target button and double-click one.
  - **Inspector**: **Shader** picks the AMAT and its default or blended effect;
    **Textures** take any texture (click a slot, or drop one on it);
    **Properties** are the shader's uniforms (drag to scrub; right-click to
    revert or show as a colour).
  - **Browser**: every material and texture seen this session, with search.
    **Add model** / **Add texture** bring in more by file id.

  A blue bar marks what is edited. Edits stay with the model for the session
  and survive dye picks; **Save...** / **Load...** keep them as JSON. Full,
  Plain and **Game 1:1** are not affected.
- **Maps** *(struct template)*: the map's placed props (terrain and water
  aren't drawn yet); drag and zoom like models.
- **Sounds:** play, seek, and pick a clip in multi-sound banks.
- **Videos:** cinematics play *(needs `bink2w64.dll`, see getting-started §9)*.
- **String tables:** each record's text; encrypted ones are marked rather than
  shown as garbage.
- **Content packs (cntc):** a browser of the game's content database. Pick a
  **type** (Item, Skin, Map, ...), then an **entry** (with its **Name** and
  **API id**), then one of its **assets** to preview it.
- **Star fields (STAR):** a sky's stars, each drawn with its own sprite from
  the atlas the file names, added together as the game does. **Dome** shows the
  sky seen from below (zenith in the centre, horizon on the rim, north up, east
  left); **Panorama** unrolls it (N, E, S, W from left to right, horizon at the
  bottom). **Grid** adds altitude/azimuth lines and **Size** scales the stars.
  Hover a star for its index, azimuth and elevation, atlas rectangle and a zoom
  of its sprite. **Export CSV...** writes every star; **Open atlas** opens the
  atlas texture. A file that does not read shows why instead.

### The right-hand panel

Everything known about the selected entry: archive header, the raw record, what
the index recorded (true type, real sizes, whether its compression flag is
honest), model details (meshes, materials, skeleton, textures), and **Game
content**: every item, skin, map, outfit, achievement or skill that uses this
file, with its name, its chat link and the items that unlock it. For a model
nothing names, **Name guess** shows its [guessed name](#guessed-names) and what
it was based on. Select and copy any of it.

## Menus

### File

| item | does |
| ---- | ---- |
| Open .dat... | open an archive (`Gw2.dat`, or your account's `Local.dat`) |
| Open Index DB... | open a previously built index (also reopens its archive) |
| Open File... | preview a single file from outside an archive |
| Build Index DB from .dat... | build the index (getting-started §6) |
| Load Struct JSON... | load `gw2_packfile.json` from somewhere else |
| Load String Keys... | load captured string keys (`textkeys.csv`) |
| Export Compressed / Decompressed... | save the selected entry's raw bytes |
| Export glTF (Model)... | the selected model as `.glb` with its textures |
| Export glTF (Model, Baked UV Atlas)... | the same, with all materials baked into one atlas texture |
| Export for VRChat (Model)... | the selected model as a folder for Unity/VRChat: `.glb`, `.fbx` + `.blend` (needs Blender), `Textures` (Poiyomi-ready PNGs) and `materials.json`; the name you type becomes the folder name |
| Export glTF (Map)... | the selected map scene as `.glb` |
| Export Skybox (Map)... | the selected map's sky as a folder of PNGs: `sky.json`, and per sky mode (`day`, `night`, `mode2`, `mode3`) `baked/equirect.png` + six `baked/` faces, plus `skybox/` faces when the map stores its own cube; the name you type becomes the folder name; a preview first lets you pick what shows below the horizon (fade to black / white, or the game's stretched horizon) |

### Tools

| item | does |
| ---- | ---- |
| Decode Chat Link... | paste a chat link (`[&AgF+KQEA]`) to see what it encodes, resolve it to its models and textures, and jump to them. **Rebuild map** here rebuilds the content map after a patch |
| Character Ripper... | fetch and export your characters (getting-started §8) |
| Download all game names | fetch every name at once (getting-started §7) |
| Decode Token / Filename Bytes... | decode the game's packed token and filename values (research aid) |
| Map Window... | open a map in its own window to fly over or walk on (see below) |
| Data status... | whether each file an export reads is current for the open Gw2.dat (see below) |

#### Data status

The right end of the status bar says whether everything castlemist exports from
is current: **Data: up to date**, or **⚠ Data: 2 stale** in amber. Click it (or
**Tools > Data status...**) for one row per input, each with its state, why,
and a fix button:

| row | judged by | fix |
| --- | --- | --- |
| Gw2.dat | the archive on disk still has the MFT castlemist loaded (the game can patch it while castlemist is open) | reopen it |
| Index | its `dat_fingerprint` (older indexes: size + entry count) against the open dat | rebuild (only changed entries are re-read) |
| Struct template | its `source.peTimestamp` against the installed `Gw2-64.exe`, and any chunk version in the index it has no struct for | regenerate with Ghidra, then Load Struct JSON |
| Content map | the dat fingerprint stamped when it was built | Rebuild content map |
| Game names | the dat fingerprint stamped when **Download all game names** finished | Download all names |
| API keys | that the key store reads and has a key (a plain `api_keys.json` not yet moved into the encrypted store shows as stale); **Check API keys online** asks the API whether each key still works and has its scopes | Manage keys |
| Saved looks, string keys, Blender | that they are present and readable; string keys are stale when older than the last game patch castlemist saw | |

*Stale* means made for an older game build. *Unknown* means nothing records
what a file was built from, usually because it predates this check. Rebuilding
it once stamps it. The stamps live in `data_stamps.json` beside the exe.
The Character Ripper repeats any stale rows in its status line when it opens.

#### Where API keys are kept

| | |
| --- | --- |
| **Store** | `%APPDATA%\castlemist\api_keys.dpapi` |
| **Protection** | encrypted with Windows DPAPI for your Windows account (current-user scope, plus a fixed castlemist entropy string). Another Windows user, or another PC, cannot decrypt it: copying the file elsewhere does not move the keys, add them again there. |
| **File permissions** | only you and SYSTEM (an explicit, protected ACL set when the file is created; saves replace it atomically and keep it) |
| **Used by** | Character Ripper, **Manage keys...**, **Data status**, `gw2dat_cli character --key-name`, `gw2dat_cli keys` |

`character_looks.json` (saved looks, not secret) stays beside the exe as before.

**Plain-text keys (opt-in).** Set the environment variable
`CASTLEMIST_PLAIN_KEYS=1` (the app and `gw2dat_cli`), or pass `--plain-keys`
to `gw2dat_cli character` / `gw2dat_cli keys`, to keep using the unencrypted
`api_keys.json` beside the exe (the repository root for a development build).
Keys are then read from and saved to that file only; the encrypted store is
neither read nor written, and nothing is migrated or deleted.

**Moving from `api_keys.json` (once).** When `api_keys.json` exists beside the
exe and there is no encrypted store yet, castlemist copies its keys into a new
`api_keys.dpapi` and reads them back to check. The plain file is only read: it
is never changed, and no backup of it is ever made. Then:

- **In the app** (the first time the Character Ripper or **Manage keys...**
  opens in a session) a Windows message box says where the keys now are and
  asks **Delete the plain-text file now?** **No** is the default: the file
  stays where it is, castlemist uses the encrypted store anyway, and you are
  asked again the next time castlemist starts (never twice in one session).
  **Yes** deletes it.
- **In `gw2dat_cli`** (`character --key-name`, `keys`) a notice on standard
  error says the same; `gw2dat_cli keys --delete-plain` deletes the plain file.

The plain file is not deleted while it holds a key the encrypted store does
not have (the message names it): add that key with **Manage keys...** first,
or delete the file yourself. If the copy fails, nothing is deleted, the
message says why, and the plain file is not used for that session: Manage keys
and the Character Ripper's key list stay closed (so no new, incomplete store
can take its place), and the copy is tried again the next time either opens.

**Several windows or programs at once.** Every change to the keys (a save in
Manage keys, the move from `api_keys.json`, `keys --delete-plain`) takes a lock
file beside the store (`api_keys.dpapi.lock`, or `api_keys.json.lock` in plain
mode; it disappears when the change ends, also if castlemist crashes) and waits
up to 10 seconds for another castlemist or `gw2dat_cli` to finish. A **Manage
keys** window whose keys were changed by another window or program since it
loaded them refuses to save (nothing is lost), reloads the list and asks you to
make the change again. The move never writes over a store that appeared in the
meantime, and the plain file is deleted only as it was when it was compared
with the store: while that happens, neither file can be replaced. If a file
cannot be looked up or read (access denied, a disk error), castlemist says so
and does not take that for "no keys": nothing is moved, saved or deleted.
A program that does not take the lock (a castlemist build from before this
change) can still replace a store between another save's check and its
write; creating the first store and deleting the plain file are safe against
it too. Do not run an older build at the same time.

**A damaged store.** If `api_keys.dpapi` cannot be read or decrypted (damaged,
or made by another Windows user or PC), castlemist says so, leaves the file
exactly as it is and does not write over it, also not with a plain file beside
the exe. Delete it and add the keys again.

`CASTLEMIST_KEY_DIR=<folder>` moves both files (`api_keys.dpapi` and
`api_keys.json`) into that folder; the tests use it so they never touch your
real keys. **Non-Windows builds** have no DPAPI and keep the plain
`api_keys.json`, as before.

#### Map Window

A separate top-level window that loads a whole map (terrain, props, collision,
water) and lets you fly over it or walk on it. It needs an open `.dat` and the
struct template (`gw2_packfile.json`).

**Opening it.** **Tools > Map Window...** asks for a map fileId and fills in the
selected entry's when that entry is a map. There is no toolbar button in the
main window. Only one Map window is open at a time; opening another replaces it.
It is a separate desktop window (not kept above the main one), so clicking a
prop brings its preview up in the main window in front of it.

**Loading.** The terrain appears first. Props then stream in nearest-first from
wherever the camera is (the queue re-sorts as you move), on a pool of worker threads, so the view fills in
around you. A full map takes about 15 to 30 seconds in the debug build (measured
totals are in [testing](testing.md#the-map-window)); you can fly or walk the
whole time. Textures are decoded once on the worker threads, capped at 512 px,
and uploaded with each batch of models; the terrain's textures arrive on their
own thread and the terrain is drawn untextured until they land.

**Controls**

| input | does |
| ----- | ---- |
| W A S D | move |
| Q / E | down / up (fly only) |
| Shift / Ctrl | fast (x6) / slow (x0.15) |
| right-drag | look |
| wheel | change speed (fly and walk each keep their own) |
| Tab | switch walk / fly |
| Space | jump (walk only) |
| left-click | pick the prop under the cursor (a click that moves more than 4 px is not a pick) |
| F, or **Reset** | frame the whole map from above |

**Walk vs fly.** Fly is a free camera. Walk puts the camera at eye height on
the ground, with gravity, jumping, sliding along walls and stepping up low
ledges against the map's own collision, plus its terrain heightfield. Walk uses
its own speed (300 map units per second to start), not the fly speed. Walk is
available once the collision index has finished building; Tab says so in the
status line if it is not, or if there is no ground under the camera (fly over
the map first). A fall that goes too far returns you to the last safe ground.

**Layers.** The **Terrain**, **Props**, **Collision** and **Water** check boxes
show or hide each layer (the **Materials** and **Motion** toggles are described
below). Collision is off by default: it is the map's physics
mesh, 988,986 triangles on Queensdale (world_dat test output; 2,078,522 with the terrain), and uploads to the GPU only the first
time you turn it on. The water is a single plane at the stored height.

**Foliage.** The **Foliage** button draws the map's scatter layer: the grass,
plants and trees the game plants from its zone data, as instanced models that
fade out with distance. Click the button to turn it on or off (the label shows
`Foliage: Colliders`, `Foliage: All` or `Foliage: Off`); click its arrow to
choose **Colliders** (only the trees that have a collision hull, which is what
you bump into when walking) or **All** (every zone instance; about 369,000 on
Queensdale). **All** is greyed out when the map's scatter could not be
reproduced. It starts on, in Colliders mode. The status line shows `fol V/N`
(foliage drawn of those placed). The scatter follows the game's own rule for
trees, and a transcribed rule for grass and plants that no collision hull can
confirm, so the Warnings list names those settings as UNPROVEN. No sway: foliage
stands still. One Queensdale grass model (57017) has no mesh and is left out.

**Sky.** The **Sky** button cycles the sky's time of day. **Approx sky**
(pressed by default) shows castlemist's approximate sky, which adds the
clouds, haze and material cards the proven bake leaves out, from inputs that
are labelled UNPROVEN; unpress it for the proven-only bake. The approximate
sky has not been compared with the game, and some maps (Spirit Vale) look very
different under it.

**Materials and Motion.** Two push-style toggles, both on by default.

- **Materials** draws the terrain with the map's own ground textures blended by
  its picker pages, and props with their diffuse textures, cut-out and blend
  modes, under the game-calibrated light. The water is drawn from the map's
  water preset (depth tint, scrolling bump normals, fresnel, a sun glint), not
  as a flat plane. Off, the window draws the plain shaded look it had before
  textures (the "Geometry" look). Anything that cannot be textured (a chunk
  with no colour texture, a prop with no usable diffuse, a blend mode with no
  exact equivalent) falls back to that plain look, and the counts are in the
  headless stats line (`chunksUntextured`, `materialsUntextured`).
- **Motion** plays the scene's time: animated props play their named clip
  (looping from t = 0), and prop materials whose UVs scroll scroll. Off, the
  clock stops and everything freezes where it was; on resumes from there. A long stall does not make the
  motion jump: the clock moves at most 0.1 s per step.

Terrain `uvData` (the Spirit Vale soul rivers) is read but not animated. Not
drawn in this version: shadows, normal, specular and glow maps on props,
reflections, flipbooks, placed effects and particles. A prop whose animation
names no clip of its model stays in its bind pose; the `anim` figure in the
status line counts them (Lion's Arch has 134 against 2 on Queensdale and 10 on
Spirit Vale, a finding not yet explained).

Textures are not restored after a graphics device reset: the window reloads
the map onto a new device and tells you so, and terrain, props and water fall
back to the plain look until you reopen the window.

**Picking.** Left-click (without dragging) a prop to open its model in the main
window's preview, with the usual Full / Shader / Game 1:1 views, dyes and
exports. The status line says which prop and model fileId. Props that have not
loaded yet, and hidden layers, cannot be picked.

**Status line and warnings.** The bottom line shows the load stage, models
loaded of total (and any that failed), then `tex N (X MB)  anim A/U` (GPU
textures and their size; props playing a clip, and props whose clip could not
be resolved), then visible items, draw calls,
kilotriangles, frame time in ms, position, mode and speed. The **Warnings**
button toggles a panel listing everything `load_world` could not read (the
same list `gw2dat_cli world` puts in its summary), followed by one line for
each material setting that is a guess or castlemist's own choice. A line that
says **UNPROVEN** is a value the dat or the research note does not settle (for
example the water bump units, the terrain `uvData` target, the order of the
terrain solid-colour bytes); a line that says **castlemist's choice** is a
number castlemist picked (for example the 512 px texture cap, the water
specular power, the water bump strength scale, the water alpha, and the dark
decal rule). Change either kind and the picture changes, so they are listed. A map that fails to load
shows its error in the status line and leaves the window open.

Without Materials, props are drawn with simple shading (a hemisphere and sun
light from the map's own lighting, ambient occlusion baked per model). With
it, the textured passes use the same measured light calibration as the main
window's Shader mode, with the map's own sun and fill intensities, not the
game's deferred lighting or shadows.

### View

**Particle Browser...** finds and runs GW2 effects. The *Models* tab lists every model that
carries effects (the first open scans the dat's ~200k models in the background, about an hour,
and keeps the result in `dumps/index/gw2_fx_index.bin`; later opens resume or reuse it), with
filters for streaks, lightning, mesh particles, bursts, clip effect tracks and sprite alignment.
The *Effects* tab lists every effect object (type 183) with its client class (audio, compound,
decal, material, model, postproc, shakespring). Selecting a row shows its model in the preview,
run by castlemist's reference particle sim. The right side lists the emitters with every decoded
field and its meaning; untick emitters to hide them (tick one to solo it). Under them: what the
sim still approximates, and a 4-second statistics run (live count, spread, speed, alpha over
life). The bottom row pauses, restarts and scrubs time (exact: the sim is deterministic), sets the
seed and speed, exports the model for Unity, copies the id and saves the statistics as JSON.


**Theme:** dark (default), light, or a custom accent colour.

## The command line

`gw2dat_cli.exe` (next to `castlemist.exe`) does most of the same things
without a window and prints JSON, so it scripts well. The common ones:

```powershell
$dat = "C:\Program Files (x86)\Steam\steamapps\common\Guild Wars 2\Gw2.dat"

# What is this entry?
gw2dat_cli info    --dat $dat
gw2dat_cli lookup  --dat $dat --file-id 1200313
gw2dat_cli sniff   --dat $dat --base-id 477426

# lookup's "mftIndex" is the 0-based row --index takes (baseId - 1), null when there is
# none; before 2026-12-04 it repeated baseId (gw2dat_cli --help has the migration note).
# Ids are decimal, at most 4294967295; a larger one is refused, not wrapped.

# Record and inspect observations from complete archive index generations
gw2dat_cli history backfill --history observations.db --index older.db --observed-at 2026-12-06T00:33:41Z
gw2dat_cli history record --history observations.db --index dumps\index\gw2_index.db
gw2dat_cli history list --history observations.db
gw2dat_cli history events --history observations.db --since 0

# Save it
gw2dat_cli extract --dat $dat --base-id 477426 --out model.bin       # decompressed bytes
gw2dat_cli texture --dat $dat --base-id 46403  --out icon.png        # decoded texture
gw2dat_cli model   --dat $dat --file-id 1766522 --template dumps\packfile\gw2_packfile.json --glb dagger.glb
gw2dat_cli model   --dat $dat --file-id 1766522 --template dumps\packfile\gw2_packfile.json --vrchat out   # folder out\model_1766522 for VRChat
gw2dat_cli skybox  --dat $dat --file-id 187611  --template dumps\packfile\gw2_packfile.json --out skies    # folder skies\map_187611 (--name, --size <face px>, --ground black|white|skirt, --ground-fade <deg>)
gw2dat_cli star-field --dat $dat --file-id 187544    # a sky's stars as JSON: scale, atlasFileId, azimuth/elevation ranges, every star

# A whole map as one scene (terrain, props, collision, water, sky): a JSON summary
# whose warnings include every dat chunk nothing reads yet
gw2dat_cli world   --dat $dat --file-id 192711 --template dumps\packfile\gw2_packfile.json --out summary.json

# A whole map as a cell folder for Unity or Blender (manifest.json, cells, models,
# foliage records, Unity Terrain tiles, sky). Keep the path short.
gw2dat_cli world-export --dat $dat --file-id 1151420 --template dumps\packfile\gw2_packfile.json --out-dir C:\cm\sv
#   --foliage off|colliders|all   which zone foliage records to write (default all)
#   --no-unity-terrain            leave out the terrain/ tiles the importer's Terrain mode uses
#   --sky-approx                  bake the approximate sky too (UNPROVEN inputs; off by default)
#   --no-fbx                      skip the Blender FBX step

# What uses a file, with names and chat links (needs the content map; --names goes online)
gw2dat_cli users --file-id 1200313 --names
gw2dat_cli users --content-type 66 --content-id 7562                 # the reverse: a skin's files

# Effects: which models use which particle features (every MODL; about 70 minutes), with
# example fileIds per feature, and every type-183 effect object by kind (about a minute)
gw2dat_cli fx-census --dat $dat --template dumps\packfile\gw2_packfile.json > census.json
gw2dat_cli fx-census --what effects --dat $dat > effects.json
#   --offset N --count N   a slice of the MODL list; --examples N  fileIds kept per feature
# Vertex formats: every MODL vertex buffer's FVF (meshes and cloth), its bit counts, the buffers that
# set bits 24-31, and whether each buffer's length fits the decoder's stride (docs/research/vertex-fvf.md §8)
gw2dat_cli fvf-census --dat $dat --index dumps\index\gw2_index.db --template dumps\packfile\gw2_packfile.json > fvf.json
#   --offset N --count N   a slice of the MODL list, to run slices side by side
# Terrain heights: every map's highest height and its samples at exactly --value (default 10000), against the
# cut hole tiles (docs/research/gw2-terrain-to-unity.md §1.1)
gw2dat_cli terrain-census --dat $dat --index dumps\index\gw2_index.db --template dumps\packfile\gw2_packfile.json > terrain.json
# The reference particle sim on one model: stats (live count per step, spread percentiles, mean
# speed, alpha and size over life), the approximations it ran with, and the last K steps' particles
gw2dat_cli fx-sim --dat $dat --template dumps\packfile\gw2_packfile.json --file-id 1450958 --seconds 4 --frames 1

# Skill effects: a skill set's (or --profession's) skills with their effect models, for the
# CastlemistSkillFx Unity importer. The dat's own links are the export; arcdps logs are optional.
gw2dat_cli skillfx-export --dat $dat --seed 44364,41714 --out C:\cm\fb                       # native only
gw2dat_cli skillfx-export --dat $dat --seed 44364,41714 --out C:\cm\fb --pairings validate --logs $logs
gw2dat_cli evtc-pairs     --dat $dat --seed 44364,41714 --logs $logs --out fb_pairs.json    # a pairing table (UTF-8)
gw2dat_cli skillfx-export --dat $dat --seed 44364,41714 --out C:\cm\fb --pairings apply --pairings-file fb_pairs.json
#   --pairings off       native only; logs are not read (the default without --logs / --pairings-file)
#   --pairings validate  native export unchanged, plus <out>\pairings_report.json (or --report FILE):
#                        each log pairing agrees / conflicts / out-of-scope (a skill outside the
#                        export links it) / log-only (no skill of the dat does), the share of the
#                        export's native links the logs confirm, the logs' unpaired GUIDs, and
#                        effects the logs saw that the dat lacks
#   --pairings apply     merge the pairings (from --logs, or a reviewed --pairings-file table)
#   --logs DIR without --pairings still means apply, as before; skillfx-export --help lists it all.
#   --dry-run            print the resolved mode and source (and the table's counts), then stop
#   "Unchanged" means: off and validate write the same bytes as a run without logs from the same
#   build. Against a build from before 2026-12-04 they differ only by the added "provenance" field
#   of each effect row.
#   Each effect in skill.json has "source" and "provenance" (["native"], ["native", "arcdps"],
#   ["arcdps"], ["pairings-file"], ...). Tables printed by evtc-pairs before 2026-12-04 have no
#   "guid" and must be printed again; tables without "observed_effects" (before the R1 review)
#   still apply, but validate from them reports log_effects_complete false (no unpaired GUIDs).
#   A table value out of range, negative, non-finite or of the wrong shape is an error.

# Characters (API key saved in the Character Ripper)
gw2dat_cli keys                                                       # where the keys are, their names (never a key)
gw2dat_cli keys --delete-plain                                        # after the move: delete the plain api_keys.json
gw2dat_cli character --key-name main                                  # list characters
gw2dat_cli character --key-name main --character "Name" --out m.json  # fetch one
#   Other key sources: --key-stdin (first line of standard input), or GW2_API_KEY in the
#   environment when no key flag is given (removed from the environment once read, so Blender
#   does not inherit it). --key KEY still works but warns: other programs can read a command line.
#   --key-name reads the encrypted store (%APPDATA%\castlemist\api_keys.dpapi; see "Where API keys
#   are kept"); --plain-keys or CASTLEMIST_PLAIN_KEYS=1 reads the plain api_keys.json instead.
gw2dat_cli character-assemble --manifest m.json --dat $dat --out char.glb
gw2dat_cli character-vrchat   --manifest m.json --dat $dat --out avatar.fbx
```

Use the same history file for each capture. Import saved indexes oldest first with
`history backfill`. It uses the index file's modification time unless you supply
`--observed-at` in UTC. `history record` uses the current UTC time and defaults
to `<index>.history.db` when `--history` is omitted. Both commands require a
complete generation with an archive revision and reject legacy or partial indexes.
Recording a revision again preserves its original observation and events.

The first capture establishes the baseline and produces no events. Later captures
report additions, removals, retargets, payload changes and relocations between
the recorded snapshots. A suspected reuse flag means that the new row's stored
size, CRC and compression flag matched a row in the preceding capture. Events
use zero-based revision indexes. `--since N` returns events strictly after `N`.
Omit it, or pass `--since -1`, for all events.

**Known limitation (Unity map transfer, R12).** The Castlemist map transfer
in the Unity editor checks every destination asset's GUID again just before it
applies, but not again at each file it writes. If the target project (another
editor, a version-control update) installs a different asset at a path the
transfer will write later in the same run, that row still uses its earlier
plan and replaces it. Do not change the target project while a transfer runs.

A VRChat export writes its files (`.glb`, `.fbx`, the texture PNGs, the notes and
`<name>.avatar.json`) one at a time, each replaced on its own. Exports to the same
name are not serialised: two exports of different looks to the same folder and
name that run at the same time can both report success and leave a mixed set,
such as one export's `.glb` beside the other's `.avatar.json`. Run one export per
output name at a time, or give each its own name.

In Unity, **Castlemist > Avatar > Import Humanoid from Manifest** (with the `.fbx`
selected; the GW2 locomotion build runs it too) sets the rig to Humanoid from
`<name>.avatar.json` instead of Unity's auto-mapper. It records every transform with
its parent, as Configure Avatar does. It checks the mapping by building a trial
Avatar first, and if Unity still rejects the reimport it writes the previous rig
settings back and says so. A pose set in Configure Avatar (Enforce T-Pose) and
custom muscle limits are kept while the `.fbx` keeps the same rest pose and bone
pairs. A re-export that changes the rest pose takes the file's pose again, and the
log says why. The importer's userData holds `castlemist-humanoid-pose:<key>` for
that check. A second run with nothing to change reports `unchanged`. The EditMode
tests are in Window > General > Test Runner > EditMode > `Castlemist.Avatar.Editor.Tests`.

In Unity, **Castlemist > Refresh Open World Scene In Place** rebuilds an imported
world scene from its export folder (a newer `world-export` into the same folder)
without making a new scene. It can lose work done in Unity:

- **Cells.** The scene's `Cell_<id>` nodes are made the export's. A cell that is
  no longer in the export, that moved, or that appears twice is deleted with
  everything under it (hand edits too) and built again where the export puts it.
  A cell you deleted by hand comes back.
- **Content of the cells it keeps.** Each kept cell's `Foliage`, `Colliders` and
  `PropColliders` are deleted and built again, with anything you put under them.
  The steps for placed instances (controllers, sounds, effect lights, doors,
  demolishables, colours, map layers, static flags) edit the instances in place
  and replace the child objects they made. An instance whose prefab root is
  turned or scaled is turned and scaled again to the export's placement.
- **Terrain holes.** Each Unity terrain tile takes the export's holes, or none,
  so holes painted in Unity are lost.
- **Generated assets.** Materials, prefabs, controllers and their clips are
  rebuilt inside the existing files, so their GUIDs stay. Edits made to those
  assets are lost. Some files are deleted and created again with a new GUID: the
  `Materials/Shared` files no material uses any more, the baked meshes in
  `Meshes/Static`, the `_Demolish` and `_Door` controllers, the doorway collider
  meshes and the water meshes.
- **Map-wide objects.** Named objects such as the water plane, the map lights,
  day/night, the map layers, the clouds, the waypoints and the occlusion areas are
  deleted and built again.

Before it changes anything, the refresh works out everything the steps would
delete, overwrite or replace. It lists the whole plan in the Console
(`CASTLEMIST refresh plan:` lines), and then it asks in a dialog. The dialog gives
counts and the first three names of each list ("and N more"). It offers three
choices:

- **Apply everything** runs every step.
- **Refresh but keep cells and holes** runs only the steps that stay out of the
  cells. It refreshes the generated assets, and rebuilds the clouds, sky cards,
  waypoints and underwater objects. It leaves the cells, everything under them
  and the terrain holes as they are. It also leaves the steps that reach into the
  cells (water, lights, day/night, map layers, occlusion and the others), so
  their map-wide objects stay as well. Placed instances still follow their
  rebuilt prefabs. The skinned meshes are converted in the prefabs only.
- **Cancel** (or Esc) changes nothing. Cancel writes no import report, so the plan
  is only in the Console.

Apply and Keep add the plan to the import report's `refresh plan` section
(`CastlemistReports/<map>/latest.md`). The report's step rows show which steps
ran and which were kept. There is no dialog only when the plan deletes, overwrites
and replaces nothing. That is rare, because the generated assets are rebuilt on
nearly every refresh.

The refresh then does exactly what it planned. It deletes the cell nodes it
listed, and it writes the hole grids it read when it planned. Just before the cells
step, it checks that the scene's `Cell_` nodes are still the ones it planned with.
If they changed while the dialog was open, it deletes and builds nothing, reports
an error, and runs the rest as Keep. A terrain tile whose holes changed after the
plan is skipped. A holes PNG that changes after the plan is not read again.

To tell your edits from the export's changes, the import and every applied
refresh record where each cell was placed. The record is a `CastlemistCellRecord`
component on `GW2 Cell Record`, under the map root's hidden `GW2 Import Settings`
node. Both objects are tagged `EditorOnly`, so Unity leaves them out of every build,
and they never reach a VRChat upload. The record has a version, a map id, the map
root it was written for, the counts, and a digest over everything. With a record,
the dialog can say "moved by hand", "moved in the export" or "deleted by hand;
built again". When it cannot tell, for example when a small hand move and a small
export move together go past the tolerance, it says "cause uncertain".

The tolerance is 1 cm in the scene. That is 0.394 map units at the default scale
0.0254. A cell that stays keeps its recorded placement, and its colliders are
rebuilt there. So a small export change never moves them against the terrain
already in the cell.

A record that does not check out counts as no record: edited, truncated, written
for another map or another map root, or two of them. A `GW2 Cell Record` whose
script shows as missing counts as no record, and the next write replaces it. That
happens when `tools/unity/Castlemist` is copied into `Assets` without its `.meta`
files: the record script gets a new GUID. Copy over the existing folder so Unity
keeps its `.meta` files. A record inherited from a
prefab asset counts as no record too, and so does the `cells=` name stamp written
on 2026-12-05 before this record. With no record, the dialog says why. It asks
about every missing cell, because it may have been deleted by hand. The record is
written after the first refresh you apply. Choosing Keep or Cancel does not change
it. When the map root is a prefab instance, the new record is an added object
that belongs to the scene. Unity cannot remove the inherited one, so the importer
ignores it.

A manifest that names a cell id twice is rejected before anything changes.

A terrain tile is listed when its holes differ from what the export gives it,
which most likely means they were painted by hand. Only the map's tiles in the
active scene are planned. A tile is refused, with a message, when its
`TerrainData` is also used by another terrain or a terrain collider. The other one
could be another tile or a terrain in another loaded scene. Writing the holes
would change those too. Scenes that are not loaded cannot be checked.
**Castlemist > Terrain Holes (in place)** plans and asks the same way before it
overwrites tiles (**Overwrite holes** or **Cancel**). It writes no import report:
its plan and result are in the Console.

In batch mode (`-batchmode`) there is never a dialog. The refresh keeps, and it
logs each replacement Keep still makes (`CASTLEMIST refresh (keep) still replaces:`
lines). The holes menu keeps the holes. A script that calls
`WorldImporter.RefreshOpenScene(opts)` without a question keeps the same way. With
`allowDestructive: true` it applies everything without asking. The same goes for
`TerrainBuilder.ApplyHoles()` and `ApplyHoles(allowOverwrite: true)`.

The EditMode tests are in Window > General > Test Runner > EditMode >
`Castlemist.Editor.Tests`. They drive both menus with a stand-in for the dialog,
with batch mode on and off. Save your open scenes first: each test opens a
scene of its own in a temporary `Assets` folder, and puts your scenes back
afterwards.

In Unity, put a skybox export on a `Skybox/Panoramic` material with
`<mode>/baked/equirect.png`, or on `Skybox/6 Sided` with the six faces
(`baked/` or `skybox/`); `sky.json` lists which face goes in which slot.

A skybox export can be partial. A mode the map cannot make (a cube face or a
sky layer missing) is left out with a warning, and a name already used by a
file of yours is not overwritten, also with a warning; the export still
succeeds while one mode is usable. A file that could not be written (the disk,
permissions, or another program, such as a virus scanner, holding the folder's
files longer than the export waits) fails the export instead. The export keeps
retrying a file another program holds until it can write it, for up to 30
seconds; that is also the most one skybox export waits in all, so files held
for good cost about 30 seconds, not 30 seconds each. A file Windows says can
never be written (read-only, a folder in its place, or permissions that deny
replacing it) fails at once. When Windows denies writing a file without
saying why, the export cannot tell that from a program holding it, so it
retries that too, and the error then says Windows denied it and the cause
could not be told. The error names the first such file, each mode's
`notWritten` in `sky.json` lists them, and the folder is marked incomplete:
export again. A world export then warns and writes `sky: null`, or stops when
the sky folder itself could not be taken over. Closing castlemist during a
skybox or world export stops the export, after asking, and leaves its folder
marked incomplete.

`gw2index.exe` builds the index from the command line
(getting-started §6), and the `mcp\` folder exposes the archive and the index to
MCP clients; see [`mcp/README.md`](../mcp/README.md).
