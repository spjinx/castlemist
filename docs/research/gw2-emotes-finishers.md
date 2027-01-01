---
id: gw2-emotes-finishers
type: research
title: "Emotes and finishers in the content packs (2026-12-31)"
topics:
  - animation
  - archive-structures
  - professions-skills
confidence: high
validation: partially-validated
provenance:
  - Retail Gw2.dat of 2026-12, all content packs - every object of the types 19, 55 and 67
  - The clip names of the ten player bodies and of the 2,738 models the creatures use
implementation:
  - src/skillfx/emote_book.cpp
  - src/skillfx/emote_show.cpp
  - src/ui/shell_emotes_host.cpp
samples:
  - fileId:52754
---

# Emotes and finishers in the content packs (2026-12-31)

How packs, types and pointers work is in [gw2-content-objects.md](gw2-content-objects.md). What an effect (type 183)
holds is in [gw2-skill-effects.md](gw2-skill-effects.md). Offsets are in the object.

## Emote (type 19)

| Offset | What | How sure |
|---|---|---|
| +40 | number | proven |
| +44 | flags | meaning open |
| +48 | text number, "... waves." | proven |
| +52 | text number with a target, "... waves at %str1%." | proven |
| +56 | name of the body's clip (token64) | proven: 1,316 of 1,354 are clips of a player body or a creature |
| +64, +72 | list of effects and how many, 48 bytes each | proven |
| +104 | text number of how it is unlocked, "/drink: Unlocked in ..." | proven |

There are 1,354 emotes with 715 different clips; 183 have effects. 267 have a text we can read. "(new string)" is a
text nobody filled in.

One effect of the list:

| Offset | What | How sure |
|---|---|---|
| +0 | the effect (type 183) | proven |
| +8 | milliseconds it stays; 0: as long as its model's clip | proven: given to the effect as its time |
| +16 | bit 0: as long as the emote goes on, +8 does not count | proven |
| | bit 1: when the emote is over it fades away in half a second. Without it, it plays on to its end | proven, next part |
| +20 | three floats, only for an effect that stays where it began: so far from the character's own place, y goes ahead | proven for y; x and z are 0 in all nine |
| +36 | race: 0 asura, 1 charr, 2 human, 3 norn, 4 sylvari, 5 all | likely: in 7 emotes an effect comes once for each race, with a model for its size |
| +40 | 0 male, 1 female, 3 both | likely; only 2 effects are for one of them |

### When an emote is over

READ in the program of 2026-12-20. `0x14113f3d0` starts the effects of an emote and keeps each of them, held or not.
`0x14113b7b0` stops them all when the emote ends or the next one starts. It hands bit 1 of +16 to the stop
(`0x141359ca0`) as "at once". What the two ways to stop do is in [gw2-engine-effects.md](gw2-engine-effects.md).

**Bit 1 has nothing to do with the place.** That an effect stays where it began is a flag of the effect itself (type 183,
+56 bit 1), and the same function reads it there. Until 2026-12-31 the character views took bit 1 for it, so a cup stayed
in the air while the hand moved on. The files say the same. The 263 entries are 281 effects:

| | Effects | Emotes | As long as the emote | With a time | As long as the clip | Stay where they began |
|---|---:|---:|---:|---:|---:|---:|
| with bit 1 | 75 | 17 | 16 | 0 | 59 | **0** |
| without | 206 | 167 | 152 | 16 | 38 | **14** |

The 17 emotes are 1089, 1117, 1149, 1201, 1214, 1239, 1241, 1259, 1282, 1283, 1285, 1291, 1304, 1323, 1324, 1325 and
1352: all of them newer ones that players can unlock (likely, from their clips). Of the 75, 18 are on `root`, 20 on `aura`,
15 on a hand and the others on feet, fingers, wrists, the back and the nose. None has a time of its own.

**The shift at +20.** The program uses it only for an effect that stays, and only when it is not 0. Nine have it, all with
the clip `ugecheer` (297 and 307 to 314): 75 inches ahead of the character, a box of fireworks on the ground. It counts from the
character's place, not from the effect's point. Six others have a shift that the game never uses (519, 655, 713, 1030, 1099,
1231).

**Open:** the five that stay with a shift of 0 (21, 65, 385, 574, 1182). The program starts them, but gives them no
place and does not keep them. They play at their point here.

More on how the game plays them: [gw2-engine-character-effects.md](gw2-engine-character-effects.md).

The clip's name can stand for three clips: the top four bits are 4 for the start, 8 for the part that goes round and
12 for the end. A clip in one piece goes round when the game's table of emotes (base id 816197) gives it only the time
of a middle part.

A player can do an emote when its object lies in the folder `Gw2.Common.Emote.Player`. That is likely, not proven:
the server has the last word.

## Finisher (type 55)

| Offset | What | How sure |
|---|---|---|
| +40 | number | proven |
| +48 | the skill that does it | proven |
| +56 | icon | proven |
| +72, +80 | list of effects and how many, 24 bytes each | proven |
| +104 | text number of what the game says about it | proven |

An entry of the list: +0 the effect, +12 a float with the milliseconds after the first one, +16 degrees the preview
in the game turns it by (likely).

There are 71. The skill plays the clip `ugafinish` on the one who finishes. The effects of the skill that wait for the
server sit on the one who lies there, most on the point `aura`. Their place mode is 0, not one that turns with the
body (likely: `aura` is on the spine, so a banner would lie flat on the dead). They stand upright here. Numbers 19, 27, 29, 33 and 45 have more than one effect.
In 48 and 74 the list and the skill differ; what the skill has is taken.

## What starts the sounds of an effect

The sound script of an effect's model (kind 6, +104) mostly has nothing that starts by itself. It has marks at times of
the model's clips, by the clip's name: `launch` on most finishers. The clip starts them, as on a creature. Of 228
effects of emotes and finishers with a script, 214 have marks for just the clip the effect plays. Finisher 61 is
the only one without a script.

The effects of skills work the same way, and since 2026-12-31 the Skill preview plays those sounds too. 2,698 of the models of
skill effects have a script. With the marks of their clips more is heard in:

| Skills | All | Hear more | Were silent before | Sounds more |
|---|---:|---:|---:|---:|
| on the weapons and slots of a profession | 977 | 879 | 848 | 3,118 |
| of players, with a name | 2,533 | 2,130 | 2,076 | 6,651 |
| all | 81,362 | 32,351 | 31,531 | 81,146 |

A loop counts once for each skill. The effect names the same cue as its clip at nearly the same moment only once in all skills, but in
92 cases the whole script starts a sound the clip starts too. Each is heard once.

Where else effects have sounds:

- **Decorations in the Map Window** take the marks of their clip already (`src/world/piece_sounds.cpp`). Its other
  effects have no sound script of their own to play.
- **Creature fights** play in the Skill preview, on the same stage, so they have these sounds too.
- **Emotes in Character Creation** and **Mounts and more** have them since 2026-12-31, see the next two parts.

A clip of one or two frames that goes round starts its sound again at every round, up to 30 times a second. The game refuses
a sound that has just started (`replayDelay`, [gw2-engine-sound.md](gw2-engine-sound.md)). We do so too, and let a
loop that still plays go on instead of starting it again. The second is **our choice**.

**Open:** when the body dies, and how long it lies there before. Both are the server's. The clips are there on all ten
bodies: `udmalert` lies on the ground, `udtdead` dies.

### Emotes in Character Creation

`emote_sounds()` (`include/castlemist/format/content_map.h`) keeps the sounds of each emote's effects by the emote's clip. The
sounds of the body's own clip came from another player before, and still do. The new ones come beside them.

715 clips belong to emotes. 103 show something. 49 of these have sounds too, and none has sounds only. They are 111 sounds:

| | Sounds |
|---|---:|
| as long as the emote | 42 |
| once | 69 |
| in an effect that is nothing but a sound | 2 |
| that name no cue, so the clip of the effect says when | 109 |

31 of the 49 clips are on the body of a human man. 25 of them are heard. The other six (`cgcaimeddl`, `ggcaimed`, `pgmalert`,
`pgmcastb`, `pgmfail`, `pgmreell`) have a script, but nothing in it fits the clip. No sound comes twice at one moment, also not
together with the sounds of the body.

When the emote ends its sounds end, loops too. A sound that lasts as long as the emote starts once and goes on through
every round of the clip. A loop in it then plays again and again. The second is **our choice**.

### Mounts and more

A thing names its script beside its model: mount skins at +184 ([gw2-collectibles.md](gw2-collectibles.md)), magic doors at
+152, the others in their effect. 829 of the 1,240 things have one:

| Things | All | With a script | | Things | All | With a script |
|---|---:|---:|---|---|---:|---:|
| Raptor | 83 | 67 | | Skiff | 21 | 21 |
| Springer | 62 | 48 | | Chairs and others | 313 | 176 |
| Skimmer | 55 | 41 | | Gliders | 155 | 53 |
| Jackal | 74 | 58 | | Jade bots | 6 | 6 |
| Griffon | 67 | 48 | | Mail carriers | 17 | 16 |
| Roller Beetle | 38 | 28 | | Magic doors | 7 | 7 |
| Skyscale | 73 | 60 | | Fishing rods | 15 | 0 |
| Warclaw | 61 | 56 | | Gathering tools | 100 | 51 |
| Siege Turtle | 22 | 22 | | Finishers | 71 | 71 |

Again the clips start most of them. Of the 42 moves of raptor skin 12, 33 are heard: 18 sounds in 12 seconds of walking,
26 of running, none in the one where it stands. Some scripts start a sound by themselves: 75 of the chairs (64 with a loop)
and 11 of the skiffs. These play as long as the thing is on show.

**Open:** where the game takes the sounds of the skins without a script from. The default skin's is likely, not checked.

### An effect that fades

The game fades an effect with bit 1 away in half a second (part "When an emote is over"). The character views do so
too since 2026-12-31. 31 effects have 30 meshes: 23 are solid and fade, and so do the particles. The other 7 are see-through
already (in `bbqgrill`, `blowkiss`, `teleport`, `epoidance` and `drinkwater`). They stay as they are and go at the end. Each has
its own way to mix with the picture, so a strength does not fit in. What is missing for them: draw the picture without
the effect a second time and mix the two.

## Creature (type 67)

+240 is its model, +224 its sound script. 23,692 creatures use 2,738 models. 425 emotes have their clip on a creature
only. 38 have it on nobody.
