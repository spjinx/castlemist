# Maps and skies

Map files are under **Maps** in the tree, with their names. Type a name in
the search box, like `Queensdale`, to find the file. Nothing goes online for
this: the names come from the game's own data. They need the index.

Many maps can share one file or one name, like a story version of a city. The
line under the preview's title and the side panel say which maps use the file.
`◇` marks the developers' own word for a map without a name.

## Map files

Click a map. The preview shows its placed props. Drag and zoom like a model.

| Button | Does |
| --- | --- |
| **Open in Map Window** | load the whole map to fly over or walk on. See [Map Window](../tools/map-window.md). |
| **World summary** | what the map holds, and anything Castlemist can't read yet |
| **Export...** | a world, a skybox, or a `.glb`. See [Exporting](../exports.md). |

## Map list (mMet)

The **Map metadata** file is under **Maps**. It lists every map the game knows.

| Column | Shows |
| --- | --- |
| **Map ID** | the map's number, as the game and its web API use it (15 is Queensdale) |
| **Name** | the map's name. In a wide window, the grey word beside it is the developers' own word. It tells maps with the same name apart. |
| **Type** | the game's number for the kind of map |
| **Type name** | what that number means, where we are sure. If not, it says "not known". |
| **File** | the map's file. Click it to open the map. |

- Pick a **map type** on the left to see only those maps.
- Type in the box to search by name, map id, file id or type.
- Click a column heading to sort. Click again to flip the order.
- Double-click a row, or pick it and press **Enter**, to open its map. If a map
  has no file, the row's tooltip says so.

Some maps have no name in the game's data. A few names are locked. They show
when Castlemist has the text keys.

## Star fields

Star field files (`STAR`) are a sky's stars.

| Control | Does |
| --- | --- |
| **Dome** | the sky seen from below. North is up. |
| **Panorama** | the sky unrolled: N, E, S, W from left to right |
| **Grid** | adds height and direction lines |
| **Size** | makes the stars bigger or smaller |
| **Export CSV...** | saves every star as a table |
| **Open atlas** | opens the stars' picture sheet |

Hover a star to see where it is. Zoom with the wheel or the + and - buttons
(up to 6400 %), and drag to move around. Double-click or press **Reset** to see
the whole sky again.

## Skies

To save a map's sky as pictures for Unity, use **Export Skybox (Map)...**.
A preview lets you pick what shows below the horizon first. See
[Unity: skybox](../../unity/worlds.md#skybox).

**See also:** [Map Window](../tools/map-window.md),
[Unity: maps and worlds](../../unity/worlds.md),
[Blender: maps](../../blender/import.md#maps),
[Command line: maps](../../cli/maps.md).
