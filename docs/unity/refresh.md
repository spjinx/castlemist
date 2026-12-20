# Refresh a world

**Castlemist > Refresh Open World Scene In Place** rebuilds an imported map
from its export folder. Use it after you export the same map again into the
same folder. It doesn't make a new scene.

!!! warning "It can undo your work"
    A refresh can delete and rebuild parts of the scene, and anything you
    changed there. Save a copy of the scene first.

## What it can replace

| Part | What happens |
| --- | --- |
| **Cells** (`Cell_<id>`) | a cell that moved or is gone is rebuilt, with everything under it |
| **Foliage and colliders** in each cell | rebuilt |
| **Terrain holes** | set to the export's. Holes you painted are lost. |
| **Generated materials, prefabs, clips** | rebuilt in the same files. Your edits to them are lost. |
| **Map-wide objects** (water, lights, day/night, clouds, waypoints) | rebuilt |

## The question it asks

Before it changes anything, it works out a plan. The plan is listed in the
Console, then a window asks:

| Choice | Does |
| --- | --- |
| **Apply everything** | runs every step |
| **Refresh but keep cells and holes** | refreshes the generated files and a few map-wide objects. Leaves the cells and terrain holes alone. |
| **Cancel** (or Esc) | changes nothing |

Apply and Keep add the plan to the import report,
`CastlemistReports/<map>/latest.md`.

## How it tells your edits apart

After an applied refresh, Castlemist keeps a record of where each cell was.
Next time, the window can say "moved by hand" or "moved in the export". The
record is editor-only and never goes into a VRChat upload.

The record is lost if you delete the `Castlemist` folder and copy it in
again. Copy the new folder **over** the old one instead.

## Terrain holes only

**Castlemist > Terrain Holes (in place)** asks the same way before it writes
over terrain holes (**Overwrite holes** or **Cancel**).

## Good to know

- Don't change the project (another editor, a version-control update) while
  a refresh runs.
- In batch mode there is no window: the refresh keeps cells and holes.

**See also:** [Maps and worlds](worlds.md).
