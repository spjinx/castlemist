// castlemist: everyone joins as a GMMenu player but can switch to facilitator or GM from the menu's
// options (2026-10-25). The GMMenu's PlayerPermissions keeps "players are GM" as the base level, which
// shows the role buttons to everyone; this drops each player's current level to startPermission once
// the menu has set it up. No whitelist.
//
// v0.6.1: the class is there whenever CASTLEMIST_VRC is, and only the GMMenu parts need CASTLEMIST_GMMENU. Without
// GM Menu it does nothing, but UdonSharp still finds the class its program asset names (a user's world without GM
// Menu got "Script with U# program asset referencing it must have an UdonSharpBehaviour definition").

#if CASTLEMIST_VRC
using UdonSharp;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2StartAsPlayer : UdonSharpBehaviour
    {
#if CASTLEMIST_GMMENU
        public Sylan.GMMenu.PlayerPermissions permissions;
#endif
        public int startPermission = 0;   // 0 player, 1 facilitator, 2 GM

        void Start()
        {
            // after PlayerPermissions.Start, which sets the current level to the base one
            SendCustomEventDelayedFrames(nameof(_Drop), 3);
        }

        public void _Drop()
        {
#if CASTLEMIST_GMMENU
            if (permissions != null) permissions.SetTempPermission(startPermission);
#endif
        }
    }
}
#endif
