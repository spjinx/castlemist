// castlemist: lightning that strikes instead of standing (2026-11-09, the user: the Clock Tower's lightning meshes
// 506715 "aren't really looking like lightning strikes"). The model has no clip; GW2 flashes it. Its renderers are off,
// then a strike: two or three quick flashes, then dark again for waitMin..waitMax seconds. Each copy keeps its own
// rhythm (a random start). Local; nothing synced.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2Flicker : UdonSharpBehaviour
    {
        public Renderer[] renderers;
        public float waitMin = 1.5f, waitMax = 5f;
        public float flashOn = 0.07f, flashOff = 0.05f;
        public AudioSource sound;           // optional crackle, per strike

        int left;                           // flashes left in this strike (on + off steps)
        float next;

        void OnEnable()
        {
            Show(false);
            left = 0;
            next = Time.time + Random.Range(0f, waitMax);
        }

        void Update()
        {
            if (Time.time < next) return;
            if (left <= 0)
            {
                left = 2 * Random.Range(2, 4);
                if (sound != null) sound.Play();
            }
            --left;
            bool on = left % 2 == 1;
            Show(on);
            next = Time.time + (left <= 0 ? Random.Range(waitMin, waitMax) : (on ? flashOn : flashOff));
        }

        void Show(bool on)
        {
            if (renderers == null) return;
            foreach (Renderer r in renderers) if (r != null) r.enabled = on;
        }
    }
}
#endif
