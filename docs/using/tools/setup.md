# Set up Castlemist

**Tools > Set up castlemist (game folder, template, index)...**

The setup window gets Castlemist ready for your game. It opens by itself
while nothing is set up. Tick **Don't open this at startup** to stop that.

## The steps

| Step | Makes |
| --- | --- |
| Open `Gw2.dat` | opens your archive |
| Struct template | `gw2_packfile.json`, from your `Gw2-64.exe` |
| Index | `gw2_index.db` |
| Content map and game names | the Name column |

Each step has its own button and shows **Done**, **Missing**, **Stale**,
**Running...** or **Failed**.

![The setup window. Steps 1 to 3 are done; game names are Optional.](../../assets/screenshot-setup-names.png)

- **Do everything** runs the steps that are still needed, in order.
- **Stop** cancels what **Do everything** started.
- Game names show a grey **Optional** when only they are missing.
- If the struct template can't be made, the window says why. Make it with
  Ghidra ([struct-template.md](https://github.com/spjinx/castlemist/blob/master/docs/struct-template.md))
  and click **Load JSON...**.
- If your game folder has `bink2w64.dll`, **Use for videos** turns on
  [cinematics](../viewers/cinematics.md).

## Locations

Click **Locations...** to choose your own paths. Every row is optional.
**Reset** goes back to automatic.

| Row | What it is |
| --- | --- |
| **Blender executable** | the `blender.exe` to use. See [Install Blender](../../blender/install.md). |
| **Blender scripts folder** | where the Castlemist [Blender scripts](../../blender/scripts.md) are |
| **Struct template JSON** | where the template is saved and loaded |
| **Index database** | where the index is saved and loaded |
| **Bink video DLL** | `bink2w64.dll`, for videos |
| **Unity project** | where [Export to Unity Project](../exports.md#export-to-unity-project) writes |

Paths are saved for your Windows account.

**See also:** [First run](../../get-started/first-run.md),
[Data status](data-status.md).
