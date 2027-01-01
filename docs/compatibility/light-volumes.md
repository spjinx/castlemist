# VRC Light Volumes

**Status:** optional, but recommended. Package `red.sim.lightvolumes`.

## What Castlemist does with it

- The [GW2 shaders](../unity/shaders.md) take their light from Light Volumes.
- **GW2 Realtime Lights** turns GW2's lamps into live Light Volumes lights.
- **Merge Coarse Light Volumes** keeps you under the 32-volume limit.
- **Setup Immersive Lighting** adds Light Volumes over walkable floors.

## Without it

The GW2 shaders show errors and turn pink. Fix it:

1. Open **Castlemist > Start Here**.
2. In the setup check, click **Use light probes**.

The shaders then use Unity's light probes. With a tarball install, this makes
a copy in `Packages/Castlemist`. If the row still says **Missing**, restart
Unity.

## Known problems

- Some shaders can't take Light Volumes lights (Unity Standard,
  most particles). Things drawn with them stay unlit by those lights. The
  import report counts them.
- After upgrading a tarball install, delete `Packages/Castlemist` and click
  **Use light probes** again.

## Weather

Castlemist can place RedSim's rain, snow and Light Volumes fog and connect
them to its weather controls. See [RedSim weather](redsim-weather.md).

**See also:** [Bakery](bakery.md), [Compatibility](index.md).
