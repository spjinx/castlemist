# MicroSplat

**Status:** optional. MicroSplat is a terrain shader for Unity, sold in
modules. Castlemist needs only the free Core module, version 3.9 or newer.

## What it adds

Castlemist's own ground is one picture per piece of land. It looks right from
afar but is soft when you stand on it. With MicroSplat the ground uses the
game's own textures, so you see each blade and pebble up close.

The colours, the blending, the bumps, the wet shine and
[Light Volumes](light-volumes.md) light match Castlemist's own ground.

Castlemist's own ground stays the default. Nothing changes until you pick
MicroSplat.

## Use it

**For a new import:** in **Castlemist > Import World...**, set **Terrain** to
**Unity Terrain (MicroSplat)**. You only see this choice when MicroSplat is in
the project.

**For a map you imported before** (with **Terrain** set to a Unity Terrain):

1. Open the map's own scene.
2. Click **Castlemist > Ground: MicroSplat (in place)**.

To go back, click **Castlemist > Ground: Castlemist's Own (in place)**.

Exports from before 0.6.4 don't have the ground textures yet. The Console then
shows the one command that adds them.

## Change the look

Pick the material in the map's folder:
`Materials/terrain/MicroSplat/MicroSplat`. Castlemist's settings are under
**GW2 ground**: map colour, wet shine, shine and darkest shade. Castlemist
never changes this material again, so your settings stay.

Want softer edges between grounds? Lower **Contrast**. The game's look is 0.99.

## In VRChat

- It works in a world build. Castlemist puts the finished material on the land
  in the build, because VRChat doesn't allow MicroSplat's component.
- It is for PC only.
- In our test it was no slower than Castlemist's own ground. Check your own
  world in a headset.
- Up to 8 ground textures are kept at 1024. With more they are 512.

## What it can't do

- One texture has one size on the whole map. The game can use another size on
  some chunks. You then get the size used most.
- MicroSplat can have 32 textures. On a map with more, the least used ones
  become the closest colour.
- The thin light rim the game draws on some ground is missing.
- If you move the Castlemist folder, run the menu again.

For a MicroSplat terrain you made yourself, see
[MicroSplat VRC](microsplat-vrc.md).

**See also:** [Compatibility](index.md).
