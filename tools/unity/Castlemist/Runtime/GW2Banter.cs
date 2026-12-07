// castlemist: two NPCs' ambient banter (2026-11-03, the user: "make joko v thorn talk to one another and edrick v
// thorn"). The GW2 wiki's transcription of the Mad King's Labyrinth ambient dialogue (Editor/Banter.cs), played as
// GW2's speech text over the speaker's head, the speaker talking meanwhile (Editor/DialoguesBanter's banter
// controller: bool "Talking" into a Talk blend tree on float "TalkVariant", int "Gesture" a nod / laugh / emote). An exchange every
// minGap..maxGap seconds, the same one for everyone: the instance owner picks it and syncs it with the server time
// it began, so a late joiner does not replay an old one. Plays only while every speaker is shown (the GM menu's
// Joko / Edrick swap turns one pair off). The game's voice audio is not used (scrambled in the dat); clips[] holds
// recordings of the lines (2026-11-04: Thorn and Joko's, see Editor/DialoguesBanter), a voiced line lasting its clip.
// 2026-11-09 (zones of one world, GW2ZoneTravel): this behaviour sits on an always-on object outside the zones (the
// "GW2 Zone Network"), so the owner keeps the exchanges going wherever they are; a speaker counts as shown when it is
// active up to its zone root (zoneRoot: the NPC swap, not the zone), and the bubble and voice only play for a player
// whose zone is shown.
//   lines:   speaker[k] (index into speakers), text[k], gesture[k] (0 talk), clips[k] (optional),
//            exchangeStart[e] / exchangeCount[e]

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.Manual)]
    public class GW2Banter : UdonSharpBehaviour
    {
        public GameObject[] speakers;      // the placed NPCs: shown = may talk
        public Animator[] animators;       // theirs, on the banter controller
        public int talkVariants = 5;       // the Talk blend tree's clips (TalkVariant 0 .. n-1)
        public GameObject[] bubbles;       // the speech canvases over their heads
        public Text[] bubbleTexts;
        public AudioSource[] voices;       // optional, on their heads
        public int[] speaker;
        public string[] text;
        public int[] gesture;
        public AudioClip[] clips;
        public int[] exchangeStart, exchangeCount;
        public float minGap = 45f, maxGap = 90f, firstDelay = 20f;
        public float secondsPerWord = 0.38f, minLineSeconds = 2.5f, linePause = 0.6f;
        public float hearDistance = 0f;    // 0: map-wide (the user: "it's a map-wide event"), else metres
        public Transform[] heads;          // the speakers' head bones: the bubble rides over them
        public Vector3[] headOffsets;      // bubble - head at build time (world; giants get a bigger lift)
        // GW2's speech bubbles keep their size on screen: past readDistance the bubble grows with the viewer's
        // distance (up to maxGrow times), always turned to them.
        public float readDistance = 6f, maxGrow = 25f;
        public GW2Performance settings;    // optional: its voiceVolume (the GM menu's Voice Lines slider) scales the voices
        public Transform zoneRoot;         // the speakers' zone root (GW2_<id>_Environment): activity is judged below it

        int voicing = -1;                  // the speaker whose voice is playing

        [UdonSynced] int syncedExchange = -1;
        [UdonSynced] int syncedStartMs;
        [UdonSynced] int syncedSerial;

        int playedSerial = -1;
        int exchange = -1, line, lineEnd;
        int lastPicked = -1;
        bool scheduled;
        int shownBubble = -1;
        Vector3[] baseScales;

        void Start()
        {
            if (bubbles != null)
            {
                baseScales = new Vector3[bubbles.Length];
                for (int i = 0; i < bubbles.Length; ++i) if (bubbles[i] != null) baseScales[i] = bubbles[i].transform.localScale;
            }
            HideAll();
            if (Networking.IsOwner(gameObject)) Schedule(firstDelay);
        }

        void Schedule(float seconds)
        {
            if (scheduled) return;
            scheduled = true;
            SendCustomEventDelayedSeconds(nameof(_Pick), seconds);
        }

        /// The owner's timer: a new exchange, when both speakers are shown and none is playing.
        public void _Pick()
        {
            scheduled = false;
            if (!Networking.IsOwner(gameObject)) return;
            if (exchange < 0 && AllShown() && exchangeStart != null && exchangeStart.Length > 0)
            {
                int e = Random.Range(0, exchangeStart.Length);
                if (e == lastPicked && exchangeStart.Length > 1) e = (e + 1) % exchangeStart.Length;
                lastPicked = e;
                syncedExchange = e;
                syncedStartMs = Networking.GetServerTimeInMilliseconds();
                ++syncedSerial;
                RequestSerialization();
                Begin();
            }
            Schedule(Random.Range(minGap, maxGap));
        }

        public override void OnDeserialization() { Begin(); }

        public override void OnOwnershipTransferred(VRCPlayerApi player)
        {
            if (Networking.IsOwner(gameObject)) Schedule(minGap);
        }

        void Begin()
        {
            if (syncedSerial == playedSerial || syncedExchange < 0 || syncedExchange >= exchangeStart.Length) return;
            playedSerial = syncedSerial;
            // a late joiner's copy of an exchange begun long ago is not replayed
            if (Networking.GetServerTimeInMilliseconds() - syncedStartMs > 8000) return;
            exchange = syncedExchange;
            line = exchangeStart[exchange];
            lineEnd = line + exchangeCount[exchange];
            Say();
        }

        void Say()
        {
            HideAll();
            if (exchange < 0) return;
            if (line >= lineEnd || !AllShown()) { exchange = -1; return; }
            int s = speaker[line];
            string t = text[line];
            bool near = Near(s) && Visible(s);
            if (near && bubbles[s] != null)
            {
                bubbleTexts[s].text = t;
                bubbles[s].SetActive(true);
                shownBubble = s;
                Keep();
            }
            AudioClip c = clips != null && line < clips.Length ? clips[line] : null;
            if (near && c != null && voices != null && s < voices.Length && voices[s] != null)
            {
                voices[s].clip = c;
                voices[s].volume = VoiceVolume();
                voices[s].Play();
                voicing = s;
            }
            // 2026-11-03 (the user: "special animations trigger with dialogue. otherwise, it needs to be the idle at
            // all times"): only a line with a gesture moves the speaker; plain lines leave him on the idle.
            int g = gesture != null && line < gesture.Length ? gesture[line] : 0;
            if (g > 0) Gesture(s, g);
            float seconds = c != null ? c.length : Mathf.Max(minLineSeconds, Words(t) * secondsPerWord);
            SendCustomEventDelayedSeconds(nameof(_Next), seconds);
        }

        public void _Next()
        {
            if (exchange < 0) return;
            Talk(speaker[line], false);
            ++line;
            HideAll();
            SendCustomEventDelayedSeconds(nameof(_SayNext), linePause);
        }

        public void _SayNext() { Say(); }

        Animator Anim(int s) { return animators != null && s < animators.Length ? animators[s] : null; }

        void Talk(int s, bool on)
        {
            Animator a = Anim(s);
            if (a == null) return;
            if (on) a.SetFloat("TalkVariant", Random.Range(0, talkVariants));
            a.SetBool("Talking", on);
        }

        int gestureSpeaker = -1;
        void Gesture(int s, int g)
        {
            Animator a = Anim(s);
            if (a == null) return;
            a.SetBool("Talking", false);
            a.SetInteger("Gesture", g);
            gestureSpeaker = s;
            SendCustomEventDelayedSeconds(nameof(_GestureTaken), 0.25f);   // taken: back to 0 so it does not repeat
        }

        public void _GestureTaken()
        {
            Animator a = Anim(gestureSpeaker);
            if (a != null) a.SetInteger("Gesture", 0);
        }

        bool AllShown()
        {
            if (speakers == null) return false;
            foreach (GameObject g in speakers) if (g == null || !Present(g.transform)) return false;
            return true;
        }

        /// Active in the world: every object up to (not including) the zone root is active.
        bool Present(Transform t)
        {
            if (zoneRoot == null) return t.gameObject.activeInHierarchy;
            for (; t != null && t != zoneRoot; t = t.parent) if (!t.gameObject.activeSelf) return false;
            return true;
        }

        /// Drawn for this player (their zone is the speaker's).
        bool Visible(int s)
        {
            return speakers != null && s < speakers.Length && speakers[s] != null && speakers[s].activeInHierarchy;
        }

        bool Near(int s)
        {
            if (hearDistance <= 0f) return true;
            VRCPlayerApi p = Networking.LocalPlayer;
            return p == null || bubbles[s] == null || Vector3.Distance(p.GetPosition(), bubbles[s].transform.position) <= hearDistance;
        }

        float VoiceVolume() { return settings != null ? settings.voiceVolume : 1f; }

        void Update()
        {
            if (shownBubble >= 0) Keep();
            if (voicing >= 0)
            {
                AudioSource v = voices[voicing];
                if (v == null || !v.isPlaying) voicing = -1;
                else v.volume = VoiceVolume();   // the slider moved mid-line
            }
        }

        /// The shown bubble turned to the viewer and sized for their distance.
        void Keep()
        {
            GameObject b = bubbles[shownBubble];
            if (b == null || !b.activeSelf) { shownBubble = -1; return; }
            if (heads != null && shownBubble < heads.Length && heads[shownBubble] != null)
                b.transform.position = heads[shownBubble].position + headOffsets[shownBubble];
            VRCPlayerApi p = Networking.LocalPlayer;
            if (p == null) return;
            Vector3 head = p.GetTrackingData(VRCPlayerApi.TrackingDataType.Head).position;
            Face(b.transform);
            float grow = Mathf.Clamp(Vector3.Distance(head, b.transform.position) / readDistance, 1f, maxGrow);
            b.transform.localScale = baseScales[shownBubble] * grow;
        }

        void HideAll()
        {
            shownBubble = -1;
            if (bubbles == null) return;
            foreach (GameObject b in bubbles) if (b != null) b.SetActive(false);
        }

        void Face(Transform t)
        {
            VRCPlayerApi p = Networking.LocalPlayer;
            if (p == null) return;
            Vector3 d = t.position - p.GetTrackingData(VRCPlayerApi.TrackingDataType.Head).position;
            d.y = 0f;
            if (d.sqrMagnitude > 1e-4f) t.rotation = Quaternion.LookRotation(d.normalized, Vector3.up);
        }

        static int Words(string s)
        {
            int n = 1;
            for (int i = 0; i < s.Length; ++i) if (s[i] == ' ') ++n;
            return n;
        }
    }
}
#endif
