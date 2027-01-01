---
id: castlemist-app
type: research
title: "castlemist viewer: feature log, July 2026"
topics:
  - tooling
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
name: castlemist-app
description: "castlemist Win32/D3D11 dat viewer, as built in July 2026: features, what each was verified on, the debug hooks, and the old direct-g++ build recipe"
metadata: 
  node_type: memory
  type: project
  originSessionId: fc3b5516-fefe-4ef8-bad1-3bb3c57e6cfd
  modified: 2026-07-25T23:24:37.814Z
---

How the first castlemist viewer was built, July 2026: a Win32 + D3D11 Gw2.dat browser with three columns (MFT
list, tabbed Compressed / Decompressed hex + adaptive **Preview**, info panel). This is a log of that time, not
a description of today's program. File names below are today's; control ids, window handles and layout live in
`src/ui/detail/app_state.h` and `src/ui`. "idx" is the MFT index (base id − 1).

| part | today's file |
|---|---|
| entry → preview data (`ExtractedEntry::kind`) | `src/extract/entry_extractor.cpp` |
| image surface (`gw2gfx`, letterboxed quad) | `src/render/d3d_renderer.cpp` |
| model surface (`gw2m3d`, orbit camera, own HLSL) | `src/render/model_renderer.cpp` |
| model geometry and materials | `include/castlemist/native/gw2model.hpp` (needs the struct template) |
| audio parse / play | `include/castlemist/native/gw2_audio.hpp` / `src/media/audio_player.cpp` |
| index database | `src/db/index_db.cpp` |
| strs view / keys | `src/format/strs_view.cpp` / `src/format/strs_keys.cpp` |
| JPEG / WebP / PNG | `src/format/sdk_image.cpp` |
| cloth | `src/sim/cloth_sim.cpp` |
| struct template | `src/format/struct_template.cpp` |

The struct template (`gw2_packfile.json`, ~2.2 MB) is found at startup (`castlemist::tpl::auto_load`) or loaded
by **File → Load Struct JSON…**; without it, models show hex + a "load template" note. Model texture decode
reloads the dat once per selection on the background thread (safe, but adds latency).

## File types

The formats themselves are in [filetypes.md](filetypes.md) (audio, PIMG, cntc, AMSP field offsets, the filename →
fileId rule), [gw2-audio-banks.md](gw2-audio-banks.md), [gw2-content-objects.md](gw2-content-objects.md) and
[[gw2-text-pack]]. Here: what was built, and what it was checked on.

**Audio (2026-07).** `castlemist::snd::probe/play/stop/is_playing/shutdown`: MP3 through dr_mp3
(`drmp3_init_memory` finds the first frame), Ogg through stb_vorbis (compiled as C, `src/stb_vorbis_impl.c`),
s16 PCM out through **Win32 waveOut** (one async buffer + a WOM_DONE flag; `-lwinmm`). Every entry switch stops
the sound. The first parser found the audio by **file signature** (ID3 / MPEG frame / OggS / RIFF-WAVE / fLaC)
and took it to the end of the file, then by **MP3 frame-walking** (a run of ≥ 3 frames = one sound, full
MPEG1/2/2.5 tables); both were replaced by struct reads on 2026-12-16.

- ASND idx 2861 = MP3 at offset 92, 3712 B, 48000 Hz, 1 channel, 0.38 s, the chunk's own `length` /
  `numSamples` (`format` 1 = MP3). idx 2861/2865/2869/3166/3178 all play (0.35-1.25 s).
- ABNK fileId 159071 = **10 sounds**, 2.5-6 s each, each after a ~128 B header or gap. Raw `asnd` fileId 756508:
  the MP3 starts at offset 36. No `ABNK` container was found at first ("in this dat"); that was wrong.
- AMSP was first called metadata only (soundPoolCategory / soundScript, no samples); its audio is in external
  ASND entries. 9235/18312/831542/87633/69550 → 451-512 clips each (cap 512).

*Seek bar and details (2026-07-25):* the decoded PCM is kept, a seek restarts waveOut at a sample offset, the
position comes from `waveOutGetPosition` (TIME_SAMPLES) + the base frame, the label updates at 10 Hz. The
**selected** clip is probed on every change, so duration, rate and channels are right before Play (the bar used
to read the last *played* clip and showed 0:00). The info block lists codec, duration, sample rate, channels
(Mono / Stereo / 5.1), bit depth, frame count, ~kbps, encoded size, clip i of N.

**PIMG (2026-07).** Composited preview, at most 2048 px and 300 decoded pages (large maps are drawn page by page
since 2026-12-21, see filetypes.md). Reading `filename` as a raw dword gives WRONG ids. Small atlas 3010939 (80
tiles) = a full zone map; 100169 (67×104 = 1570 tiles) previewed in ~12 s. Tiles are often **ATEP** (an ATEX
variant).

**cntc (2026-07).** `PackContent` header: flags at the base, then the 11 arrays of filetypes.md. First a text
summary (section counts, namespace names, the first 60 code names), verified on 1282844/1282837/1282833
(21-22k code names, 8.8 MB content each); shard packs have 0 types / namespaces, the
[DAT root pack](gw2-text-pack.md) at fileId `1282830` carries the shared tables. `cntc_referenced_asset_ids`
collects the files the `fileIndices` slots name (each an index into the root pack's `fileRefs`, no duplicates) and `classify_fileid` peeks each (PF
container / GEOM = model, ATEX* / DDS = texture, ASND / ABNK / AMSP = audio, AMAT, strs): 1282844 → 2178 refs,
a sample of 73 textures / 22 models / 17 audio / 1 AMAT.

- *Browser:* inline preview of a picked asset (textures 128²/256²/512², models, audio); then
  Types → Entries → Preview (2026-07-16); then three **sortable tables**, Types (name, count), Entries, Assets
  (#, fileId, kind), because a floating drop-down hid the model toolbar's buttons at small widths. Each row's
  `lParam` is a stable backing index, so selection and sorting stay in step; choosing an entry selects its first
  asset, the only load path. An entry has up to 16 assets (type 18 id 1 has 16). Checked on idx **805147**
  (fileId 3788541): 8227 objects / 34 types (1291 items).
- *Type names* (how each was checked: [gw2-content-objects.md](gw2-content-objects.md)): 0 Achievement, 1 Achievement Category, 12 Crafting Recipe, 27 Guild Upgrade,
  35 Item, 45 Map, **48 Minipet** (CONTENT_TYPE_MINIPET == 48, WardrobeSlot.cpp:547), 51 Outfit, 64 Skill,
  66 Skin; unknown → "Type N". See [[gw2-chat-links]].

*Field list and names (2026-07-25, IDA-confirmed).* The client's PackContent **reflection table**
(`0x142360e50`–`0x142361050`) lists `typeInfos, namespaces, fileRefs, indexEntries, localOffsets,
externalOffsets, fileIndices, stringIndices, trackedReferences, strings` + the content bytes, with
`PackContentTypeInfo` (object-relative field offsets, in the root pack), `PackContentIndexEntry`,
`PackContent{Local,External}OffsetFixup`, `PackContentFileIndexFixup`, `PackContentStringIndexFixup`,
`PackContentNamespace{wchar_ptr name, domain, parentIndex}` (16 B) and
`PackContentTrackedReference{sourceOffset,targetOffset}`.

1. **contentType comes from `indexEntry[+0]`, not `content+16`.** PackContentIndexEntry is 16 B =
   `{u32 contentType, u32 relocOffset, u32 namespaceIndex, u32 rootIndex}`. Over all 32549 entries of a live
   cntc, field [0] has **103 clean distinct values** (35 = Item 3323, 64 = Skill 2487, then 0 = Achievement),
   `content+16` has **6573** and agrees only by chance.
2. **Object strings are of two kinds.** On cntc base 3203 the 21997 `strings` are **20316 slugs** (`xxxxx.yyyyy`,
   e.g. `vl8Av.4gynM`) + **1681 readable English labels shared across objects** ("Damage Multiplier" ×170,
   "Integer" ×253, "Radius" ×120, "Within Range", "AggroRadius", `/Roles[1]/LiveGestureCharrMale`).
   **11777 objects have 0 strings, 18764 have exactly 1, ~2008 have 2..144**, and there the slug is usually LAST.
   Tried and wrong: "the first string is the name", which misnamed ~2000 objects. Then the slug was picked by
   shape: 20957 objects, 20316 with a slug, 2008 with labels. **Corrected 2026-12-22:** the slug comes from the
   object's own name field, found with the root pack's type table, because the slot can lie after another object
   ([gw2-content-objects.md](gw2-content-objects.md)); the shape test (`is_content_slug()`, which would take a
   3-8 char `word.word` label for a slug) only keeps code names out of the labels.
3. Slugs are ArenaNet's internal ids, NOT localized names: cntc → txtm is unproven and `stringIndices` points into
   the cntc's own string table ([[gw2-text-pack]]).
4. Open then: `fileIndices` gives 96..86383 while `fileRefs` count is 0, so the "> 40000" reading may take a
   **file INDEX** for a raw fileId in some entries.

**prlt / mfst** = `ContentPortalManifest` (container `prlt`, PF v1, chunk `mfst` v2), 0.7-1.2 MB, portals →
assets. Not visual or audio; hex is the right view.

**Summaries (2026-07-25)**, checked with `GW2_PARSETEST=<baseIds>` → `parsetest.txt`: eula 118599 (v13,
4 languages) and 130424 (full agreement; `PackEulaV0`), ABIX 119671 (chunk BIDX, `BankIndexDataV0`: bank fileIds
per language, 6 slots, **PF v1 / 32-bit**), txtm 5133 (1024 strings per file), txtv 69220 (252590 maps),
txtV 156894 (8160 variants), CSCN (scene: version + chunk list). Pointer width comes from `pfVersion & 4`.

**strs.** Raw UTF-16 is exact; packed / `baseChar != 0` records are RC4-locked. `strs_keys` loads `textkeys.csv`
(textId, key8_hex, from a live capture) and `strs_textbase.csv` (fileId, baseTextId from TextPackManifest, all
5 languages), and ports expand (`sub_140D9F630`) + RC4 (CptRc4) + bit-unpack; textId = baseTextId + record
index. Verified: record 659 of strs 2440959 → "Survival Survivor". See [[gw2-strs-decrypt]]. Since 2026-07-25 a
sortable table: # | textId | Encoding | Bytes | Text.

**Images (2026-07-25): the reference libraries first**, a fallback only on refusal. JPEG → libjpeg-turbo 3.2.0 →
WIC → stb_image; WebP → libwebp 1.6.0 (no fallback: stb has none, WIC needs a codec pack); PNG → WIC → stb
(libpng 1.6.58 needs zlib, absent from that MinGW). The info panel names the decoder; libjpeg errors are trapped
with setjmp / longjmp so a corrupt entry cannot exit the app. The dat's 100 `riff` entries are all
RIFF/WEBP/VP8X (UI atlases), not previewable before. Verified: base 18 / 61 → WebP (lossy) 3968×64 / 256×24,
515126 → JPEG 76×69, 25 → PNG [WIC] 33×18.

Building the two libraries by hand: libwebp is pure C, no deps, include root `src/` (headers in `src/webp/`);
compile `src/{dec,dsp,utils,demux}/*.c`. libjpeg-turbo 3.2.0: hand-written `jconfig.h` / `jconfigint.h` /
`jversion.h`; compile ALL of `src/wrapper/*.c` (8 + 12 + 16 bit), since 3.x picks the precision at RUNTIME and
the 8-bit core references `j12init_*` / `j16init_*`; leave out `src/wrapper/template.c` and `src/jstdhuff.c`
(include-only). `sdk_image.cpp` is the one `STB_IMAGE_IMPLEMENTATION` file, with `STBI_NO_JPEG`.

## Index database and filters

**File → Open Index DB…** opens a gw2index / gw2local SQLite ([[gw2index-tool]]) beside the live-parsed dat, loads
the dat named in its meta, adds Type and Container columns (an interned map, ~3 MB for 807k entries) and filters
by SQL. Verified: the cntc filter gives 6859/28901/…, 6859 → [Main v0], fileId 2440959 → base 684223. Since 2026-07-25 `gw2_index.db` (808k entries)
next to the exe (or `../`, or the current folder) opens by itself, **right before the message loop, NOT in
WM_CREATE**: an exception there aborts window creation and the exe ends silently after 2 s. The info panel shows
the index's sizes (on disk, stripped, **uncompressed**), the verified `actually_compressed` flag (it names
mis-flagged entries), chunk list and errors.

## Models

**Reconstruction modes** Full / Plain / Wireframe use castlemist's own HLSL, ported from gw2viewer (NOT DXBC).

**Shader mode = the game's own bgfx DXBC (2026-07).** Ported from gw2gsviewer. The background thread traces each
material's AMAT (baseId − 1 of the `materialFile` texture), `extractAmat` picks VS + PS, `parse_bgfx` gives the
DXBC, uniform tables, sampler → slot map and render state; the UI thread creates the shaders, the input layout
from D3DReflect, dynamic constant buffers (bgfx `reg` = byte offset, matrices transposed) and the textures (white
1×1 and a grey 1×1×6 env cube at slot 13 stand in for the globals). Opaque first, then translucent back to front.
A material without usable game shaders falls back to the reconstruction. See [[gw2-shaders-dxbc]].

- Verified: 291977 draws its 9 submeshes with normal-mapped jade detail (flat grey in Full); the 302-bone boss
  146006 is textured (mean pixel difference to Full 7.2).
- *All 8 UV sets:* vertex stride 144 (`uv0` @48, `uv1..7` @56, BLENDINDICES @112, BLENDWEIGHT @128; TEXCOORDn →
  48 + 8n). Before, every detail and decal layer sampled UV0 and 291977 was garbled.
- *Light:* gw2gsviewer's 1.25 sun made the dark boss Deimos (146006) a pale lamp; now a neutral ~0.9 sun, lower
  SH ambient, light buffer 0.8 with a grey-190 stand-in. `GW2_LIGHT` scales it (default 1.0).
- ***Skinning:* GW2's material VS take already-skinned vertices.** Their uniforms (`amat --out-dir`, bgfx v11) are
  only ViewProjection / World / WorldView / TexTransform and the inputs have no BLENDINDICES / BLENDWEIGHT: the
  engine skins in an earlier pass. (**Refuted later:** that is only the plain variant; an AMAT can also hold a
  skinned VS, variant 1, with `grbones[255]`, see [map-game-look-plan.md](map-game-look-plan.md) §8.) So `cpu_skin_into` skins the rest mesh into a dynamic buffer each posed frame.
  Verified: Balthazar weapon 556048's head / mask pieces deform. A `Time` uniform runs from the wall clock.
- *Open at the time:* scrolling effects (sword 553679's lava, Balthazar's `Time` + `perturb/speed/scale`) had zero
  speed for want of the material constants; the constant names were solved on 2026-07-12
  ([[gw2-uniform-hash]]). Additive glow billboards blow out to a white blob on the dark background (no real
  deferred light buffer); `GW2_LIGHT` / `GW2_GLOBALLIT` do not fix those.

**Shader mode on maps (2026-07-16)**, first excluded, is lazy: picking it the first time reads each unique model
again by fileId with its game shaders, so map loads stay fast. A scene-wide normal pass → light buffer, then each
model's game materials per instance into the HDR target, then the relight; other models use the reconstruction.
Verified with `GW2_SCENE=291977 GW2_SCENEGAME=1`. See [[gw2-map-scene]].

**Full / reduced textures (2026-07).** Many textures are a **pair at consecutive MFT indices** (full = B,
reduced = B − 1, same format, exactly half the size), and **a material often names the REDUCED one**, so weapons
and armor drew at half size (556048: 256² / 512² instead of 512² / 1024²; 562804 and billboard 291982 too).
`resolve_res_index` peeks the neighbour's ATEX header; the **full one is always the higher index**. Models that
name the full one (291977, 146006) are unchanged. Default: full ("Full-res tex"). See
[[gw2-texture-upload]].

**LOD and texture size per submesh (2026-07-15).** `ModelMeshGeometryV1.lods[]` are index sets over the SAME
vertices ([[gw2-model-lods]]); 291977 = 2080 / 1226 / 627 triangles. All levels are packed into one index buffer
and the active range is copied from the chosen level, so no draw loop changed. The reduced texture is a CPU
half-size box filter of the full one, since GW2's own reduced copy is about half size (reconstruction modes only).
Verified with `GW2_LODTEST=1 GW2_AUTOLOAD=291976`. The image preview got an **Alpha** toggle (checkerboard
against raw RGB; [[gw2-atex-atep-decode]]).

**Reconstruction light (2026-07-15).** One directional light left the far side in ambient only, so a model went
dark as you orbited. `envLight(N)`: three fixed half-Lambert lights (`d = dot(N,L)*.5+.5; d*d`; key .85, fill .45,
rim .30) + sky / ground ambient, times the "Light" slider (0..3.0; the API clamps at 4; seed `GW2_LIGHTINT`).
Verified: mean luminance 104.9 / 105.3 / 105.7 at orbit 0 / 90 / 180°, and 40 / 47 / 60 at 0.5 / 1.0 / 2.5.
Shader mode has its own sun / SH rig.

**Gizmo (2026-07-16).** An editable object transform, `model = object_matrix() * vt`, `vt = T(-c)*g_rot*T(c)`,
`object_matrix = T(-c)*S*R*T(c+pos)` (pivot = model centre). Move / Rotate / Scale handles (X red, Y green, Z
blue, hovered yellow) + a ground grid, drawn without depth test at `vt*view*proj` (not the object matrix). Moving
along an axis = the mouse delta on the axis as seen on screen × (world length / pixel length); the centre handle
moves in the view plane; Scale = the ratio of mouse distances from the pivot; Rotate = the angle swept on screen ×
the sign of the axis's view z. The readout card is a child of the model window (`WS_CLIPCHILDREN`), so the DXGI
present is clipped around it. Verified with `GW2_AUTOLOAD=291977 GW2_GIZMOTEST=1`: a +Y drag gave pos
(0, 49.5, 0). Shader mode first ignored the transform (only the skeleton moved); fixed the same day.

**Transparency in two passes (2026-07-16).** With `CULL_NONE` a translucent submesh drew both facings in buffer
order and near and far smeared together. Each translucent submesh is now drawn cull-front, then cull-back: the
same triangle count, so flat billboards and additive glow do not change. In the model, map and inset passes of
the reconstruction; opaque stays `CULL_NONE`, Shader mode keeps its own cull state. Verified on 291977's lattice
dome. **Map framing:** the camera frames the props' box (terrain only when there are no props), so props on a huge
flat terrain are not tiny; verified on 181140 ([[gw2-map-scene]]).

**Map inset.** A click (not a drag) on a prop picks the nearest projected bounding circle and shows that model in
a corner panel; right-click or the Preview button hides it.

**Cloth (2026-07)** runs the solver of [[gw2-cloth-system]] on the model, in the reconstruction modes only.
Models with authored cloth move the meshes made of their `ModelClothData` pieces, which are drawn at rest otherwise
(in every mode, 2026-12-29); others get a demo that pins the top ~12 % along Z (GW2 up) and sags as a whole.

- Demo on 291977 (a rigid jade dome): 37893 vertices, 2079 locked, max displacement 0 → 100.9 (drape) → 212.5
  (+X wind).
- File cloth: fileId 2245424 (idx 614981), a red winged cape that droops and ripples: 13864 vertices, 2466
  locked, the exact sums of the pieces' counts. 2213170: 9 pieces, 10083 / 3571, but effect-heavy.
- **Not every model has cloth:** Adelbern (MODL v65, idx 320878 / fileId 24526) has `clothData` count 0.
- The template does define the cloth types (`ModelClothData` / `Constraint` / `MeshGroup` / `BoneWeight` V19–V66,
  `Obstacle` V29+, `SoftLock` V52+, 238 structs); an earlier "absent" was a search error in minified JSON.
- `GW2_CLOTHTEST=1` with `GW2_AUTOLOAD=<idx>` writes `clothtest.txt` and `shot_cloth_{rest,draped,wind}.bmp`.

## Window

2026-07-16: light theme (Segoe UI, one palette, per-control colours). Modern controls without a build or link
change: a small Common-Controls **v6** manifest is written to `%TEMP%` and activated (`CreateActCtxW` +
`ActivateActCtx`) before `InitCommonControlsEx`. The cntc blocks have two splitters, and the 3D toolbar wraps to
new rows when the pane is narrow.

## Debug hooks

`GW2_AUTOLOAD=<idx>` opens an entry at start; `GW2_AUDIOTEST=<idx>` logs detect / probe / play / seek to
`audiotest.txt`; `GW2_PIMGTEST=<idx>` writes `pimg_preview.bmp` (on a cntc it logs the sub-entry kinds);
`GW2_TEXDBG` logs the texture pair choice; the rest are named above. Curated test base ids: MODL
291821/291830/291978, STRS 2925/2930, ATEX 2871; ASND idx 2861/2865/3166.

## Historical build recipe (do not follow it)

It predates the CMake build and names paths that no longer exist (`third_party/bink2`, the sibling checkouts).
Build with `cmake --preset debug` (see `docs/building.md`). No Bink headers or libraries are needed; the Bink
runtime comes from your own Gw2.dat, extracted to `dumps/binaries/bink2w64.dll` (`docs/generating-data.md`
section 4; [[gw2-bink-video]]).

It was one direct MinGW g++ line (codeblocks-25.03 MinGW; CMake's "MinGW Makefiles" generator trips on `sh.exe`
in PATH): `g++ -std=c++20 -O2 -DUNICODE -D_UNICODE -mwindows` over `src/*.cpp`, `src/stb_vorbis_impl.c`,
`../minieditor/GrCloth.cpp`, `../minieditor/ModelClothData.cpp`, `../gw2index/sqlite3.o`, with
`-ld3d11 -ldxgi -ld3dcompiler -ldxguid -lwindowscodecs -lole32 -lcomctl32 -lcomdlg32 -lgdi32 -luser32 -lshell32
-lwinmm -lversion`, glm 1.0.3, dr_libs, stb and the two image libraries.

Still useful: **`-static -static-libgcc -static-libstdc++` is REQUIRED**. A dynamic build loads the wrong
libstdc++ / libwinpthread from PATH and dies at startup with `0xC0000139` STATUS_ENTRYPOINT_NOT_FOUND (no window,
no WER event; ~3 MB dynamic against ~5.7 MB static). Diagnose an exe that ends in < 2 s with
`gdb -batch -ex run <exe>`.
