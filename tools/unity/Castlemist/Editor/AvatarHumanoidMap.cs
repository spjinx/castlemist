// castlemist avatar import (G2-T3): the humanoid map of an avatar manifest
// ("<name>.avatar.json", written by character-vrchat next to the .fbx), read into the
// bone list GW2AvatarImport hands Unity as its HumanDescription instead of letting the
// auto-mapper guess.
//
//   humanoid: { "<HumanBodyBones name>": "<GW2 joint>" }    which joint each bone is
//   joints:   [ { "original": "<GW2 joint>", "to": "<exported bone>" | "folded-into:..." | "pruned" } ]
//
// The exported bone usually carries the Unity name; Jaw does not (its bone is "JawBone"),
// so every bone is resolved through `joints`. Anything that would leave Unity guessing is an
// AvatarImportException naming the bone: an unknown humanoid name, a joint the export
// folded or pruned, a missing required bone, a bone the model lacks.
// No UnityEngine dependency, so it compiles outside Unity (tools/unity/Tests~).

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;

namespace Castlemist.Avatar
{
    public sealed class AvatarImportException : Exception
    {
        public AvatarImportException(string message) : base(message) { }
    }

    /// One skeleton entry, Unity-free: SkeletonBone's name, parent name ("" for the root) and
    /// local position, rotation and scale.
    public struct SkeletonEntry
    {
        public string Name, Parent;
        public float Px, Py, Pz, Rx, Ry, Rz, Rw, Sx, Sy, Sz;
    }

    /// Which pose the importer's HumanDescription.skeleton gets (see AvatarHumanoidMap.ChoosePose).
    public enum PoseSource { File, Stored }

    public sealed class HumanoidBone
    {
        public string Human;      // HumanBodyBones name: "LeftThumbProximal"
        public string HumanName;  // HumanTrait.BoneName, what HumanBone.humanName takes: "Left Thumb Proximal"
        public string Bone;       // the exported transform: "LeftThumbProximal", "JawBone"
        public string Gw2;        // the GW2 joint: "bone:ThumbL01"
    }

    public static class AvatarHumanoidMap
    {
        /// Unity's HumanBodyBones, in enum order (LastBone left out).
        public static readonly string[] Known =
        {
            "Hips", "LeftUpperLeg", "RightUpperLeg", "LeftLowerLeg", "RightLowerLeg", "LeftFoot", "RightFoot",
            "Spine", "Chest", "Neck", "Head", "LeftShoulder", "RightShoulder", "LeftUpperArm", "RightUpperArm",
            "LeftLowerArm", "RightLowerArm", "LeftHand", "RightHand", "LeftToes", "RightToes", "LeftEye", "RightEye", "Jaw",
            "LeftThumbProximal", "LeftThumbIntermediate", "LeftThumbDistal",
            "LeftIndexProximal", "LeftIndexIntermediate", "LeftIndexDistal",
            "LeftMiddleProximal", "LeftMiddleIntermediate", "LeftMiddleDistal",
            "LeftRingProximal", "LeftRingIntermediate", "LeftRingDistal",
            "LeftLittleProximal", "LeftLittleIntermediate", "LeftLittleDistal",
            "RightThumbProximal", "RightThumbIntermediate", "RightThumbDistal",
            "RightIndexProximal", "RightIndexIntermediate", "RightIndexDistal",
            "RightMiddleProximal", "RightMiddleIntermediate", "RightMiddleDistal",
            "RightRingProximal", "RightRingIntermediate", "RightRingDistal",
            "RightLittleProximal", "RightLittleIntermediate", "RightLittleDistal",
            "UpperChest",
        };

        /// The bones Unity will not build a humanoid Avatar without (HumanTrait.RequiredBone).
        public static readonly string[] Required =
        {
            "Hips", "Spine", "Head",
            "LeftUpperLeg", "LeftLowerLeg", "LeftFoot", "RightUpperLeg", "RightLowerLeg", "RightFoot",
            "LeftUpperArm", "LeftLowerArm", "LeftHand", "RightUpperArm", "RightLowerArm", "RightHand",
        };

        static readonly Regex Finger = new Regex("^(Left|Right)(Thumb|Index|Middle|Ring|Little)(Proximal|Intermediate|Distal)$");

        /// HumanTrait.BoneName for a HumanBodyBones name: the finger bones are spaced
        /// ("Left Thumb Proximal"), the others are not ("LeftUpperArm", "Jaw").
        public static string TraitName(string human)
        {
            Match m = Finger.Match(human ?? "");
            return m.Success ? m.Groups[1].Value + " " + m.Groups[2].Value + " " + m.Groups[3].Value : human;
        }

        /// "<dir>/<stem>.avatar.json" for "<dir>/<stem>.fbx".
        public static string ManifestPath(string fbxPath)
        {
            int dot = fbxPath.LastIndexOf('.');
            int slash = Math.Max(fbxPath.LastIndexOf('/'), fbxPath.LastIndexOf('\\'));
            return (dot > slash ? fbxPath.Substring(0, dot) : fbxPath) + ".avatar.json";
        }

        /// True for the manifest of a plain model export ("kind": "model"): a creature
        /// or NPC model whose rig is a humanoid, its bones under their GW2 names and its size in
        /// GW2 inches. It stays Generic until the owner picks Castlemist > Make Humanoid
        /// (GW2ModelHumanoid). False for an avatar's manifest and for anything that is no manifest.
        public static bool IsModelManifest(string json)
        {
            object parsed;
            try { parsed = MiniJson.Parse(json); }
            catch (FormatException) { return false; }
            return parsed is Dictionary<string, object> doc &&
                   doc.TryGetValue("format", out object fmt) && fmt as string == "castlemist-avatar" &&
                   doc.TryGetValue("kind", out object kind) && kind as string == "model";
        }

        /// The manifest's humanoid bones, in HumanBodyBones order.
        public static List<HumanoidBone> FromManifest(string json)
        {
            object parsed;
            try { parsed = MiniJson.Parse(json); }
            catch (FormatException e) { throw new AvatarImportException("avatar manifest: " + e.Message); }
            var doc = parsed as Dictionary<string, object>;
            if (doc == null || !(doc.TryGetValue("format", out object fmt) && fmt as string == "castlemist-avatar"))
                throw new AvatarImportException("avatar manifest: not a castlemist-avatar manifest");
            if (!(doc.TryGetValue("manifestVersion", out object ver) && ver is double v && v == 1))
                throw new AvatarImportException("avatar manifest: manifestVersion is not 1");
            if (!(doc.TryGetValue("humanoid", out object h) && h is Dictionary<string, object> humanoid))
                throw new AvatarImportException("avatar manifest: no humanoid map");

            var fate = new Dictionary<string, string>();  // GW2 joint -> "to"
            if (doc.TryGetValue("joints", out object js) && js is List<object> joints)
                foreach (var e in joints.OfType<Dictionary<string, object>>())
                    if (e.TryGetValue("original", out object o) && o is string orig && e.TryGetValue("to", out object t) && t is string to)
                        fate[orig] = to;

            var byHuman = new Dictionary<string, HumanoidBone>();
            var usedBy = new Dictionary<string, string>();  // exported bone -> humanoid bone
            foreach (var kv in humanoid)
            {
                if (Array.IndexOf(Known, kv.Key) < 0)
                    throw new AvatarImportException("humanoid bone '" + kv.Key + "': not a Unity HumanBodyBones name");
                if (!(kv.Value is string gw2) || gw2.Length == 0)
                    throw new AvatarImportException("humanoid bone '" + kv.Key + "': no GW2 joint");
                if (!fate.TryGetValue(gw2, out string bone))
                    throw new AvatarImportException("humanoid bone '" + kv.Key + "': GW2 joint '" + gw2 + "' is not in the manifest's joints");
                if (bone == "pruned" || bone.StartsWith("folded-into:", StringComparison.Ordinal) || bone.Length == 0)
                    throw new AvatarImportException("humanoid bone '" + kv.Key + "': GW2 joint '" + gw2 + "' was not exported (" + bone + ")");
                if (usedBy.TryGetValue(bone, out string other))
                    throw new AvatarImportException("humanoid bones '" + other + "' and '" + kv.Key + "' both map to bone '" + bone + "'");
                usedBy[bone] = kv.Key;
                byHuman[kv.Key] = new HumanoidBone { Human = kv.Key, HumanName = TraitName(kv.Key), Bone = bone, Gw2 = gw2 };
            }
            string[] missing = Required.Where(r => !byHuman.ContainsKey(r)).ToArray();
            if (missing.Length > 0)
                throw new AvatarImportException("required humanoid bone" + (missing.Length > 1 ? "s " : " ") +
                                                string.Join(", ", missing) + " missing from the manifest's humanoid map");
            return Known.Where(byHuman.ContainsKey).Select(k => byHuman[k]).ToList();
        }

        /// The unmapped bones between two mapped ones (a pelvis under the hips, a middle spine
        /// joint), in the pose's order. Unity's Humanoid holds them still, whatever the clip or its
        /// mask says; every other unmapped bone goes on moving.
        public static List<string> HeldStill(IList<SkeletonEntry> pose, IEnumerable<HumanoidBone> map)
        {
            var human = new HashSet<string>(map.Select(b => b.Bone));
            var parent = new Dictionary<string, string>();
            foreach (SkeletonEntry e in pose) parent[e.Name] = e.Parent;
            var held = new HashSet<string>();
            foreach (string h in human)
            {
                var way = new List<string>();
                string p = h;
                for (int i = 0; i < pose.Count && parent.TryGetValue(p, out p) && !string.IsNullOrEmpty(p); ++i)
                {
                    if (human.Contains(p)) { held.UnionWith(way); break; }
                    way.Add(p);
                }
            }
            return pose.Select(e => e.Name).Where(held.Contains).Distinct().ToList();
        }

        /// Every mapped bone must be exactly one transform of the model (Unity matches by name).
        public static void CheckBones(IEnumerable<HumanoidBone> map, IEnumerable<string> transformNames)
        {
            var count = new Dictionary<string, int>();
            foreach (string n in transformNames) count[n] = count.TryGetValue(n, out int c) ? c + 1 : 1;
            foreach (HumanoidBone b in map)
            {
                count.TryGetValue(b.Bone, out int c);
                if (c == 0) throw new AvatarImportException("humanoid bone '" + b.Human + "': the model has no transform '" + b.Bone + "'");
                if (c > 1) throw new AvatarImportException("humanoid bone '" + b.Human + "': the model has " + c + " transforms named '" + b.Bone + "'");
            }
        }

        /// True when an importer's human list (humanName, boneName pairs) already is `map`:
        /// a reimport with nothing to change writes nothing. Order does not matter.
        public static bool SameHuman(IEnumerable<KeyValuePair<string, string>> current, IEnumerable<HumanoidBone> map)
        {
            var a = new HashSet<string>(current.Select(p => p.Key + "\n" + p.Value));
            var b = new HashSet<string>(map.Select(m => m.HumanName + "\n" + m.Bone));
            return a.SetEquals(b);
        }

        // ---- The skeleton pose (R14-F03) ----
        //
        // HumanDescription.skeleton holds the pose Unity builds the Avatar from. A fresh import
        // takes the file's rest pose; Configure Avatar may later change it (Enforce T-Pose turns
        // limbs and can move the hips), and that pose is the owner's. To tell such an edit from a
        // re-export, every apply records a key of the FILE's rest pose (every transform: name,
        // parent, local position, rotation, scale) in the importer's userData
        // ("castlemist-humanoid-pose:<key>"). ChoosePose then decides:
        //   1. no stored skeleton                          -> the file pose
        //   2. other transforms or parents than the file   -> the file pose (the rig changed)
        //   3. a recorded key equal to the file's key      -> the stored pose (the file is unchanged,
        //                                                     so any difference is Configure Avatar's)
        //   4. a recorded key that differs                 -> the file pose (a re-export changed the
        //                                                     rest pose, rotations included)
        //   5. no recorded key (configured before this tool): the stored pose when every offset
        //      and scale but the hips' matches the file (Enforce T-Pose only turns bones and moves
        //      the hips), else the file pose. The key is recorded from then on.
        // Names and parents always come from the file; the stored pose gives only the values.

        /// userData token holding the file rest-pose key.
        public const string PoseTag = "castlemist-humanoid-pose:";

        /// The key of a rest pose: FNV-1a 64 over every entry's name, parent and values (6
        /// significant digits, so float noise in a reimport does not change it).
        public static string PoseKey(IList<SkeletonEntry> pose)
        {
            ulong h = 14695981039346656037UL;
            void Add(string x)
            {
                foreach (char c in x ?? "") { h ^= c; h *= 1099511628211UL; }
                h ^= 0x1F; h *= 1099511628211UL;
            }
            string F(float v) => (Math.Abs(v) < 1e-6f ? 0f : v).ToString("G6", System.Globalization.CultureInfo.InvariantCulture);
            foreach (SkeletonEntry e in pose)
            {
                Add(e.Name); Add(e.Parent);
                // q and -q are the same turn: write the one with w >= 0.
                float sgn = e.Rw < 0 ? -1f : 1f;
                foreach (float v in new[] { e.Px, e.Py, e.Pz, sgn * e.Rx, sgn * e.Ry, sgn * e.Rz, sgn * e.Rw, e.Sx, e.Sy, e.Sz }) Add(F(v));
            }
            return h.ToString("x16");
        }

        /// userData token of a plain model: the key of the transform paths its clip masks were made
        /// from (PathsKey), so a re-export with other bones gets new masks.
        public const string MaskTag = "castlemist-humanoid-mask:";

        /// The pose key recorded in an importer's userData, or null.
        public static string ReadPoseTag(string userData) => ReadTag(userData, PoseTag);

        /// userData with the pose key recorded; every other token is kept as it was.
        public static string WritePoseTag(string userData, string key) => WriteTag(userData, PoseTag, key);

        /// The value of a "<tag><value>" token in an importer's userData, or null.
        public static string ReadTag(string userData, string tag)
        {
            foreach (string t in (userData ?? "").Split(' '))
                if (t.StartsWith(tag, StringComparison.Ordinal) && t.Length > tag.Length) return t.Substring(tag.Length);
            return null;
        }

        /// userData with the token written; every other token is kept as it was.
        public static string WriteTag(string userData, string tag, string value)
        {
            string ud = userData ?? "";
            var m = Regex.Match(ud, "(?<=^| )" + Regex.Escape(tag) + "[^ ]*");
            if (m.Success) return ud.Substring(0, m.Index) + tag + value + ud.Substring(m.Index + m.Length);
            return ud.Length == 0 ? tag + value : ud + " " + tag + value;
        }

        /// The key of a model's transform paths, in any order.
        public static string PathsKey(IEnumerable<string> paths) =>
            PoseKey(paths.OrderBy(p => p, StringComparer.Ordinal).Select(p => new SkeletonEntry { Name = p }).ToList());

        /// Which pose to write (rules 1-5 above), and why, for the report. `hips` is the transform
        /// mapped as Hips. Entry 0 is the root ("<model>(Clone)").
        public static PoseSource ChoosePose(IList<SkeletonEntry> stored, IList<SkeletonEntry> file, string recordedKey,
                                            string hips, out string why)
        {
            if (stored == null || stored.Count == 0) { why = "file pose (no stored pose)"; return PoseSource.File; }
            if (!SameHierarchy(stored, file)) { why = "file pose (the transforms or parents changed)"; return PoseSource.File; }
            if (recordedKey != null)
            {
                if (recordedKey == PoseKey(file)) { why = "stored pose kept (rest pose unchanged since the last apply)"; return PoseSource.Stored; }
                why = "file pose (the re-export changed the rest pose)";
                return PoseSource.File;
            }
            Dictionary<string, SkeletonEntry> byKey = Keyed(stored, file);
            for (int i = 1; i < file.Count; i++)
            {
                SkeletonEntry a = byKey != null ? byKey[file[i].Name + "\n" + file[i].Parent] : stored[i], b = file[i];
                if (a.Name == hips) continue;
                if (!Near(a.Px, b.Px) || !Near(a.Py, b.Py) || !Near(a.Pz, b.Pz) || !Near(a.Sx, b.Sx) || !Near(a.Sy, b.Sy) || !Near(a.Sz, b.Sz))
                {
                    why = "file pose (no recorded rest pose, and '" + b.Name + "' has another offset or scale)";
                    return PoseSource.File;
                }
            }
            why = "stored pose kept (no recorded rest pose; same transforms, offsets and scales)";
            return PoseSource.Stored;
        }

        /// The skeleton to write: the file's names and parents, with the stored values when
        /// `source` is Stored (SameHierarchy holds).
        public static List<SkeletonEntry> PoseFor(PoseSource source, IList<SkeletonEntry> stored, IList<SkeletonEntry> file)
        {
            var result = new List<SkeletonEntry>(file);
            if (source == PoseSource.File) return result;
            Dictionary<string, SkeletonEntry> byKey = Keyed(stored, file);
            for (int i = 0; i < file.Count; i++)
            {
                SkeletonEntry v = i == 0 ? stored[0] : byKey != null ? byKey[file[i].Name + "\n" + file[i].Parent] : stored[i];
                v.Name = file[i].Name;
                v.Parent = file[i].Parent;
                result[i] = v;
            }
            return result;
        }

        /// The same transforms as the file, each under the same parent. Order may differ when
        /// every (name, parent) pair is unique. A stored skeleton without parent records (written
        /// before they were kept) is matched by order and names alone. The root's name is not
        /// compared ("<model>(Clone)", by whatever name the model had).
        public static bool SameHierarchy(IList<SkeletonEntry> stored, IList<SkeletonEntry> file)
        {
            if (stored == null || file == null || stored.Count != file.Count || stored.Count == 0) return false;
            bool hasParents = stored.Skip(1).Any(e => !string.IsNullOrEmpty(e.Parent));
            if (!hasParents)
            {
                for (int i = 1; i < stored.Count; i++) if (stored[i].Name != file[i].Name) return false;
                return true;
            }
            return Keyed(stored, file) != null || InOrder(stored, file);
        }

        static bool InOrder(IList<SkeletonEntry> stored, IList<SkeletonEntry> file)
        {
            for (int i = 1; i < stored.Count; i++)
                if (stored[i].Name != file[i].Name || ParentOf(stored, i) != ParentOf(file, i)) return false;
            return true;
        }

        // A parent name with the root written as "" (so a renamed root still matches).
        static string ParentOf(IList<SkeletonEntry> s, int i) => s[i].Parent == s[0].Name ? "" : s[i].Parent;

        // Stored entries by (name, parent-in-file-terms) when every pair is unique on both sides and
        // the two sets agree; null otherwise (callers then go by order).
        static Dictionary<string, SkeletonEntry> Keyed(IList<SkeletonEntry> stored, IList<SkeletonEntry> file)
        {
            if (stored.Count != file.Count) return null;
            bool hasParents = stored.Skip(1).Any(e => !string.IsNullOrEmpty(e.Parent));
            if (!hasParents) return null;
            var byKey = new Dictionary<string, SkeletonEntry>();
            for (int i = 1; i < stored.Count; i++)
            {
                string p = ParentOf(stored, i);
                string k = stored[i].Name + "\n" + (p == "" ? file[0].Name : p);
                if (byKey.ContainsKey(k)) return null;
                byKey[k] = stored[i];
            }
            var seen = new HashSet<string>();
            for (int i = 1; i < file.Count; i++)
            {
                string k = file[i].Name + "\n" + file[i].Parent;
                if (!seen.Add(k) || !byKey.ContainsKey(k)) return null;
            }
            return byKey;
        }

        // ---- Muscle limits and settings (R14-F04) ----
        //
        // Tuning in Configure Avatar (Muscles & Settings) is the owner's: an apply keeps each
        // existing limit whose (human bone, transform) pair it maps again, and gives Unity's
        // defaults only to pairs it adds. Twist, stretch and the other description settings are
        // kept as stored; they are set to Unity's defaults only on a description that has never
        // held a human mapping (all zeros then), and the report says so.

        /// The limit for each bone of `map`: the current one for an unchanged pair, else `fallback`.
        public static List<T> KeepLimits<T>(IEnumerable<(string HumanName, string Bone, T Limit)> current, IList<HumanoidBone> map,
                                            T fallback, out int kept)
        {
            var have = new Dictionary<string, T>();
            foreach (var c in current ?? Enumerable.Empty<(string, string, T)>()) have[c.HumanName + "\n" + c.Bone] = c.Limit;
            kept = 0;
            var result = new List<T>(map.Count);
            foreach (HumanoidBone b in map)
            {
                if (have.TryGetValue(b.HumanName + "\n" + b.Bone, out T v)) { result.Add(v); kept++; }
                else result.Add(fallback);
            }
            return result;
        }

        /// True when two poses hold the same values (within float noise; q and -q are equal).
        public static bool SamePose(IList<SkeletonEntry> a, IList<SkeletonEntry> b)
        {
            if (a == null || b == null || a.Count != b.Count) return false;
            for (int i = 0; i < a.Count; i++)
            {
                SkeletonEntry x = a[i], y = b[i];
                float sgn = x.Rx * y.Rx + x.Ry * y.Ry + x.Rz * y.Rz + x.Rw * y.Rw < 0 ? -1f : 1f;
                if (x.Name != y.Name || (x.Parent ?? "") != (y.Parent ?? "") ||
                    !Near(x.Px, y.Px) || !Near(x.Py, y.Py) || !Near(x.Pz, y.Pz) ||
                    !Near(x.Rx, sgn * y.Rx) || !Near(x.Ry, sgn * y.Ry) || !Near(x.Rz, sgn * y.Rz) || !Near(x.Rw, sgn * y.Rw) ||
                    !Near(x.Sx, y.Sx) || !Near(x.Sy, y.Sy) || !Near(x.Sz, y.Sz))
                    return false;
            }
            return true;
        }

        // Equal within float noise: 1e-4 relative, 1e-6 absolute near zero.
        public static bool Near(float a, float b) => Math.Abs(a - b) <= Math.Max(1e-6f, 1e-4f * Math.Max(Math.Abs(a), Math.Abs(b)));
    }
}
