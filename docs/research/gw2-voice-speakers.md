---
id: gw2-voice-speakers
type: research
title: "GW2 voices: who speaks a line, voice roles (content type 420) and empty variant voices (2026-12-21)"
topics:
  - audio
  - binary-formats
confidence: high
validation: partially-validated
provenance:
  - The live Gw2.dat of 2026-12-21, read with Castlemist's own readers (32 cntc packs, txtv 198300, txtV 198298, bank index 184691, all 37,672 English banks)
  - Readable text only, through the app's string keys; no game text is copied here
  - No external code used
implementation:
  - include/castlemist/ui/shell_textpack.h
  - src/ui/shell_textpack_speakers.cpp
  - src/ui/shell_textpack.cpp
  - tests/test_ui_shell_textpack.cpp
  - tests/test_ui_shell_textpack_dat.cpp
samples: [198300, 198298, 184691, 1282830]
---

# GW2 voices: who speaks a line, voice roles and empty variant voices

Follow-up to [[gw2-text-pack]]. Two questions from the text pack view:

1. What is content type 420, and what names the speaker of a voice?
2. Why do about 13,500 variant (txtV) voices have a sound file with no sound in it?

Counts are from the archive of 2026-12-21. "Proven" means a check that could have failed
and did not; anything else is marked as a guess.

## The chain from a voice id to a speaker

```
voiceId  <- txtv / txtV ->  textId
textId   <- line record (type 141, textId at +16), which follows its line group (type 140)
line group +72 -> voice role (type 420): race +40, sex +44, no name
a script slot pairs with the line:  type 175 = the player,  type 176 = someone else (+72 name textId)
a creature (type 67, name textId at +404) or an object (199) may point at the group
a scene (type 41) lists lines with a cast (see gw2-text-pack)
```

There is no table from a voice id to a speaker. The voice id only finds the sound
(bank `voiceId / 10`, slot `voiceId % 10`). The speaker comes from the text id, through the
content packs. The last digit of a voice id says nothing about race or sex (tested:
8,046 of 81,335 player lines match `2 * race + sex`, which is chance).

**Line records are the voiced lines.** 180,163 distinct text ids sit in a type 141 record;
180,162 of them are in txtv or txtV. No other content field of any type holds voiced text
ids above chance (every type and every offset up to 2,044 was scanned against a chance
baseline).

## Content type 420 is a voice role

- 2,111 objects of 80 bytes: id +20, a race number +40 (0 to 25), a sex number +44
  (0 to 3), a code name. Every other field is 0. It holds no name and no text id.
- Its folder is `Gw2.Common.VoiceRoles`: the folder's stored name code is the hash of that
  name (about 2,500 spellings tried, one 30-bit match). Sub-folders that verify the same
  way: `Desert`, `Jade`, `Magic`, `Sky`, `Raids`.
- Only line groups point at it: all 15,510 groups have one role at +72, and nothing else
  references a role. 1,819 roles are in use; one role serves 1 to 379 groups.
- **Race and sex are proven on well-known characters.** For 341 lines whose script slot
  names a known character, the role's numbers match that character's race and sex every
  time, over six race and sex pairs. 22 more match through creature-owned groups.
  So: 0 asura, 1 charr, 2 human, 3 norn, 4 sylvari; sex 0 male, 1 female.
- Race numbers 5 to 25 and sex numbers 2 and 3 are not named (not proven; the view shows
  only the role's number for them).
- A role is a voice, not a person. Role names were tested against 107,000 readable names
  by hash: no match. So a role cannot be turned into a character name.

## Script slots: types 174, 175, 176

Dialogue scripts live under `Gw2.World.Tyria` and `Gw2.Common.Dialog`. A type 174 is
a script; 175 and 176 are its speaker slots. Each slot points at one line group (+40).

- **Pairing.** The data after a script object holds line entries: a reference to a line
  record, and 24 bytes later a reference to a slot. 159,667 of the 159,695 line
  references in script data have that slot reference. 143,843 text ids get a slot.
- **Type 176 carries the speaker's name** at +72 (a text id). 5,251 of 42,065 have one.
  Proven by the 341 lines above, and by this: 731 of 760 names map to exactly one voice
  role. 216 of the 760 name ids are also a creature's name id (chance: about 12).
- **Type 175 is the player.** Proven by structure: all 51,659 slots use a role with
  a playable race and sex; those 22 roles are used by no type 176 slot and no creature
  (0 shared out of 1,501 and 451 roles); 5,066 of 5,067 runs of ten neighbouring slots
  hold ten different race and sex pairs; 4,999 of them have the same number of lines in
  all ten. 11 readable sentences are said by all ten. Text ids in 175 and 176 slots never
  overlap (74,143 and 69,700, 0 shared).
- Almost nothing in the content packs points at a script or a slot: 237 references from
  two other types (7 and 64). Which creature fills an unnamed type 176 slot is not in the content packs. It may
  be in map data or sent by the server: **not known**.

## Creature names

A creature's name text id is at +404 (22,639 of 23,692 creatures have one; every value is
a valid text id; the readable ones are names, and known characters are found there).
About 16% of them read with the current string keys.

## What the view shows now

| txtv voice table (256,169 lines) | Before | After |
|---|---:|---:|
| Speaker known | 8,344 | 89,864 |
| No name, but the voice role is told | 0 | 90,698 |
| Nothing links the line | 75,607 | 75,607 |

**"Known" is mostly not "named".** The 89,864 known lines, with the string keys of
2026-12-21:

| What the row shows | Lines |
|---|---:|
| The player, with race and sex | 73,828 |
| A name that reads | 1,507 |
| "Name is encrypted", with the voice | 6,489 |
| Only a creature's number (its name is encrypted or missing) | 8,040 |

With no string keys at all, 53 names read. So the real gain in named speakers is
small; the big gain is the player's lines and the voice (race and sex) of the rest.
The view's "Known speakers only" switch lists the rows that show who speaks: the first,
second and fourth rows above (83,375 lines). Nine creature lines left "known" after the
count with keys; the fourth row and this total had 9 taken off, not counted again.

| txtV variant table (35,250 lines) | Before | After |
|---|---:|---:|
| Speaker known | 21,496 | 23,436 |
| No name, but the voice role is told | 0 | 7,738 |
| Nothing links the line | 4,076 | 4,076 |

Rules the code keeps:

- A creature only when it alone owns every group of the line (as before).
- The player only when every slot of the line is a type 175.
- A name only when every slot of the line gives the same name. Two different names
  show "More than one speaker" (48 lines).
- A creature's line whose slots give another name id also shows "More than one
  speaker", unless both names read as the same words (two text ids often hold one
  name). 23 lines: in 5 the two names read and differ (creatures 17214 and 16658); in
  18 a name is encrypted, so they cannot be shown to be the same.
- A name whose text is encrypted is shown as "Name is encrypted (charr male, voice 41)":
  the voice is still told.
- Game markup is taken out of a name (`[s]`, `[pl:"..."]`); `[null]` counts as no name.
- A search for `voice N` matches the role's whole number on every line, the player's
  and named ones too.
- If a content pack fails to read, an unlinked line says "Not known", not "No speaker
  link in the game data", and the view adds a note.

The 75,607 lines that nothing links are in no line record, scene or script of the content
packs. No reason is proven. They are not shown as anyone's.

## Why variant voices have a sound file with no sound

txtV gives a text id ten voice ids. 35,250 distinct voices:

| What the voice id leads to | Voices |
|---|---:|
| A sound that plays | 9,580 |
| An encrypted sound | 5,919 |
| No bank file named for it | 6,217 |
| A bank file that has no sound in its slot | 13,534 |

The reader is not at fault: for all 269,081 sounds of the 37,672 English banks,
the slot is `voiceId % 10` and the bank is `voiceId / 10`.

The 13,534 split by the two shapes a record has:

- **Ten different voices (2,308 records, the player's own lines): 11,742 missing.**
  1,696 of these records have a sound for exactly two of the ten, and the two are always
  neighbours `(2k, 2k+1)`, never halves of different pairs. That is one pair out of five:
  one race, both sexes. These are lines only one race says. The other eight ids were
  given out but never recorded. This accounts for 10,994 of the missing voices. 492
  records have all ten sounds, 77 have none.
  - Which pair is which race is **not known** (the role numbers do not apply: these
    records are in no line group).
- **Two voices repeated five times (6,085 records): 1,792 missing.** The pattern is
  `a b a b ...`, so the two voices follow the player's sex. In 5,034 of these records only
  the first has a sound (the second has an empty slot in 1,760 and no bank file in 3,274).
  *Guess:* the second variant exists for languages whose words change with the player's
  sex, and English recorded one. This cannot be checked here: the bank index names French,
  German and Spanish files for these voices, and none of them is in this archive.

So: not another language's sound (the file is the English bank and its slot is empty), not
a reading error, and mostly not cut content. They are voice ids set aside for race and sex
variants that were never recorded. The 77 ten-voice records with no sound at all could be
cut or unreleased lines: **not known**.

## Not verified

- 20 script names have lines in voices of a different race or sex (for example the
  names with text ids 571774, 578675 and 404259). A name is shown as the slot gives it;
  whether these are one character with two voices, two characters sharing a name, or a
  wrong link is not known.
- Race numbers 5 to 25, sex numbers 2 and 3.
- What decides the speaker of an unnamed type 176 slot.
- The 75,607 unlinked voice lines.
- Male and female order inside a variant pair, and which pair is which race.
- The layout of script data beyond the line and slot pair (found by pattern, not from
  the client's reflection tables).
