// castlemist skill effects: the reader for gw2dat_cli skillfx-export's files (no UnityEngine, so
// tools/unity/Tests~ runs it under .NET).
//
//   skill_set.json                 {skill_namespace, effect_namespace, skills: [{id, label, folder}]}
//   skills/<id>-<slug>/skill.json  {id, label, codename, effects: [{model, folder, source, ei_name,
//                                   codename, count, error?}, ...], ...}
//   models/<id>/                   one effect model, laid out as a world export's model
//   profession.json                --profession (2026-11-04): {name, effect_namespaces, specs: [{id, name,
//                                   elite, skill_namespace, skills: [{id, label, folder}]}], unlinked}
//   sounds/<id>/<id>_sounds.json   an effect's AMSP sound script (GW2Sounds' sidecar format)
// skill.json also carries assets [{type, data_id, model, folder, sound_folder}], each effect's
// sound_folder / group / class, and (profession export) "api": the API's skill object.
// (src/skillfx/export.cpp writes them; docs/superpowers/specs/2026-10-22-skill-effects-design.md).

using System.Collections.Generic;
using System.Text;

namespace Castlemist.SkillFx
{
    public sealed class SkillSetFile
    {
        public string SkillNamespace, EffectNamespace;
        public List<SkillRef> Skills = new List<SkillRef>();
    }

    public sealed class SkillRef
    {
        public long Id;
        public string Label, Folder;
    }

    public sealed class SpecRef
    {
        public long Id;
        public string Name, SkillNamespace;
        public bool Elite;
        public List<SkillRef> Skills = new List<SkillRef>();
    }

    public sealed class ProfessionFile
    {
        public string Name;
        public List<SpecRef> Specs = new List<SpecRef>();
    }

    public sealed class SkillFile
    {
        public long Id;
        public string Label, Codename;
        /// From the API's skill object ("" when the skill is not in the API): slot ("Weapon_1",
        /// "Heal", "Utility", "Elite", "Profession_1", ...), type, weapon_type.
        public string Slot = "", Type = "", WeaponType = "";
        public List<EffectRef> Effects = new List<EffectRef>();
        /// Asset carriers (a trap, a projectile, ...): Model / Folder / SoundFolder as for effects.
        public List<EffectRef> Assets = new List<EffectRef>();
    }

    /// One effect of a skill. Folder is "" when the model failed to export (Error says why) or there
    /// is none.
    public sealed class EffectRef
    {
        public long Model, Sound;
        /// An animation-set carrier (cntc type 67): its MODL is the character animation library, kept for
        /// cast animations and never imported as an effect (exports before 2026-11-04 list it as "model").
        public long AnimSet;
        /// Model effects: where they attach and which clip they play (the effect object's token64s, hex;
        /// the letters without their digit suffix).
        public string Attach = "", AttachToken = "", Clip = "", ClipToken = "";
        public string Folder, Source, EiName, Codename, Error, SoundFolder = "", Group = "", Class = "";
        public int Count;
        /// arcdps: most uses played on another agent (the foe), e.g. the burning condition's flames.
        public bool OnTarget;
        /// arcdps ground uses (2026-11-05, "ground"): GroundUses = 0 when none. The game sizes an area
        /// effect by GroundScale and plays it GroundOffset from the caster (GW2 inches: right, forward, up).
        public int GroundUses;
        public float GroundScale = 1f;
        public long GroundDurationMs;
        public float[] GroundOffset = { 0f, 0f, 0f };
    }

    public static class SkillFxFiles
    {
        public static SkillSetFile ReadSkillSet(string json)
        {
            Dictionary<string, object> d = Root(json, "skill_set.json");
            var s = new SkillSetFile { SkillNamespace = Str(d, "skill_namespace"), EffectNamespace = Str(d, "effect_namespace") };
            foreach (Dictionary<string, object> k in Objects(d, "skills", "skill_set.json"))
                s.Skills.Add(new SkillRef { Id = Long(k, "id"), Label = Str(k, "label"), Folder = Str(k, "folder") });
            return s;
        }

        public static ProfessionFile ReadProfession(string json)
        {
            Dictionary<string, object> d = Root(json, "profession.json");
            var p = new ProfessionFile { Name = Str(d, "name") };
            foreach (Dictionary<string, object> sp in Objects(d, "specs", "profession.json"))
            {
                var r = new SpecRef { Id = Long(sp, "id"), Name = Str(sp, "name"), SkillNamespace = Str(sp, "skill_namespace"),
                                      Elite = sp.TryGetValue("elite", out object el) && el is bool b && b };
                foreach (Dictionary<string, object> k in Objects(sp, "skills", "profession.json"))
                    r.Skills.Add(new SkillRef { Id = Long(k, "id"), Label = Str(k, "label"), Folder = Str(k, "folder") });
                p.Specs.Add(r);
            }
            return p;
        }

        public static SkillFile ReadSkill(string json)
        {
            Dictionary<string, object> d = Root(json, "skill.json");
            var f = new SkillFile { Id = Long(d, "id"), Label = Str(d, "label"), Codename = Str(d, "codename") };
            foreach (Dictionary<string, object> e in Objects(d, "effects", "skill.json")) f.Effects.Add(Ref(e));
            if (d.ContainsKey("assets"))
                foreach (Dictionary<string, object> e in Objects(d, "assets", "skill.json")) f.Assets.Add(AssetRef(e));
            if (d.TryGetValue("api", out object api) && api is Dictionary<string, object> a)
            {
                f.Slot = Str(a, "slot");
                f.Type = Str(a, "type");
                f.WeaponType = Str(a, "weapon_type");
            }
            return f;
        }

        /// unlinked/unlinked.json: the namespace's effects no skill links (and no log paired).
        public static List<EffectRef> ReadUnlinked(string json)
        {
            Dictionary<string, object> d = Root(json, "unlinked.json");
            var r = new List<EffectRef>();
            foreach (Dictionary<string, object> e in Objects(d, "effects", "unlinked.json")) r.Add(Ref(e));
            return r;
        }

        static EffectRef Ref(Dictionary<string, object> e)
        {
            EffectRef r = RefFields(e);
            if (e.TryGetValue("ground", out object g) && g is Dictionary<string, object> gd)
            {
                r.GroundUses = (int)Long(gd, "uses");
                r.GroundScale = gd.TryGetValue("scale", out object sc) && sc is double sd && sd > 0 ? (float)sd : 1f;
                r.GroundDurationMs = Long(gd, "duration_ms");
                if (gd.TryGetValue("offset", out object o) && o is List<object> ol && ol.Count == 3)
                    for (int i = 0; i < 3; ++i) r.GroundOffset[i] = ol[i] is double od ? (float)od : 0f;
            }
            return r;
        }

        static EffectRef RefFields(Dictionary<string, object> e) => new EffectRef
        {
            Model = Long(e, "model"),
            Sound = Long(e, "sound"),
            Folder = Str(e, "folder"),
            SoundFolder = Str(e, "sound_folder"),
            Source = Str(e, "source"),
            EiName = Str(e, "ei_name"),
            Codename = Str(e, "codename"),
            Group = Str(e, "group"),
            Class = Str(e, "class"),
            Error = e.ContainsKey("error") ? Str(e, "error") : null,
            Count = (int)Long(e, "count"),
            OnTarget = e.ContainsKey("on_target") && e["on_target"] is bool ot && ot,
            Attach = Str(e, "attach") ?? "",
            AttachToken = Str(e, "attach_token") ?? "",
            Clip = Str(e, "clip") ?? "",
            ClipToken = Str(e, "clip_token") ?? "",
        };

        const long AnimSetType = 67;

        static EffectRef AssetRef(Dictionary<string, object> e)
        {
            EffectRef r = Ref(e);
            r.AnimSet = Long(e, "anim_set");
            if (Long(e, "type") == AnimSetType)
            {
                if (r.AnimSet == 0) r.AnimSet = r.Model;
                r.Model = 0;
                r.Folder = null;
            }
            return r;
        }

        /// The avatar menu group of a skill: its weapon ("Greatsword"), "Heal", "Utility", "Elite",
        /// "Virtues" (Profession_1..3), "Mechanic" (Profession_4+), or "Other" (not in the API:
        /// chapters, flips, traits).
        public static string MenuGroup(SkillFile f)
        {
            string slot = f.Slot ?? "";
            if (slot.StartsWith("Weapon_") || slot.StartsWith("Downed_"))
                return !string.IsNullOrEmpty(f.WeaponType) && f.WeaponType != "None" ? f.WeaponType : "Weapon";
            if (slot == "Heal" || slot == "Utility" || slot == "Elite") return slot;
            if (slot == "Profession_1" || slot == "Profession_2" || slot == "Profession_3") return "Virtues";
            if (slot.StartsWith("Profession_")) return "Mechanic";
            return "Other";
        }

        /// As skillfx::slug: lowercase, each run of characters outside [a-z0-9] one '-', "skill" if empty.
        public static string Slug(string label)
        {
            var sb = new StringBuilder();
            bool dash = false;
            foreach (char c0 in label ?? "")
            {
                char c = c0 >= 'A' && c0 <= 'Z' ? (char)(c0 - 'A' + 'a') : c0;
                if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
                {
                    if (dash && sb.Length > 0) sb.Append('-');
                    sb.Append(c);
                    dash = false;
                }
                else dash = true;
            }
            return sb.Length == 0 ? "skill" : sb.ToString();
        }

        static Dictionary<string, object> Root(string json, string what)
        {
            var d = MiniJson.Parse(json) as Dictionary<string, object>;
            if (d == null) throw new ManifestException(what + ": not a JSON object");
            return d;
        }

        static IEnumerable<Dictionary<string, object>> Objects(Dictionary<string, object> d, string key, string what)
        {
            object v;
            if (!d.TryGetValue(key, out v) || !(v is List<object> list)) throw new ManifestException(what + ": no " + key + " array");
            foreach (object o in list)
                if (o is Dictionary<string, object> x) yield return x;
        }

        static string Str(Dictionary<string, object> d, string k)
        {
            object v;
            return d.TryGetValue(k, out v) && v is string s ? s : "";
        }

        static long Long(Dictionary<string, object> d, string k)
        {
            object v;
            return d.TryGetValue(k, out v) && v is double x ? (long)x : 0;
        }
    }
}
