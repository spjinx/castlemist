# Models

![A model in Castlemist](../../assets/v060/model.png)

## Look around

- **Drag** to orbit.
- **Wheel** to zoom.
- **Double-click** to reset the camera.

## Draw modes

| Mode | Shows |
| --- | --- |
| **Full** | textures and dyes |
| **Shader** | the game's own material shaders |
| **Plain** | simple shading, no textures |
| **Wire** | the wireframe |
| **Game 1:1** | the model drawn the game's way. If the button is grey, the note beside it says why. |

In Full, glass and water are see-through. In Game 1:1, water that flows and glows that pulse
keep moving by themselves.

## The Inspect panel

On the right, the **Inspect** tab has the model's controls:

| Section | Does |
| --- | --- |
| **Lighting** | headlight on or off, and how bright |
| **Blend shapes** | the model's [blend shapes](#blend-shapes), with a slider for each. Only a few models have them. |
| **Rig** | which light shines on the model. **Light turn** and **Light height** move the game's light in **Game 1:1** and **Shader**. **Reset light** puts it back. |
| **Skeleton** | the bones and attach points, and which other files use the same skeleton |
| **Similar models** | [models like this one](#similar-models), with a small picture of each |
| **Submeshes & LOD** | show or hide [parts](#the-parts), or pick one level of detail (LOD 0 is the closest; the last ones are the far stand-ins the game uses at a distance) |
| **Textures & Materials** | every texture the model uses. Click one to open it. |
| **Transform** | move, turn and scale the model |
| **Debug view** | colour each submesh, material or UV island in its own colour, or show its normals, with a list of what each colour is. **Alpha cutoff** is here too. |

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

Some clips show and hide parts as they play, like a door that breaks. The boxes follow the
clip. A part you ticked or unticked yourself says **your choice**, and the clip leaves it alone.

This changes only what you see here. Exports stay the same.

**Try it:** base id 123745 (a door), clip *Unlurk*. Base id 159455 (a tower), clip *Demolish*.

### Blend shapes

A blend shape moves part of a model: it opens a mouth, or makes a nose longer. About 400 of the
game's models have them. Most are faces, ears and horns. Some are doors, gliders and things
that break.

Each shape has a name, how many points it moves, and a slider. Drag the slider to try it.
**Reset shapes** puts them all back. Game 1:1 cannot show them.

The names come from the game and can be cut short. None of them are visemes (mouth shapes for
speech). The game has none.

Exports keep the shapes, set to 0. Blender calls them shape keys. Unity calls them blend shapes.

**Try it:** file id 24471 (a worm), shape *mouthopen*. File id 2977646 (a boat), shape *sailup*.

### The skeleton

Click **Show skeleton** to draw it over the model.

- Green: **bones**. They move the model.
- Orange: **attach points**. Things like weapons and hats go there.
- Grey: **helper nodes**. They are hidden until you click **Show helpers**.

Many models use the same skeleton. The list says **Shares its skeleton with...** and how many.
Click a line to open that file. The list comes from the index, so you need one.

**Try it:** base id 144557 (a skeleton that 37 files use), 730655 (a skeleton with helpers).

### Similar models

Want the same sword in other colours, or an older version of a statue? Open **Similar models**
in the **Inspect** tab. Or right-click a model in the file list and choose **Similar models**.

The closest ones come first. Each line has a small picture and says what it is:

| It says | It means |
| --- | --- |
| **Same model, same textures** | a copy |
| **Same mesh, other textures** | the same shape with other colours |
| **Same mesh** | the same shape. The index does not know the textures of one of them. |
| **Shares 2 of 5 meshes** | two of its five meshes are in this model too |
| **Nearly the same shape, older file** or **newer file** | It may be an older or newer version, or just another variant. Older and newer come from the file IDs. |
| **Looks much alike** | about the same size and shape |
| **Same skeleton** | only the skeleton is the same |

Click a line to open that model. **Show more** lists more of them.

In the file list, the Menu key or Shift+F10 opens the same menu as a right-click.

The last kinds are guesses. Two gloves can look alike only because the hand inside is the same.

The list comes from the index. If it says your index is from an older version, choose
**File > Build Index DB from .dat...** to update it.

**Try it:** base id 36479 (an imp in three colours), 84471 (a model that shares meshes with others).

### Colour by

**Colour by** helps find seams: where one part, material or UV island ends and
the next begins. A mirrored half of a texture is an island of its own. It works
in every draw mode except Game 1:1, and stays on until you set it back to
**Colour: shading**.

The list under it names what each colour is. With **Side by side** on, it
covers every copy in the row and says which levels each colour appears in. If
the colours cannot be shown, the model keeps its shading and the list says so.

**Normal map** in the same list shows the normal map on the model. **World
normals** shows which way each spot faces.

**Alpha cutoff** moves the point where see-through parts are cut away. It works
in the **Shader** view and changes only what you see, not exports. **Reset**
goes back to the material's own value.

The colours are drawn on the model as it is posed. Cloth is shown at rest, also
while it moves in the shaded view.

The toolbar also has:

- **Effects**: show or hide sparks, smoke and glow. Works in every draw mode.
  Haze particles are not drawn.
  While a clip plays, each effect stays on its bone.
- **Cloth**: let the cloth hang and move. Turn it off and it is back at rest.
- **Dyes...**: try dye colours on the model.
- **Materials...**: edit its materials. See [Materials](materials.md#the-materials-window).
- **UV map...**: see how a part's texture wraps onto it.

### Play a clip

The strip under the model plays its clips:

- Pick a clip, then click **Play**. Drag the bar to any moment.
- **1×** sets the speed. It slows down or speeds up the clip and its effects.
- The speaker plays the clip's **sounds**, for models that have them. It is off until you
  click it. The slider beside it sets how loud.

The sounds are close to the game, but not the same. Sounds the game picks by its own code,
like footsteps on different ground, do not play.

**Try it:** base id 123745 (a door), clip *Open*.

Models with bones can play their animations. The **Clips** tab lists them. See
[Animation](animation.md).

## Model collision

A model's collision file (`hvkC`, under **Maps**) is the shape the game uses to
stop you walking through it. Click one. It opens like a model: drag and zoom.

- Each part has its own colour.
- Red lines are blockers: places you cannot pass.
- See-through grey is the model itself.

| Control | Does |
| --- | --- |
| The list on the left | picks a state, like `open` or `close`. Only the parts solid in that state show. |
| **Blockers** | shows or hides the red lines |
| **Model** | shows or hides the grey model |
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
