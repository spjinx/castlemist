// castlemist: a local view-distance (camera far clip) slider for the GMMenu's options (2026-10-26).
// A near far clip culls everything beyond it, which is the cheap optimisation for a slow PC or Quest;
// a far one shows the whole map. The slider runs 0..1 on a log scale from minDistance to maxDistance
// (so the near end has fine control) and starts at the world's own far clip (the reference camera).
// Its onValueChanged calls _OnSlider. The choice is kept in VRChat player data across visits.
// 2026-11-20 (rings): with propsOnly the slider no longer moves the camera's far clip (which also cut the backdrop
// ridges and the sky cards); it sets every listed GW2CellSwitcher's far ring instead (props and proxies beyond it off,
// terrain, haze and backdrop still drawn). An optional second slider (detailSlider, _OnDetail) sets the real-prop ring
// (the switchers' nearDistance, detailMin..detailMax m) and, when shadowFollowsDetail, the sun's shadow distance
// (VRCQualitySettings.SetShadowDistance, the same value for every quality tier) to shadowShare of it: only real props
// near the player cast, the proxies never do.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;
using VRC.SDK3.Persistence;
using VRC.SDK3.Rendering;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2ViewDistance : UdonSharpBehaviour
    {
        public Slider slider;
        public Text label;                 // "View distance: 1.2 km"
        public float minDistance = 100f;
        public float maxDistance = 20000f;
        public string playerDataKey = "castlemist.viewDistanceMetres";
        public bool propsOnly;
        public float propsDefault = 500f;   // the far ring before a player picks one (2026-11-20 measurement: real 120 m, proxies to 400-500 m)
        public GW2CellSwitcher[] cellSwitchers;
        public GW2EffectBudget[] outerDistanceBudgets;
        public int lowestTransitionBudget = 64, defaultTransitionBudget = 128;
        public Slider detailSlider;
        public Text detailLabel;           // "Prop detail: 120 m"
        public float detailMin = 50f, detailMax = 250f, detailDefault = 120f;
        public string detailDataKey = "castlemist.propDetailMetres";
        public bool shadowFollowsDetail = true;
        public float shadowShare = 0.5f;

        float worldFar;
        bool restoring;
        bool saveQueued;
        float pendingView = -1f, pendingDetail = -1f;

        void Start()
        {
            worldFar = VRCCameraSettings.ScreenCamera.FarClipPlane;
            Show(propsOnly ? propsDefault : worldFar, false);
            if (detailSlider != null) ShowDetail(detailDefault);
            else if (propsOnly) ApplyDetail(detailDefault);   // no menu (e.g. a target scene): the rings still get their defaults
        }

        public override void OnPlayerRestored(VRCPlayerApi player)
        {
            if (!player.isLocal) return;
            float d;
            if (PlayerData.TryGetFloat(player, playerDataKey, out d) && d > 0f) Show(d, false);
            if (detailSlider != null && PlayerData.TryGetFloat(player, detailDataKey, out d) && d > 0f) ShowDetail(d);
        }

        // The Lowest button must reduce geometry as well as cosmetic effects.
        public void _LowestDistances()
        {
            if (cellSwitchers != null) foreach (GW2CellSwitcher c in cellSwitchers) if (c != null) c.SetTransitionBudget(lowestTransitionBudget);
            Show(minDistance, false);
            if (detailSlider != null) ShowDetail(detailMin); else ApplyDetail(detailMin);
            pendingView = minDistance; pendingDetail = detailMin; QueueSave();
        }
        public void _DefaultDistances()
        {
            if (cellSwitchers != null) foreach (GW2CellSwitcher c in cellSwitchers) if (c != null) c.SetTransitionBudget(defaultTransitionBudget);
            float d = propsOnly ? propsDefault : worldFar;
            Show(d, false);
            if (detailSlider != null) ShowDetail(detailDefault); else ApplyDetail(detailDefault);
            pendingView = d; pendingDetail = detailDefault; QueueSave();
        }

        public void _OnSlider()
        {
            if (restoring || slider == null) return;
            float d = minDistance * Mathf.Pow(maxDistance / minDistance, slider.value);
            Apply(d);
            pendingView = d; QueueSave();
        }

        /// Moves the slider to @p d (without saving) and applies it.
        void Show(float d, bool save)
        {
            d = Mathf.Clamp(d, minDistance, maxDistance);
            if (slider != null)
            {
                restoring = true;
                slider.value = Mathf.Log(d / minDistance) / Mathf.Log(maxDistance / minDistance);
                restoring = false;
            }
            Apply(d);
            if (save) PlayerData.SetFloat(playerDataKey, d);
        }

        public void _OnDetail()
        {
            if (restoring || detailSlider == null) return;
            float d = Mathf.Lerp(detailMin, detailMax, detailSlider.value);
            ApplyDetail(d);
            pendingDetail = d; QueueSave();
        }

        // 2026-11-24: one player-data write a second after the slider stops, not one per onValueChanged of a drag
        void QueueSave()
        {
            if (saveQueued) return;
            saveQueued = true;
            SendCustomEventDelayedSeconds(nameof(_Save), 1f);
        }

        public void _Save()
        {
            saveQueued = false;
            if (pendingView > 0f) PlayerData.SetFloat(playerDataKey, pendingView);
            if (pendingDetail > 0f) PlayerData.SetFloat(detailDataKey, pendingDetail);
            pendingView = -1f; pendingDetail = -1f;
        }

        void ShowDetail(float d)
        {
            d = Mathf.Clamp(d, detailMin, detailMax);
            restoring = true;
            detailSlider.value = (d - detailMin) / Mathf.Max(detailMax - detailMin, 1e-3f);
            restoring = false;
            ApplyDetail(d);
        }

        void ApplyDetail(float d)
        {
            if (cellSwitchers != null) foreach (GW2CellSwitcher s in cellSwitchers) if (s != null) s.SetNear(d);
            if (shadowFollowsDetail) { float sd = d * shadowShare; VRCQualitySettings.SetShadowDistance(sd, sd, sd, sd); }
            if (detailLabel != null) detailLabel.text = "Prop detail: " + Mathf.RoundToInt(d) + " m";
        }

        void Apply(float d)
        {
            if (propsOnly)
            {
                if (cellSwitchers != null) foreach (GW2CellSwitcher s in cellSwitchers) if (s != null) s.SetFar(d);
                if (outerDistanceBudgets != null) foreach (GW2EffectBudget budget in outerDistanceBudgets) if (budget != null) budget.SetDistance(d);
                if (label != null) label.text = "View distance: " + (d >= 1000f ? (d / 1000f).ToString("0.0") + " km" : Mathf.RoundToInt(d) + " m");
                return;
            }
            VRCCameraSettings.ScreenCamera.FarClipPlane = d;
            if (label != null) label.text = "View distance: " + (d >= 1000f ? (d / 1000f).ToString("0.0") + " km" : Mathf.RoundToInt(d) + " m");
        }
    }
}
#endif
