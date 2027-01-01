---
id: gw2-engine-character-effects
type: research
title: "Sounds and effects of a character: steps, armor, voices, dust, footprints, auras, emotes (2026-12-30)"
topics:
  - audio
  - visual-effects
  - animation
  - character-assembly
confidence: high
validation: partially-validated
provenance:
  - "Gw2-64.exe of 2026-12-20, read as a file: never run, never changed"
  - "Content packs of the same build: 46,623 effects, 64,493 skill entries, all skins, emotes and animation listeners"
  - "Retail Gw2.dat of December 2026: the ground list of all 289 maps, 21,201 sound scripts, 7,957 armor models of the male charr and human"
implementation: []
samples:
  - fileId:13820
  - fileId:13211
  - fileId:29156
  - "skin 4680 Twilight: its own footprints"
  - "skin 10702 Aurene's Fang: its own draw and put-away sounds, script 2596929"
  - "skins 7083 to 7157 Perfected Envoy armor: glows in combat"
name: gw2-engine-character-effects
description: "What makes a character sound and glow: which data picks each step, hit, voice, dust cloud, footprint, aura and emote effect, at which bone and moment, when it ends, and what Castlemist leaves out"
---

# Sounds and effects of a character

How the game picks the sounds and effects of one character. Addresses are places in the program file named
above (base 0x140000000). Function labels are ours. Lengths are game units (inches). z grows downward.

**PROVEN** = read in the program and seen in the data. **READ** = read in the program only. **LIKELY** = with a
chance. **OPEN** = not settled. Nothing was tried in the running game, and no sound was played.

How the sound engine mixes: `gw2-engine-sound`. How the effect player draws an effect and
how shots fly: `gw2-engine-effects`.

## In short

- **A player character's model names no sound script.** A list in the content packs does, by race and sex. That
  is why every player character is silent in Castlemist.
- A step is not one sound. A charr in plate on dirt plays three: the paw, the paw on dirt, and the plates.
  The files hold all of it. The moments are in the sound script, clip by clip.
- **A charr always has paws**, also in boots. The armor's sound is a value in the armor's own model file.
- The game knows **19 grounds**. "Rock" is not one of them: a character on `rock01` sounds like on dirt.
- Dust, footprints and weapon footsteps start from other marks, in the clips themselves.
- Legendary weapons have their own footprints. 165 skins do. The skin names them.
- A skill's entry says when (+28) and where (+24) its effect plays. 21 moments are used; most are now named.
- The server says: hits, damage, buffs, casts, emotes. The client alone picks: steps, grounds, armor sounds, dust,
  footprints, water rings, glow.

## How much was read

| Part of the program | Functions | Read |
| --- | ---: | --- |
| Sounds of a character (`AvCharSound`) | 60 | 60 |
| Effects on a character (`AvCharEffect`) | 197 | 197 |
| Marks in a clip (`AnmlAnimTriggers`) | 44 | 44 |
| Animation listeners (`AnmlAnimationListener`, `AtMgr`) | 93 | 90. 3 are part of the set we leave alone |
| A test window for listeners (`AdCharAnimationListenerStatus`) | 66 | 0 in full. Only its labels were looked at |
| **Together** | **460** | **391** |

Also read in part: how a character stands on the ground, `AvCharBase`, `AvCharEquipment`, `AvCharAnimation`.

---

# 1. Sounds of a character

## Which sound script: PROVEN

`0x14115e7b0` looks in this order:

1. The creature's own entry (species), if it names a script: type 67, field +0xE0. A flag there (+0xE8, bit 0) can also
   say "no script".
2. The model file's own script (`ModelFileData.soundScript`).
3. The one object of content type **148**: rows of {race, sex, script}.

The race models (checked: 28378, 29156, 29193, 28187) have no script of their own, so players use step 3:

| Race | Female | Male |
| --- | ---: | ---: |
| Asura | 28377 | 27571 |
| Charr | 29155 (extra lines over 13820) | **13820** |
| Human | 15067 | 17246 |
| Norn | 29382 | 18312 |
| Sylvari | 31188 (over 15067) | 30304 (over 17246) |

The object has 18 rows. The others carry one more word; what picks those is OPEN.

Counted over all 15,821 creature entries: 15,252 name a sound script. They name 2,738 models, and 2,332 of those have no
script in the model file. So a creature is seldom silent, though its model looks as if it were. 631 models have
creatures with different scripts. 624 mount skins (type 302) name a script at +0xB8.

These scripts use four shared ones: steps **13211**, fighting 9235, skills 2496268, toys and dances 510503.

## The moments: PROVEN

A script has a list per clip name: a word and a time in seconds. For the male charr, run forward
(`wgmrun    f`): `hruntoe` at 0.15 s and 0.65 s. Walk: `hwalktoe` at 0.145 s and 0.808 s. Script 13820 has 780
such clips and 203 words. The most used: `hwalktoe` (316 marks), `hruntoe` (218), `hwalkheel` (192), `hrunheel`
(122), `hswoosh01` (83). A word runs the handler of that name in the script or in a shared one.

There is a second source: marks inside the model's clips (part 3). Each of those words is also sent to the
script, so `lfootdown` can start a sound where a script has a handler for it. The player scripts have none.

## What the game tells the script

The script's own code picks the sound. The game only sets named values.

| Value | Where it comes from | Words |
| --- | --- | --- |
| `terraintype` | the ground, see below. None: `drt` | 19 |
| `armortype` | the **armor's model file**. None: `flesh` | `cloth leather metal pmaillt pmailhv chain cel bone fur stone ...` |
| `blingtype` | the armor's model file. None: `none` | `orna buckle cloth bone flower beads chain bottle` |
| `foottype` | the boots' model file, see below | `br hd sf pw` |
| `race`, `sex`, `proftype` | the character | |
| `chartype` | who it is | `localplayer player monster` |
| `owner` | a creature's rank | `normal veteran elite champion legendary ambient` |
| `weaponpri`, `weaponoff` | the weapons in hand | 19 words, `sword` to `trident` |
| `speed` | moved per second / run speed, 1 at the most | 0 to 1 |
| `smoothspeed` | the same, following slowly (1 s) | |
| `runtime` | seconds since the run began (speed over 0.7). 0 in the air | |
| `underwater`, `watersurface`, `waterdepth` | place in the water | |
| `health`, `maxhealth`, `skillslot`, `earnedlevel` | the character | |
| `healthratio`, `incombat` | your own character only, seen by every script | |

`sizetype` is not set by the game. A script holds its own.

READ in `0x141161cb0` (once), `0x141161730` (every frame), `0x1411613b0` (armor), `0x141162060` (weapons).

## Feet and armor: PROVEN

The armor's model file has a small list of named values (chunk `PRPS`). Counted in every armor model of
the male charr and the male human:

| Slot | Models | Value | What was found (charr) |
| --- | ---: | --- | --- |
| Boots | 466 | `footweartype` | `boot` 273, `pd` 131, `paw` 62. All of them have one |
| Chest | 642 | `armortype` | `cloth` 239, `leather` 169, `metal` 56, `pmailhv` 45, `pmaillt` 37, `chain` 24, `cel` 21 ... |
| Chest | 642 | `blingtype` | about half have one: `orna` 99, `buckle` 81, `cloth` 77, `bone` 22 ... |
| Legs | 476 | both | the same words, about the same shares |

No other slot has them. When chest and legs differ, which one wins is OPEN.

**Feet**, `0x1411613b0`:

- a charr: always `pw` (paws), whatever the boots say;
- `boot`: `hd` (hard);
- `pd`: `sf` (soft);
- all else: `br` (bare).

This settles the four foot words. The step script then does the rest (its own code, decoded):

- `pw` counts only for a charr or a tengu. For others it turns into `br`.
- A charr's step also plays the sound of the paw itself, `pwrnmvmt` or `pwwkmvmt`.
- `metal` on a character with a race turns into light plate, `pmaillt`.
- The armor sound comes 0.1 s after the step, 6 dB softer than the step. The bling sound comes on some steps.

### The charr in plate, worked out from the files

`hruntoe` in 13211, on dirt, own character, standing speed:

| Values | Sounds |
| --- | --- |
| charr, plate | `pwrnmvmt` −3 dB, `drtpwrnto` −3 dB, `mpmailltsh` −9 dB after 0.1 s |
| the same on stone | `rckpwrnto` in place of `drtpwrnto` |
| the same, heavy plate | `mpmailhvsh` in place of `mpmailltsh` |
| the same, landing after 1 s | `pwlandmvmt`, `drtpwland`, `landfall02`, then `mpmailltland` after 0.25 s |
| **what Castlemist asks today** | `drtsfrnto`, `mleathersh`: soft shoes and leather |

At full speed every line is 3 dB louder.

## The ground under the feet: PROVEN

**How it is found.** The client does it alone, for every character.

1. Under water: `water01`.
2. Else a ray from 20 above the feet to 20 below (`0x140c42080`). It gives a number into the map's ground list
   (chunk `surf`, `attributeData`): an `Id` word (`grass01`) and a `Sound` word (`grs`).
3. The map can paint over it: a triangle of a prop, or a tile of the ground (32 × 32 tiles a chunk), can have another
   `Sound` word (`0x140c41c70`).
4. The `Id` goes to the effects (dust, prints). The `Sound` word goes to the sound script.
5. In water (`0x14111cd60`): with the water above the feet by up to 0.35 of the body's height the ground is
   `wtr`; deeper, `wad`, until the character swims.

**The table** (`0x1425da580`). Short and long words both work. Any other word gives nothing, and nothing is
`drt`.

| Long | Short | | Long | Short | | Long | Short |
| --- | --- | --- | --- | --- | --- | --- | --- |
| ceramic01 | crm | | mud01 | mud | | woodhollow01 | wdh |
| dirt01 | drt | | sand01 | snd | | woodsolid01 | wds |
| grass01 | grs | | snow01 | snw | | puddle01 | pud |
| ice01 | ice | | stone01 | stn | | lava01 | lav |
| metalhollow01 | mth | | water01 | wtr | | coin01 | con |
| metalsolid01 | mts | | wading01 | wad | | jade01 | jad |
| | | | | | | clay01 | cla |

**Words the maps use but the table does not know**, over all 289 maps (1,652 of 4,627 entries): `rck` 284, `clo` 235,
`gla` 234, `mtg` 201, `lvs` 189, `wdt` 168, `brd` 168, `wed` 157, none 16. So for a character:

| Ground on the map | The character's step |
| --- | --- |
| rock, glass, grating, cloth, leaves, weeds, thin wood, branded | **dirt** |
| stone, lava | rock |
| jade, clay | no step sound, only the armor |
| puddle | water |

"Gravel" has no word of its own. It is `dirt01`, `stone01` or `rock01`, so it sounds like dirt or like rock.

Creatures with a script of their own get the same words, so for them, too, `rck` never comes from the map.

**How much ground that is.** Painted tiles over all maps: sand 209,119, grass 181,803, water 107,006, dirt 94,376,
wading 93,556, **rock 80,674**, snow 66,466, **branded 61,001**, glass 26,630, mud 21,331, ice 14,456, stone 11,304. On
props: sand 12,308, grass 8,735, dirt 4,657, snow 4,531, rock 4,083. Of the ground textures themselves `rck` is the most
common, 27 % ([gw2-proofs-sound.md](gw2-proofs-sound.md) §4.3).

## Creatures without steps: PROVEN, the steps we give them are ours

Read from all 201,165 model files, all creature entries and all sound scripts, shared scripts followed:

| Creature models | Count |
| --- | ---: |
| all | 2,738 |
| with steps in the creature's script or the model's | 2,144 |
| no steps, but the clips say when a foot comes down (`lfootdown`, `rfootdown`) | 46 |
| no steps and no such marks: flying, swimming, rooted, or not known | 548 |

Of the 46, 41 have no script at all. No sound script has a handler for the clip marks `lfootdown` and `rfootdown`, so in the game
those marks make dust, not sound.

The game's creature steps are handlers of the script 13211: `hcrtfootsm`, `hcrtfootmd`, `hcrtfootlg`. The ending is how firm
the step is: walk clips use `sm` most (663 marks, `md` 488), run clips `md` (819, `sm` 326). `sizetype` is the weight: `l`
light, `m` medium, `h` heavy. `foottype` is `sf` unless a creature says otherwise. Of the grounds only water changes them.
They play at -5 and -6 dB.

**What Castlemist does for the 46 (ours, off until switched on):** the soft step while it walks, the firm one from a run on.
Light below a radius of 45 inches (one creature in ten), heavy from 110 (one in five). 3 dB quieter than the game's
own creatures. Feet that come down within 0.05 s count once. No marks, no steps. 526 more models have such marks, no script
and no creature that names them (player bodies, mounts, parts, unused files); where neither a race nor a mount skin gives
them sounds the switch works for them too. Ridwan Hidayatullah had the idea to take
steps from these marks (upstream commit c107b5e, MIT); which sounds and when differ here.

## Other sounds

| What | How | Verdict |
| --- | --- | --- |
| Jump, fall, land | `onjump`, `onfall`, `onland` with `falltime`, `underwater`. The step script picks small, middle (over 1.25 s) or large (over 2 s) | PROVEN |
| Hit | plays on the **victim's** script: `attkweapon` (23 words: bow, claw, sword, paw, fire ...), `attksizetype`, `attkchartype`, `attkproftype`, `damage`, and flags for a critical hit, a fumble, a death. Then `onhit` (`0x14115f570`). The server says that there was a hit | READ |
| Voices | sound kinds `voice`, `voiceloud`, `voicecinema`, at the bone `head` (`0x141160d60`) | READ |
| Glider | words sent to the glider's sounds: `OnDeploy OnHover OnForward OnBackward OnLeft OnRight OnBankLeft OnBankRight OnForce OnStow`, and `Direction` | READ |
| Airplane | `EngineStart`, `EngineStop` while in airplane mode | READ |
| Mount, gathering, fishing | values `ismounted`, `isgathering`, `gthroverride`, `fishoverride` | READ |
| Weapon out and away | the clip's marks `hwpndraw`, `hwpnstow` in the script; the sound follows the weapon's type and the armor. A skin can add its own, see part 3 | PROVEN |
| Under water, own character | loops 111197 and 111200, the second with `depth` | READ |

---

# 2. What a clip sets off

Two systems work side by side. Neither has to do with a skill.

## Marks in the clip: PROVEN

A clip in an animation bank has names with times (`triggerTokens`, `triggerTimes`; the time is a **part of the
clip**, 0 to 1). `0x14117bf50` and `0x14117e930` send each one to the animation, the effects and the equipment.

| Mark | What happens | Where |
| --- | --- | --- |
| `lfootdown`, `rfootdown` | dust by ground, or the weapon's own footprint effect | bone `balll`, `ballr` |
| `lfootup`, `rfootup` | a footprint picture | ankle to ball of the foot; charr: ball to `leftfoot`, `rightfoot` |
| `lhandsplash`, `rhandsplash` | a splash, while swimming at the surface and moving | `lefthand`, `righthand` |
| `bowdraw`, `bowrelease` | the bow's string follows the hand, or not | the weapon |
| `blur` | a copy of the character that fades: thief (effect 46829) and revenant (29224) only | the body |
| `illshatter` | a mesmer's copy breaks: effect models 57886 and 57896, and the model is hidden | the body |
| `cholsterback` | the weapon is on the back now | the weapon |

Example, human run (bank 46273, 0.867 s): `lfootup` 0.077, `rfootdown` 0.385, `rfootup` 0.577, `lfootdown` 0.885.

**Without marks**: when a character walks on the ground and no foot mark came for 0.5 s, the dust plays all the same,
at its place (`0x1411393f0`).

## Animation listeners: PROVEN

Content type **100**, 28 objects. One holds lists: clip name, then things to do at frames (30 a second) of that
clip. 137 of the 1,481 models in the animation graph have one. Most are mounts, their skins and siege weapons. 20 are
two-legged bases with a few clips such as `ramfidget` and `ummdash`.

| Kind | What | Entries |
| ---: | --- | ---: |
| 4 | **Step**: ankle bone, ball bone, a dust list (402), a print list (403) | 1,099 |
| 2 | effect | 226 |
| 9 | see-through | 90 |
| 3 | effect with a condition | 75 |
| 1 | effect that runs on, by ground, near the ground, or with a buff | 64 |
| 7, 8 | camera on, camera off | 24, 24 |
| 11 | a value for the sound script (word) | 12 |
| 0, 10, 12 | ground effect that runs on; sound value (number); sound cue | 0: not used |

Each entry also has: the least and greatest weight of the clip in the mix, first and last frame, "may repeat"
(flag 1), and names that block each other for some ms. Flag 2 is LIKELY (60 %) "always run".

**Dust list, type 402**: 56 objects, each {ground number → effect}. **Print list, type 403**: 33 objects, always for
`snd snw drt grs mud`: picture (as 2503304, 1765742, 2678541), size (13 × 13 to 20 × 20 × the character's scale),
depth 20, 10 s. So a raptor's step has its own dust and its own prints.

**Who starts what (read 2026-12-30, all 28 listeners, 1,614 entries).** Only the step entry uses 402 and 403:
all 929 and 1,083 links come from there. A step names two bones, so each foot has its own dust and print. 17 of the
56 dust lists and 4 of the 33 print lists have no link. The mount is known from the folder of the effects: the skills
in that folder are called "Raptor", "Springer" and so on.

| Listeners | Whose | Clips | Steps | Bones of a step | Dust lists, print lists |
| --- | --- | ---: | ---: | --- | --- |
| 2, 29 | raptor | 19, 18 | 28 | `anklel` to `balll`, and right | 2, 4 |
| 15, 20 | springer | 23 | 74 | the same two feet | 6, 4 |
| 11, 12, 17, 31 | jackal | 18 or 19 | 70 | four paws (`legfrontl..e` to `pawfrontmidl`) | 4, 6 |
| 1, 4, 5, 18 | griffon | 22 | 62 | four paws | 4, 7 |
| 10, 22, 25, 30 | skyscale | 29 | 62 | four paws, with the griffon's lists | 4, 2 |
| 3 | warclaw | 15 | 62 | four paws | 4, 2 |
| 14, 19 | siege turtle | 12, 11 | 20 | four feet (`wristl` to `handl`, `anklel` to `balll`) | 4, 4 |
| 26 | siege turtle | 2 | none | effects in `ugmhover`, `ugmcower` | |
| 21 | skimmer | 14 | none | it floats: a running effect in the sprint clips | |
| 13 | roller beetle | 15 | none | running effects in run, land and lean | |
| 6, 28 | skiff | 8 | none | wake by speed, and the sound word in run, sprint and turn | |
| 16 | a machine of the engineer | 10 | 17 | two feet | 2, 2 |
| 7, 23, 27 | tests and single creatures | 1, 4, 3 | none | | |

- Steps are in: walk, run, sprint, turn, land, lean and the changes between them. Not in idle.
- See-through starts in the clips for getting off (`ummunmount`), in the attack that gets off, and in the
  jackal's dash.
- Camera on is in the griffon's dive, glide and flap clips. Camera off is in three landing clips of the griffon and
  the skyscale.
- The skins of a mount have the same steps. They differ in the print pictures and in some effects.

**What an entry holds.** The object has a pointer at +0x28 and a count at +0x30 of lists of 24 bytes: the clip's
name in 64 bits (never with a part number), its entries, their count. An entry has 0x38 bytes: kind +0, its own
data +8, least and greatest weight +0x10 and +0x14, first and last frame +0x18 and +0x1c (last -1: no end), flags
+0x20, the names that block it +0x28 (16 bytes each: a type 160 object and the ms).

| Kind | Its own data |
| ---: | --- |
| 4, step | ankle +0, ball +8, dust list +16, print list +24 |
| 2, effect | effect +0, flags +8 |
| 3, effect with a condition | effect +0, flags +8, nearest ground +12 (a distance), buff +16 |
| 0 and 1, effect by ground that runs on | dust list +0, distance to the ground +8; 1 also has a buff +16 |

An entry of 402 has 16 bytes: ground number, effect. One of 403 has 40: ground number, picture +8, size +16 and +20,
offset in the picture +24 and +28 (odd: mirrored), depth +32, ms +36. Effect flags: 1 runs on while the entry is on,
2 ends with it, 4, 8 and 0x10 go along with the mount. What sets 2 apart from 1 is not known in full.

**Which listener a mount has.** The model's row in the animation graph (file 184788) names it: the 16 bytes at
`listeners` are the first 16 of the type 100 object. A skin with no row of its own: **our choice**, the listener of
the rig it moves with.

**What each mount leaves.** Read from the usual skin's listener. Water counts under ground number 11 for all (LIKELY:
the turtle has its splash only there).

| Mount | Steps | Prints | As it goes | Moves |
| --- | --- | --- | --- | --- |
| Raptor | two feet, dust 1762029 | 1765744, size 18 | | leap and jump 1762039, 1762030, 1762043 |
| Springer | two feet, dust 1762011, 1762008, 1762025 | 1765742, size 25 | | jump 1762027 |
| Skimmer | none, it floats | none | dust or spray 1762050 | wings 2328539, hover 1762060; under water its own |
| Jackal | four paws, dust 1762064 | 1765746, size 10 | | sand of the blink 1762075, on engage 1762066 |
| Griffon | four paws, dust 1761998 | 1765740, size 13 | wash 2140843 under a swoop, up to 600 over the ground | dive 1762006 |
| Roller beetle | none, it rolls | none | dust 1998584 | drift 1998547, boost 1998521, tricks 1998589 |
| Warclaw | four paws, dust 1761998 at 1.2 | 2109642 and 2109644, size 13.4 | | dodge 2109626 |
| Skyscale | four paws, the griffon's dust | the griffon's | wash 2140842, 2140843 up to 500 over the ground | at a wall 2140112 |
| Siege turtle | four feet in the list, two of them count; dust 1762064 at 3 | 2565461 and 2565463, size 30 | dust when it leans in a sprint, with a buff ours lacks | jets 2565326 on its hop |
| Skiff | none | none | wake 2591708, wake of the boost 2591711 | |

- Some of these run only with a buff the mount's own moves put on: skimmer `6Hmw8.WHQx1`, griffon `nYWex.8tAvw`,
  skyscale `soUQE.23Jw4` and `soUQE.IdaIz` (at a wall), beetle `Tgce8.6dhfn` and `Tgce8.t7+2F`, turtle `tbPUM.ABB7X`
  (its hop), skiff `UvQS8.l2rB4` (while it goes ahead, off while it boosts: LIKELY) and `UvQS8.7C/fg` (boost). The turtle's
  `tbPUM.I0koA` belongs to a faster gear our walker does not have, so its effect never shows.
- The turtle's front feet step with balls named `handl` and `handr`. Its body (2563852) has no such bones. The game
  asks for the ball's place before anything else (`0x1411af7c0`), so only its two hind feet leave something (LIKELY).
- A rider's own feet leave nothing (`0x1411393f0`).
- The turtle's jets hang on the additive clip `zeroadd`. A tree of layer 4 runs it over all others while the turtle is
  in the air, with no weight at level pitch. The entry asks for 0 or more, so a clip without weight counts too.
  Its hover state is ours. We run the fall's layer 4 tree over it: that tree has the hover's own leans and `zeroadd`.
- Kinds 0 to 3 hang the effect on the mount itself (all three go-along bits for 0 and 1). The distance to the ground
  is only a test. So the wash of griffon and skyscale is at the mount, not down on the ground (READ).
- The skimmer floats over the ground. The ground its dust goes by is looked for that much further down.
- **Our choice:** nothing splashes under water, a splash lies on the water's surface, and an effect that runs on stops
  at once when the mount leaves the ground.

Ground numbers: crm 0, drt 1, grs 2, ice 3, mth 4, mts 5, mud 6, snd 7, snw 8, stn 9, wtr 10 and 11, wad 12, wdh 13,
wds 14, pud 15, lav 16, con 17, jad 18, cla 19, none 20.

---

# 3. Effects on a character

## Fixed effects

The program names 26 effects itself (`0x1425dbd10`). All 26 are in the content packs.

| Moment | Effect models | Ends |
| --- | --- | --- |
| Step on dirt, mud, sand, snow | 53188, 53194, 53195, 53191 | plays once |
| Step on the ground `wtr` | 53185, at the water's surface | once |
| Step while wading (`wad`) | 53368 | once |
| A hand at the surface, swimming | 53554 | once |
| Step on grass, stone, wood, metal ... | **nothing** | |
| Standing or going in water | rings 53545 (wading), 53544 (swimming), at the model's point `fxwaterplane` | when it leaves the water, dives, rides or is hidden |
| Through the water's surface | 45434 down, 52764 up; dive 586845 | once |
| Breath under water | bubbles 52947, with a breathing mask 53551 | when it comes up |
| Dodge | 52754 on land, 52755 and 52758 in water | once |
| Cast broken off | 53175, 53178 | once |
| Stunned and alike | 52721 + 52726 (kind 0), 543033 + 52859 (kind 4) | when the state ends |
| Lies there with loot | 53103 | when it is taken |

## Footprints: READ

`0x141143580`. Only for **your own** character, on ground that allows it, 20 units or more from the last one, not
while swimming, not with a weapon that has its own. One picture per race, 157422 asura, 157424 charr, 157426 human,
157428 norn, 157430 sylvari, on material 157432. Size by race (6 to 9) × the character's scale. Stays 10 to 11 s.

The pictures are normal maps of 64 × 64: a right foot, toes up. A left foot is the same picture turned over.

## Weapon skins: PROVEN

The weapon part of a skin (type 66, pointer +0x88) has three lists of its own:

| Place | What | Skins |
| --- | --- | ---: |
| +0x20 | **its own footprint effect**, in place of dust and prints. The main hand's goes first | 165 |
| +0x38, count +0x40 | **glow and other effects around the character**: {main hand, off hand, flags} | 249 |
| +0x28, count +0x30 | entries that **replace the skill's own** for the same moment (`0x14116fa10`) | 192 |

Most legendary weapons have all three: Twilight 4680, Sunrise 4679, Eternity 4678, The Bifrost 4683, Bolt 4684, Quip
4668, the sets of Aurene and the other dragons (10244 to 10756), the Klobjarne spears (12683 to 12730). The Luminous
(7476 to 7709) and Sparkling Wrapped (9730 to 9788) sets glow, without footprints of their own.

Dust and a weapon's own footprint start the same way: at the place of the foot's ball, turned as the character is
(`0x1411441e0`). They stay there, whatever the effect's own flags say.

Most of these footprints (146 of 165 skins) are ground decals: a box whose shader finds the ground in the scene's depth
(texture role 35) and `WorldViewProjectionInv`, which is not transposed as the other matrices are. `TexelOffset` is (0, 0, 1, 0)
for them and the `stereoparams` (role 38) are zero. A viewer that draws no ground has to lay one into that depth, or
nothing shows.

They keep off the characters by a mark in the copy of the scene: where its alpha is 1/255 (`frac(alpha * 127.81) > 0.5`),
the decal is cut away.

The particles of many auras are on a shader (AMAT 20760) that writes 2 × texture × colour × opacity and leaves the
texture's alpha out of the colour. With that alpha multiplied in, as for other materials, Twilight's mist is black. More rules of single particle shaders:

- AMAT 24297 and 46315 (dust, splashes): the red of the particle's colour is its opacity, and the colour is the picture's alone.
  Drawn as a colour it is a red splash.
- AMAT 53182 (the splash in water) doubles texture × colour as well, over a chain of products.
- AMAT 339340 (in Twilight's aura) shows only a reflection of the sky around, and some shaders only bend what is behind.
  Castlemist leaves both out.
- The cloth sheets of a dyed glow take the four dyes in uniforms of their own, not through the mask.

### Their own sounds: PROVEN

A skin's field **+0x48** names a sound script. Checked over every skin of the archive:

| | Skins |
| --- | ---: |
| all | 14,279 |
| name a file at +0x48 | 1,333: 1,240 weapons, 40 back items, 30 armor pieces, 23 tools |
| that file opens as a sound script | 1,333 of 1,333. By chance it would be one in five |
| name a sound script at any other place | 0 |

They share 961 scripts. 1,093 of the skins have sounds for being drawn (761), held (599), put away (396) or worn on the back
(124); the rest name empty scripts or sounds of other clips, such as a bow's shots. List them with
`gw2dat_cli sound-code --skin all`, or one with `--skin 10702`. That the program reads this very field was not seen: LIKELY, from the data alone it is certain what
is in it. Ridwan Hidayatullah's Castlemist read it first (c107b5e).

The script answers in two ways, and some do both:

- **By the weapon's own clips.** Markers on `drawinga` (357 weapon skins), `drawna` (331), `stowinga` (322), `stoweda` (118) and
  their parts 04, 08 and 12. Skin 10702: `drawinga` starts `lgnddraw`, `stowinga` starts `lgndstow`.
- **By cues of the game.** On each change the program (`0x1411514c0`) plays the weapon's clip and sends its script a cue:
  `drawing` + a letter a to f and `ondrawing`; `drawn` and `ondrawn`; `stowing` and `onstowing`; `stowed` and `onstowed`;
  `jump` and `onjump`. The first starts when the weapon goes to the hand (`0x14114bd10`). When that clip ends `drawn` follows.

The usual sound of the weapon's type is another one. The character's script plays it at `hwpndraw` and `hwpnstow`, by
`weaponpri` (`drawsword`, `drawaxe` ...). Nothing in the program turns it off for a skin with its own, so **both are heard**.

In Castlemist the skin's sounds play with its model's clips, with **Draw** and **Put away** under the model, and when a character's
clip reaches `hwpndraw` or `hwpnstow`. There `drawn` follows 0.2 s after `drawing` (the clips' middle length is 0.17 s): ours. A sound
that would loop in the hand plays once: ours.

The flags of the glow say in which state it shows. In each pair the state must have its flag:

| Flag | Shows |
| --- | --- |
| 1 / 4 | in combat / out of combat |
| 8 / 0x10 | one half of the game's day / the other |
| 0x20 0x40 0x80 0x100 0x200 | only for asura, charr, human, norn, sylvari |
| 0x800 / 0x1000 and 0x2000 / 0x4000 | two more either-or states. OPEN |
| 0x400 | ends softly (LIKELY 80 %) |

456 of the entries have 0x181b: **in combat only**, at any hour. That is why a legendary's aura is gone when the
weapon is on the back. Few show at rest: skins 13306, 13334, 13397 (0x181c), 3256 and 10279 (0x181d).

## Armor and trinkets: PROVEN

101 armor skins have effects: the armor part +0x28 (one), or +0x38 (a list of {effect, flags}). Flag 1: only
in combat (83 entries). 2: only out of combat (42). 4: once, not on and on. None: always (48).

Examples: Perfected Envoy (7083 to 7157), Winter's Presence 6577, Nightfury 6161, Glacial Gauntlets 7006, Suffused
Obsidian (12136 to 12214). 77 of the 101 have something to see; the rest is sound, footsteps and a placeholder. The effect takes **the armor's dye colours**, up to four channels (`0x141147f60`). So do a
glider's.

An item can have the same kind of list (type 35, detail +0x58). Infusions work another way:
[skin-infusions.md](skin-infusions.md).

All of these stop when the piece comes off, or when the state changes. An effect's own pause (+0x54) stops the
same one from starting again too soon.

## Emotes: PROVEN

Type 19, 1,354 objects. +0x38 is the clip's name. +0x40 (count +0x48) lists effects, 0x30 bytes each. 183 emotes
have 263 of them.

| Place | What |
| --- | --- |
| +0 | the effect |
| +8 | how long, ms |
| +16 | flags: 1 = as long as the emote; 2 = fades away when the emote ends. Not "stays": that is the effect's own flag |
| +0x14 | how far from the character, x y z; only for an effect that stays |
| +0x24 | race, 5 = all |
| +0x28 | sex, 3 = all |

How that was found, with numbers: [gw2-emotes-finishers.md](gw2-emotes-finishers.md).

212 of 263 are for every race. The server says that someone does an emote; the rest is the client's.

A clip does not tell the emote: 252 of the 715 clips are shared by several emotes, and 63 of those have effects with some
of them. `ugefirebreat` belongs to 354 and 400, the clip of 1161 to eleven emotes.

## Buffs and auras: PROVEN

A buff is a skill, and its entries (+64, 32 bytes) say what shows. The server says who has which buff.

- Moment 1: plays **while the buff is on**, and again when it ends too early. It fades when the last stack is gone.
- Moment 4: plays once, when the first stack comes.
- Moments 0x200000, 0x400000: on the main-hand and the off-hand weapon while the buff is on.
- Skill flag 0x20: shown only in combat. Skill flag 0x800: starts new with each stack.

## Hits: PROVEN

`0x14113e9c0`. The victim shows the skill's entries for the hit. When there are none, one by damage type
(table `0x1425db900`; the models are in `gw2-engine-effects`). Fire, cold and lightning also
have a death effect. When you are hit: the picture flashes for 0.25 s (0.2 strong, critical 0.5). When you hit: the
victim's material flashes.

## When a skill's entry plays (+28)

Counted over all 64,493 entries. READ in the character's part of the program; the names of the cast moments are LIKELY
(85 %).

| Moment | What | On whom | Ends | Entries |
| ---: | --- | --- | --- | ---: |
| 0x2000 | a shot in flight | the shot | with the shot | 11,084 |
| 0x1 | the buff is on | who has it | last stack | 9,155 |
| 0x100 | normal hit | the victim | once | 8,660 |
| 0x200 | critical hit | the victim | once | 8,584 |
| 0x80000 | the cast **begins** | the caster | **end of the cast** or a break | 6,915 |
| 0x100000 | the cast begins | the main-hand **weapon** | same | 1,233 |
| 0x8 | the skill **goes off** | the caster | once | 5,660 |
| 0x20 | goes off | the main-hand weapon | once | 1,960 |
| 0x10 / 0x40 | goes off | the caster / the main-hand weapon | end of the cast | 615 / 118 |
| 0x80 | goes off | the off-hand weapon | once | 9 |
| 0x8000 / 0x10000 | band behind the main-hand weapon, two slots | the weapon | when the clip's step says so | 4,260 / 160 |
| 0x20000 / 0x40000 | the same, off hand | the weapon | same | 44 / 12 |
| 0x400 | at a hit | the attacker's weapon | once | 2,710 |
| 0x4 | first stack of the buff | who has it | once | 733 |
| 0x4000 | a shot hits the world | the place | once | 677 |
| 0x200000 / 0x400000 | buff, main / off-hand weapon | the weapon | last stack | 87 / 57 |
| 0x2, 0x800, 0x1000, 0x800000 | OPEN | | | 1,157 / 299 / 295 / 9 |

## Where it plays (+24)

`0x14113a590`, `0x141142cd0`. This settles the place modes that were open.

| Mode | Place | Turned to | Moves along | Grows with the character |
| ---: | --- | --- | --- | --- |
| 1 | the effect's own point, else the root | the point | yes | yes |
| 4 | the same | the point | yes | no |
| 2 | the edge of the **other one's** body, on this character's side (radius less 12). Needs another one | this character | no | yes |
| 8 | the edge of this character's body, on the side of the other one (radius less 12) | the other one | no | no |
| 0x10 | the effect's own point | the character's direction | yes | yes |
| 0x40 | the same | the line to the other one; without one, the character's direction | yes | yes |
| 0x80 | the same | the slope under it (a ray 36 down), and the character's direction | yes | yes |
| 0x100 | the same | the same | yes | no |
| 0x200 | the same | a random direction. No skill uses it | yes | yes |

Read again 2026-12-30. Three rows were wrong before: who mode 2 is at, which way 2 and 8 look, and that 0x10 to 0x200
stay behind. They follow their point's place, only not its turn. "This character" is the one the entry plays on: for
a hit (0x100, 0x200) the victim, and the other one is the attacker.

**A weapon's moments** (0x20, 0x40, 0x80, 0x100000, 0x400, 0x200000, 0x400000 and the bands) sit on the weapon as in
mode 1, whatever +24 says. With no weapon in hand the body takes over. 0x400 also gets a curve through the last
three places of the blade; what the effect does with it is OPEN.

**+8 and +16** are the far end of an effect that reaches to a second body: 1 this character, 2 the other one, and the
point there. With +8 = 0 the name at +16 does nothing.

**Bands and streaks.** One start mark of the clip starts the main hand and the off hand together: mark 7 plays 0x8000
and 0x20000, mark 8 plays 0x10000 and 0x40000. Only the first fitting entry plays. A new one in the same slot ends the
old one softly.

**0x400** plays in the same call as the hit on the target. With a shot that is when the shot arrives.

**Speed.** The clip and the delay of an effect run at the character's attack speed. Effect flag 0x8000: at their own.

---

# 4. What a skill preview needs from here

For a caster shown alone, or with one dummy. Shots and beams are in
`gw2-engine-effects`.

1. **Sound first.** Take the script of the race and sex (type 148 table above). Its list for the skill's clip gives
   swings, steps and shouts at their seconds. Set `race`, `sex`, `foottype`, `armortype`, `blingtype`, `weaponpri`,
   `weaponoff`, `terraintype`, `chartype` = `localplayer`.
2. **At 0:** entries 0x80000 and 0x100000. Keep them. Take them away (a soft end) when the cast ends or is stopped.
3. **When the skill goes off:** entries 0x8, 0x20, 0x80 once; 0x10 and 0x40 until the end. 0x20, 0x40 and 0x100000 are
   on the main-hand weapon, 0x80 on the off-hand one. The server gives this
   moment. In a preview use the first hit mark of the sequence.
4. **At each hit mark on the dummy:** 0x100 (switch: 0x200), and 0x400 on the caster's weapon. No entry: the one by damage type.
5. **Bands:** 0x8000 (main hand) and 0x20000 (off hand) between the weapon's points, while the blade swings.
6. **Before all that:** if the weapon skin has an entry for the same moment (+0x28), it goes in place of the skill's.
   Not when the skill has flag 0x200.
7. **Place** each one by the table above. With no dummy, modes 2, 8 and 0x40 use the caster's own direction.
8. **A buff skill:** play 0x1 on and on, 0x4 once at the start, and let 0x1 end softly.
9. **Do not** play an effect again within its own pause (+0x54).
10. The clip's own marks (`lfootdown` ...) make dust during the skill as well.

A test that shows most of it: a legendary greatsword (Twilight 4680) with a skill that has 0x80000, 0x8, 0x100 and
0x8000 entries. The skin replaces some of them.

---

# 5. Castlemist beside the game

| What | The game | Castlemist | Where |
| --- | --- | --- | --- |
| A player character's sounds | by race and sex | the same in the model view, Character Creation and the Character Ripper; the exports still have none | `src/extract/character_sound.cpp`, `src/ui/model_sounds.cpp`; `src/exportgltf/sound_export.cpp:244` |
| Dressed people that are models of their own (16010, a bandit) | not known: about 90 models use a race's animation machine, and none of them names a script | those with exactly the bones of a human, norn or sylvari get that body's script, barefoot: **our choice** | `character_body_of_bones` |
| Creatures' sounds | the creature's entry, then the model file's script | the same. Where creatures with one model differ: the script most of them name. **Our choice** | `cmap::sound_of_model`, `src/ui/model_sounds.cpp` |
| Silent creatures | silent | steps of the game's other creatures at the clips' foot marks, with a switch, off at first. **Ours** | `src/extract/creature_steps.cpp` |
| A weapon skin's own sounds | drawn, held, put away | the same moments | `src/extract/weapon_sound.cpp`, `src/ui/model_sounds.cpp` |
| Feet | paws, hard, soft, bare | the same, from the boots; other models: soft shoes, as before | `src/extract/character_sound.cpp` |
| Armor and bling | from the armor model (`PRPS`) | read from the chest. When the legs say another word the chest's counts: **our choice**, which one the game takes is not known. A bare chest: the legs' | same |
| Race | set | set | same |
| Speed | louder when faster | the clip's own ground speed; in the Move panel the speed it goes, and the loudness follows in about a second | same |
| Ground | under the feet | a choice of 19, dirt at first | `src/ui/model_sounds.cpp` |
| Feet words in the sound viewer | `br` bare, `sf` soft | plain words | `src/extract/sound_choices.cpp` |
| Move panel | steps, jump, land | the steps of the clip that counts most, jump, fall, and a landing by the time it fell; how long a fall lasts is ours | `src/ui/model_sounds.cpp` (`MoveHearing`) |
| Skill sequences | sounds of the clip, effects by moment | sound marks of the script; no effects | `src/ui/shell_anim_session.cpp:485`, `src/ui/shell_anim_skill.cpp:101` |
| Dust, prints, hand splash | by the marks of the clip and the ground | the same, on the chosen ground. The character walks on the spot, so its ground goes back under it: as fast as the clip says, and the way a foot goes while it is down. A clip without marks leaves nothing: **our choice** | `src/extract/trail.cpp` |
| Blur and the other marks | a copy that fades | listed by name, nothing plays | `include/castlemist/extract/anim_view.h:17` |
| Animation listeners | steps of mounts, see-through, effects | the steps and effects of the ten mounts, in the Map Window only. Not read: see-through, camera marks, the word for the sound script, and the listeners of machines and creatures | `src/ripper/mount_marks.cpp`, `src/extract/ride_trail.cpp` |
| Walking in the Map Window | steps by ground, wading | sounds, dust and prints of the body and of the mount by the ground of the map | `src/ui/map_window_body.cpp`, `src/ui/map_window_steps.cpp` |
| Follow me | the character itself | an arrow. No steps wanted: the game plays its own | `src/ui/map_window_live.cpp:85` |
| Weapon glow and footprints | by skin | the same, in the hand; day and night both show, 0x800 and 0x2000 count as off. A weapon on the back shows no glow of a fight, and its footprints all the same: **our choice** | `src/format/content_map.cpp` (`weapon_effects`, `weapon_steps`), `src/ripper/worn_live.cpp` |
| Armor glow with dyes | by skin | all 77 skins with something to see, at rest and in combat. Two effect models have a dye mask, 1701048 (skins 7250, 7255, 7271) and 2063399 (8476, 8480, 8496): their particles take the dyes at once. The mask's mean dyes them, not each point of the picture. Their cloth sheets take them too; Game 1:1 does not draw those | `src/ripper/worn_live.cpp`, `src/extract/worn_live.cpp` |
| Emote effects | by emote | by clip: when several emotes share it, what most of them show, if half of them or more show something: **our choice** | `cmap::emote_effects`, `src/extract/trail.cpp` |
| When and where of a skill's effects | +28, +24 | only the field's number is kept | `src/skillfx/effects.cpp:165` |

What is right already: the words of a clip run the handler as the game does, shared scripts included, and the decoded
step script gives the true sounds as soon as it gets the true values.

# 6. What Castlemist could do, best first

| # | What you would see or hear | Try it with | Work |
| ---: | --- | --- | --- |
| 1 | **Player characters make sounds**: steps, swings, shouts, dances, with every clip | charr male, clip `wgmrun    f`; a dance | small: a table of ten scripts |
| 2 | **The right step**: paws for a charr, boots, plate that rattles | charr in Perfected Envoy, then in cloth | small: read four values from the armor models |
| 3 | **A Ground choice in the animation viewer and the Move panel**, with sound in the Move panel; faster is louder | walk, run and jump on dirt, snow, water | small to medium |
| 4 | **Legendary footprints and auras** (done), with the switch "In combat" that the armor has | Twilight 4680, The Bifrost 4683 | medium: one reader, then the particle player at a bone |
| 5 | **Armor that glows** (done) | Perfected Envoy 7083, Nightfury 6161 | medium, together with 4 |
| 6 | **Dust and splashes** at the feet (done) | run on sand, snow, mud, in water | small after 4 |
| 7 | **Emotes with their effects** (done) | emote 1161 (`dgcgrasp`), clips `firecast`, `magictrick`, `epopcorn`. The clips of 354 (`ugefirebreat`) and 356 (`ugahammer`) are on no player's rig | small after 4 |
| 8 | **Skill effects at the right moment and place** | see part 4 | belongs to the skill preview |
| 9 | **Steps while you walk in the Map Window**, by the real ground (done) | Queensdale: grass to road to river | medium |
| 10 | **Mounts with their own dust and prints** (done in the Map Window) | raptor, clip of the run | medium: the listener objects |
| 11 | A buff on the character, on and off | Aegis 743 | small after 4 |
| 12 | Footprints that fade (done) | sand | small after 6 |

Small: one reader or one table. Medium: new drawing as well. Numbers 1 and 2 need no new drawing and change the most.

# 7. The owner can settle these

| Question | What to do in the game | What it settles |
| --- | --- | --- |
| Does rock sound like dirt? | Walk from a grey cliff onto a dirt road, then onto paved stone | dirt and rock the same, stone different: the table is right |
| Chest or legs? | Plate chest with cloth legs, then the other way round. Walk with the music off | which piece makes the sound |
| Is a charr's boot a paw? | Charr in boots and without | no change: right |

# 8. Still open

| What | What would settle it | Work |
| --- | --- | --- |
| Which of chest and legs wins | the place where a character's parts are put together, or the test above | small |
| The extra word in 8 rows of the type 148 object | what sets it on the character | small |
| Weapon glow flags 0x800 to 0x4000 | the character's two yes/no questions behind them | small |
| Which half of the day is flag 8 | a weapon with only one of them. None was found: all have both | not needed |
| Moments 0x2, 0x800, 0x1000, 0x800000 | gadgets, shots and areas; not in the character's part | medium |
| Four of the 26 fixed effects (22 to 25) | shown for your own character in a state we did not name | small |
| Flag 2 of a listener entry | one mount clip in slow motion | small |

# Notes corrected by this one

- [gw2-sound-scripts.md](gw2-sound-scripts.md): what sets `foottype`, the four foot words, the full list of values, and
  that rock never reaches a character's script.
- [gw2-content-objects.md](gw2-content-objects.md): +24 of a skill's entry is the place, +28 the moment; types 19 and 100.
- [gw2-skill-effects.md](gw2-skill-effects.md): the list of effects by number in the clip marks is a type 402 dust list.
- [gw2-proofs-sound.md](gw2-proofs-sound.md): the ground codes a character can have.
