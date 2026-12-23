# Troubleshooting in Unity

Fixes for common problems. None of them needs VRChat.

## Errors after adding Castlemist

Open **Castlemist > Start Here** and use its setup check. It says what is
missing and has a button to fix it.

**UdonSharp errors about Castlemist scripts?** Check the
[CASTLEMIST_VRC define](setup.md#vrchat-worlds-the-castlemist_vrc-define).
Errors about `GW2StartAsPlayer` or `Sylan.GMMenu`? See
[Sylan's GM Menu](../compatibility/gm-menu.md#without-gm-menu).

**Errors about `JBooth.MicroSplat`, `MicroSplatFix` or `Guildstone`?** You
copied the `Compatibility` or `Guildstone` folder. Delete it. See
[The Compatibility and Guildstone folders](../compatibility/owner-files.md).

## Some props are white

This happens when a map's models were dragged into the scene. Unity's own
import can't build their GW2 materials.

Fix: copy the whole export folder into `Assets`, then use
**Castlemist > Import World...**. Import World comes with 0.6. On an older
version, update first.

## Missing textures

Castlemist's exports almost always have every texture, so most problems are
on the Unity side. Check these in order:

1. **Part of the export didn't come across.**
    - Copy the whole export folder, never just the `.fbx`.
    - Import maps with **Castlemist > Import World...**.

    Check: open `manifest.json` (a map) or `materials.json` (a model). Every
    file it names should be in your `Assets`.

2. **A single model only shows its colour.** Click its `.fbx` and run
   **Set Up Selected Model**. See [Models and props](models.md), step 2.

3. **Texture settings are wrong.** This happens when the export was copied in
   before the Castlemist package. Right-click the export folder and click
   **Reimport**.

    Check: click a texture. `Normal` maps should be **Normal map**. `Packed` and
    mask maps should have **sRGB** off. `BaseColor` maps should have it on.

4. **It's a GW2 effect, not a missing texture.** Dyes, glows, scrolling and
   shared texture sheets can look odd in Unity.

    Check: the `warnings` in `materials.json`.

5. **An NPC's `.fbx` lost its textures.** `npc-folder --fbx` can write broken
   texture links, even when it says it worked. This is fixed in 0.6. Its images then sit beside the `.fbx` in `FBX_Images`.

6. **Castlemist's setup data is old.** In Castlemist, open
   **Tools > Data status (is everything current?)...**. Rebuild anything it
   flags, then export again.

7. **The texture is broken in your game files.** Repair the game in its
   launcher, then export again.

8. **The export couldn't write a file.** Export again to a short, new folder,
   like `C:\cm\new`.

### What the export tells you

From 0.6, Castlemist says when an export is missing textures,
and why. For example:

```
3 textures missing (1 no texture in the file, 1 not in your Gw2.dat, 1 could not be read).
Model 7004, Mat_0, texture (9999) - not in your Gw2.dat
```

- **No texture in the file:** the game's model has no texture for that
  slot.
- **Not in your Gw2.dat:** update or repair the game.
- **Could not be read** or **could not be saved:** see checks 7 and 8.

The full list is in the export's log and `.json` report. For a map,
"texture swap files are missing" means some props keep their old textures.

## Pink or white materials

- **Pink:** the shader is missing or has errors. Most often VRC Light
  Volumes isn't installed. Start Here's setup check finds this and fixes it.
  See [GW2 shaders](shaders.md) and [VRC Light Volumes](../compatibility/light-volumes.md).
- **White or grey:** the material has an empty texture slot. See
  "Some props are white" and "Missing textures" above.

## Wrong size or wrong way up

- **About 40 times too big:** run **Set Up Selected Model** on the `.fbx`,
  or set its **Scale Factor** to `0.0254`.
  For maps, keep **Unity scale** at `0.0254` in Import World.
- **Lying on its side or facing the wrong way:** keep `materials.json` beside
  the `.fbx`. Castlemist only fixes the axes for files in an export folder.
  Then right-click the `.fbx` and click **Reimport**.

## Broken humanoid

- Use **Castlemist > Avatar > Import Humanoid from Manifest** for an avatar, or
  **Castlemist > Make Humanoid (selected models)** for a model. Don't use Unity's
  own **Humanoid** setting: its guess gets GW2 bones wrong, and tail, cloth and
  hair stop moving.
- The `.avatar.json` file must sit beside the `.fbx`, from the same export.
- If it fails, the Console names the bone. Castlemist then puts back your old
  rig settings.
