// castlemist: a map's GW2 ambient script as map-wide ambience (2026-11-03, the user: the Labyrinth's "distant wind
// and whispers and mad king's laughter and screams"). GW2 plays it through its ambience system, not from props
// (Editor/Ambience.cs: the Mad King's Labyrinth's is AMSP 888745, handler "hmadkingmaze"). Local to each player:
//   loops ("lp": lphallowwind) play everywhere, 2D, at their volume;
//   one-shots ("os": osmadkngmaze, osghost, oswaterphone) each fire after their initial delay, then every
//   gapMin..gapMax seconds (UNPROVEN: the handler's bytecode that schedules them is not decoded), one of their
//   files by weight, from a random direction distMin..distMax metres around the player's head (distant, 3D).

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
        public float gapMin = 8f, gapMax = 24f;
        public float distMin = 15f, distMax = 40f;
        public float volume = 1f;          // the whole ambience
        public GW2Performance settings;    // optional: its sfxVolume scales it
        // 2026-11-10 (the user, Comosus Isle: "it sounds like I'm constantly underwater"): a script of underwater drones
        // (the homesteads' 2666519) plays only while the local player's head is below waterHeight
        public bool underwaterOnly;
        public float waterHeight;

        float[] next;
        float scale = 1f;

        void Start()
        {
            if (sources == null) return;
            next = new float[sources.Length];
            for (int s = 0; s < sources.Length; ++s)
            {
                if (sources[s] == null || count[s] <= 0) continue;
                if (loop[s]) Play(s, false);
                else next[s] = Time.time + Random.Range(delayMin[s], Mathf.Max(delayMin[s], delayMax[s])) + Random.Range(0f, gapMin);
            }
            SendCustomEventDelayedSeconds(nameof(_Tick), 0.5f);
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
            if (v != scale)
            {
                scale = v;
                for (int s = 0; s < sources.Length; ++s) if (sources[s] != null && loop[s]) sources[s].volume = Volume(s, first[s]);
            }
            float now = Time.time;
            for (int s = 0; s < sources.Length; ++s)
            {
                if (loop[s] || sources[s] == null || count[s] <= 0 || now < next[s] || !under) continue;
                float len = Play(s, true);
                next[s] = now + len + Random.Range(gapMin, gapMax);
            }
        }

        float Volume(int s, int file) { return baseVolume[file] * Random.Range(volMin[s], volMax[s]) * volume * scale; }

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
            src.clip = c;
            src.volume = Volume(s, pick);
            src.pitch = Random.Range(pitchMin[s], pitchMax[s]);
            src.loop = loop[s];
            src.Play();
            return c.length;
        }
    }
}
#endif
