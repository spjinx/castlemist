# Characters and NPCs

The examples use `$dat` from [the basics](index.md#the-basics).

## API keys

Save keys in the [Character Ripper](../using/tools/api-keys.md) first. Then:

```powershell
.\gw2dat_cli.exe keys                  # where the keys are, and their names
.\gw2dat_cli.exe keys --delete-plain   # delete an old plain api_keys.json
```

`keys` never prints a key.

## Get a character

```powershell
.\gw2dat_cli.exe character --key-name main                                   # list characters
.\gw2dat_cli.exe character --key-name main --character "Your Name" --out me.json
```

`me.json` is a **manifest**: what the character wears. The other commands
read it.

Other ways to give a key: `--key-stdin` (first line of input), or the
`GW2_API_KEY` environment variable.

## Export a character

| Command | Writes |
| --- | --- |
| `character-assemble --manifest me.json --dat $dat --combined --out me.glb` | the whole character on one skeleton |
| `character-export --manifest me.json --dat $dat --out pieces` | one `.glb` per piece |
| `character-vrchat --manifest me.json --dat $dat --out avatar` | a VRChat avatar (`.glb` and `.fbx`) |

Useful options:

| Option | For | Does |
| --- | --- | --- |
| `--animator --stance u,w,g` | `character-vrchat` | adds GW2's moves. See [Avatars](../unity/avatars.md). |
| `--unity-project <project>` | `character-vrchat` | writes into your Unity project |
| `--weapons stowed`, `hands` or `none` | `character-assemble` | where the weapons go |
| `--metres` | `character-assemble` | metres instead of game units |
| `--research` | `character-assemble` | a [research file](../blender/research.md) |

## Looks and parts

| Command | Does |
| --- | --- |
| `look-options --race human --gender female --dat $dat` | what a race can look like |
| `look-set --character "Your Name" --face 3 --hair 12` | saves a look |
| `look-thumbs` | picture thumbnails of a look part |
| `composite-types`, `composite-find` | the game's body and armor parts |

## NPCs

| Command | Does |
| --- | --- |
| `npc-list --dat $dat --race charr --limit 20` | find NPCs |
| `npc-show --dat $dat --id 12345` | one NPC |
| `npc-export --dat $dat --id 12345 --out-dir npc_12345` | an NPC as `.glb` files |
| `npc-folder --dat $dat --id 12345 --out npc --fbx` | an NPC folder for [Unity](../unity/worlds.md#add-an-npc) |
| `npc-names --dat $dat` | names the minipets from the API |

**See also:** [Character Ripper](../using/tools/character-ripper.md),
[NPC catalogue](../using/tools/npc-catalogue.md),
[Fit GW2 gear to your avatar](../blender/avatar-fit.md).
