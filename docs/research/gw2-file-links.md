---
id: gw2-file-links
type: research
title: "Links between files, and the files nothing uses"
topics:
  - archive-structures
  - binary-formats
confidence: high
validation: validated
provenance:
  - Gw2.dat of build 211934 (90,028,636,632 bytes), every packfile read with Castlemist
  - Gw2-64.exe of the same build, read as a file
  - Local.dat, the load lists only
  - icon file ids of the public GW2 API (skins, items, skills and more), 2026-12-30
implementation:
  - src/extract/file_links.cpp
  - src/extract/unused_files.cpp
  - src/ui/shell_unused.cpp
  - tests/test_extract_unused_files.cpp
  - tests/test_ui_shell_unused.cpp
  - tests/test_file_links_dat.cpp
samples:
  - fileId:3560860
  - fileId:3132822
---

# Links between files, and the files nothing uses

What **Tools > Files nothing uses** and `gw2dat_cli unused-files` do.

## One rule for every packfile

A chunk's header has at +12 the place of a table, counted from the end of the
header. The table lists every pointer of the chunk:

```
chunk + headerSize + tableOffset
  u32 count
  u32 place[count]      from the end of the header, each a pointer field
```

A pointer counts from its own place. Where it leads to `{u16 lo >= 0x100,
u16 hi >= 0x100, u16 0}`, it is a file reference. So every reference in a file
is found without the struct template, also in chunks whose layout nobody knows.

- The table fits in every chunk of every packfile of the archive: 239,788
  files, no damaged one, none that could not be read.
- `ASND`, `ABNK` and `mpsd` files have no reference at all, so the pass leaves
  them closed, with everything that is no packfile.
- The chunks `GEOM`, `COLL`, `havk`, `scal`, `surf` and `seqn` name no file in any
  version of the struct template, but their numbers look like one by chance.
  They are left out. In the other chunks about 95 links by chance remain
  (estimated from links to ids that do not exist). Each can hide one unused file.
- The collision list (`cmaC`) says which collision file belongs to which model.
  That counts as a link of the model, not as a use of it.
- A map's start points (`prlt`) only say what to load. That is no use either:
  the few files only they name are in the list, with a note.

The result: 2,328,430 different links between files that exist. 386,627 more lead
to files the archive does not have.

## What starts a chain

A file is used when a chain of links reaches it from a file the game asks for
by itself:

1. **Kinds the program always loads:** game content (`cntc`), the text pack
   lists, the composite and emote tables, map metadata, fonts, the licence.
2. **File numbers in the program.** Gw2-64.exe is read as a file, never run. Its
   constants hold numbers in two forms: a file reference in 8 bytes, and a
   table of the web pages, `{pointer to a path, file id}`. Both are found by
   their form. Together 6,333 files. A bare number in the program's code says nothing:
   ids are found there as often as chance allows.
3. **Larger pictures.** The load lists link a small picture with its larger
   version (171,916 pairs). A use of one is a use of both. Without Local.dat the rule is:
   the next file id, twice as wide and high. It finds all of those pairs and
   2,980 that are none.

What is left is not used. A file that only unused files use stands under them. Files
that use each other in a ring stand together.

**The load lists are no use.** Together they name every file of the archive that
has a file id. The window shows in which lists a file is.

## The counts (build 211934)

815,751 files are used, 7,888 are not (1.14 GB). They stand under 4,079 files:

| Kind | Files at the top | All files of the kind |
| --- | --- | --- |
| Models | 945 | 1,238 |
| Effects (models without a mesh) | 91 | 92 |
| Pictures | 1,271 | 2,841 |
| Sounds | 1,700 | 2,593 |
| Animations | 5 | 5 |
| Movies | 17 | 17 |
| Maps (collision files of the models) | 0 | 1,029 |
| Texts | 43 | 43 |
| Other | 7 | 30 |

The pass has 8 threads of the lowest priority. It took 44, 111 and 309 seconds: the
first with much of the archive still in Windows' memory, the last on a busy PC. The list
from kept links takes 8 seconds, most of it reading the index and the load lists.

## How wrong is it?

Files that are surely used, and how many of them the list has by mistake:

| Known to be used, from another source | Files | Wrongly listed |
| --- | --- | --- |
| ArenaNet's own load lists of 289 maps | 234,372 | 0 |
| the load list of the armor and body parts (`Composite`) | 216,546 | 0 |
| icons the public GW2 API names (skins, items, skills, ...) | 27,313 | 0 |

Links our other readers know, looked up in the pass:

| Reader | Links | Missing |
| --- | --- | --- |
| a map's models | 243,187 | 0 |
| a model's textures | 781,003 | 0 |
| rigs, animation sets, font glyphs | 50,153 | 1 |

The one is a mistake of the font reader, not of the pass: a picture among the
346 glyph files of font table 154945, whose number stands there by chance.

Without a part of the sources the list grows: without Gw2-64.exe it has 53,945
files under 10,030 at the top (most of the sounds, the window art and the web
pages). Without Local.dat it stays nearly the same: 7,838 under 4,034.

The ids of the listed files were also looked for as plain numbers in every
other file. No kind of chunk had more of them than chance gives. So no kind of link
seems to be missing.

What this cannot show:

- **The game's server** can name a file by its number. Nothing in the archive
  tells. This is the likely reason for many of the models: 936 of the 945 have a
  path from their makers in the collision list, and 179 of those have `gadget` in
  it. Others are siege weapons, turrets and the bosses' reward chests, which
  players do see in the game. Of all 1,227 models named so, 1,048 are linked.
- **The program's code** may build a number from parts.
- **Locked texts** were not opened. They hold text, no file references.
