# Building

## Folders

| directory   | what lives there                                                    |
| ----------- | ------------------------------------------------------------------- |
| `src/`      | the application, one directory per layer (see [architecture.md](architecture.md)) |
| `include/`  | public headers, always included as `castlemist/<layer>/<file>.h`      |
| `tests/`    | unit tests, one file per layer, run with `ctest`                     |
| `tools/`    | standalone dump / convert / probe utilities (indexer, dat CLI, shader and strs extractors, the Blender scripts, the Unity world and avatar importers, the test gate, in-process hooks) |
| `mcp/`      | Model Context Protocol servers exposing the dat, the index and RenderDoc captures to any MCP client |
| `docs/`     | the user guide, architecture, build and testing guides plus the reverse-engineering notes |
| `dumps/`    | where the tools write their output (untracked; generate your own)    |
| `external/` | third-party libraries (untracked; see `external/README.md`)          |

The Character Ripper adds two layers under `ui`: `ripper` (character assembly:
atlas, dyes, looks, physiques, the VRChat export) and `character` (the GW2 API
client, key store and manifest). The browser shell, the default main window, is
`src/shell/` (see below).

## Toolchain

MinGW-w64 GCC 13 or newer (UCRT, POSIX threads, SEH) with CMake 3.21+ and
Ninja. The simplest way to get all three is MSYS2's UCRT64 environment:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja
```

with `C:\msys64\ucrt64\bin` on `PATH`. Without it g++ cannot find its own
helper DLLs and fails with no message at all. Any other MinGW-w64 GCC of the
same flavour works too. [get-started/build-from-source.md](get-started/build-from-source.md) has the full
first-time setup.

MSVC is not supported. The build has never been configured for it, and the
static-link path relies on GCC behaviour.

> Use **Ninja**, not "MinGW Makefiles" -- the Makefile generator trips over
> `sh.exe` when Git for Windows is on `PATH`. The presets already pick Ninja.

## Configure and build

```bash
cmake --preset debug
```

```bash
cmake --build --preset debug
```

```bash
ctest --preset debug
```

It runs 8 tests at once. Another number: `ctest --preset debug --parallel 16`.

Everything runnable lands in `build/<preset>/bin/`: the executable, the layer
DLLs and the toolchain runtime side by side, so the build tree is also the run
tree.

## Presets

| preset           | build type     | layers | what you get |
| ---------------- | -------------- | ------ | ------------ |
| `debug`          | Debug          | DLL    | one DLL per layer, fast relinks, tests on |
| `relwithdebinfo` | RelWithDebInfo | DLL    | optimised with symbols, tests on |
| `release`        | Release        | static | one `castlemist.exe` of about 108 MB without its symbol table, with `slint_cpp.dll` beside it |
| `minsizerel`     | MinSizeRel     | static | the same, optimised for size |
| `ci`             | RelWithDebInfo | static | warnings are errors, tests on |

The DLL split is the reason to develop in `debug`: editing one file in
`src/ui/` relinks `libcastlemist_ui.dll` and nothing else. Ship from `release`,
which archives everything into one binary with no DLLs to distribute.

## Options

| option | default | effect |
| ------ | ------- | ------ |
| `CASTLEMIST_SHARED_LAYERS`     | `ON`  | one DLL per layer instead of one static exe |
| `CASTLEMIST_BUILD_TESTS`       | `ON`  | build the unit suite |
| `CASTLEMIST_BUILD_TOOLS`       | `ON`  | build the CLI tools under `tools/` |
| `CASTLEMIST_BUILD_DOCS`        | `OFF` | add the `docs` target (needs Doxygen) |
| `CASTLEMIST_WARNINGS_AS_ERRORS`| `OFF` | `-Wall -Wextra -Werror` |
| `CASTLEMIST_EXTERNAL_DIR`      | `external` | where the third-party checkouts live |

### The browser shell

The main window is the browser shell (`src/shell/`), built with
[Slint](https://slint.dev), whose core is Rust. Building it needs
[rustup](https://rustup.rs) with `cargo` on `PATH` and the GNU target
(`rustup target add x86_64-pc-windows-gnu`); the first configure downloads Slint.
`CASTLEMIST_SLINT_SHELL` decides:

| Value | With Rust | Without Rust |
|---|---|---|
| `AUTO` (default) | the shell | the classic window only, and a CMake warning saying how to get the shell |
| `ON` | the shell | configure error naming what to install |
| `OFF` | the classic window only, nothing downloaded | the same |

The configure log says which one you got (`Browser shell: ON` or `OFF`). With the
shell built in, `castlemist.exe --classic` still opens the classic window, and the
release build has `slint_cpp.dll` beside the exe. The test gate configures with
`ON`, so it always tests the shell that ships; `-SlintShell AUTO|OFF` changes that.

### What a change costs

Slint turns each `.slint` file into a header and one or more `.cpp` files. `shell.h`
alone is 9 MB, so the build is set up around it:

- `castlemist_shell` reads `shell.h` once, as a precompiled header, and all its files
  share it. The list of headers in it stands in `CMakeLists.txt`. Put only headers there
  that do not change: a change to one of them compiles the whole shell again.
- The generated `.cpp` files are a library of their own, `castlemist_shell_slint`. They
  compile beside the other layers. A Debug build splits the big ones into several files.
- A new window needs one line in `CMakeLists.txt`
  (`slint_target_sources(castlemist_shell ...)`), nothing else.
- With `ccache` as compiler launcher, `castlemist_shell` itself is built without it: the
  precompiled header is faster. Everything else uses `ccache`. Nothing has to be set.

| You change | What compiles |
|---|---|
| one `.cpp` of `src/shell/` | that file |
| a text, colour or size in a `.slint` file | one generated file |
| an element or a property in a file of the main window | the precompiled header, the main window's generated files and every file of the shell |
| an element or a property in a window with a `.slint` file of its own | that window's files |

`castlemist/native/gw2model.hpp` (the `.modl` reader) adds 3 to 5 seconds of processor time to every file
that includes it. Include `gw2model_types.hpp` where the types are enough.

A build folder made before the split into 16 files keeps its old number. Set it once with
`-DCASTLEMIST_SLINT_SHELL_UNITS=16`, or make a new folder.

Symbols are exported wholesale from the layer DLLs via
`WINDOWS_EXPORT_ALL_SYMBOLS`, so no source file carries `__declspec` annotations
and switching between the two layer kinds needs no code changes.

### What keeps the release small

Sizes without symbol tables, December 2026:

| Program | Before | After | Why |
|---|---|---|---|
| `castlemist.exe` | 134.6 MB | 108.2 MB | the code Slint writes for the windows is built with `-Os` (`CMakeLists.txt`) |
| `gw2dat_cli.exe` | 48.0 MB | 30.3 MB | it no longer takes in the windows and the renderer |
| `slint_cpp.dll` | 24.0 MB | 14.1 MB | built as one piece over all its Rust libraries (`cmake/Slint.cmake`) |

- **A static program takes in whole source files.** It needs one function of a file, and gets that
  file and all that the file needs. So a helper that `gw2dat_cli` calls belongs in a file without
  a window: `src/ui/plain_text.cpp`, `src/render/device_maker.cpp`. The test `cli_no_windows` (static
  layers only) fails when a window comes in again.
- **`-Wl,--gc-sections` does nothing here.** The linker keeps the unwind table of every function,
  and each table entry keeps its function.
- **Each window has its own copy of the shared controls.** That is how Slint writes code for windows
  with a namespace of their own. A new window costs 0.2 to 1.6 MB.

## The startup failure you will otherwise hit

MinGW's `libstdc++-6.dll`, `libgcc_s_seh-1.dll` and `libwinpthread-1.dll` are
not on a stock Windows `PATH`, and picking up a mismatched copy from some other
toolchain kills the process at startup with `0xC0000139`
(`STATUS_ENTRYPOINT_NOT_FOUND`) -- no window, no error box, no Windows Error
Reporting event, just a process that exits after about two seconds.

`castlemist_link_runtime()` in `cmake/Layers.cmake` handles this both ways:
static layers link the runtime into the exe, shared layers copy this compiler's
own runtime DLLs next to it after every build. If you build by hand rather than
through CMake, you have to do one or the other yourself.

To diagnose a binary that "exits doing nothing":

```bash
gdb -batch -ex run build/debug/bin/castlemist.exe
```

## Dependencies

All of them come from `external/` and are declared in `cmake/Externals.cmake`,
which fails at configure time by name if one is missing.
`tools/setup/fetch_externals.ps1` downloads every one of them at the right
version (`-WithBgfx` adds the optional bgfx trio).
[`external/README.md`](../external/README.md) lists what belongs there and
where each library comes from -- the directory is not tracked in git.

**AVIF** previews use libavif 1.4.2 and dav1d 1.5.5. If you already fetched
the other dependencies, run this from the checkout root before configuring
or running the gate. Both CMake and the gate check for these sources.

```powershell
powershell -ExecutionPolicy Bypass -File tools\setup\fetch_externals.ps1 -AvifOnly -Dest .\external
```

For a shared dependency directory, replace `.\external` with the directory
passed as `CASTLEMIST_EXTERNAL_DIR` and the gate's `-ExternalDir`. A local
build can instead point `CASTLEMIST_AVIF_DIR` at a separate directory
containing both libraries. CMake caches this path on first configure, so
update it explicitly if you move the sources. The gate checks the full lock
in a single directory.

**libjpeg-turbo 3.x** dispatches sample precision at *runtime*, so the 8-bit
core references `j12init_*`/`j16init_*`: every file under `src/wrapper` has to
be compiled except `template.c`, the generator input, and `src/jstdhuff.c` is
include-only. Its `jconfig.h` / `jconfigint.h` / `jversion.h` are generated by
upstream's own CMake, which is not run here, so `external/jpegcfg/` supplies
them by hand and goes first on the include path.

**libwebp**'s include root is `src/`, not `src/webp/` -- headers are
`<webp/decode.h>`.

`src/media/stb_vorbis_impl.c` must be compiled **as C**; `stb_vorbis.c` does not
build as C++.

## Runtime files

None of these is required to start. Each unlocks a feature, and all of them are
things you generate from your own install -- see
[generating-data.md](generating-data.md).

| file | unlocks |
| ---- | ------- |
| `dumps/packfile/gw2_packfile.json`         | model, map and material extraction |
| `dumps/index/gw2_index.db`                 | type/container columns and fast filtering |
| `dumps/strs/textkeys.csv`, `strs_textbase.csv` | decrypting packed string records |
| `dumps/binaries/bink2w64.dll`              | cinematic playback |

The search climbs from the executable's directory towards the repository root,
so running out of `build/<preset>/bin/` finds them without any copying. It also
looks in a `dumps/` beside the executable, which is how the prebuilt release
is laid out. `GW2_BINK_DLL`, `GW2_TEST_INDEX_DB` and `GW2_TEST_TEMPLATE`
override individually.

## The release package

The prebuilt zip on the Releases page is made from the `release` preset, built
with the bgfx libraries (`fetch_externals.ps1 -WithBgfx`) so it has the
**Game 1:1** view. `castlemist.exe`, `gw2index.exe` and `gw2dat_cli.exe` are
static: they need only Windows' own DLLs, the Universal C Runtime that ships
with Windows 10 and 11, and `D3DCompiler_47.dll` (also part of Windows). Check
a new build with `objdump -p <exe> | findstr "DLL Name"`: no `libstdc++-6`,
`libgcc_s_seh-1` or `libwinpthread-1` may appear.

Beside the three programs the zip holds `amat_twins.json` (the shader table the
world export reads from beside the exe), `README.md`, `LICENSE`, the user guides
from `docs/`, the release notes, `tools/structs/` (the struct-template scripts),
`tools/blender/` and `tools/world/validate_manifest.py` with its schema (the
exports run them through Blender, found next to the exe), and empty
`dumps/packfile/`, `dumps/index/` and `dumps/binaries/` folders. It never holds
anything made from a `Gw2.dat` (`content_map.bin`, `content_names.tsv`,
`npc_catalogue.json`, `npc_facts.bin`, `spoken_lines.bin`, `public_lists.json`, `data_stamps.json`, an index or a template), API keys or
saved looks, `bink2w64.dll`, test programs or debug symbols.

Configure the package build with `-DCASTLEMIST_SOURCE_TREE_TWINS=OFF`, and add
`-ffile-prefix-map=<source folder>=.` (and the same for the external folder) to
`CMAKE_C_FLAGS` and `CMAKE_CXX_FLAGS`, so no folder of the build machine ends up
inside the programs. Check with `strings -a <exe>` and `strings -a -el <exe>`.
