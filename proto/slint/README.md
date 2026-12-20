# cm_proto_slint: the browser shell in Slint (prototype)

A prototype of Castlemist's new browser shell, built with [Slint](https://slint.dev)
1.19.1 through its C++ API, so the owner can compare it with the RmlUi prototype
of the same screen (`castlemist-audit/briefs/ui-prototype-shared-spec.md`). It is
not part of the normal build: it is only configured with
`-DCASTLEMIST_PROTO_SLINT=ON`, which is OFF by default.

## What it shows

- **Top bar**: app name, one search box (debounced 150 ms, filtered on a worker),
  back and forward through the entries opened (Alt+Left / Alt+Right), About.
- **Category tree** with counts, built from the index's own columns
  (`entries.type`, `container`, `magic`, and GEOM presence for MODL) with the
  taxonomy of UI1-browser-redesign-study.md §3.2. Arrow keys move and fold.
- **File list**: all 823,655 rows in a Slint `ListView` over a C++
  `slint::Model` (`RowsModel` in `main.cpp`), so only the visible rows exist.
  Columns Name, Base ID, Type, Size; click a header to sort (on a worker, the
  list stays live). Arrow keys, Page Up/Down, Home/End; a keyboard selection opens
  after a 70 ms rest, a click at once. Names: the developer asset path's leaf
  (collision manifest), else a guess (`~`, muted) read in the background for the
  mesh rows on screen, else blank.
- **Preview**: header (name, ids, type badge); for a MODL the live D3D11 viewer
  (`castlemist::render`, drag to orbit, wheel to zoom, double-click to reset) in a
  native child window; for a texture the decoded image; and for every entry the
  main app's info panel text as a key/value list.
- **Status bar**: entry and shown counts, the selection, the running task.

## Building

Needs, besides the usual MSYS2 UCRT64 toolchain:

- Rust stable >= 1.95 with cargo on PATH (rustup), and the GNU target:
  `rustup target add x86_64-pc-windows-gnu`. The CMake file sets
  `Rust_CARGO_TARGET=x86_64-pc-windows-gnu` for MinGW builds, so Corrosion builds
  Slint's Rust core for the same ABI as the C++ side.
- Network access at configure time: Slint 1.19.1 is fetched (tarball pinned by
  SHA-256) into the build tree's `_deps/`, and Slint fetches Corrosion v0.6.1.

```
set PATH=C:\msys64\ucrt64\bin;%USERPROFILE%\.cargo\bin;%PATH%
cmake --preset relwithdebinfo -B build/proto-slint ^
      -DCASTLEMIST_EXTERNAL_DIR=<castlemist>/external ^
      -DCASTLEMIST_BUILD_TESTS=OFF -DCASTLEMIST_BUILD_TOOLS=OFF -DCASTLEMIST_PROTO_SLINT=ON
cmake --build build/proto-slint --target cm_proto_slint -j 8
```

The first build compiles Slint's Rust core (about 3 minutes here).

## Running

```
set GW2_TEST_DAT=<game folder>\Gw2.dat
set GW2_TEST_INDEX_DB=<a copy of dumps\index\gw2_index.db>
set GW2_TEST_TEMPLATE=<repo>\dumps\packfile\gw2_packfile.json
build\proto-slint\bin\cm_proto_slint.exe
```

(`--dat`, `--index` and `--template` do the same.) Use a copy of the index: an
SQLite open of the original touches its `-shm`.

`SLINT_BACKEND=winit-software` switches Slint from its OpenGL (FemtoVG) renderer
to its software renderer, for comparing text rendering.

`CM_PROTO_TOUR=<dir>` runs the scripted tour instead: it takes the five
screenshots of the spec and writes the timings to `<dir>/numbers.txt`, then exits.
`CM_PROTO_MODEL` / `CM_PROTO_TEXTURE` (base ids) override the entries it picks.

## Licence

Slint is available under GPL-3.0-only, the Slint Royalty-free Desktop, Mobile
and Web Applications License 2.0, or a commercial licence. This prototype is a
desktop application and uses the royalty-free licence; the About panel carries
the `AboutSlint` attribution that licence asks for.
