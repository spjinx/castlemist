// Distance rings with bounded scans and component work. Keep the proxy until real geometry is ready.
#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2CellSwitcher : UdonSharpBehaviour
    {
        public GameObject[] proxies;
        public Vector2[] rectMin, rectMax;
        public int[] cellStart;
        public Renderer[] renderers;
        public int[] animStart;
        public Animator[] animators;
        public int[] detailRootStart;
        public GameObject[] detailRoots;
        public int[] detailRootCosts;
        public bool[] builtDetailRootActive;
        public int[] particleStart;
        public GameObject[] particles;
        public float nearDistance = 150f;
        public float farDistance = 0f; // zero: no outer cutoff
        public float margin = 10f;
        public int maxFlips = 24; // completed cells per worker frame, also bounded by component work
        public float checkInterval = 0.5f;
        public bool proxiesOn = true;
        public bool particlesOn = true;
        public int maxChangesPerFrame = 128;
        public int scanCellsPerFrame = 96;
        // 2026-11-25 (audit simulation.md 1a): the timer only rescans after the head has moved rescanMove metres (XZ);
        // the setters always force one. phase delays the first timer tick so two switchers do not scan on the same frames.
        public float phase;
        public float rescanMove = 2f;
        // 2026-11-25 (audit R10): SetNear never goes below minNear, so a switcher whose stand-ins are coarse (the big set,
        // atlases ~7x under-sampled at 80 m) keeps its own switch distance while the view slider moves the others. 0 = off.
        public float minNear;
        // Filled on Unity's build-scene copy. Preserve the authoring states while starting with
        // spawn-local visibility, so joining does not first draw every detailed prop in the world.
        public int[] builtCellStates;
        public bool[] builtRendererEnabled, builtAnimatorEnabled, builtParticleActive;
        public bool builtParticlesOn = true;

        // 0 real, 1 proxy, 2 hidden. Six FIFO buckets: four bands of nearby detail,
        // proxies becoming visible, then distant cells being removed.
        int[] states, next, heads, tails;
        bool[] particleApplied, rendererRestore, animatorRestore, particleRestore, detailRootRestore;
        bool ready, refreshRequested, workerScheduled, scanning;
        int scanCursor;
        float nextRefreshTime;
        Vector3 scanPosition;
        bool policyDirty = true;   // a setter ran: the next tick rescans even if the player stood still
        int activeCell = -1, targetState;
        bool targetParticles;
        int rendererCursor, animatorCursor, particleCursor, detailRootCursor;

        void Start()
        {
            int n = proxies != null ? proxies.Length : 0;
            if (n == 0 || rectMin == null || rectMax == null || cellStart == null || renderers == null ||
                rectMin.Length != n || rectMax.Length != n || cellStart.Length != n + 1) return;
            if (animStart != null && (animators == null || animStart.Length != n + 1)) return;
            if (particleStart != null && (particles == null || particleStart.Length != n + 1)) return;
            if (detailRootStart != null && (detailRoots == null || detailRootStart.Length != n + 1 || detailRootStart[n] != detailRoots.Length)) return;
            bool built = builtCellStates != null && builtCellStates.Length == n &&
                builtRendererEnabled != null && builtRendererEnabled.Length == renderers.Length &&
                builtAnimatorEnabled != null && builtAnimatorEnabled.Length == (animators != null ? animators.Length : 0) &&
                builtParticleActive != null && builtParticleActive.Length == (particles != null ? particles.Length : 0) &&
                (detailRoots == null || builtDetailRootActive != null && builtDetailRootActive.Length == detailRoots.Length);
            if (built)
                for (int c = 0; c < n; ++c) if (builtCellStates[c] < 0 || builtCellStates[c] > 2) built = false;
            states = new int[n]; next = new int[n];
            heads = new int[6]; tails = new int[6];
            particleApplied = new bool[n];
            for (int c = 0; c < n; ++c)
            {
                if (built) states[c] = builtCellStates[c];
                particleApplied[c] = built ? states[c] == 0 && builtParticlesOn : true;
            }
            rendererRestore = new bool[renderers.Length];
            animatorRestore = new bool[animators != null ? animators.Length : 0];
            particleRestore = new bool[particles != null ? particles.Length : 0];
            detailRootRestore = new bool[detailRoots != null ? detailRoots.Length : 0];
            for (int i = 0; i < detailRootRestore.Length; i++) detailRootRestore[i] = built ? builtDetailRootActive[i] : detailRoots[i] != null && detailRoots[i].activeSelf;
            if (built)
            {
                for (int i = 0; i < rendererRestore.Length; ++i) rendererRestore[i] = builtRendererEnabled[i];
                for (int i = 0; i < animatorRestore.Length; ++i) animatorRestore[i] = builtAnimatorEnabled[i];
                for (int i = 0; i < particleRestore.Length; ++i) particleRestore[i] = builtParticleActive[i];
            }
            for (int b = 0; b < 6; ++b) { heads[b] = -1; tails[b] = -1; }
            ready = true;
            RequestRefresh();
            SendCustomEventDelayedSeconds(nameof(_Check), Mathf.Max(0.1f, checkInterval) + Mathf.Max(0f, phase));
        }

        public void _Check()
        {
            if (!ready) return;
            SendCustomEventDelayedSeconds(nameof(_Check), Mathf.Max(0.1f, checkInterval));
            // Let an in-progress sliced scan finish even when low FPS makes it outlast the timer.
            if (scanning || Time.time < nextRefreshTime) return;
            if (!policyDirty)
            {
                VRCPlayerApi me = Networking.LocalPlayer;
                if (me == null) return;
                Vector3 p = me.GetTrackingData(VRCPlayerApi.TrackingDataType.Head).position;
                float dx = p.x - scanPosition.x, dz = p.z - scanPosition.z;
                if (dx * dx + dz * dz < rescanMove * rescanMove) return;
            }
            RequestRefresh();
        }
        public void ToggleProxies() { proxiesOn = !proxiesOn; policyDirty = true; RequestRefresh(); }
        public void SetTransitionBudget(int work) { maxChangesPerFrame = Mathf.Max(1, work); }
        public void SetNear(float metres) { nearDistance = Mathf.Max(minNear, Mathf.Max(0f, metres)); policyDirty = true; RequestRefresh(); }
        public void SetFar(float metres) { farDistance = Mathf.Max(0f, metres); policyDirty = true; RequestRefresh(); }
        public void SetParticles(bool value) { particlesOn = value; policyDirty = true; RequestRefresh(); }

        void RequestRefresh() { refreshRequested = true; ScheduleWorker(); }
        void ScheduleWorker()
        {
            if (!ready || workerScheduled) return;
            workerScheduled = true;
            SendCustomEventDelayedFrames(nameof(_ProcessTransitions), 1);
        }
        float DistanceSquared(int c, Vector3 p)
        {
            float dx = Mathf.Max(0f, Mathf.Max(rectMin[c].x - p.x, p.x - rectMax[c].x));
            float dz = Mathf.Max(0f, Mathf.Max(rectMin[c].y - p.z, p.z - rectMax[c].y));
            return dx * dx + dz * dz;
        }
        int WantedState(int c, float d2)
        {
            if (!proxiesOn) return 0;
            // The user's outer visibility limit wins even when a quality floor holds nearDistance higher.
            float farEdge = farDistance + (states[c] == 2 ? -margin : margin);
            if (farDistance > 0f && (farEdge < 0f || d2 > farEdge * farEdge)) return 2;
            float nearEdge = nearDistance + (states[c] == 0 ? margin : -margin);
            if (nearEdge > 0f && d2 < nearEdge * nearEdge) return 0;
            return 1;
        }
        void BeginScan(Vector3 p)
        {
            for (int b = 0; b < 6; ++b) { heads[b] = -1; tails[b] = -1; }
            scanPosition = p; scanCursor = 0; scanning = true; refreshRequested = false; policyDirty = false;
        }

        public void _ProcessTransitions()
        {
            workerScheduled = false;
            if (!ready) return;
            VRCPlayerApi me = Networking.LocalPlayer;
            if (me == null) return; // periodic check retries after the local player exists
            Vector3 p = me.GetTrackingData(VRCPlayerApi.TrackingDataType.Head).position;
            // Finish an in-flight cell before replacing its queue: some components may already
            // have changed. Refresh queued work for movement/sliders without abandoning that handover.
            if (activeCell < 0 && !scanning && refreshRequested) BeginScan(p);
            if (scanning)
            {
                int end = Mathf.Min(states.Length, scanCursor + Mathf.Max(1, scanCellsPerFrame));
                for (; scanCursor < end; ++scanCursor)
                {
                    int c = scanCursor;
                    float d2 = DistanceSquared(c, scanPosition);
                    int want = WantedState(c, d2);
                    bool fx = want == 0 && particlesOn;
                    if (want == states[c] && fx == particleApplied[c]) continue;
                    int bucket = want == 0 ? 3 : (want == 1 ? 4 : 5);
                    if (want == 0)
                    {
                        float band = Mathf.Max(1f, nearDistance) * 0.25f;
                        if (d2 < band * band) bucket = 0;
                        else if (d2 < 4f * band * band) bucket = 1;
                        else if (d2 < 9f * band * band) bucket = 2;
                    }
                    next[c] = -1;
                    if (tails[bucket] >= 0) next[tails[bucket]] = c;
                    else heads[bucket] = c;
                    tails[bucket] = c;
                }
                if (scanCursor < states.Length) { ScheduleWorker(); return; }
                scanning = false;
                nextRefreshTime = Time.time + Mathf.Max(0.1f, checkInterval);
                // Policy is checked again when each cell starts; the next timer scan catches cells
                // which became eligible mid-scan. Never starve transitions by repeatedly rescanning.
                refreshRequested = false;
            }

            int remaining = Mathf.Max(1, maxChangesPerFrame);
            int completed = 0;
            while (remaining > 0 && completed < Mathf.Max(1, maxFlips))
            {
                if (activeCell < 0)
                {
                    if (refreshRequested) { ScheduleWorker(); return; }
                    int c = -1;
                    for (int b = 0; b < 6; ++b)
                        if (heads[b] >= 0) { c = heads[b]; heads[b] = next[c]; if (heads[b] < 0) tails[b] = -1; break; }
                    if (c < 0) return;
                    --remaining; // null/obsolete entries also consume bounded work
                    int want = WantedState(c, DistanceSquared(c, p));
                    bool fx = want == 0 && particlesOn;
                    if (want == states[c] && fx == particleApplied[c]) { ++completed; continue; }
                    activeCell = c; targetState = want; targetParticles = fx;
                    bool realChanged = (want == 0) != (states[c] == 0);
                    detailRootCursor = realChanged && detailRootStart != null ? detailRootStart[c] : (detailRootStart != null ? detailRootStart[c + 1] : 0);
                    rendererCursor = realChanged ? cellStart[c] : cellStart[c + 1];
                    animatorCursor = realChanged && animStart != null ? animStart[c] : (animStart != null ? animStart[c + 1] : 0);
                    particleCursor = particleStart != null && fx != particleApplied[c] ? particleStart[c] : (particleStart != null ? particleStart[c + 1] : 0);
                    // Cover demotion before removing real geometry; cover promotion until it is ready.
                    if (proxies[c] != null && want == 1) proxies[c].SetActive(true);
                    if (proxies[c] != null && want == 2) proxies[c].SetActive(false);
                }
                int cell = activeCell;
                bool on = targetState == 0;
                // Activate pure visual roots before bringing detailed renderers back.
                while (on && remaining > 0 && detailRootStart != null && detailRootCursor < detailRootStart[cell + 1])
                {
                    int k = detailRootCursor;
                    int cost = detailRootCosts != null && k < detailRootCosts.Length ? Mathf.Max(1, detailRootCosts[k]) : 1;
                    if (cost > remaining && remaining < Mathf.Max(1, maxChangesPerFrame)) break;
                    ++detailRootCursor; remaining = Mathf.Max(0, remaining - cost);
                    GameObject root = detailRoots[k]; if (root != null) root.SetActive(detailRootRestore[k]);
                }
                if (on && detailRootStart != null && detailRootCursor < detailRootStart[cell + 1]) break;
                while (remaining > 0 && rendererCursor < cellStart[cell + 1])
                {
                    int k = rendererCursor++; --remaining;
                    Renderer r = renderers[k]; if (r == null) continue;
                    if (!on) { rendererRestore[k] = r.enabled; r.enabled = false; }
                    else r.enabled = rendererRestore[k];
                }
                while (remaining > 0 && animStart != null && animatorCursor < animStart[cell + 1])
                {
                    int k = animatorCursor++; --remaining;
                    Animator a = animators[k]; if (a == null) continue;
                    if (!on) { animatorRestore[k] = a.enabled; a.enabled = false; }
                    else a.enabled = animatorRestore[k];
                }
                // Deactivate pure visual roots only after every detailed renderer is off.
                while (!on && rendererCursor >= cellStart[cell + 1] && remaining > 0 && detailRootStart != null && detailRootCursor < detailRootStart[cell + 1])
                {
                    int k = detailRootCursor;
                    int cost = detailRootCosts != null && k < detailRootCosts.Length ? Mathf.Max(1, detailRootCosts[k]) : 1;
                    if (cost > remaining && remaining < Mathf.Max(1, maxChangesPerFrame)) break;
                    ++detailRootCursor; remaining = Mathf.Max(0, remaining - cost);
                    GameObject root = detailRoots[k]; if (root != null) root.SetActive(false);
                }
                while (remaining > 0 && particleStart != null && particleCursor < particleStart[cell + 1])
                {
                    int k = particleCursor++; --remaining;
                    GameObject fx = particles[k]; if (fx == null) continue;
                    if (!targetParticles) { particleRestore[k] = fx.activeSelf; fx.SetActive(false); }
                    else fx.SetActive(particleRestore[k]);
                }
                bool done = rendererCursor >= cellStart[cell + 1] &&
                    (detailRootStart == null || detailRootCursor >= detailRootStart[cell + 1]) &&
                    (animStart == null || animatorCursor >= animStart[cell + 1]) &&
                    (particleStart == null || particleCursor >= particleStart[cell + 1]);
                if (!done) break;
                if (remaining <= 0) break;
                --remaining; // reserve the final proxy handover as part of the same frame budget
                if (proxies[cell] != null) proxies[cell].SetActive(targetState == 1);
                states[cell] = targetState; particleApplied[cell] = targetParticles;
                activeCell = -1; ++completed;
            }
            ScheduleWorker();
        }
    }
}
#endif
