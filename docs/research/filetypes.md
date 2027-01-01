---
id: filetypes
type: research
title: "GW2 filetype research & castlemist support \u2014 handoff"
topics:
  - archive-structures
  - binary-formats
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
---

# GW2 filetype research & castlemist support — handoff

Status snapshot for resuming after a context reset. Covers the file types added to
**castlemist** (audio, PIMG, cntc) plus the reverse-engineering of the **content
datastore (cntc) ↔ text-pack (txt*) ↔ asset** system.

Environment: IDA has `Gw2-64-disable-aslr.exe` loaded (imagebase 0x140000000). gw2 MCP
(`gw2_sniff`/`gw2_extract`/`gw2_parse_packfile`/`gw2_lookup`/`gw2_decode_texture`) is
the go-to for the dat. Steam dat: `C:/Program Files (x86)/Steam/steamapps/common/Guild Wars 2/Gw2.dat`.

What castlemist did with this in July 2026 is in [castlemist-app.md](castlemist-app.md); later findings about text are
in [gw2-text-pack.md](gw2-text-pack.md), about content objects in [gw2-chat-links.md](gw2-chat-links.md).

---

## 1. DONE — implemented & verified in castlemist

### Audio (ASND / ABNK / raw asnd / AMSP) — plays MP3 + Ogg
- **ASND** (container `ASND`): chunk ASND v2 → `WaveformDataV2`; its `audioData` is the
  clip exactly (**MP3**, or **Ogg** in 4,145 of 83,751), `otherData` after it is not audio.
  `gw2_audio.hpp` `parseAsnd` reads it by struct (2026-12-16; it used to scan for a
  signature); `dr_mp3`/`stb_vorbis` decode; Win32 **waveOut** plays. UI: `PreviewKind::Audio`
  + ▶Play/■Stop. See [gw2-audio-banks.md](gw2-audio-banks.md).
- **ABNK** (container `ABNK`, chunk `BKCK` v2, PF v5): one ten-voice group per bank, each
  slot `AsndFileDataV2 {voiceId, ..., audioData = a nested PF ASND}`. `walkBank` reads it by
  struct (2026-12-16; it used to frame-walk MP3s); encrypted voices (165,880 of 269,081
  filled slots) are listed as such. UI: sound selector names each voiceId; the info pane
  links it to its txtv textId and line. See [gw2-audio-banks.md](gw2-audio-banks.md).
- **raw `asnd`** (magic `asnd`, not PF, e.g. 756508): 36 B header + MP3, found by scan.
- **AMSP** (container `AMSP`, PF v5, 64-bit ptrs, chunk AMSP v33): a sound BANK/SCRIPT
  whose audio lives in **external ASND entries by fileId**. `parse_amsp_sound_ids`
  (entry_extractor.cpp): metaSound array_ptr @chunk+60 `{u32 count, i64 selfRelPtr}`;
  `MetaSoundDataV31` stride 326, fileName array_ptr @elem+60; `FileNameDataV31` stride
  36, fileName @fe+24 = 64-bit self-rel ptr → `{u16 lo,u16 hi}` → **fileId = 0xFF00*hi +
  lo - 0xFF00FF**. `build_amsp_audio` loads up to 512 referenced ASND → clips. Some AMSP
  sounds are **Ogg Vorbis** → added `stb_vorbis` (compiled as C, `src/stb_vorbis_impl.c`).
  Verified 9235/18312/831542/87633(Ogg)/69550 → 451-512 clips.

### PIMG (paged image atlas) — composited preview
- Container `PIMG`, chunk `PGTB` v3. NOT pixels: a grid of tiles, each an EXTERNAL
  texture by fileId. `parse_pimg`: `layers[0].strippedDims` = tile WxH, `strippedFormat`
  fourcc (DXT5); `strippedPages` (24 B/page: layer, coord(cx,cy)@+4, **filename@+12**,
  flags, solidColor). **filename = self-relative ptr → {lo,hi} → same fileId decode.**
  `composite_pimg` downscales the whole atlas to ≤2048, decodes ≤300 tiles, blits →
  `PreviewKind::Image`. Verified small atlas 3010939 (80 tiles = a zone map) & giant
  map 100169 (67×104 tiles).
- **The preview crops to the textured pages; "Full atlas" draws every page**
  (decided 2026-12-17, superseding that day's whole-atlas default from review R45 M3).
  `parse_pimg` keeps two extents: every page's (`minX..maxY`) and the textured pages'
  rectangle (`cropMinX..cropMaxY`; every page's when an atlas has no texture).
  Solid-colour pages (fileId 0, `solidColor` stored BGRA) inside the canvas are
  painted under the textured ones. In 183 atlases, 7,490 solid pages lie outside the
  textured rectangle, a uniform filler border in five colours (128,128,128,128 ×4,342;
  opaque black ×2,694; clear ×428; 129,128,129 at alpha 255 or 128, 13 each). Drawing
  them shrinks the picture: the Super Adventure Box overworld (563107) is a 48×48 page
  grid whose map fills the top-left 19×13, so the whole atlas (2048×2048, mostly black)
  draws the map at 40% of the width the crop (2048×1401) gives it.
  - **Default:** the canvas is the crop. The info panel names the pages left out by
    colour, most first: "2057 outer solid pages not shown (opaque black ×2057)"
    (`pimg_outer_solid_pages`, `describe_outer_solid_pages`, `ExtractedEntry::preview_note`).
  - **"Full atlas"** (the image toolbar, PIMG previews only; off by default, kept for
    the session, not saved): the canvas is every page's and the same line says "shown".
    `set_pimg_full_atlas` / `pimg_full_atlas`; `composite_pimg(..., full_atlas)`. The
    worker reads the setting once, so the result records the extent it drew
    (`ExtractedEntry::pimg_full_extent`); toggled again while the atlas loads, the result
    is extracted again at the current extent rather than shown (`settle_extract_result`).
    On a pane too narrow for it beside the channel buttons, the button starts a second
    toolbar row (`full_atlas_button_place`).
  - **Export:** there is no PIMG image export. "Export Compressed/Decompressed" write the
    entry's bytes, which hold no pixels; the `GW2_PIMGTEST` debug BMP is the preview, made at
    startup before the toggle can be set, so it is the crop.
  - The real-data census (`pimg_dat.solid_colour_pages_across_every_atlas`) checks both
    modes on every atlas: no page outside the full extent; the crop equals the textured
    rectangle, leaves out exactly the outer solid pages and reports them all.
- **Large maps are shown whole, page by page (2026-12-21).** Before, an atlas
  with more than 300 textured pages had every n-th page decoded into a ≤2048 px
  picture: the Tyria map (fileId 97460, base 763745) came out as dots on black.
  - **Survey** (archive build 823656, `pimg_paged_dat.survey_of_every_atlas`; 3,313 PIMG
    files, 3,298 with pages):
    - Layers: 3,009 atlases have one, 289 have two (274 = 512 px DXT5 + 512 px DXT1,
      15 = BC7 + BC7). **A second layer is not a lower-resolution level**: it has the same
      page size and its own pages (8,534 pages of layer 1 against 74,376 of layer 0). No
      atlas has more than two. `rawDims`/`rawFormat` are 0 everywhere and no atlas has
      `rawPages`.
    - Page sizes: 512×512 everywhere except 636 atlases of 1024×1024 DXT5. Formats: DXT5
      (2,361 + 636), DXT1 (12), BC7 (15), DXT5+DXT1 (274).
    - Size: 609 atlases are larger than 2048 px on a side (156 of them two-layer), 298
      larger than 8192, 197 larger than 16384. **20 have 300 or more textured pages**: the
      ones the old preview could not draw. No atlas of 2048 px or less has that many.
    - **The page textures have no smaller mips**: of 823 sampled across those 20, none has
      more than one mip and all are exactly page-sized. A smaller view has to be averaged
      down from the full pages.
    - The Tyria map: 80×112 pages of 512 px DXT1 = 40,960×57,344, 8,958 textured + 2 solid.
      The same 5:7 shape exists as separate files at lower sizes: base 744933 (40×56
      pages), 763729 (20×28) and five 5×7 files (164557, 191111, 280008, 284402, 376862).
      Corrected 2026-12-30: they are the zoom steps of the world map. The files do not link
      them, but the floor objects of the content packs do (type 275): which picture is which
      floor, zoom and set is in [gw2-engine-world-map.md](gw2-engine-world-map.md), section 3.
    - **What the 3,313 are** (2026-12-30): 289 terrain pictures, 932 pictures of world map floors and 2,092
      insides of buildings. The alpha of the explored floor pictures is the depth of water, not
      see-through: land has alpha 0. Castlemist blended by it and so hid the land; now it paints the
      game's water (`format::paint_map_water`) on a solid picture and names all of them
      (`format::MapPictures`, read by `world::read_map_pictures`; `gw2dat_cli map-pictures`).
  - **Two layers are data, not a picture (2026-12-29).** All 289 two-layer files are
    terrain control images, and both layers have a page in every cell. Layer 0's R, G, B
    and A are four blend weights; layer 1's red is brightness, blue saturation and green
    reflection. Drawn over each other, layer 1 hid layer 0, and an alpha (weight) of 0
    hid the other three. So the preview and the map view put the layers side by side,
    layer 0 left, copy each channel as stored, and average each on its own
    (`PimgAtlas::isData`, `PagedImage::data`; example fileId 2687871). Turn channel A off
    to see the colours where alpha is 0. One-layer files draw as before. After upstream
    d65375f and 3c1cafc (Ridwan Hidayatullah).
  - **Shape** (`extract/pimg_paged.h`): an atlas larger than 2048 px on a side is also
    handed on as a `PagedImage`: the page grid, each page already located in the archive
    (offset, size, compressed), so a loader needs only the archive's path.
    **A cell keeps every page it has**, in the order `composite_pimg` draws them: the
    solid ones, then the textured ones, each in file order, blended one over the other
    with the same function (`paged_blend`). 155 large atlases have cells with two
    textures (all of them two-layer files, whose layers stand apart since 2026-12-29). Level L draws a page at `page >> L` px; pages
    are always read whole and averaged down, colour weighed by alpha.
  - **Limits** (a damaged file must not ask for gigabytes): a page of at most 2048 px a
    side, at most 2^19 cells, and at most 12 million pixels at the coarsest level. Real
    files: 512 and 1024 px pages, 27,738 cells at most. Past them an atlas is not paged
    (`PagedImage::within_limits`) and the composed preview shows as before.
  - **Viewer** (`ui/shell_paged.h`, `ImageHub::set_paged`): a small picture of the whole
    map (the finest level of at most 4096 px a side and 12 million pixels; Tyria: 32 px a
    page, 2560×3584) fills in coarse to fine, each page's mean colour standing in until it
    is read. A worker thread draws it for the channel buttons; the UI thread only swaps it
    in. Zoomed in past that, 512 px pieces for what is on screen are loaded on worker
    threads (half the PC's threads, 2 to 12) and drawn over it. The level is picked for
    zoom × the screen's scale factor, so 150 % scaling is sharp. Leaving the entry drops
    the loader: its threads stop and a late piece has no slot to go to. A page that cannot
    be read is drawn as a dark red crossed block and counted in the toolbar label. Rotate
    is off for a paged map (pieces are placed by the grid).
  - **Memory** for one map on show: **cached pieces are capped at 128 MB**
    (`kPagedCacheBytes`), least recently seen dropped first, never one the view needs. A
    view that would need more than the cap is drawn one level coarser (1024 px pages in a
    3000×1900 pane at 51 %: 35 pieces of 4 MB, so level 1 is drawn). The pieces on show
    are also held as the images drawn: as much again for those. The overview is at most
    48 MB (Tyria 37 MB), held twice (the loader's and the image drawn), a third time for a
    moment when a fresh one replaces it. Each worker holds a page or two (1 to 4 MB each)
    and the piece it builds.
  - **Preview of the 20 largest** (`composite_pimg`): no textures are decoded any more,
    only solid pages are painted (`ExtractedEntry::pimg_pages_deferred`); the map view
    replaces it. The classic pane and `GW2_PIMGTEST` therefore show those 20 as blank.
    Every other atlas, paged or not, composes exactly as before
    (`pimg_paged_dat.small_atlases_are_composed_as_before`, hashes from the build before),
    and the map view of one draws what that preview draws
    (`pimg_paged_dat.cells_with_two_pages_are_drawn_as_the_composed_preview`).
  - **Save picture…** (paged maps only): a menu of every level with its pixel size. Up to
    40 million pixels it is one PNG; larger is cut into parts of at most 4096 px, between
    pages, named `_rNN_cNN`. Tyria at full size is 10×14 = 140 parts. Parts already in the
    folder are asked about once. Each file is written whole or not at all
    (`sky::write_png`, `core::write_atomic`), a failed write is an error, and names may
    hold any character. The button reads **Cancel save** while a save runs; a stopped
    save says how many pictures it wrote. Only the PNG encoding of the part in hand
    cannot be cut short, so closing the app does not wait for it.
  - **Measured** (this PC, Debug build, 97460): extraction 1.7 s; first whole picture
    0.11 s after; every page read 4.5 s; the test program peaked at 408 MB, of which
    155 MB was there before the map opened (the archive's file table). Per page at -O2:
    read 0.7 ms, inflate 0.55 ms, BC decode 0.65 ms.
  - **Left out:** a disk cache; using the sibling lower-size files; rotate; one single
    file for a full-size export.

### cntc (content datastore) — summary text preview
- Container `cntc`, PF v5, single chunk `Main` = **`PackContent`**. `parse_cntc_summary`
  reads 11 `{u32 count, i64 selfRelPtr}` arrays @ base+4+i·12 (base = chunk+16), order:
  typeInfos, namespaces, fileRefs, indexEntries, localOffsets, externalOffsets,
  fileIndices, stringIndices, trackedReferences, **strings**(wchar_ptr[], codenames like
  `FOyVJ.AL3Ye`), **content**(byte[] blob ~8.5 MB). Shows counts + namespace names +
  first 60 codenames → `PreviewKind::Text`. Verified 1282844/1282837/1282833.
- **Asset-reference view (§2c)**: the cntc preview now also lists the external assets it
  references — `cntc_referenced_asset_ids` (fileIndices→fileId) + `classify_fileid` (peek
  each entry's magic) → e.g. 1282844 = "References 2178 fileIds: 73 texture / 22 model / 17
  audio / 1 AMAT". Counted before the shared table was known (§2c); cntc does reference textures, models and audio.

### Also identified (not fully parsed)
- **prlt** container → chunk `mfst` v2 = `ContentPortalManifest` (portal→asset dep table).
- **AMSP** was earlier mis-called "metadata only" — corrected (it references sounds).

### The TOOL chunk of model files: no file has one

The client's record table has a `TOOL` chunk for MODL files, and two of its records are broken, so our struct
template leaves them out. The layout is known: [ascalon](https://github.com/valaphee/ascalon) (MIT) lists versions
0 to 16 in `asset/packfiles.xml`. It would hold names: of materials, clouds, emitters, obstacles, streaks,
lightning, blit textures and high-detail animations.

Checked 2026-12-29 on the whole archive, not a sample: the first 16 bytes of each of the 823,656 rows were read, every
pack file of type MODL was unpacked whole with its checksums, and its chunk headers were walked to the last byte.

- 201,165 MODL files, none that failed to unpack, and every walk ended exactly at the file's end.
- **`TOOL` chunks: 0.** A second search for the four letters anywhere in those files: 0 too.
- The walk does find chunks: `MODL` 185,893 (v65 to v70), `GEOM` 185,893, `SKEL` 185,893, `ROOT` 185,892,
  `ANIM` 201,165, `COLL` 112,745, `PRPS` 93,295, `GAME` 92,612.
- The 2,865 AMAT files have none either.

So the names were cut before the files were packed for players. There is nothing to read, and no reader was added.

---

## 2. RESEARCH — cntc ↔ text-pack ↔ asset (the "asset database" question)

**Hypothesis:** cntc is GW2's content/asset database; content objects reference textures/models by
file AND text (names/descriptions) by textId. Both halves hold; the first is in §2c.

> **Text (settled 2026-12-29):** records hold textIds as plain fields, proven for spoken lines and scenes
> (types 141 and 41, [gw2-text-pack.md](gw2-text-pack.md)). `stringIndices` are not that link: they point into
> the cntc's own codename table. The name field of items and skins is not found.

### 2a. Text-pack system (txt*) — CONFIRMED via IDA + template
Three separate packfile containers, all part of GW2 localization:
- **`txtm`** → `TextPackManifest` = `{ dword stringsPerFile, TextPackLanguage languages[] }`;
  `TextPackLanguage = { filename filenames[] }`. **This is the index.**
- **`txtv`** → `TextPackVoices` = `{ TextPackVoice voices[] }`, `TextPackVoice={textId,voiceId}`.
- **`txtV`** loads chunk **`vari`** → `TextPackVariants` = `{TextPackVariant variants[]}`,
  `TextPackVariant={textId, dword variantTextIds[]}`. ⚠ Read here as textIds of gendered/plural forms;
  they are **voice ids**, 5 races x 2 sexes (VERIFIED 2026-12-21, [gw2-text-pack.md](gw2-text-pack.md)).
- **`txtp`** → `TextPackPasswords` = `{ dword stringCount, TextPackPassword passwords[] }`,
  `TextPackPassword={dword textId, qword password}` — **per-string RC4 keys** (encrypted strings).

IDA: text-pack class vtable @ `0x142a28860`. Lazy-load methods (each pulls one chunk via
generic chunk-loader `sub_140DDA130`):
- `sub_1410CAA40` loads `txtm` (fourcc 1836349556) → field +0x48
- `sub_1410CAAF0` loads `txtV`/`vari` → +0x58
- `sub_1410CABA0` loads `txtv` → +0x60
- caller/holder: `sub_1410CBC80`.

### 2b. The resolution chain — WORKS from a textId on, real strings extracted
```
textId  (a name/description string-ID; a cntc record holds it as a plain field, see above)
  → txtm manifest: file  = languages[lang].filenames[ textId / stringsPerFile ]
                   index =                            textId % stringsPerFile
  → that data file is a `strs` string table
  → UTF-16 string at [index] = the text
```
Verified with txtm **110865**: stringsPerFile=**1024**, **6 languages** × **1169**
data-file fileIds. Lang0 (English) `filenames[0]` = fileId **2440724** → a `strs` file
(castlemist already decodes strs). Real strings decoded from it:
- "Wildflame Caverns", "Double-click to gain karma.",
  "Double-click to unpack a full set of level 80 armor."
- (Locked/encrypted records show trailing garbage; plaintext ones decode directly. The
  RC4-locked ones need the `txtp` password for that textId.)

Lang→fileId bases in 110865: lang0=2440724.., lang2=2441716.., lang3=2442708..,
lang4=2443700.. (each +992 apart, 1169 files each; lang1 empty).

### 2c. cntc → asset (texture/model) reference mechanism — **CONFIRMED** ✅
**A content record names a file by its place in one shared list, and the `fileIndices` fixup table marks
where in the content blob those places are written.**

- `fileIndices` = `PackContentFileIndexFixup{ u32 relocOffset }`, 4 bytes each, packed at its dataOff.
- For each fixup: **`fileId = fileRefs[ rd32( contentDataOff + relocOffset ) ]`**. relocOffset counts from the
  start of the `content` array. `fileRefs` sits in the root pack only (1282830, 91,624 entries); it is empty in
  the other 31.
- VERIFIED 2026-12-29 on the live Gw2.dat: 471,997 slots in the 32 packs hold 91,616 different values, the
  highest 91,623, exactly the table's last place. `format/content_map.h` reads them so, checked against the
  game's API (item 76158 → icon 1200325).
- This note first called the values raw fileIds, probably as some are also the ids of textures. That
  reading was wrong; it is also why "some values don't resolve".
- The other fixup tables: `stringIndices`→codename strings, `externalOffsets{relocOffset,targetFileIndex}`→
  other content files, `localOffsets`→self-relative pointers in the file.

- **IDA oddity (still true):** fourcc `cntc` (63 6E 74 63) has **ZERO occurrences** in the
  exe — the client doesn't parse cntc with a hardcoded fourcc; content is consumed via the
  generic packfile/type registry. (txtm/txtv/txtV DO appear as literals.) So to fully build
  the content→asset map you still need the per-type SCHEMA (which record field is icon vs
  model vs name-textId).

---

## 3. TODO / next steps (unfinished)

1. ~~Prove cntc → texture/model~~ **DONE (§2c).** Only 1 cntc container was found via scanpf (idx 6858),
   with fileRefs=0; [gw2-chat-links.md](gw2-chat-links.md) counts 32 packs and names the root pack that
   carries fileRefs.
2. **Content schema** — per `PackContentTypeInfo` (guidOffset, uidOffset, dataIdOffset,
   nameOffset, trackReferences), figure out which field of a content record is the icon
   texture vs model vs name-textId. Needs the master manifest's typeInfos + the record
   layout in the blob. Big effort ≈ reimplementing GW2's content datastore.
3. **RC4-locked strings** — for encrypted `strs` records, pull the qword password from the
   `txtp` chunk for that textId and RC4-decrypt. (Plaintext records already readable.)
   castlemist's `strs_view.cpp`/`gw2strs` already flags packed/`baseChar!=0` (RC4) records.
4. **Optional castlemist feature**: a "text pack" browser — given a txtm, resolve any
   textId to its string by following the chain above (reuse the existing strs decoder).
5. **Optional**: lazy-load AMSP/ABNK sounds on selection instead of loading up to 512
   upfront (removes the 512 cap; instant open).

## Key reusable facts
- **GW2 filename→fileId decode** (used everywhere: model/PIMG/AMSP/cntc/txtm filerefs):
  field is a self-relative ptr (32-bit in PF v1, 64-bit in PF v5) → record `{u16 lo,u16
  hi}` → `fileId = 0xFF00*hi + lo - 0xFF00FF`. (= `castlemist::model::decodeFilenameAt`.)
- **PF v1 = 32-bit ptrs, PF v5 = 64-bit ptrs.** array_ptr = `{u32 count, ptr}` (ptr 4 or 8
  bytes, self-relative from its own position). Chunk header = 16 bytes (fields at chunk+16).
- Sniff→mftIndex map used in tests: txtm 110865→58569, txtv 198300→69219, txtV 198298→156893,
  cntc 1282844→790199, AMSP 9235→11470 / 87633→95992.
