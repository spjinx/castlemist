#include "castlemist/skillfx/pairing.h"

#include <functional>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <regex>
#include <tuple>
#include <utility>

namespace castlemist::skillfx {

namespace {

constexpr uint64_t kRepeatMs = 500;

/// The 12 bytes from dst_agent on (dst then value) as packed by arcdps' position / ground events.
void packed12(const EvtcEvent& e, uint8_t out[12]) {
    std::memcpy(out, &e.dst, 8);
    std::memcpy(out + 8, &e.value, 4);
}

float median(std::vector<float> v) {
    if (v.empty()) return 0.f;
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
}

bool is_effect_event(uint8_t sc) {
    return sc == evtc::kEffectGround || sc == evtc::kEffectAgent || sc == evtc::kEffectOld1 || sc == evtc::kEffectOld2;
}

}  // namespace

namespace {
std::vector<Pairing> pair_by(const std::vector<EvtcLog>& logs, const std::function<bool(const EvtcAgent&)>& recorder,
                             const std::set<uint32_t>& marker_buffs, uint32_t window_ms, uint32_t min_count);
}  // namespace

std::vector<Pairing> pair_effects(const std::vector<EvtcLog>& logs, uint32_t elite_spec,
                                  const std::set<uint32_t>& marker_buffs, uint32_t window_ms, uint32_t min_count) {
    return pair_by(logs, [elite_spec](const EvtcAgent& a) { return a.elite == elite_spec; }, marker_buffs, window_ms,
                   min_count);
}

std::vector<Pairing> pair_effects_for_profession(const std::vector<EvtcLog>& logs, uint32_t profession,
                                                 const std::set<uint32_t>& marker_buffs, uint32_t window_ms,
                                                 uint32_t min_count) {
    // Players only: an NPC's elite field is 0xFFFFFFFF and its prof is a species id.
    return pair_by(logs, [profession](const EvtcAgent& a) { return a.elite != 0xFFFFFFFFu && a.prof == profession; },
                   marker_buffs, window_ms, min_count);
}

namespace {
std::vector<Pairing> pair_by(const std::vector<EvtcLog>& logs, const std::function<bool(const EvtcAgent&)>& recorder,
                             const std::set<uint32_t>& marker_buffs, uint32_t window_ms, uint32_t min_count) {
    struct Marker {
        uint64_t time;
        uint32_t skill;
        bool cast;  // ANIMATIONSTART (else a buff application)
    };
    struct Occurrence {
        Guid effect;
        std::vector<Marker> candidates;  // markers within the window before it
        bool other = false;              // played on another agent (62's dst), e.g. the burning foe
        bool ground = false;             // statechange 60, with:
        float scale = 1.f, right = 0.f, forward = 0.f, up = 0.f;
        uint32_t duration = 0;
    };
    std::vector<Occurrence> occ;
    std::map<uint32_t, std::string> names;
    std::map<Guid, uint32_t> uses;       // every use of each effect by a recorder, paired or not
    std::map<uint32_t, uint32_t> casts;  // every marker of each skill
    for (const EvtcLog& log : logs) {
        std::set<uint64_t> player;
        for (const EvtcAgent& a : log.agents)
            if (recorder(a)) player.insert(a.addr);
        const std::map<uint32_t, Guid> guids = effect_guids(log);
        for (const auto& [id, name] : log.skills)
            if (!name.empty()) names.emplace(static_cast<uint32_t>(id), name);

        // Per player: one player's casts never claim another's effects.
        std::map<uint64_t, std::vector<Marker>> markers;
        for (const EvtcEvent& e : log.events) {
            if (!player.count(e.src)) continue;
            if (e.statechange == evtc::kAnimationStart) markers[e.src].push_back({e.time, e.skill_id, true});
            else if (e.statechange == evtc::kBuffApply && marker_buffs.count(e.skill_id))
                markers[e.src].push_back({e.time, e.skill_id, false});
            else continue;
            ++casts[e.skill_id];
        }
        for (auto& [src, v] : markers)
            std::stable_sort(v.begin(), v.end(), [](const Marker& a, const Marker& b) { return a.time < b.time; });

        // 2026-11-05: a minion's effects (spirit weapons: Shield of the Avenger's dome, Bow of Truth's
        // rain) are the summoner's: an agent whose events name a recorder's instid as master.
        std::map<uint16_t, uint64_t> inst_of;   // recorder instid -> addr
        for (const EvtcEvent& e : log.events)
            if (player.count(e.src) && e.src_instid) inst_of[e.src_instid] = e.src;
        std::map<uint64_t, uint64_t> owner;     // agent addr -> recorder addr
        for (uint64_t p : player) owner[p] = p;
        for (const EvtcEvent& e : log.events)
            if (e.src && !player.count(e.src) && e.src_master)
                if (auto m = inst_of.find(e.src_master); m != inst_of.end()) owner.emplace(e.src, m->second);

        std::map<std::pair<uint64_t, Guid>, uint64_t> last;  // repeats of one effect closer than kRepeatMs are one use
        std::map<uint64_t, std::array<float, 3>> pos;        // each player's last position, facing
        std::map<uint64_t, std::array<float, 2>> face;
        for (const EvtcEvent& e : log.events) {
            if (player.count(e.src) && (e.statechange == evtc::kPosition || e.statechange == evtc::kFacing)) {
                uint8_t b[12];
                packed12(e, b);
                float f[3];
                std::memcpy(f, b, 12);
                if (e.statechange == evtc::kPosition) pos[e.src] = {f[0], f[1], f[2]};
                else face[e.src] = {f[0], f[1]};
                continue;
            }
            if (!is_effect_event(e.statechange)) continue;
            auto ow = owner.find(e.src);
            // 2026-11-06: an agent effect with no source, played on a recorder, is the recorder's (Epilogue: Eternal
            // Oasis's orb Bmt2N.Dbp23, golem log 2026-11-05 123816: src 0, dst the player)
            if (ow == owner.end() && e.src == 0 && e.statechange == evtc::kEffectAgent && player.count(e.dst))
                ow = owner.find(e.dst);
            if (ow == owner.end()) continue;
            const uint64_t src = ow->second;   // the recorder (itself, or its minion's summoner)
            auto g = guids.find(e.skill_id);
            if (g == guids.end()) continue;
            auto l = last.find({src, g->second});
            if (l != last.end() && e.time - l->second < kRepeatMs) continue;
            last[{src, g->second}] = e.time;
            ++uses[g->second];
            Occurrence o{g->second, {}};
            o.other = e.statechange == evtc::kEffectAgent && e.dst != 0 && !player.count(e.dst);
            if (e.statechange == evtc::kEffectGround) {
                o.ground = true;
                const int16_t sc = static_cast<int16_t>(e.is_shields | (e.is_offcycle << 8));
                o.scale = sc == 0 ? 1.f : sc / 1000.f;
                o.duration = e.iff | (e.buff << 8) | (e.result << 16) | (static_cast<uint32_t>(e.is_activation) << 24);
                uint8_t b[12];
                packed12(e, b);
                int16_t v[6];
                std::memcpy(v, b, 12);
                auto p = pos.find(src);
                auto f = face.find(src);
                if (p != pos.end()) {
                    const float dx = v[0] * 10.f - p->second[0], dy = v[1] * 10.f - p->second[1];
                    const float dz = v[2] * 10.f - p->second[2];
                    float fx = 0.f, fy = 1.f;
                    if (f != face.end()) {
                        const float n = std::hypot(f->second[0], f->second[1]);
                        if (n > 1e-4f) fx = f->second[0] / n, fy = f->second[1] / n;
                    }
                    o.forward = dx * fx + dy * fy;
                    o.right = dx * fy - dy * fx;   // GW2: x east, y north, z down; right of facing (fx, fy)
                    o.up = -dz;
                }
            }
            for (const Marker& m : markers[src])
                if (m.time <= e.time && e.time - m.time <= window_ms) o.candidates.push_back(m);
            if (!o.candidates.empty()) occ.push_back(std::move(o));
        }
    }
    // A skill's score for an effect: the occurrences it is a candidate for. Each occurrence goes to
    // its best-scoring candidate; ties go to a cast, then to the latest marker.
    std::map<std::pair<uint32_t, Guid>, uint32_t> score;
    for (const Occurrence& o : occ) {
        std::set<uint32_t> skills;
        for (const Marker& m : o.candidates) skills.insert(m.skill);
        for (uint32_t s : skills) ++score[{s, o.effect}];
    }
    std::map<std::pair<uint32_t, Guid>, uint32_t> counts, others;
    std::set<std::pair<uint32_t, Guid>> lone;   // single sightings that are unambiguous (see below)
    struct Ground {
        std::vector<float> scale, right, forward, up, duration;
    };
    std::map<std::pair<uint32_t, Guid>, Ground> grounds;
    for (const Occurrence& o : occ) {
        const Marker* best = nullptr;
        for (const Marker& m : o.candidates) {
            if (!best) {
                best = &m;
                continue;
            }
            const auto key = [&](const Marker& x) { return std::make_tuple(score[{x.skill, o.effect}], x.cast, x.time); };
            if (key(m) > key(*best)) best = &m;
        }
        ++counts[{best->skill, o.effect}];
        // 2026-11-05: a skill recorded once (a utility in a log of every skill) keeps its one sighting
        // when nothing else could have played it (its cast the only candidate) and the effect plays
        // nowhere else in the logs (not recurring noise such as burning ticks).
        bool only = true;
        for (const Marker& m : o.candidates) only = only && m.skill == best->skill;
        if (only && casts[best->skill] == 1 && uses[o.effect] == 1) lone.insert({best->skill, o.effect});
        if (o.other) ++others[{best->skill, o.effect}];
        if (o.ground) {
            Ground& g = grounds[{best->skill, o.effect}];
            g.scale.push_back(o.scale);
            g.right.push_back(o.right);
            g.forward.push_back(o.forward);
            g.up.push_back(o.up);
            g.duration.push_back(static_cast<float>(o.duration));
        }
    }
    std::vector<Pairing> out;
    for (const auto& [key, n] : counts) {
        if (n < min_count && !(n == 1 && lone.count(key))) continue;
        auto nm = names.find(key.first);
        Pairing pr{key.first, nm == names.end() ? std::string() : nm->second, key.second, n, others[key]};
        if (auto g = grounds.find(key); g != grounds.end()) {
            pr.ground = static_cast<uint32_t>(g->second.scale.size());
            pr.scale = median(g->second.scale);
            pr.duration_ms = static_cast<uint32_t>(median(g->second.duration));
            pr.offset_right = median(g->second.right);
            pr.offset_forward = median(g->second.forward);
            pr.offset_up = median(g->second.up);
        }
        out.push_back(std::move(pr));
    }
    std::stable_sort(out.begin(), out.end(), [](const Pairing& a, const Pairing& b) {
        return std::tie(a.skill_id, b.count) < std::tie(b.skill_id, a.count);
    });
    return out;
}

}  // namespace

std::map<Guid, std::string> read_ei_guids(std::istream& cs) {
    static const std::regex line(R"re(Guid\s+(\w+)\s*=\s*new\(\s*"([0-9A-Fa-f]{32})"\s*\))re");
    std::map<Guid, std::string> out;
    std::string s;
    while (std::getline(cs, s)) {
        std::smatch m;
        if (!std::regex_search(s, m, line)) continue;
        const std::string hex = m[2].str();
        Guid g{};
        for (size_t i = 0; i < g.size(); ++i) g[i] = static_cast<uint8_t>(std::stoul(hex.substr(i * 2, 2), nullptr, 16));
        out.emplace(g, m[1].str());
    }
    return out;
}

}  // namespace castlemist::skillfx
