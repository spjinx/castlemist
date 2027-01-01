# Open exports in Blender

## Models

Export with **Export glTF (Model)...** (see [Exporting](../using/exports.md)).
Then, in Blender:

1. **File > Import > glTF 2.0 (.glb/.gltf)**.
2. Pick the `.glb`.

The textures are inside the `.glb`. The model stands upright and looks at you in the
front view, like a character export. Writing on it reads the right
way round. (Up to version 0.6.2 it hung upside down and was a mirror image.)

A VRChat export also has a `.blend` beside the `.fbx`. Open it to edit the
model as Castlemist built it.

Do not open the `.fbx` in Blender. It is made for Unity, so the model can look
white or see-through there. Use the `.glb` or the `.blend`.

A model with a human body has a `<name>.avatar.json` file beside it. Its
`humanoid` list says which bone is the hips, the left hand and so on. In the
`.blend`, the same list is on the armature, in the custom property
`castlemist_humanoid`.

## Characters

Export from the [Character Ripper](../using/tools/character-ripper.md):

| Export | Open with |
| --- | --- |
| **Export character...** (`.glb`) | **File > Import > glTF 2.0** |
| **Export pieces...** (one `.glb` each) | **File > Import > glTF 2.0**, one at a time |
| **Export for VRChat...** | open the `.blend` beside the `.fbx` |

The character comes in upright, on one skeleton, with its animations as
actions.

To fit GW2 armor onto your own avatar instead, see
[Fit GW2 gear to your avatar](avatar-fit.md).

## Maps

A world export (**Export World (Map)...**) is a folder with a
`manifest.json`. `castlemist_world.py` builds it into a Blender scene.

Open PowerShell and run:

```
& "C:\Program Files\Blender Foundation\Blender 4.5\blender.exe" -b --factory-startup -P tools\blender\castlemist_world.py -- --import C:\cm\mymap --save C:\cm\mymap.blend
```

Change the Blender path, the export folder and the `.blend` name to yours.
Then open the `.blend`.

Options after `--import <folder>`:

| Option | Does |
| --- | --- |
| `--save <file.blend>` | save the scene |
| `--no-colliders` | leave out the collision meshes |
| `--foliage <mode>` | which foliage to add: `off`, `colliders`, `trees` or `all` (the default) |
| `--foliage-density 0..1` | thin out the foliage |
| `--scale <number>` | scale the scene (default `1.0`) |
| `--no-dark-decal` | draw dark decals as normal materials |

Props use the textures the map gives them. The same rock can look different in
each place.

The scene has a **Models** collection (hidden), and one collection per cell
with its terrain, water, props and foliage. The sky becomes the world
background.

!!! tip "Big maps"
    A large map can take a long time and a lot of memory. Try a small map
    first.

**See also:** [Scripts Castlemist runs](scripts.md),
[Unity: maps and worlds](../unity/worlds.md),
[Map Window](../using/tools/map-window.md),
[Command line: maps](../cli/maps.md).
