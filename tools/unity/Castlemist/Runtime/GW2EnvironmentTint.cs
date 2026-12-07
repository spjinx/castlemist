// castlemist: GM colour controls for the map's own atmosphere (2026-11-25, the user: "i'd like to be able to change the
// color of the haze, directional light, etc ... if we're doing fog colors").
//
// Three groups, each an RGB tint (sliders 0..1, white = the map's own colour) and a strength (slider 0..1 = x0 .. x
// strengthMax, the middle = x1): the GW2 haze volume (colours and _Amount), the Sun (colour and intensity) and the
// ambient light (the Trilight and the Light Volumes' tint). They are handed to GW2DayNight (sunTint / sunScale,
// ambientTint / ambientScale, hazeTint / hazeScale) and multiply whatever the day / night clock sets, so the clock and
// the time-of-day slider keep working under a tint. _Reset puts everything back to the map's look.
//
// Synced (Manual). Only a GM (the GMMenu's PlayerPermissions, level >= minPermission; instance owner / master without
// the GMMenu) changes them; for anyone else the sliders snap back.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.Manual)]
    public class GW2EnvironmentTint : UdonSharpBehaviour
    {
        public GW2DayNight dayNight;
        public int minPermission = 2;      // GMMenu: 1 facilitator, 2 GM
#if CASTLEMIST_GMMENU
        public Sylan.GMMenu.PlayerPermissions permissions;
#endif
        [Header("Controls (sliders 0..1)")]
        public Slider hazeRed, hazeGreen, hazeBlue, hazeStrength;
        public Slider sunRed, sunGreen, sunBlue, sunStrength;
        public Slider ambientRed, ambientGreen, ambientBlue, ambientStrength;
        public Text hazeLabel, sunLabel, ambientLabel, status;
        public float strengthMax = 2f;

        [UdonSynced] Color haze = Color.white, sun = Color.white, ambient = Color.white;
        [UdonSynced] float hazeK = 1f, sunK = 1f, ambientK = 1f;

        bool restoring, pushQueued, sendQueued;

        void Start()
        {
            ShowSliders();
            Refresh();
            Push();
        }

        bool Allowed()
        {
#if CASTLEMIST_GMMENU
            return permissions == null || permissions.getPermissionLevel() >= minPermission;
#else
            VRCPlayerApi me = Networking.LocalPlayer;
            return me != null && (me.isInstanceOwner || me.isMaster);
#endif
        }

        void Take() { if (!Networking.IsOwner(gameObject)) Networking.SetOwner(Networking.LocalPlayer, gameObject); }

        void Deny() { if (status != null) status.text = "Only GMs can change the haze and light."; }

        // ---- UI events -----------------------------------------------------------------------------------------

        public void _OnSlider()
        {
            if (restoring) return;
            if (!Allowed()) { ShowSliders(); Deny(); return; }
            Take();
            haze = Read(hazeRed, hazeGreen, hazeBlue, haze); hazeK = ReadK(hazeStrength, hazeK);
            sun = Read(sunRed, sunGreen, sunBlue, sun); sunK = ReadK(sunStrength, sunK);
            ambient = Read(ambientRed, ambientGreen, ambientBlue, ambient); ambientK = ReadK(ambientStrength, ambientK);
            Refresh();
            // light volumes re-upload on every Apply: at most ten a second while dragging, and one sync after the drag
            if (!pushQueued) { pushQueued = true; SendCustomEventDelayedSeconds(nameof(_Push), 0.1f); }
            if (!sendQueued) { sendQueued = true; SendCustomEventDelayedSeconds(nameof(_Send), 0.3f); }
        }

        public void _Reset()
        {
            if (!Allowed()) { Deny(); return; }
            Take();
            haze = Color.white; sun = Color.white; ambient = Color.white;
            hazeK = 1f; sunK = 1f; ambientK = 1f;
            ShowSliders();
            Refresh();
            Push();
            RequestSerialization();
        }

        public void _Push() { pushQueued = false; Push(); }

        public void _Send() { sendQueued = false; if (Networking.IsOwner(gameObject)) RequestSerialization(); }

        public override void OnDeserialization()
        {
            ShowSliders();
            Refresh();
            Push();
        }

        // ---- apply ---------------------------------------------------------------------------------------------

        void Push()
        {
            if (dayNight == null) return;
            dayNight.hazeTint = haze; dayNight.hazeScale = hazeK;
            dayNight.sunTint = sun; dayNight.sunScale = sunK;
            dayNight.ambientTint = ambient; dayNight.ambientScale = ambientK;
            dayNight.Apply(dayNight.Weight());
        }

        Color Read(Slider r, Slider g, Slider b, Color c)
        {
            if (r != null) c.r = r.value;
            if (g != null) c.g = g.value;
            if (b != null) c.b = b.value;
            c.a = 1f;
            return c;
        }

        float ReadK(Slider s, float k) { return s != null ? s.value * strengthMax : k; }

        void Show(Slider r, Slider g, Slider b, Slider k, Color c, float kv)
        {
            if (r != null) r.value = c.r;
            if (g != null) g.value = c.g;
            if (b != null) b.value = c.b;
            if (k != null) k.value = strengthMax > 0f ? kv / strengthMax : 0f;
        }

        void ShowSliders()
        {
            restoring = true;
            Show(hazeRed, hazeGreen, hazeBlue, hazeStrength, haze, hazeK);
            Show(sunRed, sunGreen, sunBlue, sunStrength, sun, sunK);
            Show(ambientRed, ambientGreen, ambientBlue, ambientStrength, ambient, ambientK);
            restoring = false;
        }

        string Describe(string what, Color c, float k)
        {
            return what + ": " + Mathf.RoundToInt(c.r * 255f) + ", " + Mathf.RoundToInt(c.g * 255f) + ", " + Mathf.RoundToInt(c.b * 255f) +
                   "  x" + k.ToString("0.00");
        }

        void Refresh()
        {
            if (hazeLabel != null) hazeLabel.text = Describe("Haze", haze, hazeK);
            if (sunLabel != null) sunLabel.text = Describe("Sun", sun, sunK);
            if (ambientLabel != null) ambientLabel.text = Describe("Ambient light", ambient, ambientK);
            bool plain = haze == Color.white && sun == Color.white && ambient == Color.white && hazeK == 1f && sunK == 1f && ambientK == 1f;
            if (status != null) status.text = plain ? "The map's own haze and light." : "Tinted for everyone in the instance.";
        }
    }
}
#endif
