# Character Ripper

**Tools > Character Ripper (GW2 API)...**

Gets one of your characters from the GW2 API, then rebuilds it from your
`Gw2.dat` as a rigged, dyed 3D model.

![The Character Ripper](../../assets/v060/ripper.png)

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
| **View** | what the preview shows, and **Outfit**: pick one and every export wears it |

![Edit look](../../assets/v060/look.png)

## Export

| Button | Writes |
| --- | --- |
| **Export pieces...** | each armor piece, weapon and back item as its own `.glb` |
| **Export character...** | the whole character. Tick **Combine into one file** for one `.glb` with everything on one skeleton. Without it, each piece is its own file. |
| **Export for VRChat...** | a humanoid avatar `.fbx`, made with [Blender](../../blender/install.md) |
| **Export to Unity...** | the avatar straight into your Unity project. See [Exporting](../exports.md#export-to-unity-project). |
| **Save manifest...** | what was fetched, as JSON, for the [command line](../../cli/characters.md) |

`.glb` files open in Blender: **File > Import > glTF 2.0**. See
[Blender: characters](../../blender/import.md#characters).

### The body under the armor

**Combine into one file** keeps the whole body, even where armor covers it.
You can hide, show or edit each part.

- Each part is its own mesh: `Body_Chest`, `Body_Legs`, `Body_Hands`,
  `Body_Feet`, `Face`, `Ears`, `Hair`, `Hair_Scalp`, `Beard`,
  `Undergarment_Top`, `Undergarment_Bottom`. A number follows the name.
- The body has its own skin texture, `BodyAtlas`. Armor paint is not on it.
- Skin can poke through the armor. Hide the parts under it. In Blender, a
  part's **Custom Properties** say what covers it: `castlemist_covered_by`.
- `castlemist_painted_material` on a face means the armor paints that face in
  the game. Give the face that material to get the paint back.
- For Poiyomi's **UV Tile Discard**, each part is on its own tile in the
  second UV map. `castlemist_uv_tile` says which.

Tick **Hide body under armor** to leave the covered parts out, as the game does.

The picture always looks like the game, so it doesn't show covered parts.
**Composition** tells you what goes in the file.

## Good to know

- Rings, amulets and accessories have no 3D model, so they aren't exported.
- Your API key goes only to `api.guildwars2.com`. The model is built from
  your own game files.
- The GW2 API does not say which outfit you wear. Pick it on the **View** page.
- The face, hair and colours you see are the ones every export uses.
- Drag a slider on **Edit look > Face details** and the face in the preview
  moves with it. The export gets the same face.
- A slider that does nothing on this face says so.
- Only sylvari glow. For them, **Glow intensity** works after you pick a
  Glow colour.

**See also:** [Unity: avatars](../../unity/avatars.md),
[Fit GW2 gear to your avatar](../../blender/avatar-fit.md),
[Command line: characters](../../cli/characters.md).
