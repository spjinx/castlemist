# Cinematics

Cutscenes are under **Cinematics** in the tree.

## Timelines (CINP)

A cinematic file is a timeline. The viewer shows:

| Part | Shows |
| --- | --- |
| **Track groups** | the parts of the scene. Click one to see its tracks. |
| **Tracks** | each track's keys over time |
| **Dialogue** | the lines spoken, with time and voice |
| **Resources** | the files the scene uses. Click one to open it. |

![A cinematic's timeline: track groups and their keys over time](../../assets/screenshot-cinematics.png)

The command palette can switch between the timeline and the movie.

Group kinds and curve shapes are guesses (UNPROVEN).

## Videos (Bink)

Videos play through `bink2w64.dll`, from your own game. Castlemist ships no
Bink files.

- If your game folder has `bink2w64.dll`, the setup window's **Use for
  videos** points Castlemist at it.
- Or set it in **Locations...** (**Bink video DLL**). See
  [Set up Castlemist](../tools/setup.md#locations).
- Or take it out of the archive. See
  [generating-data.md](https://github.com/spjinx/castlemist/blob/master/docs/generating-data.md#4-the-bink-runtime----bink2w64dll).

**See also:** [Sounds](audio.md),
[Command line: cinematic-tracks](../../cli/audio-text.md).
