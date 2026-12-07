// castlemist: the Unity-free core of the G3-T2 world-only frame-time bench (PerfBench.cs is the Unity shell).
//   PerfStats   per-series statistics: n, avg, median, p95, max, frames over a threshold (and over a budget).
//   PerfPoses   <export>/perf/poses.json (tools/world/castlemist-perf-poses.schema.json), read with MiniJson.
//   PerfReport  the castlemist-perf JSON (tools/world/castlemist-perf.schema.json; validate_perf.py result), its
//               collision-free file name, and the import report's newest complete run per profile.
//   PerfHold    whether a pose's view was held on every sampled frame (player-eye: at the requested feet and yaw).
//   PerfFrames  pairs each CPU sample with the rendered frame it belongs to and that frame's view.
//   FtmWindow   which FrameTimingManager records belong to a pose's verified sampled frames (by capture timestamp).
//   FtmClock    whether a FrameTimingManager timestamp can be compared with the bench's own clock.
//   PerfCameras the benchmark camera, its output, and the other cameras seen and what they did to that output.
//   PerfImmobilize / PerfRestore  the player's immobilisation before and after a run, and independent restore steps.
//   PerfStatus  complete / incomplete / aborted, for each pose and the run (and the batch exit code).
// No UnityEngine / UnityEditor dependency: compiled and tested in tools/unity/Tests~. Kept to C# 9 and the API of
// Unity 2022.3's scripting runtime (.NET Standard 2.1 / .NET Framework 4.x), which Tests~ (net9.0) does not check.
//
// Definitions (pinned by Tests~):
//   median  the middle value of the sorted series; the mean of the two middle values when n is even.
//   p95     nearest rank: the sorted value at rank ceil(0.95 n) (1-based), so for n = 300 the 285th.
//   avg     arithmetic mean.  max  the largest value.
//   overThreshold / overBudget: the number of values strictly greater than the threshold / budget.
// A series with no values is "unavailable" in the JSON, never 0: a counter that did not resolve, or a GPU time the
// platform did not report, must not read as "free".

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;

namespace Castlemist
{
    public sealed class PerfSummary
    {
        public int N;
        public double Avg, Median, P95, Max;
        public int OverThreshold;
        /// -1 when there is no budget.
        public int OverBudget = -1;
    }

    public static class PerfStats
    {
        public const string Unavailable = "unavailable";
        /// Time series count the frames above this (ms). A reporting threshold written into the JSON as thresholdMs,
        /// not a verdict: the owner's budget is poses.json's frameBudgetMs.
        public const double DefaultThresholdMs = 8.0;

        /// Null when `values` is empty. Throws on a non-finite value (the caller filters what it cannot measure).
        public static PerfSummary Summarize(IList<double> values, double thresholdMs, double? budgetMs = null)
        {
            if (values == null || values.Count == 0) return null;
            var a = new double[values.Count];
            double sum = 0;
            for (int i = 0; i < a.Length; ++i)
            {
                double v = values[i];
                if (double.IsNaN(v) || double.IsInfinity(v)) throw new ArgumentException("non-finite value at " + i);
                a[i] = v;
                sum += v;
            }
            Array.Sort(a);
            var s = new PerfSummary
            {
                N = a.Length,
                Avg = sum / a.Length,
                Median = Median(a),
                P95 = Percentile(a, 95),
                Max = a[a.Length - 1],
            };
            foreach (double v in a) if (v > thresholdMs) ++s.OverThreshold;
            if (budgetMs.HasValue)
            {
                s.OverBudget = 0;
                foreach (double v in a) if (v > budgetMs.Value) ++s.OverBudget;
            }
            return s;
        }

        /// The median of an ascending array (mean of the middle two when even).
        public static double Median(double[] sorted)
        {
            int n = sorted.Length;
            if (n == 0) throw new ArgumentException("empty");
            return (n & 1) == 1 ? sorted[n / 2] : (sorted[n / 2 - 1] + sorted[n / 2]) * 0.5;
        }

        /// Nearest-rank percentile of an ascending array: the value at 1-based rank ceil(p/100 * n).
        public static double Percentile(double[] sorted, double p)
        {
            int n = sorted.Length;
            if (n == 0) throw new ArgumentException("empty");
            if (p <= 0) return sorted[0];
            // The rank is computed in integers where p is whole, so 95% of 300 is exactly 285, not 285.00000000000006.
            long rank = p == Math.Floor(p) ? ((long)p * n + 99) / 100 : (long)Math.Ceiling(p / 100.0 * n);
            if (rank < 1) rank = 1;
            if (rank > n) rank = n;
            return sorted[rank - 1];
        }

        /// The JSON value of one series: a statistics object, or "unavailable" when `s` is null.
        /// Time series carry overThreshold (and overBudget when there is a budget); counts do not.
        public static string Json(PerfSummary s, bool timeSeries)
        {
            if (s == null) return Q(Unavailable);
            var sb = new StringBuilder("{\"n\":").Append(s.N)
                .Append(",\"avg\":").Append(Num(s.Avg)).Append(",\"median\":").Append(Num(s.Median))
                .Append(",\"p95\":").Append(Num(s.P95)).Append(",\"max\":").Append(Num(s.Max));
            if (timeSeries)
            {
                sb.Append(",\"overThreshold\":").Append(s.OverThreshold);
                if (s.OverBudget >= 0) sb.Append(",\"overBudget\":").Append(s.OverBudget);
            }
            return sb.Append('}').ToString();
        }

        /// A finite number in invariant culture, at most 4 decimals (ms to 0.1 us).
        public static string Num(double d)
        {
            if (double.IsNaN(d) || double.IsInfinity(d)) throw new ArgumentException("non-finite number");
            return Math.Round(d, 4).ToString("0.####", CultureInfo.InvariantCulture);
        }

        public static string Q(string s)
        {
            var sb = new StringBuilder("\"");
            foreach (char ch in s ?? "")
            {
                if (ch == '"' || ch == '\\') sb.Append('\\').Append(ch);
                else if (ch < 0x20) sb.Append("\\u").Append(((int)ch).ToString("x4"));
                else sb.Append(ch);
            }
            return sb.Append('"').ToString();
        }
    }

    public sealed class PerfPose
    {
        public string Name, Height, Note;
        public double X, Y, Z, Yaw, Pitch, SettleSeconds;
        public int Frames;
    }

    /// <export>/perf/poses.json. Parse checks what the schema checks (types, ranges, frames 300..100000, unique names,
    /// map.fileId within uint32, coordinates within +-1e6 m, settleSeconds <= 3600) and throws FormatException naming
    /// the field. Every value is range-checked before it is narrowed (frames to int, coordinates to Unity's float).
    public sealed class PerfPoses
    {
        public const int MinFrames = 300;
        public const int MaxFrames = 100000;
        public const double MaxFileId = 4294967295;   // GW2 file ids are uint32
        public const double MaxCoordinate = 1e6;      // metres; float keeps ~0.06 m here
        public const double MaxSettleSeconds = 3600;
        public long MapFileId;
        public string MapName;
        public double? FrameBudgetMs;
        public readonly List<PerfPose> Poses = new List<PerfPose>();

        public static PerfPoses Parse(string json)
        {
            var root = MiniJson.Parse(json) as Dictionary<string, object>;
            if (root == null) throw new FormatException("poses: not a JSON object");
            if (Str(root, "format", "poses") != "castlemist-perf-poses") throw new FormatException("poses.format: must be castlemist-perf-poses");
            if (Num(root, "version", "poses") != 1) throw new FormatException("poses.version: must be 1");
            var map = Obj(root, "map", "poses");
            var r = new PerfPoses { MapFileId = checked((long)Int(map, "fileId", "poses.map", 1, MaxFileId)) };
            if (map.TryGetValue("name", out object mn) && mn != null) r.MapName = mn as string ?? throw new FormatException("poses.map.name: not a string");
            if (!root.TryGetValue("frameBudgetMs", out object fb)) throw new FormatException("poses.frameBudgetMs: missing (null for none)");
            if (fb != null)
            {
                if (!(fb is double b) || b < 0) throw new FormatException("poses.frameBudgetMs: a number >= 0 or null");
                r.FrameBudgetMs = b;
            }
            if (!root.TryGetValue("poses", out object pl) || !(pl is List<object> list) || list.Count == 0)
                throw new FormatException("poses.poses: a non-empty array");
            var names = new HashSet<string>(StringComparer.Ordinal);
            for (int i = 0; i < list.Count; ++i)
            {
                string at = "poses.poses[" + i + "]";
                var o = list[i] as Dictionary<string, object> ?? throw new FormatException(at + ": not an object");
                var p = new PerfPose
                {
                    Name = Str(o, "name", at),
                    Yaw = Range(Num(o, "yaw", at), -360, 360, at + ".yaw"),
                    Pitch = Range(Num(o, "pitch", at), -90, 90, at + ".pitch"),
                    Height = Str(o, "height", at),
                    SettleSeconds = Range(Num(o, "settleSeconds", at), 0, MaxSettleSeconds, at + ".settleSeconds"),
                    Frames = checked((int)Int(o, "frames", at, MinFrames, MaxFrames)),
                };
                if (p.Name.Trim().Length == 0) throw new FormatException(at + ".name: empty");
                if (!names.Add(p.Name)) throw new FormatException(at + ".name: duplicate pose name " + p.Name);
                if (p.Height != "player-eye" && p.Height != "camera") throw new FormatException(at + ".height: player-eye or camera");
                if (!o.TryGetValue("position", out object po) || !(po is List<object> pos) || pos.Count != 3 || pos.Any(v => !(v is double)))
                    throw new FormatException(at + ".position: three numbers");
                p.X = Range((double)pos[0], -MaxCoordinate, MaxCoordinate, at + ".position[0]");
                p.Y = Range((double)pos[1], -MaxCoordinate, MaxCoordinate, at + ".position[1]");
                p.Z = Range((double)pos[2], -MaxCoordinate, MaxCoordinate, at + ".position[2]");
                if (o.TryGetValue("note", out object note) && note != null) p.Note = note as string;
                r.Poses.Add(p);
            }
            return r;
        }

        static Dictionary<string, object> Obj(Dictionary<string, object> o, string k, string at)
        {
            if (!o.TryGetValue(k, out object v) || !(v is Dictionary<string, object> d)) throw new FormatException(at + "." + k + ": missing or not an object");
            return d;
        }

        static string Str(Dictionary<string, object> o, string k, string at)
        {
            if (!o.TryGetValue(k, out object v) || !(v is string s)) throw new FormatException(at + "." + k + ": missing or not a string");
            return s;
        }

        static double Num(Dictionary<string, object> o, string k, string at)
        {
            if (!o.TryGetValue(k, out object v) || !(v is double d)) throw new FormatException(at + "." + k + ": missing or not a number");
            return d;
        }

        static double Int(Dictionary<string, object> o, string k, string at, double min, double max)
        {
            double d = Num(o, k, at);
            if (double.IsNaN(d) || double.IsInfinity(d) || d != Math.Floor(d)) throw new FormatException(at + "." + k + ": not an integer");
            if (d < min) throw new FormatException(at + "." + k + ": " + d.ToString(CultureInfo.InvariantCulture) + " is below minimum " + min.ToString(CultureInfo.InvariantCulture));
            if (d > max) throw new FormatException(at + "." + k + ": " + d.ToString("R", CultureInfo.InvariantCulture) + " is above maximum " + max.ToString(CultureInfo.InvariantCulture));
            return d;
        }

        static double Range(double d, double lo, double hi, string at)
        {
            if (double.IsNaN(d) || d < lo || d > hi) throw new FormatException(at + ": out of range");
            return d;
        }
    }

    /// One recorded series of a pose: its values (ms for time series), or why it has none.
    public sealed class PerfSeries
    {
        public string Key;
        public bool Time = true;
        public readonly List<double> Values = new List<double>();
        /// Set when the series could not be measured (marker not found, GPU time not reported, ...).
        public string UnavailableReason;
    }

    public sealed class PerfPoseResult
    {
        public PerfPose Pose;
        /// How the pose was placed ("clientsim-player", "camera", ...).
        public string Placement;
        /// Where the view actually was after settling (x, y, z, yaw, pitch), or null when unknown.
        public double[] Actual;
        public int Frames;
        public readonly List<PerfSeries> Series = new List<PerfSeries>();
        /// Renderers visible to any camera, counted once after recording; -1 when unavailable.
        public long VisibleRenderers = -1;
        public readonly List<string> Notes = new List<string>();
        /// The rendered view on each sampled frame; null when not tracked (a pose then cannot be complete).
        public PerfHold Hold;
        /// The benchmark camera, its output and the other cameras seen during the pose; null when not recorded.
        public PerfCameras Cameras;
        /// FrameTimingManager attribution for this pose; null when FTM was not polled.
        public FtmWindow Ftm;
        /// Set when the run ended before this pose finished (abort, timeout, domain reload).
        public string Aborted;
        /// PerfStatus.Pose fills these: "complete" or "incomplete", and why.
        public string Status;
        public readonly List<string> Problems = new List<string>();
    }

    /// Whether a pose's view stayed where it was put, on every sampled frame. PerfBench adds, per sampled frame, the view
    /// the view camera rendered in that frame (read at its post-render, after the bench's pre-cull re-apply and anything
    /// after it; PerfFrames pairs it with the frame's recorder values), and for a player-eye pose the player's feet
    /// (VRCPlayerApi GetPosition, and GetRotation's yaw) in that frame; or null with controlled = false when the bench did
    /// not control or did not see that frame's view.
    ///   camera pose      Reference is the requested camera pose (ForCamera); every view must be within tolerance of it.
    ///   player-eye pose  RequestedFeet is the requested feet position and yaw (ForPlayer). Each frame's feet must be within
    ///                    tolerance of them, and its view must look along the requested yaw from above them (eye within
    ///                    EyeHorizontalToleranceM horizontally, 0..MaxEyeHeightM up: the eye height is ClientSim's); a frame
    ///                    that is not is "misplaced". The first placed view is then the reference the others must hold to.
    /// A frame counts toward the deltas only when controlled and placed; Add returns whether the frame is verified.
    public sealed class PerfHold
    {
        public const double PositionToleranceM = 0.05, AngleToleranceDeg = 1.0;
        /// Player-eye: how far the ClientSim eye may sit from the feet horizontally, and above them. Bounds for a seated or
        /// standing avatar, not measurements (UNVERIFIED against ClientSim's avatars).
        public const double EyeHorizontalToleranceM = 0.5, MaxEyeHeightM = 3.0;
        /// The view to hold (x, y, z, yaw, pitch): the requested camera pose, or for a player-eye pose the first placed view.
        public double[] Reference;
        /// Player-eye only: the requested feet (x, y, z, yaw). Null for a camera pose.
        public double[] RequestedFeet;
        public int Frames, Uncontrolled, Misplaced;
        public double MaxPositionDelta, MaxAngleDelta, MaxFeetDelta, MaxFeetYawDelta;

        /// What the view is checked against: "requested-camera", "requested-feet", or "first-view" (no requested pose: a
        /// pose that could not be placed; it is incomplete anyway).
        public string ReferenceKind = "first-view";

        public static PerfHold ForCamera(double x, double y, double z, double yaw, double pitch)
        {
            return new PerfHold { Reference = new[] { x, y, z, yaw, pitch }, ReferenceKind = "requested-camera" };
        }

        public static PerfHold ForPlayer(double x, double y, double z, double yaw)
        {
            return new PerfHold { RequestedFeet = new[] { x, y, z, yaw }, ReferenceKind = "requested-feet" };
        }

        public bool Add(double[] view, bool controlled) { return Add(view, null, controlled); }

        /// One sampled frame: its rendered view, the player's feet (x, y, z, yaw; player-eye only) and whether the bench
        /// controlled it. True when the frame is verified: controlled, placed, and within tolerance of the reference.
        public bool Add(double[] view, double[] feet, bool controlled)
        {
            ++Frames;
            if (!controlled || view == null || view.Length < 5) { ++Uncontrolled; return false; }
            if (RequestedFeet != null)
            {
                if (feet == null || feet.Length < 4) { ++Misplaced; return false; }
                double fx = feet[0] - RequestedFeet[0], fy = feet[1] - RequestedFeet[1], fz = feet[2] - RequestedFeet[2];
                double feetDelta = Math.Sqrt(fx * fx + fy * fy + fz * fz), feetYaw = AngleDelta(feet[3], RequestedFeet[3]);
                MaxFeetDelta = Math.Max(MaxFeetDelta, feetDelta);
                MaxFeetYawDelta = Math.Max(MaxFeetYawDelta, feetYaw);
                double ex = view[0] - RequestedFeet[0], ez = view[2] - RequestedFeet[2], up = view[1] - RequestedFeet[1];
                bool placed = feetDelta <= PositionToleranceM && feetYaw <= AngleToleranceDeg &&
                              Math.Sqrt(ex * ex + ez * ez) <= EyeHorizontalToleranceM && up >= 0 && up <= MaxEyeHeightM &&
                              AngleDelta(view[3], RequestedFeet[3]) <= AngleToleranceDeg;
                if (!placed) { ++Misplaced; return false; }
            }
            if (Reference == null) Reference = (double[])view.Clone();
            double dx = view[0] - Reference[0], dy = view[1] - Reference[1], dz = view[2] - Reference[2];
            double pos = Math.Sqrt(dx * dx + dy * dy + dz * dz), ang = Math.Max(AngleDelta(view[3], Reference[3]), AngleDelta(view[4], Reference[4]));
            MaxPositionDelta = Math.Max(MaxPositionDelta, pos);
            MaxAngleDelta = Math.Max(MaxAngleDelta, ang);
            return pos <= PositionToleranceM && ang <= AngleToleranceDeg;
        }

        public bool Held
        {
            get
            {
                return Frames > 0 && Uncontrolled == 0 && Misplaced == 0 && MaxPositionDelta <= PositionToleranceM && MaxAngleDelta <= AngleToleranceDeg;
            }
        }

        /// The smallest difference between two angles in degrees (0..180), wrapping at 360.
        public static double AngleDelta(double a, double b)
        {
            double d = (a - b) % 360.0;
            if (d < 0) d += 360.0;
            return Math.Min(d, 360.0 - d);
        }

        public string Json()
        {
            string feet = RequestedFeet != null
                ? ",\"maxFeetDeltaM\":" + PerfStats.Num(MaxFeetDelta) + ",\"maxFeetYawDeltaDeg\":" + PerfStats.Num(MaxFeetYawDelta)
                : "";
            return "{\"frames\":" + Frames + ",\"uncontrolled\":" + Uncontrolled + ",\"misplaced\":" + Misplaced + ",\"reference\":" + PerfStats.Q(ReferenceKind) +
                   ",\"maxPositionDeltaM\":" + PerfStats.Num(MaxPositionDelta) + ",\"maxAngleDeltaDeg\":" + PerfStats.Num(MaxAngleDelta) + feet +
                   ",\"held\":" + (Held ? "true" : "false") + "}";
        }
    }

    /// The view camera's post-render, frame by frame (PerfBench calls Rendered from it; Competing from another camera's
    /// pre-cull). The bench reads the ProfilerRecorders at the view camera's post-render of frame f: the frame is still
    /// in progress, so their LastValue is frame f-1's (an assumption about ProfilerRecorder, UNVERIFIED in Unity). The
    /// sample is paired with frame f-1 by its Time.frameCount: the view and feet captured at frame f-1's post-render, and
    /// whether a competing camera rendered to the same output in frame f-1 (every camera of f-1 has rendered by then).
    /// When frame f-1 had no post-render of the view camera (the callback was missed, or nothing rendered), the sample has
    /// no view: uncontrolled.
    public sealed class PerfFrames
    {
        public sealed class Pair
        {
            /// The rendered frame (Time.frameCount) the recorder values read now belong to.
            public int Frame;
            /// The view and feet captured at that frame's post-render; null when there was none.
            public double[] View, Feet;
            public bool Controlled;
            /// Why not controlled: "missed" (no post-render in that frame) or "competing" (another camera replaced the output).
            public string Why;
        }

        public int LastFrame = -1;
        public double[] LastView, LastFeet;
        public int Missed, CompetingFrames;
        /// R6 PERF4 evidence: further post-renders of the benchmark camera in a frame it already rendered. Only the first
        /// is checked (its view is the one paired with the frame); a later one may draw another view to the same output.
        public int Repeated;
        // The last two frames a competing camera was seen in (only frame f-1 is asked about, at frame f): no allocation.
        int competingLast = int.MinValue, competingPrev = int.MinValue;

        /// Another camera replaced the benchmark camera's output in `frame`.
        public void Competing(int frame)
        {
            if (frame == competingLast) return;
            competingPrev = competingLast;
            competingLast = frame;
        }

        /// The view camera's post-render of `frame`: returns the pair for frame - 1 (null for a second callback in the same
        /// frame) and remembers this frame's view and feet for the next one.
        public Pair Rendered(int frame, double[] view, double[] feet)
        {
            if (frame == LastFrame) { ++Repeated; return null; }
            var p = new Pair { Frame = frame - 1 };
            if (LastFrame == frame - 1)
            {
                p.View = LastView;
                p.Feet = LastFeet;
                p.Controlled = competingLast != frame - 1 && competingPrev != frame - 1;
                if (!p.Controlled) p.Why = "competing";
            }
            else p.Why = "missed";
            LastFrame = frame;
            LastView = view;
            LastFeet = feet;
            return p;
        }

        /// Counts a pair that became a sample (so missed and competing frames are counted only where they matter).
        public void Counted(Pair p)
        {
            if (p.Why == "missed") ++Missed;
            else if (p.Why == "competing") ++CompetingFrames;
        }

        /// A new pose: nothing from the previous one carries over.
        public void Reset()
        {
            LastFrame = -1;
            LastView = LastFeet = null;
            Missed = CompetingFrames = Repeated = 0;
            competingLast = competingPrev = int.MinValue;
        }
    }

    /// Which FrameTimingManager records belong to a pose, by capture time. A record carries no frame index, only the CPU
    /// time its frame started (frameStartTimestamp), and arrives some frames late. PerfBench stamps the view camera's
    /// post-render of every frame of the pose with the bench's clock (Rendered), and FtmClock converts a record's start
    /// to that clock. Frame f started after frame f-1's post-render and before frame f's, so a record whose start lies
    /// in (stamp(f-1), stamp(f)] is frame f's, when both stamps are known (consecutive post-renders). Then:
    ///   frame f was sampled with a verified view (Sampled(f, true))  Accept
    ///   frame f was sampled, view not verified                      Unverified (counted, not used)
    ///   frame f was not sampled (settle, drain)                     Ignore
    ///   no frame found, inside the sampled span                     Unattributed (counted, not used)
    ///   before or after the pose's frames                           Ignore (another pose's window may take it)
    /// Late records are thus never assigned by an offset: a record that reaches the bench during the next pose is still
    /// classified by its own start time. The pose is held after its last sample (the drain) until a record starting after
    /// the last sampled frame's post-render has arrived (all earlier ones have then been delivered, records being in
    /// frame order), or MaxDrainFrames updates have passed. When the clocks cannot be compared, attribution is unavailable
    /// (UnavailableReason) and no record is used.
    ///
    /// R6 PERF2: ordering alone does not show the two clocks share an epoch (a steady one-frame offset puts every record in
    /// the previous frame's interval and still passes). So the run must also show they agree within a bound:
    ///   bound     every record tied to a rendered frame f (start in (stamp(f-1), stamp(f)]) starts no later than f's
    ///             post-render and no earlier than its own cpuMainThreadFrameTime (+ AlignToleranceMs) before it: the view
    ///             camera's post-render runs on the main thread inside that frame's main-thread work;
    ///   evidence  for every shift of 1..MaxAlignLag frames either way, at least one frame where that shift would have
    ///             broken the bound (a neighbour's start-to-post-render span longer than this record's main-thread time).
    /// CheckAlignment gives "shown" (both hold over at least MinAlignRecords records), "contradicted" (a record breaks the
    /// bound) or "not-shown" (too few records, or a run too steady to tell a shift apart); AlignRun makes the verdict
    /// run-wide (the offset is a property of the two clocks): shown in a pose and contradicted in none, else every pose's
    /// attribution is unavailable. A uniformly steady run is therefore reported unavailable.
    public sealed class FtmWindow
    {
        public const int MaxDrainFrames = 30;
        public const int MinAlignRecords = 30, MaxAlignLag = 2;
        public const double AlignToleranceMs = 0.5;
        public const string AlignShown = "shown", AlignNotShown = "not-shown", AlignContradicted = "contradicted";
        /// Bench clock ticks per millisecond (Stopwatch.Frequency / 1000); PerfBench sets it.
        public double TicksPerMs = 10000;
        /// CheckAlignment's verdict (null until it ran) and its detail.
        public string Alignment, AlignmentDetail;
        public enum Verdict { Ignore, Accept, Unverified, Unattributed }

        /// Frame numbers (Time.frameCount) of the first and last sampled frame (int.MaxValue while unset).
        public int FirstSample = int.MaxValue, LastSample = int.MaxValue;
        public int Accepted, Unverified, Unattributed;
        /// Records read while this was the current pose, and records (read at any time) that fell among its rendered frames.
        public int SeenWhileCurrent, InFrames;
        /// True once a record starting after the last sampled frame arrived; false when the drain was cut short.
        public bool Drained;
        /// Set when records cannot be attributed (no timestamps, a clock that does not match the bench's).
        public string UnavailableReason;

        readonly List<int> frames = new List<int>();
        readonly List<long> stamps = new List<long>();
        readonly Dictionary<int, bool> sampled = new Dictionary<int, bool>();
        // PERF2: per rendered frame, the first record tied to it (its start, bench clock) and that record's main-thread ms.
        readonly Dictionary<int, long> recordStart = new Dictionary<int, long>();
        readonly Dictionary<int, double> recordMainMs = new Dictionary<int, double>();

        /// The view camera's post-render of `frame` at `stamp` (bench clock). Frames and stamps only increase.
        public void Rendered(int frame, long stamp)
        {
            if (frames.Count > 0 && (frame <= frames[frames.Count - 1] || stamp < stamps[stamps.Count - 1])) return;
            frames.Add(frame);
            stamps.Add(stamp);
        }

        /// Frame `frame`'s CPU sample was taken; `verified`: with a controlled, placed and held view.
        public void Sampled(int frame, bool verified)
        {
            sampled[frame] = verified;
            if (FirstSample == int.MaxValue) FirstSample = frame;
        }

        public void MarkUnavailable(string why) { if (UnavailableReason == null) UnavailableReason = why; }

        /// The rendered frame f whose post-render interval (stamp(f-1), stamp(f)] holds `start` when both stamps are known
        /// (consecutive post-renders); -1 otherwise.
        int FrameOf(long start)
        {
            if (stamps.Count == 0 || start <= stamps[0] || start > stamps[stamps.Count - 1]) return -1;
            int i = stamps.BinarySearch(start);
            if (i < 0) i = ~i;
            return frames[i - 1] == frames[i] - 1 ? frames[i] : -1;
        }

        public Verdict Classify(long start)
        {
            if (UnavailableReason != null || stamps.Count == 0 || start <= stamps[0] || start > stamps[stamps.Count - 1]) return Verdict.Ignore;
            int i = stamps.BinarySearch(start);
            if (i < 0) i = ~i;   // the first stamp >= start; i >= 1 here
            int f = frames[i];
            if (frames[i - 1] != f - 1)
                return FirstSample != int.MaxValue && f > FirstSample && (LastSample == int.MaxValue || frames[i - 1] < LastSample) ? Verdict.Unattributed : Verdict.Ignore;
            if (!sampled.TryGetValue(f, out bool ok)) return Verdict.Ignore;
            return ok ? Verdict.Accept : Verdict.Unverified;
        }

        /// Classifies and counts one record (its start in the bench clock; `current`: read while this is the current
        /// pose); notes the end of the drain.
        public Verdict Add(long start, bool current = false, double mainThreadMs = 0)
        {
            if (UnavailableReason != null) return Verdict.Ignore;
            if (current) ++SeenWhileCurrent;
            int rf = FrameOf(start);   // any rendered frame (settle and drain too): the alignment check uses them all
            if (rf >= 0 && !recordStart.ContainsKey(rf))
            {
                recordStart[rf] = start;
                if (mainThreadMs > 0 && !double.IsNaN(mainThreadMs) && !double.IsInfinity(mainThreadMs)) recordMainMs[rf] = mainThreadMs;
            }
            if (stamps.Count > 0 && start > stamps[0] && start <= stamps[stamps.Count - 1]) ++InFrames;
            if (LastSample != int.MaxValue)
            {
                int i = frames.BinarySearch(LastSample);
                if (i >= 0 && start > stamps[i]) Drained = true;
            }
            Verdict v = Classify(start);
            if (v == Verdict.Accept) ++Accepted;
            else if (v == Verdict.Unverified) ++Unverified;
            else if (v == Verdict.Unattributed) ++Unattributed;
            return v;
        }

        /// At the end of the pose: records arrived while it was current, yet none fell among its rendered frames. With
        /// hundreds of frames rendered, that means the timestamps are not on the bench's clock: unavailable for this pose.
        public void CheckClock()
        {
            if (UnavailableReason == null && SeenWhileCurrent > 0 && InFrames == 0)
                MarkUnavailable(SeenWhileCurrent + " FrameTimingManager record(s) read during the pose, none within its rendered frames: their clock does not match the bench's");
        }

        /// R6 PERF2: whether this pose's records show the FTM and bench clocks agree within the bound (see the class
        /// comment). Sets and returns Alignment; AlignmentDetail says why.
        public string CheckAlignment()
        {
            var stampOf = new Dictionary<int, long>(frames.Count);
            for (int k = 0; k < frames.Count; ++k) stampOf[frames[k]] = stamps[k];
            double tol = AlignToleranceMs;
            int n = 0, broken = 0;
            var evidence = new int[2 * MaxAlignLag + 1];
            foreach (KeyValuePair<int, long> kv in recordStart)
            {
                int g = kv.Key;
                if (!recordMainMs.TryGetValue(g, out double m) || !stampOf.TryGetValue(g, out long st)) continue;
                ++n;
                double span = (st - kv.Value) / TicksPerMs;   // frame start to its post-render
                if (span < -tol || span > m + tol) ++broken;
                for (int lag = -MaxAlignLag; lag <= MaxAlignLag; ++lag)
                {
                    if (lag == 0 || !recordStart.TryGetValue(g + lag, out long s2) || !stampOf.TryGetValue(g + lag, out long st2)) continue;
                    if ((st2 - s2) / TicksPerMs > m + tol) ++evidence[lag + MaxAlignLag];   // shifted by `lag`, this record would break
                }
            }
            if (broken > 0)
            {
                Alignment = AlignContradicted;
                AlignmentDetail = broken + " of " + n + " FrameTimingManager record(s) start outside [post-render - cpuMainThreadFrameTime - " +
                                  PerfStats.Num(tol) + " ms, post-render] of the frame they fall in: the FTM clock is offset from the bench's";
            }
            else if (n < MinAlignRecords)
            {
                Alignment = AlignNotShown;
                AlignmentDetail = "only " + n + " FrameTimingManager record(s) with a cpuMainThreadFrameTime fell in rendered frames (" + MinAlignRecords + " needed)";
            }
            else
            {
                var missing = new List<string>();
                for (int lag = -MaxAlignLag; lag <= MaxAlignLag; ++lag)
                    if (lag != 0 && evidence[lag + MaxAlignLag] == 0) missing.Add((lag > 0 ? "+" : "") + lag);
                Alignment = missing.Count == 0 ? AlignShown : AlignNotShown;
                AlignmentDetail = missing.Count == 0
                    ? n + " record(s) within the bound; shifts of 1.." + MaxAlignLag + " frame(s) either way would have broken it"
                    : "the frame times were too even to rule out a shift of " + string.Join(", ", missing) + " frame(s) (" + n + " record(s) within the bound)";
            }
            return Alignment;
        }

        /// R6 PERF2, run-wide: null when alignment was shown in some pose and contradicted in none; otherwise the reason, and
        /// every window's attribution is marked unavailable. Null with nothing marked when no window had a record to check
        /// (the FTM series then have no values and say so on their own).
        public static string AlignRun(IEnumerable<FtmWindow> windows)
        {
            var ws = windows.Where(w => w != null).ToList();
            string contradicted = null, notShown = null;
            bool shown = false, any = false;
            foreach (FtmWindow w in ws)
            {
                if (w.UnavailableReason != null || w.recordStart.Count == 0) continue;
                any = true;
                string v = w.CheckAlignment();
                if (v == AlignContradicted) { if (contradicted == null) contradicted = w.AlignmentDetail; }
                else if (v == AlignShown) shown = true;
                else if (notShown == null) notShown = w.AlignmentDetail;
            }
            if (!any) return null;
            string why = contradicted ?? (shown ? null : notShown);
            if (why == null) return null;
            why = "clock agreement not shown: " + why;
            foreach (FtmWindow w in ws) w.MarkUnavailable(why);
            return why;
        }

        /// The update frame after which the drain stops waiting.
        public int DrainLimit { get { return LastSample == int.MaxValue ? int.MaxValue : LastSample + MaxDrainFrames; } }

        public string Json()
        {
            return "{\"attribution\":" + PerfStats.Q(UnavailableReason == null ? "capture-timestamp" : "unavailable") +
                   ",\"accepted\":" + Accepted + ",\"unverified\":" + Unverified + ",\"unattributed\":" + Unattributed +
                   ",\"drained\":" + (Drained ? "true" : "false") + ",\"maxDrainFrames\":" + MaxDrainFrames +
                   (Alignment != null ? ",\"alignment\":" + PerfStats.Q(Alignment) + ",\"alignmentDetail\":" + PerfStats.Q(AlignmentDetail) : "") +
                   (UnavailableReason != null ? ",\"unavailableReason\":" + PerfStats.Q(UnavailableReason) : "") + "}";
        }
    }

    /// FrameTimingManager timestamps against the bench's clock (System.Diagnostics.Stopwatch). Unity documents its
    /// timestamps in ticks of FrameTimingManager.GetCpuTimerFrequency(), not their epoch; whether they share
    /// Stopwatch's (QueryPerformanceCounter on Windows) is UNVERIFIED, so it is checked twice: here, a record must not
    /// start after the bench's now (that is a different clock, and makes attribution unavailable for the run); and per
    /// pose (FtmWindow.CheckClock), records seen during a pose must land among its rendered frames. An old record is not
    /// a different clock (a slow frame is delivered after it ends): it passes here and lands before the pose's frames.
    public static class FtmClock
    {
        public static bool TryConvert(ulong timestamp, ulong ftmFrequency, long stopwatchFrequency, long now, out long converted, out string why)
        {
            converted = 0;
            why = null;
            if (timestamp == 0) { why = "FrameTimingManager gave no frameStartTimestamp"; return false; }
            if (ftmFrequency == 0 || stopwatchFrequency <= 0) { why = "no CPU timer frequency to convert FrameTimingManager timestamps"; return false; }
            double t = ftmFrequency == (ulong)stopwatchFrequency ? timestamp : (double)timestamp * stopwatchFrequency / ftmFrequency;
            if (t > long.MaxValue) { why = "FrameTimingManager timestamp out of range of the bench clock"; return false; }
            converted = (long)t;
            if (converted > now) { why = "a FrameTimingManager record starts after the bench clock's now: the clocks differ"; return false; }
            return true;
        }
    }

    /// The benchmark camera, the output it renders to, and every other game camera seen during a pose with its role:
    ///   competing     same output, depth >= the benchmark camera's, and it clears colour (Skybox / SolidColor): it
    ///                 replaces what the benchmark camera drew, so that frame is not controlled. Equal depth has no
    ///                 defined order in Unity; it is taken as competing (the conservative choice) and listed sameDepth.
    ///   overlay       same output, depth >= the benchmark camera's, clears depth only or nothing: draws on top (a HUD);
    ///                 recorded (its cost is in the numbers), the frame stays controlled.
    ///   below         same output, lower depth: drawn first, then overdrawn by the benchmark camera.
    ///   other-output  a render texture or another display: does not touch the benchmark output.
    /// Compositing is read from Camera.clearFlags, which the built-in pipeline honours; under a scriptable pipeline
    /// (URP camera stacking) the camera's render type decides instead (UNVERIFIED there).
    public sealed class PerfCameras
    {
        public const string Competing = "competing", Overlay = "overlay", Below = "below", OtherOutput = "other-output";
        public string ViewName, ViewOutput, ChosenBy;
        public double ViewDepth;
        sealed class Seen { public string Name, Output, Role; public double Depth; public int Frames; }
        readonly Dictionary<string, Seen> seen = new Dictionary<string, Seen>(StringComparer.Ordinal);
        readonly Dictionary<object, Seen> byCamera = new Dictionary<object, Seen>();

        public static string Role(bool sameOutput, double depth, double viewDepth, bool clearsColor)
        {
            if (!sameOutput) return OtherOutput;
            if (depth < viewDepth) return Below;
            return clearsColor ? Competing : Overlay;
        }

        /// One render of another camera (pre-cull), with its role; counted per distinct name, output, depth and role.
        public void Add(string name, string output, double depth, string role) { Add(null, name, output, depth, role); }

        /// The same, remembered by `camera` so the next render with the same role is counted by Count without strings.
        public void Add(object camera, string name, string output, double depth, string role)
        {
            string key = name + "\n" + output + "\n" + depth.ToString("R", CultureInfo.InvariantCulture) + "\n" + role;
            if (!seen.TryGetValue(key, out Seen s)) seen[key] = s = new Seen { Name = name, Output = output, Depth = depth, Role = role };
            ++s.Frames;
            if (camera != null) byCamera[camera] = s;
        }

        /// The names of the cameras seen with `role` (R6 PERF3 evidence: an overlay is assumed not to cover the view).
        public List<string> Named(string role)
        {
            return seen.Values.Where(s => s.Role == role).Select(s => s.Name).Distinct().OrderBy(x => x, StringComparer.Ordinal).ToList();
        }

        /// Counts one more render of a camera already added with this role; false when it must be added (Add).
        public bool Count(object camera, string role)
        {
            if (camera == null || !byCamera.TryGetValue(camera, out Seen s) || s.Role != role) return false;
            ++s.Frames;
            return true;
        }

        public string Json()
        {
            string view = ViewName == null ? "null"
                : "{\"name\":" + PerfStats.Q(ViewName) + ",\"output\":" + PerfStats.Q(ViewOutput) + ",\"depth\":" + PerfStats.Num(ViewDepth) +
                  ",\"chosenBy\":" + PerfStats.Q(ChosenBy) + "}";
            var others = seen.Values.OrderBy(s => s.Name, StringComparer.Ordinal).ThenBy(s => s.Output, StringComparer.Ordinal).ThenBy(s => s.Depth)
                .Select(s => "{\"name\":" + PerfStats.Q(s.Name) + ",\"output\":" + PerfStats.Q(s.Output) + ",\"depth\":" + PerfStats.Num(s.Depth) +
                             ",\"role\":" + PerfStats.Q(s.Role) + (s.Role != OtherOutput && s.Role != Below && s.Depth == ViewDepth ? ",\"sameDepth\":true" : "") +
                             ",\"frames\":" + s.Frames + "}");
            return "{\"view\":" + view + ",\"others\":[" + string.Join(",", others) + "]}";
        }
    }

    /// The local player's immobilisation (VRCPlayerApi.Immobilize). VRCPlayerApi has no getter for it; the bench reads
    /// the state before the run only where something readable exposes it (best effort), and otherwise leaves it alone:
    ///   before false    Immobilize(true) during the run, Immobilize(false) after
    ///   before true     already immobilised by the world: not called, left immobilised
    ///   before unknown  not called at all (it could release a lock the world holds); the player is held by speed 0,
    ///                   gravity 0 and velocity 0, and the per-frame placement check catches any movement
    public static class PerfImmobilize
    {
        public static bool ShouldLock(bool? before) { return before == false; }

        /// R6 PERF5: which ClientSim player controller holds the local player's state, given for each controller in the scene
        /// whether it belongs to the local player (PerfBench: on the local player's GameObject or in its hierarchy). The index
        /// of the only one that does; -1 when none or several do, with `why`: the state is then unknown and Immobilize is not
        /// touched (ShouldLock(null) is false).
        public static int LocalController(IList<bool> ownedByLocalPlayer, out string why)
        {
            int count = ownedByLocalPlayer == null ? 0 : ownedByLocalPlayer.Count;
            var mine = new List<int>();
            for (int i = 0; i < count; ++i)
                if (ownedByLocalPlayer[i]) mine.Add(i);
            if (mine.Count == 1) { why = null; return mine[0]; }
            why = count == 0 ? "no ClientSim player controller in the scene"
                : mine.Count == 0 ? "none of the " + count + " ClientSim player controller(s) belongs to the local player"
                : mine.Count + " of the " + count + " ClientSim player controllers belong to the local player: which one holds its state is ambiguous";
            return -1;
        }

        /// The value to restore after the run, or null when the bench did not change it.
        public static bool? RestoreTo(bool? before, bool locked) { return locked && before == false ? false : (bool?)null; }

        public static string Describe(bool? before, string source, bool locked)
        {
            if (before == null) return "player immobilisation before the run: unknown (" + (source ?? "no readable state") + "); VRCPlayerApi.Immobilize was not called, the player was held by speed 0, gravity 0 and velocity 0 only";
            if (before == true) return "player immobilisation before the run: true (read from " + source + "); already immobilised, Immobilize not called and left as it was";
            return "player immobilisation before the run: false (read from " + source + "); " +
                   (locked ? "Immobilize(true) during the run, Immobilize(false) after" : "Immobilize(true) failed: the player was held by speed 0 only");
        }

        public static string Json(bool? before) { return before == null ? PerfStats.Q("unknown") : before.Value ? "true" : "false"; }
    }

    /// R6 PERF1 evidence: whether the view a camera renders (its cameraToWorldMatrix: position, forward, up) differs from the
    /// one its Transform gives. A script that overrides worldToCameraMatrix renders another viewpoint while the Transform,
    /// which the hold checks, stays put. Directions are normalised first (a scaled Transform does not count). Recorded as
    /// evidence only; it does not change a frame's verdict.
    public static class PerfViewEvidence
    {
        public const double PositionToleranceM = 0.001, AngleToleranceDeg = 0.05;

        public static bool Differs(double[] matrixPos, double[] matrixForward, double[] matrixUp,
                                   double[] transformPos, double[] transformForward, double[] transformUp)
        {
            double dx = matrixPos[0] - transformPos[0], dy = matrixPos[1] - transformPos[1], dz = matrixPos[2] - transformPos[2];
            if (Math.Sqrt(dx * dx + dy * dy + dz * dz) > PositionToleranceM) return true;
            return Angle(matrixForward, transformForward) > AngleToleranceDeg || Angle(matrixUp, transformUp) > AngleToleranceDeg;
        }

        static double Angle(double[] a, double[] b)
        {
            double la = Math.Sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), lb = Math.Sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
            if (la == 0 || lb == 0) return 180;
            double c = (a[0] * b[0] + a[1] * b[1] + a[2] * b[2]) / (la * lb);
            return Math.Acos(Math.Max(-1, Math.Min(1, c))) * 180 / Math.PI;
        }
    }

    /// Restore steps run each on their own: one that throws does not stop the others.
    public static class PerfRestore
    {
        /// Runs every step; returns "<name>: <message>" for each that threw.
        public static List<string> All(IList<KeyValuePair<string, Action>> steps)
        {
            var failed = new List<string>();
            foreach (var s in steps)
            {
                try { s.Value(); }
                catch (Exception e)
                {
                    Exception inner = e is System.Reflection.TargetInvocationException && e.InnerException != null ? e.InnerException : e;
                    failed.Add(s.Key + ": " + inner.Message);
                }
            }
            return failed;
        }
    }

    public static class PerfStatus
    {
        public const string Complete = "complete", Incomplete = "incomplete", Aborted = "aborted";

        /// Sets r.Status and r.Problems: complete only with every requested frame, the view held on each, the
        /// requested placement, and no abort.
        public static string Pose(PerfPoseResult r)
        {
            r.Problems.Clear();
            if (r.Aborted != null) r.Problems.Add("run ended during this pose: " + r.Aborted);
            if (r.Frames < r.Pose.Frames) r.Problems.Add(r.Frames + " of " + r.Pose.Frames + " frames recorded");
            if (r.Hold == null) r.Problems.Add("view not tracked");
            else if (!r.Hold.Held)
                r.Problems.Add("view not held: " + r.Hold.Uncontrolled + " of " + r.Hold.Frames + " frames not controlled" +
                               (r.Hold.RequestedFeet != null ? ", " + r.Hold.Misplaced + " not at the requested feet and yaw (feet up to " +
                                                               PerfStats.Num(r.Hold.MaxFeetDelta) + " m and " + PerfStats.Num(r.Hold.MaxFeetYawDelta) + " deg off)" : "") +
                               ", moved up to " + PerfStats.Num(r.Hold.MaxPositionDelta) + " m and " + PerfStats.Num(r.Hold.MaxAngleDelta) + " deg");
            string want = r.Pose.Height == "player-eye" ? "clientsim-player" : "camera";
            if (r.Placement != want) r.Problems.Add(r.Pose.Height + " pose placed as " + (r.Placement ?? "nothing") + ", not " + want);
            r.Status = r.Problems.Count == 0 ? Complete : Incomplete;
            return r.Status;
        }

        /// The run: aborted when it ended early, incomplete when a pose is or a pose is missing, else complete.
        public static string Run(IList<PerfPoseResult> results, int requestedPoses, string abort)
        {
            if (abort != null) return Aborted;
            if (results.Count < requestedPoses) return Incomplete;
            foreach (PerfPoseResult r in results)
                if ((r.Status ?? Pose(r)) != Complete) return Incomplete;
            return Complete;
        }

        /// A batch run exits 0 only for a complete run.
        public static int ExitCode(string runStatus) { return runStatus == Complete ? 0 : 1; }
    }

    public static class PerfReport
    {
        /// "<profile>_<yyyy-MM-dd-HHmmss>[_<k>].json", the profile reduced to [A-Za-z0-9._-]; k >= 2 is the suffix
        /// CreateNew adds when the name is taken.
        public static string FileName(string profile, DateTime when, int k = 1)
        {
            return SafeProfile(profile) + "_" + when.ToString("yyyy-MM-dd-HHmmss", CultureInfo.InvariantCulture) +
                   (k > 1 ? "_" + k.ToString(CultureInfo.InvariantCulture) : "") + ".json";
        }

        /// Writes `content` (UTF-8) to a new file in `dir` named FileName(profile, when, k) for the first k whose
        /// file does not exist yet, created with FileMode.CreateNew: an existing report (a baseline) is never
        /// overwritten, also by a run racing this one. Returns the path; throws IOException when no name is free.
        public static string CreateNew(string dir, string profile, DateTime when, string content)
        {
            byte[] bytes = new UTF8Encoding(false).GetBytes(content);
            for (int k = 1; k <= 999; ++k)
            {
                string path = Path.Combine(dir, FileName(profile, when, k)).Replace('\\', '/');
                FileStream fs;
                try { fs = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None); }
                catch (Exception e) when ((e is IOException || e is UnauthorizedAccessException) && (File.Exists(path) || Directory.Exists(path))) { continue; }
                try
                {
                    using (fs) fs.Write(bytes, 0, bytes.Length);
                }
                catch
                {
                    try { File.Delete(path); } catch (IOException) { }
                    throw;
                }
                return path;
            }
            throw new IOException("no free report file name for " + FileName(profile, when) + " in " + dir);
        }

        public static string SafeProfile(string profile)
        {
            var sb = new StringBuilder();
            foreach (char c in (profile ?? "").Trim())
                sb.Append((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_' ? c : '-');
            return sb.Length == 0 ? "default" : sb.ToString();
        }

        /// The castlemist-perf JSON. `map`, `environment` and `sources` are already-formatted JSON values
        /// (sources: one object per series key); the poses are summarised here. `status` is the run's
        /// (PerfStatus.Run); each pose's status comes from PerfStatus.Pose when not set yet.
        public static string ToJson(string tier, string mapJson, string profile, DateTime when, double thresholdMs, double? budgetMs,
                                    string environmentJson, string sourcesJson, IList<PerfPoseResult> poses, IList<string> limitations,
                                    string status)
        {
            var j = new StringBuilder("{\n");
            j.Append(" \"format\":\"castlemist-perf\",\n \"version\":1,\n \"tier\":").Append(PerfStats.Q(tier))
             .Append(",\n \"status\":").Append(PerfStats.Q(status))
             .Append(",\n \"map\":").Append(mapJson)
             .Append(",\n \"profile\":").Append(PerfStats.Q(profile))
             .Append(",\n \"when\":").Append(PerfStats.Q(when.ToString("yyyy-MM-dd HH:mm:ss", CultureInfo.InvariantCulture)))
             .Append(",\n \"thresholdMs\":").Append(PerfStats.Num(thresholdMs))
             .Append(",\n \"frameBudgetMs\":").Append(budgetMs.HasValue ? PerfStats.Num(budgetMs.Value) : "null")
             .Append(",\n \"environment\":").Append(environmentJson)
             .Append(",\n \"sources\":").Append(sourcesJson)
             .Append(",\n \"poses\":[\n");
            for (int i = 0; i < poses.Count; ++i)
            {
                PerfPoseResult r = poses[i];
                PerfPose p = r.Pose;
                j.Append("  {\"name\":").Append(PerfStats.Q(p.Name))
                 .Append(",\n   \"requested\":{\"position\":[").Append(PerfStats.Num(p.X)).Append(',').Append(PerfStats.Num(p.Y)).Append(',').Append(PerfStats.Num(p.Z))
                 .Append("],\"yaw\":").Append(PerfStats.Num(p.Yaw)).Append(",\"pitch\":").Append(PerfStats.Num(p.Pitch))
                 .Append(",\"height\":").Append(PerfStats.Q(p.Height)).Append(",\"settleSeconds\":").Append(PerfStats.Num(p.SettleSeconds))
                 .Append(",\"frames\":").Append(p.Frames).Append('}');
                j.Append(",\n   \"actual\":");
                if (r.Actual == null) j.Append("null");
                else j.Append("{\"position\":[").Append(PerfStats.Num(r.Actual[0])).Append(',').Append(PerfStats.Num(r.Actual[1])).Append(',').Append(PerfStats.Num(r.Actual[2]))
                      .Append("],\"yaw\":").Append(PerfStats.Num(r.Actual[3])).Append(",\"pitch\":").Append(PerfStats.Num(r.Actual[4])).Append('}');
                if (r.Status == null) PerfStatus.Pose(r);
                j.Append(",\n   \"placement\":").Append(PerfStats.Q(r.Placement ?? "")).Append(",\n   \"frames\":").Append(r.Frames)
                 .Append(",\n   \"status\":").Append(PerfStats.Q(r.Status))
                 .Append(",\n   \"problems\":[").Append(string.Join(",", r.Problems.Select(PerfStats.Q))).Append(']')
                 .Append(",\n   \"hold\":").Append(r.Hold != null ? r.Hold.Json() : "null")
                 .Append(",\n   \"ftmFrames\":").Append(r.Ftm != null ? r.Ftm.Json() : "null");
                if (r.Cameras != null) j.Append(",\n   \"cameras\":").Append(r.Cameras.Json());
                AppendGroup(j, "series", r.Series.Where(s => s.Time), thresholdMs, budgetMs);
                AppendGroup(j, "counts", r.Series.Where(s => !s.Time), thresholdMs, budgetMs);
                j.Append(",\n   \"visibleRenderers\":").Append(r.VisibleRenderers >= 0 ? r.VisibleRenderers.ToString(CultureInfo.InvariantCulture) : PerfStats.Q(PerfStats.Unavailable));
                var why = r.Series.Where(s => s.UnavailableReason != null || s.Values.Count == 0).ToList();
                j.Append(",\n   \"unavailable\":{").Append(string.Join(",", why.Select(s => PerfStats.Q(s.Key) + ":" + PerfStats.Q(s.UnavailableReason ?? "no samples")))).Append('}');
                j.Append(",\n   \"notes\":[").Append(string.Join(",", r.Notes.Select(PerfStats.Q))).Append("]}");
                j.Append(i + 1 < poses.Count ? ",\n" : "\n");
            }
            j.Append(" ],\n \"limitations\":[").Append(string.Join(",", (limitations ?? new string[0]).Select(l => "\n  " + PerfStats.Q(l)))).Append("\n ]\n}\n");
            return j.ToString();
        }

        /// The import report's "Perf runs" lines: the newest complete run per profile among (file name, JSON text)
        /// pairs, each with its tier, so a reader never takes an editor (A) number for a headset (B/C) one. A run whose
        /// "status" is not "complete" (incomplete, aborted, or a legacy file written before "status" existed, whose status
        /// is "unknown") is never chosen; when one is newer than the chosen run (or there is no complete run), a second line
        /// names it. Ties on "when" go to the later file name.
        public static List<string> RunLines(IEnumerable<KeyValuePair<string, string>> files)
        {
            var newest = new SortedDictionary<string, string[]>(StringComparer.Ordinal);    // profile -> when, tier, file
            var newestBad = new SortedDictionary<string, string[]>(StringComparer.Ordinal); // profile -> when, status, file
            var bad = new List<string>();
            Func<string[], string, string, bool> newer = (cur, when, file) =>
                cur == null || string.CompareOrdinal(when, cur[0]) > 0 || (when == cur[0] && string.CompareOrdinal(file, cur[2]) > 0);
            foreach (var f in files)
            {
                try
                {
                    var root = MiniJson.Parse(f.Value) as Dictionary<string, object>;
                    if (root == null || !(root.TryGetValue("format", out object fm) && fm as string == "castlemist-perf")) { bad.Add(f.Key + ": not a castlemist-perf file"); continue; }
                    string profile = root.TryGetValue("profile", out object pr) ? pr as string ?? "?" : "?";
                    string when = root.TryGetValue("when", out object w) ? w as string ?? "" : "";
                    string tier = root.TryGetValue("tier", out object t) ? t as string ?? "?" : "?";
                    // A tier C subtractive estimate (perf_compare.py --subtract) is a difference, not a capture: say so.
                    if (root.TryGetValue("kind", out object kd) && kd as string == "subtractive-estimate") tier += " subtractive estimate";
                    const string legacy = "unknown (no status: written before status existed)";
                    string status = root.TryGetValue("status", out object st) ? st as string ?? legacy : legacy;
                    if (status == PerfStatus.Complete)
                    {
                        newest.TryGetValue(profile, out string[] cur);
                        if (newer(cur, when, f.Key)) newest[profile] = new[] { when, tier, f.Key };
                    }
                    else
                    {
                        newestBad.TryGetValue(profile, out string[] cur);
                        if (newer(cur, when, f.Key)) newestBad[profile] = new[] { when, status, f.Key };
                    }
                }
                catch (FormatException e) { bad.Add(f.Key + ": unreadable (" + e.Message + ")"); }
            }
            var lines = new List<string>();
            foreach (string profile in newest.Keys.Union(newestBad.Keys).OrderBy(p => p, StringComparer.Ordinal))
            {
                newest.TryGetValue(profile, out string[] ok);
                newestBad.TryGetValue(profile, out string[] nb);
                if (ok != null) lines.Add("profile " + profile + ": tier " + ok[1] + ", " + ok[0] + ", " + ok[2]);
                if (nb != null && newer(ok, nb[0], nb[2]))
                    lines.Add("profile " + profile + ": " + (ok == null ? "no complete run; newest " : "newer run ") + nb[2] + " (" + nb[0] + ") is " + nb[1] + ", not used");
            }
            lines.AddRange(bad);
            return lines;
        }

        static void AppendGroup(StringBuilder j, string name, IEnumerable<PerfSeries> series, double thresholdMs, double? budgetMs)
        {
            j.Append(",\n   ").Append(PerfStats.Q(name)).Append(":{");
            bool first = true;
            foreach (PerfSeries s in series)
            {
                // A series with a reason is unavailable even if a few samples slipped in.
                PerfSummary sum = s.UnavailableReason == null ? PerfStats.Summarize(s.Values, thresholdMs, budgetMs) : null;
                j.Append(first ? "\n    " : ",\n    ").Append(PerfStats.Q(s.Key)).Append(':').Append(PerfStats.Json(sum, s.Time));
                first = false;
            }
            j.Append(first ? "}" : "\n   }");
        }
    }
}
