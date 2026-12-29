# Your files

Castlemist makes these files on your PC. They are safe to delete. Castlemist
makes them again, or asks for them.

| File | Made by | Holds |
| --- | --- | --- |
| `dumps\packfile\gw2_packfile.json` | setup | the struct template |
| `dumps\index\gw2_index.db` | setup | the index |
| `content_map.bin` | setup | the content map |
| `content_names.tsv` | setup | game names |
| `data_stamps.json` | setup | which game version each file is for ([Data status](../using/tools/data-status.md)) |
| `npc_catalogue.json`, `npc_facts.bin` | NPC catalogue | the NPCs, and which lines and scenes are theirs |
| `character_looks.json` | Character Ripper | saved looks |
| `dress_looks.json` | Character Ripper | looks from the Dress up page |
| `%APPDATA%\castlemist\api_keys.dpapi` | Character Ripper | your [API keys](../using/tools/api-keys.md), encrypted |
| `dumps\binaries\bink2w64.dll` | you (optional) | the video player for [cinematics](../using/viewers/cinematics.md) |

Files without a folder sit beside `castlemist.exe`.

## After a game patch

1. Open **Tools > Data status (is everything current?)...**. It shows what
   is out of date.
2. Click the fix button on each row. Or run **Tools > Set up castlemist...**
   and click **Do everything**.

Rebuilding the index only reads what changed. See
[Data status](../using/tools/data-status.md).

## Don't share them

These files are made from your copy of the game. Don't upload or share them.
