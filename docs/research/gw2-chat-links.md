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
description: "Chat link (&[base64]) decode path in Gw2.exe — Base64.cpp substrate + two link systems (classic header-dispatch vs MsgConn message-pack templates); struct for correct/complete ID extraction in castlemist"
metadata: 
  node_type: memory
  type: reference
  originSessionId: d374b61e-e94e-4b75-b1f8-a27cbe322295
---

> **Addresses here are from an older build and no longer resolve (checked 2026-08-16).**
> Current symbols: [[gw2-chatlink-token-hash-map]]. The System 1 analysis below is
> confirmed and extended: the decode side is a flat 17-entry function table
> (`ChatLink_DecoderTable`) indexed **directly by the header byte**, and headers 0x0E,
> 0x0F and 0x10 exist beyond the 0x0D documented here.

A chat link = `[&` + base64(payload) + `]`. The client has two encoding systems.

## Base64 (`Arena\Services\Base64\Base64.cpp`, standard alphabet at 0x14205f6a0)

- Encode: core sub_140D86470 (Base64EncodeSize = 4*ceil(n/3)+1), wrapper sub_140D86950.
- Decode: core sub_140D86300 (UTF-16 input) / sub_140D86190 (byte input), wrappers sub_140D867F0 / sub_140D867D0.
  **DecodeSize = 3*(srcChars/4)**; 4 chars → 3 bytes.

## System 1: classic links

Item/skill/trait/map/recipe/skin/outfit/coin/npc/wvw/achievement: 1 header byte + little-endian ID + fields, as in the wiki.

**Item link (0x02):** `02 [qty:1] [itemId:3 LE] [flags:1] {skin:4}? {upg1:4}? {upg2:4}? {nameKey:8}? {descKey:8}?`. Skin and
upgrade ids are each a **4-byte u32 slot** (3-byte id + a reserved zero byte), NOT 3 bytes (checked against the wiki's Zojja's
Claymore `02 01 AA B6 00 E0 7D 0E 00 00 FF 5F 00 00 27 60 00 00` = item 46762, skin 3709, sigils 24575/24615). flags: 0x80
skin / 0x40 upg1 / 0x20 upg2 / 0x10 nameKey(8B) / 0x08 descKey(8B); absent fields are left out, so walk the flags for the
length.

Others: `hdr + 3-byte LE id + 00`; coin = u32 copper; WvW = obj(3)+00+map(3)+00.

## System 2: modern template links

Build 0x0D, wardrobe/skill-palette sets, travel/wardrobe templates: they reuse the network **message-pack serializer** of
`Gw2\Services\Msg\MsgConn.cpp`, hence their variable length. Encode sub_140FE0B00, decode sub_140FE0C40 (asserts
`def[0].fieldType == MP_MSGID`), driven by per-message descriptor tables (unk_1425FC690/7E0/880, 40-byte field defs). Codecs
for skill/trait *sets*: encoders sub_1417D64D0/6700/6A00, decoders sub_1417D5FC0/61B0/6390 (base64 + MsgConn desc).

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
- **Tools > Download all game names** fetches every nameable object (`cmap::objects()`, ~168k on a 2026-10 dat), at 4
  requests/s, retrying on 429 or a timeout. `/v2/achievements` is slow (~20 s for 200 ids, past WinHTTP's 15 s receive
  timeout), so it goes 50 at a time and last.
- Text in the search box is a **name search**: case-insensitive substring over cached names, mapped through `users_of` to
  base ids and intersected with the index filters.
- CLI: `gw2dat_cli users --file-id N [--names]` (or `--base-id N --dat ...`, `--sample-type T`).

## In castlemist (2026-07-15)

- `chat_link.{h,cpp}` (`gw2chat`, no game code): `decode(text)` →
  `Decoded{ok,header,type,fields[],raw,primary_id,primary_label}` for all 16 headers, with the item flag walk, build template
  (prof/specs/skill-palette/SotO weapon+skill-override arrays), user GUID (API 4-2-2-2-6 byteswap) + name, wardrobe/travel
  u16-slot dump. All wiki examples decode correctly. **Tools → Decode Chat Link…** shows it. Its "Search as base id / file id"
  is only a convenience: chat-link ids are game/API ids, NOT dat ids, and match only by chance.
- `content_map.{h,cpp}` (`gw2cmap`): `build()` parses every cntc into (type, id) → fileIds; `resolve_all` / `resolve`;
  `content_type_for_header(0x02->35,0x0A->66,0x0B->51)`; disk cache `content_map.bin` (magic 'GC2N', varint) next to the exe.
- The cntc browser is master (objects) → child (assets) → detail (preview), fed by `ExtractedEntry.content_objects`: objects
  with at least one asset, sorted by type then id (cntc 6859 → 10398 objects). See [[castlemist-app]].
- baseId → MFT index = baseId-1.
