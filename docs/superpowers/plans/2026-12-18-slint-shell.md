---
id: plan-slint-shell
type: plan
title: "The Slint application shell: gw2rustbrowser's organisation, everything Castlemist already does (2026-12-18)"
topics:
  - tooling
  - engineering-decisions
status: active
---

# The Slint application shell (2026-12-18)

Branch `cm/slint-shell`, started from `cm/integration` (44bc264) with the Slint prototype
(`cm/proto-slint`, `proto/slint/`) merged in.

**The owner's decision:** "I like the look of slint. Have the same organization and layout as gw2
browser as well as its implementations for stuff ui wise. Though I will say I'm missing my world browser
in particle browser, and everything else that makes castlemist what it is."

So the shell takes gw2rustbrowser's organisation and layout (category tree, file list, preview with
per-format viewers, toolbar, status bar, task area), provides equivalent viewers, and keeps every
Castlemist feature. Nothing may be lost.

**Licensing.** gw2rustbrowser is GPL-3.0. Its exe was not needed for this plan; its organisation is taken
from `castlemist-audit/UI1-browser-redesign-study.md` §1, which describes what it shows. No code, Svelte,
CSS, icons or text are copied. Every format fact comes from Castlemist's own template
(`dumps/packfile/gw2_packfile.json`) and research notes. Icons are Segoe Fluent Icons code points, a
font that ships with Windows.

Sources read for this plan: `src/ui/*.cpp` and `src/ui/detail/app_state.h` (menus in
`src/ui/window_proc.cpp` `build_menu`, commands in `MainWndProc`), `proto/slint/`, UI1 (gw2rustbrowser
study), UI2 (lag diagnosis), and the shared prototype spec (`castlemist-audit/briefs/ui-prototype-shared-spec.md`).

---

## 1. Inventory: everything in today's app, and where it lives in the new shell

How each item lives in the new shell:

- **Native window**: the existing Win32 window, opened from the shell's menus, toolbar or command palette
  exactly as today. Its owner becomes the Slint window.
- **Embedded native**: the existing Win32/D3D/bgfx surface, inside the shell's preview pane as a child
  window of the Slint window.
- **Slint**: drawn by the shell in Slint.

Phases are in §4. "P1" means the first branch, this one.

### 1.1 File menu

| Item | Today | New shell | Phase |
|---|---|---|---|
| Open .dat... | `ID_FILE_OPEN` -> `do_open_file` | Command `file.open` (File menu, Ctrl+O, palette). Same dialog. | P1 |
| Open Index DB... | `ID_FILE_OPEN_INDEX` -> `do_open_index` | Command `file.open-index`. The shell rebuilds its category tree when the index changes. | P1 |
| Open File... (outside a .dat) | `ID_FILE_OPEN_LOOSE` -> `do_open_loose_file` | Command `file.open-loose`; previews in the embedded pane as today. | P1 |
| Build Index DB from .dat... | `ID_FILE_BUILD_INDEX` -> `do_build_index` | Command `file.build-index`; progress in the shell's status bar (mirrored). | P1 |
| Load Struct JSON... | `ID_FILE_LOAD_TEMPLATE` | Command `file.load-template`. | P1 |
| Load String Keys... | `ID_FILE_LOAD_KEYS` | Command `file.load-keys`. | P1 |
| Export Compressed / Decompressed | `ID_FILE_EXPORT_COMPRESSED` / `_DECOMPRESSED` | Commands `export.compressed` / `export.decompressed`; in the File menu and, P2, as preview-header buttons offered by every viewer. | P1 (menu), P2 (header) |
| Export glTF (Model), glTF (Baked UV Atlas) | `ID_FILE_EXPORT_GLTF_MODEL[_ATLAS]`; the atlas export opens the **bake select** dialog first | Commands `export.gltf`, `export.gltf-atlas`; bake select stays a native modal. | P1 (menu), P2 (header) |
| Export for VRChat (Model) | `ID_FILE_EXPORT_VRCHAT_MODEL` | Command `export.vrchat`. | P1 / P2 |
| Export World (Map), Export Skybox (Map) | `ID_FILE_EXPORT_WORLD_MAP`, `ID_FILE_EXPORT_SKYBOX_MAP`; skybox opens the **sky preview** modal | Commands `export.world`, `export.skybox`; native modals unchanged. | P1 / P2 |
| Exit | `ID_FILE_EXIT` | Command `file.exit`: closes the shell, which runs the same shutdown (`WM_CLOSE` on the legacy window, then the worker joins in `castlemist::ui::run`'s tail). | P1 |

The menu keeps today's enabled and checked states: the shell's menu bar opens the very same Win32 popup
menus (`build_menu`), so `set_export_enabled` and `sync_theme_menu` keep working unchanged.

### 1.2 View and Tools menus

| Item | Today | New shell | Phase |
|---|---|---|---|
| Texture Gallery | `open_texture_gallery` | Native window, command `view.texture-gallery`. | P1 |
| Particle Browser | `open_particle_browser` | Native window, command `view.particle-browser`. | P1 |
| Theme: Dark / Light / Custom, accent colour | `apply_theme`, `do_choose_accent` | Same commands. The Slint palette follows the legacy palette (`kColBg`... in `castlemist/ui/theme.h`), so one theme engine colours both. | P1 |
| Decode Chat Link | `open_chat_link_decoder` | Native window, `tools.chat-link`. Its "open" actions select the entry; the shell follows (see §3.1, entry-opened event). | P1 |
| Character Ripper (with **Look**, key manager, **dye**) | `open_character_dialog`, `open_look_dialog`, `open_character_keys_dialog` | Native window, `tools.character`. | P1 |
| NPC catalogue | `open_npc_catalogue` | Native window, `tools.npc`. | P1 |
| Download all game names | `download_all_names` | `tools.download-names`; progress mirrored into the status bar. | P1 |
| Decode Token / Filename Bytes | `open_token_decoder` | Native window, `tools.token-decoder`. | P1 |
| Map Window (fly/walk, In-game shading, sky, foliage...) | `ID_TOOLS_MAP_WINDOW` -> prompt -> `open_map_window` | Native window, `tools.map-window`; the prompt defaults to the selected map. P1 also offers **Open in Map Window** in the preview header of a map entry (straight to `open_map_window` with its file id). | P1 |
| Set up castlemist (setup wizard) | `open_setup_wizard`, offered at startup | Native window, `tools.setup`; still offered at startup. | P1 |
| Data status (and the status-bar badge) | `open_data_status_dialog`, `ID_DATA_BADGE` | Native window, `tools.data-status`; the badge text is mirrored into the shell's status bar, and clicking it opens the window. | P1 |

### 1.3 The main window's panes and the preview kinds

| Item | Today | New shell | Phase |
|---|---|---|---|
| File list (owner-data ListView, 12 columns, name tiers) | `mft_listview.cpp` | **Slint** list over a C++ model, columns Name, Base ID, Type, Size (P1). The names come from the legacy list's own providers through `mft::row_name` (§3.1), so the API name, asset path and `~` guess tiers are identical. The remaining columns (File ID, Offset, Comp, Container, Era, First seen...) come with a column chooser. | P1 (4 columns), P2 (all) |
| Search box, "By File ID", Search / Clear | `apply_filters`, `do_search` | **Slint** search box: numbers match base-id prefixes and file ids in memory; text matches API names (`base_ids_matching_name`, the legacy name search), asset paths and guesses. `#n` (MFT index) in P2. | P1 |
| Type / Container filters | combos | Replaced by the **category tree** (UI1 §3.2). | P1 |
| Content / Era / Seen filters | combos, SQL + `narrow_by_age_filter` | **Slint** filter row above the list. It drives the legacy combos and `apply_filters`, and intersects their result with the category, so the filters mean exactly what they mean today. | P1 |
| Tabs Compressed / Decompressed / Structure / Preview | `hwnd_tab` | **Slint** tab strip in the preview header (Preview first, then Structure, Hex, Raw) driving the embedded panes. | P1 |
| Hex views (before/after) | `hexview.cpp` | Embedded native. | P1 |
| Struct tree and container combo | `struct_tree.cpp` | Embedded native. | P1 |
| Info panel (entry info, asset path, content links, name guess, submesh names, asset age) | `info_panel.cpp` and its contributors | Embedded native (the right column of the preview pane). Folded into a collapsible Details section later. | P1, P2 |
| Texture panel (per-submesh textures) | `texture_panel.cpp` | Embedded native. | P1 |
| Image view (zoom, rotate, fit, alpha, channels) and **PIMG atlas** "Full atlas" | `hwnd_preview`, D3D image renderer | Embedded native with its toolbar. | P1 |
| Model view: D3D11 Full / Plain / Wire / **Shader**, **Game 1:1** (bgfx), skeleton, LOD and side-by-side, submesh combo (**submesh names**), animation combo/play/seek, gizmo, lights, effects, cloth, **Dyes**, **Materials**, **UV map**, texture panel toggle | `hwnd_model`, `hwnd_model_bgfx` and the model toolbar | Embedded native, unchanged. The Material dialog (ImGui), dye dialog and UV map popup open from its toolbar as today. | P1 |
| Audio transport (clip combo, play, stop, seek) | `audio_ui.cpp` | Embedded native. | P1 |
| Video (Bink: play, stop, loop, mute, volume, seek, track, clip, subtitles) and cinematics | `video_ui.cpp` | Embedded native. | P1 |
| STAR star map | `star_view.cpp` | Embedded native. | P1 |
| strs table | `hwnd_strs_list` | Embedded native. | P1 |
| Content browser (cntc: types -> entries -> assets -> preview) | `content_browser.cpp` | Embedded native. | P1 |
| Text preview (summaries, maps' world summary, fallbacks) | `hwnd_text_preview` | Embedded native. | P1 |
| Map entry preview | text + Show map / layer toggles | Embedded native, plus the **Open in Map Window** header action. | P1 |
| Name guesses | `name_guesses.cpp`, `name_guess_worker.cpp` | The legacy pipeline, unchanged; the shell asks it for the rows it shows and redraws those rows when results land (the `mft::redraw_*` funnel notifies the shell). | P1 |
| Asset ages / dating (Era, First seen, Seen filter, info lines) | `asset_ages_ui.cpp`, `asset_age_view.cpp` | Filters P1 (filter row), info lines P1 (embedded info panel), list columns P2. | P1, P2 |
| Status strip: label, progress bar, data badge | `hwnd_status_label`, `hwnd_progress`, `hwnd_data_badge` | **Slint** status bar. The legacy controls stay (zero size) and their text and progress are mirrored, so no call site changes. | P1 |
| Splitter ratios saved | `ui_prefs` | The shell saves its own column widths in the same HKCU key. | P2 |
| Command line `castlemist.exe [Gw2.dat] [baseId]` and the GW2_* headless hooks | `apply_command_line`, `application.cpp` | Unchanged: the hooks run inside the same startup (`castlemist::ui::run` shares its startup with the shell; §3.1). | P1 |

### 1.4 Dialogs opened from inside other windows

All stay native windows and are reached exactly as today, because the windows that open them are kept:
look (Character Ripper > Edit look), key manager, dye (model toolbar "Dyes"), Material dialog (model
toolbar "Materials"), UV map (model toolbar), bake select (atlas export), sky preview (skybox export),
Map Window prompt, index-publish recovery prompt.

---

## 2. gw2rustbrowser's organisation and viewers, mapped to Castlemist

### 2.1 Organisation

| gw2rustbrowser (UI1 §1.1) | Castlemist shell | Phase |
|---|---|---|
| Toolbar: name, Open..., search, archive path | Top bar: name, menu bar (File, View, Tools, Help), back/forward, one search box, command palette button. Archive path in the status bar and window title. | P1 |
| Category tree with counts, sorted, totals per subtree | Category tree from the index's own columns (UI1 §3.2 taxonomy, in `castlemist/ui/shell_catalog.h`), counts per node, keyboard driven. Without an index: one "All entries" node and a line asking for the index. | P1 |
| Virtual file list, sortable, keyboard driven, path header | Slint list over the C++ model, sorts on a worker, 70 ms rest before a keyboard selection opens (UI2 F4), header with the category path and row count. | P1 |
| Preview header: icon, ids, names, badge, sizes, breadcrumb, exports, Preview / Hex tabs | Header with name (tier marker), ids, size, type badge, tabs (P1); breadcrumb and per-viewer export buttons (P2). | P1, P2 |
| Viewers with cross-links ("jump to it") | Viewer registry (`castlemist/ui/shell_viewers.h`); `navigate(file id)` reveals and opens. Links from the legacy windows (chat link, NPC, Ripper "open model") already go through `on_entry_selected`, which the shell follows. | P1 (follow), P2 (links from Slint viewers) |
| Status bar with counts and a message | Status bar: counts, selection, mirrored task text, progress, data badge. | P1 |
| Task overlay (modal) | Not copied as a modal: background jobs keep running without blocking (UI1 §3.1). The status bar shows the task; a task list with cancel buttons comes in P2. | P1, P2 |

### 2.2 Viewers

"Stays" marks the views where Castlemist's own is better and is kept as is.

| gw2rustbrowser viewer | Castlemist viewer in the shell | Phase |
|---|---|---|
| Model, model summary card, animation clip | **Stays**: D3D11 + Game 1:1 bgfx model view, Shader mode, animation, skeleton, LODs, cloth, effects, materials; embedded native. Summary cards for mesh-less models come with the model classes (UI1 branch 11). | P1; cards P5 |
| Material (AMAT) | **Stays**: Materials window (native) and the AMAT preview. | P1 |
| Map (mapc), collision, map shadow, map metadata, portal manifest | **Stays**: Map Window (fly/walk, full world, In-game shading). Shadow image, map metadata and portal lists as Slint tables. | P1; extras P5 |
| Bink video, cinematic | **Stays**: Bink playback with subtitles (RB cannot play Bink 2). Cinematic timeline, dialogue and resources as a Slint viewer above the player. | P1; timeline P4 |
| Game content (cntc) | **Stays**: the three-table content browser. | P1 |
| Hex | **Stays**: two hex views plus the Structure tree from the template. | P1 |
| Image | Embedded native image view (zoom, rotate, channels, alpha). | P1 |
| Paged image (PIMG) | Embedded native atlas with "Full atlas"; streaming zoom later. | P1; P5 |
| Star field (STAR) | Embedded native star map (Castlemist's sky research knows the fields RB calls unknown). | P1 |
| Strings (strs) | Embedded native table with string keys and decryption. | P1 |
| Sound, sound bank | Embedded native transport with the clip picker. Per-row play tables for ABNK/ABIX as Slint tables. | P1; P4 |
| Audio script (AMSP) | Slint tables from the template (sounds, triggers, handlers raw, playlists, settings). | P4 |
| Animation sequences (anic `seqn`) | Slint viewer: sequence list, step bar, trigger ticks, blend times, charge stages (TPL `PackAnimSequence*`). | P4 |
| Composite (cmpc) | Slint viewer: atlas layouts from `Composite::blit_sets`, parts, variants, optionally filled with real armour through the Ripper's compositor. | P4 |
| Bitmap font, TrueType/WOFF/EOT, glyph files | Slint specimen (fonts loaded with `AddFontMemResourceEx` into an image); AFNT after Castlemist's own research. | P5 |
| Emotes (emoc) | Slint table and timeline, model in Castlemist's own viewer. | P5 |
| Collision manifest (cmaC) | Slint table from `manifest_models`. | P5 |
| Text pack | Slint viewer: every game text by id and language, search, variants, string keys. | P4 |
| Text files | Embedded text preview; Slint view with content sub-groups and light colouring later. | P1; P5 |
| EULA | Embedded text preview. | P1 |
| Flash, pak, ICU, V8 | Header cards only if asked. | later |

---

## 3. Architecture

### 3.1 Who owns the state, and how the old main window retires without breaking the tools

**Phase 1: the shell is a view and controller over the existing state.** `AppState` (`g_app`, in
`src/ui/detail/app_state.h`) stays the single owner of the application's state and every native window.
The Slint shell never touches `g_app`: it talks to the `ui` layer through one public header,
`castlemist/ui/shell_bridge.h`, which the `ui` layer implements. The bridge offers:

- startup and shutdown: `start_core` (the theme, fonts, window classes, the legacy main window, created
  **embedded**), then `finish_startup` (command line, headless hooks, index autoload, setup offer), and
  `shutdown` (the same worker joins as today);
- placement: `place_legacy_pane(rect)` moves the embedded window over the shell's preview placeholder;
- selection: `open_entry(mft_index)` (the legacy `on_entry_selected`), `current_entry()`;
- names: `row_name(base_id, fetch)` (the legacy list's own tiers);
- filters: `set_filter_choices(content, era, seen)`, `name_search(text)`;
- commands: `run_command(id)` (§3.5);
- the tab strip: `set_middle_tab(tab)`;
- events, through one sink the shell registers: archive installed, index opened or closed, names changed
  (a list of base ids, or all visible rows), entry opened, status text, progress, data badge, legacy
  filter result.

**Embedded mode.** The legacy main window (`MainWndProc`) is created as a `WS_CHILD` of the Slint window
instead of a top-level window, with `g_app->embedded = true`. `layout_children` then lays out only the
preview column and the info column, and gives the left column (search, filters, list) and the status
strip zero size. Everything that works today keeps working, because it is the same code: the preview
surfaces, their toolbars, the timers, the `WM_APP_*` messages workers post to `g_app->hwnd_main`, and
every native window opened with `hwnd_main` as owner (Windows makes the Slint window, the top-level
ancestor, the owner; modal dialogs disable it).

The legacy list stays, hidden. It holds the providers the Name column uses and receives the Content/Era/Seen
filter result; the shell reads both through the bridge. Moving those out of `MainWndProc` is phase 3.

**Retiring the old main window (P3).** Each surface moves out of `MainWndProc` into its own viewer host
(a plain child-window class per surface, created by the viewer registry), the toolbars become Slint
toolbars that call the same functions (`set_model_mode`, `zoom_by`, `fit_view`...), and the providers move
from the hidden list into a `NameService`. When nothing is left in the legacy window but message handling,
it becomes a hidden message window (`HWND_MESSAGE`) that keeps receiving the workers' `WM_APP_*` messages,
so no worker changes. The classic shell (`--classic`) is removed only after the parity list in §4 is done.

**The switch, and why.** With Slint built in (CMake `CASTLEMIST_SLINT_SHELL`, default **ON**),
`castlemist.exe` opens the new shell. `castlemist.exe --classic` (or `CASTLEMIST_SHELL=classic`, or the
View menu's "Use the classic window next time", stored in HKCU) opens the old main window, unchanged.
Default ON because the owner chose Slint and should get it by just running the exe, and because the
gates then build and test what ships. `-DCASTLEMIST_SLINT_SHELL=OFF` keeps a build possible without Rust;
it produces the classic shell only.

### 3.2 Viewer registry

`castlemist/ui/shell_viewers.h` (in the `ui` layer, no Slint, tested headless):

```cpp
struct EntryFacts { PreviewKind kind; bool loaded, has_model, star_ok, video_open, content, pimg_atlas; ... };
enum class ViewerHost { LegacyPane, SlintCard, SlintTable, SlintTimeline };
struct ViewerSpec {
    const char* id; const char* label; int priority;
    bool (*accepts)(const EntryFacts&);
    ViewerHost host;
    std::vector<std::string> actions;   // command ids shown in the preview header
};
const ViewerSpec& pick_viewer(const EntryFacts&);   // highest priority that accepts
```

P1 registers the existing surfaces (model, Game 1:1, image, PIMG atlas, video, cinematic, audio, STAR,
strs, content browser, map summary, text) as `LegacyPane` viewers, each with its header actions (a model
offers glTF, atlas glTF and VRChat; a map offers Open in Map Window, World and Skybox; every entry offers
the raw exports). New viewers (P4 on) register a Slint host instead and never touch `layout.cpp` or
`preview.cpp`. Decoders and view models stay in `format/` or `extract/`, with no UI, and are tested there.

### 3.3 Background work and task progress

- **Catalog loader** (shell): reads the index once per index open (`load_meta_map`, magics, GEOM
  presence, sizes, asset paths) on a worker and builds the tree (`build_catalog`, pure). The db layer is
  thread-safe (`src/db/index_db.cpp`, T09b-F01).
- **List worker** (shell): sorts with keys computed once per row and filters; the newest request wins
  (UI2 F1).
- **Preview**: the legacy single cancellable extract worker (`LatestJobRunner`) and its debounce.
- **Name guesses, content names, asset ages, index build, exports, name download**: the legacy workers.
  They report through the status label and progress bar, which the shell mirrors; no call site changes.
- P2: a task list in the status bar with one row and a cancel button per running job, from the existing
  cancel entry points (`cancel_index_build`, `cancel_names_download`, `cancel_world_export`...).

### 3.4 Embedding native D3D/bgfx views: the airspace rules

Slint draws the whole client area with OpenGL (FemtoVG). A native child window always paints over it.

1. The Slint window gets `WS_CLIPCHILDREN`, so its frames leave the children alone.
2. The native pane follows a Slint placeholder. Its rectangle is read and applied before every frame
   (rendering notifier), and only when it changed (UI2 F3: no same-size resize).
3. Nothing Slint draws may need to cover a native child. The menus are native popup menus (separate
   top-level windows), so they open over everything. Slint overlays (About, command palette) hide the
   native pane while they are open. The filter combo boxes open downwards inside the list column, away
   from the pane.
4. Focus: a click on the Slint area gives the Slint window keyboard focus back from a native child
   (subclass of the top-level window), and shell shortcuts also work while a native child has focus
   (a thread keyboard hook routes them to the command table).
5. Presenting stays with each surface (sync interval 0 since the UI2 fixes).

### 3.5 Menu, command palette and command routing

`castlemist/ui/shell_commands.h` (in the `ui` layer, tested headless) is one table of commands: id
(`file.open`), title, menu (File, View, Tools, Help), the legacy `WM_COMMAND` id when there is one, and
shortcut. `run_command(id)` posts the legacy id to the legacy window (so it runs in `MainWndProc`, as a
menu click does) or calls a shell handler (About, palette, history, tabs). A test checks that every
command id in `build_menu()` has a command, so no menu item can be lost.

The menu bar is drawn by Slint in the top bar; each title opens the matching **native** popup menu from
`build_menu()` (`TrackPopupMenuEx` with the legacy window as owner, so `WM_INITMENUPOPUP` and
`WM_COMMAND` reach `MainWndProc` exactly as before). The command palette (Ctrl+K or Ctrl+Shift+P) is a
Slint overlay that filters the command table by title.

### 3.6 Keyboard shortcuts

| Keys | Command |
|---|---|
| Ctrl+F | Focus the search box |
| Escape (in search) | Clear the search |
| Alt+Left / Alt+Right | Back / forward through opened entries |
| Ctrl+K, Ctrl+Shift+P | Command palette |
| Ctrl+O | Open .dat |
| Ctrl+1..4 | Preview, Structure, Hex, Raw tab |
| Ctrl+M | Map Window |
| F1 | About |
| Arrows, Page Up/Down, Home/End | List and tree navigation |

### 3.7 Theme and accent

One theme engine: `theme.cpp`. The Slint `Theme` global's colours are set from the legacy palette
(`kColBg`, `kColPanel`, `kColCard`, `kColBorder`, `kColText`, `kColSubtle`, `kColAccent`) at start and on
every theme change, so Dark, Light, Custom and the accent apply to the shell and the embedded pane
together. Category tones (badges, dots) stay the shell's own.

### 3.8 DPI

The exe's manifest already declares per-monitor DPI awareness. Slint scales its logical pixels by the
window's scale factor; the native pane's rectangle is converted with the same factor before placement,
so it lines up at 100 %, 150 % and 200 %, and follows a move to another monitor. The legacy pane keeps
its own (pixel) layout, as today.

### 3.9 About and the Slint licence

Slint 1.19.1 is used under the Slint Royalty-free Desktop, Mobile and Web Applications License 2.0. Its
attribution requirement is met by Help > About, which shows Slint's `AboutSlint` element. The build
copies Slint's licence texts from the fetched source into `bin/licenses/slint/`, and the release zip
carries them.

### 3.10 Build changes

- `CASTLEMIST_SLINT_SHELL` (default ON) adds the `shell` layer (`src/shell/`, Slint + `castlemist::ui`)
  and links it into `castlemist.exe`. `cmake/Slint.cmake` fetches Slint 1.19.1 (tarball pinned by SHA-256)
  into the build tree, sets `Rust_CARGO_TARGET=x86_64-pc-windows-gnu` for MinGW, and keeps Skia off.
- Needs cargo/rustc (rustup stable >= 1.95, with `rustup target add x86_64-pc-windows-gnu`) and network
  at configure time (the tarball, Corrosion, and Slint's crates; cargo caches the crates afterwards).
  Configure fails with a message naming both ways out (install Rust, or `-DCASTLEMIST_SLINT_SHELL=OFF`).
- `slint_cpp.dll` is copied beside the exe in every configuration (Slint is a shared library; the
  release exe stays otherwise self-contained).
- The data-free gate (`tools/gate/run_gate.ps1`) puts `%USERPROFILE%\.cargo\bin` on PATH when cargo is
  not already there, and records rustc, cargo, the installed Rust targets and the Slint version and
  hash in its report.
- `proto/slint/` stays as the prototype (option `CASTLEMIST_PROTO_SLINT`), unchanged, until P2 removes it.

**Release packaging** (release rules): the zip adds `slint_cpp.dll` (stripped) and
`licenses/slint/`; it still holds no game data, keys, `bink2w64.dll` or index. Release exes keep
`-ffile-prefix-map` for every source folder; add the Slint `_deps` source folder and the cargo registry
folder to it.

---

## 4. Phases

Each phase merges on its own and keeps both gates green. Sizes: S about 1-2 days, M 3-5, L 1-2 weeks.

| # | Scope | Size | What the owner sees |
|---|---|---|---|
| **P1** (this branch) | The Slint shell as castlemist.exe's main window: menu bar (native popups), command palette, back/forward, search; category tree; file list with names; Content/Era/Seen filter row; preview header with badge, ids and tabs; the whole legacy preview and info panes embedded; Open in Map Window for maps; status bar mirroring the legacy status, progress and data badge; About with Slint's attribution; theme following the legacy palette; `--classic`; viewer and command registries with tests; build and gate changes. | L | The new look with everything still there. Every menu item, tool, dialog and preview works as before. |
| **P2** | Preview header polish: breadcrumb, per-viewer export buttons from the registry, Details collapsible; all 12 list columns with a chooser; `#n` search; reveal in tree; task list with cancel; column widths saved; remove `proto/slint/`. | M | gw2rustbrowser's full screen layout with Castlemist's names, filters and tools. |
| **P3** | Retire the legacy main window: surfaces become registry viewers in their own hosts; Slint toolbars for the model, image, audio and video views; `NameService` out of the hidden list; legacy window becomes a message window. | L | Same features, one consistent look across the toolbars; the old window code is gone from the shell path. |
| **P4** | New Slint data viewers (each its own branch): animation sequences, cinematic timeline/dialogue/resources, composite atlas layouts, text packs, audio script and bank tables. | M each | The viewers the owner asked for. |
| **P5** | Remaining viewers: fonts, emotes, manifests, map extras (shadow, metadata, portals), model summary cards with the model classes, text sub-groups, PIMG streaming zoom. | S-M each | Parity with gw2rustbrowser's viewer list, plus Castlemist's own. |
| **P6** | Parity check and retirement of `--classic`: every row of §1 confirmed in the new shell by the owner. Native tool windows stay native unless a rebuild gains something. | S | One shell. |

During the transition the classic shell stays available with `--classic`, and nothing is removed from it.

### P1 status (2026-12-17)

Done on `cm/slint-shell`:

- `castlemist.exe` opens the shell (`CASTLEMIST_SLINT_SHELL`, default ON). `--classic`,
  `CASTLEMIST_SHELL=classic`, Help > Use the classic window next time, and every GW2_* hook open the
  classic window. OFF builds without Rust.
- Category tree from the index (`shell_catalog`); without an index, "All entries" only.
- File list with the classic Name tiers, sort by every column (worker), debounced search over names,
  asset paths, base ids, file ids and the game-name search.
- Content, Era and Seen chips drive the classic filters.
- Menus: the classic File, View and Tools popups plus Help; command palette (Ctrl+K); shortcuts,
  also while a classic control has the focus.
- Preview header: name, badge, ids, tree path, asset path, viewer label and summary, the viewer's
  actions (Open in Map Window) and its exports; Preview, Structure, Hex and Raw tabs.
- The classic preview and info panes are embedded, so every preview kind works.
- Status bar mirrors the classic status line, progress bar and data badge; About shows AboutSlint;
  Slint's licence texts are copied to `bin/licenses/slint/`; the theme follows View > Theme.
- Tests: `test_ui_shell.cpp` (catalogue, commands and routing, viewers, the list seams).
- Gate: Rust on PATH, Rust and Slint recorded in the report.

Found on the way: Slint's FemtoVG (OpenGL) renderer presented no frame once the classic D3D11
surfaces were embedded, so the shell defaults to the software renderer (`SLINT_BACKEND` overrides).
*(Corrected in P2.1: this did not reproduce; the real defect was the window's DWM transparency.)*

Left for later phases or to check: the release zip must ship `slint_cpp.dll` and
`licenses/slint/`; per-monitor DPI changes were not tested; the list keeps no column widths; the
FemtoVG failure's cause is unknown.

## P2 (2026-12-17/18)

### P2.1 The renderer, the "draws nothing" report, and what was really wrong

**Cause found: the shell window was DWM-transparent.** Slint creates its winit window with
`with_transparent(true)` (`internal/backends/winit/winitwindowadapter.rs`, the window attributes).
winit 0.30.13 implements that on Windows with `DwmEnableBlurBehindWindow` over an empty region
(`platform_impl/windows/window.rs`, `on_create`), so DWM composites the whole window with per-pixel
alpha. Slint's own pixels are opaque. Everything GDI draws carries alpha 0, so the embedded classic
pane (its buttons, the info text, the gaps between them) was blended additively with whatever lay
behind castlemist. The owner saw it as "drawing transparent, showing windows behind it". D3D11 swap
chains are separate surfaces and were never affected. The fix: `make_window_opaque` (shell_win32)
turns blur-behind off as soon as the window exists. dwmapi is resolved at run time, as the classic
window already does.

**Evidence.** `proto/slint-d3d-repro` (`cm_slint_d3d_repro`) is a Slint window with one native child
over a placeholder: none, GDI (#c020c0), or a D3D11 swap chain (#20a040, flip or blt). It reads the
screen back and logs one line per configuration. On this machine (Windows 11, 2026-12-17):

| Renderer | Child | Options | Slint pixel | Child pixel |
|---|---|---|---|---|
| software | none | | #3060c0 drew | |
| femtovg | none / gdi / d3d flip / d3d blt | clip on/off, move in BeforeRendering, early child | #3060c0 drew | gdi **#d939d9** / d3d #20a040 |
| femtovg | gdi | `--opaque` | #3060c0 | **#c020c0** |
| software | gdi | none / `--opaque` | #3060c0 | **#d939d9** / **#c020c0** |
| femtovg | d3d flip | `--opaque` | #3060c0 | #20a040 |

The GDI child's colour is only right with blur-behind off, under both renderers.

**The phase 1 report did not reproduce.** P1 concluded that "FemtoVG presents no frame" from
captures: a PrintWindow image whose Slint area was white, and a screen grab that turned out to be
covered by another process's castlemist window. Rechecked with FemtoVG, every case drew correctly:
the repro (every row above); the shell without an index and with one, windowed and maximized; the
model view rendering in D3D11; the full screenshot tour; PrintWindow on- and off-screen. Each of the
brief's suspects was checked:
- WS_CLIPCHILDREN on or off: draws.
- A D3D11 child's pixel format or context: no interaction; the child has its own swap chain.
- Flip-model vs blt children: both draw.
- SetWindowPos from BeforeRendering: draws.
- Slint redrawing only on its own requests: frames keep coming (rendering-notifier counts).
- Skia: not tried. It needs clang and a Skia build for the GNU target, and nothing here needs it.

The P1 tour's white bottom strip had a different cause: the window was taller than the work area,
and the part below the screen came out white. The tour now sizes the window inside the work area
through Slint and logs each shot's size.

**Default and fallbacks.** FemtoVG is the default again (`SLINT_BACKEND` still overrides).
- Slint 1.19.1 probes for an OpenGL 2 driver before it creates the window (`glprobe.rs`) and falls
  back to its software renderer when there is none (a VM, a remote session).
- If a GPU renderer starts but presents no frame within 6 s, the shell restarts once with
  `SLINT_BACKEND=winit-software` and says so in the status line. The classic pane is embedded only
  after the first frame, so nothing is lost. `CASTLEMIST_SHELL_TEST_GPU_STALL=1` exercises this
  path; it was checked: the relaunched shell showed "Software" and the message.
- The status bar names the renderer.

**Frame times.** These come from `CASTLEMIST_SHELL_BENCH=1` in the tour, release build, real
Gw2.dat, window 1440 x 900, Oakheart (31481) open. Both renderers draw inside the window's WM_PAINT,
so the bench times WM_PAINT for both.

| | GPU (FemtoVG) | Software |
|---|---|---|
| List scroll, half a row every 16 ms for 3 s: frames drawn | 180 in 2.97 s (60.6/s) | 181 in 2.97 s (61.0/s) |
| List scroll: WM_PAINT per frame (render + present), median / p95 | 8.0 / 12.0 ms (includes the vsync wait in SwapBuffers) | 2.3 / 3.6 ms (partial redraw of the dirty rows) |
| List scroll: Slint's own render time (GPU notifier), median / p95 | 1.9 / 2.3 ms | n/a (no notifier) |
| Model orbit, 300 mouse moves sent to the D3D11 view: CPU per step (orbit + D3D11 frame), median / p95 | 0.10 / 0.57 ms | 0.09 / 0.31 ms |
| Model orbit: Slint frames during the orbit | 1 | 10 |

Both renderers hold the display rate while the list scrolls. Orbiting is the D3D11 view's own work
and barely touches Slint. In the debug build (Slint's Rust in the dev profile), FemtoVG took about
15 ms per scroll frame and software about 29 ms, so frame times are only meaningful in release.

**Choice for the 3D views (P2.3).** The native D3D11 child stays: a bare surface over a Slint
placeholder. It draws beside both renderers, and input reaches it directly, so orbit and zoom are as
smooth as in the classic window. The alternative was rendering to a texture and importing it into
Slint, which needs a D3D11-to-GL share or a readback every frame. The cost of a native child is
airspace: Slint can't draw over it. So the viewer's toolbar, animation strip and inspector sit
around the viewport, never on it.

### P2.2 CASTLEMIST_SLINT_SHELL: AUTO, ON, OFF

- AUTO (default) builds the shell when cargo, rustc and x86_64-pc-windows-gnu are present.
  Otherwise it builds the classic window only, with a CMake WARNING that says how to get the shell.
- ON makes a missing Rust a configure error.
- OFF builds the classic window only.

The probe lives in `cmake/RustProbe.cmake`. The gate configures with ON (`-SlintShell`, recorded in
the report), so it always tests the shell that ships. Checked with no Rust on PATH: AUTO warned and
built the classic `castlemist.exe`; ON failed and named what to install; OFF configured. With Rust,
AUTO configured the shell.

### P2.3 The viewers' own chrome in Slint

The classic window is now *bare* in the shell (`castlemist/ui/shell_controls.h`, `set_bare`). Its
viewer toolbars and its info column get no room, so only the viewer surface fills the preview body:
the model's D3D11 view, the image view, the text pane. The shell draws everything else
(`src/shell/ui/viewer.slint`, in the shell's theme):

- Model:
  - a toolbar: a segmented Full/Plain/Wireframe/Shader/Game 1:1 group, Grid, Skeleton, Reset view.
    When the pane is narrow these three show their glyphs only.
  - an animation strip: the clip or pose picker, play/pause, the playhead and the time;
  - an Inspect panel with collapsible sections:
    - Submeshes & LOD: the submesh, the LOD, Side by side;
    - Textures & Materials: Full-res/Reduced, the texture list, Effects, Cloth, UV map…,
      Materials…, Dyes…;
    - Lighting: the pre-pass toggle and the intensity slider;
    - Rig: GW2 rig, Follow camera and the headlight angle;
    - Transform: Move/Rotate/Scale, Reset, and the readout, which can be selected and copied.
- Image: zoom out/in, Fit, rotate, Alpha, an RGB/R/G/B/A group, Full atlas, Export…, and the size
  and mip count.
- Audio and video: one bar each. Audio has play/pause, stop, the sound picker, the position and the
  time. Video has play/pause, stop, loop, mute, volume, subtitles, the track and clip pickers, the
  position and the time.
- Map: a card with the world summary's figures as tiles (models, props, terrain chunks, collision,
  water, decals, warnings, ...). The full summary sits below in a selectable monospace box. *Open
  in Map Window* is the main action. The native pane is hidden for a map.
- Every entry: the info inspector replaces the info pane (*Details*; for a model it is the second
  tab beside *Inspect*). Its sections (Archive, Entry, Index, Texture metadata, Model, ...) are
  collapsible, and a folded section stays folded from entry to entry. The values can be selected,
  and each section, or all of them, can be copied. Ctrl+I or *Hide inspector* gives the viewer the
  whole pane.

**How a shell control reaches the classic one.** Every classic control still exists, zero-sized,
and keeps its own show/hide logic. So whether it applies to the entry on show is read off it
(`WS_VISIBLE`), and so are its check, its selection, its slider position and its text. That happens
ten times a second while a viewer with controls is on show. A shell control drives the classic
control exactly as a click would:

- a check box toggles, and its parent gets BN_CLICKED;
- a radio button checks its group;
- a combo box gets CB_SETCURSEL, then CBN_SELCHANGE;
- a track bar gets TBM_SETPOS, then WM_HSCROLL (TB_THUMBTRACK while dragging, TB_ENDTRACK when let
  go).

So every function keeps its behaviour by construction, and the classic code is not forked. Choice
lists open as native popup menus: nothing Slint draws may cover the D3D11 surface.

**The contract and its tests.** `classic_controls()` lists every classic viewer control with the
shell control that stands for it. The one exception is the light slider's caption, which lists its
reason. `viewer.slint` numbers the controls the same way (`global Ctl`). `shell_app.cpp` checks
the numbering at start, and if it ever disagrees, the shell keeps the classic controls rather than
drive the wrong ones. In `tests/test_ui_shell.cpp`:

- every classic control maps, or says why not;
- every shell control stands for exactly one classic control;
- a hand list of all 33 controls the classic model viewer shows is each reached by its shell
  control;
- the control kinds;
- the info parser: headings, keys, table lines and odd lines;
- the map card's figures.

**Evidence, real data** (release, GPU, 1440 × 900, scratch index copy):

- Screenshots in `build/shell-shots/`:
  - 01 model (toolbar, Inspect panel, animation strip);
  - 08 the info inspector;
  - 02 an ATEX texture (toolbar, mip table in the inspector);
  - 03 a map card;
  - 09 an audio entry.
- `tour.txt`:
  - lists which controls applied to each entry;
  - logs a drive check through the bridge. Wireframe, then Full, Grid off and on, the light
    intensity and LOD 1 each changed the classic window's state, and each was put back.
- Frame times with the new chrome:
  - orbit: 0.08 ms median and 0.28 ms p95 per mouse move with its D3D11 frame;
  - list scroll: 60.2 frames per second, WM_PAINT median 10.2 ms including vsync, GPU render
    median 1.95 ms;
  - unchanged from P2.1.

**Left for phase 3**:

- The per-submesh texture list (texpanel) is still the native list. In bare mode it shows as a
  strip under the model when *Texture list* is on. Port it to Slint, with thumbnails.
- A true mip picker. The extractor decodes only the base mip to RGBA (preview_pixels). The shell
  shows the mip count and the index's mip table, but cannot show mip n. That needs a decoder change,
  which is parser work.
- Content browser, string table, star map, cinematic and text viewers: the classic chrome around
  their surfaces stays. The content browser keeps its own list and search; the star view keeps its
  toolbar. Their actions are in the shell header.
- The map-scene controls (GW2_SCENE headless hook: layers, show map, preview) are not in the shell's
  path and stay classic.
- Choice lists as Slint popups, once there is a way to draw over the native surface; today they are
  native menus.
- Keyboard focus inside the inspector: the values can be selected with the mouse and copied with
  Ctrl+C, but Tab does not move between the shell's viewer controls.
