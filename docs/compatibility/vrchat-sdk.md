# VRChat SDK and UdonSharp

**Status:** optional. You need it to upload to VRChat. Get it from the
VRChat Creator Companion.

## Worlds SDK

`com.vrchat.worlds`, version 3 or newer. UdonSharp comes with it.

**What Castlemist does with it:** the world importer adds UdonSharp scripts
to the map. They run doors, day and night, music, waypoints, cell streaming,
the map menu and more.

**Without it:** maps still import and look the same. The scripts are left
out, and tools that need them say "not compiled (UdonSharp, CASTLEMIST_VRC)".

### Add CASTLEMIST_VRC

Unity turns on `CASTLEMIST_VRC` by itself when the Worlds SDK is installed.
But UdonSharp only reads the defines in Player settings. So add it there too:

1. Open **Edit > Project Settings > Player**.
2. Go to **Other Settings > Script Compilation > Scripting Define Symbols**.
3. Look for `CASTLEMIST_VRC`. If it isn't there, add it. Click **Apply**.

!!! warning "Not CASTLEMIST_GMMENU"
    Don't add `CASTLEMIST_GMMENU` unless Sylan's GM Menu is installed. See
    [Sylan's GM Menu](gm-menu.md).

## Avatars SDK

`com.vrchat.avatars`, version 3 or newer.

**What Castlemist does with it:** the CastlemistAvatar steps that need VRChat:
the parameters and menu, **Add GW2 to Selected Avatar**, and compressing for
upload. See [Avatars](../unity/avatars.md), steps 4 to 6.

**Without it:** steps 1 to 3 (humanoid rig and GW2 moves) still work in plain
Unity.

Nothing to add by hand.

## Known problems

| Problem | Fix |
| --- | --- |
| UdonSharp errors about Castlemist scripts | add `CASTLEMIST_VRC` as above |
| UdonSharp errors about `GW2StartAsPlayer` | see [Without GM Menu](gm-menu.md#without-gm-menu) |
| No **VRC Scene Descriptor** after import | Castlemist doesn't add one. See [Maps and worlds](../unity/worlds.md#4-get-ready-to-upload-vrchat-only). |

**See also:** [Set up the project](../unity/setup.md), [Compatibility](index.md).
