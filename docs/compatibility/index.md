# Compatibility

Castlemist's Unity package works in a plain Unity 2022.3 project. Other tools
add extras when they are installed. This page says which tools Castlemist
uses, and what for.

**Required** means Castlemist won't work without it. **Optional** means it
adds something. **Not used** means Castlemist doesn't touch it.

## Unity tools

| Tool | Status | What Castlemist does with it | Page |
| --- | --- | --- | --- |
| Post Processing v2, Unity UI | **Required** (installed with the package) | the map's post look, menus | [Post Processing and Unity UI](post-processing.md) |
| VRChat Worlds SDK + UdonSharp | Optional (needed for VRChat worlds) | the world's scripts: doors, day and night, streaming | [VRChat SDK](vrchat-sdk.md) |
| VRChat Avatars SDK | Optional (needed for VRChat avatars) | the avatar's descriptor, menu and upload steps | [VRChat SDK](vrchat-sdk.md#avatars-sdk) |
| VRC Light Volumes | Optional (recommended) | light for the GW2 shaders, live map lights | [Light Volumes](light-volumes.md) |
| Bakery | Optional | the nicer light bake | [Bakery](bakery.md) |
| Poiyomi Pro or Toon 10/11 | Optional | an alternative to the GW2 shaders | [Poiyomi](poiyomi.md) |
| VRCFury | Optional | avatar weapons, glider and mount toggles | [VRCFury](vrcfury.md) |
| Sylan's GM Menu | Optional (only for GM worlds) | GM-only controls: events, weather, doors | [Sylan's GM Menu](gm-menu.md) |
| Mochie Screen FX | Optional (with GM Menu) | the GM fog | [Sylan's GM Menu](gm-menu.md#mochie-fog) |
| RedSim (RED_SIM) rain, snow and fog | Optional | weather over a whole map, with controls | [RedSim weather](redsim-weather.md) |
| Mochie Water, free or Pro | Optional | real waves on a map's water, if you pick it | [Mochie water](mochie-water.md) |
| MicroSplat 3.9 | Optional | a sharper ground for maps, if you pick it | [MicroSplat](microsplat.md) |
| MicroSplat VRC fix | **Not used** by Castlemist | keeps other MicroSplat terrain in VRChat builds | [MicroSplat VRC](microsplat-vrc.md) |
| Sylan's AudioManager, AudioLink, ProTV | **Not used** | | [Not used](not-used.md) |

## Defines

Castlemist turns on parts of itself with these defines. Unity or Castlemist
sets them for you when the tool is installed.

| Define | Set when | You add it by hand? |
| --- | --- | --- |
| `CASTLEMIST_VRC` | VRChat Worlds SDK is installed | no, Castlemist adds it. [More](vrchat-sdk.md#the-castlemist_vrc-define) |
| `CASTLEMIST_GMMENU` | Sylan's GM Menu is installed | no, Castlemist adds it. [More](gm-menu.md#the-define) |
| `CASTLEMIST_VRC_AVATARS` | VRChat Avatars SDK is installed | no |
| `CASTLEMIST_VRCFURY` | VRCFury is installed | no |
| `CASTLEMIST_PPV2` | Post Processing is installed | no |
| `CASTLEMIST_UGUI` | Unity UI is installed | no |

## Folders you don't need

`tools/unity` also has `Compatibility` and `Guildstone`. They are the
owner's own world files. Don't copy them. See
[The Compatibility and Guildstone folders](owner-files.md).

**See also:** [Set up the project](../unity/setup.md).
