// castlemist: an on-foot race on the Mad King's Raceway (2026-11-09; the user chose on-foot races, no mounts).
// GW2's Raceway runs three courses (Li'l Eddie's Bunny Bounce, Pumpkin Paradise, Roll into Madness) as time trials
// and as races the Mad Race Master starts for everyone in the starting area; this is both: Interact on the course
// board starts a countdown for the instance, and everyone standing in the start area when it reaches zero races.
// Alone, that is a time trial. Rings are taken in order (only the next ring and the one after are lit for a racer),
// laps are counted, the finish gives a medal by time (gold / silver / bronze), the finishing order of the race shows
// on the board, and the instance's best times are kept. GW2's ring positions are server data the tools cannot
// read, so the courses are laid round the arena by hand.
// Ring objects: each ring has two children, "Now" (the ring to run through) and "Next" (the one after), drawn as
// line loops; with no race on, every ring shows its "Next" look so the route can be walked.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.Manual)]
    public class GW2RaceCourse : UdonSharpBehaviour
    {
        public string courseName = "Race";
        public GW2ZoneTravel travel;        // the racer must be in this zone
        public int zone;
        public Transform startArea;
        public float startRadius = 14f;
        public Transform[] rings;           // in order; a lap is all of them
        public GameObject[] ringNow, ringNext;
        public float ringRadius = 5f;
        public int laps = 1;
        public float gold = 60f, silver = 90f, bronze = 120f, timeLimit = 240f;
        public float countdownSeconds = 10f;

        public Text board, results, records;
        public GameObject hud;
        public Text hudText;
        public AudioSource startSound, ringSound, finishSound;
        public AudioSource eventMusic;      // GW2's event playlist for this (2D), played for the local player taking part
        public GW2MusicPlayer zoneMusic;    // the zone's own music, muted meanwhile

        [UdonSynced] double raceStart;
        [UdonSynced] int raceId;
        [UdonSynced] string finishers = "";                       // this race, in order: "name  time  medal" lines
        [UdonSynced] string recordNames = "", recordTimes = "";   // best first
        public int maxRecords = 5;

        int joinedRace = -1, next, lap;
        bool racing;
        float shownSecond = -1f;

        void Start()
        {
            if (hud != null) hud.SetActive(false);
            ShowRings(-1);
            ShowBoards();
        }

        double Now() { return Networking.GetServerTimeInSeconds(); }
        double Clock() { return raceStart > 0 ? Now() - raceStart : -1e9; }
        bool Idle() { return raceStart <= 0 || Clock() > timeLimit + 1.0; }

        public override void Interact()
        {
            if (!Idle()) return;
            Networking.SetOwner(Networking.LocalPlayer, gameObject);
            raceStart = Now() + countdownSeconds;
            raceId++;
            finishers = "";
            RequestSerialization();
            ShowBoards();
            if (startSound != null) startSound.Play();
        }

        public override void OnDeserialization()
        {
            ShowBoards();
            double c = Clock();
            if (startSound != null && c < 0 && c > -countdownSeconds - 0.5 && !startSound.isPlaying) startSound.Play();
        }

        public override void OnPlayerRespawn(VRCPlayerApi player)
        {
            if (player != null && player.isLocal && racing) StopRacing();
        }

        void Update()
        {
            double c = Clock();
            bool on = raceStart > 0 && c >= 0 && c <= timeLimit;

            if (board != null)
            {
                float sec = raceStart > 0 && c < 0 ? Mathf.Ceil((float)-c) : (on ? Mathf.Floor((float)c) : -2f);
                if (sec != shownSecond)
                {
                    shownSecond = sec;
                    string medals = "Gold " + Clock2(gold) + "   Silver " + Clock2(silver) + "   Bronze " + Clock2(bronze);
                    if (raceStart > 0 && c < 0) board.text = courseName + "\nStarting in " + sec.ToString("0") + " - stand in the start area\n" + medals;
                    else if (on) board.text = courseName + "\nRace on: " + Clock2(c) + "\n" + medals;
                    else board.text = courseName + "\nInteract to start a race (" + laps + (laps == 1 ? " lap)" : " laps)") + "\n" + medals;
                }
            }

            VRCPlayerApi me = Networking.LocalPlayer;
            if (me == null) return;
            bool here = travel == null || travel.CurrentZone() == zone;
            if (!here) { if (racing) StopRacing(); return; }

            if (on && joinedRace != raceId && c < 1.0)
            {
                joinedRace = raceId;
                if (startArea != null && Vector3.Distance(me.GetPosition(), startArea.position) <= startRadius && rings != null && rings.Length > 0)
                {
                    racing = true; next = 0; lap = 0;
                        EventMusic(true);
                    if (hud != null) hud.SetActive(true);
                    ShowRings(next);
                }
            }
            if (!racing) return;

            if (!on)
            {
                StopRacing();
                if (hudText != null) { hud.SetActive(true); hudText.text = "Out of time"; SendCustomEventDelayedSeconds(nameof(_HideHud), 3f); }
                return;
            }

            Vector3 p = me.GetPosition() + Vector3.up;
            Transform r = rings[next];
            if (r != null)
            {
                Vector3 d = p - r.position;
                if (new Vector2(d.x, d.z).magnitude <= ringRadius && Mathf.Abs(d.y) <= ringRadius + 2f)
                {
                    next++;
                    if (next >= rings.Length) { next = 0; lap++; }
                    if (lap >= laps) { Finish((float)c, me.displayName); return; }
                    if (ringSound != null) ringSound.Play();
                    ShowRings(next);
                }
            }

            if (hud != null)
            {
                VRCPlayerApi.TrackingData h = me.GetTrackingData(VRCPlayerApi.TrackingDataType.Head);
                hud.transform.SetPositionAndRotation(h.position + h.rotation * new Vector3(0f, -0.25f, 1.2f), h.rotation);
                if (hudText != null)
                    hudText.text = Clock2(c) + "   ring " + (next + 1) + "/" + rings.Length + (laps > 1 ? "   lap " + (lap + 1) + "/" + laps : "");
            }
        }

        void Finish(float time, string name)
        {
            racing = false;
            EventMusic(false);
            ShowRings(-1);
            if (finishSound != null) finishSound.Play();
            string medal = time <= gold ? "Gold" : (time <= silver ? "Silver" : (time <= bronze ? "Bronze" : "Finished"));
            if (hudText != null) { hudText.text = medal + "  " + Clock2(time); SendCustomEventDelayedSeconds(nameof(_HideHud), 5f); }
            Networking.SetOwner(Networking.LocalPlayer, gameObject);
            finishers += (finishers.Length > 0 ? "\n" : "") + name + "  " + Clock2(time) + "  " + medal;
            MergeRecord(name, time);
            RequestSerialization();
            ShowBoards();
        }

        public void _HideHud() { if (!racing && hud != null) hud.SetActive(false); }

        void StopRacing()
        {
            racing = false;
            EventMusic(false);
            ShowRings(-1);
            if (hud != null) hud.SetActive(false);
        }

        /// -1: every ring in its "Next" look (the route); otherwise the next ring lit, the one after dim, the rest off.
        void ShowRings(int k)
        {
            if (ringNow == null || ringNext == null) return;
            int n = ringNow.Length;
            for (int i = 0; i < n && i < ringNext.Length; ++i)
            {
                bool now = k >= 0 && i == k;
                bool after = k < 0 || (n > 1 && i == (k + 1) % n && !(lap == laps - 1 && k + 1 >= n));
                if (ringNow[i] != null) ringNow[i].SetActive(now);
                if (ringNext[i] != null) ringNext[i].SetActive(!now && after);
            }
        }

        void EventMusic(bool on)
        {
            if (eventMusic != null) { if (on) eventMusic.Play(); else eventMusic.Stop(); }
            if (zoneMusic != null && zoneMusic.source != null) zoneMusic.source.mute = on;
        }

        static string Clock2(double s)
        {
            if (s < 0) s = 0;
            int m = (int)(s / 60.0);
            double r = s - m * 60.0;
            return m.ToString() + ":" + r.ToString("00.0");
        }

        void MergeRecord(string name, float time)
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
                if (k >= n) continue;
                if (ns[k] != name || !placed)
                {
                    if (ns[k] == name) placed = true;   // the player's older, better time stays
                    outN += (written > 0 ? "\n" : "") + ns[k]; outT += (written > 0 ? "\n" : "") + ts[k];
                    ++written;
                }
            }
            recordNames = outN; recordTimes = outT;
        }

        void ShowBoards()
        {
            if (results != null) results.text = "This race\n" + (finishers.Length > 0 ? finishers : "(no finishers yet)");
            if (records == null) return;
            string[] ns = recordNames.Length > 0 ? recordNames.Split('\n') : new string[0];
            string[] ts = recordTimes.Length > 0 ? recordTimes.Split('\n') : new string[0];
            string s = "Best times";
            for (int k = 0; k < ns.Length && k < ts.Length; ++k) s += "\n" + (k + 1) + ". " + ns[k] + "  " + Clock2(float.Parse(ts[k]));
            if (ns.Length == 0) s += "\n(none yet)";
            records.text = s;
        }
    }
}
#endif
