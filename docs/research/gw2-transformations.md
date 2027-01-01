---
id: gw2-transformations
type: research
title: "What a transformation holds (2026-12-30)"
topics:
  - professions-skills
  - archive-structures
  - binary-formats
confidence: high
validation: partially-validated
provenance:
  - The archive of 2026-12-29 - all 3,524 transformations (content type 414) and every object that points at one
  - Static reading of the game program (Gw2-64.exe read as a file; never run, never changed). Addresses are of that file, image base 0x140000000
  - The public web API (skills, novelties) and 30 pages of the public Guild Wars 2 wiki
implementation:
  - include/castlemist/format/transformations.h
  - src/format/transformations.cpp
  - src/ui/shell_transformations.cpp
samples:
  - fileId:1282830
---

# What a transformation holds (2026-12-30)

A tonic makes you a choya, Lich Form makes you a lich, a mount gives you its own five skills. Each
of these is one object of type 414, `Transformation`. It says what you turn into, what you wear, how
big you are and which skills you get. **It does not say what starts it, and it has no end time**:
other objects point at it, and the game's servers turn it on and off.

Characters > Transformations shows them all. The words are those of [gw2-proofs.md](gw2-proofs.md):
**PROVEN**, **LIKELY** (with how likely), **OPEN** (with what would settle it). How types, packs and
pointers work is in [gw2-content-objects.md](gw2-content-objects.md).

## Summary

| Question | Verdict | In one line |
|---|---|---|
| What do you turn into? | PROVEN | a creature (type 67), for 2,127 of 3,524 |
| How big? | PROVEN | a size of its own, or the creature's |
| What do you wear? | PROVEN | up to six pieces of armor, for 150 |
| Which skills are on the bar? | PROVEN | up to two skill bars, and those of the weapons it holds; 1,913 have a skill on a key |
| What does each key do? | PROVEN | slots 3 to 7 are keys 1 to 5, slots 18 to 22 are keys 6 to 0 |
| What starts it? | PROVEN for 694, else not in the archive | novelties, skills, mounts, creatures and a few settings point at it |
| When does it end? | not in the archive | the object has no time; LIKELY 90 % it ends with its buff |
| Is a window worth it? | yes | only 401 have no creature, no armor, no real skill and nothing that names them |

## The object

Offsets are from the start of the object. All parts lie in the same pack as the object.

| Offset | What | Verdict | Objects |
|---|---|---|---|
| +20 | its number, 0 and up | PROVEN, each once | 3,524 |
| +40 | armor to wear: a list of items (type 35) and how many | PROVEN, 0x14114ba70 and the character screen 0x1405730b0 | 205, 150 with items |
| +48 | core stats: four numbers and a flag at +12. Flag 1: these are the stats (1000, 1000, 1000, 1000 on many mounts). Flag 0: they multiply yours | PROVEN that it changes the core stats (0x141219e70) | 348 |
| +56 | its buff, a skill (type 64) | PROVEN link; LIKELY 95 % that you wear it while changed | 3,524 |
| +64 | two camera distances | PROVEN, 0x141299cb0 sets them and 0x141299ec0 puts the old ones back | 232 |
| +72 | flags, see below | | |
| +80 | one number: 10 on mounts, 60 to 120 in the Super Adventure Box, up to 40 million in raids | LIKELY 75 %: health | 263 |
| +88 | the look: speed of the animations (+0), size (+4), creature (+8) | PROVEN, 0x14111e0a0, 0x141118fa0, 0x141179eb0 | 2,448 |
| +96 | 0, 9 or 3 | OPEN | 34 not 0 |
| +104 | the gear, see below | PROVEN, 0x141299960 | 2,334 |
| +112 | which style the profession part of the bar has; 1 only when you decorate a home or guild hall | PROVEN, 0x1414ee2f0 | 3 with 1 |

The order of the four stats is LIKELY 85 % power, precision, toughness, vitality: raid forms have
4,400, 2,200, 3,000 and 17,500, and only vitality makes sense that high.

### Size

- Size 0: you are as big as the creature (its own size is at creature +356).
- Any other size takes the place of the creature's.
- With flag 0x8000 it multiplies the creature's.

An animation speed of 0 means 1 divided by the size: big things move slowly. 1,658 objects have 0,
and 518 more have exactly that number written out.

### The gear

| Offset | What | Objects |
|---|---|---|
| +0 | item in the main hand (type 35, a weapon) | 2,117 |
| +8 | item in the off hand | 467 |
| +16 | skill bar (type 65) | 1,607 |
| +24 | second skill bar | 53 |
| +32 | a list of skills as creatures have them (type 236, [gw2-creature-skills.md](gw2-creature-skills.md)) | 34 |
| +40, +44 | equipment slots; 68 is none | |

A weapon names a skill bar of its own at item +264. So the skills of a form can come from four
places.

### The skill bar (type 65)

A list of slots at +48 (how many at +56), 24 bytes each: a profession (0 for any), the slot, and a
list of choices. A choice has 112 bytes and starts with the skill. A choice can ask for a buff, a
place or a weapon. The first choice that fits is on the key.

| Slot | Key |
|---|---|
| 3, 4, 5, 6, 7 | 1, 2, 3, 4, 5 |
| 18 | 6 (heal) |
| 19, 20, 21 | 7, 8, 9 (utility) |
| 22 | 0 (elite) |

PROVEN: the wiki gives the keys on eight of the pages below, and all but one are in that slot.

Skills that only say that a key does nothing are "Locked" (10586, 672, 18125), "Locked Skill" (5565),
"You can not use this skill right now." (439), "Game Over" (18088), "Do Nothing" (1099) and "Time
Out" (15460). "Return" (15732, 14349, 16949, 17650) and "Leave Transform" (10700, 32777, 79249) end
the form.

### The flags

| Bit | What | Verdict |
|---|---|---|
| 0x10 | your profession's part of the bar is replaced, and your own character effects are off | PROVEN, 0x1414ee660, 0x141142580 |
| 0x100 | cutscenes can show you as yourself | PROVEN that they ask for it, 0x1412c5520 |
| 0x8000 | the size multiplies the creature's | PROVEN, 0x141118fa0 |
| 0x20000 | your stats are counted as another profession's | PROVEN, 0x1403e4370 |
| 0x80000 | the weapons are not drawn | PROVEN, 0x14114bd10 |
| 0x1, 0x4 | you may use things; you may pick and talk to characters | LIKELY 80 %, 0x141115160 |
| the rest | | OPEN |

## What starts it

Only 694 of the 3,524 are named by another object.

| What names it | Where | Verdict |
|---|---|---|
| novelty (410) | +80, or a skill of the novelty | PROVEN; 202 links |
| skill (64) | a value called "Transform", "Transformation", "myTransform" and the like | PROVEN; 499 links from 376 skills |
| mount (298) and mount skin (302) | several places, by race and seat | PROVEN |
| creature | its skill list (236) has entries that ask for this form | PROVEN |
| settings (150, 219, 223, 323) | gliding, WvW, guild halls, homesteads, PvP | PROVEN |

**The other 2,830 are started by the game's servers.** That is so for each plain tonic: the item
"Murellow Tonic" (8670) points at no transformation and at no skill that has one. Nothing in the
archive joins them, so Castlemist does not guess.

Two weaker signs are shown as what they are:

- **The folder.** 1,752 lie in a folder for maps, events or the story, others in one for tonics and
  toys. The folder tells who made it for what, not what starts it.
- **Skills that name its buff.** Elixir X names the buffs of Rampage, Tornado and Plague, and it does
  start them. But a skill can also name a buff only to ask whether you wear it. So this is a hint.
  Buffs that more than six forms share, or that more than 40 objects name, are left out.

In the program a character can have up to six forms from different sources at once, each with a
place in the order; the one with the highest place is seen. The client only receives them.

## Checks against public sources

| Check | Result |
|---|---|
| Skills whose web API entry lists the skills of the form, and that name a form in the archive (Tornado, Whirlpool, Plaguelands, Lich Form, Become the Bear, Wolf, Snow Leopard, Raven) | 8 of 8: every listed skill is on the bar |
| Novelties of the web API that name a form | 99 of 99 have the same item |
| Tonic pages of the wiki with a skill table | 19 of 19: every listed skill is on the bar |
| Keys the wiki gives (6 to 0) on 8 pages | all but one agree. "Return" of the Endless Choya Dance Tonic is on 6 here and on 0 in the wiki |
| Music and dance items of the wiki (harp, gramophone, dance book) | keys 6 to 0 agree; keys 1 to 5 are not in the object. A thing the server puts into your hand has them |

The web API has six more skills with such a list (Rampage, two Elixir X, Death Shroud, Signet of
Humility, Celestial Avatar). They do not name a form themselves. For Rampage, Signet of Humility
and Celestial Avatar a form with all or half of the listed skills is there under its buff's name.

## Names

A transformation has no name text. Castlemist shows, in this order: the name of its buff (when few
forms share it), its creature, what starts it, or the object's own name in the files. A name that
many share, such as "Transformation" or the unseen creature "Invisiman", comes last. Many of these
texts are locked and stay so.

## Open

- Flag bits not in the table, and the field at +96. A form that differs from another in only one of
  them, tried in the game, would tell.
- That +80 is health: the health bar of a raid form in the game would tell.
- What starts the 2,830: only the game's servers know.
