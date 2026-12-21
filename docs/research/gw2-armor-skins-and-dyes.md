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
| +120 | local pointer to a type 378 weight-sibling record | 2,319 armor skins |
| +128 | skin type (0 armor, 2 back, 24 weapon) | agrees with all 9,775 known granting item types |
| +136 | local pointer to the appearance block, relative to the start of array 10 (content) | points to +216+v on all 4,772 armor skins |
| +216+v | **u64 appearance token** into Composite `fileData` | Warden Coat 517 and 1558 share a look |
| +224, +232, +240, +248 (each +v) | four default dye pointers to type 9 colors | skin 517 gives 67, 19, 18, 1 |
| +264+v | armor slot | agrees with item +184 in 2,918 of 2,936 comparisons |
| +268+v | weight class | agrees with item +280 in 2,919 of 2,936 comparisons |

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
Cache magic `GCAN` forces a rebuild of `GC9N` maps with missing tokens.

Tokens seen: Warden Coat 517 `0x00000348C28A32A3`, Warden Leggings 512
`0x00000C48C28A32A3`, Holographic Dragon set `0x??A5089844F38644` /
`0x0125089844F38644`, Benthic Hydrobreather 1993 `0x0021240A1C53E70F`.

**The +48 model is only the HumanMale default.** For armor it is not what a
character of another race/gender wears (Holographic greaves: HumanMale
2693820 = the content-map model; SylvariFemale 2693907). Weapons and back
items are not in the Composite file; their +48 model is self-contained (it
carries its own textures).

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

Example, Warden Coat for SylvariFemale: mesh 40405, base 151455 (512x256),
masks 151449/151451/151453/-, normal 151457.

## 3. The character atlas (how armor UVs work)

The game composites every armor piece's textures into one 1024x1024
character atlas; armor models' UVs address that atlas directly (no flip).

- BlitRectSet `blitRects[fileData.blitRectIndex]` (e.g. 2 = `ArmorHeavy`,
  1024x1024) lists the destination rects.
- A piece's rect is the one containing its armor meshes' UV bounding box
  (measured: aquatic helm rect (384,256,640,384), coat (0,512,384,1024),
  boots (896,256,1024,512), gloves (512,384,640,512), helm (0,0,384,256),
  leggings (512,0,1024,256), shoulders (0,256,256,512) in ArmorHeavy). The
  rectIndex -> type mapping was not decoded; containment is unambiguous.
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
38: hair meshes, usually with a `Skin` scalp mesh, base texture + 2 dye
masks), `ears` (type 7; Sylvari head leaves).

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
| `actionpoint:LGripHand` | `actionpoint:LeftHand` |
| `actionpoint:RStowBack` / `LStowBack` | `actionpoint:RHolsterBack` / `LHolsterBack` |
| `actionpoint:RStowHip` / `LStowHip` | `actionpoint:RHolsterHip` / `LHolsterHip` |

Joint matrices are row-vector (`p' = p * M`) with `invWorld` = model -> bone,
so a weapon vertex moves into the body by
`p * invWorld_weapon(point) * inverse(invWorld_body(point))`.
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
mask. Other races' cut masks also cover lips and eyeballs: not used for eyes.

**Physique and face presets.** `bodyBoneScales` (offset 36; sylvari female 6
= the character creator's physiques, in its order) and `faceBoneScales`
(offset 80; 25 entries, one per face) are 24-byte records {array<group>,
array}. Group (24 B) = {u64 token, f32 weight, array<record>}: the token is a
5-bit packed group name (breasts, chest, hips, shoulders, hands, legs, ankle,
skirt), the weight the preset's slider value. Record = **53 bytes, packed**:
{u64 bone, u8 flag, f32 max, f32 min, 9 x f32}. `bone` is the joint's name
packed exactly like `tokenizeBoneName` ("claviclel" = bone:ClavicleL,
"spine2" = bone:Spine02, "kneel", "anklel", "bccloth1", ...); the 9 floats are
the deltas at full weight in the bone's own frame -- rotation in degrees
(x y z), scale (x y z, added to 1), offset (x y z) -- applied at
clamp(weight, min, max); flag bit 2 applies a left bone's deltas to its right
twin too. Sylvari female physique 4 (index 3) = broad shoulders and arms,
fuller hips (`ripper/physique.cpp` bakes it into the meshes and bind pose).

**Additional V20 appearance fields.** Both kinds of bone-scale preset have a
second array of packed `MorphWeight {u64 name, f32 value}` records. HumanMale
face preset 33 includes `lipswidth = -0.05`; CharrFemale body preset 0 includes
`teethsize = 1`. The conversion from these signed game weights to Castlemist's
generated face sliders, and the target for `teethsize`, still need to be
established. The `bodyBoneScaleFiles` array contains UTF-16 file names such as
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
`flags` and `animRoleOverride` tokens. For example, the HumanMale `bladehib`
entry has flags 4 and role `raidh`, which maps to animation-only MODL 1674569
for HumanMale and 1674924 for NornMale. The flags and the role's selection and
precedence rules are still unverified. Assembly loads clips from the existing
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
