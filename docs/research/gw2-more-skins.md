---
id: gw2-more-skins
type: research
title: Jade bots, mail carriers, magic doors, tools and finishers in the content packs
topics:
  - archive-structures
  - binary-formats
confidence: high
validation: validated
provenance:
  - Retail Gw2.dat, all 32 cntc packs (2026-12-30)
  - Public GW2 API v2 lists jadebots, mailcarriers and skins (keyless, 2026-12-30)
implementation:
  - src/format/more_skins.cpp
  - src/ui/shell_mounts.cpp
  - src/ui/shell_mount_moves.cpp
samples:
  - fileId:919317
---

# Jade bots, mail carriers, magic doors, tools and finishers

What [gw2-collectibles.md](gw2-collectibles.md) does not cover: the other skins an account can
own. Characters > Mounts and more shows them. "Text", "file", "link" and "list" mean the same as there.
An object's number is at +40.

## The objects

| Type | What | Count | Text: name, about | Icon | Model | More |
| --- | --- | --- | --- | --- | --- | --- |
| 38 | jade bot skin | 6 | +128, +132 | file +120 | effect: link +48 | pairs of effects to swap: list +56, count +64. No dyes |
| 42 | magic door skin | 7 | +44, +48 | file +56 | file +64 | dyes: links +80, +88, +96, +104 (type 9); the material of each: +112 to +124 (0 cloth, 1 leather, 2 metal). Sound: file +152 |
| 44 | mail carrier | 17 | +88, +92 | file +80 | effects: links +48, +56, +64, +112 | +56 can be a buff (type 64), which has no model |
| 55 | finisher | 71 | from its item | file +56 | effect: link +112 | |
| 66 | skin of a gathering tool or fishing rod (+128 is 9) | 115 | +104 | file +88 | file +48 | use: link +136, see below |

The first number of the object at +136 of a tool skin says what it is for: 0 sickle, 1 axe, 2 pick,
3 fishing rod, 4 bait, 5 lure. Half of the gathering tools have no model at +48: a beast or a machine
does the work instead. Those come from effects in the same block: list +24, count +32, one every 32
bytes.

An effect (type 183) of kind 6 is a model: file +120, sound +104, the bone it hangs from as a token
at +96 and the clip it plays as a token at +136. Kind 1 is a group: list +96, count +104, one every
8 bytes.

An item names what it unlocks at +264 or at +248. The second is used by these kinds.

Type 56 holds 20 more champions for finishers of the Mists. They are creatures without a body
model of their own, so they are not listed.

## The moves

| What | Clips |
| --- | --- |
| Magic door | open04 opens it, open08 keeps it open, open12 ends that. A clip named close, close04 or close08 is the closed door. One door has only a rest pose |
| Mail carrier | GetMail and SendMail, with EventGetMail and EventSendMail beside them, and Launch on some |
| Mount and glider | a move has up to three clips: 04 starts it, 08 loops, 12 ends it |

## Gliders and their rider

A glider's effects say which bone of the character holds them: cholsterback most often, then root,
and a few use righthand, headgear or fxwristl. The clip is mostly glider, some use gliderback.

## Against the public web lists

- Jade bots: numbers 2 to 6 are in the list, number 1 is the default bot.
- Mail carriers: numbers 1 to 16 are in the list, one more is not.
- Tools and rods: 107 of the 115 are in the skins list.
- There is no public list of magic doors.
