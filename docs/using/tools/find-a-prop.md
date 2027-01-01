# Find a prop

**World > Find a prop**

Pick any model and see every map it stands on, how often, and where. Then fly there.

1. Type a name or a number, or click a model in the list on the left.
2. The maps stand in the middle, the one with the most of them first. Click a map.
3. The places on that map stand on the right. Click one and press **Fly there**.

The [Map Window](map-window.md) opens with the camera in front of the prop, and the
prop is marked. **Next** and **Previous** fly on to the other places. In the Map
Window the **N** and **P** keys do the same.

| Part | Does |
| --- | --- |
| **Name or number** | finds a model by its name, a guessed name, its file ID, or its base ID as `base:123` |
| **Open the model** | opens it in the main window. A double-click on the model does the same |
| **All places as a table...** | saves every place on every map as a table (`.csv`), with map, position, turn and size |
| **Fly there** | shows the place in the Map Window. A double-click on the place does the same |
| **Show on the world map** | puts a dot on the [World map](world-map.md) for each place on this map. Click a dot to pick that place |

Right-click a model, a map or a place for more.

## Other ways in

- **On these maps** in the **Inspect** tab of a [model](../viewers/models.md#on-these-maps).
- Right-click a model in the file list: **Find it on the maps**.
- In the **Prop list** of the Map Window: **Find it on other maps**.

## Good to know

- It needs an index of `Gw2.dat`. If it says the index does not know what stands on
  the maps, click **File > Update the Index**.
- A prop that is not there on a normal day, like the pumpkins of Halloween, says so.
  **Fly there** then turns its festival on.
- Some maps share one ground file. Then you see all their names.
- Only the props a map places itself are counted. Grass and plants that the game
  strews over the ground are not. Neither are things the game's server puts there,
  like people, chests and siege weapons.
- A model on no map may be worn, carried, or be part of something else. The window
  says what uses it, when it knows.
- A name with `~` in front is a guess.
