/// @file
/// @brief The reader of mount_package.h.

#include "mount_package.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace castlemist::ripper {

namespace w = castlemist::world;

namespace {

/// Where the settings (type 305) hold a parameter: its lowest, highest and own value.
struct Field {
    int param;
    uint32_t low, top, value;
};
constexpr uint32_t kNone = 0;   // the lowest is 0
constexpr Field kFields[] = {
    {0x02, kNone, 0x28, 0x28}, {0x22, 0x2c, 0x30, 0x30}, {0x05, 0x34, 0x3c, 0x38}, {0x26, 0x40, 0x44, 0x44},
    {0x07, 0x48, 0x50, 0x4c},  {0x27, 0x54, 0x58, 0x58}, {0x0a, 0x5c, 0x64, 0x60}, {0x28, 0x68, 0x6c, 0x6c},
    {0x29, 0x70, 0x74, 0x74},  {0x17, 0x78, 0x80, 0x7c}, {0x14, 0x84, 0x8c, 0x88}, {0x18, 0x90, 0x98, 0x94},
    {0x0b, 0x9c, 0xa0, 0x9c},  {0x0c, 0xa4, 0xa8, 0xa4}, {0x0d, 0xac, 0xb0, 0xac}, {0x0e, 0xb4, 0xb8, 0xb4},
    {0x0f, 0xbc, 0xc0, 0xbc},  {0x21, 0xc8, 0xcc, 0xc4}, {0x36, 0xd4, 0xd8, 0xdc}, {0x1b, 0xf4, 0xfc, 0xf8},
    {0x1c, 0x100, 0x108, 0x104}, {0x47, 0x10c, 0x114, 0x110}, {0x48, 0x118, 0x120, 0x11c}, {0x10, 0x13c, 0x144, 0x140},
    {0x49, 0x124, 0x12c, 0x128}, {0x4a, 0x130, 0x138, 0x134}, {0x23, 0xe0, 0xe8, 0xe4},
};
/// The parameters whose range is the top of another one.
constexpr std::pair<int, int> kRanges[] = {{0x00, 0x02}, {0x01, 0x02}, {0x2a, 0x22}, {0x32, 0x22}, {0x2b, 0x26}, {0x33, 0x26},
                                           {0x2c, 0x27}, {0x2d, 0x27}, {0x2e, 0x27}, {0x34, 0x27}, {0x35, 0x27}, {0x30, 0x28},
                                           {0x31, 0x29}, {0x11, 0x14}, {0x12, 0x14}, {0x13, 0x14}, {0x19, 0x1b}, {0x1a, 0x1c}};
constexpr uint32_t kMost = 256;   // more of anything than a package has

}  // namespace

const MountPackages::Part& MountPackages::part(PackPlace at, uint32_t& offset) const {
    auto it = parts_.upper_bound(at);
    if (it == parts_.begin()) throw Bad{};
    it = std::prev(it);
    if (it->first.first != at.first || at.second - it->first.second >= it->second.bytes.size()) throw Bad{};
    offset = at.second - it->first.second;
    return it->second;
}

std::optional<PackPlace> MountPackages::follow(PackPlace at) const {
    uint32_t offset = 0;
    const Part& p = part(at, offset);
    const auto it = p.pointers.find(offset);
    return it == p.pointers.end() ? std::nullopt : std::optional(it->second);
}

PackPlace MountPackages::must(PackPlace at) const {
    const auto to = follow(at);
    if (!to) throw Bad{};
    return *to;
}

w::MountSettings MountPackages::settings(PackPlace at) const {
    uint32_t offset = 0;
    w::MountSettings s;
    s.name = part(at, offset).name;
    if (offset) throw Bad{};
    const auto f = [&](uint32_t place) {
        const float v = get<float>({at.first, at.second + place});
        if (!std::isfinite(v) || std::fabs(v) > 1e6f) throw Bad{};
        return v;
    };
    for (const Field& k : kFields) s[k.param] = {k.low ? f(k.low) : 0.0f, f(k.top), f(k.value)};
    for (const auto& [id, top] : kRanges) s[id] = {0.0f, s[top].top, 0.0f};
    s[w::param::kVertical] = {0.0f, std::max(s[w::param::kUpTop].top, s[w::param::kDownTop].top), 0.0f};
    // Three parts of their own, not every mount has them: the hover spring, a row of switches and
    // the speed the keys can push it to.
    if (const auto hover = follow({at.first, at.second + 0x180}))
        s[w::param::kHoverHeight] = {get<float>(*hover), get<float>({hover->first, hover->second + 8}),
                                     get<float>({hover->first, hover->second + 4})};
    // How high over the ground it left and how deep in the water, and the energy that comes with its way.
    if (const auto heights = follow({at.first, at.second + 0x178})) {
        const auto h = [&](uint32_t place) { return get<float>({heights->first, heights->second + place}); };
        s[w::param::kRise] = {h(0), h(4), 0.0f};
        s[w::param::kDepth] = {h(0x18), h(0x1c), 0.0f};
    }
    if (const auto energy = follow({at.first, at.second + 0x1a0}))
        s[w::param::kEnergy] = {get<float>(*energy), get<float>({energy->first, energy->second + 8}),
                                get<float>({energy->first, energy->second + 4})};
    s[w::param::kPitchControl] = {0.0f, 1.0f, 0.0f};
    if (const auto switches = follow({at.first, at.second + 0x190})) s[w::param::kPitchControl].value = get<float>(*switches);
    s[w::param::kSkims] = {0.0f, 1.0f, 0.0f};
    s[w::param::kPushLimited] = {0.0f, 1.0f, 0.0f};
    if (const auto push = follow({at.first, at.second + 0x1a8})) {
        s[w::param::kPushLimited].value = get<float>(*push);
        s[w::param::kPushTop] = {get<float>({push->first, push->second + 4}), get<float>({push->first, push->second + 12}),
                                 get<float>({push->first, push->second + 8})};
    }
    return s;
}

std::vector<w::MountCurve> MountPackages::curves(PackPlace list) const {
    std::vector<w::MountCurve> out;
    const uint32_t count = get<uint32_t>({list.first, list.second + 8});
    if (!count) return out;
    if (count > kMost) throw Bad{};
    const PackPlace first = must(list);
    for (uint32_t i = 0; i < count; ++i) {
        const auto at = [&](uint32_t place) { return PackPlace{first.first, first.second + i * 0x2c + place}; };
        w::MountCurve c;
        c.kind = get<uint32_t>(at(0));
        c.input = static_cast<int>(get<uint32_t>(at(4)));
        c.output = static_cast<int>(get<uint32_t>(at(8)));
        c.from = get<float>(at(12));
        c.to = get<float>(at(16));
        c.scale = get<float>(at(20));
        c.shiftX = get<float>(at(24));
        c.shiftY = get<float>(at(28));
        c.steepness = get<float>(at(32));
        c.weight = get<float>(at(36));
        c.plainRange = (get<uint32_t>(at(40)) & 1) != 0;
        if (c.kind > 5 || c.input < 0 || c.input >= w::param::kCount || c.output < 0 || c.output >= w::param::kCount) throw Bad{};
        out.push_back(c);
    }
    return out;
}

w::MountModifier MountPackages::modifier(PackPlace at) const {
    uint32_t offset = 0;
    w::MountModifier m;
    m.name = part(at, offset).name;
    if (offset) throw Bad{};
    m.sets = curves({at.first, at.second + 0x28});
    m.multiplies = curves({at.first, at.second + 0x38});
    const uint32_t count = get<uint32_t>({at.first, at.second + 0x50});
    if (count > kMost) throw Bad{};
    if (!count) return m;
    const PackPlace first = must({at.first, at.second + 0x48});
    for (uint32_t i = 0; i < count; ++i) {
        w::MountFactor f;
        f.param = static_cast<int>(get<uint32_t>({first.first, first.second + i * 12}));
        f.factor = get<float>({first.first, first.second + i * 12 + 4});
        f.beforeCut = (get<uint32_t>({first.first, first.second + i * 12 + 8}) & 1) != 0;
        if (f.param < 0 || f.param >= w::param::kCount) throw Bad{};
        m.factors.push_back(f);
    }
    return m;
}

std::vector<w::MountModifier> MountPackages::modifiers(PackPlace list) const {
    std::vector<w::MountModifier> out;
    const uint32_t count = get<uint32_t>({list.first, list.second + 8});
    if (count > kMost) throw Bad{};
    if (!count) return out;
    const PackPlace first = must(list);
    for (uint32_t i = 0; i < count; ++i) out.push_back(modifier(must({first.first, first.second + i * 8})));
    return out;
}

std::map<std::string, w::MountModifier> MountPackages::all_modifiers() const {
    std::map<std::string, w::MountModifier> out;
    for (const PackPlace& at : modifiers_) {
        try {
            w::MountModifier m = modifier(at);
            out.emplace(m.name, std::move(m));
        } catch (const Bad&) {   // one that does not hold together is left out
        }
    }
    return out;
}
w::MountCondition MountPackages::condition(PackPlace at, bool whole, int depth) const {
    w::MountCondition c;
    if (depth > 8) throw Bad{};
    c.kind = get<uint32_t>(at);
    if (whole) c.negated = get<uint32_t>({at.first, at.second + 0x10}) != 0;   // a part of an "and" or "or" has no such word
    const auto data = follow({at.first, at.second + 8});
    if (c.kind == w::MountCondition::Place) {
        if (!data) throw Bad{};
        c.place = get<uint32_t>(*data);
    } else if (c.kind == w::MountCondition::Depth) {
        if (!data) throw Bad{};
        c.depth = get<float>({data->first, data->second + 4});
    } else if (c.kind == w::MountCondition::Modifier) {
        if (!data) throw Bad{};
        uint32_t offset = 0;
        c.modifier = part(must(*data), offset).name;
    } else if (c.kind == w::MountCondition::And || c.kind == w::MountCondition::Or) {
        if (!data) throw Bad{};
        for (const uint32_t place : {0u, 8u}) c.of.push_back(condition(must({data->first, data->second + place}), false, depth + 1));
    }
    return c;
}

std::optional<w::MountPackage> MountPackages::read(PackPlace at) const try {
    uint32_t offset = 0;
    w::MountPackage p;
    p.name = part(at, offset).name;
    p.settings = settings(must({at.first, at.second + 0x28}));
    p.always = modifiers({at.first, at.second + 0x30});
    p.flags = get<uint32_t>({at.first, at.second + 0x40});
    const uint32_t count = get<uint32_t>({at.first, at.second + 0x50});
    if (count > kMost) throw Bad{};
    if (!count) return p;
    const PackPlace first = must({at.first, at.second + 0x48});
    for (uint32_t i = 0; i < count; ++i) {
        const PackPlace v{first.first, first.second + i * 0x28};
        w::MountVariant out;
        const uint32_t conditions = get<uint32_t>({v.first, v.second + 8});
        if (conditions > kMost) throw Bad{};
        if (conditions) {
            const PackPlace c = must(v);
            for (uint32_t k = 0; k < conditions; ++k) out.when.push_back(condition({c.first, c.second + k * 0x18}, true, 0));
        }
        const auto own = follow({v.first, v.second + 0x10});
        out.settings = own ? settings(*own) : p.settings;
        out.modifiers = modifiers({v.first, v.second + 0x18});
        p.variants.push_back(std::move(out));
    }
    return p;
} catch (const Bad&) {
    return std::nullopt;
}

}  // namespace castlemist::ripper
