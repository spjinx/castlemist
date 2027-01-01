/// @file
/// @brief The body of castlemist/world/map_walker.h: a capsule against the triangles of a map.
///
/// In here a place is (x, y, up), so a map's z changes its sign on the way in and out.
/// What each rule of the game is: docs/research/gw2-engine-legs-and-collision.md, chapter 1.
/// Which triangles touch, and how the body gets off them, is plain geometry of ours: the game
/// leaves that to a physics library.

#include "castlemist/world/map_walker.h"

#include <algorithm>
#include <cmath>

namespace castlemist::world {

namespace {

constexpr float kSupport = 3.2f;       // the game's: ground this far under the body still carries it
constexpr int kTries = 10;             // the game's: how often one move is turned by what it touches
constexpr int kWithout = 4;            // the game's: steps without ground until it is in the air
constexpr float kBoxMore = 20.5f, kBoxShare = 0.707f;   // the game's: half the side of the step box is (radius + 20.5) x 0.707
constexpr float kTouch = 0.01f;        // ours: this deep is a touch, no more
constexpr float kSame = 0.05f;         // ours: places this near are the same
constexpr float kSqueezed = 0.2f;      // ours: this deep is let through in a narrow corner
constexpr float kSquare = 128.0f;      // likely: one square of the ground, as far as the border is inside the map's box
constexpr float kUpToFree = 240.0f;    // ours: out of a narrow place it looks this far up for room
constexpr float kDipped = 100.0f;       // ours: a camera this little under the land is meant to be on it,
constexpr float kNearFloor = 400.0f;    // unless there is a floor this near below it
constexpr float kLost = 1.0f;          // ours: seconds over no ground before it is put back
const float kDown[3] = {0, 0, 1}, kOver[3] = {0, 0, -1};

float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void less(const float a[3], const float b[3], float out[3]) { for (int k = 0; k < 3; ++k) out[k] = a[k] - b[k]; }
void along(const float a[3], const float d[3], float t, float out[3]) { for (int k = 0; k < 3; ++k) out[k] = a[k] + d[k] * t; }
void cross(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}
float share(float a, float b) { return b > 0.0f ? std::clamp(a / b, 0.0f, 1.0f) : 0.0f; }

/// A pair of places, one on the axis of the body and one on a triangle, and how far apart.
struct Near {
    float body[3] = {0, 0, 0}, wall[3] = {0, 0, 0};
    float square = INFINITY;
    void take(const float a[3], const float b[3]) {
        float d[3];
        less(a, b, d);
        const float s = dot(d, d);
        if (s >= square) return;
        square = s;
        std::copy(a, a + 3, body);
        std::copy(b, b + 3, wall);
    }
};

/// Between the upright line from @p low, @p tall high, and an edge.
void to_edge(const float low[3], float tall, const float p[3], const float q[3], Near& near) {
    float e[3], d[3];
    less(q, p, e);
    less(low, p, d);
    const float ee = dot(e, e), b = tall * e[2], c = tall * d[2], f = dot(e, d), tt = tall * tall;
    const float apart = tt * ee - b * b;   // 0 when both are upright
    float s = apart > 1e-6f * tt * ee ? share(b * f - c * ee, apart) : 0.0f;
    float t = ee > 0.0f ? (b * s + f) / ee : 0.0f;
    if (t < 0.0f || t > 1.0f) {
        t = t < 0.0f ? 0.0f : 1.0f;
        s = share(b * t - c, tt);
    }
    float on[3];
    along(p, e, t, on);
    const float axis[3] = {low[0], low[1], low[2] + tall * s};
    near.take(axis, on);
}

/// Is a place on the plane of a triangle over its inside, give or take @p slack?
bool over_inside(const float p[3], const float v[9], const float n[3], float slack) {
    const float all = std::sqrt(dot(n, n));
    for (int i = 0; i < 3; ++i) {
        float e[3], d[3], c[3];
        less(v + (i + 1) % 3 * 3, v + i * 3, e);
        less(p, v + i * 3, d);
        cross(e, d, c);
        if (dot(c, n) < -slack * all * std::sqrt(dot(e, e))) return false;
    }
    return true;
}

/// The closest places of the body's axis and a triangle.
Near nearest(const float low[3], float tall, const float v[9]) {
    Near near;
    for (int i = 0; i < 3; ++i) to_edge(low, tall, v + i * 3, v + (i + 1) % 3 * 3, near);
    float e1[3], e2[3], n[3];
    less(v + 3, v, e1);
    less(v + 6, v, e2);
    cross(e1, e2, n);
    const float nn = dot(n, n);
    if (!(nn > 1e-12f)) return near;
    // Over the inside of the triangle: an end of the axis, or where the axis goes through it.
    const auto inside = [&](const float p[3]) { return over_inside(p, v, n, 0.0f); };
    float end[3] = {low[0], low[1], low[2]}, d[3], foot[3];
    float off[2];
    for (int k = 0; k < 2; ++k) {
        end[2] = low[2] + (k ? tall : 0.0f);
        less(end, v, d);
        off[k] = dot(d, n);
        along(end, n, -off[k] / nn, foot);
        if (inside(foot)) near.take(end, foot);
    }
    if (off[0] * off[1] < 0.0f) {
        end[2] = low[2] + tall * off[0] / (off[0] - off[1]);
        if (inside(end)) near.take(end, end);
    }
    return near;
}

}  // namespace

MapWalker::MapWalker(const CollisionIndex* index, BodySize size) : index_(index), size_(size) {}

void MapWalker::feet(float out[3], float part) const {
    for (int k = 0; k < 3; ++k) out[k] = before_[k] + (at_[k] - before_[k]) * part;
    out[2] = -out[2];
}

void MapWalker::hang(const float at[3]) {
    mover_.stop();
    clock_.reset();
    air_ = true;
    jump_ = supported_ = hasSafe_ = swims_ = sinks_ = false;
    without_ = 0;
    lost_ = 0;
    at_[0] = at[0];
    at_[1] = at[1];
    at_[2] = -at[2];
    std::copy(at_, at_ + 3, before_);
}

bool MapWalker::stand(const float at[3]) {
    hang(at);
    if (!index_ || index_->empty()) return false;
    float lo[3], hi[3];
    index_->bounds(lo, hi);
    // What is below the place itself: in a cave its floor, not the land over it.
    std::optional<RayHit> hit;
    if (at[2] <= hi[2]) hit = index_->raycast(at, kDown, hi[2] - at[2] + 1.0f, kHitAll);
    if (!hit || hit->t > kNearFloor)
        if (const auto over = index_->raycast(at, kOver, kDipped, hit ? kHitTerrain : kHitAll)) hit = over;   // no cave's ceiling
    if (!hit) {
        const float top[3] = {at[0], at[1], lo[2] - 1.0f};
        hit = index_->raycast(top, kDown, hi[2] - lo[2] + 2.0f, kHitAll);
    }
    if (!hit) return false;
    at_[2] = -hit->point[2] + size_.gap;
    lift();
    carried();
    if (supported_) air_ = false;
    std::copy(at_, at_ + 3, before_);
    std::copy(at_, at_ + 3, safe_);
    hasSafe_ = true;
    return true;
}

// The triangles the body can touch on the way between two places.
void MapWalker::gather(const float from[3], const float to[3], float more) {
    const float r = size_.radius + size_.gap + more;
    const float lo[3] = {std::min(from[0], to[0]) - r, std::min(from[1], to[1]) - r, -(std::max(from[2], to[2]) + size_.height + size_.gap + more)};
    const float hi[3] = {std::max(from[0], to[0]) + r, std::max(from[1], to[1]) + r, -(std::min(from[2], to[2]) - size_.gap - more)};
    index_->triangles_in(lo, hi, found_);
}

void MapWalker::corners(uint32_t triangle, float v[9]) const {
    std::copy(index_->triangle(triangle), index_->triangle(triangle) + 9, v);
    for (int k = 2; k < 9; k += 3) v[k] = -v[k];
}

MapWalker::Touch MapWalker::touch(const float at[3], uint32_t triangle) const {
    float v[9];
    corners(triangle, v);
    const float low[3] = {at[0], at[1], at[2] + size_.radius}, tall = std::max(0.0f, size_.height - 2.0f * size_.radius);
    const Near near = nearest(low, tall, v);
    Touch t;
    const float far = std::sqrt(near.square);
    t.deep = size_.radius + size_.gap - far;
    if (t.deep <= 0.0f) return t;
    t.triangle = triangle;
    std::copy(near.wall, near.wall + 3, t.at);
    if (far > 1e-3f) {
        for (int k = 0; k < 3; ++k) t.normal[k] = (near.body[k] - near.wall[k]) / far;
        return t;
    }
    // The axis goes through it: out on the side the body came from.
    float e1[3], e2[3], d[3];
    less(v + 3, v, e1);
    less(v + 6, v, e2);
    cross(e1, e2, t.normal);
    const float l = std::sqrt(dot(t.normal, t.normal));
    less(before_, v, d);
    const float side = dot(d, t.normal) < 0.0f ? -1.0f : 1.0f;
    for (float& c : t.normal) c = l > 0.0f ? c * side / l : 0.0f;
    return t;
}

MapWalker::Touch MapWalker::deepest(const float at[3]) const {
    Touch worst;
    for (const uint32_t t : found_)
        if (const Touch now = touch(at, t); now.deep > worst.deep) worst = now;
    return worst;
}

// Is the thing with this triangle low enough to step on? Nothing of it may be in a box from the
// step height to the top of the head, somewhat wider than the body.
bool MapWalker::low(uint32_t triangle, const float at[3]) const {
    const float half = (size_.radius + kBoxMore) * kBoxShare;
    const float lo[3] = {at[0] - half, at[1] - half, -(at[2] + size_.height)}, hi[3] = {at[0] + half, at[1] + half, -(at[2] + size_.step)};
    std::vector<uint32_t> inside;
    index_->triangles_in(lo, hi, inside);
    const uint32_t thing = index_->thing(triangle);
    for (const uint32_t i : inside) {
        if (index_->thing(i) != thing) continue;
        // The triangle cut to the box.
        float in[9][3], out[9][3];
        int count = 3;
        const float* v = index_->triangle(i);
        std::copy(v, v + 9, &in[0][0]);
        for (int side = 0; side < 6 && count; ++side) {
            const int a = side / 2;
            const auto within = [&](const float p[3]) { return side % 2 ? hi[a] - p[a] : p[a] - lo[a]; };
            int kept = 0;
            for (int k = 0; k < count; ++k) {
                const float *p = in[k], *q = in[(k + 1) % count];
                const float dp = within(p), dq = within(q);
                if (dp > 0.0f) std::copy(p, p + 3, out[kept++]);
                if ((dp > 0.0f) == (dq > 0.0f)) continue;
                float e[3];
                less(q, p, e);
                along(p, e, dp / (dp - dq), out[kept++]);
            }
            count = kept;
            std::copy(&out[0][0], &out[0][0] + count * 3, &in[0][0]);
        }
        if (count) return false;
    }
    return true;
}

// How far up until it is off the thing it touches with its round bottom.
float MapWalker::over(const Touch& t, const float at[3]) const {
    const float r = size_.radius + size_.gap, dx = at[0] - t.at[0], dy = at[1] - t.at[1];
    return std::sqrt(std::max(0.0f, r * r - dx * dx - dy * dy)) - (at[2] + size_.radius - t.at[2]) + kTouch;
}

// Straight up until nothing is in the way. False under a ceiling.
bool MapWalker::lift() {
    for (int again = 0; again < kTries; ++again) {
        gather(at_, at_, size_.step);
        const Touch t = deepest(at_);
        if (t.deep <= kTouch) return true;
        if (t.normal[2] <= 0.0f) return false;
        at_[2] += std::max(kTouch, over(t, at_));
    }
    return false;
}

void MapWalker::border(const float lo[2], const float hi[2]) {
    for (int k = 0; k < 2; ++k) {
        lo_[k] = lo[k] + kSquare;
        hi_[k] = hi[k] - kSquare;
    }
}

// Nothing is between the middle of the body and where its middle would be at @p to.
bool MapWalker::clear(const float to[3]) const {
    const float from[3] = {at_[0], at_[1], -(at_[2] + 0.5f * size_.height)};
    float way[3] = {to[0] - at_[0], to[1] - at_[1], -(to[2] - at_[2])};
    const float far = std::sqrt(dot(way, way));
    if (far <= kTouch) return true;
    for (float& c : way) c /= far;
    return !index_->raycast(from, way, far, kHitAll);
}

// Put into something, for example hung beside a wall: out of it on the near side, before it moves.
// From a place too narrow for it that way can lead through a wall; then it goes up, if there it is free.
void MapWalker::loosen() {
    gather(at_, at_, size_.step);
    if (deepest(at_).deep <= kSqueezed) return;
    const auto free = [this](float to[3]) {
        for (int again = 0; again < kTries; ++again) {
            gather(to, to, size_.step);
            const Touch t = deepest(to);
            if (t.deep <= kTouch) return true;
            along(to, t.normal, t.deep, to);
        }
        return false;
    };
    float out[3] = {at_[0], at_[1], at_[2]};
    const bool found = free(out);
    if (!found || !clear(out)) {
        for (float up = 0.5f * size_.radius; up <= kUpToFree; up += 0.5f * size_.radius) {
            float to[3] = {at_[0], at_[1], at_[2] + up};
            if (!clear(to)) break;
            if (free(to) && clear(to)) {
                std::copy(to, to + 3, at_);
                return;
            }
        }
    }
    if (found) std::copy(out, out + 3, at_);
}

// Down onto what carries it: the sweep finds ground up to kSupport away.
void MapWalker::settle() {
    const float was = at_[2], allowed = std::max(kTouch, deepest(at_).deep);
    at_[2] -= kSupport;
    for (int again = 0; again < kTries; ++again) {
        const Touch t = deepest(at_);
        if (t.deep <= allowed) return;
        const float up = std::max(kTouch, over(t, at_));
        if (t.normal[2] <= 0.0f || at_[2] + up > was) break;
        at_[2] += up;
    }
    at_[2] = was;
}

// One short way, and out of what it touches. A steep side stops it, ground turns it.
void MapWalker::go(const float way[3], const FootInput& in) {
    const float from[3] = {at_[0], at_[1], at_[2]};
    float to[3];
    along(from, way, 1.0f, to);
    for (int k = 0; k < 2; ++k) {   // the border; who is beyond it already can only come back
        const float held = std::clamp(to[k], std::min(lo_[k], from[k]), std::max(hi_[k], from[k]));
        if (held != to[k]) mover_.speed[k] = 0.0f;
        to[k] = held;
    }
    gather(from, to, size_.step);
    const float allowed = std::max(kSqueezed, deepest(from).deep);
    const auto lose = [this](const float n[3]) {   // the speed into it
        const float into = dot(mover_.speed, n);
        if (into < 0.0f) along(mover_.speed, n, -into, mover_.speed);
    };
    const FootWish wish = foot_wish(in.forward, in.back, in.left, in.right, in.speed);
    const float a = wish.angle * 0.017453293f, c = std::cos(a), s = std::sin(a);
    const float asks[2] = {in.look[0] * c - in.look[1] * s, in.look[1] * c + in.look[0] * s};
    bool climbs = false;
    for (int again = 0; again < kTries; ++again) {
        const Touch t = deepest(to);
        if (t.deep <= kTouch) break;
        const float flat = std::hypot(t.normal[0], t.normal[1]);
        if (!walkable(t.normal[2]) && flat > 0.5f) {
            wall_ = true;
            std::copy(t.normal, t.normal + 3, side_);
        }
        if (walkable(t.normal[2])) {
            along(to, t.normal, t.deep, to);
            lose(t.normal);
            continue;
        }
        const bool ahead = wish.any && asks[0] * t.normal[0] + asks[1] * t.normal[1] < 0.0f;
        // Where it touches, not where it came from: a quick one is not that near to a wall yet.
        const float here[3] = {to[0], to[1], from[2]};
        if (ahead && t.at[2] < from[2] + size_.step && t.normal[2] >= 0.0f && low(t.triangle, here)) {
            // A step. The game makes a ramp of 45 degrees of it: half the way goes ahead. Ours
            // goes up as the round bottom rolls over the edge.
            if (!climbs)
                for (int k = 0; k < 2; ++k) to[k] = from[k] + (to[k] - from[k]) * 0.5f;
            climbs = true;
            to[2] += std::max(kTouch, over(t, to));
            mover_.speed[2] = std::max(0.0f, mover_.speed[2]);
            continue;
        }
        if (t.normal[2] > 0.0f && flat > 0.0f) {   // nobody is pushed up a steep side
            const float n[3] = {t.normal[0] / flat, t.normal[1] / flat, 0.0f};
            const float into = -((to[0] - from[0]) * n[0] + (to[1] - from[1]) * n[1]);
            lose(n);
            if (into > kTouch) {
                along(to, n, std::min(into, t.deep / flat), to);
                continue;
            }
        }
        along(to, t.normal, t.deep, to);
        lose(t.normal);
    }
    bool stays = deepest(to).deep > allowed;   // a corner too narrow for it
    for (int k = 0; k < 2; ++k) stays |= to[k] < std::min(lo_[k], from[k]) || to[k] > std::max(hi_[k], from[k]);   // pushed over the border
    if (!stays) std::copy(to, to + 3, at_);
    climbs_ = climbs_ || climbs;
}

// Does something carry it? The most upright of what is right under it.
void MapWalker::carried() {
    const float under[3] = {at_[0], at_[1], at_[2] - kSupport};
    gather(under, at_, 0.0f);
    touches_.clear();
    for (const uint32_t i : found_)
        if (const Touch t = touch(under, i); t.deep > 0.0f) touches_.push_back(t);
    // The rim of a triangle in the middle of a face is no edge: the face beside it is nearer.
    const auto no_edge = [this](const Touch& t) {
        for (const Touch& u : touches_) {
            if (u.deep <= t.deep + kTouch) continue;
            float v[9], e1[3], e2[3], n[3], d[3];
            corners(u.triangle, v);
            less(v + 3, v, e1);
            less(v + 6, v, e2);
            cross(e1, e2, n);
            less(t.at, v, d);
            if (std::fabs(dot(d, n)) <= kSame * std::sqrt(dot(n, n)) && over_inside(t.at, v, n, kSame)) return true;
        }
        return false;
    };
    float best = 0.0f;
    for (const Touch& t : touches_) {
        if (t.normal[2] <= best || no_edge(t)) continue;
        best = t.normal[2];
        if (walkable(best)) std::copy(t.normal, t.normal + 3, normal_);
    }
    supported_ = walkable(best);
}

float MapWalker::depth() const {
    if (!water_ || water_->empty()) return -kFar;
    const float p[3] = {at_[0], at_[1], -at_[2]};
    const float top = water_->surface(p);
    return top >= WaterBody::kNone ? -kFar : p[2] - top;
}

float MapWalker::height() const {
    float lo[3], hi[3];
    if (!index_ || index_->empty()) return kFar;
    index_->bounds(lo, hi);
    const float from[3] = {at_[0], at_[1], -at_[2] - size_.step};
    const auto hit = index_->raycast(from, kDown, std::max(0.0f, hi[2] - from[2]) + 1.0f, kHitAll);
    const float up = hit ? std::max(0.0f, at_[2] + hit->point[2]) : kFar;
    const float under = depth();
    return under > -kFar * 0.5f ? std::min(up, std::max(0.0f, -under)) : up;
}

bool MapWalker::put(const float at[3]) {
    gather(at, at, size_.step);
    if (deepest(at).deep > kSqueezed) return false;
    std::copy(at, at + 3, at_);
    std::copy(at, at + 3, before_);
    return true;
}

float MapWalker::headroom(float most) {
    if (!index_ || !(most > 0.0f)) return 0.0f;
    float to[3] = {at_[0], at_[1], at_[2] + most};
    gather(at_, to, 0.0f);
    const float allowed = std::max(kSqueezed, deepest(at_).deep), piece = 0.5f * size_.radius;
    float room = 0.0f;
    while (room < most) {
        const float next = std::min(most, room + piece);
        to[2] = at_[2] + next;
        if (deepest(to).deep > allowed) break;
        room = next;
    }
    return room;
}

// The way mover_ asks for, in pieces of half the radius: so it can't jump over a wall.
void MapWalker::sweep(const FootInput& in) {
    wall_ = false;
    climbs_ = false;
    const float* moved = mover_.moved;
    const int pieces = std::max(1, static_cast<int>(std::ceil(std::sqrt(dot(moved, moved)) / (0.5f * size_.radius))));
    float way[3], speed[3];
    for (int k = 0; k < 3; ++k) way[k] = moved[k] / static_cast<float>(pieces);
    for (int i = 0; i < pieces; ++i) {
        std::copy(mover_.speed, mover_.speed + 3, speed);
        go(way, in);
        // What it lost of its speed it also loses of the way that is left.
        for (int k = 0; k < 3; ++k) way[k] += (mover_.speed[k] - speed[k]) * clock_.step() / static_cast<float>(pieces);
    }
}

// Down onto ground up to @p most under it. False when there is none, then it stays where it is.
bool MapWalker::set_down(float most) {
    const float o[3] = {at_[0], at_[1], -(at_[2] + size_.step)};
    const auto hit = index_->raycast(o, kDown, size_.step + most, kHitAll);
    if (!hit || !walkable(-hit->normal[2])) return false;
    const float was = at_[2];
    at_[2] = -hit->point[2] + size_.gap;
    if (lift()) carried();
    if (!supported_) at_[2] = was;
    return supported_;
}

// In water: one rule as on foot, only slower to change, and under water in every direction.
void MapWalker::swim(const FootInput& in) {
    constexpr float dt = static_cast<float>(kFootStep);
    const float under = depth(), boost = std::max(1.0f, in.boost);
    const FootWish wish = foot_wish(in.forward, in.back, in.left, in.right, in.speed);
    const float a = wish.angle * 0.017453293f, c = std::cos(a), s = std::sin(a);
    const float want = wish.any ? in.speed * boost : 0.0f;
    float ask[3] = {(in.look[0] * c - in.look[1] * s) * want, (in.look[1] * c + in.look[0] * s) * want, 0.0f};
    const bool below = under > kFloats;
    if (below && in.forward != in.back && std::fabs(in.pitch) > 1.0f) {   // it goes where it looks
        const float p = in.pitch * 0.017453293f;
        ask[0] *= std::cos(p);
        ask[1] *= std::cos(p);
        ask[2] = want * std::sin(p) * (in.forward ? 1.0f : -1.0f);
        sinks_ = false;
    }
    if (in.down) ask[2] = -in.speed * boost, sinks_ = false;
    else if (in.up || sinks_) ask[2] = in.speed * boost;
    // At the surface it rises no higher, and without a key it comes up the last bit.
    const float rest = under - 0.5f * (kFloats + kFloatsHigh);
    if (ask[2] >= 0.0f && under < kFloats + 2.0f * kWades && (ask[2] > 0.0f || !below)) {
        ask[2] = std::min(std::max(ask[2], in.speed * 0.25f), rest / dt);
        if (!below) sinks_ = false;
    }
    float gap[3];
    less(ask, mover_.speed, gap);
    const float missing = std::sqrt(dot(gap, gap)), change = std::min(missing * kSwimGap, kSwimQuicker * boost * dt);
    if (missing > 0.01f) along(mover_.speed, gap, change / missing, mover_.speed);
    // The surface is a lid.
    if (const float most = std::max(0.0f, under - kFloatsHigh) / dt; mover_.speed[2] > most) mover_.speed[2] = most;
    for (int k = 0; k < 3; ++k) mover_.moved[k] = mover_.speed[k] * dt;
}

void MapWalker::one(const FootInput& in, WalkResult& result) {
    std::copy(at_, at_ + 3, before_);
    loosen();
    const float under = depth();
    if (swims_ ? under < kWades : under > (air_ ? kFloatsHigh : kFloats)) {
        swims_ = !swims_;
        if (swims_) {
            result.splashed = sinks_ = air_ && mover_.speed[2] < 0.0f;
            if (sinks_) mover_.speed[2] *= kSplash;
            supported_ = false;
        }
        air_ = !supported_;
    }
    if (swims_) {
        jump_ = false;
        swim(in);
        sweep(in);
        carried();
        without_ = 0;
        air_ = true;
        if (under_the_world()) return lost(result);   // the sea goes on below the ground of a map
        lost_ = 0;
        if (supported_ && depth() < kWades) swims_ = air_ = false;
        std::copy(at_, at_ + 3, safe_);
        hasSafe_ = true;
        return;
    }
    const bool jumps = jump_ && !air_;
    jump_ = false;
    if (jumps) {
        mover_.jump();
        air_ = true;
    }
    mover_.step(in, air_ ? Footing::Air : supported_ ? Footing::Ground : Footing::Edge, normal_);
    const float falls = -mover_.speed[2], flat = std::hypot(mover_.moved[0], mover_.moved[1]);
    sweep(in);

    carried();
    if (air_ && mover_.speed[2] > 1.0f) supported_ = false;   // on its way up
    // Ours: at the fast speed it would fly over every dip, so it is set down on the ground.
    if (!supported_ && !air_ && in.boost > 1.0f && !climbs_) set_down(size_.step + 1.2f * flat);
    rest(result, falls, false);
}

// What carries it now, or how long nothing has.
void MapWalker::rest(WalkResult& result, float falls, bool afloat) {
    if (supported_ || climbs_) {
        if (air_ && supported_) result.landed = std::max(result.landed, falls);
        if (supported_) {
            air_ = false;
            settle();
        }
        without_ = 0;
        lost_ = 0;
        std::copy(at_, at_ + 3, safe_);
        hasSafe_ = true;
        return;
    }
    if (!air_ && ++without_ > kWithout) {
        air_ = true;
        without_ = 0;
    }

    // One that flies may cross a gap, but not go on under the ground.
    if ((!afloat && depth() < -kFar * 0.5f && !ground_under()) || under_the_world()) lost(result);
    else lost_ = 0;
}

bool MapWalker::ground_under() const {
    float lo[3], hi[3];
    index_->bounds(lo, hi);
    const float from[3] = {at_[0], at_[1], -at_[2] - size_.step};
    return index_->raycast(from, kDown, std::max(0.0f, hi[2] - from[2]) + 1.0f, kHitAll).has_value();
}

// Beside a hole or the last square of the ground it can fall and come out below: nothing under it, the ground over it.
bool MapWalker::under_the_world() const {
    float lo[3], hi[3];
    index_->bounds(lo, hi);
    const float from[3] = {at_[0], at_[1], -at_[2] - size_.step};
    if (from[2] > hi[2] && !swims_) return true;
    return index_->raycast(from, kOver, from[2] - lo[2] + 1.0f, kHitTerrain).has_value() && !ground_under();
}

// It is over no ground. For a while that is a gap; then it goes back to where it last stood.
void MapWalker::lost(WalkResult& result) {
    lost_ += clock_.step();
    if (lost_ < kLost) return;
    lost_ = 0;
    if (!hasSafe_) {
        result.gaveUp = true;
        return;
    }
    mover_.stop();
    std::copy(safe_, safe_ + 3, at_);
    std::copy(safe_, safe_ + 3, before_);
    air_ = false;
    without_ = 0;
    carried();
    result.recovered = true;
}

WalkResult MapWalker::push(const Push& p) {
    WalkResult result;
    if (!index_) return result;
    std::copy(at_, at_ + 3, before_);
    loosen();
    jump_ = swims_ = sinks_ = false;
    air_ = !p.grounded;
    FootInput in;
    const float flat = std::hypot(p.way[0], p.way[1]), fast = std::hypot(p.speed[0], p.speed[1]);
    in.forward = flat > 1e-4f;
    if (in.forward) in.look[0] = p.way[0] / flat, in.look[1] = p.way[1] / flat;
    std::copy(p.speed, p.speed + 3, mover_.speed);
    std::copy(p.way, p.way + 3, mover_.moved);
    float steep = 1.0f;   // on the ground: how much of the way goes over the map
    if (p.grounded && supported_ && in.forward) {
        const float rise = -(normal_[0] * in.look[0] + normal_[1] * in.look[1]) / std::max(normal_[2], 0.05f);
        steep = 1.0f / std::sqrt(1.0f + rise * rise);
        for (int k = 0; k < 2; ++k) mover_.moved[k] *= steep, mover_.speed[k] *= steep;
        mover_.moved[2] = flat * steep * rise;
        mover_.speed[2] = fast * steep * rise;
    }
    const float falls = -p.speed[2];
    sweep(in);
    carried();
    if (!p.grounded && p.speed[2] > 1.0f) supported_ = false;
    // Ours: ground that bends down no more than about 20 degrees holds a mount at any speed.
    if (p.grounded && !supported_ && !climbs_) set_down(size_.step * 0.5f + 0.36f * flat);
    rest(result, falls, p.afloat);
    if (!result.recovered)
        for (int k = 0; k < 2; ++k) mover_.speed[k] /= steep;
    result.grounded = grounded() || climbs_;
    result.wall = wall_;
    std::copy(side_, side_ + 3, result.side);
    return result;
}

WalkResult MapWalker::once(const FootInput& in) {
    WalkResult result;
    if (!index_) return result;
    one(in, result);
    result.grounded = grounded();
    result.wall = wall_;
    std::copy(side_, side_ + 3, result.side);
    return result;
}

WalkResult MapWalker::step(const FootInput& in, double seconds) {
    WalkResult result;
    if (!index_) return result;
    for (int due = clock_.add(seconds); due > 0; --due) one(in, result);
    result.grounded = grounded();
    return result;
}

}  // namespace castlemist::world
