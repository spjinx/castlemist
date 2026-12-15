---
id: atex-debug-notes
type: research
title: "GW2 ATEX/ATEP/ATEU decoder \u2014 debugging handoff"
topics:
  - textures
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
---

# GW2 ATEX/ATEP/ATEU decoder debugging notes

The original investigation compared a clean raw ATEU sample with blotchy
ATEX and ATEP samples that used constant-fill passes. The relevant field is
the per-mip flag word. The executable writes the container magic flag as
metadata. `Premult::Auto` leaves RGBA unchanged for every container magic.

| Sample | Mip 0 flags | Original observation |
| --- | --- | --- |
| `decompressed_242312.atep` | `0x0C` | Blotchy output |
| `decompressed_2871.atex` | `0x0C` | Blotchy output |
| `decompressed_27.ateu` | `0x00` | Clean icon |

## Run lengths

The later executable trace confirmed the existing run lengths. Read the
little-endian dwords most-significant bit first. Token `1` covers one block,
`01` covers 18 blocks, and `00xxxx` covers `17 - xxxx` blocks. In the last
case `xxxx` is the four-bit code value, so the lengths range from 17 down
to 2. A set bit follows each run token. Alpha fill passes consume a value
selector only when the set bit is present.

An earlier experiment reordered the entries of the run table using a byte
dump from the executable. It increased the sample's mean alpha jump across
block edges from 16.2 to 51.2. The codec trace explains why the existing
run lengths should be retained.

BC7 consumes the `0x8` pass. Flag `0x200` uses a separate dictionary codec.
See [GW2 ATEX inflate](gw2_atex_fix.md) and the
[BC7 constant-color fill](atex-bc7-fix-spec.md) note for the corrected
decode behavior. The visual cause of the artifacts in the three historical
sample files was not established by the original experiment.
