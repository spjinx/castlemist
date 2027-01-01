# Models

![A model in Castlemist](../../assets/v064/model.webp)

## Look around

- **Drag** to orbit.
- **Wheel** to zoom.
- **Double-click** to reset the camera.
- Flames, glows and hanging moss turn to you as they do in the game. They are flat cards.
- Click **Look at camera** and the model turns its head, body and eyes to you, as far as it can in
  the game. In attack clips the whole back turns, to aim. The button is gray for models that can't.
- Click **Portrait** to see the face as in the game's own portraits. Click again for the other
  side. **Reset view** goes back. You only see the button for models with a head.
- Click **Ground** to tilt the ground under the model. The feet stay on it as in the game: the
  knees bend, the hips sink and the soles lie flat. A line of sliders opens:
    - **Slope**: how steep it is.
    - **Turn**: which way it goes up. 0 is ahead of the model, 90 is to its left.
    - **Step**: a step under the left foot, in inches.

    The grid shows the slope. Game 1:1 has no grid, but the feet move there too. The button is gray
    for models whose feet the game leaves alone, such as wolves. Clips that swim, jump or fall keep
    their own pose, as in the game.

## Draw modes

| Mode | Shows |
| --- | --- |
| **Full** | textures and dyes |
| **Shader** | the game's own shaders |
| **Plain** | simple shading, no textures |
| **Wire** | the wireframe |
| **Game 1:1** | the model drawn the game's way. If the button is gray, the note beside it says why. |

In Full, glass and water are see-through. In Game 1:1, water that flows and glows that pulse
keep moving by themselves.

## Take a picture

Click **Photo** above the model. Pick a clip, stop it where you like, turn the model, choose a
background and a light, and save a PNG. See [Photo mode](../tools/photo-mode.md).

![Photo mode with a model](../../assets/v064/model-photo.webp)

The parts you hid stay hidden. Nothing you set there changes the viewer. In **Game 1:1** the
picture is drawn with the **Shader** materials instead.

Smoke and fire fade out softly where they touch the model, as in the game. Glass does too in
Game 1:1 and Shader.

## Pose it yourself

Click **Pose** above a character or a creature to bend its arms, legs, head and tail by hand. See
[Pose the model](../tools/pose.md).

## The Inspect panel

On the right, the **Inspect** tab has the model's controls:

| Section | Does |
| --- | --- |
| **Lighting** | headlight on or off, and how bright |
| **Variants** | the [looks](#variants) one model has, like a red, a green and a blue one. Most models have only one, and then this is not here. |
| **Rider** | [who sits](#riders) on a mount or a chair |
| **Blend shapes** | the model's [blend shapes](#blend-shapes), with a slider for each. Only a few models have them. |
| **Rig** | which light shines on the model. **Light turn** and **Light height** move the game's light in **Game 1:1** and **Shader**. **Reset light** puts it back. |
| **Skeleton** | the bones and attach points, and which other files use the same skeleton |
| **Similar models** | [models like this one](#similar-models), with a small picture of each |
| **Submeshes & LOD** | show or hide [parts](#the-parts), or pick one level of detail (LOD 0 is the closest; the last ones are the far stand-ins the game uses at a distance) |
| **Textures & Materials** | every texture the model uses. Click one to open it. |
| **Transform** | move, turn and scale the model |
| **Debug view** | color each submesh, material or UV island in its own color, or show its normals, with a list of what each color is. **Alpha cutoff** is here too. |

**Submeshes & LOD** also counts what you see now: vertices, faces and UV sets. Game files
store only triangles, so each face is a triangle. **Camera** is how far the camera is from the
middle of the model, in metres and in game units. One game unit is one inch. Game 1:1 has its
own camera, so the numbers are hidden there.

### The parts

Under the counts is a list of the model's **parts**, each with a box.

- Untick a part to hide it. Tick it to show it again.
- **Hide all** hides every part, so you can tick just the ones you want.
- **Reset parts** undoes your choices.
- A part named **cloth** is a cape, a flag or hanging hair. It is shown at rest.
- A part marked **far copy** is a rough copy the game uses at a distance. It is off at first,
  because it lies on top of the real parts. Tick it to see it. Far copies are at the end of the
  list. About 6,600 models have one, such as base id 164550.

Some clips show and hide parts as they play, like a door that breaks. The boxes follow the
clip. A part you ticked or unticked yourself says **your choice**, and the clip leaves it alone.

This changes only what you see here. Exports stay the same: they have every part but the
[far copies](../exports.md#what-you-can-export).

**Try it:** base id 123745 (a door), clip *Unlurk*. Base id 159455 (a tower), clip *Demolish*.

### Variants

Some models have more than one look in one file: a pistol in three colors, a guard with a hood, a
house in the snow. For these, **Inspect** starts with a list called **Variants**.

- Click a look to see it. It shows in every draw mode, and in photo mode.
- Click **As it is** to go back. Clicking the look that is on goes back too.
- The small gray word is the name in the game's file.
- With both **Parts** and **Materials** in the list, you can pick one of each.
- Snow and some colors show only in **Shader** and **Game 1:1**.
- The list of parts further down leaves out parts that this look has no material for.

A look of **parts** is a clip of the model that shows some parts and hides others. A look of
**materials** gives the model other textures, and sometimes other parts too.

*Damaged* or *Open* are looks as well. A chest or a door has those in its list of
[States](#states-of-a-gadget), so they are not here a second time.

What an export does with a look:

- A look of materials is exported as you see it.
- A look of parts changes only the 3D print and the simple OBJ. The other exports have all the
  parts, and the clips that show and hide them.

**Try it:** file id 1964084 (a pistol), 2591905 (one dragon at a time), 1023893 (four people).

### Riders

Open a mount or a chair and the panel has a **Rider** part. Pick a race, or **My character**, and
they sit down.

- They play along with the mount's clip. If they have no such clip, they hold still and a short
  line says so.
- On a chair they sit the way the game has it.
- The skiff has five seats and the siege turtle two. **Seats** fills them all, or only the driver's.
  Everyone on board is the same person.
- **My character** is the one open in [Character Creation](../tools/character-creation.md), without
  weapons. You changed it? Pick **My character** again.

The rider works in every draw mode and in photo mode. Exports are still the mount alone.

### Blend shapes

A blend shape moves part of a model: it opens a mouth, or makes a nose longer. About 400 of the
game's models have them. Most are faces, ears and horns. Some are doors, gliders and things
that break.

Some animations move the shapes too: a sail fills with wind, a door breaks. You see that in every
display mode, and the sliders move along.

Each shape has a name, how many points it moves, and a slider. Drag the slider to try it. A shape
you set yourself stays put, whatever the animation does. **Reset shapes** gives them all back.

The names come from the game and can be cut short. None of them are visemes (mouth shapes for
speech). The game has none.

Exports keep the shapes, set to 0. Blender calls them shape keys. Unity calls them blend shapes.

**Try it:** file id 24471 (a worm), shape *mouthopen*. File id 2977646 (a boat), shape *sailup*: play its
clips and watch the sail.

### The skeleton

Click **Show skeleton** to draw it over the model.

- Green: **bones**. They move the model.
- Orange: **attach points**. Things like weapons and hats go there.
- Gray: **helper nodes**. They are hidden until you click **Show helpers**.

Many models use the same skeleton. The list says **Shares its skeleton with...** and how many.
Click a line to open that file. The list comes from the index, so you need one.

**Try it:** base id 144557 (a skeleton that 37 files use), 730655 (a skeleton with helpers).

### Similar models

Want the same sword in other colors, or an older version of a statue? Open **Similar models**
in the **Inspect** tab. Or right-click a model in the file list and choose **Similar models**.

The closest ones come first. Each line has a small picture and says what it is:

| It says | It means |
| --- | --- |
| **Same model, same textures** | a copy |
| **Same mesh, other textures** | the same shape with other colors |
| **Same mesh** | the same shape. The index does not know the textures of one of them. |
| **Shares 2 of 5 meshes** | two of its five meshes are in this model too |
| **Nearly the same shape, older file** or **newer file** | It may be an older or newer version, or just another variant. Older and newer come from the file IDs. |
| **Looks much alike** | about the same size and shape |
| **Same skeleton** | only the skeleton is the same |

Click a line to open that model. **Show more** lists more of them.

In the file list, the Menu key or Shift+F10 opens the same menu as a right-click.

The last kinds are guesses. Two gloves can look alike only because the hand inside is the same.

The list comes from the index. If it says your index is from an older version, click
**Update the index**.

**Try it:** base id 36479 (an imp in three colors), 84471 (a model that shares meshes with others).

### On these maps

Where does this model stand in the game? Open **On these maps** in the **Inspect** tab.
It lists the maps with how often the model is there, the most first. **Show all** lists
the rest. Click a map to see the places in [Find a prop](../tools/find-a-prop.md), and
fly there.

If it stands on no map, it says so, and what else uses it when it knows.

### Color by

**Color by** helps find seams: where one part, material or UV island ends and
the next begins. A mirrored half of a texture is an island of its own. It works
in every draw mode except Game 1:1, and stays on until you set it back to
**Color: shading**.

The list under it names what each color is. With **Side by side** on, it
covers every copy in the row and says which levels each color appears in. If
the colors cannot be shown, the model keeps its shading and the list says so.

**Normal map** in the same list shows the normal map on the model. **World
normals** shows which way each spot faces.

**Alpha cutoff** moves the point where see-through parts are cut away. It works
in the **Shader** view and changes only what you see, not exports. **Reset**
goes back to the material's own value.

The colors are drawn on the model as it is posed. Cloth is shown at rest, also
while it moves in the shaded view.

The toolbar also has:

- **Effects**: show or hide sparks, smoke and glow. Works in every draw mode.
  Haze particles are not drawn.
  While a clip plays, each effect stays on its bone. Some effects show only while the model moves,
  others only while it stands still, as in the game. Play a clip to see them.
- **Cloth**: let the cloth hang and move. Turn it off and it is back at rest.
- **Swinging parts**: ears, tails, capes, coat flaps and small toys on a back swing as in the game.
  It is on at first, and your choice is kept. Off, they stay as the model was made. Turning the view
  does not swing them. Moving the model does. On a frame you pick by hand they hang still. It is gray when a model has no such parts.
- **Wind**: a tree, bush or grass sways in a light wind, as on the game's maps. Smoke, dust and
  leaves drift with it, and some get thicker. You see the switch only when the model has one of these.
  It is on at first, and your choice is kept. It works in **Full**, **Shader** and **Game 1:1**.
  Pausing a clip stops the wind too. Saved pictures and exports show the plant standing still.
- **Dyes...**: try dye colors on the model.
- **Materials...**: edit its materials. See [Materials](materials.md#the-materials-window).
- **UV map...**: see how a part's texture wraps onto it.

### Play a clip

The strip under the model plays its clips:

- Pick a clip, then click **Play**. Drag the bar to any moment.
- **1×** sets the speed. It slows down or speeds up the clip and its effects.
- The speaker plays the clip's **sounds**, for models that have them. It is off until you
  click it. The slider beside it sets how loud.

With the sounds on you can also pick the **Ground**: dirt, snow, stone, water and more. The
steps change with it.

The characters you can play have sounds too. A charr has paws. Faster steps are louder.

Some weapon skins have their own sounds. Click **Draw** or **Put away** to hear them. They also
play with the skin's own clips.

A few creatures have no footsteps in the game files. Turn on **Footsteps for silent creatures** to
hear some anyway. They are not from the game files, so this is off at first. You see the switch only
for creatures that need it.

Some dressed people are models of their own that name no sounds. If they have the body of a
human, norn or sylvari, you hear the sounds of that body. This is our choice.

Homestead and guild hall decorations have sounds too. A fire crackles even when no clip plays.
A lamp hums only while its **On** clip plays.

The homestead's doors show the dyes they have in the game. **Dyes...** changes them.

The sounds are close to the game, but not the same.

**Try it:** file id 2596928 (Aurene's Fang), then the speaker and **Draw**. File id 3628514 (a human), then **Portrait**. Base id 123745 (a door), clip *Open*. File id 830707 (a plant hound), then **Look at camera**.

Models with bones can play their animations. The **Clips** tab lists them. See
[Animation](animation.md).

### States of a gadget

A gadget is a thing you can use or break: a chest, a door, a torch, a catapult. For these, the
**Clips** tab has a list called **States**, like *Closed*, *Open* and *Looted*. Click one to see it.
The small gray word is the name in the game's file.

The files do not say if a state plays once or loops. Castlemist picks what fits.

**Try it:** file id 60010 (a treasure chest), then **Clips** and *Open*. Search `gadget` to find more.

A capture point also shows its **Capture ring** on the ground. Pick a team, then drag **Captured** to
see how the team's color goes round the ring. In the game the server sets both. The size of the ring
is not in the files, so ours is a guess. **Game 1:1** does not show the ring.

**Try it:** file id 592648.

## Model collision

A model's collision file (`hvkC`, under **Maps**) is the shape the game uses to
stop you walking through it. Click one. It opens like a model: drag and zoom.

- Each part has its own color.
- Red lines are blockers: places you cannot pass.
- See-through gray is the model itself.

| Control | Does |
| --- | --- |
| The list on the left | picks a state, like `open` or `close`. Only the parts solid in that state show. |
| **Blockers** | shows or hides the red lines |
| **Model** | shows or hides the gray model |
| **Wireframe** | draws lines instead of filled shapes |
| **Open model** | goes to the model's own entry |
| **Reset view** | puts the camera back |

The model is shown standing still. A state made for a moving pose can sit beside
it. If the bar says no model was found, the game's list does not name one.

**Export...** saves the shapes you see as a `.glb`.

## Export it

Click **Export...**. See [Exporting](../exports.md).

**See also:** [Textures](textures.md), [Unity: models and props](../../unity/models.md),
[Blender: open exports](../../blender/import.md).
