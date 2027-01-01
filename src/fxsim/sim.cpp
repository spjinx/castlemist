/// @file
/// @brief The reference particle sim (see sim.h). Spawn rules: GrCloud.cpp as read
///        (docs/research/gw2-particle-system.md, 2026-07-15 .. 2026-10-28).

#include "castlemist/fxsim/sim.h"

#include <algorithm>
#include <cmath>

namespace castlemist::fxsim {

namespace {

fx::Range rng2(const float p[2]) { return fx::Range::from_min_max(p[0], p[1]); }

// Spawn offset by file spawnShape (table 0x141ee8e00, 2026-10-22 amendment). The shapes are
// read; the exact distributions inside them are not (approximation).
fx::Vec3 shape_offset(const ParticleEmitterCPU& e, fx::Rng& r) {
    const float lo = e.spawnRadius[0], hi = e.spawnRadius[1];
    constexpr float kTwoPi = 6.2831853f;
    switch (e.spawnShape) {
        case 0: {   // disc, radius min..max
            const float a = r.u01() * kTwoPi, rad = fx::sample(rng2(e.spawnRadius), r);
            return {std::cos(a) * rad, std::sin(a) * rad, 0};
        }
        case 1:     // line along X: max long, min thick
            return {(r.u01() * 2 - 1) * hi, (r.u01() * 2 - 1) * lo, 0};
        case 3:     // flat rectangle, half-sizes max x min
            return {(r.u01() * 2 - 1) * hi, (r.u01() * 2 - 1) * lo, 0};
        case 4: {   // sphere, radius min..max
            const float z = r.u01() * 2 - 1, a = r.u01() * kTwoPi, s = std::sqrt(std::max(0.0f, 1 - z * z));
            const float rad = fx::sample(rng2(e.spawnRadius), r);
            return {std::cos(a) * s * rad, std::sin(a) * s * rad, z * rad};
        }
        case 5: {   // cylinder: a ring at min, up to max high
            const float a = r.u01() * kTwoPi;
            return {std::cos(a) * lo, std::sin(a) * lo, r.u01() * hi};
        }
        default:    // 2 / 6 mesh surface and mesh: at the emitter (approximation)
            return {};
    }
}

fx::Vec3 xform_point(const float m[12], fx::Vec3 p) {
    return {m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3], m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7],
            m[8] * p.x + m[9] * p.y + m[10] * p.z + m[11]};
}
fx::Vec3 xform_dir(const float m[12], fx::Vec3 d) {
    return {m[0] * d.x + m[1] * d.y + m[2] * d.z, m[4] * d.x + m[5] * d.y + m[6] * d.z,
            m[8] * d.x + m[9] * d.y + m[10] * d.z};
}

// A direction or offset through a joint's bind-pose rotation and scale (EmitterIn::joint).
fx::Vec3 joint_dir(const float m[9], fx::Vec3 d) {
    return {m[0] * d.x + m[1] * d.y + m[2] * d.z, m[3] * d.x + m[4] * d.y + m[5] * d.z,
            m[6] * d.x + m[7] * d.y + m[8] * d.z};
}

}  // namespace

namespace {
/// The inverse of a row-major 3x3; false when it has none (a flat matrix).
bool inverse(const float a[9], float inv[9], double flat = 1e-12) {
    const double det = double(a[0]) * (double(a[4]) * a[8] - double(a[5]) * a[7]) -
                       double(a[1]) * (double(a[3]) * a[8] - double(a[5]) * a[6]) +
                       double(a[2]) * (double(a[3]) * a[7] - double(a[4]) * a[6]);
    if (!std::isfinite(det) || std::fabs(det) <= flat) return false;
    const double d = 1.0 / det;
    inv[0] = float((double(a[4]) * a[8] - double(a[5]) * a[7]) * d);
    inv[1] = float((double(a[2]) * a[7] - double(a[1]) * a[8]) * d);
    inv[2] = float((double(a[1]) * a[5] - double(a[2]) * a[4]) * d);
    inv[3] = float((double(a[5]) * a[6] - double(a[3]) * a[8]) * d);
    inv[4] = float((double(a[0]) * a[8] - double(a[2]) * a[6]) * d);
    inv[5] = float((double(a[2]) * a[3] - double(a[0]) * a[5]) * d);
    inv[6] = float((double(a[3]) * a[7] - double(a[4]) * a[6]) * d);
    inv[7] = float((double(a[1]) * a[6] - double(a[0]) * a[7]) * d);
    inv[8] = float((double(a[0]) * a[4] - double(a[1]) * a[3]) * d);
    return true;
}

void product(const float a[9], const float b[9], float out[9]) {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) out[r * 3 + c] = a[r * 3] * b[c] + a[r * 3 + 1] * b[3 + c] + a[r * 3 + 2] * b[6 + c];
}

/// joint x the emitter's own transform.
void emitter_matrix(const float joint[9], const ParticleEmitterCPU& e, float out[9]) {
    const float* t = e.transform;
    const float own[9] = {t[0], t[1], t[2], t[4], t[5], t[6], t[8], t[9], t[10]};
    if (e.hasTransform) product(joint, own, out);
    else std::copy_n(joint, 9, out);
}

/// The client's factor for a cloud's velocity and acceleration, and for a sprite's size: the length of the first row of the
/// emitter's matrix, that is of the emitter's space in the world (0x140ac9f10). One that is not finite: 1.
float pull_scale(const float m[9]) {
    const float l = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
    return std::isfinite(l) ? l : 1.0f;
}

/// Where the client takes a matrix for flat and works without its inverse (0x1409cbf40).
constexpr double kFlat = 1e-16;

/// The emitter's matrix makes its particles larger. Under file flags 0x4 the client has another matrix do it, where the
/// particles are drawn; for emitted meshes nothing does (0x140ac9f10).
bool sized(const ParticleEmitterCPU& e) { return !(e.flags & 0x4) && !e.hasMesh; }

/// Its particles start with a share of its own speed.
bool shares(const ParticleEmitterCPU& e) { return e.extra.velocityInherit[0] != 0 || e.extra.velocityInherit[1] != 0; }

float length(fx::Vec3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

/// An emitter that goes further than this in one step was put there: the client's own bound for streaks.
constexpr float kPutThere = 1000;
/// Its speed is measured over at least this long: a shorter step only shows how rough its place is.
constexpr float kShortest = 1e-3f;
/// A step that is this many times faster than the last is a jump inside a clip, unless the next is as fast. Ours, not the client's.
constexpr float kJerk = 3, kSlow = 100;
}  // namespace

float spawn_factor(const ParticleEmitterCPU& e, float speed) {
    const float *at = e.spawnWindSpeed, *times = e.spawnWindEmit;
    float t = speed > at[1] ? 1.0f : 0.0f;
    if (at[0] != at[1]) t = std::clamp((speed - at[0]) / (at[1] - at[0]), 0.0f, 1.0f);
    const float f = times[0] + (times[1] - times[0]) * t;
    return f > 0 && std::isfinite(f) ? f : 0.0f;
}

fx::Vec3 wind_pull(fx::Vec3 way, float force, fx::Vec3 vel) {
    fx::Vec3 less;
    if (std::fabs(vel.x) > 1e-4f || std::fabs(vel.y) > 1e-4f || std::fabs(vel.z) > 1e-4f) {
        const float t = (way.x * vel.x + way.y * vel.y + way.z * vel.z) / (vel.x * vel.x + vel.y * vel.y + vel.z * vel.z);
        less = {vel.x * t, vel.y * t, vel.z * t};
        if (!(less.x * less.x + less.y * less.y + less.z * less.z < force * force)) return {};
    }
    return {way.x * force - less.x, way.y * force - less.y, way.z * force - less.z};
}

Came ClipWay::at(int64_t clip, double seconds, double on) {
    constexpr double kAway = 0.25;   // a view that did not draw for so long does not go on where it was
    const bool known = known_, same = clip == clip_;
    const double was = seconds_;
    known_ = true, clip_ = clip, seconds_ = seconds;
    if (!known || !(on >= 0) || on > kAway) return Came::Put;
    if (same && seconds == was) return Came::Moving;   // it stands
    if (on <= 0) return Came::Put;                     // dragged, or stepped by hand
    if (!same || seconds < was) return Came::Again;
    return seconds - was <= 3 * on + 0.01 ? Came::Moving : Came::Put;
}

const ParticleCloudCPU* Sim::pulling(size_t ei) const {
    const EmitterIn& in = in_.emitters[ei];
    // File flags 0x2: the cloud's velocity and acceleration do not move these (read in the client, 2026-12-31). The eyes
    // of Reaper's Shroud (1009838) share a cloud that falls with the snow around the body: with it they lie in the ground.
    if ((in.e.flags & 0x2) || in.cloud < 0 || static_cast<size_t>(in.cloud) >= in_.clouds.size()) return nullptr;
    const ParticleCloudCPU& c = in_.clouds[static_cast<size_t>(in.cloud)];
    for (int k = 0; k < 3; ++k)
        if (c.velocity[k] != 0 || c.acceleration[k] != 0) return &c;
    return nullptr;
}

std::vector<Sim::Turned> Sim::turned(const float world[9]) const {
    std::vector<Turned> more;
    float back[9];
    if (!inverse(world, back, kFlat)) return more;
    // What the placement itself does to every length, the sprites' too.
    const float whole = static_cast<float>(1 / std::cbrt(std::fabs(double(back[0]) * (double(back[4]) * back[8] - double(back[5]) * back[7]) -
                                                                   double(back[1]) * (double(back[3]) * back[8] - double(back[5]) * back[6]) +
                                                                   double(back[2]) * (double(back[3]) * back[7] - double(back[4]) * back[6]))));
    for (size_t i = 0; i < in_.emitters.size(); ++i) {
        const ParticleCloudCPU* c = pulling(i);
        const ParticleEmitterCPU& e = in_.emitters[i].e;
        const bool blows = e.windInfluence && blown_.any();
        if (!c && !sized(e) && !blows) continue;
        float here[9], there[9], inv[9];
        emitter_matrix(joints_[i].lin, e, here);
        product(world, here, there);
        const float a = pull_scale(here), b = pull_scale(there);
        Turned m;
        if (sized(e) && a > 0) {
            m.size = b / (a * whole);
            if (!(std::fabs(m.size - 1) > 1e-3f) || !std::isfinite(m.size)) m.size = 1;
        }
        // A flat matrix has no way back from the world: the pull then stays in the emitter's own axes.
        const bool flat = (e.flags & 0x4) && !inverse(here, inv, kFlat);
        const auto turn = [&](const float v[3]) {
            const fx::Vec3 it{v[0], v[1], v[2]};
            const fx::Vec3 p = flat ? joint_dir(here, it) : it, q = flat ? p : joint_dir(back, it);
            return fx::Vec3{q.x * b - p.x * a, q.y * b - p.y * a, q.z * b - p.z * a};
        };
        const auto much = [&](const float v[3], fx::Vec3 d) {
            const float size = (std::fabs(v[0]) + std::fabs(v[1]) + std::fabs(v[2])) * a;
            return std::fabs(d.x) + std::fabs(d.y) + std::fabs(d.z) > 1e-3f * size;
        };
        if (c) {
            m.push = turn(c->velocity), m.pull = turn(c->acceleration);
            m.on = (much(c->velocity, m.push) || much(c->acceleration, m.pull)) &&
                   std::isfinite(m.push.x + m.push.y + m.push.z + m.pull.x + m.pull.y + m.pull.z);
        }
        if (blows) {
            // What is kept in its bone's space goes there and back, so the world's way stays. Only the level part of it
            // (kLevelWind) is by the emitter's own axes then, and a flat matrix takes the wind for one along them.
            const bool level = (e.flags & 0x4) && (e.flags & kLevelWind);
            m.blows = true;
            if (flat) std::copy_n(here, 9, m.blow);
            else if (level) product(inv, back, m.blow);
            else std::copy_n(back, 9, m.blow);
            if (level) {
                if (flat) m.blow[2] = m.blow[5] = m.blow[8] = 0;
                else {
                    float some[9];
                    std::copy_n(m.blow, 6, some);
                    some[6] = some[7] = some[8] = 0;
                    product(here, some, m.blow);
                }
            }
        }
        if (!m.on && m.size == 1 && !blows) continue;
        more.resize(in_.emitters.size());
        more[i] = m;
    }
    return more;
}

Sim::Sim(SimInput in, uint32_t seed, bool collectStats) : in_(std::move(in)), collect_(collectStats) {
    for (size_t i = 0; i < in_.emitters.size(); ++i)
        rng_.push_back(fx::Rng{seed ^ static_cast<uint32_t>(i * 0x9e3779b9u)});
    acc_.assign(in_.emitters.size(), 0.0f);
    rate_.assign(in_.emitters.size(), 1.0f);
    mover_.assign(in_.emitters.size(), -1);
    joints_.resize(in_.emitters.size());
    reset_joints();
    home_ = joints_;
    carry_.assign(in_.emitters.size(), Carry{});
    for (size_t i = 0; i < home_.size(); ++i) {
        if (!(in_.emitters[i].e.flags & 0x4)) continue;
        // A bone flat at rest (scaled to nothing until a clip opens it) has no way back from the
        // bind pose: its particles are simulated unturned and unscaled instead.
        if (float inv[9]; !inverse(home_[i].lin, inv)) {
            const float unit[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
            std::copy_n(unit, 9, home_[i].lin);
            home_[i].scale = 1;
        }
        set_carry(i);
    }
    burstFired_.assign(in_.emitters.size(), false);
    missed_.assign(in_.emitters.size(), false);
    if (std::any_of(in_.emitters.begin(), in_.emitters.end(), [](const EmitterIn& e) { return e.e.windInfluence != 0; }))
        gusts_.resize(in_.emitters.size());
    for (size_t i = 0; i < in_.emitters.size(); ++i) {
        const ParticleEmitterCPU& e = in_.emitters[i].e;
        fed_ = fed_ || (e.emitterFlags & (kWindFed | kSpeedFed));
        if (!shares(e) && !(e.emitterFlags & kSpeedFed)) continue;
        mover_[i] = static_cast<int>(movers_.size());
        movers_.push_back({i});
    }
    acc2_.resize(in_.emitters.size());
    stats_.emitters.resize(in_.emitters.size());
}

void Sim::drift(fx::Vec3 by) {
    if (!std::isfinite(by.x + by.y + by.z)) return;
    const auto move = [&](std::vector<Particle>& ps) {
        for (Particle& p : ps) {
            if (in_.emitters[p.emitter].e.flags & 0x4) continue;
            p.pos.x += by.x, p.pos.y += by.y, p.pos.z += by.z;
        }
    };
    move(frame_.particles);
    if (carried_) move(held_);
    passed_.x += by.x, passed_.y += by.y, passed_.z += by.z;
}

fx::Vec3 Sim::place(size_t ei) const {
    const Joint& at = joints_[ei];
    const ParticleEmitterCPU& e = in_.emitters[ei].e;
    const fx::Vec3 own = e.hasTransform ? joint_dir(at.lin, {e.transform[3], e.transform[7], e.transform[11]}) : fx::Vec3{};
    return {at.origin.x + own.x, at.origin.y + own.y, at.origin.z + own.z};
}

// The client keeps where an emitter was and takes its way since then by the time of the frame, also while it is off
// (0x140acc3f0). It has no guard against a body that is put elsewhere, and its first frame counts the way from the bare
// bone to the emitter as moved: neither is done here.
void Sim::follow(Came came, float over) {
    if (movers_.empty()) return;
    since_ += over;
    if (came == Came::Moving && since_ < kShortest) return;
    const float per = 1.0f / std::max(since_, kShortest);
    for (Mover& m : movers_) {
        const fx::Vec3 now = place(m.emitter);
        const fx::Vec3 way{now.x - m.was.x - passed_.x, now.y - m.was.y - passed_.y, now.z - m.was.z - passed_.z};
        const float far_off = length(way);
        m.was = now;
        if (came == Came::Again && m.known) continue;
        if (came != Came::Moving || !m.known || !(far_off <= kPutThere)) {
            m.speed = m.measured = {};
        } else {
            const bool jerk = far_off * per > kJerk * std::max(length(m.measured), kSlow);
            m.measured = {way.x * per, way.y * per, way.z * per};
            if (!jerk) m.speed = m.measured;
        }
        m.known = true;
    }
    passed_ = {};
    since_ = 0;
}

// The client takes both new each frame and multiplies the time it gives the emitter by the factor (0x140ac9f10): so it is
// the rate that changes, not how many come at once.
void Sim::feed() {
    filling_ = false;
    if (!live_ || !fed_) return;
    bool silent = false;
    for (size_t i = 0; i < in_.emitters.size(); ++i) {
        const EmitterIn& in = in_.emitters[i];
        const uint32_t f = in.e.emitterFlags;
        if (f & (kWindFed | kSpeedFed)) {
            const float own = (f & kSpeedFed) ? length(movers_[static_cast<size_t>(mover_[i])].speed) * size_ : 0.0f;
            rate_[i] = spawn_factor(in.e, own + ((f & kWindFed) ? wind_ : 0.0f));
        }
        if (!filled_ || alive_ || in.undrawn || in.hidden) continue;
        if (!(rate_[i] > 0)) silent = true;
        else if (!(f & 0x8) && in.e.spawnPeriod > 0 && in.e.spawnProbability > 0) alive_ = true;
    }
    filling_ = filled_ && silent && !alive_;
    if (!filling_) return;
    for (size_t i = 0; i < rate_.size(); ++i)
        if (!(rate_[i] > 0)) rate_[i] = 1;
}

void Sim::set_wind(fx::Vec3 wind) {
    live_ = true;
    const float speed = length(wind);
    wind_ = speed > 0 && speed <= 1e6f ? speed : 0.0f;
    way_ = wind_ > 0 ? fx::Vec3{wind.x / speed, wind.y / speed, wind.z / speed} : fx::Vec3{};
}

void Sim::calm() {
    if (!blown_.any()) return;
    for (std::vector<Particle>* all : {&frame_.particles, &held_})
        for (Particle& p : *all) p.blown = p.blownSpeed = {};
    blown_ = {};
}

void Sim::set_luck(Luck how, uint32_t seed) {
    luck_ = how;
    luckSeed_ = seed;
    // Seeds that lie close together would throw nearly the same first number.
    uint32_t s = seed * 0x9e3779b9u + 0x7f4a7c15u;
    s = (s ^ (s >> 16)) * 0x85ebca6bu;
    s = (s ^ (s >> 13)) * 0xc2b2ae35u;
    dice_ = fx::Rng{std::max(1u, (s ^ (s >> 16)) & 0x7fffffffu)};
}

void Sim::take_air(const Sim& from) {
    live_ = from.live_, wind_ = from.wind_, way_ = from.way_, filled_ = from.filled_;
    shared_ = from.shared_, size_ = from.size_;
    set_luck(from.luck_, from.luckSeed_);
}

// One wind for the whole picture. The client takes it into the emitter's space where the particles are kept in that (file
// flags 0x4), through the inverse of a matrix that also stretches, and does not make it one long again.
void Sim::blow() {
    for (size_t i = 0; i < gusts_.size(); ++i) {
        const ParticleEmitterCPU& e = in_.emitters[i].e;
        Gust& g = gusts_[i];
        g.force = wind_ * static_cast<float>(e.windInfluence) / 255.0f;
        if (!(g.force > 0)) continue;
        g.way = way_;
        g.local = (e.flags & 0x4) && !shared_;
        if (g.local) {
            float now[9], inv[9];
            emitter_matrix(joints_[i].lin, e, now);
            if (inverse(now, inv, kFlat)) g.way = joint_dir(inv, g.way);
            emitter_matrix(home_[i].lin, e, g.out);
            g.back = inverse(g.out, g.in, kFlat);
        }
        // Shared by placements, the emitter's own upright is known only to each of them (turned).
        if ((e.flags & kLevelWind) && (g.local || !(e.flags & 0x4))) g.way.z = 0;
    }
}

bool Sim::lucky(size_t ei) {
    const float chance = in_.emitters[ei].e.spawnProbability;
    return luck_ == Luck::Sure || chance >= 100 || (chance > 0 && dice_.u01() <= chance * 0.01f);
}

void Sim::throw_again() {
    if (luck_ != Luck::UntilSeen || seen_) return;
    for (size_t i = 0; i < in_.emitters.size(); ++i) {   // is there more to come?
        const EmitterIn& in = in_.emitters[i];
        if (in.undrawn || in.hidden || !(rate_[i] > 0) || !(in.e.spawnProbability > 0)) continue;
        if ((in.e.emitterFlags & 0x8) ? !burstFired_[i] : in.e.spawnPeriod > 0) return;
    }
    for (size_t i = 0; i < missed_.size(); ++i)
        if (missed_[i] && in_.emitters[i].e.spawnProbability > 0) burstFired_[i] = missed_[i] = false;
}

void Sim::reset_joints() {
    for (size_t i = 0; i < joints_.size(); ++i) {
        const EmitterIn& e = in_.emitters[i];
        set_joint(i, e.origin, e.joint);
        joints_[i].scale = e.jointScale;   // as given, should a caller have set its own
    }
}

void Sim::set_joint(size_t ei, fx::Vec3 origin, const float linear[9]) {
    if (ei >= joints_.size()) return;
    Joint next = joints_[ei];
    if (std::isfinite(origin.x) && std::isfinite(origin.y) && std::isfinite(origin.z)) next.origin = origin;
    if (linear && std::all_of(linear, linear + 9, [](float v) { return std::isfinite(v); })) {
        std::copy_n(linear, 9, next.lin);
        next.scale = joint_scale(next.lin, in_.emitters[ei].e);
    }
    const Joint& now = joints_[ei];
    if (next.origin.x == now.origin.x && next.origin.y == now.origin.y && next.origin.z == now.origin.z &&
        std::equal(next.lin, next.lin + 9, now.lin))
        return;
    joints_[ei] = next;
    if ((in_.emitters[ei].e.flags & 0x4) && ei < home_.size()) set_carry(ei);
}

// File flags 0x4: the particles live in the joint's space. They are simulated on home_, the bind
// pose (so a model at rest runs exactly as before), and shown through joint x home^-1.
void Sim::set_carry(size_t ei) {
    const Joint& home = home_[ei];
    const Joint& now = joints_[ei];
    Carry& c = carry_[ei];
    c = Carry{};
    c.on = !(now.origin.x == home.origin.x && now.origin.y == home.origin.y && now.origin.z == home.origin.z &&
             std::equal(now.lin, now.lin + 9, home.lin));
    if (!c.on) return;
    c.from = home.origin;
    c.to = now.origin;
    float inv[9];
    if (!inverse(home.lin, inv)) return;   // the constructor leaves none such
    const float* b = now.lin;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            c.m[row * 3 + col] = b[row * 3] * inv[col] + b[row * 3 + 1] * inv[3 + col] + b[row * 3 + 2] * inv[6 + col];
}

void Sim::carry_local() {
    carried_ = false;
    if (frame_.particles.empty()) return;
    if (std::none_of(carry_.begin(), carry_.end(), [](const Carry& c) { return c.on; })) return;
    held_ = frame_.particles;
    carried_ = true;
    for (Particle& p : frame_.particles) {
        const Carry& c = carry_[p.emitter];
        if (!c.on) continue;
        const fx::Vec3 local = joint_dir(c.m, {p.pos.x - c.from.x, p.pos.y - c.from.y, p.pos.z - c.from.z});
        p.pos = {c.to.x + local.x, c.to.y + local.y, c.to.z + local.z};
        p.vel = joint_dir(c.m, p.vel);
        p.accel = joint_dir(c.m, p.accel);
    }
}

const Stats& Sim::stats() const {
    stats_.dropped = dropped_;
    for (size_t i = 0; i < acc2_.size(); ++i) {
        const Acc& a = acc2_[i];
        EmitterStats& e = stats_.emitters[i];
        std::vector<float> d = a.dist;
        if (!d.empty()) {
            std::sort(d.begin(), d.end());
            const float q[3] = {0.05f, 0.5f, 0.95f};
            for (int k = 0; k < 3; ++k) e.spread[k] = d[static_cast<size_t>(q[k] * static_cast<float>(d.size() - 1))];
        }
        e.meanSpeed = a.speedN ? static_cast<float>(a.speedSum / static_cast<double>(a.speedN)) : 0.0f;
        for (int k = 0; k < 5; ++k) {
            e.alphaAt[k] = a.n[k] ? static_cast<float>(a.alpha[k] / static_cast<double>(a.n[k])) : 0.0f;
            e.sizeAt[k] = a.n[k] ? static_cast<float>(a.size[k] / static_cast<double>(a.n[k])) : 0.0f;
        }
    }
    return stats_;
}

std::vector<std::string> Sim::approximations() const {
    std::vector<std::string> all{"per-emitter seeds (the client's seeding is not read)",
            "the wind's push on living particles, their faster ageing in it and the noise field around each step "
            "(FUN_140acb1d0 reads them from the environment)",
            "spawn-shape distributions inside each shape; mesh shapes spawn at the emitter",
            "emitters sit on their joints as posed at rest unless a view sets them from a clip (Sim::set_joint)",
            "emitted meshes are shown as sprites; sprites of file flag 0x4 keep the size in the file",
            "bones keep the visibility they start with (all visible, or as the zeropose clip sets them) and never "
            "toggle (no clip played): bursts fire once"};
    if (live_) all.erase(all.begin() + 1);   // a view that gives the wind has them; no file has a noise field
    size_t wind = 0, own = 0;
    for (const EmitterIn& in : in_.emitters) {
        wind += (in.e.emitterFlags & kWindFed) ? 1 : 0;
        own += (in.e.emitterFlags & kSpeedFed) ? 1 : 0;
    }
    if (!live_ && wind + own > 0)
        all.push_back("emitters that make more or fewer particles in the wind (" + std::to_string(wind) + ") or with their own speed (" +
                      std::to_string(own) + ") run at the rate in the file");
    if (filling_)
        all.push_back("nothing of this effect would show: it waits for wind or for its own speed, and runs at the rate in the file instead");
    return all;
}

void Sim::spawn(size_t ei, fx::Vec3 speed) {
    const EmitterIn& in = in_.emitters[ei];
    // The bind pose, or where a clip has the bone now. File flags 0x4: always home_, where its
    // particles are simulated; carry_local shows them through the joint.
    const Joint& at = (in.e.flags & 0x4) ? home_[ei] : joints_[ei];
    const ParticleEmitterCPU& e = in.e;
    fx::Rng& r = rng_[ei];
    fx::Vec3 off = shape_offset(e, r);
    const fx::Range dir[3] = {rng2(e.velocity[0]), rng2(e.velocity[1]), rng2(e.velocity[2])};
    float u[4];
    for (float& x : u) x = r.u01();
    fx::Vec3 vel = fx::spawn_velocity(dir, rng2(e.velocity[3]), u);
    const fx::Range adir[3] = {rng2(e.acceleration[0]), rng2(e.acceleration[1]), rng2(e.acceleration[2])};
    for (float& x : u) x = r.u01();
    fx::Vec3 acc = fx::spawn_velocity(adir, rng2(e.acceleration[3]), u);
    // The cloud pulls along the axes of the world, as hard as the emitter's matrix (joint x its transform) is large, with
    // file flags 0x4 as without. Under 0x4 a particle is kept in the emitter's space and drawn through that matrix, so
    // there the pull is taken into it at birth and turns with the bone from then on. Read in the client (0x140ac9f10,
    // 0x140acc3f0; docs/research/gw2-particle-system.md, 2026-12-31 (3)).
    // The emitter's own speed goes the same way, whatever the size of its matrix.
    fx::Vec3 push = speed, pull;
    const ParticleCloudCPU* c = pulling(ei);
    if (c || speed.x != 0 || speed.y != 0 || speed.z != 0) {
        float m[9], inv[9];
        emitter_matrix(joints_[ei].lin, e, m);
        if (c) {
            const float k = pull_scale(m);
            push = {push.x + c->velocity[0] * k, push.y + c->velocity[1] * k, push.z + c->velocity[2] * k};
            pull = {c->acceleration[0] * k, c->acceleration[1] * k, c->acceleration[2] * k};
        }
        if (e.flags & 0x4) {
            if (inverse(m, inv, kFlat)) push = joint_dir(inv, push), pull = joint_dir(inv, pull);
            vel.x += push.x, vel.y += push.y, vel.z += push.z;
            acc.x += pull.x, acc.y += pull.y, acc.z += pull.z;
        }
    }
    if (e.hasTransform) {
        off = xform_point(e.transform, off);
        vel = xform_dir(e.transform, vel);
        acc = xform_dir(e.transform, acc);
    }
    // The emitter's joint turns and scales what it spawns, not only moves it: the client
    // multiplies by the emitter's whole 3x3 (FUN_140ace900), and the files lean on it (the
    // Royal Flame Sword 2212721 stretches a 4-unit ball x3.9 along its blade).
    off = joint_dir(at.lin, off);
    vel = joint_dir(at.lin, vel);
    acc = joint_dir(at.lin, acc);
    if (!(e.flags & 0x4)) {
        vel.x += push.x, vel.y += push.y, vel.z += push.z;
        acc.x += pull.x, acc.y += pull.y, acc.z += pull.z;
    }
    Particle p;
    p.emitter = static_cast<uint16_t>(ei);
    p.pos = {at.origin.x + off.x, at.origin.y + off.y, at.origin.z + off.z};
    p.vel = vel;
    p.accel = acc;
    p.life = std::max(1e-4f, fx::sample(rng2(e.lifetime), r));
    for (int k = 0; k < 4; ++k) {
        p.begin[k] = fx::sample(fx::Range::from_min_max(e.colorBegin[0][k], e.colorBegin[1][k]), r);
        p.end[k] = fx::sample(fx::Range::from_min_max(e.colorEnd[0][k], e.colorEnd[1][k]), r);
    }
    for (int k = 0; k < 2; ++k) {
        p.size0[k] = fx::sample(rng2(e.scaleInitial[k]), r);
        p.growth[k] = fx::sample(rng2(e.scaleChange[k]), r);
    }
    // Sizes grow with the first row of joint x transform (EmitterIn::jointScale).
    if (sized(e))
        for (int k = 0; k < 2; ++k) { p.size0[k] *= at.scale; p.growth[k] *= at.scale; }
    // Y = X under file flag 0x10 (runtime 0x800, 2026-10-22 amendment).
    if (e.flags & 0x10) { p.size0[1] = p.size0[0]; p.growth[1] = p.growth[0]; }
    constexpr float kDeg = 3.1415927f / 180.0f;   // the loader converts rotations from degrees
    p.rotation0 = fx::sample(rng2(e.rotationInitial), r) * kDeg;
    p.spin = fx::sample(rng2(e.rotationChange), r) * kDeg;
    p.rotation = p.rotation0;
    if ((e.flags & 0x1000) && r.u01() < 0.5f) p.spin = -p.spin;   // file 0x1000: random spin sign
    // File 0x800 (runtime 0x100): a random first frame, one byte. Only such an emitter draws the
    // number, so the others keep their numbers.
    if (e.flags & 0x800) p.firstFrame = static_cast<int>(r.u01() * 255.99f);
    appearance(p);
    frame_.particles.push_back(p);
}

void Sim::appearance(Particle& p) const {
    const ParticleEmitterCPU& e = in_.emitters[p.emitter].e;
    const float t = std::clamp(p.age / p.life, 0.0f, 1.0f);
    const float w = fx::colour_weight(t, e.colorPeriod, rng2(e.colorFalloff));
    for (int k = 0; k < 4; ++k) p.colour[k] = p.begin[k] * (1 - w) + p.end[k] * w;
    p.colour[3] *= !e.opacityCurve.empty() ? fx::curve_eval(e.opacityCurve, t, 1.0f)
                                           : fx::opacity_preset_value(e.opacityCurvePreset, t, e.flags);
    const float sc = !e.scaleCurve.empty() ? fx::curve_eval(e.scaleCurve, t, 1.0f)
                                           : fx::scale_preset_value(e.scaleCurvePreset, t, e.flags);
    for (int k = 0; k < 2; ++k) p.size[k] = std::max(0.0f, (p.size0[k] + p.growth[k] * p.grown) * sc);
    p.frame = sprite_frame(e, p.age, p.firstFrame);
    sprite_cell(e, p.frame, p.uv);
}

namespace {
bool turns_pages(const ParticleEmitterCPU& e) {
    return e.flipbook.present && e.flipbook.columns > 0 && e.flipbook.rows > 0 && e.flipbook.count > 0;
}
} // namespace

int sprite_frame(const ParticleEmitterCPU& e, float age, int first) {
    if (!turns_pages(e)) return 0;
    const auto& fb = e.flipbook;
    // The client's order: whole frames so far, the first one, round by count, then start, round by the cells.
    const auto gone = static_cast<int64_t>(std::floor(std::clamp(age * fb.fps, 0.0f, 4194303.0f)));
    return static_cast<int>(((gone + first) % fb.count + fb.start) % (int64_t{fb.columns} * fb.rows));
}

void sprite_cell(const ParticleEmitterCPU& e, int frame, float uv[4]) {
    const float* rc = e.texCoordRect;
    const bool rect = rc[2] > rc[0] && rc[3] > rc[1];
    uv[0] = rect ? rc[0] : 0;
    uv[1] = rect ? 1 - rc[3] : 0;
    uv[2] = rect ? rc[2] : 1;
    uv[3] = rect ? 1 - rc[1] : 1;
    if (!turns_pages(e)) return;
    const float cw = (uv[2] - uv[0]) / e.flipbook.columns, ch = (uv[3] - uv[1]) / e.flipbook.rows;
    uv[0] += static_cast<float>(frame % e.flipbook.columns) * cw;
    uv[1] += static_cast<float>(frame / e.flipbook.columns) * ch;
    uv[2] = uv[0] + cw;
    uv[3] = uv[1] + ch;
}

void Sim::spawn_group(size_t ei) {
    const ParticleEmitterCPU& e = in_.emitters[ei].e;
    const double want = std::max(0.0, std::round(static_cast<double>(fx::sample(rng2(e.spawnGroupSize), rng_[ei]))));
    const double room = static_cast<double>(kMaxParticles - std::min(kMaxParticles, frame_.particles.size()));
    const double n = std::min(want, room);
    dropped_ += static_cast<size_t>(want - n);   // past the cap: counted, never looped over
    seen_ = seen_ || (n >= 1 && !in_.emitters[ei].undrawn);
    // One share of the emitter's speed for the group. The client draws one for each of its frames; so it does not matter
    // here how many frames there are. An emitter that stands draws none, and keeps its numbers.
    fx::Vec3 speed;
    if (shares(e))
        if (const fx::Vec3 own = movers_[static_cast<size_t>(mover_[ei])].speed; length(own) > 0) {
            const float share = fx::sample(rng2(e.extra.velocityInherit), rng_[ei]);
            speed = {own.x * share, own.y * share, own.z * share};
        }
    for (long k = 0; k < static_cast<long>(n); ++k) {
        spawn(ei, speed);
        ++stats_.emitters[ei].spawned;
    }
}

void Sim::step(float dt, Came came, float over) {
    if (!(dt > 0) || !std::isfinite(dt)) return;
    frame_.time += dt;
    follow(came, over > 0 && std::isfinite(over) ? over : dt);
    feed();
    blow();
    if (carried_) { frame_.particles.swap(held_); carried_ = false; }
    // age, move, expire
    auto& ps = frame_.particles;
    const float quick = 1.0f + wind_ / 1000.0f;
    for (Particle& p : ps) {
        const EmitterIn& in = in_.emitters[p.emitter];
        p.age += (in.e.flags & kAgesInWind) ? dt * quick : dt;
        p.grown += dt;
        const ParticleCloudCPU* c = in.cloud >= 0 && static_cast<size_t>(in.cloud) < in_.clouds.size()
                                        ? &in_.clouds[static_cast<size_t>(in.cloud)] : nullptr;
        const float drag = in.e.drag + (c ? c->drag : 0.0f);
        if (in.e.windInfluence) {
            const Gust& g = gusts_[p.emitter];
            fx::Vec3 pull, accel = p.accel;
            if (shared_) {
                if (g.force > 0)
                    pull = wind_pull(g.way, g.force, {p.vel.x + p.blownSpeed.x, p.vel.y + p.blownSpeed.y, p.vel.z + p.blownSpeed.z});
                fx::integrate(p.blown, p.blownSpeed, pull, drag, dt);
            } else if (g.force > 0) {
                pull = wind_pull(g.way, g.force, g.back ? joint_dir(g.in, p.vel) : g.local ? fx::Vec3{} : p.vel);
                if (g.local) pull = joint_dir(g.out, pull);
                accel = {accel.x + pull.x, accel.y + pull.y, accel.z + pull.z};
            }
            fx::integrate(p.pos, p.vel, accel, drag, dt);
        } else {
            fx::integrate(p.pos, p.vel, p.accel, drag, dt);
        }
        // The same steps for a push and a pull of 1 alone.
        p.pushed += p.pushSpeed * dt;
        p.pulled += (p.pullSpeed + 0.5f * dt) * dt;
        p.pushSpeed *= 1.0f - drag * dt;
        p.pullSpeed = (p.pullSpeed + dt) * (1.0f - drag * dt);
        // spin decays by rotationDrag and stops rather than reversing (FUN_140acb950)
        if (in.e.rotationDrag != 0) {
            const float s2 = (1.0f - in.e.rotationDrag * dt) * p.spin;
            p.spin = p.spin * s2 >= 0 ? s2 : 0.0f;
        }
        p.rotation += p.spin * dt;
        appearance(p);
    }
    for (const Particle& p : ps)
        if (p.age >= p.life) ++stats_.emitters[p.emitter].expired;
    ps.erase(std::remove_if(ps.begin(), ps.end(), [](const Particle& p) { return p.age >= p.life; }), ps.end());
    // spawn: accumulator per emitter, a group each period that passes the chance (percent)
    for (size_t ei = 0; ei < in_.emitters.size(); ++ei) {
        const ParticleEmitterCPU& e = in_.emitters[ei].e;
        if (in_.emitters[ei].hidden) continue;   // its bone is hidden and no clip shows it
        if (e.emitterFlags & 0x8) {   // burst: one group when the bone turns visible (FUN_140acc370)
            if (burstFired_[ei] || !(rate_[ei] > 0)) continue;   // it waits until there is wind or speed enough
            burstFired_[ei] = true;
            missed_[ei] = !lucky(ei);
            if (!missed_[ei]) spawn_group(ei);
            continue;
        }
        if (!(e.spawnPeriod > 0) || !(e.spawnProbability > 0)) continue;
        acc_[ei] += dt * rate_[ei];
        // Whole periods in one go: a period under the accumulator's precision would never
        // decrease it one subtraction at a time. Groups past kMaxGroupsPerStep are not run.
        const double due = std::floor(static_cast<double>(acc_[ei]) / e.spawnPeriod);
        if (!(due >= 1)) continue;
        acc_[ei] = std::fmod(acc_[ei], e.spawnPeriod);
        const long groups = static_cast<long>(std::min(due, static_cast<double>(kMaxGroupsPerStep)));
        for (long g = 0; g < groups; ++g) {
            if (rng_[ei].u01() > e.spawnProbability * 0.01f) continue;
            spawn_group(ei);
        }
    }
    throw_again();
    blown_ = {};
    if (shared_ && !gusts_.empty())
        for (const Particle& p : ps) {
            const EmitterIn& in = in_.emitters[p.emitter];
            if (!in.e.windInfluence || in.undrawn) continue;
            fx::Vec3 &lo = blown_.lo, &hi = blown_.hi;
            lo = {std::min(lo.x, p.blown.x), std::min(lo.y, p.blown.y), std::min(lo.z, p.blown.z)};
            hi = {std::max(hi.x, p.blown.x), std::max(hi.y, p.blown.y), std::max(hi.z, p.blown.z)};
        }
    // per-step samples (none without collect_: the app keeps no history)
    carry_local();   // the samples below read what the frame shows
    if (!collect_) return;
    constexpr size_t kDistCap = 262144;
    std::vector<uint32_t> live(in_.emitters.size(), 0);
    for (const Particle& p : ps) {
        ++live[p.emitter];
        Acc& a = acc2_[p.emitter];
        const fx::Vec3 o = joints_[p.emitter].origin;
        const float dx = p.pos.x - o.x, dy = p.pos.y - o.y, dz = p.pos.z - o.z;
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (std::isfinite(d)) {
            // reservoir sample over the whole run (its own RNG: the particles' sequences stay put)
            ++a.seen;
            if (a.dist.size() < kDistCap) a.dist.push_back(d);
            else if (const size_t j = static_cast<size_t>(statsRng_.u01() * static_cast<float>(a.seen)); j < kDistCap)
                a.dist[j] = d;
        }
        const float sp = std::sqrt(p.vel.x * p.vel.x + p.vel.y * p.vel.y + p.vel.z * p.vel.z);
        if (std::isfinite(sp)) { a.speedSum += sp; ++a.speedN; }
        const float t = p.age / p.life;
        const int bin = static_cast<int>(std::lround(t * 4.0f));
        if (bin >= 0 && bin <= 4 && std::fabs(t * 4.0f - static_cast<float>(bin)) <= 0.5f &&
            std::isfinite(p.colour[3]) && std::isfinite(p.size[0])) {
            a.alpha[bin] += p.colour[3];
            a.size[bin] += p.size[0];
            ++a.n[bin];
        }
    }
    for (size_t i = 0; i < live.size(); ++i) stats_.emitters[i].live.push_back(live[i]);
    stats_.live.push_back(static_cast<uint32_t>(ps.size()));
}

void seek(Sim& sim, const SimInput& in, uint32_t seed, float dt, float t, bool collectStats) {
    Sim anew(in, seed, collectStats);
    anew.take_air(sim);
    sim = std::move(anew);
    if (!(dt > 0) || !(t > 0)) return;
    const long steps = std::lround(t / dt);
    for (long i = 0; i < steps; ++i) sim.step(dt);
}

}  // namespace castlemist::fxsim
