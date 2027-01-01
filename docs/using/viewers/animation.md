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
- The speaker plays the clip's **sounds**, for files of a body or a creature that has them. With the
  sounds on you can set how loud, and pick the **Ground**. For a creature that has no footsteps
  in the game files there is a switch to [give it some](models.md).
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

## Move

See a model run, jump and land as in the game. Open a model, then **Clips** on the right, then
**Move**. The model stays in place. With **Grid** on, the ground passes under it.

- **Run** starts it, **Stop** stops it. Pick one of the eight arrows for another direction.
- **Speed** decides if it walks, runs or sprints. The marks show where that changes.
  A player starts at the game's speed, 294. Backward and sideways are slower, as in the game.
- **Jump** plays the jump, the fall and the landing. **Fall height** picks the landing: under
  32 inches there is none, from 400 inches on it is the hard one (if the model has one).
- **In combat** makes it stand ready. A player then runs at 210, as in the game.
- **Sounds** plays the steps, the jump and the landing, for models that have them. Pick the
  **Ground** beside it. A long fall lands louder.
- Click in the panel and you can use the game's keys: W A S D, Q and E to turn, Space to jump.

Under the controls you see what plays: the state, the change into it, and each clip with its
strength. Compare it with the game.

### Round pad

**Round pad** at the top of the panel shows how the Unity export mixes the walk, run and sprint clips.
Up is forward. Every dot is a clip. The rings are the speeds, in metres per second.

- Drag the ring out from the middle. The model walks, runs, sprints or goes sideways to match.
- The clips that play light up and show their share. The list under the pad names them.
- Let go and the ring stays. **Middle** puts it back.
- With the keyboard: the arrow keys move the ring, **Home** puts it in the middle.
- **Stance** picks the weapon, if the model has clips for more than one.

Some clips hold no speed. The pad then measures it from the feet. If the feet do not show one, the clip
is put at 5 metres per second. A note under the pad tells you.

The game itself does not mix these clips. It plays one, then changes to the next. Pick **As in the
game** to see that.

You get no round pad for a model without walk or run clips, or for a mount.

### Mounts

**Mounts** run on the game's own blend trees. You get three more controls:

- **Walk** switches from running to walking.
- **Turning** is how fast it turns while you hold a turn. It leans into the turn.
  Most mounts turn faster or slower at full speed.
- **Slope** tilts it up or down a hill. When it stands across the hill, it tilts to the side.

!!! note "What is the game's and what is ours"
    From the game: the states, the blends, all speeds, how fast it starts, stops and turns, the
    jumps and the falls. A mount's skills and masteries count as off.
    Ours: a key to the side turns a mount that way. We think the game does this too, but we have
    no proof. A creature's limits come from the speeds of its own walk and run clips. If those hold
    no speed, it gets the player's limits. When a model lacks something, the panel says so.

**Try it:** base id 194291 (human female), 143493 (raptor), 144553 (griffon).

## Sequences, emotes and bone scales

These files show as cards:

| File | Card shows |
| --- | --- |
| Animation sequences | each sequence's **Variants**: intro, loop, outro. **Play in 3D** plays one. |
| Emote animations | each emote's **Timings**: start, duration, blend in and out |
| Bone scales | the model with the scales on it, and a slider for each bone |

### Play a skill at its real speed

**Play in 3D** on a sequence card plays the skill as the game does: each step at its own speed.
The row over the timeline has the controls:

- **Skill** or **Clip**: the skill at its real speed, or the plain clip.
- **Attack speed**: drag it, or click **Slow** (0.67×), **Normal** or **Quickness** (1.5×).
- **Repeat**: how often the repeating part runs. Pick **Hold until I let go** to keep it
  going, then click **Let go**.

The line below shows the real length and when the cast ends. The marks move with the speed.
The 1× button next to **Loop** is slow motion for you to watch. It does not change these numbers.

!!! note "What is sure and what is a guess"
    Sure: the speeds, Quickness and Slow, the repeating part, and where the cast ends.
    A guess: triggers 3, 4 and 5 are probably the hits.
    A few skills ignore Quickness in the game. The file does not say which.

### Emotes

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
