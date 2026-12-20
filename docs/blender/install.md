# Install Blender

## Which version

Use **Blender 4.x** from <https://www.blender.org/download/>. Castlemist's
world script was checked with Blender 4.5. The research script needs 4.1 or
newer.

## Where it must be

Install it in the default place:

```
C:\Program Files\Blender Foundation\Blender 4.x\blender.exe
```

Castlemist looks in `C:\Program Files\Blender Foundation` and
`C:\Program Files (x86)\Blender Foundation`. If there are several versions,
it uses the newest.

## Somewhere else?

Tell Castlemist where it is:

1. Open **Tools > Set up castlemist... > Locations...**.
2. Set **Blender executable** to your `blender.exe`.

The command line takes `--blender <path to blender.exe>` on every command
that makes an `.fbx`.

## The scripts folder

Castlemist runs its scripts from `tools\blender` in the Castlemist folder. If
you moved them, set **Blender scripts folder** in **Locations...**.

Castlemist runs Blender with `--factory-startup`, so your own Blender
add-ons and settings don't get in the way.

**Next:** [Open exports in Blender](import.md)
