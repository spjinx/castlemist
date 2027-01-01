# What's new in the update

**Tools > What's new in the update**

Shows what a game update added, changed or took away.

| Part | Does |
| --- | --- |
| **Update of** | picks a game update by the day Castlemist first saw it |
| **All, New, Changed, Gone** | shows one sort of change |
| **Kind** | skins, items, models, textures, maps, sounds, text and other files, with counts |
| **List** | each entry with a small picture, its name and its size |
| **Right side** | the entry you picked, before and now |

1. Click an entry in the list.
2. Look at **Before** and **Now** on the right.
3. Click **Open in the viewer**, or double-click the entry, to open it.

## The first time

Castlemist compares two versions of the game. The first version it sees is the
start, so the list is empty. After the next game update, build the index again
when Castlemist asks. The list then fills by itself.

- Skins and items need one more update than files if you used an older
  Castlemist before.
- If you skip some game updates, the list covers all of them together.

## What changed on a map

Pick a map that changed. One line says what is different, like "41 props new,
3 gone, ground changed in 2 places". **Show on the map** opens the
[Map Window](map-window.md#changes) and shows you where.

For this, Castlemist writes down what every map is like. It does that in the
background after you open or build the index. The first time takes a minute or
two. Changes show from the next game update on.

## Old pictures

The game does not keep old files. Often the old bytes are still in `Gw2.dat`
for a while. If they are, you see the old picture next to the new one. If they
are gone, you see the old size and type.

## Good to know

- A file that only moved inside `Gw2.dat` is not in the list.
- A name with `~` in front is a guess.
- Some skins and items have no name because the game keeps their text locked.
  They show their number.
- The history is a small file next to the index: `gw2_index.db.history.db`.
  Keep it. Without it the list starts over. What the maps were like is in
  `gw2_index.db.mapnotes.db`, about 30 MB.

**See also:** [Data status](data-status.md),
[Command line: changes between patches](../../cli/template-index.md#track-changes-between-patches).
