---
id: gw2-game-clock
type: research
title: The game's time of day from the real time
topics:
  - terrain-world
confidence: high
validation: validated
provenance:
  - Gw2.dat content packs read with Castlemist, archive patched 2026-12-20
  - The Guild Wars 2 wiki, Template:Day-night cycle (as a search result quoted it), read 2026-12-29
  - https://wiki.guildwars2.com/wiki/User:Veron/Day-Night_Cycle_Research, read 2026-12-29
implementation:
  - src/world/day_clock.cpp
samples:
  - contentType:168
---

# The game's time of day from the real time

A game day is two real hours, the same on every server. The game's hour is

    (seconds since 1970, UTC, modulo 7200) / 300

so it is midnight in the game at every even hour UTC.

## When day and night begin

The archive has exactly two cycles (content type 168, in the 22nd pack), each with four hours as u32:

| Field | Means | Most maps | Second cycle |
|---|---|---:|---:|
| +0x2c | dawn begins | 5 | 7 |
| +0x30 | day begins | 6 | 8 |
| +0x40 | dusk begins | 20 | 19 |
| +0x44 | night begins | 21 | 20 |

The first cycle gives the wiki's times: day from 04:30 UTC, dusk at 05:40, night at 05:45, dawn at 06:25.

A map record (content type 45) names its cycle at +0x220. Of 1,560 records 1,536 name none, and 23 maps name the
second: those of Cantha and Castora, and the Isle of Reflection guild hall. One unused record names the first.
Records without one are taken to use the first. The maps are a list in `day_clock.cpp`;
`tests/test_day_clock_dat.cpp` checks the hours and the list against an archive.

## What is not known

- No field was found for a place whose time stands still (many story instances). Castlemist says "Some places
  always have one time" for every map that is not of the public type, and lets the user pick.
- Nobody has stood in the game yet and compared the clock.
