# Materials

A **material** is what sits on a model. It names one [shader](shaders.md) and
fills in the textures and settings that shader asks for.

## The list

Click **Materials** in the tree. The list shows every material the game's models
wear. When two models wear the very same one, it is one row.

![The list of materials, and one material open](../../assets/v064/materials.webp)

- Those with a picture come first, the most worn ones on top. Click a column's title to sort.
- Search by the name of a model, or by the number of a model, shader or texture.
- A material has no name in the game. The list names it after a model that wears
  it. `+12` means 12 more models wear it.

No list? An older index does not have the materials yet. Click
**Update the index**. It takes a few minutes. Everything else works without it.

## One material

Click a row to open it.

| Part | Shows |
| --- | --- |
| **Shader** | the shader it uses. **Materials with this shader** lists the others. |
| **Picture** | the material on its model, or on a **Sphere**, **Box** or **Flat** |
| **Textures** | the texture in each slot. Click one to open it. |
| **Settings** | each value the material sets |
| **Models** | the models that wear it. Click one to open it. |

**Back** (Alt+Left) brings you back.

The line under the picture says how it was drawn:

- **Drawn with the game shader**: the game's own shader drew it.
- **Simple look: color texture only**: just the main texture, with plain light.
  **Model** always looks like this. Open the model in **Shader** mode to see it
  with the game shader.

## The Materials window

Click a model, then **Materials...** in its toolbar. You can change how its
materials look in **Shader** mode, using only the game's own shaders and
textures.

![The Materials window of a model](../../assets/v064/materials-window.webp)

| Part | Does |
| --- | --- |
| **Mesh Renderer** | one slot per material. Drag a material onto a slot. |
| **Shader** | pick another shader. **Open shader** shows its file. |
| **Textures** | click a slot, or drop a texture on it |
| **Properties** | the material's settings. Drag to change, double-click to type, right-click for more. |
| **Browser** | every material and texture seen so far. **Add model** and **Add texture** bring in more. |

- **Open material** shows the slot's material as the game has it.
- Your edits last for this session. **Save...** and **Load...** keep them as a file.
- **Revert** or **Reset all** undo them.
- Full, Plain and Wire modes are not changed.

**See also:** [Shaders](shaders.md), [Models](models.md).
