#include "castlemist/skillfx/creature_fight.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace castlemist::skillfx {

namespace {

constexpr float kMelee = 130.f;           ///< reach of a skill that names none, inches
constexpr float kNearStart = 250.f, kFarStart = 600.f, kUsualStart = 450.f;   ///< where the golem stands at first
constexpr double kLooksAway = 1.0;        ///< seconds it has not seen the golem yet
constexpr float kAwayAngle = 2.2f;        ///< radians it is turned away then
constexpr double kAfter = 1.2;            ///< seconds it stands when all is over
constexpr double kShortest = 0.3;         ///< seconds a skill without an animation takes
constexpr double kLongestStage = 45;      ///< seconds
constexpr int kMostCasts = 40;
constexpr double kForgets = 8;            ///< seconds until a skill is as likely as before
constexpr float kUnlikely = 0.05f;        ///< what one target alone does not call for can still happen
constexpr float kNoWeight = 0.01f;

struct Candidate {
    size_t skill = 0;
    MindSkill how;
    float reach = 0, nearest = 0;
    double recharge = 0;
    double again = 0, last = -1e9;        ///< on the fight's own clock
    int stage_used = -1;
};

/// A number from 0 to 1 that is the same each time.
float roll(uint32_t dice, uint32_t a, uint32_t b) {
    uint32_t h = dice * 2654435761u ^ (a + 1) * 2246822519u ^ (b + 1) * 3266489917u;
    h ^= h >> 15, h *= 2246822519u, h ^= h >> 13;
    return float(h & 0xFFFF) / 65535.f;
}

}  // namespace

std::vector<FightStage> fight_stages(const Mind& mind, int rank) {
    std::vector<FightStage> out(1);
    for (const MindSkill& s : mind.skills) {
        if (!s.at_rank(rank) || s.for_friends) continue;
        auto at = out.begin();
        if (s.buff && s.needs) {
            at = std::ranges::find(out, s.buff, &FightStage::buff);
            if (at == out.end()) at = out.insert(out.end(), FightStage{s.buff, {}});
        }
        if (std::ranges::find(at->skills, s.skill) == at->skills.end()) at->skills.push_back(s.skill);
    }
    if (out.front().skills.empty() && out.size() > 1) out.erase(out.begin());
    return out;
}

std::vector<const MindSkill*> strongest_first(const Mind& mind, int rank) {
    std::vector<const MindSkill*> out;
    for (const MindSkill& s : mind.skills) {
        if (!s.at_rank(rank)) continue;
        const auto same = std::ranges::find_if(out, [&](const MindSkill* o) { return o->skill == s.skill; });
        if (same == out.end()) out.push_back(&s);
        else if ((*same)->weight < s.weight) *same = &s;
    }
    std::ranges::stable_sort(out, std::greater{}, &MindSkill::weight);
    return out;
}

float skill_score(const MindSkill& skill, float health, float reach, float dice) {
    float v = std::max(skill.weight, kNoWeight);
    for (const MindFactor& f : skill.factors) switch (f.asks) {
            case Asks::Nothing: break;
            case Asks::Health: v *= f.at(health); break;
            case Asks::Distance: v *= f.at(reach); break;
            case Asks::Crowd:
            case Asks::Elsewhere: v *= std::max(f.at(0), kUnlikely); break;
            case Asks::Never: v *= f.at(0); break;
            case Asks::Chance: v *= std::max(f.at(dice), kUnlikely); break;
        }
    return v;
}

float skill_reach(const BookSkill& s) { return s.range > 0 ? s.range : std::max(kMelee, s.radius * 0.8f); }

Fight make_fight(const FightOrder& o, const std::vector<const BookSkill*>& skills,
                 const std::function<SkillTimeline(size_t, float)>& make) {
    Fight out;
    SkillShow& show = out.show;
    const auto place_of = [&](uint32_t id) {
        for (size_t i = 0; i < skills.size(); ++i)
            if (skills[i] && skills[i]->id == id) return int(i);
        return -1;
    };
    Mind bar;   // one without a list: its weapon's skills, all alike
    if (o.mind.skills.empty())
        for (const uint32_t id : o.who.weapon) bar.skills.push_back(MindSkill{.skill = id});
    const Mind& mind = o.mind.skills.empty() ? bar : o.mind;

    std::vector<Candidate> all;
    for (const MindSkill& s : mind.skills) {
        const int at = place_of(s.skill);
        if (at < 0 || !s.at_rank(o.rank) || s.for_friends) continue;
        const BookSkill& b = *skills[size_t(at)];
        all.push_back({.skill = size_t(at), .how = s, .reach = skill_reach(b), .nearest = b.min_range, .recharge = b.recharge_ms / 1000.0});
    }
    if (all.empty()) return out;
    std::vector<FightStage> stages = fight_stages(mind, o.rank);
    if (o.stage >= int(stages.size())) return out;

    const float body = std::max(o.who.radius, kBodyRadius);
    const float run = o.who.run >= 1 ? o.who.run : o.who.walk, walk = o.who.walk >= 1 ? o.who.walk : run;
    const bool moves = run >= 1;
    float start = mind.sees > 0 ? std::clamp(mind.sees * 0.6f, kNearStart, kFarStart) : kUsualStart;
    if (!moves) {   // it stays where it is, so the golem comes to it
        for (const Candidate& c : all) start = std::min(start, c.reach * 0.8f);
        start = std::max(start, 20.f);
    }
    show.distance = start + body + kBodyRadius;

    double t = 0, saved = 0;   // the show's clock; the fight's is ahead of it by the waits that were cut
    float along = 0;
    const auto step = [&](SkillStep::Kind kind, double seconds, float to, float turn_from = 0, float turn_to = 0) {
        if (seconds <= 0) return;
        show.steps.push_back({kind, t, t + seconds, along, to, turn_from, turn_to});
        t += seconds;
        along = to;
    };
    step(SkillStep::Stand, kLooksAway, 0, kAwayAngle, kAwayAngle);
    step(SkillStep::Turn, kAwayAngle / kTurnRate, 0, kAwayAngle, 0);

    const bool only = o.stage >= 0;
    const int count = only ? 1 : int(stages.size());
    const int most = count == 1 ? 14 : count <= 3 ? 8 : 5;
    const int expected = std::min(kMostCasts, most * count);
    const auto fewest = [&](size_t kinds) { return count > 1 ? 4 : std::clamp(int(kinds) * 3, 4, 10); };   // a fight goes on for a while
    for (int n = only ? o.stage : 0; n < (only ? o.stage + 1 : count); ++n) {
        const uint32_t buff = stages[size_t(n)].buff;
        const double stage_begin = t;
        const auto here = [&](const Candidate& c) {
            const bool own = c.how.buff && c.how.needs;
            if (c.how.buff && (c.how.buff == buff) != c.how.needs) return false;
            // A skill of the stage that is ready at once again would push out all others.
            return !(own && c.recharge <= 0 && c.stage_used == n);
        };
        std::vector<size_t> open;   // skills of the stage that have not been seen
        for (const Candidate& c : all)
            if (here(c) && (!buff || (c.how.buff == buff && c.how.needs))) open.push_back(c.skill);
        const int least = fewest(open.size());
        for (int casts = 0; casts < most && int(show.casts.size()) < kMostCasts && t - stage_begin < kLongestStage;) {
            const double clock = t + saved;
            const float health = 1.f - 0.9f * std::min(1.f, float(show.casts.size()) / float(std::max(1, expected - 1)));
            const float gap = std::max(0.f, show.distance - along - body - kBodyRadius);
            // The best that reaches; when none does, the one worth going nearer for.
            Candidate* best = nullptr;
            float most_likely = 0, go_to = gap;
            if (o.mind.skills.empty())   // the bar's order: the one that waits the longest, and it goes to where that reaches
                for (Candidate& c : all) {
                    const bool far = gap > c.reach + 0.5f;
                    if (c.again > clock + 1e-6 || gap < c.nearest || (far && !moves) || (best && c.last >= best->last)) continue;
                    best = &c, go_to = far ? c.reach * 0.9f : gap;
                }
            else for (const bool nearer : {false, true}) {
                if (best || (nearer && !moves)) break;
                for (size_t i = 0; i < all.size(); ++i) {
                    Candidate& c = all[i];
                    if (!here(c) || c.again > clock + 1e-6) continue;
                    float used = float(std::clamp((clock - c.last) / kForgets, 0.3, 1.0));
                    if (buff && c.how.buff != buff) used *= 0.5f;   // the stage's own skills are what there is to see
                    const float dice = roll(o.dice, uint32_t(show.casts.size()), uint32_t(i));
                    const auto look = [&](float at) {
                        if (at < c.nearest || at > c.reach + 0.5f) return;
                        const float v = skill_score(c.how, health, std::clamp(at / c.reach, 0.f, 1.f), dice) * used;
                        if (v > most_likely * 1.001f) most_likely = v, best = &c, go_to = at;
                    };
                    if (!nearer) look(gap);
                    else for (const float part : {0.9f, 0.7f, 0.5f, 0.3f, 0.1f}) if (c.reach * part < gap) look(c.reach * part);
                }
            }
            if (!best) {
                double again = std::numeric_limits<double>::infinity();
                for (const Candidate& c : all)
                    if (here(c) && c.again > clock) again = std::min(again, c.again);
                if (!std::isfinite(again)) break;   // nothing it has is of use now
                const double wait = again - clock, seen = std::min(wait, kLongestWait);
                step(SkillStep::Stand, seen, along);
                saved += wait - seen;
                if (casts + 1 >= least && open.empty()) break;
                continue;
            }
            if (go_to < gap) {
                const float way = gap - go_to;
                const bool runs = way > 120;
                step(runs ? SkillStep::Run : SkillStep::Walk, way / (runs ? run : walk), along + way);
            } else {
                step(SkillStep::Stand, show.casts.empty() ? 0.3 : kBetweenSkills, along);
            }
            SkillShow::Cast c;
            c.line = make(best->skill, show.distance - along);
            // It ends in front of the golem, not in it.
            const float room = std::max(0.f, show.distance - along - (body + kBodyRadius) * 0.9f);
            float way = 0;
            for (const auto& p : c.line.path) way = std::max(way, p.second);
            if (way > room) for (auto& p : c.line.path) p.second *= room / way;
            c.begin = t;
            c.from = along;
            c.stage = n;
            t += std::clamp(std::max(c.line.plan.total, c.line.cast_end), kShortest, kLongestCast);
            c.end = t;
            along += c.line.travelled(c.end - c.begin);
            for (SkillMark m : c.line.marks) {
                m.at += c.begin;
                show.marks.push_back(m);
            }
            for (const SkillNote note : c.line.notes)
                if (std::ranges::find(show.notes, note) == show.notes.end()) show.notes.push_back(note);
            show.casts.push_back(std::move(c));
            out.skill.push_back(best->skill);
            best->last = t + saved;
            best->again = t + saved + best->recharge;
            best->stage_used = n;
            std::erase(open, best->skill);
            ++casts;
            if (open.empty() && casts >= least) break;
            if (open.empty() && !only && count > 1) break;
        }
    }
    step(SkillStep::Stand, kAfter, along);
    show.total = t;   // an effect may last much longer: nobody waits for it
    std::ranges::stable_sort(show.marks, {}, &SkillMark::at);
    return out;
}

}  // namespace castlemist::skillfx
