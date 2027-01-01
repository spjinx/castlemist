# Particle Browser

**Pictures and sound > Particle Browser**

Find the game's effects and play them.

## The lists

| Tab | Lists |
| --- | --- |
| **Models** | every model that carries effects |
| **Effects** | every effect object, by kind (audio, decal, model, ...) |

**size** in the Effects list says how large the game draws the effect: 1 is the
model as it is. A picture on the ground has its width and length instead.

Filter the models by **Streaks**, **Lightning**, **Mesh particles**,
**Bursts** and **Clip tracks**.

!!! note "The first time is slow"
    The first open scans about 200,000 models in the background. It can take
    about an hour. The result is saved, so later opens are fast.

## Play an effect

Pick a row. The effect plays in the viewer.

- **Emitters**: every part of the effect. Untick one to hide it.
- **Notes**: what the preview only guesses. An effect that waits for the
  model's clips runs with all its parts at once here. To see it as in the game, click
  **Show in browser** and play the clips.
- **Statistics**: a 4-second test run. **Save stats...** saves it.
- At the bottom: **Restart**, **Loop**, **Seed**, **Speed** and the timeline.
- **Grid**, **Markers** and **Reset view** help you see.
- **Shake** moves the view as the effect does in the game. It is off at first, and
  only there for an effect that shakes.

## Use it elsewhere

- **Export for Unity...** saves the model for Unity.
- **Copy ID** copies the file ID.
- **Show in browser** opens it in the main window.

**See also:** [Command line: effects](../../cli/effects.md).
