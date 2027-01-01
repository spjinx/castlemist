---
id: gw2-creature-skills
type: research
title: "How a creature chooses what it does (2026-12-30)"
topics:
  - professions-skills
  - animation
  - archive-structures
confidence: high
validation: partially-validated
provenance:
  - The archive of 2026-12 - all 23,692 creatures (content type 67), all 2,058 intelligences (235), 1,779 skill lists (236), 774 skill rules (171), 845 + 845 decision packages and decisions (169, 170)
  - Static reading of the game program (Gw2-64.exe read as a file; never run, never changed). Addresses are of that file, image base 0x140000000
  - Public text by the makers of the system - Mike Lewis, "Choosing Effective Utility-Based Considerations", Game AI Pro 3, chapter 13; Dave Mark and Mike Lewis, "Building a Better Centaur", GDC 2015
  - Skill pages of the public Guild Wars 2 wiki and the public id lists of Elite Insights (MIT)
implementation:
  - include/castlemist/extract/skill_play.h
  - src/format/content_fields.cpp
  - src/format/content_type_names.cpp
samples:
  - fileId:240791
  - fileId:1376614
  - baseId:528464
---

# How a creature chooses what it does (2026-12-30)

Again and again a creature gives every skill a score and does the one with the best score. The
skills, the weights and the rules of that score are all in the archive. **What each rule measures is
only told by its label**, and the choice itself is made by the server.

The words are those of [gw2-proofs.md](gw2-proofs.md): **PROVEN** (read in the program, or a count
chance cannot give), **LIKELY** (with how likely), **OPEN** (with what would settle it). How types,
packs and pointers work is in [gw2-content-objects.md](gw2-content-objects.md). What one skill plays
is in [gw2-skill-effects.md](gw2-skill-effects.md) and
[gw2-proofs-movement.md](gw2-proofs-movement.md).

Distances are in game units (inches), times in ms unless said otherwise.

## Summary

| Topic | Verdict | Evidence in one line |
|---|---|---|
| Creature +424 = its Intelligence | PROVEN | 4,747 of 23,692 creatures; the rest is empty |
| Types 169 and 170 = decision package, decision | PROVEN (what they do), our names | every Intelligence has one 169; its 170s carry labels such as "Random wander", "Run home" |
| Type 236 = the skill list, 171 = the rule of one skill | PROVEN | 8,395 of 8,395 entries: an ability and a rule |
| A rule is a list of curves whose results are multiplied | PROVEN (the curves), LIKELY 95 % (multiplied) | the labels fit the curves; the makers' own text |
| Straight and power curves | PROVEN | labels and numbers agree |
| S-shaped curve | LIKELY 90 % | "under 75 / 50 / 25" are the three shifts |
| What a curve measures | not in the archive | only the label tells |
| Weight of a skill | PROVEN | rule +56 |
| Range, shortest range, recharge | PROVEN | not in the rule: the skill's own. 305 of 316 recharges and 345 of 363 ranges are those of the wiki |
| Needs, or must not have, a buff (phases, stances) | PROVEN (a buff), LIKELY 95 % (needs / must not) | entry +40 and +32 |
| Which ranks do not use a skill | PROVEN (it takes variants away), LIKELY 90 % (the bits are the ranks) | entry +48 |
| Aggro range, leash, pursuit distance | PROVEN | named values: `AggroRadius`, `LeashRange`, `MaxPursueDist` |
| Health limits | PROVEN that they are rules; the limit is only in the label or the curve | "My Health under 75" |
| Aimed at friends | PROVEN | rule +88 |
| Aimed at itself | LIKELY 90 % | rule +92 |
| Aim setup of the body | PROVEN | Intelligence +56 is a name of the animation file's own list, 352 of 353 |
| Hide and appear (Lurk) | PROVEN | creature +176 hides, +184 appears; the first field is a sequence name |
| The client uses none of 235, 236, 171, 169, 170 | PROVEN as far as reading a file can | no reader of creature +424; the debug panel asks the server |
| Creatures with no Intelligence | PROVEN that they still have skills | 15,453 of 18,945 have them on the skill bar of their weapon |
| Skills we can play | PROVEN | 98 % of the skills with an animation have the clip on the creature's own body (26 % by chance) |

## 1. The chain

```
creature (67) +424 ─> Intelligence (235) ─ +80 ─> skill list (236) ─> skill (64) + rule (171)
                                         └ +40 ─> package (169) ───> decisions (170)
```

- **Skills** are scored by rules (171).
- **Everything else** (chase, run home, wander, face the target, say something) is a decision (170).

The same creature data can share one Intelligence, one package or one rule. The two most used rules
serve 945 and 928 skills. Of the 774 rules 637 are used.

Also pointing at an Intelligence: 43 objects of type 218, and 28 skills through a value labelled
"Intelligence" (the skill gives its target another behaviour). A Transformation (414) can bring its own
skill list (34 do). So can a bundle of map events bring its own package (types 218, 358, 362).

4,578 creatures have an Intelligence with skills: half have 5 or fewer, the most is 112.

## 2. How a skill gets its score

The makers call it the Infinite Axis Utility System and described it in public:

1. Each time it thinks, the creature scores every skill on every target it knows.
2. A rule has several **considerations**. Each measures one thing as a number from 0 to 1.
3. The number goes through a curve and comes out as 0 to 1.
4. The results are multiplied, and the weight counts for the whole. A 0 rules the skill out.
5. The best score wins.

The archive holds steps 3 and 4: 3,205 considerations in 171 and 4,730 in 170. One is 48 bytes:

| Offset | Meaning | Verdict |
|---|---|---|
| +0 | kind of curve | PROVEN |
| +4 | shift to the side, *c* | PROVEN |
| +8 | shift up, *b* | PROVEN |
| +12 | slope, *m* | PROVEN |
| +16 | power, *k* | PROVEN |
| +24 | label, a readable text (+32 its hash) | PROVEN |
| +20, +36, +40, +44 | always 0 | PROVEN |

| Kind | Curve | Verdict |
|---|---|---|
| 0 | `m (x - c) + b` | PROVEN |
| 3 | `m (x - c)^k + b` | PROVEN |
| 1 | `m / (1 + e^(-10 k (x - 0.5 - c))) + b` | LIKELY 90 % |
| 2, 4, 5 | 7, 11 and 22 uses. By the public tool of the same author: logit, normal, sine | OPEN (guess: 60 %) |

**Why the curves are right.** "Do not abort orders" is `1 - x`: 1 as long as no order runs. "Deprioritized
downed players" gives 1.0 to a standing and 0.3 to a downed one. "My Health under 75 / 50 / 25" are three
S-curves with *c* = 0.25, 0 and -0.25, so their middles are 0.75, 0.5 and 0.25.

**What is missing.** What is measured, and which value counts as 0 and as 1, is not in the archive.
"Prioritize closer targets" says distance, but not whether 1 means the skill's range or something else.
The label is what we have. An unlabelled consideration (some have none) can not be read.

The most used labels: "Do not abort orders" (1,024), "Has LoS" = line of sight (415), "Not if I am
immobilized" (343), "Prioritize closer targets" (213), "Prioritize targets in front of me" (212).

What x is follows from the numbers when the label names a limit:

- **Its own health**: 0 dead, 1 whole. "Only Below 66%" (kind 3, c -0.355, k 100) and "My Health under 75"
  (kind 1, c 0.25) only fit that way. PROVEN.
- **The distance to the target**: 0 here, 1 as far as the skill reaches. "Not when I'm too close" (kind 3, c 1,
  m -0.7, k 4) is low at 0; "Only at moderate range" has its top at 0.5. LIKELY 85 %; that 1 is the skill's own
  range and not a fixed length is LIKELY 65 %.

**OPEN:** the makers also describe a correction for skills with many considerations, because every
extra one makes the product smaller. Whether the game uses it only the server's code tells.

## 3. Intelligence (235)

| Offset | Meaning | Verdict |
|---|---|---|
| +40 | decision package (169), all 2,058 | PROVEN |
| +48, +104 | two tables (312) of 12 to 13 keys with values 0 to 5; 1,888 of 2,058 have the same ones | OPEN. Guess: how it feels about groups (40 %) |
| +56 | the aim setup: how head and weapon follow the target. 353 have one | PROVEN: `idle` 304, `dragonhead` 22, `livetankaim` 20, `melee` 3, `ranged`, `caninehead`, `disabled` are in the list of the animation file; one, `exdrunkidle`, is not |
| +64 | a chat or event object (357, 361), 4 have one | OPEN |
| +72 | a list of type 221: {0 to 5, object of type 155}, 237 have one | OPEN. Guess: things it likes to talk about (50 %) |
| +80 | skill list (236), 1,919 | PROVEN |
| +88 | a second skill list, 6 | OPEN |
| +96 | a number 0 to 7 | OPEN |
| +112 | named values: a pointer to a small box {pointer to the list +0, count +8}, not to the list itself | PROVEN |

**The named values** (64 bytes each: name +0, type +16, value +24):

| Name | Intelligences | Usual values |
|---|---|---|
| `AggroRadius` (also written `aggroradius`, `AggroRange`) | about 900 | 1000, 1200; also 600, 900, 1500, 3000 |
| `LeashRange` | 79 | 2000 |
| `MaxPursueDist` | 61 | 1200, 3000 |
| `LeashToOwnerRadius` | 9 | 120, 240 |
| `WanderRange` | 1 | 1200 |
| `habitat`, `moveToLocation`, `homeBase` | 46, 3, 1 | the mark of a place on the map |

An Intelligence without one uses a default that the archive does not show.

## 4. Intelligence Skills (236)

The list is at +40, its count at +48. One entry is 56 bytes. There are 8,395 entries with 5,327
different skills.

| Offset | Meaning | Verdict |
|---|---|---|
| +0 | the skill, always an ability | PROVEN |
| +8 | its rule (171), always there | PROVEN |
| +16, +24 | a flag (177) and a Transformation (414; 81) | LIKELY 80 %: only in that shape |
| +32 | 1 = the buff at +40 must be there, 0 = it must not | LIKELY 95 % |
| +40 | a buff, 1,913 entries, always a buff | PROVEN |
| +48 | five bits: the ranks that do **not** use the entry | PROVEN that they take away; LIKELY 90 % normal, veteran, elite, champion, legendary |

**Buffs are the phases.** "Pounce" needs Stealth, "Bandage" needs Downed, and an elementalist's skills
need the attunement. In 126 cases one list has the same buff once as "must" and once as "must not": the
creature has two sets of skills. A boss gets its next phase when something gives it the next buff.

**Ranks.** Only the newer content (End of Dragons on) uses +48; 7,091 entries have 0. There are 207
groups with the same skill in several versions. Read as "these ranks do not use it", the versions share
a rank in 7 groups; read the other way round, in 163. The range grows with the rank in 33 of 40 groups
where it changes. In one group it is 650, 800, 1000 and 1200.

## 5. Intelligence Skill Rule (171)

| Offset | Meaning | Verdict |
|---|---|---|
| +40, +48 | considerations and their count | PROVEN |
| +56 | weight | PROVEN |
| +60 | 0 (601 of the used rules), 1, 2, 3 | OPEN |
| +64 | 0, 1, 2 | LIKELY 60 %: 1 = close fight, 2 = from afar. Middle range of their skills: 360 and 1200 |
| +68 | mostly 0; also 30, 100, 1, 500 | OPEN |
| +72, +80 | marks on the target and a factor for each; 0, 8 or 9 of them | LIKELY 85 %: more or less worth as a target |
| +88 | aimed at friends: Healing Spring, Resurrect | PROVEN |
| +92 | aimed at itself, no target needed | LIKELY 90 % |
| +96 | a flag, 11 rules | OPEN |

**Weight is the order.** Three values cover most entries: 2.8 for a plain attack, 3.0 for a special
one, 3.5 for a strong one. Scripted skills of bosses have 20 to 91 and so go first whenever they are
allowed. Heavier skills also have longer recharges: the middle one is 5 s at 2.8, 12 s at 3.0, 15 s at
3.5 and 20 s at 4.0. That is why a creature mixes its skills without a fixed order.

**Range and recharge are the skill's own** (ability part +164 longest, +160 shortest, +144 recharge). Of
8,395 entries 8,151 have a range, 703 a shortest range and 7,148 a recharge.

**Health limits** are considerations: "Not when I'm badly wounded", "Use more when wounded", "Only
Below 33%", "Only Below 66%". The bigger changes in a fight come from the buff at +40.

**Choice of target** is in the same rules: closer, in front, weaker, highest toughness, players only,
fixated target, furthest target, less on downed players.

## 6. Decisions (169, 170)

**169:** +40, +48 the list of decisions; +56 a number 0 to 2 (OPEN); +60 a factor, 1.0 in 839 of 845 (LIKELY
80 %: of the whole package).

**170:**

| Offset | Meaning | Verdict |
|---|---|---|
| +40, +48 | considerations | PROVEN |
| +56 | what to do, a number | LIKELY 85 %, from the labels, see below |
| +60 | what it is scored against: 2 enemies, 3 friends, 4 places, 6 marked things, 7 the owner, 0 nothing | LIKELY 80 % |
| +64 | weight | PROVEN |
| +80, +88 | marks on the target and factors 2, 1.5, 1.25, 1.1, 0.9, 0.75, 0.5, 0 | LIKELY 85 % |
| +96, +128 | a flag, a small number | OPEN |
| +104 | a mark | OPEN |
| +112 | the name of a value to use, such as `habitat`, `homeBase`, `patrolLocation` | PROVEN |

| Number at +56 | Does | Uses |
|---|---|---|
| 39 | go after an enemy | 269 |
| 41 | pick or fixate a target | 98 |
| 33 | go to a place, patrol | 59 |
| 46 | run back home (leash) | 33 |
| 12 | face the target | 29 |
| 45, 61 | wander | |
| 20 | give up and go back | |
| 55, 56 | an emote | |
| 13, 16 | flee, withdraw | |
| 25 | follow the owner | |
| 8 | evade | |
| 23 | move to its habitat | |

## 7. Creatures without an Intelligence

18,945 creatures have none, most of the older ones. They hold weapon items (creature +192, +200, +208),
and an item of type 24 has a **Skill Bar (65)** at +264. 15,453 of the 18,945 have skills there.

A bar has its slots at +48 and their count at +56. A slot is 24 bytes: number +4, entries +8, count +16. An entry is
112 bytes with the skill at +0. The bar has **no weights and no rules**, so the order is not known.

Where a creature has both, the two are different lists: of 17,368 skills in the skill lists only 2,619 are
also on the bar. A viewer should use the Intelligence when there is one.

## 8. The other types near a creature

**Lurk (259).** Creature +176 is how it hides (4,848), +184 how it appears (5,611). The first field, +40,
is a sequence name of the animation file: `ugmlurk`, `ugekneel` at +176; `ugmunlurk`, `ughgetup` at
+184. A name such as "Unlurk Fire Djinn" agrees. The body has the clip in 6,676 of 7,048 cases. +48 and
+56 are effects with a time in ms, +64 and +72 a list by model file. PROVEN. **The client does read
these** (`0x141154660`, `0x1411d6880`).

**Break Bar (132).** Creature +408, 2,449 creatures. +40 is a skill, in all 837. +48 (10, 20, 6, 5, 15),
+52 (10, 30, 15), +60 and +64 (0.35, 0.2, 1) are numbers, +56 is a flag. OPEN: strength, times or shares.
One break bar with known values, counted in the game, would settle them.

**Summoned Creature (390).** +48 is the creature (1,414 of 1,483), +72 a Lurk (654), +64 a mark (74), +56 type
109 (71). PROVEN as links. The behaviour is that of the creature.

**Affinity (97).** Creature +48. +96 and +104 are a list of {number, target} (597 of 720), +40 a flag, and three
shorter lists stand at +48, +64 and +80. LIKELY 85 %: who is friend or foe of whom. The numbers are OPEN.

**Creature itself.** +364, +368, +372 are 240, 240, 80 on most: LIKELY 80 % movement speeds. +240 is the body model.

## 9. What the client reads, and what only the server uses

**The client does not use the behaviour. PROVEN as far as reading a file can show:**

- The program calls a type 67 object `SpeciesDef`. In every function that holds one, each offset read
  was listed. +424 is never among them. A second pass over every read at that offset in the whole
  program found other kinds of objects only.
- No text of the program has "aggro" or "leash". No type number of the five is looked up.
- A debug panel shows a creature's AI (`AdCharAiStatus.cpp`, `0x14038a750`). It gets its text from the server, by
  a chat command, and even has a line for "not in control".

So the server chooses, and tells the client "this creature now casts this skill". The client reads what
it needs to show it: name, model, speeds, Lurk, break bar, and the skill's sequence, effects and sounds.

**What that means for us:** we can show a believable fight, never the exact one.

## 10. Which skills we can play

The skill's ability part starts with a sequence name; the sequence plays clips on the body.

**The 5,327 skills of the skill lists**

| Has | Skills |
|---|---|
| a sequence that is in the animation file | 5,000 (94 %) |
| an effect | 3,239 (61 %) |
| an effect with a model or particles | 3,208 (60 %) |
| a sound of its own, inside an effect | 2,819 (53 %) |
| all three | 2,744 (52 %) |
| an animation or an effect | 5,065 (95 %) |

A skill without a sound of its own can still sound: clips have their own sound marks. That was not counted.

**The creatures**, by whether the clip is on their own body model:

| | With a skill list | With a weapon bar only |
|---|---|---|
| creatures with skills | 4,578 | 15,453 |
| no own body model (they wear a player body or a built one) | 1,565 | 7,458 |
| every animated skill has its clip | 2,772 | 6,865 |
| some have it | 160 | 474 |
| none, or no skill has an animation | 81 | 656 |

Over all skill uses 15,030 of 15,360 have the clip (98 %). With the bodies dealt out at random it is
3,929 (26 %), so the match is real. Creatures without an own body model were not checked.

## 11. Checked against known creatures

**All at once.** The wiki has 449 pages of monster skills whose id is in a skill list.

| | Stated on the wiki | The same in the archive | By chance |
|---|---|---|---|
| Recharge | 316 | 305 | 27 |
| Range | 363 | 345 | 20 |

Most of the rest are bosses with several versions of a skill (Greer, Deimos). A part of the wiki's numbers
may come from the same data, so this proves which field is which more than it proves the fight.

**One by one.**

| Creature | In the archive | On the wiki |
|---|---|---|
| Slothasor (raid) 16123 | Jab (weight 20, 1.5 s, on the fixated player), Halitosis (30, 8 s, range 600), Spore Release (30, 30 s), Tantrum (30, 45 s), Narcolepsy (51) | the same skills; Halitosis 8 s, range 600; it fixates a player |
| Gorseval (raid) 15429 | Wicked Swipe (1.5 s, 450), Spectral Impact (8 s, 500), a rule "Highest toughness" | the same numbers; it goes for the highest toughness |
| Samarog (raid) 17188 | Prisoner Sweep, Brutalize, Bludgeon; "Only if fixated", "Target furthest target" | the same skills; it fixates the player furthest away |
| Cairn (raid) 17194 | only Impact | Impact is its chain attack; the green circles and the rest are not in the list |
| Deimos (raid) 17154 | Mace Smash, Annihilate, Mind Crush (30 s); "Prefer higher toughness"; aggro 4000 | the same; Mind Crush every 30 s |
| Polar Bear 20968 | Brutal Mauling (12 s), Paw Swipe (no recharge), a throw | the two skills of the wiki |
| A skelk (Season 3) 16592 | Jab (5 s, 120), Slash (100), Ambush (8 s, 600), Rock Throw (2 s, 2000) | Jungle Skelk: Slash, Jab, and Stealth followed by Ambush |
| A big one of the Risen family (Season 3) 17774 | 11 skills; six need a buff; one of them is Charge (15 s, 200 to 1400); its weapon bar has Abomination Swipe, Abomination Slam and "Frenzy Skill" | Risen Abomination: Abomination Swipe, Abomination Slam, Charge; it builds up Frenzy |
| A Bayou moa 9422 | no Intelligence; bar: Peck, Screech, Deadly Kick, Replenishing Dance | Crimson Moa: Peck and Deadly Kick; Screech is on the page of the Crane |
| Risen Knight 5255, Vale Guardian 15438 | no Intelligence; bar only | the bar holds only some of the wiki's skills |

**Tequatl could not be checked.** No creature or skill list can be tied to him: his names are not
readable, and the one skill of his with a public id ("Tequatl's Reach", 21451) is on no skill list and
no weapon bar. LIKELY 70 %: he is run by the map's event script, as older world bosses are.

**What the lists do not hold:** things a script or an event does (green circles, waves, changes of the
arena). Cairn shows it best.

## 12. What Castlemist could show, best first

| # | What | Example | Size |
|---|---|---|---|
| 1 | **Skills page of a creature**: its real skills, strongest first, with range and recharge, each one playable | Slothasor, Polar Bear | medium: read three types, one page; the player is there |
| 2 | **Watch it fight**: it plays its skills in a believable order, with recharges and phases | Samarog, Gorseval | medium to big, needs 1 |
| 3 | **Behaviour in plain words**, with its aggro and leash distance as rings on the ground | Fire Djinn (1200 and 1200) | small to medium, needs 1 |
| 4 | **Hide and appear**: two more animations with their effects | Fire Djinn | small |
| 5 | **Skills of older creatures** from the weapon bar, marked "order not known" | Moa, Risen Knight | small, needs 1 |
| 6 | **Rank picker**, normal to legendary: which skills and ranges change | newest creatures, such as 26288 | small, needs 1 |

**For number 2** the score can use: weight, recharge, range, the buff, the rank, and the labels that need no
real fight (closer, in front, wounded). "Has line of sight" and "do not abort orders" count as 1. The
screen must say that the server decides and that this is our guess at it.

**Built (all six).** The Skill preview has a page for each creature (`src/skillfx/creature_mind.*` reads the
types, `creature_fight.*` makes the fight, `src/ui/creature_page.*` has the words). What is ours in the fight:
0.8 seconds between two skills, a turn of 3 radians a second, waits cut to 3 seconds, a skill cut to 12 seconds (some animations hold for 100, until the server ends them), a skill just used is less
likely for 8 seconds, its health falls evenly, and each stage ends when its own skills were seen.

## The owner can settle these

| Question | What to do in the game |
|---|---|
| Is `AggroRadius` the distance at which it attacks? | walk slowly to a Fire Djinn in the Crystal Desert and read the range at which it starts (data: 1200) |
| Do the recharges hold in a fight? | count the seconds between two "Brutal Mauling" of a Polar Bear (data: at least 12) |
| Are the five bits the ranks? | fight a normal and a champion one of the same newer creature and compare their skills |
| What do the break bar numbers mean? | note the size of one break bar and how fast it fills again |

## Newly met

| Item | State |
|---|---|
| Type names 171 and 236, marked "not proven" in the type list | now PROVEN by their content; the list can say so |
| Types 169 and 170 | in the type list since 2026-12-30: "Creature Decision List" and "Creature Decision" (our words) |
| Creature +268, +260, +256, +356, +360 | seen, not studied; +356 may be a size, +360 a rank |
| Type 312 (tables of 235), type 221 | OPEN, see chapter 3 |
| Skills that give their target another Intelligence (28) | links PROVEN, use not studied |

## How it was read

The content packs were read whole, every pointer resolved, and every field of the types counted over all
objects. Clip lists of all 2,738 body models of creatures came from `gw2dat_cli clips` and the sequences
from `gw2dat_cli animmach`. A clip name was compared without its first two letters, because the game fills
those in by weapon and ground. Chance was measured by dealing the same values out at random. The
scripts are not kept.
