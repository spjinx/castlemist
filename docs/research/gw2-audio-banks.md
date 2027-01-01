---
id: gw2-audio-banks
type: research
title: "GW2 ABNK voice banks and ASND sounds, read by struct (EXT1 row 3, 2026-12-16)"
topics:
  - audio
confidence: high
validation: partially-validated
provenance:
  - Castlemist's struct template (dumps/packfile/gw2_packfile.json): BankFileDataV0..V2, AsndFileDataV0..V2, WaveformDataV0..V2, TextPackVoices
  - gw2dat_cli audio-bank-census on the dat of archive revision cmrev1:823655:1129291:a9b50cc6... (index gw2_index.db.pre-2026-12-16)
  - EXT1 external-browser assessment, row 3 (facts only; no external code used)
implementation:
  - include/castlemist/native/gw2_audio.hpp
  - src/extract/audio_bank.cpp
samples: [157762, 168037, 994585, 165238, 1947645]
---

# GW2 ABNK voice banks and ASND sounds, read by struct (EXT1 row 3, 2026-12-16)

Until this change Castlemist split an ABNK bank by scanning for runs of MP3 frames, and took an
ASND's audio from its first frame (or `OggS`) to the end of the entry. Both are now read by struct
from Castlemist's own template. The old scan stays as the fallback for raw `asnd` blobs and for
packfiles the walk cannot read; the census below found none of the latter.

## Layout

| file | chunk | template root | what matters |
|---|---|---|---|
| ABNK (PF v5, 489 of them PF v1) | `BKCK` v2 (v0/v1 also read) | `BankFileDataV2` | 4 reserved dwords, `asndFile[]` of `AsndFileDataV2`, `reservedData*` |
| — slot | | `AsndFileDataV2` | `voiceId, flags, 4 reserved, length (s), offset (s), 4 bytes, audioData[]` (V0/V1: 2 reserved, no 4 bytes) |
| — `audioData` | `ASND` v2 | a whole nested PF ASND | read as WaveformData below |
| ASND | `ASND` v2 (v0/v1 also read) | `WaveformDataV2` | `length, offset, reservedData*, 2 reserved, crc, numSamples, loopStart, loopEnd, flags, format, 3 reserved, numChannels, 3 reserved, audioData[], otherData[]` |

- A bank has one slot per voiceId of a ten-voice group: every bank in the census holds 10 slots, and
  every filled slot has `voiceId % 10 == slot` and shares `voiceId / 10` with its bank mates. That is
  the ABIX (`BankIndexData`) rule `bank = names[voiceId / 10]` the CLI's `voice-export` already used.
- An empty slot has voiceId 0 and an empty `audioData`.
- `audioData` of the ASND is the clip, exactly. `otherData` follows it in 14,586 playable and 8,178
  encrypted bank slots, and in every one of those 22,764 it is a nested **PF v1 `MODL`** packfile, not
  audio (census counter on the first 12 bytes). The old scan never told the two apart.
- `length` is seconds. `offset` is non-zero in 22,745 filled bank slots. On every playable one of
  them (14,569), the decoded duration equals `length - offset`, not `length`.
  `numSamples / length` is 48000 on the sampled entries: samples at the engine rate, not the MP3's.
- `format` is 1 on every bank slot, playable or encrypted, so it does not give the codec. The codec is
  taken from the bytes.
- The bank slot's `flags` is 0 except on 482 playable slots (0x1), all with `offset == 0`. Its meaning
  is unknown. It is 0 on every encrypted slot, and `format` is 1 on both kinds; no field was found that
  marks encryption. The ASND-level `flags` was not tabulated (0 on the handful of entries probed).

## Encrypted audio

A nested ASND that parses cleanly but whose `audioData` holds no supported audio stream and whose
bytes look random is called **encrypted** (more exactly, likely encrypted: that is what ciphertext
looks like, and nothing here shows where a key would come from). The census found:

- 165,880 such slots, entropy 7.74–8.0 bits per byte (mean 7.99); playable MP3 spans go as low as 2.6;
- 20,562 banks in which every filled slot is encrypted;
- 33 encrypted spans that *start* with a valid MP3 frame header by chance. A lone header is therefore
  not enough: `audioCodecOf` wants three chained frames (or a chain reaching the end of a tiny clip),
  else those 33 would have become garbage clips. 1,953 encrypted spans hold a header somewhere in
  their first 64 bytes.

The old scan cut no clip out of an encrypted span (it needs three chained frames too); it just showed
nothing, so an all-encrypted bank fell through to the hex view. Now each encrypted voice is listed
with its voiceId and marked "likely encrypted".

### How a span is classified (reviews R46, R46b and R46c, 2026-12-17)

`classifyAudio` decides, in this order:

- **audio**: after any leading zero bytes (skipped, not part of the clip), a *whole* supported file
  from the first byte to the span end. A header alone is not enough (review R46b M5a: a bare Ogg
  BOS page, a WAV that stops after `fmt `, a FLAC with only STREAMINFO and a cut MP3 were all
  "playable" at a956e3e).
  - MPEG audio: after an ID3v2 tag if there is one, frames of one version, layer and sample rate
    chained to the span end, or to whole trailing tags: an ID3v1 tag (the last 128 bytes), a whole APE
    tag (its footer's size reaching back exactly to the last frame, an optional matching header, and
    as many well-formed items as it declares, filling it), or both. A bare `APETAGEX` marker is not a
    tag (review R46c M5a). A chain of three frames or more that stops short is unsupported ("MP3
    frames that stop before the end of the data"). The first frame's layer names the codec: MP3
    (Layer III), MP2 or MP1 (review R46c); all three play.
  - Ogg Vorbis: the whole page chain. Every page's CRC, consecutive sequence numbers, one serial, a BOS
    page holding the identification header alone, a comment header whose vendor string and every
    declared comment fit and are followed by the framing bit, a setup header holding a codebook sync
    (`BCV`), the first codebook's dimensions and entries and at least one byte after them, and ending
    in a nonzero byte (the framing bit), at least one audio packet, and an EOS page that ends exactly at
    the span end. The codebooks are not decoded (review R46c M5a: a comment header declaring an absent
    comment, without its framing byte, and a setup that was only its signature used to pass; R46d: so
    did a setup ending at the codebook sync).
  - WAV: a RIFF size equal to the span less 8, chunks that fit, a valid `fmt ` and then a non-empty
    `data` chunk. For uncompressed samples (PCM, float, extensible) the block align is one sample per
    channel and the data holds whole blocks (review R46c M5a: one byte of 16-bit PCM used to pass).
  - FLAC: a valid STREAMINFO, metadata blocks up to the last one, then whole frames back to back to
    the span end. Each frame is parsed to the bit as encoded: a valid header (no reserved codes,
    matching CRC-8), one subframe per channel (CONSTANT, VERBATIM, FIXED or LPC; wasted bits; the side
    channel's extra bit; Rice, Rice2 and escaped partitions), zero bits to the byte boundary, then the
    CRC-16 of the frame in the next two bytes. Samples are skipped, not reconstructed. When STREAMINFO's
    total sample count is not 0 (unknown), the frames' block sizes add up to it (review R46c M5a:
    metadata plus six frame-header bytes, or a file cut eight bytes short, used to pass; R46d: the end
    was where the running CRC first came out zero, so a valid last frame whose CRC ends in `00` was
    refused and the same file one byte short accepted, and a file cut after a whole frame passed).
    Checked against 17 FFmpeg encodings (LPC levels 0–12, mid/left/right side, 24-bit, 96 kHz,
    six channels, silence, noise, odd block sizes): all whole, every frame-aligned and byte cut refused.
- **unsupported**: an empty or all-zero span, or one that opens with an `ID3`, `OggS`, `RIFF` or `fLaC`
  signature that does not validate as above. The status says why.
- **likely encrypted**: no valid stream, at least 512 bytes, and at least 7.7 bits per byte over the
  first 64 KiB. The census's non-audio slots are 840–551,160 bytes at 7.742 or more, so all 165,880 keep
  the label; random bytes average about 7.64 at 512 bytes, so a short span errs toward unsupported.
  The label stays "likely": nothing here shows a key.
- **unsupported** otherwise: "no supported audio stream", or "(too short to judge)" below 512 bytes.

Review R46b M5b rejected the R46 rule (within 0.3 bits per byte of what random bytes of that length
give, from 32 bytes up), because 32 bytes of anything varied enough got called encrypted. A length
floor with a fixed cutoff is the rule that review called feasible, checked on the census above.

Only **MPEG audio (MP1, MP2, MP3) and Ogg Vorbis play**: the player is dr_mp3 (all three layers) and
stb_vorbis; `kPlayerCodecs` holds these names for the status and the browser's text (review R46d: both
still said MP3 and Ogg Vorbis). A whole WAV or FLAC is listed "export only" (`exportOnlyStatus`;
`AudioClipCPU::exportable()` but not `playable()`), and `voice-export` writes it. When the player
cannot decode a whole MPEG or Vorbis stream, the browser says
"decode failed", and `voice-export` reports `"decode": "failed"`; its `"playable"` field is the
browser's test. Unsupported and encrypted spans are neither played nor exported.

### Damaged banks (review R46)

`walkBank` fails only when the slot table itself cannot be read; the whole entry then falls back to
the frame scan, and `voice-export` says the bank's table could not be read (not that the voice is
missing). The same holds for an ASND whose struct does not read. The scan only proposes candidates:
`recoverClips` cuts an Ogg at its end-of-stream page and a RIFF at its declared size, and keeps a
candidate only when it is a whole file by the rules above (review R46c M5a: an ASND or ABNK cut ten
bytes short made the scan return the voice less its last ten bytes, which played and exported; so did
a loose Ogg with one damaged bit, a bare 35-byte Ogg page and a 36-byte fmt-only WAV). The browser
lists such an entry as one "unreadable: <why>" row. `extractByFrameScan` itself is unchanged, and the
census compares it with what the fallback keeps. Once the table reads, every failure is local to its slot, which is listed with its reason:
an `audioData` pointer outside the `BKCK` chunk, an `audioData` that overlaps an earlier slot's
(slots own disjoint bytes, so a bank's clips together never exceed its size), or a nested packfile
that does not read. Bytes that are not a packfile are read as audio only if a whole stream starts at
their first byte; nothing inside a slot is scanned. Every struct must fit in its chunk and every array
in its chunk; relative pointers are checked against the room on their side before they are applied.
The browser and `voice-export` both read the slots from `walkBank` (voice-export through
`findVoice`) and word the reasons the same way (`bankEntryStatus`).

## Census (2026-12-16; re-run 2026-12-17)

Re-run on 2026-12-17 with the whole-file checks above (release build at 09f7384's classifier,
`--asnd 1`, on a copy of the current index): every count below is unchanged. All 103,201 bank spans
and all 83,751 standalone sounds still classify as audio (79,606 MP3 and 4,145 Ogg; each Ogg is an
exact page chain ending on an EOS page). No span is unsupported and none falls back to the frame scan.
165,880 slots are likely encrypted. The two MP3 decode failures below remain, and the browser now
labels them "decode failed".

`gw2dat_cli audio-bank-census --dat Gw2.dat --index <copy of gw2_index.db.pre-2026-12-16> --asnd 1`
(release build; the bank counters added later re-run without `--asnd`). Every bank and ASND the index lists; every playable span decoded with the app's own
`snd::probe` (dr_mp3 / stb_vorbis).

### ABNK

| | count |
|---|---|
| banks (all `BKCK` v2; 37,183 with 64-bit pointers, 489 with 32-bit) | 37,672 |
| walked by struct / fell back to the frame scan / unreadable slots | 37,672 / 0 / 0 |
| slots | 376,720 |
| — empty | 107,639 |
| — MP3 | 103,201 |
| — Ogg | 0 |
| — encrypted | 165,880 |
| banks with no filled slot / every filled slot encrypted | 1,277 / 20,562 |
| filled slots whose voiceId is in txtv | 249,966 of 269,081 |

Proofs on the 103,201 playable spans:

- each lies inside its slot's data; in every bank the filled slots' data comes in slot order and
  no two overlap;
- each is an exact MP3 frame chain: it starts at the span start and its last frame ends at the span end
  (103,201 of 103,201);
- each decodes (103,201 of 103,201), to `length` or `length - offset` within 0.35 ms (mean 0.0002 ms);
- each, fed back to `extract()` as the player does, comes back as one whole clip (103,201).

Clip counts, old frame scan against struct walk: **103,202 old, 103,201 new.** 37,671 banks give the
same number of clips. In 81 banks the boundaries changed (84 spans):

- **One bank lost a fake clip.** fileId 165238: the old scan made a 716-byte "clip" at bank offset
  420,616. Slot 5 (voiceId 125085) has its audio at 371,560–415,336 and its `otherData` (a PF v1 MODL)
  at 415,336–434,400; the fake clip lies inside that MODL.
- **84 spans in the other 80 banks got their start back.** For all 84 the old clip ended where the
  struct span ends but started 384–2,472 bytes later. The cause, read from the old code: it resumed
  after a failed run where that run broke, not at the next byte. A frame-like header in the ASND
  header bytes could therefore jump it past the real first frame. That is consistent with the
  data, but each case was not traced. The struct span starts at the first frame, and the chain proof above shows it is a frame.
  Examples (bank fileId: voiceId, struct start+bytes → old start+bytes):
  - 157779: 3572, 17,568+7,728 → 18,696+6,600
  - 158687: 12892, 73,752+15,912 → 74,136+15,528
  - 160391: 32712, 28,344+5,712 → 28,824+5,232
  - 161846: 61824, 76,000+20,112 → 78,352+17,760

### ASND (standalone)

| | count |
|---|---|
| ASND (all `ASND` v2) | 83,751 |
| MP3 / Ogg / encrypted | 79,606 / 4,145 / 0 |
| exact MP3 frame chain / exact Ogg page chain ending on an end-of-stream page | 79,606 / 4,145 |
| decode | 79,604 MP3 and 4,145 Ogg; 2 MP3 fail (below) |
| re-extracted whole | 83,751 |
| old first clip identical | 79,538 |
| old clip ran past `audioData` (Ogg: `OggS` to the end of the entry, 16–23 bytes too long in the examples) | 4,142 |
| old clip started later (the dropped-start case above; MP3) | 68 |
| old scan found nothing (Ogg) | 3 |

Ogg exists only in standalone ASNDs in this dat, not inside banks. The bank path reads it all the
same (synthetic tests).

- **Three Ogg sounds the old scan missed entirely:** fileIds 1789397/1829738 (118.3 s), 1789409
  (124.0 s) and 1947645 (14.0 s). A frame-like header in the struct bytes ahead of `OggS` sent the old
  scan down its MP3 branch, which found no run. Read by struct, each is a whole Ogg that decodes
  (1947645 is a test fixture).
- **The two decode failures** are fileIds 10693 and 498180: MP3 clips of 792 bytes, three frames,
  stored as 0.028 s and 0.023 s. Both are exact frame chains, and the old scan cut them identically.
  dr_mp3 yields no samples from them, which is plausibly encoder delay longer than the clip
  (unproven). Nothing here changed for them.

## voiceId → text

`txtv` (`TextPackVoices {textId, voiceId}[]`, one file) is one-to-one in this dat: 256,169 textIds,
256,169 distinct voiceIds. So the reverse map is exact. `voice_text_id` builds it from the txtv the
open index names, and each bank clip carries `text_id`. The map is cached together with what it was
built from: the dat file's path, size and write time, the index connection
(`db::connection_state()`: a serial for each open, the path, the archive revision, the generation id
and the bound dat), and the file behind it (`db::change_token()`: in one statement, whether the open
file still holds the generation `open()` saw, and SQLite's `PRAGMA data_version`, which changes on
every commit by another connection). Any change rebuilds it, so closing the index unlinks the voices, a
patched dat at the same path is read again (review R46 M4), an index rebuilt at the same path is a new
connection (review R46b M4), and a working index rewritten in place while open is seen at the next
lookup (review R46c M4: another connection committing generation B left the map answering for A). The
txtv bases are queried on that connection only (`query_base_ids_on`); if it has changed by then, the
build is stale. The query reports completion apart from its rows: it must reach `SQLITE_DONE`, and a
base_id that does not fit 32 bits is skipped, not narrowed. The build asks for one more txtv than it
reads (16) to see an exceeded cap. The key is sampled again after the build, and a build is cached
only when it is complete and the key has not moved: a stale or incomplete query, too many txtv
entries, a base outside the archive, a read failure or a txtv that does not read makes the build used
once and not kept; what it read is sorted first, so its lookups still answer (review R46c M4). The txtv rows are read by `txtv::read` (format layer), the one checked reader the voice
links, the txtv preview and `gw2dat_cli` share (review R46b M7). With the textbase (and, for packed
records, captured RC4 keys) loaded, `build_bank_audio` resolves the spoken line as the strs and txtv
previews do; the archive is loaded at most once per bank preview, for the map or the text. Each line
is resolved from one snapshot of the string-key tables, taken once per bank, per text-pack summary
and per `text-lines` run, and keys and textbase are published together (`load_keys_and_textbase`), so
a reload cannot give a line the strs file of one load and the base of another (review R46b M6). The
audio pane shows voiceId, textId and line.

Limits:

- Without an open index of the current dat the link is skipped (`text_id` 0).
- A bank preview that resolves text still loads the archive's tables once (as the strs and txtv
  previews do); only the voice map is kept between previews, so a repeated preview loads them again
  (review R46b L1, left as is: keeping an archive open between previews needs its own invalidation).
  Not benchmarked.
- 19,115 filled bank voiceIds are not in txtv. They may be ambient voice lines with no text.
- The text is only as resolvable as the strs record: packed records need keys the client captured.
- The UI half is unverified by eye: nothing here launched castlemist.exe.

## AMSP volume and pitch: what the numbers look like (2026-12-19)

**Settled 2026-12-29:** volume is a straight factor and pitch a rate, read in the game program
([gw2-proofs-sound.md](gw2-proofs-sound.md) chapter 1). What follows is the count that pointed there.

The script viewer applies a sound's `volume` and `pitch` (MetaSoundData DynamicParamData: type 0 a
value, 1 random between two, 2 an envelope) when it plays one. Nothing in the template or in these
notes gives their units, so the viewer reads volume as a linear gain and pitch as a playback-rate
ratio. A census of every AMSP in the archive of 2026-12-16 (21,201 scripts that
read, 133,494 sounds; a throwaway test over `read_sound_script`, not kept) supports that reading
without proving it:

- Volume runs 0 to 10; type 1 (random) 104,993, type 0 23,844, type 2 4,657. The common bounds are
  1.00, 0.71, 0.63, 0.56, 0.50, 0.45, 0.40, 0.35, 0.32, 0.25 (e.g. 0.71 to 1.00 on 16,968 sounds):
  linear amplitudes of whole decibel steps (-3 dB is 0.708, -6 dB 0.501), so a gain picked in dB
  and stored linear.
- Pitch runs 0 to 2; type 1 106,465, type 0 19,563, type 2 7,466. It centres on 1 (0.95 to 1.05 on
  40,621 sounds, a fixed 1.00 on 13,193), with bounds near musical ratios (1.12 and 0.89 for two
  semitones, 1.50, 0.75): a rate ratio, 1 the file's own. A ratio does not tell whether the engine
  changes speed with pitch; the viewer resamples, so both change, as a rate does.
- Every file entry's own `volume` (FileNameData) is 1.00 (570,627 entries); the script's own
  `volume` is 1.00 on 20,314 scripts. The viewer multiplies both in; the
  engine does so with the script's.

The viewer's defaults: a fixed value starts the slider there; a random range or an envelope starts
it in the middle of its range (an envelope's input is not decoded). A pitch of 0 or less starts at
x1 and says it is not a rate.

## Not established

- What the bank slot's `flags` bit 0x1 means.
- What the `otherData` MODL holds. Lip-sync or face animation is a guess, unproven.
- Whether the encrypted slots are all the server-keyed voice lines the external README describes.
  Only that their bytes are high-entropy and carry no audio stream is shown.
- Whether any shipped bank legitimately shares bytes between slots. None does in this dat (census:
  no overlapping slots), and the walk now refuses a slot that overlaps an earlier one.
- The units of an AMSP sound's volume and pitch, and whether pitch changes the speed too (see above).
