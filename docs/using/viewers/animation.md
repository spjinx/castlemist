# Animation

Animation files are under **Models > Animation** in the tree.

## Clips

Click an animation file. The side panel lists its **Clips**.

- Click a clip to play it on a model. Use **Pick a model...** to choose
  which one.
- The clips are in groups by weapon (**Unarmed**, **Greatsword**...). Names that fit no
  rule are in **Other**.
- Each line shows the clip's direction (**Forward**, **Left**, **Forward left**...), its speed in metres per
  second and its length. A blank means the file does not say.
- The timeline at the bottom has the playhead, the speed (like 1×) and the
  clip's events.
- **Load every clip** loads them all at once.

A model has a **Clips** tab too. Its own clips come first. The ones under **Shared** come from
a file that many models use, so they may look wrong on this model.

**Try it:** base id 118599 (a tree boss). *bossPunch* is its own. The *ugmwalk* clip is shared.

## Animation graph

Some files (`anic`) hold the game's animation plan: which clip plays when.
The **Graph** tab shows it. Click a state to play it in 3D.

The legend: **●** is read from the file. **○** means the meaning is a guess
(UNPROVEN).

## Blend tree

**Blend tree** sorts the clips into groups that belong together. Find it in three places:

- on an animation file, next to **Clips**
- on a model with clips of its own: open the **Clips** tab on the right
- on the animation plan (`anic`), next to **Sequences**. The button **Blend tree** on a
  sequence card opens it with only the clips that sequence can play.

The groups go from big to small: the weapon (or **Unarmed**), then the kind of move, then
walk, run or sprint, then the direction. Jumps go from start to fall to landing. Each clip
shows its length in seconds and its speed. Speed is in metres per second. A clip with
no speed has none in the file.

- Click a clip to play it on the model.
- Type in the box to find a clip or a group. A `?` stands for any letter: `?gmrun` finds the
  run clips of every weapon.
- Clips with a name that fits no rule are in **Other**. No clip is left out.

!!! note "The tree is a proposal"
    It is made from the clip names. The game file does not store this tree. The Unity export
    also mixes the walk, run and sprint clips by speed and direction.

**Try it:** base id 820747 (human female, 2,058 clips), 27431 (charr male), 528464 (the
animation plan), 730655 (a model with its own clips).

## Sequences, emotes and bone scales

These files show as cards:

| File | Card shows |
| --- | --- |
| Animation sequences | each sequence's **Variants**: intro, loop, outro. **Play in 3D** plays one. |
| Emote animations | each emote's **Timings**: start, duration, blend in and out |
| Bone scales | the model with the scales on it, and a slider for each bone |

To see an emote, click its bar. It plays on its model right below; use the buttons to
pause it or loop it.

### Bone scales

A bone scale file makes a body taller, thinner or bigger in some places. The card shows it
on the model the game uses it for. If the game uses it for more than one model, the arrows
over the view step through them.

- Drag a slider to change the model at once. A **region** (bold) moves all of its bones.
- Click a bone to see its nine values: turn, size and place.
  Place is how far the bone sits from the one before it.
- **Before** shows the model without the scales. **After** shows it with them.
- The round arrow next to a bone puts it back. **Reset all** puts everything back.
- **Table** shows the plain numbers. You also get the table when no model is known.
- **Copy JSON** copies the values, with your changes, as text.

Nothing is written to the game file.

!!! note "What is sure and what is a guess"
    Sure: which model goes with the file. The game's content names both together.
    Also sure: a bone passes its size on to the bones after it, unless the file's flag says
    it keeps it. A bone that keeps its size does not move the bones after it.

**Try it:** base id 588412 (a big suit of armor), 669430 (a turtle), 613765 (14 models).

![An animation sequence playing in 3D, with its variants and events](../../assets/v060/animation.png)

**See also:** [Models](models.md),
[Unity: animation](../../unity/animation.md),
[Command line: clips](../../cli/models.md#animation).
