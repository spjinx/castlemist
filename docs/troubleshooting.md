# Troubleshooting

Problems people actually hit, roughly in the order you'd hit them. Each one
says what you see, why, and the fix.

## The prebuilt release

**Windows says "Windows protected your PC" when castlemist.exe starts.**
The release is not code-signed, so SmartScreen does not know it yet. Click
**More info > Run anyway**. To check the download first, compare
`Get-FileHash castlemist-v0.5.0-windows-x64.zip` with the `.sha256` file on the
release page.

**castlemist starts with an error about Direct3D, or the previews stay black.**
It needs a graphics card and driver with Direct3D 11. Update the graphics
driver; on a remote desktop or a virtual machine without 3D acceleration the
previews cannot draw.

**castlemist can't save its caches or names ("access denied").**
It keeps `content_map.bin`, `content_names.tsv` and `data_stamps.json` beside
`castlemist.exe`, so the folder must be writable. Unzip it somewhere under your
user folder (or `C:\castlemist`), not under `Program Files`.

## Setting up and building

**`fetch_externals.ps1` won't run: "running scripts is disabled on this system".**
PowerShell's execution policy. Run it exactly as written, with
`powershell -ExecutionPolicy Bypass -File tools\setup\fetch_externals.ps1`,
which allows just that one run.

**`fetch_externals.ps1` fails on bgfx with "Filename too long".**
Windows' 260-character path limit. The script turns on Git's long-path support
for these clones; if it still fails, the castlemist folder itself is buried too
deep. Move it somewhere shorter (e.g. `C:\dev\castlemist`) and re-run. Or leave
out `-WithBgfx`: only the optional **Game 1:1** view needs it.

**`cmake --preset ...` says "external/xxx is missing".**
A library isn't in `external/`. Run `fetch_externals.ps1` again; it fills in
whatever is missing.

**The build says `FAILED` with no error message.**
`g++` can't find its own helper DLLs because `C:\msys64\ucrt64\bin` isn't on
`PATH`. Add it (getting-started §1, step 4), **open a new terminal**, and build
again.

**`cmake` says "No CMAKE_CXX_COMPILER could be found" or "Ninja not found".**
Same cause, or the MSYS2 packages aren't installed. Check `g++ --version` and
`ninja --version` work in a new terminal.

**castlemist starts, then closes after two seconds with no window.**
Exit code `0xC0000139`: Windows loaded a mismatched copy of the MinGW runtime
DLLs from somewhere else on `PATH`. Use the `release` preset (it links the
runtime in), or see [building.md](building.md#the-startup-failure-you-will-otherwise-hit).

## Opening the archive

**The archive won't open.**
If the game or its launcher is running or patching, it may have the file
locked. Close Guild Wars 2 and try again.

**Models and maps show hex / "No struct template is loaded".**
You haven't done getting-started §5, or the file isn't where castlemist looks.
It must be `dumps\packfile\gw2_packfile.json` inside the castlemist folder (for
the prebuilt release, the folder you unzipped; beside `castlemist.exe` works
too), and a build from source must run from inside the repository (e.g.
`build\release\bin\`), because it searches upwards from its own location. Or
load it by hand with **File > Load Struct JSON...**.

**After a game patch, models that used to work come up empty.**
A chunk changed version. Regenerate the struct template
([struct-template.md](struct-template.md)).

**The Type / Container columns are empty and the filter boxes are disabled.**
No index is loaded. Build one (getting-started §6) and save it as
`dumps\index\gw2_index.db` so it loads by itself; or **File > Open Index DB...**.

**The index build left a `gw2_index.db.working` file instead of a new `gw2_index.db`.**
The build writes to `<name>.db.working` while it reads, checks and finalizes the
index. Watch the status bar through publication. If the build is interrupted or
Windows cannot replace a file, the working file can remain beside the destination.

Close other apps using the index, then choose **File > Build Index DB from .dat...**
and save to the same destination. Castlemist checks the archive's file table and
reuses valid saved work. It may re-read entries if the first build stopped before
saving them or the archive changed. For a first index in a standard startup
location, castlemist may also offer to publish a completed working file at startup.

## Names and search

**The Name column is empty everywhere.**
The content map hasn't been built yet. Run **Tools > Download all game names**
(it builds the map first), or **Tools > Decode Chat Link... > Resolve assets**.
Both need the index loaded.

**Names show `…` and fill in slowly as I scroll.**
They're being fetched on demand. Run **Tools > Download all game names** once
and they all come from the cache from then on.

**"Game names stopped early (...)".**
The reason is in the brackets: usually you're offline or the GW2 API is down or
slow. Run it again later; it resumes where it stopped. It's paced to stay under
the API's rate limit, so you won't get banned for running it.

**A name search finds nothing.**
Names are searched only once they're downloaded; the status bar says *no names
yet* when none are. Also check the three filter boxes: the search only shows
results that match them too. **Clear** resets everything.

**Typing in the search box searches by id instead of name.**
Text that is only digits (and spaces) is treated as an id. Add a word.

**Some names are grey and start with `~`.**
Those are guesses for models nothing in the game's API names
([using-castlemist.md](using-castlemist.md#guessed-names)). They are hints, not
names, and are never searched, saved or exported.

**The status bar says "this index predates shared-texture and map clues".**
The index was built before 0.5.0, so guesses lack the "like:" and "prop from"
clues. Build the index again over the same file with the struct template
loaded (click any model first so it loads); only models and maps are read
again, about a minute and a half on a fast SSD.

**New items from a patch have no name.**
Rebuild the content map (**Tools > Decode Chat Link... > Rebuild map**), then
run **Download all game names** again; it only fetches what's new.

## Character Ripper

**"API key rejected".**
The key is mistyped, deleted, or missing a permission. It needs **account**,
**characters** and **builds** (account.arena.net > Applications).

**Some slots say `no_skin` / aren't exported.**
Rings, accessories and amulets have no 3D model in the game, so there's
nothing to export. Everything else should resolve; if armor doesn't, rebuild
the content map (after a patch the cached one can be stale).

**Export for VRChat says Blender wasn't found.**
Install Blender in its default location
(`C:\Program Files\Blender Foundation\...`); castlemist looks there.

## Exports and videos

**An export waits, then fails naming a file another program holds.**
A virus scanner, a backup or sync tool, Unity or an image viewer had the file
open. castlemist retries such a file until it can write it, for up to 30
seconds in all per export, then gives up and marks the folder incomplete.
Close what holds it (or pause the sync tool) and export again. A file Windows
says can never be written (read-only, or no permission) fails at once.

**I closed castlemist during an export.**
It asks first, stops the export and leaves the folder marked incomplete.
Export again into the same folder.

**Videos (cinematics) don't play.**
castlemist ships no video codec. It uses `bink2w64.dll` from your own Guild
Wars 2 install: extract it once (getting-started §9) to
`dumps\binaries\bink2w64.dll` in the castlemist folder, or put it beside
`castlemist.exe`.

## Ghidra (struct template)

See the table at the end of [struct-template.md](struct-template.md#if-it-goes-wrong).

## Still stuck

Open an issue at <https://github.com/spjinx/castlemist/issues> with what you did,
what you saw (a screenshot of the status bar helps), and your Windows and GCC
versions (`g++ --version`).
