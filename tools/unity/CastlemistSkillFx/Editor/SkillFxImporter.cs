// castlemist skill effects: gw2dat_cli skillfx-export folder -> Unity prefabs.
//
// Spec docs/superpowers/specs/2026-10-22-skill-effects-design.md section 2, plan
// docs/superpowers/plans/2026-10-22-skill-effects-stage2.md Task 3. Built entirely from the world
// importer's public pieces (Castlemist.Editor), so an effect model comes out as a world prop would:
//   models/<id>/      CastlemistMaterials.BuildModelMaterial per mesh material, the .fbx with
//                     CastlemistPostprocessor's settings and the WorldImporter remap name rule,
//                     then ParticleEffects.AddTo for <id>_particles.json
// What it writes, under <folder>/Unity/:
//   Materials/<id>/<FileName>.mat, Materials/Particles/<id>/*.mat (Castlemist/GW2 Particle)
//   Effects/<id>.prefab       the model (or an empty root) + its particle systems, GW2 units
//   Skills/<id>-<slug>.prefab one per skill: localScale = UnityScale (GW2 inches -> metres,
//                             WorldImporter's default, UNPROVEN), one instance per effect
// Re-import updates the same assets (GUIDs kept). Never edits tools/unity/Castlemist.
//
// 2026-11-04, profession exports (skillfx-export --profession, profession.json): the skill prefabs go
// to Skills/<Spec>/<id>-<slug>.prefab; besides its effects a skill holds its asset carriers' models
// (traps, projectiles) and, per effect / asset sound script, Sounds/<id>.prefab: one plain
// AudioSource per sound (play on awake; loops as the script says), since avatars can't run the
// world's GW2SoundPlayer. Each effect instance gets ParticleEffects.Fit (no clip: every bone
// visible) for the emitters' depth bias and abs sizes under the skill's scale.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist.SkillFx
{
    public static class SkillFxImporter
    {
        public const float UnityScale = 0.0254f;

        [MenuItem("Castlemist/Import Skill Effects...")]
        static void Menu()
        {
            string abs = EditorUtility.OpenFolderPanel("skillfx-export folder (under Assets/)", Application.dataPath, "");
            if (string.IsNullOrEmpty(abs)) return;
            string rel = ToAssetPath(abs);
            if (rel == null) { EditorUtility.DisplayDialog("Castlemist", "Pick a folder under Assets/.", "OK"); return; }
            Log(Import(rel));
        }

        /// Batchmode: -executeMethod Castlemist.SkillFx.SkillFxImporter.BatchImport
        ///   -castlemistSkillFx Assets/<folder> [-castlemistSkills 44364,41258]
        public static void BatchImport()
        {
            string[] a = Environment.GetCommandLineArgs();
            string folder = Arg(a, "-castlemistSkillFx");
            string only = Arg(a, "-castlemistSkills");
            List<long> ids = only?.Split(',').Select(long.Parse).ToList();
            ImportSummary sum = Import(folder, ids);
            Log(sum);
            EditorApplication.Exit(sum.errors.Count == 0 ? 0 : 1);
        }

        /// Imports the skills of @p assetFolder (all, or @p onlySkills).
        public static ImportSummary Import(string assetFolder, IList<long> onlySkills = null)
        {
            string root = assetFolder.Replace('\\', '/').TrimEnd('/');
            EmptySkipped = 0;
            SkillMeshParticles.Reset();
            if (File.Exists(root + "/profession.json")) return ImportProfession(root, onlySkills);
            var sum = new ImportSummary();
            SkillSetFile set = SkillFxFiles.ReadSkillSet(File.ReadAllText(root + "/skill_set.json"));
            var ctx = MaterialContext.Create(sum.warnings, ShaderMode.Castlemist);
            ctx.ParticleDistortion = true;   // skill effects draw GW2's particle refraction (Castlemist/GW2 Distort)
            ctx.Uv1InUv4 = true;          // skillfx-export writes models as the world export does
            ctx.UnityScale = UnityScale;
            sum.shaderLine = ctx.Line;
            string outRoot = root + "/Unity";
            EnsureFolder(outRoot + "/Materials/Particles");
            // ParticleEffects reuses a particle .mat already on its shader: mark the existing ones
            // stale (another shader), so each is rebuilt in place once, with the current mapping
            // (same asset, same GUID; deleting them mid-import left the prefabs' references null).
            Shader stale = Shader.Find("Hidden/InternalErrorShader");
            foreach (string g in AssetDatabase.FindAssets("t:Material", new[] { outRoot + "/Materials/Particles" }))
            {
                var m = AssetDatabase.LoadAssetAtPath<Material>(AssetDatabase.GUIDToAssetPath(g));
                // a full import marks every particle material stale until it is rebuilt; a filtered one
                // (onlySkills) rebuilds only its skills' and must leave the rest (2026-11-05)
                if (onlySkills == null && m != null && stale != null && m.shader == ctx.ParticleShader) m.shader = stale;
            }
            EnsureFolder(outRoot + "/Effects");
            EnsureFolder(outRoot + "/Skills");

            var effects = new Dictionary<long, GameObject>();   // model -> Effects/<id>.prefab
            int notCopied = 0;
            string unlinkedPath = root + "/unlinked/unlinked.json";
            List<EffectRef> unlinked = File.Exists(unlinkedPath) ? SkillFxFiles.ReadUnlinked(File.ReadAllText(unlinkedPath)) : new List<EffectRef>();
            var seedSounds = new Dictionary<string, GameObject>(StringComparer.Ordinal);
            EnsureFolder(outRoot + "/Sounds");
            foreach (SkillRef sr in set.Skills)
            {
                if (onlySkills != null && !onlySkills.Contains(sr.Id)) continue;
                string skillPath = root + "/" + sr.Folder + "/skill.json";
                if (!File.Exists(skillPath))
                {
                    // A subset copy (README step 2) is normal; a skill asked for by id is not.
                    if (onlySkills != null) sum.errors.Add(skillPath + ": missing");
                    else ++notCopied;
                    continue;
                }
                SkillFile skill = SkillFxFiles.ReadSkill(File.ReadAllText(skillPath));
                LinkMantraCast(skill, unlinked, sum);

                // 2026-11-05: as a profession's skills (BuildSkill): Fit with the clip each effect names,
                // sounds, the turn to +Z. This path had no Fit at all (every emitter ran untimed).
                BuildSkill(root, skill, outRoot + "/Skills/" + sr.Id + "-" + SkillFxFiles.Slug(skill.Label) + ".prefab",
                           effects, seedSounds, ctx, outRoot, sum);
            }
            if (notCopied > 0)
                sum.warnings.Add(notCopied + " skill(s) in skill_set.json have no folder here (a subset copy): skipped");
            // Particle .mats an earlier import left directly in Materials/Particles (before the
            // per-model folders): nothing references them once every effect is rebuilt.
            if (onlySkills == null)
                foreach (string f in Directory.GetFiles(outRoot + "/Materials/Particles", "*.mat"))
                    AssetDatabase.DeleteAsset(f.Replace('\\', '/'));
            AssetDatabase.SaveAssets();
            return sum;
        }

        /// A profession export: every spec's skills -> Skills/<Spec>/<id>-<slug>.prefab.
        static ImportSummary ImportProfession(string root, IList<long> onlySkills)
        {
            var sum = new ImportSummary();
            ProfessionFile prof = SkillFxFiles.ReadProfession(File.ReadAllText(root + "/profession.json"));
            var ctx = MaterialContext.Create(sum.warnings, ShaderMode.Castlemist);
            ctx.ParticleDistortion = true;   // skill effects draw GW2's particle refraction (Castlemist/GW2 Distort)
            ctx.Uv1InUv4 = true;
            ctx.UnityScale = UnityScale;
            sum.shaderLine = ctx.Line;
            string outRoot = root + "/Unity";
            EnsureFolder(outRoot + "/Materials/Particles");
            Shader stale = Shader.Find("Hidden/InternalErrorShader");
            foreach (string g in AssetDatabase.FindAssets("t:Material", new[] { outRoot + "/Materials/Particles" }))
            {
                var m = AssetDatabase.LoadAssetAtPath<Material>(AssetDatabase.GUIDToAssetPath(g));
                // a full import marks every particle material stale until it is rebuilt; a filtered one
                // (onlySkills) rebuilds only its skills' and must leave the rest (2026-11-05)
                if (onlySkills == null && m != null && stale != null && m.shader == ctx.ParticleShader) m.shader = stale;
            }
            EnsureFolder(outRoot + "/Effects");
            EnsureFolder(outRoot + "/Sounds");
            GW2Sounds.ClearCache();
            var effects = new Dictionary<long, GameObject>();
            var sounds = new Dictionary<string, GameObject>(StringComparer.Ordinal);
            int notCopied = 0;
            string unlinkedPath = root + "/unlinked/unlinked.json";
            List<EffectRef> unlinked = File.Exists(unlinkedPath) ? SkillFxFiles.ReadUnlinked(File.ReadAllText(unlinkedPath)) : new List<EffectRef>();
            foreach (SpecRef spec in prof.Specs)
            {
                string specFolder = outRoot + "/Skills/" + Safe(spec.Name);
                foreach (SkillRef sr in spec.Skills)
                {
                    if (onlySkills != null && !onlySkills.Contains(sr.Id)) continue;
                    string skillPath = root + "/" + sr.Folder + "/skill.json";
                    if (!File.Exists(skillPath))
                    {
                        if (onlySkills != null) sum.errors.Add(skillPath + ": missing");
                        else ++notCopied;
                        continue;
                    }
                    SkillFile skill = SkillFxFiles.ReadSkill(File.ReadAllText(skillPath));
                    LinkMantraCast(skill, unlinked, sum);
                    EnsureFolder(specFolder);
                    BuildSkill(root, skill, specFolder + "/" + sr.Id + "-" + SkillFxFiles.Slug(skill.Label) + ".prefab",
                               effects, sounds, ctx, outRoot, sum);
                }
            }
            if (notCopied > 0)
                sum.warnings.Add(notCopied + " skill(s) in profession.json have no folder here (a subset copy): skipped");
            AssetDatabase.SaveAssets();
            return sum;
        }

        /// One skill prefab: effect and asset model instances (Fit under the skill's scale) and sound prefabs.
        static void BuildSkill(string root, SkillFile skill, string path, Dictionary<long, GameObject> effects,
                               Dictionary<string, GameObject> sounds, MaterialContext ctx, string outRoot, ImportSummary sum)
        {
            var go = new GameObject(skill.Id + " " + skill.Label);
            try
            {
                go.transform.localScale = Vector3.one * UnityScale;
                // GW2's forward is Unity's -Z in these exports (the Tome of Justice's book floats 1.4 m
                // toward -Z; the game shows it ahead of the player): turned to face +Z, VRChat's forward
                go.transform.localRotation = Quaternion.Euler(0f, 180f, 0f);
                var heard = new HashSet<string>(StringComparer.Ordinal);
                var anchors = new Dictionary<string, Transform>(StringComparer.Ordinal);
                foreach (EffectRef e in skill.Effects.Concat(skill.Assets))
                {
                    if (MisPaired(skill, e))
                    {
                        sum.warnings.Add("skill " + skill.Id + " (" + skill.Label + "): " + e.EiName + " (model " + e.Model + ") dropped: a log pairing of another skill");
                        continue;
                    }
                    // 2026-11-06: 53677 (hiGqF.lo1qH, the epilogues' "areas" stage) is a white dashed range ring the
                    // game does not draw for these skills (video 2026-11-05: Eternal Oasis, Unbroken Lines)
                    if (e.Model == 53677) continue;
                    if (e.Model != 0)
                    {
                        if (string.IsNullOrEmpty(e.Folder))
                            sum.warnings.Add("skill " + skill.Id + ": " + e.Codename + " (model " + e.Model + ") not exported: " + e.Error);
                        else
                        {
                            GameObject prefab;
                            if (!effects.TryGetValue(e.Model, out prefab))
                                effects[e.Model] = prefab = BuildEffect(root, e.Folder, e.Model, ctx, outRoot, sum);
                            if (prefab != null)
                            {
                                var inst = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
                                inst.name = e.Model + (string.IsNullOrEmpty(e.EiName) ? "" : " " + e.EiName);
                                // 2026-11-06: where a summoned gadget stands (golem log 2026-11-05 124920): Grasping Vines
                                // grab the target; the Seed Turret plants 144 in to the caster's right
                                bool onTarget = e.OnTarget || (skill.Id == 12453 && e.Model == 54111);
                                inst.transform.SetParent(SkillAttach.AnchorFor(go, anchors, e.Attach, e.Clip, skill.Id, sum.warnings, onTarget), false);
                                if (skill.Id == 12440 && e.Model == 59984)   // Healing Seed: planted at a targeted spot (range 240)
                                    inst.transform.localPosition += SkillAttach.Local(go, new Vector3(0f, 0f, 3f));
                                if (skill.Id == 12456 && e.Model == 60100)
                                    inst.transform.localPosition += SkillAttach.Local(go, new Vector3(144f * 0.0254f, 0f, 0f));   // metres, her right
                                string clip;
                                EffectClip.TryGetValue(e.Model, out clip);
                                // 2026-11-05: the clip the effect object names (+136), matched by token; the
                                // model's own pick (PlayClip) otherwise. The Tome of Justice's opening: castt.
                                string sidecar = ParticleEffects.SidecarFor(root + "/" + e.Folder, e.Model);
                                // 2026-11-05: a combo-field model holds every element's variant (firea/fireb,
                                // lighta/lightb, ...): the clip names the one shown, whatever animation plays
                                // (the family fallback found one for "light" and all 16 showed at once).
                                // 2026-11-06: and the element's own clips still play (fire04 -> fire08): they fade
                                // its materials in (firea diffade 0 -> 1, fireb 0 -> 1.2). Without them the ring
                                // on the ground and the rising fire stayed at 0.
                                bool variant = ClipVariant(ref inst, e.Clip);
                                string named = ClipByToken(sidecar, e.ClipToken) ?? ClipByFamily(sidecar, e.Clip);
                                if (named != null && named != clip && ApplyClip(e.Model, named, inst, outRoot, sum)) clip = named;
                                else if (named == null && !variant && e.ClipToken.Trim('0').Length > 0)
                                {
                                    // not an animation. An area stage (areas, areasa, arease) is the game's own
                                    // fade over the effect's duration: shown at full strength while the toggle is on.
                                    if (!(e.Clip.StartsWith("area", StringComparison.Ordinal) && AreaVisible(inst, outRoot)))
                                        sum.warnings.Add("skill " + skill.Id + ": " + e.Codename + " names clip " + e.Clip + " (" + e.ClipToken + "), not in model " + e.Model);
                                }
                                ParticleEffects.Fit(inst, sidecar, clip, UnityScale);
                                DropStillConstraints(inst);
                                SkillAttach.PlaceGround(go, inst, e);
                            }
                        }
                    }
                    if (!string.IsNullOrEmpty(e.SoundFolder) && heard.Add(e.SoundFolder))
                    {
                        GameObject sp;
                        if (!sounds.TryGetValue(e.SoundFolder, out sp))
                            sounds[e.SoundFolder] = sp = BuildSound(root, e.SoundFolder, outRoot, sum);
                        if (sp != null)
                        {
                            var inst = (GameObject)PrefabUtility.InstantiatePrefab(sp);
                            inst.transform.SetParent(go.transform, false);
                            inst.transform.localScale = Vector3.one / UnityScale;   // audio ranges are metres
                        }
                    }
                }
                if (skill.Id == 12456) GadgetAttack(go, root, 12455, new Vector3(144f * 0.0254f, 1.8f, 0f), 8f, path, effects, ctx, outRoot, sum);
                SkillAttach.AnimateProjectile(go, anchors, path, sum.warnings);
                // 2026-11-06: a skill with nothing to draw or play (GW2's internal / variant skills: 308 of 644
                // Guardian prefabs were empty roots) gets no prefab; an earlier import's empty one is removed.
                if (go.GetComponentsInChildren<Renderer>(true).Length == 0 && go.GetComponentsInChildren<AudioSource>(true).Length == 0)
                {
                    if (AssetDatabase.LoadAssetAtPath<GameObject>(path) != null) AssetDatabase.DeleteAsset(path);
                    EmptySkipped++;
                    return;
                }
                CapUncapped(go);
                bool ok;
                PrefabUtility.SaveAsPrefabAsset(go, path, out ok);
                if (!ok) sum.errors.Add(path + ": prefab not saved");
                else sum.prefabs++;
            }
            finally { Object.DestroyImmediate(go); }
        }

        /// 2026-11-05: a mantra's cast (the rune disc over the head while it charges) is one shared model (1764358)
        /// playing a clip per mantra: solacecast, potencecast, truthcast, lorecast, flamecast, liberationca (the
        /// clip names are cut to 12 letters). Nothing links or pairs it (the charges' logs pair their cone and
        /// symbol); the clip names the mantra, so "Mantra of X" takes the unlinked effect playing "<x>cast".
        static void LinkMantraCast(SkillFile skill, List<EffectRef> unlinked, ImportSummary sum)
        {
            const string prefix = "Mantra of ";
            if (skill.Label == null || !skill.Label.StartsWith(prefix, StringComparison.Ordinal)) return;
            string want = skill.Label.Substring(prefix.Length).ToLowerInvariant() + "cast";
            foreach (EffectRef e in unlinked)
            {
                if (string.IsNullOrEmpty(e.Clip) || e.Clip.Length < 4) continue;
                // "<x>cast", or cut to 12 letters ("liberationca"): longer than the bare name (the "liberation" clip is not the cast)
                if (e.Clip != want && !(want.StartsWith(e.Clip, StringComparison.Ordinal) && e.Clip.Length > want.Length - 4)) continue;
                if (skill.Effects.Exists(x => x.Codename == e.Codename)) continue;
                skill.Effects.Add(e);
                sum.warnings.Add("skill " + skill.Id + " (" + skill.Label + "): cast " + e.Codename + " (model " + e.Model + ", clip " + e.Clip + ") linked by its clip name");
            }
        }

        /// 2026-11-05: an arcdps pairing (docs/research/gw2-skill-effects.md) gives an effect to the skill seen with it
        /// most, so a mantra charge or a tome opened mid axe chain lands on Core Cleave / Searing Slash / Bleeding
        /// Edge (and Tome of Resolve's opening on Ashes of the Just). Elite Insights names those effects: a mantra
        /// effect belongs to a mantra (its charges' skills carry only their id as a label), a tome's opening to it.
        static bool MisPaired(SkillFile skill, EffectRef e)
        {
            string ei = e.EiName ?? "", label = skill.Label ?? "";
            // unnamed: an id or a codename ("44187", "Bp5rI.Hzfni"), as mantra charges are
            bool unnamed = label.Length > 0 && (label.All(char.IsDigit) || label.Contains("."));
            // Mantra of Flame's charges are named (Flame Rush, Flame Surge)
            bool flameCharge = ei.Contains("MantraOfFlame") && label.StartsWith("Flame ", StringComparison.Ordinal);
            if (ei.Contains("MantraOf") && !unnamed && !flameCharge && label.IndexOf("Mantra", StringComparison.OrdinalIgnoreCase) < 0) return true;
            if (ei.Contains("TomeOf") && ei.EndsWith("Open") && label.IndexOf("Tome", StringComparison.OrdinalIgnoreCase) < 0 && !unnamed) return true;
            return false;
        }

        /// sounds/<id>/ -> Sounds/<id>.prefab: one AudioSource per sound of the script (its first file;
        /// GW2 picks one by weight, UNPROVEN which), play on awake, loop when the script loops it.
        static GameObject BuildSound(string root, string folderRel, string outRoot, ImportSummary sum)
        {
            string folder = root + "/" + folderRel;
            string id = folderRel.Substring(folderRel.LastIndexOf('/') + 1);
            GW2Sounds.Sidecar sc = GW2Sounds.Load(folder + "/" + id + "_sounds.json");
            if (sc == null || sc.Sounds.Count == 0) { sum.warnings.Add(folder + ": no sounds"); return null; }
            var go = new GameObject("Sound " + id);
            try
            {
                foreach (GW2Sounds.Sound s in sc.Sounds)
                {
                    if (s.Paths.Count == 0) continue;
                    var clip = AssetDatabase.LoadAssetAtPath<AudioClip>(folder + "/" + s.Paths[0]);
                    if (clip == null) { sum.warnings.Add(folder + "/" + s.Paths[0] + ": did not import"); continue; }
                    var child = new GameObject(string.IsNullOrEmpty(s.Name) ? clip.name : s.Name);
                    child.transform.SetParent(go.transform, false);
                    var src = child.AddComponent<AudioSource>();
                    src.clip = clip;
                    src.playOnAwake = true;
                    src.loop = s.Loop;
                    src.spatialBlend = 1f;
                    src.dopplerLevel = 0f;
                    src.volume = Mathf.Clamp01(s.Volumes[0] * sc.Volume * (s.VolMin + s.VolMax) * 0.5f);
                    src.pitch = Mathf.Clamp((s.PitchMin + s.PitchMax) * 0.5f, 0.1f, 3f);
                    GW2Sounds.Rolloff(src, s.Rolloff);
                }
                string path = outRoot + "/Sounds/" + id + ".prefab";
                bool ok;
                GameObject saved = PrefabUtility.SaveAsPrefabAsset(go, path, out ok);
                if (!ok) { sum.errors.Add(path + ": prefab not saved"); return null; }
                return saved;
            }
            finally { Object.DestroyImmediate(go); }
        }

        /// One effect model -> Effects/<id>.prefab: its materials, the .fbx (or an empty root) and
        /// its particle systems. Null when it cannot be built (the reason is in @p sum).
        static GameObject BuildEffect(string root, string folderRel, long id, MaterialContext ctx, string outRoot, ImportSummary sum)
        {
            string folder = root + "/" + folderRel;
            string matsPath = folder + "/materials.json";
            if (!File.Exists(matsPath)) { sum.errors.Add(matsPath + ": missing"); return null; }
            MaterialsFile mf;
            try { mf = MaterialsFile.Parse(File.ReadAllText(matsPath), matsPath); }
            catch (ManifestException ex) { sum.errors.Add(ex.Message); return null; }

            // Mesh materials, as WorldImporter.Materials (no shared keys, no dark decals, no scroll).
            string matFolder = outRoot + "/Materials/" + id;
            EnsureFolder(matFolder);
            var remap = new Dictionary<string, Material>(StringComparer.Ordinal);
            var entryOf = new Dictionary<Material, MaterialsFile.MaterialEntry>();
            var seen = new Dictionary<string, int>(StringComparer.Ordinal);
            foreach (MaterialsFile.MaterialEntry me in mf.Materials)
            {
                int k;
                seen.TryGetValue(me.Name, out k);
                seen[me.Name] = k + 1;
                if (!me.UsedByMeshes) continue;
                // PoiyomiMaterials routes the distortion, parallax and void materials to their shaders first
                Material mat = PoiyomiMaterials.BuildModelMaterial(ctx, me, folder, false, null, matFolder + "/" + Safe(me.FileName) + ".mat");
                foreach (string key in FbxMaterialNames(me, k)) remap[key] = mat;
                if (mat != null) entryOf[mat] = me;
                sum.materials++;
            }

            GameObject inst;
            string fbx = folder + "/" + id + ".fbx";
            if (File.Exists(fbx))
            {
                var mi = AssetImporter.GetAtPath(fbx) as ModelImporter;
                if (mi == null) { sum.errors.Add(fbx + ": not imported as a model (refresh the AssetDatabase)"); return null; }
                CastlemistPostprocessor.ApplyModelSettings(mi, folderRel + "/" + id + ".fbx");
                mi.importCameras = false;
                mi.importLights = false;
                foreach (KeyValuePair<string, Material> kv in remap)
                    mi.AddRemap(new AssetImporter.SourceAssetIdentifier(typeof(Material), kv.Key), kv.Value);
                // 2026-11-04: effect models play a clip (GW2 never shows them in zeropose, which hides
                // the effect bones and so every emitter): the skin and clips are imported, looping.
                string clipName = PlayClip(ParticleEffects.SidecarFor(folder, id));
                // 2026-11-06: a summoned gadget (a skill's type-199 asset: Seed Turret's plant 60100, Grasping
                // Vines' roots 54111) plays its own clips. 60100 has no particle sidecar, so its 9 clips were
                // never imported and the turret stood still; 54111 played Launch once and froze.
                bool gadget = GadgetModel(fbx);
                if (gadget && clipName == null) clipName = "?";
                if (clipName != null)
                {
                    mi.animationType = ModelImporterAnimationType.Generic;
                    mi.importAnimation = true;
                    ModelImporterClipAnimation[] clips = mi.clipAnimations;
                    if (clips == null || clips.Length == 0) clips = mi.defaultClipAnimations;
                    foreach (ModelImporterClipAnimation ca in clips) ca.loopTime = true;
                    mi.clipAnimations = clips;
                }
                else
                {
                    mi.animationType = ModelImporterAnimationType.None;
                    mi.importAnimation = false;
                }
                mi.SaveAndReimport();
                if (clipName != null && mi.clipAnimations.Length == 0)
                {
                    // defaultClipAnimations is only filled after the first import with animation on
                    ModelImporterClipAnimation[] clips = mi.defaultClipAnimations;
                    foreach (ModelImporterClipAnimation ca in clips) ca.loopTime = true;
                    mi.clipAnimations = clips;
                    mi.SaveAndReimport();
                }
                if (gadget) clipName = GadgetClip(fbx) ?? (clipName == "?" ? null : clipName);
                inst = (GameObject)PrefabUtility.InstantiatePrefab(AssetDatabase.LoadAssetAtPath<GameObject>(fbx));
                // 2026-11-07: the effect meshes become mesh particles (SkillMeshParticles) before any clip is built, so
                // the clips' meshVis toggles and material curves bind the particle renderers
                DropLods(inst);
                SkillMeshParticles.Convert(inst, fbx, outRoot + "/Meshes/" + id, matFolder, entryOf, id.ToString());
                EffectClip.Remove(id);
                ModelInfo[id] = new EffectModelInfo { Fbx = fbx, EntryOf = entryOf, Sidecar = ParticleEffects.SidecarFor(folder, id) };
                if (clipName != null && ApplyClip(id, clipName, inst, outRoot, sum)) EffectClip[id] = clipName;
            }
            else
            {
                sum.warnings.Add("model " + id + ": no .fbx (skillfx-export --fbx): particles only");
                inst = new GameObject(id.ToString());
            }
            try
            {
                inst.name = id.ToString();
                string sidecar = ParticleEffects.SidecarFor(folder, id);
                // One particle folder per model: materials.json names repeat across models for
                // different textures (Mat_19092 is four textures in five Firebrand models), and
                // ParticleEffects keys the .mat by that name.
                string ptcFolder = outRoot + "/Materials/Particles/" + id;
                EnsureFolder(ptcFolder);
                if (sidecar != null)
                    sum.particleSystems += ParticleEffects.AddTo(inst, sidecar, mf, folder, ctx, ptcFolder, sum.warnings);
                if (WorldLights) AddEffectLights(inst, sidecar);   // never on avatars (the user, 2026-11-06)
                DropLods(inst);
                DecalBoxRoots(inst);
                NoShadows(inst);
                CapUncapped(inst);
                string path = outRoot + "/Effects/" + id + ".prefab";
                bool ok;
                GameObject saved = PrefabUtility.SaveAsPrefabAsset(inst, path, out ok);
                if (!ok) { sum.errors.Add(path + ": prefab not saved"); return null; }
                return saved;
            }
            finally { Object.DestroyImmediate(inst); }
        }

        /// 2026-11-05: no renderer of a skill effect casts or receives shadows.
        /// 2026-11-06 (the user: "the turret is supposed to fire"): a summoned gadget's own attack (Seed Turret 12456's
        /// plant fires skill 12455: a muzzle at its head, a seed flying to the target, the hit there), once a cycle of
        /// @p period seconds (the gadget's launch + reload clips: 3 + 5 s). @p from: the muzzle in metres, the caster's
        /// frame. An Animator on "Gadget attack" shows each part in its window and flies the shot.
        static void GadgetAttack(GameObject go, string root, long attackSkill, Vector3 from, float period, string prefabPath,
                                 Dictionary<long, GameObject> effects, MaterialContext ctx, string outRoot, ImportSummary sum)
        {
            string dir = Directory.Exists(root + "/skills") ? Directory.GetDirectories(root + "/skills", attackSkill + "-*").FirstOrDefault() : null;
            if (dir == null || !File.Exists(dir + "/skill.json")) { sum.warnings.Add("gadget attack " + attackSkill + ": no skill.json"); return; }
            SkillFile atk = SkillFxFiles.ReadSkill(File.ReadAllText(dir + "/skill.json"));
            var holder = new GameObject("Gadget attack");
            holder.transform.SetParent(go.transform, false);
            Vector3 to = new Vector3(0f, 1.0f, SkillAttach.TargetDistance);
            const float flight = 0.5f;
            var parts = new List<KeyValuePair<Transform, Vector2>>();   // part, its window [start, end] in the cycle
            Transform shot = null;
            foreach (EffectRef e in atk.Effects)
            {
                if (e.Model == 0 || string.IsNullOrEmpty(e.Folder)) continue;
                GameObject prefab;
                if (!effects.TryGetValue(e.Model, out prefab)) effects[e.Model] = prefab = BuildEffect(root, e.Folder, e.Model, ctx, outRoot, sum);
                if (prefab == null) continue;
                bool proj = e.Attach == "projectile", hit = !proj && e.Clip.StartsWith("hit", StringComparison.Ordinal);
                var part = new GameObject(proj ? "shot" : hit ? "hit" : "muzzle").transform;
                part.SetParent(holder.transform, false);
                part.localPosition = SkillAttach.Local(go, hit ? to : from);
                var inst = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
                inst.name = e.Model.ToString();
                inst.transform.SetParent(part, false);
                string clip;
                EffectClip.TryGetValue(e.Model, out clip);
                string sidecar = ParticleEffects.SidecarFor(root + "/" + e.Folder, e.Model);
                string named = ClipByToken(sidecar, e.ClipToken) ?? ClipByFamily(sidecar, e.Clip);
                if (named != null && named != clip && ApplyClip(e.Model, named, inst, outRoot, sum)) clip = named;
                ParticleEffects.Fit(inst, sidecar, clip, UnityScale);
                if (proj) shot = part;
                parts.Add(new KeyValuePair<Transform, Vector2>(part, proj ? new Vector2(0f, flight) : hit ? new Vector2(flight, flight + 1.5f) : new Vector2(0f, 1.0f)));
            }
            if (parts.Count == 0) { Object.DestroyImmediate(holder); return; }
            var ac = new AnimationClip { name = "gadget_attack" };
            foreach (KeyValuePair<Transform, Vector2> kv in parts)
            {
                string p = kv.Key.name;
                var on = new AnimationCurve(new Keyframe(0f, kv.Value.x <= 0f ? 1f : 0f), new Keyframe(kv.Value.x, 1f), new Keyframe(kv.Value.y, 0f), new Keyframe(period, 0f));
                for (int i = 0; i < on.length; ++i) { AnimationUtility.SetKeyLeftTangentMode(on, i, AnimationUtility.TangentMode.Constant); AnimationUtility.SetKeyRightTangentMode(on, i, AnimationUtility.TangentMode.Constant); }
                ac.SetCurve(p, typeof(GameObject), "m_IsActive", on);
            }
            if (shot != null)
            {
                Vector3 a = SkillAttach.Local(go, from), b = SkillAttach.Local(go, to);
                for (int k = 0; k < 3; ++k)
                    ac.SetCurve(shot.name, typeof(Transform), "m_LocalPosition." + "xyz"[k], new AnimationCurve(new Keyframe(0f, a[k]), new Keyframe(flight, b[k]), new Keyframe(period, b[k])));
            }
            var st = AnimationUtility.GetAnimationClipSettings(ac);
            st.loopTime = true;
            AnimationUtility.SetAnimationClipSettings(ac, st);
            string basePath = prefabPath.Substring(0, prefabPath.Length - ".prefab".Length);
            ac = SkillFxAssets.Clip(ac, basePath + "_gadget_attack.anim");
            var ctrl = SkillFxAssets.Sequence(basePath + "_gadget_attack.controller", new[] { ac }, false);
            var an = holder.AddComponent<Animator>();
            an.runtimeAnimatorController = ctrl;
            an.cullingMode = AnimatorCullingMode.AlwaysAnimate;
        }

        /// 2026-11-06: a volume decal reads the scene point in its renderer's object space, the box's +-1. A skinned box's
        /// object space is the renderer's root bone; Stalwart Stand's rune box (1764441, cruciaxepoun) is scaled ~120x by
        /// its own animated bone, so every point fell outside and the rune circle never drew. Its root bone becomes the
        /// bone that carries it (the heaviest weight), as GW2's box matrix is.
        static void DecalBoxRoots(GameObject inst)
        {
            foreach (SkinnedMeshRenderer smr in inst.GetComponentsInChildren<SkinnedMeshRenderer>(true))
            {
                Material m = smr.sharedMaterial;
                if (m == null || !m.HasProperty("_UseVolDecal") || m.GetFloat("_UseVolDecal") < 0.5f) continue;
                Mesh mesh = smr.sharedMesh;
                if (mesh == null || smr.bones == null || smr.bones.Length == 0) continue;
                var w = new float[smr.bones.Length];
                foreach (BoneWeight bw in mesh.boneWeights)
                {
                    if (bw.boneIndex0 < w.Length) w[bw.boneIndex0] += bw.weight0;
                    if (bw.boneIndex1 < w.Length) w[bw.boneIndex1] += bw.weight1;
                }
                int best = 0;
                for (int k = 1; k < w.Length; ++k) if (w[k] > w[best]) best = k;
                if (smr.bones[best] != null) smr.rootBone = smr.bones[best];
            }
        }

        /// 2026-11-06: a mesh's lower LODs ("x_LOD1" beside "x") drew on top of it: 57k triangles on Musa's HUD, and
        /// double brightness on the additive ones (Radiant Recovery's torus). GW2 shows LOD0 up close; the others go.
        static void DropLods(GameObject inst)
        {
            var rs = inst.GetComponentsInChildren<Renderer>(true).Where(SkillMeshParticles.IsEffectMesh).ToList();
            var names = new HashSet<string>(rs.Select(r => r.name), StringComparer.Ordinal);
            var drop = rs.Where(r =>
            {
                var m = System.Text.RegularExpressions.Regex.Match(r.name, @"^(.*)_LOD([1-9]\d*)$");
                return m.Success && (names.Contains(m.Groups[1].Value) || names.Contains(m.Groups[1].Value + "_LOD0"));
            }).ToList();
            if (drop.Count == 0) return;
            if (PrefabUtility.IsPartOfPrefabInstance(inst))
                PrefabUtility.UnpackPrefabInstance(inst, PrefabUnpackMode.Completely, InteractionMode.AutomatedAction);
            foreach (Renderer r in drop) SkillMeshParticles.Remove(r);
        }

        /// 2026-11-06 (the user): effect lights belong in worlds, NEVER on avatars. Skill effects go on avatars, so the
        /// importer makes no lights unless a world import sets this (CASTLEMIST_FX_WORLD_LIGHTS=1).
        public static bool WorldLights = Environment.GetEnvironmentVariable("CASTLEMIST_FX_WORLD_LIGHTS") == "1";

        const string LightPrefix = "GW2 FX light ";

        /// 2026-11-06: the model's effect lights (sidecar effectLights: ModelLightData) as point lights on their
        /// bones: colour, intensity, range = farDistance (GW2 units to metres; a light's range ignores the scale),
        /// no shadows. GW2 lights the ground and anything near with them (Scorched Aftermath's white wash,
        /// the golem turning cyan); 80 Guardian effect models carry one. A clip's light track sets the intensity.
        static void AddEffectLights(GameObject inst, string sidecar)
        {
            if (sidecar == null || !File.Exists(sidecar)) return;
            var doc = MiniJson.Parse(File.ReadAllText(sidecar)) as Dictionary<string, object>;
            object lo;
            if (doc == null || !doc.TryGetValue("effectLights", out lo) || !(lo is List<object> lights)) return;
            foreach (object o in lights)
            {
                var l = o as Dictionary<string, object>;
                if (l == null) continue;
                string boneName = l.TryGetValue("bone", out object bo) ? bo as string : null;
                Transform bone = boneName != null ? FindDeep(inst.transform, boneName) : null;
                if (bone == null) bone = inst.transform;
                var go = new GameObject(LightPrefix + (boneName ?? "light"));
                go.transform.SetParent(bone, false);
                var light = go.AddComponent<Light>();
                light.type = LightType.Point;
                var c = l.TryGetValue("color", out object co) ? co as List<object> : null;
                light.color = c != null && c.Count >= 3 ? new Color(F(c[0]), F(c[1]), F(c[2])) : Color.white;
                light.intensity = l.TryGetValue("intensity", out object io) ? F(io) : 1f;
                light.range = Mathf.Max((l.TryGetValue("farDistance", out object fo) ? F(fo) : 300f) * UnityScale, 0.1f);
                light.shadows = LightShadows.None;
            }
        }

        static float F(object o) => o is double d ? (float)d : o is long n ? n : o is int i ? i : 0f;

        /// (mesh name, the toggle times of its bone in @p clip) for each sidecar meshVis entry the clip keys.
        static IEnumerable<KeyValuePair<string, List<float>>> MeshVisKeys(string sidecar, string clip)
        {
            if (sidecar == null || !File.Exists(sidecar)) yield break;
            var doc = MiniJson.Parse(File.ReadAllText(sidecar)) as Dictionary<string, object>;
            if (doc == null || !doc.TryGetValue("meshVis", out object mo) || !(mo is Dictionary<string, object> meshVis)) yield break;
            if (!doc.TryGetValue("clips", out object co) || !(co is List<object> clips)) yield break;
            Dictionary<string, object> bv = null;
            foreach (object o in clips)
                if (o is Dictionary<string, object> c && c.TryGetValue("name", out object n) && (n as string) == clip
                    && c.TryGetValue("boneVis", out object b)) bv = b as Dictionary<string, object>;
            if (bv == null) yield break;
            foreach (KeyValuePair<string, object> kv in meshVis)
            {
                string bone = kv.Value as string;
                if (bone == null || !bv.TryGetValue(bone, out object ko) || !(ko is List<object> keys)) continue;
                yield return new KeyValuePair<string, List<float>>(kv.Key, keys.Select(F).ToList());
            }
        }

        /// (bone, intensity) of @p clip's light tracks in the sidecar.
        static IEnumerable<KeyValuePair<string, float>> LightTracks(string sidecar, string clip)
        {
            if (sidecar == null || !File.Exists(sidecar)) yield break;
            var doc = MiniJson.Parse(File.ReadAllText(sidecar)) as Dictionary<string, object>;
            object co;
            if (doc == null || !doc.TryGetValue("clips", out co) || !(co is List<object> clips)) yield break;
            foreach (object o in clips)
            {
                var c = o as Dictionary<string, object>;
                if (c == null || !(c.TryGetValue("name", out object n) && (n as string) == clip)) continue;
                if (!c.TryGetValue("effectTracks", out object to) || !(to is List<object> tracks)) yield break;
                foreach (object t in tracks)
                {
                    var tr = t as Dictionary<string, object>;
                    if (tr == null || !(tr.TryGetValue("target", out object tg) && (tg as string) == "light")) continue;
                    var ini = tr.TryGetValue("initial", out object io) ? io as List<object> : null;
                    string b = tr.TryGetValue("bone", out object bo) ? bo as string : null;
                    if (b != null && ini != null && ini.Count > 0) yield return new KeyValuePair<string, float>(b, F(ini[0]));
                }
            }
        }

        static Transform FindDeep(Transform t, string name)
        {
            if (t.name == name) return t;
            foreach (Transform c in t) { Transform r = FindDeep(c, name); if (r != null) return r; }
            return null;
        }

        static void NoShadows(GameObject go)
        {
            foreach (Renderer r in go.GetComponentsInChildren<Renderer>(true))
            {
                r.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off;
                r.receiveShadows = false;
            }
        }

        /// What a model's clips need after BuildEffect (a skill's effect object may name another clip).
        sealed class EffectModelInfo
        {
            public string Fbx, Sidecar;
            public Dictionary<Material, MaterialsFile.MaterialEntry> EntryOf;
        }
        static readonly Dictionary<long, EffectModelInfo> ModelInfo = new Dictionary<long, EffectModelInfo>();
        static readonly HashSet<string> Built = new HashSet<string>(StringComparer.Ordinal);
        /// Skills left without a prefab this import (nothing to draw or play).
        public static int EmptySkipped;

        /// Gives @p inst (an instance of model @p id) an Animator playing @p clipName ("a+b": in turn,
        /// the last looping), each part with its material curves; the controller is
        /// Effects/<id>_<clip>.controller (built once per import). False when the clip is not in the FBX.
        /// A renderer's variant group: its name without "_<n>" / "_LOD<n>" and a final a/b ("firea_9" -> "fire").
        static string VariantGroup(string name)
        {
            string n = System.Text.RegularExpressions.Regex.Replace(name, @"(_LOD\d+)?(_\d+)?$", "");
            return n.Length > 1 && (n.EndsWith("a") || n.EndsWith("b")) ? n.Substring(0, n.Length - 1) : n;
        }

        /// The element variants of a combo-field model (2476931, 2476933): one is shown, the clip names it.
        static readonly HashSet<string> Elements = new HashSet<string>(StringComparer.Ordinal)
        { "air", "darkness", "default", "earth", "ethereal", "fire", "frost", "light", "poison", "water", "smoke", "lightning" };

        /// Keeps only the renderers of the element variant @p clip names (the model has three or more).
        /// 2026-11-05: the others are deleted, not hidden: VRChat counts an inactive mesh's triangles (a symbol
        /// carried 16 discs of 2208). The default, area-stage and decal-volume meshes stay. The instance is
        /// unpacked to delete them.
        static bool ClipVariant(ref GameObject inst, string clip)
        {
            if (string.IsNullOrEmpty(clip) || !Elements.Contains(clip)) return false;
            var rs = inst.GetComponentsInChildren<Renderer>(true).Where(SkillMeshParticles.IsEffectMesh).ToList();
            var groups = new HashSet<string>(rs.Select(r => VariantGroup(r.name)).Where(Elements.Contains), StringComparer.Ordinal);
            if (groups.Count < 3 || !groups.Contains(clip)) return false;
            if (PrefabUtility.IsPartOfPrefabInstance(inst))
                PrefabUtility.UnpackPrefabInstance(inst, PrefabUnpackMode.Completely, InteractionMode.AutomatedAction);
            foreach (Renderer r in rs)
            {
                string g = VariantGroup(r.name);
                if (g == clip || !Elements.Contains(g)) continue;
                SkillMeshParticles.Remove(r);
            }
            return true;
        }

        /// 2026-11-05: an animated model's emitter follows its bone by a PositionConstraint (ParticleEffects).
        /// Where the instance's clips never move that bone (or a parent of it), the constraint does nothing and
        /// is removed: a skill carried 20-80 of them, the avatar thousands.
        static void DropStillConstraints(GameObject inst)
        {
            var pcs = inst.GetComponentsInChildren<UnityEngine.Animations.PositionConstraint>(true);
            if (pcs.Length == 0) return;
            var moving = new HashSet<Transform>();
            foreach (Animator an in inst.GetComponentsInChildren<Animator>(true))
            {
                if (an.runtimeAnimatorController == null) continue;
                foreach (AnimationClip c in an.runtimeAnimatorController.animationClips.Distinct())
                    foreach (EditorCurveBinding b in AnimationUtility.GetCurveBindings(c))
                    {
                        if (b.type != typeof(Transform)) continue;
                        Transform t = b.path.Length == 0 ? an.transform : an.transform.Find(b.path);
                        if (t == null || moving.Contains(t)) continue;
                        AnimationCurve cv = AnimationUtility.GetEditorCurve(c, b);
                        if (cv == null || cv.length == 0) continue;
                        float rest = RestValue(t, b.propertyName);
                        if (float.IsNaN(rest) || cv.keys.Any(k => Mathf.Abs(k.value - rest) > 1e-4f)) moving.Add(t);
                    }
            }
            foreach (var pc in pcs)
            {
                Transform src = pc.sourceCount > 0 ? pc.GetSource(0).sourceTransform : null;
                if (src == null) continue;
                bool moves = false;
                for (Transform t = src; t != null; t = t.parent)
                    if (moving.Contains(t)) { moves = true; break; }
                if (!moves) Object.DestroyImmediate(pc);
            }
        }

        /// The rest value of a transform curve's property (m_LocalPosition.x, ...); NaN if not known.
        static float RestValue(Transform t, string prop)
        {
            int dot = prop.LastIndexOf('.');
            if (dot < 0 || dot + 1 >= prop.Length) return float.NaN;
            int axis = "xyzw".IndexOf(prop[dot + 1]);
            string f = prop.Substring(0, dot);
            if (axis < 0) return float.NaN;
            Quaternion q = t.localRotation;
            if (f == "m_LocalPosition" && axis < 3) return t.localPosition[axis];
            if (f == "m_LocalScale" && axis < 3) return t.localScale[axis];
            if (f == "m_LocalRotation") return new Vector4(q.x, q.y, q.z, q.w)[axis];
            if (f == "localEulerAnglesRaw" && axis < 3) return t.localEulerAngles[axis];
            return float.NaN;
        }

        /// The fades an area stage's clip would raise: _AlphaScale and the blocks' own diffade (x).
        static readonly string[] FadeVectors = { "_IsDiffade", "_TnDiffade", "_LsDiffade", "_FrDiffade" };

        /// Scalar fades: _AlphaScale, and the twirl's texmult (55051: Wall of Reflection's sheet rests at 0).
        static readonly string[] FadeFloats = { "_AlphaScale", "_TwirlTexMult" };

        static bool Faded(Material m) =>
            FadeFloats.Any(f => m.HasProperty(f) && m.GetFloat(f) <= 1e-4f && (f != "_TwirlTexMult" || m.GetFloat("_UseTwirl") > 0.5f)) ||
            FadeVectors.Any(v => m.HasProperty(v) && m.GetVector(v).x <= 1e-4f);

        /// Gives the instance's meshes whose fade rests at 0 a copy at 1; false if none.
        static bool AreaVisible(GameObject inst, string outRoot)
        {
            bool any = false;
            string dir = outRoot + "/Materials/Area";
            foreach (Renderer r in inst.GetComponentsInChildren<Renderer>(true))
            {
                if (!SkillMeshParticles.IsEffectMesh(r)) continue;
                Material[] ms = r.sharedMaterials;
                bool changed = false;
                for (int i = 0; i < ms.Length; ++i)
                {
                    Material m = ms[i];
                    if (m == null || m.name.EndsWith("_on", StringComparison.Ordinal) || !Faded(m)) continue;
                    EnsureFolder(dir);
                    string path = dir + "/" + m.name + "_on.mat";
                    Material on = AssetDatabase.LoadAssetAtPath<Material>(path);
                    if (on == null)
                    {
                        on = new Material(m) { name = m.name + "_on" };
                        AssetDatabase.CreateAsset(on, path);
                    }
                    SkillMeshParticles.CopyFlags(m, on);   // a copy made before its mesh became a particle
                    foreach (string f in FadeFloats)
                        if (on.HasProperty(f) && on.GetFloat(f) <= 1e-4f) on.SetFloat(f, 1f);
                    foreach (string v in FadeVectors)
                        if (on.HasProperty(v) && on.GetVector(v).x <= 1e-4f)
                        {
                            Vector4 x = on.GetVector(v);
                            x.x = 1f;
                            on.SetVector(v, x);
                        }
                    EditorUtility.SetDirty(on);
                    ms[i] = on;
                    changed = true;
                }
                if (changed) { r.sharedMaterials = ms; any = true; }
            }
            return any;
        }

        static bool ApplyClip(long id, string clipName, GameObject inst, string outRoot, ImportSummary sum)
        {
            EffectModelInfo info;
            if (!ModelInfo.TryGetValue(id, out info)) return false;
            string ctrlPath = outRoot + "/Effects/" + id + "_" + Safe(clipName) + ".controller";
            var ctrl = AssetDatabase.LoadAssetAtPath<UnityEditor.Animations.AnimatorController>(ctrlPath);
            if (ctrl == null || !Built.Contains(ctrlPath))
            {
                var parts = new List<AnimationClip>();
                bool loopAll = clipName.EndsWith("~", StringComparison.Ordinal);
                foreach (string part in clipName.TrimEnd('~').Split('+'))
                {
                    AnimationClip pc = FindClip(info.Fbx, part);
                    if (pc == null) { sum.warnings.Add("model " + id + ": clip " + part + " not in its FBX: stays in its rest pose"); return false; }
                    parts.Add(WithConstants(pc, inst, info.EntryOf, part, outRoot + "/Effects/" + id + "_" + Safe(part) + ".anim", clipName.Contains('+'), info.Sidecar));
                }
                if (parts.Count > 1)
                {
                    AnimationClipSettings st0 = AnimationUtility.GetAnimationClipSettings(parts[0]);
                    if (st0.loopTime) { st0.loopTime = false; AnimationUtility.SetAnimationClipSettings(parts[0], st0); }
                }
                if (loopAll && parts.Count > 1)
                {
                    // "a+b~": the whole sequence repeats (the turret: launch, reload, launch, ...)
                    AnimationClipSettings sl = AnimationUtility.GetAnimationClipSettings(parts[parts.Count - 1]);
                    if (sl.loopTime) { sl.loopTime = false; AnimationUtility.SetAnimationClipSettings(parts[parts.Count - 1], sl); }
                }
                // 2026-11-06: rebuilt in place (SkillFxAssets): delete + recreate left null controllers in a live editor
                ctrl = SkillFxAssets.Sequence(ctrlPath, parts, loopAll);
                Built.Add(ctrlPath);
            }
            var anim = inst.GetComponent<Animator>();
            if (anim == null) anim = inst.AddComponent<Animator>();   // Unity's fake null defeats ??
            anim.runtimeAnimatorController = ctrl;
            anim.applyRootMotion = false;
            anim.cullingMode = AnimatorCullingMode.AlwaysAnimate;
            return true;
        }

        /// GW2's bone-name token64 (gw2model.hpp tokenizeBoneName): the leaf after the last ':', its
        /// letters 5 bits each LSB first (a-z / A-Z -> 1..26, 12 at most), a two-digit suffix folded
        /// into the top nibble as (last + 10 x second) & 0xF of their ASCII codes.
        public static ulong Token64(string name)
        {
            int c = name.LastIndexOf(':');
            if (c >= 0) name = name.Substring(c + 1);
            int end = name.Length;
            ulong top = 0;
            if (end >= 2 && char.IsDigit(name[end - 1]) && char.IsDigit(name[end - 2]))
            {
                top = ((ulong)name[end - 1] + 10UL * name[end - 2]) & 0xF;
                end -= 2;
            }
            ulong tok = top << 60;
            for (int k = 0, i = 0; k < end && i < 60; ++k, i += 5)
            {
                char ch = name[k];
                ulong v = ch >= 'a' && ch <= 'z' ? (ulong)(ch - 96) : ch >= 'A' && ch <= 'Z' ? (ulong)(ch - 64) : 0;
                tok |= v << i;
            }
            return tok;
        }

        /// The clip of @p sidecar whose token64 is @p hex (an effect object's +136), or null.
        static string ClipByToken(string sidecar, string hex)
        {
            ulong want;
            if (sidecar == null || string.IsNullOrEmpty(hex) ||
                !ulong.TryParse(hex, System.Globalization.NumberStyles.HexNumber, null, out want) || want == 0) return null;
            var doc = MiniJson.Parse(File.ReadAllText(sidecar)) as Dictionary<string, object>;
            var list = doc != null && doc.TryGetValue("clips", out object co) ? co as List<object> : null;
            if (list == null) return null;
            foreach (object o in list)
                if (o is Dictionary<string, object> c && c.TryGetValue("name", out object n) && n is string name && Token64(name) == want)
                    return name;
            return null;
        }

        /// 2026-11-05: when no clip has the token, the clips named @p family + digits ("areas" ->
        /// areas04 / areas08 / areas12: the client picks one at runtime, by the area's size UNPROVEN):
        /// the one that shows the most meshes (boneVis > 0), then the longest. Null if none.
        static string ClipByFamily(string sidecar, string family)
        {
            if (sidecar == null || string.IsNullOrEmpty(family)) return null;
            var doc = MiniJson.Parse(File.ReadAllText(sidecar)) as Dictionary<string, object>;
            var list = doc != null && doc.TryGetValue("clips", out object co) ? co as List<object> : null;
            if (list == null) return null;
            // the phases as PlayClip reads them: <fam>04 intro + <fam>08 loop (CM_FAMILY_PICK=vis: most meshes)
            var names = list.OfType<Dictionary<string, object>>().Select(c => c.TryGetValue("name", out object nn) ? nn as string : null)
                            .Where(x => x != null).ToList();
            string loop8 = names.FirstOrDefault(x => x.Equals(family + "08", StringComparison.OrdinalIgnoreCase));
            if (loop8 != null && Environment.GetEnvironmentVariable("CM_FAMILY_PICK") != "vis")
            {
                string intro4 = names.FirstOrDefault(x => x.Equals(family + "04", StringComparison.OrdinalIgnoreCase));
                return intro4 != null ? intro4 + "+" + loop8 : loop8;
            }
            string best = null;
            int bestVis = -1;
            double bestDur = -1;
            foreach (object o in list)
            {
                if (!(o is Dictionary<string, object> c) || !(c.TryGetValue("name", out object n) && n is string name)) continue;
                string lower = name.ToLowerInvariant();
                if (!lower.StartsWith(family, StringComparison.Ordinal) || lower.Length == family.Length ||
                    !lower.Substring(family.Length).All(char.IsDigit)) continue;
                int vis = 0;
                if (c.TryGetValue("boneVis", out object bv) && bv is Dictionary<string, object> bd)
                    foreach (object v in bd.Values)
                        if (v is List<object> l && l.Count > 0 && l[0] is double x && x > 0) ++vis;
                double dur = c.TryGetValue("duration", out object d) && d is double dd ? dd : 0;
                if (vis > bestVis || (vis == bestVis && dur > bestDur)) { best = name; bestVis = vis; bestDur = dur; }
            }
            return best;
        }

        /// The clip each effect model plays (model fileId -> clip name), set by BuildEffect.
        static readonly Dictionary<long, string> EffectClip = new Dictionary<long, string>();

        /// Clip-name families in the order an effect model is shown by: its cast, then the buff,
        /// area, projectile and hit clips (castlemist's pick, UNPROVEN: the client chooses per effect
        /// and skill timing; the export does not say which yet).
        static readonly string[] ClipOrder =
            { "castc", "castt", "castw", "warmupc", "bufft", "areas", "areat", "projectiles", "hitt", "impacts", "idle" };

        /// The clip to show an effect model with: the first family of ClipOrder it has (the longest
        /// clip of that family, e.g. castc12 over castc04), else its longest clip; never zeropose.
        /// Null when the sidecar lists no other clip.
        /// A gadget's clip set (GW2's gadget animations: launch / reload / destroy / repair ...).
        static bool GadgetModel(string fbx)
        {
            var mi = AssetImporter.GetAtPath(fbx) as ModelImporter;
            if (mi == null) return false;
            if (!mi.importAnimation)
            {
                mi.animationType = ModelImporterAnimationType.Generic;
                mi.importAnimation = true;
                mi.SaveAndReimport();
            }
            var names = new HashSet<string>(ClipNames(fbx), StringComparer.OrdinalIgnoreCase);
            return names.Contains("launch") && (names.Contains("destroy") || names.Contains("reload"));
        }

        static IEnumerable<string> ClipNames(string fbx)
        {
            foreach (Object o in AssetDatabase.LoadAllAssetsAtPath(fbx))
                if (o is AnimationClip c && !c.name.StartsWith("__preview", StringComparison.Ordinal))
                    yield return c.name.Substring(c.name.LastIndexOf('|') + 1);
        }

        /// 2026-11-06 (video 2026-11-05 1081-1095 s, the user): Grasping Vines' roots grab (Launch) then throb and
        /// tighten (Hit, 1.5 s, looped); Seed Turret fires (launch, 3 s) and closes up (reload, 5 s), again and again.
        /// The clip names as the FBX has them.
        static string GadgetClip(string fbx)
        {
            var names = ClipNames(fbx).ToList();
            string N(string want) => names.FirstOrDefault(n => n == want) ?? names.FirstOrDefault(n => string.Equals(n, want, StringComparison.OrdinalIgnoreCase));
            string launch = N("Launch"), hit = N("Hit"), reload = N("reload");
            if (launch != null && hit != null && launch == "Launch") return launch + "+" + hit;
            if (launch != null && reload != null) return launch + "+" + reload + "~";
            return launch;
        }

        static string PlayClip(string sidecar)
        {
            if (sidecar == null) return null;
            var doc = MiniJson.Parse(File.ReadAllText(sidecar)) as Dictionary<string, object>;
            var list = doc != null && doc.TryGetValue("clips", out object co) ? co as List<object> : null;
            if (list == null) return null;
            var clips = new List<KeyValuePair<string, double>>();
            foreach (object o in list)
            {
                var c = o as Dictionary<string, object>;
                if (c == null || !(c.TryGetValue("name", out object n) && n is string name)) continue;
                if (name.StartsWith("zeropose", StringComparison.OrdinalIgnoreCase)) continue;
                double dur = c.TryGetValue("duration", out object d) && d is double dd ? dd : 0;
                clips.Add(new KeyValuePair<string, double>(name, dur));
            }
            if (clips.Count == 0) return null;
            // 2026-11-05: GW2's numbered clips are phases: <fam>04 the intro, <fam>08 the loop held while
            // the effect is on, <fam>12 the outro (the Tome of Justice's book: castc04 fades it 0 -> 1,
            // castc08 holds 1, castc12 fades it out; CastT is the whole cast once). A shown effect plays
            // intro then loop ("a+b": ParticleEffects.Fit and the controller sequence them).
            var names = new HashSet<string>(clips.Select(c => c.Key), StringComparer.OrdinalIgnoreCase);
            // A whole-cast clip <fam>T (CastT, HitT) is the effect's one-shot: the Tome of Justice's
            // opening 1764329 plays CastT in the game (flash 0.33 s, rays 0.63 s, pages 0.7 s; Dulfy's
            // Firebrand video at 23.5 s). It wins over the phases.
            foreach (string one in new[] { "castt", "hitt" })
            {
                string n1 = names.FirstOrDefault(n => n.Equals(one, StringComparison.OrdinalIgnoreCase));
                if (n1 != null) return n1;
            }
            foreach (string fam in ClipOrder)
            {
                string loop = names.FirstOrDefault(n => n.Equals(fam + "08", StringComparison.OrdinalIgnoreCase));
                if (loop == null) continue;
                string intro = names.FirstOrDefault(n => n.Equals(fam + "04", StringComparison.OrdinalIgnoreCase));
                return intro != null ? intro + "+" + loop : loop;
            }
            foreach (string fam in ClipOrder)
            {
                var inFam = clips.Where(c => c.Key.StartsWith(fam, StringComparison.OrdinalIgnoreCase)).ToList();
                if (inFam.Count > 0) return inFam.OrderByDescending(c => c.Value).First().Key;
            }
            return clips.OrderByDescending(c => c.Value).First().Key;
        }

        /// @p src plus the material constants the model animates over clip @p clip (materials.json
        /// constAnims, CastlemistMaterials.AnimatedProperties) as material curves on the renderers of
        /// @p inst using each material (WorldImporter.WithConstants' rule); saved at @p path. @p src when
        /// nothing is animated. The Tome of Justice's book fades in this way (opacity 0 -> 1 over castc*).
        static AnimationClip WithConstants(AnimationClip src, GameObject inst, Dictionary<Material, MaterialsFile.MaterialEntry> entryOf,
                                           string clip, string path, bool own = false, string sidecar = null)
        {
            var curves = new List<KeyValuePair<EditorCurveBinding, AnimationCurve>>();
            // 2026-11-06: the clip's effect-light tracks (target "light": its intensity, held for the clip) drive the
            // point light AddEffectLights puts on the bone (1764457: 1.5 through the blast, 0.5 while the field burns)
            // 2026-11-06: GW2 hides a mesh while its bone is hidden (sidecar meshVis: mesh -> bone; the clip's boneVis keys,
            // each a toggle from visible at 0). Not applied before: Shield of the Avenger's HitT ripple (hidden all through
            // the areas clips) drew over the dome as two wing shapes, Stalwart Stand's rune showed in zeropose.
            foreach (KeyValuePair<string, List<float>> mv in MeshVisKeys(sidecar, clip))
                foreach (Renderer vr in inst.GetComponentsInChildren<Renderer>(true))
                {
                    if (!SkillMeshParticles.IsEffectMesh(vr)) continue;
                    string vn = System.Text.RegularExpressions.Regex.Replace(vr.name, @"_LOD\d+$", "");
                    if (vn != mv.Key) continue;
                    var vc = new AnimationCurve();
                    bool shown = true;
                    vc.AddKey(new Keyframe(0f, 1f));
                    foreach (float kt in mv.Value)
                    {
                        shown = !shown;
                        if (kt <= 1e-4f) { vc.MoveKey(0, new Keyframe(0f, shown ? 1f : 0f)); continue; }
                        vc.AddKey(new Keyframe(kt, shown ? 1f : 0f));
                    }
                    vc.AddKey(new Keyframe(Mathf.Max(src.length, 1f / 30f), shown ? 1f : 0f));
                    for (int ki = 0; ki < vc.length; ++ki)
                    {
                        AnimationUtility.SetKeyLeftTangentMode(vc, ki, AnimationUtility.TangentMode.Constant);
                        AnimationUtility.SetKeyRightTangentMode(vc, ki, AnimationUtility.TangentMode.Constant);
                    }
                    curves.Add(new KeyValuePair<EditorCurveBinding, AnimationCurve>(
                        EditorCurveBinding.FloatCurve(AnimationUtility.CalculateTransformPath(vr.transform, inst.transform), vr.GetType(), "m_Enabled"), vc));
                }
            foreach (KeyValuePair<string, float> lt in WorldLights ? LightTracks(sidecar, clip) : Enumerable.Empty<KeyValuePair<string, float>>())
            {
                Transform bone = FindDeep(inst.transform, lt.Key);
                if (bone == null) continue;
                string lpath = AnimationUtility.CalculateTransformPath(bone, inst.transform) + "/" + LightPrefix + lt.Key;
                var lc = new AnimationCurve(new Keyframe(0f, lt.Value), new Keyframe(Mathf.Max(src.length, 1f / 30f), lt.Value));
                curves.Add(new KeyValuePair<EditorCurveBinding, AnimationCurve>(EditorCurveBinding.FloatCurve(lpath, typeof(Light), "m_Intensity"), lc));
            }
            foreach (Renderer r in inst.GetComponentsInChildren<Renderer>(true))
            {
                string rpath = AnimationUtility.CalculateTransformPath(r.transform, inst.transform);
                var done = new HashSet<string>(StringComparer.Ordinal);
                foreach (Material sm in r.sharedMaterials)
                {
                    MaterialsFile.MaterialEntry me;
                    if (sm == null || !entryOf.TryGetValue(sm, out me)) continue;
                    foreach (MaterialsFile.ConstAnim ca in me.ConstAnims)
                    {
                        if (ca.Clip != clip || ca.Times.Length == 0) continue;
                        foreach (KeyValuePair<string, int> prop in CastlemistMaterials.AnimatedProperties(me, ca.Constant))
                        {
                            if (!done.Add(prop.Key)) continue;
                            var keys = new List<Keyframe>();
                            for (int i = 0; i < ca.Times.Length; ++i)
                                keys.Add(new Keyframe((float)ca.Times[i], (float)ca.Values[i][prop.Value]));
                            if (keys.Count == 1) keys.Add(new Keyframe(Mathf.Max(src.length, 1f / 30f), keys[0].value));
                            var curve = new AnimationCurve(keys.ToArray());
                            for (int i = 0; i < curve.length; ++i)
                            {
                                AnimationUtility.SetKeyLeftTangentMode(curve, i, AnimationUtility.TangentMode.Linear);
                                AnimationUtility.SetKeyRightTangentMode(curve, i, AnimationUtility.TangentMode.Linear);
                            }
                            curves.Add(new KeyValuePair<EditorCurveBinding, AnimationCurve>(
                                EditorCurveBinding.FloatCurve(rpath, r.GetType(), "material." + prop.Key), curve));
                        }
                    }
                }
            }
            if (curves.Count == 0 && !own) return src;
            var clipAsset = AssetDatabase.LoadAssetAtPath<AnimationClip>(path);
            if (clipAsset == null)
            {
                clipAsset = new AnimationClip();
                AssetDatabase.CreateAsset(clipAsset, path);
            }
            EditorUtility.CopySerialized(src, clipAsset);
            clipAsset.name = Path.GetFileNameWithoutExtension(path);
            foreach (KeyValuePair<EditorCurveBinding, AnimationCurve> kv in curves)
                AnimationUtility.SetEditorCurve(clipAsset, kv.Key, kv.Value);
            AnimationClipSettings st = AnimationUtility.GetAnimationClipSettings(clipAsset);
            st.loopTime = true;
            AnimationUtility.SetAnimationClipSettings(clipAsset, st);
            EditorUtility.SetDirty(clipAsset);
            return clipAsset;
        }

        /// Clip @p name of the .fbx at @p fbx (Blender may prefix "Armature|").
        static AnimationClip FindClip(string fbx, string name)
        {
            foreach (Object o in AssetDatabase.LoadAllAssetsAtPath(fbx))
                if (o is AnimationClip c && !c.name.StartsWith("__preview", StringComparison.Ordinal) &&
                    (c.name == name || c.name.EndsWith("|" + name, StringComparison.Ordinal)))
                    return c;
            return null;
        }

        /// The names the .fbx may give material @p me, the k-th (from 0) of that name in
        /// materials.json: WorldImporter's rule (Blender names glTF materials, "<name>.001", 63 bytes).
        static IEnumerable<string> FbxMaterialNames(MaterialsFile.MaterialEntry me, int k)
        {
            string suffix = k > 0 ? "." + k.ToString("D3") : "";
            string b = CutUtf8(me.Name, 63 - suffix.Length) + suffix;
            if (k == 0) yield return me.Name;
            yield return me.FileName;
            yield return b;
            yield return b.Replace(':', '_');
        }

        static string CutUtf8(string s, int maxBytes)
        {
            if (System.Text.Encoding.UTF8.GetByteCount(s) <= maxBytes) return s;
            int n = s.Length;
            while (n > 0 && System.Text.Encoding.UTF8.GetByteCount(s.Substring(0, n)) > maxBytes) --n;
            if (n > 0 && char.IsHighSurrogate(s[n - 1])) --n;
            return s.Substring(0, n);
        }

        public static void Log(ImportSummary sum)
        {
            foreach (string w in sum.warnings) Debug.LogWarning("CASTLEMIST skillfx: " + w);
            foreach (string e in sum.errors) Debug.LogError("CASTLEMIST skillfx: " + e);
            Debug.Log("CASTLEMIST skillfx: " + sum.prefabs + " skill prefab(s) (" + EmptySkipped + " empty skipped), " + sum.materials + " material(s), " +
                      sum.particleSystems + " particle system(s), " + sum.errors.Count + " error(s); " + sum.shaderLine);
            // 2026-11-07: the effect meshes drawn as mesh particles and those kept as meshes (CASTLEMIST_FX_KEPT=1 lists each)
            Debug.Log("CASTLEMIST skillfx: mesh particles: " + SkillMeshParticles.Last.Line());
            if (Environment.GetEnvironmentVariable("CASTLEMIST_FX_KEPT") == "1")
                foreach (string k in SkillMeshParticles.Last.KeptList) Debug.Log("CASTLEMIST skillfx: kept as a mesh: " + k);
        }

        static string Safe(string s)
        {
            foreach (char c in Path.GetInvalidFileNameChars()) s = s.Replace(c, '_');
            return s;
        }

        /// 2026-11-07: every particle system still at the blanket 2000 gets its real peak (ParticleEffects.CapParticles).
        /// ParticleEffects.Fit caps the systems it times, but its early exits (no sidecar, unparsed names) and the
        /// target / impact copies never reached it: Volley of Grace read 172 systems x 2000 = 344000 in the audit.
        static void CapUncapped(GameObject root)
        {
            foreach (ParticleSystem ps in root.GetComponentsInChildren<ParticleSystem>(true))
                if (ps.main.maxParticles >= 2000) ParticleEffects.CapParticles(ps);
        }

        static void EnsureFolder(string path)
        {
            if (AssetDatabase.IsValidFolder(path)) return;
            int slash = path.LastIndexOf('/');
            EnsureFolder(path.Substring(0, slash));
            AssetDatabase.CreateFolder(path.Substring(0, slash), path.Substring(slash + 1));
        }

        static string ToAssetPath(string abs)
        {
            string a = abs.Replace('\\', '/'), data = Application.dataPath.Replace('\\', '/');
            return a.StartsWith(data, StringComparison.OrdinalIgnoreCase) ? "Assets" + a.Substring(data.Length) : null;
        }

        static string Arg(string[] a, string name)
        {
            int i = Array.IndexOf(a, name);
            return i >= 0 && i + 1 < a.Length ? a[i + 1] : null;
        }
    }
}
