/// @file
/// @brief What a mount leaves behind (castlemist/extract/ride_trail.h).

#include "castlemist/extract/ride_trail.h"

#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace castlemist::extract {

namespace gr = castlemist::granny;

namespace {

using V3 = std::array<float, 3>;

constexpr float kFrames = 30;             // a second, in the game's lists
constexpr double kPrintFade = 1;          // seconds, a print's last
constexpr float kOffGround = 0.15f;       // so that the ground's own lines do not cut through a print
constexpr size_t kMostLeft = 64, kMostPrints = 96;
constexpr double kNoClip = 1;             // seconds an effect without a clip plays
constexpr int kFirstWater = 10, kLastWater = 12;   // the grounds that are water

float dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 cross(const V3& a, const V3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
bool scale_to(V3& v, float to) {
    const float n = std::sqrt(dot(v, v));
    if (!(n > 1e-4f)) return false;
    for (float& x : v) x *= to / n;
    return true;
}

/// @p v, a point (@p w 1) or a way (0) of the mount's, on the map.
V3 on_map(const gr::PoseXform& x, const V3& v, float w) {
    V3 out;
    for (size_t r = 0; r < 3; ++r) out[r] = x.lin[r * 3] * v[0] + x.lin[r * 3 + 1] * v[1] + x.lin[r * 3 + 2] * v[2] + x.pos[r] * w;
    return out;
}

/// The clip is in the mark's part of it now, or went past that since @p last.
bool reaches(const RideMark& m, const RideClip& c, float last) {
    const float from = m.first < 0 ? 0 : static_cast<float>(m.first) / kFrames;
    const float to = m.last < 0 ? 1e9f : static_cast<float>(m.last) / kFrames;
    if (c.time >= from && c.time <= to) return true;
    if (c.time >= last) return last < from && c.time > to;
    return last < from || (c.time > to && to >= c.begins);   // another round: up to its end, and from its start
}

/// Of a clip that goes round: from near its end to near its start. Any other way back, also from where it stood at its end,
/// is the clip once more. One of a frame or two (the turtle's `zeroadd`) always goes round.
bool goes_round(const RideClip& c, float last) { return c.duration < 0.1f || (last > c.duration * 0.6f && last < c.duration - 1e-3f); }

std::atomic<uint64_t> g_ids{1ull << 42};   // other numbers than Trail's

}  // namespace

int ride_ground(std::string_view word) {
    static constexpr std::string_view kWords[kRideGrounds] = {"crm", "drt", "grs", "ice", "mth", "mts", "mud", "snd", "snw", "stn", "wtr",
                                                              "",    "wad", "wdh", "wds", "pud", "lav", "con", "jad", "cla", ""};
    for (int i = 0; i < kRideGrounds; ++i)
        if (!word.empty() && kWords[i] == word) return i;
    return -1;
}

RideTrail::RideTrail() : next_id_(g_ids.fetch_add(1ull << 28)) {}

void RideTrail::clear() {
    lines_.assign(lines_.size(), {});
    left_.clear();
    wet_.clear();
    prints_.clear();
    last_.clear();
    until_.clear();
}

void RideTrail::set(std::shared_ptr<const RideLive> live) {
    clear();
    live_ = std::move(live);
    lines_.assign(live_ && live_->marks ? live_->marks->marks.size() : 0, {});
    bones_.clear();
    rig_ = 0;
}

int RideTrail::bone(uint64_t name) const {
    const auto it = bones_.find(name);
    return it == bones_.end() ? -1 : it->second;
}

bool RideTrail::blocked(const RideMark& mark) const {
    return std::any_of(mark.blocks.begin(), mark.blocks.end(), [&](const auto& b) {
        const auto it = until_.find(b.first);
        return it != until_.end() && it->second > clock_;
    });
}

/// Where its bone is now, turned with it.
void RideTrail::place(Trail::Left& l, const Now& now) const {
    const WornEffect& e = live_->live->effects[l.effect];
    const gr::PoseXform x = l.bone >= 0 && static_cast<size_t>(l.bone) < now.pose->size() ? (*now.pose)[static_cast<size_t>(l.bone)] : gr::PoseXform{};
    const V3 at = on_map(now.map->at, {x.pos[0], x.pos[1], x.pos[2]}, 1);
    std::copy(at.begin(), at.end(), l.at.pos);
    if (wet_.count(l.id)) l.at.pos[2] = std::min(l.at.pos[2], now.map->water);
    for (size_t c = 0; c < 3; ++c) {
        const V3 axis = on_map(now.map->at, {x.lin[c], x.lin[3 + c], x.lin[6 + c]}, 0);
        for (size_t r = 0; r < 3; ++r) l.at.lin[r * 3 + c] = axis[r] * e.scale;
    }
}

/// @param foot  a step's: it is left there; -1: on the bone its models name
void RideTrail::start(const RideMark& mark, int effect, int foot, Line& line, const Now& now) {
    if (effect < 0 || static_cast<size_t>(effect) >= live_->shows.size()) return;
    const std::vector<RideShow>& says = live_->marks->effects[static_cast<size_t>(effect)];
    const std::vector<int>& shows = live_->shows[static_cast<size_t>(effect)];
    for (size_t i = 0; i < shows.size() && i < says.size(); ++i) {
        if (shows[i] < 0) continue;
        const WornEffect& e = live_->live->effects[static_cast<size_t>(shows[i])];
        if (left_.size() >= kMostLeft) {
            wet_.erase(left_.front().id);
            left_.erase(left_.begin());
        }
        Trail::Left l;
        l.id = ++next_id_;
        l.effect = static_cast<size_t>(shows[i]);
        l.loop = mark.loops;
        if (!mark.loops && e.lengths.empty()) l.stop = kNoClip;
        l.follows = foot >= 0 ? says[i].sticks : mark.follows;
        l.bone = foot >= 0 ? foot : bone(says[i].at);
        if (mark.by_ground >= 0 && now.ground >= kFirstWater && now.ground <= kLastWater) wet_.insert(l.id);
        place(l, now);
        if (mark.loops || mark.ends) line.runs.push_back(l.id);
        left_.push_back(l);
    }
}

void RideTrail::stop(Line& line) {
    for (Trail::Left& l : left_) {
        if (std::find(line.runs.begin(), line.runs.end(), l.id) == line.runs.end()) continue;
        // One in three parts goes on with its end. Any other lets nothing new out: what is in the air must not go on as if it ran.
        if (live_->live->effects[l.effect].lengths.size() < 3) l.loop = false;
        l.stop = l.age;
        l.follows = l.loop;
    }
    line.runs.clear();
    line.ground = -1;
}

void RideTrail::print(const RideMark& mark, const Now& now) {
    if (mark.print < 0 || now.ground < 0) return;
    const int which = live_->marks->prints[static_cast<size_t>(mark.print)][static_cast<size_t>(now.ground)];
    const int heel = bone(mark.heel), ball = bone(mark.ball);
    if (which < 0 || heel < 0 || ball < 0 || live_->material[static_cast<size_t>(which)] < 0 || !now.map->ground) return;
    const RidePrint& p = live_->marks->pictures[static_cast<size_t>(which)];
    const auto at = [&](int b) {
        const float* x = (*now.pose)[static_cast<size_t>(b)].pos;
        return on_map(now.map->at, {x[0], x[1], x[2]}, 1);
    };
    const V3 foot = at(ball), from = at(heel);
    const GroundAt g = now.map->ground(foot);
    V3 ahead{foot[0] - from[0], foot[1] - from[1], 0};
    if (!g.there || !scale_to(ahead, 1)) return;
    V3 up{g.normal[0], g.normal[1], g.normal[2]};
    if (up[2] > 0) up = {-up[0], -up[1], -up[2]};
    const float lean = dot(ahead, up);
    for (size_t k = 0; k < 3; ++k) ahead[k] -= up[k] * lean;
    V3 right = cross(up, ahead);
    if (!scale_to(ahead, p.ahead) || !scale_to(right, p.side)) return;
    Mark m;
    m.print.at = {foot[0], foot[1], -g.height - kOffGround};
    m.print.ahead = ahead;
    m.print.side = right;
    m.print.mirrored = p.mirrored;
    m.print.material = live_->material[static_cast<size_t>(which)];
    m.life = p.life;
    if (prints_.size() >= kMostPrints) prints_.erase(prints_.begin());
    prints_.push_back(m);
}

void RideTrail::age(double seconds) {
    clock_ += seconds;
    for (Trail::Left& l : left_) l.age += seconds;
    for (Mark& m : prints_) m.age += seconds;
    std::erase_if(prints_, [](const Mark& m) { return m.age > m.life; });
    std::erase_if(left_, [&](const Trail::Left& l) {
        if (l.loop && l.stop < 0) return false;
        const WornEffect& e = live_->live->effects[l.effect];
        const double speed = e.speed > 0 ? e.speed : 1.0;
        double all = 0;
        for (const double s : e.lengths) all += s;
        double end = all / speed;
        if (l.stop >= 0) end = l.loop ? l.stop + e.lengths.back() / speed : e.lengths.empty() ? l.stop : std::min(end, l.stop);
        if (l.age <= std::max(end, l.stop) + e.tail) return false;
        wet_.erase(l.id);
        return true;
    });
}

void RideTrail::rest(double seconds) {
    if (!live_) return;
    for (Line& line : lines_) {
        if (line.on) stop(line);
        line = {};
    }
    last_.clear();
    age(seconds);
}

void RideTrail::step(const Now& now) {
    if (!live_ || !live_->marks || !live_->live || !now.playing || !now.rig || !now.pose || !now.map || now.pose->size() != now.rig->size()) return;
    if (rig_ != now.rig->size()) {
        rig_ = now.rig->size();
        bones_.clear();
        for (size_t i = 0; i < rig_; ++i)
            if (const char* name = (*now.rig)[i].name) bones_.try_emplace(castlemist::model::tokenizeBoneName(name), static_cast<int>(i));
    }
    age(now.seconds);
    const std::vector<RideMark>& marks = live_->marks->marks;
    for (size_t i = 0; i < marks.size() && i < lines_.size(); ++i) {
        const RideMark& m = marks[i];
        Line& line = lines_[i];
        const auto clip = std::find_if(now.playing->begin(), now.playing->end(), [&](const RideClip& c) { return c.name == m.clip; });
        if (clip == now.playing->end()) {
            if (line.on) stop(line);
            line = {};
            continue;
        }
        const auto was = last_.find(m.clip);
        float last = was == last_.end() ? clip->time - static_cast<float>(now.seconds) * 2 : was->second;
        if (was != last_.end() && clip->time < last && !goes_round(*clip, last)) {
            if (line.on) stop(line);
            line = {};
            last = -1;
        }
        const bool weighs = clip->weight >= m.least && clip->weight <= m.most;
        const bool here = weighs && (reaches(m, *clip, last) || (line.on && m.last < 0));
        if (!here) {
            if (line.on) stop(line);
            line.on = false;
            continue;
        }
        if (!line.on) {
            if ((line.done && !m.again) || blocked(m)) continue;
            line.on = line.done = true;
            if (m.what == RideMark::What::Step && now.grounded && now.ground >= 0) {
                if (const int ball = bone(m.ball); ball >= 0 && m.by_ground >= 0)
                    start(m, live_->marks->dust[static_cast<size_t>(m.by_ground)][static_cast<size_t>(now.ground)], ball, line, now);
                print(m, now);
            }
            if (m.what == RideMark::What::Effect && m.only_with.empty() && !(m.within > 0)) start(m, m.effect, -1, line, now);
        }
        for (const auto& [name, seconds] : m.blocks) until_[name] = clock_ + seconds;
        if (m.what == RideMark::What::Step || (m.what == RideMark::What::Effect && m.only_with.empty() && !(m.within > 0))) continue;
        // What hangs on how high it is, on the ground under it and on what it does comes and goes meanwhile.
        const bool holds = (m.only_with.empty() || (now.on && now.on(m.only_with))) && (!(m.within > 0) || (now.ground >= 0 && now.above <= m.within));
        const int want = !holds ? -1 : m.what == RideMark::What::Effect ? 0 : now.ground;
        if (want == line.ground) continue;
        stop(line);
        line.ground = want;
        if (want >= 0) start(m, m.what == RideMark::What::Effect ? m.effect : live_->marks->dust[static_cast<size_t>(m.by_ground)][static_cast<size_t>(want)], -1, line, now);
    }
    last_.clear();
    for (const RideClip& c : *now.playing) last_[c.name] = c.time;
    for (Trail::Left& l : left_)
        if (l.follows) place(l, now);
}

std::vector<Trail::Print> RideTrail::prints() const {
    std::vector<Trail::Print> out;
    out.reserve(prints_.size());
    for (const Mark& m : prints_) {
        out.push_back(m.print);
        out.back().strength = static_cast<float>(std::clamp((m.life - m.age) / kPrintFade, 0.0, 1.0));
    }
    return out;
}

}  // namespace castlemist::extract
