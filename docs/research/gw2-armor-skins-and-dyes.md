---
id: gw2-armor-skins-and-dyes
type: research
title: "Armor skins, race variants, the character atlas and dyes"
topics:
  - equipment
  - materials-shaders
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation:
  - tests/data/character/colors.json
samples: []
---

# Armor skins, race variants, the character atlas and dyes

Research for the character ripper's per-piece export (sub-project 2), done
2026-10-03 with castlemist's own tools (`gw2dat_cli` on single entries, the
`gw2index` DB) against a live Gw2.dat plus the public GW2 API. Everything
below was measured unless marked otherwise.

## 1. A skin's content entry

Armor/weapon/back skins are cntc content type 66 (`CONTENT_TYPE_SKIN`); the
record length varies. The following offsets were checked on 2026-12-19.
Add `v = 32 * variant count` to offsets marked `+v`. The count is the u32 at
+64 when +56 is a local pointer, otherwise zero.

| Offset | Meaning | Evidence |
|---|---|---|
| +40 | API skin id (dataId) | already known (content_schema.h) |
| +48 | model fileref (file-index fixup) | `cmap::resolve_all()[0]` |
| +88 | icon fileref | `cmap::resolve_all()[1]` |
| +84 | race limit: bits 4 asura, 8 charr, 16 human, 32 norn, 64 sylvari; 0 = every race | 294 skins carry one of these bits; on the cultural sets it is the race the name belongs to (Sheepskin 32, Snapdragon 64) |
| +120 | pointer to a type 378 weight-sibling record (in the same pack for 1,960 skins, in another pack for 359) | 2,319 armor skins |
| +128 | skin type (0 armor, 2 back, 24 weapon) | agrees with all 9,775 known granting item types |
| +136 | local pointer to the appearance block, relative to the start of array 10 (content) | points to +216+v on all 4,772 armor skins |
| +216+v | **u64 appearance token** into Composite `fileData` | Warden Coat 517 and 1558 share a look |
| +224, +232, +240, +248 (each +v) | four default dye pointers to type 9 colors | skin 517 gives 67, 19, 18, 1 |
| +264+v | armor slot | agrees with item +184 in 2,918 of 2,936 comparisons |
| +268+v | weight class | agrees with item +280 in 2,919 of 2,936 comparisons |
| +288 | weapon type, in the block of a weapon skin (no variants there: +72 of the block) | 2026-12-22: names a skin's own kind for all but 5 of 5,000 named weapon skins |

The 2026-10-03 layout put the token at +208+v in a typical 312-byte record.
Across the 32 live `cntc` packs on 2026-12-19 that read returned zero tokens.
At +216+v, 4,737 of 4,772 armor skins have tokens. The live Ripper test
`export.armor_tokens_from_live_content_map` counted 4,726 skins matching
a Composite FileData entry of type 8 through 14 across the ten playable
race and gender combinations. It counts skin IDs, including shared looks.
The pointer at +136 tracked every one of the 394 armor skins with race variants.
For example, Baggy Cargo Pants 12037 has two variants and points to +280.
Warden Coat 517 has none and points to +216 in a 320-byte record.

The type table gives no appearance offset. The content map follows +136
when listed in `localOffsets`, checking that the token fits inside the skin.
Only records without that relocation use the old +208+v calculation.
Cache magic `GCAN` forced a rebuild of `GC9N` maps with missing tokens;
`GCKN` (now) holds the armor sets' facts, the back items' own dyes and models by race
and sex, and each skin's type, armor slot or weapon type, and weight (`cmap::skin_facts`),
and outfits (`cmap::outfits`), all below. Older caches (`GCBN` to `GCIN`) are rebuilt. The layout,
and how to add a section, is written above `kCacheMagic` in `src/format/content_map.cpp`.

Weapon types: 0 sword, 1 hammer, 2 longbow, 3 short bow, 4 axe, 5 dagger,
6 greatsword, 7 mace, 8 pistol, 10 rifle, 11 scepter, 12 staff, 13 focus,
14 torch, 15 warhorn, 16 shield, 17 and 18 bundles (666 and 863 skins; which of
the two is the API's small or large bundle is not known), 19 spear, 20 harpoon
gun, 21 trident. Types 9 and 22 to 25 have no API names (40 skins). Skin type 9
is a gathering tool or a fishing rod (115 skins).

46 armor skins name no piece of any race. 35 have no token at all. Seven are
invisible armor or a quiver, with a token no race has. Four (1107, 2183, 5702:
leggings; 7831: shoulders) have such a token too, and their record names the
overlap mesh of one race's boots or gloves of the same set.

### Outfits (type 51)

Measured 2026-12-22 on all 139 outfit records. An outfit is a list of armor
skins, and each skin has its own token and dyes.

| offset | meaning | evidence |
| --- | --- | --- |
| +40 | API outfit id | `/v2/outfits` |
| +48 | icon fileref | |
| +72 | local pointer to a list of pointers to skins (type 66), at +96 | all point at armor skins |
| +80 | how many | matches the list on 139 of 139 |

- 138 have skins; 96 has none. The API lists 137. The other one, 137, is not out
  yet and has no name (its coat token reads `techvnhic`).
- Most have two skins: a coat (type 9) that covers the whole body, and a helm
  (type 11), or a crown or mask that keeps the hair (type 13). 9, 13 and 124 have
  no headgear. 1 to 5, 7, 12, 59 to 73, 89, 90, 95 and 113 have three to five
  skins.
- **All 138 have a coat for each of the ten bodies.** AsuraFemale and CharrFemale
  take some from the male race (`variantRefRace`). Two leggings, of 5 and 12
  (skins 1107 and 5702), exist for no race; the coat covers the legs there.
- Ridwan Hidayatullah's upstream code (commit 92f9ed7) finds outfits by their Composite piece: type 9, layout 3 and
  `(hideFlags & 0x5800) == 0x5800`. That rule finds 111 of the 138 coats. It also
  finds 93 pieces that no outfit uses. They are clothes of NPCs (`cannobleabic`,
  `swimsuitabic`, `jokooic`, ...). They are not listed: nothing gives them a name.
- `/v2/characters/:id/equipment` does not say which outfit is worn.
  `/v2/account/outfits` lists only what is unlocked.

An outfit's `dyeFlags` hold two bits per channel: 0 cloth, 1 leather, 2 metal, 3
fur. A channel exists when it has a `maskDye`.

### Armor sets (measured 2026-12-21)

The dat has no "armor set" object. `castlemist::armor` (armor/sets.h) builds sets
from these facts, which the content map now records (the
cache ends in a checksum, and a damaged one is refused whole and rebuilt):

- **Armor skin facts** (`cmap::armor_skins()`): slot, weight, token, the four
  default dyes, the race limit and the uid (+20) of the type 378 sibling
  record. 4,772 armor skins, 4,737 with a token.
- **Outfit skins** (`cmap::outfit_skins()`): the armor skins an outfit (type
  51) points at, such as outfit 20 at +96 and +104. 281 skins. They are the
  outfit's own pieces, so the sets leave them out.
- **Boxes** (`cmap::item_links()`): an item keeps up to 1,024 links. The
  largest boxes grant 108 skins (item 95080) and 72 (item 95087); the old cap
  of 64 cut them.
- **Type 317 lists** (`cmap::skin_lists()`). These objects have no header: their
  type is only in the pack's index entry (its first dword), and the dword at +16
  is 0. Layout: a 16-byte GUID, then 64-byte entries from +80. Each entry has
  the content type at +16 (66 = skin) and a pointer to the object at +24.
  34,597 objects; 68 name three or more armor skins, 49 name six or more.
  What the game uses them for is not proven.
- **Achievement rewards** (`cmap::achievement_skins()`): achievement (type 0)
  -> item -> [container or item -> item] -> skin, at most four pointers. The
  walk does not cross type 349 (wardrobe-wide unlock lists), and an
  achievement that reaches more than 36 armor skins is dropped.

Grouping on the live game: 1,370 groups, **339 full six-piece sets** (Heavy 115,
Light 114, Medium 110), 95 partial sets of 3 to 5 pieces, 19 of them town
clothes. 82 armor boxes grant a full set in all three weights, 48 lists name
full sets, and 11 achievements reward one.

A dye channel's material is in the Composite, not the skin: the race's file
data for the piece has `dye_flags`, two bits per channel, `(dye_flags >> 2*c) & 3`
= cloth, leather, metal, fur. The review matched all 14,832 channels it
checked against the public API. A set export takes each piece's material from
there (`armor::piece_dye_flags`).

Rules that came out of the 2026-12-21 review:

- One name is one set, also across internal codes: where both fill a slot, the
  second piece is an alternate (Seaside Scholar's is `seasage*` plus
  `seasagea*`). Two full sets with one name stay two (`scale.h`, `scalemed.h`).
- An "X of Y" name teaches the slot word X and never Y ("Body of Koda").
- A box or list that mixes sets is a set of its own only with six skins, one
  per slot. Item 82450 holds a choice of pieces for four slots: not a set.
- A set's key uses the internal code that covers the most slots.
- "Also in" links the same set in another weight: by sibling records, else by
  the same name, and only when both sets point at each other. Sets that only
  share a box or list are "same box", and only when that box holds exactly one
  set per weight.
- Nine cultural codes (`cultlab`, `cultlac`, `cultlad`, `cultmab`, `cultmac`,
  `cultmad`, `culthab`, `culthac`, `culthad`) hold one set of skins per race
  under one token. Each name is a variant with its own skins, dyes and race.

Tokens seen: Warden Coat 517 `0x00000348C28A32A3`, Warden Leggings 512
`0x00000C48C28A32A3`, Holographic Dragon set `0x??A5089844F38644` /
`0x0125089844F38644`, Benthic Hydrobreather 1993 `0x0021240A1C53E70F`.

**The +48 model is only the HumanMale default.** For armor it is not what a
character of another race/gender wears (Holographic greaves: HumanMale
2693820 = the content-map model; SylvariFemale 2693907). Weapons and back
items are not in the Composite file; their +48 model is self-contained (it
carries its own textures).

### Back items (type 2): own dyes and race models

Measured 2026-12-21 over all 458 back skins. `/v2/skins` gives no `dye_slots`
for backs, so the dat is the only source.

| offset | meaning | evidence |
| --- | --- | --- |
| block +8, +16, +24, +32 | default dye pointers to type 9 colors, one per channel (0 = no dye) | 164 skins have some; 10084 gives 137, 315, 1378, 67, and its icon shows that teal |
| block +40 .. +52 | material index per channel: 1 cloth, 2 leather, 3 metal, 4 fur, 0 not said | armor has slot and weight class here |
| skin +56, +64 | local pointer to, and count of, 32-byte model variants | 151 skins have 1 to 10 |
| variant +0, +4, +8 | race (0 Asura, 1 Charr, 2 Human, 3 Norn, 4 Sylvari), sex (0 male, 1 female, 3 either), model fileref | 52 different orders, so the list position says nothing |

"Block" is the appearance block +136 points to. The variant pointer and count
are in the skin itself, not in the block.

Checked again 2026-12-22 over all 458 back skins: 151 have the pointer, with
1,022 variants in all. Every race is 0 to 4, every sex is 0, 1 or 3, every +8 is
a file reference, and the other 20 bytes are always 0, 0, 0, 3, 0. No skin tags
one race and sex twice. 93 skins tag all five races. The other 58 tag one to
four, and the rest wear the first listed file. Of the 307 skins without
the pointer, none lists two models. A type 9 color keeps the same
material index at +20 of each 24-byte shift entry. Nine colors store the entries
in the order 1, 4, 2, 3, so look them up by index. That a 0 means cloth is our
assumption.

These items are dyed in the shader ([gw2-shader-dyes.md](gw2-shader-dyes.md)).
Undyed, the cape shows its red dye master. `cmap::back_dyes()` reads the dyes and
`resolve_character()` puts them in the manifest, unless the player chose others.
`cmap::back_models()` reads the race and sex tags. `cmap::back_model()` picks
the file: this race and sex, else this race and "either", else this race's other
sex. `ripper::piece_model_file()` uses it for the character, for a single piece
and for "Open model". A race with no tag keeps the first listed file.

A back item's rig can hold a body bone at another size (measured 2026-12-28: the Holographic Dragon
Wings' spine is 0.36 of the body's, 14 of 450 back skins change size by it, no armor or outfit does).
`merge_into` works such bones out again against the body's, and takes the size out of the skinned ones:
Blender's rest bones have none, and a vertex shared with a body bone went wrong there.

**Where a back item goes (measured 2026-12-29, all 450 back skins that load, on five bodies: Asura, Charr,
Human and Norn male, Sylvari female; the same skins fall out on each).** `castlemist::back_place()`
(`include/castlemist/extract/back_item.h`) is the one rule, for the Ripper and the game view. The bones say:

| the item's rig | goes | skins |
| --- | --- | --- |
| `bone:COGCape`, and weights on the body's bones or no stow point | on the body's bones, by name | 82 |
| `actionpoint:CStowBack` | that point on `actionpoint:CHolsterBack`, with its turn and size | 356 |
| neither, and no bone of the body | its origin on the holster | 8 |
| neither, but a bone of the body or a weapon's point | as before: on the body, by name | 4 |

- A bone named like the body's says nothing. The Griffon Hatchling has a `bone:Spine03` and knees of its own.
  Until this day such a weight meant "a cape", and 23 skins with a stow point stood where their file has them,
  at the feet; so did the 8 with no point.
- The stow point's size counts. The Jackal Pup (7755) is a pony in its file with a stow point of 2.83, and a pup
  on the holster. The holster has a size as well (Sylvari female 0.9, Asura male 0.77).
- Checked by eye against pictures of the item worn in the game (wiki, human male) for 23 of the 31 that changed:
  all sit where the picture has them (the Naga Spirit in its stowed pose only). Before, most stood at the
  feet. Of the 8 with no point, the pictures cover the
  Toymaker's Bag, the two guild banners and the Mist Herald. 2373, 12373 and 14034 have no name and no picture,
  so for them the rule is only carried over. No picture either for 2342, 6561, 7004, 7743 and 8319.
- Why a pack with straps is not a stow item: the Cuddly Cat (11428) has both a stow point and the cape bone. On the
  body its straps go round the shoulders of an Asura; on the holster they float in front of him.
- Settled 2026-12-30 in the program ([gw2-engine-body-and-gear.md](gw2-engine-body-and-gear.md)): the skin says it itself. Value 2 in the
  first byte of its block means on the body's bones (84 of 458 skins); all others hang on the holster. 8431, 7288 and
  11297 do not have it, so the game hangs them. Castlemist reads it now (`cmap::back_on_body()`); the table above is only for a
  model whose skin is not known.
- **Pose.** 142 of the 357 skins with a stow point carry a `Stowed...` clip, the same on every body. The item is
  worn in it: folded wings, a pet that clings. One rule picks the clip for the Ripper and the game view
  (`back_worn_clip()` in `extract/back_item.h`): the last two digits of a clip's name are its part, `04` the way in,
  `08` the loop, `12` the way out, so the worn pose is the start of the `stowed..08` loop, else of the one `StowedA`.
  `stoweda04` ends where `stoweda08` starts in 70 of 72 skins. Names come with and without a capital.
  - The Ripper makes that pose the item's rest pose before it goes on the holster (`pose_at_rest()`), so previews
    and exports of a whole character have it, with the bones and weights kept. Measured over all 450 skins on a
    Sylvari female and an Asura male: 104 and 105 change, 41 and 43 of them by more than 5 units (median), up to 62.
    Each vertex is within 0.012 units of the pose worked out apart from the assembly. Skins without the clip, the
    body and the bone weights do not change.
  - Items worn on the body are posed too, in both views. A clip moves six of them: 7288, 11428, 12625, 13090, 13548
    and 14046. In all six it moves only the item's own bones: tracks for bones with a body name are there (1 to 56 of
    them), but none turns, shifts or sizes its bone. So the pose does not fight the body's. Posed, the silk of 12625
    falls to both sides and the tail of 13090 curls, as in the wiki's pictures; before, 12625 stuck straight out
    behind. 13548 has no picture: its cape was in four strips side by side and is one now.
    In the game view such an item is posed by its own bones first, then moves with the body's (`Draw::ownSlots`),
    after its back holster is put on the body's as the Ripper does it: the file of 12625 has its body lying down.
    Its pose also sizes its bones unevenly, so the Ripper takes that size out of the bones, as for wings. 7288 has no name and no picture: its clip closes its blades, but where it belongs is open.
  - "Export pieces..." and "Open model" stay as the file has them. "Export character..." without "Combine into one
    file" does not: it writes one file per piece, but of the worn character, so its back item is posed.
  - 8930 (Citadel Assault Pack) is folded in its loop, but the wiki's picture has it spread, as in its `04` clip.
  - The game view played the pose for 65 of the 142 until 2026-12-29: it looked for a capital S, did not read clips
    kept in another file (2328, 2330 to 2335, 2337), and took the first model listed, not the one tagged for
    the race (133 of 450 skins on a Charr female).
- **Hidden parts.** The worn clip also hides meshes, by the visibility bone they name (glider wings, the fire of jets,
  a second pair of wings). `back_part_shown()` in `extract/back_item.h` reads its keys at the pose's moment, with the
  reading the model view uses (`extract/clip_visibility.h`). 50 of the 450 skins on a
  Sylvari female and a Human male, 49 on an Asura male, lose meshes: 1 to 69 of theirs, never all. Checked over all
  450 on those three bodies: every other mesh, its weights and the body are bit for bit as before. The bones only a
  hidden mesh hung from stay, unweighted, at the size they have in the file.
  - They are left out of the assembled character and not drawn in the game view. `AssemblyOptions::back_parts` keeps
    the ones the user ticked on the Ripper's View page, by bone: the meshes of one bone always go together.
  - Later in its loop a clip can show a part it hides at the start: 9671 (7 meshes), and 12692, whose naga comes out
    of the stone during its 33 seconds. The start counts, as for the pose, also while the game view plays.
  - Small cubes on 11428 and 13090 stay: no clip hides them.

## 2. The Composite file (`cmpc` / chunk `comp`, PackCompositeV20)

Exactly one entry: **fileId 154681** (baseId 131797, 14.6 MB decompressed).
Find it through the index: the entry carrying chunk fourcc `comp`.

The generic struct-template parser misreads it: in 64-bit (`pfVersion 5`)
packfiles a `fileref` is an **8-byte self-relative pointer** to a 4-byte
compressed filename (decode as `cschema::decode_fileref_pair`), not a 4-byte
value. Structs are packed (no alignment). Layout:

- Chunk data starts at file offset 28 (12-byte PF header + 16-byte chunk header).
- `array_ptr` = `{u32 count, i64 rel}`, rel counted from the i64's own address.
- `wchar_ptr` = `i64 rel` to UTF-16LE, NUL-terminated.

```
PackCompositeV20 (at 28)
  +0  armorColorIds  array_ptr<u32>
  +12 blitRects      array_ptr<BlitRectSet>      (40 B each)
  +24 boneScales     array_ptr<...>
  +36 raceSexData    array_ptr<RaceData>         (224 B each)
  +48 configVersion  u16

BlitRectSet: name wchar_ptr, size u32x2, rectIndex array_ptr<u8>, rectArray array_ptr<u32x4 {x0,y0,x1,y1}>

RaceData (224 B): name w, nameToken q, baseHeadToken q, beard a, bodyBoneScales a,
  bodyBoneScaleFiles a, ears a, eyeColorPalette w, faceBoneScales a, faces a,
  fileData a, flags u32, hairStyles a, hairColorPalette w, skeletonFile fileref(8),
  skinPatterns a, skinColorPalette w, skinPatternPalette w, skinStyles a, type u32,
  variantRefRace q, variants a, animOverrides a        (w=8, q=8, a=12)

FileData (103 B): name u64 (the token), type u8, flags u8, animRoleOverride u64,
  meshBase, meshOverlap, maskDye1, maskDye2, maskDye3, maskDye4, maskCut,
  textureBase, textureNormal (filerefs, 8 B each), dyeFlags u32, hideFlags u32,
  skinFlags u32, blitRectIndex u8
```

29 RaceData entries. The playable ones by name: `AsuraMale`, `AsuraFemale`,
`CharrMale`, `CharrFemale`, `HumanMale`, `HumanFemale`, `NornMale`,
`NornFemale`, `SylvariMale`, `SylvariFemale`. The rest are NPC/creature
variants (`CreatureCM`, `HumanMaleC`, `InvisHM`, `DwarfMale`, ...). The key
is `race + gender` exactly as `/v2/characters/:id/core` reports them.

Per armor piece and race (the FileData whose `name` == the skin's token):
`meshBase` is the model, `textureBase` the dyeable diffuse (painted around the
dye base hue, alpha = cut-out), `maskDye1..4` one grayscale (DXTA) mask per dye
channel (0 = channel unused), `maskCut` an extra cut mask, `textureNormal` the
normal map (3DCX), `hideFlags` which body regions the piece hides (used by
assembly later), `type` the piece kind (8 boots, 9 coat, 10 gloves, 11 helm,
12 leggings, 13 aquatic helm, 14 shoulders), `blitRectIndex` the BlitRectSet.
Type 13 is more than the aquatic helm: masks, glasses and crowns of the helm slot have
it too, and keep the hair. `flags` value 2 makes channel 1 take the skin colour, with no
dye button (484 skins, nearly all on Sylvari, 2026-12-30, [gw2-engine-body-and-gear.md](gw2-engine-body-and-gear.md)).

Example, Warden Coat for SylvariFemale: mesh 40405, base 151455 (512x256),
masks 151449/151451/151453/-, normal 151457.

`hideFlags` and `skinFlags` share their bits (2026-12-22): 0 to 10 are the atlas
slots, 11 to 14 the skin of chest, feet, hands and legs, 16 the ears and beard,
17 the beard. A skin bit in `skinFlags` means that skin is **seen** on the piece.
The character's own skin goes there, and the piece paints on it only through
its masks: `maskCut` untinted, and (read in the program 2026-12-30, [gw2-engine-body-and-gear.md](gw2-engine-body-and-gear.md))
its four dye masks as well. Before, this note said `maskCut` alone. Its texture has a pink stand-in skin in that place, which showed as
pink arms on outfits 8 and 9. A skin bit only in `hideFlags` is covered: the
piece's own paint goes there.

## 3. The character atlas (how armor UVs work)

The game composites every armor piece's textures into one 1024x1024
character atlas; armor models' UVs address that atlas directly (no flip).

- BlitRectSet `blitRects[fileData.blitRectIndex]` (e.g. 2 = `ArmorHeavy`,
  1024x1024) lists the destination rects.
- A piece's rect is the one containing its armor meshes' UV bounding box
  (measured: aquatic helm rect (384,256,640,384), coat (0,512,384,1024),
  boots (896,256,1024,512), gloves (512,384,640,512), helm (0,0,384,256),
  leggings (512,0,1024,256), shoulders (0,256,256,512) in ArmorHeavy). The
  rectIndex groups are the 16 named slots measured in
  [gw2-armor-atlas.md](gw2-armor-atlas.md) (2026-12-20).
- **The piece texture is drawn at 2x, anchored at the rect's top-left,
  clipped to the rect:** `tex_px = (atlas_px - rect_origin) / 2`. Checked
  visually on all seven pieces of a SylvariFemale heavy set (UV points land on
  the painted shapes) and numerically (100% of UVs on painted texels for
  aquatic helm, boots, gloves, helm and shoulders).
- Meshes whose UVs fall outside the piece's rect (the `Skin` material,
  rects 10/13) sample the character's body-skin texture, not the armor.

## 4. Dye color math (verified)

`/v2/colors` gives each dye `base_rgb` and, per material
(cloth/leather/metal/fur), `brightness, contrast, hue, saturation, lightness`
and a precomputed `rgb`. The transform (Cliff's reference,
<http://jsfiddle.net/cliff/jQ8ga/>) builds a 4x4 matrix:

1. If brightness != 0 or contrast != 1:
   `b = brightness/128`, `t = 128*(2b + 1 - contrast)`,
   `M = [[c,0,0,t],[0,c,0,t],[0,0,c,t],[0,0,0,1]] * M`.
2. If hue != 0 or saturation != 1 or lightness != 1 (hue in degrees -> radians):
   `M = RGBtoHSL * M`, then
   `M = [[cos*s, sin*s,0,0],[-sin*s, cos*s,0,0],[0,0,l,0],[0,0,0,1]] * M`,
   then `M = HSLtoRGB * M`, with
   `RGBtoHSL = [[.707107,0,-.707107,0],[-.408248,.816497,-.408248,0],[.577350,.577350,.577350,0],[0,0,0,1]]`
   and `HSLtoRGB = [[.707107,-.408248,.577350,0],[0,.816497,.577350,0],[-.707107,-.408248,.577350,0],[0,0,0,1]]`.
3. Apply to the **BGR** vector `[b, g, r, 1]`, swap back to RGB, truncate to
   int and clamp 0..255.

Checked against all 52 color/material pairs in
`tests/data/character/colors.json`: every channel matches the API's `rgb`
exactly.

Baking a dyed piece: for each texel of `textureBase`, for each dye channel i
with mask weight `m_i`, `out = lerp(out, M_i(texel), m_i)`, where `M_i` is
the matrix of the dye in slot i for the slot's material. (The texture is
authored around `base_rgb`'s hue, which is what the matrix is built to shift.)
Not yet verified against an in-game screenshot.

## 5. Body, head and assembly (measured 2026-10-04, SylvariFemale)

**Bare body.** `RaceData.skinStyles` (array of `{chest, feet, hands, legs}`
u64 tokens) points at FileData entries of type 0 (chest), 1 (feet),
2 (hands), 3 (legs) -- composite entries like armor: SylvariFemale style 0 ->
meshes 41502 / 41499 / 41500 / 41501, base textures 256x128 / 64x32 / 64x32 /
128x256, no dye masks. All their meshes are named `skin`.

**Head.** `faces` (u64 tokens -> type 5, 21 for SylvariFemale: meshes like
904264 with `*_Face`, `EyeShadows`, `Eyes` submeshes), `hairStyles` (type 6,
38: hair meshes, usually with a scalp mesh, base texture + 2 dye masks; the
scalp draws with the body's skin material and reads the face's part of the
atlas, and half of them have no telling name), `ears` (type 7; Sylvari head leaves).

**Everything shares one 1024x1024 character atlas** (blit set
`fileData.blit_set`, e.g. 2 = ArmorHeavy), by the same rule as armor
(section 3): each entry's texture at 2x, anchored at the top-left of the rect
region its meshes' UVs fall in, clipped to those rects.

| Part | Atlas region |
|---|---|
| chest body | (384,768)-(896,1024) -- also where armor `Skin` meshes sample (Angler Vest's 504-vertex skin mesh) |
| feet body | (896,896)-(1024,960) |
| hands body | (896,960)-(1024,1024) |
| legs body | (768,512)-(1024,768) + (896,768)-(1024,896), anchored at (768,512) |
| face (+ eyes) | (384,512)-(768,768) |
| hair (atlas styles) | (0,0)-(384,256) -- the helm's rect: a helm replaces hair |
| ears / beard (slot 11) | (384,0)-(512,256) |

Some hair styles (e.g. mesh 930141) don't use the atlas: UVs span the whole
0..1 square with their own 512x512 texture.

**Mirrored UVs.** Garment halves are mirrored by shifting one half's UVs by
-1 (Angler Vest u from -0.99 to 0.37); the sampler wraps. Wrap into [0,1]
before any rect test.

**One skeleton.** Every armor piece references the race skeleton
(SylvariFemale 31210, 153 joints: `bone:root`, `bone:COG`, `bone:Spine01`,
...); castlemist resolves it and bone-indexes vertices into it. Back items
(capes) carry the same `bone:*` names plus their own cape bones.

**Weapon attachment.** Weapons carry `actionpoint:` joints that match the
race skeleton's holster/hand points by name:

| Weapon joint | Race skeleton joint |
|---|---|
| `actionpoint:RGripHand` | `actionpoint:RightHand` |
| `actionpoint:RGripHand`, in the off hand too | `actionpoint:LeftHand` |
| `actionpoint:ShieldGrip` / `CStowBack` | `actionpoint:Shield` / `CHolsterBack` |
| `actionpoint:RStowBack` / `LStowBack` | `actionpoint:RHolsterBack` / `LHolsterBack` |
| `actionpoint:RStowHip` / `LStowHip` | `actionpoint:RHolsterHip` / `LHolsterHip` |

Joint matrices are row-vector (`p' = p * M`) with `invWorld` = model -> bone,
so a weapon vertex moves into the body by
`p * invWorld_weapon(point) * inverse(invWorld_body(point))`.
Worn armor can move the holster points outward first (`boneOffsetData` in the armor's
model, [gw2-engine-body-and-gear.md](gw2-engine-body-and-gear.md), section 5); Castlemist does it too.
Self-rigged back items (Mawdrey) hang from the shared root with their own
bones and an `actionpoint:CStowBack`, which goes on the race skeleton's
`actionpoint:CHolsterBack`.

**Which points which models carry (measured 2026-12-17).** The points are
bones of the model's own inline skeleton (SKEL `skeletonData` -> granny
`Skeleton.Bones[].Name`, the same names the extractor reads); no other MODL
field holds them. Over the 9,252 models the collision manifests give an asset
path to, the weapon kind taken from the path's folder (`Item\...\Greatsword\...`)
against the points the model carries:

| Kind (models) | Points |
|---|---|
| Axe, Dagger, Mace, Pistol, Sword, Scepter, Focus, Torch, Warhorn (183) | `RGripHand`, `LStowHip` and/or `RStowHip` |
| Greatsword, Hammer, Staff, Spear, Rifle, Speargun, Harpoon (113) | `RGripHand`, `LStowBack` and/or `RStowBack` |
| Bow, Shortbow, Longbow (37) | `BowStringTop`, `BowStringMid`, `BowStringBot` and `RStowBack` |
| Shield (20) | `ShieldGrip` and `CStowBack` only |
| Back (12) | `CStowBack` only |
| Creature (29 of the 137 readable; 140 paths, 2 without meshes, 1 over the size cap), Cinema, some Effect and Prop models | `L/R/CHolsterBack`, `L/RHolsterHip`: the wearer's points |

Most also carry `FXTip`. The names are always `actionpoint:` plus one side
letter, except one greatsword (fileId 3584469) whose points are
`actionpoint1:...`. No weapon carries a `Holster` point, and no manifest model
with a Holster point carries a point that would give it a weapon trait. Two rifles and one warhorn carry every
L/R grip and stow point; bundles (environment weapons) carry every point,
`ShieldGrip` included.

So `weapon_trait_from_points()` (`name_guess.h`) reads, first rule first: any
Holster point -> none (a wearer); `ShieldGrip` -> shield, unless an L/R stow point
sits beside it (a bundle: none); `BowString*` -> bow; `L/RStowBack` -> two-handed
weapon (`CStowBack` is a back item's or a shield's, not a weapon's);
`L/RStowHip` -> one-handed weapon; `CStowBack` with none of those -> back item.
A stow without its L or R (`StowBack`, `StowHip`, `CStowHip`; no retail weapon
carries one) is no stow. The reader classifies only a skeleton whose names it read
in full: one with more bones than its 4,096 cap, or whose last name the end of the
data cuts off, gets no trait, as an unread name could be the Holster point that
vetoes it. Neither rule changed any count below. On the manifest's 353 weapons, shields and bows it is right for 352; the warhorn
with every point reads as two-handed. All 12 back items read as back items; the
137 creatures, 4 player and 4 mount models get none.

Over the whole archive (201,165 MODL entries; 177,954 read, 135,936 of them with
a skeleton of their own): 4,228 one-handed weapons, 2,698 two-handed, 830 bows,
437 shields and 624 back items. Elsewhere in the manifest the back item trait falls
on 4 Effect, 3 Prop, 1 bundle and 1 other Item model, and on none of the
Creature, Player or Mount models. 381 back items have 20 or more bones and 9 more
than 340. The largest are baseId 565556 (1,075 bones, label "rtalltail"; fileIds
2314142 and 2871835) and 592304 (1,073, "bird"), then wings of 405 to 480 bones.
Both of the largest have inline skeletons with `actionpoint:CStowBack`, re-read
with the full extractor. The rest of the large ones read as wings, gliders, stowed
dragons and plushies, not creatures.

The reader caps a model's entry at 8 MiB. Of the 84 entries over that cap, only
572199 (fileIds 2472111 and 2871784; 761 bones, `CStowBack`) gets a trait from its
own bytes. Its list row shows the index-only guess, and its selection shows
"foxh (back item)" from the bytes the preview holds. This cap predates the trait.

A label outranks the shape guess for most of them, so at first the file's own
clues showed the trait for only 1,106, 827, 402 and 225 of the four weapon
traits (2,560 of 8,193; the bow and shield counts include labels that are just
"bow" or "shield"). The trait now stands beside a label, sibling or map guess
("greatsword (two-handed weapon)"), unless the text already holds its key word
("longbow", "Shield Rim"). Short key words count only as whole words or listed
compounds: bow, bows, longbow(s) and shortbow(s); back, backpack(s) and
backpiece(s); shield, shields, shieldmesh and shieldweapon. So "rainbow",
"background", "shieldless" and "shieldebonva" keep the trait beside them. Every one
of the 8,817 models with a trait shows it in the file's own guess (measured
2026-12-17, after the whole-word rule):

| Trait | As the shape text | Beside a label | In a label that names it | Total |
|---|---:|---:|---:|---:|
| One-handed weapon | 1,106 | 3,122 | 0 | 4,228 |
| Two-handed weapon | 827 | 1,871 | 0 | 2,698 |
| Bow | 284 | 352 | 194 | 830 |
| Shield | 138 | 192 | 107 | 437 |
| Back item | 134 | 442 | 48 | 624 |
| **Total** | **2,489** | **5,979** | **349** | **8,817** |

The "In a label that names it" column counts guesses whose reason names the trait
and whose text does not end with it. The index's siblings and maps keep the trait beside them too.
`index_clues_dat.weapon_trait_analysis` (`GW2_WEAPON_ANALYSIS=1`) repeats the
measurement. It is a diagnostic. `name_guess_dat.weapon_traits` checks the exact
visible text of 18 pinned models.

## 6. Character looks: faces, hair, skin and hair colours (measured 2026-10-05)

The GW2 API exposes no appearance (no face, hair, colours); neither does
Mumble Link. The options are the character creator's, all in the dat:

**Styles.** The Composite race lists `faces`, `hairStyles`, `ears` and
`skinStyles` (sylvari female: 21 faces, 38 hair styles, 8 ears).

**Palettes.** The race also names its palettes -- `skinColorPalette`,
`hairColorPalette`, `eyeColorPalette`, `skinPatternPalette`, e.g.
"Gw2.Common.Color.Female Skin Sylvari" -- but the content store (cntc) ships
only obfuscated names (5-character base64 tokens per namespace segment; not
CRC32/FNV/djb2/MD5/SHA*/Murmur3/xxHash of the segment). So palettes are found
by type and identified by colour:

- **Palette** = cntc type 147, in namespace Gw2.Common.Color (78 of them).
  Id = the uid at +20 (no dataId: +40 holds the base colour). +40 base colour
  BGR; +48 u64 absolute content offset of the entry array, +56 count. Entry =
  24 bytes: u64 pointer to a colour object (in-pack: the u64 is the target's
  content offset; or an externalOffsets fixup -> file index, as for
  item->skin links), then 4 u32 (1,1,1,0 for creator palettes; other values in
  dye-kit palettes).
- **Colour** = cntc type 9 (dyes: dataId = API colour id). +48 u64 offset of
  the material array, +56 count; entry = 5 floats + u32 material index:
  brightness+128, contrast*128, hue (degrees), saturation*128, lightness*128 --
  the API's /v2/colors units after the obvious scaling (colour 1272 matches its
  API cloth/leather/metal/fur values exactly).

A swatch = `dye_matrix(first material shift)` applied to the palette's base;
every swatch on the wiki's Physical appearance pages reproduces exactly, which
identifies the palettes (uid: size):

| Palette | Uid (count) |
|---|---|
| sylvari skin | 70 (96) |
| sylvari hair | 50 (148; the wiki lists 76) |
| sylvari pattern / glow | 75 (64) / 52 (40) |
| human and norn skin | 67 (36; 87 is identical) |
| human / norn / asura hair | 7 (46; 78 is identical) |
| norn tattoo | 66 (14) |
| asura skin | 89 (34; 2 is near-identical) |
| charr fur and hair | 20 (35) |
| accessory (all races) | 84 (21) |
| every dye | 82 (643) |

Each palette lists the regular colours, then the Total Makeover Kit
exclusives (wiki: Physical appearance/Exclusive_<race>): human/norn/asura
hair = 72 (46 + 72; 7 is the regular part), charr hair = 57 (35 + 72),
sylvari hair 50 (76 + 72), accessories 51 (21 + 30).

**Eyes** have their own palettes with a zero base: 6 human/norn (31 + 50),
15 asura/charr (43 + 50), 25 sylvari (36 + 50) -- the regular lists align by
position; the shifts reproduce the wiki's eye swatches against an iris red of
about (192,0,0) (human/asura within ~1 level; sylvari less exactly). The 50
exclusives are shared colour objects (human = asura; sylvari shares 44).

**Names.** Dye names are the API's. Creator colours have none in the API
(sylvari skin: 0 of 96), and the game's own text is RC4-packed (needs keys
captured from a live client), so `src/ripper/color_names.inc` carries the wiki
names matched to colour ids (1302 names; 57 sylvari exclusive hair names are
nearest-colour guesses).

**Patterns.** Race `skinPatterns` (offset 148) is an array of 48-byte
records, one per pattern: six filerefs, one greyscale mask per bare part in
that part's own texture space -- {chest, face, feet, hands, legs, ears}
(sylvari female pattern 4: 41461, 41451, 41455, 41457, 41459, 41453). The mask
is where the pattern colour replaces the skin colour; the sylvari glow lights
the same mask. Glow swatches are stored dim (Banana = 5A3D00) -- rendered at
full brightness.

**Eyes.** A sylvari face's `maskCut` is a white disc exactly on the iris (face
6: texels 156-183 x 98-125, the red iris of the face texture) -- the eye colour
mask. Other races' cut masks also cover lips and eyeballs: not used for eyes. In the game the
cut mask puts the untinted texture back on every race, and the shader colours the iris after that
(2026-12-30, [gw2-engine-body-and-gear.md](gw2-engine-body-and-gear.md)).

**Physique and face presets.** `bodyBoneScales` (offset 36; sylvari female 6
= the character creator's physiques, in its order) and `faceBoneScales`
(offset 80; 25 entries, one per face) are 24-byte records {array<group>,
array}. Group (24 B) = {u64 token, f32 weight, array<record>}: the token is a
5-bit packed group name (breasts, chest, hips, shoulders, hands, legs, ankle,
skirt), the weight the preset's slider value. Record = **53 bytes, packed**:
{u64 bone, u8 flag, f32 max, f32 min, 9 x f32}. `bone` is the joint's name
packed exactly like `tokenizeBoneName` ("claviclel" = bone:ClavicleL,
"spine2" = bone:Spine02, "kneel", "anklel", "bccloth1", ...); the 9 floats are
the change at full weight in the bone's own frame: rotation in degrees
(x y z), scale (x y z) and place (x y z). How they apply is the next section.
Sylvari female physique 4 (index 3) = broad shoulders and arms, fuller hips (`ripper/physique.cpp` bakes it into
the meshes and bind pose; the exported bones keep unit scale).

**The bone scale rule** (`ripper/bone_rule.h`; body types, face regions and the
separate bone scale files). With `t` = the group's weight `w`,
`t = w < 0 ? w * |min| : w * max` (`min` and `max` are factors, not limits):

- rotation: `t * v` degrees, about z, then x, then y;
- scale and place: the factor `1 + t * v`. **0 = no change.** The place's
  factors multiply the bone's place on its parent; nothing is added to it;
- records of one bone in several groups: rotations add, factors multiply, no
  factor is under 0.1, the first record's flags hold;
- flag bit 2: the record is for the twin bone (L/R) too. A later record that
  reaches the same bone replaces the earlier one;
- flag bit 1: the scale stays on the bone. Its direct children take 1 / scale
  in front of their whole local, so they neither grow nor move. With the bit
  clear the scale carries down (a bigger hand has bigger fingers).

Until 0.6.2 Castlemist added the place values, in inches, cut the weight off at
`min..max`, and added scales. How we know that this was wrong:

- *The file.* All 850 place values of the 80-odd body types are between -1 and
  1, and 841 are on a coordinate that is not 0. Left and right bones have places
  that are each other's negative; where that is so and the coordinate is 0.5 or
  more, both sides carry the **same** value 227 times and opposite ones 4 times
  (test `physique_dat.place_values_are_factors`).
  As factors both sides move alike; as offsets a body shifts to one side: the
  joints of NornFemale `Built` were up to 4.3 cm from mirrored, and are 0.02 now.
  NornMale `DwarfMelee` has 0.2, 0.2, 0.2 on every finger joint: a fifth
  further, not a fifth of an inch. A turtle's bone scale file has 500 on
  the place of its shell, 0.23 of it: as an offset the shell would be 115
  inches away.
- *The client.* Ridwan Hidayatullah traced it in upstream Castlemist (MIT,
  commit ed2c257). We read the same steps again in the 2026-12 client, without
  running it: body and face presets go through one function, which multiplies
  the place it finds.

Heights do not tell the two readings apart: the place values hardly touch them.
Not checked: a side by side with the running game, and the client's path for
the separate bone scale files (same record, same names; the shell fits).

**Additional V20 appearance fields.** Both kinds of bone-scale preset have a
second array of packed `MorphWeight {u64 name, f32 value}` records. HumanMale
face preset 33 includes `lipswidth = -0.05`; CharrFemale body preset 0 includes
`teethsize = 1`. The names are shapes of the models; the creator's sliders use
the same ones. See [gw2-face-morphs.md](gw2-face-morphs.md). The `bodyBoneScaleFiles` array contains UTF-16 file names such as
`Average` (HumanMale) and `Big` (NornMale). Its records contain no file IDs.
Assembly uses the decoded body bone scale groups for a chosen physique.

The race's `beard` array lists type-4 FileData tokens in look order. Players
pick an index in Edit look or via `--beard N` (zero-based, `-1` for none), since
the API data used by the Ripper has no beard selection. An NPC's variant
component carries the token and its own dye colours. The beard defaults to the
hair dyes where it has masks and retains its model's skin weights. Cloth-only
beards are exported in their rest shape on `bone:Head`. Norn FileData flag 1
matched the four cloth-only styles in the sample. The rigid binding retains
the authored shape when cloth simulation is absent, so jaw and chin shape
keys may leave the long beard behind. Check `santafb` with open-jaw visemes in
VRChat before considering transfer of jaw weights from the face.

What every bit hides, and the order in which pieces hide each other, is in
[gw2-engine-riding-and-gear](gw2-engine-riding-and-gear.md) (2026-12-30). A bare part goes by its
bit alone, never because a piece is worn in its place.

A visible armor piece with `hideFlags` bit 17 hides the beard in ordinary
combined assembly. VRChat and Blender body profiles keep the body and beard
under armor. Beard geometry in the VRChat `Body` renderer shares the skin
and face shape keys and has its own BodyAtlas UV Discard tile (3,3). Painted
facial hair is part of the face texture and follows the head tile.

Slot 11 holds Sylvari ears and Human/Norn beard UVs. Bit 16 maps to this
slot, though Human ear meshes sample the face slot. Beard textures start at
slot 11 and extend into the face slot, where the cut mask blends the facial
hair into the face texture. Styles with only a placeholder triangle or
quad contribute the face layer alone. Their FileData `skinFlags` vary:
Human indices 2-5 set the face bit (0x200), while `stubbledfb` sets no bits.

The `gogofb` cut mask allows some padding texels around atlas x 480-511,
y 674-744 that the jaw-side face island samples. Check the result close up
in the viewer on dark skin. The blend follows the authored mask pending
an in-game comparison.

The Composite preview lists the named eye, hair, skin and pattern palettes,
bone scale file names, and each `animOverrides` role and file ID. The
`composite-types` CLI inspector also lists the raw morph weights, FileData
`flags` and `animRoleOverride` tokens. What the client does with the role is known since 2026-12-30:
[gw2-engine-riding-and-gear](gw2-engine-riding-and-gear.md), section 10. For example, the HumanMale `bladehib`
entry has flags 4 and role `raidh`, which maps to animation-only MODL 1674569
for HumanMale and 1674924 for NornMale. The flags are
still unverified. Assembly loads clips from the existing
race skeleton selection.

**Undergarments.** What a character wears where no armor covers it is armor
FileData by name: "underwearic" (coat slot, type 9 -- female races only) and
"underwearil" (leggings slot, type 12), the same tokens in every race
(FileData tokens are 5-bit packed names; the bare-body parts are "skinbc",
"skinbf", "skinbh", "skinbl", town clothes "towna..."). Most races: one dye
mask, shown in Dye Remover. Sylvari: three masks -- females: skin colour on the
petal edges, the pattern colour on the back leaf, white petals; males: hair
colour, then the body colour (matched to in-game screenshots).

**Applying.** A race's skin textures are authored in its skin palette's base
colour (sylvari red = the dye base (128,26,26); human skin ~ (149,110,88)), so
the skin colour is its shift applied to the whole bare-body, face and ear
texture -- the dye math. Body and face entries carry no dye masks. Hair
entries carry 1-2 dye masks: channel 1 = hair colour, channel 2 = a second
channel; texels no mask covers (scalp, sylvari vine stems) take the skin
colour.

**NPC looks (measured 2026-12-30, all 9,612 NPCs with a player's body).** A
race's `variants` are the looks its NPCs wear.

- `boneScaleIndex` is an index into the root's shared `boneScales` (291 presets),
  not into the race's `bodyBoneScales`: the looks use all 291 and none above 290.
  0xFFFFFFFF is none. Some of the shared presets equal a body type of the race.
- 32,458 of the 43,599 armor pieces have the token of a wardrobe skin. 868 are
  only in an outfit, and 10,273 are of NPCs alone (621 tokens, a third of the uses
  with the mesh of a player's piece). 172 NPCs wear a whole outfit.
- 68% of the colors are a player's dye to the byte, in the piece's own material.
- Weapon slot 192 is the water weapon: all 2,554 with a known skin are spears,
  harpoon guns or tridents.
- Open: `skinIndex` looks like the skin pattern (its color is neutral almost only
  at 0, and human and norn stay inside their lists), but charr go to 30 with 17
  patterns and asura to 20 with 8.
