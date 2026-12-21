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

## Everything else

- **Binaries** (DLL, EXE) and **Other** files show as hex.
- **Hex** and **Raw** tabs work on any file. See
  [The main window](../main-window.md#the-middle-tabs).
- **File > Open File (outside a .dat)...** previews a single file from disk.

**See also:** [Text and strings](text.md).
