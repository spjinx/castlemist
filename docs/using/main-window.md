# The main window

```
+-----------------------------------------------------------------------+
| menus                 search box                                      |
| hotbar: the windows you use most                                      |
+-----------+----------------+--------------------------+---------------+
| category  | file list      | Preview Structure Hex Raw| Inspect       |
| tree      | Name  Base ID  |                          | Details       |
|           | Type  Size     |   the file you clicked   |               |
+-----------+----------------+--------------------------+---------------+
| status bar                                        Data: up to date    |
+-----------------------------------------------------------------------+
```

Drag the lines between the panes to resize them.

New here? Take [the short tour](short-tour.md). The menus and the row under them have
[their own page](menus.md).

![The main window with a model open and game names in the list](../assets/v064/main-window.webp)

## The category tree (left)

The game's files, sorted into groups: Models, Textures, Maps, Sounds, Texts,
Shaders, Cinematics and more. **Materials** lists what models wear. Each group has its own icon. Click a group to
list its files. It needs the
[index](../get-started/first-run.md).

## The file list

One row per file.

| Column | Means |
| --- | --- |
| **Name** | the game name of what uses the file. See [Game names](names.md). |
| **Base ID** | the file's number in your `Gw2.dat` |
| **Type** | what kind of file it is |
| **Size** | how big it is |

A star before a name marks a [favorite](tools/favorites.md). Right-click a row, or
press Ctrl+D, to add or remove one. **Favorites** in the category tree lists them.

Click a column header to sort. Click again to flip the order. Arrow keys move,
Enter opens.

## The middle

While no file is picked, the middle shows [all windows](menus.md#all-windows). Click a
file and it shows here, with four tabs:

| Tab | Shows | Key |
| --- | --- | --- |
| **Preview** | the file itself: a model, picture, sound, map... See [Viewers](viewers/index.md). | Ctrl+1 |
| **Structure** | the file's fields, named (needs the struct template) | Ctrl+2 |
| **Hex** | the bytes after unpacking | Ctrl+3 |
| **Raw** | the bytes as stored | Ctrl+4 |

A file Castlemist can't preview shows its bytes instead of an error.

## The side panel (right)

- **Details:** everything known about the file: the archive record, what
  the index saw, model details, and **Game content**. Game content lists every
  item, skin, map or skill that uses this file, with its
  [chat link](tools/chat-links.md). Each section has a copy button.
- **Inspect** (models and animations only): the model's controls, like
  lighting, submeshes, LOD and textures. See [Models](viewers/models.md).

## The status bar

It shows what Castlemist is doing. On the right, **Data: up to date** or
**Data: 2 stale**. Click it to open [Data status](tools/data-status.md).

When a new version of Castlemist is out, a small line here says so. See
[New versions](tools/settings.md#new-versions).

## Opening another Gw2.dat

- **File > Open .dat...** opens another file, or the same one after a game update.
- Castlemist finds the index of that file by itself, if there is one. Without an
  index, build one with **File > Build Index DB**.
- Open tools show the new file. Your search text and what you picked stay, if the
  new file has them. A tool that cannot show anything says what it needs.
- A map that is not in the new file stays on show. The window says so.

## Moving around

| Do | Key |
| --- | --- |
| Go back / forward | Alt+Left / Alt+Right |
| Search | Ctrl+F |
| Add to Favorites, or take out | Ctrl+D |
| Search in a text file | click the text, then Ctrl+F |
| Command palette | Ctrl+K |
| Open a map in the Map Window | Ctrl+M |
| The menus | F10 |
| All shortcuts | **Help > Keyboard shortcuts** |

**See also:** [Search and commands](search.md), [Themes and window](tools/settings.md).
