#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using VRC.SDKBase;

namespace Castlemist
{
    // Only bind small, static decorative effects after reviewing them. Water, fog, interactables,
    // moving effects and particle systems stay under their existing controllers.
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2EffectBudget : UdonSharpBehaviour
    {
        public Renderer[] targets;
        public bool[] builtAuthoredOff, builtCulled;
        public float distance = 120f;
        public float hysteresis = 15f;
        public float checkInterval = 0.5f;
        public int maxChecksPerFrame = 32;
        bool[] authoredOff, culled;
        int cursor;
        float nextScan;
        bool ready;

        void Start()
        {
            if (targets == null) return;
            authoredOff = new bool[targets.Length];
            culled = new bool[targets.Length];
            bool built = builtAuthoredOff != null && builtCulled != null && builtAuthoredOff.Length == targets.Length && builtCulled.Length == targets.Length;
            for (int i = 0; i < targets.Length; ++i)
            {
                authoredOff[i] = built ? builtAuthoredOff[i] : targets[i] != null && targets[i].forceRenderingOff;
                culled[i] = built && builtCulled[i];
            }
            ready = true;
        }
        void OnEnable() { cursor = 0; nextScan = 0f; }
        public void SetDistance(float metres)
        {
            float value = Mathf.Max(0f, metres);
            if (distance == value) return;
            distance = value; cursor = 0; nextScan = 0f;
        }
        void Update()
        {
            if (!ready || Time.time < nextScan) return;
            VRCPlayerApi player = Networking.LocalPlayer;
            if (player == null) return;
            Vector3 position = player.GetTrackingData(VRCPlayerApi.TrackingDataType.Head).position;
            int end = Mathf.Min(targets.Length, cursor + Mathf.Max(1, maxChecksPerFrame));
            for (; cursor < end; ++cursor)
            {
                Renderer target = targets[cursor];
                if (target == null || authoredOff[cursor]) continue;
                Bounds bounds = target.bounds;
                Vector3 min = bounds.min, max = bounds.max;
                float dx = Mathf.Max(0f, Mathf.Max(min.x - position.x, position.x - max.x));
                float dy = Mathf.Max(0f, Mathf.Max(min.y - position.y, position.y - max.y));
                float dz = Mathf.Max(0f, Mathf.Max(min.z - position.z, position.z - max.z));
                float edge = Mathf.Max(0f, distance + (culled[cursor] ? -hysteresis : hysteresis));
                bool hide = dx * dx + dy * dy + dz * dz > edge * edge;
                if (hide == culled[cursor]) continue;
                // forceRenderingOff leaves enabled, LOD state and the menu's own switches alone.
                target.forceRenderingOff = hide;
                culled[cursor] = hide;
            }
            if (cursor >= targets.Length) { cursor = 0; nextScan = Time.time + Mathf.Max(0.1f, checkInterval); }
        }
        void OnDisable()
        {
            if (!ready) return;
            for (int i = 0; i < targets.Length; ++i)
                if (targets[i] != null && culled[i]) { targets[i].forceRenderingOff = authoredOff[i]; culled[i] = false; }
        }
    }
}
#endif
