# Text and strings

Text files are under **Texts** in the tree.

## String tables

The game's text, in each language: English, French, German, Spanish,
Chinese and Korean.

![An English string table. Encrypted strings are marked.](../../assets/v064/strings.webp)

Some strings are encrypted. Castlemist marks them, instead of showing them as
junk. To read them you need string keys (advanced): see
[generating-data.md](https://github.com/spjinx/castlemist/blob/master/docs/generating-data.md#3-string-keys--textkeyscsv-and-strs_textbasecsv),
then **File > Load String Keys (textkeys.csv)...**.

## Text files

HTML, CSS, JavaScript, JSON, XML, ActionScript, PHP, documentation, licences
and plain text. The text viewer works out what a file is from what is in it, and
shows the name at the top, next to **Highlight**.

| File | What gets a color |
|---|---|
| ActionScript, JavaScript, PHP | keywords, strings, numbers, comments, calls |
| CSS | selectors, properties, values, comments |
| HTML, XML | tags, attributes, comments; also the CSS, JavaScript and PHP inside a page |
| JSON | keys, strings, numbers |
| Documentation | headings, list marks, code, links |
| Licences | titles and links |
| Plain text | links |

- Turn **Highlight** off to see the text in one color. It is grayed out when
  the text has nothing to color.
- Turn **Wrap lines** on to read a file that is one very long line.
- Drag to select, double-click for a word, **Ctrl+A** for all of it, **Ctrl+C**
  to copy.
- A text over 5 million characters is cut there. The viewer says so.

To search in the text, click it and press **Ctrl+F**, or click the magnifier.
Type a word, and every match is marked.

| Do | Key |
| --- | --- |
| Next match | Enter or F3 |
| Match before | Shift+Enter or Shift+F3 |
| Match case | Alt+C |
| Whole word | Alt+W |
| Close the search | Esc |

## Text packs

The text manifest, voice table, variants and passwords. These tie text to
voice lines. See [Command line: sound and text](../../cli/audio-text.md).
To find a line by its words and hear it, open **[Spoken lines](../tools/spoken-lines.md)**.

The voice table and the variants show who says each line:

- **Player character (human female)**: a line your own character says, in that race and sex.
- **A name**, or **Name (Creature 123)**: the game data names the speaker. Most names need string keys to read.
- **Name is encrypted (charr male, voice 41)**: there is a name, but it can't be read yet. The voice is still shown.
- **Speaker not named (human female, voice 40)**: the data gives only the voice.
- **More than one speaker**: the data gives the line to speakers with different names.
- **No speaker link in the game data**: nothing in the game files says who speaks it.

Click **Known speakers only** to list just the lines that show who speaks. The number on the button is how many there are.

To list every line of one voice, search for the word `voice` and its number. For example, `voice 344` lists the lines of the human female player voice. The number must match in full: `voice 40` does not find voice 400.

Some variant lines say **No sound**. Many are lines only one race says, so the other races have no recording.

## The EULA

The game's licence text.

**See also:** [Game content](content.md).
