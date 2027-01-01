# Sound and text

The examples use `$dat` and `$tpl` from [the basics](index.md#the-basics).

## Sound

| Command | Does |
| --- | --- |
| `audio-extract --dat $dat --file-ids 11571,11572 --out-dir audio` | saves sounds as files |
| `voice-export --dat $dat --voice-id 188189 --out line` | saves one spoken line |
| `spoken-lines --dat $dat --index gw2_index.db --words "by the six"` | finds spoken lines by their words, and who says them |
| `music-list --dat $dat --template $tpl --contains boss` | lists music playlists |
| `soundscan --dat $dat --template $tpl --contains waypoint` | finds sound scripts by name |
| `sound-code --dat $dat --template $tpl --file-id 13211 --handler hwalkheel --set terraintype=grs` | what a sound script's handler does, and the sound it starts on grass |
| `sound-code --dat $dat --template $tpl --skin 10702 --json` | the sounds a weapon skin has of its own when it is drawn and put away. `--skin all` counts them |
| `map-sounds --dat $dat --template $tpl --file-id 187611` | the sounds of a map's props and weather |
| `amsp-token --dat $dat --tokens bossmusic` | which sound scripts name a token |

`spoken-lines` is the search of [Spoken lines](../using/tools/spoken-lines.md).
Add `--who`, `--race human`, `--sex female`, `--plays` or `--text` to narrow it.
Without `--index` it leaves out the cutscenes. With `--keys` and `--textbase`
it reads more text.

## Text

| Command | Does |
| --- | --- |
| `text-base --dat $dat --out strs_textbase.csv` | the text table string decryption needs |
| `text-voices --dat $dat --out voices.csv` | which text goes with which voice line |
| `text-lines --dat $dat --keys textkeys.csv --textbase strs_textbase.csv` | captured lines with their voice and English text |
| `stories --dat $dat --list stories` | the game's stories, in order; `--id N` for one quest and what belongs to it |

Reading encrypted text needs string keys. See
[generating-data.md](https://github.com/spjinx/castlemist/blob/master/docs/generating-data.md#3-string-keys--textkeyscsv-and-strs_textbasecsv).

## Cinematics

```powershell
.\gw2dat_cli.exe cinematic-tracks --dat $dat --file-id 47718
```

The default JSON lists each sequence, group and track with its curve and flag keys.
Add `--details` to include group flags and `prop` (type, decimal-string value and
fileId), plus each track's inferred channel, confidence and `triggerKey` array.
Each event gives the time, four flags, two decimal-string tokens and four values.
`valueBits` preserves the four float bit patterns even if a value becomes JSON null.

Both modes validate the whole timeline, including properties, triggers and sequence
fields. Malformed records that the old brief reader skipped can now fail the read.

**See also:** [Sounds](../using/viewers/audio.md),
[Text and strings](../using/viewers/text.md),
[Cinematics](../using/viewers/cinematics.md).
