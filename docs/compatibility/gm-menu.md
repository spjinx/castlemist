# Sylan's GM Menu

**Status:** optional. Only for worlds with game masters (GMs). Package
`com.sylan.gmmenu`.

## What Castlemist does with it

With GM Menu, some world scripts get GM-only controls:

| Script | With GM Menu |
| --- | --- |
| `GW2GMEvents` | an **Events** tab for GMs, to switch map events on and off |
| `GW2ZoneAccess` | GMs open and close zones |
| `GW2Weather` | GM controls for rain, snow and fog |
| `GW2EnvironmentTint` | GM colour controls for haze and light |
| `GW2MochieFog` | a GM fog for everyone (see below) |
| `GW2DoorHandle`, `GW2Demolishable` | only GMs (or facilitators) can use them |
| `GW2MenuHint` | a first-join hint to open the menu |
| `GW2StartAsPlayer` | everyone joins as a player, and can switch role from the menu |

All of them also need the [VRChat Worlds SDK](vrchat-sdk.md).

## The define

Castlemist adds `CASTLEMIST_GMMENU` to **Player > Scripting Define Symbols**
for you when GM Menu is installed. It takes it out when GM Menu isn't there.

## Without GM Menu

The scripts still work. Their GM-only parts are left out.
`GW2StartAsPlayer` does nothing without GM Menu. You don't need to delete it.

On Castlemist 0.6.0 or older, UdonSharp may complain about
`GW2StartAsPlayer`. Update to 0.6.1 or newer.

## Mochie fog

`GW2MochieFog` draws its fog with a Mochie **Screen FX X** material. It needs
Mochie's shaders and GM Menu. Without them, leave it out.

**See also:** [VRChat SDK](vrchat-sdk.md), [Compatibility](index.md).
