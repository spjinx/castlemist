# Materials

Two things share this page: the viewer for **material files** (AMAT), and the
**Materials window** for a model.

## Material files (AMAT)

Click a file under **Materials** in the tree. The viewer has three parts:

| Part | Shows |
| --- | --- |
| **Overview** | the material's main facts, texture slots and models that use it |
| **Techniques and effects** | which shaders the game picks, and when |
| **Shaders** | each shader's inputs, textures and settings, and its code |

![A material file: its texture slots and the shaders each effect uses](../../assets/v060/materials.png)

**Used by** lists each model once. Click a model number to open the full model,
or **Preview** to see just the parts that use this material.

Pick what the preview shows:

| Choice | Shows |
| --- | --- |
| **Model** | the model's parts that use the material |
| **Sphere**, **Box**, **Flat** | the material on a plain shape |

Castlemist keeps your choice until you close it. The line under the picture says
how it was drawn:

- **Drawn with the game shader**: the game's own shader drew it.
- **Simple look: color texture only**: just the main texture, with plain light.
  **Model** always looks like this. Open the model in **Shader** mode to see it
  with the game shader.

The textures come from the model, so the picture can change when you pick
another one. If no model uses the material, you see a picture only when the
material needs no textures.

If the list asks for an index, choose **Build index** with the struct template
loaded. The list checks each model's default set of materials.

Pick a shader and click **Open shader** to read its disassembly (the shader
code, made readable).

Values marked **UNPROVEN** are Castlemist's best reading. The game data
doesn't settle them.

## The Materials window

Click a model, then **Materials...** in its toolbar. You can change how its
materials look in **Shader** mode, using only the game's own shaders and
textures.

| Part | Does |
| --- | --- |
| **Mesh Renderer** | one slot per material. Drag a material onto a slot. |
| **Shader** | pick the shader |
| **Textures** | click a slot, or drop a texture on it |
| **Properties** | the shader's numbers. Drag to change, double-click to type, right-click for more. |
| **Browser** | every material and texture seen so far. **Add model** and **Add texture** bring in more. |

- Your edits last for this session. **Save...** and **Load...** keep them as a file.
- **Revert** or **Reset all** undo them.
- Full, Plain and Wire modes are not changed.

**See also:** [Models](models.md), [Command line: amat](../../cli/models.md#materials).
