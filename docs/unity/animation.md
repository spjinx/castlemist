# Animation

Add your own animations to the GW2 animator. You get the animator from
[Avatars](avatars.md), step 3. Only the VRChat way below is
**VRChat only**.

**Build GW2 Locomotion** makes one controller, `<name> GW2 Locomotion`,
with GW2's own stances, moves and blend times. The clips are humanoid, so it
works on any humanoid avatar.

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
