# Web and other files

## The in-game browser's files

The game has a small web browser inside it. Its files are under
**Web browser** in the tree.

| File | Viewer shows |
| --- | --- |
| Resource packs | the pictures and texts inside. Click one to open it. |
| Flash movies | the movie's size, stage and what is inside |
| ICU data | the language data inside |
| V8 snapshots | what the snapshot holds |

![A resource pack: its files by kind, with one picture open](../../assets/v060/web-formats.png)

Resource packs show the first frame of AVIF images. Text filters use the same
names as the rest of the browser. Look under **xml** for SVG and **plain** for
unformatted text.

## Fonts

Fonts are under **Fonts**: TrueType, WOFF, EOT and the game's bitmap fonts.

| File | Viewer shows |
| --- | --- |
| TrueType, WOFF, EOT | the font's name and its own copyright note, a line of text at five sizes, and every character with its code |
| Font table (AFNT) | the game's own bitmap fonts: your text in any of them, and the letters of each range |
| Glyph pages | the glyphs of one range, a page at a time, and which fonts use them |

Type your own text in the **Sample text** box. A character the font does not
have shows as an empty box. Text is drawn letter by letter from left to right, so
Arabic and Hebrew do not look as they should. The font is never installed on your
PC.

### Your text in a game font

1. Open **Fonts > Bitmap > Font table (AFNT)**.
2. Pick a font on the left. **Cell** is its size in pixels.
3. Type in the box. Press Enter for a new line.
4. **Save PNG** saves the picture: white letters on a clear background.

A letter the font does not have shows as an empty box, and the page counts them.
To see the letters of a range, click the range in the list. **Text** brings your
text back. **Open** opens the range's glyph file.

The game does not store the space between letters, so it can differ a little from
what you see in the game.

### Glyph pages

On a glyph page, the arrows change the page. **Save page** saves what you see
as a PNG. **Save all** saves every page into a folder. Export still gives you
the original file.

## Everything else

- **Binaries** (DLL, EXE) and **Other** files show as hex.
- **Hex** and **Raw** tabs work on any file. See
  [The main window](../main-window.md#the-middle-tabs).
- **File > Open File (outside a .dat)...** previews a single file from disk.

**See also:** [Text and strings](text.md).
