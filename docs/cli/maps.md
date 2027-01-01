# Maps and worlds

The examples use `$dat` and `$tpl` from [the basics](index.md#the-basics).

## List the maps

`maps` lists every map with its id, file, name and type. It needs the index.

```powershell
.\gw2dat_cli.exe maps --dat $dat --index gw2_index.db --name queensdale
```

`--lang fr`, `de`, `es` or `zh` gives the names in another language.
`--file-id 192711` lists only the maps on that file.

## What is on a map

A map file holds every festival and every version of a building at once.
`map-states` lists them as JSON: each row with its name, its code, its states,
how many props it changes, and the state of a normal day.

```powershell
.\gw2dat_cli.exe map-states --dat $dat --file-id 191000 --template $tpl
```

`world` and `world-export` take a normal day. `--state` changes that:

| `--state` | Gives |
| --- | --- |
| `normal` | a normal day (the default) |
| `all` | everything at once |
| `halloween` | a normal day with that festival |
| `"building 1=2,G2iza.sO5Pp=on"` | more than one row, by name or code. A state is its name or its number, from 1. |

## What changed on a map

`map-changes` compares a map with an older `Gw2.dat`:

```powershell
.\gw2dat_cli.exe map-changes --dat $dat --old-dat D:\old\Gw2.dat --file-id 191000 --template $tpl --text
```

`--text` prints a readable list, the biggest change first. Without it you get
JSON, and `--out changes.json` writes that to a file.

Without an old `Gw2.dat`, write down what the maps are like after each update.
The app does the same by itself:

```powershell
.\gw2dat_cli.exe map-notes --dat $dat --index gw2_index.db --template $tpl
```

After the next game update, build the index and run it again. Then
`map-changes --index gw2_index.db` in place of `--old-dat` compares with the
game before. `--old-map N` compares with another map of the same `Gw2.dat`.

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
| `--state <what>` | what is on the map, see [above](#what-is-on-a-map) (default `normal`) |
| `--foliage off`, `colliders` or `all` | which foliage to write (default `all`) |
| `--no-unity-terrain` | leave out the Unity Terrain tiles |
| `--no-ground-layers` | leave out the ground textures and weights that [MicroSplat](../compatibility/microsplat.md) uses |
| `--no-sky` | leave out the sky |
| `--stars-3d` | stars as a live 3D dome in Unity, not in the sky picture ([more](../unity/worlds.md#3d-stars)) |
| `--sky-approx` | also bake the approximate sky (a guess) |
| `--no-collision` | leave out collision meshes |
| `--no-sounds` | leave out sounds |
| `--no-map-sounds` | leave out only the prop and weather sounds |
| `--no-fbx` | skip the Blender step |
| `--max-texture N` | largest texture side, 64 to 4096 (default 512) |
| `--out <file.glb>` | the whole map as one `.glb` instead of a folder |
| `--homestead <layout.xml>` | also place a homestead or guild hall layout the game saved. Works with both kinds of export. |
| `--homestead-only` | write only the layout's decorations, for a map you exported before |
| `--homestead-name <name>` | the layout's name in `homestead.json` (only with a folder) |

### A piece of a map

A whole map can take many gigabytes. Export only the part you need:

```powershell
.\gw2dat_cli.exe world-export --dat $dat --file-id 192711 --template $tpl --out-dir C:\cm\town --around -7700,20000,6000
```

| Option | Does |
| --- | --- |
| `--around x,y,size` | a square: its middle and the length of a side |
| `--region x0,y0,x1,y1` | a rectangle: two of its corners |
| `--keep-place` | leave the piece where it is in the map. Without it, its middle moves to 0, 0. |
| `--region-chunks cx0,cy0,cx1,cy1` | whole ground blocks by their numbers, not moved (only with a folder) |

The numbers are the map's own: x goes east, y goes north, and 39.37 make one
meter. `world` lists a map's `bounds`.

A thing is in the piece when it stands in it, and then you get all of it. The
ground is cut at the edge. Unity's Terrain can only leave out whole ground
squares, so there it ends at the next square. `piece` in `manifest.json` says
where the piece was. `--out <file.glb>` and `terrain-splats` take the same
options.

Armor stands and weapon displays are exported empty. In `homestead.json`, `holds`
says what is on each one: the 45 numbers of the look, the skins, the dyes and the
pose, or the weapon's skin.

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

## Waypoints and other places

```powershell
.\gw2dat_cli.exe map-markers --dat $dat --map-id 15
```

Prints the world map's waypoints, vistas, landmarks, hearts, hero points,
mastery points and areas of a map, with their names, places and chat links. It
works offline. `--file-id` takes a map file instead. Without either you get
every map.

Add `--routes` for the net of ways the game's guide arrows follow. Only cities
and a few story maps have one.

## World map pictures

```powershell
.\gw2dat_cli.exe map-pictures --dat $dat --name "Divinity's Reach"
.\gw2dat_cli.exe map-picture  --dat $dat --file-id 100054 --out tyria.png
```

`map-pictures` lists the game's paged pictures (PIMG files) and says what each
is: a floor of the world map, the inside of a building or a map's terrain paint.

`map-picture` saves one as a PNG, at most 2,048 pixels on a side. `--max-side`
takes another size. Water on the world map is painted as in the game. With
`--as-stored` you get the file's own colours, so the ground under the water
shows.

## The whole world map

```powershell
.\gw2dat_cli.exe world-map --dat $dat --world Tyria --maps
.\gw2dat_cli.exe world-map --dat $dat --map-id 18 --zoom 0 --out city.png
```

`world-map` lists the floors of the game's world map as JSON: the world, the
floor's number, its size and its pictures. `--maps` adds the maps on each floor.
`--floor 1` is the ground.

With `--out` it draws a piece of the first floor that fits. `--zoom 0` is close,
`3` is far. `--at` takes the piece as left, top, right, bottom, in the units of
the world map. `--borders` and `--shapes` draw more on it, and `--no-insides`
leaves out the rooms.

## Terrain painting

```powershell
.\gw2dat_cli.exe terrain-splats --dat $dat --file-id 1151420 --template $tpl --out-dir splats
```

Writes a map's ground layers and blend weights as pictures. `layers.json`
says how often a layer repeats across one chunk: 8 on most chunks. A tile
lists its chunks that use another number.

`world-export` writes the same files into the export's `terrain-splats~`
folder. Unity skips that folder, so it adds nothing to your project.

**See also:** [Map Window](../using/tools/map-window.md),
[World map](../using/tools/world-map.md),
[Maps and skies](../using/viewers/maps.md).
