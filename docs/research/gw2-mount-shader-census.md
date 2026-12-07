---
id: gw2-mount-shader-census
type: research
title: "GW2 mount-skin shader census (2026-11-07)"
topics:
  - materials-shaders
  - equipment
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation:
  - src/exportgltf/shader_profiles.cpp
samples: []
description: Census of the AMATs (shaders) used by GW2 mount skins and which are already ported to Castlemist (2026-11-07)
---

# GW2 mount-skin shader census (2026-11-07)

Read-only survey: every mount skin in the public API (`/v2/mounts/skins`, 489 skins), resolved to its MODL files and their materials' AMAT ids, then checked against what the Castlemist pipeline already handles.

## Method

1. Skin -> files: `gw2dat_cli users --content-type 302 --content-id <skin>` (content map). 488 of 489 skins resolve; skin 861 Exuberant Lioness Skyscale returns no files.
2. Files -> materials: `gw2dat_cli model --template dumps/packfile/gw2_packfile.json --file-id <f>` for all 1345 files (icons fail as "not a PF packfile"; 487 MODL files load). Per material: `materialFile` (the AMAT); mesh = some `meshes[].materialIndex` uses it; particle = some `effects.clouds[].materialIndex` uses it.
3. Ported = the AMAT id is in `src/exportgltf/shader_profiles.cpp` (the fx-parity worktree and master have the same table) outside an `unsupported(...)` entry, or in the AV2024 copies of `CastlemistMaterials.cs`, `PoiyomiMaterials.cs`, `GW2Core.cginc`, `GW2Particle.cginc`, `Shaders/README.md` (the AV2024 shaders are ahead of the repo). **UNPROVEN as "ported":** a mention means the pipeline knows the AMAT (a profile, a family pin or a block), not that the look was checked against the game.
4. Not captured: streak (ribbon) materials. The `model` JSON has no streak list, so their materials fall into "unused-material" (36 AMATs that no mesh or cloud references: streak materials and spare slots). A skin counts once per AMAT even when several of its models use it.

## Totals

- distinct AMATs: **213** (110 mesh, 67 particle, 36 unused/streak slots)
- used by a mesh or particle: 177; already known to the pipeline: 30; **unported: 147** (100 mesh, 47 particle)
- Musa's warclaw (skin 560, model 3106876): 1875310 fur, 2344197 eye, 2109997 / 1913772 / 2069688 particles are unported (being translated in docs/research/gw2-mount-shaders.md); 2069382 saddle has a profile; 709206 distortion particles are ported (GW2 Distort).

## Port priority (unported, by skins covered)

| # | AMAT | kind | skins | mounts | Musa's warclaw |
|---|---|---|---|---|---|
| 1 | 1749831 | mesh | 151 | Gr Ra RB Sk Ss Sp Wc |  |
| 2 | 1861600 | particle | 142 | Gr Ja Ra RB Sk Ss Sp Tu Wc |  |
| 3 | 2123481 | mesh | 100 | Gr Ja Ra RB Sk Ss Sp Wc |  |
| 4 | 2163247 | mesh | 60 | Gr Ja Ra RB Sk Ss Sp Tu Wc |  |
| 5 | 1861601 | particle | 56 | Gr Ja Ra RB Sk Ss Sp Wc |  |
| 6 | 2069688 | particle | 48 | Gr Ja Ra RB Sk Ss Sp Tu Wc | YES |
| 7 | 1750285 | mesh | 41 | Gr Ja RB Sk Sp |  |
| 8 | 1913772 | particle | 35 | Gr Ja Ra RB Sk Ss Sp Tu Wc | YES |
| 9 | 1861654 | particle | 33 | Gr Ja Ra RB Sk Ss Sp Tu Wc |  |
| 10 | 2286642 | particle | 30 | Gr Ja RB Sk Ss Sp Tu Wc |  |
| 11 | 1862458 | mesh | 29 | Gr Ja Ra RB Sk Ss Sp Wc |  |
| 12 | 1996483 | particle | 27 | RB |  |
| 13 | 1996484 | particle | 27 | RB |  |
| 14 | 2069541 | mesh | 27 | Gr Ja Ra Sk Ss Sp |  |
| 15 | 2237384 | mesh | 27 | Gr Ja Ra RB Sk Ss Sp Tu Wc |  |
| 16 | 1996481 | mesh | 26 | Ra RB Tu |  |
| 17 | 1862574 | particle | 24 | Gr Ja Ra RB Sk Ss Sp Wc |  |
| 18 | 1876608 | mesh | 24 | Gr Ja Ra RB Sk Ss Sp Wc |  |
| 19 | 2344197 | mesh | 24 | Ra RB Sk Ss Tu Wc | YES |
| 20 | 1861599 | particle | 23 | Gr Ja Ra RB Sk Ss Sp Wc |  |
| 21 | 1996480 | mesh | 23 | RB |  |
| 22 | 2179689 | mesh | 23 | Gr Ja Ra Ss Sp Tu Wc |  |
| 23 | 2083619 | mesh | 22 | Gr Ja Ra RB Sk Ss Sp Tu Wc |  |
| 24 | 2237342 | mesh | 22 | Gr Ja Sk Ss Sp |  |
| 25 | 2191675 | particle | 21 | Gr Ja Ra Sk Ss Sp Tu |  |
| 26 | 1947434 | mesh | 20 | Gr Ja Ra RB Sk Ss Sp Tu Wc |  |
| 27 | 1996486 | mesh | 18 | Ra RB |  |
| 28 | 2127753 | particle | 18 | Gr Ja Ra RB Sk Ss Sp Tu Wc |  |
| 29 | 1875133 | particle | 17 | Gr Ja Ra RB Ss Sp Wc |  |
| 30 | 2197952 | mesh | 17 | Gr Ja Ra Ss Tu |  |

Mount codes: Gr griffon, Ja jackal, Ra raptor, RB roller beetle, Sk skimmer, Ss skyscale, Sp springer, Tu siege turtle, Wc warclaw.

Notes: 1749831 is the base dyed mount-body shader (the Springer/Raptor body; ps 68 already disassembled for the dye research in docs/research/gw2-shader-dyes.md) and covers the most skins. 1861600 / 1861601 / 1861654 / 1861599 are particle shaders shared by almost every mount type. 1875310 (the nian fur) covers 16 skins across 8 mount types.

## Full table

| AMAT | kind | skins | models | mounts | ported | where |
|---|---|---|---|---|---|---|
| 2069382 (W) | mesh | 203 | 203 | Gr Ja Ra RB Sk Ss Sp Tu Wc | yes | profiles(fx-parity), profiles(master) |
| 1749831 | mesh | 151 | 151 | Gr Ra RB Sk Ss Sp Wc | **no** |  |
| 1861600 | particle | 142 | 142 | Gr Ja Ra RB Sk Ss Sp Tu Wc | **no** |  |
| 2123481 | mesh | 100 | 100 | Gr Ja Ra RB Sk Ss Sp Wc | **no** |  |
| 1861726 | unused-material | 71 | 71 | Gr Ja Ra RB Sk Ss Sp Tu Wc | **no** |  |
| 709206 (W) | particle | 64 | 64 | Gr Ja Ra RB Sk Ss Sp Tu Wc | yes | CastlemistMaterials.cs(AV2024), Shaders/README(AV2024), profiles(fx-parity), profiles(master) |
| 2163247 | mesh | 60 | 60 | Gr Ja Ra RB Sk Ss Sp Tu Wc | **no** |  |
| 1861601 | particle | 56 | 56 | Gr Ja Ra RB Sk Ss Sp Wc | **no** |  |
| 2069688 (W) | particle | 48 | 48 | Gr Ja Ra RB Sk Ss Sp Tu Wc | **no** |  |
| 1750285 | mesh | 41 | 41 | Gr Ja RB Sk Sp | **no** |  |
| 1861725 | unused-material | 39 | 39 | Gr Ja Ra RB Sk Ss Sp Wc | **no** |  |
| 1913772 (W) | particle | 35 | 35 | Gr Ja Ra RB Sk Ss Sp Tu Wc | **no** |  |
| 1861654 | particle | 33 | 33 | Gr Ja Ra RB Sk Ss Sp Tu Wc | **no** |  |
| 19116 | particle | 31 | 31 | Sk | yes | CastlemistMaterials.cs(AV2024), GW2Particle.cginc, profiles(fx-parity), profiles(master) |
| 2286642 | particle | 30 | 30 | Gr Ja RB Sk Ss Sp Tu Wc | **no** |  |
| 1862458 | mesh | 29 | 29 | Gr Ja Ra RB Sk Ss Sp Wc | **no** |  |
| 49624 | unused-material | 27 | 27 | RB | yes | CastlemistMaterials.cs(AV2024), profiles(fx-parity), profiles(master) |
| 1996482 | unused-material | 27 | 27 | RB | **no** |  |
| 1996483 | particle | 27 | 27 | RB | **no** |  |
| 1996484 | particle | 27 | 27 | RB | **no** |  |
| 2069541 | mesh | 27 | 27 | Gr Ja Ra Sk Ss Sp | **no** |  |
| 2237384 | mesh | 27 | 27 | Gr Ja Ra RB Sk Ss Sp Tu Wc | **no** |  |
| 1996481 | mesh | 26 | 26 | Ra RB Tu | **no** |  |
| 1862574 | particle | 24 | 24 | Gr Ja Ra RB Sk Ss Sp Wc | **no** |  |
| 1876608 | mesh | 24 | 24 | Gr Ja Ra RB Sk Ss Sp Wc | **no** |  |
| 2344197 (W) | mesh | 24 | 24 | Ra RB Sk Ss Tu Wc | **no** |  |
| 729279 | unused-material | 23 | 23 | Gr Ja Ra Ss Sp Wc | yes | CastlemistMaterials.cs(AV2024) |
| 1861599 | particle | 23 | 23 | Gr Ja Ra RB Sk Ss Sp Wc | **no** |  |
| 1996480 | mesh | 23 | 23 | RB | **no** |  |
| 2179689 | mesh | 23 | 23 | Gr Ja Ra Ss Sp Tu Wc | **no** |  |
| 2083619 | mesh | 22 | 22 | Gr Ja Ra RB Sk Ss Sp Tu Wc | **no** |  |
| 2237342 | mesh | 22 | 22 | Gr Ja Sk Ss Sp | **no** |  |
| 1875165 | unused-material | 21 | 21 | Gr Ja Ra RB Sk Ss Sp Tu Wc | **no** |  |
| 2191675 | particle | 21 | 21 | Gr Ja Ra Sk Ss Sp Tu | **no** |  |
| 1947434 | mesh | 20 | 20 | Gr Ja Ra RB Sk Ss Sp Tu Wc | **no** |  |
| 47396 | mesh | 19 | 19 | Gr Ja Ra RB Sk Ss Sp Wc | yes | CastlemistMaterials.cs(AV2024), Shaders/README(AV2024), profiles(fx-parity), profiles(master) |
| 1711832 | particle | 19 | 19 | Gr Ra Sk Sp Tu Wc | yes | CastlemistMaterials.cs(AV2024) |
| 2191676 | unused-material | 19 | 19 | Gr Ja Ra Sk Ss Sp Wc | **no** |  |
| 20760 | particle | 18 | 18 | Gr Ja Ra RB Sk Ss Sp Tu Wc | yes | CastlemistMaterials.cs(AV2024), GW2Particle.cginc, profiles(fx-parity), profiles(master) |
| 1996486 | mesh | 18 | 18 | Ra RB | **no** |  |
| 2127753 | particle | 18 | 18 | Gr Ja Ra RB Sk Ss Sp Tu Wc | **no** |  |
| 23507 | mesh | 17 | 17 | Tu | yes | CastlemistMaterials.cs(AV2024), profiles(fx-parity), profiles(master) |
| 1875133 | particle | 17 | 17 | Gr Ja Ra RB Ss Sp Wc | **no** |  |
| 2197952 | mesh | 17 | 17 | Gr Ja Ra Ss Tu | **no** |  |
| 2563815 | mesh | 17 | 17 | Tu | **no** |  |
| 14603 | mesh | 16 | 16 | RB | **no** |  |
| 1749692 | mesh | 16 | 16 | Ja Sk | yes | profiles(fx-parity), profiles(master) |
| 1861863 | particle | 16 | 16 | Gr Ja Ra Sk Ss Sp Wc | **no** |  |
| 1862572 | particle | 16 | 16 | Gr Ja Ra Sk Sp | **no** |  |
| 1875310 (W) | mesh | 16 | 16 | Gr Ja Ra RB Sk Ss Sp Wc | **no** |  |
| 1964227 | mesh | 16 | 16 | Gr Ja Ra RB Sk Ss Sp Wc | **no** |  |
| 2237140 | unused-material | 16 | 16 | Gr Ja Ra RB Sk Ss Tu Wc | **no** |  |
| 19092 | particle | 15 | 15 | Gr Ja Ra RB Sk Ss Tu Wc | yes | CastlemistMaterials.cs(AV2024), GW2Particle.cginc, profiles(fx-parity), profiles(master) |
| 1875166 | mesh | 15 | 15 | Gr Ja Ra RB Sk Ss Sp Tu Wc | **no** |  |
| 1998428 | particle | 15 | 15 | Tu | yes | CastlemistMaterials.cs(AV2024), GW2Particle.cginc |
| 2109997 (W) | particle | 15 | 15 | Gr Ja Ra RB Sk Ss Sp Tu Wc | **no** |  |
| 2329257 | particle | 15 | 15 | Gr Ja Ra Sk Ss Sp Tu Wc | **no** |  |
| 2472137 | mesh | 15 | 15 | Tu | **no** | Shaders/README(AV2024), profiles(fx-parity), profiles(master) |
| 1983561 | mesh | 14 | 14 | Gr Ja Ra Sk Sp Wc | **no** |  |
| 2270280 | unused-material | 14 | 14 | Gr Ja Ra Ss Tu Wc | **no** |  |
| 27305 | mesh | 13 | 13 | Tu | yes | profiles(fx-parity), profiles(master) |
| 1862573 | particle | 13 | 13 | Ja | **no** |  |
| 2191674 | particle | 13 | 13 | Gr Ja Ra Sk Ss Sp Tu Wc | **no** |  |
| 2453946 | particle | 13 | 13 | Ja Ra RB Sk Ss Tu Wc | **no** |  |
| 664750 | particle | 12 | 12 | Tu | yes | CastlemistMaterials.cs(AV2024), GW2Particle.cginc |
| 1875134 | mesh | 12 | 12 | Gr Ja Ra RB Sk Ss Sp Wc | **no** |  |
| 13831 | mesh | 11 | 11 | Ss Tu Wc | yes | profiles(fx-parity), profiles(master) |
| 2190875 | particle | 11 | 11 | Gr Ja Ra Sk Sp Tu Wc | **no** |  |
| 2323863 | mesh | 11 | 11 | Tu | **no** |  |
| 2563814 | mesh | 11 | 11 | Tu | **no** |  |
| 1875132 | unused-material | 10 | 10 | Gr Ra Sk Ss Wc | **no** |  |
| 1875572 | mesh | 10 | 10 | Gr Ja Ra RB Sk Sp Wc | **no** |  |
| 1876092 | unused-material | 10 | 10 | Gr Ja Ra RB Sk Ss Sp Wc | **no** |  |
| 2069648 | mesh | 10 | 10 | Gr Ja Ra Ss Sp Tu Wc | **no** |  |
| 2286538 | mesh | 10 | 10 | Gr Ja Ra Ss Sp Tu Wc | **no** |  |
| 1862457 | mesh | 9 | 9 | Gr Ja Ra Sk Sp | **no** |  |
| 2665504 | mesh | 9 | 9 | Gr Ja Sp | **no** |  |
| 882183 | particle | 8 | 8 | Gr Ja Ra Sk Ss Sp Tu | yes | CastlemistMaterials.cs(AV2024), GW2Particle.cginc, Shaders/README(AV2024) |
| 2127752 | unused-material | 8 | 8 | Gr RB Ss Wc | **no** |  |
| 2237203 | unused-material | 8 | 8 | Gr Ja Ra Sk Ss Wc | **no** |  |
| 2286748 | mesh | 8 | 8 | Gr Ja Ra Ss Sp Wc | **no** |  |
| 2286749 | mesh | 8 | 8 | Gr Ja Ra Ss Sp Wc | **no** |  |
| 2329258 | mesh | 8 | 8 | Gr Ra Ss Sp Wc | **no** |  |
| 2376891 | particle | 8 | 8 | Gr Ja Ra Sk Ss Tu | **no** |  |
| 3365873 | mesh | 8 | 8 | Gr Ja Sp Wc | **no** |  |
| 1862456 | particle | 7 | 7 | Gr Ja Ra Sk Sp | **no** |  |
| 1932968 | unused-material | 7 | 7 | Gr Ja Ra Sk Sp Wc | **no** |  |
| 1977922 | mesh | 7 | 7 | Gr Ja Ra RB Sk Sp Wc | **no** |  |
| 2069558 | mesh | 7 | 7 | Gr Ja Sk Sp | **no** |  |
| 2127754 | particle | 7 | 7 | Gr Ra RB Ss Wc | **no** |  |
| 2127967 | unused-material | 7 | 7 | Ja Ra Sp | **no** |  |
| 2213110 | mesh | 7 | 7 | Gr Ja Ra Sk Sp Wc | **no** |  |
| 2329259 | mesh | 7 | 7 | Gr Ra Ss Sp Wc | yes | profiles(fx-parity), profiles(master) |
| 13822 | mesh | 6 | 6 | Ra Sk | yes | profiles(fx-parity), profiles(master) |
| 1875309 | mesh | 6 | 6 | Gr Ra Sk Sp | **no** |  |
| 2056070 | particle | 6 | 6 | Gr Ja Ra Sk Sp Wc | **no** |  |
| 2286641 | particle | 6 | 6 | Gr Ja Sk Sp Wc | **no** |  |
| 2406930 | particle | 6 | 6 | Gr Ja RB Sp | **no** |  |
| 2677853 | mesh | 6 | 6 | Gr Ja Ra Ss Sp | **no** |  |
| 2700400 | mesh | 6 | 6 | Gr Ja Ra Sk Ss Tu | **no** |  |
| 464707 | particle | 5 | 5 | Gr Ra Sk Sp Wc | yes | CastlemistMaterials.cs(AV2024) |
| 1710790 | particle | 5 | 5 | Gr Ja Ra Sk Sp | yes | CastlemistMaterials.cs(AV2024), GW2Particle.cginc |
| 1821458 | particle | 5 | 5 | Gr Ra RB Tu | **no** |  |
| 1875571 | particle | 5 | 5 | Ra Sk Sp | **no** |  |
| 2069819 | unused-material | 5 | 5 | Gr Ja Ra Sp Wc | **no** |  |
| 2156028 | mesh | 5 | 5 | Ra Sk Ss | **no** |  |
| 2191779 | mesh | 5 | 5 | Gr Ra Sk Sp Wc | **no** |  |
| 2213111 | mesh | 5 | 5 | Gr Ja Ra Sk Sp | **no** |  |
| 2323964 | mesh | 5 | 5 | RB | **no** |  |
| 2576522 | mesh | 5 | 5 | Tu | **no** |  |
| 2672262 | mesh | 5 | 5 | Ra Sk Ss Tu | **no** |  |
| 13361 | mesh | 4 | 4 | Gr Ra Sk | yes | profiles(fx-parity), profiles(master) |
| 2015524 | mesh | 4 | 4 | Gr Ja Sk Sp | **no** |  |
| 2123479 | unused-material | 4 | 4 | Sk | **no** |  |
| 2127817 | mesh | 4 | 4 | Ja Ss Sp Wc | **no** |  |
| 2162656 | particle | 4 | 4 | Gr Ja Ra Ss | **no** |  |
| 3107176 | mesh | 4 | 4 | Gr Ja Sp | **no** |  |
| 43014 | unused-material | 3 | 3 | RB Sp | **no** |  |
| 43955 | particle | 3 | 3 | Ra RB Sp | yes | CastlemistMaterials.cs(AV2024), GW2Particle.cginc |
| 50686 | particle | 3 | 3 | Gr Ja Sp | yes | CastlemistMaterials.cs(AV2024), GW2Particle.cginc |
| 1876095 | unused-material | 3 | 3 | Gr Ja Ss | **no** |  |
| 1891695 | particle | 3 | 3 | Ja Ra Sp | **no** |  |
| 2109950 | particle | 3 | 3 | Ss Wc | **no** |  |
| 2123480 | mesh | 3 | 3 | Sk | **no** |  |
| 2123482 | mesh | 3 | 3 | Sk | **no** |  |
| 2127693 | mesh | 3 | 3 | Ja RB | **no** |  |
| 2191509 | unused-material | 3 | 3 | Ja Wc | **no** |  |
| 2329403 | mesh | 3 | 3 | Ja Ra Sk | **no** |  |
| 2376964 | particle | 3 | 3 | Ja Ss Wc | **no** |  |
| 2419037 | mesh | 3 | 3 | Ss | **no** |  |
| 2419094 | mesh | 3 | 3 | Gr Ss | **no** |  |
| 2419308 | unused-material | 3 | 3 | Ja RB Sk | **no** |  |
| 2508306 | mesh | 3 | 3 | Ja Sk Ss | **no** |  |
| 54360 | particle | 2 | 2 | Ra Tu | yes | CastlemistMaterials.cs(AV2024), GW2Particle.cginc |
| 740032 | particle | 2 | 2 | Ss | yes | CastlemistMaterials.cs(AV2024) |
| 1190410 | mesh | 2 | 2 | Ss | **no** |  |
| 1634261 | mesh | 2 | 2 | Ra Tu | **no** |  |
| 1875415 | unused-material | 2 | 2 | Sk | **no** |  |
| 1876122 | particle | 2 | 2 | Ss | **no** |  |
| 1876595 | mesh | 2 | 2 | Ja Sk | **no** |  |
| 1876825 | particle | 2 | 2 | Ja Sk | **no** |  |
| 1996485 | mesh | 2 | 2 | RB Ss | **no** |  |
| 2010220 | mesh | 2 | 2 | RB | **no** |  |
| 2038683 | mesh | 2 | 2 | Ss | **no** |  |
| 2191595 | mesh | 2 | 2 | RB | **no** |  |
| 2191607 | unused-material | 2 | 2 | RB | **no** |  |
| 2281193 | mesh | 2 | 2 | Ra Tu | **no** |  |
| 2281194 | mesh | 2 | 2 | Ra Tu | **no** |  |
| 2306901 | mesh | 2 | 2 | Gr Ss | **no** |  |
| 2329375 | mesh | 2 | 2 | Ja Ss | **no** |  |
| 2332253 | particle | 2 | 2 | Ja Ss | **no** |  |
| 2419175 | mesh | 2 | 2 | Gr Ss | **no** |  |
| 2659963 | particle | 2 | 2 | Ra Tu | **no** |  |
| 2659965 | particle | 2 | 2 | Ss Tu | **no** |  |
| 2660226 | mesh | 2 | 2 | Tu | **no** |  |
| 3123752 | mesh | 2 | 2 | Sk Ss | **no** |  |
| 14165 | mesh | 1 | 1 | Ja | yes | profiles(fx-parity), profiles(master) |
| 19255 | particle | 1 | 1 | RB | yes | CastlemistMaterials.cs(AV2024), GW2Particle.cginc, profiles(fx-parity), profiles(master) |
| 24297 | particle | 1 | 1 | Sk | yes | CastlemistMaterials.cs(AV2024), GW2Particle.cginc |
| 27302 | particle | 1 | 1 | Ja | yes | CastlemistMaterials.cs(AV2024), GW2Particle.cginc |
| 44558 | particle | 1 | 1 | Sp | yes | CastlemistMaterials.cs(AV2024) |
| 46230 | mesh | 1 | 1 | Sk | **no** |  |
| 53182 | particle | 1 | 1 | Wc | yes | CastlemistMaterials.cs(AV2024), GW2Particle.cginc |
| 53452 | unused-material | 1 | 1 | Ra | yes | CastlemistMaterials.cs(AV2024) |
| 866174 | particle | 1 | 1 | Sk | **no** |  |
| 904569 | unused-material | 1 | 1 | Ja | **no** |  |
| 958020 | particle | 1 | 1 | Ja | yes | CastlemistMaterials.cs(AV2024), GW2Particle.cginc |
| 958055 | particle | 1 | 1 | Sp | **no** |  |
| 1749691 | particle | 1 | 1 | Ja | **no** |  |
| 1861862 | unused-material | 1 | 1 | Sk | **no** |  |
| 1876824 | unused-material | 1 | 1 | Ja | **no** |  |
| 1876826 | mesh | 1 | 1 | Ja | **no** |  |
| 1876850 | mesh | 1 | 1 | Ja | **no** |  |
| 1913773 | unused-material | 1 | 1 | Sk | **no** |  |
| 1964311 | mesh | 1 | 1 | Sp | **no** |  |
| 1964491 | mesh | 1 | 1 | Ja | **no** |  |
| 2015391 | mesh | 1 | 1 | Ra | **no** |  |
| 2037851 | unused-material | 1 | 1 | Sk | **no** |  |
| 2056109 | particle | 1 | 1 | Gr | **no** |  |
| 2056412 | mesh | 1 | 1 | Gr | **no** |  |
| 2069377 | mesh | 1 | 1 | RB | **no** |  |
| 2069378 | particle | 1 | 1 | RB | **no** |  |
| 2069557 | mesh | 1 | 1 | Gr | **no** |  |
| 2075813 | mesh | 1 | 1 | Sp | **no** |  |
| 2082689 | unused-material | 1 | 1 | Gr | **no** |  |
| 2109949 | unused-material | 1 | 1 | Wc | **no** |  |
| 2109951 | mesh | 1 | 1 | Wc | **no** |  |
| 2127692 | unused-material | 1 | 1 | RB | **no** |  |
| 2127968 | mesh | 1 | 1 | Ja | **no** |  |
| 2191510 | particle | 1 | 1 | Wc | **no** |  |
| 2192104 | mesh | 1 | 1 | Ja | **no** |  |
| 2245377 | unused-material | 1 | 1 | Gr | **no** |  |
| 2261384 | mesh | 1 | 1 | Wc | **no** |  |
| 2306900 | mesh | 1 | 1 | Ss | **no** |  |
| 2329310 | mesh | 1 | 1 | Sk | **no** |  |
| 2332256 | mesh | 1 | 1 | Sk | **no** |  |
| 2344196 | mesh | 1 | 1 | Wc | **no** |  |
| 2449464 | mesh | 1 | 1 | Sk | **no** |  |
| 2485712 | unused-material | 1 | 1 | RB | **no** |  |
| 2485713 | unused-material | 1 | 1 | RB | **no** |  |
| 2485714 | unused-material | 1 | 1 | RB | **no** |  |
| 2485759 | mesh | 1 | 1 | Ss | **no** |  |
| 2485852 | mesh | 1 | 1 | Ra | **no** |  |
| 2485853 | mesh | 1 | 1 | Ra | **no** |  |
| 2498640 | particle | 1 | 1 | Wc | **no** |  |
| 2508307 | mesh | 1 | 1 | Sk | **no** |  |
| 2508322 | mesh | 1 | 1 | Sk | **no** |  |
| 2660326 | mesh | 1 | 1 | Tu | **no** |  |
| 2789610 | mesh | 1 | 1 | Tu | **no** |  |
| 3023060 | mesh | 1 | 1 | Tu | **no** |  |
| 3188517 | mesh | 1 | 1 | Ra | **no** |  |
| 3780649 | particle | 1 | 1 | Tu | **no** |  |
| 3796559 | particle | 1 | 1 | Sk | **no** |  |

(W) = used by Musa's Heavenly Thunder Nian warclaw.

Scratch data (session scratchpad census/): skins_files.json, models.jsonl, ported.json, census_rows.json.
