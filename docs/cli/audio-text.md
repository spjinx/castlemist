# Sound and text

The examples use `$dat` and `$tpl` from [the basics](index.md#the-basics).

## Sound

| Command | Does |
| --- | --- |
| `audio-extract --dat $dat --file-ids 184774,184775 --out-dir audio` | saves sounds as files |
| `voice-export --dat $dat --voice-id 123456 --out line` | saves one spoken line |
| `music-list --dat $dat --template $tpl --contains boss` | lists music playlists |
| `soundscan --dat $dat --template $tpl --contains waypoint` | finds sound scripts by name |
| `amsp-token --dat $dat --tokens bossmusic` | which sound scripts name a token |

## Text

| Command | Does |
| --- | --- |
| `text-base --dat $dat --out strs_textbase.csv` | the text table string decryption needs |
| `text-voices --dat $dat --out voices.csv` | which text goes with which voice line |
| `text-lines --dat $dat --keys textkeys.csv --textbase strs_textbase.csv` | captured lines with their voice and English text |

Reading encrypted text needs string keys. See
[generating-data.md](https://github.com/spjinx/castlemist/blob/master/docs/generating-data.md#3-string-keys--textkeyscsv-and-strs_textbasecsv).

## Cinematics

```powershell
.\gw2dat_cli.exe cinematic-tracks --dat $dat --file-id 184788
```

A cutscene's timeline: tracks, keys and the files it uses.

**See also:** [Sounds](../using/viewers/audio.md),
[Text and strings](../using/viewers/text.md),
[Cinematics](../using/viewers/cinematics.md).
