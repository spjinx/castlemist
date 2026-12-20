# Game names

The archive has no names. Every file is a number. Castlemist finds names in
the game's own data and in the public GW2 API.

![Skin names in the content browser](../assets/screenshot-content-names.png)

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
| `◇ Crab` | no game name, but the game's file list names it. Hover for the full path. |
| `~ like: Verdant Bow` (grey) | a guess. See below. |

## Guessed names

Most models have no game name. Castlemist then guesses one, in grey with a
`~`. A guess comes from:

- a label inside the file, like `~ bow`;
- another model with the same rare textures: `~ like: Verdant Bow`;
- the maps that use it: `~ prop from Lion's Arch`;
- its shape: `~ large prop`.

Guesses are only hints. They are never saved, searched or exported. The side
panel says what each guess is based on.

## After a game patch

Run **Download all game names** again. It only gets what is new. If new items
still have no name, rebuild the content map first in
[Decode Chat Link](tools/chat-links.md) (**Rebuild map**).

**See also:** [Search and commands](search.md), [Data status](tools/data-status.md).
