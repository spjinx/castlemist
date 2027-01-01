# Generating the data files

castlemist reads four data files it does not ship. Each is produced by a tool
under [`tools/`](../tools), each lands in [`dumps/`](../dumps), and each is
optional -- the browser starts without any of them, it just cannot do the
corresponding job.

| file | goes in | produced by | without it |
| ---- | ------- | ----------- | ---------- |
| `gw2_packfile.json` | `dumps/packfile/` | `gw2dat_cli gen-template` | models show hex, not geometry |
| `gw2_index.db` | `dumps/index/` | `tools/gw2index` | no type/container columns or filters |
| `textkeys.csv`, `strs_textbase.csv` | `dumps/strs/` | `tools/strs/*.py` | packed strings stay locked |
| `bink2w64.dll` | `dumps/binaries/` | extracted from the dat | cinematics do not play |

None of it is in git. It is derived from *your* `Gw2.dat`: a different game
build produces a different MFT, so a committed index would be wrong for
everyone but the person who committed it.

The lookups climb from the executable's directory towards the repository root,
so running out of `build/<preset>/bin/` finds `dumps/` with no configuration.

---

## 1. The struct template — `gw2_packfile.json`

### What it is

GW2 packfiles are tightly packed structs with no field names on disk. The
client carries a **reflection table** describing every chunk version:
`chunk_info` records pointing at descriptor arrays that name each field and its
kind. `gw2_packfile.json` is that table, dumped.

Without it the extractor can still tell that an entry *is* a MODL — the `PF`
header and the `GEOM` chunk are structural — but it cannot walk the geometry.

### Schema

```json
{
  "format": "gw2packfile",
  "pointerSize": 64,
  "chunks": { "MODL": { "70": "ModelFileDataV70" } },
  "types":  { "ModelFileDataV70": { "fields": [ { "name": "...", "kind": "..." } ] } }
}
```

Field kinds:

| Group | Kinds |
|-------|-------|
| Fixed-size primitives | `byte byte3 byte4 byte16 word word3 dword dword2 dword4 qword float float2 float3 float4 double fileref token32 token64` |
| Pointer-width data | `filename wchar_ptr char_ptr` |
| Composite | `struct` (+`type`), `array` (+`element`,`count`), `array_ptr` (+`element`), `ptr_array_ptr` (+`element`), `ptr` (+`target`) |

`array_ptr` is `{u32 count, ptr rel}` where `rel` is relative to **itself**
(field + 4), not to the chunk.

### How to regenerate it

```bash
gw2dat_cli gen-template --exe "C:/path/to/Guild Wars 2/Gw2-64.exe" --out dumps/packfile/gw2_packfile.json
```

Run this from the castlemist folder with `gw2dat_cli` on your PATH and
`dumps/packfile/` present. The native generator reads the reflection table
directly from the executable. See [struct-template.md](struct-template.md)
for the full command and the Ghidra and IDA fallbacks.

The companion `tools/structs/dump_gw2_structs.py` writes the same reflection
data as readable text, for building the 010 Editor templates in
`tools/templates/` -- useful when checking a field layout by hand.

### When to regenerate

**Help > Data status** says when. The generators write a `source` block
(`{"exe", "peTimestamp", "size", "tool"}`), which castlemist compares against
the installed `Gw2-64.exe`. Templates generated before that block existed are
judged only by whether the index holds chunk versions they cannot name.

After a game patch that changes a chunk version. Symptoms: models that used to
load now come up empty, or a chunk shows a version number with no struct
variant in `gw2index`'s output.

### Loading it

Automatic at startup, or **File → Load Struct JSON…**. Reloading is safe while
a background extraction is in flight: `gw2tpl` hands out a `shared_ptr`
snapshot, so an in-progress read keeps the template it started with.

---

## 2. The index database — `gw2_index.db`

### What it is

A SQLite index of every MFT entry, so the browser can filter 800 000 rows by
type and container, and show real decompressed sizes, without re-scanning the
87 GB archive. It also records **verified compression truth**: GW2 has entries
flagged compressed that are not, and the indexer tries the decompress and
records what actually happened.

### Building the indexer

`gw2index.exe` builds with the project, into `build/<preset>/bin/`. The app can
also build the same database itself: **File > Build Index DB from .dat...**.

### Indexing an archive

```bash
cd build/release/bin

# The small one first — your account's Local.dat, ~322 entries, about a second.
./gw2index.exe --dat "$APPDATA/Guild Wars 2/Local.dat" \
               --out local_index.db --template gw2_packfile.json

# The real one. 87 GB; give it threads.
./gw2index.exe --dat "C:/Program Files (x86)/Steam/steamapps/common/Guild Wars 2/Gw2.dat" \
               --out gw2_index.db --template gw2_packfile.json --threads 16
```

| Flag | Meaning |
|------|---------|
| `--dat` | The archive to scan |
| `--out` | The SQLite file to write |
| `--template` | `gw2_packfile.json`, so chunks get their struct variant |
| `--threads` | Worker count. Without it, or with 0: all but an eighth of the processor's threads |
| `--full` | Force a complete re-index |
| `--replace-damaged` | Allow replacing an `--out` that SQLite reports as corrupt |

**Resumable**: a re-run skips entries whose fingerprint is unchanged, so
re-indexing after a game patch only touches what the patch touched. The
fingerprint (`entries.fingerprint`, and `clue_reads.fingerprint` for the clue
rows) is the entry's MFT row as text: `offset|size|crc|flag`, the payload's
offset and stored size in the archive, its CRC32C and its compression flag. It
does not hash the payload, so an edit that kept all four would not be seen.

**Published whole, or not at all.** A new build writes to `<out>.working` and
replaces `<out>` only once the new index is complete, checked against the
archive, and on disk. Until then the previous index at `<out>` stays as it was,
through a cancel (Ctrl+C), an error or a crash. The finished index records
`generation_state=complete` and the archive's `archive_revision` in its `meta`
table. Exit codes: 0 published, 1 failed, 2 usage, 3 built but not published
because `<out>` is open somewhere (close it and run again), 4 cancelled, 5
`<out>` was replaced but could not be read back to verify it (run again: it
re-checks the index and reads nothing it does not need to).

Cancelling stops a new build at any point **up to the rename** that replaces
`<out>`; once the rename has happened the build finishes verifying and reports
the result. A cancelled build keeps its committed rows in `<out>.working`, so
the next run resumes.

If the published index already matches, `gw2index` verifies it and removes
obsolete working files before repairing any stale `mft_usize` values in place.
If cleanup fails, the published index stays unchanged. Cancellation is checked
before the repair starts. A single SQLite `UPDATE` commits all corrections
atomically. The command then reports success and keeps the same generation ID.

**Reading the archive.** Every payload is read with a positional read and its
CRC32C framing is checked. A read that comes back short (the archive is
truncated or changed under the build), an I/O error, or a CRC mismatch fails
the build, naming the baseId. A CRC mismatch means Gw2.dat itself is damaged:
repair the game (`Gw2-64.exe -repair`) and build again. Nothing that failed to
read is ever stamped complete; the rows committed before the failure are kept,
and the next run re-reads only what is missing.

**What `archive_revision` covers.** `cmrev1:<entries>:<file ids>:<sha256>` is
a SHA-256 of every MFT row (offset, size, compression flag, CRC) plus the
canonical file-id table. It does **not** hash payload bytes:
hashing 87 GB on every open would make it unusable. A payload edited in place
without changing its MFT row would not change the revision. The build narrows
that gap three ways. First, it checks every payload's CRC framing as it reads
it. Second, for the whole build it holds Gw2.dat open without `FILE_SHARE_DELETE`,
so the archive cannot be deleted, or renamed or replaced by another file. In-place
writes are still possible. Third, it re-reads the MFT and file-id table and
compares the revision before stamping the index complete. A payload rewritten in
place, with valid framing and without touching its MFT row, is outside what the
revision can see. That is the residual risk of not hashing payloads.

**The canonical file-id table.** The file-id table can list a fileId more than
once, or pair it with baseId 0 or a baseId past the MFT. The index and the
native reader agree on one mapping. Pairs with baseId 0 are dropped. A repeated
fileId keeps its highest baseId that has an MFT row, or its highest baseId if
none has one. A fileId pointing past the MFT stays "found, not valid", as
`gw2dat_cli resolve`/`lookup` report it. The `<file ids>` count in the
revision is the canonical count. For the current retail Gw2.dat it is 1 126 303
(one `(0, 0)` pair is dropped). An index built before this rule has a different
revision string, and the next run upgrades it without re-reading.

**One builder per index.** A build or publication takes a lock named after the
canonical path of `<out>` (case, 8.3 and `.`/`..` spellings resolve to the same
lock), and holds it from the first look at `<out>.working` until the new index
has been verified. A second `gw2index` or the app aimed at the same file fails
at once with "another build or publication of ... is running". The lock dies
with its process, so a killed build never blocks the next one.

**What `gw2index` refuses to replace.** `--out` may not be the archive or the
template (compared by file identity, so another spelling of the same file is
caught). An existing `<out>` that is not a castlemist index (a text file, or
another program's SQLite database) is never replaced. A castlemist index that
SQLite reports as corrupt is replaced only with `--replace-damaged`. A
`<out>.working` that castlemist did not write is left alone and the build fails
with instructions; one it did write but that is corrupt is discarded and
rebuilt. Before replacing anything, a hot rollback journal or WAL beside
`<out>` is recovered first. If such a sidecar cannot be accounted for, the
build stops rather than separating it from its database.

**Provenance.** A complete index also records `parser_version` (bumped when
the indexer's reading of an entry changes), `template_digest` (SHA-256 of the
template file, or `none` without one), `generation_id` and `build_kind` (`full`
or `incremental`). A row is reused only from a generation with the same parser
version, with a few exceptions: parser version 3 changed only how a payload's type is
sniffed (WebP, DLL, Bink, Ogg, MP3, fonts, Flash, Chromium pak, ICU and V8 data, UTF-8
text; a raw `asnd` keeps its codec, `mp3` or `ogg`, in `container`), so the first
build of a parser 2 index re-reads only the rows parser 2 typed `binary`, `riff`,
`exe` or `asnd`: 3,362 entries in the 2026-12-16 archive, which took about 70 s with
a debug build and 8 threads (a build with nothing to read took 27 s). Three
more steps keep rows: 3 to 4, 3 to 5 and 4 to 5 re-read only the rows typed `binary`.
Every other parser version change re-reads every row, so a parser 2 index is read in
full by parser 4 and later. An index with no parser stamp at all (written
before stamps existed) keeps the rows that pass validation, except the ones typed
`binary`, `riff`, `exe` or `asnd`, which are re-read too: its sniffer is unknown. If only the template changed, every chunk's struct variant is
re-resolved from the new template without reading the archive. A finished
`<out>.working` waiting to be published is published, not rebuilt, when its
revision and provenance match the request.

**Material references.** Clue revision 6 adds `model_materials`. Run **Build index**
with a struct template to upgrade a previous index. The first upgrade re-reads
entries with outdated clues and reuses other unchanged entries. The AMAT overview
lists models by distinct base ID across all file ID aliases. Its textured thumbnail
shows meshes using the material in permutation 0, with the same diffuse shading as
the composite viewer. A cube shows a sample of the selected model's diffuse texture
when available. Open the model for the full 3D view.

**Similar models.** Clue revision 8 adds `model_shapes`, a small fingerprint of each model
with meshes. An index without it still opens. Castlemist then says that the index must be
updated to see similar models. See [gw2-similar-models](research/gw2-similar-models.md).

**What a model is.** Clue revision 10 adds `model_facts`: triangles, vertices, size,
materials, clips, bones, effects and parts that glow. The
[filters](using/search.md#filters-find-files-by-what-they-are) use it. A model that
cannot be read keeps empty values, not zeros. An index without the table still opens, and
the filters say that it must be updated. In a debug build with 6 threads the update of an
older index took about 200 s instead of 140 s, and the file grew by about 2.5 percent.

**Name-guess clues.** With a template, a build also records which textures each
model's materials use (`model_textures`) and which models each map places, and how
often (`map_models`), and reads the collision model manifest (`cmaC`) into
`manifest_models`: each model's developer asset path and collision fileId. Each model,
map and collision manifest gets a `clue_reads` row saying whether that read worked
(0 ok, 1 unsupported: the template lacks a layout the reader needs, 2 failed:
malformed, over a cap or the reader threw), with the entry's fingerprint and the clue
provenance, `r<reader revision>:<first 16 hex digits of the template's
SHA-256>`. The app's guessed names use these tables: "~ like: <name>" for a model
that shares rare textures with a model a skin or mount skin names, "~ <label> (like:
<name>)" when the model has an artist label as well, and "~ prop from <map>", "~ prop
in N maps" or "~ prop in N map entries" (when not every map file was looked at) for a
map prop. An index whose every model, map and collision manifest has a `clue_reads`
row with its current fingerprint and this build's provenance records `clue_tables=1`
and `clue_provenance` in its `meta`. Being covered means being read, not having rows: a
covered entry may be unsupported or failed and have no clue rows. Without that stamp
the app still opens the index and guesses as before, and says once that rebuilding
adds the clues. Rebuilding an older index over the same file re-reads only its
models, maps and collision manifest (the other rows are reused as above), and so does a build with
another template or another clue reader revision: every clue row is re-read when
its provenance differs. Clue revision 3 added `manifest_models`, so the first build
of an index stamped `r1` or `r2` re-reads every model and map as well as the collision
manifest: about 201,000 entries in the 2026-12-16 archive, which took about 140 s with
a debug build and 8 threads. The clue rows it writes for models and maps are the same
as before. Without `--template` no clues are read and the stamp is not
set -- except that a build which finds the published index already complete for
this archive, parser and template does nothing at all, and that index keeps the
clue stamp it has. In the app, File > Build Index DB reads clues only when a struct
template is loaded (it loads with the first model previewed); the status bar says
when a build starts without one.

**One command recovers everything**: run the same `gw2index` command again. It
resumes a cancelled or failed build, publishes a finished one that could not
replace `<out>`, and upgrades an index built by an older castlemist.

**Older indexes are "unverified".** An index built before these stamps cannot
prove it is complete (an older build could be cancelled over a finished one and
leave the old stamp on partly updated rows). With a Gw2.dat open, the app and
`gw2dat_cli` do not use such an index for lookups, and Data Status shows it as
*Unknown*. Rebuild it over the same file. The upgrade does not take the old
rows on trust. A row is re-read when it records a read error, has a missing
column, or is a packfile whose chunk list does not walk exactly to its
decompressed size (sequence `0..n-1`, `12 + Σ(8 + chunk size)`). Chunk rows on
a non-packfile, or with no entry, also count. Every other row whose fingerprint
is unchanged is copied over. The roughly 30 s retail measurement (Debug build)
covered an upgrade that needed no payload reads. With `--template`, populating
missing or outdated clues also requires reading the models, maps and collision
manifest. See the revision 3 timing under **Name-guess clues** above.

**Stamped complete vs matched.** "Complete" is what an index says about itself.
It is *matched* only when its `archive_revision` was compared with the Gw2.dat
actually open and found equal. The app's status bar says which: "complete,
matched to the open Gw2.dat", "stamped complete, not checked against an
archive", or "unverified". `gw2dat_cli` with `--dat` matches the index against
that same archive instance, and closes an index that does not match or whose
archive cannot be identified. The MCP server reads offline and says so: every
answer carries `trust.matched_to_archive: false`.

**The content map follows the same rule.** `content_map.bin` records the
archive revision it was built from. With a Gw2.dat open, a map or cache of
another revision, or a cache written before revisions were recorded, is not
used. The map is rebuilt from the open archive instead.

### Schema

```sql
entries(base_id PK, offset, size, comp_flag, crc, mft_usize, fingerprint,
        actually_compressed, size_stripped, size_final, uncompressed_size,
        magic, type, container, error)
file_ids(file_id PK, base_id)
chunks(base_id, seq, fourcc, version, struct_variant, chunk_size)
meta(key, value)              -- 'dat_path' is the archive it was built from
clue_reads(base_id PK, status, fingerprint, provenance)  -- each MODL, mapc and cmaC: 0 ok, 1 unsupported, 2 failed
model_materials(base_id, slot, material_file_id, texture_count) -- PK (model base_id, slot)
model_shapes(base_id PK, shape)                 -- a model's fingerprint, for similar models
model_textures(base_id, texture_file_id)        -- a model's material textures (permutation 0)
map_models(base_id, model_file_id, placements)  -- a map's props, by model
manifest_models(base_id, ordinal, model_file_id, collision_file_id, asset_path)
                              -- a cmaC manifest's rows, in order; PK (base_id, ordinal)
```

The clue tables store fileIds as the files list them. Queries go through `file_ids`
to compare entries. Clue rows are written, reused and removed with their entry's row.

`uncompressed_size` was added later; `castlemist::db` falls back to
`size_final` when a database predates it, so old indexes keep working.

`mft_usize` is computed from the MFT's on-disk size for stored entries. An
older retail index had 394 incorrect values: 382 entries larger than 64 KiB
(13 wrapped to nearly 4 GiB) and 12 empty entries that showed 4294967292
instead of 0. Run `gw2index` with your usual arguments to repair these values
without re-reading the payloads. The repair also applies to a completed
working index when it is published after an interrupted build. The index file
must be writable: on a read-only index with stale values, `gw2index` stops with
"cannot repair" and leaves the file unchanged. A read-only index without stale
values is still reported up to date.

To check for stale values, count stored entries whose `mft_usize` differs
from the payload length after removing the CRCs. A corrected index returns 0.

```sql
SELECT COUNT(*) FROM entries
WHERE comp_flag = 0
  AND mft_usize IS NOT (size / 0x10000 * 0xFFFC + max(size % 0x10000 - 4, 0));
```

### Loading it

**File → Open Index DB…**, or automatically at startup. Opening an index also
opens the archive recorded in `meta.dat_path`, so previews work immediately.

### Querying it outside the browser

`mcp/gw2index/` is an MCP server over the same database: `idx_stats`,
`idx_lookup`, `idx_query`, `idx_find_chunk`, `idx_chunk_variants`. See
[`mcp/README.md`](../mcp/README.md).

---

## 3. String keys — `textkeys.csv` and `strs_textbase.csv`

### What they are

`strs` string tables hold two kinds of record. Raw UTF-16 records
(`baseChar == 0`, `rangeBits == 16`) decode byte-exactly. **Packed** records are
bit-packed and RC4-encrypted with a per-`textId` 8-byte key that exists only in
the running client's memory — no key, no text.

- `textkeys.csv` — `textId,key8_hex`, captured from a live client.
- `strs_textbase.csv` — `fileId,baseTextId`, derived from the TextPackManifest
  for all five languages. A record's global `textId` is
  `baseTextId + recordIndex`, which is how a record finds its key.

### How to regenerate them

Attach to a running client to capture the keys:

```bash
python tools/strs/gw2_capture_textkeys.py
```

Then walk the txtm manifests for the base ids:

```bash
python tools/strs/strs_decode.py
```

Both write into `dumps/strs/`.

### Loading them

Automatic at startup, or **File -> Load String Keys...**. Records whose key was
never captured stay flagged `<no key>` in the string table rather than showing
wrong text.

---

## 4. The Bink runtime -- `bink2w64.dll`

It lives *inside* the dat, as an `exe`-type entry: base id **136046** on the
2026-12-04 build, checked byte-identical to the copy in `dumps/binaries/`
(it was 140117 on older ones; these ids move between
patches). Extract it into `dumps/binaries/` (in the prebuilt release, the
`dumps\binaries\` in the folder you unzipped; beside `castlemist.exe` works too):

```bash
gw2dat_cli extract --dat <Gw2.dat> --base-id 136046 --out dumps/binaries/bink2w64.dll
```

If that writes something that isn't a DLL, find the current id: set the
index's type filter to `exe` (about 16 entries) and look for the ~390 KB one
whose bytes contain `bink2w64.dll`. `GW2_BINK_DLL` overrides the location.

Every entry point is resolved with `GetProcAddress`, so its absence only
disables playback.

**Nothing Bink-related needs installing, and castlemist never distributes
Bink.** The runtime is the one inside your own Guild Wars 2 install (the DLL
is **2.7p**); no Bink SDK headers or libraries are needed to build. The part
of its binary interface castlemist calls is declared in castlemist's own
`src/media/bink_interop.h`, whose `static_assert`s pin the movie-handle size
(1744 bytes) and every field offset the player reads.
