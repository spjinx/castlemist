// castlemist: the Mad King's Clock Tower (2026-11-09; the user, from the GW2 wiki: "You'll first arrive at the Mad
// King's Tower Dock. This serves as a hub for groups waiting to start the jumping puzzle. The dock will teleport the
// player to the start of the puzzle and start a timer ... The puzzle will reset after 90 seconds (the time it takes to
// complete it). If all players have failed, the timer will speed up to around 15 seconds"; "use a pumpkin you can click
// on that animates and teleports them to the platform").
//
// One climb cycle for the whole instance, on the server clock: a short prep (climbers stand on the start platform), then
// the run: the tower prop (model 500424) plays GW2's round (UpOne .. UpFour: stones break out of the wall, a bridge swings
// out, the clock at the top turns and is struck) while its own vortex (bone twirlGeom) rises; the run resets after
// runSeconds, or 15 s after the last climber fails. Everyone in the zone sees the same tower.
//   The dock's pumpkin (a GW2CarvingPumpkin whose scoreKeeper is this: "_Carved") queues the player: at the next prep
//   they are put on the start platform. Caught by the vortex (or off the tower): back to the dock. Through the Clock
//   Entrance (on the turning clock, open once the lightning has struck it): sent to the Clocktower Finish, the time goes
//   on the instance's best climbs (synced), the reward chest shows.
//   Arriving by the Boatmaster's "Stopped Clock Tower (Explorable)" shows the tower broken open and still (local) until
//   the pumpkin is carved; "I'll challenge ..." (_Summon here) queues the climb straight away.
// Synced: runStart / runEnd (the last run the instance changed; later runs follow every prep + run seconds), the number
// of climbers in a run (climbers / climbersRun), the best climbs.
// The head-locked HUD is a GW2 event panel: the event's name, a status line and a bar of the time left.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.Manual)]
    public class GW2ClockTower : UdonSharpBehaviour
    {
        public GW2ZoneTravel travel;
        public int zone;                    // the Clock Tower's zone index in travel
        public GW2PortalDoor door;          // the Boatmaster's door to the Clock Tower
        public Transform dock;              // the Mad King's Tower Dock (the zone's arrival)
        public Transform startArea;         // the start platform at the tower's foot

        public float prepSeconds = 10f, runSeconds = 90f, failedSeconds = 15f;

        public Animator towerAnimator;      // model 500424's
        public string intactState = "Intact", exploreState = "Stationary";
        public string[] stageStates = { "UpOne", "UpTwo", "UpThree", "UpFour" };
        public float[] stageStart = { 0f, 15.5f, 23f, 58.4f };
        public float[] stageLength = { 15.5f, 7.5f, 35.4f, 121.9f };

        // 2026-11-09 (the user: "the broken things off of the clocktower are arriving too slowly ... the vortex reaches the
        // geometry in front of the player as soon as it's there"): the tower's stages play stageSpeed times faster than
        // the game's, and the vortex is this script's own (risingVortex, on the tower's axis), rising vortexRate m/s from
        // vortexStartY; the model's own twirl (twirlRenderers) stays hidden.
        public float stageSpeed = 1.6f;
        public Transform risingVortex;
        public Vector3 towerAxis;
        public float vortexStartY = 21.9f, vortexRate = 1.2f;
        public Renderer[] twirlRenderers;
        public float fallBelow = 12f;       // this far under the start platform: off the tower

        public Transform entrance;          // the Clock Entrance (on the turning clock)
        public float entranceRadius = 3.5f;
        public float strikeAt = 50f;        // seconds into a run: the lightning strikes the clock; the entrance opens
        public GameObject lightning;        // model 506738's bolt, moved onto the entrance for the strike
        public AudioSource thunder;
        public Transform finishPoint;       // "Clocktower Finish"

        public GameObject hud;              // the GW2 event panel, following the head (damped: see hudFollowSeconds)
        // 2026-11-09 (the user: "make sure the ui element for the mad king's clocktower is dampened"): as GW2MenuHint, the
        // head's position is followed directly (walking never makes it swim), its turning with a lag of about
        // hudFollowSeconds, kept level (no roll); the offset scales with the avatar's eye height.
        public float hudFollowSeconds = 0.35f;
        public Vector3 hudOffset = new Vector3(0.28f, 0.16f, 0.9f);
        public Text hudTitle, hudStatus;
        public Image hudBar;                // filled: the time left
        public AudioSource bell, caught, finished;
        public AudioSource grabbed;
        public GameObject belfryChest;      // the reward, by the finish
        public GameObject[] hands;          // grasping hands (each plays its rise when switched on)
        public float handsAt = 45f;         // seconds into a run before the hands can come up (0: from the start)
        public float grabRadius = 1.6f, grabSeconds = 1.5f, grabCooldown = 4f;
        // 2026-11-09 (the user: "the grasping hands need to come out of the kill thing, they grab you when you are close
        // to the kill barrier not in these random locations"): the hands rise out of the vortex under the local climber.
        // Within handReach metres above the vortex they surface in a ring (handRing metres round the climber, on the
        // vortex), rising and turning towards them the closer they are; within grabHeight they grab (held grabSeconds
        // while the vortex keeps rising); higher up again they sink back. Each climber sees the hands that reach for them.
        public float handReach = 6f, grabHeight = 2.5f, handRing = 1.4f, handSink = 2.4f;
        public AudioSource eventMusic;
        public GW2MusicPlayer zoneMusic;

        [UdonSynced] double runStart, runEnd;
        [UdonSynced] int climbers;
        [UdonSynced] double climbersRun;
        [UdonSynced] string recordNames = "", recordTimes = "";
        public int maxRecords = 5;

        bool queued, climbing, exploring = true, struck, handsUp, held, wasHere, armed;
        double myRun = -1;
        float flashEnd, grabbedAt = -100f, finishMsgUntil;
        int flashes, stage = -1;
        string finishMsg = "";
        float armedUntil = -1f;

        void Start()
        {
            SetHands(false);
            if (belfryChest != null) belfryChest.SetActive(false);
            if (hud != null) hud.SetActive(false);
            if (lightning != null) lightning.SetActive(false);
        }

        double Now() { return Networking.GetServerTimeInSeconds(); }

        /// The run now or next: its start and end (server seconds); the synced run, then every prep + run after it.
        void Cycle(out double s, out double e)
        {
            double now = Now();
            s = runStart; e = runEnd;
            if (e <= 0) { double per = prepSeconds + runSeconds; double k = System.Math.Floor(now / per); s = k * per + prepSeconds; e = s + runSeconds; }
            while (now >= e) { s = e + prepSeconds; e = s + runSeconds; }
        }

        bool Here() { return travel == null || travel.CurrentZone() == zone; }

        /// The Boatmaster's "I'll challenge the Mad King's Clock Tower": queued for a climb on arrival; opens the door.
        public void _Summon()
        {
            armedUntil = Time.time + 90f;
            if (door != null) door._Summon();
        }

        /// The dock's pumpkin was carved: queue for the next climb (and cut an empty run short).
        public void _Carved()
        {
            if (!Here()) return;
            exploring = false;
            queued = true;
            double s, e; Cycle(out s, out e);
            double now = Now();
            bool running = now >= s && now < e;
            bool nobody = climbersRun != s || climbers <= 0;
            if (running && nobody && e - now > failedSeconds) Cut(s, now + failedSeconds);
            if (hud != null) hud.SetActive(true);
        }

        void Cut(double s, double e)
        {
            Networking.SetOwner(Networking.LocalPlayer, gameObject);
            runStart = s; runEnd = e;
            RequestSerialization();
        }

        public override void OnPlayerRespawn(VRCPlayerApi player)
        {
            if (player != null && player.isLocal) { if (climbing) Leave(false); queued = false; }
        }

        void Update()
        {
            bool here = Here();
            if (here && !wasHere)
            {
                exploring = !(armedUntil > 0f && Time.time <= armedUntil);
                if (!exploring) { queued = true; if (hud != null) hud.SetActive(true); }
                armedUntil = -1f;
            }
            if (!here && wasHere) { if (climbing) Leave(false); queued = false; if (hud != null) hud.SetActive(false); }
            wasHere = here;
            if (!here) return;

            double s, e; Cycle(out s, out e);
            double now = Now();
            bool running = now >= s && now < e;
            float t = (float)(now - s);

            // the tower, for everyone in the zone (explorers: broken open and still)
            ShowTower(running && !exploring, t);
            if (lightning != null && lightning.activeSelf && Time.time >= flashEnd) Flash();

            VRCPlayerApi me = Networking.LocalPlayer;
            if (me == null) return;
            Vector3 pos = me.GetPosition();

            // a queued player goes to the start platform when the prep begins
            if (queued && !running && startArea != null)
            {
                queued = false; climbing = true; myRun = s;
                me.TeleportTo(startArea.position, startArea.rotation);
                if (bell != null) bell.Play();
                EventMusic(true);
            }
            if (climbing)
            {
                if (myRun != s) { Caught(me); return; }          // my run reset while I was still on the tower
                if (running)
                {
                    if (!counted) Count(s);
                    if (t >= strikeAt && entrance != null && Vector3.Distance(pos + Vector3.up, entrance.position) <= entranceRadius) { Finish(t, me); return; }
                    float vortexY = vortexStartY + vortexRate * t;
                    Hands(me, pos, vortexY, t);
                    bool fell = startArea != null && pos.y < startArea.position.y - fallBelow;
                    if (pos.y < vortexY || fell) { Caught(me); return; }
                }
            }

            UpdateHud(running, t, s, e, now);
        }

        bool counted;

        void Count(double s)
        {
            counted = true;
            Networking.SetOwner(Networking.LocalPlayer, gameObject);
            if (climbersRun != s) { climbersRun = s; climbers = 0; }
            climbers++;
            RequestSerialization();
        }

        /// The local climber is out of the run (caught, finished, left); the last one out cuts the run short.
        void Leave(bool finishedIt)
        {
            climbing = false;
            if (held) _Release();
            SetHands(false);
            EventMusic(false);
            double s, e; Cycle(out s, out e);
            if (counted && climbersRun == s)
            {
                Networking.SetOwner(Networking.LocalPlayer, gameObject);
                climbers = Mathf.Max(0, climbers - 1);
                double now = Now();
                if (climbers == 0 && now >= s && e - now > failedSeconds) { runStart = s; runEnd = now + failedSeconds; }
                RequestSerialization();
            }
            counted = false;
        }

        void Caught(VRCPlayerApi me)
        {
            Leave(false);
            if (caught != null) caught.Play();
            Message("The vortex caught you. Carve the pumpkin to climb again.");
            if (dock != null) me.TeleportTo(dock.position, dock.rotation);
        }

        void Finish(float time, VRCPlayerApi me)
        {
            Leave(true);
            if (finished != null) finished.Play();
            AddRecord(me.displayName, time);
            Message("Through the clock in " + Clock2(time) + "!   Best: " + BestLine());
            if (belfryChest != null) belfryChest.SetActive(true);
            if (finishPoint != null) me.TeleportTo(finishPoint.position, finishPoint.rotation);
        }

        bool hudPlaced;
        Quaternion hudRot = Quaternion.identity;
        Vector3 hudScale = Vector3.zero;

        void Message(string m) { finishMsg = m; finishMsgUntil = Time.time + 6f; if (hud != null) hud.SetActive(true); }

        void UpdateHud(bool running, float t, double s, double e, double now)
        {
            if (hud == null) return;
            bool show = climbing || queued || Time.time < finishMsgUntil;
            if (hud.activeSelf != show) hud.SetActive(show);
            if (!show) { hudPlaced = false; return; }
            if (hudScale == Vector3.zero) hudScale = hud.transform.localScale;
            VRCPlayerApi me = Networking.LocalPlayer;
            VRCPlayerApi.TrackingData h = me.GetTrackingData(VRCPlayerApi.TrackingDataType.Head);
            Vector3 fwd = h.rotation * Vector3.forward;
            Quaternion want = Quaternion.LookRotation(fwd, Vector3.up);   // level: no roll
            if (!hudPlaced) { hudRot = want; hudPlaced = true; }
            else hudRot = Quaternion.Slerp(hudRot, want, 1f - Mathf.Exp(-Time.deltaTime / Mathf.Max(0.01f, hudFollowSeconds)));
            float k = Mathf.Clamp(me.GetAvatarEyeHeightAsMeters() / 1.6f, 0.25f, 4f);
            hud.transform.SetPositionAndRotation(h.position + hudRot * (hudOffset * k), hudRot);
            hud.transform.localScale = hudScale * k;
            string status; float fill;
            if (Time.time < finishMsgUntil && !climbing && !queued) { status = finishMsg; fill = 0f; }
            else if (queued || climbing && !running) { float left = (float)((running ? e + prepSeconds : s) - now); status = "The climb begins in " + Mathf.CeilToInt(Mathf.Max(left, 0f)); fill = 1f; }
            else { float left = (float)(e - now); status = (t >= strikeAt ? "The clock is open! Jump through it" : "Reach the top before the vortex") + "   " + Clock2(left); fill = Mathf.Clamp01(left / runSeconds); }
            if (hudStatus != null && hudStatus.text != status) hudStatus.text = status;
            if (hudBar != null) hudBar.fillAmount = fill;
        }

        void ShowTower(bool run, float t)
        {
            float ta = t * stageSpeed;                // the tower's own clock
            int want = run ? -1 : -2;
            if (run) { want = 0; for (int k = 0; k < stageStart.Length; ++k) if (ta >= stageStart[k]) want = k; }
            if (want != stage)
            {
                stage = want;
                if (towerAnimator != null)
                {
                    towerAnimator.speed = want >= 0 ? stageSpeed : 1f;
                    if (want >= 0) towerAnimator.Play(stageStates[want], 0, Mathf.Clamp01((ta - stageStart[want]) / Mathf.Max(stageLength[want], 0.01f)));
                    else towerAnimator.Play(exploring ? exploreState : intactState, 0, 0f);
                }
                if (twirlRenderers != null) foreach (Renderer r in twirlRenderers) if (r != null) r.enabled = false;
                if (risingVortex != null) risingVortex.gameObject.SetActive(want >= 0);
                if (want < 0) struck = false;
            }
            if (run && risingVortex != null) risingVortex.position = new Vector3(towerAxis.x, vortexStartY + vortexRate * t, towerAxis.z);
            if (run && !struck && t >= strikeAt) Strike();
        }

        void Strike()
        {
            struck = true;
            if (lightning != null && entrance != null)
            {
                lightning.transform.position = entrance.position;
                lightning.SetActive(true);
                flashes = 6;
                flashEnd = Time.time + 0.08f;
            }
            if (thunder != null) thunder.Play();
        }

        void Flash()
        {
            --flashes;
            if (flashes <= 0) { lightning.SetActive(false); return; }
            Renderer[] rs = lightning.GetComponentsInChildren<Renderer>(true);
            bool on = flashes % 2 == 0;
            foreach (Renderer r in rs) if (r != null) r.enabled = on;
            flashEnd = Time.time + (on ? 0.09f : 0.06f);
        }

        /// The hands under the local climber: out of the vortex when they are near it, grabbing when they are on it.
        void Hands(VRCPlayerApi me, Vector3 pos, float vortexY, float t)
        {
            if (hands == null) return;
            float gap = pos.y - vortexY;
            bool up = t >= handsAt && gap < handReach;
            if (up != handsUp) SetHands(up);
            if (!up) return;
            float rise = Mathf.Clamp01((handReach - gap) / Mathf.Max(handReach - grabHeight, 0.01f));   // 0 at reach, 1 at grab height
            float ring = held ? handRing * 0.45f : handRing;
            int n = hands.Length;
            for (int k = 0; k < n; ++k)
            {
                GameObject hnd = hands[k];
                if (hnd == null) continue;
                float a = (k + 0.5f) / n * 6.2831853f + Mathf.Sin(Time.time * 0.6f + k) * 0.15f;
                Vector3 at = new Vector3(pos.x + Mathf.Cos(a) * ring, vortexY - handSink * (1f - rise), pos.z + Mathf.Sin(a) * ring);
                Vector3 to = new Vector3(pos.x - at.x, 0f, pos.z - at.z);
                hnd.transform.SetPositionAndRotation(at, to.sqrMagnitude > 1e-4f ? Quaternion.LookRotation(to) : hnd.transform.rotation);
            }
            if (!held && gap < grabHeight && Time.time - grabbedAt > grabCooldown)
            {
                held = true; grabbedAt = Time.time;
                me.Immobilize(true);
                if (grabbed != null) grabbed.Play();
                SendCustomEventDelayedSeconds(nameof(_Release), grabSeconds);
            }
        }

        public void _Release()
        {
            held = false;
            VRCPlayerApi me = Networking.LocalPlayer;
            if (me != null) me.Immobilize(false);
        }

        void SetHands(bool up)
        {
            handsUp = up;
            if (hands != null) foreach (GameObject hnd in hands) if (hnd != null) hnd.SetActive(up);
        }

        void EventMusic(bool on)
        {
            if (eventMusic != null) { if (on) { if (!eventMusic.isPlaying) eventMusic.Play(); } else eventMusic.Stop(); }
            if (zoneMusic != null && zoneMusic.source != null) zoneMusic.source.mute = on;
        }

        static string Clock2(double s)
        {
            if (s < 0) s = 0;
            int m = (int)(s / 60.0);
            double r = s - m * 60.0;
            return m.ToString() + ":" + r.ToString("00");
        }

        string BestLine()
        {
            string[] ns = recordNames.Length > 0 ? recordNames.Split('\n') : new string[0];
            string[] ts = recordTimes.Length > 0 ? recordTimes.Split('\n') : new string[0];
            if (ns.Length == 0 || ts.Length == 0) return "-";
            return ns[0] + " " + Clock2(float.Parse(ts[0]));
        }

        void AddRecord(string name, float time)
        {
            string[] ns = recordNames.Length > 0 ? recordNames.Split('\n') : new string[0];
            string[] ts = recordTimes.Length > 0 ? recordTimes.Split('\n') : new string[0];
            int n = Mathf.Min(ns.Length, ts.Length);
            string outN = "", outT = "";
            int written = 0;
            bool placed = false;
            for (int k = 0; k <= n && written < maxRecords; ++k)
            {
                float tk = k < n ? float.Parse(ts[k]) : float.MaxValue;
                if (!placed && time < tk)
                {
                    outN += (written > 0 ? "\n" : "") + name; outT += (written > 0 ? "\n" : "") + time.ToString("0.0");
                    placed = true; ++written;
                    if (written >= maxRecords) break;
                }
                if (k < n && ns[k] != name)
                {
                    outN += (written > 0 ? "\n" : "") + ns[k]; outT += (written > 0 ? "\n" : "") + ts[k];
                    ++written;
                }
                else if (k < n && !placed)
                {
                    outN += (written > 0 ? "\n" : "") + ns[k]; outT += (written > 0 ? "\n" : "") + ts[k];
                    placed = true; ++written;
                }
            }
            if (outN == recordNames && outT == recordTimes) return;
            Networking.SetOwner(Networking.LocalPlayer, gameObject);
            recordNames = outN; recordTimes = outT;
            RequestSerialization();
        }
    }
}
#endif
