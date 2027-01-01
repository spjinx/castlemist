# FAQ

**Does Castlemist change my game?**
No. It only reads your game files.

**What does it do online?**
It works without the internet. These things go online:

- **Names.** It asks the public GW2 API for names that are locked in your game
  file, when you scroll to them or click **Help > Download all game names**.
  [You can turn the first one off](../using/tools/settings.md#missing-names).
- **Your characters**, with your own [key](../using/tools/api-keys.md), and the
  emblem of a guild.
- **Public lists**, when you turn one on in Collectibles or Recipes.
- **The Guild Wars 2 Wiki.** When you pick a thing, it asks if the wiki has a page
  about it. [You can turn it off](../using/tools/settings.md#wiki-pages).
- **New versions.** Once a day it asks GitHub if there is a new Castlemist. It
  downloads nothing, and
  [you can turn it off](../using/tools/settings.md#new-versions).

We get nothing from any of this.

**Does it ship any game files?**
No. It reads your own `Gw2.dat`.

**Do I need Blender?**
Only for `.fbx` files: VRChat exports, world exports for Unity, and Export to
Unity Project. See [Blender](../blender/index.md).

**Do I need the VRChat SDK?**
Only to upload to VRChat. Plain Unity works. See
[VRChat SDK](../compatibility/vrchat-sdk.md).

**Do I need MicroSplat or Sylan's GM Menu?**
No. With [MicroSplat](../compatibility/microsplat.md) a map's ground can be
sharper, but Castlemist has its own ground. GM Menu is only for worlds with
game masters. See [Compatibility](../compatibility/index.md).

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
