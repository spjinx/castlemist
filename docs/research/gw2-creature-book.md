---
id: gw2-creature-book
type: research
title: "What the archive says about one creature: rank, size, family, skills, uses (2026-12-30)"
topics:
  - archive-structures
  - professions-skills
confidence: high
validation: partially-validated
provenance:
  - The 32 content packs of the archive of 2026-12, all 23,692 creatures (content type 67)
  - Static reading of the game program (Gw2-64.exe read as a file; never run, never changed). Addresses are of that file, image base 0x140000000
  - The public Guild Wars 2 wiki, for the rank, race and skills of the creatures whose names are readable
implementation:
  - include/castlemist/npc/creature_book.h
  - src/npc/creature_book.cpp
  - src/ui/shell_npc.cpp
samples:
  - "creature 17094 Cairn the Queenslayer: rank legendary, 8 skills"
  - "creature 16123, a raid boss whose name is locked: rank legendary, break bar"
  - "creature 20968 Polar Bear"
  - "creature 5255 Risen Knight: family word Undead Minions"
---

# What the archive says about one creature (2026-12-30)

This is what stands behind the NPC catalogue's **About** and **Skills** tabs. The words are those of
[gw2-proofs.md](gw2-proofs.md): **PROVEN**, **LIKELY** (with how likely), **OPEN**. How a creature
picks a skill is in [gw2-creature-skills.md](gw2-creature-skills.md); packs and pointers are in
[gw2-content-objects.md](gw2-content-objects.md).

## One list, not two

The catalogue already held every creature. Its 23,692 rows and the 23,692 objects of type 67 are the
**same records**, with the same numbers, each number once. What the catalogue lacked was most of what
they say:

| | shown before | in the archive |
|---|---|---|
| creatures | 23,692 | 23,692 |
| with a model of their own | 13,555 | 13,555 |
| with a race body | 10,004 | 10,004 |
| with weapons | 18,776 | 18,776 |
| with a skill or an effect | 9,803 | **21,822** |
| with a skill that is more than an effect always on it | 2,470 | **21,030** |
| with a rank | none | all |
| with a family that has a word or a known name | none | 21,899 |

Names: 963 are readable, 21,676 are locked and 1,053 creatures have none.

## Fields of a creature (type 67)

| at | what | verdict |
|---|---|---|
| +256 | flags; five of them are the rank | PROVEN |
| +356 | size: how many times its model it is drawn | PROVEN |
| +372 | walking speed, units a second | PROVEN |
| +364 | running speed | LIKELY 75-80 % |
| +216 | family (type 192); its word is the text at +40 of the family | PROVEN |
| +120 | an effect that is always on it | PROVEN that it is a buff (all 9,287 are of kind 1), LIKELY 90 % "always" |
| +168 | a skill of its own (all 2,470 are of kind 0), likely what it does when it dies ("Fungal Explosion", "Drop Mace") | LIKELY 80 % |
| +192, +200, +208 | its weapons (items) | PROVEN |
| +408 | break bar (type 132), 2,449 creatures | PROVEN |
| +424 | behaviour (type 235), with its skill lists | PROVEN |
| +540 | how near to the line between you and the camera it must stand to turn see-through; only creature 23556 has it (350) | PROVEN ([gw2-engine-agents.md](gw2-engine-agents.md)) |
| +544 | 0x2: it can refuse to be hidden when too many characters are near (13 creatures). 0x1 (46 creatures): OPEN | PROVEN |
| +268, +296 | height and radius of the body it collides with. Not shown: a raid boss has a small one | PROVEN |

### Rank

`0x1411da010` turns the flags into a rank. It takes the first bit that is set, in this order:

| bit | rank | creatures |
|---|---|---|
| 11 | legendary | 1,227 |
| 1 | champion | 2,589 |
| 5 | elite | 1,415 |
| 29 | veteran | 3,823 |
| 31 | ambient | 608 |
| none | normal | 14,030 |

The number it gives picks a word from the table at `0x1425dc2e8` (normal, veteran, elite, champion,
legendary, ambient), which the sound code uses (`0x141161cb0`). 426 creatures have more than one of the
bits, so the order counts.

**A live creature can have another rank.** The server sends the flags with each creature, and
`0x1411f1c30` even notes when they differ from the creature's own.

### Size

Three places read +356 as a scale: the size of a mount (`0x141178af0`), a creature made for a scene
(`0x14029bfc0`) and the drawn character (`0x141118fa0`). The server can send another one.

### Family

Every creature has one; 219 of the 228 are in use. 19,555 creatures have a family with a readable word, and 2,344
more one whose name in the data is known ("Guard", "Exalted"). "(new string)" is a word that was
never written; it is not shown.

**A family is the game's own group, not a race.** Undead of every race are "Undead Minions". Most of
the bandits are "Bandit", not human. Some dungeons put all their creatures, and the heroes who help
there, in one family.

### Skills

Three places name skills:

| from | creatures | how |
|---|---|---|
| the behaviour's lists | 4,578 | +424 to 235, its +80 and +88 to 236, entries of 56 bytes at +40 |
| the weapons' skill bars | 18,714 | an item of type 24 at +44, its +264 to 65, slots of 24 bytes at +48, entries of 112 bytes at +8 |
| the creature itself | 9,803 | +120 and +168 |

Together 21,822 creatures have at least one, 21,030 have more than an effect, 14,307 different skills are used, and one creature has at
most 333. The catalogue used to show the last row only.

Of a list entry: +0 the skill, +8 its rule (weight at +56), +40 a buff that must or must not be there
(+32), +48 the ranks that leave it out. The last two are LIKELY and are marked so in the window.

Of a skill: name +52, kind +88 (0 a skill, 1 a buff), and through +96 its recharge (+144, ms), shortest
range (+160) and range (+164).

### What else uses it

A creature can also be the body of a minipet (type 48, 1,037 creatures), a ranger pet (10: 74), a mount
(298: 130), a summoned creature (390: 1,202) or a form a player turns into (414: 1,469). The link goes
from those objects to the creature.

## What is not in the archive

- **Level.** No field holds it. The server sends it with the creature.
- **Where it stands.** No content object links a creature to a map. All 289 map files (5.7 GB) were
  searched for the 16-byte ids that content objects have: no creature, family, skill or behaviour is in
  any of them. The same search does find objects of type 160 in 85 maps, so it works. Not ruled out: a
  map that names a creature by its small number, which would look like any other number.
- **Health, armor and damage of a live creature.** Nothing we read holds them.

## Checked against the wiki

The names of 963 creatures can be read. The wiki has a creature page for 192 of those names.

| what | result |
|---|---|
| rank | the wiki gives a rank above normal for 50 names; the archive has the same one for 38 |
| skills | the wiki lists skills for 152 names; the archive has at least one of them for 127, and 265 of all 508 skill names |

Why not all: of the twelve other ranks four are story heroes who fight beside the player, three are
creatures of one dungeon, and two pages say "epic", a rank the game no longer has. The server can raise
or lower a rank. Many skill names in the archive are locked, and wiki pages often list the
skills of several creatures with one name, or give a skill a name of their own. The wiki's "race" is
another thing than the family, so the two were compared by eye only.

## Open

- What +364 is for sure. A creature that runs in a recording at a known speed would settle it.
- When the skill at +168 is used. Its names fit a death; no code was found that says so.
- Whether +48 of a list entry counts the ranks in the order above (90 %).
