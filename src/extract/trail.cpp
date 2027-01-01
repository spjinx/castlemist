/// @file
/// @brief What a character leaves behind (castlemist/extract/trail.h).

#include "castlemist/extract/trail.h"

#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <optional>

namespace castlemist::extract {

namespace gr = castlemist::granny;

namespace {

using V3 = std::array<float, 3>;

constexpr float kPrintApart = 20;         // units between two prints of one foot
constexpr double kPrintLife = 10;         // seconds, and up to one more by chance
constexpr double kPrintFade = 1;          // of these the last
constexpr float kOffGround = 0.15f;       // so that the ground's own lines do not cut through a print
constexpr size_t kMostLeft = 64, kMostPrints = 96;
constexpr double kNoClip = 1;             // seconds an effect without a clip plays
constexpr double kFade = 0.5;             // seconds one that fades at its emote's end is still there (the game's)
constexpr double kLongestFrame = 0.5;     // a clip that is further on than that was moved by hand

V3 operator+(const V3& a, const V3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3 operator-(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 operator*(const V3& a, float f) { return {a[0] * f, a[1] * f, a[2] * f}; }
float dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float length(const V3& a) { return std::sqrt(dot(a, a)); }
V3 cross(const V3& a, const V3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }

/// @p v, a point (@p w 1) or a way (0) of the character's, where the trail keeps it.
V3 kept_at(const Trail::Now& now, const V3& v, float w) {
    if (!now.map) return v;
    const gr::PoseXform& x = now.map->at;
    V3 out;
    for (size_t r = 0; r < 3; ++r) out[r] = x.lin[r * 3] * v[0] + x.lin[r * 3 + 1] * v[1] + x.lin[r * 3 + 2] * v[2] + x.pos[r] * w;
    return out;
}

struct Marks {
    uint64_t down[2], up[2], splash[2];
};
const Marks& marks() {
    static const Marks m{{castlemist::model::tokenizeBoneName("lfootdown"), castlemist::model::tokenizeBoneName("rfootdown")},
                         {castlemist::model::tokenizeBoneName("lfootup"), castlemist::model::tokenizeBoneName("rfootup")},
                         {castlemist::model::tokenizeBoneName("lhandsplash"), castlemist::model::tokenizeBoneName("rhandsplash")}};
    return m;
}

/// As the game finds it: "actionpoint:BallL" is balll.
int bone_named(const std::vector<gr::PoseBone>& rig, const char* name) {
    const uint64_t token = castlemist::model::tokenizeBoneName(name);
    for (size_t i = 0; i < rig.size(); ++i)
        if (rig[i].name && castlemist::model::tokenizeBoneName(rig[i].name) == token) return static_cast<int>(i);
    return -1;
}

/// How far a clip went on since @p last, seconds; none when it was moved by hand.
std::optional<double> gone(const gr::Anim& clip, float last, float now) {
    double d = double(now) - last;
    if (d < 0 && clip.duration > 1e-4f) d += clip.duration;
    if (d < 0 || d > std::min(kLongestFrame, std::max(0.05, clip.duration * 0.75))) return std::nullopt;
    return d;
}

/// The mark lies in what was played since @p last.
bool passed(const gr::Anim& clip, float mark, float last, float now) {
    const float at = mark * clip.duration;
    return now >= last ? at > last && at <= now : at > last || at <= now;
}

std::atomic<StepGround> g_ground{StepGround::Dirt};

} // namespace

StepGround step_ground_of(std::string_view word) {
    static constexpr std::pair<std::string_view, StepGround> kWords[] = {
        {"drt", StepGround::Dirt}, {"grs", StepGround::Grass}, {"mud", StepGround::Mud},   {"snd", StepGround::Sand},
        {"snw", StepGround::Snow}, {"wtr", StepGround::Water}, {"wad", StepGround::Wading}};
    for (const auto& [w, g] : kWords)
        if (w == word) return g;
    return StepGround::Other;
}

bool keeps_prints(StepGround g) {   // the grounds of every print list in the content packs
    return g == StepGround::Dirt || g == StepGround::Grass || g == StepGround::Mud || g == StepGround::Sand || g == StepGround::Snow;
}

void set_step_ground(std::string_view word) { g_ground = step_ground_of(word); }
StepGround step_ground() { return g_ground; }

V3 ground_velocity(const gr::Anim& clip, const std::vector<gr::PoseBone>& rig) {
    if (!(clip.moveSpeed > 1) || clip.marks.empty() || !(clip.duration > 0.05f)) return {};
    const int ball[2] = {bone_named(rig, "balll"), bone_named(rig, "ballr")};
    const std::unordered_map<std::string, int> tracks = gr::trackIndexByName(clip);
    std::vector<gr::PoseXform> pose;
    const auto at = [&](double t, int bone) {
        gr::composePose(rig, &clip, static_cast<float>(std::fmod(t, clip.duration)), pose, &tracks);
        const gr::PoseXform& x = pose[static_cast<size_t>(bone)];
        return V3{x.pos[0], x.pos[1], x.pos[2]};
    };
    V3 way{};
    for (int s = 0; s < 2; ++s) {
        if (ball[s] < 0) continue;
        for (const auto& m : clip.marks) {
            if (m.token != marks().down[s]) continue;
            float up = 2;   // the next time this foot goes up, maybe in the next round
            for (const auto& o : clip.marks)
                if (o.token == marks().up[s]) up = std::min(up, o.at > m.at ? o.at : o.at + 1);
            const double from = m.at * clip.duration, span = std::min(up - m.at, 0.5f) * clip.duration;
            if (up > 1.99f || span < 0.03) continue;
            const V3 d = at(from + span * 0.8, ball[s]) - at(from + span * 0.2, ball[s]);
            way = way + V3{d[0], d[1], 0} * static_cast<float>(1 / (span * 0.6));
        }
    }
    const float n = length(way);
    return n > 1 ? way * (clip.moveSpeed / n) : V3{};
}

void Trail::clear() { *this = Trail{}; }

void Trail::forget_clips() {
    last_.clear();
    speeds_.clear();
    rig_ = {};
    bones_.clear();
}

void Trail::set(std::shared_ptr<const WornLive> live) {
    std::vector<Left> stay;
    if (live_ && live)
        for (Left& l : left_)
            for (size_t i = 0; i < live->effects.size(); ++i)
                if (same_effect(live_->effects[l.effect], live->effects[i])) {
                    stay.push_back(l);
                    stay.back().effect = i;
                    break;
                }
    left_ = std::move(stay);
    if (!live || !live->prints) prints_.clear();
    live_ = std::move(live);
    started_.clear();
    bones_.clear();
}

void Trail::read_rig(const std::vector<gr::PoseBone>& rig) {
    if (rig_.bones != rig.size()) {
        rig_ = {};
        rig_.bones = rig.size();
        const char* const kNames[4][2] = {{"balll", "ballr"}, {"anklel", "ankler"}, {"leftfoot", "rightfoot"}, {"lefthand", "righthand"}};
        int* const into[4] = {rig_.ball, rig_.ankle, rig_.foot, rig_.hand};
        for (int k = 0; k < 4; ++k)
            for (int s = 0; s < 2; ++s) into[k][s] = bone_named(rig, kNames[k][s]);
        bones_.clear();
    }
    if (bones_.size() != live_->effects.size()) {
        bones_.clear();
        for (const WornEffect& e : live_->effects) bones_.push_back(e.bone.empty() ? -1 : bone_named(rig, e.bone.c_str()));
    }
}

void Trail::start(size_t effect, int bone, const Now& now) {
    const WornEffect& e = live_->effects[effect];
    if (const auto it = started_.find(effect); it != started_.end() && clock_ - it->second < e.pause) return;
    started_[effect] = clock_;
    if (left_.size() >= kMostLeft) left_.erase(left_.begin());
    Left l;
    l.id = ++next_id_;
    l.effect = effect;
    const bool lasts = e.by == WornEffect::By::Emote && !e.once();
    l.loop = lasts || e.length > 0;
    if (e.length > 0) l.stop = e.length;
    else if (!lasts && e.lengths.empty()) l.stop = kNoClip;
    l.follows = !e.stays;
    l.bone = bone;
    if (now.map) std::copy(std::begin(now.map->at.lin), std::end(now.map->at.lin), l.at.lin);
    for (float& v : l.at.lin) v *= e.scale;
    place(l, now);
    left_.push_back(l);
}

/// Where its bone is now. An emote's turns with it; what a step leaves looks where the character looks.
void Trail::place(Left& l, const Now& now) const {
    const WornEffect& e = live_->effects[l.effect];
    const bool on_bone = l.bone >= 0 && static_cast<size_t>(l.bone) < now.pose->size();
    const gr::PoseXform x = on_bone ? (*now.pose)[static_cast<size_t>(l.bone)] : gr::PoseXform{};
    const V3 at = kept_at(now, V3{x.pos[0], x.pos[1], x.pos[2]} + e.offset, 1);
    std::copy(at.begin(), at.end(), l.at.pos);
    if (e.by == WornEffect::By::Emote)
        for (size_t c = 0; c < 3; ++c) {
            const V3 axis = kept_at(now, {x.lin[c], x.lin[3 + c], x.lin[6 + c]}, 0);
            for (size_t r = 0; r < 3; ++r) l.at.lin[r * 3 + c] = axis[r] * e.scale;
        }
    if (e.by == WornEffect::By::Dust && e.ground == static_cast<uint8_t>(StepGround::Water))   // at the water's surface
        l.at.pos[2] = now.map ? now.map->water : now.slope.on ? -now.slope.height(l.at.pos[0], l.at.pos[1]) : 0;
}

void Trail::foot_down(int side, const Now& now) {
    const int ball = rig_.ball[side];
    if (ball < 0 || static_cast<size_t>(ball) >= now.pose->size()) return;
    const std::vector<WornEffect>& all = live_->effects;
    for (const bool off : {false, true}) {   // the main hand's own footprint, else the off hand's
        bool any = false;
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].by == WornEffect::By::Step && all[i].off_hand == off) start(i, ball, now), any = true;
        if (any) return;
    }
    for (size_t i = 0; i < all.size(); ++i)
        if (all[i].by == WornEffect::By::Dust && all[i].ground == static_cast<uint8_t>(now.ground)) start(i, ball, now);
}

void Trail::foot_up(int side, const Now& now) {
    if (!live_->prints || !keeps_prints(now.ground)) return;
    if (std::any_of(live_->effects.begin(), live_->effects.end(), [](const WornEffect& e) { return e.by == WornEffect::By::Step; })) return;
    const bool paws = live_->prints->paws;
    const int heel = paws ? rig_.ball[side] : rig_.ankle[side], toes = paws ? rig_.foot[side] : rig_.ball[side];
    const int other = rig_.ball[1 - side], ball = rig_.ball[side];
    for (const int b : {heel, toes, other, ball})
        if (b < 0 || static_cast<size_t>(b) >= now.pose->size()) return;
    const auto pos = [&](int b) {
        const float* p = (*now.pose)[static_cast<size_t>(b)].pos;
        return kept_at(now, {p[0], p[1], p[2]}, 1);
    };
    V3 at = pos(ball);
    GroundAt g;
    if (now.map) {
        if (now.map->ground) g = now.map->ground(at);
        if (!g.there) return;
    } else if (now.slope.on) {
        g = now.slope.at(at[0], at[1]);
    }
    at[2] = -g.height - kOffGround;
    const V3 on_ground = at - travelled_;
    if (printed_[side] && length(on_ground - last_print_[static_cast<size_t>(side)]) < kPrintApart) return;
    V3 ahead = pos(toes) - pos(heel);
    ahead[2] = 0;
    if (length(ahead) < 1e-3f) return;
    ahead = ahead * (1 / length(ahead));
    // Down with the slope, and lying on it.
    const V3 normal{g.normal[0], g.normal[1], g.normal[2]};
    ahead = ahead - normal * dot(ahead, normal);
    ahead = ahead * (1 / std::max(length(ahead), 1e-6f));
    V3 right = cross(ahead, normal);
    // From the left foot to the right one; feet that cross say nothing.
    if (const float across = dot(pos(rig_.ball[1]) - pos(rig_.ball[0]), right); std::fabs(across) > 4 && !printed_[0] && !printed_[1])
        right_ = across < 0 ? -1.0f : 1.0f;
    right = right * right_;
    Mark m;
    m.on_ground = on_ground;
    m.ahead = ahead * live_->prints->half;
    m.side = right * live_->prints->half;
    m.left = side == 0;
    dice_ = dice_ * 1664525u + 1013904223u;
    m.life = kPrintLife + (dice_ >> 8) / double(1u << 24);
    if (prints_.size() >= kMostPrints) prints_.erase(prints_.begin());
    prints_.push_back(m);
    last_print_[static_cast<size_t>(side)] = on_ground;
    printed_[side] = true;
}

void Trail::step(const Now& now) {
    if (!live_ || !now.rig || !now.pose || !now.playing || now.pose->size() != now.rig->size()) return;
    read_rig(*now.rig);
    clock_ += now.seconds;
    for (Left& l : left_) l.age += now.seconds;
    for (Mark& m : prints_) m.age += now.seconds;

    // How far the ground went by, and the marks of the clip that counts most.
    V3 way{};
    float weights = 0;
    const TrailClip* first = nullptr;
    for (const TrailClip& c : *now.playing) {
        if (!c.clip || !(c.weight > 0)) continue;
        if (!first || c.weight > first->weight) first = &c;
        if (now.map) continue;
        Speed& speed = speeds_[c.clip];
        if (speed.duration != c.clip->duration || speed.says != c.clip->moveSpeed)
            speed = {c.clip->duration, c.clip->moveSpeed, ground_velocity(*c.clip, *now.rig)};
        weights += c.weight;
        if (const auto last = last_.find(c.clip); last != last_.end())
            if (const auto on = gone(*c.clip, last->second, c.time)) way = way + speed.is * static_cast<float>(*on * c.weight);
    }
    if (weights > 0) way = way * (1 / weights);
    if (now.slope.on && now.slope.step == 0) way[2] = -(now.slope.height(way[0], way[1]) - now.slope.height(0, 0));
    travelled_ = travelled_ + way;
    for (Left& l : left_)
        if (!l.follows)
            for (int k = 0; k < 3; ++k) l.at.pos[k] += way[static_cast<size_t>(k)];

    if (now.body_clip != body_clip_) {
        body_clip_ = now.body_clip;
        begins_ = true;
    }
    for (Left& l : left_)   // the emote is over, which stops all it shows
        if (const WornEffect& e = live_->effects[l.effect]; e.by == WornEffect::By::Emote && !plays_clip(body_clip_, e.emote))
            if (l.stop < 0 ? l.loop || e.fades : l.stop > l.age) l.stop = l.age, l.fades = e.fades;
    if (first) {
        const auto last = last_.find(first->clip);
        const auto on = last == last_.end() ? std::nullopt : gone(*first->clip, last->second, first->time);
        if (on && *on > 0) {
            for (const auto& m : first->clip->marks) {
                if (!passed(*first->clip, m.at, last->second, first->time)) continue;
                for (int s = 0; s < 2; ++s) {
                    if (m.token == marks().down[s]) foot_down(s, now);
                    if (m.token == marks().up[s]) foot_up(s, now);
                    if (m.token != marks().splash[s] || !(first->clip->moveSpeed > 1)) continue;
                    for (size_t i = 0; i < live_->effects.size(); ++i)
                        if (live_->effects[i].by == WornEffect::By::Splash) start(i, rig_.hand[s], now);
                }
            }
            if (first->time < last->second) begins_ = true;   // the next round
        }
        if (begins_ && now.body_clip && on && *on > 0) {
            begins_ = false;
            for (size_t i = 0; i < live_->effects.size(); ++i) {
                const WornEffect& e = live_->effects[i];
                if (e.by != WornEffect::By::Emote || !plays_clip(now.body_clip, e.emote)) continue;
                const bool goes_on = !e.once() && std::any_of(left_.begin(), left_.end(), [&](const Left& l) { return l.effect == i && l.stop < 0; });
                if (!goes_on) start(i, bones_[i], now);
            }
        }
    }
    last_.clear();
    for (const TrailClip& c : *now.playing)
        if (c.clip) last_[c.clip] = c.time;

    for (Left& l : left_)
        if (l.follows) place(l, now);
    std::erase_if(left_, [&](const Left& l) {
        const WornEffect& e = live_->effects[l.effect];
        const double speed = e.speed > 0 ? e.speed : 1.0;
        if (l.loop && l.stop < 0) return false;
        double all = 0;
        for (const double s : e.lengths) all += s;
        if (l.fades) return l.age > (l.loop ? l.stop + kFade : std::min(l.stop + kFade, all / speed + e.tail));
        // One that is stopped plays the round it is in, or its end part.
        const double end = l.stop < 0 ? all / speed : l.stop + (l.loop && !e.lengths.empty() ? e.lengths.back() / speed : 0);
        return l.age > end + e.tail;
    });
    std::erase_if(prints_, [](const Mark& m) { return m.age > m.life; });
    for (Left& l : left_)
        if (l.fades) l.strength = static_cast<float>(std::clamp(1 - (l.age - l.stop) / kFade, 0.0, 1.0));
    if (!any()) travelled_ = {}, printed_[0] = printed_[1] = false;
}

std::vector<Trail::Print> Trail::prints() const {
    std::vector<Print> out;
    out.reserve(prints_.size());
    for (const Mark& m : prints_)
        out.push_back({m.on_ground + travelled_, m.ahead, m.side, m.left, static_cast<float>(std::clamp((m.life - m.age) / kPrintFade, 0.0, 1.0))});
    return out;
}

} // namespace castlemist::extract
