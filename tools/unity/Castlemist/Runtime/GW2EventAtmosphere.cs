// castlemist: event visibility for hunts and other events (2026-11-09, the user: "toggles for mochie fog and stuff
// like this to make visibility harsh in the labyrinth or otherwise for hunt-style events"). The GMMenu "Event" tab's
// buttons set it for the whole instance (synced); with hostOnly, only the instance owner or master may change it.
//   Fog       Clear / Mist / Dense / Blind: Unity's own distance fog drawn close (every Castlemist shader fogs), in
//             fogColor; Clear gives the zone its own fog back.
//   Darkness  the ambient light and the sun dimmed to `darkness` of themselves.
//   Effects   up to 8 screen effects (e.g. Mochie Screen FX fog spheres), each an object switched on for everyone;
//             names[k] labels its button.
// Zone travel and the day / night clock set the fog and ambient again whenever they apply a zone's look, so while
// anything is on this re-applies itself every `enforceSeconds`; turning everything off restores the zone's look once.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.Manual)]
    public class GW2EventAtmosphere : UdonSharpBehaviour
    {
        public bool hostOnly = true;
        public GW2ZoneTravel travel;            // the zone's own look, given back when everything is off
        public GW2DayNight[] clocks;            // and its day / night ambient
        public Color fogColor = new Color(0.035f, 0.04f, 0.035f);
        public float[] fogStart = { 0f, 6f, 2f, 0f };    // per level: Clear (unused), Mist, Dense, Blind
        public float[] fogEnd = { 0f, 70f, 28f, 10f };
        public string[] fogNames = { "Clear", "Mist", "Dense Fog", "Blind" };
        [Range(0f, 1f)] public float darkness = 0.12f;
        public GameObject[] effects;
        public string[] effectNames;
        public float enforceSeconds = 0.5f;

        public Text status;                     // the tab's "Fog: Dense  Darkness: On" line
        public Text[] fogButtons;               // per level, the button label (the current one is marked)
        public Text darkButton;
        public Text[] effectButtons;

        [UdonSynced] int fogLevel;
        [UdonSynced] bool dark;
        [UdonSynced] int effectMask;

        bool wasOn;
        float next;

        void Start() { Show(); }

        bool Allowed()
        {
            if (!hostOnly) return true;
            VRCPlayerApi me = Networking.LocalPlayer;
            return me != null && (me.isInstanceOwner || me.isMaster);
        }

        void Take()
        {
            Networking.SetOwner(Networking.LocalPlayer, gameObject);
        }

        void Changed()
        {
            RequestSerialization();
            Show();
        }

        public void _Fog0() { SetFog(0); }
        public void _Fog1() { SetFog(1); }
        public void _Fog2() { SetFog(2); }
        public void _Fog3() { SetFog(3); }

        void SetFog(int level)
        {
            if (!Allowed()) { Denied(); return; }
            Take(); fogLevel = level; Changed();
        }

        public void _Dark()
        {
            if (!Allowed()) { Denied(); return; }
            Take(); dark = !dark; Changed();
        }

        public void _E0() { Flip(0); }
        public void _E1() { Flip(1); }
        public void _E2() { Flip(2); }
        public void _E3() { Flip(3); }
        public void _E4() { Flip(4); }
        public void _E5() { Flip(5); }
        public void _E6() { Flip(6); }
        public void _E7() { Flip(7); }

        void Flip(int k)
        {
            if (!Allowed()) { Denied(); return; }
            Take(); effectMask ^= 1 << k; Changed();
        }

        /// Everything off (a button; also for the event's end).
        public void _AllOff()
        {
            if (!Allowed()) { Denied(); return; }
            Take(); fogLevel = 0; dark = false; effectMask = 0; Changed();
        }

        public override void OnDeserialization() { Show(); }

        void Denied()
        {
            if (status != null) status.text = "Only the instance owner (or master) can change event visibility.";
        }

        bool AnyOn() { return fogLevel > 0 || dark; }

        void Show()
        {
            if (effects != null)
                for (int k = 0; k < effects.Length; ++k)
                    if (effects[k] != null) effects[k].SetActive((effectMask & (1 << k)) != 0);
            if (AnyOn()) Enforce();
            else if (wasOn) Restore();
            wasOn = AnyOn();
            Labels();
        }

        void Update()
        {
            if (!AnyOn() || Time.time < next) return;
            next = Time.time + enforceSeconds;
            Enforce();
        }

        void Enforce()
        {
            if (fogLevel > 0 && fogLevel < fogEnd.Length)
            {
                RenderSettings.fog = true;
                RenderSettings.fogMode = FogMode.Linear;
                RenderSettings.fogColor = dark ? fogColor * 0.4f : fogColor;
                RenderSettings.fogStartDistance = fogStart[fogLevel];
                RenderSettings.fogEndDistance = fogEnd[fogLevel];
            }
            if (dark)
            {
                // from the zone's own values each time (never compounding): its clock's ambient and sun, else the
                // zone look's ambient
                Color sky = Color.gray, eq = Color.gray, gr = Color.gray;
                int z = travel != null ? travel.CurrentZone() : -1;
                if (travel != null && z >= 0)
                {
                    if (travel.ambientSky != null && z < travel.ambientSky.Length) sky = travel.ambientSky[z];
                    if (travel.ambientEquator != null && z < travel.ambientEquator.Length) eq = travel.ambientEquator[z];
                    if (travel.ambientGround != null && z < travel.ambientGround.Length) gr = travel.ambientGround[z];
                }
                Light sun = null;
                float sunI = 0f;
                if (clocks != null)
                    foreach (GW2DayNight c in clocks)
                    {
                        if (c == null || !c.gameObject.activeInHierarchy) continue;
                        float w = c.Weight();
                        if (c.trilight)
                        {
                            sky = Color.Lerp(c.skyNight, c.skyDay, w);
                            eq = Color.Lerp(c.equatorNight, c.equatorDay, w);
                            gr = Color.Lerp(c.groundNight, c.groundDay, w);
                        }
                        sun = c.sun;
                        sunI = Mathf.Lerp(c.sunNightIntensity, c.sunDayIntensity, w);
                    }
                RenderSettings.ambientSkyColor = sky * darkness;
                RenderSettings.ambientEquatorColor = eq * darkness;
                RenderSettings.ambientGroundColor = gr * darkness;
                if (sun != null) sun.intensity = sunI * darkness;
            }
        }

        /// The zone's own fog and ambient, and its clock's sun.
        void Restore()
        {
            if (travel != null) travel.ReapplyLook();
            if (clocks != null)
                foreach (GW2DayNight c in clocks)
                    if (c != null && c.gameObject.activeInHierarchy) c.Apply(c.Weight());
        }

        void Labels()
        {
            if (status != null)
                status.text = "Fog: " + (fogLevel < fogNames.Length ? fogNames[fogLevel] : "?") + "     Darkness: " + (dark ? "On" : "Off");
            if (fogButtons != null)
                for (int i = 0; i < fogButtons.Length && i < fogNames.Length; ++i)
                    if (fogButtons[i] != null) fogButtons[i].text = (i == fogLevel ? "> " : "") + fogNames[i] + (i == fogLevel ? " <" : "");
            if (darkButton != null) darkButton.text = "Darkness: " + (dark ? "On" : "Off");
            if (effectButtons != null)
                for (int k = 0; k < effectButtons.Length; ++k)
                    if (effectButtons[k] != null && effectNames != null && k < effectNames.Length)
                        effectButtons[k].text = effectNames[k] + ": " + ((effectMask & (1 << k)) != 0 ? "On" : "Off");
        }
    }
}
#endif
