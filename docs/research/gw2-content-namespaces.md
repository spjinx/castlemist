---
id: gw2-content-namespaces
type: research
title: GW2 content namespace names
topics:
  - archive-structures
  - binary-formats
confidence: high
validation: validated
provenance:
  - Retail Gw2.dat root cntc pack and GV2 namespace census
  - Independent UTF-16LE hash reproduction and parent-index checks
  - YT1 ArenaNet content editor and Maya screenshot transcriptions (2026-12-20)
implementation:
  - src/format/content_names.cpp
  - src/extract/content_names.cpp
  - src/extract/content_store.cpp
  - tools/gw2dat_cli/main.cpp
samples:
  - fileId:1282830
---

# GW2 content namespace names

The root content pack (fileId `1282830`) stores namespace rows in array 1. The fields are a
UTF-16 name code, a domain, and a parent row index. The current archive has 36,743 rows.
The stored code can be checked against a candidate full dotted name.

## Name codes

1. SHA-256 the UTF-16LE code units of the name, without a BOM or NUL terminator.
2. Read the digest as eight little-endian 32-bit words. Start a 64-bit accumulator at
   `0xcbf29ce484222325`.
3. For each word, repeat four times. XOR the accumulator with the current **whole** word,
   multiply the accumulator by `0x100000001b3` modulo 2^64, then shift the word right by eight
   bits. The XOR uses all the remaining bits on each round.
4. Base64-encode the accumulator's little-endian bytes using the standard alphabet and keep
   the first five characters.

| Index | Code | Full name |
|---:|---|---|
| 2 | `PhM58` | `Gw2` |
| 26236 | `o5W9b` | `Gw2.World` |
| 1 | `1q3GI` | `Gw2.Common` |

## Verification and output

Start at the unique parentless row whose code matches `Gw2`. For each verified parent, hash
`parent + "." + segment` and compare it only with the rows that point to that parent.
Traversal is breadth-first in row order. Keep a row blank if siblings share its code or if
more than one candidate spelling matches it. Descendants of an unresolved row stay blank.

A hash-verified name is the unique 30-bit match found under a verified parent. An untried
spelling can share its code. The CLI reports `expected_incidental_matches` for each run.
For each searched parent, multiply the number of candidate hashes actually computed by
the number of distinct five-character base64 codes among its children, then divide by
2^30. Sum those values over the run. This assumes uniform chance matches and counts
possible hits before ambiguity checks. The known root anchor is excluded.

Searching all 36,742 non-root rows with 32,768 candidates per parent would yield
about 1.12 expected chance matches if every child code were distinct within its sibling set.

```powershell
gw2dat_cli content --dat '<Guild Wars 2>\Gw2.dat' --namespaces --verify-names
```

The JSON gives each row's `index`, `code`, `domain` and `parent_index`. With `--verify-names`,
it adds `hash_verified_name` (empty on unresolved rows) and `has_verified_child`.
A verified child corroborates its parent's full spelling because the child's hash
includes that prefix. The flag is false for leaves, parents whose children remain
unresolved, and unresolved rows. Use the per-run estimate when assessing all rows,
including leaves.

The `hash_verification` object includes the candidate count, attempts, ambiguous rows
and separate flags for the candidate cap (`candidate_limit_reached`), exhausted attempt
budget (`attempt_budget_limited`), and candidates skipped due to full-name length
(`name_length_limited`). The preview lists namespace codes with row numbers and shows
up to 60 verified names with their row numbers and codes. It omits the verified section
if no names match. Both the CLI and preview can verify namespaces when the type table
is damaged, using the available word sources.

## Word sources and bounds

Every run includes the two known child segments `World` and `Common`.

- `--name-source schema` reads the root pack's TypeInfo row numbers and uses the content
  schema's known type labels, field names, and enum labels. The TypeInfo records themselves
  hold offsets and flags.
- `--name-source name-guess` uses the existing mesh and material label vocabularies.
- `--name-source devtools` uses the YT1 screenshot transcriptions. They include Content
  Explorer folders, object labels, editor tabs, definition types and Maya path components.
  The literal pass keeps both the full label and its identifier tokens. The variant pass
  also tries contiguous words from one label, separated by spaces, joined as written
  or separated by underscores. This keeps `WvW` and `Ch01B` intact and tries object names
  with and without the type prefix. The literal label keeps the dash in
  `Skyscale Toy Unlock - Volleyball`. Joins omit the standalone dash.
- `--name-source strings` uses readable cntc string table entries in pack fileId order.
  It skips codename slugs and stops at a missing or non-cntc pack, the candidate cap, or
  64 packs. It reads at most 40,000 strings per pack and examines up to 129 UTF-16 units
  per string to reject oversized labels.
- `--name-source word-list --word-list <file>` reads an ASCII label or phrase per line.
  The limit is 100,000 lines, with 128 characters per usable label. For the census run,
  read `name` from `constants.csv`, `full` from `examples.csv` and `roles.csv`,
  `uniform` from `selected.csv`, and `name` from `uniforms.csv` in `wt/_gv2/out`.
  Strip surrounding whitespace, keep ASCII labels of 1–128 characters, and order distinct
  labels by descending occurrence count then lexicographically. The census files are
  optional local inputs.
- `--name-source combined` (the default) draws from the schema, name-guess vocabularies,
  devtools, the word list if supplied, then the cntc string tables.

Identifiers are used as written. By default, the candidate builder also splits CamelCase,
acronyms and underscores, includes case variants, and joins up to four neighboring parts
from the same label. `--literal-words` disables those transformations. Identifiers require
at least one ASCII letter and have a length of 2–64 characters.

The CLI keeps up to 32,768 distinct candidates and spends up to 12 million child
hashes by default. Use `--max-name-attempts` to set a budget between 1 and 32,000,000.
It searches a parent's children when the remaining budget can cover every candidate
that keeps the full name at or below 300 UTF-16 units. The preview keeps up to 2,048
candidates from the schema, name-guess vocabularies, devtools and the first 4,096 strings of the
listed pack, with a budget of 262,144 child hashes.

## Measured coverage with the YT1 screenshot vocabulary

The comparison used the same 36,743-row archive on 2026-12-20, with no external word
list. Before is the integration CLI at `98eafff`. After adds `devtools` to the combined
sources. Depth 0 is the root. The 12M runs use the default budget.

| Source | Candidates | Attempts | Expected incidental | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | Total |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Devtools, literal | 138 | 3,174 | 0.000054 | 1 | 2 | 10 | 19 | 2 | 0 | 0 | 0 | 0 | 34 |
| Devtools | 807 | 29,859 | 0.000399 | 1 | 2 | 13 | 32 | 6 | 2 | 0 | 0 | 0 | 56 |
| Combined before, 12M | 32,768 | 11,993,088 | 0.116669 | 1 | 2 | 63 | 415 | 471 | 90 | 0 | 0 | 0 | 1,042 |
| Combined after, 12M | 32,768 | 11,993,088 | 0.116241 | 1 | 2 | 65 | 463 | 504 | 47 | 0 | 0 | 0 | 1,082 |
| Combined before, 32M | 32,768 | 21,266,432 | 0.150116 | 1 | 2 | 63 | 415 | 471 | 269 | 68 | 33 | 1 | 1,323 |
| Combined after, 32M | 32,768 | 23,953,408 | 0.162933 | 1 | 2 | 65 | 463 | 504 | 308 | 94 | 40 | 1 | 1,478 |

At 12M, the additional parents found early in breadth-first order left less budget
for depth 5. The new run gained 85 rows and missed 45 previous depth-5 rows, a net
gain of 40. At 32M both runs finished within budget. The new run retained all 1,323
previous names and added [155 verified names](gw2-content-namespaces-yt1.txt), 32 of
which have a verified child. All combined runs hit the candidate cap. No run reported
ambiguous rows. Repeating the new 32M run produced byte-identical JSON.

**Spaces are part of the hashed names.** In the new 32M run, 83 full paths contained
spaces. The final segment contained spaces in 64 rows, representing ten distinct
spellings. For example, `Strike Mission` matched under `Gw2.Common.Script`. Neither
`StrikeMission` nor `Strike_Mission` matched there. The only underscore-bearing
segment recovered was the literal `_Dialog` in 25 rows. Both chapter paths below
corroborate the spaced `Arch Rebuild Post Scarlet` and `X06 Story` ancestors.

| Index | Code | Full name |
|---:|---|---|
| 21796 | `0FAOM` | `Gw2.Common.Script.Strike Mission` |
| 35941 | `wBv2/` | `Gw2.World.Tyria.Valley.Arch Rebuild Post Scarlet.Season One Recap` |
| 35947 | `Ulj/2` | `Gw2.World.Tyria.Valley.Arch Rebuild Post Scarlet.X06 Story.Ch00A._Dialog` |
| 35950 | `xVVU/` | `Gw2.World.Tyria.Valley.Arch Rebuild Post Scarlet.X06 Story.Ch01B._Dialog` |

```powershell
gw2dat_cli content --dat $env:GW2_TEST_DAT --namespaces --verify-names --name-source devtools
gw2dat_cli content --dat $env:GW2_TEST_DAT --namespaces --verify-names --max-name-attempts 32000000
```

## Earlier NH1 coverage

These historical runs predate the screenshot vocabulary and the integration baseline
used for YT1. They used the 36,743-row archive and a 12M budget unless otherwise
shown. Depth 0 is the root. An independent hash check reproduced every accepted
code, and each stored parent matched the accepted name's dotted prefix.

| Source | Candidates | Attempts | Expected incidental | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | Total |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Content schema | 256 | 13,824 | 0.000198 | 1 | 2 | 14 | 31 | 21 | 5 | 0 | 0 | 0 | 74 |
| Name-guess vocabularies | 354 | 2,478 | 0.000085 | 1 | 2 | 4 | 1 | 1 | 0 | 0 | 0 | 0 | 9 |
| Census word list | 27,033 | 675,825 | 0.010700 | 1 | 2 | 11 | 21 | 30 | 9 | 0 | 0 | 0 | 74 |
| cntc string tables | 32,768 | 11,993,088 | 0.112366 | 1 | 2 | 59 | 393 | 367 | 95 | 0 | 0 | 0 | 917 |
| Combined (default) | 32,768 | 11,993,088 | 0.113647 | 1 | 2 | 60 | 407 | 430 | 100 | 0 | 0 | 0 | 1,000 |
| Combined, literal | 22,276 | 11,984,488 | 0.090142 | 1 | 2 | 59 | 396 | 393 | 200 | 41 | 4 | 0 | 1,096 |
| Combined, 32M budget | 32,768 | 18,808,832 | 0.138000 | 1 | 2 | 60 | 407 | 430 | 219 | 49 | 20 | 1 | 1,189 |
| Combined, literal, 32M budget | 22,276 | 12,296,352 | 0.091532 | 1 | 2 | 59 | 396 | 393 | 200 | 41 | 19 | 1 | 1,112 |
| Combined with census | 32,768 | 11,993,088 | 0.114655 | 1 | 2 | 61 | 408 | 444 | 93 | 0 | 0 | 0 | 1,009 |
| Combined with census, literal | 28,948 | 11,984,472 | 0.107085 | 1 | 2 | 59 | 399 | 404 | 131 | 0 | 0 | 0 | 996 |
| Combined with census, literal, 32M budget | 28,948 | 16,239,828 | 0.120538 | 1 | 2 | 59 | 399 | 404 | 200 | 41 | 19 | 1 | 1,126 |

The strings-only, default combined, and combined-with-census runs hit the
candidate cap and reached the default attempt budget. With 32M attempts
allowed, the variants run without census words still hit the candidate cap and
finished in 18,808,832 attempts. It covered all 1,112 rows of the extended
literal run and 77 more. The two 12M runs without census words together verified
1,151 rows and agreed on every shared row.

Without census words, the extended literal run reached depth 8 in 12,296,352
attempts. Adding the census list recovered 14 more rows at the same maximum
depth. Every run reported zero ambiguous rows. Two default runs produced
byte-identical JSON.

```powershell
gw2dat_cli content --dat '<Guild Wars 2>\Gw2.dat' --namespaces --verify-names `
  --word-list census-words.txt --literal-words --max-name-attempts 32000000
```

## Thirty deepest verified examples

The extended run found one row at depth 8 and 19 at depth 7. The remaining ten
examples are from depth 6.

| Depth | Index | Code | Full name |
|---:|---:|---|---|
| 8 | 36266 | `RzQBz` | `Gw2.World.Tyria.Wild.Delta.Audio.Areas.Events.Music` |
| 7 | 3164 | `s5TAj` | `Gw2.Common.Effect.Audio.Skill.Player.Engineer.Spear` |
| 7 | 3167 | `QMcMa` | `Gw2.Common.Effect.Audio.Skill.Player.Guardian.Spear` |
| 7 | 26633 | `n5Dgj` | `Gw2.World.Tyria.Alpine.Cascades.Audio.Areas.Weather` |
| 7 | 27668 | `BH2QZ` | `Gw2.World.Tyria.Desert.River.Audio.Areas.Wind` |
| 7 | 27735 | `j/Kdg` | `Gw2.World.Tyria.Desert.Torment.Audio.Areas.Awakened` |
| 7 | 27759 | `TJk3L` | `Gw2.World.Tyria.Desert.Torment.Audio.Source.Sand` |
| 7 | 27762 | `qJsMD` | `Gw2.World.Tyria.Desert.Torment.Audio.Source.Water` |
| 7 | 27763 | `IH/05` | `Gw2.World.Tyria.Desert.Torment.Audio.Source.Wood` |
| 7 | 29975 | `Tjl5c` | `Gw2.World.Tyria.Magic.Coast.Audio.Areas.Ocean` |
| 7 | 29978 | `1ZmEO` | `Gw2.World.Tyria.Magic.Coast.Audio.Areas.Wind` |
| 7 | 29991 | `8tKNC` | `Gw2.World.Tyria.Magic.Coast.Audio.Events.Music` |
| 7 | 32141 | `B/SJ9` | `Gw2.World.Tyria.Raid.E1R4.Audio.Source.Jade` |
| 7 | 32142 | `x+DGN` | `Gw2.World.Tyria.Raid.E1R4.Audio.Source.Saul` |
| 7 | 32355 | `SNaxm` | `Gw2.World.Tyria.Regrown.Blood.Audio.Areas.Alpine` |
| 7 | 32540 | `1eTFB` | `Gw2.World.Tyria.Sky.Dream.Audio.Areas.Music` |
| 7 | 32541 | `IdgPX` | `Gw2.World.Tyria.Sky.Dream.Audio.Areas.Wind` |
| 7 | 36264 | `J+6I8` | `Gw2.World.Tyria.Wild.Delta.Audio.Areas.Events` |
| 7 | 36277 | `cOsr6` | `Gw2.World.Tyria.Wild.Delta.Audio.Areas.Water` |
| 7 | 36278 | `/BCK/` | `Gw2.World.Tyria.Wild.Delta.Audio.Areas.Weather` |
| 6 | 2948 | `Cbs2o` | `Gw2.Common.Effect.Audio.Event.Raid.E2R3` |
| 6 | 2949 | `UYMsA` | `Gw2.Common.Effect.Audio.Event.Raid.Strike` |
| 6 | 3009 | `YOIzN` | `Gw2.Common.Effect.Audio.Map.Risen.Reclaimed` |
| 6 | 3151 | `HGyU1` | `Gw2.Common.Effect.Audio.Skill.Creature.SAB` |
| 6 | 3152 | `yMQWy` | `Gw2.Common.Effect.Audio.Skill.Player.Common` |
| 6 | 3156 | `xYHF5` | `Gw2.Common.Effect.Audio.Skill.Player.Elementalist` |
| 6 | 3160 | `iW39d` | `Gw2.Common.Effect.Audio.Skill.Player.Engineer` |
| 6 | 3165 | `qWcXw` | `Gw2.Common.Effect.Audio.Skill.Player.Guardian` |
| 6 | 3168 | `s7PwR` | `Gw2.Common.Effect.Audio.Skill.Player.Mesmer` |
| 6 | 3170 | `OMHVz` | `Gw2.Common.Effect.Audio.Skill.Player.Necromancer` |
