# Mochie water

**Status:** optional. Mochie's shaders have a water shader with real waves,
foam and light patterns. Castlemist can put it on a map's water. It works with
**Mochie/Water Pro** and with the free **Mochie/Water**.

Castlemist's own water stays the default. Nothing changes until you pick
Mochie.

## Use it

**For a new import:** in **Castlemist > Import World...**, set **Water** to
**Mochie**. You only see this choice when Mochie's shaders are in the project.

**For a map you imported before:**

1. Open the map's own scene.
2. Click **Castlemist > Water: Mochie (in place)**.
3. Save the scene.

To go back, click **Castlemist > Water: Castlemist's Own (in place)**.

## What you get

- The sea, the raised pools and the rivers, all in the map's own water colours.
- With the Pro shader, the sea has real waves that move. With the free shader
  the sea is flat.
- Rivers flow the way they flow in the game.
- The map's haze still covers the water far away.
- Going under water still works as before.

## Change the look

Pick a material in the map's folder, under `Materials/water`:
`Mochie_Sea`, `Mochie_Pool` or `Mochie_River`. Castlemist makes them once and
never changes them again, so your settings stay. To start over, delete one and
click the menu again.

## In VRChat

- It is for PC only.
- It costs more than Castlemist's own water. For a lighter sea, turn off
  **Caustics** or **Foam** in the material.

## What it can't do

- The game's own shore foam and wave pictures are not used. Mochie makes its
  own.
- Where the waves are high, the sea can move above or below the line where the
  underwater look starts.

**See also:** [Compatibility](index.md).
