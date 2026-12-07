// castlemist: the GMMenu's "Events" tab, for GMs only (2026-11-09, the user: "an events tab in the gm menu for only gms
// that toggle stuff like lunatic inquisition and reaper's rumble and a dark hunt thing with the mochie fx fog on all
// players that make a dark shadow/void around the players that obstructs their vision and changes the lighting in a
// specific area"; "lunatic inquisition makes the map pretty dark and obscure, dark fog"). Each event is a root object
// (eventRoots[k], e.g. a Mochie Screen FX fog and colour filter) switched on for everyone in the instance (synced); its
// button (_E<k>) only works for a GM (the GMMenu's PlayerPermissions, level >= minPermission). labels[k] shows each
// event's state; the tab itself is shown to GMs only (its ToggleByPermission).
// 2026-11-09: the event roots are empty placeholders for now (the user: "just have the buttons there for now until i
// figure out what i want to do"). If an event later uses Mochie fog, it needs the camera depth texture kept on.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.Manual)]
    public class GW2GMEvents : UdonSharpBehaviour
    {
        public string[] eventNames;
        public GameObject[] eventRoots;
        public Text[] labels;
        public Text status;
        public int minPermission = 2;      // GMMenu: 1 facilitator, 2 GM
#if CASTLEMIST_GMMENU
        public Sylan.GMMenu.PlayerPermissions permissions;
#endif

        [UdonSynced] int mask;

        void Start() { Apply(); }

        bool Allowed()
        {
#if CASTLEMIST_GMMENU
            return permissions == null || permissions.getPermissionLevel() >= minPermission;
#else
            VRCPlayerApi me = Networking.LocalPlayer;
            return me != null && (me.isInstanceOwner || me.isMaster);
#endif
        }

        public void _E0() { Flip(0); }
        public void _E1() { Flip(1); }
        public void _E2() { Flip(2); }
        public void _E3() { Flip(3); }
        public void _E4() { Flip(4); }
        public void _E5() { Flip(5); }
        public void _E6() { Flip(6); }
        public void _E7() { Flip(7); }

        /// Everything off (the tab's last button).
        public void _AllOff()
        {
            if (!Allowed()) { Deny(); return; }
            Networking.SetOwner(Networking.LocalPlayer, gameObject);
            mask = 0;
            RequestSerialization();
            Apply();
        }

        void Flip(int k)
        {
            if (!Allowed()) { Deny(); return; }
            Networking.SetOwner(Networking.LocalPlayer, gameObject);
            mask ^= 1 << k;
            RequestSerialization();
            Apply();
        }

        void Deny() { if (status != null) status.text = "Only GMs can run events."; }

        public override void OnDeserialization() { Apply(); }

        void Apply()
        {
            if (eventRoots != null)
                for (int k = 0; k < eventRoots.Length; ++k)
                    if (eventRoots[k] != null) eventRoots[k].SetActive((mask & (1 << k)) != 0);
            if (labels != null && eventNames != null)
                for (int k = 0; k < labels.Length && k < eventNames.Length; ++k)
                    if (labels[k] != null) labels[k].text = eventNames[k] + ": " + ((mask & (1 << k)) != 0 ? "On" : "Off");
            if (status != null) status.text = mask == 0 ? "No event running." : "Events run for everyone in the instance.";
        }
    }
}
#endif
