---
id: gw2-text-pack
type: research
title: "gw2-text-pack"
topics:
  - binary-formats
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
name: gw2-text-pack
description: GW2 text/localization subsystem — how cntc content names/voices resolve through the txtm/txtv/txtV packs
metadata: 
  node_type: memory
  type: reference
  originSessionId: 56a747ce-ba42-4311-a680-fd5e2bdb9c40
  modified: 2026-07-25T15:14:59.925Z
---

GW2 localization is a family of PF packfiles that [[gw2-strs-decrypt]] string tables plug into, and that [[castlemist-app]] cntc content objects point into by textId.

- **txtm** container / chunk `txtm` v0 = `TextPackManifest` `{dword stringsPerFile; array_ptr languages -> TextPackLanguage{ array_ptr filenames -> filename }}`. THE index: a global textId maps to strs file `textId / stringsPerFile` and string slot `textId % stringsPerFile`, per language. `filenames[]` are the fileIds of the strs entries. (1 entry: base 5133.)
- **txtv** container / chunk `txtv` v0 = `TextPackVoices` `{array_ptr voices -> {dword textId; dword voiceId}}`. Maps a spoken textId → its voice audio id (resolves to ASND/ABNK). (1 entry: base 69220.)
- **txtV** container / chunk `vari` v0 = `TextPackVariants` `{array_ptr variants -> {dword textId; array_ptr variantVoiceIds(dword)}}`. Maps a textId → 10 voice ids (5 races x 2 sexes), VERIFIED 2026-12-21: the ids share the txtv voiceId space (max ~493k, disjoint from txtv's voiceIds) and export from ABNK banks; they are not textIds. (1 entry: base 156894.)
- **txtp** / `TextPackPasswords`; **eula** / `PackEulaV0` `{array_ptr Language->{byte Language; wchar_ptr Text}; byte Version}` (URLs to the user agreement, 3 entries).

Relationship: txtm/txtv/txtV are all keyed by the same global **textId** (txtm resolves textId→localized string in a strs file — VERIFIED, e.g. English file 0 = fileId 2440724 yields "Wildflame Caverns"; txtv→voice audio id; txtV→per-race/sex voice ids).

**How cntc points at text (settled 2026-12-29).** Content objects DO hold textIds, as plain numbers in the record: a line at +16 (type 141), a scene's lines and cast names (type 41), VERIFIED 2026-12-21, see "Who says a line" below. No fixup table marks them, so each content type needs its own known offset; the name fields of items and skins are not found. What is wrong is the mechanism assumed before 2026-07-25: `PackContent.stringIndices` (the obvious candidate) is a **`PackContentStringIndexFixup`** — confirmed by the client's own reflection table at `0x142360f20` — and dereferencing it over a live cntc yields values **0..21996, exactly matching the file's own `strings` count of 21997**, i.e. an index into the cntc's INTERNAL codename table (`vl8Av.4gynM`), not a global textId. Reaching the localized names of the other types needs IDA work on the individual content-type C++ structs. See [[castlemist-app]] for what the browser shows instead (codenames). Wire format = self-relative pointers, ptr width from `pfVersion & 4` (v5=64-bit, v1=32-bit); array_ptr = {u32 count, ptr rel}, tightly packed (no alignment padding — e.g. PackEulaLanguageV0 stride = 1+ptr). filename decode = fileId = 0xFF00*hi + lo - 0xFF00FF.

**Root pack (2026-12-15).** FileId `1282830` carries 486 `typeInfos`, 36,743 `namespaces`, and 91,624 shared `fileRefs`. The other 31 cntc packs have empty arrays for these tables. The namespace records contain a stored name code, domain, and parent index. The type records give object-relative field offsets, with `0xFFFFFFFF` for an absent field. The type record's name offset does not establish a link to txtm.

Also: **ABIX** container / chunk `BIDX` v0 = `BankIndexDataV0` (audio bank index, per-language bankFileName filerefs, PF **v1/32-bit**); **CSCN** = cinematic `SceneDataV0..V36`. castlemist parses eula/ABIX/CSCN/txt* into readable text-preview summaries.

## Who says a line, and its sound (2026-12-21, the shell's text pack view)

Measured on the live Gw2.dat (`tests/test_ui_shell_textpack_dat.cpp` prints the counts):

- **Sound.** A voiceId sits in bank `voiceId / 10` of the bank index (ABIX, file 184691), slot `voiceId % 10`. txtv's first column is the textId (max ~1.2 M, the manifest's range); its second is the voiceId (max ~493 k). txtV's ten ids per record are voiceIds too (same range, never one of txtv's): one per race and sex, mostly two distinct ones. A sound needs no text key: most play while their text is still encrypted.
- **Speaker.** cntc type 141 records (24 bytes: textId at +16) follow a type 140 group; a type 67 (creature) or 199 (object) that references the group says its lines. Only a group with exactly one such owner names a speaker. A type 41 scene lists lines (+56, 96 bytes each: cast slot +16, textId +20) and a cast (+72, 72 bytes each: creature reference +16, name textId +24); a cast slot with race 5, sex 2 and no creature is the player. The type 41 layout is inferred from the data, not from the client's reflection tables.
- A group's +72 reference leads to a type 420 object many groups share: a **voice role** (race and sex, no name). Script slots (types 175 and 176) say which lines are the player's and name some other speakers. See [[gw2-voice-speakers]] (2026-12-21) for the proof and the counts.
