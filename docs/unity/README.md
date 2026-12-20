# Unity & VRChat

Castlemist exports models, maps and characters. The Castlemist package for
Unity turns them into scenes, prefabs and avatars.

Every page works for plain Unity. Steps marked **VRChat only** need the VRChat
SDK.

!!! tip "The short version"
    Copy the export folder into `Assets`, then use **Castlemist > Import
    World**. Don't drag its models into the scene.

## Start here

1. [Set up the project](setup.md): Unity version, the Castlemist package, and
   the VRChat define.
2. Then pick what you want:

| You want | In Castlemist | Read |
| --- | --- | --- |
| A prop, weapon or other model | **File > Export for VRChat (Model)...** | [Models and props](models.md) |
| A whole map | **File > Export World (Map)...** | [Maps and worlds](worlds.md) |
| Your character | **Character Ripper > Export for VRChat...** | [Avatars](avatars.md) |

Or skip the copying: [Export to Unity Project](../using/exports.md#export-to-unity-project)
writes straight into your project.

## All pages

- [Set up the project](setup.md): install the package, Start Here, defines.
- [Models and props](models.md): one model into Unity.
- [Maps and worlds](worlds.md): a whole map as a scene, lit and ready to upload.
- [Refresh a world](refresh.md): update an imported map from a newer export.
- [GW2 shaders](shaders.md): which shader does what, and locking.
- [Avatars](avatars.md): your character as a humanoid with GW2's moves.
- [Animation](animation.md): add your own states to the GW2 animator.
- [Troubleshooting](troubleshooting.md): missing textures, pink materials, wrong size.

Using other Unity tools too? See [Compatibility](../compatibility/index.md).
