---
id: gw2-texture-upload
type: research
title: "Texture upload"
topics:
  - textures
  - materials-shaders
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation:
  - tools/ida_restore_symbols.py
  - tools/structs/gw2_ida_types.h
samples: []
name: gw2-texture-upload
description: "Decoded pixels to GPU texture — BgfxTexture.cpp traced end to end, the DdiTexture layout with both format fields, and the lock/staging protocol"
metadata:
  node_type: memory
  type: project
  modified: 2026-08-16
---

# Texture upload

Closes the open item in [[gw2-render-asset-pipeline]]: *"Texture upload was not traced.
`BgfxTexture.cpp` was enumerated (18 functions) but no entry point was named."*

All 18 are now named. The ATEX/DDS *decode* side stays where it was, in
[[gw2-cmp-img-symbol-map]] — this note picks up where that one stops, at decoded
pixels in system memory.

## The chain

```
Gw2.dat entry
  -> Cmp_Decompress                      (dat block codec)
  -> ImgDecode_Run                       (probe magic, pick codec)
  -> ImgAtex_Decode / ImgDds_Decode / …  (decoded pixels, GR_FORMAT)
  -> BgfxTexture_UploadLevels   0x140B15850   <- entry point
       -> BgfxTexture_Lock3d    0x140B16D50   staging buffer per mip
       -> GrFvf-style convert into staging
       -> BgfxTexture_UnlockBoxes 0x140B17BE0 flush dirty boxes
  -> BgfxTexture_CreateBgfxTexture 0x140B16B20
       -> bgfx::createTexture2D / 3D / Cube
```

`BgfxTexture_UploadLevels` is the one to breakpoint. Its signature falls out of the
asserts at `BgfxTexture.cpp:1485-1489`:

```
(texture, startLevel, endLevel, srcFormat, srcBits, startSlice, endSlice, dims, …)
  texture     != nullptr
  startLevel  <  endLevel
  BgfxTextureIsValidFormat(srcFormat)      -> srcFormat <= 0x25
  _srcBits    != nullptr
  startSlice  <  endSlice
```

`srcFormat <= 0x25` is exactly the `GR_FORMAT` range (38 members, `GR_FORMATS = 38`),
which is a nice independent confirmation that the enum in
`tools/ida_restore_symbols.py` is complete.

## DdiTexture — two format fields, not one

This is the part that will bite anyone reading the create path casually. The engine
format and the bgfx format are **both** stored, four bytes apart:

| off | field | note |
| --- | --- | --- |
| `+0x00` | `u16 m_handle` | `bgfx::TextureHandle`, `0xFFFF` = invalid |
| `+0x04` | `u32 m_type` | `DDI_TEXTURE_2D` 0, `_3D` 1, `_CUBE` 2 |
| `+0x0C` | `u32 m_format` | **GR_FORMAT** — what the lock paths use |
| `+0x10` | `u32 m_bgfxFormat` | **bgfx::TextureFormat** — what create passes |
| `+0x14` | `u32 m_dimsX` | |
| `+0x18` | `u32 m_dimsY` | |
| `+0x1C` | `u16 m_depth` | 3D only |
| `+0x1E` | `u8 m_numMips` | last create arg, only when mips are on |
| `+0x20` | `u16 m_levels` | asserted `== 1` for 3D |
| `+0x24` | `u32 m_flags` | see below |
| `+0x28` | `DdiTextureLock *m_lock` | non-null only while locked |

`BgfxTexture_Lock2d` reads `ImgCalc_LevelPitchAndBytes((GR_FORMAT)*(a1 + 12))` while
`BgfxTexture_CreateBgfxTexture` passes `*(a1 + 16)` straight to `bgfx::createTexture2D`.
Conflate them and every pitch calculation comes out for the wrong format.

`BgfxTexture_ResolveFormat` (`0x140B14FC0`) is what fills `+0x10` from `+0x0C`, and it
warns on two failure modes worth knowing about: *"Even though we found a supported
actual format, we still resolve an unknown internal format"* and *"Expected a depth
format, but we got something else…"*.

## Flags

Recovered from the shift/mask code rather than from any name table, so the bit
positions are certain but three of the names are not:

| bit | value | name | evidence |
| --- | --- | --- | --- |
| 5 | `0x00000020` | `DDI_TEXTURE_SRGB` | disables mips in create |
| 15 | `0x00008000` | *unnamed* | -> bgfx flags bit 44 |
| 22 | `0x00400000` | `DDI_TEXTURE_LOCKED` | `(m_flags >> 22) & 1`, then `|= 0x400000` |
| 23 | `0x00800000` | `DDI_TEXTURE_MSAA` | pulls sample count from config id 7 |
| 25 | `0x02000000` | `DDI_TEXTURE_CREATE_FAILED` | set when bgfx returns `0xFFFF` |
| 27 | `0x08000000` | *unnamed* | -> bgfx flags bit 46 |
| 28 | `0x10000000` | `DDI_TEXTURE_RENDER_TARGET` | -> bit 47, disables mips |
| 31 | `0x80000000` | *unnamed* | -> bgfx flags bit 43 |

The unnamed three are named `DDI_TEXTURE_FLAG_BIT15/27/31` in
`tools/structs/gw2_ida_types.h`. Treat those as placeholders — the bit position is
measured, the meaning is not.

## The lock protocol

One allocation of `bytes + 16`; the header is the descriptor, the tail is the pixels.

```c
struct DdiTextureLock {
    u32 level;       // +0x00
    u32 pitch;       // +0x04  returned through outPitch
    u32 slicePitch;  // +0x08  returned through outSlice
    u32 bytes;       // +0x0C
    // +0x10 : staging pixels -- this is what TextureDataPtr() returns
};
```

Three lock entry points, one per texture type, each asserting its own `m_type`:
`BgfxTexture_Lock2d` (`0x140B17180`), `Lock3d` (`0x140B16D50`), `LockCube`
(`0x140B16F70`). Unlock is split by geometry rather than by type —
`BgfxTexture_UnlockBoxes` for volumes, `BgfxTexture_UnlockRects` for surfaces, both
funnelling into `BgfxTexture_UploadLockedRect` (`0x140B18290`), which asserts
`rectMemStart + rectMemSize <= m_lock->bytes`.

Nesting is not supported, and the code says so in an unusually candid fatal:
*"Attempting to take a second lock on a texture. This might be ok buts its untrod
territory."*

## Resize

`BgfxTexture_DownRes` (`0x140B17500`) halves through `bgfx::blit` and needs
`BGFX_CAPS_TEXTURE_BLIT` plus `GetType() == DDI_TEXTURE_2D`. `BgfxTexture_UpRes`
(`0x140B17820`) refuses render targets outright (*"cannot upscale render targets"*)
and validates both the current and target formats before touching anything.

## Mip chains stop at 4x4 (2026-08-19)

An atex mip chain does **not** run to 1x1. Measured on model 291977's material
textures (`gw2bgfx_probe`, which now prints a per-texture table): a 512x512 DXT5
carries 8 levels and a 256x256 carries 7 — both bottom out at **4x4**, one BC
block. A full chain would be 10 and 9.

That matters for anything that hands the file's levels straight to bgfx.
`createTexture2D(..., hasMips=true, ...)` sizes the texture for the *whole* chain
down to 1x1 and will sample the tail levels, so the last two are read whether or
not they were uploaded. The 1:1 surface now uploads the file's own levels — that
is what the client samples — and only synthesises past where the file stops, with
a 2x2 box filter.

The failure this fixes is not subtle-but-harmless: uploading a lone level 0 to a
mipped texture leaves bgfx nothing to minify into, so distant surfaces crawl and
grazing-angle surfaces — most of a creature's body — smear. The sampler is
created `BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC`.

Two smaller things settled in the same pass, both already true of the D3D path
and now of the bgfx one:

- **The full/reduced pair applies here too.** Most textures ship twice: file F
  reduced and file F+1 full, same format, same picture and exactly double the
  dimensions; which member a material's fileId names is not consistent. The two
  rows are often next to each other in the MFT but need not be (2026-12 archive:
  74177 / 74178 sit three rows apart, 2192177 / 2192178 161 rows apart, and the
  row before 2192178 is an unrelated DXT5 of half its size). `texture_entry`
  pairs by file id, format, size and pixels, never by row order. See
  the full/reduced entry in [[castlemist-app]] for the original measurement. The
  1:1 surface took the row verbatim, which is why the same model could come out
  softer there than in "Full" / "Shader".
- **`CTEX` decodes as `ATEX`.** The first byte is aliased (`0x43` -> `0x41`)
  before parsing, consistent with [[gw2-atex-atep-decode]]'s finding that the
  container magic is write-only.

Still open from that table: three of model 291977's material texture fileIds
resolve to rows that fail `ATEX: bad magic` and fall back to the 1x1 white
stand-in. Whether those references are stale or the fileId -> row indirection is
wrong for them was not chased.

## Not done

- The mip-generation path. `BgfxTexture_UploadLevels` takes `startLevel`/`endLevel`
  and uploads what it is given; whoever decides those bounds was not traced.
- `bgfx::updateTexture2D/3D/Cube` themselves are still `sub_*` — only the create and
  makeRef wrappers were named.
- `GrTexturePool.cpp` (`0x1422F8450`) is unexplored, and `BgfxTexture_Destroy` warns
  *"Attempting to delete unknown texture"* against a pool this note never opened.

See also: [[gw2-bgfx-vendored-version]], [[gw2-cmp-img-symbol-map]],
[[gw2-atex-atep-decode]], [[gw2-render-asset-pipeline]].

## Amendment 2026-12-22: what the archive's DDS files are (not taken)

Upstream castlemist 5028893 (Ridwan Hidayatullah, MIT) decodes block-compressed DDS
model textures to RGBA on the CPU. Before porting it, every "DDS " entry of the archive
was read (18,069 entries, revision `cmrev1:823656:1129292:38e3a3ad...`; "used" = named
as a texture by at least one model in the index).

| Kind | Entries | Used by models | CPU pixels today |
|---|---:|---:|---|
| 2D, 32-bit with alpha (A8R8G8B8) | 2,691 | 674 | yes |
| 2D, 32-bit without alpha (X8R8G8B8) | 931 | 457 | yes, opaque |
| 2D, 16-bit V8U8 | 13 | 6 | yes |
| 2D, 8-bit luminance | 503 | 0 | no |
| 2D, 16-bit with alpha | 5 | 0 | no |
| 2D, fourcc 114 (one float channel) | 43 | 0 | no |
| Cube, 32-bit | 13,857 | 30 | first face |
| Cube, DXT1 | 23 | 22 | no |
| Cube, DXT5 | 3 | 2 | no |
| **2D, block compressed (DXT / BC)** | **0** | **0** | |

**There is no 2D block-compressed DDS in the archive.** The only block-compressed DDS
files are 26 cube maps, which the Game 1:1 view hands to bgfx as they are and which a
flat CPU texture cannot stand in for. So a CPU decoder for BC DDS would have nothing to
decode: not ported. (Block-compressed textures are ATEX files, and those already
decode on the CPU.) All 1,137 2D DDS files that models use decode today.

Two facts from the same pass:

- **X8 padding is real.** 99 of the 931 X8 files store a fourth byte below 255
  (2478888: 7 to 201). Reading it as alpha would make them see-through. None of the
  457 that models use do, so the X8 rule matters for the texture viewer and for any
  later pairing more than for today's models. Pinned by
  `dat.dds_x8_padding_is_not_alpha_and_real_alpha_is_kept`.
- **DDS files come in reduced / full pairs too, and nothing pairs them.** By file id
  and size alone (F and F+1, exactly double), the index shows 1,497 such DDS pairs;
  1,097 of the reduced members are used, by 46,761 models. Example: the jade lamp
  3005990 binds 2478887 (256 x 256, nine mips); 2478888 is 512 x 512 with one mip.
  `texture_entry` only pairs ATEX files, so models load the reduced DDS in every view.
  Not changed here: the pixels of the two members were not compared, and the full copy
  has no mip chain of its own. ~~Open.~~ Closed by the next section.

## DDS pairs: the full copy is used (2026-12-22)

**Proof.** All 1,497 candidates (DDS at file F, DDS of exactly double size at F+1) were
compared pixel by pixel: the larger one box-halved against the smaller one, alpha
included, X8 padding read as opaque.

| What the two files are | Pairs | Same picture | Grid difference |
|---|---:|---:|---|
| F stores a mip chain, F+1 only its top level | 1,380 | 1,380 | 0 to 12.3 |
| Both store only the top level | 114 | 0 | 77 and up |
| The chain is on the larger file | 2 | 0 (one redrawn, one unrelated) | 9.7 and 37 |
| Cube maps | 1 | 0 | 190 |

"Grid difference" is `same_picture`'s measure (mean difference per channel over up to
16 x 16 cell means, 0 to 255); its limit is 24, as for ATEX. The largest real one is
3004940 (12.2, per-pixel mean 12.1 in RGB); the largest alpha difference of a real
pair is 14.7.

**Rule.** The full copy is the reduced file's source with the mips taken off. So a DDS
pair is: both plain 32-bit 2D files with the same pixel flags and masks, consecutive
file ids, exactly double size, **the reduced file has a mip chain and the full file has
none**, and `same_picture` on top. Two header reads and one cached picture check; no
list is shipped. The 114 single-level neighbours are interface pictures (3240740 ...);
no model uses them.

Of the 1,380, 1,374 are 32-bit and 6 are V8U8 (1601536 ...). The V8U8 pairs are left
alone: Game 1:1 hands that layout to bgfx as stored, so the full copy would have no
mips at all. 1,101 of the 1,374 reduced files are used, by 46,886 models.

**Where it applies.** `texture_entry` decides, so everything that asked it already
follows: the model viewer and its Full-res switch, Game 1:1, the look baker
(`decode_texture_full`), the map export, and `gw2dat_cli texture` (which now also
decodes a plain DDS and reports `fullSibling` / `reducedSibling` for it).

**Mips.** The full file stores one level. Game 1:1 box-halves it down to 1 x 1 at
upload, and `decode_texture_capped` builds its chain as for every texture.

**Cost** (debug build, 2026-12-22):

| Case | Before | After |
|---|---|---|
| Model 2601951 (13 pairs), Game 1:1 load | 2.5 s, 527 MiB | 2.8 s, 561 MiB |
| Model 2601980 (9 pairs) | 1.7 s, 449 MiB | 2.3 s, 507 MiB |
| Model 3098764 (7 pairs, 512 to 1024) | 1.95 s, 450 MiB | 2.4 s, 485 MiB |
| Jade lamp 3005990 (2 pairs) | 1.30 s, 381 MiB | 1.35 s, 387 MiB |

(MiB = peak commit of the test process.)

**Maps keep the reduced file.** The map viewer asks for the reduced member, and a DDS
with a mip chain is answered from its own header, so a map loads the same textures in
the same time (the 2,866 textures of map 3043972, the map with the most pairs, 84:
two runs each, 120 and 112 s before, 122 and 112 s after, the same 2,076 MiB of mips).
The map export asks for the full member, capped at 512 px: the same map's textures
went from 3,220 to 3,255 MiB of mips (+1.1%), in the same time within run-to-run
noise (195 and 168 s before, 166 and 181 s after).
