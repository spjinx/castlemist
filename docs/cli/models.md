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

## Textures

```powershell
.\gw2dat_cli.exe texture  --dat $dat --base-id 46403 --out icon.png
.\gw2dat_cli.exe texbatch --dat $dat --base-ids ids.txt --mode png --out textures
```

- `texture` saves one texture as a PNG.
- `texbatch` does many at once. `ids.txt` has one base ID per line.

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

A model with more than 60 animations keeps only the basic ones (idle, walk,
run and the like) unless you pass `--clips all`. `model-export --unity-project`
takes `--clips` too.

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

## Animation

| Command | Shows |
| --- | --- |
| `clips --file-id N` | a model's rig and clips |
| `skel` | a model's skeleton and clips, with checks |
| `animmach` | an animation graph: states and transitions |

## Materials

| Command | Shows |
| --- | --- |
| `amat` | a material file's shaders |
| `amat-recipe` | a material's shader facts |
| `modelscan` | finds models by mesh or material names, or textures |
| `amatscan` | finds models that use given material files |

**See also:** [Models viewer](../using/viewers/models.md),
[Exporting](../using/exports.md).
