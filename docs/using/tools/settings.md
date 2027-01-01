# Themes and window

## Themes

**View > Theme: Dark**, **Light** or **Custom**.

- Dark is the default.
- **Theme: Choose Accent Color...** picks your own color. A bright color
  gets a light theme, and a dark one gets a dark theme.

## New versions

When a new version of Castlemist is out, a small line at the bottom of the
main window says so.

- **See what's new** opens its page in your browser.
- The **X** closes the line. That version is not mentioned again.

**Help > Settings** has the switch **Tell me when a new
version is out**. It is on at first. **Check now** asks right away.

| | |
| --- | --- |
| Asks | GitHub (`api.github.com`), once a day at most |
| Sends | nothing about you or your files: no key, no name, not even your version. Like any website you open, GitHub sees your internet address. |
| Downloads | nothing. You choose if and when to get the new version. |
| Switched off | never asks |

No internet? Then it says nothing and tries again another day. The classic
window never asks.

## Wiki pages

Pick an item, a skin, a book or a creature. If the official wiki has a page
about it, a **Wiki** button shows up beside the other buttons. Click it to open
the page in your browser.

![The Wiki button beside the other buttons](../../assets/v064/wiki-button.webp)

- It works in most lists, in **Game content**, in the **Object tree** and in the
  **Map window**. In the main window it shows for a map file.
- No button? Then the wiki has no page for it, or Castlemist is not sure which
  page is the right one.

**Help > Settings** has the switch **Look for wiki pages**. It is on at
first.

| | |
| --- | --- |
| Asks | the wiki (`wiki.guildwars2.com`), a moment after you pick a thing |
| Sends | the thing's number or its name. No key, no name of yours. Like any website, the wiki sees your internet address. |
| Keeps | the answers, in a small file on your PC, so it does not ask twice |
| Switched off | never asks, and shows no button |

## Missing names

Some names are locked in the game's files. When such a thing is on your screen,
Castlemist asks the game's website for its name.

**Help > Settings** has the switch **Look up missing names**. It is on at first.

| | |
| --- | --- |
| Asks | `api.guildwars2.com`, while you scroll or open a thing |
| Sends | the numbers of the things. No API key, no name of yours. Like any website, it sees your internet address. |
| Keeps | the names, in `content_names.tsv` beside the exe, so it does not ask twice |
| Switched off | never asks by itself. **Help > Download all game names** still works. |

## The classic window

Castlemist's main window is the new browser window. The older classic window
is still there.

- **Help > Use the classic window next time** switches to it.
- Or start `castlemist.exe --classic` for one time.
- In the classic window, **Side by side** shows every level of detail of a
  model in a row.
- In dark mode, the classic window's search box and tab strip stay light.

## Help menu

| Item | Does |
| --- | --- |
| **All windows** | every window as a card. See [The menus and the hotbar](../menus.md). |
| **Command palette...** (Ctrl+K) | find any command by typing |
| **Run a command** (Ctrl+Shift+P) | run a command-line command. See [Search and commands](../search.md). |
| **Command-line reference** | every command, with an example |
| **Command output** | the results of commands you ran |
| **Keyboard shortcuts** | every shortcut |
| **Short tour of Castlemist** | the main window in seven small steps. See [The short tour](../short-tour.md). |
| **Set up castlemist** | the game folder and the index. See [Set up Castlemist](setup.md). |
| **Data status** | is everything current? See [Data status](data-status.md). |
| **Download all game names** | more names, from the web. See [Game names](../names.md). |
| **Settings** | the switches for [new versions](#new-versions), [wiki pages](#wiki-pages) and [missing names](#missing-names). |
| **About Castlemist** (F1) | version and licences |

**See also:** [The main window](../main-window.md).
