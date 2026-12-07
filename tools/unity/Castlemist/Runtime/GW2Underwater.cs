// castlemist: the underwater look while the local player's head is below the water plane (2026-11-11, the user:
// "under the water ... it's blue so you can see the leviathans under it"). Editor/Underwater.cs makes a second GW2
// Haze cube ("GW2 Underwater Haze", off) whose material fogs everything, the sky included, toward the water's deep
// colour over tens of metres; this switches it (and any extra objects) on below waterHeight. Local only.
// WP09 (2026-11-20): the ONE "head underwater" source. Below the sea plane (useWaterHeight) or inside any of the map's
// water volumes (manifest water.data.volumes: raised lakes and rivers), as prisms: an outline in world XZ (vol* arrays,
// volStart / volCount into volX / volZ) between volBottom and volTop. isUnder and volume (-1 = the sea) are public for
// audio and anything else to read.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2Underwater : UdonSharpBehaviour
    {
        public bool useWaterHeight = true;
        public float waterHeight;
        public GameObject[] onUnderwater;   // the underwater haze (and anything else shown only below the surface)
        public float checkInterval = 0.1f;

        public float[] volX, volZ;          // every volume's outline, world XZ, concatenated
        public int[] volStart, volCount;
        public float[] volTop, volBottom, volMinX, volMaxX, volMinZ, volMaxZ;

        [HideInInspector] public bool isUnder;
        [HideInInspector] public int volume = -1;

        void Start()
        {
            Set(false);
            SendCustomEventDelayedSeconds(nameof(_Check), checkInterval);
        }

        public void _Check()
        {
            VRCPlayerApi me = Networking.LocalPlayer;
            int v = -2;
            if (me != null)
            {
                Vector3 p = me.GetTrackingData(VRCPlayerApi.TrackingDataType.Head).position;
                if (useWaterHeight && p.y < waterHeight) v = -1;
                else v = Inside(p);
            }
            bool u = v > -2;
            volume = u ? v : -1;
            if (u != isUnder) Set(u);
            SendCustomEventDelayedSeconds(nameof(_Check), checkInterval);
        }

        int Inside(Vector3 p)
        {
            if (volStart == null) return -2;
            for (int k = 0; k < volStart.Length; ++k)
            {
                if (p.y > volTop[k] || p.y < volBottom[k] || p.x < volMinX[k] || p.x > volMaxX[k] || p.z < volMinZ[k] || p.z > volMaxZ[k]) continue;
                int s = volStart[k], n = volCount[k];
                bool inside = false;
                for (int i = 0, j = n - 1; i < n; j = i++)
                {
                    float xi = volX[s + i], zi = volZ[s + i], xj = volX[s + j], zj = volZ[s + j];
                    if ((zi > p.z) != (zj > p.z) && p.x < (xj - xi) * (p.z - zi) / (zj - zi) + xi) inside = !inside;
                }
                if (inside) return k;
            }
            return -2;
        }

        void Set(bool u)
        {
            isUnder = u;
            if (onUnderwater != null) foreach (GameObject o in onUnderwater) if (o != null) o.SetActive(u);
        }
    }
}
#endif
