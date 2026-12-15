---
id: atex-bc7-fix-spec
type: research
title: "ATEX Decoder Fix Specification \u2014 `gw2_atex.hpp`"
topics:
  - textures
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
---

# ATEX BC7 constant-color fill

The game runs the mip flag `0x8` constant-color pass for BC7. The earlier
specification incorrectly excluded BC7 from that pass. BC7 uses format
capabilities `0xB1`, which select a 16-byte block with two 8-byte halves.
The color-plane capability `(capabilities & 0x210) != 0` is set for BC7, so
the game consumes the 24-bit RGB value and the run stream when the mip has
flag `0x8`.

Each filled block keeps its first half from the raw plane. The decoder writes
the constant BC1-style block into its second half and skips that block during
the subsequent color-plane copy. BC7 pixel decoding then interprets the
reassembled 16 bytes as a BC7 block.

Flag `0x1` applies to formats with a color plane, no alpha plane, and no DXTL
extra plane. This excludes BC7 because it has two planes. Its fill bytes are
`FE FF FF FF FF FF FF FF`. Flag `0x200` selects a separate dictionary codec
before any constant-fill passes.

See the codec trace in [GW2 ATEX inflate](gw2_atex_fix.md) and the synthetic
`atex.bc7_color_fill_reconstructs_the_second_half` test.
