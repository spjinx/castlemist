---
id: gw2-engine-body-and-gear
type: research
title: "How the game builds a dressed character: skin, armor, seams, back items, dyes"
topics:
  - equipment
confidence: high
validation: partially-validated
provenance:
  - Castlemist reading of the game program (build of 2026-12-20), 444 functions, all read
  - Castlemist measurement on the live Gw2.dat, 2026-12-30
  - the public API lists of skins and outfits, for names and as a check of the dye rule
implementation:
  - src/ripper/assemble.cpp
  - src/ripper/atlas.cpp
  - src/ripper/weld.cpp
  - src/ripper/parts.cpp
  - src/ripper/worn_live.cpp
  - src/extract/worn_live.cpp
  - src/ripper/look.cpp
  - src/ui/char_editor.cpp
  - src/ui/dye_dialog.cpp
  - src/armor/dress.cpp
  - include/castlemist/extract/back_item.h
samples: []
---

# How the game builds a dressed character

What the game does from "this race, these skins, these dyes" to one finished body. Three jobs can start from this
note: [bare hands under bracelets](#recipe-1-bare-hands-under-bracelets), [the outfit closet](#recipe-2-the-outfit-closet)
and [the dye helper](#recipe-3-the-dye-helper). What to do first is in [the list for the owner](#list-for-the-owner).

**How it was read.** Three areas of [the program map](gw2-program-map.md): skin pictures and body builds (164 functions),
joining armor meshes (51), dyes (229). **All 444 were read.** Numbers called "counted" come from the archive, on the ten
playable bodies. Marks: PROVEN, LIKELY, OPEN. Names in quotes are ours unless the text says they are in the file.

Older notes this builds on: [the atlas's 16 slots](gw2-armor-atlas.md), [skins and dyes](gw2-armor-skins-and-dyes.md),
[dyes in shaders](gw2-shader-dyes.md), [saved looks](gw2-saved-looks.md).

## Short answers

- **Skin picture.** One picture of 1024 x 1024 (512 at low quality). Skin colour, then pattern, then the untinted parts,
  then hair and beard, then armor. Every colour layer tints the *original* texture, never the result so far.
- **What is hidden** comes from one number per piece (`hideFlags`), not from "something is worn there". 358 of 4,771
  gloves leave the bare hands in view.
- **Hair under headgear.** Headgear of piece type 11 always takes the hair away. Type 13 (masks, glasses, crowns) keeps it.
- **Seams.** The model files list their seam points. The first piece gives its shading and its bones to the others.
- **Thick armor pushes sockets out.** A coat can move the place where swords and back items hang, by up to 14 inches.
  Castlemist knows it since 2026-12-30.
- **Dyes.** A channel is offered when the piece has a mask for it. One flag turns channel 1 into the character's skin
  colour: 484 skins, 460 of them on Sylvari.

## 1. Finding a piece for a body (PROVEN)

- A piece is looked up by race and token in the Composite. If the race lacks it, the race it refers to is tried
  (`variantRefRace`), and so on (`0x1412eb920`). Only Asura and Charr women refer to the men.
- The top 4 bits of a token are a style number. Body skin is `skinbc`, `skinbf`, `skinbh`, `skinbl` (chest, feet, hands,
  legs) plus that number.
- **The body type picks the skin style.** Each of the 79 body types names one, and 23 of them name another style than 0
  (muscles, a thinner body). Six bodies have such types, by the number in the slider record: Human man 1, 2, 3, 5, 6 (styles 1,
  2, 3, 3, 3); Norn man 1, 2; Human woman 3, 6, 9; Norn woman 1, 4; Sylvari man 5 to 9; Sylvari woman 6 to 11. The Sylvari
  have every type twice, once with each skin. The other skin styles in the Composite are not for players.

| `FileData` flag | Meaning | Grade |
| --- | --- | --- |
| 2 | channel 1 takes the **skin colour**, and the dye window does not show it (`0x1412ea320`) | PROVEN |
| 1 | on 99 faces, 26 hair styles, 9 ears, 4 beards | OPEN: no reader found in these areas |
| 4 | on 239 armor pieces, all with a skeleton of their own | OPEN: same |

## 2. The skin picture

Painter `0x1412e9a90`, loader `0x1412ea4c0`. The table with the order is at `0x1421a3f28`.

**Order (PROVEN):** chest, feet, hands, legs, face, hair, ears, beard, boots, coat, gloves, helm, shoulders, headgear of
type 13, leggings. Later wins.

**Place (PROVEN).** The picture of a piece starts at the smallest x and the smallest y of *all* its places: its own, its
overlap mesh's, and those its `hideFlags` name. Headgear also counts the face. Textures are drawn at 2x, as measured before.

**Layers of one piece (PROVEN).** "Tint" is the matrix in [skins and dyes](gw2-armor-skins-and-dyes.md) section 4. Each
line is `result = mix(result, layer, mask)`.

| Piece | 1 | 2 | 3 | 4 |
| --- | --- | --- | --- | --- |
| body skin, face, ears | whole texture, skin colour | texture in pattern colour, by the pattern's mask | texture in hair colour, by mask 1 | **texture untinted, by the cut mask** |
| hair, beard | whole texture, untinted, in its own place | on the face: untinted by the cut mask, or by its own alpha without one | hair colour, by mask 1 | second hair colour, by mask 2 |
| armor | whole texture, untinted, in its own places and the *covered* skin | on *shown* skin: untinted by the cut mask | dyes 1 to 4 by their masks, on both | |

- "Covered" and "shown" skin: a skin place in `hideFlags` only is covered. One in `skinFlags` is shown: the character's
  skin stays, and the piece paints on it through its masks only. **Both the cut mask and the four dye masks count there.**
- Dye paint on shown skin is rare. Of 9,970 pieces that show body skin, 6,417 have dye masks but no cut mask. In a sample of 140
  of those (Human woman, Charr man), 4 have dye paint on 2 % or more of that skin.
- A mask changes colour, never alpha. Alpha comes from the whole-texture steps.
- Normals are copied only where the whole texture is copied. So shown skin keeps the skin's normals.
- **Cut masks keep parts free of the skin colour.** Looked at on four bodies: a Charr's claws, paw pads and mouth, fully; an
  Asura's inner ears, mouth and teeth; on Humans and Norn the eyes fully, and softly the lips, palms and soles. Counted: 478 of 480 faces, 33 of 39 body skins
  and 63 of 89 ears have one. No face, skin or ears use mask 1.
- **Which mesh of a face is the eye:** the one with material 16081. 244 of the 250 faces that are not a Sylvari's have it, but only 162
  call the mesh "eye". A Sylvari's eyes have material 21546.
- Sylvari hair: channel 1 is the skin colour, channel 2 the hair colour. All 67 hair styles with flag 2 are Sylvari's.
- **Scars, face paint, make-up:** no layer of their own. They are in the face's texture (a face variant is another
  texture on the same mesh), or in the pattern mask.
- **Glow** (Sylvari) is not painted. Colour and strength go to the shader as `sylglow` (`0x1411d01c0`).
- **Eyes** are tinted in the shader, by three rows `hseyea`, `hseyeb`, `hseyec` (`0x1412e9100`). The program **doubles the
  saturation** of the eye colour first. What the shader does after that was not read, so the look is LIKELY, the doubling
  PROVEN.
- **Second hair colour** has its own list of colours ("Dye Set Accessories"), and "none" is allowed.

**Patterns per body:** Asura 8, Charr 17, Human woman 11, Human man 1, Norn man 26, Norn woman 23, Sylvari man 7, woman 8.

### Underwear (PROVEN)

Women without a coat wear `underwearic`. Everybody without leggings wears `underwearil`. Its colours are fixed in the
program, by race and sex (table at `0x142627748`):

| | Asura | Charr | Human | Norn | Sylvari |
| --- | --- | --- | --- | --- | --- |
| man | 9 Blue Rose, 10 Sky | 103 Truffle | 39 Country Teal | 465 Shale, 81 Midnight Olive | skin colour, 370 Envy, 53 Ceylon |
| woman | 126 Hot Pink | 447 Peach Tint | 148 Lemonade | 457 Clay | skin colour, 370 Envy, 93 Frost |

The material is always cloth. The channels not listed have no mask.

## 3. What is hidden

**The rule (PROVEN, `0x1412edb00` and `0x1412edfb0`).** The game joins the `hideFlags` of what is worn, one piece at a time:
coat, leggings, boots, gloves, helm, shoulders, type 13 headgear, face, hair, ears, beard, chest, feet, hands, legs. A piece
that an earlier one already hides adds nothing. After that a mesh is drawn when its own bit is not in the sum.

| Bit | Hides | Bit | Hides |
| --- | --- | --- | --- |
| 0 | coat | 9 | face |
| 1 | leggings | 10 | hair |
| 2 | boot shaft (overlap mesh) | 11 | chest skin |
| 3 | boots | 12 | feet skin |
| 4 | gloves | 13 | hands skin |
| 5 | glove cuff (overlap mesh) | 14 | legs skin |
| 6 | helm | 15 | ears |
| 7 | type 13 headgear | 17 | beard |
| 8 | shoulders | | |

**How often the piece hides its own skin** (counted, own entries of ten bodies):

| Skin | Hidden | Not hidden | Hidden, but the piece has skin of its own |
| --- | ---: | ---: | ---: |
| chest, by coats | 5,753 | 75 | 4,892 |
| legs, by leggings | 4,136 | 5 | 2,041 |
| feet, by boots | 3,958 | 107 | 1,070 |
| hands, by gloves | 4,413 | 358 | 1,832 |

The last column is fingerless gloves, open coats and the like: the body's mesh is out, and the piece has its own skin mesh
that reads the same place of the picture. That is why the skin must still be painted there (`0x1412ea9b0`).

**Coats over the rest** (of 5,828): legs skin 1,270, leggings 1,273, boots 1,162, boot shaft 1,177, feet 1,127, gloves 1,180,
cuffs 1,914, hands 1,113, shoulders 1,367, type 13 headgear 448, helm 42, hair 42.

**Headgear.** Which piece type a skin has decides about the hair, because type 11 shares the hair's place in the picture.
Counted for a Human woman, skins of the helm slot: 639 of type 11 without hair and 3 with it; 536 of type 13 with hair and
35 without. Both types always leave the face's skin shown. No part of a hair *mesh* is ever kept under a type 11 helm: what
stays is the hair painted on the face (shaved sides, hairline).

## 4. Joining the meshes

Driver `0x140d4d870`. The pieces become a few big meshes, one per material. Equal materials are found by what is in them.
A mesh is split above 65,534 points or 255 bones.

**Seams (PROVEN, `0x140d49fe0`).** Every mesh in a model file has a list `seamVertIndices`: the points on its open edges.

1. Only listed points take part, in the order of the pieces.
2. Two listed points closer than 0.01 inch are one seam point.
3. The first is the master. Its shading frame and its four bones with their weights are copied to the others.
4. No point is moved. A bone the other mesh does not have is skipped, and the weights are brought back to the full sum.

There is no limit on the angle. Counted on 40 sets each (all pieces, both overlap meshes):

| | Points | In a seam list | Meet an earlier listed point | Of those, on another piece | Bones differ by more than 5 % |
| --- | ---: | ---: | ---: | ---: | ---: |
| Human woman | 509,647 | 12,475 | 4,175 | 954 | 53 |
| Charr man | 371,163 | 11,284 | 3,776 | 993 | 36 |

So the weld is about shading. Only about 1 seam point in 100 gets other bones.

**Other steps (PROVEN):** a rigid mesh becomes a skinned one if any piece is skinned; body shapes are baked into the points;
cloth is turned into a normal mesh, with a second side when its flag says so.

## 5. Sockets, back items, and armor that pushes them out

**Linking (PROVEN, `0x140d348c0`).** A linked model hangs on a named bone. It takes that bone's place, turn **and size**,
unless a flag says no. Back items, and armor with bones of its own, do take the size. So they grow with the body type and the
height. The height is `0.9 + step / 75`, from 0.9 to 1.1 ([saved looks](gw2-saved-looks.md)). Armor needs no rule: it is skinned
to the same bones.

**Back items (PROVEN, `0x141491ec0`).** The first byte of the skin's own block decides. **Value 2 set: worn on the body's
bones**, bone by bone. Not set: its `CStowBack` goes on the body's `CHolsterBack`. Counted: 84 of 458 back skins have it. No back
skin names another socket. The three unsettled skins 8431, 7288 and 11297, and 2373, do **not** have it: the game hangs them.
Castlemist reads it too (`cmap::back_on_body`).

**Which place (PROVEN, `0x1411306b0` in use, `0x141130450` put away, `0x14112fa90` the weapon's point).** By the kind of weapon and
the hand it is worn in:

| Weapon | In use | Put away |
| --- | --- | --- |
| sword, axe, mace, dagger, pistol, scepter | the hand of its slot | main hand: left hip; off hand: right hip |
| focus, torch, warhorn | left hand | right hip |
| shield | `Shield` (left elbow) by `ShieldGrip` | middle of the back (`CStowBack`) |
| longbow, short bow | **left hand** | right back |
| greatsword, rifle, **harpoon gun** | right hand | right back |
| hammer, staff, spear, trident | right hand | left back |

Both hands take the weapon's `RGripHand`. Harpoon guns have a point for both sides of the back, so only the program tells: right.
A skin can name its own place for when it is put away (skin +0xB8: 1 root, 2 middle of the back, 3 left back, 4 right back, 5 `BCCloth01`,
6 left hand, 7 right hand, 8 `Shield`, 9 left hip, 10 right hip). Eight do, all "Flame Wizard's": longbow 14421, short bow 14334 and
shield 14361 on the right hip, rifle 14425 and the staffs 14187 and 14256 on the left hip, greatsword 14426 on the left back, staff 14158
in the right hand. The models have the points that go with it.
Castlemist has the table in `extract/weapon_place.h`, for the Ripper and for Game 1:1.

**How big gear is (PROVEN).** The client puts one more size on every weapon and back item, but not on capes: `masterscale`, a named
value in the `PRPS` chunk of the body's skeleton file (asura 0.75, human and sylvari 1, charr 1.33, norn 1.5). So a norn's
greatsword is one and a half times as long as a human's. Castlemist reads it with `model::gearSizeOfBody` and gives the size to
the sockets themselves (`size_sockets`), so what a user hangs on one in Unity or Blender fits too.

**Thick armor pushes the sockets out (PROVEN in the program, sizes counted).** A model file can hold `boneOffsetData`: a bone, a
move, a turn. When the pieces are joined, their lists are joined too (`0x140d48c30`). If two pieces name the same bone, the one that
ends **farther from the parent bone** wins. Whatever hangs on that bone then sits further out. Moves are in inches.

Coat files that move a socket, four bodies:

| Body | Coat files | Back item (`CHolsterBack`) | Weapon on the back (left) | Weapon on the hip (left) |
| --- | ---: | --- | --- | --- |
| Human woman | 730 | 42, half above 0.9, most 4.3 | 87, 0.9, 4.3 | 133, 1.3, 3.3 |
| Charr man | 641 | 389, half above 1.7, most 11.8 | 451, 5.1, 12.4 | 163, 4.5, 10.8 |
| Asura man | 639 | 102, half above 1.1, most 4.5 | 26, 1.1, 5.9 | 112, 1.5, 3.5 |
| Norn man | 650 | 57, half above 1.8, most 11.5 | 69, 1.8, 11.5 | 144, 2.3, 7.1 |

Leggings move the hip sockets in 150 to 180 files per body. In all, 18,749 armor models were read, none failed. Samples: 2309789
(Human woman, back socket 4.2 out), 33834 (Mist Walker Coat, Charr man, hip 10.8), 39220 (Whisper's Secret Robes, Norn man, hip 14.4),
1673830 (Perfected Envoy Jerkin, Charr man, back 7.5, weapons on the back 12.4).

- `actionOffsets`, the other list of moves, is empty in all 18,749 files.
- **The move is in the axes of the bone the socket hangs on** (PROVEN in the data). The skeleton of 2309789 also says how to take the
  move back, in the model's axes and measured in the socket's size: 0, -4.756181, 0 for `CHolsterBack`. The move is 0.538651, 0,
  -4.246537. Read in the parent's axes, taken to the model's and divided by the socket's size (0.9), it is 0, 4.756, 0: the same,
  straight back. Read in the socket's axes it would go up and sideways. The same holds for 33834, 39220 and 1673830.
- **The turn is about the socket's own axes** (PROVEN in the data). Most lists have none. Leggings 34290 (skin 132, Human woman) turn
  the hip sockets by 15 degrees, 40409 (skin 512, Sylvari woman) in two directions at once. Their way back holds the whole motion in the
  model's axes, and only this reading gives it. The tip of a sword on the hip swings outward, past the skirt.
- Some lists also name body bones, the mouth point or `FXWristR`: Charr files 32962 and 32968 by a hundredth of an inch, Asura boots
  31601 the bone `TwistWristR` by 35 degrees. Castlemist moves only the sockets that hold gear, so the skin stays as it was.
- `0x140d37710` only looks up a named point. The move is part of the joined skeleton, so all that hangs on the bone goes along.
- Castlemist does it since 2026-12-30: `model::join_bone_offsets` and `ripper::move_sockets`, in the pictures and in the files, so a
  toy put on a socket by hand sits right too. The research file keeps the archive's own skeleton.

**Armor with a skeleton of its own (PROVEN, `0x1412ec5f0`).** 1,046 armor entries name a "role". The race lists a skeleton file per
role (`animOverrides`). The game does not join such a piece to the body. It links it bone by bone, with its own bones and its own clips:
the legendary gloves, the Envoy helms, exalted shoulders, tails, shackles. Castlemist does so since 2026-12-30 (`ripper::WornReader`); how it
plays them is in [section 10 of the riding note](gw2-engine-riding-and-gear.md).

**Counted (2026-12-30), all 1,046 on the ten bodies:** 811 have a clip that moves their own bones. **235 stand still, in the game too:**

| Pieces | Why |
| --- | --- |
| 172 of the Suffused Obsidian sets (`runeshi…`, `runesli…`, `runesmi…`) | no bones of their own: only their effects live |
| 30 shoulders `ccgshou` + weight + `lis` | the mesh is an empty cube |
| 27 hats `pcirclet` + weight + `lih` | the role's file has only the body's clips, with nothing for the hat's bones |
| 6 `hunterx…` of the Charr woman | the role's file has no clips |

**Effects on armor (PROVEN, `0x141491410`).** 101 armor skins name effects in their own block: one at +0x28, or a list at +0x38 with its
count at +0x40 (16 bytes each: the effect, then when it shows: 1 in combat only, 2 out of combat only, 4 once; an earlier version of this
note took that number for the sex). **77 of the skins have something to see, and Castlemist shows all 77.** The others have only sounds (15),
footsteps (6985), a swapped material (6397, 6459), or effect model 52747 alone (6487, 9349, 9355, 9357, 13212, 13227, 13228). That one is a
placeholder: its one particle has an opacity of 1 in 255. Two skins can share a piece, one with effects and one without (43 skins), so
the skin has to be known, not only the piece. Example: 6487 Shackles of Madness starts effect model 17153 on bone
`aura`. The others are the Envoy and Obsidian sets, the Glacial Gauntlets (`wristl` and `wristr`, file 9619), the Virtual Box and a few chests.
Block +0x30 is the armor slot: 0 coat, 1 leggings, 2 gloves, 3 helm, 4 aquatic helm, 5 boots, 6 shoulders.

**Transformations** are not in these areas. A changed race goes through the same path with another race token (for example `CreatureHM`).

## 6. Dyes

**Which channels a piece offers (PROVEN).** Channel k is offered when the piece *of this body* has dye mask k, and for channel 1 when flag 2
is not set. Checked against the public API over 36,041 pairs of skin and body: **35,984 agree (99.8 %)**. The other 57 are a few skins like 402
and 800. All 563 pairs with flag 2 and a mask are hidden in the API too.

**What each kind of thing has (PROVEN):**

| Thing | Channels | Counted |
| --- | --- | --- |
| armor piece | by its masks | see the recipe |
| back item | its default dyes, up to the first empty one | of 458: 154 have 4, 6 have 3, 3 have 2, 1 has 1, 294 none |
| outfit | a number in its record (+0x58), one set for all its pieces | 125 of 138 have 4, 13 have 3 |
| glider | a number (+0xa4) | of 155: 71 have 4, 53 have 2, 3 have 1, 1 has 3, 27 none |
| mount skin | one per default dye, gaps kept | of 869: 544 have 4, 22 have fewer, 303 none |
| object type 42 (LIKELY skiffs) | a number (+0x4c) | 6 of 7 have 4 |
| weapon | none | the dye window has no page for them |

19 gliders have two default dyes and the number 0: they cannot be dyed.

**Default colour (PROVEN).** The skin's own dye for that channel: block +8, +0x10, +0x18, +0x20. Empty means "Dye Remover" (colour 1).
Choosing Dye Remover gives the default back, not a grey piece.
Do not check these colours against `/v2/skins`: on 2026-12-30 its `color_id` for the same skin changed from one answer to the next (skin 4: 17, 18, 82,
then 454, 79, 467). Its channels and materials stay the same: they agree with the archive on all 36,041 pairs when the `overrides` are read too.

**Material (PROVEN).** Two bits per channel in `dyeFlags`: 0 cloth, 1 leather, 2 metal. 109,462 of 109,476 channels agree with the API.
A colour has one entry per material. Without that entry, cloth is used.

**The dye window always shows cloth** (`0x1402edea0`): the swatch is the cloth colour, also for metal parts.

## Recipe 1: bare hands under bracelets

**Rule.** Draw the body's hands unless bit 13 is in the joined `hideFlags`. Never ask whether gloves are worn. The same for feet (bit 12), legs
(14) and chest (11).

**Where we are.** Character Creation has it right since 2026-12-29 (`src/ui/char_editor.cpp:865`). The Ripper and every export still ask
"is the slot worn" (`src/ripper/assemble.cpp:662`), so a bracelet there has no hand.

**Steps for the export:**

1. Join the flags as in section 3, over the pieces that are drawn themselves.
2. In `assemble.cpp:662`, replace the test on the slot with `joined & (0x800 << k)`, k = 0 chest, 1 feet, 2 hands, 3 legs.
3. The same test for "covered by" (`assemble.cpp:809`): a bracelet covers nothing.
4. A hand that is hidden stays in the file on its UV tile, as today. It is never dropped. A hand in view gets no tile.
5. The picture needs no change. With both flags empty the glove paints only its own place. The hand skin is at (896,960) to (1024,1024).

**Numbers.** 56 glove tokens, 358 entries, 49 of the tokens in the wardrobe. 317 name neither bit; 41 have only the skin bit, so they also paint
on the hand through their masks. Boots 30 tokens and 107 entries, coats 20 and 75, leggings 5 and 5.

**The same skin differs by body.** Tribal Bangles (1669) hide the hands on eight bodies and show them on both Charr (she uses his entry). Heritage Gauntlets (812)
show them on women of three races only. So always read the entry of the body at hand.

| Skin | Body | Glove mesh, overlap | `hideFlags`, `skinFlags` | Expect |
| --- | --- | --- | --- | --- |
| 9139 Raven Ceremonial Bracers | Human woman | 2246280, 2246281 | 0, 0 | hands in view |
| 13103 Sunshine Bracelet | Human woman | 3644169, 3644170 | 0, 0 | hands in view |
| 10454 Prayer Bead Wraps | Charr man | 2580194, 2580195 | 0, 0 | hands in view |
| 6487 Shackles of Madness | Charr man | 1875804, 1875805 | 0, 0x2000 | hands in view, painted through the masks |
| 1669 Tribal Bangles | Human woman | 34810, 208905 | 0x2000, 0x2000 | body hands hidden, the glove has fingers |
| 1669 Tribal Bangles | Charr man | 33549, 33548 | 0, 0 | hands in view |

More to try: Seaside Scholar's Bracelets 13285, Soulbeast Pads 7441, Fire God's Vambraces 800, 802, 804. Boots: Seaside Scholar's Sandals 13618,
Martial Artist's Footwraps 10300. Coats: Exuberant Chest 14141, Bear Ceremonial Garb 9369.

**Watch for:** a long coat over a bracelet can hide the hands by its own bit 13 (1,113 coats). Then they stay hidden.

## Recipe 2: the outfit closet

**What an outfit is.** Object type 51. API number at +40, icon at +48, list of armor skins at +72, how many at +80, how many dyes at +0x58. 139
records. 96 is empty, 137 has no name yet. So 137 tiles with names.

**What goes on:**

| Pieces | Outfits |
| --- | ---: |
| coat and headgear | 110 |
| coat, leggings, boots (some with gloves) | 17 |
| four or five pieces with headgear | 8 |
| only a coat | 3 (9, 13, 124) |

**Steps for one tile:**

1. Take the body only: no armor under it; the game puts on underwear only where the outfit has no coat or no leggings, and the coat's bit 1 hides that one too.
2. Put on each piece by its slot. Every piece has an entry for every body, except leggings 1107 and 5702 (outfits 5 and 12), which no body has.
3. Join the `hideFlags`. Most coats do all the hiding: 0x793e on 65 outfits, 0x79be on 40. That is legs, feet, hands, chest, gloves, boots,
   leggings and shoulders; 0x79be also hides worn type 13 headgear. The outfit's own headgear must be judged by the same rule.
4. Headgear: 69 outfits have type 11 (hair goes), 49 type 13 (hair stays on 46).
5. Dyes: **one set for the whole outfit.** Channel k of the set goes to channel k of every piece. An empty channel gives each piece *its own* default,
   so the first look has no single colour set.
6. The back item stays on. The game lets the back item be dyed on the outfit's page. Weapons stay as they are.

**Numbers of dyes.** 125 outfits say 4 and 13 say 3. Four say 4 but no piece uses the fourth on a Human woman: 59, 60, 70, 73. Hide that button, or show it dead.

**Samples:**

| Outfit | Piece | Mesh (Human woman) | Flags | Dye masks |
| --- | --- | --- | --- | --- |
| 43 Ghostly | coat 6985, type 9 | 1507501 | hide 0x79be, skin 0x800 | 4 |
| 43 Ghostly | hood 6997, type 11 | 1507514 | hide 0x28600 (hair, face, ears, beard) | 2 |
| 17 Imperial | coat 5848, type 9 | 930060 | hide 0x793e, skin 0x6800 | 4 |
| 17 Imperial | crown 5849, type 13 | 930061 | hide 0: hair stays | 2 |

**Cost of a page of tiles.** Per tile: 1 to 5 meshes and one picture. Keep the painted body skin and head, they are the same for all tiles; only the pieces change.
Textures at their reduced size are enough (`bake_part` has `preview`). Good test tiles: 43 and 17 (above), 5 (missing leggings), 59 (says four dyes, uses three),
9 (no headgear).

**Two ways to go wrong:** the same outfit on another body can have other flags; and shown skin (`skinFlags`) must not get the piece's texture: many outfits have a pink
stand-in there.

## Recipe 3: the dye helper

**1. Which channels.** For the piece's entry *on this body*:

```
channel k is offered = mask k exists, and not (k is 1 and flag 2 is set)
```

**2. Where the buttons are.** The window has as many buttons as offered channels, packed together, in the order 1 to 4. Each keeps its real number
(`0x1405bc500`, places `0x1405bbab0`):

| Buttons | Places |
| --- | --- |
| 1 | the whole tile |
| 2 | first the upper half, second the lower half |
| 3 | first the whole upper half, second lower left, third lower right |
| 4 | upper left, upper right, lower left, lower right |

So on a piece with channels 1, 2 and 4, the lower right button is channel **4**, not 3. A helper that says "third button" and one that says "channel 3" mean different things.

**3. How often it matters.** Wardrobe skins with a name, on a Human woman (3,441):

| Offered | Skins | Example |
| --- | ---: | --- |
| 1 2 3 4 | 1,352 | 10352 Ancient Canthan Light Leggings |
| 1 2 3 | 1,019 | 7130 Perfected Envoy Pants |
| 1 2 | 389 | 320 Drover Shoulders |
| 1 | 129 | 1035 Wizard's Hat |
| 1 2 4 | 101 | 8336 Requiem Pauldrons |
| none | 96 | 1238 Paper Bag Helm (Angry) |
| 1 3 | 91 | 6722 Triumphant Epaulets |
| 1 3 4 | 72 | 8288 Luminous Medium Gauntlets |
| 2 3 | 58 | 1200 Krytan Bandana |
| 2 3 4 | 55 | 12858 True Sight Heavy Mask |
| 3 4 | 21 | 8187 Storm Gloves |
| other | 58 | 5484 Adventurer's Scarf (only 3) |

About one skin in seven has a gap, so button and channel number differ.

**4. The colour on the piece.** Material = `dyeFlags >> (2 * (k - 1)) & 3`. Take the colour's entry for that material. Tint the original texture, mix it in by the
mask, channels 1 to 4 in order. Where two masks overlap, the higher channel wins.

**5. The swatch.** The game shows the cloth colour everywhere. Showing the material's colour, as we do, is more honest; say so in the tooltip ("in the game the button
shows the cloth colour").

**6. Which part is which.** Paint one channel white and the others grey, or outline the mask. The masks are in the same place as the texture, so the pixel under the mouse
gives the channel: the highest k with mask k above one half.

**7. Skin-coloured parts.** With flag 2 say "this part takes the skin colour". 484 skins; 460 on a Sylvari man, 438 on a Sylvari woman, 10 on every other body
(Pointed Ears 11032 and their kin). Samples on a Sylvari woman: Drover Shoulders 320 (mesh 41005, masks 152109, 152111, 152113, 152115), Wrangler Shoulders 326
(mesh 41013), Nightmare Court Mantle 686 (mesh 40861). On a Human woman the same three skins have no flag.

**8. Dye Remover** gives the skin's own colour back. Not owned dyes get a cross in the game; we do not know what the player owns without the API.

**Checks for the job:** compare with the API's `dye_slots` (it has `overrides` per race and sex); 99.8 % must agree. For the back item use its default dyes, since the API has none.

## Castlemist against the game

Lines are of the state this note was written on. **A to E, G to I and K to M are done** (2026-12-30), and so are the shields, the size of
gear, the bows and hips, the weapon set in use and the eight places of their own (section 5). Open: F, J, N.

| | The game | Castlemist | Effect |
| --- | --- | --- | --- |
| A | sockets move out with thick armor | `boneOffsetData` is never read (`assemble.cpp:108` to `112`, `src/render/character_rig.cpp:46`) | sheathed weapons and back items sink into thick coats, worst on Charr |
| B | bare hands, feet, legs, chest by flag | by worn slot, in the Ripper only (`assemble.cpp:662`) | holes: 545 entries |
| C | flag 2: channel 1 in skin colour | read (`src/format/composite.cpp:139`) and never used. Offered as a dye in `dress.cpp:55`, `armor_preview.cpp:317`, `set_assembly.cpp:70`, `char_editor.cpp:1948` | bark and leaves of Sylvari armor in the wrong colour, one dye button too many |
| D | cut mask puts claws, mouth, palms, eyes back untinted | only for a Sylvari's iris (`assemble.cpp:1264`) and the eye meshes (`:1510`) | claws and lips take the skin colour |
| E | on shown skin, dye masks paint too | only the cut mask (`atlas.cpp:263`, `assemble.cpp:1554`) | rare: 4 of 140 pieces looked at have dye paint there (34 Magician Legs on a Human woman, 1414 Whisper's Secret Tassets on a Charr man) |
| F | on covered skin the texture replaces all | only where its alpha is solid (`assemble.cpp:1551`) | rare; skin may show through |
| G | body type picks the skin style | only when a look code is read (`src/ripper/saved_look.cpp`). A type picked in a list keeps style 0 | 23 of 79 body types have the wrong muscles |
| H | second hair colour from its own list | the hair list is offered (`look_dialog.cpp:97`, `shell_character.cpp:1404`, `look.cpp:74`); right in `saved_look.cpp:77` | wrong colours to pick from |
| I | underwear colours by race and sex | one grey for all (`parts.cpp:244`) | grey underwear |
| J | eye colour with double saturation | plain (`assemble.cpp:1526`) | eyes duller, LIKELY |
| K | 77 skins have effects | not read; only infusions are | no glow on Envoy, Obsidian, Shackles |
| L | armor with its own skeleton is linked and plays its clips | joined to the body like the rest; `anim_role_override` is only listed (`src/extract/pf_summary.cpp:40`) | such parts stand still |
| M | back item: one flag | guessed from bone names (`include/castlemist/extract/back_item.h:37`) | LIKELY the same for nearly all (our rule: 86 skins on the body, the flag: 84); 8431, 7288 and 11297 are wrong |
| N | seams: listed points, first piece wins, also bones | all points at one place, averaged, up to 60 degrees apart (`src/ripper/weld.cpp:10`) | small; ours is smoother, the game's is exact |

Already right: the order of painting for face, hair and body, the colour matrix, the ears, beard, boot shaft and cuff rules, hair by flags, Sylvari hair, patterns, the glow,
the body size rule.

## List for the owner

Best first. S = a day or less, M = a few days, L = more.

1. **Weapons and back items sit on thick armor** (A). Open: Charr man with 7083 Perfected Envoy Jerkin and a greatsword on the back. M.
2. **Hands under bracelets in the exports** (B). Open: 9139 Raven Ceremonial Bracers on a Human woman. S.
3. **Sylvari armor in the skin colour** (C). Open: 320 Drover Shoulders on a Sylvari woman. S.
4. **Claws, mouth and palms keep their colour** (D). Open: a Charr man with white fur (masks 124071 feet, 124077 hands, 123971 face). S. The dye paint on bare skin (E) can go along.
5. **Muscles that go with the body type** (G). Open: Human man, body types 1, 2, 3, 5 and 6. S.
6. **The dye helper**, with the game's button places (recipe 3). Open: 8336 Requiem Pauldrons. M.
7. **The outfit closet** (recipe 2). Open: outfits 43 and 17. M.
8. **Second hair colour list and underwear colours** (H, I). S.
9. **Glow and sparks on the armor skins that have them** (K, done). Open: 6487 Shackles of Madness. The infusion code can play them. M.
10. **Moving armor parts** (L, done): tails, legendary gloves. L.
11. **Eye colour** (J): first compare one eye with the game. S.
12. **The back item flag** (M). S.

VRChat and Blender exports would get 1 to 5 and 8 for free, because they use the same assembly. For 1, the socket bones themselves should move, so a toy weapon put there by hand fits too.
Bodies under armor stay in the file on their UV tile in all of this.

## Open

| Question | What settles it |
| --- | --- |
| flags 1 and 4 | find the readers outside these areas, or compare flagged and unflagged faces |
| what the eye shader does with the doubled saturation | read material 16081's shader, or one picture from the game |
| does a glow take the armor's dyes in every effect | the client hands it up to four dye colours (`0x141147f60`); Castlemist does not yet |
| the game's picture itself | no run of the game was made; everything here is from the program and the files |
