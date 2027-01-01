---
id: gw2-skill-effects
type: research
title: "gw2-skill-effects"
topics:
  - professions-skills
  - visual-effects
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
name: gw2-skill-effects
description: "How GW2 skills reach their visual effects in the cntc content datastore (type-183 effect objects), measured on Firebrand; mantras, tome bundles, and the unreferenced effects"
metadata:
  type: project
---

Measured 2026-10-22 on the live dat with `gw2dat_cli cgraph` (content-graph walk; modes
`--content-type/--content-id [--depth --reverse]`, `--prefix NS.`, `--files A,B`,
`--find HEX`, `--hex-of CODENAME`). Firebrand is the worked example.

## Objects

| type | what | evidence |
|---|---|---|
| 64 | skill (also boons/conditions: 717, 718, 719, 720, 721, 725, 726, 727, 736–743, 873, 1122, 1187 are boon/condition skills, not in the public API) | dataId @+40 = API id |
| 183 | **effect**. Optional AMSP sound + optional MODL. dataId = a small `kind` | 64 skill → 183 at +184/+216/+248/... |
| 65 | skill bar / profession table. Guardian 253 = every spec's virtues; tome bars 5887/5890/5979 | slots every 112 bytes from +192 |
| 35 | item. Each **tome is a bundle item**: +176 → skin 7532, +264 → its type-65 chapter bar, +272 → a type-37 object | Bp5rI namespace |
| 77 | buff / trait-like (icon + back-ref to a skill at +136) | |
| 377 | skill fact (icon) | tmGkI namespace |

Effect object layout: 16-byte GUID @+0, type @+16 (0xb7), uid @+20, dataId (`kind`) @+40.
`kind` values seen: **1** = group (refs to child effects at +112, +120), **5** = no files,
**6** = model and/or sound, **10** = model+sound (a shared weapon-swing effect, 57192),
**11** = no files, **0** = sound only. Names for these are not known; record the numbers.

**Amendment 2026-12-29.** The slots at +184, +216, +248 are one list: the skill's +64 points to it
and +72 is its count. Where the animation, range, recharge and effects are:
[What a skill plays](gw2-content-objects.md#what-a-skill-plays).

Codename namespaces: `Bp5rI.` = Firebrand skills (137 type-64 objects, plus bundle items,
bars), `Bmt2N.` = Firebrand effects (68 type-183 objects, namespace index 3349).

## Mantras

Every Firebrand mantra has the same shape (Mantra of Solace 41714 shown):

- +232 → a "Mantra Active Skill" helper (68678) that lists the charges again;
- +736 → the first charge skill (41475 Restoring Reprieve) — **no effect of its own**;
  its visuals are the boons it applies (717 Protection, 873, 743 Aegis → effect 57178);
- +744 → the final charge (42960 Rejuvenating Respite) → effect **1764310**, shared by all
  six mantras' final charges;
- a 624xx group object (62463) → charge 1, charge 2 and a third skill (45141) carrying
  effect **1764482** twice (no sound), shared by all six mantras.

Mantra of Flame is shifted by 32 bytes (+264/+768/+776/+784) and has its own effect
1764358 at +184 (shared with Flame Rush).

## Tomes

Tome of Justice 44364 (+ its twin 68647) → effect 1764329 (9 clouds, 19 emitters, 1 light,
**one 660-triangle mesh = the floating book**). Resolve → 1764313, Courage → 1764322.
Chapters are NOT linked from the tome skill: they live on the bundle item's type-65 bar
(Justice 5887: 41258, 40635, 42449, 41169, 40015, 42898). Chapter skills mostly have no
effect object (41258 Searing Spell: none anywhere in its graph); 42898 → 296840.
Skin 7532 resolves only to a 1 KB DXT3 texture (64430), not a model.

## Unreferenced effects

51 of the 68 `Bmt2N.` effect objects (28 distinct effect models in the Firebrand fx
range 1764294–1764500; 16 copies of 1764358) are referenced by **nothing found**:

- no local/external pointer from any cntc object (all 32 packs);
- no trackedReferences (array 8; it parses cleanly — every target is an object start —
  but only targets types 64 and 0);
- their GUID occurs only in the object itself (all cntc content, anic, the 72 human-male
  animation banks, Gw2-64.exe);
- their uid and codename occur nowhere else; rootIndex is 0xFFFFFFFF for every effect.

The exe explains why (next section): the client also plays effects by a u32 id that it
receives at runtime.

## How the client reaches effects (Ghidra, 2026-10-22)

Static read of `Gw2-64.exe` (project `~/gw2re`, scripts in `tools/ghidra/`). The client
code lives in `Gw2\Game\Effect\Cli\`: `EfCliContext`, `EfCliEffect`, and one class per
effect type (`EfCliEffectCompound`, `...Model`, `...Audio`, `...Decal`, `...Material`,
`...PostProc`, `...ShakeSpring`). They match the `kind` numbers: proven since, see the amendment of
2026-10-28 below.

Every place the client fetches an effect by id calls the content store's lookup with
**type 0xB7 (183) and a u32 id** (27 sites, 23 functions). The ones that matter:

- **`EfCliMsg.cpp`: two server-message handlers.** The message holds a count byte (+2) and
  an array of u32 effect ids (+3). Each id is looked up as type 183 and handed to the
  effect context (vtable +0x58 in one handler, +0x80 in the other). **The server names
  effects by id**, so a skill-to-effect link that only the server knows never appears
  in client data.
- **`AnmlAnimTriggers.cpp`: the animation-trigger listener** (assert text `effectDef`).
  It looks up an effect id in a runtime hash map at listener+0x58 (12-byte entries
  `{key, effectId, valid}`), keyed by a u32 from its owner (vtable +0x218), then plays
  the effect. No function with an AnmlAnimTriggers assert fills that map, so it is
  populated elsewhere at runtime.
  **Corrected 2026-12-30:** this map is not about skills. The key is the ground's number and the map is
  a list of dust effects from the content packs (type 402). It belongs to a step:
  [gw2-engine-character-effects.md](gw2-engine-character-effects.md).
- Also: `AvCharEffect.cpp`, `AvGadgetContainer.cpp`, `MslCliMissile.cpp` (missiles),
  `EvtCliEvent.cpp`, `CnUtil.h`.

Conclusion: the 51 unreferenced Firebrand effects are almost certainly played by id,
through server messages and/or the animation-trigger map. That id appears nowhere in
client content (the uid search found only the object itself), so **the skill-to-effect
pairing for them is not recoverable from client files**. Recovering it would take
watching live traffic, which this project does not do (static analysis only). For the
port: pair them with skills by eye, or offer them unpaired.

## Names from Elite Insights (no game needed)

Elite Insights' `GW2EIEvtcParser/ParserHelpers/GUIDs/EffectGUIDs.cs` names effects by
**the same 16 raw GUID bytes as an effect object's +0** (`FirebrandTomeOfJusticeOpen` =
`D573910F…` = `Bmt2N.a7wVK`, model 1764329). The community built that table from arcdps
combat logs, which record each effect a client plays together with its GUID. Matched
2026-10-22: **21 of the 68 Firebrand effects**, 14 of them orphans:

- every mantra's **Cone** (its own model each: Flame 1764377, Liberation 1764382, Lore
  1764387, Potence 1764394, Truth 1764404; Solace's cone uses 1764358 and its *Symbol*
  1764399) and **Symbol** (mostly 1764358);
- tome chapters: ScorchedAftermath2 1764457, ShiningRiver1 1764474, StalwartStand2
  1764441, ValiantBulwark 1764345;
- the three tome openings, and Symbol of Vengeance (normal + Writ of Persistence).

The other 37 (Tome of Justice's chapters among them) aren't in EI: it only lists effects
it uses for its own mechanics.

## Pairings from arcdps logs (2026-10-22)

Three golem logs recorded by the user (arcdps build 20261021). Casts are statechange 67
`ANIMATIONSTART`. Instant skills (mantra charges) leave no cast event, but the buff each
one applies shows up as statechange 69 with a `Bp5rI.` skill id (e.g. Solace 45447,
Potence 44187, Truth 43653, Lore 44988, Liberation 46651). Effects are statechange 60
(ground) or 62 (agent), and 46 maps each content id to the object's GUID. The log's skill
table also names the skills the API lacks (all the chapters).

Every chapter played the same effect in both of its casts (◆ = an effect no client data
references):

| tome (open effect) | slot | skill | effect → model |
|---|---|---|---|
| Justice (1764329) | 1 | 41258 Searing Spell | ◆ Bmt2N.6V01V → 1764455 |
| | 2 | 40635 Igniting Burst | ◆ Bmt2N.wVI2c → 1764407 |
| | 3 | 42449 Heated Rebuke | ◆ Bmt2N.ue/3G → 1764300 |
| | 4 | 40015 Scorched Aftermath | ◆ Bmt2N.tppFs + ◆ Bmt2N.Ywrtv → 1764457 (+ EI ScorchedAftermath1, another namespace) |
| | 5 | 42898 Epilogue: Ashes of the Just | content-linked 296840; plus a shared GUID EI calls "MirageCloak" (all three epilogues) |
| Resolve (1764313) | 1 | 45022 Desert Bloom | ◆ Bmt2N.oXZPA → 1764465 |
| | 2 | 40679 Radiant Recovery | ◆ Bmt2N.gpVwr → 1764409 |
| | 3 | 45128 Azure Sun | ◆ Bmt2N.xzBkM → 1764302 |
| | 4 | 42008 Shining River | ◆ Bmt2N.GiTDx → 1764474 (+ EI ShiningRiver2) |
| | 5 | 42925 Epilogue: Eternal Oasis | "MirageCloak" only |
| Courage (1764322) | 1 | 42986 Unflinching Charge | ◆ Bmt2N.08tc7 → 1764436 |
| | 2 | 41968 Daring Challenge | ◆ Bmt2N.EmMs4 → 1764411 |
| | 3 | 41836 Valiant Bulwark | ◆ Bmt2N.LOKCN → 1764345 |
| | 4 | 40988 Stalwart Stand | ◆ Bmt2N.03a1Y → 1764441 (+ EI StalwartStand1) |
| | 5 | 44455 Epilogue: Unbroken Lines | "MirageCloak" only |

Mantras (each charge plays one cone + one ground symbol): Solace cone 1764358 + symbol
1764399; Potence 1764394 + 1764358; Truth 1764404 + 1764358; Lore 1764387 + 1764358;
Liberation 1764382 + 1764358; Flame 1764377 + 1764358 (fourth log).

Core Guardian skills in the fourth log play core-namespace effects: Spirit Weapons (Sword
of Justice, Hammer of Wisdom) → 7qs8v.l5vNO / 1762377, played by the spirit-weapon agent;
sword Strike and Binding Blade → 57319/57323 + 57187/57188; Symbol of Resolution → a kind-8
effect with no model. Most axe and greatsword swings log no effect event at all. Their
visuals come from the skill's own content links (e.g. Core Cleave → 1764343) and from
missiles (statechanges 57–59, 78; read in [gw2-engine-effects](gw2-engine-effects.md), not yet by
our log reader).

Still unseen orphan models: 1764341, 1764452,
1764454, 1764462, 1764464, 1764477, 1764479, 1764494, 1764500, and the core-range
57435, 54214, 55354. These are probably Mantra of Flame and Firebrand traits.

## Exporting (skillfx-export)

```
gw2dat_cli skillfx-export --template dumps/packfile/gw2_packfile.json --dat <Gw2.dat> --index <gw2_index.db>
    --seed 44364,41714 --logs "<arcdps.cbtlogs>/Standard Kitty Golem (16199)" --ei EffectGUIDs.cs --out <dir>
```

First run (2026-10-22, all four golem logs): namespace `Bp5rI.` = 137 skills, 49 pairings,
51 effect models exported (0 failed), 27 effects still unlinked. Tome of Justice:
`skills/44364-tome-of-justice/` → `shared/1764329.glb` + sidecar (9 clouds / 19 emitters), and
its pages 41258 → 1764455, 40635 → 1764407, 42449 → 1764300, 40015 → 1764457 (arcdps), 42898
→ 296840 (content). `evtc-pairs` (same flags, no `--out`) prints just the pairings.

- A GW2 patch moves cntc entries: re-index after one, or cross-pack refs break (2026-10-22's
  patch broke them with the 10-15 index).
- Many effect models are particles only. They export through
  `GltfExportOptions::allowEffectsOnly` (materials, textures and sidecar, no meshes).
- Pairing picks, for each use of an effect, the candidate skill seen with that effect most
  often (ties go to the cast). A chapter's effect coincides with a buff it applies, and a
  mantra charge's with axe auto-attacks.
- One model can belong to several effect objects (1764407: `zivX5`, `wVI2c`), so
  "unlinked" is per effect, not per model.

The content map (`cmap::users_of`) can't see type-183 users: it keys objects by
(type, dataId) and effect dataIds repeat. Use `cgraph --files`.

## Amendment 2026-10-28: effect kinds are client classes

Read in the `gw2re` Ghidra project (2026-09 build). `EfCliContext`'s factory `FUN_141345920`
switches on the effect object's dataId (+0x28 = +40, the `kind`) and allocates one class each:

| kind | class (source file) | object bytes | constructor |
|---|---|---|---|
| 0 | Audio | 0xd8 | 0x141349a00 |
| 1, 11 | Compound | 0xa0 | 0x14134ab70 |
| 2 | Decal | 0x80 | 0x14134cc00 |
| 3 | EfCliEffectMaterial.cpp, class A | 0x108 | 0x14134d2f0 |
| 5 | EfCliEffectMaterial.cpp, class B | 0xe0 | 0x14134d8d0 |
| 4, 6, 10 | Model | 0x210 | 0x141350a10 |
| 7 | PostProc | 0x88 | 0x141354f70 |
| 8, 9 | EfCliEffectShakeSpring.cpp (two classes; both skipped when client setting 0x49 is on) | 0xa8 / 0x90 | 0x1413554c0 / 0x141355bb0 |

anything else asserts (EfCliContext.cpp line 0x356). **How the class is known:** each constructor
installs a vtable that sits in .rdata just before its source file's name string (the Model
constructor also asserts with "EfCliEffectModel" itself); the order is the files' alphabetical
order. The data agrees (census below): every Model kind carries a MODL, Decal an AMAT, Audio an
AMSP, Compounds point at effects. The object keeps a pointer at **+0x30** to its kind's data;
the context walk `FUN_141347ca0` follows children for kinds 1 and 11 (11: two lists, at +0 and
+0x10 of that data), one effect ref at +8 for kind 3, a resource at +0x18 (kinds 4, 6) or +8
(kind 10).

**Census** (`gw2dat_cli fx-census --what effects`, live dat 2026-10-28): 46,356 effect objects.

| kind | class | objects | sizes (min / median / max) | files | refs |
|---|---|---|---|---|---|
| 0 | audio | 6194 | 152 / 152 / 184 | +112 AMSP (5363) | +120 → type 107 (5867) |
| 1 | compound | 5412 | 144 / 160 / 344 | — | +112, +120, … +168 → effects |
| 2 | decal | 27 | 200 / 208 / 208 | +128 AMAT (27) | |
| 3 | material A | 33 | 176 | — | +104 → an effect (33) |
| 4 | model | 427 | 184 / 264 / 464 | +120 MODL, +136 AMSP | local only |
| 5 | material B | 2271 | 240 / 952 / 4856 | rare | many local |
| 6 | model | 30630 | 272 / 272 / 288 | +120 MODL (all), +104 AMSP | +72 → effect (1142) |
| 7 | postproc | 65 | 192 | — | |
| 8 / 9 | shakespring | 129 / 75 | 184 / 160 | — | |
| 10 | model | 155 | 192 / 200 / 208 | +104 MODL, +136 AMSP | |
| 11 | compound | 938 | 160 / 184 / 224 | — | +128 … +176 → effects |

`skillfx::find_effects` now expands kind 11 like kind 1 (it dropped kind-11 trees before), and
every exported effect carries `class`. Per-class field layouts (what a decal, material or
shake object holds) are the next read: the per-field value census is in the command's output.

## Amendment 2026-12-30: the fields of each kind are read

[gw2-engine-effects](gw2-engine-effects.md) has the fields of every kind, the flags, and the rule of a
shot. What it changes here:

- "Per-class field layouts are the next read" is done.
- The class of each kind is proven by the whole code of the player, not only by the file order.
- The addresses in the amendment of 2026-10-28 are those of the build of 2026-09. In the build of
  2026-12-20 the factory is `0x141358e20`; the constructors are `0x14135cff0` (0), `0x14135e160` (1, 11),
  `0x141360240` (2), `0x141360930` (3), `0x141360f10` (5), `0x141363e00` (4, 6, 10), `0x141368280` (7),
  `0x1413687d0` (8) and `0x141368ec0` (9).
- Kind 3 is not a material: it is a repeater that starts its child again and again. "material A" in the
  tables above is only the name of its source file.
- Kind 11 is not the same as kind 1. Its two lists are one for friends and one for foes; the game plays
  one of them, `skillfx::find_effects` puts them together.
- A kind-6 object's reference at +72 is its stand-in, not a child.

## When and where a skill's effects play

Added 2026-12-30 for the Skill preview (`skillfx/skill_book.h`, `skillfx/skill_timeline.h`). Every entry of a
skill's effect list (+64, 32 bytes) says it by itself:

| Place | What |
|---|---|
| +0 | the effect |
| +8 | the body the far end is on, for an effect that reaches to one: 0 none, 1 the caster's, 2 the other one's |
| +16 | the name of the far end's point there. The effect's own point is where it sits |
| +24 | one bit: where |
| +28 | one bit: when |

**When.** The marks of the skill's animation say it. Counted over 573 weapon skills with the wiki's number of hits:

| Mark | Meaning | How sure |
|---|---|---|
| 0 | the cast is over | PROVEN |
| 1 | the skill goes off. A volley has one for each shot | LIKELY |
| 3 | a hit: one mark for skills with one hit, two for those with two | LIKELY |
| 4 | a hit when it is in the middle of a streak (Hundred Blades: eight of them, then one 3 = nine hits). Else unknown | LIKELY |
| 5 | not a hit: an auto attack with one hit has three to five after it | what it is: OPEN |
| 7, 8 and 9, 10 | the streak of the main and the off hand begins and ends | LIKELY |

Without mark 1 we take the first hit.

| Bit | Moment |
|---|---|
| 0x80000, 0x100000 | the cast begins: on the body, on the main hand's weapon. Stays until the cast ends |
| 0x8, 0x20, 0x80 | the skill goes off: body, main hand, off hand. Plays once |
| 0x10, 0x40 | the same on body and main hand, but stays until the cast ends |
| 0x100, 0x200 | a hit on the target, a critical hit |
| 0x400 | a hit, seen on the attacker's weapon |
| 0x2000, 0x4000 | the shot itself, and where it lands |
| 0x8000, 0x10000 | the two streaks of the main hand's weapon |
| 0x20000, 0x40000 | the same two for the off hand |
| 0x1, 0x200000, 0x400000 | a boon or condition is on: on the body, the main hand's weapon, the off hand's |
| 0x4 | its first stack |
| 0x2, 0x800, 0x1000, 0x800000 | OPEN. 107 effects of the player skills |

**Where.** The table is in [gw2-engine-character-effects.md](gw2-engine-character-effects.md), part 3. In short: all go
along with the effect's own point, but 0x8 (at the edge of the body, looks at the other one) and 0x2 (at the edge of the
other one, looks back). Those two are put down once. A weapon's moments are always on the weapon.

**Friends and foes.** An effect of kind 11 has two lists. 74 player skills have an effect that not everybody sees, nearly
all for areas on the ground.

**The edge of an area.** Effects with flag 0x1 (+56) mark it: 182 player skills. The model is a ball as large as the area
(53802: 60, 53798: 120, 53806: 240; 2476931 to 2476935 for combo fields). Its shader reads the depth of the scene and
shows the ball only where it cuts the ground, so you see a ring. `areasa` is white, for friends; `arease` is red, for
foes. The preview has no ground in its depth, so it draws the ring itself, in the mean colour of the ball's texture. That
flag 0x1 means just this is LIKELY; nearly all models that have it are such balls.

**The aiming circle.** The ability part has the picture of the circle at +0x60 and the one for a bad spot at +0x68, both
files. The circle fills the picture. Of 389 player skills that aim at the ground 71 have none and get the usual one;
which file that is we did not look up, so the preview draws a green line there. The radius is at +88, the ranges at +160 and +164. At +0xc8 a
model can take its place; none of the 389 does that.

**Chains.** The ability part lists the next skills at +56 (count +64). A list that leads back to its start is a
chain. Skill bars (type 65) name every hit in the same slot.

**Values with a name.** The details (+168) hold 64-byte rows with a plain name: "Missile Velocity", "MissileType",
"TimeBetweenLaunches", "Damage Type" and more. Type 183 rows name effects that the game's server starts. When it does
is not in the files.

**Shots.** The point a shot leaves from is at ability +0x78: a name, then 0 body, 1 main hand, 2 off hand, 3 mount.
It leaves at each mark 1, or at the marks 3 when there are more of them. Few skills name their speed; for the others we take the middle of those that do:
1500 inches a second from the main hand, 1800 from the off hand, 800 from the body. Paths: 1 an arc, 4 straight, 2, 8
and 32 along the ground, 16 and 64 a circle.

**Not known from the files:** how far a leap goes, when a server effect starts, how long a field on the ground stays,
which of a creature's skills a player's form uses.

**Beams, streaks, glows, shakes, pictures on the ground** are played since 2026-12-30. The rules are in
[gw2-engine-effects.md](gw2-engine-effects.md), "The kinds, field by field", and
[gw2-engine-cameras.md](gw2-engine-cameras.md), part 3.

## The skill bar

Added 2026-12-30 for the bar in the Skill preview (`skillfx/skill_bars.h`). How a choice is laid out and that the first
one that fits wins: [gw2-content-rules.md](gw2-content-rules.md#5-which-skill-sits-in-a-slot-type-65). Here is what the
numbers mean, and where each bar comes from. Read off the packs and checked with the public API.

**Places.** 0 elite, 2 heal, 3 to 7 weapon skills, 8 a pet's skill, 9 to 13 F1 to F5, 17 a utility. In another body 18
is the heal, 19 to 21 the utilities, 22 the elite. A slot has a profession (0 for everybody); the profession's own slot
goes first.

**Which bar.**

| Part | Bar |
|---|---|
| weapon skills | kind 2 (+64) with that weapon (+68). A type has more than one; the players' has slots for the most professions |
| F1 to F5 | a type 150 object names it at +56, one for eight professions; a revenant has one for each legend |
| heal, utility, elite | 667 bars of one slot. The skills a profession learns are at +136 of type 315, those of a people at +48 of type 344 |
| kits | skill -> bundle item (35) -> +264 |
| other bodies | skill -> type 414 -> the first bar from +136 to +208 |
| an engineer's F1 to F4 | the skill picked names it: ability +184 the skill, +192 a bar to pick it from |
| a ranger's F2 | the pet (type 10): +64 its bar, +104 the bar for Beastmode |

Tomes, Radiant Forge, the gunsaber, Photon Forge, Celestial Avatar, the Cyclone Bow and Shadow Shroud have no link from the
skill that starts them. They were found by what their bars hold.

**States** (+36 and +40). A weaver's pair holds either way round.

| Number | State |
|---:|---|
| 0 | none |
| 1 to 4 | Fire, Water, Air, Earth |
| 7 | in a shroud. Its skills lie on the bar of the keys |
| 9, 10, 11 | one, two, three bars of adrenaline |
| 12, 13 | a druid's force is full; in Celestial Avatar |
| 15 to 22 | Dragon, Assassin, Dwarf, Demon, Renegade, Centaur, Alliance, Entity |
| 23 | any |

**Buffs** (+8) say the rest. 13017 is stealth. 42811, 43370, 43229 and 44822 are a weaver's other element for the off
hand. An untamed always has 63317 (the ranger is let loose) or 63145 (the pet is). A berserker needs 68272 for the Berserk
key.

**An empty place** holds a skill called Locked: 10586, 77388, 76790, 77107.

**How well it fits.** 1,340 bars, every profession with every specialization, weapon and element: 6,571 of 6,700
weapon skills are the ones of the API. The other 129 are right too as far as we can tell. For 125 the API leaves out the
under-water skills of the spear (engineer and elementalist). For 4 it only names the untamed's plain hammer skills, not
the ones of the ranger let loose.

**Traits** you choose change a key in one of three ways:

| How | Traits | Example |
|---|---:|---|
| a choice of a slot asks for the trait (+64) | 27 | most professions |
| the trait's passive boon (trait +64) is the boon a choice asks for (+8) | 6, and 2 you always have | a ranger's spirits, a scourge's first and last key |
| the key is Locked and the trait names the skill for it | 9 | a mechanist's F1 to F3, one for each column |

34 of these 42 change a key by themselves. The other 8 need something more, such as a picked spirit. The other traits only
let a skill go off by itself, or change numbers. Not said by the files: which stolen skill Fire for Effect gives, the
artifacts of an antiquary, and the morphs of an amalgam (F2 to F4 stay Locked: they are picked, no trait gives them).
Every training counts as done.

**What the hands hold.** The bundle item of a kit (type 35) names a skin at +176; the skin names its model at +48. Its
type block (+136) holds the letter of the stand, a flag for the left hand and the type of weapon. Forms (type 414) name
the same kind of item at +104 and the look at +88: a creature with its size, or a boon with effects on the body.

| | Has a model | Has none |
|---|---|---|
| Kits | Grenade, Bomb, Tool, Flamethrower, Elixir Gun, Elite Mortar | Med Kit |
| Forms | Radiant Forge (weapon and shield), gunsaber, Cyclone Bow | tomes, Photon Forge, Celestial Avatar, Shadow Shroud |

The Med Kit has a small device on the left arm (model 1009406), as an effect of its boon. It shows a little beside the arm.
The files put it there: the part names the bone `TwistWristL`, with no shift, no turn, size 1 and no bone of its own, and the
model's points lie 2.6 to 7.1 inches from the line of the forearm, along it from the elbow to past the wrist (human female).
Nothing is added on our side. Not compared with the game.

**Shrouds** are a boon on the body. The skill that starts one has the same picture as the boon: 10574 has 790, 30792 has
29446, 62567 has 59964, 77238 has 76958. The boon's effects are on from start to end.

Reaper's Shroud (model 1009838) has three effects: `wings` on the back holster, `eyel` and `eyer` on the eyes. By their
visibility keys the loop of `wings` hides every part, so the wings only show in its start clip (0.6 s). The eyes stay: they
share a cloud that falls, and their emitters have the flag that leaves its fall out (0x2). Until 2026-12-31 we let them fall
to the feet. The red ball of Harbinger Shroud (model 2478050) was the smoke of material 9 (AMAT 2478033): its particles are
red because red is the time in a film there, not a colour. Both are in [gw2-particle-system.md](gw2-particle-system.md),
amendment 2026-12-31 (2).
