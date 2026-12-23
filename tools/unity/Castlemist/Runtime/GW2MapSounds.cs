// castlemist: a map's prop and weather sounds (2026-12-22). Editor/MapSounds.cs puts an AudioSource at each
// prop that has a sound; this one object per map plays them:
//   * a loop farther from the local player than its range is stopped, and started in range at a random place in its
//     clip (a slice of the list every tick, so a thousand lamps cost a few checks; the whole list once a second);
//   * a repeating sound (one with a stored repeat time, like a creaking sail) plays one of its files, waits
//     repeatMin..repeatMax seconds after it ends, and plays again, while the player is in range.
// Weather sounds are in the same lists with an endless range; a switched-off weather is left alone.
// Local only. In VRChat a U# behaviour, scaled by settings.sfxVolume (the menu's Sound Effects slider); in a plain
// Unity project a MonoBehaviour with the same fields and the AudioListener as the player's head.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2MapSounds : UdonSharpBehaviour
    {
        public AudioSource[] loops;
        public float[] loopReach;          // per loop: its range + a margin, metres
        public AudioSource[] repeaters;    // one per repeating sound
        public float[] repeatReach;
        public AudioClip[] clips;          // every repeater's files, repeater by repeater
        public int[] first, count;         // per repeater
        public float[] repeatMin, repeatMax;   // per repeater: seconds between plays
        public int perTick = 48;           // sources looked at each tick, at least; a quarter of the list when that is more
        public float interval = 0.25f;
        public GW2Performance settings;    // optional

        float[] loopVolume, repeatVolume;  // as imported
        float[] next;
        int cursor, repCursor;
        float scale = 1f;

        void Start()
        {
            int n = loops != null ? loops.Length : 0, r = repeaters != null ? repeaters.Length : 0;
            loopVolume = new float[n];
            for (int i = 0; i < n; ++i) loopVolume[i] = loops[i] != null ? loops[i].volume : 0f;
            repeatVolume = new float[r];
            next = new float[r];
            for (int i = 0; i < r; ++i)
            {
                repeatVolume[i] = repeaters[i] != null ? repeaters[i].volume : 0f;
                next[i] = Time.time + Random.Range(0f, Mathf.Max(repeatMax[i], 0.1f));
            }
            SendCustomEventDelayedSeconds(nameof(_Tick), Random.Range(0.05f, interval));
        }

        public void _Tick()
        {
            SendCustomEventDelayedSeconds(nameof(_Tick), interval);
            VRCPlayerApi me = Networking.LocalPlayer;
            if (me == null) return;
            Vector3 head = me.GetTrackingData(VRCPlayerApi.TrackingDataType.Head).position;
            float v = settings != null ? settings.sfxVolume : 1f;
            bool rescale = v != scale;
            scale = v;
            int n = loops != null ? loops.Length : 0;
            int steps = rescale ? n : Mathf.Min(Mathf.Max(perTick, n / 4), n);
            for (int k = 0; k < steps; ++k)
            {
                cursor = (cursor + 1) % n;
                AudioSource s = loops[cursor];
                if (s == null || !s.gameObject.activeInHierarchy) continue;
                bool near = (s.transform.position - head).sqrMagnitude < loopReach[cursor] * loopReach[cursor];
                s.volume = loopVolume[cursor] * scale;
                if (!near) { if (s.isPlaying) s.Stop(); }
                else if (!s.isPlaying && s.clip != null) { s.Play(); s.time = Random.Range(0f, s.clip.length * 0.99f); }
            }
            int r = repeaters != null ? repeaters.Length : 0;
            float now = Time.time;
            steps = Mathf.Min(Mathf.Max(perTick, r / 4), r);
            for (int k = 0; k < steps; ++k)
            {
                repCursor = (repCursor + 1) % r;
                int i = repCursor;
                AudioSource s = repeaters[i];
                if (s == null || count[i] <= 0 || now < next[i] || s.isPlaying || !s.gameObject.activeInHierarchy) continue;
                if ((s.transform.position - head).sqrMagnitude > repeatReach[i] * repeatReach[i]) continue;
                AudioClip c = clips[first[i] + Random.Range(0, count[i])];
                if (c == null) continue;
                s.clip = c;
                s.volume = repeatVolume[i] * scale;
                s.Play();
                next[i] = now + c.length + Random.Range(repeatMin[i], Mathf.Max(repeatMin[i], repeatMax[i]));
            }
        }
    }
}
#else
using UnityEngine;

namespace Castlemist
{
    public class GW2MapSounds : MonoBehaviour
    {
        public AudioSource[] loops;
        public float[] loopReach;
        public AudioSource[] repeaters;
        public float[] repeatReach;
        public AudioClip[] clips;
        public int[] first, count;
        public float[] repeatMin, repeatMax;
        public int perTick = 48;
        public float interval = 0.25f;

        AudioListener listener;
        float[] next;
        float tick;
        int cursor, repCursor;

        void Start()
        {
            next = new float[repeaters != null ? repeaters.Length : 0];
            for (int i = 0; i < next.Length; ++i) next[i] = Time.time + Random.Range(0f, Mathf.Max(repeatMax[i], 0.1f));
        }

        void Update()
        {
            if (Time.time < tick) return;
            tick = Time.time + interval;
            if (listener == null || !listener.isActiveAndEnabled) listener = FindObjectOfType<AudioListener>();
            if (listener == null) return;
            Vector3 head = listener.transform.position;
            int n = loops != null ? loops.Length : 0;
            for (int k = Mathf.Min(Mathf.Max(perTick, n / 4), n); k > 0; --k)
            {
                cursor = (cursor + 1) % n;
                AudioSource s = loops[cursor];
                if (s == null || !s.gameObject.activeInHierarchy) continue;
                bool near = (s.transform.position - head).sqrMagnitude < loopReach[cursor] * loopReach[cursor];
                if (!near) { if (s.isPlaying) s.Stop(); }
                else if (!s.isPlaying && s.clip != null) { s.Play(); s.time = Random.Range(0f, s.clip.length * 0.99f); }
            }
            int r = next.Length;
            for (int k = Mathf.Min(Mathf.Max(perTick, r / 4), r); k > 0; --k)
            {
                int i = repCursor = (repCursor + 1) % r;
                AudioSource s = repeaters[i];
                if (s == null || count[i] <= 0 || Time.time < next[i] || s.isPlaying || !s.gameObject.activeInHierarchy) continue;
                if ((s.transform.position - head).sqrMagnitude > repeatReach[i] * repeatReach[i]) continue;
                AudioClip c = clips[first[i] + Random.Range(0, count[i])];
                if (c == null) continue;
                s.clip = c;
                s.Play();
                next[i] = Time.time + c.length + Random.Range(repeatMin[i], Mathf.Max(repeatMin[i], repeatMax[i]));
            }
        }
    }
}
#endif
