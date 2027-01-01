---
id: gw2-leftovers
type: research
title: "Leftovers: what is in the game files that players never see"
topics:
  - archive-structures
  - terrain-world
confidence: medium
validation: validated
provenance:
  - Gw2.dat, archive patched 2026-12-20, read with Castlemist, 2026-12-30
  - Gw2-64.exe of the same build, read as a file, never run
  - id lists of the public GW2 API (maps, items, skins, pets, minis and more), 2026-12-30
  - the public Guild Wars 2 wiki, searched for the best finds, 2026-12-30
implementation:
  - src/format/map_names.cpp
  - src/format/museum.cpp
samples:
  - fileId:2257438
  - fileId:193081
  - fileId:1513607
  - fileId:106244
  - fileId:965657
---

# Leftovers: what is in the game files that players never see

Test maps, first tries, grey boxes, joke pictures. This is a list of the best ones, with ids that
open in Castlemist. **Game lists > Museum** shows the best 44 finds with pictures.

## How sure is it?

"Nothing in the files points to it" does **not** prove that a thing is unused. The server can name
any file or object by itself. So each group has one of three words:

| Word | Meaning |
| --- | --- |
| **SURE** | players cannot see it, and we can say why |
| **LIKELY** | nothing leads to it, and its name or look says test, old or placeholder |
| **MAYBE** | nothing leads to it, but the server could still use it |

Two traps:

- **"Test" in a path does not mean unused.** The Shadow Behemoth in Queensdale is
  `Prop\Test\Swampboss` (52092). The model 831401 in Dry Top is `Prop\Test\Chickenstuck`.
- **"Not in the web API" does not mean unused.** The API shows an item or skin only after a player got
  one. The skins of outfits are never listed.

Things that look like a coming update are left out on purpose.

## The ten best

| What | Open this | How sure | On the wiki? |
| --- | --- | --- | --- |
| The programmers' test map | map 2257438 | LIKELY | no |
| The first Lake Doric | map 193081 | LIKELY | the story, yes |
| Five PvP maps that never came | maps 1513556, 1513607, 1513620, 1513675, 1498193 | LIKELY | no |
| 307 maps that are one empty field | map 184799 | SURE | no |
| A beta logo drawn by hand | picture 965657 | LIKELY | not searched |
| Boxes that say "Breakable", "Container", "Gate", and a window that says "BREAK MEH!" | models 2199639, 3124126, 2247865, 106244 | LIKELY | the window: no. The boxes: not searched |
| Six ranger pets that never came | models 14091, 855827, 903240, 1760194, 1749716, 1760527 | LIKELY | no page |
| Hand-drawn controller buttons | pictures 155008 to 155015 | LIKELY | not found |
| Testers' henchmen and level 1337 gear | items 8182 and 22654 | LIKELY | the gear, yes |
| First tries of machines | models 241982, 241778, 919958 | LIKELY | the last two: no. The mole machine: not searched |

"Not found" means: a short search found nothing. Somebody may still have written about it.

## Maps

Found by comparing the archive's 1,560 map objects with the API's 1,087 maps. 473 are not in the API.

**One empty field, 307 maps (SURE).** They all use file 184799, `Dummy`: a flat brown field with
nothing on it. Their real files are not in the archive, so there is nothing more to see. The names are
still there: "Gadgets Test Map" (41), "Combat Test Map", "Performance Benchmark" (858),
"AWESOME MAP" (724), "Eternal Botgrounds" (804), "Doppelganger Alley" (1030), "Dojo" (482). Many carry
a developer's name; those are not listed here. A few were real once: the wiki has pages for "Raid on
the Capricorn" (741) and "Moa Racing" (794).

The other 166 have a real map file. Most share it with a map players know. The best of the rest:

| File | Map id | Name | What is there | How sure |
| --- | --- | --- | --- | --- |
| 2257438 | 1360, 1615 | `Test` | hills, a pond, ramps, a striped half-pipe, rows of posts, measuring arcs. 8 models are only here | LIKELY |
| 193081 | 16 | Lake Doric, inside `ValleyReach` | a whole zone: a lake, a walled city, 2,189 props | LIKELY |
| 1513556 | 395 | Competitive PvP Infection 2 (Valley) | a walled town with graveyards | LIKELY |
| 1513607 | 531 | Conquest Vine | a valley with a giant statue | LIKELY |
| 1513620 | 551 | Conquest Islands | a river with islands | LIKELY |
| 1513675 | 550 | Conquest Mocap | a grey test town | LIKELY |
| 1498193 | 1174 | Conquest Prototype | a green valley with a blue and a red base | LIKELY |
| 1255516 | 1114 | Guild Coliseum | an arena; 68 models are only here | MAYBE |
| 2224545 | 1347 | `Alpinemoraine` | snow and ice, still with grey blocks | MAYBE |
| 2644298 | 1425 | `JadeSeaWhirlpool` | a green whirlpool, grey blocks, a dragon | MAYBE |

**The first Lake Doric** has a known story. The wiki says a zone called "Valley_Reach" was planned here
and dropped very early. It also says some players in China once got into an unfinished Lake Doric by a
bug, and that finishing the world map can still give a reward for the old one. The map players know
today is another file: no other map in the archive shares more than 24% of this one's placed props.

The two old activities "Basket Brawl" (606030) and the old Mists lobby (197249) were seen by players,
so they are not leftovers in this sense.

## Pictures

Found with **Tools > Files nothing uses**: 1,271 pictures. All were looked at. Many are boss portraits,
which the server names, so those are used. The parts of windows are different. The program names those
by number, and it does not name these:

| File | What it is |
| --- | --- |
| 965657 | "GW2 HoT Beta", written by hand in red. Under it: "No beta progress will be saved" |
| 1508681 | a nice Guild Wars 2 logo that says "Art placeholder" |
| 965667, 1775690 | the stamps "BETA" and "DEMO" |
| 155008 to 155015 | controller buttons: A, B, LB, LT, RB, RT, X, Y |
| 157042, 157043 | a doodled face, and the same face crossed out |
| 157352 | a stone that says "SPAWN" in green |
| 157082 to 157084 | a ladybug button in three colours (for bug reports, by its look) |
| 155189 to 155191 | old character creation backgrounds: humans, charr, norn |
| 156250 to 156257 | painted backgrounds with races and places |
| 156258, 156259 | the Facebook and Twitter signs |
| 156201 to 156206 | arrows in pink and bright green |
| 1863946 to 1863948 | blank grey playing cards |

LIKELY for all of them. The beta and demo pictures were made for test versions, so some players may
have seen those then.

## Models

Found with **Tools > Files nothing uses** (945 models) and the makers' paths. The list as a whole is
only MAYBE: siege weapons and boss chests are in it too, and players see those. These are LIKELY,
because of what they are:

| Kind | Models |
| --- | --- |
| Boxes with a word on them, for a gadget with no art yet | 2199639 "Breakable", 3124126 "Container", 2247865 "Gate", 1677028 (blank) |
| Test props | 106244 window "BREAK MEH!", 107052 krait prison, 919958 skritt "velo" station, 2141612 Kralkatorrik's head, 3712987 quaggan pool, 3772529 ritual elevator, 1677314 lightning bolt |
| Grey shapes, used until the art is done | 1677045 lever, 241905 PvP gate, 3188968 Kryptis beacon, 2156154 pillar, 2038955 platform |
| First tries | 241982 mole machine "sonic prototype", 241778 Durmand personnel carrier |

These are MAYBE: Hylek temple 234892, battering ram 347876, searchlight 1228097, gate turret 1228087,
Marionette 712271, and the "void" heads of the dragons, such as Kralkatorrik 2602831.

## Creatures, gadgets, items and skills

Found by the folders and names in the content database: test, QA, deprecated, unused, delete me,
placeholder. That gives 4,873 objects. To 3,808 of them only other such objects lead. They are mostly
rows of numbers: only 180 files are reached through them alone.

- **Testers' henchmen.** The item "Summon Hench" (8182), and a change of shape for each of the
  first eight professions, `QA Hench ...`. By its kind, each one turns the tester into
  that profession.
- **"Omega Test ... lvl 1337"**, 40 items from 22522 on. The wiki knows them as "Omega weapons", found
  only on the developers' servers. So this one is no secret.
- **82 creatures `Test Champion ...`** (from 12562 on): ogre, harpy, crystal dragon and more. All
  have the same golem model, 21534.
- **"Test Waypoint", "Test Landmark" and "Test Resurrection Shrine"**: the points 1, 2 and 73 of the
  game's list.
- **Measuring tools**: the gadgets "Hut Measurement Tool" and "2x Norn Measurement Tool". Both are
  three arrows, model 58652.
- **Two placeholder titles**, "Placeholder_Title_0013" (561) and "Placeholder_Title_0014" (554).
- **51 objects named `DELETE ME`**, 18 named `Deprecated Item`, 266 traits in a folder `DEPRECATED`.
- **A text on a test scene**: "This here is some text for my group. It has words."

LIKELY for all of them.

## Ranger pets

The archive has six pets with a text and a creature that the API does not list. They have no skills
either, while all 67 pets in the API do.

| Pet | Name | Text | Model |
| --- | --- | --- | --- |
| 49 | Juvenile Spikenose Beetle | "The spikenose beetle charges its foes when enraged." | 855827 |
| 50 | Juvenile Pocket Raptor | "Pocket raptors normally travel in packs." | 14091 |
| 53 | Juvenile Sprayer Beetle | "The spotted beetle releases noxious gas in order to disorient enemies." | 903240 |
| 56 | Juvenile Sand Shark | "You're gonna need a bigger wagon." | 1760194 |
| 58 | Juvenile Shadhavar | "This has gotta be a made-up animal name." | 1749716 |
| 60 | Juvenile Sand Eel | "Delicious on sushi rice with soy sauce." | 1760527 |

LIKELY. The wiki has no page for them as pets. Unreleased pets have been talked about elsewhere on the
web. The animals themselves are in the game; only the pets are not.

## Skins, minis and gliders

3,466 skins and 48 minis are not in the API. **This is no list of secrets.** Most belong to monsters
and outfits. Checked by name, "Xera's Mask", "Ice Crown" and "Warbringer Glider" are all things players
can have. The real leftovers are few:

- 42 armor skins in a folder `DELETE ME` (533 to 574), 35 in `Skin.Armor.Test` (2063 to 2097) and 13
  in `Skin.Weapon.Test`. One has its own model: 961637, a sword.
- Five minis in `Mini.Pet.Test`: 98, 101, 126, 127, 128.
- "Mini Abomination" (374) and "Mini Wolfblood Braham" (452): full minis with a model, not on the wiki.

LIKELY for the folders, MAYBE for the last two.

**Mounts: nothing good.** 380 mount skins are not in the API, but chairs and the mounts of other
characters are among them.

## Cinematics, sound and effects

- **14 test cinematics** in a folder `Cinematic.Test` (LIKELY). Five of them name no file at all. The
  best: 52513, which goes through four paintings (52509 to 52512), and 52503, a painted forest.
- **9 painted scenes nothing uses**, 154766 to 154802: a brush swirl and a pair of scales. LIKELY.
- **Test music.** The music list has 1,286 names. `tone` (file 8946) and
  `cinaudiotest` (1789408) have a test name and a file no other name plays. `vistatest` plays real
  music. LIKELY by the name only: what starts a piece of music was not followed.
- **Test sounds** `testverb` (script 9235), `testsound` (2221148) and `verbvoxtest` (17246). MAYBE: the
  scripts themselves are in use.
- **1,700 sound scripts nothing uses**, with 710 sounds only they lead to. MAYBE: most belong to bosses
  and gadgets, which the server starts.
- **Test effects**, by path `Effect\Test`: 919978, 1301285, 1504133, 2038360, 2038386, 2038401. LIKELY.

## Parts of the program

- **A gadget that no gadget uses.** The program can show a gadget as a meter that fills up
  (`AvGadgetMeter`). No object is of that kind. LIKELY dead, see
  [gw2-engine-model-parts.md](gw2-engine-model-parts.md).
- **109 kinds of content with no object**, of the 433 kinds that are not plain values. MAYBE: they
  could also be kinds only the server needs.
- **793 of 64,918 functions** (1% of the code) have no call, jump or address that leads to them.
  MAYBE. None could be tied to one of the game's own source files. Some calls cannot be seen this way.
- **Developer windows.** Source names such as `AgentDebug\AdCharAiStatus.cpp`, `AuTestMidi.cpp` and
  `AvTest.cpp` are in the program, and other code calls or lists their functions. So they are not
  dead. How to open them was not looked for.

## Corrections to the list of unused files

The list has two known mistakes that this work found:

- **The small web pages of the game's own windows** (1318579 to 1318672, 1900904 to 1900906, 1909315 to
  1909322, 3384394 to 3384405) are **in use**. They are the guild hall, book, decoration, loading and
  PvP timeline windows. File 968347 lists them all, and the program names that file. Castlemist
  follows that list since 0.6.4: 128 files left "Files nothing uses" (7,888 before, 7,760 after).
- The boss portraits among the pictures are in use, as said above.

## Not checked

- Voice lines: whether a spoken line is ever used was not looked at.
- The 8 small movies nothing uses (921162 to 965693) were not played.
- Texts that are locked were left alone.
- The wiki search was short, and only for the best finds.
