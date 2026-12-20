# FAQ

**Does Castlemist change my game?**
No. It only reads your game files. Its only online parts use the public GW2
API: names, and your characters with your own key.

**Does it ship any game files?**
No. It reads your own `Gw2.dat`.

**Do I need Blender?**
Only for `.fbx` files: VRChat exports, world exports for Unity, and Export to
Unity Project. See [Blender](../blender/index.md).

**Do I need the VRChat SDK?**
Only to upload to VRChat. Plain Unity works. See
[VRChat SDK](../compatibility/vrchat-sdk.md).

**Do I need MicroSplat or Sylan's GM Menu?**
No. Castlemist doesn't use MicroSplat. GM Menu is only for worlds with game
masters. See [Compatibility](../compatibility/index.md).

**Which folders from `tools/unity` do I copy?**
Only `Castlemist`, plus `CastlemistAvatar` for avatars. Or use the tarballs.
See [Set up the project](../unity/setup.md#add-the-package).

**Which Unity version?**
Unity 2022.3.22f1, the one VRChat uses.

**Why are some names grey with a `~`?**
They are guesses. See [Game names](../using/names.md#guessed-names).

**What is the difference between a base ID and a file ID?**
A base ID is a file's place in your `Gw2.dat`. It can change after a patch. A
file ID is the game's own number for it. It stays the same.

**Why can't I play cinematics?**
You need `bink2w64.dll` from your own game. See
[Cinematics](../using/viewers/cinematics.md#videos-bink).

**What do I do after a game patch?**
Open [Data status](../using/tools/data-status.md) and fix what it flags.
