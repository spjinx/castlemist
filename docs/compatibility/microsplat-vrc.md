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

Only people who put MicroSplat on a terrain by hand, in a VRChat world.
The ground Castlemist makes with [MicroSplat](microsplat.md) has its own fix
built in. Having both is fine.

## Set it up

It only works when you have both of these:

- MicroSplat (`JBooth.MicroSplat`), which adds the `__MICROSPLAT__` define
- the [VRChat Worlds SDK](vrchat-sdk.md), which adds `VRC_SDK_VRCSDK3`

Copy the `MicroSplatVRC` folder into your `Assets`. If one of them is
missing, the fix still compiles but does nothing.

## Known problems

- Copies from before 0.6.1 don't compile without MicroSplat and the VRChat
  SDK. If you see errors about `JBooth.MicroSplat` or `MicroSplatFix`, replace
  the folder with the current one, or delete it.
- It refuses to run on your editable scene, only the build copy. That is on
  purpose.

**See also:** [The Compatibility and Guildstone folders](owner-files.md).
