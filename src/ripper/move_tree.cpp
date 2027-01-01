/// @file
/// @brief The reader and the runner of the game's blend trees (castlemist/ripper/move_tree.h).

#include "castlemist/ripper/move_tree.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace castlemist::ripper {

namespace {

constexpr float kSmall = 1e-5f;

template <class T>
T get(std::span<const uint8_t> b, uint64_t at) {
    T v{};
    if (at <= b.size() && b.size() - at >= sizeof(T)) std::memcpy(&v, b.data() + at, sizeof(T));
    return v;
}

}  // namespace

// ------------------------------------------------------------------ clips --

bool advance_clip(const std::vector<MoveClip>& clips, int clip, float& time, float by, bool loops) {
    const MoveClip& c = clips[static_cast<size_t>(clip)];
    const auto length = [&clips](int at) { return at >= 0 ? clips[static_cast<size_t>(at)].duration : 0.0f; };
    time += by;
    const float first = loops && c.loop >= 0 ? length(c.start) : 0.0f;
    const float round = loops && c.loop >= 0 ? length(c.loop) : c.duration;
    if (time < first + round) return false;
    time = loops && round > kSmall ? first + std::fmod(time - first, round) : std::max(0.0f, first + round);
    return true;
}

MoveLayer clip_part(const std::vector<MoveClip>& clips, MoveLayer l) {
    const MoveClip& c = clips[static_cast<size_t>(l.clip)];
    for (const int part : {c.start, c.loop, c.end}) {
        if (part < 0) continue;
        l.clip = part;
        const float length = clips[static_cast<size_t>(part)].duration;
        if (l.time < length || (part == c.end) || (part == c.loop && c.end < 0)) {
            l.time = std::min(l.time, length);
            break;
        }
        l.time -= length;
    }
    return l;
}

// ------------------------------------------------------------- parameters --

float MoveParams::share(int id, float low, float top) const {
    if (top - low <= kSmall) return 0.0f;
    return std::clamp((value(id) - low) / (top - low), 0.0f, 1.0f);
}
float MoveParams::share(int id) const {
    if (id < 0 || id >= param::kCount) return 0.0f;
    const MoveParam& p = at[static_cast<size_t>(id)];
    return share(id, p.low, p.top);
}

// ------------------------------------------------------------------ reader --

std::optional<BlendTree> read_blend_tree(std::span<const uint8_t> content, uint32_t begin, uint32_t end, std::string name) {
    if (end > content.size() || begin >= end || end - begin < 80) return std::nullopt;
    BlendTree t;
    t.name = std::move(name);
    std::memcpy(t.id.data(), content.data() + begin, t.id.size());
    const uint64_t nodes = get<uint64_t>(content, begin + 40);
    const uint32_t count = get<uint32_t>(content, begin + 48);
    t.blendIn = static_cast<float>(get<uint32_t>(content, begin + 56)) * 0.001f;
    t.layer = get<uint32_t>(content, begin + 72);
    if (!count || count > 4096 || nodes < begin || nodes > end || end - nodes < uint64_t{count} * 32) return std::nullopt;

    std::unordered_map<uint64_t, int> by_place;
    for (uint32_t i = 0; i < count; ++i) by_place[nodes + uint64_t{i} * 32] = static_cast<int>(i);
    bool ok = true;
    // A child is a pointer to a pointer to a step's record.
    const auto child = [&](uint64_t at) {
        const uint64_t hop = get<uint64_t>(content, at);
        if (!hop) return -1;
        const auto it = by_place.find(get<uint64_t>(content, hop));
        if (it != by_place.end()) return it->second;
        ok = false;
        return -1;
    };
    t.root = child(begin + 64);
    if (t.root < 0) return std::nullopt;

    t.nodes.resize(count);
    for (uint32_t i = 0; i < count && ok; ++i) {
        TreeNode& n = t.nodes[i];
        n.kind = get<uint32_t>(content, nodes + uint64_t{i} * 32 + 16);
        const uint64_t d = get<uint64_t>(content, nodes + uint64_t{i} * 32 + 24);
        if (n.kind == 21) continue;   // plays nothing
        if (d < begin || d >= end) return std::nullopt;
        const auto f = [&](uint32_t at) { return get<float>(content, d + at); };
        const auto u = [&](uint32_t at) { return get<uint32_t>(content, d + at); };
        const auto ms = [&](uint32_t at) {
            const int32_t v = get<int32_t>(content, d + at);
            return v < 0 ? -1.0f : static_cast<float>(v) * 0.001f;
        };
        const auto percent = [&](uint32_t at) { return f(at) * 0.01f; };
        const auto range = [&](uint32_t flags, uint32_t at) {
            n.own = (u(flags) & 1) != 0;
            n.low = f(at);
            n.top = f(at + 4);
        };
        const auto kids = [&](std::initializer_list<uint32_t> at) {
            for (const uint32_t a : at) n.children.push_back(child(d + a));
        };
        const auto clip = [&](uint32_t own_speed, uint32_t scale) {
            n.token = get<uint64_t>(content, d);
            n.additive = (u(8) & 1) != 0;
            n.syncSpeed = (u(8) & 2) != 0;
            n.param = static_cast<int>(u(0xc));
            if (u(own_speed) != 0) {
                n.refSpeed = f(own_speed + 4);
                n.minRate = f(own_speed + 8);
                n.maxRate = f(own_speed + 12);
            }
            n.rate = f(scale) > 0.0f ? f(scale) : 1.0f;
        };
        switch (n.kind) {
        case 0:
            clip(0x30, 0x40);
            n.blendIn = ms(0x24);
            n.blendOut = ms(0x28);
            break;
        case 1:
            clip(0x3c, 0x4c);
            n.minLoops = get<int32_t>(content, d + 0x10);
            n.maxLoops = get<int32_t>(content, d + 0x14);
            break;
        case 2: n.token = get<uint64_t>(content, d); break;
        case 4: kids({0, 8}); break;
        case 6:
        case 7: {
            const uint32_t list = n.kind == 6 ? 8 : 0, size = n.kind == 6 ? 0x10 : 8;
            if (n.kind == 6) n.blendIn = ms(0);
            const uint64_t options = get<uint64_t>(content, d + list);
            const uint32_t many = u(size);
            if (many > 256 || (many && (options < begin || options > end || end - options < uint64_t{many} * 0x18)))
                return std::nullopt;
            for (uint32_t k = 0; k < many; ++k) {
                const uint64_t o = options + uint64_t{k} * 0x18;
                n.children.push_back(child(o));
                n.chance.push_back(std::max(0.0f, get<float>(content, o + 8)));
                n.rest.push_back(static_cast<float>(std::max(0, get<int32_t>(content, o + 0xc))) * 0.001f);
            }
            break;
        }
        case 8:
            n.param = static_cast<int>(u(0));
            kids({8, 0x10});
            n.limit = percent(0x18);
            n.limit2 = percent(0x1c);
            range(0x20, 0x24);
            break;
        case 10:
            n.param = static_cast<int>(u(0));
            kids({8, 0x10});
            n.limit = percent(0x18);
            range(0x1c, 0x20);
            break;
        case 11:
            n.param = static_cast<int>(u(0));
            kids({8});
            range(0x10, 0x14);
            break;
        case 12:
            n.param = static_cast<int>(u(0));
            kids({8, 0x10});
            n.blendIn = ms(0x18);
            n.limit = percent(0x1c);
            n.keepPlace = u(0x20) != 0;
            range(0x24, 0x28);
            break;
        case 13:
            n.param = static_cast<int>(u(0));
            n.param2 = static_cast<int>(u(4));
            n.limit = n.limit2 = percent(8);
            n.blendIn = ms(0xc);
            n.blendOut = ms(0x10);
            kids({0x18, 0x20, 0x28});
            break;
        case 15:
            n.param = static_cast<int>(u(0));
            n.param2 = static_cast<int>(u(4));
            n.blendIn = ms(8);
            n.blendOut = ms(0xc);
            range(0x10, 0x14);
            n.low2 = f(0x1c);
            n.top2 = f(0x20);
            kids({0x28, 0x30});
            break;
        case 16:
        case 17:
        case 25:
            n.tag = get<uint64_t>(content, d);
            kids({8, 0x10});
            n.blendIn = ms(0x18);
            n.keepPlace = u(0x1c) != 0;
            break;
        case 18:
            kids({0});
            n.blendIn = ms(8);
            n.blendOut = ms(0xc);
            break;
        case 19: n.tilt = {f(0), f(4), f(8), f(0xc)}; break;
        case 20:
            n.param = static_cast<int>(u(0));
            n.op = static_cast<int>(u(4));
            n.limit = percent(8);
            n.least = std::max(0.0f, ms(0xc));
            n.blendOut = u(0x10) != 0 ? ms(0x10) : -1.0f;
            range(0x14, 0x18);
            kids({0x20});
            break;
        case 22:
            n.param = static_cast<int>(u(0));
            kids({8, 0x10, 0x18, 0x20});
            n.blendIn = ms(0x28);
            n.limit = percent(0x2c);
            n.keepPlace = u(0x30) != 0;
            n.startWithChange = u(0x34) != 0;
            range(0x38, 0x3c);
            break;
        case 23:
        case 26:
            n.tag = get<uint64_t>(content, d);
            kids({8, 0x10, 0x18, 0x20});
            n.blendIn = ms(0x28);
            n.keepPlace = u(0x2c) != 0;
            n.startWithChange = u(0x30) != 0;
            break;
        default: break;   // no tree has 3, 5, 9, 14 or 24
        }
    }
    if (!ok) return std::nullopt;
    // A tree that comes back to itself would never end.
    std::vector<char> seen(count, 0);
    const std::function<bool(int)> tree_shaped = [&](int at) {
        if (at < 0 || seen[static_cast<size_t>(at)] == 2) return true;
        if (seen[static_cast<size_t>(at)] == 1) return false;
        seen[static_cast<size_t>(at)] = 1;
        for (const int c : t.nodes[static_cast<size_t>(at)].children)
            if (!tree_shaped(c)) return false;
        seen[static_cast<size_t>(at)] = 2;
        return true;
    };
    if (!tree_shaped(t.root)) return std::nullopt;
    return t;
}

// ------------------------------------------------------------------ runner --

TreeRun::TreeRun(const BlendTree& tree, const std::vector<MoveClip>& clips, const FindClip& find, uint32_t seed)
    : tree_(&tree), clips_(&clips), random_(seed), state_(tree.nodes.size()), clip_(tree.nodes.size(), -1) {
    for (size_t i = 0; i < tree.nodes.size(); ++i) {
        const TreeNode& n = tree.nodes[i];
        if (n.kind > 2 || !n.token) continue;
        clip_[i] = find ? find(n.token) : -1;
    }
}

namespace {
/// The modifier a step waits for is on.
bool wears(const TreeNode& n, const MoveParams& p) { return p.wears && !n.modifier.empty() && p.wears(n.modifier); }
}  // namespace

float TreeRun::share(const TreeNode& n, const MoveParams& p, bool second) const {
    const int id = second ? n.param2 : n.param;
    if (!n.own) return p.share(id);
    return second ? p.share(id, n.low2, n.top2) : p.share(id, n.low, n.top);
}

int TreeRun::pick(int node) {
    const TreeNode& n = tree_->nodes[static_cast<size_t>(node)];
    State& s = state_[static_cast<size_t>(node)];
    s.resting.resize(n.children.size(), 0.0f);
    float all = 0;
    for (size_t i = 0; i < n.children.size(); ++i)
        if (s.resting[i] <= 0.0f) all += n.chance[i];
    if (all <= 0.0f) return n.children.empty() ? -1 : 0;
    float at = std::uniform_real_distribution<float>(0.0f, all)(random_);
    int last = 0;
    for (size_t i = 0; i < n.children.size(); ++i) {
        if (s.resting[i] > 0.0f || n.chance[i] <= 0.0f) continue;
        last = static_cast<int>(i);
        if ((at -= n.chance[i]) <= 0.0f) break;
    }
    return last;
}

void TreeRun::stop(int node) {
    if (node < 0 || !state_[static_cast<size_t>(node)].on) return;
    state_[static_cast<size_t>(node)].on = false;
    for (const int c : tree_->nodes[static_cast<size_t>(node)].children) stop(c);
}

void TreeRun::start(int node, const MoveParams& p, bool with_tree) {
    if (node < 0) return;
    const TreeNode& n = tree_->nodes[static_cast<size_t>(node)];
    State& s = state_[static_cast<size_t>(node)];
    std::vector<float> resting = std::move(s.resting);   // a rest outlasts the step
    s = State{};
    s.on = true;
    s.atStart = with_tree;
    s.resting = std::move(resting);
    const auto go = [&](int child) {
        s.now = child;
        if (child >= 0 && static_cast<size_t>(child) < n.children.size())
            start(n.children[static_cast<size_t>(child)], p, with_tree);
        else
            s.now = -1;
    };
    switch (n.kind) {
    case 19:
    case 21: break;
    case 0:
    case 1:
    case 2:
        if (n.token && clip_[static_cast<size_t>(node)] < 0 && std::find(missing_.begin(), missing_.end(), n.token) == missing_.end())
            missing_.push_back(n.token);
        if (n.kind != 1) break;
        s.loops = n.maxLoops < 0 || n.minLoops < 0
                      ? -1
                      : std::uniform_int_distribution<int>(std::max(1, n.minLoops),
                                                           std::max({1, n.minLoops, n.maxLoops}))(random_);
        break;
    case 4:
    case 8:
        for (const int c : n.children) start(c, p, with_tree);
        s.now = 0;
        break;
    case 6:
    case 7: go(pick(node)); break;
    case 10:
    case 12: go(share(n, p) > n.limit ? 1 : 0); break;
    case 13: go(share(n, p) > n.limit ? 0 : share(n, p, true) > n.limit2 ? 2 : 1); break;
    case 15:
        for (const int c : n.children) start(c, p, with_tree);
        s.now = share(n, p, true) > share(n, p) ? 1 : 0;
        break;
    case 25:
    case 26:
        go(0);   // the viewer casts nothing: the skill is off
        break;
    case 16:
    case 17: go(wears(n, p) ? 1 : 0); break;
    case 22:
    case 23: {
        const bool on = n.kind == 23 ? wears(n, p) : share(n, p) > n.limit;
        const int change = on ? 3 : 2;
        s.weight = on ? 1.0f : 0.0f;
        go(n.startWithChange && n.children[static_cast<size_t>(change)] >= 0 ? change : on ? 1 : 0);
        break;
    }
    default: go(0); break;   // 11, 18, 20: their one child
    }
}

int TreeRun::leaf(int node) const {
    if (node < 0 || !state_[static_cast<size_t>(node)].on) return -1;
    const TreeNode& n = tree_->nodes[static_cast<size_t>(node)];
    const State& s = state_[static_cast<size_t>(node)];
    if (n.kind <= 2) return clip_[static_cast<size_t>(node)] >= 0 && !n.additive ? node : -1;
    if (n.kind == 4 || n.kind == 8) {
        const bool swap = n.kind == 8 && s.weight > 0.5f;
        const int first = leaf(n.children[swap ? 1 : 0]);
        return first >= 0 ? first : leaf(n.children[swap ? 0 : 1]);
    }
    return s.now >= 0 ? leaf(n.children[static_cast<size_t>(s.now)]) : -1;
}

float TreeRun::leaf_place(int node) const {
    const int at = leaf(node);
    if (at < 0) return -1.0f;
    const float length = (*clips_)[static_cast<size_t>(clip_[static_cast<size_t>(at)])].duration;
    return length > kSmall ? std::clamp(state_[static_cast<size_t>(at)].time / length, 0.0f, 1.0f) : 0.0f;
}

void TreeRun::set_place(int node, float place) {
    const int at = leaf(node);
    if (at < 0 || place < 0.0f) return;
    state_[static_cast<size_t>(at)].time = place * (*clips_)[static_cast<size_t>(clip_[static_cast<size_t>(at)])].duration;
}

void TreeRun::swap_to(int node, int child, const MoveParams& p, float seconds, bool keep_place) {
    const TreeNode& n = tree_->nodes[static_cast<size_t>(node)];
    State& s = state_[static_cast<size_t>(node)];
    if (child < 0) return;
    const int next = n.children[static_cast<size_t>(child)];
    if (child == s.now) {   // the same one once more, from its start
        start(next, p, false);
        return;
    }
    if (child == s.before && next >= 0 && state_[static_cast<size_t>(next)].on) {
        // Back to the one that is still fading out: it goes on where it is.
        std::swap(s.now, s.before);
        s.fade = 1.0f - s.fade;
        s.fadeTime = seconds;
        return;
    }
    if (s.before >= 0) stop(n.children[static_cast<size_t>(s.before)]);
    const int old = s.now >= 0 ? n.children[static_cast<size_t>(s.now)] : -1;
    const float place = keep_place ? leaf_place(old) : -1.0f;
    start(next, p, false);
    if (place >= 0.0f) set_place(next, place);
    s.before = s.now;
    s.now = child;
    s.fade = 0.0f;
    s.fadeTime = seconds;
    if (seconds <= 0.0f) {
        stop(old);
        s.before = -1;
        s.fade = 1.0f;
    }
}

// The step's child, and the one before it while that fades out.
bool TreeRun::run_child(int node, float dt, float w, const MoveParams& p) {
    const TreeNode& n = tree_->nodes[static_cast<size_t>(node)];
    State& s = state_[static_cast<size_t>(node)];
    if (s.before >= 0) {
        s.fade = s.fadeTime > 0.0f ? std::min(1.0f, s.fade + dt / s.fadeTime) : 1.0f;
        if (s.fade >= 1.0f) {
            stop(n.children[static_cast<size_t>(s.before)]);
            s.before = -1;
        } else {
            run(n.children[static_cast<size_t>(s.before)], dt, w * (1.0f - s.fade), p);
        }
    }
    if (s.now < 0) return true;
    return run(n.children[static_cast<size_t>(s.now)], dt, s.before >= 0 ? w * s.fade : w, p);
}

bool TreeRun::run(int node, float dt, float w, const MoveParams& p) {
    if (node < 0) return true;
    const TreeNode& n = tree_->nodes[static_cast<size_t>(node)];
    State& s = state_[static_cast<size_t>(node)];
    if (!s.on) return true;
    s.age += dt;
    const float swap = n.blendIn >= 0.0f ? n.blendIn : tree_->blendIn;
    switch (n.kind) {
    case 0:
    case 1:
    case 2: {
        const int clip = clip_[static_cast<size_t>(node)];
        if (clip < 0) return true;
        const MoveClip& c = (*clips_)[static_cast<size_t>(clip)];
        float rate = n.rate;
        const float made_for = n.refSpeed > 0.0f ? n.refSpeed : c.speed;
        if (n.syncSpeed && made_for > kSmall) {
            float fit = p.value(n.param) / made_for;
            if (n.minRate > 0.0f) fit = std::max(fit, n.minRate);
            if (n.maxRate > 0.0f) fit = std::min(fit, n.maxRate);
            rate *= std::max(0.0f, fit);
        }
        if (!s.done) {
            const bool more = n.kind == 1 && s.loops != 1;   // the last round stops at its end
            const bool round = advance_clip(*clips_, clip, s.time, dt * rate, more);
            if (round && more && s.loops > 0) --s.loops;
            s.done = round && !more;
        }
        float strong = 1.0f;
        if (s.atStart && swap > 0.0f) strong = std::min(1.0f, s.age / swap);
        if (n.blendOut >= 0.0f) outTime_ = n.blendOut;
        if (w * strong > 0.0f) layers_.push_back({clip, s.time, w * strong, n.additive || c.additive});
        else if (n.additive || c.additive) still_.push_back({clip, s.time, 0.0f, true});
        return s.done;
    }
    case 4: {
        const bool a = run(n.children[0], dt, w, p);
        const bool b = run(n.children[1], dt, w, p);
        return a && b;
    }
    case 6:
    case 7: {
        for (float& r : s.resting) r -= dt;
        const bool ended = run_child(node, dt, w, p);
        if (!ended || s.now < 0 || n.kind == 7) return ended;
        s.resting[static_cast<size_t>(s.now)] = n.rest[static_cast<size_t>(s.now)];
        swap_to(node, pick(node), p, swap, false);
        return false;
    }
    case 8: {
        const float span = n.limit2 - n.limit, v = share(n, p);
        s.weight = span > kSmall ? std::clamp((v - n.limit) / span, 0.0f, 1.0f) : v > n.limit ? 1.0f : 0.0f;
        const bool second = s.weight > 0.5f;
        const int heavy = n.children[second ? 1 : 0], light = n.children[second ? 0 : 1];
        // Both take the same steps: the weaker one is put where the stronger one is.
        const bool a = run(heavy, dt, w * (second ? s.weight : 1.0f - s.weight), p);
        const size_t first = layers_.size();
        const bool b = run(light, dt, w * (second ? 1.0f - s.weight : s.weight), p);
        set_place(light, leaf_place(heavy));
        if (const int at = leaf(light); at >= 0)
            for (size_t i = first; i < layers_.size(); ++i)
                if (layers_[i].clip == clip_[static_cast<size_t>(at)]) layers_[i].time = state_[static_cast<size_t>(at)].time;
        return a && b;
    }
    case 11: return run(n.children[0], dt, w * share(n, p), p);
    case 12:
    case 16: {
        if (n.kind == 16 && !p.wears) tags_ = true;
        const int want = (n.kind == 16 ? wears(n, p) : share(n, p) > n.limit) ? 1 : 0;
        if (want != s.now) swap_to(node, want, p, swap, n.keepPlace);
        return run_child(node, dt, w, p);
    }
    case 13: {
        const int want = share(n, p) > n.limit ? 0 : share(n, p, true) > n.limit2 ? 2 : 1;
        // One child at a time, from side to side by way of the middle.
        if (want != s.now && s.before < 0)
            swap_to(node, s.now == 1 ? want : 1, p, s.now == 1 ? swap : std::max(0.0f, n.blendOut), false);
        return run_child(node, dt, w, p);
    }
    case 15: {
        const float one = share(n, p), two = share(n, p, true);
        const int side = two > one ? 1 : 0;
        if (s.weight <= 0.0f) s.now = side;
        const float target = side == s.now ? (side ? two : one) : 0.0f;
        const auto by = [dt](float seconds) { return seconds > 0.0f ? dt / seconds : 1.0f; };
        s.weight = target > s.weight ? std::min(target, s.weight + by(n.blendIn)) : std::max(target, s.weight - by(n.blendOut));
        const bool a = run(n.children[0], dt, s.now == 0 ? w * s.weight : 0.0f, p);
        const bool b = run(n.children[1], dt, s.now == 1 ? w * s.weight : 0.0f, p);
        return a && b;
    }
    case 18: return run(n.children[0], dt, w * (swap > 0.0f ? std::min(1.0f, s.age / swap) : 1.0f), p);
    case 19:
        for (size_t k = 0; k < tilt_.size(); ++k) tilt_[k] = std::max(tilt_[k], n.tilt[k]);
        return true;
    case 20: {
        const float v = share(n, p);
        const bool met = n.op == 0   ? std::fabs(v - n.limit) < kSmall
                         : n.op == 1 ? v > n.limit
                         : n.op == 2 ? v >= n.limit
                         : n.op == 3 ? v < n.limit
                                     : v <= n.limit;
        if (met && s.age >= n.least && endAsked_ < 0.0f) endAsked_ = n.blendOut >= 0.0f ? n.blendOut : tree_->blendIn;
        return run(n.children[0], dt, w, p);
    }
    case 21: return true;
    case 22:
    case 23: {
        if (n.kind == 23 && !p.wears) tags_ = true;
        const bool on = n.kind == 23 ? wears(n, p) : share(n, p) > n.limit, was = s.weight > 0.5f;
        if (on != was) {
            const int change = on ? 3 : 2;
            s.weight = on ? 1.0f : 0.0f;
            swap_to(node, n.children[static_cast<size_t>(change)] >= 0 ? change : on ? 1 : 0, p, swap, n.keepPlace);
        }
        const bool ended = run_child(node, dt, w, p);
        if (!ended || s.now < 2) return ended;
        swap_to(node, s.now == 3 ? 1 : 0, p, swap, false);
        return false;
    }
    case 17:
        if (!p.wears) tags_ = true;
        return run_child(node, dt, w, p);
    case 25:
    case 26: tags_ = true; return run_child(node, dt, w, p);
    default: return run_child(node, dt, w, p);   // 10
    }
}

void TreeRun::end(float seconds) {
    if (ending_) return;
    ending_ = true;
    endTime_ = endLeft_ = std::max(0.0f, seconds);
}

void TreeRun::step(float dt, const MoveParams& params) {
    layers_.clear();
    still_.clear();
    tags_ = false;
    cover_ = 0.0f;
    tilt_ = {};
    if (gone_) return;
    if (!started_) {
        started_ = true;
        start(tree_->root, params, true);
    }
    if (ending_) {
        endLeft_ -= dt;
        if (endLeft_ <= 0.0f) {
            gone_ = true;
            return;
        }
    }
    endAsked_ = outTime_ = -1.0f;
    const bool finished = run(tree_->root, dt, 1.0f, params);
    if (!ending_) {
        if (endAsked_ >= 0.0f) end(endAsked_);
        else if (finished && tree_->layer != 0 && tree_->layer != 4) end(outTime_ >= 0.0f ? outTime_ : tree_->blendIn);
        // A state's own trees keep what they have until the next state.
    }
    const float left = ending_ && endTime_ > 0.0f ? endLeft_ / endTime_ : 1.0f;
    for (MoveLayer& l : layers_) {
        l.weight *= left;
        if (!l.additive) cover_ += l.weight;
    }
    cover_ = std::min(1.0f, cover_);
}

}  // namespace castlemist::ripper
