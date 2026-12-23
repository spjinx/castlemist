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

Some models have hundreds of animations. Then Castlemist asks if you want them
all. **Yes** can take a long time and a lot of disk space. **No** exports only
the basic ones: idle, walk, run and the like. With more than 150 animations you
get no `.blend`, because it would be too big.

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

### Models with a human body

A person, an asura or a charr gets one more file: `<name>.avatar.json`, its
bone map. Keep it next to the `.fbx`.

The model comes in as **Generic**. It plays its GW2 animations just as in the
game. The Console says that it has a human body.

Want to use other Humanoid animations on it, or its animations on other
models? Then make it a **Humanoid**:

1. Click the `.fbx`. You can pick more than one, or a folder.
2. Click **Castlemist > Make Humanoid (selected models)**. Or right-click the
   `.fbx`, then **Castlemist > Make Humanoid**.

Tail, ears, cloth and hair still move. A few things get lost:

- Some bones in the middle, like the pelvis, can't move on their own in a
  Humanoid. Cloth and tail may sit a little off. The Console names the bones.
- Fingers bend in a simpler way.

To undo it, click **Set Back to Generic** in the same menu. The model then
plays as before.

Exported the model again with other animations? Click **Make Humanoid** again to
get the new ones.

Other models, like a dolyak, can't be a Humanoid. The export then says "Not a
humanoid" and why.

## 3. Check the materials

Each part now has a GW2 material (`Castlemist/GW2`) with its textures. Some
GW2 effects, like dyes and scrolling, can still look a bit different.

Textures missing? See [Troubleshooting](troubleshooting.md#missing-textures).

**See also:** [Models viewer](../using/viewers/models.md),
[Blender: models](../blender/import.md#models),
[Command line: models](../cli/models.md).
