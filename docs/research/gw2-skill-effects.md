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
`...PostProc`, `...ShakeSpring`). These likely match the `kind` numbers, but the mapping
is not proven.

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
missiles (statechanges 57–59, 78, not read yet).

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
