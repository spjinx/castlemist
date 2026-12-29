---
id: gw2mcp-server
type: research
title: "gw2mcp-server"
topics:
  - textures
  - archive-structures
  - binary-formats
  - tooling
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
name: gw2mcp-server
description: gw2mcp/ is the MCP server wrapping the GW2 RE tooling (dat/decompress/atex/packfile)
metadata: 
  node_type: memory
  type: project
  originSessionId: a0542a2f-d255-494d-a715-cbd001d71151
  modified: 2026-07-24T13:06:17.885Z
---

The MCP server (built 2026-07-08, checked against the real 87 GB Gw2.dat) exposes the reverse-engineered GW2 tools. The heavy
work is in the C++ CLI `gw2dat_cli` (`tools/gw2dat_cli/`); a thin FastMCP Python layer (`mcp/gw2dat/server.py`) runs it. First
tools: gw2_info, gw2_list_entries, gw2_lookup, gw2_resolve, gw2_sniff, gw2_extract, gw2_decode_texture (ATEX→PNG),
gw2_parse_packfile (uses gw2_packfile.json), gw2_decode_strs (Python over the decompressed bytes); since 2026-07-24 also
gw2_compress, gw2_decompress, gw2_encode_texture. The July folder was `gw2app/gw2mcp/`.

## Ids: baseId, fileId, MFT index

- **fileId** = the game's logical id (resolved through the lookup table), the stable locator. **baseId** = 1-based row number;
  **`index` = baseId - 1**, the 0-based MFT row where the bytes are. (An early version of this note said baseId == MFT index:
  wrong.) Shown by fileId 1793212 → baseId 222261, itself a MODL, while the real data (a DXT5 ATEX texture) is at index 222260;
  fileId 3414834 → baseId 256755, data at 256754. The mix-up once gave black silhouettes in gw2gsviewer.
- The same number is often valid both as a baseId and as a fileId, for different files. `gw2_resolve --id N` shows both
  readings. Most ids collected by hand are baseIds: try base_id first.
- **Fixed 2026-12-04 (T02-F02, T08-F10):** `resolve` and `lookup` use the same conversion as extract/sniff
  (`mft_row_of_base_id` / `mft_row_of_file_id` in gw2dat.h); before, they reported the raw baseId. Id 0 is rejected as a
  baseId and as a fileId.

**Migration note: `lookup` JSON (2026-12-04, contract K2; CLI `lookup` and MCP `gw2_lookup`).** `mftIndex` used to repeat
`baseId`; it is now the 0-based MFT row, `baseId - 1`, the value `--index` / `index=` takes. Clients must change three things:
(1) a client that subtracted 1 from `mftIndex` now reads the previous entry and must stop; (2) a miss is `null`, not `0`, and
`0` is a valid row (baseId 1); (3) where a baseId is meant, read `baseId`, not `mftIndex`. `lookup --file-id`: `found` is true
when the fileId is in the file-id table; `found: true` with `mftIndex: null` means the table names a baseId this archive has no
row for, so nothing can be extracted. `lookup --base-id` (0 refused) returns `fileIds` (possibly empty) and `mftIndex` (null
when there is no row). `gw2dat_cli --help` prints the same note.

**Id arguments (review I1, 2026-12-04).** Every fileId / baseId / index argument goes through one checked parser: decimal digits
only, at most 4294967295. A larger value is an error (`out of range`) instead of being cut to 32 bits: before,
`--search-file-id 4294974297` answered as 7001 did. The MCP tools apply the same check before calling the CLI.

`filename` fields decode byte-exact with the game's sub_140DAB4A0 (FileArchive.cpp:702): fileId = 0xFF00*high + low - 0xFF00FF
with a full validity gate; invalid→0.

## Models (2026-07-08)

`gw2model.hpp` walks GEOM (ModelFileGeometryV1.meshes[]→ModelMeshDataV66.geometry→ModelMeshGeometryV1:
verts{fvf,vertexCount,vertices[byte]}+indices[word]) and the MODL materials
(permutations[0].materials[].textures[].filename→fileId); GrFvf decoding is in [[vertex-fvf]]. The FVF fields live in
ModelMeshGeometryV1. CLI `model` exports OBJ+JSON. Checked: vertexCount matches, OBJ bbox == minBound/maxBound.

`tools/viewer/gw2viewer.cpp` is a DX11 model viewer straight from the DAT; `--shot <png>` = one headless frame. It shades with
its own reconstruction, NOT the game's DXBC. Texture roles go by format (materialId/tokens are 0 on these legacy materials):
3DC/BC5→normal, largest DXT→diffuse (tinted by the constant), grayscale diffuse→effect (luminance→alpha, tint, alpha blend, no
depth write). Checked: 291830 rock (surface, lit), 291982 billboard (surface), 291978 (effect, ethereal blended glow; was flat
grey).

**Game-DXBC path:** investigated and rejected here as multi-week work: sub_1402F46E0 = 58-shader table → AMATGRMT reflection
blobs in .rdata (0x141932030+, sizes+textureCount per id); the GPU code is in separate bgfx DXBC VSH/FSH blobs, then of unknown
location. **Solved three days later:** [[gw2-exe-shaders]], [[gw2-shaders-dxbc]].

## Textures

- ATEX family AND CTEX/CTTX/CTEC/CTEP/CTEU/CTET: the C-variants have a byte-identical container (same fourcc+dims+mips) and
  differ only in the 4-byte magic, so the CLI reads C* as A* (reports `aliasedFrom`). Checked by eye with real CTEX icons.
- **Pairs:** GW2 often stores a texture twice, **file F = half res and file F+1 = full res** (same format and picture, exactly
  double dims). Frequent, NOT universal. The two MFT rows are often adjacent but need not be, and the row before a full copy
  can be an unrelated texture of the right size (2192178; Frostfang's 217977 / 127964). A fileId names whichever member the
  caller wrote down, not always the full one. The pair rule is in gw2-texture-upload.md.
- `gw2_decode_texture` uses the app's own pair test since 2026-12-22 (`texture_entry`: file ids, format, size, pixels; before,
  it only looked at row - 1). On the full copy: `isFullResolution: true` + `reducedSibling{index,fileId,width,height}`; on the
  reduced copy: `isFullResolution: false` + `fullSibling{index,fileId,width,height}`; nothing without a pair. Checked on
  74177/74178, 74179/74180, 2192177/2192178, 2192179/2192180, 217977/217978 (test
  `dat.texture_cli_reports_the_sibling_by_file_id`). Reporting the sibling by file id follows upstream 5028893 (Ridwan
  Hidayatullah, MIT). **Also 2026-12-22:** a plain 32-bit `DDS ` texture decodes too (`format: "DDS"`, `mipCount` = stored
  levels) and reports its pair (2478887 / 2478888).

## STRS

`raw-utf16`/`confirmed` records are byte-exact real text; `packed` records are RC4-locked (the keystream needs runtime
state not in a standalone entry), so their text is structural only, NOT solved. Confirmed sample baseIds: 2925, 2930, 632438,
635540, 2878, 2924, 3558, 156894.

## Writing entries: compression and texture encoding (2026-07-24)

**Method 0 encoder** (`cmp_compress_method0.hpp`): BitWriter mirror of the reader, meta-huffman inverse, `assign_codes` = a
line-for-line mirror of the decoder's canonical build (so codes round-trip by construction), package-merge length-limited
Huffman capped at 15 bits, hash-chain LZ77. Key trap: the usable back-distance window is **32768, not 40960**:
DIST_BASE[29]=24576 + (1<<DIST_EXTRA[29]=13) tops out at distval 32767 (indices 30/31 are 0/unused). MAX_MATCH 256
(lenval≤255), MIN_MATCH 3, minMatchAdd=1, fixed 4096-token blocks.

`compress_entry` puts back the CRC framing (inverse of strip_crc32) with **real CRC-32C (Castagnoli, reflected poly
0x82F63B78, init/xorout 0xFFFFFFFF, LE, independent per 0xFFFC chunk + trailing over the final partial)**, confirmed against
live Gw2.dat bytes (every chunk incl. trailing); the output passes the client's checksum validation. Byte-identical round trip
on strs/texture/modl entries incl. a 489KB multi-chunk file (ratios 0.23–0.70).

**Texture encoder** (`gw2_atex_encode.hpp`): DXT1/DXT5 = BC1 color + BC4 alpha, bounding-box endpoints, full mip chain, **raw
flags==0 plane layout** = inverse of inflate_mip's byte-aligned reads: DXT5 payload = [alpha 8B/blk][endpoints 4B/blk=offB]
[indices 4B/blk=offC]. Reads PNG via stb_image.h. Re-encoding a game DXT5 → MAE 0.70/channel, visually identical.

CLI `compress`/`decompress`/`encode-texture`; both encoders check themselves and report `verified`/`meanAbsError`.

**Not implemented (July):** Method 1 (delta), neither way. **Build trap:** a MinGW build must link statically (`-static
-static-libgcc -static-libstdc++`), or the exe fails with exit 127 (missing MinGW DLLs). Archives: Gw2.dat at the Steam path,
Local.dat at `%APPDATA%\Guild Wars 2` (tool argument `local=True`).
