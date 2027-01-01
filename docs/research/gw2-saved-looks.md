---
id: gw2-saved-looks
type: research
title: "The 45 bytes of a look, armor stands, weapon displays and face codes"
topics:
  - binary-formats
  - character-assembly
confidence: high
validation: validated
provenance:
  - Gw2-64.exe, 43,203,976 bytes, sha256 15a948d0deab3441..., read as a file only
  - The ten slider records (content type 137), the Composite, the race animation files and the skins of the live Gw2.dat
  - 170 filled armor stands and the weapon displays of layouts players share in public, read 2026-12
implementation:
  - include/castlemist/format/saved_look.h
  - include/castlemist/format/stand_payload.h
  - include/castlemist/ripper/saved_look.h
  - include/castlemist/armor/stand_figure.h
samples:
  - fileId:1282849
  - fileId:3593934
  - fileId:3378039
---

# The 45 bytes of a look, armor stands, weapon displays and face codes

**Credit.** These projects showed the way. They have no licence, so nothing but facts was taken,
and every fact below was checked again in the client or the game file:

- [GW2Viewer](https://github.com/xvwyh/GW2Viewer) (`Services/Decorations.ixx`): that a layout's
  `<payload>` holds an armor stand's figure or a display's weapon, and its parts.
- [CoS Face Presets](https://github.com/bruceli0305/cos-face-presets): the `CFP1-` codes and that
  they hold the same 45 bytes.

The slider records and palettes were found by Ridwan Hidayatullah; see
[gw2-face-morphs.md](gw2-face-morphs.md).

## The payload

A decoration in a homestead layout may hold one text:

```xml
<prop id="..." ...><payload pt="2" v="1">...</payload></prop>
```

| `pt` | What | The text |
| --- | --- | --- |
| 1 | a sign | its words |
| 2 | an armor stand | four parts with `;` between them, below |
| 3 | a weapon display | the weapon's skin id, decimal |

`v` is 1. An armor stand's four parts:

1. Base64 of 45 bytes: the look.
2. Base64 of 28 bytes: seven `u32` skin ids. 0 is an empty slot.
3. Base64 of 56 bytes: seven times four `u16` dye ids. 0 is none picked, 1 is Dye Remover.
4. The name of the pose, or nothing.

Slot order for skins and dyes: chest, feet, hands, head, legs, shoulders, back.

Decorations 265 and 437 are armor stands (model 3593934), 720 is the weapon display (model
3378039).

## Where the figure stands

The figure's root goes to the stand's own middle, moved by the pose's offset (game units, up is
-Z), and scaled by its height. The pose is a clip of the race's own animation file.

| Pose | Clip | Offset |
| --- | --- | --- |
| `statuesalute`, or no name | `StatueSalute` | -3, 0, -10 |
| `statuecheer` | `StatueCheer` | -3, 5, -10 |
| `statuerelax` | `StatueRelax` | -5, 0, -10 |
| `statueattack` | `StatueAttack` | -3, -5, -10 |
| any other | `StatueSalute` | -8, 5, -10 |

Height: byte 28 from 0 to 15 is `0.9 + byte / 75`. A larger byte is 1.

## Where the weapon hangs

The weapon's `actionpoint:RGripHand` goes to the display's `actionpoint:AttachPoint`, with a move
and a turn by the weapon's type. The move is up by 11 to 68 units. Three types also move sideways.
Types 17 and 18 cannot hang there. 14 skins have a move or turn of their own. The numbers are in
`weapon_hold` in `src/armor/stand_figure.cpp`.

## The 45 bytes

| Byte | What |
| --- | --- |
| 0 | human and norn men: 0 no beard, else beard + 1. Sylvari: strength of the glow, `2 * byte / 255` |
| 1, 5, 13, 17 | the variant of the beard, ears, face and hair. The low 4 bits go to bits 60 to 63 of the piece's token |
| 2 | body type, by the number in the slider record |
| 4, 12, 16 | ears, face, hair |
| 14, 15 | hair colour, second hair colour. A sylvari's hair colour is byte 15 |
| 27 | race: 0 asura, 1 charr, 2 human, 3 norn, 4 sylvari |
| 28 | height |
| 29 | 0 male, 1 female |
| 30 | skin colour |
| 31, 32 | skin pattern (0 none, else pattern + 1), its colour |
| 37 | colour of a sylvari's glow |
| 44 | eye colour |
| all others | one slider each, `byte / 255` from its left end to its right end |

- Faces, hair, ears and colours are places in the race's lists. The client takes the byte modulo
  the length of the list. The second hair colour is the exception: past the end is no colour.
- A slider record gives each slider an option number from 0 to 39. The client has a table from
  the option to its byte: `look_byte_of_option` in `src/format/saved_look.cpp`.
- There is no name, account or gear in the 45 bytes.

## Face codes

`CFP1-` and 108 letters of web Base64: 81 bytes. 32 bytes that are the same in every code, the 45
bytes, and the CRC-32 (little-endian) of the 77 bytes before it. 113 letters in all.

## What is proven, and how

**Proven**, in the client and by data:

- The payload's parts, sizes and slot order. All 170 figures read with none malformed, and all
  1,006 armor skins Castlemist has a slot for are in that slot (61 more it has no slot for).
- The table from option to byte, the race and sex numbers, the pose names, the offsets, the
  height and the weapon table.
- The four clips are in the animation file of all five race files looked at.
- The face variant, byte 13. The Composite has entries with those bits set, for one or more faces of
  every playable race. All use the face's own mesh; only the picture differs. In 41 of 170 figures
  the byte is not 0.
- All 90 of the game's own ready-made looks in the slider records go from 45 bytes to Castlemist's
  choices and back without one changed byte.

**Likely**, not proven:

- The figure hangs on a joint named `singlestep`. The stand's model has none, so Castlemist uses
  the model's own middle.
- The figure and the weapon grow with the decoration's own size.

**Not proven:**

- The finished picture was not compared with the game. No one stood next to the same stand.
- The variants of beard, ears and hair (bytes 1, 5 and 17). They are 0 in all 170 figures, so
  Castlemist only keeps them.

## What Castlemist leaves out

- The figures are still. They have no cloth motion, and a weapon has no sparks or lights.
- Effect sheets wider than 250 units on a figure, like the star field around back item skin 9732.
  Without the game's shader they are solid. It is the only one in 211 figures.
- Character Creation does not show the height. A code copied there keeps it.
- World exports have the empty stand. `homestead.json` has the numbers under `holds`. Still
  missing: writing each figure as a model of its own and placing it.
