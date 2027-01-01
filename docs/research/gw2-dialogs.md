---
id: gw2-dialogs
type: research
title: Spoken dialogs in the content packs, and why the talk window is not there
topics:
  - archive-structures
  - binary-formats
confidence: high
validation: validated
provenance:
  - Retail Gw2.dat, all 32 cntc packs and the English text files (2026-12-30)
  - Gw2-64.exe, read as a file, never run (2026-12-30)
implementation:
  - src/format/talks.cpp
  - src/ui/shell_talks.cpp
samples:
  - fileId:1282830
---

# Dialogs

The game has two things a player would call a dialog. Only one is in the files.

- **Spoken dialog**: what people say aloud in the world, one line after the other. Content type 174,
  29,529 objects. Game lists > Dialogs shows them; `gw2dat_cli dialogs` prints them.
- **The talk window**: the text and the answers you click when you talk to someone. The server sends
  it. It was not found in the packs.

## The talk window: from the server

PROVEN from the client (source names `Gw2\Game\Conversation\Cli\ConvCliContext.cpp` and
`ConvCliConversation.cpp`; windows under `Ui\Widgets\Conversation`):

- Three message handlers (`0x14131fd10`, `0x14131fef0`, `0x14131fe60`) take the page's text, the
  answers, the number of the picture on an answer and the speaker out of the server's message. The
  object of a conversation (`0x141320210`) copies the text; no content object is looked up for it.
- So where an answer leads, and when it is offered, is known to the server only. The client gets the
  answers that are open now, and sends back which one was clicked.
- The picture on an answer is one of 34 that the program itself lists (`ConvResponseIcon.cpp`,
  `0x140491130`), by number:

| Numbers | Files |
| --- | --- |
| 0 to 5 | 156129, 156127, 156131, 156137, 156145, 156146 |
| 6 to 11 | 156132, 156128, 156139, 156138, 156148, 156149 |
| 12 to 17 | 156126, 156130, 156133, 156134, 156135, 156136 |
| 18 to 23 | 567512, 567513, 156143, 156144, 3621055, 156144 |
| 24 to 29 | 156147, 156150, 156151, 156153, 1228228, 1973946 |
| 30 to 33 | 3848006, 3848007, 3848008, 3848009 |
| 34 | none |

Phrases that many talk windows share ("Goodbye", "What do you have for sale", "Tell me more", "Who are
you" and three more) were looked for in all open texts: none starts with one of them. They are there
under a lock, or not at all.

## Type 174: a dialog

All fields were checked on all 29,529 objects. "Read" says how the meaning was found.

| At | What | Read |
| --- | --- | --- |
| +20 | running number | data |
| +24, +32 | name | data |
| +40 | 100 in most; not named | open |
| +44 | flags; bit 4: also while transformed | client |
| +48 | which kinds of silence keep it back: 0 in 28,926, 1 in 449, 3 in 132, 2 in 22 | client |
| +52 | rank: 0 ambient, 1 greet, 2 battle, 3 event, 4 meta event, 5 story | client's own names (`0x142618d20`) |
| +60, +64 | seconds before it can play again, least and most (float) | client; least is never above most |
| +72, +80 | list of the player's speakers (175), 48 bytes each | data |
| +88, +96 | list of speakers (176), 80 bytes each | data |
| +104, +112 | list of turns, 72 bytes each | data and client |
| +120, +128 | list of a third kind of speaker (177), 56 bytes each | data |
| +136, +144 | links to Data Tags (160), 1,709 | data |
| +152, +160 | links to Data Tags, 108; likely keep two such dialogs apart | likely |

When two dialogs want to play at once, the higher rank wins (`0x141341b90`).

| Rank | Dialogs |
| --- | --- |
| Story | 21,823 |
| Event | 3,078 |
| Ambient | 2,215 |
| Meta event | 1,326 |
| Battle | 721 |
| Greet | 366 |

### A turn (72 bytes; 72,421 in all)

| At | What |
| --- | --- |
| +0 | 16 bytes: its id |
| +16, +24 | list of lines, 88 bytes each |
| +40 | a token, likely an animation |
| +64 | link to an Effect (183), in 908 |

The turns are said from first to last. There is no link from one turn to another and no condition: a
dialog has no branches and no circles. 399 dialogs have no turns with a line.

**The server picks one line of each turn** and tells the client which, with its speaker (PROVEN: the
client checks the number against the length of the list). Each turn has one kind of speaker: 64,785 are
of other people, 7,576 of the player, 24 of type 177, 36 have no line. In 7,209 of the player's turns
the lines come in tens, one for each race and sex.

### A line (88 bytes; 159,695 in all)

| At | What |
| --- | --- |
| +0 | link to a Chatter Line (141); its text number is at +16 |
| +8, +16 | list of 16-byte entries with a delay (float at +8) |
| +24 | link to the speaker: 82,059 of type 175, 77,608 of 176, 28 of 177 |
| +32, +40 | whom to look at, and how |
| +56 | a mood or animation number; 4: none |
| +64, +72 | more to look at |

### A speaker (176)

+40 links to a Chatter (140), whose +72 is the voice role (420) with race and sex. +72 is the text of
the name: 5,251 of 42,065 have one. For 584 more, exactly one creature (67) has the same Chatter, which
gives the creature's number. See [voice speakers](gw2-voice-speakers.md).

There is no portrait of a speaker in a dialog.

## Where

A dialog has no place of its own, but its folder (namespace) tells: `Gw2.World.Tyria.Jade...`. These
are ArenaNet's work names. Castlemist shows the parts whose name is known.

## How much can be read

A locked text is in the archive; its key comes from the server while the game runs.

| | Without keys | With one player's saved keys |
| --- | --- | --- |
| Lines, of 159,695 | 0 | 1,410 |
| Dialogs with a line to read, of 29,529 | 0 | 400 |
| of these, all lines | 0 | 340 |
| Names of speakers, of 5,251 | 1 | 653 |

Of the lines 5,706 have a sound that plays (with those keys 280 of them can be read too); the rest of the
sounds are encrypted. 714 dialogs have at least one line to hear.

One line has no text at all. The other Chatter Lines, used by no dialog, are locked too.

## Not checked

- What type 177 is, and +40 of type 174.
- Texts in other languages.
- Nothing was held beside the running game.
