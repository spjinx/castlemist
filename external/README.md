# external/

Every third-party library castlemist consumes lives here, and **nowhere else** --
no vendored copies scattered through `src/`, no system-wide include paths. If a
build error mentions a library, the fix is in this directory.

The contents are **not tracked in git** (see the top of `.gitignore`): they are
hundreds of megabytes of code maintained upstream. One subdirectory is the
exception, because castlemist owns it rather than merely using it:

| tracked           | why                                                            |
| ----------------- | -------------------------------------------------------------- |
| `jpegcfg/`        | hand-written libjpeg-turbo build configuration                  |

Bink needs nothing here: castlemist declares the part of the Bink 2.7 binary
interface it calls in its own `src/media/bink_interop.h` and loads the
`bink2w64.dll` from the user's own Guild Wars 2 install at run time. No Bink
file is distributed with castlemist.

`cmake/Externals.cmake` turns each entry below into a real CMake target and
fails at configure time, by name, if one is missing.

**To fetch them all:** `powershell -ExecutionPolicy Bypass -File tools\setup\fetch_externals.ps1`
(add `-WithBgfx` for the bgfx / bx / bimg trio). It puts each library in the
folder named below, at the commit `tools/setup/externals.lock.json` pins, and
checks the download's SHA-256 and the unpacked tree's digest against the lock
before using it. A library already present is checked too: one that matches is
left alone, one that does not stops the script (`-Replace` fetches it again,
`-Verify` only checks). Every file counts, stray build or editor folders
included. The verification gates refuse an `external/` that does not match.

**After a re-fetch, rebuild clean.** Build every existing build tree once with
`cmake --build build/<preset> --clean-first` (the main checkout's and every
worktree's). The script stamps each fetched file with the current time so ninja
sees it as changed, but a clean build is the only sure way that no object
compiled against the previous headers is left. Without the stamp, Expand-Archive
keeps the zip's own dates (2025 for `json.hpp`), ninja rebuilt nothing, and the
stale objects mixed two versions of nlohmann::json's inline lexer under one
mangled name: a test crashed inside `json::parse(std::ifstream&)` (world-foliage
final review, I3). `stb-master/` and `dr_libs-master/` keep their folder names
but are pinned to one `master` commit each, like the rest.

## Required to build castlemist

| directory                | version | used by            | source                                            |
| ------------------------ | ------- | ------------------ | ------------------------------------------------- |
| `nlohmann-json/`         | 3.x     | `native`           | https://github.com/nlohmann/json                  |
| `sqlite3/`               | 3.x     | `db`, `tools/gw2index` | https://sqlite.org/download.html (amalgamation) |
| `stb-master/`            | master 2c980bb598 | `format`, `media`  | https://github.com/nothings/stb         |
| `dr_libs-master/`        | master dfe8377631 | `media`            | https://github.com/mackron/dr_libs      |
| `libjpeg-turbo-3.2.0/`   | 3.2.0   | `format`           | https://github.com/libjpeg-turbo/libjpeg-turbo    |
| `libavif-1.4.2/`         | 1.4.2   | `format`           | https://github.com/AOMediaCodec/libavif           |
| `dav1d-1.5.5/`           | 1.5.5   | `format`           | https://github.com/videolan/dav1d                 |
| `libwebp-1.6.0/`         | 1.6.0   | `format`           | https://chromium.googlesource.com/webm/libwebp    |
| `glm-1.0.3/`             | 1.0.3   | `sim`              | https://github.com/g-truc/glm                     |
| `xatlas/`                | f700c7790a (2022-07-25) | `render` | https://github.com/jpcy/xatlas (source/xatlas/xatlas.{h,cpp}) |
| `imgui-1.91.8/`          | 1.91.8  | `ui` (Materials window) | https://github.com/ocornut/imgui           |
| `jpegcfg/`               | --      | `format`           | tracked here                                      |

Only the source trees are needed; none of these are built with their own build
system. castlemist compiles the handful of translation units it actually uses,
which is why `libjpeg-turbo` and `libwebp` need no configure step.

AVIF uses libavif and the portable C decoder from dav1d (both BSD-2-Clause).
The scaling code bundled with libavif comes from libyuv (BSD-3-Clause).
CMake builds them statically and copies their notices into `bin/licenses/`.
To add just those sources, run the fetch script with `-AvifOnly`. For a separate
`-Dest`, set `-DCASTLEMIST_AVIF_DIR=<that directory>` at configure time.

Two libraries are not in this folder. [Slint](https://slint.dev), for the windows,
is downloaded by CMake ([building.md](../docs/building.md)).
[Brotli](https://github.com/google/brotli) (MIT) comes with the compiler's packages
(MSYS2). Their notices are in `bin/licenses/` too.

## Optional Game 1:1 renderer

CMake looks for the trio below in `CASTLEMIST_EXTERNAL_DIR`, which defaults to
this directory. `fetch_externals.ps1 -WithBgfx` fetches these commits.

| Directory | Commit |
| --- | --- |
| `bgfx/` | `2529e1abc7fbc26a2fe5344d6f607055bfb63323` (revision 8775, API 128) |
| `bx/` | `e7ede513dc8b90386960587e348c73b241f7735d` |
| `bimg/` | `2afa64c14c1e3dd5d28412ee03bee0dfe7242f03` |

See the [bgfx version note](../docs/research/gw2-bgfx-vendored-version.md)
for the ABI and shader fingerprints checked during configuration.

## Used by the research tooling, not by the app

`Granny-3D-SDK-main/` (MODL animation reference), `MinHook_134_*` and
`minhook-*` (the in-process probes under `tools/hook`), `FMOD/` (FSB audio
reference), `EMotionFX3_*`, `PathEngine_SDKBase_06_04/`, `bcdec-main/`,
`half-rocm-*`, `lzo-2.10/`, `tinyxml2-11.0.0/`.

## Not currently referenced

`glad33extcore/`, `glfw-3.4.bin.WIN64/`, `imgui-docking/`, `ImGuizmo-master/`,
`libogg-*`, `libvorbis-*`, `libpng-*`, `miniaudio-*`, `minimp3-master/`,
`mpg123-*`, `zlib-1.3.2/`, `libwebp-1.6.0-windows-x64/`, `bink2/` (a Bink SDK;
castlemist does not build against it).

Left in place deliberately: they are the shortlist for features that are
half-researched (OpenGL preview backend, an ImGui tools shell, the vorbis path
in the audio decoder) and re-finding the exact versions is the expensive part.
