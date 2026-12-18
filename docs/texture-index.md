---
id: texture-index
type: guide
title: "ArenaNet texture indexing"
topics:
  - textures
  - tooling
---

# ArenaNet texture indexing

The index records the decoded surface of every texture entry: its format and size,
and each mip level the inflater produced. Nothing decodes pixels at lookup time, and
no pixel or block data is stored.

## Building the tables

Run **File > Build Index DB** over the existing database, or `gw2index` with the same
archive and output paths. An index built before the tables existed gains them on its
next normal (incremental) build: that build decodes the texture entries again and reads
nothing else. Clue tables, their provenance and the rest of the rows are kept. Run
`gw2index` with `--template` (as the app does) so the clue tables stay stamped; a build
without a template still keeps the clue rows, but publishes the index without the clue
stamp until the next build that has one.

Each `texture_metadata` row records the entry's fingerprint and the texture revision
that decoded it (`kIndexTextureRevision`, `include/castlemist/db/archive_identity.h`).
A row from other bytes or another revision is decoded again by the next build. A build
stamps `texture_tables` in the index's meta table only when every texture entry has a
current row and exactly its `mip_count` mip rows. The app shows texture metadata only
from a stamped, complete index; the gw2index MCP server reads the rows offline and says
whether they are stamped in `trust.texture_tables`. Later builds skip matching
entries, recorded decode failures included: bump the revision after a decoder change, or
use `--full`. A stamped index whose rows do not add up is damaged: the build refuses to
replace it unless `--replace-damaged` is given.

## Columns

Join `entries` and `texture_metadata` on `base_id`. The container signature stays in
`entries.magic`. `format_id` is the ArenaNet format enum (NULL when the format is not
supported). `mip_count` counts decoded levels from level zero. `surface_bytes` sums the
reconstructed block or raw surface sizes before RGBA conversion. The decoder stops at
sub-block dimensions.

`complete = 1` means the inflater finished and produced at least one mip; it does not
validate pixel colours. A failed texture keeps the levels it completed and a separate
`error` string. The indexer refuses a header past 67,108,864 pixels (8192 x 8192) to
bound its allocations: such a row has no mips and the error
`ATEX: exceeds indexing limit of 64 Mi pixels`. Archive read and compression errors stay
in `entries.error`. The gw2index MCP `idx_lookup` result includes `texture.mips` when
available, and `trust.texture_tables` when the index is stamped.

## Find terrain and dictionary levels

```sql
SELECT base_id, fourcc, level, m.width, m.height, printf('0x%X', flags) AS mask
FROM texture_mips AS m JOIN texture_metadata USING (base_id)
WHERE (flags & 0x210) != 0
ORDER BY base_id, level;
```

## Review failures by format

```sql
SELECT fourcc, error, count(*) AS textures
FROM texture_metadata WHERE complete = 0
GROUP BY fourcc, error ORDER BY textures DESC;
```
