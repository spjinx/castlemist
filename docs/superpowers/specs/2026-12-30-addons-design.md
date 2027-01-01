---
id: spec-2026-12-30-addons-design
type: spec
title: "Add-ons: viewers other people write"
topics:
  - tooling
  - engineering-decisions
status: active
---

# Add-ons: viewers other people write

Date: 2026-12-30. Goal: somebody else can write a viewer for a kind of file without changing
Castlemist, in any language, and nothing it does can take Castlemist down. How to write one:
[Make an add-on](../../addons.md).

## What it is

- An add-on is a folder with an `addon.json` and a program. It is a process of its own. No DLL is
  loaded, no port is opened, no script runs inside Castlemist.
- The folders lie in `addons/` in the folder of Castlemist's settings (`CASTLEMIST_KEY_DIR` when it
  is set, as for all settings). `addons.json` beside it has the switches.
- For a file an add-on is for, its name is a button above the viewer. A click starts it: request in,
  answer out, folder deleted. Castlemist's own viewers show the answer.

| Part | Where |
| --- | --- |
| reading addon.json, the switches, the run, the answer | `src/addon` (`castlemist::addon`), no window |
| starting a program without a shell, in a job object | `src/core/process_run.cpp`, shared with the Command Line window |
| the controller | `src/ui/shell_addons.cpp` |
| the two windows | `src/shell/addons_window.cpp`, `src/shell/ui/addons.slint` |
| `gw2dat_cli addons` | `tools/gw2dat_cli/main.cpp` |

## A run

1. A new folder `castlemist-addons/run-<random>` in the user's temp folder.
2. The add-on's folder is copied into it. The SHA-256 of all its files is made from the bytes that
   are copied. Another one than the user switched on: nothing starts, and the add-on is off.
3. `file.bin` and `request.json` are written, `answer/` and `temp/` made.
4. The program starts from its full path with a list of arguments, below normal priority.
5. Its job ends it and all it started: at the end, at the time limit, at Stop, when it wrote too
   much, and when Castlemist itself ends.
6. Files of `answer/` with a known ending are read. The folder is deleted; a link in it is removed,
   never what it points at. Folders a crash left behind go after a day.

## What is safe, and what is not

**Held back by Castlemist**

- Off until the user switches it on, one by one, with the warning on show.
- Every file of the folder counts for the fingerprint, not only the program: a script loads others.
- It is given one file. It is not told where the archive, the settings or the add-on's own folder
  are. Its environment is made from a short list of names, so nothing of `CASTLEMIST_*` or `GW2_*`
  is in it, and no profile folder.
- The answer is untrusted: no path is read from it, links and hard links are refused by handle,
  every size has a limit, every offset of a `.glb` is checked, texts lose their control characters,
  no link is opened.

**Not held back: it runs with the user's rights**

- It can read and change every file the user can, among them the archive and the settings, if it
  looks for them. It can use the internet.
- It can ask another program of Windows to start something outside its job. So the limits stop a
  broken add-on, not an evil one.
- The Python, Node, Java or .NET it runs with is the one on the PC. That one has no fingerprint.
- The path of its folder has the user's Windows name in it.

A real sandbox (an AppContainer) would close most of this, but Python and Node do not start in one
without changing rights on their folders. That is left for later.

## Left out

- Settings of an add-on, a list of add-ons to download, updates.
- Answers while it still runs, buttons in an answer, sounds.
- More than one file for a run: an add-on that needs a second file of the archive can not ask for it.
