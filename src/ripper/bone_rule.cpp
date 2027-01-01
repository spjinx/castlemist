#include "castlemist/ripper/bone_rule.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>

#include "castlemist/native/gw2model_types.hpp"

namespace castlemist::ripper {
namespace {

constexpr double kLeastFactor = 0.1;
constexpr double kNothing = 1e-6;   // the client's own limit for "no change"

// "bone:ClavicleL" <-> "bone:ClavicleR"; empty when the name has no side.
std::string twin(const std::string& name) {
    if (name.empty()) return {};
    const char c = name.back();
    const char other = c == 'L' ? 'R' : c == 'R' ? 'L' : c == 'l' ? 'r' : c == 'r' ? 'l' : '\0';
    return other ? name.substr(0, name.size() - 1) + other : std::string();
}

bool is(const std::array<double, 3>& v, double neutral) {
    return std::all_of(v.begin(), v.end(), [&](double x) { return std::fabs(x - neutral) < kNothing; });
}

} // namespace

double bone_amount(double value, double min, double max) {
    return value < 0 ? value * std::fabs(min) : value * max;
}

std::vector<BoneChange> bone_changes(const std::vector<ModelJoint>& joints, const std::vector<BoneRecord>& records) {
    // The records of one bone name together, in the order the names come; the first one's flags hold.
    std::vector<std::pair<uint64_t, BoneChange>> named;
    std::vector<bool> both;
    std::unordered_map<uint64_t, size_t> at;
    for (const BoneRecord& r : records) {
        if (!(std::fabs(r.amount) >= kNothing)) continue;
        const auto [it, fresh] = at.emplace(r.bone, named.size());
        if (fresh) {
            named.push_back({r.bone, {}});
            named.back().second.kept = (r.flags & kBoneSizeKept) != 0;
            both.push_back((r.flags & kBoneBothSides) != 0);
        }
        BoneChange& c = named[it->second].second;
        for (size_t k = 0; k < 3; ++k) {
            c.turn[k] = std::clamp(c.turn[k] + r.amount * r.values[k], -180.0, 180.0);
            c.size[k] = std::max(kLeastFactor, c.size[k] * (1 + r.amount * r.values[3 + k]));
            c.place[k] = std::max(kLeastFactor, c.place[k] * (1 + r.amount * r.values[6 + k]));
        }
    }
    std::vector<BoneChange> out(joints.size());
    if (named.empty()) return out;
    std::unordered_map<uint64_t, size_t> by_token;   // the first of two joints with one name
    std::unordered_map<std::string, size_t> by_name;
    for (size_t j = 0; j < joints.size(); ++j) {
        by_token.emplace(castlemist::model::tokenizeBoneName(joints[j].name), j);
        by_name.emplace(joints[j].name, j);
    }
    for (size_t i = 0; i < named.size(); ++i) {
        BoneChange& c = named[i].second;
        c.any = !is(c.turn, 0) || !is(c.size, 1) || !is(c.place, 1);
        const auto j = by_token.find(named[i].first);
        if (!c.any || j == by_token.end()) continue;
        out[j->second] = c;
        if (!both[i]) continue;
        if (const auto other = by_name.find(twin(joints[j->second].name)); other != by_name.end()) out[other->second] = c;
    }
    return out;
}

std::vector<BoneRecord> preset_records(const composite::BoneScalePreset& preset) {
    std::vector<BoneRecord> out;
    for (const composite::BoneScaleGroup& g : preset.groups)
        for (const composite::BoneScaleSub& s : g.subs) out.push_back({s.bone, s.flag, bone_amount(g.weight, s.min, s.max), s.values});
    return out;
}

std::array<double, 9> turn_matrix(const std::array<double, 3>& degrees) {
    const double k = 3.14159265358979323846 / 180.0;
    const double ca = std::cos(degrees[0] * k), sa = std::sin(degrees[0] * k), cb = std::cos(degrees[1] * k),
                 sb = std::sin(degrees[1] * k), cc = std::cos(degrees[2] * k), sc = std::sin(degrees[2] * k);
    // Ry * Rx * Rz
    return {cb * cc + sb * sa * sc, -cb * sc + sb * sa * cc, sb * ca,
            ca * sc,                ca * cc,                 -sa,
            -sb * cc + cb * sa * sc, sb * sc + cb * sa * cc, cb * ca};
}

} // namespace castlemist::ripper
