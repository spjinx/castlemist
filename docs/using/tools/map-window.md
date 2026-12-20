# Map Window

**Tools > Map Window (fly / walk a map)...** (Ctrl+M), or **Open in Map
Window** on a map's preview.

A separate window that loads a whole map: terrain, props, water, foliage and
sky. Fly over it, or walk on it. It needs the struct template.

![Queensdale in the Map Window, with the In-game look](../../assets/screenshot-map-window.png)

## Open a map

Type the map's file ID, like `192711` (Queensdale) or `191000` (Lion's Arch).
If a map is selected, its ID is filled in.

The terrain shows first. Props then load nearest first, wherever you are. A
full map takes about 15 to 30 seconds. You can move the whole time.

Only one Map Window is open at a time.

## Controls

| Key | Does |
| --- | --- |
| W A S D | move |
| Q / E | down / up (fly only) |
| Shift / Ctrl | fast / slow |
| right-drag | look around |
| wheel | change speed |
| Tab | switch walk / fly |
| Space | jump (walk only) |
| left-click | open the prop under the mouse in the main window |
| F, or **Reset** | see the whole map from above |

**Walk** puts you on the ground, with gravity and the map's walls. It works
once the collision is ready. If you fall too far, you go back to safe ground.

## Look

| Button | Does |
| --- | --- |
| **Sky** | changes the time of day |
| **Approx sky** | adds clouds and haze. It is a guess and can look wrong on some maps. |
| **Materials** | real textures and lighting. Off: plain grey shapes. |
| **Motion** | plays animated props and moving textures. Off: freezes them. |

## Layers

| Button | Shows |
| --- | --- |
| **Terrain**, **Props**, **Water** | each part of the map |
| **Collision** | the walls you bump into (off at first) |
| **Foliage** | grass, plants and trees. Its arrow picks **Colliders** (trees you bump into) or **All**. |

## Warnings

The **Warnings** button lists what Castlemist couldn't read, and every value
that is a guess. **UNPROVEN** means the game data doesn't settle it.
**castlemist's choice** means Castlemist picked the number.

Not drawn yet: shadows, reflections, glow maps and particles.

**See also:** [Maps and skies](../viewers/maps.md),
[Unity: maps and worlds](../../unity/worlds.md),
[Blender: maps](../../blender/import.md#maps),
[Command line: world-export](../../cli/maps.md).
