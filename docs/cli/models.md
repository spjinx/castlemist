# Models and textures

The examples use `$dat` and `$tpl` from [the basics](index.md#the-basics).

## Raw files

```powershell
.\gw2dat_cli.exe extract --dat $dat --base-id 477426 --out model.bin
.\gw2dat_cli.exe extract --dat $dat --base-id 41893 --out-dir files
```

`extract` writes one file's bytes, unpacked. It never changes them.

- `--out` uses the name you give.
- `--out-dir` picks the name: the base ID plus the right extension
  (`files\41893.bk2` here). Text becomes `.js`, `.css`, `.html` or `.txt`.
- A file with the same name is replaced. The answer then says `"replaced": true`.
- `--convert` is for packed sounds. It saves the sound inside as `.mp3` or
  `.ogg`.

`compress` and `decompress` pack and unpack a file on your PC the way the
archive does: `--in model.bin --out model.cmp`.

## Textures

```powershell
.\gw2dat_cli.exe texture  --dat $dat --base-id 46403 --out icon.png
.\gw2dat_cli.exe texbatch --dat $dat --base-ids ids.txt --mode png --out textures
```

- `texture` saves one texture as a PNG. For a tile of the world map, `--map-water`
  paints the game's water. A [whole map picture](maps.md#world-map-pictures) has its own command.
- `texbatch` does many at once. `ids.txt` has one base ID per line.
- `encode-texture --in icon.png --out icon.atex` goes the other way: it makes a
  game texture from your picture. It does not put it into your archive.

## Models

```powershell
.\gw2dat_cli.exe model --dat $dat --file-id 1766522 --template $tpl --glb dagger.glb
.\gw2dat_cli.exe model --dat $dat --file-id 1766522 --template $tpl --vrchat out
```

| Option | Writes |
| --- | --- |
| `--glb <file>` | a `.glb`, like **Export glTF (Model)** |
| `--vrchat <folder>` | a VRChat folder `<folder>\model_<fileId>`, with `.fbx` (needs [Blender](../blender/install.md)) |
| `--obj <file>` | an `.obj` |
| `--blender <blender.exe>` | the Blender to use |
| `--clips <choice>` | with `--vrchat`: which animations to keep: `none`, `basic`, `all`, or clip names like `ugmidle,ugmrun` |
| `--blend` | with `--vrchat`: save the `.blend` even with more than 150 animations (about 6 MB each) |
| `--keep-far-copies` | keep the rough copies the game shows at a distance. Without this they are left out. |

A model with more than 60 animations keeps only the basic ones (idle, walk,
run and the like) unless you pass `--clips all`. `model-export --unity-project`
takes `--clips` too.

The report's `farCopiesLeftOut` is how many far copies were left out. `model-export`,
`npc-export`, `npc-folder` and `skillfx-export` leave them out too, and take `--keep-far-copies`.

Without an output option, `model` prints a summary: meshes, materials,
textures, skeleton. `blendShapes` under each mesh lists its
[blend shapes](../using/viewers/models.md#blend-shapes): the name and how many points it moves.

### A model for a world or Unity

```powershell
.\gw2dat_cli.exe model-export --dat $dat --file-id 1766522 --out-dir out
.\gw2dat_cli.exe model-export --dat $dat --file-id 1766522 --unity-project "D:\MyUnityProject"
```

`model-export` writes a world-style model folder. Its `.glb` is upside down and mirrored in Blender: the
map tools for Unity count on that. Use `model --glb` for a model that looks right.
`--unity-project` writes it
into the project's `Assets/Castlemist_Exports`, like
[Export to Unity Project](../using/exports.md#export-to-unity-project).

## 3D printing

```powershell
.\gw2dat_cli.exe print-stl --dat $dat --template $tpl --file-id 57683 --height 80 --out chair.stl
.\gw2dat_cli.exe print-stl --dat $dat --template $tpl --file-id 64037 --turn upright --stand round --out sword.stl
.\gw2dat_cli.exe print-stl --dat $dat --template $tpl --file-id 904376 --out hourglass.stl
.\gw2dat_cli.exe print-stl --dat $dat --template $tpl --manifest me.json --printer filament --stand round --out me.stl
```

`print-stl` writes one closed `.stl` for a 3D printer, like
[3D printing](../using/tools/print.md) in the app. Sizes are in millimetres.

| Option | Does |
| --- | --- |
| `--file-id N` or `--manifest <json>` | a model, or a character that `character` saved |
| `--height MM` | how tall it is. Left out: its longest side becomes 150 mm. |
| `--printer resin` or `filament` | the smallest wall: 0.8 or 1.2 mm |
| `--wall MM` | your own smallest wall |
| `--turn upright` or `other-end` | stands a lying sword on its end |
| `--stand round` or `square` | a stand; `--stand-height` and `--stand-size` set how big |
| `--loose join`, `drop` or `keep` | what happens to parts that touch nothing |
| `--see-through auto`, `solid`, `separate` or `leave-out` | veils, glass and ghosts: solid, in a second file `<name>-separate.stl`, or not at all. `auto`, the start, makes them solid, but leaves out a veil over a face and gives glass with something inside its own file. |
| `--glow solid`, `separate` or `leave-out` | flames, auras and holograms. The start is `solid`. |
| `--gap MM` | the room between the two files. Left out: 0.1 mm. |
| `--clip NAME --time S` | the pose of that move, at that second |
| `--detail MM` | finer or coarser. Finer takes more time and memory. |

The answer has the size, the triangles, the smallest wall, what was left out and
notes. `"automatic"` says what `--see-through auto` did and why. `"closed": true` means a slicer has nothing to repair.

### A simple model for RefOBJ

```powershell
.\gw2dat_cli.exe simple-obj --dat $dat --file-id 2384857 --template $tpl --out gate.obj
.\gw2dat_cli.exe simple-obj --dat $dat --decoration 1204 --cmap content_map.bin --template $tpl --out chair.obj --faces 300
```

`simple-obj` writes one small `.obj` in metres, like
[Export Simple OBJ (for RefOBJ)](../using/exports.md#a-simple-model-for-refobj). `--faces` is the most triangles it may have
(1000 if you leave it out). `--decoration` takes a homestead decoration's ID, and needs the content map. It prints the
face count, the size, and the game's own detail levels.

## Animation

| Command | Shows |
| --- | --- |
| `clips --file-id N` | a model's rig and clips |
| `skel` | a model's skeleton and clips, with checks |
| `animmach` | an animation graph: states and transitions |

## Shaders

| Command | Shows |
| --- | --- |
| `amat` | what is in a shader file (AMAT) |
| `amat-recipe` | how the game draws with a shader file |
| `modelscan` | finds models by mesh or material names, or textures |
| `amatscan` | finds models that use given shader files |

**See also:** [Models viewer](../using/viewers/models.md),
[Exporting](../using/exports.md).
