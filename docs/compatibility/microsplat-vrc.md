# MicroSplat VRC

**Status:** not used by Castlemist. It is in
`tools/unity/Compatibility/MicroSplatVRC`, and it is being removed from
releases.

## What it is

Two editor scripts, `MicroSplatFix.cs` and `MicroSplatStorage.cs`. They
keep [MicroSplat](microsplat.md) terrains working in a VRChat world build.

The VRChat SDK removes components it doesn't allow when it builds. That
includes MicroSplat's terrain component. The fix:

- **At build time:** bakes each MicroSplat terrain's material onto the
  terrain, then removes the component, on the build copy only.
- **When a scene opens:** puts back terrain settings saved in a
  `MicroSplatStorage` object.

## Who needs it

Only people who use MicroSplat on terrain in a VRChat world. It has nothing
to do with Castlemist's own import.

## Set it up

You need all of these, or it won't compile:

- MicroSplat (`JBooth.MicroSplat`), with the `__MICROSPLAT__` define;
- the [VRChat Worlds SDK](vrchat-sdk.md).

Copy the `MicroSplatVRC` folder into your `Assets`.

## Known problems

- Without MicroSplat or the VRChat SDK, it breaks your project with compile
  errors. Delete the folder.
- It refuses to run on your editable scene, only the build copy. That is on
  purpose.

**See also:** [The Compatibility and Guildstone folders](owner-files.md).
