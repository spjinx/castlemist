// castlemist: who stands opposite Mad King Thorn at the Labyrinth's centre (2026-11-03, the user: a GM-only GMMenu
// toggle swapping Palawa Joko and Prince Edrick; "toggling Joko also toggles PalawaJokoStand"). In GW2 Joko replaced
// Edrick there in 2021. One choice shows its group (Joko: his model and his stand; Edrick: his) and hides the
// other's; GW2Banter only plays a pair whose speakers are shown. Synced: whoever picks owns it; late joiners get
// it from OnDeserialization. _S0 / _S1 select (GW2MenuLook's GM-only Options row).

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.Manual)]
    public class GW2NpcSwap : UdonSharpBehaviour
    {
        public string[] names;             // per choice, for the label
        public GameObject[] objects;       // every object of every choice
        public int[] choiceOf;             // per object: the choice it belongs to
        public Text label;                 // optional: the current choice
        [UdonSynced] public int current = 0;

        void Start() { Apply(); }

        public override void OnDeserialization() { Apply(); }

        public void Select(int c)
        {
            Networking.SetOwner(Networking.LocalPlayer, gameObject);
            current = names != null ? Mathf.Clamp(c, 0, names.Length - 1) : 0;
            RequestSerialization();
            Apply();
        }

        public void _S0() { Select(0); }
        public void _S1() { Select(1); }

        void Apply()
        {
            if (objects == null) return;
            for (int i = 0; i < objects.Length; ++i)
                if (objects[i] != null) objects[i].SetActive(choiceOf[i] == current);
            if (label != null && names != null && current < names.Length) label.text = names[current];
        }
    }
}
#endif
