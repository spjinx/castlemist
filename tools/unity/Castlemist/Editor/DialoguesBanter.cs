// castlemist world import: Mad King Thorn's ambient banter with Palawa Joko and with Prince Edrick (2026-11-03,
// the user: "make joko v thorn talk to one another and edrick v thorn to talk to one another"). The lines are the GW2
// wiki's transcription (wiki "Mad King's Labyrinth", Ambient dialogue: Thorn and Joko, the current one; Historical
// dialogue: Thorn and the Bloody Prince, before Joko replaced him at the centre). Each pair is a Runtime/GW2Banter
// under "<env root>/GW2 NPC Banter", speech text over the NPCs the NpcImporter placed (GW2 NPC Models), the speaker
// talking meanwhile; a pair talks only while both of its NPCs are shown (the GM menu's Joko / Edrick swap).
// 2026-11-03 (the user: "set up the animation blend tree for this and strip unused animations ... both should be
// using the same idle and using the mad talk ... a few gestures like nodding, talking, and a few emotes"): every
// speaker gets "<name> Banter.controller" on its placed copy:
//   Idle (agmidle since 2026-11-04, the same for all; was madglare) -Talking-> Talk, a 1D blend tree on TalkVariant over the talk clips;
//   Any State -Gesture == k-> a gesture / emote clip, then back to Idle. Each line's gesture is picked below.
// The NPCs are exported with only these clips (npc-folder --clips BanterClips). Joko's body has no madglare /
// madtalk of its own: Edrick's play on it (the same human rig; every bone path of theirs resolves on Joko's).
// Run again after moving an NPC or reimporting one (the bubbles stand where the heads were; a reimport puts the
// importer's controller back).
// 2026-11-04 (the user: "hook them into the voice line stuff in the map. make sure the entire labyrinth can hear it
// including a bit further out"): a pair's recorded lines are <map>/Voice/<VoiceDir>/<exchange:00>_<line:00>_<Speaker>.ogg
// (cut from a video of the in-game banter: the dat's banter voice banks are scrambled), each in clips[] for its line;
// a line with no file keeps the text timing. The voices reach every corner of the map's colliders plus VoiceMargin:
// full volume close by, falling to about a third at the farthest corner, silent VoiceMargin past it; a
// VRCSpatialAudioSource on each says so (VRChat's own, added when there is none, cuts off at 40 m).

#if CASTLEMIST_UGUI   // 2026-12-19: needs Unity UI (com.unity.ugui); without it this file is left out so the package still compiles
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditor.Animations;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.UI;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static partial class Dialogues
    {
        public const string BanterRoot = "GW2 NPC Banter";

        struct Said { public int Who; public string Text; }
        static Said L(int who, string text) { return new Said { Who = who, Text = text }; }

        // Folder: the NpcImporter folder under NPCs/; Borrow: another NPC's folder for clips the body lacks.
        sealed class Speaker { public string Npc, Folder, Borrow; }

        // 0 Mad King Thorn, 1 Palawa Joko
        static readonly Said[][] ThornJoko =
        {
            new[]
            {
                L(0, "My greatest rival... Palawa Joko."),
                L(0, "I suppose you were killed for real this time, hmm?"),
                L(1, "My, my, Oswald! Are you beginning to wilt? A few centuries in this void of misery has done very little for your complexion."),
                L(0, "And you look a bit...pale, dear Palawa. You could use a tan. Or some flesh."),
            },
            new[]
            {
                L(0, "When do you go back?"),
                L(1, "Back where?"),
                L(0, "To the masticated carcass you crawled out of. I tire of your presence."),
                L(1, "This is the most fun I've had since I was devoured by that self-righteous dragon mutt! I'm not going anywhere."),
                L(1, "We should get bunk coffins!"),
                L(0, "Ugh."),
                L(1, "How would you feel if I erected a statue of, well, myself? Right there in the middle of the labyrinth?"),
            },
            new[]
            {
                L(0, "What's the most popular drink at a Svanir party?"),
                L(0, "Icebrood tea."),
                L(0, "(sly laughter)"),
                L(1, "Disgusting."),
            },
            new[]
            {
                L(0, "Why do you look so smug?"),
                L(1, "I was just recounting my many feats, my triumphs... Conquering gods, bringing Elona to its knees."),
                L(1, "How I miss the tickle of the hot desert sun on my cheeks..."),
                L(0, "Hmph, I can smell the stench of your rotting, burning flesh already."),
                L(1, "No, that would be your sixth wife. Illiyan was a lovely woman, the poor dear."),
                L(0, "Rescind that slander. Illiyan was my favorite."),
            },
            new[]
            {
                L(1, "Say, why do you suppose the Ascalonians quit their day jobs after the Searing?"),
                L(0, "Because they were all incompetent hooligans?"),
                L(1, "They got burnt out! (laugh)"),
                L(0, "Damn it. That's a good one."),
            },
            new[]
            {
                L(0, "Oh, I have a brilliant idea. Let's play a game of Mad King Says!"),
                L(1, "No."),
                L(0, "It's my absolute favorite. I order you to do something, and you do it. But only if I say \"Your Mad King says\" first."),
                L(1, "Oh, sweet misery. Grant me a swift, painless end... Or even an excruciating end if it means escaping this torture."),
                L(0, "Your Mad King says..."),
                L(0, "Touch your toes!"),
                L(0, "Oh, wait, you don't have any!"),
                L(1, "Oh...you are impenetrable."),
            },
            new[]
            {
                L(1, "You need to have a little more respect for your elders, Thorn."),
                L(1, "You are in the presence of Joko the Inevitable."),
                L(0, "The Inevitable? And what's so inevitable about you, mm? Oh, is it the smell?"),
                L(0, "(boisterous laughter) ...Funny 'cause it's true."),
                L(1, "Ha! Ha! Ha! Your sense of humor matches your taste in fashion: decrepit and—quite frankly—a little overstated."),
                L(0, "Joko the Feared? How about Joko the Weird! Ha!"),
            },
            new[]
            {
                L(0, "Knock, knock."),
                L(1, "Oh, who is there?"),
                L(0, "Stop that, no—"),
                L(1, "A visitor! At this hour! Oh, I must pull out the fine silverware. Oh! Where did I leave the good bottle of blood?"),
                L(0, "Gone. My joke is gone."),
            },
            new[]
            {
                L(1, "I must say, Thorn, I quite like your garb. It's suave...menacing, even. The flames give it a certain gravitas."),
                L(0, "Why, thank you."),
                L(1, "And that pumpkin head of yours! Yes, it's far more fitting for that big, callous brain you've got stuffed in there!"),
                L(1, "Or is it filled to the brim with pumpkin guts? Oh, I can't tell the difference."),
                L(0, "Well, your face looks like Lady Wisteria Whiskington!"),
                L(1, "Why, thank you! I've always loved a good cat."),
            },
            new[]
            {
                L(0, "Palawa, how do you like your steak?"),
                L(1, "Raw, dripping with blood. Still wailing in the background..."),
                L(0, "Curious. I prefer mine charr-broiled."),
                L(1, "Charr jokes went out of fashion a century past, Thorn."),
                L(0, "Says who, a charr?"),
            },
            new[]
            {
                L(0, "Joko, tell me once more about how you conquered Balthazar. A brilliant victory..."),
                L(0, "Oh, wait, you didn't! (laugh) That's right."),
                L(1, "Ah, I remember that day well. We were atop the Kodash Bazaar. Swords drawn—"),
                L(0, "Liar!"),
                L(1, "Balthy knew well my infamy, my prowess. He succumbed to my power almost immediately."),
                L(0, "Blah, blah, blah."),
                L(1, "And then there was Cranky Kralky... Oh, what a battle that was."),
            },
        };

        // 0 Mad King Thorn, 1 Prince Edrick (the wiki's "Bloody Prince Thorn")
        static readonly Said[][] ThornEdrick =
        {
            new[]
            {
                L(0, "I forgot how much your little tantrums bored me, Eddie."),
                L(1, "It's Edrick! Edrick the Bloody! Let's see how bored you'll be when I tear you limb from limb, you maniac."),
                L(0, "Ooh, getting all emotional, I see. Why don't you run home to momma and cry."),
                L(1, "I can't. You beheaded her."),
                L(0, "Best birthday ever. What about your stepmother, Estrella?"),
                L(1, "You put her in a coffin filled with rats and bumped it into the sea! Henrietta was the only one who was kind to me, and you killed her, too."),
                L(0, "No, my massacring little moppet. That was you. (laugh) You decided to play Pin the Tail on the Drake with her."),
                L(0, "Of course, you literally nailed her hands to the drake. (laugh)"),
                L(1, "You...stop. Stop laughing! I...I did that? I remember the hammer. All that blood."),
                L(0, "Oh, you never liked her. And she bored me. Besides, I was proud of you for that."),
                L(1, "Really?"),
                L(0, "No. You've always been a major disappointment."),
            },
            new[]
            {
                L(1, "How dare you. You struck my name from history!"),
                L(0, "I would have given it back to you the moment you learned your lesson."),
                L(1, "But I died in that box!"),
                L(0, "What can I say? You were always a slow learner."),
            },
            new[]
            {
                L(1, "I will draw out your death, Father. I learned things in that box. Starvation is a slow, agonizing death."),
                L(0, "Oh, you're still whining about that. I gave you food."),
                L(1, "You locked me in there with a mouth full of candy corn! That's not food. That's...your idea of a joke."),
                L(0, "Oh, look. The starving boy is being picky. You always were a whiner."),
                L(1, "I don't see why you're so shocked. Your subjects butchered you. You should be used to uprisings."),
                L(1, "After all, you killed your father. It's time history repeated itself."),
                L(0, "So your plan here is poetic irony? Ooh, I'm so scared. Bloody Prince Thorn. (laughs)"),
            },
        };

        static readonly Speaker Thorn = new Speaker { Npc = "Mad King Thorn", Folder = "MadKingThorn" };
        static readonly Speaker Joko = new Speaker { Npc = "Palawa Joko", Folder = "PalawaJoko", Borrow = "PrinceEdrick" };
        static readonly Speaker Edrick = new Speaker { Npc = "Prince Edrick", Folder = "PrinceEdrick" };

        /// The npc-folder --clips the banter needs (the rest are not exported).
        public const string BanterClips = "^madglare$|^madtalk$|^npctalk04$|^npctalk08$|^npctalk12$|^ugetalk$|^npcyes$|^npcno$|^npcshrug$|" +
                                          "^ugepoint$|^ugelaugh$|^npcthankyou$|^npcthreaten$|^ugebeckon$|^ugeponder$|^ugecheer$|^ugebow$|^ugewave$|^idlepose$|^agmidle$";
        // 2026-11-04 (the user: "they need to be using agmidle with the glare happening for certain things"): the idle is
        // agmidle, the ambient idle the Lunatic Boatmaster stands on; madglare is a gesture on the lines that call for it.
        const string IdleClip = "agmidle";
        static readonly string[] TalkClips = { "madtalk", "npctalk04", "npctalk08", "npctalk12", "ugetalk" };
        // Gesture k (1-based): nod, head shake, shrug, point, laugh, thanks, threat, beckon, ponder; emotes cheer, bow, wave;
        // the glare.
        static readonly string[] GestureClips = { "npcyes", "npcno", "npcshrug", "ugepoint", "ugelaugh", "npcthankyou", "npcthreaten",
                                                  "ugebeckon", "ugeponder", "ugecheer", "ugebow", "ugewave", "madglare" };

        // Each line's gesture by what it says, first match; no match: talking (the Talk blend tree).
        // Each line's gesture by what it says, first match; no match: the idle (the user: "animations need to not
        // trigger so often. special animations trigger with dialogue"). Only the lines that call for one.
        static readonly (string pattern, string clip)[] GestureRules =
        {
            (@"\(laugh|\(sly laugh|\(boisterous|^Ha! Ha!", "ugelaugh"),
            // the glare: contempt, annoyance, a cold stare
            (@"^(Ugh\.|Disgusting\.|Hmph|Rescind that slander|Blah, blah|Gone\. My joke|Stop that|When do you go back|" +
             @"Why do you look so smug|Oh\.\.\.you are impenetrable|Charr jokes went|I forgot how much|You\.\.\.stop|" +
             @"I don't see why you're so shocked|Oh, look\. The starving boy|My greatest rival)", "madglare"),
            (@"^No\.", "npcno"),
            (@"^(Liar!|It's Edrick!|How dare you|I will draw out)", "npcthreaten"),
            (@"^(Your Mad King says|Touch your toes)", "ugepoint"),
            (@"^You are in the presence of", "ugebow"),
            (@"^Oh, I have a brilliant idea|^Best birthday ever", "ugecheer"),
            (@"^Why, thank you", "npcthankyou"),
        };

        static int GestureOf(string line)
        {
            foreach ((string pattern, string clip) in GestureRules)
                if (Regex.IsMatch(line, pattern, RegexOptions.IgnoreCase)) return Array.IndexOf(GestureClips, clip) + 1;
            return 0;
        }

        [MenuItem("Castlemist/NPC Banter (Thorn with Joko, Thorn with Edrick)")]
        public static void BanterMenu() { Debug.Log("CASTLEMIST " + Banter()); }

        /// The two pairs' banter rebuilt over the placed NPCs; a one-line report.
        public static string Banter()
        {
            GameObject env = ImmersiveLighting.EnvRoot();
            if (env == null) return "banter: no GW2_<id>_Environment root in the open scene";
            var made = new List<string>();
            if (!Demolishables.EnsurePrograms(made)) return "banter: UdonSharp is not in this project";
            if (made.Count > 0) return "banter: UdonSharp program assets made (" + string.Join(", ", made) + "): run again once UdonSharp has compiled";
            Type type = SceneSetup.FindType("Castlemist.GW2Banter");
            if (type == null) return "banter: Castlemist.GW2Banter is not compiled yet";

            Transform old = env.transform.Find(BanterRoot);
            if (old != null) Object.DestroyImmediate(old.gameObject);
            var root = new GameObject(BanterRoot);
            root.transform.SetParent(env.transform, false);
            Vector3 ls = env.transform.lossyScale;
            root.transform.localScale = new Vector3(1f / ls.x, 1f / ls.y, 1f / ls.z);   // metres

            var notes = new List<string>();
            int pairs = 0, lines = 0;
            int voiced = 0;
            Bounds area = MapArea(env);
            Type perfType = SceneSetup.FindType("Castlemist.GW2Performance");
            Component perf = perfType != null ? Object.FindObjectsOfType(perfType, true).Cast<Component>().FirstOrDefault(c => c.gameObject.scene == env.scene) : null;
            var table = new[] { ("Thorn and Joko", new[] { Thorn, Joko }, ThornJoko, "ThornJoko"), ("Thorn and Edrick", new[] { Thorn, Edrick }, ThornEdrick, "ThornEdrick") };
            foreach ((string name, Speaker[] who, Said[][] said, string voiceDir) in table)
            {
                Transform[] npcs = who.Select(w => env.transform.Find(NpcImporter.RootName + "/" + w.Npc)).ToArray();
                if (npcs.Any(t => t == null))
                {
                    for (int i = 0; i < who.Length; ++i)
                        if (npcs[i] == null) notes.Add(name + ": no " + NpcImporter.RootName + "/" + who[i].Npc);
                    continue;
                }
                var go = new GameObject(name);
                go.transform.SetParent(root.transform, false);
                var bubbles = new GameObject[who.Length];
                var texts = new Text[who.Length];
                var voices = new AudioSource[who.Length];
                for (int i = 0; i < who.Length; ++i)
                {
                    (bubbles[i], texts[i], voices[i]) = Bubble(go.transform, who[i].Npc, HeadTop(npcs[i]));
                    VoiceReach(voices[i], area);
                }

                var speakerIdx = new List<int>(); var text = new List<string>(); var gestures = new List<int>();
                var starts = new List<int>(); var counts = new List<int>(); var lineClips = new List<AudioClip>();
                for (int e = 0; e < said.Length; ++e)
                {
                    starts.Add(text.Count); counts.Add(said[e].Length);
                    for (int k = 0; k < said[e].Length; ++k)
                    {
                        Said s = said[e][k];
                        speakerIdx.Add(s.Who); text.Add(s.Text); gestures.Add(GestureOf(s.Text));
                        lineClips.Add(VoiceClip(voiceDir, e, k));
                    }
                }
                voiced += lineClips.Count(c => c != null);
                var animators = new Animator[who.Length];
                for (int i = 0; i < who.Length; ++i) animators[i] = BanterAnimator(npcs[i], who[i], notes);
                Component b = SceneSetup.AddUdonAware(go, type);
                SceneSetup.SetField(b, "speakers", npcs.Select(t => t.gameObject).ToArray());
                SceneSetup.SetField(b, "animators", animators);
                SceneSetup.SetField(b, "talkVariants", TalkClips.Length);
                SceneSetup.SetField(b, "hearDistance", 0f);   // map-wide
                Transform[] heads = npcs.Select(t => t.GetComponentsInChildren<Transform>(true).FirstOrDefault(x => x.name == "bone:Head")).ToArray();
                SceneSetup.SetField(b, "heads", heads);
                SceneSetup.SetField(b, "headOffsets", heads.Select((h, i) => h != null ? bubbles[i].transform.position - h.position : Vector3.zero).ToArray());
                SceneSetup.SetField(b, "bubbles", bubbles);
                SceneSetup.SetField(b, "bubbleTexts", texts);
                SceneSetup.SetField(b, "voices", voices);
                SceneSetup.SetField(b, "speaker", speakerIdx.ToArray());
                SceneSetup.SetField(b, "text", text.ToArray());
                SceneSetup.SetField(b, "gesture", gestures.ToArray());
                SceneSetup.SetField(b, "clips", lineClips.ToArray());
                SceneSetup.SetField(b, "exchangeStart", starts.ToArray());
                SceneSetup.SetField(b, "exchangeCount", counts.ToArray());
                if (perf != null) SceneSetup.SetField(b, "settings", perf);   // the GM menu's Voice Lines slider
                SceneSetup.CopyProxyToUdon(b);
                ++pairs;
                lines += text.Count;
            }
            EditorSceneManager.MarkSceneDirty(env.scene);
            return "banter: " + pairs + " pair(s), " + lines + " lines (the wiki's Mad King's Labyrinth ambient dialogue), " + voiced + " voiced" +
                   " (heard to " + Mathf.RoundToInt(VoiceFar(area, area.center, true)) + " m from the map's centre)" +
                   (notes.Count > 0 ? "; " + string.Join("; ", notes) : "");
        }

        const string VoiceRoot = "Assets/Castlemist_Exports/map_2499169_MadKingsLabyrinth/Voice/";
        const float VoiceMargin = 60f;    // metres heard past the map's farthest corner ("a bit further out")
        const float VoiceFull = 25f;      // metres at full volume

        /// Line @p line of exchange @p exchange's recording (<VoiceRoot><dir>/<ee>_<ll>_*.ogg|wav|mp3), set up as a short
        /// voice clip; null without.
        static AudioClip VoiceClip(string dir, int exchange, int line)
        {
            string folder = VoiceRoot + dir;
            if (!System.IO.Directory.Exists(folder)) return null;
            string prefix = exchange.ToString("00") + "_" + line.ToString("00") + "_";
            string path = System.IO.Directory.GetFiles(folder)
                .Select(f => f.Replace('\\', '/'))
                .FirstOrDefault(f => System.IO.Path.GetFileName(f).StartsWith(prefix, StringComparison.Ordinal) &&
                                     new[] { ".ogg", ".wav", ".mp3" }.Contains(System.IO.Path.GetExtension(f).ToLowerInvariant()));
            if (path == null) return null;
            if (AssetImporter.GetAtPath(path) is AudioImporter ai)
            {
                AudioImporterSampleSettings s = ai.defaultSampleSettings;
                if (s.loadType != AudioClipLoadType.CompressedInMemory || s.compressionFormat != AudioCompressionFormat.Vorbis || !ai.forceToMono)
                {
                    s.loadType = AudioClipLoadType.CompressedInMemory;   // a few seconds each: no streaming hitch at the line's start
                    s.compressionFormat = AudioCompressionFormat.Vorbis;
                    s.quality = 0.6f;
                    ai.defaultSampleSettings = s;
                    ai.forceToMono = true;
                    ai.loadInBackground = true;
                    ai.SaveAndReimport();
                }
            }
            return AssetDatabase.LoadAssetAtPath<AudioClip>(path);
        }

        /// The walkable map: the environment's colliders (else its renderers), world space.
        static Bounds MapArea(GameObject env)
        {
            Collider[] cs = env.GetComponentsInChildren<Collider>(true);
            if (cs.Length > 0) { Bounds b = cs[0].bounds; foreach (Collider c in cs) b.Encapsulate(c.bounds); return b; }
            Renderer[] rs = env.GetComponentsInChildren<Renderer>(true);
            if (rs.Length > 0) { Bounds b = rs[0].bounds; foreach (Renderer r in rs) b.Encapsulate(r.bounds); return b; }
            return new Bounds(env.transform.position, Vector3.one * 500f);
        }

        /// Ground distance from @p at to @p area's farthest corner (+ VoiceMargin when @p margin).
        static float VoiceFar(Bounds area, Vector3 at, bool margin)
        {
            float dx = Mathf.Max(Mathf.Abs(area.min.x - at.x), Mathf.Abs(area.max.x - at.x));
            float dz = Mathf.Max(Mathf.Abs(area.min.z - at.z), Mathf.Abs(area.max.z - at.z));
            return Mathf.Sqrt(dx * dx + dz * dz) + (margin ? VoiceMargin : 0f);
        }

        /// @p src heard over all of @p area and VoiceMargin past it (see the header).
        static void VoiceReach(AudioSource src, Bounds area)
        {
            Vector3 at = src.transform.position;
            float edge = VoiceFar(area, at, false), far = edge + VoiceMargin;
            src.spatialBlend = 1f;
            src.dopplerLevel = 0f;
            src.priority = 16;   // above the props' and ambience's sources: never the one Unity drops
            src.rolloffMode = AudioRolloffMode.Custom;
            src.minDistance = 1f;
            src.maxDistance = far;
            src.SetCustomCurve(AudioSourceCurveType.CustomRolloff, new AnimationCurve(
                new Keyframe(0f, 1f), new Keyframe(VoiceFull / far, 1f), new Keyframe(0.5f * edge / far, 0.6f),
                new Keyframe(edge / far, 0.35f), new Keyframe(1f, 0f)));
            Type spatial = SceneSetup.FindType("VRC.SDK3.Components.VRCSpatialAudioSource");
            if (spatial == null) return;
            Component sp = src.GetComponent(spatial) ?? src.gameObject.AddComponent(spatial);
            SceneSetup.SetField(sp, "EnableSpatialization", true);
            SceneSetup.SetField(sp, "UseAudioSourceVolumeCurve", true);
            SceneSetup.SetField(sp, "Near", 0f);
            SceneSetup.SetField(sp, "Far", far);
            SceneSetup.SetField(sp, "Gain", 10f);   // VRChat's world default
        }

        /// A little over the NPC's head bone (else its renderers' top), in world space: where its name stands.
        static Vector3 HeadTop(Transform npc)
        {
            Transform head = npc.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name == "bone:Head");
            if (head != null) return head.position + Vector3.up * 0.45f * npc.lossyScale.y / 0.0254f;   // giants get a bigger lift
            Renderer[] rs = npc.GetComponentsInChildren<Renderer>().Where(r => !(r is ParticleSystemRenderer)).ToArray();
            return rs.Length > 0 ? new Vector3(npc.position.x, rs.Max(r => r.bounds.max.y) + 0.4f, npc.position.z) : npc.position + Vector3.up * 2.5f;
        }

        const string NpcRoot = "Assets/Castlemist_Exports/map_2499169_MadKingsLabyrinth/NPCs/";

        /// A clip of the NPC folder's .fbx by its GW2 name (trailing blanks and the take prefix ignored); null without.
        static AnimationClip BanterClip(string folder, string name)
        {
            string fbx = System.IO.Directory.Exists(folder) ? System.IO.Directory.GetFiles(folder, "*.fbx").Select(f => f.Replace('\\', '/')).FirstOrDefault() : null;
            if (fbx == null) return null;
            return AssetDatabase.LoadAllAssetsAtPath(fbx).OfType<AnimationClip>().FirstOrDefault(c =>
            {
                if (c.name.StartsWith("__preview__", StringComparison.Ordinal)) return false;   // the importer's preview copies
                string n = c.name.Trim();
                int bar = n.LastIndexOf('|');
                return string.Equals((bar >= 0 ? n.Substring(bar + 1) : n).Trim(), name, StringComparison.OrdinalIgnoreCase);
            });
        }

        /// "<folder>/<name> Banter.controller" (see the header) on the placed NPC's Animator; that Animator, or null.
        static Animator BanterAnimator(Transform npc, Speaker s, List<string> notes)
        {
            Animator an = npc.GetComponent<Animator>();
            if (an == null) { notes.Add(s.Npc + ": no Animator"); return null; }
            string folder = NpcRoot + s.Folder;
            AnimationClip Clip(string n)
            {
                AnimationClip c = BanterClip(folder, n);
                if (c == null && s.Borrow != null) c = BanterClip(NpcRoot + s.Borrow, n);
                if (c == null) notes.Add(s.Npc + ": no clip " + n);
                return c;
            }
            string path = folder + "/" + s.Npc + " Banter.controller";
            if (AssetDatabase.LoadAssetAtPath<AnimatorController>(path) != null) AssetDatabase.DeleteAsset(path);
            var ac = AnimatorController.CreateAnimatorControllerAtPath(path);
            ac.AddParameter("Talking", AnimatorControllerParameterType.Bool);
            ac.AddParameter("TalkVariant", AnimatorControllerParameterType.Float);
            ac.AddParameter("Gesture", AnimatorControllerParameterType.Int);
            AnimatorStateMachine sm = ac.layers[0].stateMachine;
            AnimatorState idle = sm.AddState("Idle", new Vector3(300f, 0f, 0f));
            idle.motion = Clip(IdleClip);
            sm.defaultState = idle;

            var tree = new BlendTree { name = "Talk", blendType = BlendTreeType.Simple1D, blendParameter = "TalkVariant", useAutomaticThresholds = false };
            AssetDatabase.AddObjectToAsset(tree, ac);
            for (int i = 0; i < TalkClips.Length; ++i)
            {
                AnimationClip c = Clip(TalkClips[i]);
                if (c != null) tree.AddChild(c, i);
            }
            AnimatorState talk = sm.AddState("Talk", new Vector3(300f, 120f, 0f));
            talk.motion = tree;
            AnimatorStateTransition t = idle.AddTransition(talk);
            t.AddCondition(AnimatorConditionMode.If, 0, "Talking"); t.hasExitTime = false; t.duration = 0.25f;
            t = talk.AddTransition(idle);
            t.AddCondition(AnimatorConditionMode.IfNot, 0, "Talking"); t.hasExitTime = false; t.duration = 0.35f;

            for (int k = 0; k < GestureClips.Length; ++k)
            {
                AnimationClip c = Clip(GestureClips[k]);
                if (c == null) continue;
                AnimatorState g = sm.AddState(GestureClips[k], new Vector3(620f, 60f * k, 0f));
                g.motion = c;
                AnimatorStateTransition into = sm.AddAnyStateTransition(g);
                into.AddCondition(AnimatorConditionMode.Equals, k + 1, "Gesture");
                into.hasExitTime = false; into.duration = 0.2f; into.canTransitionToSelf = false;
                AnimatorStateTransition back = g.AddTransition(idle);
                back.hasExitTime = true; back.exitTime = 0.92f; back.duration = 0.3f;
            }
            EditorUtility.SetDirty(ac);
            AssetDatabase.SaveAssets();
            an.runtimeAnimatorController = ac;
            // Not sampled into the scene: an edit-mode SampleAnimation here left the bones tens of metres off (the
            // heads 25-51 m up). The placed copy keeps the importer's pose; the Animator plays the idle in game.
            return an;
        }

        // GW2's speech bubble (2026-11-03, the user's screenshot of Wailing Sorrow): a white rounded balloon with
        // a thin dark rim and dark text, its tail pointing down at the speaker, whose name stands under it in green.
        static readonly Color BubbleWhite = new Color(0.97f, 0.97f, 0.95f, 0.97f);
        static readonly Color BubbleInk = new Color(0.12f, 0.12f, 0.12f, 1f);
        static readonly Color NameGreen = new Color(0.45f, 0.95f, 0.38f, 1f);
        const float BubbleWidth = 620f;   // px; the balloon grows upward to fit the line
        const string OverlayMat = "Assets/Castlemist/UI/GW2 Speech Overlay.mat";
        // 2026-11-03 (the user: "texture is 19777 ... they just resize it for dialogue"): GW2's balloon is one painted
        // corner, 19777 (256 x 256, the bottom-left quarter with the tail). gw2ui_19777_balloon.png is the whole
        // balloon made of it (mirrored right, flipped up, the copies' tails painted out), 9-sliced so it stretches
        // to the line; its tail tip is BalloonTailX px from its left edge.
        const string BalloonTex = "Assets/Castlemist/UI/Textures/gw2ui_19777_balloon.png";
        const float BalloonTailX = 82f;
        static readonly Vector4 BalloonBorder = new Vector4(130f, 64f, 64f, 64f);   // left, bottom, right, top (px)

        static Sprite BalloonSprite()
        {
            var ti = AssetImporter.GetAtPath(BalloonTex) as TextureImporter;
            if (ti == null) return null;
            if (ti.textureType != TextureImporterType.Sprite || ti.spriteBorder != BalloonBorder || ti.alphaIsTransparency == false)
            {
                ti.textureType = TextureImporterType.Sprite;
                ti.spriteImportMode = SpriteImportMode.Single;
                ti.spriteBorder = BalloonBorder;
                ti.alphaIsTransparency = true;
                ti.mipmapEnabled = true;
                ti.SaveAndReimport();
            }
            return AssetDatabase.LoadAssetAtPath<Sprite>(BalloonTex);
        }

        /// UI/Default drawn over everything (the user: "dialogue generally needs to overrender everything ... like
        /// in gw2"): the shader's ZTest is unity_GUIZTestMode, set to Always here.
        static Material SpeechOverlay()
        {
            var m = AssetDatabase.LoadAssetAtPath<Material>(OverlayMat);
            if (m == null)
            {
                m = new Material(Shader.Find("UI/Default"));
                System.IO.Directory.CreateDirectory(System.IO.Path.GetDirectoryName(OverlayMat));
                AssetDatabase.CreateAsset(m, OverlayMat);
            }
            m.SetInt("unity_GUIZTestMode", (int)UnityEngine.Rendering.CompareFunction.Always);
            m.renderQueue = 4000;   // after the world's transparents too
            EditorUtility.SetDirty(m);
            return m;
        }

        /// A speech bubble at @p at (the bottom of its name), off; its line's Text and an AudioSource for a voice.
        static (GameObject, Text, AudioSource) Bubble(Transform parent, string who, Vector3 at)
        {
            var canvasGo = new GameObject("Speech - " + who, typeof(RectTransform));
            canvasGo.transform.SetParent(parent, false);
            canvasGo.transform.position = at;
            canvasGo.transform.localScale = Vector3.one * 0.005f;   // 620 px = 3.1 m up close; GW2Banter grows it with distance
            var canvas = canvasGo.AddComponent<Canvas>();
            canvas.renderMode = RenderMode.WorldSpace;
            var crt = (RectTransform)canvasGo.transform;
            crt.sizeDelta = new Vector2(BubbleWidth, 100f);
            crt.pivot = new Vector2(0.5f, 0f);
            Sprite round = AssetDatabase.GetBuiltinExtraResource<Sprite>("UI/Skin/UISprite.psd");   // rounded, 9-sliced

            // The name, green with a dark outline, at the bottom.
            Text name = Txt("Name", crt, who, 40, NameGreen, TextAnchor.LowerCenter);
            name.fontStyle = FontStyle.Bold;
            name.gameObject.AddComponent<Outline>().effectColor = new Color(0f, 0f, 0f, 0.85f);
            Place(name.rectTransform, new Vector2(0f, 0f), new Vector2(1f, 0f), new Vector2(0f, 26f), new Vector2(0f, 52f));

            // The balloon (GW2's 19777, see BalloonTex): grows upward from just above the name to fit the line, its
            // tail tip over the speaker (the canvas' centre).
            Sprite balloonSprite = BalloonSprite();
            Image balloon = Img("Balloon", crt, balloonSprite != null ? balloonSprite : round, balloonSprite != null ? Color.white : BubbleWhite);
            balloon.type = Image.Type.Sliced;
            var brt = balloon.rectTransform;
            brt.anchorMin = brt.anchorMax = new Vector2(0.5f, 0f);
            brt.pivot = new Vector2(balloonSprite != null ? BalloonTailX / BubbleWidth : 0.5f, 0f);
            brt.anchoredPosition = new Vector2(0f, 56f);
            brt.sizeDelta = new Vector2(BubbleWidth, 160f);
            var v = balloon.gameObject.AddComponent<VerticalLayoutGroup>();
            v.padding = new RectOffset(34, 34, 30, 58);   // the bottom clears the tail
            v.childControlWidth = v.childControlHeight = true;
            v.childForceExpandWidth = true; v.childForceExpandHeight = false;
            balloon.gameObject.AddComponent<ContentSizeFitter>().verticalFit = ContentSizeFitter.FitMode.PreferredSize;
            Text line = Txt("Line", brt, "", 38, BubbleInk, TextAnchor.UpperLeft);
            line.horizontalOverflow = HorizontalWrapMode.Wrap;
            line.verticalOverflow = VerticalWrapMode.Overflow;

            var src = canvasGo.AddComponent<AudioSource>();
            src.playOnAwake = false; src.spatialBlend = 1f; src.minDistance = 5f; src.maxDistance = 60f; src.rolloffMode = AudioRolloffMode.Linear;
            Material overlay = SpeechOverlay();
            foreach (Graphic g in canvasGo.GetComponentsInChildren<Graphic>(true)) g.material = overlay;
            canvas.sortingOrder = 100;
            canvasGo.SetActive(false);
            return (canvasGo, line, src);
        }
    }
}
#endif
