// castlemist: a GW2 reward chest (2026-11-09: the Ascent to Madness chest on the lowest level, the Clock Tower's path
// chests and Belfry chest). Model 499306, the Halloween 2012 chest. Interact opens it for you (its open clip, then the
// glowing open loop); it closes again after reopenSeconds so the next visit finds it shut. Local: every player opens
// their own chest, as in GW2 where loot is per player.
// The Animator's controller: "Closed" (default) -> "Open" on the trigger "Open" -> "Opened" (loop); "Closed" is
// played again to shut it.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2Chest : UdonSharpBehaviour
    {
        public Animator animator;
        public AudioSource openSound;
        public float reopenSeconds = 60f;

        bool open;

        public override void Interact()
        {
            if (open) return;
            open = true;
            DisableInteractive = true;
            if (animator != null) animator.SetTrigger("Open");
            if (openSound != null) openSound.Play();
            SendCustomEventDelayedSeconds(nameof(_Close), reopenSeconds);
        }

        public void _Close()
        {
            open = false;
            DisableInteractive = false;
            if (animator != null) { animator.ResetTrigger("Open"); animator.Play("Closed", 0, 0f); }
        }
    }
}
#endif
