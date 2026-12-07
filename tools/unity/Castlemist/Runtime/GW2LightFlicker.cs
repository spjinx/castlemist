// castlemist: GW2's flickering map lights (exhaustive-importer WP10 step 5, 2026-11-20). GW2 stores an intensity curve per
// light group (lght: type, noise, gust, gustFreq, amplitude, phase, offset; type 1 with noise 0 = steady). Lowland Shore has
// 304 placed lights that flicker (torches, braziers); Syntri none. One manager per map drives them all, as Light Volumes
// point lights, so the cost is bounded. Each light's PointLightVolumeInstance is reached through its UdonBehaviour
// (SetProgramVariable("Intensity"), which fires the package's _onVarChange_Intensity): no compile-time dependency on the
// Light Volumes package, so Castlemist.Runtime still compiles without it.
//   * a tick every 1 / tickRate s; each tick updates at most perTick lights, round robin;
//   * only lights that are active (the Performance tab's Point Lights switch, layers, the streamer) and within reach of
//     the local player are touched; the others are left as they are.
// The curve mapping is castlemist's reading, UNPROVEN (judge against footage): factor = amplitude x (1 - noise x 0.5 x
// n1) x (1 - gust x 0.35 x n2), n1 smooth noise at gustFreq x freqScale Hz, n2 the same at a quarter of it, per-light
// phase from the position; clamped to [minFactor, 1].
// Local only; nothing synced.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using VRC.SDKBase;
using VRC.Udon;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2LightFlicker : UdonSharpBehaviour
    {
        public GameObject[] lights;        // each a light with its PointLightVolumeInstance
        UdonBehaviour[] plv;
        public float[] baseIntensity, noise, gust, freq, amplitude, seed;
        public float tickRate = 30f;
        public int perTick = 24;
        public float reach = 80f;          // metres from the player's head
        public float freqScale = 0.5f;     // gustFreq -> Hz (UNPROVEN)
        public float minFactor = 0.15f;

        int next;

        void Start()
        {
            int n = lights != null ? lights.Length : 0;
            plv = new UdonBehaviour[n];
            for (int i = 0; i < n; ++i) if (lights[i] != null) plv[i] = (UdonBehaviour)lights[i].GetComponent(typeof(UdonBehaviour));
            SendCustomEventDelayedSeconds(nameof(_Tick), Random.Range(0f, 1f / Mathf.Max(tickRate, 1f)));
        }

        public void _Tick()
        {
            SendCustomEventDelayedSeconds(nameof(_Tick), 1f / Mathf.Max(tickRate, 1f));
            if (lights == null || lights.Length == 0) return;
            VRCPlayerApi me = Networking.LocalPlayer;
            if (me == null) return;
            Vector3 head = me.GetTrackingData(VRCPlayerApi.TrackingDataType.Head).position;
            float r2 = reach * reach, t = Time.time;
            int n = lights.Length, done = 0;
            for (int k = 0; k < n && done < perTick; ++k)
            {
                int i = next;
                next = (next + 1) % n;
                UdonBehaviour l = plv[i];
                if (l == null || !l.enabled || !lights[i].activeInHierarchy) continue;
                if ((lights[i].transform.position - head).sqrMagnitude > r2) continue;
                float f = Mathf.Max(freq[i] * freqScale, 0.5f);
                float n1 = Mathf.PerlinNoise(seed[i], t * f);
                float n2 = Mathf.PerlinNoise(seed[i] + 17.3f, t * f * 0.25f);
                float factor = amplitude[i] * (1f - noise[i] * 0.5f * n1) * (1f - gust[i] * 0.35f * n2);
                l.SetProgramVariable("Intensity", baseIntensity[i] * Mathf.Clamp(factor, minFactor, 1f));
                ++done;
            }
        }
    }
}
#endif
