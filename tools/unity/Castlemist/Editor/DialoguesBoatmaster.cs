// castlemist world import: the Lunatic Boatmaster talks and opens portal doors (2026-11-03, the user: "an
// interactable on him with his dialogue that asks if they want to teleport to another location ... straight
// from the wiki"; "portals that open as the guild wars 2 haunted doors next to him").
// The dialogue is the GW2 wiki's (wiki "Lunatic Boatmaster", current dialogue), as it runs inside Mad King's
// Labyrinth: "I'd like to return to the labyrinth" is unavailable there, the glider / mount talk is only there,
// and the lore branch is its "completed Routing the Rebel Rabble" side (the achievement-gated reply always
// shown). Lunatic Inquisition (no exported map) is left out. Ascent to Madness is not one of his: the game
// enters it through its own Haunted Door in Lion's Arch, so its reply opens that door's wiki dialogue.
// "I'd like to participate" raises a Haunted Door beside him (Runtime/GW2PortalDoor: a copy of the map's own
// door with HauntedDoors' controller) that opens onto a VRChat portal to that map's world (Worlds below, the
// user's uploads: an empty id leaves the door opening onto nothing). Built under "<env root>/GW2 Lunatic
// Boatmaster", beside the NpcImporter's placed model (an NPC reimport does not remove it; run again after
// moving him).

#if CASTLEMIST_UGUI   // 2026-12-19: needs Unity UI (com.unity.ugui); without it this file is left out so the package still compiles
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.Animations;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static partial class Dialogues
    {
        public const string BoatmasterRoot = "GW2 Lunatic Boatmaster";
        const string BoatmasterNpc = "Lunatic Boatmaster";

        // Prefab: a door model this map does not place, re-exported into it (gw2dat_cli model-folder, then the
        // NpcImporter's prefab); AnimFrom: a placed door model of this map whose controller and sounds it takes
        // (the same door rig: its clips carry the sound events).
        sealed class Destination { public string Name; public long Map; public long DoorModel; public string World; public string Prefab; public long AnimFrom; }

        // The VRChat world each door's portal opens (wrld_...): fill in once the map's world is uploaded.
        static readonly Destination[] Worlds =
        {
            new Destination { Name = "Mad King's Raceway", Map = 506539, DoorModel = 499261, World = "" },        // also Reaper's Rumble
            // 2026-11-03 (the user): the clock tower's own Haunted Door, "a door with a clock on it and gears": 1226119
            // (Gears, ClockDecal; wiki "Mad King's Clock Tower (Haunted Door)"), placed in Lion's Arch only. Re-exported
            // here (Lion's Arch's import cut its clock face out and it has no sound script of its own): the green
            // door's (499261: the same rig plus the clock parts) controller and sounds.
            new Destination { Name = "Mad King's Clock Tower", Map = 506739, DoorModel = 1226119, World = "",
                              Prefab = "NPCs/ClockTowerDoor/Clock Tower Door.prefab", AnimFrom = 499261 },
            new Destination { Name = "Ascent to Madness", Map = 506592, DoorModel = 648540, World = "wrld_cfac6a23-8d43-41ff-b88a-18d29d200559" },         // purple: the nearest to its Bloody Prince door
            new Destination { Name = "Lion's Arch", Map = 191000, DoorModel = 499261, World = "wrld_2b15f0e6-f626-48b7-a601-923b4b10e9dd" },
        };

        const float TalkReach = 8f;          // metres the "Talk" interact reaches
        const float DoorAside = 7f;          // metres to his right: clear of a charr and his staff
        static readonly Vector3 PortalAt = new Vector3(0f, 0.1f, 0.3f);   // door-local metres: in the opening

        static Npc BoatmasterTalk(Component raceway, Component clock, Component ascent, Component lionsArch)
        {
            Reply Yes(string text, Component door) { return new Reply { Text = text, Target = door }; }
            Reply More(string text, int next) { return new Reply { Text = text, Next = next, End = false }; }
            Reply End(string text) { return new Reply { Text = text }; }
            Reply Back() { return More("Tell me about something else.", 0); }
            const string Think = "Let me think about it.";
            return new Npc
            {
                Name = BoatmasterNpc,
                Nodes = new[]
                {
                    /* 0 */ new Node { Line = "What tickles your fancy? Want to dance the dance of combat in Lunatic Inquisition? Or something that requires dexterous skill, like the clock tower?",
                                       Replies = new[] { More("I'm interested in the raceway.", 1), More("I'm interested in the clock tower.", 2),
                                                         More("I'm interested in Reaper's Rumble.", 3), More("Ascent to Madness", 4),
                                                         More("Is it all right for me to use a glider or mount in the Labyrinth?", 5),
                                                         More("Can you tell me about Mad King Thorn's rule over the Mad Realm?", 8),
                                                         Yes("I want to leave the Mad King's realm.", lionsArch), End(Think) } },
                    /* 1 */ new Node { Line = "The Mad King's Raceway has been reopened to the public after 300 years. Challenge its brutal corners on your mount!",
                                       Replies = new[] { Yes("I'd like to participate.", raceway), Back(), End(Think) } },
                    /* 2 */ new Node { Line = "The clock tower! Good choice. You must be quick on your feet and able to jump. If you reach the top, you'll be rewarded. If you visit during maintenance, it'll be a little friendlier too.",
                                       Replies = new[] { Yes("I'd like to check out the Stopped Clock Tower. (Explorable)", clock),
                                                         Yes("I'll challenge the Mad King's Clock Tower. (Timed Activity)", clock), Back(), End(Think) } },
                    /* 3 */ new Node { Line = "Reaper's Rumble is for lovers of strategy. Grow your own army. Destroy the opposing team's base. Weapons will be provided to keep things sportsmanlike.",
                                       Replies = new[] { Yes("I'd like to participate.", raceway), Back() } },
                    /* 4 */ new Node { Line = "Touching the door brings images of the Mad King's Realm to your mind. Walking through will send you to fight the Mad King in the Mad King's Realm.",
                                       Replies = new[] { Yes("Open the door to Ascent to Madness.", ascent), End("Decline entering the Mad King's Realm.") } },
                    /* 5 */ new Node { Line = "Flying and the like used to be outlawed by royal decree, but it's been approved this year. I've heard Mad King Thorn is workshopping some new jokes involving falling. To one's death.",
                                       Replies = new[] { More("So I can go anywhere I like?", 6), End("Awesome. Watch how far I can go!") } },
                    /* 6 */ new Node { Line = "Don't get too excited. King Thorn doesn't appreciate visitors who try to skip outside his maze or leave tracks on the decorations. If you stray off the beaten path, you could end up as the beaten one.",
                                       Replies = new[] { More("How about something that floats, like a skimmer?", 7), End("I'll be sure to stay inside the boundaries.") } },
                    /* 7 */ new Node { Line = "It's technically allowed, but just between you and me, the Mad King is no fan of floating creatures. Some old grudge over a joke. Hover too high and you might provoke his anger.",
                                       Replies = new[] { End("Thanks for the warning.") } },
                    /* 8 */ new Node { Line = "I suppose you've shown you can help out around here. You know, this isn't the first time there's been a war in the Mad Realm.",
                                       Replies = new[] { More("Oh, really?", 9), End("I don't even want to hear about wars at this point.") } },
                    /* 9 */ new Node { Line = "When he first came to this place, the Mad King conquered all of its creatures and conscripted them for his armies.",
                                       Replies = new[] { More("What sort of creatures?", 10), End("Speaking of which, I hears some doors down there that need closing.") } },
                    /*10 */ new Node { Line = "The various armies of madness: candy-corn elementals, gargoyles, spiders, skeletons, other gargoyles. And that's just for starters.",
                                       Replies = new[] { End("Thanks. I'll make a record of your story."), End("I think I know less than before.") } },
                },
            };
        }

        [MenuItem("Castlemist/Lunatic Boatmaster (dialogue, portal doors)")]
        public static void BoatmasterMenu() { Debug.Log("CASTLEMIST " + Boatmaster()); }

        /// The placed Lunatic Boatmaster made talkable, his portal doors beside him; a one-line report.
        public static string Boatmaster()
        {
            GameObject env = ImmersiveLighting.EnvRoot();
            if (env == null) return "boatmaster: no GW2_<id>_Environment root in the open scene";
            Transform npc = env.transform.Find(NpcImporter.RootName + "/" + BoatmasterNpc);
            if (npc == null) return "boatmaster: no " + NpcImporter.RootName + "/" + BoatmasterNpc + " (Castlemist > Import NPC Model Folder)";
            string mapName = env.name.Replace("_Environment", "");
            GameObject mapRoot = env.scene.GetRootGameObjects().FirstOrDefault(g => g.name == mapName);
            if (mapRoot == null) return "boatmaster: no " + mapName + " root in the open scene";
            var made = new List<string>();
            if (!Demolishables.EnsurePrograms(made)) return "boatmaster: UdonSharp is not in this project";
            if (made.Count > 0) return "boatmaster: UdonSharp program assets made (" + string.Join(", ", made) + "): run again once UdonSharp has compiled";
            Type dlgType = SceneSetup.FindType("Castlemist.GW2Dialogue");
            Type doorType = SceneSetup.FindType("Castlemist.GW2PortalDoor");
            Type portalType = SceneSetup.FindType("VRC.SDK3.Components.VRCPortalMarker");
            if (dlgType == null || doorType == null) return "boatmaster: Castlemist.GW2Dialogue / GW2PortalDoor not compiled yet";
            string root = System.IO.Path.GetDirectoryName(env.scene.path).Replace('\\', '/');

            Transform old = env.transform.Find(BoatmasterRoot);
            if (old != null) Object.DestroyImmediate(old.gameObject);
            var group = new GameObject(BoatmasterRoot);
            group.transform.SetParent(env.transform, false);
            Physics.SyncTransforms();

            // The doors' spot: his right, on the ground, facing the way he does.
            Vector3 spot = npc.position + npc.right * DoorAside;
            float gy = WikiMaps.Ground(spot.x, spot.z);
            if (!float.IsNaN(gy) && Mathf.Abs(gy - npc.position.y) < 5f) spot.y = gy; else spot.y = npc.position.y;
            Quaternion facing = Quaternion.LookRotation(Vector3.ProjectOnPlane(npc.forward, Vector3.up).normalized, Vector3.up);

            var notes = new List<string>();
            var doors = new Component[Worlds.Length];
            for (int i = 0; i < Worlds.Length; ++i)
            {
                Destination d = Worlds[i];
                GameObject door;
                if (d.Prefab == null)
                {
                    GameObject template = mapRoot.GetComponentsInChildren<Transform>(true)
                        .Where(t => t.name.StartsWith(d.DoorModel + "_", StringComparison.Ordinal) && t.GetComponent<Animator>() != null)
                        .Select(t => t.gameObject).FirstOrDefault();
                    if (template == null) { notes.Add(d.Name + ": no placed " + d.DoorModel + " door to copy"); continue; }
                    // Copied beside the template (its map-root scale), then moved keeping its world scale (as HauntedDoors).
                    door = Object.Instantiate(template, template.transform.parent);
                }
                else
                {
                    var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(root + "/" + d.Prefab);
                    if (prefab == null) { notes.Add(d.Name + ": no " + root + "/" + d.Prefab + " (gw2dat_cli model-folder --file-id " + d.DoorModel + ", then the NPC importer)"); continue; }
                    door = (GameObject)PrefabUtility.InstantiatePrefab(prefab, group.transform);   // metres already (the importer's prefab)
                    door.transform.localScale = Vector3.one * mapRoot.transform.lossyScale.x;
                    // 2026-11-03: the parts the map's own AnimFrom door has off (its import hid its "distortion" plane,
                    // which drew as a dark 10 m slab) off on this one too; the NPC importer keeps every mesh.
                    GameObject placed = mapRoot.GetComponentsInChildren<Transform>(true)
                        .Where(t => t.name.StartsWith(d.AnimFrom + "_", StringComparison.Ordinal) && t.GetComponent<Animator>() != null)
                        .Select(t => t.gameObject).FirstOrDefault();
                    if (placed != null)
                    {
                        string Part(string n) => System.Text.RegularExpressions.Regex.Replace(System.Text.RegularExpressions.Regex.Replace(n, "_LOD\\d+$", ""), "_\\d+$", "");
                        var off = new HashSet<string>(placed.GetComponentsInChildren<Renderer>(true).Where(r => !r.gameObject.activeSelf && !r.name.Contains("_LOD")).Select(r => Part(r.name)));
                        var on = new HashSet<string>(placed.GetComponentsInChildren<Renderer>(true).Where(r => r.gameObject.activeSelf).Select(r => Part(r.name)));
                        foreach (Renderer r in door.GetComponentsInChildren<Renderer>(true))
                            if (r.transform.parent == door.transform && off.Contains(Part(r.name)) && !on.Contains(Part(r.name))) r.gameObject.SetActive(false);
                    }
                    // The clock door's back clock face (clockdecal_9) faces into the gears here and was culled, a blank
                    // back (UNPROVEN why: its bone's orientation as GW2 poses it); its decals drawn both sides.
                    foreach (Renderer r in door.GetComponentsInChildren<Renderer>(true))
                        if (r.name.StartsWith("clockdecal", StringComparison.Ordinal) && r.sharedMaterial != null && r.sharedMaterial.HasProperty("_Cull"))
                        { r.sharedMaterial.SetFloat("_Cull", 0f); EditorUtility.SetDirty(r.sharedMaterial); }
                    // 2026-11-03 (the user: "why is there so much cutout on the arch"): Trim (the arch band) comes out
                    // alpha tested at 0.25 on its diffuse alpha, which the export also names its specular / smoothness
                    // source; 30% of it falls under the cutoff as ragged holes through the band (UNPROVEN that GW2 draws
                    // it opaque; it reads as a spec mask, not openwork). Drawn solid. Gears' alpha is a real mask (its
                    // spire cards and gear spokes: solid, they drew black), so it stays cut out.
                    foreach (Renderer r in door.GetComponentsInChildren<Renderer>(true))
                    {
                        Material m = r.sharedMaterial;
                        if (m == null || m.name != "Trim" || !m.HasProperty("_AlphaTest")) continue;
                        m.SetFloat("_AlphaTest", 0f);
                        if (m.HasProperty("_Mode")) m.SetFloat("_Mode", 0f);
                        m.renderQueue = 2000;
                        EditorUtility.SetDirty(m);
                    }
                }
                long animModel = d.AnimFrom != 0 ? d.AnimFrom : d.DoorModel;
                AnimatorController ac = HauntedDoors.Controller(root, animModel);
                if (ac == null) { Object.DestroyImmediate(door); notes.Add(d.Name + ": " + animModel + " has no Lurk / Unlurk / Open / Close clips"); continue; }
                door.name = "Portal Door - " + d.Name;
                door.transform.SetParent(group.transform, true);
                door.transform.position = spot;
                door.transform.rotation = facing;
                Transform prox = door.transform.Find("GW2 Door Trigger");
                if (prox != null) Object.DestroyImmediate(prox.gameObject);
                var anim = door.GetComponent<Animator>();   // not ??: a missing component is Unity's fake null
                if (anim == null) anim = door.AddComponent<Animator>();
                anim.runtimeAnimatorController = d.AnimFrom != 0
                    ? Retargeted(ac, door, root + "/" + System.IO.Path.GetDirectoryName(d.Prefab).Replace('\\', '/'), d.DoorModel,
                                 root + "/models/" + d.AnimFrom + "/" + d.AnimFrom + ".fbx")
                    : (RuntimeAnimatorController)ac;
                if (d.AnimFrom != 0)
                {
                    GW2Sounds.Sidecar sc = GW2Sounds.Load(root + "/models/" + d.AnimFrom + "/" + d.AnimFrom + "_sounds.json");
                    var sw = new List<string>();
                    if (!GW2Sounds.SetupInstance(door, sc, root + "/models/" + d.AnimFrom, true, null, sw)) notes.Add(d.Name + ": no " + d.AnimFrom + " sounds");
                }
                // The door's own colliders off: the portal stands in its opening and has to be walked into.
                foreach (Collider c in door.GetComponentsInChildren<Collider>(true)) c.enabled = false;

                // Beside the door, not on it: the door model stays inactive until summoned (GW2PortalDoor).
                var holder = new GameObject("GW2 Portal Door - " + d.Name);
                holder.transform.SetParent(group.transform, false);
                holder.transform.SetPositionAndRotation(door.transform.position, door.transform.rotation);   // metres
                GameObject portal = null;
                if (portalType != null)
                {
                    portal = new GameObject("VRChat Portal - " + d.Name);
                    portal.transform.SetParent(holder.transform, false);
                    portal.transform.localPosition = PortalAt;
                    Component pm = portal.AddComponent(portalType);
                    SceneSetup.SetField(pm, "roomId", d.World);
                    portal.SetActive(false);
                    if (string.IsNullOrEmpty(d.World)) notes.Add(d.Name + ": no world id yet");
                }
                else notes.Add("no VRCPortalMarker type (VRChat Worlds SDK)");

                Component comp = SceneSetup.AddUdonAware(holder, doorType);
                SceneSetup.SetField(comp, "door", door);
                SceneSetup.SetField(comp, "animator", anim);
                SceneSetup.SetField(comp, "visuals", door.GetComponentsInChildren<Renderer>(true));
                SceneSetup.SetField(comp, "blockers", new Collider[0]);
                SceneSetup.SetField(comp, "portal", portal);
                float Len(string suffix, bool notUn) => ac.animationClips.Where(c => c.name.EndsWith(suffix, StringComparison.Ordinal) && (!notUn || !c.name.EndsWith("Unlurk", StringComparison.Ordinal)))
                                                         .Select(c => c.length).DefaultIfEmpty(2f).First();
                SceneSetup.SetField(comp, "unlurkSeconds", Len("Unlurk", false));
                SceneSetup.SetField(comp, "lurkSeconds", Len("Lurk", true));
                SceneSetup.SetField(comp, "openSeconds", Len("Open", false));
                doors[i] = comp;
                door.SetActive(false);   // not shown, in the editor either, until his dialogue summons it
            }
            Array typed = Array.CreateInstance(doorType, doors.Count(c => c != null));
            int k = 0;
            foreach (Component c in doors) if (c != null) typed.SetValue(c, k++);
            foreach (Component c in doors.Where(c => c != null)) { SceneSetup.SetField(c, "others", typed); SceneSetup.CopyProxyToUdon(c); }

            // The talk box on him: a charr is ~3 m; the panel above his horns.
            var talk = new GameObject("Talk - " + BoatmasterNpc);
            talk.transform.SetParent(group.transform, false);
            talk.transform.SetPositionAndRotation(npc.position, npc.rotation);
            var col = talk.AddComponent<CapsuleCollider>();
            col.center = new Vector3(0f, 1.6f, 0f); col.height = 3.4f; col.radius = 1.2f;
            Component dlg = Panel(talk, BoatmasterTalk(doors[0], doors[1], doors[2], doors[3]), dlgType, 3.7f);
            // 2026-11-03 (the user: "i can barely interact with him"): VRChat's 2 m interact reach, raised.
            Component udon = Backing(dlg);
            if (udon != null) SceneSetup.SetField(udon, "proximity", TalkReach);
            // and the panel closes just past where he can be talked to (it closed at 7 m, inside the 8 m reach)
            SceneSetup.SetField(dlg, "closeDistance", TalkReach + 1f);
            SceneSetup.CopyProxyToUdon(dlg);

            EditorSceneManager.MarkSceneDirty(env.scene);
            return "boatmaster: talkable (the wiki's dialogue, " + k + " portal door(s) at " + spot.ToString("F1") + ")" +
                   (notes.Count > 0 ? "; " + string.Join("; ", notes.Distinct()) : "");
        }

        // 2026-11-03 (the user: the clock door's "arch is in the ground"): the borrowed clips name the green door's
        // meshes (door_1, doorfade_0, distortion_10, ...) and the clock door's are door_4, doorfade_1, distortion_15,
        // ..., so nothing bound and every fade / vortex layer stood on, a black slab over a half-hidden arch. Each
        // clip is copied onto the door's own meshes: the same part name and material, else the same part name
        // (its lowest-numbered: door_1, the arch and its base), else (the clock face) that same arch.
        /// An override of @p ac whose clips drive @p door's meshes, saved in @p dir as <model>_Haunted.overrideController.
        static AnimatorOverrideController Retargeted(AnimatorController ac, GameObject door, string dir, long model, string sourceFbx)
        {
            string Part(string n) { n = System.Text.RegularExpressions.Regex.Replace(n, "_LOD\\d+$", ""); return System.Text.RegularExpressions.Regex.Replace(n, "_\\d+$", ""); }
            int Num(string n) { var m = System.Text.RegularExpressions.Regex.Match(n, "_(\\d+)$"); return m.Success ? int.Parse(m.Groups[1].Value) : 0; }
            string Mat(Renderer r) { return r != null && r.sharedMaterial != null ? System.Text.RegularExpressions.Regex.Replace(r.sharedMaterial.name, "^\\d+_", "") : ""; }
            var srcRoot = AssetDatabase.LoadAssetAtPath<GameObject>(sourceFbx);
            var srcMat = new Dictionary<string, string>();
            if (srcRoot != null) foreach (Renderer r in srcRoot.GetComponentsInChildren<Renderer>(true)) srcMat[r.name] = Mat(r);
            // the source meshes the clips name (no LODs: the door has none)
            List<string> sources = ac.animationClips.SelectMany(AnimationUtility.GetCurveBindings).Select(b => b.path)
                .Where(p => p.Length > 0 && p.IndexOf('/') < 0 && !p.Contains("_LOD")).Distinct().OrderBy(Num).ToList();
            string arch = sources.FirstOrDefault(s => Part(s) == "door");
            var targets = new Dictionary<string, List<string>>();   // source path -> the door's meshes it drives
            foreach (Renderer r in door.GetComponentsInChildren<Renderer>(true))
            {
                if (r.transform.parent != door.transform || r is ParticleSystemRenderer) continue;
                string part = Part(r.name), mat = Mat(r);
                string src = sources.FirstOrDefault(s => Part(s) == part && srcMat.TryGetValue(s, out string m) && m == mat)
                          ?? sources.FirstOrDefault(s => Part(s) == part) ?? arch;
                if (src == null) continue;
                if (!targets.TryGetValue(src, out List<string> list)) targets[src] = list = new List<string>();
                list.Add(r.name);
            }
            System.IO.Directory.CreateDirectory(dir);
            var oc = new AnimatorOverrideController(ac) { name = model + "_Haunted" };
            var pairs = new List<KeyValuePair<AnimationClip, AnimationClip>>();
            foreach (AnimationClip c in ac.animationClips.Distinct())
            {
                var copy = new AnimationClip { name = model + "_" + c.name.Substring(c.name.IndexOf('_') + 1), frameRate = c.frameRate };
                EditorCurveBinding[] all = AnimationUtility.GetCurveBindings(c);
                foreach (EditorCurveBinding b in all)
                {
                    AnimationCurve curve = AnimationUtility.GetEditorCurve(c, b);
                    if (b.type == typeof(Transform)) continue;   // below, onto this door's rest pose
                    if (targets.TryGetValue(b.path, out List<string> to))
                        foreach (string t in to) { EditorCurveBinding nb = b; nb.path = t; AnimationUtility.SetEditorCurve(copy, nb, curve); }
                    else if (b.path.Length == 0 || door.transform.Find(b.path) != null) AnimationUtility.SetEditorCurve(copy, b, curve);
                }
                // 2026-11-03 (the user: "ITS STILL AJAR ... NOT EVEN IN THE FRAME"): a bone curve holds the source
                // door's pose, and the rigs' rests differ (door01 sits at the origin on the green door, 3.3 m off on
                // this one), so each bone's motion is carried over as a change from the source rest onto this door's.
                foreach (IGrouping<string, EditorCurveBinding> g in all.Where(b => b.type == typeof(Transform)).GroupBy(b => b.path))
                {
                    if (g.Key.Length == 0) { foreach (EditorCurveBinding b in g) AnimationUtility.SetEditorCurve(copy, b, AnimationUtility.GetEditorCurve(c, b)); continue; }
                    Transform dst = door.transform.Find(g.Key), src = srcRoot != null ? srcRoot.transform.Find(g.Key) : null;
                    if (dst == null) continue;
                    AnimationCurve Get(string p) { EditorCurveBinding b = g.FirstOrDefault(x => x.propertyName == p); return b.path == null ? null : AnimationUtility.GetEditorCurve(c, b); }
                    void Put(string p, AnimationCurve cv) { AnimationUtility.SetEditorCurve(copy, EditorCurveBinding.FloatCurve(g.Key, typeof(Transform), p), cv); }
                    float[] Times(params AnimationCurve[] cs) { return cs.Where(x => x != null).SelectMany(x => x.keys.Select(k => k.time)).Distinct().OrderBy(t => t).ToArray(); }
                    Vector3 sp = src != null ? src.localPosition : dst.localPosition, ss = src != null ? src.localScale : dst.localScale;
                    Quaternion sr = src != null ? src.localRotation : dst.localRotation;
                    string[] ax = { "x", "y", "z" };
                    for (int k = 0; k < 3; ++k)
                    {
                        AnimationCurve p = Get("m_LocalPosition." + ax[k]);
                        if (p != null) { var keys = p.keys; for (int i = 0; i < keys.Length; ++i) keys[i].value += dst.localPosition[k] - sp[k]; Put("m_LocalPosition." + ax[k], new AnimationCurve(keys)); }
                        AnimationCurve s = Get("m_LocalScale." + ax[k]);
                        if (s != null) { float f = Mathf.Abs(ss[k]) > 1e-6f ? dst.localScale[k] / ss[k] : 1f; var keys = s.keys; for (int i = 0; i < keys.Length; ++i) { keys[i].value *= f; keys[i].inTangent *= f; keys[i].outTangent *= f; } Put("m_LocalScale." + ax[k], new AnimationCurve(keys)); }
                    }
                    AnimationCurve qx = Get("m_LocalRotation.x"), qy = Get("m_LocalRotation.y"), qz = Get("m_LocalRotation.z"), qw = Get("m_LocalRotation.w");
                    if (qx != null && qy != null && qz != null && qw != null)
                    {
                        Quaternion delta = dst.localRotation * Quaternion.Inverse(sr);   // the same turn about this door's rest
                        float[] ts = Times(qx, qy, qz, qw);
                        var outs = new[] { new AnimationCurve(), new AnimationCurve(), new AnimationCurve(), new AnimationCurve() };
                        foreach (float t in ts)
                        {
                            Quaternion q = delta * new Quaternion(qx.Evaluate(t), qy.Evaluate(t), qz.Evaluate(t), qw.Evaluate(t)).normalized;
                            outs[0].AddKey(t, q.x); outs[1].AddKey(t, q.y); outs[2].AddKey(t, q.z); outs[3].AddKey(t, q.w);
                        }
                        Put("m_LocalRotation.x", outs[0]); Put("m_LocalRotation.y", outs[1]); Put("m_LocalRotation.z", outs[2]); Put("m_LocalRotation.w", outs[3]);
                    }
                }
                AnimationUtility.SetAnimationClipSettings(copy, AnimationUtility.GetAnimationClipSettings(c));
                AnimationUtility.SetAnimationEvents(copy, AnimationUtility.GetAnimationEvents(c));   // the sound events
                string path = dir + "/" + copy.name + ".anim";
                var old = AssetDatabase.LoadAssetAtPath<AnimationClip>(path);
                if (old != null) { EditorUtility.CopySerialized(copy, old); copy = old; }   // in place: placed doors keep it
                else AssetDatabase.CreateAsset(copy, path);
                pairs.Add(new KeyValuePair<AnimationClip, AnimationClip>(c, copy));
            }
            oc.ApplyOverrides(pairs);
            string ocPath = dir + "/" + model + "_Haunted.overrideController";
            var oldOc = AssetDatabase.LoadAssetAtPath<AnimatorOverrideController>(ocPath);
            if (oldOc != null) { oldOc.runtimeAnimatorController = ac; oldOc.ApplyOverrides(pairs); EditorUtility.SetDirty(oldOc); oc = oldOc; }
            else AssetDatabase.CreateAsset(oc, ocPath);
            AssetDatabase.SaveAssets();
            return oc;
        }
    }
}
#endif
