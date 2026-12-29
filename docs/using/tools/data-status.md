# Data status

**Tools > Data status (is everything current?)...**, or click the right end
of the status bar.

It checks that every file Castlemist uses still matches your game. The status
bar shows **Data: up to date**, or **Data: 2 stale** in amber.

## The rows

Each row has a state, a reason and a fix button.

| Row | Fix |
| --- | --- |
| Gw2.dat | reopen it (the game patched while Castlemist was open) |
| Index | rebuild it. Only changed files are read again. |
| Struct template | make it again in [setup](setup.md) |
| Content map | rebuild it |
| Game names (optional) | download them again |
| API keys | **Manage keys**. **Check API keys online** asks the API if each key still works. |
| Saved looks, string keys, Blender | check that they are there |

## What the states mean

| State | Means |
| --- | --- |
| **Current** | made for this game version |
| **Stale** | made for an older game version. Rebuild it. |
| **Not set up** | optional, and not there yet |
| **Unknown** | nothing says which version it was made for. Rebuild it once to fix this. |

The [Character Ripper](character-ripper.md) also shows stale rows when it opens.

**See also:** [Your files](../../get-started/files.md).
