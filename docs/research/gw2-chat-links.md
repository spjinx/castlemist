---
id: gw2-chat-links
type: research
title: "gw2-chat-links"
topics:
  - binary-formats
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
name: gw2-chat-links
description: "Chat links (&[base64]): what each of the 17 types holds, read from the game's program, with verdicts; what a build's numbers stand for in Gw2.dat; what Castlemist does with each"
metadata: 
  node_type: memory
  type: reference
  originSessionId: d374b61e-e94e-4b75-b1f8-a27cbe322295
---

> The addresses under "The link types" are of the client of 2026-12-20; those under "Base64" and "Content objects" are of
> older ones (see [[gw2-chatlink-token-hash-map]]). They move with every game update.

A chat link = `[&` + base64(payload) + `]`. The payload's first byte says what it is.

## Base64 (`Arena\Services\Base64\Base64.cpp`, standard alphabet at 0x14205f6a0)

- Encode: core sub_140D86470 (Base64EncodeSize = 4*ceil(n/3)+1), wrapper sub_140D86950.
- Decode: core sub_140D86300 (UTF-16 input) / sub_140D86190 (byte input), wrappers sub_140D867F0 / sub_140D867D0.
  **DecodeSize = 3*(srcChars/4)**; 4 chars → 3 bytes.

## The link types (2026-12-30)

Read from the game's program of 2026-12-20 (as a file, never while it runs) and checked against `Gw2.dat`, the web API and
the Guild Wars 2 Wiki page [Chat link format](https://wiki.guildwars2.com/wiki/Chat_link_format), which is also the source of
the sample links. **PROVEN**: the program's own code, or every object checked. **LIKELY**: fits, not settled. **OPEN**: not known.

The first byte is the place in a table of 17 readers (`0x142616860`, dispatcher `0x141322330`); 0x11 and up is no link.
All numbers are little endian. "Exact" means that one byte more or less makes the link invalid.

| Byte | Reader | Holds | Verdict |
|---|---|---|---|
| 0x00 chat channel | `0x141322af0` | exact 1 byte: the channel, 0x11–0x17, 0x23–0x26, 0x28 or 0x2A. Shows its short name (`[G]`, `[G1]`...`[G6]`, `[M]`, `[P]`, `[T]`) | PROVEN; that 0x26 is the squad and 0x2A a whisper: LIKELY |
| 0x01 coin | `0x141322bf0` | u32 copper; more bytes are allowed | PROVEN |
| 0x02 item | `0x141323290` | below | PROVEN |
| 0x03 text | `0x141323720` | below | PROVEN |
| 0x04 map point | `0x141323960` | exact u32; the point and its map must exist | PROVEN |
| 0x05 PvP game | `0x141323a80` | exact 16 bytes, a GUID that is looked up in the client's list of PvP games | size and lookup PROVEN; one running match: LIKELY |
| 0x06 skill, 0x07 trait, 0x09 recipe, 0x0A skin, 0x0B outfit, 0x0E achievement | `0x141323b70`, `..3d90`, `..2cd0`, `..3c80`, `..3850`, `..2450` | exact u32; the object must exist | PROVEN |
| 0x08 user | `0x141323ea0` | account GUID (16 bytes), then the name in UTF-16, closed by 0; at most 72 letters; letters, digits, space and dot | PROVEN |
| 0x0C WvW objective | `0x141324020` | u32 objective, u32 map; more bytes are allowed | PROVEN |
| 0x0D build | `0x141322560` | below | PROVEN |
| 0x0F wardrobe, 0x10 travel | `0x141323030`, `0x141322de0` | below | PROVEN |

**The number of an id is 4 bytes**, not 3 and a zero: the readers take the whole u32. The wiki's "the last byte is ignored"
is LIKELY wrong for this client: with another last byte it is another id, which does not exist.

**"Currently disabled"** on the wiki (coin, text, user, achievement): no place in the client was found that turns a type away.
So the server does it, LIKELY; OPEN from the program. That some item links only work with the item in the bags is a report
of players, also OPEN.

### Item (0x02)

`02 [quantity:1] [id:3] [flags:1]`, then only what has a flag, in this order: 0x80 skin, 0x40 upgrade 1, 0x20 upgrade 2 (a u32
each), then up to five 8-byte **text keys**: 0x10 the item's name (object +128), 0x08 its description (+132), 0x04 the words
the upgrade adds to the name ("of the Scholar"; the upgrade's own data, pointer +48, at +8), 0x02 and 0x01 the names of
upgrades 1 and 2. A key whose text the item does not have takes no bytes. The game puts them in for texts that are locked.

### Text (0x03)

A coded text in 16-bit units (`0x1410f5cd0`, `0x1410f5ec0`, `0x1410f6350`, `0x1410f7ca0`):

- A number: digits to the base 0x7F00, the highest first, each plus 0x100; the bit 0x8000 says that another digit follows.
- A text: its number, then its key as a second number when the next unit has the bit 0x8000.
- After a text, what fills its places: 0x101–0x106 a number, 0x107–0x10C plain words up to a unit 1, 0x10D–0x112 another
  coded text up to a unit 1.
- 3: plain words up to a unit 1. 2 (or nothing) before the next text. 0 ends the link and must be its last unit.

So the wiki's "3-byte id" is one digit and the closing 0: **the text's number plus 256**. Checked on the wiki's list of
7,639 links against the English texts: 7,312 the same words, 307 different in form as far as looked at, 14 locked now (the four samples on the page among them), 6 empty; without the
256, none. Numbers from 0x7F00 on take two units.

### Build (0x0D)

`0D [profession:1]`, three times `[specialization:1] [picks:1]` (2 bits for each column, the first lowest; 1 top, 2 middle,
3 bottom), ten u16 palette numbers (heal, three utilities, elite; each on land, then under water), 16 bytes of the
profession, then `[n:1]` weapons (u16 each) and `[n:1]` changed weapon skills (u32 each). Links from before June 2023 end
after the 16 bytes. PROVEN limits: 8 weapons, 64 skills (the wiki knows none for the skills). The game refuses the same skill
twice on land or under water.

The 16 bytes: a ranger's pets (two on land, two under water); a revenant's legends in the same order (1 to 8), then six u16,
the utilities of the legends not in use. Unused for the others.

Where `Gw2.dat` has what the numbers stand for (each checked against the web API):

| Number | Object | Where | Checked |
|---|---|---|---|
| palette | type 65 | +48 blocks of 24 bytes (`profession, use, ->entries, count`; use 0 elite, 2 heal, 17 utility; the others are weapon and profession skills), count +56; an entry is 112 bytes: `->skill`, +8 `->condition`, +36 the legend (14 + its number). The last entry without a condition counts | all 661 heal, utility and elite skills of the web API |
| specialization | type 386 | +88 `->` nine traits, three for each column | 81 of 81 |
| pet | type 10 | +72 `->` creature (type 67), its name at +404; +48 its icon (+56: a lit version, seen for two pets); +80 its description; +96 is set for the 67 a ranger can have and empty for the 7 others | 67 of 67 |
| legend | none: 1 Dragon, 2 Assassin, 3 Dwarf, 4 Demon, 5 Renegade, 6 Centaur, 7 Alliance, 8 Entity | the stance's skill | 8 of 8 |
| weapon | type 65, a palette like the skills' | the skill bar of one weapon: +64 is 2, +68 the weapon skin's type number; blocks with use 3 to 7 are the slots 1 to 5 | the 17 numbers of the wiki's list have the weapon of that name; 387 of 387 weapon skills |

What else a build needs (INFERRED from the values, each checked against the web API on the archive of 2026-12-30):

| What | Where | Checked |
|---|---|---|
| a palette entry's place | +20: 0 land, 1 under water, 2 on land in the place of one for both, 3 both | weapon skills |
| its element | +36: 1 fire, 2 water, 3 air, 4 earth, 23 any; +40 a weaver's second one | elementalist weapons |
| its hands | +72 and +76: the weapon type in the main and other hand; 24 any, 25 nothing | dual skills |
| what it needs | +48 `->` the skill before it in a chain, +64 `->` trait, +80 `->` specialization (386) | 387 of 387 |
| profession | type 315: +168 its number in a link, +184 `->` its nine specializations in order (count +192), +136 `->` the skills it can learn (count +144, 24 bytes each) | the web API's heal, utility and elite skills, all but the tool belt's |
| race skills | type 344: +48 `->` list (count +56, 24 bytes each) | 248 |
| specialization | +44 name, +48 description, +56 elite, +104 `->` minor traits (count +112; an elite one has the weapon's training before the three), +136 icon, +144 background | 81 of 81 |
| under water | skill type 64: bit 28 at +56 | 490 of 492 `NoUnderwater` flags |
| a pet's place | its creature's +256: bit 0 water, bit 23 land | 38 land, 5 water, 24 both |

The picture in a specialization's background (1024 x 256) is its lower left 645 x 138; the rest is dark. The Elite Mortar Kit has two
palettes, 4857 and 408: links the game made have 4857, the web API names 408.

171 links that players published (metabattle.com, snowcrows.com, hardstuck.gg) read and come out again byte for byte. 93 of
them end before the lists. The game writes the weapons in any order, elite specializations only in the third line, and for
every revenant the same five numbers: 4572, then 4614, 4651 and 4564 in the player's order, 4554.
Four, all of revenants, name a legend of an elite specialization that is not in the build; whether the game wrote them so is
not known.

### Wardrobe (0x0F) and travel (0x10) templates

Skins as u16 (0: none), four dyes as u16 each (1: Dye Remover, no dye), then one u16: **bit i set, slot i is shown**.

- Wardrobe, 15 slots: aquabreather, back, chest, boots, gloves, helm, leggings, shoulders, outfit, two water weapons, two
  weapon sets. Only back to outfit have dyes.
- **Dye k is dye channel k of the piece** (PROVEN). The reader (`0x14124a460`) copies the four u16 in order. A link the game
  made (found on guildjen.com) has its dyes in the places where the web API's `dye_slots` has a channel, and 1 in the others:
  shoulders 7763 have channels 1 and 3 only, and the link has `1, 1585, 1, 1254`. An outfit's four go on all its pieces.
- That link has the helm's bit set, and the outfit's and the back item's clear: a hidden outfit stays in it with its dyes.
- Travel, 12 slots, each with dyes: glider (type 23), conjured doorway (type 42), then mount skins (type 302): jackal,
  griffon, springer, skimmer, raptor, roller beetle, warclaw, skyscale, skiff, siege turtle.
- The wiki's "terminator 0x0FFF" of a travel link is WRONG: it is the same field, with all twelve shown (PROVEN,
  `0x14124a1f0`). A link with a hidden mount has another number there.
- The wiki has the chest, boots and leggings as "always set". Whether the game lets a link hide them: OPEN.

An older version of this note said that these templates go through the network code (`MsgConn.cpp`). They do not: each has its
own plain reader in the table above.

### WvW objective

Type 82: +64 what it is ("Red Mill"), +96 `->` map (37 of 131 have none), +104 `->` area (type 63, name at +48).

## The page's sections, and Castlemist

| Section of the wiki page | Before | Now |
|---|---|---|
| Headers | there, 0x00 missing | all 17, with what the game refuses |
| Data (the id) | 3 bytes; the 4th was dropped | all 4 bytes |
| Coin | read | read, and made: "12g 50s 3c" |
| Item | skin and upgrades; keys skipped | also the five keys: they open that item's own texts |
| NPC text | wrong: number + 256, one unit | right, long numbers, keys, filled-in parts; shows the words; made by number |
| Map point | there | there |
| PvP game | "format unknown" | a GUID; shown |
| Skill, trait, recipe, skin, outfit | there | there |
| User | read | read; shown for a pasted link, never kept |
| WvW objective | numbers only | place, kind and map by name; made by name |
| Build | numbers only | everything by name with pictures; made and changed line by line |
| Achievement | there | there, with the note that the game no longer shows it |
| Wardrobe template | numbers only | skins and dyes by name, hidden slots; made and changed |
| Travel template | numbers only, 0x0FFF as an end mark | the same as the wardrobe; 0x0FFF read as what it is |
| Notes | missing | in the window, beside each link they are about |

### Keys

A pasted item or text link can hold keys of locked texts. Castlemist tries each on the one text it is for, and only keeps it
in memory until the program ends. It never shows, logs, saves or copies one: the links it writes have none. Any key gives
*some* letters, so what comes out must look the way the game packs a text (`key_opens()` in `strs_keys.cpp`): of 2,500 texts
with their right key 2,493 pass, of 10,000 with a wrong one 39 do. A key that is loaded and opens its text is never replaced.

### A template as a look

`armor/wardrobe_look.h` turns a wardrobe link into what a character wears and back, through the Ripper's Dress up rules
(`armor/dress.h`). `ui/char_wardrobe_link.h` puts it on the body in Character Creation. The tests compare a link with the same
skins and dyes picked by hand on the Ripper's Dress up page: the same pixels in Game 1:1.

- One bit is for both helms, the armor's and the outfit's: the game's wardrobe has one box for them.
- The chest, leggings and boots always show, whatever their bits say. The wiki has their bits as always set.
- OPEN: the wiki says that the gloves' box also hides the gloves of some outfits. Not done.
- The aquabreather, the water weapons and weapon set 2 are kept for the way back, but not shown.

## Content objects (`cntc`): from a chat-link id to files

**The rule in use today** (`include/castlemist/format/content_map.h`, checked against live API names on 2026-10-06):
`contentType` (u32) at **+16**, an internal uid at **+20**, the **API / chat-link id ("dataId") at +40**. Asset slots hold an
index into the shared `fileRefs` table of the root pack. An item's icon IS among its assets: item 76158 / skin 6506
(Astralaria) → icon 1200325, skin model 1200313.

**Pack layout** (from the `CnData.cpp` loader: `sub_1412D6DD0` reads PackContent, `sub_1412D82C0` applies the fixups; checked
on baseIds 6859/28901; 32 packs in total). PF "cntc" → chunk "Main"; base=mainPos+16; 11 arrays
`{u32 count, i64 self-rel ptr}` at base+4+i*12: [0]typeInfos [1]namespaces [2]fileRefs [3]indexEntries [4]localFixups
[5]externalFixups [6]fileIndices [7]stringIndices [8]trackedRefs [9]strings(codenames) [10]content bytes.
**Shard packs leave typeInfos, namespaces and fileRefs empty**; the [DAT root pack](gw2-text-pack.md), fileId `1282830`,
carries these shared tables, including selected object field offsets. **indexEntries = 16 B/elem**: `type`, the object offset
(**+4**, into the content bytes), `namespaceIndex`, `rootIndex`. Primary asset = the `fileIndices` slot at **object+64** (else
the first slot in the object). Local packs are plaintext; some server/manifest packs are CONTENT_FLAG_ENCRYPTED but not
shipped.

**Content types:** the table is in "Names and reverse lookup" below. ITEM=35, OUTFIT=51 and SKIN=66 also come from
`DmLayout.cpp`/`AchSlotsGrid.cpp` asserts (`!=35/51/66`).

### ⚠ What the July 2026 work claimed, and what is wrong with it

In July +20 was taken for the API id ("VERIFIED": Basic Salvage Kit 23040 → an object with that number exists). It is the
internal uid, so the July comparisons with the API looked at **other objects than they meant to**. Kept as history:

- "**The 2D inventory icon is NOT in cntc**": the API icons (item 23040->66765, item 25709->575183, skin 72->61080) were not
  found among the assets of the objects with uid 23040 (only its model 41763) and 72 (+48 tex 66165, +88 MODL 64572,
  variants). **Contradicted** by the Astralaria check above.
- "Item 23040's name textId may be obj **+40** = 101480": +40 is the API id.
- "Skin 72 (API: Reinforced Scale Pauldrons)": 5 of 7 in-range u32 fields were RC4-packed texts; the one readable text
  (+104 = textId 1073108 = "Bestial Tides Tattoo Legs") is shared by the objects 72/1995/11982, so not a name per skin. The
  offset of a skin's name was not found.

Not affected by the mix-up:
- What item assets are, over 3104 items of one pack: ~44% texture/icon, ~41% MODL, ~6% ASND, rest AMSP/AMAT. A skin object
  holds MANY assets: its appearance model, material textures, sounds.
- **Names offline** (2026-07-15): textId → base=(textId/1024)*1024, record=textId%1024; each base has 5 language strs files
  (strs_textbase.csv, fileId->baseTextId). Item-name files are mostly RC4-packed (~90%; base 101376: 89/1024 readable, ~9%
  for item names); skin-name files ~31% readable (base 1106944: 320/1024; first written down as "mostly plaintext"). Most
  other text is plaintext (~87% in a sampled quest file). With the ~774 keys captured then, names were not reliable offline:
  hence the public API for names.

## Names and reverse lookup in the browser (2026-10-06)

| content type | API endpoint | chat-link header |
|---|---|---|
| achievement 0 | `achievements` | 0x0E |
| item 35 | `items` | 0x02 |
| map 45 | `maps` | none |
| outfit 51 | `outfits` | 0x0B |
| skill 64 | `skills` | 0x06 |
| skin 66 | `skins` | 0x0A |
| mount skin 302 | `mounts/skins` | none |

`cmap::content_kind(type)` gives this table. dataId@+40 was checked against live API names for every one of these types:
Astralaria, Snowden Drifts, History Buff, Signet of Midnight, Cook's Outfit, Dark Monarch. Ids the API doesn't know are
hidden/NPC objects.

- `cmap::users_of(fileId)` = every content object with that file as an asset; `cmap::granted_by(type,id)` = the items whose
  `item_links()` unlock an appearance. Both are derived from the map, so they work from the disk cache too.
  `chat::encode_id(header,id)` builds a link (item: quantity 1, no extras).
- The info panel's **"Game content"** section lists the users of the selected file, each with name, chat link and unlocking
  items.
- Names come from the public API (`Gw2Api("").names(endpoint, ids)`, no key and no Authorization header) on a background
  thread, cached in `content_names.tsv` beside the exe; batches of ~600 ids.
- The entries table looks names up by the **API id** (+40), not by its Id column (+20).
- The main list's **Name** column shows the first API-named object that uses the row's files, `(+N)` when there are more, and
  fetches only for drawn rows. Sorting uses cached names only (818k rows in ~0.5 s).
- **Help > Download all game names** fetches every nameable object (`cmap::objects()`, ~168k on a 2026-10 dat), at 4
  requests/s, retrying on 429 or a timeout. `/v2/achievements` is slow (~20 s for 200 ids, past WinHTTP's 15 s receive
  timeout), so it goes 50 at a time and last.
- Text in the search box is a **name search**: case-insensitive substring over cached names, mapped through `users_of` to
  base ids and intersected with the index filters.
- CLI: `gw2dat_cli users --file-id N [--names]` (or `--base-id N --dat ...`, `--sample-type T`).

## In castlemist (2026-07-15)

- `chat_link.{h,cpp}`: `decode()` and the `encode_*()` of every type, numbers only. `chat_link_facts.{h,cpp}` (filled by
  `chat_link_list.cpp`): what palette numbers, specializations, pets and objectives stand for. `chat_link_words.{h,cpp}`: a
  link line by line in words, and one line changed. `chat_link_texts.{h,cpp}`: its texts and keys.
- **Tools → All chat links…** and `gw2dat_cli chat-link` use all of it, **Tools → Decode Chat Link…** the words without the
  archive. Its "Search as base id / file id" is only a convenience: chat-link ids are game/API ids, NOT dat ids, and match
  only by chance.
- `content_map.{h,cpp}` (`gw2cmap`): `build()` parses every cntc into (type, id) → fileIds; `resolve_all` / `resolve`;
  `content_type_for_header(0x02->35,0x0A->66,0x0B->51)`; disk cache `content_map.bin` (magic 'GC2N', varint) next to the exe.
- The cntc browser is master (objects) → child (assets) → detail (preview), fed by `ExtractedEntry.content_objects`: objects
  with at least one asset, sorted by type then id (cntc 6859 → 10398 objects). See [[castlemist-app]].
- baseId → MFT index = baseId-1.
