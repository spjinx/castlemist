# Set up the project

## What you need

- **Unity 2022.3.22f1.** VRChat uses it, and Castlemist is tested on it.
- **Blender 4.x**, to make the `.fbx` files. See [Install Blender](../blender/install.md).
- **The Castlemist package.** Get it with VCC or ALCOM (below). It is also
  in the `tools/unity` folder of the release zip, from 0.6 on. Get that from
  the [Releases page](https://github.com/spjinx/castlemist/releases).

Optional tools, and what each one adds, are on the
[Compatibility](../compatibility/index.md) page. The common ones:

| Tool | For | Page |
| --- | --- | --- |
| VRChat Worlds or Avatars SDK | uploading to VRChat | [VRChat SDK](../compatibility/vrchat-sdk.md) |
| VRC Light Volumes | the GW2 shaders' light | [Light Volumes](../compatibility/light-volumes.md) |
| Bakery | nicer light bakes | [Bakery](../compatibility/bakery.md) |
| Poiyomi | instead of the GW2 shaders | [Poiyomi](../compatibility/poiyomi.md) |
| VRCFury | avatar weapons and glider | [VRCFury](../compatibility/vrcfury.md) |

## Add the package

Add **Castlemist** first. For avatars, also add **Castlemist Avatar**. Add
both the same way. Mixing doesn't work.

**Install with VCC or ALCOM (easiest):**

1. Add the Castlemist repository. You only do this once.
    - Click [Add to VCC](vcc://vpm/addRepo?url=https://spjinx.github.io/castlemist/vpm.json).
    - Or, in VCC or ALCOM, open the package settings, click
      **Add Repository** and paste
      `https://spjinx.github.io/castlemist/vpm.json`.
2. Open your project in VCC or ALCOM (**Manage Project**).
3. Click **+** next to **Castlemist**. For avatars, also add
   **Castlemist Avatar**.
4. Open the project in Unity.

To update later, update both packages in VCC or ALCOM.

**Or use Package Manager:**

1. In Unity, open **Window > Package Manager**.
2. Click **+**, then **Add package from tarball...**. Pick
   `com.castlemist.unity-<version>.tgz` from the zip's `tools/unity` folder.
   Unity UI and Post Processing come with it.
3. For avatars, add `com.castlemist.avatar-<version>.tgz` the same way.

For a VRChat world, use VCC, ALCOM or a copied folder instead. UdonSharp
can't add its files to a tarball install.

**Or copy the folders:**

1. Copy `tools/unity/Castlemist` into your project's `Assets` folder. Keep
   the folder name.
2. For avatars, also copy `tools/unity/CastlemistAvatar`.

!!! warning "Copy only these folders"
    Copy only `Castlemist` (and `CastlemistAvatar` for avatars). Don't copy
    other folders from `tools/unity`. `Compatibility` and `Guildstone` are the
    owner's own world files, and they break other projects. See
    [The Compatibility and Guildstone folders](../compatibility/owner-files.md).

## VRChat worlds: the CASTLEMIST_VRC define

With the **VRChat Worlds SDK**, Castlemist's world scripts are UdonSharp
scripts. UdonSharp needs `CASTLEMIST_VRC` in Player settings.

Castlemist adds it for you. The Console then says
`Castlemist: added CASTLEMIST_VRC`.

Still UdonSharp errors about Castlemist scripts? Check it by hand:

1. Open **Edit > Project Settings > Player**.
2. Under **Other Settings > Script Compilation > Scripting Define Symbols**,
   look for `CASTLEMIST_VRC`.
3. If it isn't there, add it. Click **Apply**.

!!! note "Sylan's GM Menu"
    With [GM Menu](../compatibility/gm-menu.md), Castlemist also adds
    `CASTLEMIST_GMMENU`. Without GM Menu, there is nothing to do. You don't
    need to delete any scripts.

More: [VRChat SDK and UdonSharp](../compatibility/vrchat-sdk.md).

## Use Start Here

A **Castlemist** menu now shows at the top of Unity. Click
**Castlemist > Start Here**. It walks you through five steps: Setup check,
Import, Avatar, Shaders and Upload prep.

![The Start Here window. Setup check is done; the Import step is open.](../assets/v060/unity-start-here.png)

The setup check says what is missing. Click its button to fix it.

- No VRC Light Volumes? Click **Use light probes**. With a tarball install,
  this makes a copy in `Packages/Castlemist`. If the row still says
  **Missing**, restart Unity.
- Upgrading later? Delete `Packages/Castlemist` first, then add the new
  tarball and click **Use light probes** again.
- It can also install Unity UI or Post Processing, and move a Castlemist
  folder that is in the wrong place.

**Castlemist > About and Help...** lists every command.

## Upgrading a copied install

Copy the new `Castlemist` folder **over** the old one. Don't delete it first.
Unity then keeps its `.meta` files, and your scenes keep their links.

**Next:** [Models and props](models.md) or [Maps and worlds](worlds.md).
