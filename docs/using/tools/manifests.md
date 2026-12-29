# Manifests

**Tools > Manifests (the game's load lists)...**

Shows which files the game loads together. The game keeps about 300 lists,
like `Global`, `Ui`, `Audio` and one for each map.

![The Manifests window with the group Global open and a model picked](../../assets/v063/manifests.png)

| Part | Does |
| --- | --- |
| **Left list** | every group, with its number of files and its size |
| **Find a group or a map** | finds a group by its name or map, or the groups that have a file ID |
| **Tabs** | show one kind: models, textures, sounds, maps and more, with counts |
| **Name, file ID or asset ID** | finds a file in the group |
| **Right side** | the file you picked, and the groups it is in |

1. Click a group on the left.
2. Click a tab, like **Models**.
3. Click a file to see it. For a sound, press **Play**.
4. Double-click the file to open it in the main window.

Click a column's title to sort by it.

## Which groups is this file in?

Right-click a file in the main list and pick **In which manifests?**.

## Larger pictures

Some textures have a second, larger file. **Open the larger version** opens it.

## Search by one kind of ID

A plain number finds every ID that starts with it. To find one exact ID, put
its kind in front: `file:2892432`, `asset:81639` or `base:402651`.

## Good to know

- The lists come from the game's own file `Local.dat`. Castlemist looks in
  `%APPDATA%\Guild Wars 2`. If yours is somewhere else, choose it in the window.
- Castlemist reads only the lists. It never reads your account or your
  settings from that file, and never changes it.
- If the file cannot be opened, close the game and press **Read again**.
- **Language pack not installed** means the game knows these files, but you
  play in another language, so they are not on your PC.
- Gray files are not in your `Gw2.dat`. The row says why.
- A map group shows the map's name only when the group has that map's own file.
- A name with `~` in front is a guess.

**See also:** [Command line: load lists](../../cli/lookup.md#which-files-does-the-game-load-together).
