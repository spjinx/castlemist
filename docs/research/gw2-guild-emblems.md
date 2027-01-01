---
id: gw2-guild-emblems
type: research
title: "Guild emblems: how the game draws one and where it puts it"
topics:
  - textures
  - equipment
  - archive-structures
confidence: high
validation: partially-validated
provenance:
  - "Gw2-64.exe read as a file, never run (Game\\Emblem\\*.cpp, Ui\\Widgets\\EmblemDialog\\*.cpp, Engine\\Gr\\Img\\Composite), 2026-12-30"
  - "Every content pack and every MODL file (201,165) of the live Gw2.dat, 2026-12-30"
  - "Public web API v2/emblem/backgrounds, v2/emblem/foregrounds, v2/colors, 2026-12-30"
  - "A 2012 screenshot of the game's own emblem window on the Guild Wars 2 Wiki (File:Emblemcreationshieldpreview.jpg)"
implementation:
  - include/castlemist/ripper/guild_emblem.h
  - include/castlemist/ui/shell_emblem.h
samples:
  - fileId:59641
  - fileId:65742
  - fileId:2229228
name: gw2-guild-emblems
description: "A guild emblem is a 256 x 256 picture made from one of 27 backgrounds and one of 313 emblems with 3 dyes (cloth). The two lists are two content objects of type 18, the same as the web API's. Exact layer, dye, alpha and flip rules, the material slot that takes it (empty texture 'emblemtex'), and the 185 models that have the slot"
metadata:
  node_type: memory
  type: project
  modified: 2026-12-30
---

# Guild emblems

Addresses are for the program with image base 0x140000000 and file size 43,203,976 bytes. PROVEN means
seen in the program and checked against the archive, the web API or a picture. Names in *italics* are ours.

Area 30 of [the program map](gw2-program-map.md) has 59 functions. All 59 were read: 26 in `EmContext.cpp`, 3 in `EmLoader.cpp`, 10 in `EmblemDialog.cpp`, 2 in `EmdColorPicker.cpp`, 6 in
`EmdGrid.cpp`, 12 in `EmdPreview.cpp`. About 25 functions around them were read too: the picture code they call and the callers.

## The lists

PROVEN. Two content objects of **type 18** hold the lists. The program asks for them by GUID (`0x14136d660`,
`0x14136dbb0`), and asserts on the names `backgroundDef` and `foregroundDef`.

| List | Object GUID, 16 stored bytes | Entries | Ids |
|---|---|---:|---|
| Backgrounds | `1d3b43c04f3e5047999aa8c9d725de6f` | 27 | 1 to 28, no 9 |
| Emblems (foregrounds) | `eb7b03b72c5cec4095ba603176c4ebc5` | 313 | 1 to 313 |
| *A third list*, small 64 x 64 pictures | `1c1f7c0ddf2c5f408d28dcd92ae51e99` | 6 | all 0 |

The object: GUID, u32 type, u32 uid, then a pointer at **+40** and a count at **+48**. Each entry has 24 bytes: a
pointer to file references, u32 their count, u32 0, **u32 id at +16**, u32 0.

Compared with the web API: **27 of 27** backgrounds and **313 of 313** emblems have the same id, the same files and
the same order. An id the list does not know shows the first entry (`0x14136d5d0`, `0x14136db20`).

What the third list is for is OPEN. No content object points to it and its GUID is not in the program.

**Files of an entry.** A background has 1 file. An emblem has 3: the picture and two masks. Emblem 3 alone has a
fourth, a mask that is black everywhere, so it changes nothing. The listed files are 128 x 128; the full
256 x 256 picture is the next file id. One exception: the picture of emblem 239 (1322458) is already 256 x 256, and
the next id is a mask of emblem 238. So ask the archive for the full-size file, do not add 1. Pictures are DXT5, masks are one grey channel (DXTA).

## The colours

PROVEN. The window offers **26 dyes**, a color palette (type 147) with the GUID stored as
`8387751c60e61b47a452de3eed4fa016`. Ids in its order:

473 Abyss, 93 Frost, 443 White, 584 Ancient Silver, 4 Gray, 71 Oxblood, 64 Brass, 673 Red, 112 Orange, 376 Salmon,
146 Harvest Gold, 340 Khaki, 27 Blueberry, 139 Violet, 9 Blue Rose, 137 Turquoise, 48 Grape Gum, 47 Grape,
114 Grapevine, 121 Pink, 125 Fuchsia, 11 Starry Night, 132 Lime, 130 Evergreen, 136 Spruce, 617 Green.

An emblem uses three: the background's, the emblem's first and the emblem's second. In the web API these are
`background.colors[0]`, `foreground.colors[0]` and `foreground.colors[1]`. The guild's record holds any
dye id, so the drawing code would take the other dyes as well; whether the server allows them is OPEN.

Each dye is used with its **cloth** values (material 1; `0x1402ee190`). The maths is the
[dye maths we have](gw2-armor-skins-and-dyes.md) (`0x140c251f0`): it moves the picture's own colour, it does not paint
the dye's flat `rgb`. The pictures are a lighter red (about 178, 44, 46) than the base the dyes are made for (128, 26, 26),
so **an emblem is brighter than the dye's colour patch**. For the list of backgrounds alone the game adds 0.2 to the brightness
(at most 1.0), so that dark ones can be seen.

Checked against the game's own window in the 2012 screenshot, with Harvest Gold and Lime:

| | Dye patch | Game's picture | Our maths |
|---|---|---|---|
| Harvest Gold | 137, 85, 0 | 190, 121, 1 (emblem 19); 185, 117, 2 (emblem 18) | 194, 122, 0; 188, 117, 0 |
| Lime | 35, 80, 0 | 70, 120, 1 (emblem 50) | 63, 122, 0 |

Web pages that draw guild emblems often fill the masks with the flat patch colour. They are darker than the game.

## Drawing one, step by step

PROVEN (`0x14136d240` starts it, `0x14136c330` waits for the files, `0x14136cee0` adds the emblem). Everything happens
on the processor, in blocks of DXT5.

1. A clear 256 x 256 picture. The background is drawn in it: colour = dye 1 of the picture's colour, alpha = the picture's alpha.
2. The background is turned. Flags: **1** left-right, **2** upside down.
3. The emblem on top. Its colours: `out = mix(out, dye 2 of picture, first mask)`, then
   `out = mix(out, dye 3 of picture, second mask)`, then, only with a fourth file, `out = mix(out, picture, third mask)`.
4. Its alpha, per pixel in steps of 255 (`0x140c22f90`): the emblem's alpha when it is 128 or more; else the alpha below when that is 128 or more;
   else both together, `a + b (255 - a) / 255`.
5. The emblem is turned: **4** left-right, **8** upside down.

There is no quarter turn. The program does not turn the emblem's files: before step 3 it turns the canvas by "background xor emblem"
and after it by "emblem". The result is the same. The web API's flags are `FlipBackgroundHorizontal`,
`FlipBackgroundVertical`, `FlipForegroundHorizontal`, `FlipForegroundVertical`, in the order 1, 2, 4, 8.

The result is a 256 x 256 DXT5 texture with all its mip levels. Drawn emblems are kept by a key of six numbers (background,
three dyes, emblem, flags) and every 5 minutes the unused ones are dropped.

**Alpha means two things.** The shaders that take an emblem use `min(1, 2 x alpha)` as cover, and the upper half
of the range as shine (seen in the pixel shaders of AMAT 31639, 31933 and 2229211). That explains the 128 in step 4. A background's
usual alpha of 110 covers 86% of the cloth. How the guild window itself blends it is OPEN: the tiles in the screenshot fit 0.5 to 0.85.

**Checked with real guilds.** The emblems of 16 guilds from the web API, drawn by the program, against the pictures two public
sites draw of them (emblem.werdes.net all 16, data.gw2.fr 9 of them). All 16 agree in shape, in which side is turned over and in which dye goes
where: cover correlation 0.91 to 0.98 with the first site and 0.85 to 0.99 with the second, and no other turn fits better (one is the
same both ways). The strongly coloured pixels have the same hue on 97% or more of them (first site; emblem 65 in greys has none). Those sites use the flat patch colours and no outlines, so brightness was judged by the game's screenshot
above. All 16 guilds use only the 26 dyes.

## The game's emblem window

PROVEN. A new guild starts with a random background, a random emblem and three random dyes of the 26, no flips
(`0x1404fb7f0`). The preview list has six entries: the flat emblem, and five models.

| Entry | Model | |
|---:|---:|---|
| 1 | - | the picture alone |
| 2 | 65742 | guild shield (4548) |
| 3 | 65766 | guild bow (skins 4542 and 4546) |
| 4 | 65760 | guild staff (4553) |
| 5 | 65778 | guild rifle and speargun (4544, 4543) |
| 6 | 60348 | banner that is carried |

## Where it goes

PROVEN. The program gives the finished picture to a model under the name **`emblem`** (`0x14136c5f0`, `0x14136c910`).
In the model file it is a material texture with the token **`emblemtex`** (850610124884389) and, mostly, **file 0**: the
slot is empty until a guild fills it. It uses its own UV set, the second one on armor and weapons. The shader does
`colour = mix(diffuse, emblem.rgb, min(1, 2 x emblem.a))` before the light. Without a guild or without an emblem the slot gets
a clear 1-colour texture.

All 201,165 models were searched for the token: **185 have it**, in 202 materials. 186 slots are empty; 12 hold file
296597, 4 hold another picture.

| Slot's UV set | Materials |
|---:|---:|
| 1 | 178 |
| 3 | 10 |
| 0 | 11 |
| 2 | 3 |

| What | Which |
|---|---|
| Armor: chest only | Guild Defender Chestpiece (skin 1484), Guild Archmage Robes (794), Guild Watchman Chestguard (795), Ornate Guild Breastplate (6218), Ornate Guild Vestments (6288), Ornate Guild Jerkin (6343). Every race has them; Asura and Charr women use the men's model |
| Back items | Guild Backpack (2342), Savage (2343) and Elegant (2344) Guild Back Banner, Mist Herald Backpack (5654), Shining Blade Backpack (6854), Basic Guild Cape (9051), Decade's Guild (11025), Decade's War (11027), Guild Captain's Cape (13233) |
| Weapons | 8 guild weapons (4542 to 4548, 4553), 16 Guild Cavalier weapons (6748 to 6782), Guild Defender (4812), Tenebrous Shield (6163), Shimmering Shield (6179) |
| Props | carried and hanging banners, WvW wall and standing banners, guild siege weapons, guild hall flags and decorations |

**Once, not as a pattern.** On the weapons, armor and the cape the slot's UVs run far past 0 to 1 (shield 65742: -1.0 to 1.7).
The shader file gives this slot sampler state 0x0A, clamp both ways, while the picture under it repeats (AMATs 31639, 60350, 339282
and 2229211, every pixel shader). So one emblem shows, and its clear edge goes on. Wiki pictures of the guild shield, short bow, rifle
and backpack show the same.

The other guild armor pieces (helm, shoulders, gloves, legs, boots) have no slot.

**Who asks for it.** The character model with all its gear, the mount, the character list and the hero window;
gadgets, which show the emblem of the guild that owns them, so claimed WvW banners, siege weapons and hall decorations (`AvGadget`,
flag on the gadget); items on the ground; effects; cutscenes. In PvP a team without a guild gets a background and dyes picked by a random generator with a
fixed start number, and the emblem of the team itself (`0x141478390`).

## In Castlemist

| Game | Castlemist | |
|---|---|---|
| The two lists and the 26 dyes | read from the archive: **Characters > Guild emblem** | `src/ripper/guild_emblem.cpp` |
| Layers, dyes, alpha, flips | the same rules on whole pixels, without the noise of the DXT5 blocks | same file |
| The slot `emblemtex` | filled in the Guild emblem window, in Shader mode. In Shader mode elsewhere it is clear, as without a guild | `put_emblem_on`, `src/render/game_material.cpp` |
| The same slot in maps and in Game 1:1 | clear, as without a guild, since 2026-12-30 (before it was grey or white, and guild bows were white all over) | `src/render/world_game.cpp`, `src/render/gw2bgfx_view.cpp` |
| Characters in Game 1:1 | one texture for every slot of what is worn, refilled when the emblem changes | `set_character_emblem`, `src/render/gw2bgfx_view.cpp` |
| Characters in the other look modes, and exports | a thin see-through mesh over the piece: the triangles the emblem touches, on the same bones, cloth too. A print leaves it out | `src/ripper/worn_emblem.cpp` |
| A character's own guild | `/v2/characters/<name>/core` has the guild's id, `/v2/guild/<id>` the emblem. Asked only when a skin of the list is worn, without the key; only the numbers are kept | `src/character/guild_emblem.cpp` |

56 skins of players have the slot (all 14,279 were searched on 2026-12-30; the list is in `src/character/guild_emblem.cpp`).
The plain cape 11027 has it too, but all its UVs are in one corner of the picture, so nothing shows. The charr's model of the
Guild Watchman Chestguard (skin 795, model 33632) is the same: every UV of the slot is (-0.78, 0.58). The other 5 chest pieces show it on all races.

### Recipe: an emblem on another model

1. Load the model and find the material textures whose token is `emblemtex`.
2. Give the drawn 256 x 256 picture, with its raw alpha, to that slot in place of file 0. Make mip levels.
3. In Shader mode nothing else is needed: the game's shader mixes it by its own UV set.
4. In the other look modes mix it into the diffuse colour by `min(1, 2 x alpha)` on the slot's UV set.
5. Try it on 65742 (shield), 60348 (banner), 2229228 (cape) and the chest pieces above.

## Ideas for the owner, best first

1. A list "takes a guild emblem" for skins and props. Small: 185 models, found above. Example: skin 13233.
2. Guild banners in maps with your own emblem. Small. Example: model 1212497.
