# MicroSplat

**Status:** not used by Castlemist. MicroSplat is a paid terrain shader for
Unity, sold in modules (Core, Tessellation, Triplanar, Snow, Streams and
others).

## Does Castlemist need it?

No. Castlemist builds terrain with its own GW2 terrain shader, or as Unity
Terrain. It doesn't read or write MicroSplat.

The owner's own world uses MicroSplat for its terrain, which is why you may
see it mentioned.

## Using it anyway

You can put MicroSplat on a terrain Castlemist made. That is up to you.

- [`gw2dat_cli terrain-splats`](../cli/maps.md#terrain-painting) writes a
  map's ground layers and blend weights as pictures. You can feed them to any
  terrain shader.
- MicroSplat materials can't take [Light Volumes](light-volumes.md) lights.
- For VRChat, MicroSplat terrains need a fix to survive the build. See
  [MicroSplat VRC](microsplat-vrc.md).

**See also:** [Compatibility](index.md).
