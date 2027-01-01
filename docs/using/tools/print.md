# 3D printing

**Export... > Export for 3D Printing (.stl)...** in the
[model viewer](../viewers/models.md), or **3D print...** in
[Character Ripper](character-ripper.md)

Turns a model or your character into one closed figure that a 3D printer can
make. You get an `.stl` file for your slicer (the program that comes with your
printer).

![Export for 3D printing](../../assets/v064/print-3d.webp)

1. Pick the pose first, or make your own with [Pose the model](pose.md). The figure gets the pose
   you see.
2. Click **3D print...** or **Export for 3D Printing (.stl)...**
3. Type the height. **Size** shows how wide and deep it gets.
4. Pick your printer.
5. Click **Make the print**. It takes a few seconds to a minute.
6. Look at the figure: drag to turn it, scroll to zoom. Read the notes.
7. Click **Save .stl...**

| Choice | Does |
| --- | --- |
| **Height** | how tall the figure is, in millimetres, without its stand |
| **Position** | **Upright** stands a lying sword on its end |
| **Printer** | sets the smallest wall: 0.8 mm for resin, 1.2 mm for filament |
| **Smallest wall** | capes, hair and blades thinner than this are made this thick |
| **Stand** | a round or square plate. The feet go into it a little, so they hold. |
| **Loose pieces** | parts that touch nothing: join them with a small pin, leave them out, or keep them loose |
| **See-through parts** | veils, glass, ghosts and wings you can look through |
| **Glowing parts** | flames, auras and holograms |
| **Gap** | the room between the two files, if there are two |

## See-through and glowing parts

They are made solid, in the shape you see in the game. What shows more stands
out more, so you get the veins of a wing and the tongues of a flame. In the
picture they have another color.

**See-through parts** starts at **Automatic**. It makes two exceptions, and the
window tells you when it does:

- **A veil over a face is left out.** A solid one would hide the face. Wings and
  other see-through parts stay.
- **Glass with something inside gets its own file**, such as the glass of an
  hourglass. A solid one would hide the sand. Empty glass is just made solid.

You can pick something else. It then counts for all see-through parts:

- **Leave out**: they are not printed.
- **Make solid**: all of them, also a veil.
- **Separate file**: you get a second file, such as `sword-separate.stl`. Print it
  in clear or colored material. Load both files as one object in your slicer
  and they fit together.

**Glowing parts** start at **Make solid**.

## Good to know

- **Some parts are not printed.** Sparks, smoke and a soft shine have no clear
  shape. Many fires in the game are only sparks. The window says what is left
  out. Holes in lace, feathers and hair stay holes.
- **Glows can come and go.** Some weapons only glow in a move. Pick the move and
  stop it where you like it, then open the window.
- **Very small things get thick.** At 50 mm a sword on a belt is mostly wall. Make
  the figure taller for more detail.
- **The colors stay behind.** An `.stl` file only has a shape.
- **Your slicer adds supports.** Arms, capes and blades hang in the air. Turn
  supports on.
- To print without a weapon or a cape, take it off in Character Ripper first,
  or hide the part in the model viewer.
- **Cancel** stops it. Nothing is saved until you click **Save .stl...**

From the command line: [print-stl](../../cli/models.md#3d-printing).

**See also:** [Exporting](../exports.md).
