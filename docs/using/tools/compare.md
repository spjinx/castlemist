# Compare two files

**Tools > Compare two files**

Look at two files side by side and see what is the same and what is not: two
look-alike models, two textures, two materials, or any two files.

![The Compare window: two models side by side, the facts on the right](../../assets/v064/compare.webp)

## Pick the two files

- In the main list, right-click a file and pick **Compare with...**. Then
  right-click the second one and pick **Compare with** and its name.
- Or type in the boxes on top of the window: a name, a number (base ID or file
  ID), or a chat link. Press Enter for the first hit.

The button in the middle swaps the two.

## Read the result

The line on top says it in plain words, such as **Same picture, other format**
or **3 of 214 fields differ**.

The right side lists the facts of both files. These signs mark a difference:

| Sign | Means |
| --- | --- |
| **≠** | the two differ |
| **◀** | only the left one has it |
| **▶** | only the right one has it |
| **↕** | it is at another place in the list |

## The tabs

| Tab | Shows |
| --- | --- |
| **3D** | both models. Turn or zoom one and the other goes along |
| **Picture** | both textures: side by side, with a wipe line, in turn, or only the difference |
| **Fields** | the values of both files, side by side |
| **Bytes** | the raw bytes of both files |

- **3D**: click a clip on the right side to play it on both models. Click a
  texture to open it in the main window.
- **Picture**: if the sizes differ, the larger one is made smaller first.
- **Fields**: **Changes only** hides what is the same. Entries in a list are
  matched by their ID or name if they have one.
- **Bytes**: bytes that were put in or taken out do not turn the rest into a
  change.

**F3** goes to the next difference, **Shift+F3** to the one before.

Large files take a moment. **Stop** ends the work, **Go on** starts it again.
