---
id: gw2-armor-atlas
type: research
title: "The character atlas's 16 slots, measured"
topics:
  - equipment
confidence: high
validation: validated
provenance:
  - Castlemist measurement on the live Gw2.dat, 2026-12-20
  - three facts from Ridwan Hidayatullah's upstream note docs/research/bgfx-character.md (marked below)
  - ArenaNet developer screenshot of a Maya UV editor ("Character art")
implementation:
  - include/castlemist/ripper/atlas.h
  - src/ripper/atlas.cpp
  - src/ui/shell_composite_rows.cpp
  - src/ripper/assemble.cpp
  - tests/test_ripper_atlas.cpp
  - tests/test_ripper_atlas_dat.cpp
  - tests/test_ripper_assemble.cpp
samples: []
---

# The character atlas's 16 slots, measured

Every playable character's armor, body, face and hair are composited into one
1024 x 1024 atlas ([gw2-armor-skins-and-dyes.md](gw2-armor-skins-and-dyes.md)
section 3). The Composite file lists five layouts of it (`BlitRectSet`). Each
has a 17-entry `rectIndex`: the first rect of each of 16 slots, then the rect
count. Before this note the slot order came from one character's textures, and
slots 2 and 5 were unnamed. This note measures all 16 on real meshes. It also
checks them against ArenaNet's own UV sheet and against what Castlemist assumes.

## What the upstream note said

Three facts come from Ridwan Hidayatullah's upstream note
(`docs/research/bgfx-character.md` in the upstream checkout). Each one was
re-measured here and holds:

1. `PackCompositeBlitRectSetV20` is a 17-entry offset array. It splits the rect
   list into 16 groups, in a 1024-square atlas. (Here: all five sets are
   1024 x 1024, and every `rectIndex` has 17 entries ending at the rect count.)
2. Chain legs use group 1. (Here: leggings, type 12, are slot 1 in every set.)
3. The heavy layout puts that rect at (512,0)-(1024,256). (Here: `ArmorHeavy`
   slot 1 is exactly that rect.)

## Method

- **Layouts.** The `rectIndex` and `rectArray` of all five blit sets.
- **Mesh UVs.** For each playable race and sex, blit set and FileData type,
  up to 5 entries were sampled by stride: 1,346 models in all. This is a
  sample, not a census. Their mesh UVs were wrapped into [0,1] as the sampler
  sees them, then binned by the rect they fall in. Meshes whose material is
  `Skin` were counted apart: they sample the body texture.
- **Overlap meshes.** Boots and gloves have a second model (`mesh_overlap`);
  its UVs were binned apart from the base mesh.
- **Weight class.** Armor items (cntc type 35, armor weight class at +280)
  were linked to their skins (`cmap::item_links`). Each skin's appearance
  token was matched to the Composite's FileData entries. On this branch
  `cmap::skin_token` returns 0 for every live skin: the token moved from +208
  to +216. That was fixed later, on another branch. For
  this one run, a throwaway reader took the token at +216 (+32 per inline race
  variant), as that branch documents. 19,287 armor items gave 4,737 skins with
  a token and 2,398 distinct tokens.
- **Flags.** `hideFlags` and `skinFlags` bit counts over every FileData entry
  of the playable races.

## Which layout a piece uses

| Weight class (item +280) | Human, Norn, Sylvari | Asura, Charr |
|---|---|---|
| 1 Light | `ArmorLight` (set 3) | `ArmorCharrLight` (set 1) |
| 2 Medium | `ArmorHeavy` (set 2) | `ArmorCharrHeavy` (set 0) |
| 3 Heavy | `ArmorHeavy` (set 2) | `ArmorCharrHeavy` (set 0) |
| 0 (raw value 0) | `ArmorLight` (set 3) | `ArmorCharrLight` (set 1) |

- **Sets 0 and 1 are not Charr-only.** Asura armor uses them too, as do Asura
  and Charr faces, hair and body skins. SylvariFemale ears are on set 0. The
  `Charr` sets differ from the others only in the face and body-skin rects.
- **Head parts follow their own rules.** Faces, beards and body skin of
  Human, Norn and Sylvari use set 2. Their hair uses set 3, and their ears
  set 3 (SylvariFemale: set 0). This mixes layouts within one character, but
  the head slots (6, 9, 10, 11) are the same rects in sets 2 and 3.
- **Per-piece exceptions.**
  - One or two medium and heavy aquatic helms per race (of about 125) are on the light set.
  - One heavy HumanFemale coat is on set 3.
  - One weight-0 glove per race is on set 2.
  - Some tokens are shared by items of two weight classes (5-7 per type and
    race), and they split between the two sets.
- **Underwear (set 4)** holds the `underwearic` / `underwearil` entries: 13
  coats and 26 leggings across the playable races.

## The 16 slots

Rects are atlas pixels, [x0,x1) x [y0,y1). "Heavy" is `ArmorHeavy` and
"Light" is `ArmorLight`. The Charr sets match these except where the last
column says otherwise. Underwear matches Light, except its leggings slot keeps
only (640,0)-(1024,256).

| Slot | What it holds | Heavy (Medium too) | Light | Charr sets differ | Evidence |
|---|---|---|---|---|---|
| 0 | coat (type 9) | (0,512)-(384,1024) | (0,512)-(384,768) + (128,768)-(384,1024) | no | coat base UVs: 95% in slot 0 (set 2). Light coats spread over the slots their `hideFlags` take; 31% in slot 0 (set 3) |
| 1 | leggings (type 12) | (512,0)-(1024,256) | (640,0)-(1024,256) + (768,256)-(1024,512) | no | 78% (set 2), 85% (set 3); upstream fact 2-3 |
| 2 | boot overlap: the boot's second mesh | (640,256)-(896,512) | (512,256)-(768,512) | no | boots `mesh_overlap` UVs: 95% (set 2), 66-80% (sets 1, 3) |
| 3 | boots (type 8) | (896,256)-(1024,512) | (512,0)-(640,256) | no | boots base: 99.6% (set 2), 92% (set 3) |
| 4 | gloves (type 10) | (512,384)-(640,512) | (384,384)-(512,512) | no | gloves base: 92% (set 2), 88% (set 3) |
| 5 | glove overlap: the glove's forearm mesh ("Glovearms") | (256,256)-(384,512) + (384,384)-(512,512) | (256,256)-(384,512) + (384,256)-(512,384) | no | gloves `mesh_overlap`: 94% (set 2), 90% (set 3) |
| 6 | helm (type 11) | (0,0)-(384,256) | same | no | helm base: 78% (set 2), 92% (set 3) |
| 7 | aquatic helm (type 13) | (384,256)-(640,384) | (0,768)-(128,1024) | no | 91% (set 2), 88% (set 3) |
| 8 | shoulders (type 14) | (0,256)-(256,512) | same | no | 90% (set 2), 79% (set 3) |
| 9 | face (type 5); Human and Norn ears (type 7) | (384,512)-(768,768) | same | (384,512)-(704,768) | faces 99.9%; Human/Norn ears 100% here |
| 10 | hair (type 6) | (0,0)-(384,256), the helm's rect | same | no | hair: 83-100% |
| 11 | ears/beard: beard (type 4, male), extra hair (female), ears (Sylvari, Asura, Charr) | (384,0)-(512,256) | same | no | beards 94-100%; HumanFemale and NornFemale hair 10-12%; those ears 100% |
| 12 | chest skin (type 0) | (384,768)-(896,1024) | same | (384,768)-(704,1024) + (896,896)-(1024,1024) | 100% |
| 13 | feet skin (type 1) | (896,896)-(1024,960) | same | (704,768)-(896,896) | 100% |
| 14 | hands skin (type 2) | (896,960)-(1024,1024) | same | (704,896)-(896,1024) | 100% |
| 15 | legs skin (type 3) | (768,512)-(1024,768) + (896,768)-(1024,896) | same | (704,512)-(1024,768) + (896,768)-(1024,896) | 100% |

Armor `Skin` meshes sample the body-skin slot of the region they cover. Coats
sample 12, boots 13, gloves 14, leggings 15, and helms the face (9).

### hideFlags and skinFlags

Bits 0-10 name slots 0-10, bits 11-14 the body skins (slots 12-15), and bit 16
the ears/beard slot. Castlemist's `flag_slot` already reads them that way, and
the counts agree:

- boots hide bit 12 (feet skin)
- gloves hide bit 13 (hands skin)
- leggings hide bit 14 (legs skin)
- coats hide bit 11 (chest skin)
- helms hide bit 10 (hair)
- every helm and aquatic helm sets skinFlags bit 9 (face)

Two bits name no slot. Both were read in the game program ([gw2-proofs-materials.md](gw2-proofs-materials.md), section 8):

- Bit 17 hides beard geometry.
- Bit 15 hides the ears' mesh (type 7). It is set on 2,999 of 4,941 helms and
  always together with the hair bit. On Human and Norn it changes nothing you
  see when the ears are part of the face. Castlemist hides them too
  (`a_helm_hides_the_ears_its_flags_name`).

Bits 2 and 5 do more than take a slot: the game leaves out the boot shaft's mesh
(bit 2, 1,423 pieces) or the glove cuff's mesh (bit 5, 1,924 coats), with its
paint. The flags of a piece that is itself hidden do not count.

## ArenaNet's UV sheet against the measurement

The developer screenshot shows one atlas in Maya's UV editor with labelled
regions:

| Screenshot label | Slot | Agrees? |
|---|---|---|
| Helmet/Hair (top-left, large) | 6 and 10, (0,0)-(384,256) | yes: one rect shared by helm and hair |
| Beard (M) (narrow column) | 11, (384,0)-(512,256) | yes: HumanMale and NornMale beards land here |
| Hair extra (F) (narrow column) | 11 | yes: only HumanFemale and NornFemale hair puts vertices here (10-12%) |
| Skin Ears (Sylvari) (narrow column) | 11 | yes: Sylvari (and Asura, Charr) ears land here 100%. Human and Norn ears land on the face (9) instead |
| Mas(k) (bottom of the narrow column, cut off) | probably 7, the aquatic helm | **inferred**: in the heavy layout slot 7 starts at (384,256), right under the column. No helm puts more than about 1% of its UVs in slot 11 |
| Shoulders (lower-left) | 8, (0,256)-(256,512) | yes |
| Glovearms (lower-middle) | 5, (256,256)-(384,512) + ... | yes: the glove overlap mesh. That makes slot 2, the boots' overlap mesh, the matching "boot top" slot by analogy. The screenshot does not show it |
| (below the frame) | 0, 9, 12-15 | coat, face, body skins |

## Mismatches with Castlemist

None of the slot logic is wrong. `armor_slots`, `flag_slot`, `is_skin_slot`,
`kFaceSlot` and `kBeardSlot` agree with every measurement above. What was out
of date:

1. `atlas.h` listed slots 2 and 5 as `?`. They are the boot and glove overlap
   meshes. Named constants (`kCoatSlot` ... `kLegsSkinSlot`, `kSlotCount`) and
   `atlas_slot_name()` replace the bare indices.
2. The composite viewer's atlas tips marked each slot as a guess. They now say
   `slot N: <name>`.
3. `composite.h` said the meaning of `rectIndex` was "being decoded".
4. Section 3 of [gw2-armor-skins-and-dyes.md](gw2-armor-skins-and-dyes.md) said
   "the rectIndex -> type mapping was not decoded". This note decodes it.
5. Armor on two layouts that share texels overwrote one another in the
   combined atlas. This bug predates this note. It is fixed under "Mixed
   layouts" below.

## Mixed layouts

### What picks the layout

The layout is picked per piece. Nothing in the data picks one for the whole
character:

- Every FileData has its own blit-set byte (`PackCompositeFileDataV20`
  `blitRectIndex`, +102; the upstream note's "layout byte").
- The struct template (`gw2_packfile.json`) lists every field of
  `PackCompositeV20` and `PackCompositeRaceDataV20`. Neither has a layout
  field. The root holds only the `blitRects` array. The race record does have
  `flags` and `type` dwords, whose meaning is not decoded, so a layout hidden
  in them cannot be ruled out. Nothing in the data shows one.
- A piece's mesh UVs are laid out on its own set. The survey above binned
  each mesh by its own FileData's set, and every group landed in its slot.
  This is the rule, not a law: AsuraMale gloves `0x74B0ED93E93` do not fit it.
- One character already mixes layouts. A Human, Norn or Sylvari in Light
  armor has face and body skins on set 2, and hair and armor on set 3. That
  mix is harmless, because the head and skin slots are the same rects in both
  sets.
- So the weight class does not pick the layout. The pieces of one character
  just mostly share a set, because one profession wears one weight class.

### Where two layouts collide

The armor slots of `ArmorLight` and `ArmorHeavy` overlap as follows. The numbers
come from the rect table. The Charr sets give the same overlaps, because
they differ from these only in the face and skin rects. Helm and hair share one
rect by design, so they are left out.

| Light slot | Heavy slot | Shared pixels |
|---|---|---:|
| 1 leggings | 2 boot overlap | 32,768 |
| 1 leggings | 3 boots | 32,768 |
| 2 boot overlap | 4 gloves | 16,384 |
| 2 boot overlap | 7 aquatic helm | 16,384 |
| 3 boots | 1 leggings | 32,768 |
| 4 gloves | 5 glove overlap | 16,384 |
| 5 glove overlap | 7 aquatic helm | 16,384 |
| 7 aquatic helm | 0 coat | 32,768 |

The earlier version of this note gave a Light aquatic helm over a Heavy coat
as its example. That example was wrong. The combined character never
includes the aquatic helm: `assemble.cpp` leaves `Aquatic` slots out of the
worn armor.

### A real kit that collides

The 2026-12-21 review linked items to skins with a scratch reader. These are
real data links. Live equip rules were not checked.

- **Boots:** HumanMale Light boots, item 551, skin 53, token `0x24D1C525693`,
  on set 3.
- **Gloves:** Light item 98964, skin 11046, token `0x1D283BB144D1C1`, on set
  2. Medium 98962 and Heavy 98966 share that token.
- **Where they meet:** the boots' overlap mesh, slot 2 at (512,256)-(768,512),
  contains the gloves' slot 4, (512,384)-(640,512).
- **Pixels:** 5,753 atlas pixels have their centre inside triangles of both
  pieces. This matches the review's count.
- **Other gloves:** the review found raw weight 0 (20268 / 1158) and Heavy
  (32 / 2118) gloves against the same boots, with 7,846 and 5,533 shared pixels.

Castlemist used to paint every part into one atlas, each by its own set, so
the later piece overwrote the earlier one. The boots alone sample 67,286
pixels:

- Painted before the gloves, the boots lost 11,153 of them. That is more than
  the shared count, because the gloves replace their whole rect.
- Painted after them, the boots won, and the gloves lost 7,138 of their 37,146.

Atlas images before and after the fix are kept outside the repository.

### What Castlemist does now

`assemble.cpp` keeps one atlas page per group of layouts that do not collide:

1. Before an armor piece paints, Castlemist checks which atlas texels its
   rects would change.
2. If a piece on another blit set samples any of them (its atlas meshes,
   not its skin meshes), the piece goes onto the next page where it collides
   with nothing. The same goes the other way: a piece also moves when it would
   sample another set's paint at a spot it does not paint itself (CharrMale
   coat `0x1A6722E1E2` then gloves `0x74B0EE2D832`: 3,281 wrong glove pixels).
3. If no page is free, it gets a new page. The new page is a copy of the
   first page, so its skin meshes still find the body. Where the piece would
   sample the other set's paint, the copy goes back to what was there before
   any armor.
4. A moved piece's paint on the face and body skin goes onto the first page
   too, because the body samples that page. This covers both kinds of skin
   paint: through the cut mask (`skinFlags`) and over the skin by its alpha
   (skin its `hideFlags` take). Texels that a piece of another set samples on
   the first page keep that piece's colour.

Extra pages are the materials `CharacterAtlas2`, and so on. The assembly
report warns once when a page was added, and VRChat writes the maps of every
page.

The pair above gives two pages in either order. Each piece's sampled texels
then equal what that piece shows alone (`test_ripper_assemble.cpp`
`pieces_on_different_layouts_never_overwrite_each_other`). A kit on one layout,
or one whose pieces share slots through `hideFlags`, stays on one page. Its
exports are byte for byte what they were before the pages: nine kits on five
races were checked, every file of the .glb and VRChat exports (2026-12-21).
One change is on purpose: a piece the slots cannot place now keeps its texture
beside other pieces ("Pieces the slots cannot place" below). Those kits were
not among the nine.

The same holds, in the cases tested, for:

- Land helm `0x1096D12D6D673` after the Light boots. Its `hideFlags` take the
  aquatic helm slot (7), where the boots sample, so it moves. Its face paint
  (over the skin by alpha) still reaches the body on the first page
  (`a_helm_on_another_atlas_page_still_paints_the_face`, with cut-mask helm
  `0x425C14CA4F` as the control).
- Leggings `0x625A36A6F3` beside the boots, in either order, and beside
  gloves on their own set. The slots cannot place their texture (512x1024 from
  x = 384 does not reach x = 1024), so they use their UVs
  (`leggings_off_the_slots_keep_their_texture_beside_boots`).

Other kits were not searched for. The statements above are what these tests
show, not a proof for every combination.

### Pieces the slots cannot place

Some textures do not reach every slot their piece names. The slots then give no
place for it, and Castlemist goes by the mesh UVs. For HumanMale these are 3 of
549 leggings, 21 of 613 gloves and 23 of 539 boots. No coat, helm or shoulders
are in this group. Other bodies differ: 49 of 580 CharrMale gloves and 46 of
578 AsuraMale gloves, and 375 pieces over all bodies.

These pieces used to lose their whole texture as soon as another piece took a
slot. That was common: 772 of 783 HumanMale coats take the chest skin, which
leggings `0x625A36A6F3` name. Under Angler Vest `0x694226933823`, all 109,860
of their sampled pixels were wrong.

Now the piece keeps its UV place and only leaves the slots others took:

- The leggings match what they show alone, in either order
  (`leggings_off_the_slots_keep_their_texture_under_a_coat`).
- Gloves `0xE9466549B9ED` keep their hands under coat `0xD2DA15630AB34`, which
  takes the glove overlap slot
  (`gloves_off_the_slots_keep_the_hands_under_a_cuffed_coat`).
- Gloves `0x3A5889958B18513` draw their cuff in that slot. With that coat, the
  cuff shows the coat's paint in either order, as it does for pieces the slots
  can place (`gloves_off_the_slots_leave_the_cuff_slot_to_the_coat`). Since
  2026-12-29 a cuff a coat's bit 5 names is not drawn at all, as in the game.
- A piece with every slot of its own taken is hidden and paints nothing
  (`pieces_under_a_coat_paint_nothing_over_it`).

In the game every piece paints with its own rectangles, whatever its texture's
size, and a cuff whose slot a coat takes is not drawn ([gw2-proofs-materials.md](gw2-proofs-materials.md),
section 8). The skin such a piece names (the leggings' chest and legs skin) is not
painted on the body by Castlemist, worn alone or not. **Not known:** what the game
shows of it.

### VRChat

Armor can be toggled in VRChat, so the export treats the body differently:

- The whole body is always there. Four armor pieces on or off, the HumanMale
  Body mesh has the same 3,646 triangles. Only UV Discard hides skin
  (`the_vrchat_body_is_whole_and_bare_under_armor`).
- The body uses `BodyAtlas`, the atlas before any armor paints it. **So a
  helm's face paint does not show in VRChat.** Helm `0x1096D12D6D673` changes
  56,444 of 56,444 face pixels in the in-game look and none in VRChat. Helm
  `0x425C14CA4F` changes 56,012 and none. This is on purpose, since paint in the
  one body texture would stay on when the helm is off.
- Each armor page has its own maps, and the setup note names `CharacterAtlas2`
  only when there is one.

### The one-file export

It also keeps the whole body on `BodyAtlas`, since it is made to be edited.
Each body part is a named mesh on the VRChat UV1 tiles. Its glTF node extras
say what covers it in game (`castlemist_covered_by`), and which material has
the paint a helm puts on a face (`castlemist_painted_material`). Four full kits
(human, charr, sylvari, Mad Prince coat): 0 of 1,510,350 sampled body pixels
differ from the undressed character, and the armor meshes and atlases are the
in-game look's (`the_one_file_export_holds_the_whole_body_under_armor`).
`--hide-under-armor` writes the in-game look instead; the previews show it.

### What the game does

The game program settles the boots and gloves pair above (2026-12-29, [gw2-proofs-materials.md](gw2-proofs-materials.md),
section 8). A character has one texture set. Each piece paints into it with its own
layout, the boots before the gloves, so the gloves' paint wins where they meet and the
game shows that overwrite. The pages are Castlemist's choice: every piece shows its own
texture. No game run was made.

## Hair normal maps (2026-12-29)

Hair has its own `normal` texture, for its own rects. In the face rect it is flat, so the face keeps its own.
Four hair shaders (AMAT 16128, 1653397, 2564225, 3703349) do not read it as a normal map. They read the
direction of the strands: red along +u, green along +v. They light the hair as fine threads that run that way.

Measured on 445 hair styles against the painted strands of the colour texture:

| Shaders of the style | styles | map runs along the strands | across them, as a normal map does | unclear |
|---|---|---|---|---|
| the four above | 200 | 192 | 0 | 8 |
| others (16027, 32657, 41393, ...) | 186 | 18 | 154 | 14 |

The rest use both kinds (28) or have nothing to compare (31, bald styles among them). A flat map gives these
shaders no direction, and each UV island is lit another way. So the game's shaders get the strand map, and a
reader that expects a normal map gets a flat one there.

## The Sylvari glow mask (2026-12-29)

A Sylvari body (AMAT 40323) names its glow mask as file 0 with the blit token `glowmask`: read as
"filled from the skin pattern the player picked". With no pattern it stays empty, so it must read
black. A white or grey stand-in lights the whole body.
Over all 185,893 models, 2,400 have such a slot, all on four AMATs (40323, 41334, 41359, 41393) and all four
have `sylglow`. The other empty slots (`dyedot`, `emblem`, `modtwox`, `palette` ...) are something else and keep
their stand-ins.

- The shader reads the mask at `(uv - 0.375488) * 1.601251`: the square 384 to 1024 of the 1024 atlas.
- `glow = mask * saturate(1 - TimeOfDay.x) * sylglow.w * saturate(1 - 0.425 (Time.w + 1)) * (0.35 diffuse + 0.5) * sylglow.rgb * 4`
- `Time.w` pulses it, a sine of 10 seconds ([gw2-engine-uniform-values.md](gw2-engine-uniform-values.md)).
- Every file's own `sylglow` is grey (0.502, 0.502, 0.502, 1), a placeholder. With no glow colour
  chosen, face, hair and body all stay dark.
- Face (own mask file) and hair (AMAT 41393) follow the same colour.
- PROVEN 2026-12-30: the client feeds the palette colour straight into `sylglow.rgb`, and the look's
  strength × 2 / 255 into `sylglow.w` ([gw2-engine-riding-and-gear](gw2-engine-riding-and-gear.md), section 11).

## Open questions

- Not checked: a Unity import of an
  avatar with two atlas materials, and the Blender FBX step.
- **Extra pages are copies made once.** A new page copies the first page when
  it is made. Skin that later pieces paint on the first page does not reach the
  moved piece's own skin meshes on the new page. No kit was searched for this,
  and no test covers it.
- **Skin paint under another set's armor.** Mirrored skin paint skips texels
  a piece of another set samples on the first page. No kit was searched for
  this, and no test covers it: removing the skip still passes every test.
- **Helm metal / rough.** Both test helms moved to `CharacterAtlas2` differ
  from the helm alone in metal / rough at 23 and 2,153 sampled texels. Both
  revisions before this one showed the same numbers (2026-12-21 recheck).
  Whether that is visible was not established.
- **Rune overlap meshes.** HumanMale boots FileData `0x125132BAB2` has overlap
  model 3288351, with four meshes named `runesh`. All four have empty material
  names:
  - Three have diffuse textures of their own, with 48, 126 and 13,102
    vertices. They are rune meshes. The large one is where the earlier note's
    "mostly in the chest-skin slot" came from. `assemble.cpp` draws them with
    their own textures (`own_texture`).
  - The fourth has no texture of its own. All 4,084 of its vertices are in
    the boot overlap slot (2), so it is an ordinary atlas mesh.

  AsuraMale (3287211) and SylvariFemale (3288723) show the same split. The
  real-data test now skips textured meshes one by one, instead of skipping the
  whole token (`the_rune_boots_overlap_has_one_atlas_mesh`). What the rune
  meshes look like in game was not checked.
- **Beard placeholders.** Some beard styles' meshes have no vertex in slot 11
  (the sampled HumanMale ones point at the coat). `assemble.cpp` already drops
  them, and the test does the same.
- **Weight class 0** (raw value) is listed here by its number only.
- The **Mask** label is only partly visible in the screenshot.
- **Live skin tokens.** Until the token fix is merged, this branch reads
  no skin tokens from a freshly built content map. Character armor then fails
  to resolve to Composite entries. Not fixed here.
