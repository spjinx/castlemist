# Game names

Files in the archive are only numbers. Castlemist finds their names in the
game's own data. That needs no download. It names about 49,000 files: items,
skills, traits, skins, maps and more. Another 4,500 files show what a chest, a
creature, a map marker or something like that is called.

![Names in the file list: real names, names with a diamond, and guesses in gray](../assets/v064/file-names.webp)

## Get even more names

About half of the item and skill names in the game's data are locked. The public
GW2 API has those. It is optional: run
**Help > Download all game names** once. The setup window can do it
too.

- It gets about 169,000 names. It takes about 15 minutes. Pets, minis,
  finishers, quests and stories are in it too.
- It needs no API key or account.
- It never starts by itself, also not after you build the index.
- You can keep browsing. If it stops, run it again. It picks up where it
  stopped.
- Names are saved in `content_names.tsv` beside the exe.

Without it, the locked names still appear, but slowly, as you scroll. Castlemist
asks the game's website for the ones on your screen. You can
[switch that off](tools/settings.md#missing-names).

When both have a name, you see the one from the API. It can say more:
"Trident of Force" where the game's data only says "Trident".

## What the Name column shows

| You see | Means |
| --- | --- |
| `Astralaria` | the in-game name of what uses this file |
| `Astralaria (+3)` | 3 more things use the same file |
| `Hard to Catch [Thief]` | a skill or trait of that profession |
| `Dueling [Mesmer], background` | a specialization's picture, and which one: its icon or its background |
| `Tyria (Surface), floor 1, explored, zoom 1` | a picture of the world map. See [Textures](viewers/textures.md#what-a-picture-is). |
| `Fractals of the Mists · map 1177` | another map file has the same name. The map's number tells them apart. |
| `◇ Crab` | no game name, but the game's own files name it. Click it to see more. |
| `~ like: Verdant Bow` (gray) | a guess. See below. |
| `◇ Nightspeaker` | no name and no guess, but we know the game folder of something that uses it. Click it to see the full folder. |

## Find what a profession has

Type a profession in the search box, like `mesmer`. You get the pictures of its
skills, traits and specializations. Add a word to find less: `mesmer dueling`.
This needs no download.

## Guessed names

Most models have no game name. Castlemist then guesses one, in gray with a
`~`. A guess comes from:

- a label inside the file, like `~ bow`;
- another model with the same rare textures: `~ like: Verdant Bow`;
- the maps that use it: `~ prop from Lion's Arch`;
- its shape: `~ large prop`.

Guesses are only hints. They are never exported. The side panel says what each
guess is based on.

Search finds the labels inside models too, like `bookshelf`. Those rows still
have the `~`, and come after all rows with a real name. This needs an index from
version 0.6.3 or later: update yours in [Data status](tools/data-status.md).

## Folder names

The game keeps its content in folders with scrambled names. Castlemist knows
the real name of about 8,600 of them. Each one is checked against the game's
own data before it is shown.

When a file has no name and no guess, the Name column shows a folder, like
`◇ Nightspeaker`. It is the folder of the game content that uses the file. If
many things use it, you see the folder most of them are in. A plain word gets
the folder above it too, like `◇ Effect.MTX`.

A folder shows while a guess is being made. The guess then takes its place.
Search by name finds the rows that show a folder.

Folder names need the content map. If you see none, open
[Decode a chat link](tools/chat-links.md) and press **Rebuild content map**.

## No names at all?

Names need the content map. Castlemist builds it when you open the game's
archive with an index. A big game patch can change where the game keeps some
names. Castlemist checks this each time. It then shows no names for those, never
wrong ones.

## After a game patch

Run **Download all game names** again. It only gets what is new. If new items
still have no name, rebuild the content map first in
[Decode a chat link](tools/chat-links.md) (**Rebuild content map**).

**See also:** [Search and commands](search.md), [Data status](tools/data-status.md).
