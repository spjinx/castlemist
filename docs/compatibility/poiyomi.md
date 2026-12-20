# Poiyomi

**Status:** optional. Poiyomi Pro or Poiyomi Toon, version 10 or 11.

## What Castlemist does with it

- **Worlds:** in **Import World**, set **Shader** to **Poiyomi** to build
  Poiyomi materials instead of the GW2 shaders. A few GW2 effects still use
  `Castlemist/GW2`.
- **Avatars:** avatar exports add a `UVDiscard` UV map, for Poiyomi's
  **UV Tile Discard**. It hides skin under armor.
- **VRChat models:** **Export for VRChat (Model)** writes PNGs that are ready
  for Poiyomi.

## Without it

The GW2 shaders are the default. You don't need Poiyomi.

## Known problems

- VRChat locks Poiyomi materials for you. It doesn't lock the GW2 ones. See
  [GW2 shaders](../unity/shaders.md#lock-before-you-upload).

**See also:** [GW2 shaders](../unity/shaders.md),
[Fit GW2 gear to your avatar](../blender/avatar-fit.md).
