# RedSim rain, snow and fog

**Status:** optional. RED_SIM (RedSim) makes rain, snow and fog for VRChat
worlds. Castlemist can put them over a whole map and connect them to its
weather controls. You need your own copies:

- **GPU Rain** for rain (it has the Weather Controller too)
- **GPU Particle Volumes** and **Snow Particles** for snow
- **VRCLV Fog** for fog

One of rain or snow is enough. Castlemist uses what it finds.

## Use it

**For a new import:** in **Castlemist > Import World...**, tick **RedSim rain
and snow**. You only see it when rain or snow is in the project.

**For a scene you have:** open it, click
**Castlemist > Weather: RedSim Rain and Snow (in place)**, and save.

The first time, Unity may still be compiling the weather controls. The Console
says so. Click the menu again when it is done.

## What you get

A **GW2 Weather** object in the scene with:

- your rain, snow and fog, as big as the map
- RedSim's **Weather Controller**, which changes the weather by itself
- **GW2 Weather Control**, which a menu can use
- **Rain Blockers**, so drops land on the water and not on the sea floor

The snow is off until someone turns it on. The fog comes and goes with the
weather.

You can change everything. Clicking the menu again only adds what is missing.
To take it out, delete **GW2 Weather**.

## Your own buttons

Make a UI button. Under **On Click**, drag in **GW2 Weather Control**, pick
`UdonBehaviour.SendCustomEvent` and type one of these:

`_Auto`, `_Clear`, `_Drizzle`, `_Rain`, `_Storm`, `_Snow`, `_Blizzard`,
`_FogToggle`, `_FogReset`

With [Sylan's GM Menu](gm-menu.md), only GMs can use them. Without it, only
the owner or the master of the instance can.

## What it can't do

- Snow falls through roofs. Add a box to **Excluders** on the snow to keep a
  room dry.
- Rain can fall through leaves and straw roofs with holes. RedSim's **Add
  Excluder** keeps a room dry.
- It is for PC only.

**See also:** [Sylan's GM Menu](gm-menu.md), [Light Volumes](light-volumes.md),
[Compatibility](index.md).
