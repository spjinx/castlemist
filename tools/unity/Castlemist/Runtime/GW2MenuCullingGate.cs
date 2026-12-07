#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;
namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2MenuCullingGate : UdonSharpBehaviour
    {
        public Canvas menuCanvas;
        public RectMask2D[] masks;
        public CanvasGroup[] panels;
        public bool[] authoredEnabled;
        bool closedApplied;
        void Start() { Apply(); }
        void Update()
        {
            if (menuCanvas == null) return;
            if (!menuCanvas.enabled && closedApplied) return;
            Apply();
        }
        void Apply()
        {
            if (menuCanvas == null || masks == null || authoredEnabled == null || authoredEnabled.Length != masks.Length) return;
            bool open = menuCanvas.enabled;
            for (int i = 0; i < masks.Length; i++)
            {
                RectMask2D mask = masks[i];
                if (mask == null) continue;
                bool panelVisible = panels == null || i >= panels.Length || panels[i] == null || panels[i].alpha > .001f;
                bool show = open && panelVisible && authoredEnabled[i];
                if (mask.enabled != show) mask.enabled = show;
            }
            closedApplied = !open;
        }
        void OnDisable()
        {
            if (masks == null || authoredEnabled == null || authoredEnabled.Length != masks.Length) return;
            for (int i = 0; i < masks.Length; i++) if (masks[i] != null) masks[i].enabled = authoredEnabled[i];
            closedApplied = false;
        }
    }
}
#endif
