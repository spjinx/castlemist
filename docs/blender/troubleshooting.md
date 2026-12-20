# Blender troubleshooting

## "Blender not found" / I only got a `.glb`

Castlemist didn't find Blender.

- Install Blender 4.x in the default place. See [Install Blender](install.md).
- Or set **Blender executable** in **Tools > Set up castlemist... > Locations...**.
- Then make the `.fbx` from the `.glb` you have:
    - a model or character: run [castlemist_vrchat.py](scripts.md#castlemist_vrchatpy) on it;
    - a map: run [`gw2dat_cli world-fbx --dir <folder>`](../cli/maps.md#just-the-fbx-step).

## The map's `.fbx` step fails on some files

Long paths. Blender can fail on very deep folders.

- Export to a short folder, like `C:\cm\map`.
- Run the FBX step again. It skips files already done.

## A script stops with an error

When Blender fails on a model, Castlemist keeps its log beside the export, as
`<name> blender.log`. Read the last lines. Common causes:

| Message | Fix |
| --- | --- |
| a path that doesn't exist | check the paths you gave |
| the research sidecar doesn't match | export the `.glb` and `.research.json` again, together |
| out of memory | try a smaller map, or `--foliage colliders` |

## The model is huge or on its side

- In Blender, Castlemist files come in at the right size and way up.
- In Unity, see [Unity troubleshooting](../unity/troubleshooting.md#wrong-size-or-wrong-way-up).

## My own add-ons break it

Castlemist starts Blender with `--factory-startup`, which turns off your
add-ons for its runs. When you run a script yourself, add
`--factory-startup` too.

**See also:** [Help](../help/troubleshooting.md).
