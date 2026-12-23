# Effects and skill FX

The examples use `$dat` and `$tpl` from [the basics](index.md#the-basics).

## Play one effect

```powershell
.\gw2dat_cli.exe fx-sim --dat $dat --file-id 1450958 --seconds 4 --frames 1
```

Runs Castlemist's particle sim on one model and prints its numbers. The
[Particle Browser](../using/tools/particle-browser.md) shows the same thing.

Add `--rest-pose` to leave out emitters on bones the model hides at rest,
as the previews do. Without it every bone counts as shown.

## Find effects

```powershell
.\gw2dat_cli.exe fx-census --dat $dat --template $tpl > census.json
.\gw2dat_cli.exe fx-census --what effects --dat $dat > effects.json
```

- The first scans every model for particle features. It takes about 70
  minutes. `--offset N --count N` does a slice.
- Add `--emitters` to count per emitter too: joints that turn or scale an
  emitter, spawn shapes, size rates, flipbooks. It is slower.
- The second lists every effect object by kind. About a minute.

`effscan` scans a range of files for particle clouds and effect lights.

## Skill effects for Unity

`skillfx-export` writes a skill set's skills and their effect models, for the
CastlemistSkillFx Unity importer.

```powershell
.\gw2dat_cli.exe skillfx-export --dat $dat --seed 44364,41714 --out C:\cm\fb
```

- `--seed A,B`: skill IDs of the set. Or `--profession NAME` (goes online).
- `--fbx`: also make `.fbx` files with [Blender](../blender/install.md).

### With ArcDPS logs (optional)

Logs can confirm or add skill-to-effect links.

| Option | Does |
| --- | --- |
| `--logs <folder>` | read ArcDPS logs (`.evtc`, `.zevtc`) |
| `--pairings off` | ignore logs (the default without logs) |
| `--pairings validate` | export as normal, plus a report of how the logs agree |
| `--pairings apply` | add the logs' links |
| `--pairings-file <json>` | use a saved table instead of logs |
| `--dry-run` | show what it would do, then stop |

`evtc-pairs` makes that table from logs:

```powershell
.\gw2dat_cli.exe evtc-pairs --dat $dat --seed 44364,41714 --logs logs --out fb_pairs.json
```

`skillfx-export --help` lists every option.

**See also:** [Particle Browser](../using/tools/particle-browser.md).
