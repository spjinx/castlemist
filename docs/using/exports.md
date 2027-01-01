# Exporting

Click a file, then click **Export...** at the top right of the preview. The
same commands are in the **File** menu.

## What you can export

| Command | Writes | Use it in |
| --- | --- | --- |
| **Export glTF (Model)...** | one `.glb` with its textures | Blender, most 3D tools |
| **Export glTF (Model, Baked UV Atlas)...** | the same, with all textures baked into one | simple game engines |
| **Export for VRChat (Model)...** | a folder: `.fbx`, `Textures`, `materials.json` | [Unity models](../unity/models.md) |
| **Export for 3D Printing (.stl)...** | one closed `.stl` | your 3D printer's slicer. See [3D printing](tools/print.md). |
| **Export Simple OBJ (for RefOBJ)...** | one small `.obj` without textures | the addon RefOBJ, see [below](#a-simple-model-for-refobj) |
| **Export World (Map)...** | a map folder: cells, models, terrain, sky | [Unity worlds](../unity/worlds.md), [Blender maps](../blender/import.md#maps) |
| **Export Skybox (Map)...** | a map's sky as pictures | [Unity skybox](../unity/worlds.md#skybox) |
| **Export to Unity Project...** | straight into your Unity project | see below |
| **Export Picture as PNG...** | a texture as a `.png` | any picture program |
| **Export Compressed / Decompressed...** | the file's raw bytes. A decompressed DDS picture is a normal `.dds` file. If the file is damaged in the game's archive, you get a message and **Decompressed** saves nothing. | research |

The save window starts with the file's name, or its file ID when it has none.
When the file is saved, the line at the bottom says where it is.

While an export runs, a line at the bottom of the window shows the step, a bar
and the time. Click **Cancel** to stop a long one. You can keep working.

Characters export from the [Character Ripper](tools/character-ripper.md) and from
[Character Creation](tools/character-creation.md).
NPCs export from the [NPC catalogue](tools/npc-catalogue.md).
Armor sets export from [Armor sets](tools/armor-sets.md).

A baked export asks about light. Pick **None** when your game engine or Blender
will light the model: you get the plain colors, and glowing parts still glow.
Pick **As in Game 1:1** to keep the light and shine of that view in the picture.
The light falls as you have the model turned.

!!! info "Blender makes the `.fbx` files"
    VRChat, world and avatar exports need [Blender](../blender/install.md).
    Without it you only get `.glb` files, which Unity can't open.

A model with a human body also gets a `<name>.avatar.json` file beside it: its
bone map for Unity and Blender. See
[Models with a human body](../unity/models.md#models-with-a-human-body). If the
model is not a humanoid, the export says so in one line.

If the game's model has [blend shapes](viewers/models.md#blend-shapes), the model exports
keep them, set to 0. World and character exports leave them out.

Some models have [more than one look](viewers/models.md#variants). Other materials are exported as
you see them. Other parts change only the 3D print and the simple OBJ: the rest have all the parts.

Some models hold a **far copy**: a rough copy the game shows at a distance. It would lie on top
of the real model, so an export of one model, NPC, weapon or back item leaves it out and says so.
To keep it, tick **File > Keep Far Copies in Model Exports**. World exports still use it, for
things far away.

A map export holds the map as it looks on a [normal day](tools/map-window.md#what-is-on-the-map):
no festival, and each building once. If the map is open in the Map Window, you get
what you picked there. For all of it at once, tick
**File > Everything at Once in Map Exports**.

## Export to Unity Project

This writes the export straight into your Unity project, ready for the
[Castlemist package](../unity/setup.md).

1. Click **File > Choose Unity Project...** and pick your project folder (it
   holds `Assets` and `ProjectSettings`). You only do this once.
2. Click a model or map, then **File > Export to Unity Project...**.

Everything goes into `Assets/Castlemist_Exports`:

| Folder | Holds |
| --- | --- |
| `Models/<name>/` | a model |
| `NPCs/<name>/` | an NPC |
| `Avatars/<name>/` | a character |
| `map_<id>_<map name>_World/` | a map. Then run **Castlemist > Import World**. A piece has its place and size in the name too. |

It never writes outside that folder, and never over a file you changed. A
second export of the same map gets a new name.

![The message after Export to Unity Project](../assets/v060/unity-export.png)

## A simple model for RefOBJ

[RefOBJ](https://github.com/Girbilcannon/RefOBJ) is a free addon by Girbilcannon. It shows a model inside the game, so
you can build a homestead along it. It needs models with few faces.

1. Click a model, then **File > Export Simple OBJ (for RefOBJ)...**.
2. Pick **Very simple**, **Simple** or **More detail**, or type a number of faces. The window shows the result, its
   face count and its size. **Before** shows the model as the game has it, **Only lines** what
   RefOBJ draws.
3. Click **Save .obj…** and choose a folder.

RefOBJ looks in the game's folder, under `addons\ReferenceObjects`. Castlemist never puts a file there by itself. In
RefOBJ, click **Refresh OBJ List**, then **Load Selected OBJ**.

- The model has the size it has in the game.
- Only the parts you see are saved. Parts that are only light, like a glow, are left out.
- **Want a decoration?** Open your [homestead layout](tools/map-window.md#homestead-layouts), click the decoration, then
  export it from the main window.
- Use plain letters in the file name. RefOBJ may not open others.
- **Leaves or cloth look half empty?** Turn off **Backface culling** in RefOBJ.
- Trees and leaf beds need more faces to look right. Try 3,000.

We have not tried these files in the game yet. We checked them with the rules RefOBJ reads files by.

## Tips

- **Keep paths short.** Use a folder like `C:\cm`. Long paths can break Blender
  and Unity.
- **Map exports are big.** A large map can take 20 minutes and several GB. Need only a part? Use
  **[Export a piece](tools/map-window.md#export-a-piece)** in the Map Window.
- **Maps keep their sounds.** Torches, waterfalls and rain play where they
  stand. To leave them out, untick **File > Prop and Weather Sounds in Map
  Exports**, or untick **Prop and weather sounds** in Unity's Import World.
  This needs the index DB.
  In Unity, a map's background ambience (wind, birds) needs the VRChat SDK.
  Prop and weather sounds work without it.
- **Want real 3D stars in Unity?** Tick **File > 3D Stars in Map Exports
  (Unity)**. See [Unity: 3D stars](../unity/worlds.md#3d-stars).
- **Missing textures?** The export says which ones, and why. See
  [Unity troubleshooting](../unity/troubleshooting.md#missing-textures).
- **Closing Castlemist** during a map or sky export stops it, after asking.
  Export again later.

**See also:** [Command line: models](../cli/models.md),
[Command line: maps](../cli/maps.md).
