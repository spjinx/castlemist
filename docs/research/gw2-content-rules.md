---
id: gw2-content-rules
type: research
title: "The rules inside content objects: when something plays, shows or counts (2026-12-30)"
topics:
  - professions-skills
  - archive-structures
  - visual-effects
  - terrain-world
confidence: high
validation: partially-validated
provenance:
  - Static reading of the game program Gw2-64.exe, build of 2026-12-20 (never run, never changed)
  - The 32 content packs of the same build, every object of the types named here
  - The public web API and the wiki, for checks of skills, weapons, food and PvP / WvW numbers
implementation: []
samples:
  - "skill 725 Fury: critical chance 25 % in PvE, 20 % in PvP and WvW"
  - "skin 4669 The Dreamer: its own shot"
  - "skin 7337 Sharur: another glow by day than at night"
  - "content function soUQE.Fo/Vq: a mount's movement skill, 22 steps"
---

# The rules inside content objects (2026-12-30)

The content database holds more than names and numbers. Many objects also hold small rules: "only at
night", "only in PvP", "only when the skill hits". This note says how each kind of rule is stored, what it
can ask, and how to turn it into a plain sentence.

Addresses are for the program file above (base 0x140000000). Offsets are inside the object. `->64` is a
link to an object of type 64. Labels marked "ours" are not the game's.

Verdicts: **PROVEN** (read in the program and seen in the data), **LIKELY** (with a chance), **OPEN**.

## In short

- There is no single formula language. There are **ten** separate rule systems, each with its own codes.
- The real "content functions" are type 158. They are small programs, but only for **mounts and movement
  skills**. All 31 of their conditions are understood.
- A skill says **when** each of its effects plays. 24 moments exist; we understand 20, and those cover
  99 % of the entries.
- 192 weapon skins bring their own shots, muzzle flashes, trails or hits. 249 have a glow of their own, and
  some of those change by race, by day and night, or while gliding.
- Many skill numbers are different in PvP and WvW. The files hold all of them.
- A buff says what it does as a list of small formulas. Fury is "critical chance +25 %, PvP and WvW 20 %".
- **Not in the files:** which festival is on, which dialog answers a player gets, and who sees which prop
  of a visibility channel. The server decides that.

## Where each rule lives

| # | Rule | Where | How many | Read fully |
|---|---|---|---:|---:|
| 1 | Content functions | type 158 | 758 programs, 2,583 steps, 1,575 conditions | 719 programs, 2,529 steps, all conditions |
| 2 | When a skill's effect plays | skill +64 | 64,493 | 63,881 |
| 3 | Effects a weapon skin replaces, and its own glow | skin +136 | 192 + 249 skins | all but three flag bits |
| 4 | Who may see an effect | effect 183 +56, +80, +84 | 46,623 | the ones below |
| 5 | Which skill sits in a slot | Skill Bar 65 | 27,359 choices | 23,723 |
| 6 | Tooltip lines and numbers per game mode | skill +168 | 36,897 lines | all |
| 7 | What a buff does | skill +96, +32 | 18,220 | all formulas; what it changes: 52 of 119 kinds, 15,732 entries |
| 8 | Which map layer shows and hides | type 272, map chunk `laye` | 496; 11,009 layers | all but three inputs |
| 9 | What the guide shows next | type 159 | 7 trees, 52 conditions | all |
| 10 | Who may use an item or a skin | item 35 +112, skin 66 +84 | 1,492 items, 303 skins | all 16 bits |

"Read fully" means: our test script knows every code and every link in it.

## What a rule can ask, and who knows the answer

| Question | Asked by | Can Castlemist answer it? |
|---|---|---|
| Moment of a skill (cast, go, hit, critical hit) | 2 | yes, from the skill's animation |
| Race | 3 (glow), 10 | yes, the shown character |
| Male or female | 10 only | yes, the shown character |
| Profession | 5, 10 | yes, the shown character |
| Day or night | 3 (glow) | yes, a switch |
| Gliding, weapon drawn or put away, on a mount | 3, 4 | yes, a switch |
| Weapon in the main hand and off-hand, specialization, trait | 5, 6, 7 | yes, a choice |
| Attunement or other form of a profession | 5 | yes, a choice |
| Buff on the character, how many | 1, 5, 7, 9 | yes, as a choice |
| Game mode: PvE, PvP, WvW | 5, 6, 7 | yes, a switch |
| Level | 5, 7, 9 | yes, 80 |
| Speed, height, keys held, energy | 1 | only in a simulation |
| Quest progress, unlocked things (`->53`) | 5, 9, items, vendors | only the server knows; show it as "needs ..." |
| Festival, phase of an event, story step on a map | 8 | only the server knows; offer a switch |
| Random | none | none of these rules rolls dice |

Looks that differ by race or gender are plain lists of models, not rules. Only the item rule asks for gender.

## 1. Content functions (type 158)

Source folder `Gw2/Game/ContentFunction`. PROVEN.

**The object.**

| Place | What |
|---|---|
| +40, count +48 | the steps, 16 bytes each: {code, link to the step's values} |
| +56, count +64 | conditions before it starts (104 programs). All must be true |
| +72 | bits: 0 no message when refused, 1 blocks other programs, 2 only when no other runs, 3 starts although blocked |
| +80 | another program to run when it is refused (65) |

**A condition** is 24 bytes: {code +0, link to values +8, "not" +16}. Read in 0x14131b6e0 and 0x14131bb70.

| Code | True when | Uses | with "not" |
|---:|---|---:|---:|
| 0 | this player started it here, not another one | 9 | |
| 1, 2 | endurance is at least N (points, percent) | 6, 0 | |
| 3 | energy bar 0-3 has at least N | 63 | 7 |
| 4 | the body is at a place: 0 on ground, 1 and 2 in the air, 3 water surface, 5 deep water, 8 anywhere. 4, 6 and 7 are other body states | 396 | 136 |
| 5 | a movement number is =, >, >=, <, <= N (codes 0-4) | 88 | |
| 6, 7 | progress `->53` is done, or compared | 0 | |
| 8 | a flying key is held: 0 forward, 1 back, 2 left, 3 right, 4 up, 5 down (order LIKELY, 80 %) | 50 | 21 |
| 9, 10 | the key that started it is key N; it was let go | 4, 119 | 4, 75 |
| 11, 12 | has a buff `->64`; how many of it | 113, 3 | 54 |
| 13, 14 | has a movement change `->303`; for how long still | 166, 0 | 75 |
| 15 | how long a skill still recharges | 1 | 1 |
| 16 | a mastery `->75` is trained to a level `->411` | 82 | 8 |
| 17 | it is the mount, not the rider | 16 | 3 |
| 18, 19 | a seat is taken (ours) | few | |
| 20, 21 | both; one of two | 262, 185 | 4, 1 |
| 22, 26, 27, 30 | the target: in front, a gadget of kind 5, a player, a gadget of kind 11 (ours) | few | |
| 23, 24, 25 | same party; owner of it (ours) | 0 | |
| 28 | game mode 1 PvE, 2 PvP, 3 WvW (ours) | 1 | |
| 29 | a skill is being used (ours) | 7 | 6 |

**Steps.** 93 codes (0-92); 66 have their name in the program. The most used:

| Code | Step | Uses |
|---:|---|---:|
| 37 | if a condition: run one program, else another | 333 |
| 13, 12, 14 | end, start, start for a time: a movement change `->303` | 261, 160, 35 |
| 5, 4 | stop, play an animation layer `->101` | 197, 139 |
| 57 | give a buff `->64` | 197 |
| 62, 63 | play an effect `->183`, for a time | 137, 9 |
| 36, 35 | wait for a condition, for N ms | 102, 100 |
| 38, 39 | run another program, repeat while a condition holds | 80, 24 |
| 0, 1 | use a skill `->64`; with aim angles | 66, 2 |
| 24-32 | jumps: plain, own strength, by energy, by speed | 114 |
| 33 | push while a condition holds, and drain energy | 30 |
| 46, 49-53 | energy: add, pause, resume, set the rate, back to normal | 89 |
| 40, 41 | another camera, the usual camera | 17, 22 |
| 73, 74 | set or pause a skill's recharge | 31 |

The 27 codes without a name were read by what they do. 0, 1, 11, 17, 47, 48, 55, 56, 64, 65, 87, 88, 89
are clear or likely: 48 adds energy as (another bar - 100) x a share, 64 plays an effect where the player
aims, 65 stops an effect, 87 puts a named value of the model to 1 or 0 (52 times, always around an effect). 76 to 86, 91 and 92
switch something of the character or its movement; **what** is OPEN (54 steps in 39 programs). 18 is not used.

**Who uses them.** Mount 298 (521 links), other programs (634), event lists 156 (117), key bindings 157 (41),
skill 64 (94, mostly at +760 of the ability part), mount skin 302 (1). Type 156 is a list of events and the
program each one starts (11 kinds, such as getting off or hitting a wall). Type 157 binds one of 33 keys to a
program.

The movement package 304 has a condition list of its own with 12 codes (0x1414377d0): place, charge,
progress, buff, mastery, movement change, both, one of. Its numbers are in the note on movement numbers.

## 2. When a skill's effect plays

Skill +64, count +72, 32 bytes each. Our older note called +24 "when it plays". **That was wrong**: +24 is how
it is attached, +28 is the moment. PROVEN, read in 0x14113e020, 0x141141a50, 0x1411419d0, 0x14113e9c0,
0x14113c3e0, 0x14116e4a0 and 0x14116fa10. The same finding, with the path of a shot, is in the note on the
effect player (`gw2-engine-effects.md`).

| +28 | Sentence | Entries |
|---:|---|---:|
| 0x1 | while the buff is on | 9,155 |
| 0x2 | while the buff is on, on an object instead of a character | 1,157 |
| 0x4 | once, when the buff starts | 733 |
| 0x8 | when the skill goes off | 5,660 |
| 0x10 | when the skill goes off, until it ends | 615 |
| 0x20 | when the skill goes off, at the weapon (muzzle flash) | 1,960 |
| 0x40 | the same, until it ends | 118 |
| 0x100 | on the target, at a normal hit | 8,660 |
| 0x200 | on the target, at a critical hit | 8,584 |
| 0x400 | on the attacker, at each hit | 2,710 |
| 0x2000 | the look of the shot | 11,084 |
| 0x4000 | where the shot meets ground or wall | 677 |
| 0x8000, 0x10000 | the trail of the swing, main hand, off-hand | 4,260, 160 |
| 0x20000, 0x40000 | the same for a second set of hands | 44, 12 |
| 0x80000 | from the start of the cast until it ends | 6,915 |
| 0x100000 | the same, at the weapon | 1,233 |
| 0x200000, 0x400000 | while the buff is on, two special forms | 87, 57 |
| 0x800, 0x1000 | **OPEN**: no reader found | 299, 295 |
| 0x80, 0x800000 | **OPEN** | 9, 9 |

12,414 of 33,017 skills with effects use more than one moment. For a buff, the first entry that fits wins.

Other fields: +8 is the other end of a beam (0 none, 1 the user, 2 the target), +16 the point on the body, +24
how it is attached (1 moves with the body, 8 stays where it was placed). Skill +56 bit 9 means "the weapon
skin does not change my effects" (260 skills).

## 3. Weapon skins with their own effects

Skin 66 with +128 = 24 is a weapon. Its part (link at +136) has two lists. PROVEN.

**Replaced skill effects:** part +40, count +48, the same 32-byte entries as a skill's. If the skin has an
entry for the moment, it plays **instead** of the skill's. 192 skins: 178 change the shot, 113 the muzzle flash,
84 the same with a longer flash, 14 the critical hit, 11 the hit, 10 the swing trail. Names checked with the
API: The Dreamer (4669), The Bifrost, Quip, Kudzu, Sunrise, Twilight, HOPE, Nevermore, the dragon weapons.

**Its own glow:** part +56, count +64, 24 bytes each: {effect for one hand, effect for the other, bits +16}.
249 skins, 521 entries. The bits are the rule (0x141138aa0, 0x1411451e0):

| Bit | Only |
|---:|---|
| 0x1 | while the weapon is drawn |
| 0x4 | while it is put away |
| 0x8, 0x10 | by day (with dusk), at night (with dawn) |
| 0x20, 0x40, 0x80, 0x100, 0x200 | for Asura, Charr, Human, Norn, Sylvari |
| 0x2000, 0x4000 | while gliding, while not gliding |
| 0x2, 0x800, 0x1000 | OPEN; nearly every entry has them all |

Without a bit of a group the rule does not ask for that group; most entries have both day and night. Races are the
order of the game's race list (0 Asura, 1 Charr, 2 Human, 3 Norn, 4 Sylvari), PROVEN by the race skills.

Sentences from the data: Sharur (7337) "drawn, by day: effect A" and "drawn, at night: effect B". Spellfire
Torch (9995) and the Klobjarne spears (12683 and on) have one effect per race. Wages of Stars (14230) "not while
gliding".

The part of the day comes from the map's own clock (0x1414a0e40): 0 dawn, 1 day, 2 dusk, 3 night; the hours are in
type 168.

## 4. Who may see an effect (type 183)

| Place | Rule | Effects |
|---|---|---:|
| +80 | 0 only on a character, 1 **only on a mount**, 2 both | 41,422 / 4,997 / 204 |
| +56 bits 8, 9, 10 | in a crowd use the simple stand-in at +72 | 1,523 / 1,583 / 97 |
| +56 bit 11 | only the user or the target sees it | 410 |
| +56 bit 0 | an option of the game hides it | 759 |
| +56 bit 16 | never left out | 17 |
| +84 | at least N ms between two plays | 109 |

PROVEN (0x141359db0 for +80). Mount skins, creature models, gliders and jade bot skins have lists of pairs
"instead of effect A play effect B" (6,232 pairs on mount skins).

## 5. Which skill sits in a slot (type 65)

A Skill Bar has slots at +48 (count +56): {profession, slot, link to choices, count}. A choice is 112 bytes.
**The first choice whose rules are all true wins** (0x1412245b0, 0x141224c20). 7,770 bars, 27,359 choices;
11,512 of them have a rule. PROVEN.

| Place | Rule | Choices |
|---|---|---:|
| +0 | the skill | all |
| +8 | needs this buff (a thief's stealth skills) | 5,160 |
| +20, +24 | game mode: 0 not in PvP, 1 only in PvP, 2 by bits (1 all, 2 PvE, 4 PvP, 8 WvW), 3 any | 4,365 not 3 |
| +28 | lowest level | |
| +36, +40 | form of the profession: 23 any; Elementalist 1 Fire, 2 Water, 3 Air, 4 Earth | |
| +48, count +56 | comes after this skill in a chain | 726 |
| +60 | state of the body, 0 any | 264 |
| +64 | needs this trait | 520 |
| +72, +76 | weapon in the main hand, off-hand: 24 any, 25 none | |
| +80 | needs this specialization | 1,378 |
| +88, +96 | needs this progress; +96 says "both" (1) or "one of" (2) | 479 |
| +104 | the skill to swap with | 36 |

Weapon numbers, checked with the API: 0 Sword, 1 Hammer, 2 Longbow, 4 Axe, 5 Dagger, 6 Greatsword, 7 Mace, 8
Pistol, 10 Rifle, 12 Staff, 19 Spear, 20 Speargun. The other forms are in
[gw2-skill-effects.md](gw2-skill-effects.md#the-skill-bar). +16 (0 to 3) and +32 (a number on 152) are not read here: OPEN.

The skill must also fit the place: skill +56 bit 26 on land, bit 28 on the water's surface, bit 29 under water
(0x1411cf5d0). 34,449 abilities work on land only.

## 6. Tooltips and numbers per game mode

PROVEN. The game mode of a map is WvW (map kind 9 to 15 except 13, and 18), PvP, or PvE (0x141423820).

**A tooltip line** (104 bytes, 36,897) also has:

| Place | Rule | Lines |
|---|---|---:|
| +32 | only with this trait | 3,216 |
| +56 | this line takes the place of the next one | 1,802 |
| +76, +96 | game mode. +96 bits: 1 all, 2 PvE, 4 PvP, 8 WvW | 4,437 with a mode |
| +80, +88 | only with this mastery level | 69 |
| +16, +24 | the line is about this gadget, this creature | 808, 349 |

The tooltip itself: +56 traits that add lines, +88 another tooltip that takes its place.

**Numbers for one mode.** The ability part has lists {mode, value}; mode is 1 PvE, 2 PvP, 3 WvW. The plain field
is used when no entry fits.

| List | Changes | Skills |
|---|---|---:|
| +352 | recharge (+144); entries of 16 bytes, ms at +8 | 828 |
| +288 | energy or initiative (+76) | 70 |
| +416 | time to get one charge back (+248), LIKELY 90 % | 69 |
| +400 | number of charges (+240) | 31 |
| +304 | upkeep (+232) | 12 |
| +256, +272 | health cost (+80), endurance (+84) | few |
| +368 | two skills, value 50: OPEN | 2 |

Named values (type 450) have the same at +32 of the skill's details. **Checked with the wiki:** Reconstruction
Field 20 s in PvP, Bypass Coating 25 and 35, Purge Gyro 30 in WvW, Defense Field 40 and 35, Banish Enchantment
25 and 30 energy, Impossible Odds 8 upkeep in PvP. All agree.

## 7. What a buff does

Skill with +88 = 1; buff part +32 -> details; +16 list, +24 count, 72 bytes each. 6,989 buffs, 18,220 entries.
The storage and the formulas are PROVEN (0x1412d3190).

| Place | What |
|---|---|
| +0 | what it changes (119 kinds) |
| +4 | formula |
| +8, +12, +16 | A, B, C |
| +20 | game mode: 0 always, 1 not in PvP, 2 PvP, 3 WvW, 4 PvE, 5 special |
| +24 | list of skills or buffs it is about (2,839) |
| +32, +48 | needs this trait on the giver, on the holder (601, 383) |
| +56, +64 | needs this buff (51, 145) |
| +40 bit 0 | takes the place of the plain entry (LIKELY, 90 %) |

**Formulas** (L is the level):

| Code | Value | Entries |
|---:|---|---:|
| 6 | A | 16,622 |
| 0, 10 | A + B x L (10 uses the level it counts as, LIKELY) | 895 |
| 1, 2 | A + B x L (2: L x L) + C x Condition Damage | 169 |
| 13, 14 | the same with Power | 38 |
| 7, 8 | the same with Healing Power | 255 |
| 3, 4 | the same with attribute 5 | 0 |
| 5 | A + B x L + C x speed | 5 |
| 9, 11 | A + B x level of the target | 203 |
| 12, 15 | by fractal level: steps, or a line with an end | 33, 0 |

**What it changes.** The program has no names for them. We found 52 by comparing with well-known boons and with
the words of 1,008 foods and tools in the API:

| Kinds | What | Proof |
|---|---|---|
| 14, 16, 18, 20, 12, 10, 6, 4, 8 | Power, Precision, Toughness, Vitality, Healing Power, Ferocity, Condition Damage, Concentration, Expertise | 12 to 92 foods each: PROVEN |
| 15, 7, 11, 17, 13, 9 | the same again, for boons (Might: 15 and 7) | LIKELY 85 % |
| 1, 22, 23 | agony resistance, fishing power, all attributes % | 1, 5, 7 items |
| 38 | critical chance % | Fury: 25, in PvP and WvW 20: PROVEN |
| 100 | movement speed % | Swiftness 33, Cripple -50, Chilled -66: PROVEN |
| 90, 71, 73, 69 | health per second (Regeneration); damage of Bleeding, Torment, Confusion | numbers fit at level 80 |
| 84, 87 | healing received %, healing given % | Poison -33; foods |
| 79 | endurance regeneration % | Vigor 50, Weakness -50; foods |
| 118, 119 | how fast skills recharge %; recharge of the named skills % | Alacrity 25, Chilled -66; 238 of 244 traits speak of recharge |
| 43, 45, 42, 44 | strike and condition damage taken | Protection 67, Resolution 67, Vulnerability 1: LIKELY 85 % |
| 54, 55, 56 | damage done % | foods; LIKELY 80 % |
| 36 | how long the named conditions last % | 25 foods |
| 98, 122, 134 | experience: from kills, from all, in WvW | hundreds of items |
| 99, 109, 114, 116 | gold, karma, magic find, rare materials | items |
| 66, 68 | crafting critical chance, extra gathering strike | 8 and 4 items: LIKELY 90 % |
| 120 | speed of actions % | Quickness 33.33, Slow -50: LIKELY 85 % |
| 110, 112, 113 | map bonus, PvP and WvW reward tracks | 8 items each |
| 123, 124 | damage taken from, damage done to the named kind of foe | items; LIKELY 80 % |

The other 67 kinds are OPEN (2,488 entries). The biggest: 92 (454), 125 and 126 (339 and 326, always a pair
with -N and +N), 85, 35 and 70.

Sentence for Fury (725): "Critical chance +25 % (PvE). +20 % (PvP, WvW). With trait 1719: +50 % (PvE), +40 %
(PvP, WvW)."

## 8. Map layers (types 272 and 273, map chunk `laye`)

A prop can be on a numbered layer. The layer's id is a Data Tag (type 160): 657 of 658 agree. Type 272 "Map Layer"
says what it does when the server turns it on. PROVEN.

- 272 +40, count +48, 24 bytes: {small formulas, 0 show / 1 hide / 2 play a clip, Data Tag}; +56 the same for
  sounds.
- The small formulas have 7 codes: a + b, a - b (corrected 2026-12-30, it said a x b), whole number, number, and three
  values of the guild that owns the hall (OPEN which).
- 288 of 289 maps have the chunk, with 11,009 layers; 2,240,950 props are named in it, but only 37,107 are on a
  layer that a rule switches. Of those 25,616 are both shown and hidden by it, 732 are only hidden.
- 273 of the 282 tags on props have a rule in a 272. **Which layers are on now is not in the files.** Festivals, event phases
  and story steps all come from the server.

So "is this prop there on a normal day" cannot be answered from the files. Most switched props have a rule
for showing and one for hiding. Only 2,449 have "show" (and a clip) without "hide". **Corrected 2026-12-30:** those are always
there, since every state of their switch shows them. Nine switches are festivals (10,493 props) and can be left out by
name. The list of switches and what to start with: [gw2-engine-map-drawing.md](gw2-engine-map-drawing.md) §1 and §2.

## 9. The guide that says what to do next (type 159)

Seven trees (0x14127bec0, 0x14127c710). +48 -> list of entries of 24 bytes: {0 a group, 1 an entry, 2 another
tree; weight; filter bits; link}. An entry has a condition, a goal and a level rule. 14 condition codes: both, one
of, goal open, distance, on this map, has a goal, progress `->53`, goal not done, level fits the map, on map X,
number, story, buff count, level range. All 52 conditions in the files read fully. It is of little use to us.

## 10. Who may use an item or a skin

One number of bits: item 35 at +112, skin 66 at +84. No bits means everyone. PROVEN with the API: 10,813 skins and
12,466 items, every race agrees.

| Bit | Only for |
|---:|---|
| 0, 1 | female (two items in the API); male (LIKELY 90 %) |
| 2, 3, 4, 5, 6 | Asura, Charr, Human, Norn, Sylvari |
| 7, 8, 9 | Engineer, Elementalist, Guardian (the order of the API's list, LIKELY 90 %) |
| 10, 11, 12, 13, 14, 15 | Mesmer, Necromancer, Ranger, Thief, Warrior, Revenant |

Example: skin of the Electromagnetic Coat (item 5994) is only for Asura. The weapon Caladbolg (21409) is for all
professions but the Revenant. One skin (6073) has a bit that would mean Necromancer.

The flags next to them, also checked with the API (all agree): item +56 bit 0 bound to the account, 1 activity,
2 dungeon, 3 PvE, 4 PvP, 5 PvP lobby, 7 WvW, 9 hide the suffix, 12 not for the Mystic Forge, 13 no salvage, 14 no
sale, 15 no upgrade, 16 soulbound when found, 18 unique, 20 not under water, 25 used in bulk. Skin +80 bit 0 shown
in the wardrobe, 1 hidden until unlocked, 3 free, 7 its own rarity.

## What is not a rule

- **Visibility Channel (143, 369 objects)** is only a name. 53 buffs link to 50 of them. No part of the client reads
  the type. The server uses it to decide what a player sees, and nothing in the files says which prop or creature is
  in which channel. PROVEN for the client.
- **Dialogs (174, 175, 176) and chatter (140, 141)** have no condition. The server sends the answers that are open. A
  chatter line only has a kind (+20) that sets how often it is shown.
- **"Needs ..." links.** Many objects just point at what they need: progress 53 from Vendor offers 419, Achievement
  +72 (10,112) and +80, Item +80 and +88, Reward Track 353, Emote 19, Map +472; expansion 152 and 153 from Recipe,
  Map and Achievement Category; dates 406 and repeats 407. The answer is the player's, but the link can be shown.
- **The world map's filter** (0x140904b40) is only the player's own choice of eight groups.

## The recipe

To make a sentence from any of these:

1. Find the list from the table "Where each rule lives". Its entries have a fixed size.
2. Read the code. Take the words from the table of that rule system.
3. Follow each link. Use the name of what it points to: a buff, a trait, a map.
4. If the entry has "not", put "not" in front. In 158 it is +16.
5. For "both" and "one of" (158: codes 20 and 21) do the same for the two sides, and join with "and" or "or".
6. If a group of bits has all its members (day **and** night, all five races), leave the group out.
7. If a mode is "all" or 0, leave it out.
8. A code that is not in the table: write "a rule we cannot read yet". Never drop the entry.
9. In lists where the first match wins (skill bar, buff effects, skins before skills), keep the order and write
   "else".

Examples, straight from the data:

- Skill bar choice: "Malicious Hook Strike: needs buff 13017 (Stealth), the specialization 58 and progress 16140".
- Weapon glow: "while drawn, at night".
- Content function `UvQS8.eP0ol`: "needs energy at 100, a movement change and a trained mastery. Then: take 100 energy,
  start a movement change for a time, play a clip of the model".
- Content function `soUQE.eXfeT`, a wait step: "wait until not in the air".

## What Castlemist does today

| Our place | Today | Against the game |
|---|---|---|
| `src/format/content_fields.cpp:167` | an effect entry shows the effect and the point | leaves out the moment (+28), how it is attached (+24) and the end of a beam (+8) |
| `src/skillfx/effects.cpp:158-215` | collects all effects of a skill in one list | hits, shots, trails and cast effects are mixed. Mount-only effects (+80 = 1) are in it too |
| `src/format/content_fields.cpp:94-95` | a skin shows only an armor's look | no word about a weapon skin's own shots or glow |
| `src/format/content_fields.cpp:168-173` | recharge, cost, range as one number | the PvP and WvW numbers are not shown (828 recharges) |
| `src/format/content_fields.cpp:573-655` | tooltip lines, "Only with trait" | no game mode (4,437 lines), no "takes the place of the next line" (1,802), so some skills show the same line two or three times |
| `src/format/content_fields.cpp:178-180` | a buff shows its stacks, time and texts | not what it does (18,220 entries) |
| `src/skillfx/skill_set.cpp:10-11, 64-72` | reads the skills of a bar at fixed places | takes only the first six; no rules, no "first match" |
| `src/exportgltf/world_manifest.cpp:1327-1328, 1437-1450` | writes the layer numbers of a prop | right, but without the layer's name or whether it shows or hides |
| `src/format/content_fields.cpp:73-75, 94-95` | item and skin without a word on who may use them | race, gender and profession are there |
| world view and world export | show every prop | props that only appear in a festival or phase stand there all the time, and so do the ones they replace |

## Open

| What | What would settle it |
|---|---|
| Moments 0x800, 0x1000 (594 entries) and 0x80, 0x800000 (18) | watching one of the skills in the game: which effect of the list is seen, and when |
| Weapon glow bits 0x2, 0x800, 0x1000 | the code that sets them for other players' weapons |
| Steps 76 to 86, 91, 92 of the content functions | reading the movement object they call |
| 67 kinds of buff changes | more items or traits whose text names them |
| Skill bar +16, +32 and the forms 7, 9 to 22 | the code that draws the bar; comparing with the API by profession |
| Ability list +368 | two skills only |
| The three inputs of a map layer | a recording of what the server sends |

## How it was read

About 450 functions were read for this note. By area:

| Area | Functions | Read | The rest |
|---|---:|---:|---|
| Content functions: conditions | 61 | 57 | four small ones |
| Content functions: everything else | about 420 | 50 | start, stop and copy frames of the 93 steps |
| Which skill sits in a slot (`CharSkillbar.cpp`) | 37 | 18 | drawing order, copies |
| Effects on a character (`AvCharEffect.cpp`) | 197 | 24 | footsteps, glow, dyes, clean-up |
| Shots (`AvMissile.cpp`) | 17 | 3 | the path; see the note on the effect player |
| Map layers, client and shared | 127 | 43 | messages from the server, lists |
| The guide (`ChCliContentDirection.cpp`) | 120 | 8 | what the arrow and the text on the screen do |
| Movement package | 21 | 16 | set-up |
| Tooltips and buff formulas (`Sd*.cpp`, `CombatBuff.cpp`) | 148 | 30 | making the text |

- The test script read every object of the types above; the counts in the first table are its result.

## For the owner, best first

| # | What Castlemist could do | Look at | Size |
|---|---|---|---|
| 1 | **Play a skill's effects at the right moment**: cast, muzzle, shot, hit, trail. Today they are one list | Fireball 5491, any rifle skill | medium |
| 2 | **Legendary weapons change the skill**: The Dreamer shoots unicorns. Pick the skin, see its shot | The Dreamer 4669, Quip, The Bifrost | medium, after 1 |
| 3 | **A PvE / PvP / WvW switch** for skill numbers and tooltip lines | Defense Field: 40 s and 35 s | small |
| 4 | **"What this buff does"** in plain lines | Fury 725, any food | small to medium |
| 5 | **Weapon glow with switches**: day and night, race, gliding | Sharur 7337, Spellfire Torch 9995 | medium |
| 6 | **Hide mount-only effects** in a character's skill preview | 4,997 effects | small |
| 7 | **The skill bar of a character**: choose profession, weapons, attunement, stealth; the right skills appear | thief with daggers, stealthed | medium to large |
| 8 | **Layers in the world view**: a list of a map's layers with a tick box, so festival props can be hidden | maps with a festival | medium |
| 9 | **"Only for ..." and "Needs ..." lines**: race, gender and profession on items and skins; expansion or unlock on recipes, vendors, maps | Electromagnetic Coat 5994: only Asura | small |
| 10 | **Mount skills as a readable list of steps** | any mount | medium, for the curious |
