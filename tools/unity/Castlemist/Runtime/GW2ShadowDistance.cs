// castlemist: a shadow distance a world can set (2026-11-11, the user: "shadows should cut off at the earliest that you
// can make them while still looking okay for nearby objects"). VRChat ignores the world's quality settings (its High
// preset shadows out to 150 m in 4 cascades: every caster drawn up to four more times), so this does it per renderer:
// Editor/ShadowDistance.cs files every shadow-casting prop renderer by Tile x Tile m tile; a tile whose rectangle is
// farther than `distance` from the local player stops casting (ShadowCastingMode.Off), a near one casts as saved.
// The work is spread over frames. Local only.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.Rendering;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2ShadowDistance : UdonSharpBehaviour
    {
        public float distance = 30f;          // metres from the player to a tile's rectangle
        public float checkInterval = 0.25f;
        public int perFrame = 200;            // renderers switched per frame
        public Vector2[] rectMin, rectMax;    // per tile: world XZ
        public int[] tileStart;               // per tile: its first renderer; tiles + 1 long
        public Renderer[] renderers;
        public int[] modes;                   // per renderer: its saved ShadowCastingMode (as int)

        bool[] casting;                       // per tile: currently casting
        int[] queue; int queueHead, queueTail;   // tiles waiting to be applied
        bool[] queued;
        int cursorTile = -1, cursorR;
        bool running;

        void Start()
        {
            int n = rectMin != null ? rectMin.Length : 0;
            casting = new bool[n];
            queued = new bool[n];
            queue = new int[n + 1];
            for (int t = 0; t < n; ++t) casting[t] = true;   // saved as casting
            SendCustomEventDelayedSeconds(nameof(_Check), 1f);
        }

        public void _Check()
        {
            VRCPlayerApi me = Networking.LocalPlayer;
            if (me != null && casting != null)
            {
                Vector3 p = me.GetPosition();
                float d2 = distance * distance;
                for (int t = 0; t < casting.Length; ++t)
                {
                    float dx = Mathf.Max(0f, Mathf.Max(rectMin[t].x - p.x, p.x - rectMax[t].x));
                    float dz = Mathf.Max(0f, Mathf.Max(rectMin[t].y - p.z, p.z - rectMax[t].y));
                    bool want = dx * dx + dz * dz <= d2;
                    if (want == casting[t] || queued[t]) continue;
                    queued[t] = true;
                    queue[queueTail] = t; queueTail = (queueTail + 1) % queue.Length;
                }
                if (!running && queueHead != queueTail) { running = true; _Step(); }
            }
            SendCustomEventDelayedSeconds(nameof(_Check), checkInterval);
        }

        public void _Step()
        {
            int done = 0;
            while (done < perFrame)
            {
                if (cursorTile < 0)
                {
                    if (queueHead == queueTail) { running = false; return; }
                    cursorTile = queue[queueHead]; queueHead = (queueHead + 1) % queue.Length;
                    cursorR = tileStart[cursorTile];
                    casting[cursorTile] = !casting[cursorTile];
                }
                int end = tileStart[cursorTile + 1];
                bool on = casting[cursorTile];
                while (cursorR < end && done < perFrame)
                {
                    Renderer r = renderers[cursorR];
                    if (r != null) r.shadowCastingMode = on ? (ShadowCastingMode)modes[cursorR] : ShadowCastingMode.Off;
                    ++cursorR; ++done;
                }
                if (cursorR >= end) { queued[cursorTile] = false; cursorTile = -1; }
            }
            SendCustomEventDelayedFrames(nameof(_Step), 1);
        }
    }
}
#endif
