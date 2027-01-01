---
id: gw2-skin-colors
type: research
title: "The colors of a skin, and the skins that go with a color"
topics:
  - textures
  - equipment
confidence: high
validation: partially-validated
provenance:
  - "Every armor, weapon and back skin with a model in the live Gw2.dat (14,082), read by src/ripper/skin_colours.cpp, 2026-12-30"
  - "The skins' icons in the same archive and the color words in their names, 2026-12-30"
implementation:
  - include/castlemist/ripper/skin_colours.h
  - include/castlemist/ui/shell_skin_finder.h
samples:
  - fileId:217979
  - fileId:543947
  - fileId:2423967
name: gw2-skin-colors
description: "How Castlemist reads the main colors of every skin (armor in its own dyes, weapons and back items through the game's shaders), how it finds skins for a color, how well that works against icons and names, and how long it takes"
metadata:
  node_type: memory
  type: project
  modified: 2026-12-30
---

# The colors of a skin, and the skins that go with a color

The dye helper's page **Skins** lists skins that already have a picked color. This note says how it is measured and how far to trust it.

## How a skin is read

1. The model is loaded with the small copy of each picture.
2. **Armor** gets its own first dyes, on the first race that has the piece (a human man first).
3. **Weapons and back items** go through the game's own shaders on the processor, in a plain light, 32 x 32 for each material. A back
   item gets its own dyes first. This step is needed: on many weapons the picture is only a mask. The Crimson Vanquisher set
   (model 2423967) is all cyan in its picture, and black and red in the game.
4. 9,216 places spread evenly over the surface are looked up, so a color counts for the surface it covers. Parts of a picture that no
   triangle uses do not count. Holes, glow sheets and the wearer's skin are left out.
5. The places are grouped to at most 8 main colors with their shares.

A skin has the picked color as far as its shares are near it: full up to a color distance of 5, nothing from 18 on (CIEDE2000, with
lightness counted half, as one color is darker in the folds). The list is sorted by that share. Below 5% a skin is not listed.

## How well it works

There is no list of right answers, so two things of the game were used as a check.

**Icons.** Does at least half of what was measured show in the skin's own icon (distance under 12)? The same question with the
icon of another skin tells what chance alone gives.

| | its own icon | another skin's icon |
|---|---|---|
| Armor (1,454 looked at) | 74% | 55% |
| Weapons (2,511) | 72% | 52% |
| Back items (157) | 75% | 54% |

With the plain pictures in place of step 3 weapons had 71% against 56%, and back items 73% against 60%.
The difference is what counts, and it is not large: read the list as "worth a look", not as proof. Icons are small paintings with colored backgrounds, so nothing gets near 100% or 0%.

**Names.** Skins with a color in their name, and where they stand in the list for that color:

| Word | Skins | In the list | How long the list is, of 14,082 | Where half of them stand |
|---|---|---|---|---|
| Azure | 17 | 16 | 1,256 | top 3% |
| Verdant | 36 | 33 | 728 | top 3% |
| Scarlet | 11 | 9 | 2,072 | top 3% |
| Crimson | 87 | 74 | 2,292 | top 4% |
| Golden | 26 | 24 | 3,028 | top 8% |
| Red | 17 | 16 | 2,072 | top 8% |
| Onyx | 33 | 33 | 11,187 | top 11% |
| White | 38 | 23 | 2,843 | top 16% |
| Jade | 82 | 31 | 417 | - |
| Gold (mostly Gold Fractal weapons) | 51 | 2 | 3,028 | - |
| Violet | 19 | 0 | 1,145 | - |

All 16 words together: 409 of 586 are in their list. A skin with the color in its name has it on 23% of its surface, any skin on 12%.
Most of the game is dark: a very dark color finds four of five skins, so only the first ones say something.

What does not work:

- **Shiny metal.** Gold and brass live from what they mirror, and the plain light has nothing to mirror. The Gold Fractal weapons read as brown.
- **Glow and particles** are left out: a Glowing Purple Mask is grey.
- **Names lie.** Violet Antique weapons are grey metal with a violet glow, White Mantle weapons are mostly gold.
- A few hundred skins have no color at all: only effects, or a model that does not load.

## How long it takes

On 6 threads the 12,043 different looks took 6 and 9 minutes, both while other programs kept the processor full. The result (about 450 KB) is kept as `skin_colors.bin` beside `content_map.bin`, for one Gw2.dat. When the window
is closed early, what was read is kept and the next time goes on from there. After a game update all is read again.
