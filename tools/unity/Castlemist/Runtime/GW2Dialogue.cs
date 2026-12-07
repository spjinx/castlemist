// castlemist: a GW2 NPC's dialogue (2026-10-26): Interact opens a floating panel above the NPC (local to
// the player who talks), the NPC's name and line over a scrolling list of the reply options; a reply
// goes to another node, or closes the panel (GW2's "talk end" options). The panel turns to face the
// player and closes when they walk off. The importer's Dialogues.cs fills the nodes from the GW2 wiki's
// transcriptions (the game's dialogue trees are server-side).
//   nodes:   lines[n] the NPC's line; optionStart[n] / optionCount[n] its replies in options
//   replies: options[k] the text, optionNext[k] the node it opens (-1 closes), optionEnd[k] the end icon
// 2026-11-03: optionTarget[k] (optional, may be shorter or hold nulls): a behaviour sent "_Summon" when the
// reply is picked (the Lunatic Boatmaster's portal doors, GW2PortalDoor), shown with GW2's "yes" icon.
// 2026-11-03 (the user: "pop up as a floating menu that is dampened in front of the player"): followPlayer floats
// the open panel followDistance in front of the player's head, a little below their eyes, easing after it
// (damping per second) as they look around; it still closes past closeDistance from the NPC.
// 2026-11-03 (the user: "because of the way the menu is and how it's dampened i can't actually select anything"):
// it no longer chases every turn of the head (the reply under the pointer moved with it). It stays where it opened
// and only glides back in front once the player looks recenterAngle degrees away or moves recenterDistance off.
// 2026-11-09 (the user: "this will gray out the lunatic boatmaster options but have them still be visible"):
// optionLock[k] (optional, -1 or missing: none) ties a reply to a zone of access (GW2ZoneAccess); while that zone is
// closed the reply stays listed, greyed (lockedAlpha) and not clickable, and picking it does nothing.

#if CASTLEMIST_VRC
using UdonSharp;
using UnityEngine;
using UnityEngine.UI;
using VRC.SDKBase;

namespace Castlemist
{
    [UdonBehaviourSyncMode(BehaviourSyncMode.None)]
    public class GW2Dialogue : UdonSharpBehaviour
    {
        public string speaker;
        public string[] lines;
        public int[] optionStart;
        public int[] optionCount;
        public string[] options;
        public int[] optionNext;
        public bool[] optionEnd;
        public UdonSharpBehaviour[] optionTarget;
        public int[] optionLock;
        public GW2ZoneAccess access;
        public float lockedAlpha = 0.35f;

        public GameObject panel;           // the world-space canvas, off until talked to
        public Text speakerText, lineText;
        public GameObject[] rows;          // reply buttons (up to 10), shown per node
        public Text[] rowTexts;
        public GameObject[] rowEndIcons, rowMoreIcons;
        public GameObject[] rowYesIcons;   // optional
        public ScrollRect scroll;
        public float closeDistance = 7f;
        public bool followPlayer = true;
        public float followDistance = 1.1f, followDrop = 0.18f, followScale = 0.0011f, damping = 4f;
        public float recenterAngle = 50f, recenterDistance = 0.6f;

        bool gliding;
        Vector3 glideTo;
        Quaternion glideRot;

        int node;
        int seenVersion = -1;

        void Start() { if (panel != null) panel.SetActive(false); }

        public override void Interact() { Open(0); }

        void Open(int n)
        {
            if (lines == null || n < 0 || n >= lines.Length || panel == null) { _Close(); return; }
            bool wasOpen = panel.activeSelf;
            node = n;
            if (speakerText != null) speakerText.text = speaker;
            if (lineText != null) lineText.text = lines[n];
            int start = optionStart[n], count = optionCount[n];
            for (int i = 0; i < rows.Length; ++i)
            {
                bool on = i < count;
                rows[i].SetActive(on);
                if (!on) continue;
                rowTexts[i].text = options[start + i];
                bool locked = Locked(start + i);
                Color c = rowTexts[i].color;
                c.a = locked ? lockedAlpha : 1f;
                rowTexts[i].color = c;
                Button b = rows[i].GetComponent<Button>();
                if (b != null) b.interactable = !locked;
                bool yes = Target(start + i) != null;
                bool end = optionEnd[start + i] && !yes;
                if (rowEndIcons[i] != null) rowEndIcons[i].SetActive(end);
                if (rowMoreIcons[i] != null) rowMoreIcons[i].SetActive(!end && !yes);
                if (rowYesIcons != null && i < rowYesIcons.Length && rowYesIcons[i] != null) rowYesIcons[i].SetActive(yes);
            }
            if (access != null) seenVersion = access.Version();
            panel.SetActive(true);
            if (scroll != null) scroll.verticalNormalizedPosition = 1f;
            if (followPlayer && !wasOpen) Follow(1f);
            else if (!followPlayer) Face();
            if (!wasOpen) SendCustomEventDelayedSeconds(nameof(_Check), 0.25f);
        }

        void Pick(int i)
        {
            if (lines == null || node >= optionCount.Length || i >= optionCount[node]) return;
            int k = optionStart[node] + i;
            if (Locked(k)) return;
            UdonSharpBehaviour target = Target(k);
            if (target != null) target.SendCustomEvent("_Summon");
            int next = optionNext[k];
            if (next < 0) _Close();
            else Open(next);
        }

        bool Locked(int k)
        {
            if (access == null || optionLock == null || k >= optionLock.Length) return false;
            return !access.IsOpen(optionLock[k]);
        }

        UdonSharpBehaviour Target(int k) { return optionTarget != null && k < optionTarget.Length ? optionTarget[k] : null; }

        public void _O0() { Pick(0); }
        public void _O1() { Pick(1); }
        public void _O2() { Pick(2); }
        public void _O3() { Pick(3); }
        public void _O4() { Pick(4); }
        public void _O5() { Pick(5); }
        public void _O6() { Pick(6); }
        public void _O7() { Pick(7); }
        public void _O8() { Pick(8); }
        public void _O9() { Pick(9); }

        public void _Close() { if (panel != null) panel.SetActive(false); }

        /// While open: turned to the player, closed past closeDistance.
        public void _Check()
        {
            if (panel == null || !panel.activeSelf) return;
            VRCPlayerApi p = Networking.LocalPlayer;
            if (p == null) return;
            if (Vector3.Distance(p.GetPosition(), transform.position) > closeDistance) { _Close(); return; }
            if (!followPlayer) Face();
            if (access != null && access.Version() != seenVersion) Open(node);   // a zone opened or closed meanwhile
            SendCustomEventDelayedSeconds(nameof(_Check), 0.25f);
        }

        void Update()
        {
            if (followPlayer && panel != null && panel.activeSelf) Follow(1f - Mathf.Exp(-damping * Time.deltaTime));
        }

        /// t 1 (opening): the panel jumps in front of the player's head. Otherwise it stays put until the player
        /// looks recenterAngle away from it or its distance drifts recenterDistance off, then eases (t per frame)
        /// back in front and stops there.
        void Follow(float t)
        {
            VRCPlayerApi p = Networking.LocalPlayer;
            if (p == null) return;
            VRCPlayerApi.TrackingData head = p.GetTrackingData(VRCPlayerApi.TrackingDataType.Head);
            Vector3 fwd = head.rotation * Vector3.forward;
            fwd.y = 0f;
            if (fwd.sqrMagnitude < 1e-4f) return;
            fwd.Normalize();
            Transform pt = panel.transform;
            Vector3 target = head.position + fwd * followDistance - Vector3.up * followDrop;
            if (t >= 1f)
            {
                Vector3 ps = pt.parent != null ? pt.parent.lossyScale : Vector3.one;
                pt.localScale = new Vector3(followScale / ps.x, followScale / ps.y, followScale / ps.z);
                pt.position = target;
                pt.rotation = Quaternion.LookRotation(fwd, Vector3.up);
                gliding = false;
                return;
            }
            if (!gliding)
            {
                Vector3 toPanel = pt.position - head.position;
                toPanel.y = 0f;
                float off = Vector3.Angle(fwd, toPanel);
                float drift = Mathf.Abs(toPanel.magnitude - followDistance);
                if (off < recenterAngle && drift < recenterDistance) return;   // still in view: hold still
                gliding = true;
                glideTo = target;
                glideRot = Quaternion.LookRotation(fwd, Vector3.up);
            }
            pt.position = Vector3.Lerp(pt.position, glideTo, t);
            pt.rotation = Quaternion.Slerp(pt.rotation, glideRot, t);
            if (Vector3.Distance(pt.position, glideTo) < 0.02f) gliding = false;
        }

        void Face()
        {
            VRCPlayerApi p = Networking.LocalPlayer;
            if (p == null) return;
            Vector3 head = p.GetTrackingData(VRCPlayerApi.TrackingDataType.Head).position;
            Vector3 d = panel.transform.position - head;
            d.y = 0f;
            if (d.sqrMagnitude > 1e-4f) panel.transform.rotation = Quaternion.LookRotation(d.normalized, Vector3.up);
        }
    }
}
#endif
