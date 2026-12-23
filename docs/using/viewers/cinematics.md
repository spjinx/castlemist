# Cinematics

Cutscenes are under **Cinematics** in the tree.

## Timelines (CINP)

A cinematic file is a timeline. The viewer shows:

| Part | Shows |
| --- | --- |
| **Track groups** | the parts of the scene. Click one to see its tracks. |
| **Tracks** | each track's keys over time |
| **Dialogue** | the lines spoken, with time, speaker and voice |
| **Resources** | the files the scene uses. Click one to open it. |

![A cinematic's timeline: track groups and their keys over time](../../assets/v060/cinematics.png)

The command palette can switch between the timeline and the movie. Castlemist
remembers your pick: if you chose the movie, the next cinematic opens as a movie
too, also after a restart. Pick **Timeline** to go back.

Old cinematics open too. Castlemist reads every scene layout the game still has
(versions 6 to 36).

**Speaker** shows who says a line when the line's own text starts with a name,
like `Zojja: Stop right there!`. Many voiced lines do not say who speaks. For
those the column stays empty.

Open a group to see raw track types and inferred channel names. **Strong** means
linked tokens or synchronized light keys support the label. **Tentative** means
the group and value ranges suggest it. **Unknown** leaves the type uninterpreted.

- **Hide empty tracks** keeps tracks with any curve, flag or event key.
- **Keys & properties** lists static values, file references and every timed key.
  Events include both tokens, all four flags and all four values.
- **Swatches** appears for lights with matching key times on 7, 8 and 9. It treats
  those channels as red, green and blue in that order. The order and colour space
  are uncertain.

Curve plots use provisional per-second Hermite tangents. On file 47718,
sequence 1, group 196 (zero-based), channel 9, the first segment goes from 163
to 255. At its midpoint the plot gives 591.60, while normalized tangents give
220.50. Both match the stored endpoints. A matching in-game frame is still needed
to tell which interpolation the client uses.

Dialogue times mark text loads, not when a line leaves the screen. The movie
shows and hides its lines as the scene says: see [Subtitles](#subtitles).

The reader counts repeated text references toward a scene limit of 65,536 entries
and 1,048,576 UTF-16 units. Exceeding either limit drops the text list and leaves
the timeline available. The dialogue list and the info text each have a
separate limit of 1,048,576 copied UTF-16 units. After that, lines show `[text truncated]`.

## Videos (Bink)

Videos play through `bink2w64.dll`, from your own game. Castlemist ships no
Bink files.

- If your game folder has `bink2w64.dll`, the setup window's **Use for
  videos** points Castlemist at it.
- Or set it in **Locations...** (**Bink video DLL**). See
  [Set up Castlemist](../tools/setup.md#locations).
- Or take it out of the archive. See
  [generating-data.md](https://github.com/spjinx/castlemist/blob/master/docs/generating-data.md#4-the-bink-runtime----bink2w64dll).

### Subtitles

The **Subtitles** button is on when the video has lines you can read. It is grey
when there is nothing to show. The text beside it says why:

| Text | Means |
| --- | --- |
| **No subtitles** | the game has no lines for this video |
| **Subtitles locked: no text key** | the lines are encrypted and you have no key for them |
| **Subtitle text not found** | there are lines, but their text was not found |
| **Subtitles need the index** | build the index first |

**Some lines are locked** means the rest still show. Lines come in the language
of your text files, or in English when only the scene has the text.

The game does not say when some lines end. Those stay up long enough to read, or
until the next line. That part is a guess.

**See also:** [Sounds](audio.md),
[Command line: cinematic-tracks](../../cli/audio-text.md).
