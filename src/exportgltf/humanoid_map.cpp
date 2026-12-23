/// @file
/// @brief Skeleton -> Unity humanoid bone map and verdict (humanoid_map.h).

#include "castlemist/exportgltf/humanoid_map.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_map>

namespace castlemist::exportgltf {

namespace {

// The one table: GW2 bone (no prefix) -> Unity HumanBodyBones name.
const std::unordered_map<std::string, std::string>& table() {
    static const std::unordered_map<std::string, std::string> map = [] {
        std::unordered_map<std::string, std::string> m = {
            // VRChat: the shoulders and neck must be direct children of the Chest,
            // and GW2 hangs them on Spine03 -- so Spine03 is the Chest (the VRChat
            // export folds Spine02 into Spine; a plain export leaves it between).
            {"COG", "Hips"}, {"Spine01", "Spine"}, {"Spine03", "Chest"},
            {"Neck01", "Neck"}, {"Head", "Head"}, {"Jaw", "Jaw"},
        };
        for (const char* side : {"L", "R"}) {
            const std::string s = side, u = s == "L" ? "Left" : "Right";
            m["Clavicle" + s] = u + "Shoulder";
            m["Shoulder" + s] = u + "UpperArm";
            m["Elbow" + s] = u + "LowerArm";
            m["Wrist" + s] = u + "Hand";
            m["Hip" + s] = u + "UpperLeg";
            m["Knee" + s] = u + "LowerLeg";
            m["Ankle" + s] = u + "Foot";
            m["Ball" + s] = u + "Toes";
            m["Eye" + s] = u + "Eye";
            for (const auto& [gw2, unity] : std::vector<std::pair<std::string, std::string>>{
                     {"Thumb", "Thumb"}, {"Index", "Index"}, {"Middle", "Middle"}, {"Ring", "Ring"}, {"Pinky", "Little"}}) {
                m[gw2 + s + "01"] = u + unity + "Proximal";
                m[gw2 + s + "02"] = u + unity + "Intermediate";
                m[gw2 + s + "03"] = u + unity + "Distal";
            }
        }
        return m;
    }();
    return map;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const std::unordered_map<std::string, std::string>& table_lower() {
    static const std::unordered_map<std::string, std::string> map = [] {
        std::unordered_map<std::string, std::string> m;
        for (const auto& [k, v] : table()) m[lower(k)] = v;
        return m;
    }();
    return map;
}

std::string join(const std::vector<std::string>& v) {
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s += (i ? ", " : "") + v[i];
    return s;
}

// The pose limits, checked against the real archive (gw2dat_cli humanoid-census,
// 2026-12-22): people, asura and charr measure 0.96-1.00 upright,
// the springer mount (a kangaroo build that reuses the human names) 0.61, four-legged
// rigs with human names 0.42 and less.
constexpr float kMinUpright = 0.7071f;   // hips->head within 45 degrees of straight up
constexpr float kDoubtUpright = 0.8f;
// In that census (every third model: 61,954 with a rig, 11,296 rigs) 533 rigs with
// 14,760 models are humanoid; moa-like birds and hylek sit just above the limit
// (0.72-0.76) and come out doubtful.
// Hands at ankle height do not fail a rig (a long-armed dredge toy measures 0.19): they
// only mark it doubtful.
constexpr float kDoubtHandHeight = 0.2f;

} // namespace

std::string humanoid_bone_name(const std::string& bare) {
    const auto it = table().find(bare);
    return it == table().end() ? std::string() : it->second;
}

const std::vector<std::string>& humanoid_known_bones() {
    static const std::vector<std::string> known = [] {
        std::vector<std::string> k = {
            "Hips", "LeftUpperLeg", "RightUpperLeg", "LeftLowerLeg", "RightLowerLeg", "LeftFoot", "RightFoot",
            "Spine", "Chest", "Neck", "Head", "LeftShoulder", "RightShoulder", "LeftUpperArm", "RightUpperArm",
            "LeftLowerArm", "RightLowerArm", "LeftHand", "RightHand", "LeftToes", "RightToes", "LeftEye", "RightEye", "Jaw",
        };
        for (const char* side : {"Left", "Right"})
            for (const char* finger : {"Thumb", "Index", "Middle", "Ring", "Little"})
                for (const char* part : {"Proximal", "Intermediate", "Distal"}) k.push_back(std::string(side) + finger + part);
        k.push_back("UpperChest");
        return k;
    }();
    return known;
}

const std::vector<std::string>& humanoid_required_bones() {
    static const std::vector<std::string> required = {
        "Hips", "Spine", "Head",
        "LeftUpperLeg", "LeftLowerLeg", "LeftFoot", "RightUpperLeg", "RightLowerLeg", "RightFoot",
        "LeftUpperArm", "LeftLowerArm", "LeftHand", "RightUpperArm", "RightLowerArm", "RightHand",
    };
    return required;
}

HumanoidMap humanoid_map(const std::vector<ModelJoint>& joints) {
    HumanoidMap out;
    out.hasSkeleton = !joints.empty();
    if (joints.empty()) {
        out.reason = "Not a humanoid: the model has no skeleton.";
        return out;
    }
    const size_t n = joints.size();

    // 1. Names. An exact match wins over one that differs only in case; the first joint wins.
    std::unordered_map<std::string, int> found;  // human -> joint
    bool duplicate = false;
    for (int pass = 0; pass < 2; ++pass)
        for (size_t i = 0; i < n; ++i) {
            const std::string& name = joints[i].name;
            if (lower(name).find("actionpoint:") != std::string::npos) continue;
            const size_t colon = name.rfind(':');
            const std::string bare = colon == std::string::npos ? name : name.substr(colon + 1);
            std::string human;
            if (pass == 0) {
                human = humanoid_bone_name(bare);
            } else if (humanoid_bone_name(bare).empty()) {
                const auto it = table_lower().find(lower(bare));
                if (it != table_lower().end()) human = it->second;
            }
            if (human.empty()) continue;
            if (!found.emplace(human, static_cast<int>(i)).second && pass == 0) duplicate = true;
        }

    // Pedestrian NPC rigs have no Spine01: their first spine bone is Spine02.
    if (!found.count("Spine"))
        for (size_t i = 0; i < n && !found.count("Spine"); ++i) {
            const std::string& name = joints[i].name;
            const size_t colon = name.rfind(':');
            if (lower(name).find("actionpoint:") == std::string::npos &&
                lower(colon == std::string::npos ? name : name.substr(colon + 1)) == "spine02")
                found.emplace("Spine", static_cast<int>(i));
        }

    // True when `a` is below `b` in the tree.
    auto under = [&](int a, int b) {
        if (a < 0 || b < 0) return false;
        int p = joints[static_cast<size_t>(a)].parent;
        for (size_t guard = 0; p >= 0 && static_cast<size_t>(p) < n && guard <= n; ++guard) {
            if (p == b) return true;
            p = joints[static_cast<size_t>(p)].parent;
        }
        return false;
    };
    auto get = [&](const std::string& human) {
        const auto it = found.find(human);
        return it == found.end() ? -1 : it->second;
    };
    auto drop = [&](const std::string& human) {
        if (found.erase(human)) out.dropped.push_back(human);
    };

    // A bone at no real place (NaN, infinite) cannot be judged: an optional one is left out,
    // a required one fails the rig.
    for (const std::string& human : humanoid_known_bones()) {
        const int j = get(human);
        if (j < 0) continue;
        const float* p = joints[static_cast<size_t>(j)].pos;
        if (std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2])) continue;
        const std::vector<std::string>& req = humanoid_required_bones();
        if (std::find(req.begin(), req.end(), human) == req.end()) drop(human);
        else out.problems.push_back(human + " has no valid position");
    }

    for (const std::string& r : humanoid_required_bones())
        if (get(r) < 0) out.missing.push_back(r);

    // 2. The parent chain.
    if (out.missing.empty()) {
        auto need = [&](const std::string& child, const std::string& parent) {
            if (!under(get(child), get(parent))) out.problems.push_back(child + " is not under " + parent);
        };
        need("Spine", "Hips");
        need("Head", "Spine");
        for (const std::string side : {"Left", "Right"}) {
            need(side + "UpperArm", "Spine");
            need(side + "LowerArm", side + "UpperArm");
            need(side + "Hand", side + "LowerArm");
            need(side + "UpperLeg", "Hips");
            if (under(get(side + "UpperLeg"), get("Spine"))) out.problems.push_back(side + "UpperLeg is under Spine");
            need(side + "LowerLeg", side + "UpperLeg");
            need(side + "Foot", side + "LowerLeg");
        }
    }
    // Optional bones in the wrong place are left out.
    {
        const int spine = get("Spine");
        if (get("Chest") >= 0 && !under(get("Chest"), spine)) drop("Chest");
        const int torso = get("Chest") >= 0 ? get("Chest") : spine;
        if (get("Neck") >= 0 && !(under(get("Neck"), torso) && under(get("Head"), get("Neck")))) drop("Neck");
        // The arms hang from the chest: a chest beside them is no chest.
        if (get("Chest") >= 0 && !(under(get("LeftUpperArm"), get("Chest")) && under(get("RightUpperArm"), get("Chest")) &&
                                   under(get("Head"), get("Chest")))) {
            drop("Chest");
            if (get("Neck") >= 0 && !under(get("Neck"), spine)) drop("Neck");
        }
        for (const std::string side : {"Left", "Right"}) {
            const std::string sh = side + "Shoulder";
            if (get(sh) >= 0 && !(under(get(sh), spine) && under(get(side + "UpperArm"), get(sh)))) drop(sh);
            if (get(side + "Toes") >= 0 && !under(get(side + "Toes"), get(side + "Foot"))) drop(side + "Toes");
            if (get(side + "Eye") >= 0 && !under(get(side + "Eye"), get("Head"))) drop(side + "Eye");
            for (const char* finger : {"Thumb", "Index", "Middle", "Ring", "Little"}) {
                const std::string f = side + finger;
                // Unity wants each finger bone's parent bone mapped too.
                if (get(f + "Proximal") >= 0 && !under(get(f + "Proximal"), get(side + "Hand"))) drop(f + "Proximal");
                if (get(f + "Intermediate") >= 0 && !under(get(f + "Intermediate"), get(f + "Proximal"))) drop(f + "Intermediate");
                if (get(f + "Distal") >= 0 && !under(get(f + "Distal"), get(f + "Intermediate"))) drop(f + "Distal");
            }
        }
        if (get("Jaw") >= 0 && !under(get("Jaw"), get("Head"))) drop("Jaw");
    }

    // 3. The bind pose. GW2 model space: up is -Z, left is +X.
    bool closeCall = false;
    if (out.missing.empty() && out.problems.empty()) {
        auto up = [&](const std::string& human) { return -joints[static_cast<size_t>(get(human))].pos[2]; };
        auto at = [&](const std::string& human) { return joints[static_cast<size_t>(get(human))].pos; };
        const float feet = std::min(up("LeftFoot"), up("RightFoot"));
        const float height = up("Head") - feet;
        if (!(height > 1e-4f)) {
            out.problems.push_back("the head is not above the feet");
        } else {
            const float* h = at("Hips");
            const float* hd = at("Head");
            const float v[3] = {hd[0] - h[0], hd[1] - h[1], hd[2] - h[2]};
            const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            out.upright = len > 0 ? -v[2] / len : 0;
            out.handHeight = (std::min(up("LeftHand"), up("RightHand")) - feet) / height;
            out.hipHeight = (up("Hips") - feet) / height;
            if (out.upright < kMinUpright) out.problems.push_back("the body is not upright");
            if (!(up("LeftFoot") < up("Hips") && up("RightFoot") < up("Hips")))
                out.problems.push_back("the feet are not below the hips");
            // Left and right: arms and legs must be split the same way across X.
            const float arms = at("LeftHand")[0] - at("RightHand")[0];
            const float legs = at("LeftFoot")[0] - at("RightFoot")[0];
            const float eps = 1e-3f * height;
            if (std::fabs(arms) < eps || std::fabs(legs) < eps || (arms > 0) != (legs > 0))
                out.problems.push_back("left and right limbs are not on two sides");
            closeCall = out.upright < kDoubtUpright || out.handHeight < kDoubtHandHeight;
        }
    }

    for (const std::string& human : humanoid_known_bones()) {
        const int j = get(human);
        if (j >= 0) out.bones.push_back({human, j, joints[static_cast<size_t>(j)].name});
    }
    out.humanoid = out.missing.empty() && out.problems.empty();
    if (out.humanoid) {
        out.doubtful = closeCall || duplicate;
    } else if (!out.missing.empty()) {
        // "Doubtful" needs most of a human: a rig with a head and a spine alone is plainly none.
        out.doubtful = out.missing.size() <= 3;
        const size_t all = humanoid_required_bones().size();
        if (out.missing.size() == all)
            out.reason = "Not a humanoid: it has none of the human bones.";
        else if (out.missing.size() > 4)
            out.reason = "Not a humanoid: it has only " + std::to_string(all - out.missing.size()) + " of the " +
                         std::to_string(all) + " bones a human rig needs.";
        else
            out.reason = "Not a humanoid: it has no " + join(out.missing) + " bone" + (out.missing.size() > 1 ? "s." : ".");
    } else {
        out.doubtful = true;
        out.reason = "Not a humanoid: " + out.problems.front() + ".";
    }
    return out;
}

} // namespace castlemist::exportgltf
