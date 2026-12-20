---
id: plan-slint-shell-popups
type: plan
title: "The Slint shell's popups and the preview pane's stock controls (phase 3, 2026-12-18)"
topics:
  - tooling
  - engineering-decisions
status: active
---

# The shell's popups and the preview pane's stock controls (phase 3, 2026-12-18)

A companion to `2026-12-18-slint-shell.md`. It covers the seven windows that were still classic
popouts in the shell (Texture Gallery, Materials, Dyes, UV map, the atlas bake's material
selection, the skybox export preview, the token / filename-bytes decoder), the message boxes of
the main window that ask nothing, and the stock controls left in the preview pane.

With `CASTLEMIST_SLINT_SHELL=OFF`, or with `--classic`, nothing here runs: no host is registered
and every popup is the window it always was.

## 1. A hidden classic window as the model

Each classic popup keeps its code and its state. In the shell its window is still created, but
never shown, and a Slint window stands in front of it (`src/shell/ui/popups.slint`,
`gallery.slint`, `materials.slint`; `src/shell/shell_popups*.cpp`):

- it reads the hidden window's controls (text, shown, enabled, checked, a combo's items, a track
  bar's position) ten times a second and after each action;
- a click, a typed text, a chosen item or a moved slider is sent to the control it stands for, with
  the notification the control itself would send (`BN_CLICKED`, `EN_CHANGE`, `CBN_SELCHANGE`,
  `WM_HSCROLL`).

The seam is `include/castlemist/ui/shell_popups.h` (what the shell reads and calls) and
`src/ui/detail/popup_host.h` (what the classic code calls):

| Classic code calls | Classic window | Shell |
|---|---|---|
| `present_in_shell(p, hwnd)` | returns false: the caller shows or raises its window | registers `hwnd` as the model, shows or raises the Slint window |
| `popup_gone(p)` | nothing | hides the Slint window |
| `popup_owner(p, hwnd)` | the popup | the Slint window (owner of folder and file pickers) |
| `popup_notice(owner, text, caption, type)` | `MessageBoxW` | the shell's own notice, when `type` is OK-only |
| `post_popup_call(fn)` | runs `fn` on the loop's next turn | the same |

A control is addressed by a key: its dialog id, or `-n` for the n-th child without an id, in the
order the classic code creates them. `popup_controls(p)` lists every control of a popup with the
element of the `.slint` file that stands for it (or why it has none).

What a classic popup paints itself is offered as plain data rather than as a control: the bake's
checked rows, the composed sky preview, the UV plot at the size the Slint window asks for, the dye
swatches and the grid of dyes, the gallery's cells with their thumbnails.

## 2. The two modal popups are continuations

The bake's material selection and the skybox preview ran a message loop of their own. A nested
Win32 loop stops Slint's timers, so in the shell they return at once and what followed them is a
continuation: `begin_bake_select(owner, model, then)` and `begin_sky_ground_preview(owner, in,
then)`. The shell's main window is disabled while the question is open, as an owner of a modal
window is. `src/ui/file_ops.cpp` holds the continuations; the classic path calls the same code
after its own modal loop.

## 3. The Texture Gallery

The gallery's list can hold several hundred thousand entries, so the Slint grid is virtual: only
the rows on show exist, quantised to whole rows, and the classic gallery is told which cells are
wanted (`gallery_want`) so it decodes those first. The thumbnails are the classic gallery's own
cache; the shell keeps up to 900 of them as Slint images, dropping the quarter used longest ago.
The view stays on its first entry when the list changes under it (`gallery_kept_position`).
Selection, Shift and Ctrl clicks, Ctrl+A / Ctrl+C / Ctrl+E and Esc go to the classic code
(`gallery_click`, `gallery_key`). A click still shows the texture in the preview pane.

## 4. Materials

The classic Materials window is Dear ImGui in a D3D11 window of its own: it has no controls to
read. The shell's window draws from a view-model over the same session
(`include/castlemist/ui/shell_materials.h`, `src/ui/shell_materials.cpp`): the slots, the inspector
of the selected material, the browser of materials and textures seen this session. Each function
does what the classic control of the same name does; the session, the edits, the thumbnails and
the save format are the classic ones. `materials_controls()` maps each ImGui call to its element.

What differs in feel: ImGui's hover tooltips are a status line at the bottom of the window, and
drag-and-drop is done by the Slint window (a geometric hit test on the slot and texture rows).

## 5. Notices

A `MessageBoxW` of the main window with only an OK button is now `popup_notice`: in the shell a
small Slint window with the message, queued when several come at once. Message boxes that ask a
question (four in `file_ops.cpp`) and the D3D start-up failures in `window_proc.cpp` are still
`MessageBoxW`. `cm/slint-dialogs` adds `dialog_ask` for questions inside a dialog; once both
branches are merged the four questions can use the same prompt.

## 6. The preview pane's stock controls

`src/ui/shell_pane_theme.cpp`, called after `refresh_theme` only when the classic window is the
shell's embedded pane:

- list views (the content browser's three lists): no grid lines, no sunken edge, and a header
  drawn in the palette through `NM_CUSTOMDRAW` (the themed header stays white under
  `DarkMode_Explorer` on most builds);
- the Structure tab's Chunk list: its closed box is painted in the palette (a themed drop-down
  list ignores `WM_CTLCOLOR*` for it); the list it drops is a list box and takes the palette;
- the tree, the texture list and the hex view lose their sunken edge; edits keep theirs;
- splitters are the pane's background with a hairline instead of the system's shadow grey.

The scroll bars of these controls are still the system's; `cm/slint-dialogs` covers them with thin
ones (`thin_scroll.cpp`), which applies to these controls once merged.

## 7. Tests and the tour

`tests/test_ui_shell_popups.cpp` (in `cm_test_ui`, data-free, no window shown):

- every element a control map names exists in `src/shell/ui/*.slint`;
- the token decoder, the bake selection and the UV map are created hidden over a recording host and
  their children checked against the map both ways; typing, clicks, the bake's continuation and
  closing are exercised;
- the gallery, the sky preview and Dyes cannot exist in a test (they need an archive, or the
  application's state): their maps are checked against the calls that create their controls;
- Materials: its map against the ImGui calls of `material_dialog.cpp`, both ways;
- with no host registered nothing is hosted.

`CASTLEMIST_SHELL_TOUR_SET=popups` with `CASTLEMIST_SHELL_TOUR=<dir>` runs the screenshot tour of
`src/shell/shell_tour_popups.cpp` on the data that is open: each popup, its controls as the map
names them with the live count, and the pane's Structure tab, texture list and content browser.
`CASTLEMIST_SHELL_TOUR_MODEL`, `_ARMOR` and `_MAP` take a base id each;
`CASTLEMIST_SHELL_TOUR_ONLY=pane` runs the pane's three shots alone.

## 8. Left

- The per-submesh texture list, the content browser's own lists and search, the star view's
  toolbar and the string table / cinematic / text viewers are still native controls, now in the
  palette. Porting them to Slint is the rest of "Left for phase 3" in the shell plan.
- The four question message boxes and the D3D start-up boxes (section 5).
- The drop-down of the Chunk list and the scroll bars are the system's.
