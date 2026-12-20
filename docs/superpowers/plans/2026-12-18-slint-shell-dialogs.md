---
id: plan-slint-shell-dialogs
type: plan
title: "The Slint shell's dialogs and the preview pane's scroll bars (phase 3, 2026-12-18)"
topics:
  - tooling
  - engineering-decisions
status: active
---

# The shell's dialogs and the preview pane's scroll bars (phase 3, 2026-12-18)

A companion to `2026-12-18-slint-shell.md`. It covers three windows that were still classic Win32
popouts in the shell (Set up castlemist with its Locations editor, Data status, Decode Chat Link)
and the scroll bars of the preview pane.

## 1. The dialogs: a hidden classic dialog as the model

The classic dialogs hold a good deal of behaviour: the setup steps and their checks, what each
Data status row offers to fix, the decoder's resolve through the content map. None of it is forked.
In the shell each classic dialog is still created, but never shown, and a Slint window
(`src/shell/ui/dialogs.slint`, `src/shell/shell_dialogs.cpp`) stands in front of it:

- it reads every control of the hidden dialog (text, shown, enabled, checked, the colour its state
  is drawn in, a progress bar's position, the list's rows) ten times a second and after each click;
- a click is sent to the control it stands for, as `WM_COMMAND`/`BN_CLICKED`, posted so that what it
  starts (a file picker, a tool window) runs outside the Slint callback.

This is the pattern the viewer chrome already uses (P2.3), with one seam added to the classic code
(`src/ui/detail/dialog_host.h`, `include/castlemist/ui/shell_dialogs.h`):

| Classic code calls | Classic window | Shell |
|---|---|---|
| `present_dialog(d, hwnd)` | shows or raises the window | shows or raises the Slint window; the classic one stays hidden |
| `dialog_ask(d, ..., answer)` | `MessageBoxW`, then `answer` | a prompt drawn over the Slint window; `answer` runs when a button is clicked |
| `dialog_owner(d, hwnd)` | the dialog | the Slint window (owner of file pickers and tool windows) |
| `dialog_search(text)` | the classic search box | the shell's search box |
| `dialog_destroyed(d)` | nothing | hides the Slint window |

A message box blocks; a prompt in a Slint window cannot (a nested Win32 loop stops Slint's timers).
So what follows a question in `setup_wizard.cpp` is a continuation, in both modes.

The Locations editor is a modal `DialogBox` in the classic window. In the shell it is a page of the
setup window, backed by the same rows, checks and pickers (`shell::locations_*` in
`setup_locations.cpp`).

With `CASTLEMIST_SLINT_SHELL=OFF`, or `--classic`, no host is registered and every seam takes its
classic branch: the dialogs are the windows they were.

**The control map.** `dialog_controls(d)` lists every control of each classic dialog with the
element of `dialogs.slint` that stands for it: 29 for setup, 23 for Locations, 8 for Data status, 12
for the decoder, none without an element. `tests/test_ui_shell_dialogs.cpp` creates each classic
dialog hidden, walks its child windows and checks both directions, then checks that each named
element exists in `dialogs.slint`. A control added to a classic dialog fails the test until it is
mapped.

## 2. The preview pane's scroll bars

The text, hex, raw, structure, string-table and content-browser controls and the model's texture
strip are native child windows inside the shell's window. Slint cannot draw over a native child, so
a Slint scroll bar beside them was not possible without giving up part of their width and
re-implementing each control's scrolling.

Two ways to restyle the native bars were weighed:

- **Remove the native bar** (clear `WS_VSCROLL`, or trim it in `WM_NCCALCSIZE`) and drive the control
  from a bar of our own. List and tree views put the bar back whenever their content changes, and
  an edit recomputes it on every `WM_SETTEXT`, so this is a standing fight with each control.
- **Cover it.** The control keeps its bar; a small sibling window sits exactly over it
  (`GetScrollBarInfo`) and draws the shell's bar instead. Chosen: the control's own wheel, keyboard
  and range handling are untouched, and the cover only has to follow `GetScrollInfo`.

`src/ui/thin_scroll.cpp` is the cover: the control's background colour, a thin rounded thumb in
`Theme.thumb` / `Theme.thumb-hover` (the accent while held) that widens from 5 to 8 px under the
pointer, as `ScrollThumb` in `widgets.slint` does. A drag or a press on the track scrolls the
control by the message it understands: `LVM_SCROLL` for a list, `EM_LINESCROLL` for an edit's
lines, `WM_HSCROLL`/`WM_VSCROLL` with the position for the rest, and a registered message for the
hex view and the texture strip, whose own handlers read the tracking position of a native drag. The
result is checked and, where a control did not go there, stepped to by lines and pages.

`set_bare(true)` attaches the covers, so the classic window is unchanged.

The Slint panels of the pane (the model's Inspect controls, the Details inspector, the map's
summary) had no scroll bar. They use `PanelScroll` (`src/shell/ui/scrolling.slint`) now.

## 3. Screenshot tours

`CASTLEMIST_SHELL_TOUR=<dir>` with `CASTLEMIST_SHELL_TOUR_SET`:

| Set | Run with | Shows |
|---|---|---|
| `dialogs-first-run` | no dat, an empty working folder | the startup offer, Locations, Data status, the decoder, a running step, the close question, an index build and its cancel |
| `dialogs` | dat, index and template | everything set up; resolve through the content map, Open model, id->file |
| `scroll` | dat, index and template | every scrolling surface of the preview pane, with a log of what the wheel, Page Down and a drag did |

Each writes its PNGs and a `tour.txt` into the folder.

## 4. Left as it is

- The main window's own message boxes (for example "Cancelled after N rows" when an index build is
  cancelled) are still `MessageBoxW`.
- The list views inside the preview pane keep their stock header and grid lines, and the Structure
  tab its stock *Chunk* combo box.
- The decoder's *id->base* and *id->file* both fill the shell's one search box, which matches a
  number against base ids and file ids alike.
