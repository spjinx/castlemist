# Map Window

**Tools > Map Window (fly / walk a map)...** (Ctrl+M), or **Open in Map
Window** on a map's preview.

A separate window that loads a whole map: terrain, props, water, foliage and
sky. Fly over it, or walk on it. It needs the struct template.

![Queensdale in the Map Window, with the In-game look](../../assets/v060/map-window.png)

## Open a map

Type a map's name, like `Queensdale`, and press Enter, or click it in the
list. A map's file ID works too, like `192711`, and so does its map ID, like `15`. If a map is selected, its ID
is filled in.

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
| left-click | open the prop under the mouse in the main window. With the **Prop list** open: choose it. |
| N / P | next / previous copy of the chosen prop |
| Esc | take the choice off |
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

Up close, buildings, props and the ground get their full-size textures a
moment after you arrive. When memory runs short, the ones you
left behind go back to small.

## Layers

| Button | Shows |
| --- | --- |
| **Terrain**, **Props**, **Water** | each part of the map |
| **Collision** | the walls you bump into (off at first) |
| **Foliage** | grass, plants and trees. Its arrow picks **Colliders** (trees you bump into) or **All**. |
| **Homestead** | the decorations of an open homestead layout. Grey without one. |

Pictures on the ground and walls, like snow, dirt and paint, show with the
ground or the prop they are on.

## Homestead layouts

The game can save the decorations of your homestead to an XML file. Castlemist
shows that file on its map.

1. Press **Open layout…** in the Map Window and pick the file. Or drop the file
   on the window, or use **Tools > Open homestead layout...**.
2. The homestead's map opens with every decoration in its place.
3. A line under the buttons says how many were placed, and which ones could not
   be.

- **Frame layout** flies to a spot where you see the whole layout.
- **Homestead** hides and shows the decorations. The map's own props stay.
- **Take layout away** shows the map without them.
- If another map is open, Castlemist changes to the layout's own map and tells
  you.
- The open layout goes along when you export this map for Blender or Unity.
- The file does not say which colors you gave your decorations, so they have
  their normal colors.
- You can walk through decorations. Only the map's own walls stop you.
- Castlemist only reads the file. It never changes it.

## Effects and sounds

| Button | Does |
| --- | --- |
| **Effects** | shows the fire, smoke, water, dust and lightning near you, the light of lamps and torches, and rain and snow |
| **Sounds** | plays the sounds of the props near you, and the map's background sound (off at first) |

- Castlemist remembers both buttons for next time.
- Far effects fade out, to keep the view fast.
- Effects need **Materials**, **Shader** or **In-game**, and the **Props** layer. **Motion** off freezes them.
- Sounds get louder as you get closer, and come from the left or the right.
  They need the file list.
- Castlemist looks for a map's sounds when you first press **Sounds**. That
  takes a few seconds.
- A grey button means there is nothing to show or play. Point at it to see why.
- Effects move with a prop that moves. Plants have theirs too, with the **Foliage** layer on.
- Lamps glow the way they do at night when **Night** is on. They cast no shadows.
- Rain and snow fall on maps that always have them. They fall indoors too.
- Trails behind moving things aren't drawn. Weather sounds don't play.

## Prop list

Press **Prop list** to see every prop on the map, in folders, with a small
picture. The picture shows the look that most copies have on this map. Each row
says how many times the prop is placed.

1. Type a name or a file ID to shorten the list.
2. Click a prop. The view flies to one copy of it, and every copy turns green.
   The copy you are at is the brightest.
3. **Next** and **Previous** go from copy to copy, nearest first. You see where
   you are, like "3 of 41".
4. **Textures changed** says which textures the map gives this copy in place of
   the model's own. Another copy can have others.
5. **Open in main window** shows the model there, with its own textures.
6. The **x** takes the green off. So does closing the list.

You can also click a prop in the view. The list then goes to its row.

- Names come from the game's own list of models that have collision. A prop
  that isn't in it is under **No name known (by file ID)**.
- Names need the index. Without it, every prop is listed by file ID.
- Grass, plants and trees from the **Foliage** layer aren't in the list.
- Some props are only an effect, like smoke. They have nothing to turn green.
- The green is only in the view. It never gets into an export.

## Warnings

The **Warnings** button lists what Castlemist couldn't read, and every value
that is a guess. **UNPROVEN** means the game data doesn't settle it.
**castlemist's choice** means Castlemist picked the number.

Not drawn yet: shadows, reflections and glow maps.

**See also:** [Maps and skies](../viewers/maps.md),
[Unity: maps and worlds](../../unity/worlds.md),
[Blender: maps](../../blender/import.md#maps),
[Command line: world-export](../../cli/maps.md).
