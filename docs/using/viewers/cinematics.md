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
| **3D** | the scene, played |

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
- **Swatches** appears for lights with matching key times on 7, 8 and 9: blue, green
  and red.

Dialogue times mark text loads, not when a line leaves the screen. The movie
shows and hides its lines as the scene says: see [Subtitles](#subtitles).

The reader counts repeated text references toward a scene limit of 65,536 entries
and 1,048,576 UTF-16 units. Exceeding either limit drops the text list and leaves
the timeline available. The dialogue list and the info text each have a
separate limit of 1,048,576 copied UTF-16 units. After that, lines show `[text truncated]`.

### Play a scene in 3D

Open the **3D** tab. Castlemist loads the scene's models, then its map. You can
press play as soon as the models are in. **Cancel** stops the loading and keeps
what is there.

- **Play** or Space starts and stops. Drag the bar to jump.
- **Scene camera** shows what the scene's cameras see, with their cuts.
- **Free camera** lets you look around: drag to look, W A S D to move, Q and E for
  down and up, Shift for faster. The mouse wheel moves you forward and back.
- Spoken lines play at their time, with their text under the picture.

A line under the picture says what is missing. Some things are never shown:

- your own character, and actors the game picks while it runs (they are counted)
- pictures, movies and effects laid over the screen
- music and sound effects
- leaves and grass, and moving parts of the map

When the scene names no map, or the map is not in your archive, the models stand
on a plain floor. Without the index Castlemist cannot find the map: build it with
**File > Build Index DB**. Lights have the scene's colours there, but shine from where you
look: the direction in the file is not understood yet.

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
