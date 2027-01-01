---
id: startup-speed
type: research
title: "Start-up time and memory"
topics:
  - performance
confidence: high
validation: partially-validated
provenance:
  - Two builds measured turn about on a busy PC, December 2026
implementation:
  - src/ui/shell_catalog.cpp
  - src/ui/mft_listview.cpp
  - src/db/entry_kind.cpp
  - include/castlemist/db/catalog_table.h
  - include/castlemist/native/file_id_list.h
  - include/castlemist/native/shared_list.h
  - src/native/gw2dat.cpp
samples: []
---
# Start-up time and memory

What the app does between its start and a full list, what that costs, and how to measure it
again. Numbers are medians from 2026-12-30, archive with 823,656 entries, `build/fast`
(`-O1 -g0`), software drawing, six processor threads, low priority. Other builds ran the whole
time (the PC was 80 to 100% busy), so trust processor time and memory more than the clock.
The two builds ran turn about: 13 normal starts, 5 or 6 first starts, 5 of each other row.

## The steps

1. The window shows. `background_open.cpp` reads Gw2.dat's tables and the cached names on a worker.
2. The archive goes in; a plain list (base ids only) fills the window: `plain_catalog()`.
3. Three workers read the index at the same time: the category tree
   (`load_catalog_from_index()`), the columns of the list (`read_index_side()`), and then the
   release dates and Data status.
4. On a first start the content map is built last. Names show when it is done.

## Before and after

Clock seconds / processor seconds / private MB in use / most private MB so far.

| Point | Normal start, before | after | First start, before | after |
| --- | --- | --- | --- | --- |
| window shows | 1.9 / 0.6 / 21 / 24 | 1.9 / 0.6 / 21 / 24 | 1.9 / 0.7 / 23 / 24 | 2.1 / 0.7 / 21 / 24 |
| first rows | 4.9 / 3.1 / 498 / 512 | 4.6 / 2.2 / 233 / 246 | 5.0 / 3.1 / 440 / 443 | 3.8 / 1.6 / 166 / 168 |
| names there | 4.9 / 3.1 / 498 / 512 | 4.8 / 2.3 / 287 / 287 | 20.4 / 22.4 / 396 / 622 | 18.4 / 19.2 / 305 / 425 |
| category tree | 13.5 / 15.3 / 571 / 578 | 12.9 / 12.2 / 359 / 373 | 15.6 / 18.4 / 600 / 604 | 13.9 / 15.4 / 409 / 416 |
| background work ends | 14.1 / 15.7 / 401 / 580 | 13.4 / 12.5 / 310 / 379 | 23.3 / 23.5 / 405 / 622 | 19.4 / 20.1 / 313 / 425 |
| one model open | 20.4 / 18.7 / 507 / 577 | 21.8 / 15.1 / 413 / 429 | 21.8 / 24.9 / 522 / 603 | 17.3 / 21.9 / 427 / 457 |
| then one map open | 37.0 / 22.1 / 482 / 577 | 37.1 / 18.2 / 400 / 468 | 37.0 / 38.8 / 493 / 743 | 33.9 / 33.6 / 412 / 598 |
| Character Creation | 29.5 / 24.7 / 1368 / 1368 | 30.0 / 22.4 / 1288 / 1297 | 24.9 / 31.2 / 1504 / 1514 | 24.4 / 28.7 / 1305 / 1314 |

The most working set in a normal start fell from 598 to 403 MB, bytes read from 527 to 502 MB.
In the 13 pairs of normal starts the category tree came sooner in 10, by 3.5 s in the middle pair.
"First start" means no content map, names or history files. The index was there, and Windows still
had the files in its own cache.

## What changed

- **The first list is built from base ids alone** (`plain_catalog()`). It used to make a full
  record with four strings for each of 823,656 entries, only to leave them empty.
- **The rows of the category tree share their strings** (`db/catalog_table.h`). An archive has 22
  types, 27 containers and about 200 magics. A row is 64 bytes, and lives only while the tree is built.
- **No hash tables for base ids.** The catalogue looks a row up in a sorted array
  (`CatalogRows`), the classic list in the archive's own sorted list. The classic list's table
  alone held 47 MB.
- **A base id's file ids stand in the row** (`native/file_id_list.h`). All have one or two; each
  used to be a vector with its own block.
- **Models with a GEOM chunk are read as one list,** not looked up one model at a time.
- **The list's columns use their worker's own connection** and no longer wait for the tree's.

## One copy of the tables for all tools

The window and nearly every tool used to load the tables of Gw2.dat for themselves, some of them
on more than one thread. Now `load_dat_file()` reads them once and gives everybody the same rows
(`native/shared_list.h`); reading them takes about 150 ms, getting them again 0.4 ms.

- **Kept by those who use them.** The last one to let go frees them. There is no cache to empty.
- **One copy for each file and each state of it:** size, time of writing, the archive's header and
  the start of its file table. When the game changes the file, old users finish with the old
  tables and new ones get the new tables.
- **Never a mix.** The state is looked at before and after a reading. When the tables changed in
  between they are read again; after four tries the user is told to wait for the update.
- **No waiting on each other.** Reading rows takes no lock. Only who opens the same file while it is
  being read for the first time waits for that reading.
- **Who changes a row gets a copy.** The Map Window and "What's new" put an old map's row in place
  of today's (`edit()`), and only they see it.
- **Two places always read the file again** (`load_dat_file_anew()`): the check that the file did not
  change while the index was built, and the archive's identity.

Private MB in use after each tool, opened one after the other, medians of 3 runs each,
2026-12-31, the same archive and PC as above:

| Open | Before | After |
| --- | --- | --- |
| no tool | 302 | 302 |
| + Character Creation | 436 | 436 |
| + World map | 546 | 492 |
| + Music player (3 tools) | 613 | 507 |
| + Skill preview | 753 | 596 |
| + Find a prop | 835 | 627 |
| + Armor sets | 945 | 684 |
| + Transformations | 1048 | 729 |
| + Mounts and more (8 tools) | 1309 | 889 |
| the most so far, 8 tools | 1366 | 1210 |

"Before" was a build a few hours older. The commit right before this change, measured twice
afterwards, had 1306 and 1315 MB with 8 tools.

The start took 20.1 s and 13.0 s of processor time before, 20.1 s and 13.4 s after. The time a tool
takes to open did not change by more than the runs differ: 150 ms is little beside its other work.

The list is as fast as before: 4 bench runs of each build, turn about, gave the same rows for every
category and nearly every search and sort (names decide the others, see the end). A step of the
scroll took 104 ms before and 98 ms after in the middle run. Opening 50 kinds of files ended
at 1185 to 1250 MB before, 1076 to 1091 MB after.

Still copies, on purpose: a tool that picks out some rows (the content packs, say) keeps those few.

## Looked at and left

- The entries table is read twice, for the tree and for the columns. One pass would save about
  1.4 s of processor time but not make the tree come sooner. The two answer to different checks
  that the index has not changed.
- Data status joins every chunk with its entry (0.6 to 1.5 s of processor time). A sketch
  of the join in Python was slower than SQLite's own; not tried in C++.
- Most of Character Creation's memory is the model, its clips and its textures.

## Measure it again

`CASTLEMIST_SHELL_TOUR=<folder>` with `CASTLEMIST_SHELL_BENCH=list` writes the start times, the
memory and a checksum of the rows for each category, search and sort. The checksums of two builds
must be the same. Names are still being found while the bench runs, so the lines "sort by Name" and
some searches differ from run to run, also with one build. Start both from the same
`content_names.tsv` and compare several runs.

`CASTLEMIST_SHELL_ARCHIVE_TOUR=<folder>` opens eight tools and writes the memory after each. With
`CASTLEMIST_SHELL_TOUR_SECOND=<other Gw2.dat>` it opens that archive in between and then the first
one again, with a picture of every window and the number of archives' tables in memory.

`CASTLEMIST_SHELL_LONG_TOUR=<folder>` does the work of hours in some minutes: what the lines of
`<folder>/plan.txt` say, such as `windows 20 1` (each window opened 20 times, for a second),
`open models 300`, `maps 2 <map file id>...` or `archives 10`. After each part it writes the memory,
handles, windows, threads and graphics memory in use. What still grows after the second or third
time does not let go of something.
