// castlemist: a walk-in portal to another zone of the same world (2026-11-09; GW2ZoneTravel). On a trigger
// collider; the local player walking in travels to `zone`. In the Metaverse world the Lunatic Boatmaster's doors
// open onto one of these instead of a VRChat portal to another world.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2ZonePortal : UdonSharpBehaviour
    {
        public GW2ZoneTravel travel;
        public int zone;
        public GW2PortalDoor openDoor;      // a return portal: this door is summoned (and kept open) whenever the zone shows

        void OnEnable()
        {
            if (openDoor != null) SendCustomEventDelayedSeconds(nameof(_OpenDoor), 0.5f);
        }

        public void _OpenDoor()
        {
            if (openDoor != null) openDoor._Summon();
        }

        public override void OnPlayerTriggerEnter(VRCPlayerApi player)
        {
            if (player == null || !player.isLocal || travel == null) return;
            travel.TravelTo(zone);
        }
    }
}
#endif
