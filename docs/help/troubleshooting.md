# Troubleshooting

Each problem says what you see, then the fix.

## Opening the archive

**The archive won't open.**
The game or its launcher may be using it. Close Guild Wars 2 and try again.

**Models and maps show hex, or "No struct template is loaded".**
The struct template is missing. Run **Help > Set up castlemist**, or
load it with **File > Load Struct JSON (gw2_packfile.json)...**. See
[First run](../get-started/first-run.md).

**After a game patch, models come up empty.**
Make the struct template again in [setup](../using/tools/setup.md). Check
[Data status](../using/tools/data-status.md) too.

**The category tree is empty, or the filters are off.**
No index is open. Build one in setup, or use **File > Open Index DB...**.

**A `gw2_index.db.working` file was left behind.**
The index build stopped before it finished. Close anything using the index,
then choose **File > Update the Index**, or build it again to the same place.
Castlemist reuses the work it already did.

## Names and search

**The Name column is empty.**
The content map isn't built yet. Open **Tools > Decode a chat link** and press
**Rebuild content map**. It needs the index.

**Names fill in slowly as I scroll.**
Those names are locked in the game's data. They come from the GW2 API. To get
them all at once, run **Help > Download all game names**. This is optional.

**"Game names stopped early (...)".**
The reason is in the brackets, usually no internet or the API is down. Run it
again later. It picks up where it stopped.

**A name search finds nothing.**
Some names are locked in the game's data. The optional **Help > Download all
game names** adds them. Text that is only numbers searches by ID: add a word.

**New items from a patch have no name.**
Rebuild the content map (**Tools > Decode a chat link > Rebuild content
map**), then download the names again.

## Character Ripper

**"API key rejected".**
The key is wrong, deleted, or missing a permission. It needs **account**,
**characters** and **builds**. See [API keys](../using/tools/api-keys.md).

**Some slots aren't exported.**
Rings, amulets and accessories have no 3D model. If armor is missing, rebuild
the content map.

**Export for VRChat says Blender wasn't found.**
See [Blender troubleshooting](../blender/troubleshooting.md).

## Building from source

**The build says `FAILED` with no error message.**
`C:\msys64\ucrt64\bin` isn't on your `PATH`. Add it, open a new terminal, and
build again.

**`fetch_externals.ps1` won't run.**
Run it exactly as written, with `powershell -ExecutionPolicy Bypass -File ...`.

**`fetch_externals.ps1` fails with "Filename too long".**
Move the Castlemist folder somewhere shorter, like `C:\dev\castlemist`.

**Castlemist closes two seconds after starting, with no window.**
Windows loaded the wrong MinGW files. Use the `release` preset. See
[building.md](https://github.com/spjinx/castlemist/blob/master/docs/building.md#the-startup-failure-you-will-otherwise-hit).

**See also:** [Unity troubleshooting](../unity/troubleshooting.md),
[Blender troubleshooting](../blender/troubleshooting.md),
[FAQ](faq.md).
