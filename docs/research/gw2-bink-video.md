---
id: gw2-bink-video
type: research
title: "gw2-bink-video"
topics:
  - audio
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
name: gw2-bink-video
description: "GW2 Bink cinematics (KB2i/KB2j) play in castlemist via the game's own bink2w64.dll + castlemist's own interop declarations; single-keyframe encoding makes seeks expensive"
metadata: 
  node_type: memory
  type: project
  originSessionId: 1594c3c4-8af1-4535-9541-b46a6c7900fb
  modified: 2026-07-26T01:56:03.031Z
---

> Tidied 2026-12-29. Later notes go further: [[gw2-cinematic-tracks]] (all CSCN tracks, v6 to v29),
> [[gw2-scene-video-subtitles]], [[gw2-text-pack]] (voices). Function addresses are from the July 2026 IDA database.

## The files

GW2 cinematics are **Bink 2 in the dat**, magic `KB2i` / `KB2j`: 1920x1080 at 30 fps, 1 audio track, ~100 MB
decompressed each. Samples (base ids move with game patches): 611275 (KB2i, 2674 frames), 745724 (KB2j, 1135),
646122 (KB2j, 2246), 645137 (KB2j, 4689 frames / 156 s).

The Bink header is the standard 44 bytes: magic@0, size-8@4, frames@8, largestFrame@12, w@20, h@24, fpsNum@28,
fpsDen@32, flags@36, tracks@40.

149 binks in the dat in July 2026 (120 KB2i + 23 KB2j + 6 KB2g; 153 on 2026-12-21): 40 have 0 tracks, 105 have 1,
**4 have several**. Cheap way to read them: only the FIRST 64 KB of each entry (`decompress_method0(..., 64)`), byte 40
is the track count; all 149 headers in **1.0 s**. Never bulk-read the entries.

## The runtime

- Decoder: the game's own **`bink2w64.dll` = Bink 2.7p/1.3009 (2019)**, out of Gw2.dat (BINARIES 'MZx', baseId 140117 /
  fileId 1247272). Only this newer runtime decodes the KB2i/KB2j revisions GW2 ships.
- Declarations: first from the Bink **2.7d** SDK (`bink_2_7d.h` + `radtypes_2_7d.h`, 2017). Since 2026-12-04 those are
  gone from the repo; castlemist declares what it calls in `src/media/bink_interop.h` (static_asserts pin
  `sizeof(BINK)`==1744 and each read offset; proven identical to the 2.7d layout before removal, decode output
  byte-identical before/after). The ABI is stable across 2.7, with the one exception below.
- **No .lib is linked**: `video_player.cpp` (`gw2vid`) uses GetProcAddress, so a missing DLL means "no video preview", not
  a load failure. The player looks at `$GW2_BINK_DLL` first, then next to the exe and in `dumps/binaries/`, where the DLL is extracted to
  (`docs/generating-data.md`).
- `BINKFROMMEMORY` opens `ExtractedEntry::decompressed` **in place** (no temp file, no second 100 MB copy), so the player
  MUST be closed before that buffer is replaced (`stop_video()` runs in apply_extracted_entry, on_entry_selected,
  do_open_file and the failed-extract path).
- Sound: XAudio2 through `BinkSetSoundSystem2(BinkOpenXAudio2, 0, 0)`: its selector takes two arguments, so the
  one-argument `BinkSetSoundSystem` must not be used for it (an earlier build did, and it happened to return success).
  Fallbacks: DirectSound/WaveOut through `BinkSetSoundSystem`. Plus `BinkSetSoundTrack(1,&0)` + `BINKSNDTRACK`.
- Speed at 1080p: **~6.1 ms decode + ~2.3 ms BGRA convert per frame**; 90 frames play in exactly 3.00 s. `BinkWait()` is
  the clock, so `pump()` does not block and an 8 ms WM_TIMER drives playback.

**⚠ The one place where the 2.7d header and the 2.7p runtime disagree:** the header declares
`BINKTRACK{U32 Frequency, Bits, Channels, MaxSize}`, the real 2.7p struct is `{Frequency, Channels, bufferSize, 0}`
(dumped words `48000, 2, 154624, 0` for a 48 kHz stereo cinematic). `probe_tracks` therefore reads the words by
**position** and hardcodes bits=16 (Bink 2 always decodes to 16-bit). `BinkGetTrackType` returns `0x7000BB80` (low 16
bits = the 48000 sample rate; high half not identified).

## Seeking is expensive, and BINKGOTOQUICK is wrong here

ArenaNet encodes these with a **single key frame**: `BinkGetKeyFrame(n, BINKGETKEYPREVIOUS)` answers `1` for every n,
`allkeys=0`. An exact seek replays the whole delta chain at **~3.2 ms/frame** (frame 1337 of 2674 = 4.9 s; frame 2344 of
4689 = 7.0 s).

`BINKGOTOQUICK` costs 5 ms but builds on whatever is in the frame buffer. Compared by pixel with a full decode: **47% of
pixels wrong, a visibly different scene**; 30/120 catch-up frames only reached 15%/7.5% wrong, still obvious garbage.
**Rejected: `BinkGoto(f+1, 0)` only.** The one honest saving: a FORWARD seek decodes only the frames in between; a
backward seek restarts at the key frame. `seek_cost_estimate_ms()` drives a wait cursor + status text. The game
(`Video::Update`) and the owner's other player (`archive-viewer`, `video_preview.cpp`) also use `BinkGoto(frame, 0)`.

## The voice is inside the .bik, one track per language (2026-07-26, IDA-proven)

`Video.cpp` `Video::Open` (**sub_140D78170**):
```c
BinkSetMemory(...); BinkSetSoundSystem(BinkOpenDirectSound, 0); BinkSetIO(sub_140D792D0);
U32 tracks[2] = { 0, language + 1 };
BinkSetSoundTrack(2, tracks);
BinkOpen(name, 0x02104400);  // BINKIOPROCESSOR|BINKALPHA|BINKSNDTRACK|BINKNOFRAMEBUFFERS
```
**Track id 0 = shared music/SFX, track id = language+1 = that language's voice.** The 4 multi-track binks: baseIds
**474282** (4 tracks, 1920x816, 49.6 s), **475503** (4), **482695** (5, 98.8 s), **482774** (5, 109 s), with ids
`{0,1,3,4,6}` / `{1,3,4,6}` = common + English(1)/French(3)/German(4)/Chinese(6). Korean(2) and Spanish(5) have no dub.
Movies that "have no voice" are the single-track ones (id 0 only, music/SFX).

Other engine facts: `Video::Update` = sub_140D77720 (loop BinkWait→DoFrameAsyncWait→ShouldSkip).
`BinkSetIO`/`BinkAssetIo.cpp`: the game **streams** the bik out of the dat. GetProcAddress table for the DLL at
0x14254caf0 (names from 0x14254ce02). Cinematic driver =
`Cinematic\Cli\CinCli{Context,Scene,Msg,Lc,LcActions,Utility}.cpp`, states
`STATE_LOADING_BEGIN → _SCENE → _MAP → _ASSETS → STATE_READY → STATE_PLAYING → STATE_FINISHING`.

**Checked and refuted: separate vocal MP3s in or next to the CINP.** CINP 482659's one non-video ref is `fileId 105242` =
an AMSP `ScriptFileDataV33` (294 `HandlerDataV31`, **zero filename refs, 0 clips** from castlemist's AMSP extractor: a pure
event script). CINP 475241's are AMAT (material 42915), ATEU (texture 42954) and the same AMSP. To hear it: open baseId
**482774** or **474282** and switch the track.

**Tried and dropped:** dumping each track to WAV with `BinkOpenTrack`+`BinkGetTrackData` crashed. A track is only
decompressed if selected by `BinkSetSoundTrack` BEFORE `BinkOpen`, and even then it faulted.

**In castlemist:** `BinkSetSoundTrack` only takes effect at BinkOpen, and track ids are only readable from an opened BINK.
So `probe_tracks()` does a throwaway **video-only BinkOpen** first, `open()` opens ALL tracks, and the choice is applied by
**per-track volume** (`BinkSetVolume(bink, trackId, 0 or vol)`): switching is instant, no reopen and no seek. API:
`track_count/track/track_label/set_active_track/active_track` (-1 = mix all). Default = the first VOICE track (mixing all
would play every language at once); a chosen voice keeps id 0 audible, like the game's `{0, language+1}`. The combo shows
only when `track_count()>1`.

## Subtitles come from the CINP that drives the movie

```
CINP (chunk CSCN v36) references the .bik by fileId, and holds
  ResourceData.textResource[] = TextResourceData{ qword name, dword index, dword voiceId, textEntry[] }
      TextEntryData{ wchar_ptr text, byte language }   <- language 0, the authored English source text
  sequence[] -> trackGroup[] -> track[] -> triggerKey[] = TriggerKeyData{ float time, byte flags[4],
                                                              token64 token1, token2, float v[4] }
LINK:  triggerKey.token1 == textResource.name
```
Only the **English** source text is in the CINP; localized subtitles would need `name`→textId→strs.

**The trigger time is NOT when the text appears** (corrected 2026-07-26). A subtitle TrackGroup holds two tracks: the
trigger track (type 40), whose keys **LOAD** a line, and a **flagKey track (type 0), a 0/1 step curve that says when a line
is VISIBLE**: `FlagKeyData{float time; float value}`, stride 8, `TrackData.flagKey` @ `8+AP`. Each 0→1 edge starts a cue,
the next 1→0 edge ends it, and the text is the last trigger loaded at or before the start.
In CINP 482659 the triggers are at 0.08/7.33/15.49/29.63/37.18/47.64/84.27 s, the 15 flagKeys give the real cues:
`5.70-7.10, 11.80-15.20, 26.80-29.40, 30.60-35.60, 37.80-41.70, 47.70-51.30, 84.30-86.59` (7 pairs for 7 lines).

**Cues belong to a SEQUENCE**, and each sequence plays its own movie (482659: seq0→930214, seq1→930215, seq2→930216,
seq3→930217), hence `SubtitleLine.sequence` + `ExtractedEntry::cinp_video_seq`.

**Two corrections from the whole archive (2026-12-21).** 153 Bink videos: 13 that no CINP names, 69 whose scene shows no
line while they play, 71 with readable lines (422). All of those lines have their English text inside the CINP, so none
needs a string key.
1. The visibility flag is often switched on once and never off; the old 6 s cap then cut long lines and tied later lines
   to it. Now each loaded line shows until the next one, or for `max(6, 2 + chars/10)` seconds. That hold is Castlemist's
   choice (UNPROVEN); the authored windows run at 9 to 24 characters a second.
2. A movie need not start at 0 in its sequence: CINP 576218 (136 s) plays one clip a shot, each switched on by its own
   group's flag. Lines are timed from the movie's first frame and cut to its window.

Code: `src/extract/movie_subtitles.cpp`; count: `dat_movie_subtitles`.

Verified: bink fileId **930214** (base 482774 then) ← CINP **482659**, 7 lines, "((Caithe: The dragon is rising.))" …
"((Braham: We take the fight to Mordremoth!))" (the Heart of Thorns trailer); bink 475503 ← CINP 475241, 2 lines (triggers
but no flag track).

**Finding the CINP of a movie:** turn the fileId into its `{u16 lo,u16 hi}` fileref
(`fileId = 0xFF00*hi+lo-0xFF00FF`) and byte-search each decompressed CINP: **all 1446 packs in ~1.6 s**.

Struct strides (checked against a real pack; AP = array_ptr size): TextResourceData 16+AP, TextEntryData ptr+1,
SequenceData 24+3·ptr+8+AP (trackGroup @24+3·ptr+8), TrackGroupData 12+2·AP+1 (track @12+AP), TrackData 8+3·AP+1
(triggerKey @8+2·AP), TriggerKeyData 40, PropertyData 8+ptr+1.

## CSCN has versions; assuming v36 misreads a third of the dat (2026-07-26)

Over all 1446 CINP packs: **v36=919, v33=450, v31=35, v35=8, v30=2, and 32 older than v30** (v6..v29). What differs:
- `ResourceData` **v30-33** = `{dword crc; array_ptr ambientLight, fileNameRef, script, textResource}`; **v34+** drops
  `crc` and appends `speciesResource`. So textResource sits **4 bytes later in v30-33**; read with the v36 offset the total
  came out as 3,696,942,280, the right one is **2474**, of which **2265 carry inline text**.
- `TriggerKeyData` **v30-31** = `{qword name; array_ptr triggerMarker}`, a different record; the 40-byte one is **v32+**.
- `PropertyData` **v30-31** = `{qword name; qword tokenValue; float floatValue}` (20 B, **no filename**), so packs before
  v32 expose no file refs; v32+ = `{qword value; filename pathVal; byte type}`.
- `SequenceData` / `TrackGroupData` / `TrackData` / `TextResourceData` / `TextEntryData` / `FlagKeyData` are **identical
  v30..v36**.

v6 to v29 are read since 2026-12-21, see [[gw2-cinematic-tracks]]. Of 1446 packs: 927 have file refs, **381 have inline
dialogue**, 286 have neither, 32 are pre-v30. Verified: v33 pack **352651** → 13 timed lines of the Ascalonian Catacombs
intro; v36 **61863** → 33 lines of the human personal story across 3 sequences.

## The sound-event chain, as far as it was reversed (2026-07-26)

CINP 482659 has THREE non-empty triggerKey tracks: the 7 subtitle triggers (`token2 = 94111933085730` on all 7, presumably
"show text") and **two single triggers with `token2 = 0`** (`token1` = 18884571869363 and 5484228915).
**5484228915 is exactly a `HandlerDataV31.name` in the AMSP the CINP references (105242 / base 794764)**, so CSCN trigger →
AMSP handler. Each of its 294 handlers has a 21-byte `byteCode`:
`03 01 <float32> | 04 02 <token64> | 12 0E 00 00 00` (e.g. `03 01 00 00 80 40  04 02 33 B1 E2 46 01 00 00 00  12 0E 00 00 00`
= float 4.0 + token 5484228915). The `04 02` operand is **usually the handler's OWN name token**, so it reads as "play
sound <id>".

**Where that sound id resolves is still unknown.** `ScriptFileDataV33` has a `metaSound` array (→ `MetaSoundDataV31` →
ASND fileIds, which `build_amsp_audio` handles), but this AMSP's metaSound/scriptRef/triggerKey counts are all **0**. The
token occurs 37 times in all 20,682 AMSP packs (33 MB on disk, scan **9 s**), never as a MetaSound definition (the biggest
hit, base 790199, is a MusicPlaylist bank). Open lead: the sound VM (`04 02`). Checked and empty:
`ResourceData.fileNameRef[]` (count 0), `ambientLightResource`, `speciesResource`.

## In-world dialogue is a separate system (2026-07-26)

```
txtv (ONE per dat, baseId 69220) = TextPackVoices
  voices[] = TextPackVoice{ dword textId, dword voiceId }   <- 252,590 mappings, voiceId range 8..488842
                                 |  voiceId  (NOT a fileId -- verified, they resolve to unrelated textures)
                                 v
ABIX (45 in dat, chunk BIDX) = BankIndexDataV0
  bankLanguage[]  <- ONE SLOT PER LANGUAGE (6 in baseId 119671; some slots empty)
    bankFileName[] = BankFileNameDataV0{ filename } -> ABNK bank files
                                 v
ABNK (37,610 in dat, chunk BKCK) = BankFileDataV0
  asndFile[] = AsndFileDataV*{ dword voiceId, flags, ..., length, offset, audioData }  <- match on voiceId
```
The language switch is the **ABIX bankLanguage index**, not the text map (one txtv for all languages).
`AudioSettingsDataV1-3.voiceBankFileName` / `V4+.bankIndexFileName`+`bankScriptFileName` name the index. Bank and slot
arithmetic is in [[gw2-text-pack]].

⚠ Two claims in this note disagreed: this diagram once started at the CINP's `TextEntryDataV36.text`, "(null) in shipped
files", with `name`/textId leading to txtv. The counts above (2265 of 2474 with inline text) show the text is not null in
general. Not done in July: one cinematic line resolved end to end (name→textId→voiceId→bank→clip), and the language order
of the ABIX slots.

## In castlemist

- `PreviewKind::Video`: detection is the FIRST check in `decompress_raw_entry` (clear magic, and it keeps a 100 MB entry
  away from the other sniffers). Frames go through `begin_video(w,h)` / `update_video(bgra,pitch)`, a **DYNAMIC**
  `DXGI_FORMAT_B8G8R8A8_UNORM` texture mapped per frame. Video sets `set_alpha_aware(false)` (copied as `BINKSURFACE32BGRx`
  with alpha 255, or `32BGRA` when the header's `BINKALPHA` bit is set). No runtime: text with the header details + reason.
- `PreviewKind::Cinematic`: opening a CINP shows its player directly. `collect_cscn_filerefs` walks
  sequence→trackGroup→**prop** for each `pathVal`; `peek_is_bink_fileid` (first 64 KB of the entry, 64 bytes decompressed)
  sorts them into `cinp_video_ids` / `cinp_other_ids`. `AppState::cinp_video_bytes` must outlive gw2vid. A **Movie** combo
  switches movies. Verified: CINP **482659** → 4 movies + 1 asset + 7 lines, opens the 5-track 1920x816 movie; CINP
  **475241** → 1 movie + 3 assets + 2 lines.
- Every CINP with a CSCN chunk previews. Without a movie the text surface shows `cinematic_info_text` (version, counts,
  cues, and that an in-engine cinematic has nothing to play). Trap: CSCN is the CHUNK, the container is `CINP`, so a test
  for a "CSCN" pack never fires.
- For a plain video, `find_video_subtitles(dat_path, cinpBaseIds, videoFileId, out)` needs the **index DB** for the CINP
  list (no index, no subtitles) and runs the ~1.6 s scan when **Subs** is first switched on; from a CINP, Subs is on by
  default. The line is a STATIC **child of `hwnd_preview`** (`WS_CLIPCHILDREN|WS_CLIPSIBLINGS`), so the DXGI DISCARD present
  is clipped around it.
- Headless: **`GW2_VIDEOTEST=<baseId,...>`** → `videotest.txt` + a BMP per entry; it opens `gw2_index.db` itself. Verified:
  30 fps playback, exact seek, clean frames, 4/5-track enumeration, both subtitle sets.
