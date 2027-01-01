# Shaders

A **shader** draws things: it says how a surface takes light, moves or glows. It
also says which textures and settings it needs.

A [material](materials.md) names one shader and fills those in. Many materials
can share one shader.

In the tree, **Shaders** holds the game's shader files (AMAT). Click one to see
it. Shaders that are not in a file are under **In the game program**. See
[Shaders in the program](../tools/program-shaders.md).

![A shader file: its texture slots, its programs and who uses it](../../assets/v064/shader.webp)

| Part | Shows |
| --- | --- |
| **Overview** | the main facts, the texture slots, and who uses this shader |
| **Techniques and effects** | which program the game picks, and when |
| **Programs** | each program's inputs, textures and settings, and its code |

## Who uses it

- **Show the materials** lists every material with this shader.
- **Used by** lists the models. Click a number to open the model, or
  **Preview** to see just the parts that use this shader.

Castlemist needs an index to know this. If it says so, choose
**File > Update the Index**.

## The picture

A shader has no textures of its own. So the picture borrows them from a
material. The line under the picture says which one. Click it to open that
material.

If no model uses the shader, you see a picture only when it needs no textures.

## Good to know

- Click a program's row to read its code as text.
- Values marked **UNPROVEN** are Castlemist's best reading. The game data does
  not settle them.

**See also:** [Materials](materials.md),
[Command line: shaders](../../cli/models.md#shaders).
