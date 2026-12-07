// castlemist: GM-controlled access to the Mad realm's zones (2026-11-09, the user: "make ascent to madness a toggleable
// zone that gms can only toggle access on and off for. as well as the raceway/reaper's rumble. this will gray out the
// lunatic boatmaster options but have them still be visible"). One synced mask of closed zones, for everyone in the
// instance; the GMMenu's Events tab (GM only) flips a zone with _T<zone> (a GM: the GMMenu's PlayerPermissions, level
// >= minPermission). GW2Dialogue greys out and ignores the replies tied to a closed zone (optionLock) and redraws
// when Version() changes. Every zone starts open.
// 2026-11-09 (the user, Scarred Psyche: "add a travel button to the lunatic boatmaster that says 'Go back to time of
// old...' but it's grayed out, and in the event tab make it a toggleable event thing"): startClosedMask lists the
// zones that start closed (bit per zone); a GM opens them from the Events tab. _T4 for zone 4.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.Manual)]
    public class GW2ZoneAccess : UdonSharpBehaviour
    {
        public string[] zoneNames;          // per zone, for the buttons
        public Text[] labels;               // per zone (null where a zone has no button)
        public Text status;
        public int minPermission = 2;       // GMMenu: 1 facilitator, 2 GM
        public int startClosedMask;         // bit per zone: closed until a GM opens it
#if CASTLEMIST_GMMENU
        public Sylan.GMMenu.PlayerPermissions permissions;
#endif

        [UdonSynced] int closedMask;
        int version;
        bool received;   // the owner's state arrived: Start must not reset it

        void Start()
        {
            // Everyone starts from the default; the owner's synced state replaces it on deserialization.
            if (!received) closedMask = startClosedMask;
            Show();
        }

        public bool IsOpen(int zone) { return zone < 0 || (closedMask & (1 << zone)) == 0; }

        /// Bumped on every change, so open dialogues know to redraw.
        public int Version() { return version; }

        bool Allowed()
        {
#if CASTLEMIST_GMMENU
            return permissions == null || permissions.getPermissionLevel() >= minPermission;
#else
            VRCPlayerApi me = Networking.LocalPlayer;
            return me != null && (me.isInstanceOwner || me.isMaster);
#endif
        }

        public void _T0() { Flip(0); }
        public void _T1() { Flip(1); }
        public void _T2() { Flip(2); }
        public void _T3() { Flip(3); }
        public void _T4() { Flip(4); }
        public void _T5() { Flip(5); }

        void Flip(int zone)
        {
            if (!Allowed()) { if (status != null) status.text = "Only GMs can open or close zones."; return; }
            Networking.SetOwner(Networking.LocalPlayer, gameObject);
            closedMask ^= 1 << zone;
            RequestSerialization();
            Show();
        }

        public override void OnDeserialization() { received = true; Show(); }

        void Show()
        {
            ++version;
            if (labels == null || zoneNames == null) return;
            for (int z = 0; z < labels.Length && z < zoneNames.Length; ++z)
                if (labels[z] != null) labels[z].text = zoneNames[z] + ": " + (IsOpen(z) ? "Open" : "Closed");
        }
    }
}
#endif
