/// @file
/// @brief The client's streaks (streak.h).

#include "castlemist/fxsim/streak.h"

#include <algorithm>
#include <cmath>

namespace castlemist::fxsim {

namespace {

constexpr float kLongestStep = 0.1f;     // the client's
constexpr float kJump = 1000;            // further than this in one step it is somewhere else, not on its way (the same)

// File flags of a streak.
constexpr uint32_t kRing = 0x1;          // its last anchor is its first
constexpr uint32_t kByAge = 0x2;         // the picture goes with the age of a row, and the head does not fade
constexpr uint32_t kGather = 0x10;       // the points of a group draw together as they age
// Of an anchor.
constexpr uint32_t kLastOfGroup = 0x1;
constexpr uint32_t kFacesEye = 0x2;      // the pair this one starts turns to the eye
constexpr uint32_t kTwoColours = 0x4;    // from the first colour to the second, else the first only

fx::Vec3 add(fx::Vec3 a, fx::Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
fx::Vec3 sub(fx::Vec3 a, fx::Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
fx::Vec3 mul(fx::Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float length(fx::Vec3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
bool finite(fx::Vec3 a) { return std::isfinite(a.x + a.y + a.z); }
fx::Vec3 cross(fx::Vec3 a, fx::Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

/// A stored colour (bytes B, G, R, A) as RGBA 0..1.
void unpack(uint32_t c, float out[4]) {
    out[0] = float(c >> 16 & 0xff) / 255;
    out[1] = float(c >> 8 & 0xff) / 255;
    out[2] = float(c & 0xff) / 255;
    out[3] = float(c >> 24) / 255;
}

/// The way from a to b, leaving with the step that led to a: a swing stays round between two pictures.
fx::Vec3 on_the_way(fx::Vec3 before, fx::Vec3 a, fx::Vec3 b, float t) {
    const fx::Vec3 leave = sub(a, before), arrive = sub(b, a);
    const float t2 = t * t, t3 = t2 * t;
    const float h0 = 2 * t3 - 3 * t2 + 1, h1 = t3 - 2 * t2 + t, h2 = -2 * t3 + 3 * t2, h3 = t3 - t2;
    return add(add(mul(a, h0), mul(leave, h1)), add(mul(b, h2), mul(arrive, h3)));
}

bool sane(const StreakCPU& s) {
    float sum = s.spawnDist + s.texScale;
    for (int k = 0; k < 3; ++k) sum += s.velocity[k] + s.acceleration[k];
    return std::isfinite(sum);
}

}  // namespace

Streaks::Streaks(const ModelPreview& model) {
    for (const StreakCPU& s : model.streaks) {
        if (s.materialIndex >= model.materials.size() || !sane(s)) continue;
        Run r;
        r.s = s;
        for (const uint32_t i : s.anchorIndices)
            if (i < model.streakAnchors.size()) r.anchors.push_back(model.streakAnchors[i]);
        const bool good = std::all_of(r.anchors.begin(), r.anchors.end(), [](const StreakAnchorCPU& a) {
            return std::isfinite(a.falloff + a.lifetime + a.texV);
        });
        if (r.anchors.size() < 2 || !good) continue;
        r.now.resize(r.anchors.size());
        r.shown.assign(r.anchors.size(), true);
        runs_.push_back(std::move(r));
    }
}

void Streaks::set_joints(const std::vector<castlemist::granny::PoseXform>& world, const std::array<float, 16>& at) {
    if (runs_.empty()) return;
    const float size = std::cbrt(std::fabs(at[0] * (at[5] * at[10] - at[6] * at[9]) - at[4] * (at[1] * at[10] - at[2] * at[9]) +
                                           at[8] * (at[1] * at[6] - at[2] * at[5])));
    scale_ = std::isfinite(size) ? size : 1.f;
    for (Run& r : runs_)
        for (size_t i = 0; i < r.anchors.size(); ++i) {
            const int j = r.anchors[i].boneJoint >= 0 ? r.anchors[i].boneJoint : r.s.boneJoint;
            fx::Vec3 p{};
            if (j >= 0 && size_t(j) < world.size()) p = {world[size_t(j)].pos[0], world[size_t(j)].pos[1], world[size_t(j)].pos[2]};
            const fx::Vec3 to{at[0] * p.x + at[4] * p.y + at[8] * p.z + at[12], at[1] * p.x + at[5] * p.y + at[9] * p.z + at[13],
                              at[2] * p.x + at[6] * p.y + at[10] * p.z + at[14]};
            if (finite(to)) r.now[i] = to;
        }
}

void Streaks::set_hidden(const std::function<bool(uint64_t)>& hidden) {
    for (Run& r : runs_) {
        r.hidden = hidden(r.s.bone);
        for (size_t i = 0; i < r.anchors.size(); ++i) r.shown[i] = !r.anchors[i].bone || !hidden(r.anchors[i].bone);
    }
}

/// The row that was due when `back` of this step was still to go.
Streaks::Row Streaks::row_at(const Run& r, float back, float travel, float dt) const {
    Row row;
    row.laid = r.travelled + travel * (1 - back);
    row.u = r.s.flags & kByAge || !(r.s.texScale * scale_ > 0) ? 0.f : r.u - travel * (1 - back) / (r.s.texScale * scale_);
    for (size_t i = 0; i < r.anchors.size(); ++i) {
        Point p;
        p.pos = back > 0 ? on_the_way(r.before[i], r.last[i], r.now[i], 1 - back) : r.now[i];
        p.life = r.anchors[i].lifetime - dt * back;
        p.shown = r.shown[i];
        row.points.push_back(p);
    }
    if (r.s.flags & kRing) row.points.back() = row.points.front();
    return row;
}

void Streaks::step(float dt) {
    if (!(dt > 0)) return;
    dt = std::min(dt, kLongestStep);
    for (Run& r : runs_) {
        // What lies there drifts and dies out.
        const fx::Vec3 drift{r.s.velocity[0] * dt, r.s.velocity[1] * dt, r.s.velocity[2] * dt};
        const fx::Vec3 pull{r.s.acceleration[0] * dt, r.s.acceleration[1] * dt, r.s.acceleration[2] * dt};
        for (Row& row : r.rows)
            for (Point& p : row.points) {
                p.life -= dt;
                p.vel = add(p.vel, pull);
                p.pos = add(add(p.pos, mul(p.vel, dt)), drift);
            }
        size_t gone = 0;   // from the oldest on; one dead row stays as the end of the band
        const auto dead = [](const Row& row) { return std::all_of(row.points.begin(), row.points.end(), [](const Point& p) { return p.life <= 0; }); };
        while (gone < r.rows.size() && dead(r.rows[gone])) ++gone;
        if (gone == r.rows.size()) r.rows.clear();
        else if (gone > 1) r.rows.erase(r.rows.begin(), r.rows.begin() + std::ptrdiff_t(gone - 1));

        if (!r.placed) r.last = r.before = r.now, r.placed = true;
        float travel = 0;
        for (size_t i = 0; i < r.now.size(); ++i)
            if (r.shown[i]) travel = std::max(travel, length(sub(r.now[i], r.last[i])));
        const bool jumped = travel > kJump * scale_;
        if (jumped) r.last = r.before = r.now, travel = 0;
        if ((r.hidden || jumped) && r.running) r.running = false;       // the band ends with its last row
        const float apart = r.s.spawnDist * scale_;
        if (!r.hidden && !r.running) {
            Row row = row_at(r, 0, 0, dt);
            row.first = true;
            row.laid = r.travelled + travel, row.u = r.u;
            r.rows.push_back(std::move(row));
            r.running = true;
            r.left = 0;
            travel += length(drift);
        } else if (r.running && apart > 0) {
            travel += length(drift);
            r.left += travel;
            while (r.left > 1e-6f && travel > 0 && r.rows.size() < kMaxRows) {
                r.rows.push_back(row_at(r, std::clamp(r.left / travel, 0.f, 1.f), travel, dt));
                r.left -= apart;
            }
            if (r.rows.size() >= kMaxRows) r.left = std::min(r.left, 0.f);
        }
        if (!(r.s.flags & kByAge) && r.s.texScale * scale_ > 0) r.u -= travel / (r.s.texScale * scale_);
        r.travelled += travel;
        r.before = r.last;
        r.last = r.now;
    }
}

void Streaks::drift(fx::Vec3 by) {
    if (!finite(by)) return;
    for (Run& r : runs_) {
        for (Row& row : r.rows)
            for (Point& p : row.points) p.pos = add(p.pos, by);
        for (fx::Vec3& p : r.last) p = add(p, by);   // so its own way over the ground counts
        for (fx::Vec3& p : r.before) p = add(p, by);
    }
}

size_t Streaks::segments() const {
    size_t n = 0;
    for (const Run& r : runs_) n += r.rows.size() * (r.anchors.size() - 1);
    return n;
}

void Streaks::ribbons(fx::Vec3 toEye, const std::function<void(uint32_t, const std::vector<BoltCorner>&)>& out) const {
    std::vector<BoltCorner> corners;
    for (const Run& r : runs_) {
        if (r.rows.empty()) continue;
        corners.clear();
        const size_t n = r.anchors.size();
        Row head;
        if (r.running) head = row_at(r, 0, 0, 0), head.laid = r.travelled, head.u = r.u;
        const size_t rows = r.rows.size() + (r.running ? 1 : 0);
        const auto row = [&](size_t i) -> const Row& { return i < r.rows.size() ? r.rows[i] : head; };
        const float fade = 2 * r.s.spawnDist * scale_;
        const auto corner = [&](size_t i, size_t a) {
            const Row& w = row(i);
            const Point& p = w.points[a];
            const StreakAnchorCPU& an = r.anchors[a];
            const float share = an.lifetime > 0 ? std::clamp(p.life / an.lifetime, 0.f, 1.f) : 0.f;
            const float rest = std::clamp(std::pow(share, std::max(an.falloff, 0.f)), 0.f, 1.f) * (share > 0 ? 1.f : 0.f);
            BoltCorner c;
            c.pos = p.pos;
            if (r.s.flags & kGather) {
                size_t from = a, to = a;
                while (from > 0 && !(r.anchors[from - 1].flags & kLastOfGroup)) --from;
                while (to + 1 < n && !(r.anchors[to].flags & kLastOfGroup)) ++to;
                fx::Vec3 mid{};
                for (size_t k = from; k <= to; ++k) mid = add(mid, w.points[k].pos);
                mid = mul(mid, 1.f / float(to - from + 1));
                c.pos = add(mid, mul(sub(p.pos, mid), share));
            }
            c.u = r.s.flags & kByAge ? 1 - share : w.u;
            c.v = an.texV;
            float first[4], second[4];
            unpack(an.colorStart, first);
            unpack(an.flags & kTwoColours ? an.colorEnd : an.colorStart, second);
            for (int k = 0; k < 4; ++k) c.colour[k] = second[k] + (first[k] - second[k]) * rest;
            float seen = p.shown && !w.first && i > 0 ? rest : 0.f;
            if (!(r.s.flags & kByAge) && r.running && fade > 0) seen = std::min(seen, std::clamp((r.travelled - w.laid) / fade, 0.f, 1.f));
            c.colour[3] *= seen;
            return c;
        };
        for (size_t i = 1; i < rows; ++i) {
            if (row(i).first) continue;
            for (size_t a = 0; a + 1 < n; ++a) {
                if (r.anchors[a].flags & kLastOfGroup) continue;
                BoltCorner q[4] = {corner(i - 1, a), corner(i - 1, a + 1), corner(i, a + 1), corner(i, a)};
                if (r.anchors[a].flags & kFacesEye) {
                    const fx::Vec3 m0 = mul(add(q[0].pos, q[1].pos), 0.5f), m1 = mul(add(q[3].pos, q[2].pos), 0.5f);
                    const auto spread = [&](BoltCorner& one, BoltCorner& other, fx::Vec3 mid, fx::Vec3 along) {
                        const float half = length(sub(other.pos, one.pos)) / 2;
                        const fx::Vec3 side = cross(along, toEye);
                        const float l = length(side);
                        if (!(l > 1e-6f)) return;
                        one.pos = sub(mid, mul(side, half / l));
                        other.pos = add(mid, mul(side, half / l));
                    };
                    // Across the way through the row, so two quads that share a row share its corners.
                    const auto middle = [&](size_t k) { return mul(add(corner(k, a).pos, corner(k, a + 1).pos), 0.5f); };
                    const fx::Vec3 in = i >= 2 && !row(i - 1).first ? middle(i - 2) : m0;
                    const fx::Vec3 on = i + 1 < rows && !row(i + 1).first ? middle(i + 1) : m1;
                    spread(q[0], q[1], m0, sub(m1, in));
                    spread(q[3], q[2], m1, sub(on, m0));
                }
                if (q[0].colour[3] <= 0 && q[1].colour[3] <= 0 && q[2].colour[3] <= 0 && q[3].colour[3] <= 0) continue;
                if (!finite(q[0].pos) || !finite(q[1].pos) || !finite(q[2].pos) || !finite(q[3].pos)) continue;
                for (const int k : {0, 1, 2, 0, 2, 3}) corners.push_back(q[k]);
            }
        }
        if (!corners.empty()) out(r.s.materialIndex, corners);
    }
}

}  // namespace castlemist::fxsim
