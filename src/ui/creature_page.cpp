/// @file
/// @brief The page of a creature in the Skill preview (castlemist/ui/creature_page.h).

#include "castlemist/ui/creature_page.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace castlemist::ui::shell {

namespace fx = castlemist::skillfx;

namespace {

constexpr uint32_t kSkill = 64, kCreature = 67;
constexpr float kClose = 200;   ///< inches; a reach up to here is for a fight body to body

std::string whole(float v) {   // 1200 is "1,200"
    std::string s = std::to_string(std::lround(v));
    for (int at = static_cast<int>(s.size()) - 3; at > 0; at -= 3) s.insert(static_cast<size_t>(at), ",");
    return s;
}

std::string seconds(uint32_t ms) {
    char b[32];
    std::snprintf(b, sizeof b, "%.3g s", ms / 1000.0);
    return b;
}

} // namespace

std::string reach_words(const fx::BookSkill& s) {
    std::string out;
    if (s.range > kClose) out = s.min_range > 0 ? "Reaches from " + whole(s.min_range) + " to " + whole(s.range) + "." : "Reaches " + whole(s.range) + ".";
    else if (s.range > 0) out = "Close up, reaches " + whole(s.range) + ".";
    else if (s.radius > 0) out = "Around it, " + whole(s.radius) + " wide.";
    if (!out.empty()) out += " ";
    return out + (s.recharge_ms >= 100 ? "Ready again after " + seconds(s.recharge_ms) + "." : "Always ready.");
}

std::vector<std::string> behaviour_words(const fx::Mind* mind, float speed) {
    if (!mind || (!mind->can && mind->skills.empty() && mind->sees <= 0)) return {"The files do not say how it acts."};
    namespace does = fx::does;
    std::vector<std::string> out;
    const auto add = [&](std::string s) { out.push_back(std::move(s)); };
    const uint32_t can = mind->can;
    if (mind->sees > 0) add("It attacks when you come within " + whole(mind->sees) + ".");
    else add("The files do not say how near you can come before it attacks.");
    if (speed < 1) add("It stays in one place.");
    else if (can & does::kChase) add(mind->chase > 0 ? "It runs after you, up to " + whole(mind->chase) + "." : "It runs after you.");
    if (can & does::kPick) add("It picks one of you and stays on that one.");
    if (can & does::kFleeHurt) add("It runs away when it is badly hurt.");
    else if (can & does::kFlee) add("It can run away.");
    if (can & does::kEvade) add("It can dodge.");
    if (can & does::kGiveUp) add("It gives up when it cannot reach you.");
    if (mind->home > 0) add("It goes home when it is more than " + whole(mind->home) + " from its place.");
    else if (can & does::kHome) add(mind->chase > 0 ? "Then it goes back to its place." : "It goes home when it is too far from its place. The files do not say how far.");
    if (can & does::kFollow) add(mind->owner > 0 ? "It follows its owner and stays within " + whole(mind->owner) + "." : "It follows its owner.");
    if (can & does::kPatrol) add("It walks a set way.");
    if (can & does::kWander) add(mind->wanders > 0 ? "With nobody near it walks around, up to " + whole(mind->wanders) + " from its place." : "With nobody near it walks around.");
    return out;
}

CreaturePage creature_page(const fx::CreatureMind& who, const fx::CreatureMinds& minds, const fx::SkillBook& book, int rank,
                           const std::function<std::string(uint32_t, uint32_t)>& name) {
    CreaturePage p;
    p.creature = who.id;
    p.name = name(kCreature, who.id);
    if (p.name.empty()) p.name = "Creature " + std::to_string(who.id);
    p.rank = std::clamp(rank, 0, fx::kFightRanks - 1);
    const fx::Mind* mind = minds.mind_of(who);
    const auto can_play = [](const fx::BookSkill* s) { return s && (s->sequence[0] || s->sequence[1] || !s->parts.empty()); };
    const auto named = [&](uint32_t id) {
        std::string n = name(kSkill, id);
        return n.empty() ? "Skill " + std::to_string(id) : n;
    };
    const auto row = [&](uint32_t id) {
        CreaturePageRow r;
        r.skill = id;
        r.name = named(id);
        const fx::BookSkill* s = book.find(id);
        r.playable = r.in_fight = can_play(s);
        if (s) r.about = reach_words(*s);
        return r;
    };

    std::vector<fx::FightStage> stages;
    const auto stage_name = [&](size_t n) {
        if (!stages[n].buff) return std::string("At first");
        const std::string buff = name(kSkill, stages[n].buff);
        return buff.empty() ? "Phase " + std::to_string(n + 1) : buff;
    };
    if (mind && !mind->skills.empty()) {
        stages = fx::fight_stages(*mind, p.rank);
        for (const fx::MindSkill* s : fx::strongest_first(*mind, p.rank)) {
            CreaturePageRow r = row(s->skill);
            if (s->for_friends) r.about += " For its friends.", r.in_fight = false;
            if (s->buff && s->needs) {
                const auto at = std::ranges::find(stages, s->buff, &fx::FightStage::buff);
                const std::string buff = name(kSkill, s->buff);
                r.about += buff.empty() ? at != stages.end() ? " Only in " + stage_name(static_cast<size_t>(at - stages.begin())) + "." : " Only at times."
                                        : " Only with " + buff + ".";
            } else if (s->buff) {
                const std::string buff = name(kSkill, s->buff);
                r.about += buff.empty() ? " Not at all times." : " Not with " + buff + ".";
            }
            if (s->weight <= 0) r.about += " It does not pick this one by itself.";
            p.skills.push_back(std::move(r));
        }
        if (fx::rank_matters(*mind)) p.ranks = {"Normal", "Veteran", "Elite", "Champion", "Legendary"};
    } else {
        p.order_known = who.weapon.empty();
        for (const uint32_t id : who.weapon) p.skills.push_back(row(id));
    }
    p.fights = std::ranges::any_of(p.skills, &CreaturePageRow::in_fight);
    if (p.fights && stages.size() > 1) {
        p.stages.push_back("All, one after the other");
        for (size_t n = 0; n < stages.size(); ++n) p.stages.push_back(stage_name(n));
    }

    p.acts = behaviour_words(mind, std::max(who.run, who.walk));
    if (mind) {
        p.sees = mind->sees;
        p.home = mind->home > 0 ? mind->home : mind->chase;
        if (p.sees > 0) p.ring_words = "Red: it attacks from here.";
        if (p.home > 0) p.ring_words += std::string(p.ring_words.empty() ? "" : " ") + (mind->home > 0 ? "Blue: it goes home from here." : "Blue: it stops running after you.");
    }
    const auto shows = [&](int n) {
        const fx::MindShow* s = minds.show(n);
        return s && (s->sequence || !s->parts.empty());
    };
    p.hides = shows(who.hides);
    p.appears = shows(who.appears);
    return p;
}

} // namespace castlemist::ui::shell
