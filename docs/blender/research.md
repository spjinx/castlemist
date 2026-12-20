# Research files

`castlemist_research.py` turns a character export into a `.blend` full of
GW2 data. It is for people studying how GW2 characters are built.

## Make one

1. Export with the research option:

    ```
    gw2dat_cli character-assemble --manifest me.json --dat <Gw2.dat> --out me.glb --research
    ```

    This writes `me.glb` and `me.research.json`.

2. Run the script (Blender 4.1 or newer):

    ```
    blender -b --factory-startup -P castlemist_research.py -- me.glb me.blend
    ```

**In Blender instead:** open the **Scripting** tab, open the script, set `GLB`
and `BLEND` at the top, and click **Run Script**.

## What you get

- Collections: **Rig**, **Body**, **Pieces**, **Weapons**, **Attachment Points**.
- Every bone keeps its GW2 name and data as custom properties.
- Every clip is an action, with its GW2 name, length and stance.
- The scene runs at 30 fps, like GW2.

The script checks that `me.research.json` belongs to this exact `me.glb`. If
not, it stops.

**See also:** [Open exports in Blender](import.md),
[Command line: characters](../cli/characters.md).
