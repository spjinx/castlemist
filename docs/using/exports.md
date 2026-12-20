# Exporting

Click a file, then click **Export...** at the top right of the preview. The
same commands are in the **File** menu.

## What you can export

| Command | Writes | Use it in |
| --- | --- | --- |
| **Export glTF (Model)...** | one `.glb` with its textures | Blender, most 3D tools |
| **Export glTF (Model, Baked UV Atlas)...** | the same, with all textures baked into one | simple game engines |
| **Export for VRChat (Model)...** | a folder: `.fbx`, `Textures`, `materials.json` | [Unity models](../unity/models.md) |
| **Export World (Map)...** | a map folder: cells, models, terrain, sky | [Unity worlds](../unity/worlds.md), [Blender maps](../blender/import.md#maps) |
| **Export Skybox (Map)...** | a map's sky as pictures | [Unity skybox](../unity/worlds.md#skybox) |
| **Export to Unity Project...** | straight into your Unity project | see below |
| **Export Compressed / Decompressed...** | the file's raw bytes | research |

Characters export from the [Character Ripper](tools/character-ripper.md).
NPCs export from the [NPC catalogue](tools/npc-catalogue.md).

!!! info "Blender makes the `.fbx` files"
    VRChat, world and avatar exports need [Blender](../blender/install.md).
    Without it you only get `.glb` files, which Unity can't open.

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
| `map_<id>_<name>/` | a map. Then run **Castlemist > Import World**. |

It never writes outside that folder, and never over a file you changed. A
second export of the same map gets a new name.

![The message after Export to Unity Project](../assets/screenshot-unity-export.png)

## Tips

- **Keep paths short.** Use a folder like `C:\cm`. Long paths can break Blender
  and Unity.
- **Map exports are big.** A large map can take 20 minutes and several GB.
- **Missing textures?** The export says which ones, and why. See
  [Unity troubleshooting](../unity/troubleshooting.md#missing-textures).
- **Closing Castlemist** during a map or sky export stops it, after asking.
  Export again later.

**See also:** [Command line: models](../cli/models.md),
[Command line: maps](../cli/maps.md).
