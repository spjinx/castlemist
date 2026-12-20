# Character Ripper

**Tools > Character Ripper (GW2 API)...**

Gets one of your characters from the GW2 API, then rebuilds it from your
`Gw2.dat` as a rigged, dyed 3D model.

![The Character Ripper](../../assets/screenshot-ripper.png)

!!! warning "Armor is broken right now"
    On the current game build, armor doesn't show on the character. A fix is
    coming. Weapons, back items and the body still work.

## Get your character

1. Add an API key. See [API keys](api-keys.md).
2. Pick the key and click **Fetch characters**.
3. Pick a character and an **Equipment tab**.

## The pages

| Page | Shows |
| --- | --- |
| **Pieces** | each slot's item, skin, dyes, and whether it found a model |
| **Composition** | the body parts the character is built from |
| **Edit look** | face, hair, ears, skin pattern, colours, face sliders and physique. **Save look** keeps it. |

![Edit look](../../assets/screenshot-look.png)

## Export

| Button | Writes |
| --- | --- |
| **Export pieces...** | each armor piece, weapon and back item as its own `.glb` |
| **Export character...** | the whole character on one skeleton, as one `.glb`. Tick **Combine into one file** for one mesh. |
| **Export for VRChat...** | a humanoid avatar `.fbx`, made with [Blender](../../blender/install.md) |
| **Export to Unity...** | the avatar straight into your Unity project. See [Exporting](../exports.md#export-to-unity-project). |
| **Save manifest...** | what was fetched, as JSON, for the [command line](../../cli/characters.md) |

`.glb` files open in Blender: **File > Import > glTF 2.0**. See
[Blender: characters](../../blender/import.md#characters).

## Good to know

- Rings, amulets and accessories have no 3D model, so they aren't exported.
- Your API key goes only to `api.guildwars2.com`. The model is built from
  your own game files.
- The look you see is the look every export uses.

**See also:** [Unity: avatars](../../unity/avatars.md),
[Fit GW2 gear to your avatar](../../blender/avatar-fit.md),
[Command line: characters](../../cli/characters.md).
