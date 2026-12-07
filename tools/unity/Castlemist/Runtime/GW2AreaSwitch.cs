// castlemist: an enclosed area's insides drawn only while the local player is in or near it (2026-11-10, the user:
// "we should have the underground cave area also be an occlusion area, it only makes sense since it won't be seen
// most times"). Editor/AreaSwitches.cs puts one per GW2 env zone with a roof (Comosus Isle's cave): a few trigger
// boxes (the zone's convex pieces grown by a margin, so the mouths count as near) on this object, and the zone's
// interior renderers and particle systems. Entering any box shows them, leaving the last hides them. Local only,
// nothing synced. The scene is saved with everything on (the occlusion and light bakes see it); Start hides it
// unless startInside.
//
// 2026-11-11 (the user: quickly entering and leaving the cave on foot "would bug out and make you phase through the
// world"): switching 663 particle-system objects and 228 renderers in one frame was a long frame each crossing, and
// a long frame lets VRChat's player capsule tunnel through the floor. Now: particle systems are shown / hidden by
// their renderers (SetActive restarted and re-simulated them), the work is spread over frames (perFrame at a time),
// and hiding waits hideDelay seconds after the last exit, so a quick in-and-out switches nothing.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2AreaSwitch : UdonSharpBehaviour
    {
        public Renderer[] renderers;     // the interior's renderers
        public GameObject[] objects;     // its particle systems (and anything else switched as a whole)
        public bool startInside = false;
        // 2026-11-10 (the cave's ~1340 sun shadow casters): an area's core switch (its triggers the zone's exact shape)
        // turns these lights off while the player is inside: the realtime suns, which the rock would otherwise have
        // to shadow; the cave keeps its baked Light Volumes and its zone look.
        public Light[] lightsOffInside;
        // 2026-11-11 (the user's cave screenshots: lavender haze, purple light): the zone's own look while inside, switched
        // at once with the lights: its haze cube and key light on, the map's haze off.
        public Light[] lightsOnInside;
        public Renderer[] renderersOffInside;
        public int perFrame = 48;        // renderers / particle systems switched per frame
        public float hideDelay = 2f;     // seconds after the last exit before the insides hide

        int inside;
        bool want = true;                // the state being applied
        bool shown = true;               // the state fully applied
        bool working;
        int cursor;
        int pendingCheck;                // hide timers in flight; only the last one acts
        ParticleSystemRenderer[][] particleRenderers;

        void Start()
        {
            int n = objects != null ? objects.Length : 0;
            particleRenderers = new ParticleSystemRenderer[n][];
            for (int i = 0; i < n; ++i)
                particleRenderers[i] = objects[i] != null ? objects[i].GetComponentsInChildren<ParticleSystemRenderer>(true) : new ParticleSystemRenderer[0];
            // the objects stay active from here on (switched by their renderers)
            for (int i = 0; i < n; ++i) if (objects[i] != null && !objects[i].activeSelf) objects[i].SetActive(true);
            Request(startInside);
        }

        public override void OnPlayerTriggerEnter(VRCPlayerApi player)
        {
            if (player == null || !player.isLocal) return;
            ++inside;
            Request(true);   // a pending hide then finds the player inside and does nothing
        }

        public override void OnPlayerTriggerExit(VRCPlayerApi player)
        {
            if (player == null || !player.isLocal) return;
            inside = Mathf.Max(0, inside - 1);
            if (inside > 0) return;
            if (hideDelay <= 0f) { Request(false); return; }
            ++pendingCheck;
            SendCustomEventDelayedSeconds(nameof(_HideIfOutside), hideDelay);
        }

        public void _HideIfOutside()
        {
            if (--pendingCheck > 0) return;   // a later exit's timer will decide
            pendingCheck = 0;
            if (inside == 0) Request(false);
        }

        // Respawn / teleport may skip an exit: a fresh enter resets the count.
        public override void OnPlayerRespawn(VRCPlayerApi player)
        {
            if (player == null || !player.isLocal) return;
            inside = 0;
            Request(startInside);
        }

        void Request(bool on)
        {
            if (lightsOffInside != null)
                foreach (Light l in lightsOffInside) if (l != null) l.enabled = !on;
            if (lightsOnInside != null)
                foreach (Light l in lightsOnInside) if (l != null) l.enabled = on;
            if (renderersOffInside != null)
                foreach (Renderer r in renderersOffInside) if (r != null) r.enabled = !on;
            if (on == want && (working || on == shown)) return;
            want = on;
            cursor = 0;
            if (!working) { working = true; _Step(); }
        }

        public void _Step()
        {
            int nr = renderers != null ? renderers.Length : 0;
            int no = particleRenderers != null ? particleRenderers.Length : 0;
            int total = nr + no, done = 0;
            while (cursor < total && done < perFrame)
            {
                if (cursor < nr) { Renderer r = renderers[cursor]; if (r != null) r.enabled = want; }
                else foreach (ParticleSystemRenderer p in particleRenderers[cursor - nr]) if (p != null) p.enabled = want;
                ++cursor; ++done;
            }
            if (cursor < total) { SendCustomEventDelayedFrames(nameof(_Step), 1); return; }
            shown = want;
            working = false;
        }
    }
}
#endif
