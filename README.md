<img src="docs/assets/logo.png" width="120" align="right" alt="">

# castlemist

An explorer for the Guild Wars 2 `.dat` archive. Browse the MFT, decode the
formats inside it, and preview textures, models, maps, audio and video without
launching the game. This fork also adds a **Character Ripper**: it fetches a
character through the official GW2 API and rebuilds it from your own Gw2.dat as
a rigged, dyed model, ready for Blender or VRChat.

Win32 + Direct3D 11, C++20, built with MinGW-w64.

**User guide:** [spjinx.github.io/castlemist](https://spjinx.github.io/castlemist/):
install, first run, using the app, and Unity and VRChat.

> **Credits.** castlemist was created by **Ridwan Hidayatullah**
> ([R-Hidayatullah/castlemist](https://github.com/R-Hidayatullah/castlemist)).
> He wrote the archive explorer, the format decoders, the renderers and the
> reverse-engineering notes this is all built on. This repository is
> [Shelby Jenkins](https://github.com/spjinx)'s fork, which adds the Character
> Ripper, the VRChat export, glTF export, and game names and chat links in the
> browser. See [What came from where](#what-came-from-where).

![castlemist's main window with the Astralaria model open and game names in the file list](docs/assets/screenshot-main-window.png)

The Astralaria skin model in the main window. Files that the game names show
that name in the list (Machined Axe, Plated Axe, ...); a grey `~` marks a
guessed name.

## Install (prebuilt release)

1. Download `castlemist-v0.6.0-windows-x64.zip` from the
   [Releases page](https://github.com/spjinx/castlemist/releases).
2. Unzip it anywhere you can write to (your Documents or `C:\castlemist`, not
   `Program Files`). castlemist keeps its caches beside `castlemist.exe`.
3. Run `castlemist.exe`. There is no installer and nothing to uninstall: delete
   the folder to remove it.

**You need:**

- Windows 10 or 11, 64-bit, and a graphics card with Direct3D 11.
- Your own Guild Wars 2 install. castlemist reads its `Gw2.dat` and ships none
  of the game's files.
- Optional: a GW2 API key (scopes `account`, `characters`, `builds`) for the
  Character Ripper; [Blender](https://www.blender.org/) 4.x for the VRChat and
  world `.fbx` exports; Unity with the Castlemist package to import worlds and
  avatars. The package is in `tools/unity` of the release zip, from 0.6 on.
  [docs/unity/](docs/unity/README.md) shows how.

Cinematics play through the `bink2w64.dll` from your own Guild Wars 2 install;
castlemist ships no Bink files. [Cinematics](docs/using/viewers/cinematics.md#videos-bink)
says how to get it out of your `Gw2.dat`.

**First run:**

Open **Tools > Set up castlemist...** to pick your game folder, generate the
struct template, build the index, and download game names. **Locations...**
lets you choose custom paths for the template, index, and Blender.

Builds without the setup window can open the archive and build the index
from the **File** menu. See [docs/struct-template.md](docs/struct-template.md)
for the manual Ghidra and IDA workflows.

[docs/get-started/](docs/get-started/index.md) walks through each step, and
[docs/release-notes/v0.6.0.md](docs/release-notes/v0.6.0.md) lists what is new.
For Unity and VRChat, read [docs/unity/](docs/unity/README.md).

## Character Ripper *(fork)*

![The Character Ripper dialog](docs/assets/screenshot-ripper.png)

**Tools > Character Ripper...** takes a GW2 API key (scopes `account`,
`characters` and `builds`), lists your characters, and resolves what one is
wearing to skins, dyes and dat files. From there:

- **Export pieces...** writes each armor piece, weapon and back item as its own
  race-correct, dyed `.glb`.
- **Export character...** assembles the whole character onto one skeleton as a
  single rigged, upright `.glb`. This covers the body, armor, the weapon kit on
  its holsters, undergarments, and cloth such as hair fronds, capes and skirt
  tails.
- **Edit look...** sets face, hair style, ears, skin pattern and every colour
  from the game's own palettes. It shows picture grids for each choice, has the
  face-detail sliders (exported as blend shapes) and supports physiques.
- **Export for VRChat...** builds a humanoid avatar FBX through Blender. Body,
  hair and armor get their own materials, and skin and hair alpha become
  cut-outs.

![Edit look](docs/assets/screenshot-look.png)

API keys are stored locally, encrypted for your Windows account, and sent only
to `api.guildwars2.com`. Everything the model is built from comes from your own
Gw2.dat.

## Game names and chat links *(fork)*

The dat addresses everything by file id, but the game and the API use item,
skin and map ids. castlemist bridges the two through the game's content
datastore (cntc), in both directions:

- **Info panel > Game content:** the items, skins, outfits, mount skins, maps,
  achievements and skills that use the selected file. Each one comes with its
  name, its chat link and the items that unlock it.
- **File list > Name column:** every file that something in the game uses shows
  that thing's name. `(+N)` means N more objects share it. Sort by it to browse
  the archive A–Z.
- **Search by name:** type a name (anything that isn't just digits) into the
  search box. The list narrows to every file used by something whose name
  contains it, combined with the index's type and container filters.
- **Content browser:** Name and API id columns for every content object.
- **Tools > Decode Chat Link...** goes the other way: paste a link and jump to
  its assets.

![Names in the content browser](docs/assets/screenshot-content-names.png)

Names come from the public GW2 API, which needs no key, and are cached in
`content_names.tsv` beside the exe. **Tools > Download all game names**
downloads every name at once: about 168,000 objects, paced under the API's rate
limit, which takes a while the first time. Building an index runs it
automatically. After that, browsing and searching never wait on the network.
Without it, names are fetched for the rows you scroll to.

### Guessed names

Most models are not the asset of anything the API names, so their Name cell
would stay blank. castlemist guesses one from what the file itself says and
shows it in grey with a `~`, so it never passes for a real name:

- an artist's material or mesh label, such as `~ bow`;
- another model it shares rare textures with, which a skin names:
  `~ like: Verdant Bow`, or `~ bow (like: Verdant Bow)` with a label as well;
- the maps that place it: `~ prop from Lion's Arch`, `~ prop in 4 maps`;
- its shape and rig: `~ worn piece (female body rig)`, `~ large prop`.

The info panel's **Name guess** section says what each guess was based on.
Guesses are never saved, searched or exported. The shared-texture and map clues
come from the index: an index built before 0.5.0 upgrades in about a minute and a
half with **File > Build Index DB from .dat...** (or `gw2index --template`) while
the struct template is loaded.

## What it previews

| | |
| --- | --- |
| ![](docs/assets/screenshot-texture.png) | ![](docs/assets/screenshot-pimg.png) |
| **Textures**: ATEX/ATEP/ATEU/ATET and standalone DDS decoded to RGBA, with the alpha channel toggleable. | **PIMG atlases**: paged image tables composited into a single preview. |
| ![](docs/assets/screenshot-strs.png) | ![](docs/assets/screenshot-content.png) |
| **String tables**: raw UTF-16 records decode directly; packed ones are RC4-encrypted per stringId and are marked as such rather than shown as wrong text. | **Content datastores**: cntc records browsed by type, with each entry's assets and fields. |

![castlemist previewing a model from Gw2.dat](docs/assets/screenshot-model.png)

Models (MODL) are shown with their materials resolved, skeleton and embedded
animation, cloth, and the transform gizmo. The LOD box shows one level at a time
(LOD 0, 1, ... and the far stand-ins the game swaps in at a distance), and
**Side by side** draws every level in a row. A "Game 1:1" surface renders them
with the engine's own shaders, with the stand-ins hidden. Maps, audio banks and
Bink cinematics have their own previews.

New in 0.6: viewers for material files, animation sequences, cinematic
timelines, character parts, sound scripts and voice banks, the Game Content
Portal and the in-game browser's files.

| | |
| --- | --- |
| ![](docs/assets/screenshot-materials.png) | ![](docs/assets/screenshot-animation.png) |
| **Materials (AMAT)**: texture slots, techniques and every shader. | **Animation**: sequences and events, played on the model in 3D. |
| ![](docs/assets/screenshot-cinematics.png) | ![](docs/assets/screenshot-composite.png) |
| **Cinematics**: the scene's timeline, dialogue and resources. | **Character parts**: each race's parts, with mesh and texture. |
| ![](docs/assets/screenshot-audio-script.png) | ![](docs/assets/screenshot-web-formats.png) |
| **Sound scripts (AMSP)**: sounds with Volume and Pitch sliders. | **Web browser files**: resource packs, Flash, ICU and V8 data. |

Every panel is driven by what the extractor detected, so an unrecognised entry
falls back to a hex view rather than an error. The right-hand pane always shows
the archive header and the raw MFT record. When an index has been built, it also
shows what `gw2index` recorded for that entry, including whether its compression
flag told the truth.

## Map Window

![Queensdale in the Map Window with the In-game look](docs/assets/screenshot-map-window.png)

**Tools > Map Window** loads a whole map: terrain, props, water, foliage and
sky. Fly over it or walk on it. The **In-game** look draws it with the game's
own shaders and fog. See [docs/using/tools/map-window.md](docs/using/tools/map-window.md).

## Unity and VRChat

| | |
| --- | --- |
| ![](docs/assets/screenshot-unity-start-here.png) | ![](docs/assets/screenshot-unity-export.png) |
| **Castlemist > Start Here** in Unity checks your setup and walks you through import, avatars, shaders and upload. | **Export to Unity Project** writes a model, NPC, character or map straight into your project. |

The Unity package is in `tools/unity/Castlemist`. Set it up with
[docs/unity/setup.md](docs/unity/setup.md).

## Themes

Dark by default, light, or a custom accent: **View > Theme**. The custom mode
picks its base palette from the accent's luminance, so a bright accent lands on
a light base and a dark one on a dark base.

> Two controls, the search box and the tab strip, still render light in dark
> mode. They are common controls that ignore the brush from `WM_CTLCOLOR*` and
> are not covered by Windows' `DarkMode_*` themes; fixing them properly means
> owner-drawing both.

## Getting started

New to castlemist? **[docs/get-started/](docs/get-started/index.md)** goes
from a fresh PC to searching the archive by item name, starting with either the
prebuilt release or a build from source. Use **Tools > Set up castlemist...**
to generate the struct template from your Gw2-64.exe, build the index, and
download game names. For command-line template generation, see
[docs/struct-template.md](docs/struct-template.md). After that,
[docs/using/](docs/using/index.md) tours every panel and tool, and
[docs/help/](docs/help/troubleshooting.md) covers what goes wrong.

## Running it

```bash
castlemist.exe
```

Or open an archive, and optionally an entry, straight away:

```bash
castlemist.exe "C:/Program Files (x86)/Steam/steamapps/common/Guild Wars 2/Gw2.dat" 2871
```

The second argument is a **baseId** (MFT index + 1), and baseIds move with
every patch. The ids in
[`docs/research/curated-test-ids.txt`](docs/research/curated-test-ids.txt) are
**fileIds**, which do not; look one up in `gw2_index.db`'s `file_ids` table to
get today's baseId. Mixing the two up is the usual reason a known-good id
resolves to something unexpected.

The command-line tool covers the same ground headlessly, for example:

```bash
gw2dat_cli users --file-id 1200313 --names        # what uses a file, with names and chat links
gw2dat_cli character --key-name main               # characters on a stored API key
gw2dat_cli character-assemble --manifest m.json --dat Gw2.dat --out char.glb
```

## Layout

| directory   | what lives there                                                    |
| ----------- | ------------------------------------------------------------------- |
| `src/`      | the application, one directory per layer (see below)                 |
| `include/`  | public headers, always included as `castlemist/<layer>/<file>.h`      |
| `tests/`    | unit tests, one file per layer, run with `ctest`                     |
| `tools/`    | standalone dump / convert / probe utilities (indexer, dat CLI, shader and strs extractors, the Blender scripts, the Unity world and avatar importers, the test gate, in-process hooks) |
| `mcp/`      | Model Context Protocol servers exposing the dat, the index and RenderDoc captures to any MCP client |
| `docs/`     | architecture, build and testing guides plus the reverse-engineering notes |
| `dumps/`    | where the tools write their output (untracked; generate your own)    |
| `external/` | third-party libraries (untracked; see `external/README.md`)          |

## The stack

Dependencies point downward only. Nothing below `ui` may include a ui header,
and nothing below `render` may touch Direct3D.

```
app       WinMain, the process entry point                    (castlemist.exe)
 +-- ui       Win32 shell: window procs, widgets, layout, content browser, Character Ripper
      +-- ripper   character assembly: atlas, dyes, looks, physiques, VRChat   (fork)
      |    +-- exportgltf   glTF writer for models, maps and characters        (fork)
      +-- character  GW2 API client, key store, manifest                      (fork)
      +-- render   Direct3D 11 image / model / scene renderers
      |    +-- sim      the reverse-engineered GW2 cloth solver
      +-- extract  MFT entry -> previewable payload (the format dispatcher)
      |    +-- media    audio (dr_mp3 / stb_vorbis) and Bink video playback
      |    +-- format   single-format decoders (dds, strs, chat links, content map, composite, ...)
      +-- db       SQLite reader for the index that tools/gw2index builds
           +-- core     byte readers and other dependency-free helpers
                +-- native  GW2 dat/MFT, method-0 codec, ATEX, MODL, granny
```

Each layer builds as its own DLL in the development presets, so editing one
file relinks one DLL rather than the whole program. The release presets archive
everything into a single self-contained executable (with `slint_cpp.dll` beside
it when the browser shell is built in, which is the default).

## Building

Needs MinGW-w64 (GCC 13+), CMake 3.21+, Ninja, and the libraries listed in
[`external/README.md`](external/README.md), which one script fetches:

```powershell
powershell -ExecutionPolicy Bypass -File tools\setup\fetch_externals.ps1 -WithBgfx
```

With MSYS2, put `C:\msys64\ucrt64\bin` on `PATH` first; without it g++ fails with no
message. The VRChat export also needs [Blender](https://www.blender.org/).
Step by step: [docs/get-started/build-from-source.md](docs/get-started/build-from-source.md).

The main window is the browser shell (`src/shell/`), built with
[Slint](https://slint.dev), whose core is Rust. Building it needs
[rustup](https://rustup.rs) with `cargo` on `PATH` and the GNU target
(`rustup target add x86_64-pc-windows-gnu`), and the first configure downloads Slint.
`CASTLEMIST_SLINT_SHELL` decides:

| Value | With Rust | Without Rust |
|---|---|---|
| `AUTO` (default) | the shell | the classic window only, and a CMake warning saying how to get the shell |
| `ON` | the shell | configure error naming what to install |
| `OFF` | the classic window only, nothing downloaded | the same |

The configure log says which one you got (`Browser shell: ON` or `OFF`). With the
shell built in, `castlemist.exe --classic` still opens the classic window. The gate
(`tools/gate/run_gate.ps1`) configures with `ON`, so it always tests the shell that
ships; `-SlintShell AUTO|OFF` changes that.

```bash
cmake --preset debug
```

```bash
cmake --build --preset debug
```

```bash
ctest --preset debug
```

Presets: `debug`, `relwithdebinfo` (both DLL layers), `release`, `minsizerel`
(both a single static exe), and `ci`. Full details, including the MinGW runtime
pitfall that shows up as `0xC0000139` at startup, are in
[`docs/building.md`](docs/building.md).

Before sending a change, run the data-free test gate. It builds the commit in a
fresh folder and runs every test that needs no game data:

```powershell
powershell -ExecutionPolicy Bypass -File tools\gate\run_gate.ps1 -ExternalDir C:\path\to\external
```

[`docs/testing.md`](docs/testing.md#verification-gates) has the Real Data gate
too, for changes that read the archive.

## Where the knowledge is

castlemist is the readable form of a long reverse-engineering effort: the
formats it parses were recovered from the client binary, not from documentation.
[`docs/research/`](docs/research) holds those notes: the dat's Huffman codec,
the ATEX container, MODL geometry and skinning, the map heightmap tiling, the
particle and cloth solvers, the string-table RC4, the shader cache layout, chat
links and the content datastore. Each one explains what the code does and, more
usefully, why it looks the way it does. Designs and plans for the Character
Ripper are in [`docs/superpowers/`](docs/superpowers).

## What came from where

| | |
| --- | --- |
| **Ridwan Hidayatullah**, original author ([upstream](https://github.com/R-Hidayatullah/castlemist)) | The archive explorer and everything under it: dat/MFT reading, the method-0 codec, ATEX/MODL/granny decoding, the format dispatcher and previews, the Direct3D renderers, the "Game 1:1" bgfx surface, the cloth solver, maps, audio and Bink playback, the gw2index indexer, the MCP servers, the chat-link decoder, the first content-map (cntc) parser, and the research notes. |
| **Shelby Jenkins**, this fork | The `character`, `ripper` and `exportgltf` layers: the Character Ripper and its dialogs, character assembly, dyes and looks, the VRChat export, glTF model/map export with material baking, the content map's item/skin links, skin tokens and colour palettes, and game names and chat links across the browser. Later: the world export with its Blender and Unity importers, skill effects and the particle browser, the Map, Materials and Texture Gallery windows, the LOD viewer, guessed names, and the test gate. |

Third-party libraries, each under its own licence: [nlohmann/json](https://github.com/nlohmann/json),
[SQLite](https://sqlite.org), [stb](https://github.com/nothings/stb),
[dr_libs](https://github.com/mackron/dr_libs),
[libjpeg-turbo](https://github.com/libjpeg-turbo/libjpeg-turbo),
[libwebp](https://chromium.googlesource.com/webm/libwebp),
[GLM](https://github.com/g-truc/glm) and [xatlas](https://github.com/jpcy/xatlas).
See [`external/README.md`](external/README.md). Cinematics play through the
`bink2w64.dll` inside your own Guild Wars 2 install; castlemist ships no Bink
files.

## Licence

MIT. See [LICENSE](LICENSE).

Not affiliated with or endorsed by ArenaNet or NCSOFT. Guild Wars 2 and its
assets are their property. castlemist ships none of them and reads only files
you already have. Character data comes from the official
[GW2 API](https://wiki.guildwars2.com/wiki/API:Main) with your own key.
