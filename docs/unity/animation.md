# Animation

Add your own animations to the GW2 animator. You get the animator from
[Avatars](avatars.md), step 3. Only the VRChat way below is
**VRChat only**.

**Build GW2 Locomotion** makes one controller, `<name> GW2 Locomotion`,
with GW2's own stances, moves and blend times. The clips are humanoid, so it
works on any humanoid avatar.

## Moves borrowed from another weapon

GW2 does not have every move for every weapon. A charr with a greatsword,
for example, jumps with the one-handed animation. Castlemist takes the same
one the game takes.

For a few moves GW2 has nothing to take, such as gliding with a weapon in
hand. There Castlemist picks a similar animation, so no move stands still.
The build message in the **Console** says how many moves that is. The list is
in `<name>.animator.json`, under `guesses`.

Did you export your avatar with 0.6.3 or older? Export it again, then run
**Build GW2 Locomotion** again. Older exports still work, with their old
animations.

## Add your own states

Building the controller again empties it first. Anything you add to it is
lost on the next build. So keep your own animations somewhere else.

**Plain Unity:**

1. Click the controller and press **Ctrl+D** to copy it.
2. Open the copy in the **Animator** window. Add your states there.
3. Put the copy on your model's **Animator**.

**VRChat (VRChat only):** put your own animations in another layer, such as
FX or Action. Leave the Base layer to the GW2 controller.

## More detail

[gw2-anim-blend-trees.md](https://github.com/spjinx/castlemist/blob/master/docs/research/gw2-anim-blend-trees.md): what is
inside the controller, and how Castlemist reads GW2's animation plan.
