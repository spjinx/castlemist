# Scripts Castlemist runs

Two scripts in `tools\blender` run by themselves during exports. You only
run them by hand if an export had no Blender, or you want to redo a step.

| Script | Castlemist runs it for | Does |
| --- | --- | --- |
| `castlemist_vrchat.py` | **Export for VRChat**, Character Ripper | turns a `.glb` into an `.fbx` for Unity, and saves a `.blend` |
| `castlemist_world.py` | **Export World (Map)** | turns every `.glb` in a map folder into an `.fbx`. Can also [build the map in Blender](import.md#maps). |

The other scripts are for special jobs:

- [Fit GW2 gear to your avatar](avatar-fit.md): `castlemist_bodyfit.py`,
  `castlemist_bodyprofile.py`, `castlemist_weaponfit.py`.
- [Research files](research.md): `castlemist_research.py`.

## castlemist_vrchat.py

Turns a Castlemist VRChat `.glb` into the `.fbx` Unity takes.

```
blender -b --factory-startup -P castlemist_vrchat.py -- <in.glb> <out.fbx> --mode model
```

| Option | Does |
| --- | --- |
| `--mode character` | the default. Joins each piece into one object (Body, Hair, each armor piece), so you can toggle them. Keeps face shapes. |
| `--mode model` | joins nothing. For props. |
| `--no-blend` | don't save the `.blend` |

Every animation becomes its own clip in Unity.

**In Blender instead:** open the **Scripting** tab, open the script, set `GLB`,
`FBX` and `MODE` at the top, and click **Run Script**.

## castlemist_world.py

```
blender -b --factory-startup -P castlemist_world.py -- --to-fbx <export folder>
```

| Command | Does |
| --- | --- |
| `--to-fbx <folder>` | every `.glb` in the folder to an `.fbx`. Skips ones already done. Updates `manifest.json`. |
| `--to-fbx-file <file.glb>` | one file |
| `--import <folder>` | build the map as a Blender scene. See [Maps](import.md#maps). |

Easier: [`gw2dat_cli world-fbx --dir <folder>`](../cli/maps.md#just-the-fbx-step)
does the same `--to-fbx` step and finds Blender for you.

**See also:** [Install Blender](install.md),
[Troubleshooting](troubleshooting.md).
