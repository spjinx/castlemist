# Game content

## The content database (cntc)

The game's list of items, skins, maps, outfits, skills and more.

1. Pick a **type** (Item, Skin, Map...). The number beside it says how many
   there are. A type we have no name for shows its number. **(?)** means the
   name is our best guess.
2. Pick an **object**. Search by name, ID or text. Click **By ID** to sort by
   name.
3. Read its **fields**: a skill's range, an item's level, a recipe's
   ingredients. Click a long text to read all of it. **Locked** means we cannot
   read that text yet. Parts nobody understands yet are at the end, in gray.

**Blue** values are links:

- A file opens in its own viewer, just as if you picked it in the main list. A
  model gets all the model views. A sound script gets the player.
- Another object opens right here.

**Back** takes you to where you were, with the same search and scroll.

The game splits its content into many files. You see the file you picked first.
Click **This file** to show **All files**. The rest load in the background.
This uses about half a gigabyte of memory, which is freed two minutes after you
leave. Links between files need an index: use **File > Build Index DB from .dat...** once.

You can also show the database as XML, and save it with **Save the content
database as XML...** (in the [command palette](../search.md#the-command-palette)).

Most names come from the game file. The optional [names download](../names.md)
adds more.

### Tooltips

Pick a skill, a buff, a trait or an item. The **Tooltip** card shows what the
game says about it: the text, damage, healing, times, range and recharge. No
internet is needed.

- **PvE**, **PvP** and **WvW** change the game mode. A line with a small mark is
  not the same in PvE. Point at it to see the PvE line.
- **Your numbers** are Power, Healing Power and Condition Damage. Type your own,
  and the damage and healing change with them. They last until you close
  Castlemist. The boxes only show when a line needs them.
- **Copy text** copies the whole tooltip.
- Click **Tooltip** to fold the card away.

The damage is for a level 80 character without a weapon in hand and a normal
foe, as the game shows it in town. A name the game hides shows its number.

You also find the card in the object tree, and in
[All chat links](../tools/all-chat-links.md).

### The object tree

The **Object tree** shows every object in the game's own folders. Open it with
the **Object tree** button above the game content viewer, or type "object tree" in
the [command palette](../search.md#the-command-palette). The first time, it
reads for a few seconds.

| To do this | Do this |
| --- | --- |
| Open or close a folder | Double-click it, click its arrow, or press Right or Left |
| Find a type | Type a word or a number in the **Type** box, like `Skill` or `64` |
| Find a name | Type part of it in the **Name** box |
| Hide what has no known name | Pick **Known folders** or **Known names** |
| See more about an object | Click it |
| Open a file it uses | Click the file in the object's details |

The number next to a folder is how many objects are in it. Some objects are
parts of another object. Click the arrow next to the big object to see its
parts.

The game keeps most names only as a short code. A name in *slanted* gray, like
`~d2k9M`, is a code and not a real name. Some types only have a number, like
`Type 169`. **(?)** after a type's name means it is our best guess.

**From a file to its objects:** pick a file in the main list, then type "content
objects" in the command palette. Once the tree has been read, files that an
object uses also get a **Show in object tree** button.

## The content portal (prlt)

The **Game Content Portal** file is under **Manifests**. It lists what the
game loads for each map.

| Part | Shows |
| --- | --- |
| **Maps** | every map, with its links to other maps |
| **Start points** | where you can enter a map |
| **Models** | the models the game loads for the start point you pick |

![The content portal: maps, start points and the models they load](../../assets/v064/portal.webp)

Click a file ID to open it.

## Model collision table (cmaC)

The **Model Collision** file is under **Manifests**. It lists every model that
has a collision shape.

| Column | Shows |
| --- | --- |
| **Asset** and **Folder** | the model's file name and where the game's makers kept it |
| **Model** | the model's file ID |
| **Type** | what kind of model it is, like static or animated |
| **Collision** | the collision file's ID |

It needs the struct template.

- Click a file ID to open that file.
- Type in the box to search by path, type or file ID.
- Click a column heading to sort. Click again to flip the order.

**See also:** [Game names](../names.md),
[Chat links](../tools/chat-links.md),
[Command line: users](../../cli/lookup.md#what-uses-a-file).
