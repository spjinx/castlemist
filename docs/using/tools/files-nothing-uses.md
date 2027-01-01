# Files nothing uses

**Tools > Files nothing uses**

Finds the files in `Gw2.dat` that no other file uses: forgotten models,
pictures and sounds, and things that may never have been in the game.

1. Press **Look for them**. Castlemist reads every file once. This takes
   1 to 5 minutes. You can go on working, or press **Cancel**.
2. Click a tab, like **Models**.
3. Click a file to see it. For a sound, press **Play**.
4. Double-click the file to open it in the main window.

The list is kept. The next time it opens in a few seconds. After a game update you
make it again.

| Part | Does |
| --- | --- |
| **Tabs** | show one kind: models, effects, pictures, sounds and more, with counts |
| **Name, type or file ID** | finds a file in the list |
| **Arrow in front of a file** | shows the files that only this file uses, like the pictures of a model |
| **Size** and **File ID** | click a title to sort by it. The size counts the files under it too |
| **Manifests** | the [lists](manifests.md) the game loads this file with |
| **Look again** | reads every file again |
| **Save the list...** | writes the files you see to a table (`.csv`) or a text file |

## What the list means

**Nothing we can read uses these files.** That does not mean the game never
uses them. The game's server can ask for a file by its number, and we cannot
see that. So things the server puts on a map, like reward chests, turrets and
siege weapons, are in the list too.

Being in a load list is not a use. Those lists name every file in `Gw2.dat`.

## Good to know

- The list needs an index of `Gw2.dat`.
- Castlemist also reads the game's program, `Gw2-64.exe`, as a file. The program
  asks for some files itself, like buttons and web pages. It is never started.
  If it is not beside `Gw2.dat`, the list is longer, and the window says so.
- The game has a few small web windows, like the one for books. Their files count
  as used.
- Some files only use each other, in a ring. They stand together.
- A name with `~` in front is a guess.

**See also:** [Command line: files nothing uses](../../cli/lookup.md#which-files-does-nothing-use).
