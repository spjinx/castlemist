# Maps and worlds

The examples use `$dat` and `$tpl` from [the basics](index.md#the-basics).

## List the maps

`maps` lists every map with its id, file, name and type. It needs the index.

```powershell
.\gw2dat_cli.exe maps --dat $dat --index gw2_index.db --name queensdale
```

`--lang fr`, `de`, `es` or `zh` gives the names in another language.
`--file-id 192711` lists only the maps on that file.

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
| `--stars-3d` | stars as a live 3D dome in Unity, not in the sky picture ([more](../unity/worlds.md#3d-stars)) |
| `--sky-approx` | also bake the approximate sky (a guess) |
| `--no-collision` | leave out collision meshes |
| `--no-sounds` | leave out sounds |
| `--no-map-sounds` | leave out only the prop and weather sounds |
| `--no-fbx` | skip the Blender step |
| `--max-texture N` | largest texture side, 64 to 4096 (default 512) |
| `--out <file.glb>` | the whole map as one `.glb` instead of a folder |
| `--homestead <layout.xml>` | also place a homestead layout the game saved. Works with both kinds of export. |
| `--homestead-only` | write only the layout's decorations, for a map you exported before |
| `--homestead-name <name>` | the layout's name in `homestead.json` (only with a folder) |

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
`--ground black`, `white`, `skirt` or `mirror`, `--ground-fade <degrees>`,
`--no-stars` (leaves the stars out of the pictures).

## Look inside a map

| Command | Shows |
| --- | --- |
| `map` | a map's props, terrain, collision and zones |
| `world --out summary.json` | the whole scene, with a warning for each part nothing reads yet |
| `star-field --file-id 187544` | a sky's stars. Add `--out stars.glb` to save them as a 3D model. |
| `collision-manifest` | the game's collision list, with original file paths |

## Terrain painting

```powershell
.\gw2dat_cli.exe terrain-splats --dat $dat --file-id 1151420 --template $tpl --out-dir splats
```

Writes a map's ground layers and blend weights as pictures. `layers.json`
says how often a layer repeats across one chunk: 8 on most chunks. A tile
lists its chunks that use another number.

**See also:** [Map Window](../using/tools/map-window.md),
[Maps and skies](../using/viewers/maps.md).
