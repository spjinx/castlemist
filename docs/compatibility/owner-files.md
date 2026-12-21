# The Compatibility and Guildstone folders

`tools/unity` has two folders besides the Castlemist packages:
`Compatibility` and `Guildstone`. They are the owner's own world files, for
one world called Guildstone. They are being removed from releases.

!!! warning "Don't copy them"
    Copy only `Castlemist` (and `CastlemistAvatar` for avatars). See
    [Set up the project](../unity/setup.md#add-the-package).

## What they were for

| Folder | What is in it | Who needs it |
| --- | --- | --- |
| `Compatibility/MicroSplatVRC` | the MicroSplat build fix | people with MicroSplat terrain in a VRChat world. See [MicroSplat VRC](microsplat-vrc.md). |
| `Compatibility/GuildstoneStreamingBuildBootstrap.cs` | a build step for the owner's Guildstone scene | nobody else. It does nothing unless the project has the file `UserSettings/Castlemist/GuildstoneStreaming.enabled` and the scene is `Assets/Guildstone.unity`. |
| `Guildstone/` | notes and script snippets (`.cs.txt`) for colouring Guildstone's plants and props, and a MicroSplat shader patch | nobody else |

## If you copied them

The current files compile without their optional packages. Without them, they
do nothing:

- `MicroSplatFix` needs MicroSplat and the VRChat SDK.
- `GuildstoneStreamingBuildBootstrap` needs the VRChat Worlds SDK and
  Castlemist, and the opt-in file above.

You can still delete `Compatibility` and `Guildstone` from your `Assets`.

**Copies from before 0.6.1** don't have these checks. They can give errors
about `JBooth.MicroSplat`, `MicroSplatFix`, `UdonSharpEditor` or
`GuildstoneStreamingBuildBootstrap`. To fix them:

1. Delete `Compatibility` and `Guildstone` from your `Assets`.
2. Let Unity recompile.

**See also:** [Compatibility](index.md).
