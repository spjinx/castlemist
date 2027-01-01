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
.\gw2dat_cli.exe character --key-name main --character "Your Name" --dat $dat --out me.json
```

`me.json` is a **manifest**: what the character wears. The other commands
read it. Without `--dat` it has no infusion. If the character wears guild gear,
the manifest has its guild's emblem, as numbers; `--no-guild-emblem` leaves it out.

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
| `--hide-under-armor` | `character-assemble --combined`, `npc-export`, `npc-folder` | leaves out the [body under the armor](../using/tools/character-ripper.md#the-body-under-the-armor) |
| `--keep-far-copies` | `npc-export`, `npc-folder`, `character-export` (weapons and back items) | keeps the [rough copies](../using/exports.md#what-you-can-export) the game shows at a distance |
| `--dress "My look"` | `character-assemble`, `character-export`, `character-vrchat` | puts on a look you saved for this character on the [Dress up](../using/tools/character-ripper.md#dress-up) page. Add `--dress-file <file>` to read it from another file. |
| `--outfit 17` | `character-assemble`, `character-export`, `character-vrchat` | puts an outfit on over the armor. Add `--no-outfit-helm` to leave its headgear off. |
| `--infusion 79639` | `character-assemble`, `character-vrchat` | puts an infusion on, by its item id. `look-options` lists them. `0` takes off the one your character wears. The warnings say what of it is not in the file. |
| `--back-parts glider,jet` | `character-assemble`, `character-vrchat` | keeps parts of the back item that the game hides while you wear it. The output lists their names under `back_parts`. |
| `--metres` | `character-assemble` | metres instead of game units |
| `--research` | `character-assemble` | a [research file](../blender/research.md) |

## Looks and parts

| Command | Does |
| --- | --- |
| `look-options --race human --gender female --dat $dat` | what a race can look like, with the infusions and what each does |
| `look-set --character "Your Name" --face 3 --hair 12` | saves a look |
| `look-thumbs` | picture thumbnails of a look part |
| `composite-types`, `composite-find` | the game's body and armor parts |

## Armor sets

The game has no list of armor sets, so Castlemist works them out. It groups
armor skins by name, by the game's hidden piece names, and by armor boxes,
unlock lists and achievement rewards.

```powershell
.\gw2dat_cli.exe armor-sets --dat $dat --index gw2_index.db                       # every set
.\gw2dat_cli.exe armor-sets --dat $dat --index gw2_index.db --weight heavy --complete
.\gw2dat_cli.exe armor-sets --dat $dat --index gw2_index.db --set Draconic --weight heavy
```

The list has full sets, partial sets (3 to 5 pieces) and town clothes. Each
set has a `key`, such as `dragon.h`. Use it with `--set`. The last letter is
the weight, so `--weight` with a key of another weight is an error.

| Option | Does |
| --- | --- |
| `--weight light`, `medium`, `heavy` or `clothing` | one weight only |
| `--complete` | only sets with all six pieces |
| `--filter TEXT` | only sets with this text in a name |
| `--found box` | only sets found this way: `name`, `internal`, `box`, `list` or `achievement` |
| `--min-pieces 1` | also list single pieces |
| `--pieces` | list every set's pieces |
| `--races` | say which races have every piece |

`found_by` says how a set was found. `Achievement` means an achievement
rewards it.

`also_in` is the same set in another weight. `same_box` is a different set
that comes in the same armor box.

Some sets have several names. The cultural sets share their shapes between
races: `cultlab.l` is Adept for asura, Invoker's for charr, Sheepskin for norn
and Snapdragon for sylvari. `variants` lists each name with its skins and
its race.

Outfit pieces are not armor, so they are left out.

Names come from the game file. **Download all game names** in the app adds more.
A set without a name shows its hidden code.

### Export a set

`armor-set-export` puts one set on a race body and writes it out. You need no
API key and no character.

```powershell
$set = "--set", "dragon.h", "--race", "human", "--gender", "male", "--dat", $dat, "--index", "gw2_index.db"
.\gw2dat_cli.exe armor-set-export @set --glb draconic.glb      # the whole character, one file
.\gw2dat_cli.exe armor-set-export @set --pieces draconic       # body.glb and one file per piece
.\gw2dat_cli.exe armor-set-export @set --vrchat avatar         # a VRChat avatar
```

| Option | Does |
| --- | --- |
| `--set Draconic --weight heavy` | pick the set by name instead of key |
| `--variant Sheepskin` | for a set with several names: wear this one. `--set Sheepskin` does the same. Without it, you get the name made for the race. |
| `--physique 3` | body type |
| `--dye 673,1,1,1` | one dye id per channel, for every piece. Without it, each piece has its own default dyes. |
| `--dye-material metal` | force one material for the dyes: `cloth`, `leather`, `metal` or `fur`. Without it, each piece uses what it is made of. |
| `--piece Coat=10707` | wear another piece for a slot (see `alternates` in `armor-sets --set`) |
| `--look-of "Your Name"` | use that character's saved look. Without it, the body has the race's first face and hair. |
| `--aquatic` | with `--pieces`: also the aquatic helm |

Some sets are made for one race only. Pieces a race has no model for are left
off and listed under `missing`.

The body under the armor stays in the file. Nothing is cut away. Each hidden
part is its own mesh: `Body_Chest`, `Body_Legs`, `Body_Hands`, `Body_Feet`,
`Undergarment_Top` and `Undergarment_Bottom`. So is the hair under a helm
(`Hair`). They have the plain skin texture, without armor paint. Each says which piece covers it
(`castlemist_covered_by`) and sits on its own UV tile (`castlemist_uv_tile`),
so a shader with UV discard can hide it.

A plain viewer has no UV discard. It draws those meshes, and skin can show
through the armor. Hide or delete them there. The command prints a note that
lists them.

## NPCs

| Command | Does |
| --- | --- |
| `npc-list --dat $dat --race charr --limit 20` | find NPCs |
| `npc-show --dat $dat --id 12345` | one NPC |
| `npc-model --dat $dat --id 12345` | which model stands for an NPC, and what it wears |
| `npc-export --dat $dat --id 12345 --out-dir npc_12345` | an NPC as `.glb` files |
| `npc-folder --dat $dat --id 12345 --out npc --fbx` | an NPC folder for [Unity](../unity/worlds.md#add-an-npc) |
| `npc-names --dat $dat` | names the minipets from the API |

**See also:** [Character Ripper](../using/tools/character-ripper.md),
[NPC catalogue](../using/tools/npc-catalogue.md),
[Armor sets window](../using/tools/armor-sets.md),
[Fit GW2 gear to your avatar](../blender/avatar-fit.md).
