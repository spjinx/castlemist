# First run

The first time, Castlemist needs to learn about your game. The setup window
does it for you.

## Use the setup window

1. Start `castlemist.exe`. The setup window opens by itself while nothing is
   set up. If it doesn't, click **Help > Set up castlemist**.
2. It finds your Guild Wars 2 folder. If it can't, pick the folder yourself.
3. Click **Do everything**. Then wait.

It runs four steps. Each one shows **Done**, **Missing**, **Not open yet**,
**Stale**, **Running...** or **Failed**.

| Step | What it unlocks | Time |
| --- | --- | --- |
| Open `Gw2.dat` | textures, sounds, text | instant |
| Make the struct template | 3D models, maps, the Structure tab | about 1 minute |
| Build the index | the category tree, filters, real sizes | a while (faster on an SSD) |
| Content map and game names | the Name column, search by name | about 15 minutes |

You can keep browsing while it runs. Game names are optional: exports work
without them.

!!! tip "Close the game first"
    Castlemist only reads `Gw2.dat`, but the game changes it while patching.

[Set up Castlemist](../using/tools/setup.md) explains every button, and the
**Locations...** window for custom paths.

## Words you will see

| Word | Means |
| --- | --- |
| **Struct template** | `gw2_packfile.json`. A map of how the game's files are laid out, read from your `Gw2-64.exe`. Models and maps need it. |
| **Index** | `gw2_index.db`. A list of every file in the archive and what it is. |
| **Content map** | links between files and the game's items, skins and maps. |
| **Base ID** | a file's number in your `Gw2.dat`. It can change after a patch. |
| **File ID** | the number the game uses for a file. It stays the same. |

## If a step fails

- **Struct template failed:** make it with Ghidra instead. See
  [struct-template.md](https://github.com/spjinx/castlemist/blob/master/docs/struct-template.md),
  then click **Load JSON...** in the setup window.
- **Anything else:** see [Troubleshooting](../help/troubleshooting.md).

## By hand

Each step is also in the menus:

| Step | Menu |
| --- | --- |
| Open the archive | **File > Open .dat...** (Ctrl+O) |
| Struct template | **File > Load Struct JSON (gw2_packfile.json)...**, or [`gw2dat_cli gen-template`](../cli/template-index.md#make-the-struct-template) |
| Index | **File > Build Index DB from .dat...**, or [`gw2index`](../cli/template-index.md#build-the-index) |
| More game names (optional) | **Help > Download all game names** |

Save the index as `dumps\index\gw2_index.db` in the Castlemist folder, so it
opens by itself next time.

## Update the index

After a game patch, or with a new Castlemist, some lists say that the index is
old. Click **Update the index** there, or choose **File > Update the Index**. It
updates the index you have, in its place. You can go on working, and **Stop** at
the bottom of the window stops it. The old index works until the new one is
ready, and what you did so far is kept for the next time.

**Next:** [The main window](../using/main-window.md), or
[rip your character](../using/tools/character-ripper.md).
