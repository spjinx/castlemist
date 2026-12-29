// castlemist: GW2's flickering map lights (exhaustive-importer WP10 step 5, 2026-11-20). GW2 stores an intensity curve per
// light group (lght: type, noise, gust, gustFreq, amplitude, phase, offset; type 1 with noise 0 = steady). Lowland Shore has
// 304 placed lights that flicker (torches, braziers); Syntri none. One manager per map drives them all, as Light Volumes
// point lights, so the cost is bounded. Each light's PointLightVolumeInstance is reached through its UdonBehaviour
// (SetProgramVariable("Intensity"), which fires the package's _onVarChange_Intensity): no compile-time dependency on the
// Light Volumes package, so Castlemist.Runtime still compiles without it.
//   * a tick every 1 / tickRate s; each tick updates at most perTick lights, round robin;
//   * only lights that are active (the Performance tab's Point Lights switch, layers, the streamer) and within reach of
//     the local player are touched; the others are left as they are.
// 2026-12-29: with an export that knows the lights' strength, the game's own curves (docs/research/gw2-map-lighting.md,
// "The light maths", as src/render/world_lights.cpp): strength = (curve(t) + stored) x amplitude, or for the wandering
// kind (curve -1, fires) walk(t) x amplitude + stored; the light gets its base intensity x strength / mean. A light out
// of reach goes back to its base.
// An older export (no curve array) keeps castlemist's first reading, UNPROVEN: factor = amplitude x (1 - noise x 0.5 x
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
        // The game's curves: curve index (-1: wanders), the stored intensity, the mean strength, the period (for a wandering
        // light how even it is), the shift; table: every curve at 0, 1 / 32, .. 1 (GW2LightMath.Table).
        public int[] curve;
        public float[] stored, mean, phase, offset, table;
        const int Steps = 32;

        int next;
        bool[] moved;
        float[] last, gustAt, walked, since, rate, lastRate, value;

        void Start()
        {
            int n = lights != null ? lights.Length : 0;
            plv = new UdonBehaviour[n];
            if (curve != null && curve.Length == n) Ready(n);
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
            bool real = moved != null;
            for (int k = 0; k < n && done < perTick; ++k)
            {
                int i = next;
                next = (next + 1) % n;
                UdonBehaviour l = plv[i];
                if (l == null || !l.enabled || !lights[i].activeInHierarchy) continue;
                if ((lights[i].transform.position - head).sqrMagnitude > r2)
                {
                    if (real && moved[i]) { moved[i] = false; l.SetProgramVariable("Intensity", baseIntensity[i]); ++done; }
                    continue;
                }
                if (real)
                {
                    moved[i] = true;
                    l.SetProgramVariable("Intensity", baseIntensity[i] * Strength(i, t) / Mathf.Max(mean[i], 0.001f));
                    ++done;
                    continue;
                }
                float f = Mathf.Max(freq[i] * freqScale, 0.5f);
                float n1 = Mathf.PerlinNoise(seed[i], t * f);
                float n2 = Mathf.PerlinNoise(seed[i] + 17.3f, t * f * 0.25f);
                float factor = amplitude[i] * (1f - noise[i] * 0.5f * n1) * (1f - gust[i] * 0.35f * n2);
                l.SetProgramVariable("Intensity", baseIntensity[i] * Mathf.Clamp(factor, minFactor, 1f));
                ++done;
            }
        }

        void Ready(int n)
        {
            moved = new bool[n];
            last = new float[n]; gustAt = new float[n]; walked = new float[n]; since = new float[n]; rate = new float[n]; lastRate = new float[n]; value = new float[n];
        }

        /// Light @p i's strength at @p t seconds: 0 is off, and it goes up to about 10.
        public float Strength(int i, float t)
        {
            float dt = Mathf.Clamp(t - last[i], 0f, 0.25f);
            last[i] = t;
            if (curve[i] < 0) return Mathf.Clamp(Wander(i, dt) * amplitude[i] + stored[i], 0f, 50f);
            float x = phase[i] > 0f ? Mathf.Repeat(t + offset[i], phase[i]) / phase[i] : 0f;
            int k = Mathf.Min((int)(x * Steps), Steps - 1), at = curve[i] * (Steps + 1) + k;
            float v = Mathf.Lerp(table[at], table[at + 1], x * Steps - k);
            if (noise[i] != 0f) v += Mathf.Sin(2f * x * Mathf.PI) * Mathf.Cos(x * Mathf.PI + 0.7f) * noise[i] * 0.5f;
            if (gust[i] != 0f)
            {
                float g = gustAt[i], q = g * 1.357f + 1.8f;
                float r = -((Mathf.Sin(q) * Mathf.Cos(g) + Mathf.Cos(g - 1f) * 0.73692f) * 1.357f + Mathf.Cos(q) * Mathf.Sin(g)) / 6f;
                if (r < 0f) r *= -0.5f;
                g = Mathf.Repeat(g + dt * freq[i] * Mathf.Min(r, 0.01f), 2000f * Mathf.PI);
                gustAt[i] = g;
                v += (Mathf.Cos(g * 1.357f + 1.8f) * Mathf.Cos(g) + Mathf.Sin(1f - g) + 3f) / 6f * gust[i];
            }
            return Mathf.Clamp((v + stored[i]) * amplitude[i], 0f, 50f);
        }

        float Wander(int i, float dt)
        {
            float step = dt * gust[i];
            if (!(step >= 1e-6f)) return value[i];
            float low = Mathf.Abs(value[i]) + 0.01f;
            step *= (1f - low) * Mathf.Clamp(phase[i], 0.0001f, 1f) + low;
            walked[i] += step;
            since[i] += step;
            if (rate[i] < since[i])
            {
                lastRate[i] = rate[i];
                rate[i] = Random.value + 0.2f;
                since[i] = 0f;
            }
            float s = rate[i] > 0f ? Mathf.SmoothStep(0f, 1f, since[i] / rate[i]) : 1f;
            value[i] = Mathf.Lerp(Wave(walked[i] * lastRate[i]), Wave(walked[i] * rate[i]), s);
            return value[i];
        }

        /// Up and down once per unit, eased.
        float Wave(float x) { return Mathf.SmoothStep(0f, 1f, Mathf.Abs(2f * Mathf.Repeat(x, 1f) - 1f)); }
    }
}
#endif
