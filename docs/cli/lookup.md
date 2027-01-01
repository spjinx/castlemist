# Look things up

The examples use `$dat` and `$tpl` from [the basics](index.md#the-basics).

## What is this file?

| Command | Tells you |
| --- | --- |
| `info` | the archive's header and how many files it has |
| `lookup` | a file ID's base ID, or a base ID's file IDs |
| `resolve` | reads one number as both kinds of ID, to tell which it is |
| `sniff` | what one file is: type, category, file extension, size |
| `parse` | one file's fields, named, with the struct template |
| `list` | the archive's rows as stored, or the files that fit your filters |

```powershell
.\gw2dat_cli.exe lookup  --dat $dat --file-id 1200313
.\gw2dat_cli.exe resolve --dat $dat --id 477426
.\gw2dat_cli.exe sniff   --dat $dat --base-id 477426
.\gw2dat_cli.exe parse   --dat $dat --file-id 1200313 --template $tpl --max-depth 4
```

`lookup` also searches IDs by their first digits: `--search-file-id` or
`--search-base-id`.

`sniff` gives the same answer as the app. `category` is the file's place in
the app's tree, such as `Bink Videos` or `Texts / Text / JavaScript`.
`extension` is what to save it as, such as `.bk2`, `.mp3`, `.js` or `.png`.
Add `--template $tpl` to sort models further.

`sniff` reads one file only. The app also looks at other files, so it can say
more about some: if a model has animation, the language of a string table,
and which images are font glyphs. `notChecked` in the answer tells you.

!!! tip "Base ID or file ID?"
    Base IDs move with every patch. File IDs don't. If an old ID opens the
    wrong file, it was probably a base ID. Use `resolve` to check.

## Find files by what they are

`list` has the same [filters](../using/search.md#filters-find-files-by-what-they-are)
as the app. It needs an up-to-date index.

```powershell
.\gw2dat_cli.exe list --dat $dat --index gw2_index.db --filter "triangles>=50000, glow=yes" --sort triangles
.\gw2dat_cli.exe list --dat $dat --index gw2_index.db --filter "long-side>=2048, format=DXT5" --limit 20
```

Use `>=`, `<=` or `=`. Put commas between filters.

- Models: `triangles`, `vertices`, `size` (meters), `parts`, `materials`,
  `clips`, `bones`, `has-clips`, `effects`, `glow`, `rig`, `shapes`
- Pictures: `long-side`, `width`, `height`, `format`
- Every file: `file-size` (KB)

`total` is the number of matches. `couldNotBeRead` counts files that may fit
but could not be read. They are left out.

## Which files does the game load together?

`manifests` reads the game's own load lists from its `Local.dat`. Only the
lists are read, nothing about your account.

```powershell
.\gw2dat_cli.exe manifests                              # every group
.\gw2dat_cli.exe manifests --dat $dat --group Global    # one group's files
.\gw2dat_cli.exe manifests --file-id 2892432            # the groups that have this file
```

With `--dat` the answer also says which files your archive has. `--missing`
lists only the others. See [Manifests](../using/tools/manifests.md) for the
same in the app.

## Which files does nothing use?

`unused-files` reads every file once and lists the ones no other file uses. It
takes 1 to 5 minutes. With `--cache` the result is kept, and the next time
takes 8 seconds.

```powershell
.\gw2dat_cli.exe unused-files --dat $dat --cache file_links.bin                  # counts, and the first 100 files
.\gw2dat_cli.exe unused-files --dat $dat --cache file_links.bin --group Models   # only models
.\gw2dat_cli.exe unused-files --dat $dat --cache file_links.bin --save list.csv  # all of them, as a table
```

The game's server may still ask for one of them. See
[Files nothing uses](../using/tools/files-nothing-uses.md) for the same in the app.

## Which add-ons are there?

`addons` lists the add-ons in your add-ons folder. For people who make one it also
checks it and tries it:

```powershell
.\gw2dat_cli.exe addons
.\gw2dat_cli.exe addons --check my-addon
.\gw2dat_cli.exe addons --run my-addon --dat $dat --file-id 157432
```

`--run` starts it at once. See [Make an add-on](../addons.md).

## Which file is this picture?

`picture-search` finds the textures that look like a picture. The first time it
reads every texture (3 to 10 minutes). With `--cache` that is kept, and the next
time takes a few seconds. It needs an index of the archive.

```powershell
.\gw2dat_cli.exe picture-search icon.png --dat $dat --index gw2_index.db --cache gw2_picture_prints.bin                      # a picture file
.\gw2dat_cli.exe picture-search shot.png --dat $dat --index gw2_index.db --cache gw2_picture_prints.bin --crop 600,410,64,64  # a part of it
.\gw2dat_cli.exe picture-search --file-id 65999 --dat $dat --index gw2_index.db --cache gw2_picture_prints.bin                # like a texture of the game
```

`"same": true` means that it is most likely the same picture. `"state": "nothing"`
means that no texture looks like it. Your picture is only read. See
[Search by picture](../using/tools/search-by-picture.md) for the same in the app.

## Which shaders are in the game program?

`exe-shaders` lists the shaders inside `Gw2-64.exe`, the program beside your
`Gw2.dat`. It only reads the program.

```powershell
.\gw2dat_cli.exe exe-shaders --dat $dat --find water            # what they take, and a likely use
.\gw2dat_cli.exe exe-shaders --dat $dat --kind compute --out sh # save them as .dxbc and text
.\gw2dat_cli.exe exe-shaders --dat $dat --pictures pics          # draw every one of them
```

`--pictures` saves a picture of each shader, drawn on a stand-in shape, and
`pictures.txt`: what each one was drawn with, its likely use, and how many
pixels are not one flat color.

With `--index` the answer also lists the shader files that have the very same
code. See [Shaders in the game program](../using/tools/program-shaders.md) for
the same in the app.

## Which models are like this one?

`similar` lists the models like one model, closest first. Give it a base ID.
It needs only the index.

```powershell
.\gw2dat_cli.exe similar 36479 --max 20
```

`kind` is `same-model`, `recolour`, `same-mesh`, `shares-meshes`, `nearly-same`,
`alike` or `same-skeleton`. `found` counts all of each kind. See
[Similar models](../using/viewers/models.md#similar-models) for what they mean.

## What differs between two files?

`compare` puts two files against each other, like
[Compare two files](../using/tools/compare.md) in the app. Give it two base IDs.

```powershell
.\gw2dat_cli.exe compare --dat $dat --left 374341 --right 366931 --template $tpl
```

`words` is the result in one line. `facts` lists sizes and counts. `model`,
`picture`, `fields` and `bytes` hold what differs. Each list shows the first 50;
`--max` changes that. A bad ID ends with an error.

## What uses a file?

`users` lists the items, skins, maps and skills that use a file, with chat
links. It needs the content map. `--names` adds names from the GW2 API
(goes online, no key).

```powershell
.\gw2dat_cli.exe users --file-id 1200313 --names
.\gw2dat_cli.exe users --content-type 66 --content-id 7562
```

The second line goes the other way: a skin's files.

## Every chat link

`chat-links` lists the chat links the game files can give: one line each, with
the link, its kind, its ID, a mark and its name.

```powershell
.\gw2dat_cli.exe chat-links --dat $dat --kind skins --name dreamer
.\gw2dat_cli.exe chat-links --dat $dat --kind map-points > points.txt
```

The kinds are `items`, `skills`, `recipes`, `skins`, `achievements`,
`map-points`, `traits` and `outfits`. The game may not show some of these
links. See [All chat links](../using/tools/all-chat-links.md) for the marks.

`chat-link` tells you what is in one link:

```powershell
.\gw2dat_cli.exe chat-link --dat $dat --link "[&DAYAAAAmAAAA]"
```

It reads every kind: items, builds, wardrobe and travel templates, WvW, coins
and more. Without `--dat` you get numbers in place of names.

## Build links

`build-link` turns a build link into JSON: the profession, specializations with
their traits, skills, pets or legends, and weapons.

```powershell
.\gw2dat_cli.exe build-link --dat $dat --link "[&DQQIOSAmNy15AHkApQGlAawBrAG1ALUA7QDtAC89FSsAAAAAAAAAAAAAAAACIwAyAAA=]"
.\gw2dat_cli.exe build-link --dat $dat --in links.txt > builds.json
```

`--in` reads a text file with one link on each line. `problems` in the answer
says what does not fit together. Without `--dat` you get numbers only.

The [Builds](../using/tools/builds.md) window shows the same with pictures.

## Mount skins, minis and novelties

`collectibles` lists every mount skin, mini, novelty, glider and outfit: one
line each, with its ID, name, icon file, model files, dyes and chat link.
`--count` counts them instead.

```powershell
.\gw2dat_cli.exe collectibles --dat $dat --kind minis --name choya
.\gw2dat_cli.exe collectibles --dat $dat --count
```

The [Collectibles](../using/tools/collectibles.md) window shows them in 3D.

## Your favorites

`favorites` lists what you starred and your collections, one line for each
thing. With `--dat` it also says which base ID each file has now, or `gone`.
`--file` reads another file, such as a collection from a friend.

```powershell
.\gw2dat_cli.exe favorites
.\gw2dat_cli.exe favorites --collection Dragons --dat $dat
```

You change them in the [Favorites](../using/tools/favorites.md) window.

## Achievements

`achievements` lists every achievement: one line each, with its ID, name,
points, categories, tiers, rewards, steps and chat link. `--id` shows one with
its texts. `--no-category` lists those that no category has.

```powershell
.\gw2dat_cli.exe achievements --dat $dat --name fractal
.\gw2dat_cli.exe achievements --dat $dat --id 8660
.\gw2dat_cli.exe achievements --dat $dat --list titles
```

`--list` also takes `categories`, `masteries` and `mastery-points`. `--count`
counts them instead. The [Achievements](../using/tools/achievements.md) window
shows them with pictures.

## Gem Store

`gemstore` lists what the game's files know about the Gem Store: one line each,
with its group, item ID, name, what it unlocks and chat link. `--id` shows one
with the shop's words and what is inside.

```powershell
.\gw2dat_cli.exe gemstore --dat $dat --group gliders
.\gw2dat_cli.exe gemstore --dat $dat --name raven
.\gw2dat_cli.exe gemstore --dat $dat --id 63909
```

`--count` counts them by group. Prices come from the game's server and are not
in the files. The [Gem Store](../using/tools/gem-store.md) window shows the list
with pictures.

## One page

`one-page` prints everything about one thing as JSON, as the
[All about it](../using/tools/one-page.md) window shows it.

```powershell
.\gw2dat_cli.exe one-page --dat $dat --link "[&AgHvdwAA]"
.\gw2dat_cli.exe one-page --dat $dat --type skill --id 9168
.\gw2dat_cli.exe one-page --dat $dat --file-id 1677045 --text
```

`--text` prints plain lines. `--find` looks a name up. Add `--index` with your
index file: without it the page misses the pictures, the models and what each
file is.
A row with `"guess": true` is likely, not proven.

## Museum

`museum` prints the pieces of the [Museum](../using/tools/museum.md) window as
JSON: room, title, sentence, how sure it is and the file IDs. `there` says
whether your `Gw2.dat` still has the piece.

```powershell
.\gw2dat_cli.exe museum --dat $dat
.\gw2dat_cli.exe museum --dat $dat --room test-maps
```

## Books

`books` lists the game's books, letters and notes. With `--id` it prints one of
them as text.

```powershell
.\gw2dat_cli.exe books --dat $dat --name diary
.\gw2dat_cli.exe books --dat $dat --id 391
```

`--markdown` keeps the marks the game writes in the text. `--count` counts the
books instead. The [Books](../using/tools/books.md) window shows them as pages.

## Dialogs

`dialogs` lists what people in the game say out loud. With `--id` it prints one
talk, line by line.

```powershell
.\gw2dat_cli.exe dialogs --dat $dat --keys textkeys.csv --textbase strs_textbase.csv --readable
.\gw2dat_cli.exe dialogs --dat $dat --id 19516
```

The lines are locked. If you have string keys, give them with `--keys` and
`--textbase`. `--readable` then leaves out talks you cannot read at all.
`--kind story` lists only one kind. `--count` counts them instead. The
[Dialogs](../using/tools/dialogs.md) window shows them too.

## Find and compare skills

`skill-search` finds a name or what a skill does. It gives the full count
and lists up to 100 skills. Use `--limit 0` to list them all.

```powershell
.\gw2dat_cli.exe skill-search --dat $dat --query "water field"
.\gw2dat_cli.exe skill-search --dat $dat --query "burning elementalist" --limit 10
.\gw2dat_cli.exe skill-compare --dat $dat --id 5491,5487
```

The two sides use the same [level and stats](../using/tools/skill-preview.md#compare-two-skills).
`only` tells you which side alone has a line. `higher` marks the larger number.

## A skill's tooltip

`skill-facts` writes what the game says about a skill, a buff, a trait or an
item. It works offline.

```powershell
.\gw2dat_cli.exe skill-facts --dat $dat --id 5491 --format text
.\gw2dat_cli.exe skill-facts --dat $dat --id 5487 --mode wvw --language French --format text
.\gw2dat_cli.exe skill-facts --dat $dat --kind item --id 14684,35999 > items.json
```

- `--kind` is `skill`, `buff`, `trait` or `item`.
- `--mode` is `pve`, `pvp`, `wvw` or `any` (the lines of all modes).
- `--language` is `English`, `French`, `German`, `Spanish` or `Chinese`.
- `--power`, `--healing`, `--condition` and `--level` are your own numbers.

A name the game hides shows its number.

## Recipes

`recipes` lists every crafting recipe: one line each, with its ID, rating,
crafts, what it makes, what goes in, how you learn it and its chat link.

```powershell
.\gw2dat_cli.exe recipes --dat $dat --craft chef --name pie
.\gw2dat_cli.exe recipes --dat $dat --id 6074
.\gw2dat_cli.exe recipes --dat $dat --id 6074 --raw
.\gw2dat_cli.exe recipes --dat $dat --item 19684
```

`--id` shows one recipe as a tree. `--raw` adds up its raw materials. `--item`
shows what makes an item and what it goes into. `--count` counts them by craft.

The [Recipes](../using/tools/recipes.md) window shows the same with pictures.

## Wiki pages

`wiki` tells you if a thing has a page on the official wiki (goes online).

```powershell
.\gw2dat_cli.exe wiki --kind item --id 30703
.\gw2dat_cli.exe wiki --kind creature --name "Tequatl the Sunless"
```

It sends only the number or the name.

## More

| Command | Tells you |
| --- | --- |
| `palette --id 21` | one colour palette's colours |
| `content --dat $dat --namespaces` | the content database's folders |
| `content --dat $dat --objects --type Item --name sword` | content objects: type, folder and name |
| `content --dat $dat --fields --type Skill --id 5491` | one object's known fields: range, recharge, effects, texts |
| `cgraph` | everything one content object links to |

**See also:** [Game content](../using/viewers/content.md),
[Chat links](../using/tools/chat-links.md),
[All chat links](../using/tools/all-chat-links.md).
