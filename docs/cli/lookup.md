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
| `list` | the archive's rows as stored |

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

## Which models are like this one?

`similar` lists the models like one model, closest first. Give it a base ID.
It needs only the index.

```powershell
.\gw2dat_cli.exe similar 36479 --max 20
```

`kind` is `same-model`, `recolour`, `same-mesh`, `shares-meshes`, `nearly-same`,
`alike` or `same-skeleton`. `found` counts all of each kind. See
[Similar models](../using/viewers/models.md#similar-models) for what they mean.

## What uses a file?

`users` lists the items, skins, maps and skills that use a file, with chat
links. It needs the content map. `--names` adds names from the GW2 API
(goes online, no key).

```powershell
.\gw2dat_cli.exe users --file-id 1200313 --names
.\gw2dat_cli.exe users --content-type 66 --content-id 7562
```

The second line goes the other way: a skin's files.

## More

| Command | Tells you |
| --- | --- |
| `palette --id 21` | one colour palette's colours |
| `content --dat $dat --namespaces` | the content database's folders |
| `content --dat $dat --objects --type Item --name sword` | content objects: type, folder and name |
| `cgraph` | everything one content object links to |

**See also:** [Game content](../using/viewers/content.md),
[Chat links](../using/tools/chat-links.md).
