# Animation

Animation files are under **Models > Animation** in the tree.

## Clips

Click an animation file. The side panel lists its **Clips**.

- Click a clip to play it on a model. Use **Pick a model...** to choose
  which one.
- The timeline at the bottom has the playhead, the speed (like 1×) and the
  clip's events.
- **Load every clip** loads them all at once.

## Animation graph

Some files (`anic`) hold the game's animation plan: which clip plays when.
The **Graph** tab shows it. Click a state to play it in 3D.

The legend: **●** is read from the file. **○** means the meaning is a guess
(UNPROVEN).

## Sequences, emotes and bone scales

These files show as cards:

| File | Card shows |
| --- | --- |
| Animation sequences | each sequence's **Variants**: intro, loop, outro. **Play in 3D** plays one. |
| Emote animations | each emote's **Timings**: start, duration, blend in and out |
| Bone scales | how much each bone grows or shrinks |

![An animation sequence playing in 3D, with its variants and events](../../assets/screenshot-animation.png)

**See also:** [Models](models.md),
[Unity: animation](../../unity/animation.md),
[Command line: clips](../../cli/models.md#animation).
