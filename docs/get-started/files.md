# Your files

Castlemist makes these files on your PC. Files without a folder sit beside
`castlemist.exe`.

## Yours: keep these

Castlemist cannot make these again. Copy them when you move to a new folder.

| File | Made by | Holds |
| --- | --- | --- |
| `character_looks.json` | Character Ripper | saved looks |
| `dress_looks.json` | Character Ripper | looks from the Dress up page |
| `closet.json` | Character Creation | the looks in your [closet](../using/tools/character-creation.md#the-closet) |
| `favorites.json` | Favorites | your [favorites and collections](../using/tools/favorites.md) |
| `music_lists.json` | Music player | your [playlists](../using/tools/music-player.md) |
| `addons.json`, `addons` | Add-ons | your [add-ons](../using/tools/add-ons.md), and which are on |
| `poses` | Pose the model | your saved [poses](../using/tools/pose.md) |
| `dumps\index\gw2_index.db.history.db` | index update | what each game update changed. Without it, [What's new](../using/tools/whats-new.md) starts over. |
| `%APPDATA%\castlemist\api_keys.dpapi` | Character Ripper | your [API keys](../using/tools/api-keys.md), encrypted |

## Safe to delete

Castlemist makes these again, or asks for them.

| File | Made by | Holds |
| --- | --- | --- |
| `dumps\packfile\gw2_packfile.json` | setup | the struct template |
| `dumps\index\gw2_index.db` | setup | the index |
| `content_map.bin` | setup | the content map |
| `skin_colors.bin` | dye helper | the colors of all skins. |
| `content_names.tsv` | setup | game names |
| `data_stamps.json` | setup | which game version each file is for ([Data status](../using/tools/data-status.md)) |
| `npc_catalogue.json`, `npc_facts.bin`, `npc_book.bin` | NPC catalogue | the NPCs, and which lines and scenes are theirs |
| `spoken_lines.bin` | Spoken lines | which voice lines play, and who says them |
| `public_lists.json`, `public_recipes.json` | Collectibles, Recipes | the game's public lists, kept for a day |
| `closet_pictures` | Character Creation | the pictures of the looks in your closet |
| `map_names.tsv`, `map_pictures.tsv` | the file list | names of maps, and of pictures of the world map |
| `wiki_pages.json` | the Wiki button | which things have a wiki page |
| `file_links.bin` | Files nothing uses | which file uses which |
| `dumps\index\gw2_picture_prints.bin` | Search by picture | a short print of each picture, about 100 MB |
| `dumps\index\gw2_texture_headers.bin` | Texture Gallery | the size of each picture |
| `dumps\index\gw2_index.db.mapnotes.db` | index update | what is on each map, for What's new |
| `dumps\index\gw2_fx_index.bin` | Particle Browser | which models have particles |
| `dumps\binaries\bink2w64.dll` | you, if you want | the video player for [cinematics](../using/viewers/cinematics.md) |

## After a game patch

1. Open **Help > Data status**. It shows what
   is out of date.
2. Click the fix button on each row. Or run **Help > Set up castlemist**
   and click **Do everything**.

Rebuilding the index only reads what changed. See
[Data status](../using/tools/data-status.md).

## Don't share them

These files are made from your copy of the game. Don't upload or share them.

An `.fbx` or `.blend` file that Blender made for you has the full name of its
folder inside. If that is a folder like `C:\Users\you`, your Windows name is
in it. Export to a folder without your name before you give such a file away.

## Not beside the app

- Your switches and the last folders you picked are in the registry, under
  `HKEY_CURRENT_USER\Software\castlemist`.
- `%LOCALAPPDATA%\Castlemist` says where Castlemist closed by accident, if it
  did. It holds only numbers, for a problem report.
