/// @file
/// @brief castlemist/extract/pose_edit.h: the joints of a rig read by their names, which way each
///        one bends and how far, and the hand shapes.

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

#include "castlemist/extract/aim_pose.h"
#include "castlemist/extract/pose_edit.h"
#include "pose_math.h"

namespace castlemist::extract {
namespace {

using namespace pose_math;

struct Name {
    std::string base;   // lower case, without side and number
    PoseSide side = PoseSide::Middle;
    int number = 0;
};
bool starts(const std::string& s, std::string_view with) { return s.compare(0, with.size(), with) == 0; }
bool has(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }
bool digit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }
std::string low(std::string t) {
    for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return t;
}

/// "WingAR06": "winga", right, 6.
Name read_name(std::string s) {
    Name n;
    size_t end = s.size();
    while (end > 0 && digit(s[end - 1])) --end;
    if (end < s.size() && s.size() - end <= 4) n.number = std::atoi(s.c_str() + end);
    s.resize(end);
    if (s.size() > 1 && s.back() == '_') s.pop_back();
    const auto side = [](char c) { return c == 'L' || c == 'l' ? PoseSide::Left : PoseSide::Right; };
    const size_t len = s.size();
    const std::string l = low(s);
    if (len > 2 && s[len - 2] == '_' && (l.back() == 'l' || l.back() == 'r')) {
        n.side = side(s.back());
        s.resize(len - 2);
    } else if (len > 1 && (s.back() == 'L' || s.back() == 'R') &&
               (std::islower(static_cast<unsigned char>(s[len - 2])) || digit(s[len - 2]) || starts(l, "wing"))) {
        n.side = side(s.back());
        s.pop_back();
    } else if (starts(l, "left")) {
        n.side = PoseSide::Left;
        s.erase(0, 4);
    } else if (starts(l, "right")) {
        n.side = PoseSide::Right;
        s.erase(0, 5);
    }
    n.base = low(s);
    n.base.erase(std::remove(n.base.begin(), n.base.end(), '_'), n.base.end());
    return n;
}

/// How the same thing on the other side may be called.
std::vector<std::string> other_names(const std::string& s) {
    std::vector<std::string> out;
    size_t end = s.size();
    while (end > 0 && digit(s[end - 1])) --end;
    const auto flip = [&](size_t i) {
        static constexpr std::string_view from = "LRlr", to = "RLrl";
        if (i >= s.size()) return;
        if (const size_t k = from.find(s[i]); k != std::string_view::npos) {
            out.push_back(s);
            out.back()[i] = to[k];
        }
    };
    if (end > 1) flip(end - 1);
    if (end > 2 && s[end - 1] == '_') flip(end - 2);
    if (starts(s, "Left")) out.push_back("Right" + s.substr(4));
    if (starts(s, "Right")) out.push_back("Left" + s.substr(5));
    if (s.size() > 1 && std::isupper(static_cast<unsigned char>(s[1]))) flip(0);
    return out;
}

const char* const kFingers[5] = {"thumb", "index", "middle", "ring", "pinky"};

int finger_of(const std::string& base) {
    for (int i = 0; i < 5; ++i)
        if (starts(base, kFingers[i])) {
            const std::string rest = base.substr(std::strlen(kFingers[i]));
            return rest.empty() || rest == "front" || rest == "finger" ? i : -1;
        }
    return -1;
}

PoseRole role_of(const Name& n) {
    const std::string& b = n.base;
    for (const char* no : {"twist", "help", "cloth", "cape", "hair", "breast", "feather", "crystal", "holster", "pad", "fx"})
        if (has(b, no)) return PoseRole::Other;
    if (b == "cog") return PoseRole::Body;
    if (b == "pelvis" || b == "hips") return PoseRole::Hips;
    if (b == "spine") return PoseRole::Spine;
    if (b == "neck") return PoseRole::Neck;
    if (b == "head") return PoseRole::Head;
    if (b == "jaw") return PoseRole::Jaw;
    if (b == "tongue") return PoseRole::Tongue;
    if (b == "tail" || b == "caudalfin") return PoseRole::Tail;
    if (n.side == PoseSide::Middle) return PoseRole::Other;
    if (b == "clavicle" || b == "scapula" || b == "backclav") return PoseRole::Collar;
    if (b == "shoulder") return PoseRole::Shoulder;
    if (b == "elbow") return PoseRole::Elbow;
    if (b == "wrist") return PoseRole::Wrist;
    if (b == "hip") return PoseRole::Hip;
    if (b == "knee") return PoseRole::Knee;
    if (b == "ankle") return PoseRole::Ankle;
    if (b == "ball") return PoseRole::Toes;
    if (const int f = finger_of(b); f >= 0) return f == 0 ? PoseRole::Thumb : PoseRole::Finger;
    if (b == "ear" || b == "upperear" || b == "lowerear") return PoseRole::Ear;
    if (starts(b, "claw") || starts(b, "paw") || starts(b, "talon") || starts(b, "wingclaw") || b == "toe" || b == "midtoe" ||
        b == "innertoe" || b == "outertoe" || b == "intoe" || b == "outtoe")
        return PoseRole::Claw;
    if (starts(b, "wing")) return PoseRole::Wing;
    if (b == "foot" || b == "hand" || b == "legback" || b == "legfront" || b == "legmid" || b == "leg" || b == "arm" ||
        b == "pectoralfin" || b == "pelvicfin" || b == "fin")
        return PoseRole::Leg;
    return PoseRole::Other;
}

PosePart part_of(PoseRole r) {
    switch (r) {
    case PoseRole::Thumb:
    case PoseRole::Finger: return PosePart::Hands;
    case PoseRole::Jaw:
    case PoseRole::Ear:
    case PoseRole::Claw:
    case PoseRole::Tongue:
    case PoseRole::Other: return PosePart::More;
    default: return PosePart::Body;
    }
}

std::string label_of(const PoseJoint& j, const Name& n, bool alone) {
    static const std::unordered_map<std::string, const char*> words = {
        {"cog", "Whole body"}, {"pelvis", "Hips"}, {"hips", "Hips"}, {"spine", "Back"}, {"clavicle", "Collarbone"},
        {"scapula", "Shoulder blade"}, {"backclav", "Hip bone"}, {"wrist", "Hand"}, {"ankle", "Foot"}, {"ball", "Toes"},
        {"hip", "Upper leg"}, {"shoulder", "Upper arm"}, {"thumb", "Thumb"}, {"index", "Index finger"},
        {"middle", "Middle finger"}, {"ring", "Ring finger"}, {"pinky", "Little finger"}, {"caudalfin", "Tail fin"},
        {"pectoralfin", "Side fin"}, {"pelvicfin", "Belly fin"}, {"legback", "Back leg"}, {"legfront", "Front leg"},
        {"foot", "Paw"}, {"hand", "Paw"},
    };
    const auto it = words.find(j.finger >= 0 ? std::string(kFingers[j.finger]) : n.base);
    std::string word = it != words.end() ? it->second : n.base.empty() ? j.name : n.base;
    std::string out = j.side == PoseSide::Left ? "Left " : j.side == PoseSide::Right ? "Right " : "";
    word[0] = static_cast<char>(out.empty() ? std::toupper(static_cast<unsigned char>(word[0]))
                                            : std::tolower(static_cast<unsigned char>(word[0])));
    out += word;
    if (n.number > 0 && !alone) out += " " + std::to_string(n.number);
    return out;
}

/// In a rig that does not say what a joint hangs on: the roles it ought to, best first.
std::vector<PoseRole> above(PoseRole r) {
    using R = PoseRole;
    switch (r) {
    case R::Hips: return {R::Body};
    case R::Spine: return {R::Hips, R::Body};
    case R::Neck: return {R::Spine};
    case R::Head: return {R::Neck, R::Spine};
    case R::Jaw:
    case R::Ear: return {R::Head};
    case R::Tongue: return {R::Jaw, R::Head};
    case R::Collar: return {R::Spine};
    case R::Shoulder: return {R::Collar, R::Spine};
    case R::Elbow: return {R::Shoulder};
    case R::Wrist: return {R::Elbow};
    case R::Thumb:
    case R::Finger: return {R::Wrist};
    case R::Hip:
    case R::Tail:
    case R::Leg: return {R::Hips, R::Spine};
    case R::Knee: return {R::Hip};
    case R::Ankle: return {R::Knee};
    case R::Toes: return {R::Ankle};
    case R::Wing: return {R::Spine};
    default: return {};
    }
}

struct Range { float bend[2], side[2], turn[2]; };
/// From what the clips of the human, the charr and the asura reach (1 to 99 of 100), widened to
/// round numbers, and further where a player would miss it: an arm goes up above the head.
Range range_of(PoseRole r, int number) {
    using R = PoseRole;
    switch (r) {
    case R::Spine: return {{-30, 50}, {-30, 30}, {-35, 35}};
    case R::Neck: return {{-45, 40}, {-35, 35}, {-45, 45}};
    case R::Head: return {{-55, 50}, {-35, 35}, {-65, 65}};
    case R::Jaw: return {{-40, 40}, {-15, 15}, {-10, 10}};
    case R::Collar: return {{-35, 55}, {-45, 45}, {-60, 60}};
    case R::Shoulder: return {{-60, 150}, {-45, 130}, {-100, 100}};
    case R::Elbow: return {{-5, 145}, {-65, 75}, {-45, 80}};
    case R::Wrist: return {{-70, 75}, {-55, 55}, {-90, 130}};
    case R::Thumb: return {{-50, 50}, {-40, 55}, {-30, 55}};
    case R::Finger:
        if (number <= 1) return {{-35, 105}, {-35, 30}, {-25, 25}};
        return {{-20, 135}, {-10, 10}, {-10, 10}};
    case R::Hip: return {{-45, 120}, {-45, 70}, {-50, 65}};
    case R::Knee: return {{-20, 140}, {-5, 5}, {-15, 20}};
    case R::Ankle: return {{-70, 65}, {-30, 30}, {-35, 45}};
    case R::Toes: return {{-60, 55}, {-20, 20}, {-15, 25}};
    case R::Tail: return {{-60, 60}, {-60, 60}, {-45, 45}};
    case R::Wing: return {{-90, 90}, {-90, 90}, {-60, 60}};
    case R::Ear: return {{-60, 60}, {-60, 60}, {-45, 45}};
    case R::Tongue: return {{-50, 50}, {-40, 40}, {-30, 30}};
    case R::Leg:
    case R::Claw: return {{-90, 90}, {-45, 45}, {-45, 45}};
    default: return {{-180, 180}, {-180, 180}, {-180, 180}};
    }
}

/// All that pose_rig() works on.
struct Reader {
    PoseRig rig;
    std::vector<Name> names;
    std::vector<char> bone;
    size_t known = 0;   // joints whose name says what they are

    PoseJoint& J(int i) { return rig.joints[static_cast<size_t>(i)]; }
    const Name& N(int i) const { return names[static_cast<size_t>(i)]; }
    int count() const { return static_cast<int>(rig.joints.size()); }
    V3 place(int i) { return at(J(i).rest); }

    void read(const std::vector<ModelJoint>& joints, const std::vector<RigNodeKind>& kinds);
    void guess_parents();
    void sort();
    void measure();
    void pick_handles();
    void find_next();
    void find_axes();
    void finish();
};

void Reader::read(const std::vector<ModelJoint>& joints, const std::vector<RigNodeKind>& kinds) {
    const int n = static_cast<int>(joints.size());
    rig.joints.resize(joints.size());
    names.resize(joints.size());
    bone.resize(joints.size());
    std::unordered_map<std::string, int> by_name;
    for (int i = 0; i < n; ++i) {
        const ModelJoint& from = joints[static_cast<size_t>(i)];
        PoseJoint& j = J(i);
        const size_t colon = from.name.find_last_of(':');
        j.name = colon == std::string::npos ? from.name : from.name.substr(colon + 1);
        j.rest = bind_pose(from.invWorld);
        j.parent = from.parent >= 0 && from.parent < n && from.parent != i ? from.parent : -1;
        const Name name = names[static_cast<size_t>(i)] = read_name(j.name);
        bone[static_cast<size_t>(i)] = static_cast<size_t>(i) >= kinds.size() || kinds[static_cast<size_t>(i)] == RigNodeKind::Bone;
        j.role = bone[static_cast<size_t>(i)] ? role_of(name) : PoseRole::Other;
        j.side = name.side;
        j.number = name.number;
        if (j.role == PoseRole::Thumb || j.role == PoseRole::Finger) j.finger = finger_of(name.base);
        if (j.role != PoseRole::Other) ++known;
        by_name.emplace(j.name, i);
    }
    for (int i = 0; i < n; ++i)
        for (const std::string& other : other_names(J(i).name))
            if (const auto it = by_name.find(other); it != by_name.end() && it->second != i) {
                J(i).partner = it->second;
                break;
            }
}

// A rig whose bones all hang on one node says nothing about what hangs on what (the dragon of
// file 2586566). Then the names and the places do.
void Reader::guess_parents() {
    size_t most = 0;
    std::unordered_map<int, size_t> under;
    for (const PoseJoint& j : rig.joints)
        if (j.role != PoseRole::Other) most = std::max(most, ++under[j.parent]);
    rig.flat = known >= 8 && most * 5 > known * 4;
    if (!rig.flat) return;

    const auto nearest = [&](int i, auto&& wanted) {
        int best = -1;
        float d = 0;
        for (int k = 0; k < count(); ++k) {
            if (k == i || !wanted(k)) continue;
            if (const float l = length(place(k) - place(i)); best < 0 || l < d) best = k, d = l;
        }
        return best;
    };
    const auto beside = [&](int i, int k) { return J(k).side == J(i).side || J(k).side == PoseSide::Middle; };
    std::vector<int> guess(rig.joints.size(), -1);
    for (int i = 0; i < count(); ++i) {
        const PoseRole role = J(i).role;
        int p = -1;
        if (N(i).number > 1)
            p = nearest(i, [&](int k) { return N(k).base == N(i).base && N(k).side == N(i).side && N(k).number == N(i).number - 1; });
        for (const PoseRole r : above(role))
            if (p < 0) p = nearest(i, [&](int k) { return J(k).role == r && beside(i, k); });
        const bool top = role == PoseRole::Body || role == PoseRole::Hips || role == PoseRole::Spine;
        if (p < 0 && !top) p = nearest(i, [&](int k) { return J(k).role != PoseRole::Other && J(k).role != role && beside(i, k); });
        guess[static_cast<size_t>(i)] = p;
    }
    for (int i = 0; i < count(); ++i)
        if (guess[static_cast<size_t>(i)] >= 0) J(i).parent = guess[static_cast<size_t>(i)];
}

// Parents before children, whatever the file or a guess says; a ring is cut open.
void Reader::sort() {
    std::vector<char> done(rig.joints.size(), 0);
    for (int i = 0; i < count(); ++i) {
        std::vector<int> way;
        for (int k = i; k >= 0 && !done[static_cast<size_t>(k)]; k = J(k).parent) {
            if (std::find(way.begin(), way.end(), k) != way.end()) {
                J(way.back()).parent = -1;
                break;
            }
            way.push_back(k);
        }
        for (auto it = way.rbegin(); it != way.rend(); ++it) {
            done[static_cast<size_t>(*it)] = 1;
            rig.order.push_back(*it);
        }
    }
}

void Reader::measure() {
    float lo = 0, hi = 0;
    bool any = false;
    for (int i = 0; i < count(); ++i) {
        PoseJoint& j = J(i);
        j.offset = place(i) - (j.parent >= 0 ? place(j.parent) : V3{});
        if (!bone[static_cast<size_t>(i)]) continue;
        const float z = j.rest.pos[2];
        lo = any ? std::min(lo, z) : z;
        hi = any ? std::max(hi, z) : z;
        any = true;
    }
    rig.height = std::max(hi - lo, 1e-3f);
}

void Reader::pick_handles() {
    for (PoseJoint& j : rig.joints) {
        j.handle = j.role != PoseRole::Other;
        j.part = part_of(j.role);
    }
    if (known >= 3) return;
    // No name we know: every bone something hangs on, or with a length of its own.
    std::vector<char> carries(rig.joints.size(), 0);
    for (const PoseJoint& j : rig.joints)
        if (j.parent >= 0) carries[static_cast<size_t>(j.parent)] = 1;
    int picked = 0;
    for (int i = 0; i < count() && picked < 80; ++i) {
        PoseJoint& j = J(i);
        const std::string& b = N(i).base;
        if (j.handle || !bone[static_cast<size_t>(i)] || b == "root" || b == "arenaexport") continue;
        if (!carries[static_cast<size_t>(i)] && length(j.offset) < rig.height * 0.02f) continue;
        j.handle = true;
        j.part = PosePart::Body;
        ++picked;
    }
}

// Where each bone goes: of the nearest handles below it, the one that carries it on.
void Reader::find_next() {
    std::vector<std::vector<int>> below(rig.joints.size());
    std::vector<int> weight(rig.joints.size(), 1);
    for (auto it = rig.order.rbegin(); it != rig.order.rend(); ++it) {
        const int i = *it;
        int up = J(i).parent;
        if (up >= 0) weight[static_cast<size_t>(up)] += weight[static_cast<size_t>(i)];
        if (!J(i).handle) continue;
        for (int steps = 0; up >= 0 && !J(up).handle && steps < 4; ++steps) up = J(up).parent;
        if (up >= 0 && J(up).handle) below[static_cast<size_t>(up)].push_back(i);
    }
    using R = PoseRole;
    static constexpr struct { R from, to; int worth; } kOn[] = {
        {R::Body, R::Spine, 900},   {R::Spine, R::Neck, 900},     {R::Neck, R::Head, 900},   {R::Shoulder, R::Elbow, 900},
        {R::Elbow, R::Wrist, 900},  {R::Hip, R::Knee, 900},       {R::Knee, R::Ankle, 900},  {R::Ankle, R::Toes, 900},
        {R::Collar, R::Shoulder, 800}, {R::Collar, R::Collar, 800}, {R::Collar, R::Hip, 800}, {R::Spine, R::Head, 800},
        {R::Ankle, R::Leg, 800},    {R::Leg, R::Toes, 800},
    };
    for (int i = 0; i < count(); ++i) {
        PoseJoint& j = J(i);
        if (!j.handle) continue;
        const auto worth = [&](int k) {
            const PoseJoint& c = J(k);
            if (N(i).base == N(k).base && j.side == c.side && c.number == j.number + 1) return 1000;
            for (const auto& on : kOn)
                if (on.from == j.role && on.to == c.role) return on.worth;
            if (j.role == R::Wrist && c.finger > 0) return 800 - std::abs(c.finger - 2);
            // What a trunk joint carries besides is no going on.
            if (j.role == R::Hips || j.role == R::Body || j.role == R::Head || j.role == R::Spine || j.role == R::Wrist) return -1;
            return std::min(weight[static_cast<size_t>(k)], 700);
        };
        int top = -1;
        for (const int k : below[static_cast<size_t>(i)])
            if (const int w = worth(k); w > top) top = w, j.next = k;
    }
}

void Reader::find_axes() {
    using R = PoseRole;
    const auto knuckle = [&](PoseSide side, int finger) {
        for (int k = 0; k < count(); ++k)
            if (J(k).side == side && J(k).finger == finger && J(k).number <= 1) return k;
        return -1;
    };
    for (int i = 0; i < count(); ++i) {
        PoseJoint& j = J(i);
        const bool right = j.side == PoseSide::Right;
        // Everything is worked out on the left; the right side is its picture in a mirror.
        const auto left = [&](int k) { return right ? mirrored(place(k)) : place(k); };
        const V3 here = left(i);
        int up = j.parent;
        while (up >= 0 && j.handle && !J(up).handle) up = J(up).parent;

        V3 T{0, 0, -1};
        if (j.next >= 0) T = unit(left(j.next) - here, T);
        else if (j.role == R::Toes) T = {0, -1, 0};
        else if (up >= 0 && j.role != R::Head && j.role != R::Body && j.role != R::Hips) T = unit(here - left(up), T);

        const bool back = j.role == R::Spine || j.role == R::Neck || j.role == R::Head || j.role == R::Knee || j.role == R::Body ||
                          j.role == R::Hips;
        V3 B{back ? -1.0f : 1.0f, 0, 0};
        if (j.role == R::Collar || j.role == R::Wing || j.role == R::Tail || (j.finger < 0 && std::fabs(T.x) > 0.8f))
            if (const V3 lift = cross(T, V3{0, 0, -1}); length(lift) > 0.2f) B = lift;
        float bent = 0;   // an elbow or a knee at rest
        if ((j.role == R::Elbow || j.role == R::Knee) && up >= 0 && j.next >= 0) {
            const V3 upper = unit(here - left(up)), hinge = cross(upper, T);
            bent = std::atan2(length(hinge), dot(upper, T)) / kDegree;
            if (bent > 15 && dot(hinge, B) < 0) B = -B;   // this one is made to go the other way
        }
        if (j.finger >= 0 || j.role == R::Wrist) {
            const int thumb = knuckle(j.side, 0), first = knuckle(j.side, 1);
            int last = -1;
            for (int f = 4; f >= 2 && last < 0; --f) last = knuckle(j.side, f);
            if (j.finger == 0 && last >= 0 && thumb >= 0) B = cross(T, left(last) - left(thumb));
            else if (j.finger != 0 && first >= 0 && last >= 0) B = left(first) - left(last);
        }
        B = B - T * dot(B, T);
        if (length(B) < 1e-4f) B = cross(T, std::fabs(T.x) < 0.8f ? V3{1, 0, 0} : V3{0, 1, 0});
        B = unit(B);
        const V3 a[3] = {B, cross(T, B), T};
        for (int k = 0; k < 3; ++k) j.axes[k] = right ? V3{a[k].x, -a[k].y, -a[k].z} : a[k];

        Range r = range_of(j.role, j.number);
        if (j.role == R::Elbow || j.role == R::Knee) {   // from straight to folded
            r.bend[0] = -bent - 3;
            r.bend[1] = 150 - bent;
        }
        const float* const of[3] = {r.bend, r.side, r.turn};
        for (int k = 0; k < 3; ++k) j.low[k] = of[k][0], j.high[k] = of[k][1];
    }
}

void Reader::finish() {
    for (int i = 0; i < count(); ++i) {
        PoseJoint& j = J(i);
        const std::string& b = N(i).base;
        if (starts(b, "twistwrist") || starts(b, "wristtwist"))
            for (int k = 0; k < count(); ++k)
                if (J(k).role == PoseRole::Wrist && J(k).side == j.side) j.twist_of = k;
        if (!j.handle) continue;
        bool alone = true;
        for (int k = 0; k < count() && alone; ++k) alone = k == i || !J(k).handle || N(k).base != b || J(k).side != j.side;
        j.label = label_of(j, N(i), alone);
    }
}

} // namespace

PoseName pose_name(const std::string& bone) {
    const Name n = read_name(bone);
    const PoseRole role = role_of(n);
    return {role, n.side, n.number, role == PoseRole::Thumb || role == PoseRole::Finger ? finger_of(n.base) : -1};
}

int PoseRig::find(std::string_view name) const {
    for (size_t i = 0; i < joints.size(); ++i)
        if (joints[i].name == name) return static_cast<int>(i);
    return -1;
}

int PoseRig::first(PoseRole role, PoseSide side) const {
    for (const int i : order)
        if (joints[static_cast<size_t>(i)].role == role && joints[static_cast<size_t>(i)].side == side) return i;
    return -1;
}

bool PoseRig::usable() const {
    return std::any_of(joints.begin(), joints.end(), [](const PoseJoint& j) { return j.handle; });
}

PoseRig pose_rig(const std::vector<ModelJoint>& joints, const std::vector<RigNodeKind>& kinds) {
    Reader r;
    r.read(joints, kinds);
    r.guess_parents();
    r.sort();
    r.measure();
    r.pick_handles();
    r.find_next();
    r.find_axes();
    r.finish();
    return std::move(r.rig);
}

RigPose rest_pose(const PoseRig& rig) {
    RigPose out;
    out.reserve(rig.joints.size());
    for (const PoseJoint& j : rig.joints) out.push_back(j.rest);
    return out;
}

// ---- hands ------------------------------------------------------------------------------

HandTurns usual_hand(HandShape shape) {
    // Thumb, index, middle, ring, little finger; three joints each: bend, side, turn. From the
    // human's own clips: ugmidle (left hand), StatueCheer, eNoWay, StatueSalute, hgmalert.
    static constexpr float kShapes[kHandShapes][5][3][3] = {
        {{{17, 2, -1}, {-23, 6, 2}, {-19, 4, 4}}, {{10, 0, -4}, {34, 1, 0}, {-15, 0, 0}}, {{11, 1, 0}, {43, 1, 0}, {-3, 0, 0}},
         {{12, 9, 4}, {52, 1, 0}, {-7, 0, 0}}, {{9, 3, 5}, {29, 1, 0}, {-4, 0, 0}}},
        {{{-17, 24, 0}, {44, 21, -3}, {19, 7, 0}}, {{99, 4, -6}, {118, 1, -1}, {99, 3, 2}}, {{89, 7, 4}, {117, 2, 0}, {96, 3, 1}},
         {{91, 15, 14}, {114, 12, 7}, {101, 3, 1}}, {{98, 23, 17}, {120, 32, 21}, {96, 2, 0}}},
        {{{4, 13, -1}, {0, 0, 0}, {0, 0, 0}}, {{0, 4, 5}, {4, 0, 0}, {2, -1, -7}}, {{40, 1, 2}, {109, 3, 0}, {57, 1, 1}},
         {{67, 7, 12}, {105, 2, 0}, {62, 1, 0}}, {{77, 18, 15}, {84, 2, 0}, {34, 1, 0}}},
        {{{11, -24, 13}, {9, 20, 1}, {12, -8, -8}}, {{0, -3, 0}, {0, 0, 0}, {0, 0, 0}}, {{-3, 5, 2}, {0, 0, 0}, {0, 0, 0}},
         {{-3, 7, 2}, {0, 0, 0}, {0, 0, 0}}, {{-4, 12, 0}, {0, 0, 0}, {0, 0, 0}}},
        {{{6, 26, 4}, {0, 0, 0}, {0, 0, 0}}, {{70, -16, -16}, {108, 2, 0}, {102, 4, 2}}, {{65, -9, -10}, {101, 2, 0}, {77, 2, 1}},
         {{65, -7, -1}, {112, 2, 0}, {58, 1, 0}}, {{57, -2, 5}, {112, 2, 0}, {32, 1, 0}}},
    };
    const auto& s = kShapes[std::min<size_t>(static_cast<size_t>(shape), kHandShapes - 1)];
    HandTurns out;
    for (size_t f = 0; f < 5; ++f)
        for (size_t k = 0; k < 3; ++k) out.of[f][k] = {s[f][k][0], s[f][k][1], s[f][k][2]};
    return out;
}

bool hand_from_clips(const PoseRig& rig, const std::vector<ModelJoint>& joints, const std::vector<castlemist::granny::Anim>& clips,
                     HandShape shape, HandTurns& out) {
    struct Show {
        const char* clip;
        float moment;
        PoseSide side;
    };
    static constexpr Show shows[kHandShapes] = {
        {"ugmidle", 0.58f, PoseSide::Left},       {"statuecheer", 0.5f, PoseSide::Right}, {"enoway", 0.42f, PoseSide::Right},
        {"statuesalute", 0.5f, PoseSide::Right}, {"hgmalert", 0.25f, PoseSide::Right},
    };
    const Show& show = shows[std::min<size_t>(static_cast<size_t>(shape), kHandShapes - 1)];
    const auto clip = std::find_if(clips.begin(), clips.end(), [&](const castlemist::granny::Anim& c) {
        std::string name = low(c.name);
        if (const size_t bar = name.find_last_of(":|"); bar != std::string::npos) name.erase(0, bar + 1);
        while (!name.empty() && (name.back() == ' ' || name.back() == '\0')) name.pop_back();
        return c.valid && name == show.clip;
    });
    if (clip == clips.end() || joints.size() != rig.joints.size()) return false;
    const bool drives = std::any_of(clip->tracks.begin(), clip->tracks.end(), [&](const castlemist::granny::Track& t) {
        return std::any_of(rig.joints.begin(), rig.joints.end(), [&](const PoseJoint& j) {
            return j.finger > 0 && j.side == show.side && t.name.ends_with(j.name);
        });
    });
    if (!drives) return false;
    std::vector<castlemist::granny::PoseBone> bones;
    for (const ModelJoint& j : joints) bones.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
    RigPose pose;
    castlemist::granny::composePose(bones, &*clip, clip->duration * show.moment, pose);
    out = PoseEditor(std::make_shared<PoseRig>(rig), pose).hand(show.side);
    return true;
}

} // namespace castlemist::extract
