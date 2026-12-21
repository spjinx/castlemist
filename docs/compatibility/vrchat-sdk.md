# VRChat SDK and UdonSharp

**Status:** optional. You need it to upload to VRChat. Get it from the
VRChat Creator Companion.

## Worlds SDK

`com.vrchat.worlds`, version 3 or newer. UdonSharp comes with it.

Castlemist is in VCC and ALCOM too. Add the repository
`https://spjinx.github.io/castlemist/vpm.json` once. Then add **Castlemist**
to your project. See [Set up the project](../unity/setup.md#add-the-package).

**What Castlemist does with it:** the world importer adds UdonSharp scripts
to the map. They run doors, day and night, music, waypoints, cell streaming,
the map menu and more.

**Without it:** maps still import and look the same. The scripts are left
out, and tools that need them say "not compiled (UdonSharp, CASTLEMIST_VRC)".

### The CASTLEMIST_VRC define

UdonSharp only reads the defines in Player settings. Castlemist adds
`CASTLEMIST_VRC` there for you when the Worlds SDK is installed. When you
remove the SDK, it takes the define out again where Castlemist added it. It
keeps track of that in `ProjectSettings/CastlemistDefines.txt`.

Castlemist leaves the define in place, and warns in the Console, when:

- you typed it in yourself (while Castlemist had not added it)
- an update was interrupted and Castlemist can't tell who added it
- it can't read `CastlemistDefines.txt`
- Unity didn't apply the change (Castlemist tries again after the next compile)

If you uninstall the SDK and see that warning, or errors about missing VRChat
types, remove `CASTLEMIST_VRC` by hand (steps below).

One limit: the file only records that Castlemist added the define, not who
put it back. If Castlemist added it and you remove it and add it again before
Castlemist next checks (after a compile), it still counts as Castlemist's, and
removing the SDK later takes it out again. Add it once more after that if you
still want it.

Still UdonSharp errors about Castlemist scripts? Check it by hand:

1. Open **Edit > Project Settings > Player**.
2. Go to **Other Settings > Script Compilation > Scripting Define Symbols**.
3. Look for `CASTLEMIST_VRC`. If it isn't there, add it. Click **Apply**.
   To remove it, delete it from the list and click **Apply**.

Castlemist does the same for `CASTLEMIST_GMMENU` and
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
| UdonSharp errors about Castlemist scripts | check `CASTLEMIST_VRC` as above |
| UdonSharp errors about `GW2StartAsPlayer` | update Castlemist to 0.6.1 or newer |
| No **VRC Scene Descriptor** after import | Castlemist doesn't add one. See [Maps and worlds](../unity/worlds.md#4-get-ready-to-upload-vrchat-only). |

**See also:** [Set up the project](../unity/setup.md), [Compatibility](index.md).
