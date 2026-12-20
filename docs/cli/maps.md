# Maps and worlds

The examples use `$dat` and `$tpl` from [the basics](index.md#the-basics).

## Export a world

`world-export` writes a whole map as a folder for Unity or Blender, like
**Export World (Map)**.

```powershell
.\gw2dat_cli.exe world-export --dat $dat --file-id 1151420 --template $tpl --out-dir C:\cm\sv
```

Keep the folder path short. Useful options:

| Option | Does |
| --- | --- |
| `--unity-project <project>` | write into the Unity project instead |
| `--foliage off`, `colliders` or `all` | which foliage to write (default `all`) |
| `--no-unity-terrain` | leave out the Unity Terrain tiles |
| `--no-sky` | leave out the sky |
| `--sky-approx` | also bake the approximate sky (a guess) |
| `--no-collision` | leave out collision meshes |
| `--no-sounds` | leave out sounds |
| `--no-fbx` | skip the Blender step |
| `--max-texture N` | largest texture side, 64 to 4096 (default 512) |
| `--out <file.glb>` | the whole map as one `.glb` instead of a folder |

Then: [Unity worlds](../unity/worlds.md) or [Blender maps](../blender/import.md#maps).

## Just the FBX step

If an export had no Blender, make the `.fbx` files later:

```powershell
.\gw2dat_cli.exe world-fbx --dir C:\cm\sv
```

## Skybox

```powershell
.\gw2dat_cli.exe skybox --dat $dat --file-id 187611 --template $tpl --out skies
```

Writes the folder `skies\map_187611`. Options: `--name`, `--size <face px>`,
`--ground black`, `white`, `skirt` or `mirror`, `--ground-fade <degrees>`.

## Look inside a map

| Command | Shows |
| --- | --- |
| `map` | a map's props, terrain, collision and zones |
| `world --out summary.json` | the whole scene, with a warning for each part nothing reads yet |
| `star-field --file-id 187544` | a sky's stars |
| `collision-manifest` | the game's collision list, with original file paths |

## Terrain painting

```powershell
.\gw2dat_cli.exe terrain-splats --dat $dat --file-id 1151420 --template $tpl --out-dir splats
```

Writes a map's ground layers and blend weights as pictures.

**See also:** [Map Window](../using/tools/map-window.md),
[Maps and skies](../using/viewers/maps.md).
