# Search and commands

## Search

The search box is at the top. Press Ctrl+F to jump to it.

| Type | Finds |
| --- | --- |
| a name, or part of one (`astralaria`, `20 slot`) | every file used by something with that name |
| a label inside a model (`bookshelf`) | models with a `~` [guess](names.md#guessed-names), after the real names |
| a profession (`mesmer`, `mesmer dueling`) | the pictures of its skills, traits and specializations |
| `gadget` | files used by things you can use or break, like chests and doors |
| a number (`477426`) | that base ID or file ID |
| a chat link (`[&CbAXAAA=]`) | the thing it names. See below |

Text that is only numbers searches by ID. Add a word to search by name.

### Paste a chat link

Copy a link in the game and paste it here. A line under the box says what it is,
like **Mithril Ingot · Item 19684**. Press **Enter** to open it in the window
that shows it best. The list of files stays as it is.

Name search works at once for about 49,000 files. More names can be downloaded.
See [Game names](names.md).

## Filters: find files by what they are

Click **Filters** beside the search box. Pick what you want to know, then a
number, or yes or no. The list follows at once.

![Models with at least 50,000 triangles that glow, the most triangles first](../assets/v064/filters.webp)

- **Add a filter** adds a line. A file has to fit every line.
- The filters work together with the search text and the category on the left.
- **Sort by** puts the highest first, like the models with the most triangles.
- Close the panel, and the filters stay as small labels over the list. Click
  the x on one to remove it. **Clear all** removes them all.

You only see filters that fit the category. Pick **All entries** to see all.

| For models | What is counted |
| --- | --- |
| Triangles, Vertices, Parts | what the model view shows, without the rough copies for far away |
| Longest side | the size in the file, in meters. The game can make it bigger or smaller |
| Materials, Bones | bones also count when they are in another file |
| Own clips | animations in the file itself, without the rest pose |
| Has clips | its own clips, or clips from another file |
| Has effects | particles, lights, trails or lightning in the file |
| Has parts that glow | a part with its own glow picture. A few models glow in another way, and are not found |
| Has a skeleton | more than one bone |
| Has blend shapes | shapes that can move, like a face |

| For pictures | What is counted |
| --- | --- |
| Longer side, Width, Height | in pixels |
| Format | how the picture is stored, like `DXT5` or `PNG` |

**File size** works for every file, in KB (1,024 KB is 1 MB).

Files without that fact are left out. A file of clips alone has no triangles,
so it is not in a list of models with few triangles. If files could not be
read, the panel says how many.

An index from an older version does not know these facts yet. The panel says
so. Click **Update the index** once. It asks nothing, and you can go on working
for the few minutes it takes. See
[Update the index](../get-started/first-run.md#update-the-index).

## The command palette

Press **Ctrl+K** (or **Help > Command palette...**). Type part of a command,
like `export`, `map` or `theme`, and press Enter. Every menu item is in it. It also knows the old menu names.

## Run a command-line command

Type `>` in the search box, or press **Ctrl+Shift+P**.

1. Pick a command, like `lookup`. A form opens.
2. The open archive, index, template and selected file are filled in for you.
3. Click **Run**. The result opens in the **Output** panel. **Run again**
   repeats it.

You can also type a whole line: `> gw2dat_cli lookup --file-id 1200313`.

Good to know:

- Only Castlemist's own commands run. Anything else is refused.
- A command that writes files gets a new folder under
  `Documents\Castlemist\command-output`. It asks before it writes over
  anything.
- JSON output shows as a tree you can fold. Paths in the output are links.

**Help > Command-line reference** lists every command, with its options and
an example to copy.

**See also:** [Command line](../cli/index.md).
