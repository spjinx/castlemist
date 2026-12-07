// castlemist: zones of one world (2026-11-09, the user: "players go to different zones everywhere in the mad realm.
// they still are in the same instance they just swap 'maps' which are in different locations"). Every GW2 map of
// the world sits at its own place in the one scene, under its zone root; only the local player's zone is active,
// so each player draws, hears and runs only the map they are in. TravelTo(zone) (a GW2ZonePortal, e.g. inside a
// Lunatic Boatmaster door) shows the transition screen, swaps the zone and its look (sky, fog, ambient light) while
// the screen is opaque, teleports the player to the zone's arrival point, then fades the screen away. A zone is a
// set of top-level objects (zoneObjects / zoneOf), kept at the top level so the editor tools still find each map's
// GW2_<id> roots; the saved scene has every zone active (the Light Volume atlas and occlusion bake need them), and
// Start switches the others off. Local to
// each player; nothing is synced (where another player is does not matter to what you see).
// The transition screen is any object (a camera-facing quad or inverted sphere, a canvas) kept at the head while
// shown; its renderers' material colour alpha is faded (property _Color), and zoneTitle shows the zone's name.
// 2026-11-09 (the user: "a black fade-out then fade-in with the usual art and the text at the bottom of the zone you're
// travelling to, just like guild wars 2 does, like one of the floating dialogue boxes"): GW2's loading screen. The screen
// (Shaders/GW2 Screen Fade on an inside-out sphere) fades to black; the zone's loading art (zoneArt) fades in with a GW2
// dialogue box along its bottom (loadingName: the zone, loadingTip: zoneTips); the zone is swapped and the player moved
// while it shows; after holdSeconds the art fades back to black, and the black fades away into the new zone.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2ZoneTravel : UdonSharpBehaviour
    {
        public GameObject[] zoneObjects;    // every zone's top-level objects (map root, environment, terrain, ...)
        public int[] zoneOf;                // per zoneObjects entry: its zone
        public GameObject[] zoneUI;         // objects outside the zones shown only in one zone (e.g. each zone's map in
        public int[] zoneUIOf;              //   the GMMenu Map tab); per entry its zone
        public string[] zoneNames;          // per zone, shown on the transition screen
        public Transform[] arrivals;        // per zone: where travel puts the player
        public int startZone;               // the zone a joining player is in (the world's spawn is in it)
        public float[] fallHeights;         // per zone: below this world y the player is put back at the zone's arrival
                                            // (the descriptor's RespawnHeightY is set far below every zone)
        public float fallCheckSeconds = 0.25f;
        // 2026-11-09 (the user: "im trying to teleport to players in other regions and its essentially teleporting me back
        // to the labyrinth ... if i enter a zone i should enter it"): a teleport that isn't a trip (the GMMenu's teleport to
        // a player, any other script's TeleportTo) left the old zone current, and its fall check sent the player back.
        // Per zone the centre of its playable area (world; the zones sit apart, near the origin to keep floats precise);
        // the player is in the zone whose centre is nearest across the ground (x, z), and is switched to it (no loading
        // screen) before the fall check runs.
        public Vector3[] zoneCenters;

        // per zone look (RenderSettings is one per scene)
        public Material[] skyboxes;
        public bool[] fogOn;
        public Color[] fogColors;
        public float[] fogStart, fogEnd;
        public Color[] ambientSky, ambientEquator, ambientGround;

        public GameObject screen;           // the transition screen
        public Renderer[] screenRenderers;  // faded through their material's _Color alpha
        public Text zoneTitle;
        public float fadeSeconds = 0.8f, holdSeconds = 1.6f;
        public CanvasGroup loadingGroup;    // the loading art and its dialogue box, faded through alpha
        public RawImage loadingArt;
        public Texture[] zoneArt;           // per zone
        public Text loadingName, loadingTip;
        public string[] zoneTips;           // per zone, the line under the name
        public float artFadeSeconds = 0.5f;
        public AudioSource travelSound;     // played as the portal opens around the player

        int current = -1, target = -1;
        float fadeStart, fadeFrom, fadeTo;
        bool fading, busy;
        int fadeWhat;                       // 0: the black screen, 1: the loading art

        void Start()
        {
            ShowZone(startZone);
            current = startZone;
            ApplyLook(startZone);
            if (screen != null) screen.SetActive(false);
            SendCustomEventDelayedSeconds(nameof(_FallCheck), fallCheckSeconds);
        }

        /// VRChat's own respawn puts the player at the world spawn (in the start zone); 2026-11-09 (the user: "when a
        /// player is in a zone and respawns, it respawns them in their respective zone"): they are put back at the
        /// arrival point of the zone they were in, which stays shown.
        public override void OnPlayerRespawn(VRCPlayerApi player)
        {
            if (player == null || !player.isLocal || busy || current < 0 || current == startZone) return;
            Transform a = arrivals != null && current < arrivals.Length ? arrivals[current] : null;
            if (a != null) { player.TeleportTo(a.position, a.rotation); return; }
            ShowZone(startZone);
            current = startZone;
            ApplyLook(startZone);
        }

        /// Below the zone's fall height: back to its arrival point (the zone's own void, not the world's).
        public void _FallCheck()
        {
            SendCustomEventDelayedSeconds(nameof(_FallCheck), fallCheckSeconds);
            if (busy) return;
            VRCPlayerApi me = Networking.LocalPlayer;
            if (me == null) return;
            int here = ZoneAt(me.GetPosition());
            if (here >= 0 && here != current)
            {
                ShowZone(here);
                current = here;
                ApplyLook(here);
                return;
            }
            if (fallHeights == null || current < 0 || current >= fallHeights.Length) return;
            if (me.GetPosition().y >= fallHeights[current]) return;
            Transform a = arrivals != null && current < arrivals.Length ? arrivals[current] : null;
            if (a != null) me.TeleportTo(a.position, a.rotation);
        }

        /// The local player travels to @p zone (no-op while a trip is under way or when already there).
        public void TravelTo(int zone)
        {
            if (busy || zone < 0 || zoneNames == null || zone >= zoneNames.Length) return;
            busy = true;
            target = zone;
            string zname = zone < zoneNames.Length ? zoneNames[zone] : "";
            if (zoneTitle != null) zoneTitle.text = loadingGroup != null ? "" : zname;
            if (loadingName != null) loadingName.text = zname;
            if (loadingTip != null) loadingTip.text = zoneTips != null && zone < zoneTips.Length ? zoneTips[zone] : "";
            if (loadingArt != null && zoneArt != null && zone < zoneArt.Length && zoneArt[zone] != null) loadingArt.texture = zoneArt[zone];
            if (loadingGroup != null) { loadingGroup.alpha = 0f; loadingGroup.gameObject.SetActive(false); }
            if (screen != null) screen.SetActive(true);
            if (travelSound != null) travelSound.Play();
            Fade(0, 0f, 1f);
            SendCustomEventDelayedSeconds(nameof(_ShowArt), fadeSeconds);
        }

        /// Black: the art fades in, and behind it the zone is swapped and the player moved.
        public void _ShowArt()
        {
            if (loadingGroup != null)
            {
                loadingGroup.gameObject.SetActive(true);
                Fade(1, 0f, 1f);
            }
            _Swap();
        }

        public void _Swap()
        {
            ShowZone(target);
            current = target;
            ApplyLook(current);
            VRCPlayerApi me = Networking.LocalPlayer;
            Transform a = arrivals != null && current < arrivals.Length ? arrivals[current] : null;
            if (me != null && a != null) me.TeleportTo(a.position, a.rotation);
            float art = loadingGroup != null ? artFadeSeconds : 0f;
            SendCustomEventDelayedSeconds(loadingGroup != null ? nameof(_HideArt) : nameof(_Reveal), art + holdSeconds);
        }

        /// The art fades back to black.
        public void _HideArt()
        {
            Fade(1, 1f, 0f);
            SendCustomEventDelayedSeconds(nameof(_Reveal), artFadeSeconds);
        }

        /// The black fades away into the new zone.
        public void _Reveal()
        {
            if (loadingGroup != null) loadingGroup.gameObject.SetActive(false);
            Fade(0, 1f, 0f);
            SendCustomEventDelayedSeconds(nameof(_Done), fadeSeconds);
        }

        public void _Done()
        {
            if (screen != null) screen.SetActive(false);
            busy = false;
        }

        public int CurrentZone() { return current; }

        /// The zone whose centre (zoneCenters) is nearest @p p across the ground; -1 without centres.
        int ZoneAt(Vector3 p)
        {
            if (zoneCenters == null || zoneCenters.Length == 0) return -1;
            int best = -1;
            float bestD = 0f;
            for (int z = 0; z < zoneCenters.Length; ++z)
            {
                float dx = p.x - zoneCenters[z].x, dz = p.z - zoneCenters[z].z;
                float d = dx * dx + dz * dz;
                if (best < 0 || d < bestD) { best = z; bestD = d; }
            }
            return best;
        }

        /// The current zone's sky, fog and ambient again (GW2EventAtmosphere, when an event's fog / darkness ends).
        public void ReapplyLook() { if (current >= 0) ApplyLook(current); }

        /// Only @p zone's objects active (switched off first, then on, so shared lights never double).
        void ShowZone(int zone)
        {
            if (zoneObjects == null || zoneOf == null) return;
            for (int k = 0; k < zoneObjects.Length && k < zoneOf.Length; ++k)
                if (zoneObjects[k] != null && zoneOf[k] != zone) zoneObjects[k].SetActive(false);
            for (int k = 0; k < zoneObjects.Length && k < zoneOf.Length; ++k)
                if (zoneObjects[k] != null && zoneOf[k] == zone) zoneObjects[k].SetActive(true);
            if (zoneUI != null && zoneUIOf != null)
                for (int k = 0; k < zoneUI.Length && k < zoneUIOf.Length; ++k)
                    if (zoneUI[k] != null) zoneUI[k].SetActive(zoneUIOf[k] == zone);
        }

        void Fade(int what, float from, float to)
        {
            fadeWhat = what; fadeFrom = from; fadeTo = to; fadeStart = Time.time; fading = true;
            SetAlpha(from);
        }

        void SetAlpha(float a)
        {
            if (fadeWhat == 1) { if (loadingGroup != null) loadingGroup.alpha = a; return; }
            if (screenRenderers == null) return;
            foreach (Renderer r in screenRenderers)
            {
                if (r == null) continue;
                Color c = r.material.color;
                c.a = a;
                r.material.color = c;
            }
        }

        void ApplyLook(int z)
        {
            if (skyboxes != null && z < skyboxes.Length && skyboxes[z] != null) RenderSettings.skybox = skyboxes[z];
            if (fogOn != null && z < fogOn.Length)
            {
                RenderSettings.fog = fogOn[z];
                if (fogColors != null && z < fogColors.Length) RenderSettings.fogColor = fogColors[z];
                if (fogStart != null && z < fogStart.Length) RenderSettings.fogStartDistance = fogStart[z];
                if (fogEnd != null && z < fogEnd.Length) RenderSettings.fogEndDistance = fogEnd[z];
            }
            if (ambientSky != null && z < ambientSky.Length) RenderSettings.ambientSkyColor = ambientSky[z];
            if (ambientEquator != null && z < ambientEquator.Length) RenderSettings.ambientEquatorColor = ambientEquator[z];
            if (ambientGround != null && z < ambientGround.Length) RenderSettings.ambientGroundColor = ambientGround[z];
        }

        void Update()
        {
            if (screen != null && screen.activeSelf)
            {
                VRCPlayerApi me = Networking.LocalPlayer;
                if (me != null)
                {
                    VRCPlayerApi.TrackingData h = me.GetTrackingData(VRCPlayerApi.TrackingDataType.Head);
                    screen.transform.SetPositionAndRotation(h.position, h.rotation);
                }
            }
            if (!fading) return;
            float len = fadeWhat == 1 ? artFadeSeconds : fadeSeconds;
            float t = len > 0f ? (Time.time - fadeStart) / len : 1f;
            if (t >= 1f) { t = 1f; fading = false; }
            SetAlpha(Mathf.Lerp(fadeFrom, fadeTo, t));
        }
    }
}
#endif
