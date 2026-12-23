# Game names

Files in the archive are only numbers. Castlemist finds their names in the
game's own data and in the public GW2 API. Map names always come from the
game's own data.

![Skin names in the content browser](../assets/v060/content-names.png)

## Get every name

Run **Tools > Download all game names (GW2 API)** once. The setup window does
it for you too.

- It gets about 168,000 names. It takes about 15 minutes.
- It needs no API key or account.
- You can keep browsing. If it stops, run it again. It picks up where it
  stopped.
- Names are saved in `content_names.tsv` beside the exe.

Without it, names still appear, but slowly, as you scroll.

## What the Name column shows

| You see | Means |
| --- | --- |
| `Astralaria` | the in-game name of what uses this file |
| `Astralaria (+3)` | 3 more things use the same file |
| `Fractals of the Mists · map 1177` | another map file has the same name. The map's number tells them apart. |
| `◇ Crab` | no game name, but the game's own files name it. Click it to see more. |
| `~ like: Verdant Bow` (grey) | a guess. See below. |
| `◇ Nightspeaker` | no name and no guess, but we know the game folder of something that uses it. Click it to see the full folder. |

## Guessed names

Most models have no game name. Castlemist then guesses one, in grey with a
`~`. A guess comes from:

- a label inside the file, like `~ bow`;
- another model with the same rare textures: `~ like: Verdant Bow`;
- the maps that use it: `~ prop from Lion's Arch`;
- its shape: `~ large prop`.

Guesses are only hints. They are never saved, searched or exported. The side
panel says what each guess is based on.

## Folder names

The game keeps its content in folders with scrambled names. Castlemist knows
the real name of about 5,000 of them. Each one is checked against the game's
own data before it is shown.

When a file has no name and no guess, the Name column shows a folder, like
`◇ Nightspeaker`. It is the folder of the game content that uses the file. If
many things use it, you see the folder most of them are in. A plain word gets
the folder above it too, like `◇ Effect.MTX`.

A folder shows while a guess is being made. The guess then takes its place.
Search by name finds the rows that show a folder.

Folder names need the content map. If you see none, open
[Decode Chat Link](tools/chat-links.md) and press **Rebuild map**.

## After a game patch

Run **Download all game names** again. It only gets what is new. If new items
still have no name, rebuild the content map first in
[Decode Chat Link](tools/chat-links.md) (**Rebuild map**).

**See also:** [Search and commands](search.md), [Data status](tools/data-status.md).
