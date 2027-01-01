---
id: gw2-picture-search
type: research
title: "Which file is this picture? How the search by picture works (2026-12-30)"
topics:
  - textures
  - performance
confidence: high
validation: partially-validated
provenance:
  - The archive of 2026-12-29 - all 453,009 textures and pictures the index knows
  - Changed copies (smaller, JPEG, cut, darker, framed, on another background) of up to 800 of them, looked for among all of them
  - 144 parts of photos and 600 parts of simple icons that are not in the game, to see false finds
implementation:
  - include/castlemist/extract/picture_search.h
  - src/extract/picture_search.cpp
  - src/extract/picture_prints.cpp
  - include/castlemist/ui/shell_picture_search.h
  - src/ui/shell_picture_search.cpp
samples:
  - tests/test_extract_picture_search.cpp
  - tests/test_picture_search_dat.cpp
---

# Which file is this picture? (2026-12-30)

Pictures and sound > Search by picture and `gw2dat_cli picture-search` look for the file of a picture. Every
texture is read once and described by an 8 x 8 grid of mean colors. The given picture gets the same
description, and the nearest ones are the answer. How it is used is in
[Search by picture](../using/tools/search-by-picture.md).

## Summary

| Question | Answer |
|---|---|
| Does it find a changed copy? | first place in 92 to 100 % of the copies, see the table below |
| How long is the reading? | 327 s for 433,009 files and 49.2 GB, on a busy PC with 8 threads of the lowest priority |
| How big is the file? | 97 MB for the whole game, read back in 0.1 s |
| How long is a search? | 0.10 to 0.14 s over all descriptions |
| Does it find things that are not there? | photos: no (0 of 144). Very simple icons: sometimes (64 of 600 parts) |

## What is described

| Left out or not | Files |
|---|---|
| described | 275,676 |
| one color only, nothing to compare | 9,353 |
| normal maps and masks (`3DCX`, `DXTA`), only their first 32 KB is read | 167,980 |
| unreadable | 0 |

The smallest mip with at least 64 pixels on a side is decoded, not the full picture. 87,792
of the descriptions are of see-through pictures. These keep the colors weighted by how solid they are,
and how empty each cell is. So an icon can be compared with a screenshot where something else is
behind it.

**The checksum in the archive's file table does not tell which contents are equal.** 453,009 textures
have only 76,702 different values. Of 400 pairs with the same checksum and size, 356 had different
bytes. So a description is kept for the next version of the game only when the file's id, place, size,
flags and checksum are all the same.

## Three descriptions, measured

Each was tried on changed copies of the same kind, looked for among all described files. "First" means
that the right file, or an equal picture, is in the first place; "ten" that it is under the first ten.

The two simple grids (120 icons each) and the 128-bit hash (300 icons):

| Changed copy of an icon | 4 x 4 grid | 8 x 8 grid | difference hash + mean color |
|---|---|---|---|
| | first / ten % | first / ten % | first / ten % |
| cut at the sides | 91.7 / 99.2 | 97.5 / 99.2 | 86.3 / 95.3 |
| game's frame and a number | 6.7 / 12.5 | 17.5 / 25.0 | 75.0 / 88.0 |
| cut out roughly | 71.7 / 85.8 | 76.7 / 87.5 | 45.0 / 60.7 |

Without a fit of the brightness the 8 x 8 grid finds no darker copy at all (0 / 0.8).

None was good enough for an icon in its frame. The one in use is the 8 x 8 grid with two steps: a rough
one over all files, then a fine one over the best. The fine one moves the picture a little, fits
brightness and background, and counts the **32 cells of 64 that fit best**. A frame or a number spoils
only the cells it covers.

The result with 400 icons and 398 other textures (57 icons for the other background):

| Changed copy | Icons: first / ten / called sure % | Other textures: first / ten / called sure % |
|---|---|---|
| same picture | 100 / 100 / 100 | 95.5 / 97.7 / 94.5 |
| smaller | 99.8 / 100 / 97.8 | 95.0 / 97.5 / 92.5 |
| JPEG | 99.2 / 99.5 / 93.0 | 92.7 / 95.5 / 86.4 |
| cut at the sides | 99.2 / 99.8 / 90.8 | 93.0 / 96.0 / 77.1 |
| darker | 100 / 100 / 100 | 93.7 / 96.0 / 93.0 |
| game's frame and a number | 93.5 / 95.2 / 92.2 | not tried |
| another background | 100 / 100 / 100 | not tried |
| cut out roughly | 98.2 / 99.0 / 83.8 | not tried |

The other textures lose some first places to near twins: the same picture with a small change, which an
8 x 8 grid cannot tell apart.

The limits for "sure" were chosen while looking at numbers from the same archive and the same kinds of
copies. A real screenshot can do worse than the table.

## When is a find sure?

The distance alone is a bad judge. A plain picture is near to many files, a rich one is far even from
its own copy. So the question is **how much of the picture is left unexplained**: the difference that
remains, as a share of the picture's own contrast.

| Left | Said |
|---|---|
| up to 12 % | sure |
| up to 30 %, and up to 60 % over the whole picture without its edge | looks like it |
| any, when the distance is next to nothing | looks like it |
| more | not shown |

When more than six different pictures would be sure, the given one is too plain to decide. Then only a
clear winner is called sure.

| Pictures that are not in the game | Called sure | With any look-alike |
|---|---|---|
| 144 parts of photos | 0 | 26 |
| 600 parts of 150 simple icons | 64 | 361 |

## Equal pictures

Results whose descriptions are the same but for a small rest are one group: the same picture in other
sizes and formats. Two pictures that differ only in a tiny detail also land in one group.

## What it cannot do

- find a picture that is turned, mirrored or in other colors;
- find a small part of a big texture, because every file has one description of the whole;
- tell near twins apart;
- be trusted with very simple shapes, such as a white circle;
- find normal maps, masks and pictures of one color;
- find a screenshot of a model: that is not a texture.

## Not tried

- The reading from a hard disk. The times above are from a solid-state disk.
- The step from one real game update to the next. It is tested with made-up archives.
