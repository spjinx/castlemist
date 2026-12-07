// castlemist: the GMMenu Map tab as the Mad Realm (2026-11-09, the user: "make the map larger by having THIS be the map and
// letting people click INTO the map they want to observe so if they click the labyrinth they expand the labyrinth and
// see all the doors and waypoints"). The tab opens on the realm's overview (realm); each zone on it is a button (_Z0 ..
// _Z3) that opens that zone's own map (zoneMaps[k], with its waypoints and markers) and a back button (_Back). A zone's
// waypoints only take clicks while you are in that zone (zoneGroups[k].interactable): elsewhere the map is to look at.
// labels[k] names the zone on the overview, marked "you are here" for yours. Local.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2MapBrowser : UdonSharpBehaviour
    {
        public GW2ZoneTravel travel;
        public GameObject realm;
        public GameObject[] zoneMaps;
        public CanvasGroup[] zoneGroups;
        public GameObject back;
        public Text[] labels;
        public string[] names;

        int shownZone = -2;

        void Start() { _Back(); }

        public void _Z0() { Show(0); }
        public void _Z1() { Show(1); }
        public void _Z2() { Show(2); }
        public void _Z3() { Show(3); }
        public void _Z4() { Show(4); }
        public void _Z5() { Show(5); }

        public void _Back()
        {
            if (realm != null) realm.SetActive(true);
            if (back != null) back.SetActive(false);
            if (zoneMaps != null) foreach (GameObject m in zoneMaps) if (m != null) m.SetActive(false);
            shownZone = -1;
            Labels();
        }

        void Show(int z)
        {
            if (zoneMaps == null || z < 0 || z >= zoneMaps.Length) return;
            if (realm != null) realm.SetActive(false);
            for (int k = 0; k < zoneMaps.Length; ++k) if (zoneMaps[k] != null) zoneMaps[k].SetActive(k == z);
            bool mine = travel == null || travel.CurrentZone() == z;
            if (zoneGroups != null && z < zoneGroups.Length && zoneGroups[z] != null) zoneGroups[z].interactable = mine;
            if (back != null) back.SetActive(true);
            shownZone = z;
        }

        void Labels()
        {
            if (labels == null || names == null) return;
            int cur = travel != null ? travel.CurrentZone() : -1;
            for (int k = 0; k < labels.Length && k < names.Length; ++k)
                if (labels[k] != null) labels[k].text = names[k] + (k == cur ? "\n(you are here)" : "");
        }

        void Update()
        {
            // the "you are here" mark follows zone travel while the overview shows
            if (shownZone == -1 && travel != null && travel.CurrentZone() != lastZone) { lastZone = travel.CurrentZone(); Labels(); }
        }

        int lastZone = -99;
    }
}
#endif
