# Search and commands

## Search

The search box is at the top. Press Ctrl+F to jump to it.

| Type | Finds |
| --- | --- |
| a name, or part of one (`astralaria`, `20 slot`) | every file used by something with that name |
| a label inside a model (`bookshelf`) | models with a `~` [guess](names.md#guessed-names), after the real names |
| a profession (`mesmer`, `mesmer dueling`) | the pictures of its skills, traits and specializations |
| a number (`477426`) | that base ID or file ID |

Text that is only numbers searches by ID. Add a word to search by name.

Name search works at once for about 49,000 files. More names can be downloaded.
See [Game names](names.md).

## The command palette

Press **Ctrl+K** (or **Help > Command palette...**). Type part of a command,
like `export`, `map` or `theme`, and press Enter. Every menu item is in it.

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
