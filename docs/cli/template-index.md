# Template and index

The setup window does all of this for you. See
[First run](../get-started/first-run.md). These commands are for scripts.

## Make the struct template

```powershell
New-Item -ItemType Directory -Force .\dumps\packfile | Out-Null
.\gw2dat_cli.exe gen-template --exe "<path to>\Gw2-64.exe" --out ".\dumps\packfile\gw2_packfile.json"
```

It prints a short summary. Its `warnings` list what it left out.

If it fails on your game version, use Ghidra or IDA instead. See
[struct-template.md](https://github.com/spjinx/castlemist/blob/master/docs/struct-template.md).

## Build the index

```powershell
.\gw2index.exe --dat "<path to>\Gw2.dat" --out dumps\index\gw2_index.db --template dumps\packfile\gw2_packfile.json
```

| Option | Does |
| --- | --- |
| `--template` | adds the clues for [guessed names](../using/names.md#guessed-names) |
| `--threads N` | how many files to read at once (default: one per processor) |
| `--full` | read every file again |
| `--replace-damaged` | allow replacing a damaged index |

A second run only reads what changed. If it stops, run it again to go on.

## Track changes between patches

The history commands record each index, then list what changed.

```powershell
.\gw2dat_cli.exe history record --history observations.db --index dumps\index\gw2_index.db
.\gw2dat_cli.exe history list   --history observations.db
.\gw2dat_cli.exe history events --history observations.db --since 0
```

- `history backfill --history observations.db --index older.db` adds an older
  index. Add old ones oldest first. `--observed-at` sets the time (UTC).
- The first record is the starting point. It has no events.
- `--since N` shows events after revision N. Leave it out for all events.

**See also:** [Set up Castlemist](../using/tools/setup.md),
[Data status](../using/tools/data-status.md).
