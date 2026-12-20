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

## The Inspect panel

On the right, the **Inspect** tab has the model's controls:

| Section | Does |
| --- | --- |
| **Lighting** | headlight on or off, and how bright |
| **Submeshes & LOD** | show one part, or one level of detail (LOD 0 is the closest; the last ones are the far stand-ins the game uses at a distance) |
| **Textures & Materials** | every texture the model uses. Click one to open it. |
| **Transform** | move, turn and scale the model |

The toolbar also has:

- **Dyes...**: try dye colours on the model.
- **Materials...**: edit its materials. See [Materials](materials.md#the-materials-window).
- **UV map...**: see how a part's texture wraps onto it.

Models with bones show their skeleton and can play their animations. See
[Animation](animation.md).

## Export it

Click **Export...**. See [Exporting](../exports.md).

**See also:** [Textures](textures.md), [Unity: models and props](../../unity/models.md),
[Blender: open exports](../../blender/import.md).
