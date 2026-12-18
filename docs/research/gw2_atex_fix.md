---
id: gw2-atex-fix
type: research
title: "GW2 ATEX inflate"
topics:
  - textures
  - binary-formats
confidence: unassessed
validation: unassessed
provenance:
  - ImgAtex_Decode and ImgAtexCommon_DecodeRleBlocks in Gw2-64.exe
implementation:
  - include/castlemist/native/gw2_atex_inflate.hpp
samples: []
---

# GW2 ATEX inflate (from Gw2-64.exe, MD5 c8dd1daa0ba5ce19700dabd5a789fcca)

Functions: `ImgAtex_Decode` 0x140B86B70, `ImgAtexCommon_DecodeRleBlocks` 0x140C213F0,
`ImgDxt_MakeConstantColorBlock` 0x140BFAFC0, `ImgAtex_MirrorTerrainBorders` 0x140B86620.

Input is the MFT entry *after* the Gw2.dat decompression (that layer is separate).

## Container
    u32 magic   ATEX ATTX ATEC ATEP ATEU ATET   (no effect on pixels)
    u32 fourcc  DXT1-5 DXTA DXTL DXTN 3DCX BC5X BC7X, or NNCU (uncompressed)
    u16 width, u16 height
    per mip:  u32 size, u32 flags, payload

The game checks that `size` is at least 8. Castlemist also checks that it fits
in the remaining entry. The codec determines the next mip position from the
bytes it consumes. Block formats stop when width or height drops below 4.

## Block layout
A block is one or two 8-byte halves. BC1/DXTA: 8 bytes. DXT2-5, DXTN, 3DCX, BC5,
BC7, DXTL: 16 bytes (first half, second half).

3DCX uses the legacy 3Dc order (green, then red). BC5 stores red, then green.
The RGBA decoder returns red for the tangent coefficient and green for the
bitangent coefficient. On the mirrored worm (MODL fileId 24471, AMAT 18023), the
vertex shader passes T and B independently and the pixel shader applies the red
and green coefficients to them. Reading 3DCX as BC5 sends the wrong component
across the mirror line and produces a hard lighting seam. Shader and Game 1:1
share this texture decode. Live Game 1:1 submits the original vertex bytes and
the atlas bake repacks vertices from the decoded mesh.

Evidence for the order (R38, 2026-12-16):
- A second, unrelated material agrees with the worm's. On MODL 2388319 (packed
  frame, mirrored UVs), AMAT 511755 VS 0 normalises TANGENT and BITANGENT
  separately. PS 67 samples the 3DCX normal map 2388315 as `.xy * 2 - 1` and
  computes `x * T + y * B + z * N`. No cross product rebuilds B, so the
  channel order cannot be absorbed by a handedness sign.
- Integrability. A map baked from a surface stores x = -dh/du and y = -dh/dv,
  so dx/dv - dy/du is close to zero only for the true pairing. The residual is
  the squared curl over the summed squared gradients. 399 random
  model-referenced 3DCX maps were measured. Two (1675782, 1792062) have no
  gradient energy and give NaN, so they are excluded. Of the other 397, the
  decoded order (R along +u, G along +v) gives a strictly smaller residual
  than all three alternatives on 357. The mean residuals are 0.162 decoded,
  0.490 with G negated, 0.510 for the old order (channels swapped) and 0.838
  for the old order with G negated. The old order beats the decoded one on 13
  maps, and wins clearly, with less than half the decoded residual, on 1
  (619800). `dat.legacy_3dcx_normal_maps_are_curl_free_in_decoded_order` pins
  four of them.
- Scale. The dat holds 76,552 3DCX fileIds (66,925 entries) and no BC5X
  texture at all. 18,536 of these maps are referenced by 74,110 models, so
  this order applies to every 3DCX/BC5X normal map in the game. Not every
  normal map is one: models also reference 1,191 DDS textures whose inner
  formats were not classified, and some materials use V8U8 normal maps
  (1601536, see `src/extract/model_preview.cpp`). Neither goes through this
  decode.

## Normal mips (flag 0x200 clear)
If flags == 0, only step 3 runs.

1. **Bit stream**: little-endian dwords, consumed MSB first, refilled only when needed.
2. **Constant fills**, in this order, each a run-length pass over blocks not yet taken.
   Run token: `1` = 1 block, `01` = 18, `00xxxx` = 17 - xxxx (2..17). Then 1 bit "fill this run?". Passes 0x2/0x4 add, if set, 1 bit
   choosing the value or zero.

| flag | formats | prefix | writes |
|---|---|---|---|
| 0x1 | has colour, no alpha half, not DXTL | - | `FE FF FF FF FF FF FF FF` |
| 0x2 | DXT2, DXT3 | 4-bit alpha | nibble repeated over 8 bytes |
| 0x4 | DXT4, DXT5, DXTA, DXTL | 8-bit alpha | `a a 0 0 0 0 0 0` |
| 0x8 | has colour, **including BC7** | 24-bit RGB | constant BC1 block |

3. **Raw planes**: byte-align (give back an unread whole dword, drop other bits), then
   all first halves (8 bytes each), then all colour dword 0, then all colour dword 1,
   skipping blocks already filled. For BC7/BC5 the second half is split this way too.
4. **Flag 0x10** (256x256 DXT2/DXT3 only): border blocks are skipped above and then
   mirrored from interior blocks. "Border" tests bit (i mod 32) of 0xC0000003.

## Flag 0x200 mips (separate codec, no bit stream)
Every 4 input bytes are consumed in reverse order. First a dictionary of 4 x 8 bytes
per half (one half for DXT1/DXTA, else two). Then codes until each half is complete:

    bits 0-2 n, bit 3 big:  length = big ? 1 << (n+3) : n+1
    bits 4-5 dictionary index, bit 6 which half
    bit 7 literal: length x 8 raw bytes follow (bits 4-5 must be 0)

Leftover bytes in the last dword are discarded.

## Uncompressed (NNCU)
The decoder checks the payload has width × height × bytes-per-pixel bytes
before copying. Castlemist limits each mip to 64 Mi pixels (256 MiB as RGBA8)
and each archive entry to 256 MiB of decoded data. Header peeks allocate
only the requested prefix.

## Bugs found in castlemist's previous decoder
- Flag 0x200 was not implemented.
- Flag 0x1 wrote `FF` x8 instead of `FE FF FF FF FF FF FF FF`.
- Flag 0x8 was skipped for BC7 (see the [BC7 constant-color fill note](atex-bc7-fix-spec.md)).

The [debugging notes](atex-debug-notes.md) record the earlier run-table experiment.
