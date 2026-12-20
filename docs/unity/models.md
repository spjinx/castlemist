# Models and props

Bring one model, like a chest or a weapon, into Unity. No step here needs
VRChat.

Before you start, [set up your project](setup.md).

## 1. Export the model

1. In Castlemist, find the model and click it in the list.

    ![A model selected in Castlemist](img/castlemist-model-selected.png)

2. Click **Export...** at the top right, then **Export for VRChat (Model)...**.
   The same command is in the **File** menu.
3. Type a name. It becomes the folder name.

Castlemist writes a folder with the `.fbx`, a `Textures` folder and
`materials.json`. It needs [Blender](../blender/install.md) for the `.fbx`.
Without Blender you only get a `.glb`, which Unity can't open.

Or use **File > Export to Unity Project...** to skip step 2's copying. See
[Exporting](../using/exports.md#export-to-unity-project).

## 2. Bring it into Unity

1. Copy the whole folder into your project's `Assets`. You can leave out the
   `.blend` and `.glb` files.
2. Click the `.fbx`. Then click **Set Up Selected Model** in
   **Castlemist > Start Here** (step 2, Import). It sets the size, the
   texture types and the GW2 materials.
3. Drag the `.fbx` into your scene.

Run it again later, and it asks first. **Keep** leaves your changes and adds
only what is missing. **Replace** builds the materials again.

## 3. Check the materials

Each part now has a GW2 material (`Castlemist/GW2`) with its textures. Some
GW2 effects, like dyes and scrolling, can still look a bit different.

Textures missing? See [Troubleshooting](troubleshooting.md#missing-textures).

**See also:** [Models viewer](../using/viewers/models.md),
[Blender: models](../blender/import.md#models),
[Command line: models](../cli/models.md).
