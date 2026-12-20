# Particle Browser

**View > Particle Browser...**

Find the game's effects and play them.

## The lists

| Tab | Lists |
| --- | --- |
| **Models** | every model that carries effects |
| **Effects** | every effect object, by kind (audio, decal, model, ...) |

Filter the models by **Streaks**, **Lightning**, **Mesh particles**,
**Bursts** and **Clip tracks**.

!!! note "The first time is slow"
    The first open scans about 200,000 models in the background. It can take
    about an hour. The result is saved, so later opens are fast.

## Play an effect

Pick a row. The effect plays in the viewer.

- **Emitters**: every part of the effect. Untick one to hide it.
- **Notes**: what the preview only guesses.
- **Statistics**: a 4-second test run. **Save stats...** saves it.
- At the bottom: **Restart**, **Loop**, **Seed**, **Speed** and the timeline.
- **Grid**, **Markers** and **Reset view** help you see.

## Use it elsewhere

- **Export for Unity...** saves the model for Unity.
- **Copy ID** copies the file ID.
- **Show in browser** opens it in the main window.

**See also:** [Command line: effects](../../cli/effects.md).
