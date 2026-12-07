// castlemist: a GM-controlled Mochie Screen FX X fog for the whole instance (2026-11-24, the user: "use, configure, and
// shift mochie fog on the dm menu for its color, fade in/out, and range").
//
// fogRenderer is a cube with a Mochie "Screen FX X" material (fog on: _Fog 1 and the _FOG_ON keyword, global range
// large); while the fog shows it follows the local player's head, so the camera is always inside it. It rides on
// playerTracker (a head TrackingDataFollower) when that is set, else this script moves it in PostLateUpdate. Keep the
// cube big (50 m) and Mochie's _FogMinRange/_FogMaxRange huge: a 2 m cube that lags the head by a metre at noclip
// speed collapses the fog to a box on screen and strobes (2026-11-25, the user: "if you are going too fast, it will
// kill you"). The fog is
// `range` metres away at full strength and thins over the `fade` metres before that (Mochie's _FogRadius / _FogFade);
// `color` is its colour and opacity (_FogColor). Turning it on or off, and the presets, blend over `transition`
// seconds; slider drags blend over a quarter second.
//
// Synced (Manual): on, color, range, fade, transition. Only a GM (the GMMenu's PlayerPermissions, level >=
// minPermission; instance owner / master without the GMMenu) changes them; for anyone else the sliders snap back.
// The fog reads the camera depth texture: in VRChat that needs a shadowed directional light (the sun) or a depth
// renderer, so a player with Sun Shadows off may see it differently.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.Manual)]
    public class GW2MochieFog : UdonSharpBehaviour
    {
        public Renderer fogRenderer;
        public Transform playerTracker;    // fogRenderer is parented under it; null = follow the head here
        public int minPermission = 2;      // GMMenu: 1 facilitator, 2 GM
#if CASTLEMIST_GMMENU
        public Sylan.GMMenu.PlayerPermissions permissions;
#endif
        [Header("Controls (sliders 0..1)")]
        public Slider redSlider, greenSlider, blueSlider, opacitySlider, rangeSlider, fadeSlider, transitionSlider;
        public Text rangeLabel, fadeLabel, transitionLabel, opacityLabel, colorLabel, toggleLabel, status;
        public Image swatch;
        public float rangeMin = 2f, rangeMax = 400f;      // metres (log scale)
        public float fadeMax = 200f;                     // metres
        public float transitionMax = 30f;                // seconds
        [Header("Presets (_P0.._P7)")]
        public string[] presetNames;
        public Color[] presetColors;                     // rgb + opacity
        public float[] presetRanges, presetFades;

        [UdonSynced] bool on;
        [UdonSynced] Color color = new Color(0.55f, 0.58f, 0.62f, 0.85f);
        [UdonSynced] float range = 60f;
        [UdonSynced] float fade = 40f;
        [UdonSynced] float transition = 4f;
        [UdonSynced] float blend = 4f;                   // seconds this change blends over

        // what is shown now, and the blend toward the synced values
        Color curColor, fromColor; float curRange, fromRange, curFade, fromFade, curAlpha, fromAlpha;
        float blendStart, blendTime;
        bool blendActive = true, localDirty = true, localEnabled = true;
        bool restoring, saveQueued;
        Material mat;
        VRCPlayerApi me;

        void Start()
        {
            me = Networking.LocalPlayer;
            if (fogRenderer != null) mat = fogRenderer.material;
            curColor = color; curRange = range; curFade = fade; curAlpha = 0f;
            Begin(0f);
            ShowSliders();
            Refresh();
        }

        bool Allowed()
        {
#if CASTLEMIST_GMMENU
            return permissions == null || permissions.getPermissionLevel() >= minPermission;
#else
            return me != null && (me.isInstanceOwner || me.isMaster);
#endif
        }

        // ---- buttons -------------------------------------------------------------------------------------------

        public void _Toggle()
        {
            if (!Allowed()) { Deny(); return; }
            Take();
            on = !on;
            blend = transition;
            Commit();
        }

        public void _On() { if (!on) _Toggle(); }
        public void _Off() { if (on) _Toggle(); }

        public void _P0() { Preset(0); }
        public void _P1() { Preset(1); }
        public void _P2() { Preset(2); }
        public void _P3() { Preset(3); }
        public void _P4() { Preset(4); }
        public void _P5() { Preset(5); }
        public void _P6() { Preset(6); }
        public void _P7() { Preset(7); }

        void Preset(int k)
        {
            if (!Allowed()) { Deny(); return; }
            if (presetColors == null || k < 0 || k >= presetColors.Length) return;
            Take();
            color = presetColors[k];
            if (presetRanges != null && k < presetRanges.Length && presetRanges[k] > 0f) range = presetRanges[k];
            if (presetFades != null && k < presetFades.Length && presetFades[k] >= 0f) fade = presetFades[k];
            on = true;
            blend = transition;
            ShowSliders();
            Commit();
        }

        // ---- sliders -------------------------------------------------------------------------------------------

        public void _OnSlider()
        {
            if (restoring) return;
            if (!Allowed()) { ShowSliders(); Deny(); return; }
            Take();
            if (redSlider != null) color.r = redSlider.value;
            if (greenSlider != null) color.g = greenSlider.value;
            if (blueSlider != null) color.b = blueSlider.value;
            if (opacitySlider != null) color.a = opacitySlider.value;
            if (rangeSlider != null) range = rangeMin * Mathf.Pow(rangeMax / rangeMin, rangeSlider.value);
            if (fadeSlider != null) fade = fadeSlider.value * fadeMax;
            if (transitionSlider != null) transition = transitionSlider.value * transitionMax;
            blend = 0.25f;
            Begin(blend);
            Refresh();
            if (!saveQueued) { saveQueued = true; SendCustomEventDelayedSeconds(nameof(_Send), 0.3f); }
        }

        public void _Send() { saveQueued = false; if (Networking.IsOwner(gameObject)) RequestSerialization(); }

        void Take() { if (!Networking.IsOwner(gameObject)) Networking.SetOwner(Networking.LocalPlayer, gameObject); }

        void Commit() { RequestSerialization(); Begin(blend); Refresh(); }

        void Deny() { if (status != null) status.text = "Only GMs can change the fog."; }

        public override void OnDeserialization()
        {
            Begin(blend);
            ShowSliders();
            Refresh();
        }

        // ---- the blend -----------------------------------------------------------------------------------------

        void Begin(float seconds)
        {
            fromColor = curColor; fromRange = curRange; fromFade = curFade; fromAlpha = curAlpha;
            blendStart = Time.time;
            blendTime = Mathf.Max(seconds, 0f);
            blendActive = true; localDirty = true;
        }

        // Local rendering quality never changes the GM's synced fog settings.
        public void SetLocalEnabled(bool value)
        {
            if (localEnabled == value) return;
            localEnabled = value; localDirty = true;
        }
        void Update()
        {
            if (!blendActive && !localDirty) return;
            float t = blendTime <= 0f ? 1f : Mathf.Clamp01((Time.time - blendStart) / blendTime);
            float s = t * t * (3f - 2f * t);
            Color target = color;
            curColor = Color.Lerp(fromColor, new Color(target.r, target.g, target.b, 1f), s);
            curRange = Mathf.Lerp(fromRange, range, s);
            curFade = Mathf.Lerp(fromFade, fade, s);
            curAlpha = Mathf.Lerp(fromAlpha, on ? target.a : 0f, s);
            bool show = localEnabled && curAlpha > 0.002f;
            blendActive = t < 1f; localDirty = false;
            if (fogRenderer == null) return;
            if (fogRenderer.gameObject.activeSelf != show) fogRenderer.gameObject.SetActive(show);
            if (!show) return;
            if (mat != null)
            {
                mat.SetColor("_FogColor", new Color(curColor.r, curColor.g, curColor.b, curAlpha));
                mat.SetFloat("_FogRadius", curRange);
                mat.SetFloat("_FogFade", Mathf.Min(curFade, curRange));
            }
        }

        // after VRChat has posed the player this frame, so the cube never trails the camera
        public override void PostLateUpdate()
        {
            if (playerTracker != null || fogRenderer == null || !fogRenderer.gameObject.activeSelf || !Utilities.IsValid(me)) return;
            fogRenderer.transform.position = me.GetTrackingData(VRCPlayerApi.TrackingDataType.Head).position;
        }

        // ---- UI ------------------------------------------------------------------------------------------------

        void ShowSliders()
        {
            restoring = true;
            if (redSlider != null) redSlider.value = color.r;
            if (greenSlider != null) greenSlider.value = color.g;
            if (blueSlider != null) blueSlider.value = color.b;
            if (opacitySlider != null) opacitySlider.value = color.a;
            if (rangeSlider != null) rangeSlider.value = Mathf.Log(Mathf.Clamp(range, rangeMin, rangeMax) / rangeMin) / Mathf.Log(rangeMax / rangeMin);
            if (fadeSlider != null) fadeSlider.value = fadeMax > 0f ? fade / fadeMax : 0f;
            if (transitionSlider != null) transitionSlider.value = transitionMax > 0f ? transition / transitionMax : 0f;
            restoring = false;
        }

        void Refresh()
        {
            if (rangeLabel != null) rangeLabel.text = "Range: " + Mathf.RoundToInt(range) + " m";
            if (fadeLabel != null) fadeLabel.text = "Fade band: " + Mathf.RoundToInt(fade) + " m";
            if (transitionLabel != null) transitionLabel.text = "Fade in / out: " + transition.ToString("0.0") + " s";
            if (opacityLabel != null) opacityLabel.text = "Opacity: " + Mathf.RoundToInt(color.a * 100f) + "%";
            if (colorLabel != null) colorLabel.text = "Colour: " + Mathf.RoundToInt(color.r * 255f) + ", " + Mathf.RoundToInt(color.g * 255f) + ", " + Mathf.RoundToInt(color.b * 255f);
            if (swatch != null) swatch.color = new Color(color.r, color.g, color.b, 1f);
            if (toggleLabel != null) toggleLabel.text = on ? "Fog: On" : "Fog: Off";
            if (status != null) status.text = on ? "Fog is on for everyone in the instance." : "Fog is off.";
        }
    }
}
#endif
