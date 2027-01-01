# Map Window

**World > Map Window** (Ctrl+M), or **Open in Map
Window** on a map's preview.

A separate window that loads a whole map: terrain, props, water, foliage and
sky. Fly over it, or walk on it. It needs the struct template.

![Divinity's Reach in the Map Window, with the In-game look](../../assets/v064/map-window.webp)

## Open a map

Type a map's name, like `Queensdale`, and press Enter, or click it in the
list. A map's file ID works too, like `192711`, and so does its map ID, like `15`. If a map is selected, its ID
is filled in.

The ground shows first, about a second after you open a map. Then come the
props, nearest first, wherever you are. A full map takes about 15 to 30
seconds. You can move the whole time, and the view stays where you are. Press
**F** to see the whole map.

Only one Map Window is open at a time.

You can also pick a spot on the [World map](world-map.md) and open it here. The
map button next to **Frame map** shows where you are on it.

## Controls

| Key | Does |
| --- | --- |
| W A S D | move |
| Q / E | down / up (fly only) |
| Shift / Ctrl | fast / slow (on a mount only Ctrl) |
| right-drag | look around |
| wheel | change speed. While a body walks: the camera goes nearer or farther. |
| Shift + wheel | how fast **Shift** is (walk only) |
| Tab | switch walk / fly |
| Space | jump. In the air it opens and closes your glider. On a mount: its own move (walk only) |
| C | dive, sink or drift (walk only) |
| V | a mount's second move (walk only) |
| 1 to 9, and 0 | get on a mount (walk only) |
| X | back on foot, at once (walk only) |
| left-click | open the prop under the mouse in the main window. With the **Prop list** open: choose it. |
| N / P | next / previous copy of the chosen prop |
| Esc | take the choice off, or stop measuring |
| Ctrl+G | go to a place by its name |
| left-click on a marker | choose it. Its name shows. |
| Space, during a vista's flight | pause, and go on |
| Esc, a click or a move key, during a vista's flight | end it |
| F, or **Reset** | see the whole map from above |

**Walk** puts you on the ground below you, with gravity and the map's walls. In a cave
or a building that is its floor. It works
once the collision is ready. You run, jump and fall as fast as in the game.
Backward and sideways are slower, and you can't walk up very steep slopes.
Low edges you step over. For higher ones, jump. To get
around faster, hold **Shift**. **Ctrl** walks. The map ends at its border. If you
still fall out of it, you go back to where you last stood.

In deep water you swim: **Space** goes up and **C** goes down. With the glider
open, **W** leans forward and goes faster, and **S** slows down.

### Your character on the map

While you walk, a button with a person on it says who walks. Click it and pick:

- **No body**: you look through the eyes of a character and see no one.
- One of your **saved looks** from [Character Creation](character-creation.md).
- A plain character of any race.

Castlemist remembers your pick. The body takes a moment to load. You can walk
around while it does. Weapons stay on the back.

The camera follows the body as in the game. Turn the **wheel** to go nearer or
farther. Turn it all the way in and you look through its eyes. The camera comes
closer when a wall is in the way, and goes back by itself. Castlemist remembers
how far away you like it.

The body walks, runs, jumps, falls, swims and glides with the game's own moves.
Mounts show up too, with your character on top. With **Sounds** on you hear the
steps.

Your mounts wear the skins you like. Open [Mounts and more](mounts.md), click a
skin and pick its dyes. The map shows the last skin you clicked for each mount,
and the last glider. You can change it while you ride. Before your first click,
each mount wears its first skin.

On hills and stairs each foot stands on the ground, and the knees bend. With
**Effects** on, feet leave dust, prints or splashes. It depends on the ground:
sand and dirt do, wood does not. Mounts do the same with their own feet: a
raptor has two, a griffon four. The skimmer, the roller beetle and the skiff have
no feet. They stir up dust or water as they go. Special moves show too, like the
beetle's drift and the jackal's blink.

### Ride a mount

While you walk, a button says **On foot**. Click it and pick a mount, or press
its key. The first time, the mounts take a few seconds to load.

| Key | Mount | What it can do |
| --- | --- | --- |
| 1 | Raptor | run and press **Space**: a long leap. Hold it to go farther. |
| 2 | Springer | hold **Space**, then let go: a high jump. While you run, use **V**. |
| 3 | Skimmer | floats over water. Hold **Space** to float higher. **C** on water dives. |
| 4 | Jackal | **V** blinks ahead. It can't go through walls. |
| 5 | Griffon | **Space** in the air flaps. Hold **C** to dive, then look up to climb. |
| 6 | Roller beetle | run and press **Space**: a boost. **C** in a fast turn drifts. |
| 7 | Warclaw | **V** dodges. **Space** in the air pounces. |
| 8 | Skyscale | hold **Space** to rise, **C** to sink, **V** to dash. Fly at a wall to hold on to it. |
| 9 | Siege turtle | hold **Space** for a long hop. It walks under water. |
| 0 | Skiff | only on water. **Space** boosts, **V** changes the gear. |

**X** puts you back on foot at any time. The thin bar at the bottom right is the
mount's energy. Moves use it up, and it fills again. The skyscale has a second
bar: how much higher it can fly.

Speeds and jumps are the game's own. A few small things are our guess, like how
fast a glider turns. The skyscale has no fireball.

Updrafts carry your glider up. Look for the columns of rising air, for example
in Dragon's Stand, Verdant Brink and Bloodstone Fen. How fast they lift you is
our guess. Many maps have fewer updrafts here than in the game, or none: the
game's server adds those.

Steps are smooth, and the view dips after a hard landing. While you walk there is a **Game view** button. With it on,
you see as much at once as in the game. Off, you see more. Castlemist remembers it.

The game shakes the view when a siege turtle lands, or walks into deep water and
out. To feel it here, click the mount button and tick **Shake the view with the
siege turtle**. It is off at first. Other shakes in the game come from its server,
so a map has none.

## Look

| Button | Does |
| --- | --- |
| **Sky** | changes the time of day: **Day**, **Dusk**, **Night** or **Off** (no sky). Light, haze and water change with it. |
| the arrow next to **Sky** | opens a small menu with **Approximate sky** and **Event weather** |
| **Approximate sky** | adds clouds and haze. It is a guess and can look wrong on some maps. |
| **Event weather** | shows the storm, battle or other weather some places have (off at first) |
| **Geometry** | plain gray shapes |
| **Materials** | real textures and simple light. A map opens with it. |
| **Shader** | the game's own shaders, with simple light. Things that move keep the look they have in **Materials**. |
| **In-game** | as close to the game as it gets: its shaders, light, haze and water |
| **Fog** | the haze far away. Off: you see far things clearly. |
| **Motion** | plays animated props, moving textures and the sky. Wheels and gears turn and star lamps spin, as in the game. Off: freezes them. |
| **Wind** | trees, bushes and grass move in the map's own wind. It carries smoke, sand and leaves along, and some of them get thicker in it (on at first). Castlemist remembers it. |
| **Filter** | the game's own colors for the place you are in: its glow and its tint. Only in the **In-game** look. Castlemist remembers it. |
| **Picture** | how much of the game's finish the picture has. **Low** is the plain picture. **Medium** adds soft shadows in corners, shine on metal and wet stone, and smooth edges. **High** also has light rays from the sun, and your eyes get used to dark and bright places. A click takes the next one. Only in the **In-game** look. Castlemist remembers it, and cinematics use it too. If your graphics card is too slow for it, Castlemist picks a lower one and tells you. |

At night a map has its own light, haze and water, as in the game. Some maps
look the same day and night. **Dusk** is halfway. Dawn looks the same as dusk.
Windows and lamps on buildings are dark by day and light up at night.

The sky, light and haze change from place to place, as in the game. A cave is
dark and a swamp has its own haze. They fade as you move, and are those of the
place you are in, also on land far away. This needs **Approximate sky** for the
sky itself.

In the **Shader** and **In-game** looks, shiny things mirror the place you are in: metal, ice, polished
stone, rivers. The game has small pictures of its places for this, by day and by night. Fly on, and the picture of
the next place fades in over ten seconds, as in the game. Three maps have no such pictures, one of them is Lake Doric:
there, shiny things mirror a plain gray.

Some places have a second kind of weather, for a storm or a battle. **Event
weather** shows it everywhere at once. The game's files do not say when the game
shows it, so you pick. The line is gray when the map has none. Castlemist
remembers it.

Go under water in the **In-game** look, and the light, the haze and the colors change at the surface, as in the game.

With **Approximate sky** on, clouds and other sky pictures move, as in the game. On
some maps the sun has a lens flare. **Motion** off stops the sky too.

Each map has its own wind, with gusts, and some places have another one. Some maps have no
wind: plants stand still there. **Motion** off freezes the plants where they are. The plain gray
look has no wind. When you walk into a plant or click it, its still shape counts.

Up close, buildings, props and the ground get their full-size textures a
moment after you arrive. When memory runs short, the ones you
left behind go back to small.

## Layers

| Button | Shows |
| --- | --- |
| **Terrain**, **Props**, **Water** | each part of the map. **Water** has the sea, lakes, rivers and waterfalls |
| **Collision** | what is solid: the walls you bump into and what you stand on (off at first). [Tools](#tools) shows it by kind of ground. |
| **Foliage** | grass, plants and trees. **Shader** and **In-game** start with all of them, the other looks with the trees you bump into. Its arrow picks **Colliders** or **All**. Castlemist remembers what you pick. |
| **Decorations** | the decorations of an open homestead or guild hall layout. Gray without one, and hidden when the window is small. |
| **Shadows** | the shadows of the sun on the ground and props. In the **In-game** look with **Picture** on **Medium** or **High** they are sharp near you, and trees in the wind and moving things cast them too. Up to three lamps near you throw shadows as well, with **Effects** on. Otherwise they are soft up close. |

Castlemist remembers **Shadows** for next time. It is gray on the few maps that have no shadow
file.

Pictures on the ground and walls, like snow, dirt and paint, show with the
ground or the prop they are on.

## Tools

The button with the wrench opens a list beside the view with five pages.

### Ground

**By kind** colors everything solid by what it is made of: stone, wood, snow, mud and so on. The game uses
this for the sound of your steps, and on some of it you slide.

- The list shows the kinds on this map and how many triangles each has. Click a kind to see only that one.
  Click it again for all.
- **Sliding ice**, **lava** and **path blockers** have stripes and come first.
- **Props** goes off while the colors show, as the props would hide them. Press **Props** to see both. They
  come back by themselves when you pick another look.
- Point at the ground. The list tells you its kind and how steep it is.
- The land itself is not colored, but you can point at it.
- Some big triangles have a second kind painted on them. Castlemist shows only the main one.
- **No kind** means the game's file does not say what it is made of.

**Walls you can not see** shows the see-through walls that stop you at the edge of a map or on a roof. They
are never part of **Collision**, as they would hide the map behind them. Few maps have none. Then the button is gray.

### Measure

1. Press **Measure**.
2. Click where it starts, then where it ends. Click again to go on from there.
3. Read the numbers: how far it is straight and flat, how much higher the end is, and how steep.

- Lengths are in the game's units and in meters. One unit is an inch. Skill ranges use the same units, so you
  also see if a skill with a range of 600, 900 or 1,200 gets there.
- For a small step up you see if a jump is high enough.
- The points sit on solid things. A prop you can walk through is skipped, and so is water.
- **Copy** takes the numbers and the points along. **Start again** clears them.
- **Esc** or **Stop measuring** ends it.

### Go to

Press **Ctrl+G** and type the name of a waypoint, a vista, a heart or an area. **Enter** flies to the first
one. The arrow keys pick another.

- It works with **Markers** off too.
- A place without a name in the game has its kind and a number, like "Vista 3".
- You can also type three numbers, like `100, -200, 30`. They are the numbers after **pos** at the bottom.

### Changes

Shows what a game update changed on this map. The biggest change is first in the list. Click one to fly there.

| Color | Means |
| --- | --- |
| green | new |
| see-through red | gone |
| yellow | moved, turned, of another size, or swapped for another prop. A line shows where it came from. |
| orange / blue | the ground is higher / lower |

- The first box picks what to compare with: the game before an update, or another `Gw2.dat` you have.
- A thing that is gone shows as a box when its model is no longer in the game.
- **As it was before** shows the old map itself. The button is there only when the old map file still is.
- The colors go away when you close the list or pick another page.
- Castlemist can only compare with versions of the game it has seen.
  See [What's new](whats-new.md#what-changed-on-a-map).

### Paths

Let a creature walk over the map.

1. The first box says who walks. It starts with a wolf. You can also pick the model that is open in the main
   window, or the creature you clicked in the NPC Catalogue. Or type the file number of a model and press **Enter**.
2. Click **New path**. Then click on the ground, once for each point. **Take back** removes the last point.
3. Click **Done** or press **Esc**. The creature walks.

- It stands, walks, runs, turns, falls and lands with its own moves. A model that can not walk stands still, and the list says so.
- It goes straight from point to point. It takes stairs and slopes, but it does not look for a way around a wall.
  When it can not get to a point, that part of the line is red and the list says why.
- It can jump down a cliff but not climb up again. Then it starts again at the first point.
- Click a path in the list to fly there. Below the list you pick **Walk** or **Run**, and **There and back** or
  **Round and round**.
- The lines show only while this page is open. The creatures go on when you close it.
- With **Sounds** on you hear the ones close to you.
- **Motion** off stops them.
- You can have 20 paths. They are gone when you close the map.

## Export a piece

A whole map can take many gigabytes. **Export a piece** saves only the part you need.

1. Click **Export a piece** (in a narrow window only its picture shows). You see the map from above.
2. Draw a rectangle with the mouse. Pull its edges to change it, or drag it to move it. Or type a size and
   click **Around the camera**.
3. Read what is in it: its size, how many props and plants, and about how much disk it takes.
4. Click **Export...** for a folder, or **Export to Unity project...**.

- The wheel zooms. The right mouse button moves the map.
- **Drawing with props** shows a dot for each prop.
- A thing that stands in the piece comes whole, even if part of it hangs over the edge.
- The ground is cut at the edge. Unity's Terrain can only leave out whole ground squares of about 2.4 m, so
  there it ends at the next one.
- **Move the piece to the middle** puts its middle at 0, 0. Heights stay as they are. `manifest.json` says where
  the piece was.
- You get what is [on the map](#what-is-on-the-map) now, an open homestead layout, and what the **File** menu says
  about map exports.
- The sky comes whole.

## What is on the map

A map file holds everything that can ever stand on the map: all festivals at
once, and all versions of a keep or a guild hall in the same spot. The game
shows only some of it at a time. So does Castlemist: a map opens as it looks on
a **normal day**.

![Lion's Arch at Halloween, with the list "On the map"](../../assets/v064/map-states.webp)

Press **On the map** to pick something else. The button is there only when the
map has something to pick.

- **Normal day**: no festival is on, and each building stands once.
- **Everything**: all that the file holds, at once.
- **Festivals**: turn on Halloween, Wintersday, the Lunar New Year and others.
- **Versions**: the three building styles of a keep, or a guild hall building that
  is not built, half built or done. **All buildings** changes them together.
- **On and off**, **Lights** and **Moving things**: whatever else the map can
  change, like a gate or the colors of a stage.

Click a row to fly to its things. The number says how many props it can change.
Point at a row to see its code in the game's files.

Good to know:

- What is not there is gone from everything: the view, the shadows, the sounds
  and the walls you bump into. In the **Prop list** it is gray.
- Each pick changes only its own things, as in the game. You can have two
  festivals at once.
- The game's files have no names for most rows. That is why they are called
  "Building 2" or "Things 3".
- The next map starts with a normal day again.
- An export holds what you see here. To get everything, tick **File > Everything
  at Once in Map Exports**.

## Homestead layouts

The game can save the decorations of your homestead or your guild hall to an XML
file. Castlemist shows that file on its map.

1. Press **Open layout…** in the Map Window and pick the file. Or drop the file
   on the window, or use **World > Homestead or guild hall**.
2. The layout's map opens with every decoration in its place.
3. A line under the buttons says how many were placed, and which ones could not
   be. A piece without a place or a turn in the file is left out, as in the game.

- **Frame layout** flies to a spot where you see the whole layout.
- **Decorations** hides and shows them. The map's own props stay.
- **Take layout away** shows the map without them.
- If another map is open, Castlemist changes to the layout's own map and tells
  you.
- The open layout goes along when you export this map for Blender or Unity.
- The file does not say which colors you gave your decorations, so they have
  their normal colors.
- Click a decoration to open its model in the main window. From there you can
  [export it](../exports.md), also as a [simple model for RefOBJ](../exports.md#a-simple-model-for-refobj).
  For a lamp or a door, open the **Prop list** first.
- You can walk through decorations. Only the map's own walls stop you.
- Castlemist only reads the file. It never changes it.

### Lamps, doors and things that move

- Windmills turn and balloons float, as in the game. **Motion** off stops them.
- Click a lamp, a door or a chest to **switch** it: on and off, open and closed.
  Click again for the next state. More than 280 decorations can do this.
- With the **Prop list** open, the first click picks the piece and the next one
  switches it. Under the list you see its state. Pick one there, or press
  **Switch**.
- **As placed** puts it back.
- The file does not say if a lamp was on or off. You see it as it looks when
  nobody has touched it.
- With **Sounds** on, decorations sound too. A lamp hums only while it is on, and
  a big one can sound different from a small one.

### Armor stands and weapon displays

- An armor stand shows its figure: the race and face, the armor, the dyes and the
  pose you gave it.
- A weapon display shows its weapon.
- They come a moment after the decorations. You can look around while they load.
- Press **Prop list**, then click a stand or a display. Under the list you read
  what is on it: the names of the skins, the dyes and the pose. A sign shows its
  words.
- **Character Creation** there builds that figure in the
  [Character Creation](character-creation.md) window.
- A stand with nothing on it, or with something Castlemist cannot read, shows
  empty.
- The figures stand still. The sparks and lights of a weapon are not shown.
- In **Shader** and **In-game**, the figures and weapons keep the look they have
  in **Materials**.
- Up to 256 different figures and weapons show. Two that are the same count once.
- An export for Blender or Unity has the empty stands. `homestead.json` lists
  what is on each one.

## Effects and sounds

| Button | Does |
| --- | --- |
| **Effects** | shows the fire, smoke, water, dust and lightning near you, the light of lamps and torches, and rain, snow, mist and glowbugs |
| **Sounds** | plays the sounds of the props near you, and the background sound of the place you are in (off at first) |
| **Echo** | makes the sounds echo as in the place you are in (off at first) |
| **Walls** | makes a sound dull when a wall is between you and it (on at first) |

- Castlemist remembers these buttons for next time.
- Far effects fade out, to keep the view fast.
- Effects need **Materials**, **Shader** or **In-game**, and the **Props** layer. **Motion** off freezes them.
- Sounds get louder as you get closer, and come from the left or the right.
  They need the file list.
- Many sounds get duller far away and behind you, as in the game. Turn around and
  they are clear again.
- In a busy town up to 50 sounds play at once. When there are more, the loud and
  important ones win.
- A map is split into **sound areas**: a wood, a cave, a market. Each has its own
  background sound. Fly from one to the next and the sound changes softly.
- Rivers and waterfalls sound along their whole length.
- Birds, creaks and drips change: you don't hear the same file twice in a row when
  a sound has more than one.
- Dive below the water and things around you sound dull and softer. Come up and they
  are clear again. A sound on the other side of the water is dull too.
- **Walls** uses the map's simple walls, the ones that stop you when you walk. So now
  and then a sound is dull or clear when it should not be. Turn it off to hear all
  sounds clear.
- The line at the bottom says which area you are in. Most have a number, as their
  names aren't known.
- Areas that the game turns on for an event stay silent.
- Castlemist looks for a map's sounds when you first press **Sounds**. That
  takes a few seconds.
- **Echo** looks at the walls around you: a big stone hall rings long, open land
  hardly. Many caves have an echo of their own. It comes near the game's echo and is
  not the same. The line at the bottom says how long it rings.
- A gray button means there is nothing to show or play. Point at it to see why.
- Effects move with a prop that moves. Its lights flicker with it, and its glow comes and goes. Plants have effects too, with the
  **Foliage** layer on.
- Lamps follow the hour: some shine only at night, and **Dusk** is half way. Some lamps throw shadows: see **Shadows** above.
- In the **In-game** look, rooms with many lamps get their soft light from the game's own files. It comes in a moment after
  you get near. Doors and windows look brighter or darker from the other side, as in the game.
- Rain and snow fall on maps that always have them. They fall indoors too.
- Bubbles and drifting algae are there only while you are under water. Rain, snow and mist are there only above it.
- Some effects are there only by day or only at night. The mist in the cemetery of Shaemoor comes with **Night**.
- Weather sounds don't play.

## Markers

**Markers** shows the places of the game's world map: waypoints, vistas,
landmarks, hearts, hero points, mastery points and named areas. They have the
game's own icons.

- An icon stands over its place, as high up as it is in the game. You see it
  from across the map. It is faint when something is in front of it.
- Point at an icon to see its name. Near ones show their name by themselves.
- Hearts and areas have an outline on the ground. The name of the area you are in is at
  the top.
- Fly far up to see the names of all areas.
- When there is no room for all, the nearer icons show.

A row of buttons opens under the others:

- **One button for each kind**, with how many there are. Click it to hide or show the
  kind.
- **Marker list** shows all markers by kind. Type a name or an area to shorten
  the list. Click a marker to fly there.
- **Copy chat link** copies the link of the chosen marker. Paste it in the
  game's chat to find the place there. Waypoints, vistas, landmarks and special places have one.

### Views of a PvP arena

In a PvP map, people who watch a match pick from ready camera places. Those are
markers too: **View 1**, **View 2** and so on. Open **Marker list** and click one
to look from there. 15 arenas have them.

### Fly a vista

In the game, a vista takes the camera on a short flight. The Map Window can fly
the same way, over the map as you have it: with your time of day, weather and buttons.

1. Click a vista, on the map or in the **Marker list**.
2. Press **Play the flight**.

The view angle changes as in the game. Most flights begin and end in white, as in the game.

- A bar shows the time. Press **Pause** or **Space** to stop for a look. Drag the slider to go to
  another moment.
- **Esc**, a click or a move key ends the flight. You are back where you were.
- **Follow me** waits until the flight is over.
- **Open the cutscene file** shows the flight's file in the main window.

The game files don't say which flight belongs to which vista. Castlemist picks the flight that
comes nearest to the vista on the same map. When it is not sure, it says **The flight is our guess**.
A few vistas have no flight.

The flight's own sound does not play. The sounds of the map do, when **Sounds** is on.

You can also start a flight from the [World map](world-map.md).

### Routes

In the game, arrows on the map show you the way to your star. In cities they
follow a net of ways. Click **Routes** in the row of buttons to see it. It is off at first.

| Color | Means |
| --- | --- |
| green | a main way. The arrows like these best. |
| blue | a side way |
| orange, with an arrow | a drop. You can jump down, but not climb back. Only old Lion's Arch has them. |
| pink | a lift or a gate joins the two ends |

White dots are the points where ways meet. Point at a line or a dot to read more,
like how long the way is.

Only cities, their story versions and two small story maps have routes. Other maps have no **Routes** button.

Good to know:

- Castlemist remembers which buttons were on. **Markers** is on at first.
- It works offline. Castlemist reads the markers from your .dat the first time you open
  a map. That takes about a second.
- **Special places** are what the game shows only after you unlock it, like the way into
  a raid.
- Some maps share their ground with others, like a story version. You then see the places
  of all of them.
- A gray button means the world map has no markers for this map.
- The markers are only in the view. They never get into an export.

## Follow me

Play Guild Wars 2 and see your character on the map at the same time.

1. Open the Map Window and press **Follow me**.
2. Enter a map with your character. A few seconds later a blue dot with **You** shows
   where you stand. The arrow on the ground shows where you look.

A row opens under the buttons. It says what is going on, and lets you pick what the view does:

- **Only show me**: the view stays where it is.
- **Move along**: the view goes where you go.
- **My camera**: you see the place as your camera in the game does, just as wide.

Good to know:

- Move the view yourself, and it stops going along. You still see your place. Click **Move along** to
  follow again. If you are near and in front of the view, it keeps its angle.
- If your character is on another map, the row says which. Click **Open** to go to that map.
- In a loading screen, or when the game is closed, the dot goes away until you are back.
- **Follow me** is off at first. Castlemist remembers it, and what you picked.
- The game itself gives your place to other programs (it is called MumbleLink). Castlemist only
  reads it. It does not touch the game in any other way, and nothing goes online.
- Castlemist never keeps or shows your character's name.
- Finding out which map you are on needs the file list (**File > Build Index DB**).
- Two games at once: Castlemist follows the one you play in. If you start the game with
  `-mumble <name>`, set `CASTLEMIST_MUMBLE_LINK` to the same name before you start Castlemist.

## Compare with my screenshot

Take a screenshot in the game and see the same spot here beside it:
[Compare with my screenshot](compare-screenshot.md).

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

**Find it on other maps** opens [Find a prop](find-a-prop.md): every map this prop
stands on. A place you fly to from there is marked here too, and **Next** and
**Previous** (N and P) go on through its places on this map.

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

Not on the map: other players, and things only the game's server knows about.

**See also:** [Maps and skies](../viewers/maps.md),
[Unity: maps and worlds](../../unity/worlds.md),
[Blender: maps](../../blender/import.md#maps),
[Command line: world-export](../../cli/maps.md).
