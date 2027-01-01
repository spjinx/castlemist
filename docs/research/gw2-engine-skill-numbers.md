---
id: gw2-engine-skill-numbers
type: research
title: "How the game writes the numbers of a skill, a trait, a buff and an item (2026-12-30)"
topics:
  - professions-skills
  - archive-structures
confidence: high
validation: partially-validated
provenance:
  - The archive of 2026-12 - all 81,362 skills (type 64), 2,425 traits (77), 7,770 skill bars (65), 194 line definitions (377), 793 numbers of the game's rule table, texts in five languages
  - Static reading of the game program (Gw2-64.exe of 2026-12-20, read as a file; never run, never changed). Addresses are of that file, image base 0x140000000
  - Public web API v2, asked without a key and stored - 4,772 skills, 999 traits, 191 stat sets, 81 specializations, 9 professions, a random 4,000 items
implementation:
  - src/format/content_fields.cpp
  - include/castlemist/extract/skill_play.h
samples:
  - baseId:528464
  - fileId:102849
name: gw2-engine-skill-numbers
description: Every number of a skill, trait, buff and item tooltip - where it lies in the content, the formulas, the order of the lines, game modes, skill bars, and a recipe for a skill window without the web.
---

# How the game writes the numbers of a skill (2026-12-30)

**A full tooltip can be built from the archive alone.** We rebuilt the lines of 4,190 skills and
compared them with the public API: 20,827 of 20,828 lines are the same. Traits: 3,292 of 3,292. The
formulas for damage, weapon strength, armor and attributes are in the program and fit too.

The words are those of [gw2-proofs.md](gw2-proofs.md): **PROVEN** (read in the program, or a count
chance cannot give), **LIKELY** (with how likely), **OPEN** (with what would settle it). How types,
packs and pointers work is in [gw2-content-objects.md](gw2-content-objects.md). What a skill plays is
in [gw2-skill-effects.md](gw2-skill-effects.md). Names of fields are ours. Times are in ms.

## Summary

| Topic | Verdict | Evidence in one line |
|---|---|---|
| Lines of a tooltip: words, icon, values, order | PROVEN | 4,189 of 4,190 skills and 916 of 916 traits fit line by line |
| Numbers per game mode (PvE, PvP, WvW) | PROVEN | recharge 2,735 of 2,735; the API lists all modes together |
| Damage | PROVEN | read in the program; public numbers come out (armor 2,597, bare weapon 690.5) |
| Weapon strength, armor, shield | PROVEN | 1,227 of 1,229, 793 of 793, 70 of 70 items |
| Attributes by stat set, rarity, level | PROVEN | 1,886 of 1,886 numbers |
| What a buff changes | PROVEN (the numbers), LIKELY 95 % (a few rare kinds) | 18,220 changes read; Might, Burning, Regeneration as known |
| Food, runes, sigils, infusions | PROVEN | 50 of 50, 136 of 136, 6 of 8, 41 of 43 (the rest: line breaks) |
| Skill chains | PROVEN | 191 of 194 |
| Ammunition | PROVEN | charges and time per charge; the program reads them as such |
| Dual-wield bars | LIKELY 80 % | the field is read so, but only 25 of 49 fit the API |
| Ability +0x98 (9,666 skills) | OPEN | not read by any function of this area |

## What was checked against the API

| What | Fits |
|---|---:|
| Skills with every line equal | 4,189 of 4,190 |
| Lines of skills | 20,827 of 20,828 |
| Traits with every line equal | 916 of 916 (3,292 of 3,292 lines) |
| The trait a line needs | all (about 14,100) |
| Line that hides others ("overrides") | 1,848 of 1,848 |
| Words of a line | about 9,814 of 9,920 |
| Icon of a line | about 9,767 of 9,921 |
| Buffs named by skill lines (330): icon, name, text | 329, 301, 295 |
| Skill icons | 4,726 of 4,772 |
| Trait names, texts | 999, 951 of 999 |
| Weapon strength | 1,227 of 1,229 |
| Armor, shield defense | 793 of 793, 70 of 70 |
| Attribute budget (weapon, armor, trinket, back) | 2,173 of 2,175 |
| Attribute numbers | 1,886 of 1,886 |
| Stat set of an item | 1,911 of 1,911 |
| Recharge of a trait | 161 of 161 |

- **The one line that does not fit** is a buff on skill 56598. It is not in the archive.
- Buff names differ where the game has an older short name (Regen, Cripple, Blindness).
- The two weapons (77352, 77318) grow with the level of the character. The API gives one number.
- 25 items have a stat set that also adds a fixed buff. With it they fit.
- **Same order:** 3,532 of 4,190 skills. The API puts Range and Recharge first and keeps the stored order;
  the game sorts (see below).

**The API lists the lines of all game modes, one after the other, and does not say which is which.**
That is why a skill can have "Damage" twice there. It also leaves out the hits of a heal. The archive says
the mode of every line, so our tooltip can be better than the API's.

## The skill (type 64)

| Place | What |
|---|---|
| +0x2c | combo field: 0 Air, 1 Dark, 2 Fire, 3 Ice, 4 Light, 5 Lightning, 6 Poison, 7 Smoke, 8 Ethereal, 9 Water, 13 none |
| +0x30 | combo finisher: 0, 1 and 4 Blast, 2 Leap, 3 Projectile, 5 Projectile (20 %), 6 Whirl, 8 none |
| +0x34, +0x50 | name, icon |
| +0x38 bit 3 | the numbers are fixed: no attributes, no longer times |
| +0x38 bit 5 | "Breaks Stun" |
| +0x38 bit 19 | used at once: the corner shows no activation time |
| +0x58, +0x60 | 0 ability or 1 buff, and its part |
| +0x88, count +0x90 | the skill bars it is on |

**The ability part**

| Place | What |
|---|---|
| +0x4c | cost in the resource of the profession: initiative, energy, adrenaline, life force |
| +0x50 | LIKELY 80 %: endurance, percent of the most. 84 skills, none in the API |
| +0x54 | LIKELY 80 %: health, percent of the base health |
| +0x58 | radius |
| +0x90 | **recharge** |
| +0xa0, +0xa4 | **range**: least, most |
| +0xa8, count +0xb0 | details, 48 bytes each: +0 tooltip, +8 named values, +0x20 the same per game mode |
| +0xc0 | the skill bar it swaps in (46 skills: bundles, transforms) |
| +0xe8 | energy it takes while it is on (Vengeful Hammers −6), or percent of life force, or pages |
| +0xf0, +0xf8 | **ammunition**: charges, and time for one charge (420 skills) |
| +0x98 | OPEN. 9,666 skills |

**Other numbers in other modes.** Lists beside the part hold {mode, value}: +0x160 recharge (828 skills),
+0x100 for +0x50, +0x110 for +0x54, +0x120 cost, +0x130 upkeep, +0x150 range {mode, least, most}. In these
lists 1 is PvE, 2 PvP, 3 WvW. Of the skills in the API, 1,839 have some number that depends on the mode, 731
of them the recharge. Example: Frozen Burst (5487) recharges in 12 s in PvE and 15 s in PvP and WvW.

**The buff part**

| Place | What |
|---|---|
| +0x08 | most stacks |
| +0x0c | how it stacks: 1 time, the longest stays; 3 Regeneration; 4 stacks; 5 and 0 the others |
| +0x18 | 0 boon, 2 condition |
| +0x20, count +0x28 | entries, 64 bytes: +0 short text, +8 tooltip, +0x10 what it changes (count +0x18), +0x20 named values, +0x30 per mode |
| +0x30, +0x38 | recharge of a trait's inner effect, and per mode |
| +0x70 | longest time |

The text of a buff is its own short text. If it has none, the text of its tooltip. If that is empty too, the
game writes it from what the buff changes ("+30 Power").

## The lines of a tooltip

**The tooltip object** has the text at +0x34, the lines at +0x20, titled groups of lines at +0x10, traits whose
lines are added at +0x38, more tooltips to page through at +0x48 (43 abilities, 169 buffs), one that takes its
place at +0x58, and at +0x30 bits: 1 no evade line, 2 no range, 4 "Unblockable", 8 no recharge.

**A line** is 0x68 bytes:

| Place | What |
|---|---|
| +0x08 | its own words; else those of the definition |
| +0x20 | only with this trait |
| +0x28 or +0x30 | the definition (type 377) or its number |
| +0x38 | how many of the next lines it hides when it shows |
| +0x40 | values, 48 bytes each |
| +0x48 | kind, see below |
| +0x50, +0x58 | only with this access (69 lines) |
| +0x60 | game modes: 0 or 1 all, bits 2 PvE, 4 PvP, 8 WvW |

**The definition** (377, 194 of them): text +0x28, kind +0x2c, icon +0x30, place in the order +0x38. All 174
texts can be read in English, French, German, Spanish and Chinese.

**A value** starts with its type: 436 whole number, 439 number, 446 time, 64 skill or buff, 434 a word,
450 a **named value**, and **437 two whole numbers: at level 0 and at level 80** (not a percent). A named
value is looked up in the details of the skill: first in the table of the game mode, then in the common one.
A mode table is {modes, values, count}, 24 bytes. The most used is 12 (PvP and WvW: 1,337 skills). No name was
left without a value.

| Kind | Values | How it is written |
|---:|---|---|
| 0 | base, attribute, factor, exponent, multiplier, hits | heal or barrier: base + level^exponent × multiplier + attribute × factor, each part rounded, × hits |
| 1 | {level 0, level 80}, attribute | attribute by level |
| 2 | stacks, buff, time | "3x Burning(4s): text" |
| 3 | list of buffs (type 133) | one line for each |
| 4 | buff | only its name, as in "Removes ..." |
| 5 | distance | |
| 6 | base, attribute, factor, hits | attribute with a factor |
| 7 | number | quarters as ¼ ½ ¾ |
| 8, 9, 10 | percent | |
| 11, 12 | percent, number | |
| 13 | flat, factor, hits, weapon | **damage**, below |
| 14 | time | |
| 15 | combo field | a plain number, not a typed value |
| 16 | chance, finisher | the second is a plain number |
| 17 | from, to, percent | one attribute gives another |
| 18 | | words only |
| 19 | stacks, buff, skill for the icon, time | the time is the **fourth** value |
| 20 | skill | its recharge |
| 21 | | nothing |

**The order** (PROVEN, read in the program):

1. The groups with a title.
2. The lines of the skill and of its traits together, by the place in the definition.
3. For abilities only: Evade, Breaks Stun, Combo Field, Combo Finisher, Defiance Break, Range, Unblockable.
4. In grey: "This skill is unique per game mode", if it has other numbers in other modes.

The evade time is the sum of the evade steps of the animation (sequence file 528464). **Defiance Break** is
worked out from the control lines: Stun, Daze, Float, Knockdown give time / 10, at least 100; Launch 232;
Knockback 150. One special line sets the sum itself. The two values with "Launch" and "Knockback" are PROVEN by
their definitions; other special lines with +150 are not named.

Texts are patterns with holes: `%str1%: %str2%` (0xb986), `%name(%time s)` (0xc1da), damage with hits
(0x1fb3d), a time (0xc034). `[pl:"..."]` after a word gives its plural. `%%` is a percent sign.

**Counts.** 8,598 of 41,516 abilities have lines (33,055), and 1,990 of 39,846 buffs (5,217). Of the ability
lines 1,453 are for PvE only and 1,296 for PvP and WvW together; 3,138 need a trait.

## The formulas

**Damage** (PROVEN):

> damage = (weapon strength + flat) × Power ÷ armor × factor, at least 1, rounded, × hits

- Weapon strength is the middle of the weapon's least and most.
- Armor in a tooltip is always 2,597 at level 80: 1,223 + 1,374, two tables by level.
- A bare level 80 character has 1,000 Power.
- If the numbers are fixed (skill bit 3): flat × factor × hits.
- **No weapon in hand:** 690.5 at level 80. If the skill is on bars of exactly one weapon, that weapon's factor
  counts too.
- Sample: Fireball (5491), factor 1.4: 690.5 × 1,000 ÷ 2,597 × 1.4 = **372**. PvP and WvW: factor 0.666.

**Weapon strength** = item power of the level × weapon factor × rarity factor, less and more by the spread.
**Both ends are rounded up.** The level is the item's own (+0x4c), not the level you need to wear it; from fine
up it grows by 1 to 4 with the rarity. The item power table is at 0x1421f5370 (862 at level 80).

| Weapon | Factor, spread | Weapon | Factor, spread |
|---|---|---|---|
| Sword | 1, 5 % | Rifle | 1.15, 10 % |
| Hammer | 1.1, 6 % | Scepter | 1, 6 % |
| Longbow | 1.05, 8 % | Staff | 1.1, 6 % |
| Short bow | 1, 5 % | Focus | 0.9, 3 % |
| Axe | 1, 10 % | Torch | 0.9, 8 % |
| Dagger | 1, 3 % | Warhorn | 0.9, 5 % |
| Greatsword | 1.1, 5 % | Shield | 0.9, 6 % |
| Mace | 1, 6 % | Spear, speargun, trident | 1, 5 % |
| Pistol | 1, 8 % | Toys | 1, none |

Rarity factors, junk to legendary: 0.5, 0.65, 0.8, 0.85, 0.9, 1, 1.05, 1.05.

**Defense of armor** = item defense of the level (0x1421f51d0; 1,081 at level 80) × share × rarity factor,
rounded up. A shield has the share 0.05.

| Piece | Light | Medium | Heavy | Attribute share |
|---|---:|---:|---:|---:|
| Coat | 0.26 | 0.28 | 0.30 | 0.09 |
| Leggings | 0.16 | 0.18 | 0.20 | 0.06 |
| Gloves | 0.11 | 0.13 | 0.15 | 0.03 |
| Boots | 0.11 | 0.13 | 0.15 | 0.03 |
| Helm, also in water | 0.06 | 0.08 | 0.10 | 0.04 |
| Shoulders | 0.06 | 0.08 | 0.10 | 0.03 |

**Attributes of an item** = budget of the level × rarity factor × share of the piece × share of the stat set,
rounded, at least 1.

- Budget: types 252 (+0x30) and 391. 3,815 at level 80, 4,041 at 83.
- Other pieces: accessory 0.05, amulet 0.08, ring 0.06, back 0.02, gathering tool 0.05, one-hand weapon 0.08,
  two-hand weapon 0.16.
- Stat set (type 37): +0x30 {attribute, share}, +0x50 a buff it adds.
- Where the item names its stat set: weapon +0x60, armor +0x38, back and trinket +0x28, upgrade +0x10 (all in
  the item's part).

**Attributes of the character at level 80**

| What | Formula |
|---|---|
| Critical chance | 5 % + (Precision − 1,000) ÷ 21 |
| Critical damage | 150 % + Ferocity ÷ 15 |
| Time of boons | + Concentration ÷ 15 %, at most twice as long |
| Time of conditions | + Expertise ÷ 15 %, at most twice as long |
| Health | 6,580 × factor of the profession + Vitality × 10 |

The health factors are in the profession (type 315): +0xac PvE, +0xb0 PvP, +0xb4 WvW. 1.4 for Warrior and
Necromancer, 0.25 for Guardian, Thief and Elementalist, 0.9 for the rest.

A tooltip does **not** count critical hits. Its damage is the plain hit.

## Buffs: what they change

A buff holds a list of changes, 0x48 bytes each: kind, how it is worked out, two or three numbers, the game mode,
and conditions (a trait, another buff, a target). There are 18,220.

| How it is worked out | Buffs' changes |
|---|---:|
| a fixed number | 16,622 |
| grows with the level | 684 |
| level and Healing Power | 255 |
| level and Condition Damage | 169 |
| level and Power | 38 |
| others | 452 |

Boons and conditions, for one stack at level 80 (L = level, CD = Condition Damage, HP = Healing Power):

| Buff | Skill | What it does |
|---|---:|---|
| Might | 740 | Power and Condition Damage 5 + 0.3125 L = 30, up to 25 stacks |
| Fury | 725 | critical chance +25 % in PvE, +20 % in PvP and WvW, at most 30 s |
| Protection | 717 | strike damage taken −33 % |
| Resolution | 873 | condition damage taken −33 % |
| Regeneration | 718 | each second 5 + 1.5625 L + 0.125 HP = 130 |
| Swiftness | 719 | speed +33 %, at most 60 s |
| Vigor | 726 | endurance +50 % |
| Quickness | 1187 | skills +33.3 % faster |
| Alacrity | 30328 | recharge +25 % faster |
| Bleeding | 736 | 2 + 0.25 L + 0.06 CD = 22 |
| Burning | 737 | 7 + 1.55 L + 0.155 CD = 131 |
| Poison | 723 | 3.5 + 0.375 L + 0.06 CD = 33.5, healing −33 % |
| Torment | 19426 | PvE 2 + 0.25 L + 0.06 CD = 22 |
| Confusion | 861 | PvE 1.25 + 0.2125 L + 0.05 CD = 18.25, and 3.24 + 0.1625 L + 0.0325 CD for each skill used |
| Vulnerability | | damage taken +1 % each |
| Weakness | | endurance −50 %, half of the hits are weak |
| Crippled, Chilled, Immobilized | | speed −50, −66, −100 %; Chilled also recharge −66 % |
| Slow | | skills −50 % |

Stability, Aegis and Resistance have no numbers of this kind: the server does their work.

**What makes a skill's numbers other than the base:**

- **Traits.** A line with a trait shows only with that trait and may hide the lines after it. Traits can also add
  whole lines. A trait's own lines are in the tooltip of the buff it gives. The way there: +0x40 of the trait
  leads to a pointer, and that to the buff. +0x48 is no count: it is 0 for most traits that have lines.
  The text of 45 traits (no text at +0x68) is there too.
- **Runes.** Part +0 leads to type 238, with a {buff, text} for each step.
- **Sigils, infusions, jewels.** A buff.
- **Food.** Its part is a normal line of kind 2: stacks, buff, time.
- **The words of a buff.** The game takes the short text of its own if there is one. An item asks for the long text
  next (`SdFact.cpp`, 0x140897900, a flag of the caller). The rest is worked out from the changes.
- **Relics.** A buff too, as far as we looked. What starts it is OPEN.

All of them are buffs in the end. So one buff reader shows them all.

## The name and picture of an item

Checked with 161 items in five languages and 4,000 in English.

- An item of its own name has its text at +0x80. When that is 0, the name is the text of its skin (type 66, +0x68).
- Such a text has holes: `%str1%%str2%Krytan Greatsword%str3%%str4%`. Hole 1 is the word of the stat set (type 37,
  +0x2c), hole 4 the word of the upgrade it comes with (its part +8). The holes stand where the language wants them.
- The word of the stat set has forms, and the name says which: `[F]`, `[N]`, `[P]`, `[PM]`, `[PF]`.
- Skin +0x50 bit 4: no word of the stat set. Bit 5: no word of the upgrade. Item +0x38 bit 9 hides the word of the
  upgrade too, but only for a name of its own or a skin with bit 4.
- The buff a stat set adds counts into the same lines: 125 Toughness and +32 show as +157 Toughness (item 39269).
- The upgrade is at +128 of the part of a weapon, +88 armor, +72 trinket and back.
- The picture is that of the skin (+0x58) when there is one, else that of the item (+0x40).

## Skill bars, chains, flips, swaps

**A skill bar** (type 65; the game says palette) has groups {profession, slot, skills}. +0x40 is its kind: 0
bundle or transform, 1 elite, 2 weapon, 4 heal, 6 pet, 7 profession, 9 utility, 10 toolbelt. +0x44 is the weapon.
Slots: 0 elite, 2 heal, 3 to 7 the weapon skills 1 to 5, 8 pet, 9 to 13 the profession skills 1 to 5, 17
utility. Kinds 3, 8, 12 and slots 18 to 28 are OPEN.

One slot has many skills. Each has its rules (0x70 bytes):

| Place | What |
|---|---|
| +0x08 | only while this buff is on |
| +0x14 | 0 on land, 1 in water |
| +0x24 | state of the profession: 1 Fire, 2 Water, 3 Air, 4 Earth, others for legends; 0x17 any |
| +0x30 | **the skill before it in the chain** |
| +0x40 | needs this trait |
| +0x48, +0x4c | weapon in the main hand and the other hand |
| +0x50 | needs this specialization |
| +0x68 | the skill whose place it takes |

- **Chain** (Sword 1, 1, 1) and **flip** (a skill that turns into another) are both +0x30. The game shows one
  tooltip for each skill of the chain, 10 pixels apart, the current one bright.
- **Weapon swap** changes the bar, not the skill. There is no field for it on the skill.
- **Transform, bundle, kit:** ability +0xc0 leads to the new bar.
- **Mounts** (type 298): +0x70 is a skill for 284 of 509. The rest of a mount's bar is in type 65.
- **Ammunition:** ability +0xf0 and +0xf8. The recharge (+0x90) is then the short wait between two uses.

## Only the server knows

- The real damage of a hit: the armor and buffs of the foe, the critical roll.
- Whether a buff or trait condition holds in a fight.
- When a rune, sigil or relic starts.

The client works out the tooltip from its own character alone.

## What a skill window needs

**One. Read once:** the 194 line definitions, the rule tables by level, the weapon and armor factors above, the
patterns, and the texts of the chosen language.

**Two. Let the user choose** the game mode (PvE, PvP, WvW), and later the level, Power, Healing Power, Condition
Damage and weapon. Start with level 80, 1,000 Power, no weapon, PvE.

**Three. A skill:**

1. Take the details of the ability, its tooltip and named values. Lay the values of the mode over the common ones.
2. Drop the lines of other modes. Keep a line with a trait only if the trait is chosen, or show it apart, grey.
3. A line that shows hides the next ones, as many as +0x38 says.
4. Write each line by its kind, sort by the definition.
5. Add the closing lines. Put cost, ammunition and recharge (of the mode) in the top right.
6. Under it: the chain and flips, the bars it is on, the buffs it gives as links.

**Four. A trait:** name, tier, text. Then the same steps with each skill the trait names.
**Five. A buff:** name, icon, text, then its changes, its most stacks and longest time.
**Six. An item:** strength or defense, attributes by stat set, then upgrades as buffs, food as a line of kind 2.

**Samples** (level 80, 1,000 Power, no weapon, PvE)

| Sample | What must come out |
|---|---|
| Skill 5491 | Fireball. Damage 372, Burning(1s), Number of Targets 3, Radius 180, Range 1200, grey mode line |
| French | Boule de feu. Dégâts, Brûlure(1s), Nombre de cibles, Rayon, Portée |
| German | Feuerball. Schaden, Brennen(1s), Anzahl der Ziele, Radius, Reichweite |
| Spanish | Bola de fuego. Daño, Quemadura (1 s), Número de objetivos, Radio, Alcance |
| Chinese | 炽热火球. 伤害, 燃烧（1秒）, 目标数, 半径, 范围 |
| Skill 5487 | Frozen Burst. Recharge 12 s, in PvP and WvW 15 s |
| Trait 1657 | Burst Mastery. Damage increase 15 % or 7 % by mode, adrenaline 33 %, Swiftness 3 s |
| Buff 737 | Burning, Brûlure, Brennen, Quemadura, 燃烧. 131 each second |
| Buff 740 | Might, Pouvoir, Macht, Poder, 威能. +30 Power, +30 Condition Damage |
| Item 14684 | Knight's Krait Harpoon Gun. Strength 802 to 886, Toughness 211, Power 151, Precision 151 |
| Item 35999 | defense 314 |

**Languages.** All words of the lines are open in the five languages. Korean text is not in this archive. Of the
4,772 skills in the API, 2,960 names are open in the archive and 1,729 are locked (the rest have none). A locked
name stays locked: the window shows "Locked" and still has every number, icon and line.

## Compared with Castlemist today

| Today | Where | What is missing or wrong |
|---|---|---|
| Damage is a bare factor | `src/format/content_fields.cpp:617` | the number, the flat part |
| Heal shows base and factor | `src/format/content_fields.cpp:591` | level part, hits, the sum |
| Time of a buff line of kind 19 | `src/format/content_fields.cpp:599` | it is the fourth value, not the third |
| Kinds 1, 6, 10, 11, 12, 17 | same function, `default` | "Line of kind N" |
| Combo field, finisher words | `src/format/content_fields.cpp:672` | Air, Ethereal; finishers 1, 4, 5 |
| Value type 437 is read as a percent | `kVPercent`, same file | it is a pair by level |
| Game modes | nowhere | all lines look the same; recharge is only the common one |
| Ammunition, upkeep, stun break | nowhere | |
| What a buff changes | nowhere | |
| Item strength, defense, attributes | nowhere | |
| Skill preview | `src/ui/shell_anim_skill.cpp` | plays the skill, has no numbers |

## For the owner, best first

| Nr | What you would get | Try it with | Work |
|---:|---|---|---|
| 1 | **A real skill tooltip** in the skill preview and in Game content: damage, heal, times, buffs, order as in the game | Fireball 5491 | medium |
| 2 | **A switch PvE, PvP, WvW** that shows what changes. The web pages do not say it so clearly | Frozen Burst 5487 | small, after 1 |
| 3 | **Buffs with their numbers**: what Might or Burning does, stacks, longest time | 740, 737 | small to medium |
| 4 | **Item numbers**: strength, defense, attributes for any level, rarity and stat set | 14684, 35999 | medium |
| 5 | **Traits with their lines**, and which skills they change | Burst Mastery 1657 | small, after 1 |
| 6 | **Chains and bars**: see the whole weapon bar of a profession, play the chain in the preview | Elementalist staff | medium |
| 7 | **Sliders** for Power, Healing Power, Condition Damage: the numbers follow | Fireball, Burning | small, after 1 |
| 8 | **Compare two skills**, or search "all skills with a Water field" | | medium |
| 9 | Runes, sigils, food as text | any rune | small, after 3 |
| 10 | Fix the small faults in the table above | | small |

## Open

| Question | What would settle it |
|---|---|
| Ability +0x98 | a function outside this area that reads it |
| +0x50 endurance, +0x54 health | use such a skill (Signet of Undeath) and watch the bars |
| Other-hand field of a bar: 25 of 49 fit | compare by hand with a Thief in the game |
| Bar kinds 3, 8, 12; slots 18 to 28 | the names of the bars |
| Relics | read their part |
| 11 skills with ammunition in the API and none in the archive | probably a newer or older game build |
| Names of the few unknown special control lines | the same |

## How it was read

The area has 197 functions: 148 of the folder `SkillDescription` and 49 of `TtSkill`. **All 197 were read.** Many
are window and list code. About 40 helpers outside were read too (rule tables, damage, buffs, timing). The item
window (54 functions) was only looked over: its numbers are proven by the counts above, the order of its rows is
not. The scripts are not kept.

| Function | What it does |
|---|---|
| 0x140895040 | builds all lines of a tooltip and puts them in order |
| 0x140897900 | writes the text of a buff line |
| 0x140898550 | damage |
| 0x140892b90 | adds up what the character's own buffs change of one kind, for example the cost |
| 0x1408c1c80 | the skill tooltip with its chain |
| 0x1408c3450, 0x1408c3560 | may this entry of a bar show |
| 0x1408a03c0 | timing from the animation |
| 0x1421f5370, 0x1421f51d0 | item power and item defense by level |
| 0x1421f44d0, 0x1421f4670 | the two parts of a foe's armor by level |
| 0x14227fe60, 0x142280030 | weapon factors and spreads, rarity factors |
