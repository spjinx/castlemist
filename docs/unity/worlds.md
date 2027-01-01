# Maps and worlds

Turn a whole GW2 map into a Unity scene, light it, and make it run well.
Steps marked **VRChat only** need the VRChat Worlds SDK.

**The short version:** copy the export folder into `Assets`, then use
**Castlemist > Import World**. Don't drag its models into the scene.

Example: Janthir Syntri. It took about 18 minutes to export and used about
7 GB. Small maps are much faster.

Before you start, [set up your project](setup.md). For VRChat, check the
[CASTLEMIST_VRC define](setup.md#vrchat-worlds-the-castlemist_vrc-define).

## 1. Export the map

1. In Castlemist, find the map and click it in the list. With game names
   downloaded, you can search for "Janthir Syntri".

    ![A map selected in Castlemist](img/castlemist-map-selected.png)

2. Click **Export...**, then **Export World (Map)...**. The same command is in
   the **File** menu.
3. Pick a short folder, like `C:\cm`, and type a name. Long paths can break
   Blender and Unity.
4. Wait. Blender makes the `.fbx` files at the end.

## 2. Import it into Unity

1. Copy the whole export folder into `Assets`. Unity takes a while to import
   it.
2. Click **Castlemist > Import World...**.
3. Drag the export folder from the Project window into **Export folder**.
4. Keep the other settings and click **Import**.

Castlemist builds a new scene, `GW2_<map id>`, in the export folder. Messages
go to the Console.

For VRChat on Quest, click **Quest preset** before **Import**.

## 3. Light it and bake

Save the scene. Then run these from the **Castlemist** menu, in order:

1. **Performance Pass (particles, animators, shadows, terrain)**
2. **GW2 Lighting Look (realtime sun, no bounce)**
3. **Bake Lighting and Occlusion (Bakery)**. Without [Bakery](../compatibility/bakery.md), use
   **Bake Lighting and Occlusion (Unity)**.
4. **Optimize Build Size**. It also turns off static batching for the whole
   project. To keep it on, use **Shrink Map** in Start Here instead, and
   leave **Also turn off static batching** unticked.

Import World already runs **Static Skinned Meshes to Mesh Renderers**.

## 4. Get ready to upload (VRChat only)

1. Add a **VRC Scene Descriptor**. Castlemist doesn't add one. Put the spawn
   at the `Spawn` object. Some maps have no `Spawn` object. Then add an empty
   object where players should start, and use that.
2. Click **Castlemist > Lock GW2 Materials (open scene)**. See
   [GW2 shaders](shaders.md) for why.
3. Build and test from the VRChat SDK.

## Extras

**VRChat only.** Run these before the bake, if you want them:

- **GW2 Realtime Lights (Light Volumes point lights)**: GW2's lamps as live
  lights. Needs [VRC Light Volumes](../compatibility/light-volumes.md).
- **Merge Coarse Light Volumes (32-volume limit)**: needs VRC Light Volumes.
- **Build Cell Proxies (far cells as one mesh)**: far parts of the map draw
  faster.

**Castlemist > About and Help...** explains every other command.

## Add an NPC

First get the NPC's folder into `Assets`. Either:

- **In Castlemist:** open the [NPC catalogue](../using/tools/npc-catalogue.md),
  pick the NPC and click **Export to Unity...**. It lands in
  `Assets/Castlemist_Exports/NPCs`.
- **Or the command line.** Open PowerShell in your Castlemist folder:

    ```
    .\gw2dat_cli.exe npc-folder --dat "C:\Games\Guild Wars 2\Gw2.dat" --id 1234 --out "C:\cm\npc" --fbx
    ```

    Change the `Gw2.dat` path to yours, and `1234` to the NPC's id. The
    command prints a `"folder"` line. Copy that folder into your map's export
    folder in `Assets`. The body under the armor comes along. Add
    `--hide-under-armor` to leave it out.

Then:

1. Open the map's scene. Point the Scene view where the NPC should stand.
2. Click **Castlemist > Import NPC Model Folder (at the Scene view)...** and
   pick the NPC's folder.

## Skybox

A skybox export (**Export Skybox (Map)...**) is a folder of pictures, one set
per sky mode (`day`, `night`, ...). `sky.json` says which picture goes where.
`day` and `night` are the main sky in the game. Folders such as `mode2` hold
the map's other sky pictures.

- On a **Skybox/Panoramic** material, use `<mode>/baked/equirect.png`.
- On a **Skybox/6 Sided** material, use the six faces in `baked/` (or
  `skybox/`).

If a mode can't be made, it is left out with a warning. A file that couldn't
be written fails the export: export again.

## Objects that look different per map

A map can give an object other textures or shader settings than the object's
own. The same rock has sand on top on one map and grass on another. The import
does this for you. Objects with the same look share one material, so it adds no
copies per object.

- A material you put on an object by hand stays.
- **Castlemist > Apply Prop Looks (GW2 texture swaps)** does the step again on
  the open scene.
- An export made with Castlemist 0.6.2 or older still imports, and gets the
  textures but not the shader settings. Export the map again for both.

## Paint on houses and rocks

Houses, gifts and rocks show all their paint: trim, painted windows, ribbons,
moss, and snow or sand on top. Snow and sand stay on top when you turn the
object. Baked light uses these colours too.

- This needs a map exported with Castlemist 0.6.3 or newer. Older exports still
  import and look as before.
- It works with Castlemist's own shader. With Poiyomi you see the first picture
  only.
- Some water, glass and glowing things keep their own look.

## Ground pictures and plant colours

- Pictures a map paints on its ground and walls (snow, dirt, paint) are under
  each cell's **Decals** object. They have no collider.
- Grass, bushes and trees have the colours the map gives them. On Unity
  Terrain, trees and grass keep their plain colour.
- Both need a map exported with Castlemist 0.6.3 or newer. Older exports still
  import without them.

## With your other world tools

If your project has these, Castlemist can use them for the map. Its own look
stays the default.

- **[MicroSplat](../compatibility/microsplat.md):** ground that stays sharp
  up close.
- **[Mochie water](../compatibility/mochie-water.md):** water with real waves,
  in the map's own colours.
- **[RedSim rain, snow and fog](../compatibility/redsim-weather.md):** weather
  over the whole map, ready for a menu.

## Lamps, torches and floating particles

- Every lamp and torch of the map comes along as a light, as strong as in the
  game. Many dim ones were missing before, and some counted twice.
- You get the lights as they are by day. A lamp the game only lights at night
  is left out.
- Fires flicker only with
  [VRC Light Volumes](../compatibility/light-volumes.md) in a VRChat world.
  Baked lights can't flicker.
- Snow, rain, fireflies, pollen and bubbles show now. Fireflies come out at
  night, bubbles only under water.
- Smoke and ash that darken the air are still left out.
- The lights need a map exported with Castlemist 0.6.3 or newer. For the
  particles an older export is fine, but import the map again.

## 3D stars

Normally the stars are painted into the sky picture. You can have them as real
3D stars instead. They stay sharp, twinkle softly, and fade out by day.

1. In Castlemist, tick **File > 3D Stars in Map Exports (Unity)**. It is off
   by default.
2. Export the map and import it as above.

The map now has a `GW2 Stars` object, and the sky picture has no stars. The
dome follows the camera, so you can't walk up to a star. All stars are equally
far away, because the game's file has no distances.

To change them, open the material on `GW2 Stars`: **Brightness**, **Twinkle**
and **Smallest star, pixels**.

If you use the export in Blender, leave this off: its sky would have no stars.

## Updating the map later

Exported the map again? See [Refresh a world](refresh.md).

## More detail

- [Map Window](../using/tools/map-window.md): look around the map in Castlemist first.
- [Blender: maps](../blender/import.md#maps): the same export in Blender.
- [Command line: world-export](../cli/maps.md#export-a-world): all export options.
- Research notes on GitHub:
  [axes and scale](https://github.com/spjinx/castlemist/blob/master/docs/research/gw2-world-frame.md),
  [terrain](https://github.com/spjinx/castlemist/blob/master/docs/research/gw2-terrain-to-unity.md),
  [levels of detail](https://github.com/spjinx/castlemist/blob/master/docs/research/gw2-model-lods.md),
  [sky](https://github.com/spjinx/castlemist/blob/master/docs/research/gw2-sky.md).

- [gw2-world-frame.md](https://github.com/spjinx/castlemist/blob/master/docs/research/gw2-world-frame.md): axes and the
  `0.0254` scale.
- [gw2-terrain-to-unity.md](https://github.com/spjinx/castlemist/blob/master/docs/research/gw2-terrain-to-unity.md): the
  terrain.
- [gw2-model-lods.md](https://github.com/spjinx/castlemist/blob/master/docs/research/gw2-model-lods.md): levels of detail.
- [gw2-sky.md](https://github.com/spjinx/castlemist/blob/master/docs/research/gw2-sky.md): the sky and day and night.
