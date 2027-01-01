/// @file
/// @brief The reader of mount_marks.h.

#include "mount_marks.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <set>

namespace castlemist::ripper {

namespace ex = castlemist::extract;

namespace {

constexpr uint32_t kMost = 256;   // more of anything than a list has
PackPlace plus(PackPlace at, uint32_t by) { return {at.first, at.second + by}; }
float sane(float v, float otherwise) { return std::isfinite(v) && v > 0 && v < 1000 ? v : otherwise; }

}  // namespace

struct MountMarks::Reading {
    ex::RideMarks out;
    const std::vector<uint32_t>& file_refs;
    std::map<PackPlace, int> effects, dust, prints;   // what was read already
};

const MountMarks::Part* MountMarks::part(PackPlace at, uint32_t& offset) const {
    auto it = parts_.upper_bound(at);
    if (it == parts_.begin()) return nullptr;
    it = std::prev(it);
    if (it->first.first != at.first || at.second - it->first.second >= it->second.bytes.size()) return nullptr;
    offset = at.second - it->first.second;
    return &it->second;
}

std::optional<PackPlace> MountMarks::follow(PackPlace at) const {
    uint32_t offset = 0;
    const Part* p = part(at, offset);
    if (!p) return std::nullopt;
    const auto it = p->pointers.find(offset);
    return it == p->pointers.end() ? std::nullopt : std::optional(it->second);
}

uint32_t MountMarks::file(PackPlace at, const std::vector<uint32_t>& file_refs) const {
    uint32_t offset = 0;
    const Part* p = part(at, offset);
    if (!p) return 0;
    const auto it = p->files.find(offset);
    return it == p->files.end() || it->second >= file_refs.size() ? 0 : file_refs[it->second];
}

/// An effect as the models it shows; -1: none that a picture has.
int MountMarks::effect(std::optional<PackPlace> at, Reading& to) const {
    if (!at) return -1;
    const auto [known, fresh] = to.effects.try_emplace(*at, -1);
    if (!fresh) return known->second;
    std::vector<ex::RideShow> shows;
    std::set<PackPlace> seen;
    std::vector<PackPlace> next{*at};
    while (!next.empty() && seen.size() < kMost) {
        const PackPlace e = next.back();
        next.pop_back();
        uint32_t offset = 0;
        const Part* p = part(e, offset);
        if (!p || offset || p->type != kEffect || !seen.insert(e).second) continue;
        const uint32_t kind = get<uint32_t>(plus(e, 40));
        if (kind == 1 || kind == 11) {   // a group
            const uint32_t count = get<uint32_t>(plus(e, 104));
            const auto list = follow(plus(e, 96));
            // The one after another as the list has them; next is taken from its end.
            for (uint32_t i = std::min(count, kMost); list && i-- > 0;)
                if (const auto one = follow(plus(*list, 8 * i))) next.push_back(*one);
        } else if (kind == 6) {
            ex::RideShow s;
            s.file = file(plus(e, 120), to.file_refs);
            s.at = get<uint64_t>(plus(e, 96));
            s.clip = get<uint64_t>(plus(e, 136));
            s.scale = sane(get<float>(plus(e, 152)), 1.0f);
            s.speed = sane(get<float>(plus(e, 164)), 1.0f);
            s.sticks = (get<uint32_t>(plus(e, 160)) & 8) != 0;
            if (s.file) shows.push_back(s);
        }
    }
    if (shows.empty()) return -1;
    to.out.effects.push_back(std::move(shows));
    return to.effects[*at] = static_cast<int>(to.out.effects.size()) - 1;
}

int MountMarks::dust(std::optional<PackPlace> at, Reading& to) const {
    uint32_t offset = 0;
    if (const Part* p = at ? part(*at, offset) : nullptr; !p || offset || p->type != kDust) return -1;
    const auto [known, fresh] = to.dust.try_emplace(*at, -1);
    if (!fresh) return known->second;
    ex::RideMarks::ByGround by;
    by.fill(-1);
    const auto list = follow(plus(*at, 0x28));
    const uint32_t count = std::min(get<uint32_t>(plus(*at, 0x30)), kMost);
    for (uint32_t i = 0; list && i < count; ++i) {
        const uint32_t ground = get<uint32_t>(plus(*list, 16 * i));
        if (ground < by.size()) by[ground] = effect(follow(plus(*list, 16 * i + 8)), to);
    }
    if (std::all_of(by.begin(), by.end(), [](int e) { return e < 0; })) return -1;
    to.out.dust.push_back(by);
    return to.dust[*at] = static_cast<int>(to.out.dust.size()) - 1;
}

int MountMarks::prints(std::optional<PackPlace> at, Reading& to) const {
    uint32_t offset = 0;
    if (const Part* p = at ? part(*at, offset) : nullptr; !p || offset || p->type != kPrints) return -1;
    const auto [known, fresh] = to.prints.try_emplace(*at, -1);
    if (!fresh) return known->second;
    ex::RideMarks::ByGround by;
    by.fill(-1);
    const auto list = follow(plus(*at, 0x28));
    const uint32_t count = std::min(get<uint32_t>(plus(*at, 0x30)), kMost);
    for (uint32_t i = 0; list && i < count; ++i) {
        const PackPlace e = plus(*list, 40 * i);
        const uint32_t ground = get<uint32_t>(e);
        ex::RidePrint p;
        p.file = file(plus(e, 8), to.file_refs);
        p.side = sane(get<float>(plus(e, 16)), 0);
        p.ahead = sane(get<float>(plus(e, 20)), 0);
        p.mirrored = std::fmod(std::fabs(get<float>(plus(e, 24))), 2.0f) > 0.5f;
        p.life = std::clamp(static_cast<float>(get<uint32_t>(plus(e, 36))) / 1000.0f, 1.0f, 60.0f);
        if (ground >= by.size() || !p.file || !(p.side > 0) || !(p.ahead > 0)) continue;
        std::vector<ex::RidePrint>& all = to.out.pictures;
        const auto same = std::find_if(all.begin(), all.end(), [&](const ex::RidePrint& o) {
            return o.file == p.file && o.side == p.side && o.ahead == p.ahead && o.mirrored == p.mirrored && o.life == p.life;
        });
        by[ground] = static_cast<int>(same - all.begin());
        if (same == all.end()) all.push_back(p);
    }
    if (std::all_of(by.begin(), by.end(), [](int e) { return e < 0; })) return -1;
    to.out.prints.push_back(by);
    return to.prints[*at] = static_cast<int>(to.out.prints.size()) - 1;
}

/// One line at @p at, 0x38 bytes. One that does nothing here (a sound, the camera, how clear the mount is) is left out.
void MountMarks::line(PackPlace at, uint64_t clip, Reading& to) const {
    using What = ex::RideMark::What;
    const uint32_t kind = get<uint32_t>(at);
    const auto body = follow(plus(at, 8));
    if (kind > 4 || !body) return;
    ex::RideMark m;
    m.clip = clip;
    m.least = get<float>(plus(at, 0x10));
    m.most = get<float>(plus(at, 0x14));
    m.first = get<int32_t>(plus(at, 0x18));
    m.last = get<int32_t>(plus(at, 0x1c));
    m.again = (get<uint32_t>(plus(at, 0x20)) & 1) != 0;
    if (!std::isfinite(m.least) || !std::isfinite(m.most)) return;
    const auto blocks = follow(plus(at, 0x28));
    const uint32_t count = std::min(get<uint32_t>(plus(at, 0x30)), kMost);
    for (uint32_t i = 0; blocks && i < count; ++i)
        if (const auto name = follow(plus(*blocks, 16 * i)))
            m.blocks.emplace_back(uint64_t{name->first} << 32 | name->second, static_cast<float>(get<uint32_t>(plus(*blocks, 16 * i + 8))) / 1000.0f);
    const auto with = [&](uint32_t near, uint32_t name) {
        m.within = sane(get<float>(plus(*body, near)), 0);
        const auto to_name = follow(plus(*body, name));
        if (!to_name) return true;
        const auto is = names_.find(*to_name);
        if (is != names_.end()) m.only_with = is->second;
        return is != names_.end() && !m.only_with.empty();
    };
    if (kind <= 1) {
        m.what = What::Ground;
        m.loops = m.ends = m.follows = true;
        if (kind == 1 && !with(8, 16)) return;
        m.by_ground = dust(follow(*body), to);
        if (m.by_ground < 0) return;
    } else if (kind <= 3) {
        m.what = What::Effect;
        const uint32_t flags = get<uint32_t>(plus(*body, 8));
        m.loops = (flags & 1) != 0;
        m.ends = (flags & 3) != 0;
        m.follows = (flags & 0x1c) != 0;
        if (kind == 3 && !with(12, 16)) return;
        m.effect = effect(follow(*body), to);
        if (m.effect < 0) return;
    } else {
        m.what = What::Step;
        m.heel = get<uint64_t>(*body);
        m.ball = get<uint64_t>(plus(*body, 8));
        m.by_ground = dust(follow(plus(*body, 16)), to);
        m.print = prints(follow(plus(*body, 24)), to);
        if (m.by_ground < 0 && m.print < 0) return;
    }
    to.out.marks.push_back(std::move(m));
}

std::map<ListenerId, std::shared_ptr<const ex::RideMarks>> MountMarks::all(const std::vector<uint32_t>& file_refs) const {
    std::map<ListenerId, std::shared_ptr<const ex::RideMarks>> out;
    for (const PackPlace& at : listeners_) {
        Reading r{{}, file_refs, {}, {}, {}};
        const auto clips = follow(plus(at, 0x28));
        const uint32_t count = std::min(get<uint32_t>(plus(at, 0x30)), kMost);
        for (uint32_t i = 0; clips && i < count; ++i) {
            const PackPlace clip = plus(*clips, 24 * i);
            const auto lines = follow(plus(clip, 8));
            const uint32_t n = std::min(get<uint32_t>(plus(clip, 16)), kMost);
            for (uint32_t k = 0; lines && k < n; ++k) line(plus(*lines, 0x38 * k), get<uint64_t>(clip), r);
        }
        if (!r.out.marks.empty()) out.emplace(get<ListenerId>(at), std::make_shared<const ex::RideMarks>(std::move(r.out)));
    }
    return out;
}

}  // namespace castlemist::ripper
