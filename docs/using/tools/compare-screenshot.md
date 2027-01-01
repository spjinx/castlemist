# Compare with my screenshot

Take a screenshot in the game. Castlemist shows the same spot beside it, just as wide. You see how close our
maps come to the game.

## Try it

1. Open the [Map Window](map-window.md) on any map. Press **Compare with my screenshot**.
2. Start Guild Wars 2 and walk to a nice spot. Wait until Castlemist says **Ready**.
3. Hide the game's own windows with Ctrl+Shift+H, so only the world is in the picture.
4. Stand still for two seconds. Press the game's screenshot key (Print Screen).
5. Look at Castlemist. It opens the right map if it has to, and draws the same view.

Ours gets better while the map loads. Wait for **Both are ready**.

## Look at both

| Button | What it does |
|---|---|
| **Side by side** | The game left, Castlemist right. |
| **Wipe** | Drag the white line over the picture. |
| **Flip** | Hold the button or Space to see the game's picture in the same place. |
| **Difference** | Black where both are the same. **×4** makes small differences easier to see. |
| **Line up** | The game's picture beside the live map. Fly until both look the same. |

Turn the wheel to come closer. Move the picture with the right mouse button. Double-click to see all of it.

## Is the camera right?

Castlemist says how sure it is:

- **Exact**: your camera stood still when you took the picture.
- **May be off**: the camera moved, or the game had only just started to tell its place.

It also measures how far the two lie apart, in pixels. If they do not line up, use the **Nudge** row: a little to
the right, up, ahead, turned, tilted, or wider with **Width**. The numbers show how far you went.

One or two pixels at the corners are normal: the game rounds its view angle.

If three or more exact pictures are off in the same way, Castlemist reads the camera wrong. It then says so.
Please send us those numbers.

## Day or night

Castlemist works out the time of day from the time of your picture. It shows the clock of the game and picks the
sky. Some places, like story instances, always have one time. Press **Day** or **Night** if it is wrong.

## Measure a color

Drag a box on the picture. You see the average red, green, blue and brightness of both, and the difference.
Brightness goes from 0 (black) to 100 (white).

## Save a pair

**Save** keeps both pictures in one PNG file, and the map, camera and time in a small JSON file beside it.
**Pictures** lists them. You can open a pair again without the game. **Draw again** draws our side anew, to see
if a newer Castlemist comes closer.

The files are in `Documents\Castlemist\Compare`. The cross in the list moves a saved pair to the recycle bin. The
game's own screenshot always stays.

## An older screenshot

Press **Open a picture…**. It has no camera, so you fly to the spot yourself, next to the picture. Set **Width** until
both are as wide. Then press **Side by side**, and **Save** if you like.

## Good to know

- A screenshot can show names and chat. Castlemist sends it nowhere. It only saves what you save.
- Castlemist only reads the place the game gives to other programs, and the new picture. It never keeps your
  character's name.
- The game saves its pictures in `Documents\Guild Wars 2\Screens`. Is yours somewhere else? Press
  **Screenshot folder…**.
- Players, creatures and weather are only in the game's picture.
