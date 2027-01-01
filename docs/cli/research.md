# Research and census

These commands scan large parts of the archive. They are for people studying
the game's formats. Most take a long time.

The examples use `$dat` and `$tpl` from [the basics](index.md#the-basics).

| Command | Scans for |
| --- | --- |
| `scanpf --container AMAT --count 50000` | files of one kind, and which hold shader code |
| `scancloth` | models with cloth |
| `scananim` | how models and animations are linked |
| `animevents` | what clips trigger, and when |
| `matcensus` | how materials pick their shaders |
| `amat-census`, `amat-hashes`, `amat-recipe-audit` | all shader files (AMAT) |
| `profile-audit --map-dir C:\cm\sv` | the materials of a world export |
| `fvf-census` | every model's vertex format |
| `morph-census` | every model with blend shapes, the animations that move them, and how far |
| `cloth-census` | every cloth piece's own bone weights; with `--parts 1` also its size, material and which mesh it lies on |
| `humanoid-census` | which skeletons are a human body |
| `clip-census` | which animations the basic choice keeps, for each skeleton |
| `terrain-census` | every map's terrain heights |
| `map-overrides` | what the maps change on the objects they place |
| `map-layers` | the colour layers of the materials on those objects |
| `audio-bank-census` | every audio bank |
| `sniff-census --stride 10` | whether `sniff` and the app agree on every file |
| `check-decoders --sample 2000` | whether all decoders unpack a file the same way |
| `aimik` | which bones turn a head or a spine, and how far |
| `npc-anim-scan` | the skeletons and clips of every NPC body |
| `cntc-dump --out-dir packs` | every content pack, unpacked |
| `check-decoders --sample 2000` | whether our fast unpackers and a slow, simple one give the same bytes |
| `aimik --scan` | which models can turn a head or a spine toward something |
| `npc-anim-scan` | the animation files and bones of every NPC body |
| `composite-colors --race human --gender female` | every color choice of a race, as raw numbers |

Example:

```powershell
.\gw2dat_cli.exe fvf-census --dat $dat --index dumps\index\gw2_index.db --template $tpl > fvf.json
```

Many take `--offset N --count N` to scan a slice. You can run slices side by
side.

Each command's `--help` explains its output. The research notes behind them
are on GitHub, in
[docs/research](https://github.com/spjinx/castlemist/tree/master/docs/research).

**See also:** [Effects and skill FX](effects.md),
[Template and index](template-index.md).
