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
| `Compatibility/GuildstoneStreamingBuildBootstrap.cs` | a build step for the owner's Guildstone scene | nobody else. It only runs in the owner's project. |
| `Guildstone/` | notes and script snippets (`.cs.txt`) for colouring Guildstone's plants and props, and a MicroSplat shader patch | nobody else |

## If you copied them

You may see errors about `JBooth.MicroSplat`, `MicroSplatFix`, `UdonSharpEditor`
or `GuildstoneStreamingBuildBootstrap`. Fix:

1. Delete `Compatibility` and `Guildstone` from your `Assets`.
2. Let Unity recompile.

**See also:** [Compatibility](index.md).
