// castlemist: a map's GW2 ambient script as map-wide ambience (2026-11-03, the user: the Labyrinth's "distant wind
// and whispers and mad king's laughter and screams"). GW2 plays it through its ambience system, not from props
// (Editor/Ambience.cs picks the script and the sounds). Local to each player:
//   loops ("lp": lphallowwind) play everywhere, 2D, at their volume;
//   one-shots ("os": osmadkngmaze, osghost, oswaterphone) each fire after their initial delay, then every
//   gapMin..gapMax seconds (UNPROVEN: the handler's bytecode that schedules them is not decoded), one of their
//   files by weight, from a random direction distMin..distMax metres around the player's head (distant, 3D).
// 2026-12-22: day and night. when[s] is 0 (always), 1 (day) or 2 (night): a day loop plays at the day weight, a
// night loop at 1 - weight, so they fade over as GW2DayNight moves; a loop at weight 0 is stopped. One-shots fire
// only in their half. Dusk (3) and dawn (4) sounds are loudest at weight 0.5 and silent at full day and full night. The weight comes from dayNight (read each tick) or from _OnDayNight (GW2DayNight's
// listeners); with neither it stays 1: day.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2Ambience : UdonSharpBehaviour
    {
        public AudioSource[] sources;      // one per sound
        public AudioClip[] clips;          // every sound's files, sound by sound
        public int[] first, count;         // per sound
        public float[] weight, baseVolume; // per file
        public float[] volMin, volMax, pitchMin, pitchMax;   // per sound
        public bool[] loop;                // per sound
        public float[] delayMin, delayMax; // per sound: the first play
        public int[] when;                 // per sound: 0 always, 1 day, 2 night, 3 dusk, 4 dawn (null: always)
        public float gapMin = 8f, gapMax = 24f;
        public float distMin = 15f, distMax = 40f;
        public float volume = 1f;          // the whole ambience
        public GW2Performance settings;    // optional: its sfxVolume scales it
        public GW2DayNight dayNight;       // optional: its weight fades day and night sounds
        public float dayNightWeight = 1f;  // 1 day .. 0 night (GW2DayNight sets it before _OnDayNight)
        // 2026-11-10 (the user, Comosus Isle: "it sounds like I'm constantly underwater"): a script of underwater drones
        // (the homesteads' 2666519) plays only while the local player's head is below waterHeight
        public bool underwaterOnly;
        public float waterHeight;

        float[] next;
        float[] picked;                    // per sound: its last play's volume before the scales
        float scale = 1f;
        float appliedDay = -1f;

        void Start()
        {
            if (sources == null) return;
            next = new float[sources.Length];
            picked = new float[sources.Length];
            if (dayNight != null) dayNightWeight = dayNight.weight;
            for (int s = 0; s < sources.Length; ++s)
            {
                if (sources[s] == null || count[s] <= 0) continue;
                if (loop[s]) { if (DayFactor(s) > 0.01f) Play(s, false); }
                else next[s] = Time.time + Random.Range(delayMin[s], Mathf.Max(delayMin[s], delayMax[s])) + Random.Range(0f, gapMin);
            }
            appliedDay = dayNightWeight;
            SendCustomEventDelayedSeconds(nameof(_Tick), 0.5f);
        }

        /// GW2DayNight's listeners: dayNightWeight was set just before.
        public void _OnDayNight() { ApplyLoops(); }

        /// How loud sound s is at the current day weight: 1 for a sound of any time.
        float DayFactor(int s)
        {
            int w = when != null && s < when.Length ? when[s] : 0;
            if (w == 1) return Mathf.Clamp01(dayNightWeight);
            if (w == 2) return 1f - Mathf.Clamp01(dayNightWeight);
            if (w == 3 || w == 4) return 1f - Mathf.Abs(2f * Mathf.Clamp01(dayNightWeight) - 1f);
            return 1f;
        }

        /// Every loop at its volume now: started when its half of the day begins, stopped when it ends.
        void ApplyLoops()
        {
            if (sources == null || picked == null) return;
            appliedDay = dayNightWeight;
            for (int s = 0; s < sources.Length; ++s)
            {
                AudioSource src = sources[s];
                if (src == null || !loop[s] || count[s] <= 0) continue;
                float f = DayFactor(s);
                if (f <= 0.01f) { if (src.isPlaying) src.Stop(); continue; }
                if (!src.isPlaying) Play(s, false);
                else src.volume = picked[s] * volume * scale * f;
            }
        }

        public void _Tick()
        {
            SendCustomEventDelayedSeconds(nameof(_Tick), 0.5f);
            if (sources == null) return;
            float v = settings != null ? settings.sfxVolume : 1f;
            bool under = true;
            if (underwaterOnly)
            {
                VRCPlayerApi me = Networking.LocalPlayer;
                under = me != null && me.GetTrackingData(VRCPlayerApi.TrackingDataType.Head).position.y < waterHeight;
                if (!under) v = 0f;
            }
            if (dayNight != null) dayNightWeight = dayNight.weight;
            if (v != scale || dayNightWeight != appliedDay)
            {
                scale = v;
                ApplyLoops();
            }
            float now = Time.time;
            for (int s = 0; s < sources.Length; ++s)
            {
                if (loop[s] || sources[s] == null || count[s] <= 0 || now < next[s] || !under) continue;
                if (DayFactor(s) < 0.5f) { next[s] = now + Random.Range(gapMin, gapMax); continue; }   // the other half of the day
                float len = Play(s, true);
                next[s] = now + len + Random.Range(gapMin, gapMax);
            }
        }

        /// Sound s: one of its files by weight; a one-shot from somewhere around the player. Its length (s).
        float Play(int s, bool around)
        {
            float total = 0f;
            for (int i = first[s]; i < first[s] + count[s]; ++i) total += weight[i];
            float r = Random.Range(0f, total);
            int pick = first[s];
            for (int i = first[s]; i < first[s] + count[s]; ++i) { pick = i; r -= weight[i]; if (r <= 0f) break; }
            AudioClip c = clips[pick];
            if (c == null) return 1f;
            AudioSource src = sources[s];
            if (around)
            {
                VRCPlayerApi p = Networking.LocalPlayer;
                if (p != null)
                {
                    Vector3 head = p.GetTrackingData(VRCPlayerApi.TrackingDataType.Head).position;
                    Vector3 dir = Random.onUnitSphere;
                    dir.y = Mathf.Abs(dir.y) * 0.4f;   // around and a little above, not underfoot
                    src.transform.position = head + dir.normalized * Random.Range(distMin, distMax);
                }
            }
            picked[s] = baseVolume[pick] * Random.Range(volMin[s], volMax[s]);
            src.clip = c;
            src.volume = picked[s] * volume * scale * (loop[s] ? DayFactor(s) : 1f);
            src.pitch = Random.Range(pitchMin[s], pitchMax[s]);
            src.loop = loop[s];
            src.Play();
            return c.length;
        }
    }
}
#endif
