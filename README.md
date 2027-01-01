<img src="docs/assets/logo.png" width="120" align="right" alt="">

# Castlemist

Look inside Guild Wars 2's `Gw2.dat` without starting the game: models,
textures, maps, sounds and cinematics. Rip your own characters for Blender and
VRChat.

> **Credits.** castlemist was created by **Ridwan Hidayatullah**
> ([R-Hidayatullah/castlemist](https://github.com/R-Hidayatullah/castlemist)).
> He wrote the archive explorer, the format decoders, the renderers and the
> reverse-engineering notes this is all built on. This repository is
> [Shelby Jenkins](https://github.com/spjinx)'s fork, which adds the Character
> Ripper, the VRChat export, glTF export, and game names and chat links in the
> browser. See [What came from where](#what-came-from-where).

![Castlemist's main window with a model open and game names in the file list](docs/assets/v064/main-window.webp)

## Download

Get the latest zip from the **[Releases page](https://github.com/spjinx/castlemist/releases/latest)**.
You need Windows 10 or 11 (64-bit) and your own Guild Wars 2 install.

1. Unzip it to a folder you can write to, like Documents.
2. Run `castlemist.exe`. **Set up Castlemist** opens: pick your game folder and
   let it build the index.
3. Search by file or item name, click a file, and look.

More help: [Install](https://spjinx.github.io/castlemist/get-started/install/) and
[First run](https://spjinx.github.io/castlemist/get-started/first-run/).

## What it shows

| | |
| --- | --- |
| ![](docs/assets/v064/model.webp) | ![](docs/assets/v064/materials.webp) |
| **Models** with textures, dyes and bones. | **Materials** and the shaders behind them. |
| ![](docs/assets/v064/texture.webp) | ![](docs/assets/v064/cinematics.webp) |
| **Textures**, with or without alpha. | **Cinematics**: the scene's timeline. |
| ![](docs/assets/v064/composite.webp) | ![](docs/assets/v064/web-files.webp) |
| **Character parts** for each race. | **Web files** from the in-game browser. |
| ![](docs/assets/v064/audio-script.webp) | ![](docs/assets/v064/map-window.webp) |
| **Sounds**, with Volume and Pitch sliders. | **Map Window**: fly or walk over a whole map. |
| ![](docs/assets/v064/ripper.webp) | ![](docs/assets/v060/unity-start-here.png) |
| **Character Ripper**: your character as one model. | **Unity Start Here** walks you through VRChat. |

## What can it do?

- [Browse every file](https://spjinx.github.io/castlemist/using/viewers/) in the archive, each with its own viewer.
- [Find files by game name](https://spjinx.github.io/castlemist/using/names/), like a skin or an item, and decode chat links.
- [Rip your characters](https://spjinx.github.io/castlemist/using/tools/character-ripper/) with the GW2 API: armor, dyes, weapons and looks.
- [Make and dress a character](https://spjinx.github.io/castlemist/using/tools/character-creation/), pose it, and take its picture.
- [See skills](https://spjinx.github.io/castlemist/using/tools/skill-preview/), [mounts](https://spjinx.github.io/castlemist/using/tools/mounts/) and [emotes](https://spjinx.github.io/castlemist/using/tools/emotes/) with their effects and sound.
- [Walk around whole maps](https://spjinx.github.io/castlemist/using/tools/map-window/) with the game's own look, on foot or on a mount.
- [See all about one thing](https://spjinx.github.io/castlemist/using/tools/one-page/), or [find a file by its picture](https://spjinx.github.io/castlemist/using/tools/search-by-picture/).
- [Listen to the game's music](https://spjinx.github.io/castlemist/using/tools/music-player/), map by map.
- [See every crafting recipe](https://spjinx.github.io/castlemist/using/tools/recipes/), down to the raw materials.
- [Star what you like](https://spjinx.github.io/castlemist/using/tools/favorites/) and share lists of it with friends.
- [Look through the Gem Store](https://spjinx.github.io/castlemist/using/tools/gem-store/): every outfit, skin and package, and what is inside.
- [See and make builds](https://spjinx.github.io/castlemist/using/tools/builds/): paste a build link, or click one together and copy its link.
- [Walk through the Museum](https://spjinx.github.io/castlemist/using/tools/museum/): test maps, stand-ins and doodles the makers left in the files.
- [Export](https://spjinx.github.io/castlemist/using/exports/) models, maps and characters as `.glb` or `.fbx`, or as `.stl` for a 3D printer.
- [Open exports in Blender](https://spjinx.github.io/castlemist/blender/) and fit gear to your avatar.
- [Build VRChat avatars and worlds](https://spjinx.github.io/castlemist/unity/) in Unity.
- [Do it from the command line](https://spjinx.github.io/castlemist/cli/) with `gw2dat_cli`.

## Docs

The full guide is at **[spjinx.github.io/castlemist](https://spjinx.github.io/castlemist/)**:

- [Get started](https://spjinx.github.io/castlemist/get-started/)
- [Using Castlemist](https://spjinx.github.io/castlemist/using/)
- [Blender](https://spjinx.github.io/castlemist/blender/)
- [Unity & VRChat](https://spjinx.github.io/castlemist/unity/)
- [Compatibility](https://spjinx.github.io/castlemist/compatibility/)
- [Command line](https://spjinx.github.io/castlemist/cli/)
- [Help and FAQ](https://spjinx.github.io/castlemist/help/faq/)
- [Release notes](https://spjinx.github.io/castlemist/release-notes/)

## Build from source

See [Build from source](https://spjinx.github.io/castlemist/get-started/build-from-source/).

## What came from where

| | |
| --- | --- |
| **Ridwan Hidayatullah**, original author ([upstream](https://github.com/R-Hidayatullah/castlemist)) | The archive explorer and everything under it: dat/MFT reading, the method-0 codec, ATEX/MODL/granny decoding, the format dispatcher and previews, the Direct3D renderers, the "Game 1:1" bgfx surface, the cloth solver, maps, audio and Bink playback, the gw2index indexer, the MCP servers, the chat-link decoder, the first content-map (cntc) parser, and the research notes. Later upstream work this fork builds on: the character creator's face sliders ([where the game keeps them and how they move a face](docs/research/gw2-face-morphs.md)), the rule for bone sizes and places that body types use too, the Character Creation editor and its searchable wardrobe, the Outfit slot, reading cloth's own bone weights and hanging a cape from the back holster, freeing every graphics object when the app closes, and, first seen upstream and written again here, infusions on the character, glass that shows what is behind it and particle effects in Game 1:1, the homestead layout viewer (finding a layout's map and models), the Parts list, parts that show and hide with the clip, playback speed, a model's own sounds with a volume, painting only when something moves, backgrounds behind textures, your own text in a game font, small particle and Game 1:1 fixes, the reader for the game's load lists behind the Manifests window, and in the NPC catalogue the names from the game file in every language, the files and scenes an NPC uses, and its voice lines, and in Game Content the names of eleven more kinds of object, where each kind keeps its icon and model, and how a novelty finds its model, the random buttons in Character Creation, the list of a model's variants, soft light traced on the processor in photo mode, drawing depth first for soft smoke and glass, the steps heard from a clip's foot marks, and the sounds of weapon skins. |
| **Shelby Jenkins**, this fork | The `character`, `ripper` and `exportgltf` layers: the Character Ripper and its dialogs, character assembly, dyes and looks, the VRChat export, glTF model/map export with material baking, the content map's item/skin links, skin tokens and colour palettes, and game names and chat links across the browser. Later: the world export with its Blender and Unity importers, skill effects and the particle browser, the Map, Materials and Texture Gallery windows, the LOD viewer, guessed names, and the test gate. In 0.6: the browser shell, the viewers for materials, animation, cinematics, character parts, sound scripts, voice banks, the Game Content Portal and the in-game browser's files, and the Unity package with Start Here. In 0.6.2: armor sets, the body kept under armor, the Map Window's prop list, map and folder names, the Game Content viewer and object tree, the soundbank, font, collision and world map viewers, blend trees, blend shapes, the Unity Humanoid bone map, and sounds in map exports. In 0.6.3: dressing up a character, photo mode, similar models, what a game update changed, cutscenes in 3D, painted map objects, map lights, effects and weather, cloth from the start, stars in 3D, and Unity maps with paint, lights and particles. In 0.7: menus by subject, the hotbar and the start page, the lists of what is in the game (achievements, stories, books, dialogs, recipes, the Gem Store, collectibles, chat links, the museum), builds, skill preview, mounts, emotes and transformations, the closet, the pose maker, All about it, favorites, search by picture, the world map and the music player, maps with the game's light, shadows, water, wind and moving things, walking and riding on them, markers and routes, 3D print files, and add-ons. |

**Prior art.** [Tyria3D](https://github.com/spjinx/t3d) (T3D) was the first to
show many of the game's formats openly: its maps, terrain, plants, collision
and content files. Castlemist reads them its own way, from the game's own files
and program.

Facts also came from [GW2Viewer](https://github.com/xvwyh/GW2Viewer) (saved
looks and layouts), [CoS Face Presets](https://github.com/bruceli0305/cos-face-presets)
(face codes), [ascalon](https://github.com/valaphee/ascalon) (one chunk
of the model files),
[RefOBJ](https://github.com/Girbilcannon/RefOBJ) (what its `.obj` files must look
like) and the [Guild Wars 2 Wiki](https://wiki.guildwars2.com/wiki/Chat_link_format)
(chat links). The Unity package holds
[Platform Link](https://github.com/jetdog8808/Platform-Link) by jetdog8808 (MIT).

Third-party libraries, each under its own licence: [nlohmann/json](https://github.com/nlohmann/json),
[SQLite](https://sqlite.org), [stb](https://github.com/nothings/stb),
[dr_libs](https://github.com/mackron/dr_libs),
[libjpeg-turbo](https://github.com/libjpeg-turbo/libjpeg-turbo),
[libwebp](https://chromium.googlesource.com/webm/libwebp),
[libavif](https://github.com/AOMediaCodec/libavif),
[dav1d](https://github.com/videolan/dav1d),
[Brotli](https://github.com/google/brotli),
[bgfx, bx and bimg](https://github.com/bkaradzic/bgfx),
[Dear ImGui](https://github.com/ocornut/imgui),
[GLM](https://github.com/g-truc/glm) and [xatlas](https://github.com/jpcy/xatlas).
The windows are made with [Slint](https://slint.dev), under its royalty-free
licence. The licence texts are in the `licenses` folder beside the app.
See [`external/README.md`](external/README.md). Cinematics play through the
`bink2w64.dll` inside your own Guild Wars 2 install; castlemist ships no Bink
files.

## Licence

MIT. See [LICENSE](LICENSE).

Not affiliated with or endorsed by ArenaNet or NCSOFT. Guild Wars 2 and its
assets are their property. castlemist ships none of them and reads only files
you already have. Character data comes from the official
[GW2 API](https://wiki.guildwars2.com/wiki/API:Main) with your own key.
