// castlemist: a Lunatic Boatmaster portal door (2026-11-03, the user: "portals that open as the guild wars 2
// haunted doors next to him"). The Boatmaster's "I'd like to participate" (GW2Dialogue optionTarget) sends
// _Summon: the door rises (Unlurk), opens, and the VRChat portal to that map's world inside it turns on;
// after stayOpenSeconds it shuts and sinks away (Lurk) and is hidden. The doors share one spot beside him,
// so summoning one sends the others away. Local to the player who talked (the dialogue panel is too).
// On the door model's Animator: HauntedDoors' controller (bools "Present", "Open").
// 2026-11-03 (the user: "none of the doors should be appeared until they are clicked on dialogue-wise"): the door
// model is switched off (inactive, mist and particles too) until summoned and again once it has sunk away; this
// behaviour sits beside it, not on it.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2PortalDoor : UdonSharpBehaviour
    {
        public GameObject door;             // the door model: inactive while gone
        public Animator animator;
        public Renderer[] visuals;          // everything drawn: off while gone
        public Collider[] blockers;
        public GameObject portal;           // the VRCPortalMarker, on while the door stands open
        public GW2PortalDoor[] others;      // the doors on the same spot
        public float unlurkSeconds = 2f, lurkSeconds = 2f, openSeconds = 1f;
        public float stayOpenSeconds = 45f;

        int state;                          // 0 gone, 1 rising / closed, 2 open
        float closeAt;                      // Time.time it shuts; a later summon pushes it back

        void Start() { Gone(true); }

        public void _Summon()
        {
            if (others != null)
                foreach (GW2PortalDoor d in others) if (d != null && d != this) d._Vanish();
            if (state == 2)   // kept open
            {
                closeAt = Time.time + stayOpenSeconds;
                SendCustomEventDelayedSeconds(nameof(_Timeout), stayOpenSeconds);
                return;
            }
            closeAt = Time.time + unlurkSeconds + stayOpenSeconds;
            if (state == 1) return;   // already rising: its _Open queues the timeout
            state = 1;
            if (door != null) door.SetActive(true);
            SetVisible(true);
            SetBlockers(true);
            if (animator != null)
            {
                animator.Play("Hidden", 0, 1f);   // a re-enabled Animator starts on its default state: rise from hidden
                animator.SetBool("Open", false);
                animator.SetBool("Present", true);
            }
            SendCustomEventDelayedSeconds(nameof(_Open), unlurkSeconds);
        }

        public void _Open()
        {
            if (state != 1) return;
            state = 2;
            if (animator != null) animator.SetBool("Open", true);
            SendCustomEventDelayedSeconds(nameof(_PortalOn), openSeconds);
            SendCustomEventDelayedSeconds(nameof(_Timeout), stayOpenSeconds);
        }

        public void _PortalOn() { if (state == 2 && portal != null) portal.SetActive(true); }

        public void _Timeout() { if (state != 0 && Time.time >= closeAt - 0.1f) _Dismiss(); }

        /// Gone at once, no sinking: another door is rising on this spot (2026-11-03, the user: "lunatic boatmaster's
        /// portal doesnt change after being selected": the old door sinking through the new one hid the change).
        public void _Vanish()
        {
            if (state == 0) return;
            Gone(true);
        }

        public void _Dismiss()
        {
            if (state == 0) return;
            Gone(false);
        }

        void Gone(bool atLoad)
        {
            state = 0;
            if (portal != null) portal.SetActive(false);
            SetBlockers(false);
            if (animator != null && animator.enabled && animator.gameObject.activeInHierarchy)   // SDK 3.9.0 does not know isActiveAndEnabled
            {
                animator.SetBool("Open", false);
                animator.SetBool("Present", false);
            }
            if (atLoad) { SetVisible(false); if (door != null) door.SetActive(false); }
            else SendCustomEventDelayedSeconds(nameof(_Hide), lurkSeconds + 1f);   // closing, then sinking
        }

        public void _Hide()
        {
            if (state != 0) return;
            SetVisible(false);
            if (door != null) door.SetActive(false);
        }

        void SetVisible(bool v)
        {
            if (visuals == null) return;
            foreach (Renderer r in visuals) if (r != null) r.enabled = v;
        }

        void SetBlockers(bool v)
        {
            if (blockers == null) return;
            foreach (Collider c in blockers) if (c != null) c.enabled = v;
        }
    }
}
#endif
