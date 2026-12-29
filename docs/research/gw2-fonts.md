---
id: gw2-fonts
type: research
title: "Fonts in Gw2.dat: AFNT, glyph files and outline fonts"
topics:
  - binary-formats
  - textures
confidence: medium
validation: partially-validated
provenance:
  - Retail Gw2.dat of 2026-12, bytes read with Castlemist (every font file of the survey below)
implementation:
  - src/format/font_files.cpp
  - src/ui/shell_font.cpp
  - src/ui/shell_font_text.cpp
  - tests/test_format_font_files.cpp
samples:
  - baseId:646360
---

# Fonts in Gw2.dat: the bitmap font table (AFNT), its glyph files, and the outline fonts

What the font viewers read (`include/castlemist/format/font_files.h`,
`include/castlemist/ui/shell_font.h`), how each layout was worked out, and what is
still not proven. Measured on the archive of 2026-12 (build with base ids up to
about 3.7 million). Nothing here comes from another program's source.

The packfile template (`gw2_packfile.json`) has **no** AFNT struct, and the glyph
files have no header at all. Both layouts below come from the bytes alone.

## Survey

| what | count | notes |
| ---- | ----- | ----- |
| AFNT font table | 1 (base 646360, 20,848 bytes) | 156 fonts |
| glyph files the table names | 346 | 345 read with this layout; 1 does not (base 78623) |
| TrueType | 10 (bases 58, 61, 62, 271, 274, 276, 2557, 487605, 487607, 487611) | four different fonts, see below |
| WOFF | 1 (base 2559) | YUI Paginator |
| EOT | 1 (base 2555) | YUI Paginator, MicroType Express packed |
| OpenType (CFF), WOFF2, collections | 0 | the readers know them; none to test on |

The ten TrueType files are three web fonts kept several times, plus one icon font:

| bytes | name the font gives | glyphs | characters | copies |
| ----- | ------------------- | ------ | ---------- | ------ |
| 66,304 | Eason Pro Webfont | 235 | 231 | 58, 271, 487607 |
| 75,540 | Eason Pro Webfont (another cut) | 235 | 231 | 62, 274, 487605 |
| 44,372 | Menomonia Regular Webfont | 229 | 226 | 61, 276, 487611 |
| 3,148 | YUI Paginator | 21 | 20 | 2557 |

Eason and Menomonia hide their family name: the Windows name records hold `""`,
`"."` or a control character. The Macintosh full-name record still holds the name,
so the reader takes a name of only dots, spaces and control characters as hidden and
looks at the next record. The copyright and licence lines are the font's own
(`name` ids 0, 7, 13, 14) and are shown as they are.

## AFNT, the bitmap font table — proven layout

A packfile (`PF`, type `AFNT`) with one chunk `AFNT`, version 0. The chunk data:

```
u32  count                    156
i32  offset to the fonts      relative to this field
font[count], 68 bytes each:
  u8   group                  0, 1, 5 or 6
  u8   size class             0, 1, 2
  u8   key[12]                see "not proven"
  u8   byte 14                see "not proven"
  u8   cell height
  i32  slot[13]               each relative to its own field; 0 = no file
```

A slot points at a 6-byte file reference in the usual packfile form
(`u16 lo, u16 hi, u16 0`; file id = `0xFF00 * hi + lo - 0xFF00FF`). The references
start right where the 156 fonts end, which fixes the 68-byte size.

**Proof.** Every one of the 156 x 13 slots is either 0 or lands on a well-formed
reference inside the chunk, and every file id they give (346 different ones) is in
the archive. The cell height equals the lowest glyph bottom (`top + height`) of the
font's own Basic Latin file in the fonts checked (18/18, 30/30, 37/37).

**The 13 slots are character ranges.** The table does not store them. They were
found from the glyph files: every file in the same slot has the same glyph count,
whatever the font, and that count is the size of one Unicode run. Contact sheets of
the glyphs, read by eye, then fix where each run starts.

| slot | glyphs | range | name |
| ---- | ------ | ----- | ---- |
| 0 | 94 | U+0021–U+007E | Basic Latin |
| 1 | 94 | U+00A1–U+00FE | Latin-1 Supplement |
| 2 | 128 | U+0100–U+017F | Latin Extended-A |
| 3 | 207 | U+0391–U+045F | Greek and Cyrillic |
| 4 | 1,627 | U+2010–U+266A | Punctuation and Symbols |
| 5 | 32 | U+3000–U+301F | CJK Symbols and Punctuation |
| 6 | 191 | U+3041–U+30FF | Hiragana and Katakana |
| 7 | 37 | U+3105–U+3129 | Bopomofo |
| 8 | 94 | U+3131–U+318E | Hangul Compatibility Jamo |
| 9 | 11,172 | U+AC00–U+D7A3 | Hangul Syllables |
| 10 | 20,902 | U+4E00–U+9FA5 | CJK Unified Ideographs |
| 11 | 363 | U+F900–U+FA6A | CJK Compatibility Ideographs |
| 12 | 230 | U+FF01–U+FFE6 | Halfwidth and Fullwidth Forms |

Slots 0, 1 and 8 all hold 94 glyphs, so a glyph file on its own cannot say which of
the three it is. The viewer asks the table; without a table it lists the three.

The start of a range is proven by eye for the ranges with letters anyone can read
in order (0, 1, 2, 3, 6, 9, 10, 12). For slot 4 (symbols) only the count and the
first and last glyphs were checked: a hole inside that run would not have been seen.

### Not proven

* **group** (0, 1, 5, 6: 42, 42, 42 and 30 fonts). Which client text each serves is
  not known. Groups repeat the same styles with other glyph files.
* **key**, 12 bytes. The same 14 values repeat across groups and sizes
  (`A804 92DC 0101 0000 …`, `EEC9 1618 …`). Looks like a style id plus variant
  numbers. The last four bytes are always zero.
* **byte 14**: a little more than the widest Basic Latin glyph of the font. Shown as
  the cell width; could be a line or space measure instead.
* Nothing in the table names a font. "Font 7" is its place in the table.

### A false link in older indexes

The index used to find the table's files with a word scan
(`src/extract/name_guess_reader.cpp`, `read_font_links`). It reported 347 files. One
of them, file 121491 (base 371453, an ATEX texture), is not a slot: the key bytes
`92DC 0101 0000` of twelve fonts happen to read as a file reference. The catalogue
was not hurt (it files that entry as a texture). `read_font_links` now reads the
table by its layout and gives the 346 files; the scan is kept only for a table the
reader does not take. An index built before this keeps the extra link until it is
built again.

## Glyph files — proven layout

No header, no count, no table. Glyphs follow each other to the end of the file, in
code order of the range.

```
u8  top          rows of empty space above the glyph
u8  width  - 1
u8  height - 1
u8  mode         1 = grey, 0 = two-level starting clear, 255 = two-level starting filled
…   runs, until width * height pixels are filled
```

* **Mode 1 (grey).** A byte is one pixel's coverage, 1 to 254. A byte `00` or `FF`
  is a run: the next byte says how many *more* pixels of that value follow.
* **Mode 0 and 255 (two-level).** Only counts. Each count is a run of `count + 1`
  pixels; runs take turns, clear then filled (mode 0) or filled then clear (255).
* **Long runs.** A count byte of 255 goes on into the next byte (the two add).
* **An empty glyph** is `00 00 00 00 00`: 1 x 1, mode 0, one clear pixel.
* Rows are not padded: a run crosses from the end of one row into the next.

**Proof.** With this reading, 345 of the 346 files end exactly on their last byte,
with no run running over a glyph's size, and each holds exactly as many glyphs as
its slot's range has characters. A wrong layout would drift within a few glyphs:
there is no marker to get back in step. The largest, base 720324 (18,236,627 bytes),
gives 20,902 glyphs, all grey; its first page reads 一丁丂七丄丅丆万丈三, the start of
U+4E00.

**How it was found.** Plain `00`/`FF` runs overran; the 255 continuation fixed long
runs. "Count left out at the end of a glyph" and "five zero bytes are a special
case" were both tried and thrown away: each fixed some files and broke others. The
fourth byte as a mode fitted all of them at once.

Two files are a whole range of empty glyphs, nothing but zero bytes: base 18321
(955 bytes, 191 glyphs, Hiragana and Katakana) and base 78626 (104,510 bytes,
20,902 glyphs, CJK Unified Ideographs). They read and show as blank pages.

### Not read

* **Base 78623** (4,674 bytes, slot 12 of fonts 48, 62 and 76). Its first glyph's
  fourth byte is `0x40`. No glyph of any other file has that value. The reader says
  "unknown packing 0x40" and the entry stays in the hex view.
* A glyph file that lost its end is not shown as glyphs in the browser: with no
  magic, "the whole file reads and the count fits a range" is the only way to tell a
  glyph file from other data. `read_glyph_file` itself says where the file ended.

## Typed text with a bitmap font

`bitmap_text_draw` (`src/ui/shell_font_text.cpp`) draws the user's text. What the files
give, and what they do not:

* **Line height and place in the line** are in the files: the table's cell height, and
  each glyph's `top`, but only **within one file** (see below). In all 156 fonts `n`, `H`, `x` and `E` end on the same row,
  or one pixel apart.
* **No kerning, no advance and no space glyph** in the table or the glyph files.
* **The room beside a glyph** is there for some glyphs only. All 8,112 Latin
  letters of the 156 fonts (A-Z, a-z) are cut to their ink, while digits and punctuation keep clear
  columns in their box (font 35: `0` is 24 wide with 1 + 1 clear, `.` 9 with 2 + 3).

**`top` counts from the file's own highest glyph.** It is not shared between the files of
a font: in font 91 `É`, `Ñ` and `é` end 6 rows lower than `E`, `N` and `e`; in font 52 the
Greek letters end 15 rows higher than their Latin twins. No field that holds the
difference was found. The viewer works it out: letters with a twin in Basic Latin (`É`/`E`,
`А`/`A`, `Ａ`/`A`; `…`/`.` for the symbols) are put on the same row, by the median of the
pairs, and the East Asian ranges are centred on the capitals. The second is a choice, not
something the files say.

So the space between letters is an **estimate**: the mean clear room of the digits (the
`1` left out) is taken as the font's letter gap. A glyph cut to its ink on both sides
brings half of it on each side; a glyph with room of its own brings nothing more. The
space is a quarter of the line height. It reads evenly by eye in fonts 1, 18, 28, 35, 52,
91, 117 and 130; it was not compared with the game's own text. How the client spaces the
letters is not known.

A character is missing when no range holds it, the font has no file for its range, the
file does not read, or its glyph is empty. It is drawn as an outlined box and counted.
A line longer than 4,096 pixels goes on in the next one.

The idea of this preview, the box and the estimated space come from Ridwan
Hidayatullah's upstream Castlemist (MIT, commit 0387a03). No code was taken over. The
layout above was worked out here before that commit and from the bytes alone. The commit
does not say where its own reader's layout came from, so nothing of it was used.

### Speed

Base 720324 in a debug build: told apart and read in 85 ms, the first page of 768
glyphs drawn in 21 ms, all 28 pages in about 0.6 s. Pages are drawn one at a time,
on a worker.

## Outline fonts

* **TrueType / OpenType**: the bytes as they are. `name` gives the names and the
  copyright and licence lines; `cmap` (formats 0, 4, 6, 12) gives the characters;
  `maxp` the glyph count. All offsets and counts are checked against the file size.
* **WOFF / WOFF2**: unpacked by DirectWrite (`web_font_sfnt`), then as above.
* **EOT**: header version `0x00020002` in the one file here. The names sit after
  byte 80. Flag `0x4` is MicroType Express packing, flag `0x10000000` an XOR with
  `0x50`. The plain and XOR forms are unpacked here. MicroType is unpacked by
  Windows' own `t2embed.dll`: the font is loaded privately to this process
  (`TTLOAD_PRIVATE`), GDI hands back the font's bytes, and it is unloaded again
  before the call returns. Base 2555 unpacks to a 3,144-byte TrueType font.

Drawing uses DirectWrite's in-memory font loader on those bytes. No font is
installed and no text layout runs: characters are looked up in the font's own cmap
and drawn by glyph number, so no other font can stand in. A character the font does
not have is drawn as an empty box.

Not tested on real data, because the archive has none: OpenType (CFF), WOFF2, font
collections (only the first font of one would be shown), and EOT with the XOR flag.

## Tests

* `tests/test_format_font_files.cpp` — the readers on built fixtures: good, cut at
  every length, wrong version, bad offsets, every glyph mode.
* `tests/test_ui_shell_font.cpp` — paging, ranges, labels, the grid layout, typed text.
* `tests/test_ui_shell_font_dat.cpp` — every font and every glyph file of a real
  archive (needs `GW2_TEST_DAT` and `GW2_TEST_INDEX_DB`).
