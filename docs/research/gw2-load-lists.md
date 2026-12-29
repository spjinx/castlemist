---
id: gw2-load-lists
type: research
title: "The game's load lists: ARMF and MFST v6 in Local.dat"
topics:
  - archive-structures
  - binary-formats
confidence: high
validation: validated
provenance:
  - Ridwan Hidayatullah (MIT), upstream commits aa1986f and d171297, docs/research/gw2-asset-manifests.md and gw2-manifest-coverage.md (static reading of Gw2-64.exe, build 211934)
  - Local.dat and Gw2.dat of build 211934 (2026-12-29), bytes read with Castlemist
implementation:
  - src/format/asset_manifest.cpp
  - src/extract/load_lists.cpp
  - src/ui/shell_manifests.cpp
  - src/ui/shell_manifests_list.cpp
  - tests/test_format_asset_manifest.cpp
  - tests/test_extract_load_lists.cpp
samples:
  - fileId:2892432
---

# The game's load lists: ARMF and MFST v6 in Local.dat

What **Tools > Manifests** and `gw2dat_cli manifests` read.

**Credit.** The layouts, the meaning of the fields and the rule for a language
that is not installed were worked out by **Ridwan Hidayatullah**
([upstream](https://github.com/R-Hidayatullah/castlemist), MIT, commits
`aa1986f` and `d171297`). Our parser `src/format/asset_manifest.cpp` is a port
of `src/core/asset_manifest.cpp` there. Upstream's notes also have the addresses in
the client. The checks under [What was checked here](#what-was-checked-here)
are our own, on the real files.

This is not the Game Content Portal. That is a lower-case `mfst` chunk in a
`prlt` file inside Gw2.dat (`include/castlemist/format/portal_manifest.h`).

## Where they are

`%APPDATA%\Guild Wars 2\Local.dat` is a small archive in the layout of Gw2.dat
(79 MB on the PC measured). File id **4101** in it is the directory. It names one list
per group, by file id, and those lists are files of Local.dat too. In Gw2.dat
the id 4101 is another file.

**Local.dat also holds the player's account and settings entries.** Castlemist
opens it for reading only, reads its table of contents, file 4101 and the lists that
file names, and nothing else. Nothing of it is kept on disk.

## Layout

Both are packfiles with the container tag `ARMF`. Structs are packed. A pointer
counts from its own place and is 8 bytes when bit 2 of the packfile's flags is
set, else 4 (P below). An array is a `u32` count and a pointer.

```
ARMF v1 (the directory)
  +0       u32 build
  +4       groups[]
  +8+P     extra files[]        one list of checksums; not read here
  group    u32 asset id, u32 file id, u32 size, u32 flags, P name (UTF-16)

MFST v6 (one group)
  +0       u32 build
  +4       u64 record bytes     may differ from the sum of the sizes
  +12      files[]              u32 asset id, u32 file id, u32 size, u32 flags
  +16+P    streams[]            u32 parent asset id, u32 stream asset id
  +20+2P   properties[]         u8 type, u8 data[]
  +24+3P   property table[]     u32 asset id, u32 place in properties[]
```

- The **asset id** names the thing, the **file id** its version. The file id is
  what Gw2.dat's table is asked for.
- A stream, or a property of type 0 with four bytes, links a texture to the file
  with its larger version. Both ends are in the same list.
- Group flag `0x08`: the group is of one language.

## What was checked here

`cm_test_extract`, `load_lists_dat`, on build 211934:

| | |
| --- | --- |
| Groups | 307, all read |
| Files over all groups | 2,537,235 |
| Of these in Gw2.dat | 2,427,957 |
| Links to a larger version | 573,994, both ends in the same list every time |
| Languages not installed | 3 (French, German, ChineseSimplified): all 109,278 missing files |

These are the numbers in upstream's notes. Also:

- No list names an asset twice.
- For every entry that Gw2.dat stores unpacked, the size in the list is the
  entry's unpacked size.

## Rules of the window

- **Not installed** (upstream's rule): a language group with no file in the archive,
  by file id or asset id, while another group with exactly the same flags is there in
  full. A `Minimal...` group has other flags, so it proves nothing about the full one.
- **A map's name** (ours): only when the group holds the file of one named map.
  A group with the files of several maps says how many. A group with none
  keeps just its own name. 278 of the 289 map groups get a
  name, and none has the files of several named maps. The names come from [gw2-map-names.md](gw2-map-names.md).
- Reading all lists takes under a second, so they are read when the window opens
  and are not in the index.
