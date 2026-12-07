// castlemist: a GW2 door that opens while a player is near it (2026-10-25). The world importer
// (ProximityDoors.cs) puts it on a "GW2 Door Trigger" child of each placed prop whose model has
// "Open" and "Close" clips, with a trigger sphere around the door and the prop's Animator on its
// controller (Closed -> Opening -> Open -> Closing -> Closed on the bool "Open").
// Local: every client sees every player, so each opens the door for the same players without sync.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2ProximityDoor : UdonSharpBehaviour
    {
        public Animator animator;   // bool "Open"
        int inside;

        public override void OnPlayerTriggerEnter(VRCPlayerApi player)
        {
            ++inside;
            if (animator != null) animator.SetBool("Open", true);
        }

        public override void OnPlayerTriggerExit(VRCPlayerApi player)
        {
            inside = Mathf.Max(0, inside - 1);
            if (inside == 0 && animator != null) animator.SetBool("Open", false);
        }

        // A player who leaves the world inside the trigger gets no exit: count who is still inside.
        // (2026-11-24: this used to zero the count, so anyone leaving the instance anywhere closed all 20 doors on the
        // players standing in them.)
        public override void OnPlayerLeft(VRCPlayerApi player)
        {
            int left = Utilities.IsValid(player) ? player.playerId : -1;
            var sphere = GetComponent<SphereCollider>();
            int n = 0;
            if (sphere != null)
            {
                Vector3 c = transform.TransformPoint(sphere.center);
                Vector3 s = transform.lossyScale;
                float r = sphere.radius * Mathf.Max(Mathf.Abs(s.x), Mathf.Max(Mathf.Abs(s.y), Mathf.Abs(s.z)));
                var players = new VRCPlayerApi[VRCPlayerApi.GetPlayerCount()];
                VRCPlayerApi.GetPlayers(players);
                foreach (VRCPlayerApi p in players)
                {
                    if (!Utilities.IsValid(p) || p.playerId == left) continue;
                    if ((p.GetPosition() - c).sqrMagnitude <= r * r) ++n;
                }
            }
            inside = n;
            if (animator != null) animator.SetBool("Open", inside > 0);
        }
    }
}
#endif
