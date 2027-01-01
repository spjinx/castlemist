#include "castlemist/skillfx/skill_timeline.h"

#include "castlemist/skillfx/effects.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

namespace castlemist::skillfx {

namespace ex = castlemist::extract;
namespace model = castlemist::model;

namespace {

/// How long an effect with no known length is on show, in seconds.
constexpr double kShortLook = 1.0;
/// Longer than this is not worth watching to the end.
constexpr double kLongLook = 12.0;
/// The last sparks of an effect are waited for this long.
constexpr double kLongestAfter = 3.0;
/// Farther away the dummy would be a dot.
constexpr float kFarthest = 600.f, kNearest = 70.f, kMelee = 130.f;

/// Triggers of a sequence: 0 ends the cast, 1 fires, 3 hits, 4 hits too when it is in a streak, 7 and 8 start the
/// main and off hand's streak, 9 and 10 stop them. docs/research/gw2-skill-effects.md.
constexpr uint64_t kCastEnd = 0, kFireTrigger = 1, kHit = 3, kHitInStreak = 4, kStreakOn = 7, kStreakOff = 9;
/// A mark right at a streak's start is not a hit yet.
constexpr double kStreakBeforeHit = 0.05;

struct Beat {
    uint8_t trigger = 0;
    double at = 0;
};

std::vector<Beat> beats_of(const model::AnimSequenceData& data, const ex::SkillPlan& plan, double speed) {
    // Every pass of a step fires the triggers that lie in it.
    std::vector<double> begins;
    double at = 0;
    for (const model::AnimSequenceStep& s : data.steps) begins.push_back(at), at += ex::sequence_step_ms(s) / 1000.0;
    std::vector<Beat> out;
    const double whole = at;
    for (const model::AnimSequenceTrigger& t : data.triggers) {
        const double when = t.time / 1000.0;
        // The step that holds it; one right on the border belongs to the next.
        size_t step = 0;
        while (step + 1 < begins.size() && when >= begins[step + 1]) ++step;
        bool any = false;
        for (const ex::SkillStepRun& run : plan.steps)
            if (size_t(run.step) == step) {
                out.push_back({t.trigger, run.begin + (when - begins[step]) / speed});
                any = true;
            }
        if (!any) out.push_back({t.trigger, std::min(when, whole) / speed});
    }
    std::ranges::stable_sort(out, {}, &Beat::at);
    return out;
}

bool seen_or_heard(const SkillPart& p) { return p.model || p.sound || !p.cues.empty() || p.picture || glows(p) || p.shake; }

/// What the game shows for a hit when neither the skill nor the weapon skin has a look for it.
SkillPart common_hit(uint8_t damage, uint32_t hit) {
    SkillPart p;
    p.moment = hit;
    p.place = place::kOwnEdge;
    p.kind = 6;
    switch (damage) {
        case 0: p.model = 819396, p.sound = 819395; break;
        case 2: p.model = 52719, p.sound = 52718; break;
        case 3: p.model = 52744, p.sound = 52741; break;
        case 4: p.model = 52773, p.sound = 52770; break;
        default: p.model = 52823; break;
    }
    p.clip = model::tokenizeBoneName("hitt");
    return p;
}

/// The looks and sounds of one kind of hit, each as the numbers that make it: the two kinds are often the same.
std::vector<std::array<uint64_t, 6>> looks_of(const std::vector<SkillPart>& parts, uint32_t hit) {
    std::vector<std::array<uint64_t, 6>> out;
    for (const SkillPart& p : parts) {
        if (!(p.moment & hit) || !seen_or_heard(p)) continue;
        uint64_t more = 0;
        for (const auto& [name, delay] : p.cues) more = more * 31 + name;
        if (!p.model && !p.sound && !p.picture && p.cues.empty()) more = uint64_t(p.pack) << 32 | p.offset;   // a glow, a shake: known by its object
        out.push_back({p.model, p.sound, p.picture, p.clip, std::bit_cast<uint32_t>(p.scale), more});
    }
    std::ranges::sort(out);
    return out;
}

}  // namespace

const char* skill_note_text(SkillNote note) {
    switch (note) {
        case SkillNote::NoAnimation: return "This skill has no animation of its own. It happens at once.";
        case SkillNote::NoSequence: return "The animation this skill names is not in the game's files.";
        case SkillNote::ServerMoment:
            return "The game's server starts some of the effects. When and where is not in the files, so they show at the target, or where you stand, when the skill fires. A field on the ground stays three seconds here.";
        case SkillNote::ProjectileSpeed: return "How fast the shot flies is not in the files. We use the middle of the skills that say it.";
        case SkillNote::BodyEffects: return "This skill also does something we cannot show yet, such as another skin on a body.";
        case SkillNote::UnknownMoment: return "We do not know yet when some effects of this skill play. They are not shown.";
        case SkillNote::ShotPath: return "How the shot flies is not in the files. Here it flies in an arc.";
        case SkillNote::AimModel: return "While you aim, the game shows the area with a model, not with a circle. It is not shown.";
        case SkillNote::PlainHit: return "This skill has no look of its own for the hit. The game shows a plain one.";
        case SkillNote::NothingToSee: return "The files hold no animation and no effect for this skill.";
        case SkillNote::Distance: return "The skill moves you. How far is up to the server, so the way here is a guess.";
        case SkillNote::Spot: return "This skill works on a spot of the ground. The skill does not say what you see there, such as the look of a well.";
    }
    return "";
}

const model::AnimSequenceData* find_sequence(const std::vector<model::AnimSequence>& sequences, uint64_t sequence, uint64_t variant) {
    if (!sequence) return nullptr;
    for (const model::AnimSequence& s : sequences) {
        if (s.sequence != sequence) continue;
        for (const model::AnimSequenceData& d : s.animationData)
            if (d.token == variant) return &d;
        for (const model::AnimSequenceData& d : s.animationData)
            if (d.token == 0) return &d;
        return s.animationData.empty() ? nullptr : &s.animationData.front();
    }
    return nullptr;
}

float SkillTimeline::travelled(double seconds) const {
    if (path.empty() || seconds <= path.front().first) return 0.f;
    for (size_t i = 1; i < path.size(); ++i)
        if (seconds < path[i].first) {
            const double span = path[i].first - path[i - 1].first;
            const float part = span > 0 ? float((seconds - path[i - 1].first) / span) : 1.f;
            return path[i - 1].second + (path[i].second - path[i - 1].second) * part;
        }
    return path.back().second;
}

SkillTimeline make_timeline(const BookSkill& skill, const model::AnimSequenceData* data, const ex::SkillClip& clip,
                            const BookSkin* skin, const TimelineOptions& options) {
    SkillTimeline out;
    out.skill = skill.id;
    out.parts = parts_with_skin(skill, skin);
    // Each place of a streak plays its first entry and no other.
    for (const uint32_t place : {moment::kStreakMain, moment::kStreakMain2, moment::kStreakOff, moment::kStreakOff2}) {
        const auto first = std::ranges::find_if(out.parts, [&](const SkillPart& p) { return p.moment & place; });
        if (first != out.parts.end())
            std::erase_if(out.parts, [place, only = first->entry](const SkillPart& p) { return (p.moment & place) && p.entry != only; });
    }
    out.two_sides = std::ranges::any_of(out.parts, [](const SkillPart& p) { return p.own_only || p.side != (kFriends | kFoes); });
    std::erase_if(out.parts, [&](const SkillPart& p) { return !(p.side & (options.foe ? kFoes : kFriends)) || (options.foe && p.own_only); });
    out.critical = options.critical;
    const uint32_t hit = options.critical ? moment::kHitCritical : moment::kHitTarget;
    {   // a kind without an entry of its own looks as the common hit
        std::vector<SkillPart> both = out.parts;
        for (const uint32_t one : {moment::kHitTarget, moment::kHitCritical})
            if (std::ranges::none_of(out.parts, [one](const SkillPart& p) { return p.moment & one; })) both.push_back(common_hit(skill.damage, one));
        out.two_hits = looks_of(both, moment::kHitTarget) != looks_of(both, moment::kHitCritical);
    }
    out.ground_aimed = skill.ground_aimed();
    out.radius = skill.radius;
    if (skill.has_ring()) out.aim = {true, skill.radius, skill.min_range, skill.range, skill.ring};
    else if (skill.ground_aimed() && skill.aims_with_model) out.notes.push_back(SkillNote::AimModel);
    const double speed = skill.fixed_speed ? 1.0 : std::max(0.05, options.speed);
    ex::SkillOptions how;
    how.speed = speed;
    how.repeats = std::max(1, options.repeats);

    std::vector<Beat> beats;
    if (data) {
        out.plan = ex::plan_skill(*data, clip, how);
        beats = beats_of(*data, out.plan, speed);
    } else {
        out.notes.push_back(skill.sequence[skill.way()] ? SkillNote::NoSequence : SkillNote::NoAnimation);
    }
    const double anim_end = out.plan.total;
    const auto times = [&](uint64_t first, uint64_t last) {
        std::vector<double> t;
        for (const Beat& b : beats)
            if (b.trigger >= first && b.trigger <= last) t.push_back(b.at);
        return t;
    };
    // The hits: the marks for one, and those in the middle of a streak (a flurry has one in each).
    const std::vector<double> marked = times(kHit, kHit);
    std::vector<double> hits = marked;
    for (const double t : times(kHitInStreak, kHitInStreak))
        for (const double from : times(kStreakOn, kStreakOn + 1)) {
            const std::vector<double> stops = times(kStreakOff, kStreakOff + 1);
            const auto to = std::ranges::upper_bound(stops, from);
            if (t < from + kStreakBeforeHit || (to != stops.end() && t > *to)) continue;
            if (std::ranges::none_of(hits, [&](double h) { return std::abs(h - t) < 1e-3; })) hits.push_back(t);
            break;
        }
    std::ranges::sort(hits);
    std::vector<double> fires = times(kFireTrigger, kFireTrigger);
    const std::vector<double> ends = times(kCastEnd, kCastEnd);
    const size_t fire_marks = fires.size();
    // Without a mark of its own a skill fires as it hits, else at once.
    if (fires.empty()) fires.push_back(hits.empty() ? 0.0 : hits.front());
    // Shots leave as the skill fires, or at the hit marks when there are more of those. No mark: a bit before the middle.
    std::vector<double> leaves = marked.size() > fire_marks ? marked : fire_marks ? fires : std::vector{anim_end * 0.45};
    if (skill.shots > 1 && leaves.size() == 1)
        for (int n = 1; n < std::min<int>(skill.shots, 12); ++n) leaves.push_back(leaves.front() + n * (skill.shots_gap_ms / 1000.0));
    out.cast_end = !ends.empty() ? ends.back() : anim_end;

    const auto has = [&](uint32_t moments) { return std::ranges::any_of(out.parts, [&](const SkillPart& p) { return p.moment & moments; }); };
    const bool flies = has(moment::kProjectile | moment::kProjectileEnd);

    // The dummy stands where the skill reaches it.
    if (options.distance > 0) out.distance = options.distance;
    else if (skill.range > kMelee) out.distance = std::clamp(std::max(skill.range * 0.5f, skill.min_range), kMelee, kFarthest);
    else out.distance = std::clamp(skill.range * 0.75f, kNearest, kMelee);

    // The way of the body.
    if (data) {
        double way = 0, at = 0;
        for (const ex::SkillStepRun& run : out.plan.steps) {
            const model::AnimSequenceStep& s = data->steps[size_t(run.step)];
            if (!s.hasMove || s.velocity[0] == 0.f) continue;
            if (out.path.empty() || at < run.begin) out.path.emplace_back(run.begin, float(way));
            way += double(s.velocity[0]) * s.moveDuration / 1000.0;
            at = run.end;
            out.path.emplace_back(at, float(way));
        }
        // It ends in front of the dummy, not in it.
        const float room = out.distance - 2 * kBodyRadius;
        if (way > room && skill.range > kMelee) for (auto& p : out.path) p.second = float(p.second / way * std::max(room, 0.f));
        if (!out.path.empty()) out.notes.push_back(SkillNote::Distance);
    }

    if (flies) {
        for (const double at : leaves) {
            const double way = std::max(0.f, out.distance - out.travelled(at) - kShotStops);
            out.flights.push_back({at, at + way / shot_speed(skill), skill.shot_path ? skill.shot_path : uint8_t(1)});
        }
        if (!(skill.shot_speed > 0)) out.notes.push_back(SkillNote::ProjectileSpeed);
        if (!skill.shot_path) out.notes.push_back(SkillNote::ShotPath);
    }

    if ((flies || !hits.empty()) && !has(hit)) {
        out.parts.push_back(common_hit(skill.damage, hit));
        out.notes.push_back(SkillNote::PlainHit);
    }

    const auto length = [&](const SkillPart& p) {
        double s = options.length ? options.length(p) : -1.0;
        if (p.last_ms) s = std::max(s, p.last_ms / 1000.0);
        for (const auto& [name, delay] : p.cues) s = std::max(s, double(delay));
        return std::min(s >= 0 ? s / (p.last_ms ? 1.0 : double(p.speed)) : kShortLook, kLongLook);
    };
    std::vector<double> last(out.parts.size(), -1e9);
    const auto add = [&](int part, double at, On on, double until = -1, int flight = -1) {
        const SkillPart& p = out.parts[size_t(part)];
        SkillItem i;
        i.part = part;
        i.rate = p.real_time ? 1.0 : speed;
        i.begin = at + p.delay_ms / 1000.0 / i.rate;
        // An effect with a pause of its own does not start again before that is over.
        if (p.pause_ms && i.begin - last[size_t(part)] < p.pause_ms / 1000.0) return;
        last[size_t(part)] = i.begin;
        i.stopped = until >= 0;
        i.end = i.stopped ? std::max(until, i.begin) : i.begin + length(p) / i.rate;
        i.on = on;
        i.flight = flight;
        out.items.push_back(i);
    };
    // A held effect goes with the skill. A skill without an animation holds it for a look.
    const double held_until = anim_end > 0 ? out.cast_end : kShortLook;
    const auto at_fire = [&](int n) {
        const uint32_t m = out.parts[size_t(n)].moment;
        for (const double t : fires) add(n, t, On::Caster, m & moment::kHeld ? std::max(held_until, t) : -1.0);
    };
    bool unseen = false, by_server = false, unknown = false;
    for (int n = 0; n < int(out.parts.size()); ++n) {
        const SkillPart& p = out.parts[size_t(n)];
        if (!seen_or_heard(p)) {
            unseen = true;
            continue;
        }
        const uint32_t m = p.moment;
        if (m & moment::kUnknown) unknown = true;
        if (m & (moment::kCast | moment::kCastWeapon)) add(n, 0, On::Caster, held_until);
        if (m & moment::kFire) at_fire(n);
        for (const auto& [on, off] : {std::pair(m & (moment::kStreakMain | moment::kStreakOff), 0u),
                                      std::pair(m & (moment::kStreakMain2 | moment::kStreakOff2), 1u)}) {
            if (!on) continue;
            const std::vector<double> begin = times(kStreakOn + off, kStreakOn + off), end = times(kStreakOff + off, kStreakOff + off);
            for (size_t k = 0; k < begin.size(); ++k) {
                const auto stop = std::ranges::upper_bound(end, begin[k]);
                add(n, begin[k], On::Caster, stop != end.end() ? *stop : k + 1 < begin.size() ? begin[k + 1] : out.cast_end);
            }
        }
        if (m & moment::kHitWeapon) {   // as the target is hit, so with a shot when that arrives
            if (flies) for (const SkillFlight& f : out.flights) add(n, f.end, On::Caster);
            else for (const double t : hits.empty() ? fires : hits) add(n, t, On::Caster);
        }
        if (m & hit) {
            if (flies) for (const SkillFlight& f : out.flights) add(n, f.end, On::Target);
            else for (const double t : hits.empty() ? fires : hits) add(n, t, On::Target);
        }
        if (m & moment::kProjectile)
            for (int f = 0; f < int(out.flights.size()); ++f) add(n, out.flights[size_t(f)].begin, On::Projectile, out.flights[size_t(f)].end, f);
        if (m & moment::kProjectileEnd)
            for (const SkillFlight& f : out.flights) add(n, f.end, On::Ground);
        if (m & moment::kByServer) {
            by_server = true;
            // At the target when the skill goes there, else where the caster stands.
            const double at = flies ? out.flights.front().end : fires.front();
            add(n, at, flies || skill.ground_aimed() ? On::Ground : On::Caster, options.loops && options.loops(p) ? at + kServerHolds : -1.0);
        }
    }
    if (by_server) out.notes.push_back(SkillNote::ServerMoment);
    if (skill.ground_aimed() && !flies && std::ranges::none_of(out.items, [](const SkillItem& i) { return i.on == On::Ground; }))
        out.notes.push_back(SkillNote::Spot);
    if (unseen) out.notes.push_back(SkillNote::BodyEffects);
    if (unknown) out.notes.push_back(SkillNote::UnknownMoment);
    if (!data && out.items.empty()) out.notes = {SkillNote::NothingToSee};
    std::ranges::stable_sort(out.items, {}, &SkillItem::begin);

    for (const Beat& b : beats) {
        if (b.trigger == kFireTrigger) out.marks.push_back({MarkKind::Fire, b.at});
    }
    if (!flies) for (const double t : hits) out.marks.push_back({MarkKind::Hit, t});
    for (const SkillFlight& f : out.flights) out.marks.push_back({MarkKind::Impact, f.end});
    if (!ends.empty()) out.marks.push_back({MarkKind::CastEnd, ends.back()});
    for (const SkillItem& i : out.items) {
        const SkillPart& p = out.parts[size_t(i.part)];
        if (p.model || p.picture) out.marks.push_back({MarkKind::Effect, i.begin});
        if (p.sound || !p.cues.empty()) out.marks.push_back({MarkKind::Sound, i.begin});
    }
    std::ranges::stable_sort(out.marks, [](const SkillMark& a, const SkillMark& b) { return std::pair(a.at, a.kind) < std::pair(b.at, b.kind); });
    const auto twice = std::ranges::unique(out.marks, [](const SkillMark& a, const SkillMark& b) { return a.kind == b.kind && std::abs(a.at - b.at) < 1e-6; });
    out.marks.erase(twice.begin(), twice.end());

    out.total = std::max(anim_end, out.cast_end);
    for (const SkillItem& i : out.items)
        out.total = std::max(out.total, i.end + (options.after ? std::clamp(options.after(out.parts[size_t(i.part)], i), 0.0, kLongestAfter) : 0.0));
    for (const SkillFlight& f : out.flights) out.total = std::max(out.total, f.end);
    return out;
}

double shot_speed(const BookSkill& s) {
    if (s.shot_speed > 0) return s.shot_speed;
    switch (s.launch_from) {
        case 1: return 1500;
        case 2: return 1800;
        case BookSkill::kNoLaunch: return 700;
        default: return 800;
    }
}

FlightSpot flight_spot(const SkillFlight& f, const std::array<float, 3>& from, const std::array<float, 3>& aim, double seconds) {
    constexpr float kGravity = 385.8f;
    const auto place = [&](double at) {
        const double whole = f.end - f.begin;
        const float part = whole > 0 ? float(std::clamp((at - f.begin) / whole, 0.0, 1.0)) : 1.f;
        const float dx = aim[0] - from[0], dy = aim[1] - from[1], level = std::hypot(dx, dy);
        const float reach = level > kShotStops ? (level - kShotStops) / level : 0.f;
        std::array<float, 3> p{from[0] + dx * reach * part, from[1] + dy * reach * part, from[2] + (aim[2] - from[2]) * part};
        if (f.path == 1) p[2] += kGravity / 2 * float(whole * whole) * part * (1 - part);
        // Along the ground it drops from the hand in the first eighth of a second.
        const float low = f.path == 2 ? 39.f : f.path == 8 ? 24.f : f.path == 32 ? 57.5f : 0.f;
        if (low > 0) p[2] = from[2] + (low - from[2]) * float(std::clamp((at - f.begin) / 0.12, 0.0, 1.0));
        return p;
    };
    FlightSpot s;
    s.at = place(seconds);
    const double step = std::max((f.end - f.begin) / 200, 1e-4), a = std::clamp(seconds, f.begin, std::max(f.begin, f.end - step));
    const auto p = place(a), q = place(a + step);
    const float length = std::hypot(q[0] - p[0], q[1] - p[1], q[2] - p[2]);
    s.way = length > 1e-6f ? std::array{(q[0] - p[0]) / length, (q[1] - p[1]) / length, (q[2] - p[2]) / length} : std::array{1.f, 0.f, 0.f};
    return s;
}

ItemSpot item_spot(const SkillTimeline& line, const SkillItem& item, double seconds) {
    constexpr float kPi = std::numbers::pi_v<float>;
    const SkillPart& p = line.parts[size_t(item.part)];
    ItemSpot s;
    switch (item.on) {
        case On::Projectile: {
            const SkillFlight& f = line.flights[size_t(item.flight)];
            const float way = f.end > f.begin ? float(std::clamp((seconds - f.begin) / (f.end - f.begin), 0.0, 1.0)) : 1.f;
            const float from = line.travelled(f.begin), to = line.distance - kShotStops;
            s.along = from + (to - from) * way;
            s.up = kBodyHeight * 0.65f;
            return s;
        }
        case On::Ground:
            s.along = line.distance;
            s.on_ground = true;
            return s;
        case On::Target:
        case On::Caster: break;
    }
    const bool target = item.on == On::Target;
    const uint32_t where = part_place(p);
    if (where & place::kEdges) {
        // Put down once, between the two: at the owner's edge it looks at the other one, at the other one's it looks back.
        const float caster = line.travelled(item.begin);
        const bool at_target = target == bool(where & place::kOwnEdge);
        s.along = at_target ? line.distance - (kBodyRadius - 12.f) : caster + (kBodyRadius - 12.f);
        s.turn = at_target ? kPi : 0.f;
        s.half_up = true;
        s.by_target = at_target;
        return s;
    }
    s.along = target ? line.distance : line.travelled(where ? seconds : item.begin);
    s.turn = target ? kPi : 0.f;
    s.on_bone = where != 0;
    s.turns = (where & place::kTurns) && !p.no_turn;
    return s;
}

uint32_t part_place(const SkillPart& p) { return weapon_of(p.moment) >= 0 ? place::kBody : p.place; }

bool glows(const SkillPart& p) { return p.glow && weapon_of(p.moment) < 0 && !(p.moment & (moment::kProjectile | moment::kProjectileEnd)); }

bool part_grows(const SkillPart& p) { return !p.same_size && (part_place(p) & place::kGrows); }

EffectSize part_size(const SkillPart& p) {
    EffectSize s = effect_size(p);
    s.with_body = s.with_body && part_grows(p);
    return s;
}

PartVerdict judge_part(const SkillTimeline& line, const SkillPart& p) {
    const auto noted = [&](SkillNote n) { return std::ranges::find(line.notes, n) != line.notes.end(); };
    constexpr uint32_t kBuffs = moment::kBuff | moment::kBuffFirst | moment::kBuffMain | moment::kBuffOff;
    if (p.moment & moment::kUnknown) return {PartShown::Not, SkillNote::UnknownMoment};
    if (p.moment & ((line.critical ? moment::kHitTarget : moment::kHitCritical) | kBuffs)) return {PartShown::Elsewhere, {}};
    if (!seen_or_heard(p)) return {PartShown::Not, SkillNote::BodyEffects};
    if (p.moment & moment::kByServer) return {PartShown::Partly, SkillNote::ServerMoment};
    // What waits for the shot is as sure as the shot.
    constexpr uint32_t kWithShot = moment::kProjectile | moment::kProjectileEnd | moment::kHitTarget | moment::kHitCritical | moment::kHitWeapon;
    if (!line.flights.empty() && (p.moment & kWithShot)) {
        if (noted(SkillNote::ProjectileSpeed)) return {PartShown::Partly, SkillNote::ProjectileSpeed};
        if (noted(SkillNote::ShotPath) && (p.moment & moment::kProjectile)) return {PartShown::Partly, SkillNote::ShotPath};
    }
    if ((p.moment & (moment::kCast | moment::kCastWeapon | moment::kFire | moment::kStreaks)) && noted(SkillNote::NoSequence))
        return {PartShown::Partly, SkillNote::NoSequence};
    return {};
}

SkillShow make_show(size_t count, const std::function<SkillTimeline(size_t, float)>& make, double longest) {
    SkillShow show;
    for (size_t n = 0; n < count; ++n) {
        SkillShow::Cast c;
        c.line = make(n, 0.f);
        show.distance = std::max(show.distance, c.line.distance);
        show.casts.push_back(std::move(c));
    }
    double at = 0;
    float gone = 0;
    for (size_t n = 0; n < count; ++n) {
        SkillShow::Cast& c = show.casts[n];
        // Never nearer than the two bodies can stand.
        const float left = std::max(show.distance - gone, 2 * kBodyRadius);
        if (std::abs(left - c.line.distance) > 0.5f) c.line = make(n, left);
        c.begin = at;
        c.from = gone;
        const double whole = std::max(c.line.plan.total, c.line.cast_end);
        double lasts = n + 1 < count ? c.line.cast_end : whole;
        if (longest > 0) lasts = std::clamp(lasts, std::min(kShortestTurn, longest), longest);
        at += lasts;
        c.end = at;
        gone += c.line.travelled(c.end - c.begin);
        const double rest = longest > 0 ? std::min(c.line.total, lasts + kShortestTurn) : c.line.total;   // what still glows after it
        show.total = std::max({show.total, c.end, c.begin + rest});
        for (SkillMark m : c.line.marks) {
            if (longest > 0 && m.at > lasts) continue;
            m.at += c.begin;
            show.marks.push_back(m);
        }
        for (const SkillNote note : c.line.notes)
            if (std::ranges::find(show.notes, note) == show.notes.end()) show.notes.push_back(note);
    }
    std::ranges::stable_sort(show.marks, {}, &SkillMark::at);
    return show;
}

int SkillShow::cast_at(double seconds) const {
    if (casts.empty() || (!steps.empty() && seconds < casts.front().begin)) return -1;
    int n = 0;
    for (int i = 1; i < int(casts.size()); ++i)
        if (seconds >= casts[size_t(i)].begin) n = i;
    return n;
}

const SkillStep* SkillShow::step_at(double seconds) const {
    const auto next = std::ranges::upper_bound(steps, seconds, {}, &SkillStep::begin);
    if (next == steps.begin()) return nullptr;
    const SkillStep& s = *(next - 1);
    return seconds < s.end || next == steps.end() ? &s : nullptr;   // a fight ends with a step
}

float SkillShow::turned(double seconds) const {
    const SkillStep* s = step_at(seconds);
    return s ? s->turn_from + (s->turn_to - s->turn_from) * s->part(seconds) : 0.f;
}

float SkillShow::travelled(double seconds) const {
    if (const SkillStep* s = step_at(seconds)) return s->from + (s->to - s->from) * s->part(seconds);
    const int n = cast_at(seconds);
    if (n < 0) return 0.f;
    const Cast& c = casts[size_t(n)];
    return c.from + c.line.travelled(std::min(seconds, c.end) - c.begin);
}

Shown how_much_shown(const SkillTimeline& line) {
    const auto noted = [&](SkillNote n) { return std::ranges::find(line.notes, n) != line.notes.end(); };
    if (noted(SkillNote::NothingToSee)) return Shown::Nothing;
    return noted(SkillNote::NoSequence) || noted(SkillNote::ServerMoment) || noted(SkillNote::BodyEffects) || noted(SkillNote::Spot) ||
                   noted(SkillNote::UnknownMoment)
               ? Shown::Partly
               : Shown::Fully;
}

}  // namespace castlemist::skillfx
