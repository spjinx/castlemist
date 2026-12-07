// castlemist: GM controls for RED_SIM's GPU Rain, GPU snow (GPU Particle Volumes) and VRCLV Volumetric Fog
// (2026-12-01, the user: "you didn't add any options to change the fog, rain, snow, weather").
//
// The RED_SIM managers are referenced as plain UdonBehaviours and driven through their program variables, so this
// script compiles without those packages:
//   rain   WeatherIntensity 0..1 (the rain manager scales its density by it; RED_SIM's Weather Controller writes
//          the same variable, so `autoWeather` (its GameObject) is switched off while the GM sets the rain by hand)
//   fog    WeatherIntensity 0..1 (the whole fog fades), Bottom/TopDensity, Bottom/TopColor + MarkFogSettingsDirty
//   snow   the snow renderer on/off and its material's _VisibleAmount
// When the Weather Controller also drives the fog (autoDrivesFog), automatic weather leaves the fog's fade to it and
// the Haze button first takes the weather off automatic.
// Synced (Manual): auto, rain, snow, fogOn, fogDensity, fogColor. Only a GM changes them (GMMenu PlayerPermissions,
// level >= minPermission; instance owner / master without the GMMenu). Everything blends over `blendSeconds`.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;
using VRC.SDKBase;
using VRC.Udon;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.Manual)]
    public class GW2Weather : UdonSharpBehaviour
    {
        public UdonBehaviour rainManager, fogManager;
        public GameObject autoWeather;      // RED_SIM Weather Controller: active = automatic weather
        public bool autoDrivesFog;          // the Weather Controller has the fog manager assigned: on automatic it fades the fog itself
        public Renderer snowRenderer;
        public int minPermission = 2;       // GMMenu: 1 facilitator, 2 GM
#if CASTLEMIST_GMMENU
        public Sylan.GMMenu.PlayerPermissions permissions;
#endif
        public float blendSeconds = 6f;
        public float densityRange = 6f;     // the density slider runs from 1 / range to range times the scene's own
        [Header("Controls (sliders 0..1)")]
        public Slider rainSlider, snowSlider, densitySlider, redSlider, greenSlider, blueSlider;
        public Text autoLabel, rainLabel, snowLabel, fogLabel, densityLabel, colorLabel, status;
        public Image swatch;

        [UdonSynced] bool auto = true;
        [UdonSynced] float rain;
        [UdonSynced] float snow;
        [UdonSynced] bool fogOn = true;
        [UdonSynced] float fogDensity = 0.5f;                       // slider value; 0.5 = the scene's own
        [UdonSynced] Color fogColor = new Color(0.30f, 0.36f, 0.46f, 1f);

        float curRain, curSnow, curFog = 1f, curDensity = 0.5f; Color curColor;
        float shownRain = -1f, shownSnow = -1f, shownFog = -1f, shownDensity = -1f; Color shownColor;
        float baseBottom = 0.004f, baseTop = 0.0015f;
        bool restoring, saveQueued, started;
        Material snowMat;
        VRCPlayerApi me;

        void Start()
        {
            me = Networking.LocalPlayer;
            if (fogManager != null)
            {
                baseBottom = (float)fogManager.GetProgramVariable("BottomDensity");
                baseTop = (float)fogManager.GetProgramVariable("TopDensity");
            }
            if (snowRenderer != null) snowMat = snowRenderer.material;
            curRain = auto ? 0f : rain; curSnow = snow; curFog = fogOn ? 1f : 0f; curDensity = fogDensity; curColor = fogColor;
            started = true;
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

        public void _Auto() { if (!Begin()) return; auto = !auto; if (auto) snow = 0f; Commit(); }
        public void _Clear() { Set(0f, 0f); }
        public void _Drizzle() { Set(0.17f, 0f); }
        public void _Rain() { Set(0.5f, 0f); }
        public void _Storm() { Set(1f, 0f); }
        public void _Snow() { Set(0f, 0.6f); }
        public void _Blizzard() { Set(0f, 1f); }
        public void _FogToggle() { if (!Begin()) return; if (auto && autoDrivesFog) { auto = false; fogOn = true; } else fogOn = !fogOn; Commit(); }
        public void _FogReset() { if (!Begin()) return; fogOn = true; fogDensity = 0.5f; fogColor = new Color(0.30f, 0.36f, 0.46f, 1f); Commit(); }

        void Set(float r, float s) { if (!Begin()) return; auto = false; rain = r; snow = s; Commit(); }

        bool Begin()
        {
            if (!Allowed()) { if (status != null) status.text = "Only GMs can change the weather."; ShowSliders(); return false; }
            if (!Networking.IsOwner(gameObject)) Networking.SetOwner(Networking.LocalPlayer, gameObject);
            return true;
        }

        void Commit() { RequestSerialization(); ShowSliders(); Refresh(); }

        public void _OnSlider()
        {
            if (restoring) return;
            if (!Begin()) return;
            float r = rainSlider != null ? rainSlider.value : rain, s = snowSlider != null ? snowSlider.value : snow;
            if (r != rain || s != snow) auto = false;   // touching rain or snow takes the weather off automatic
            rain = r; snow = s;
            if (densitySlider != null) fogDensity = densitySlider.value;
            if (redSlider != null) fogColor.r = redSlider.value;
            if (greenSlider != null) fogColor.g = greenSlider.value;
            if (blueSlider != null) fogColor.b = blueSlider.value;
            Refresh();
            if (!saveQueued) { saveQueued = true; SendCustomEventDelayedSeconds(nameof(_Send), 0.3f); }
        }

        public void _Send() { saveQueued = false; if (Networking.IsOwner(gameObject)) RequestSerialization(); }

        public override void OnDeserialization() { ShowSliders(); Refresh(); }

        // ---- apply ---------------------------------------------------------------------------------------------

        void Update()
        {
            if (!started) return;
            float step = blendSeconds > 0f ? Time.deltaTime / blendSeconds : 1f;
            if (autoWeather != null && autoWeather.activeSelf != auto) autoWeather.SetActive(auto);
            curSnow = Mathf.MoveTowards(curSnow, snow, step);
            curFog = Mathf.MoveTowards(curFog, fogOn ? 1f : 0f, step);
            curDensity = Mathf.MoveTowards(curDensity, fogDensity, step);
            curColor = Vector4.MoveTowards(curColor, fogColor, step);

            if (!auto)
            {
                curRain = Mathf.MoveTowards(curRain, rain, step);
                if (curRain != shownRain && rainManager != null) { rainManager.SetProgramVariable("WeatherIntensity", curRain); shownRain = curRain; }
            }
            else shownRain = -1f;   // the Weather Controller owns the rain; write again when the GM takes over

            if (curSnow != shownSnow && snowRenderer != null)
            {
                bool show = curSnow > 0.004f;
                if (snowRenderer.enabled != show) snowRenderer.enabled = show;
                if (snowMat != null) snowMat.SetFloat("_VisibleAmount", curSnow);
                shownSnow = curSnow;
            }
            if (fogManager == null) return;
            if (auto && autoDrivesFog) shownFog = -1f;   // the Weather Controller owns the fog's fade; write again when the GM takes over
            else if (curFog != shownFog) { fogManager.SetProgramVariable("WeatherIntensity", curFog); shownFog = curFog; }
            if (curDensity != shownDensity || curColor != shownColor)
            {
                float k = Mathf.Pow(Mathf.Max(densityRange, 1.01f), curDensity * 2f - 1f);
                fogManager.SetProgramVariable("BottomDensity", baseBottom * k);
                fogManager.SetProgramVariable("TopDensity", baseTop * k);
                fogManager.SetProgramVariable("BottomColor", curColor);
                fogManager.SetProgramVariable("TopColor", curColor);
                fogManager.SendCustomEvent("MarkFogSettingsDirty");
                shownDensity = curDensity; shownColor = curColor;
            }
        }

        // ---- UI ------------------------------------------------------------------------------------------------

        void ShowSliders()
        {
            restoring = true;
            if (rainSlider != null) rainSlider.value = rain;
            if (snowSlider != null) snowSlider.value = snow;
            if (densitySlider != null) densitySlider.value = fogDensity;
            if (redSlider != null) redSlider.value = fogColor.r;
            if (greenSlider != null) greenSlider.value = fogColor.g;
            if (blueSlider != null) blueSlider.value = fogColor.b;
            restoring = false;
        }

        void Refresh()
        {
            if (autoLabel != null) autoLabel.text = auto ? "Auto weather: On" : "Auto weather: Off";
            if (rainLabel != null) rainLabel.text = auto ? "Rain: automatic" : "Rain: " + Mathf.RoundToInt(rain * 100f) + "%";
            if (snowLabel != null) snowLabel.text = "Snow: " + Mathf.RoundToInt(snow * 100f) + "%";
            if (fogLabel != null) fogLabel.text = auto && autoDrivesFog ? "Haze: automatic" : fogOn ? "Haze: On" : "Haze: Off";
            if (densityLabel != null) densityLabel.text = "Haze density: x" + Mathf.Pow(Mathf.Max(densityRange, 1.01f), fogDensity * 2f - 1f).ToString("0.00");
            if (colorLabel != null) colorLabel.text = "Haze colour: " + Mathf.RoundToInt(fogColor.r * 255f) + ", " + Mathf.RoundToInt(fogColor.g * 255f) + ", " + Mathf.RoundToInt(fogColor.b * 255f);
            if (swatch != null) swatch.color = new Color(fogColor.r, fogColor.g, fogColor.b, 1f);
            if (status != null) status.text = auto ? "Weather changes by itself (clear, rain, heavy rain)." : "Weather is set by hand for everyone in the instance.";
        }
    }
}
#endif
