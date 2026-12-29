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
| **Dress up** | other skins and dyes on your character. See [Dress up](#dress-up). |
| **Edit look** | face, hair, ears, skin pattern, colours, face sliders and physique. **Save look** keeps it. |
| **View** | what the preview shows, and **Outfit**: pick one and every export wears it |

![Edit look](../../assets/v060/look.png)

## Dress up

Try other skins and dyes on your character. Nothing changes in the game.

1. Open **Dress up** and click a slot, such as **Chest**.
2. Click a skin. You can mix light, medium and heavy armor. Weapons, the back
   item and an outfit work too.
3. Click a dye box, then a color. **All** dyes all four channels at once.
   Tick **On every piece** to dye everything you wear.

- A gray skin isn't made for your race. Its line says why.
- Some armor is meant for another race, but the game has a model of it for
  yours too. You can wear it here.
- **Own color** gives a channel the skin's own dye.
- A changed slot has a mark. **Reset** brings back what you really wear in
  this slot. **Reset all** does it for every slot.
- An outfit hides your armor. Take it off to see the armor again.
- A two-handed weapon empties the off hand.
- The preview and every export wear what you see here.
- **Photo** under the preview takes a picture. See [Photo mode](photo-mode.md).

### Infusions

Your character starts with the infusion it wears. Click **Infusion**, the last
slot, to pick another one. It colors the skin, fur or hair, or puts a pattern
like stars or stone on it. **None** takes it off, **Reset** brings yours back.

- Exports take the colors and patterns along. They cannot take particles around
  the body, a glow of the eyes, or a light along the edges. The export says what
  it left out. Moving patterns stand still, and a glow is the same from every
  side.
- Some infusions only have particles. The character then looks the same.
- **Export pieces...** saves single pieces without the infusion.
- Only one shows at a time. If you wear several, Castlemist picks one. The game
  may show another.
- A saved look keeps its infusion.

### Save a look

Type a name and click **Save**. Each character has its own looks. Pick one
from the list to put it on. **Rename** and **Delete** work on the look you
picked.

Looks are in `dress_looks.json`, with skin, dye and infusion numbers only. The
[command line](../../cli/characters.md) can put them on with `--dress`.

### Only skins I own

This asks the game which skins you have unlocked. Your API key needs the
**unlocks** permission. If yours doesn't have it, make a new key at
[account.arena.net](https://account.arena.net/applications) and tick
**unlocks**. See [API keys](api-keys.md).

## Export

| Button | Writes |
| --- | --- |
| **Export pieces...** | each armor piece, weapon and back item as its own `.glb`. Wings are spread here, as in their file; on a whole character they are folded, as in the game. |
| **Export character...** | the whole character. Tick **Combine into one file** for one `.glb` with everything on one skeleton. Without it, each piece is its own file. |
| **Export for VRChat...** | a humanoid avatar `.fbx`, made with [Blender](../../blender/install.md) |
| **Export to Unity...** | the avatar straight into your Unity project. See [Exporting](../exports.md#export-to-unity-project). |
| **Save manifest...** | what was fetched, as JSON, for the [command line](../../cli/characters.md) |

`.glb` files open in Blender: **File > Import > glTF 2.0**. See
[Blender: characters](../../blender/import.md#characters).

### Face sliders

- The names, groups and limits come from your `Gw2.dat`.
- The middle is the game's own start. **Reset face** puts all of them there.
- The GW2 API does not tell your real slider settings. Set them by eye.
- The export has a shape key for each end of a slider, like `Jaw Width+` and
  `Jaw Width-`. You can still change the face in Blender or Unity.
- With all keys at 0 you get the plain model. That can differ a bit from the
  middle.
- Some sliders move bones in the game, like **Head Size**. In the file they are
  shape keys too. Two of them at once can be off by a tiny bit.
- Looks saved with an older version still open. Old sliders go to the game's
  slider of the same kind. If your race has none, it is left out and a message
  names it. Your file changes only when you press **Save look**.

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
- The GW2 API does not say which outfit you wear. Pick it on the
  **View** or **Dress up** page.
- The face, hair and colours you see are the ones every export uses.
- Drag a slider on **Edit look > Face details** and the face in the preview
  moves with it. The export gets the same face.
- A slider that does nothing on this face says so.
- The sliders are the game's own. Each race has its own list. See
  [Face sliders](#face-sliders).
- Only sylvari glow. For them, **Glow intensity** works after you pick a
  Glow colour.

**See also:** [Unity: avatars](../../unity/avatars.md),
[Fit GW2 gear to your avatar](../../blender/avatar-fit.md),
[Command line: characters](../../cli/characters.md).
