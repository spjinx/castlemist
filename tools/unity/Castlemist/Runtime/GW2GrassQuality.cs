#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;
using VRC.Udon;
using VRC.SDK3.Persistence;
using VRC.SDKBase;

namespace Castlemist
{
    // Optional RED_SIM integration through its public Udon variables; no package assembly dependency.
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2GrassQuality : UdonSharpBehaviour
    {
        public UdonBehaviour[] managers;
        public int[] densityDivisors;
        public bool[] managerTrails;
        // Explicit material variants keep runtime trail changes from relying on stripped keywords.
        // Each variant retains its own manager's surface mask reference.
        public Material[] standardMaterials;
        public Material[] noTrailMaterials;
        public Text label;
        public string playerDataKey = "castlemist.grassQuality";
        public int quality = 2;
        public bool foliageEnabled = true;
        public bool trailsAvailable = true;
        void Start()
        {
            // Menus may start after OnPlayerRestored has already fired while their panel was hidden.
            VRCPlayerApi player = Networking.LocalPlayer;
            int saved;
            if (player != null && PlayerData.TryGetInt(player, playerDataKey, out saved)) quality = Mathf.Clamp(saved, 0, 3);
            Apply();
        }
        public override void OnPlayerRestored(VRCPlayerApi player)
        {
            if (!player.isLocal) return;
            int saved;
            if (PlayerData.TryGetInt(player, playerDataKey, out saved)) quality = Mathf.Clamp(saved, 0, 3);
            Apply();
        }
        public void _Off() { Select(0); }
        public void _Low() { Select(1); }
        public void _Balanced() { Select(2); }
        public void _High() { Select(3); }
        void Select(int value)
        {
            quality = value;
            PlayerData.SetInt(playerDataKey, quality);
            Apply();
        }
        public void SetFoliageEnabled(bool value) { foliageEnabled = value; Apply(); }
        void Apply()
        {
            quality = Mathf.Clamp(quality, 0, 3);
            int amount = 0;
            float distance = 75f;
            string name = "Off";
            if (quality == 1) { amount = 3; distance = 40f; name = "Low"; }
            if (quality == 2) { amount = 8; distance = 75f; name = "Balanced"; }
            if (quality == 3) { amount = 12; distance = 90f; name = "High"; }
            if (!foliageEnabled) amount = 0;
            if (managers != null)
                for (int i = 0; i < managers.Length; i++)
                {
                    UdonBehaviour manager = managers[i];
                    if (manager == null) continue;
                    int divisor = densityDivisors != null && i < densityDivisors.Length ? Mathf.Max(1, densityDivisors[i]) : 1;
                    int managerAmount = amount > 0 ? Mathf.Max(1, amount / divisor) : 0;
                    bool canTrail = managerTrails == null || i >= managerTrails.Length || managerTrails[i];
                    bool trail = foliageEnabled && quality >= 2 && trailsAvailable && canTrail;
                    Material selected = null;
                    if (trail && standardMaterials != null && i < standardMaterials.Length) selected = standardMaterials[i];
                    if (!trail && noTrailMaterials != null && i < noTrailMaterials.Length) selected = noTrailMaterials[i];
                    if (selected != null) manager.SetProgramVariable("ParticleMaterial", selected);
                    manager.SetProgramVariable("DrawAmount", managerAmount);
                    manager.SetProgramVariable("DrawDistance", distance);
                    manager.SetProgramVariable("EnableTrail", trail);
                    // Off also stops mask-camera updates; zero draw batches alone only skips drawing.
                    manager.enabled = managerAmount > 0;
                }
            if (label != null) label.text = "Grass quality: " + name + (foliageEnabled ? "" : " (Foliage off)");
        }
    }
}
#endif
