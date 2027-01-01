---
id: addons
type: guide
title: "Make an add-on"
topics:
  - tooling
---

# Make an add-on

An add-on is a folder with two things: a file `addon.json`, and a program in any
language. Castlemist starts the program for one game file and shows what it leaves
behind. This page is contract number **1**.

Two examples need only Python: `tools/addons/chunk-table` (a table) and
`tools/addons/byte-picture` (a picture). Copy one and change it.

## addon.json

```json
{
  "addon": 1,
  "name": "Chunk table",
  "version": "1.0",
  "author": "Your name",
  "about": "Lists the chunks of a pack file.",
  "for": ["packfile"],
  "with": "python",
  "run": "chunk_table.py",
  "args": [],
  "seconds": 20
}
```

| Field | Needed | What it is |
| --- | --- | --- |
| `addon` | yes | the contract number: `1` |
| `name` | yes | the button's text, up to 60 letters |
| `for` | yes | a list of up to 64 kinds of file, see below |
| `run` | yes | the program: a file in your folder, with `/` between folders |
| `with` | for a script | `python`, `node`, `java` (a `.jar`) or `dotnet` (a `.dll`). Leave it out for an `.exe` |
| `args` | no | up to 32 texts the program gets first, each as it is written |
| `seconds` | no | how long it may take: 1 to 300. Without it: 30 |
| `version`, `author`, `about` | no | up to 20, 60 and 300 letters |

Fields Castlemist does not know change nothing. The file may have 64 KB. The whole
folder may have 1,000 files and 200 MB, and no links.

**Kinds of file.** Each text in `for` is one of these:

- the four letters of a pack file's kind, like `"MODL"` or `"AMAT"`, or the first four
  letters of another file, like `"ATEX"`;
- a type: `packfile`, `texture`, `dds`, `strs`, `riff`, `webp`, `png`, `jpeg`, `exe`,
  `dll`, `asnd`, `bink`, `ogg`, `mp3`, `woff`, `ttf`, `eot`, `swf`, `pak`, `icu`, `v8`,
  `text` or `binary`;
- `"*"` for every file.

## What your program gets

The last argument is the full path of `request.json`:

```json
{
  "contract": 1,
  "file": "C:/.../file.bin",
  "answer": "C:/.../answer",
  "size": 62340,
  "base_id": 115186,
  "file_ids": [157432, 3821696],
  "type": "packfile",
  "code": "AMAT",
  "chunks": [
    {"name": "GRMT", "size": 56, "version": 6},
    {"name": "BGFX", "size": 62256, "version": 3}
  ]
}
```

- `file` has the unpacked bytes of the picked file.
- `base_id` is 0 and `file_ids` is empty for a file that is not from the game's archive.
- `chunks` is empty for a file that is no pack file.

It runs in a new folder that is deleted at the end, from a copy of your folder. It gets
only a few environment variables: `PATH`, `TEMP`, and those Windows and the languages
need. Python packages in your user folder are not found, so put what you need beside
your script.

## What it leaves

Write files into the `answer` folder. Each one is a page of the answer, in the order of
the names, up to 32. The ending says what it is:

| Ending | Shown as | Most |
| --- | --- | --- |
| `.txt`, `.md` | a text; links are plain words | 8 MB |
| `.csv` | a table; the first row has the names of the columns | 16 MB, 100,000 rows, 64 columns |
| `.json` | a table: `{"columns": ["a"], "rows": [[1]]}` or `[{"a": 1}]` | the same |
| `.png` | a picture | 64 MB, 8,192 dots a side |
| `.glb` | a 3D model (glTF 2.0) | 128 MB, 2,000,000 points |

Texts are UTF-8. A model shows its triangles, base colours and base colour pictures
(PNG inside the file), its front (+Z) first; no bones, no movement and no packed meshes.

End with the number 0. With any other number the user sees an error and the last 8 KB
of what you printed, so print one plain sentence:

```python
sys.exit("This is no pack file.")
```

While it runs, your program may write 256 MB and 5,000 files and use 4 GB of memory and
32 processes. What it started ends with it.

## Try it

```powershell
.\gw2dat_cli.exe addons --check my-addon
.\gw2dat_cli.exe addons --run my-addon --file some-file.bin
.\gw2dat_cli.exe addons --run my-addon --dat Gw2.dat --file-id 157432
```

`--check` starts nothing. `--run` starts it at once, switched on or not.

After every change to your files, users have to switch the add-on on again.
