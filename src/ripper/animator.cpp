#include "castlemist/ripper/animator.h"

#include "castlemist/db/index_db.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/ripper/character_export.h"
#include "internal.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <type_traits>
#include <unordered_map>

namespace castlemist::ripper {

namespace {

constexpr int kSlots = 12;  // token64 name packing: 12 five-bit letters, then a 4-bit variant

uint64_t slot(uint64_t token, int i) { return (token >> (5 * i)) & 0x1Full; }

// The template with empty slots shown as '_' (the decoded form the research note uses).
std::string template_name(uint64_t sequence) {
    std::string s;
    for (int i = 0; i < kSlots; ++i) {
        const uint64_t v = slot(sequence, i);
        s.push_back(v == 0 ? '_' : v <= 26 ? static_cast<char>('a' + v - 1) : '?');
    }
    while (!s.empty() && s.back() == '_') s.pop_back();
    return s;
}

}  // namespace

uint64_t fill_stance(uint64_t sequence, char stance) {
    if (slot(sequence, 0) != 0 || stance < 'a' || stance > 'z') return sequence;
    return sequence | static_cast<uint64_t>(stance - 'a' + 1);
}

bool sequence_matches(uint64_t sequence, uint64_t token) {
    for (int i = 0; i < kSlots; ++i) {
        const uint64_t want = slot(sequence, i);
        if (want != 0 && want != slot(token, i)) return false;
    }
    return true;
}

int find_clip(uint64_t sequence, const std::vector<uint64_t>& tokens, char stance, bool loops) {
    if (sequence == 0) return -1;
    // Within a name, the variant decides: 0 the plain clip, else 4 / 8 / 12 an intro / loop /
    // outro (as GW2's emotes are split). A looping state wants the loop part, a one-shot the intro.
    auto rank = [&](uint64_t token) {
        const uint64_t v = token >> 60;
        if (v == 0) return 0;
        if (v == (loops ? 8u : 4u)) return 1;
        if (v == (loops ? 4u : 8u)) return 2;
        return 3;
    };
    const bool open = slot(sequence, 0) == 0;
    const char tries[] = {stance, 'u', 0};
    for (char s : tries) {
        if (!open && s != 0 && s != stance) continue;  // a named stance only has one try
        const uint64_t want = s ? fill_stance(sequence, s) : sequence;
        int best = -1;
        for (size_t i = 0; i < tokens.size(); ++i) {
            if (!sequence_matches(want, tokens[i])) continue;
            if (best < 0 || rank(tokens[i]) < rank(tokens[static_cast<size_t>(best)])) best = static_cast<int>(i);
        }
        if (best >= 0) return best;
    }
    return -1;
}

bool is_locomotion_state(const std::string& name) {
    static const std::regex re(
        "^(Ground (Idle|Alert|Fidget|Walk( .*)?|Run( .*)?|Sprint( .*)?|Turn (Left|Right))"
        "|Air (Jump|Jump Prepare|Fall)( (Forward|Backward|Left|Right)( (Left|Right))?)?"
        "|Water (Idle|Surface Idle|Fidget|Float|Sink|Swim( .*)?|Surface Swim( .*)?))$");
    return std::regex_match(name, re);
}

bool is_character_state(const std::string& name) { return name.rfind("Mount ", 0) != 0; }

std::string emote_label(const std::string& clip_name) {
    // The emotes a player has (the chat command's name), by clip; everything else the emote
    // table holds (NPC gestures, skill and gathering clips, mounted variants) is left out.
    static const std::pair<const char*, const char*> known[] = {
        {"ugeno", "No"}, {"ugeyes", "Yes"}, {"ugesit", "Sit"}, {"ugebow", "Bow"}, {"ugecry", "Cry"},
        {"ugewave", "Wave"}, {"ugerock", "Rock"}, {"ugetalk", "Talk"}, {"ugedance", "Dance"},
        {"ugeshrug", "Shrug"}, {"ugelaugh", "Laugh"}, {"ugekneel", "Kneel"}, {"ugesleep", "Sleep"},
        {"ugecheer", "Cheer"}, {"ugepaper", "Paper"}, {"ugescissor", "Scissors"}, {"ugecower", "Cower"},
        {"ugepoint", "Point"}, {"ugesalute", "Salute"}, {"ugebeckon", "Beckon"}, {"ugeponder", "Ponder"},
        {"ugethreat", "Threaten"}, {"ugesprised", "Surprised"}, {"clap", "Clap"}, {"eflex", "Flex"},
        {"shocked", "Shocked"}, {"whistle", "Whistle"}, {"eyeehaw", "Yee-haw"}, {"leanwall", "Lean on Wall"},
        {"thumbsup", "Thumbs Up"}, {"thumbsdown", "Thumbs Down"}, {"blowkiss", "Blow Kiss"},
        {"possessed", "Possessed"}, {"echefkiss", "Chef's Kiss"}, {"magictrick", "Magic Trick"},
        {"drinkwater", "Drink"}, {"goldenbless", "Bless"}, {"npcarmcross", "Cross Arms"},
        {"emote_stretch", "Stretch"},
    };
    std::string n = clean_clip_name(clip_name);
    while (!n.empty() && std::isdigit(static_cast<unsigned char>(n.back()))) n.pop_back();
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const auto& [clip, label] : known)
        if (n == clip) return label;
    return {};
}

AnimatorPlan plan_animator(const model::AnimMachine& machine, const std::vector<uint64_t>& tokens, char stance,
                           const std::function<bool(const std::string&)>& keep) {
    using Action = model::AnimMachineAction;
    AnimatorPlan plan;
    plan.stance = stance;
    std::set<std::string> kept;
    std::set<int> used;
    std::set<std::string> missing;
    auto resolve = [&](uint64_t sequence, bool loops) {
        const int c = find_clip(sequence, tokens, stance, loops);
        if (c >= 0) used.insert(c);
        else if (sequence) missing.insert(template_name(sequence));
        return c;
    };

    for (const model::AnimMachineState& st : machine.states) {
        if (keep && !keep(st.name)) continue;
        AnimatorState s;
        s.name = st.name;
        for (const Action& a : st.actions) {
            if (a.kind == Action::PlayAnimation && a.sequence) {
                s.sequence = a.sequence;
                s.blendIn = a.blendInTime;
                s.flags = a.flags;
                s.clip = resolve(a.sequence, (a.flags & 0x10) == 0);
            } else if (a.kind == Action::SetRotation) {
                // a quaternion about +Z: (0, 0, sin(t/2), cos(t/2))
                s.yawDegrees = static_cast<float>(2.0 * std::atan2(a.rotation[2], a.rotation[3]) * 180.0 / 3.14159265358979);
            }
        }
        kept.insert(st.name);
        plan.states.push_back(std::move(s));
    }

    for (const model::AnimMachineState& st : machine.states) {
        if (!kept.count(st.name)) continue;
        for (const model::AnimMachineTransition& tr : st.transitions) {
            if (!kept.count(tr.targetStateName)) continue;
            AnimatorTransition t;
            t.from = st.name;
            t.to = tr.targetStateName;
            t.event = tr.name;
            for (const Action& a : tr.actions) {
                if (a.kind != Action::PlayAnimation && a.kind != Action::SetAnimationOptions) continue;
                t.blendIn = a.blendInTime;
                t.blendOut = a.blendOutTime;
                t.flags = a.flags;
                if (a.kind == Action::PlayAnimation && a.sequence) {
                    t.sequence = a.sequence;
                    t.playFlags = a.flags;
                    t.clip = resolve(a.sequence, false);
                }
            }
            plan.transitions.push_back(std::move(t));
        }
    }

    plan.clips.assign(used.begin(), used.end());
    plan.missing.assign(missing.begin(), missing.end());
    return plan;
}

std::vector<AnimatorClipUse> animator_clip_uses(const AnimatorPlan& plan, const std::vector<uint64_t>& tokens) {
    static const char* kFlagSource =
        "PlayAnimation flags (0x10 = plays once; inferred from the data, docs/research/gw2-anim-blend-trees.md)";
    std::vector<AnimatorClipUse> out;
    auto token_of = [&](int clip) -> const uint64_t* {
        return clip >= 0 && static_cast<size_t>(clip) < tokens.size() ? &tokens[static_cast<size_t>(clip)] : nullptr;
    };
    for (const AnimatorState& s : plan.states) {
        const uint64_t* t = token_of(s.clip);
        if (!t) continue;
        AnimatorClipUse u;
        u.token = *t;
        u.stance = plan.stance;
        u.exactStance = sequence_matches(fill_stance(s.sequence, plan.stance), *t);
        u.role = "state";
        u.name = s.name;
        u.loop = (s.flags & 0x10) ? 0 : 1;
        u.loopSource = kFlagSource;
        out.push_back(std::move(u));
    }
    for (const AnimatorTransition& tr : plan.transitions) {
        // The variant its own PlayAnimation flag asks for, as a state's (plan_animator's
        // tr.clip is always the one-shot choice, which the ordinary exports keep).
        const bool loops = (tr.playFlags & 0x10) == 0;
        const int clip = tr.sequence ? find_clip(tr.sequence, tokens, plan.stance, loops) : tr.clip;
        const uint64_t* t = token_of(clip);
        if (!t) continue;
        AnimatorClipUse u;
        u.token = *t;
        u.stance = plan.stance;
        u.exactStance = sequence_matches(fill_stance(tr.sequence, plan.stance), *t);
        u.role = "transition";
        u.name = tr.from + " -> " + tr.to;
        u.loop = loops ? 1 : 0;  // the playing action's flags, not a later options action's
        u.loopSource = kFlagSource;
        out.push_back(u);
        // The plan's own clip (animator_json, the ordinary exports) when the flag asks for another:
        // it is played here too, but what it does there the data does not say.
        if (const uint64_t* p = clip != tr.clip ? token_of(tr.clip) : nullptr) {
            u.token = *p;
            u.exactStance = sequence_matches(fill_stance(tr.sequence, plan.stance), *p);
            u.loop = -1;
            u.loopSource.clear();
            u.loopReason = "the animator plan plays this one-shot variant on the transition, but its PlayAnimation "
                           "flags ask for a looping one (no 0x10); the research use names that variant instead";
            out.push_back(std::move(u));
        }
    }
    for (const auto& [role, clip] : plan.extras) {  // matched on the stance's own letter
        const uint64_t* t = token_of(clip);
        if (!t) continue;
        AnimatorClipUse u;
        u.token = *t;
        u.stance = plan.stance;
        u.exactStance = true;
        u.role = role;
        u.name = role;
        out.push_back(std::move(u));  // no machine action: no flags, loop unknown
    }
    return out;
}

std::vector<int> research_extra_clips(const AnimatorPlan& plan, const std::vector<uint64_t>& tokens) {
    std::vector<int> out;
    for (const AnimatorTransition& tr : plan.transitions) {
        if (!tr.sequence) continue;
        // The variant animator_clip_uses names for this transition (the same find_clip call).
        const int c = find_clip(tr.sequence, tokens, plan.stance, (tr.playFlags & 0x10) == 0);
        if (c < 0 || c == tr.clip || std::find(plan.clips.begin(), plan.clips.end(), c) != plan.clips.end()) continue;
        out.push_back(c);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

EmoteParts resolve_emote_parts(uint64_t token, uint32_t intro_ms, uint32_t loop_ms, uint32_t outro_ms,
                               const std::vector<uint64_t>& tokens) {
    EmoteParts p;
    auto exact = [&](uint64_t variant) {
        const uint64_t want = (token & ~(0xFull << 60)) | (variant << 60);
        for (size_t i = 0; i < tokens.size(); ++i)
            if (tokens[i] == want) return static_cast<int>(i);
        return -1;
    };
    if (intro_ms > 0) p.intro = exact(4);
    if (loop_ms > 0) p.loop = exact(8);
    if (outro_ms > 0) p.outro = exact(12);
    if (p.intro >= 0 || p.loop >= 0) return p;
    for (size_t i = 0; i < tokens.size() && p.fallback < 0; ++i)  // the clip the table names
        if (tokens[i] == token) p.fallback = static_cast<int>(i);
    if (p.fallback < 0) return p;
    if (p.fallback == p.outro) {  // the table's token is the outro part itself: one role only
        p.fallbackDuplicate = true;
        return p;
    }
    const uint64_t variant = token >> 60;
    if (variant == 0 && intro_ms > 0 && loop_ms == 0 && outro_ms == 0) {
        p.fallbackRole = "intro";  // the plain clip, timed as an intro alone: a one-shot
        return p;
    }
    auto ms = [](const char* part, uint32_t v) { return std::string(part) + " " + std::to_string(v) + " ms"; };
    p.fallbackReason = "emote fallback: the table's own clip (variant " + std::to_string(variant) +
                       "), no exact timed intro or loop clip; timing " + ms("intro", intro_ms) + ", " +
                       ms("loop", loop_ms) + ", " + ms("outro", outro_ms) + " does not say which part it is";
    return p;
}

std::vector<AnimatorClipUse> emote_clip_uses(const EmoteParts& parts, const std::string& label,
                                             const std::vector<uint64_t>& tokens) {
    std::vector<AnimatorClipUse> out;
    auto add = [&](int c, const std::string& role, int loop, const std::string& source, const std::string& reason) {
        if (c < 0 || static_cast<size_t>(c) >= tokens.size()) return;
        AnimatorClipUse u;
        u.token = tokens[static_cast<size_t>(c)];
        u.role = role;
        u.name = label;
        u.loop = loop;
        u.loopSource = source;
        u.loopReason = reason;
        out.push_back(std::move(u));
    };
    static const char* kPart = "emote table (emoc): the timed intro / loop / outro part's own clip (variant 4 / 8 / 12)";
    add(parts.intro, "emote intro", 0, kPart, "");
    add(parts.loop, "emote loop", 1, kPart, "");
    add(parts.outro, "emote outro", 0, kPart, "");
    if (parts.fallback >= 0 && !parts.fallbackDuplicate) {
        if (parts.fallbackRole == "intro")
            add(parts.fallback, "emote intro", 0,
                "emote table (emoc), inferred: the table's own plain clip (variant 0), timed as an intro with no "
                "loop or outro (a one-shot)",
                "");
        else
            add(parts.fallback, "emote fallback", -1, "", parts.fallbackReason);
    }
    return out;
}

std::string clean_clip_name(const std::string& granny_name) {
    std::string out;
    bool gap = false;
    for (char c : granny_name) {
        if (c == ' ' || static_cast<unsigned char>(c) < 0x20) {
            gap = true;
            continue;
        }
        if (gap && !out.empty()) out.push_back('_');
        gap = false;
        out.push_back(c);
    }
    return out.empty() ? std::string("clip") : out;
}

void select_clips(ModelPreview& model, const std::vector<std::pair<uint64_t, std::string>>& keep) {
    std::unordered_map<uint64_t, std::string> names(keep.begin(), keep.end());
    ModelPreview kept;
    std::set<uint64_t> taken;
    for (size_t i = 0; i < model.animClips.size(); ++i) {
        const uint64_t tok = i < model.animClipTokens.size() ? model.animClipTokens[i] : 0;
        auto it = names.find(tok);
        if (it == names.end() || !taken.insert(tok).second) continue;
        model.animClips[i].name = it->second;
        kept.animClips.push_back(std::move(model.animClips[i]));
        kept.animClipTokens.push_back(tok);
        if (i < model.animClipBank.size()) kept.animClipBank.push_back(model.animClipBank[i]);
        if (i < model.animClipMoveSpeed.size()) kept.animClipMoveSpeed.push_back(model.animClipMoveSpeed[i]);
        if (i < model.animClipVis.size()) kept.animClipVis.push_back(std::move(model.animClipVis[i]));
        if (i < model.animClipConsts.size()) kept.animClipConsts.push_back(std::move(model.animClipConsts[i]));
        if (i < model.animClipUvs.size()) kept.animClipUvs.push_back(std::move(model.animClipUvs[i]));
    }
    model.animClips = std::move(kept.animClips);
    model.animClipTokens = std::move(kept.animClipTokens);
    model.animClipBank = std::move(kept.animClipBank);
    model.animClipMoveSpeed = std::move(kept.animClipMoveSpeed);
    model.animClipVis = std::move(kept.animClipVis);
    model.animClipConsts = std::move(kept.animClipConsts);
    model.animClipUvs = std::move(kept.animClipUvs);
}

namespace {

std::string lower_copy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// A movement clip's name: stance letter, where (ground, air, water, mount), 'm', the move.
struct MoveName {
    char stance = 0;   // 'u' unarmed, 'w' one-handed, ...; 'M' riding or being a mount ("umm")
    bool water = false;
    std::string move;  // "idle", "run", "walk", ...; empty = no such name
};

MoveName move_name(const std::string& granny_name) {
    const std::string n = lower_copy(granny_name);
    MoveName m;
    if (n.size() < 4 || n[0] < 'a' || n[0] > 'z' || n[2] != 'm') return m;
    if (n[1] == 'm' && n[0] == 'u') m.stance = 'M';
    else if (n[1] == 'g' || n[1] == 'a' || n[1] == 'w') m.stance = n[0];
    else return m;
    m.water = n[1] == 'w';
    m.move = "other";
    if (n[1] == 'a') return m;  // "uamwalk" (1749179) is no walk on the ground
    for (const char* w : {"idle", "alert", "walk", "run", "sprint", "swim"})
        if (n.compare(3, std::char_traits<char>::length(w), w) == 0) m.move = w;
    // "ummidlelong": only the pose itself is the idle clip.
    if (m.move == "idle" && n.size() > 7 && std::isalpha(static_cast<unsigned char>(n[7]))) m.move = "other";
    return m;
}

bool is_gait(const std::string& move) { return move == "walk" || move == "run" || move == "sprint"; }

// How well a clip is the model standing (idle, in water, only ready) or getting about (on foot, swimming); 0 = not.
int stands(const MoveName& m) { return m.move == "idle" ? (m.water ? 2 : 3) : m.move == "alert" ? 1 : 0; }
int travels(const MoveName& m) { return is_gait(m.move) && !m.water ? 2 : m.move == "swim" ? 1 : 0; }

}  // namespace

std::vector<char> basic_clips(const std::vector<std::string>& names) {
    std::vector<MoveName> moves;
    for (const std::string& n : names) moves.push_back(move_name(n));
    std::vector<char> keep(names.size(), 0);
    int stand = 0, travel = 0;  // the best kept so far
    for (size_t i = 0; i < moves.size(); ++i) {
        const MoveName& m = moves[i];
        if (m.stance != 'u') continue;
        keep[i] = 1;
        stand = std::max(stand, stands(m));
        travel = std::max(travel, travels(m));
    }
    // No unarmed idle, or no unarmed walk or run: the stance that has them, with all its moves.
    // The one that fills most of what is missing; then the one with most clips; then by letter.
    while (true) {
        struct Stance { int stand = 0, travel = 0; size_t clips = 0; };
        std::map<char, Stance> all;
        for (const MoveName& m : moves) {
            if (!m.stance) continue;
            Stance& s = all[m.stance];
            s.stand = std::max(s.stand, stands(m));
            s.travel = std::max(s.travel, travels(m));
            ++s.clips;
        }
        char best = 0;
        std::pair<int, size_t> bestScore{0, 0};
        for (const auto& [letter, s] : all) {
            const std::pair<int, size_t> score{std::max(0, s.stand - stand) + std::max(0, s.travel - travel), s.clips};
            if (score.first > 0 && score > bestScore) best = letter, bestScore = score;
        }
        if (!best) break;
        for (size_t i = 0; i < moves.size(); ++i)
            if (moves[i].stance == best) keep[i] = 1;
        stand = std::max(stand, all[best].stand);
        travel = std::max(travel, all[best].travel);
    }
    // A rider or a mount: the mounted idle, walk and run too, whatever else it has.
    for (size_t i = 0; i < moves.size(); ++i)
        if (moves[i].stance == 'M' && (moves[i].move == "idle" || is_gait(moves[i].move))) keep[i] = 1;
    return keep;
}

bool parse_clip_pick(const std::string& text, ClipPick& out) {
    const std::string word = lower_copy(trimmed(text));
    out = ClipPick{};
    if (word == "auto") return true;
    if (word == "none") return out.choice = ClipChoice::None, true;
    if (word == "basic") return out.choice = ClipChoice::Basic, true;
    if (word == "all") return out.choice = ClipChoice::All, true;
    out.choice = ClipChoice::Picked;
    std::stringstream ss(text);
    for (std::string t; std::getline(ss, t, ',');)
        if (t = trimmed(t); !t.empty()) out.names.push_back(t);
    return !out.names.empty();
}

std::string clip_words(const ModelPreview& model, const std::vector<char>& keep) {
    bool idle = false, walk = false, run = false, sprint = false, swim = false;
    for (size_t i = 0; i < model.animClips.size() && i < keep.size(); ++i) {
        if (!keep[i]) continue;
        const std::string move = move_name(model.animClips[i].name).move;
        idle |= move == "idle";
        walk |= move == "walk";
        run |= move == "run";
        sprint |= move == "sprint";
        swim |= move == "swim";
    }
    std::string s;
    auto add = [&](bool on, const char* w) { if (on) s += (s.empty() ? "" : ", ") + std::string(w); };
    add(idle, "idle");
    add(walk, "walk");
    add(run, "run");
    add(sprint && !walk && !run, "sprint");
    add(swim && !walk && !run, "swim");
    return s;
}

ClipPickResult plan_clip_pick(const ModelPreview& model, const ClipPick& pick) {
    ClipPickResult r;
    r.total = model.animClips.size();
    r.used = pick.choice;
    if (r.used == ClipChoice::Auto) r.used = r.total > kManyClips ? ClipChoice::Basic : ClipChoice::All;
    r.keep.assign(r.total, 0);
    std::vector<std::string> wanted;
    std::vector<char> hit(pick.names.size(), 0);
    for (const std::string& n : pick.names) wanted.push_back(lower_copy(n));
    std::vector<char> basic;
    if (r.used == ClipChoice::Basic) {
        std::vector<std::string> names;
        for (const auto& c : model.animClips) names.push_back(c.name);
        basic = basic_clips(names);
    }
    for (size_t i = 0; i < r.total; ++i) {
        const std::string& name = model.animClips[i].name;
        bool keep = r.used == ClipChoice::All || (r.used == ClipChoice::Basic && basic[i]);
        if (r.used == ClipChoice::Picked) {
            const std::string clean = lower_copy(clean_clip_name(name));
            for (size_t w = 0; w < wanted.size(); ++w)
                if (clean.rfind(wanted[w], 0) == 0) keep = true, hit[w] = 1;
        }
        r.keep[i] = keep ? 1 : 0;
        if (keep) ++r.kept;
    }
    for (size_t w = 0; w < hit.size(); ++w)
        if (!hit[w]) r.unmatched.push_back(pick.names[w]);

    const std::string total = std::to_string(r.total), kept = std::to_string(r.kept);
    if (r.total == 0) {
        if (r.used == ClipChoice::Picked) r.note = "The model has no animations.";
        return r;
    }
    if (r.kept == r.total) {
        if (r.total > kManyClips) r.note = "Exported all " + total + " animations.";
    } else if (r.kept == 0) {
        r.note = r.used == ClipChoice::Basic
            ? "Exported none of the " + total + " animations: none is an idle, walk or run."
            : "Exported none of the " + total + " animations.";
    } else {
        r.note = "Exported " + kept + " of " + total + " animations";
        if (r.used == ClipChoice::Basic) {
            const std::string words = clip_words(model, r.keep);
            r.note += words.empty() ? " (the basic moves; none is an idle, walk or run)" : " (" + words + " and the like)";
        }
        r.note += ".";
    }
    if (!r.unmatched.empty()) {
        r.note += r.note.empty() ? "" : " ";
        r.note += "No animation starts with: ";
        for (size_t i = 0; i < r.unmatched.size(); ++i) r.note += (i ? ", " : "") + r.unmatched[i];
        r.note += ".";
    }
    return r;
}

std::string clip_question(const ModelPreview& model) {
    ClipPick basic;
    basic.choice = ClipChoice::Basic;
    const ClipPickResult p = plan_clip_pick(model, basic);
    const std::string words = clip_words(model, p.keep);
    std::string q = "Export all " + std::to_string(p.total) + " animations? This takes a long time and a lot of disk space.\n\n";
    if (!p.kept) return q + "No exports the model without animations: none of them is an idle, walk or run.";
    return q + "No exports only the " + std::to_string(p.kept) + " basic ones (" +
           (words.empty() ? "none is an idle, walk or run" : words + " and the like") + ").";
}

std::string clip_pick_error(const ModelPreview& model, const ClipPickResult& plan) {
    if (plan.used != ClipChoice::Picked || plan.total == 0 || plan.kept > 0) return {};
    std::string s = "No animation starts with ";
    for (size_t i = 0; i < plan.unmatched.size(); ++i) s += (i ? " or " : "") + plan.unmatched[i];
    constexpr size_t kShown = 12;
    s += ". This model has " + std::to_string(plan.total) + ": ";
    for (size_t i = 0; i < plan.total && i < kShown; ++i) s += (i ? ", " : "") + clean_clip_name(model.animClips[i].name);
    return s + (plan.total > kShown ? " and more." : ".");
}

void keep_clips(ModelPreview& model, const std::vector<char>& keep) {
    const size_t n = model.animClips.size();
    auto filter = [&](auto& v) {
        if (v.empty()) return;
        std::remove_reference_t<decltype(v)> out;
        for (size_t i = 0; i < v.size() && i < n; ++i)
            if (i < keep.size() && keep[i]) out.push_back(std::move(v[i]));
        v = std::move(out);
    };
    filter(model.animClipBank);
    filter(model.animClipTokens);
    filter(model.animClipMoveSpeed);
    filter(model.animClipVis);
    filter(model.animClipConsts);
    filter(model.animClipUvs);
    filter(model.animClipEffectTracks);
    filter(model.animClips);
}

nlohmann::json animator_json(const AnimatorPlan& plan, const std::vector<std::string>& clipNames,
                             const std::vector<float>& durations, const std::vector<float>& moveSpeeds,
                             bool metres) {
    using nlohmann::json;
    const double scale = metres ? 0.0254 : 1.0;
    auto clipName = [&](int c) { return c >= 0 && static_cast<size_t>(c) < clipNames.size() ? json(clipNames[c]) : json(nullptr); };
    json clips = json::array();
    for (int c : plan.clips) {
        const size_t i = static_cast<size_t>(c);
        clips.push_back({{"name", clipName(c)},
                         {"duration", i < durations.size() ? durations[i] : 0.0f},
                         {"moveSpeed", i < moveSpeeds.size() ? moveSpeeds[i] * scale : 0.0}});
    }
    json states = json::array();
    for (const AnimatorState& s : plan.states)
        states.push_back({{"name", s.name},
                          {"clip", clipName(s.clip)},
                          {"template", template_name(s.sequence)},
                          {"blendIn", s.blendIn},
                          {"flags", s.flags},
                          {"yawDegrees", s.yawDegrees}});
    json transitions = json::array();
    for (const AnimatorTransition& t : plan.transitions)
        transitions.push_back({{"from", t.from},
                               {"to", t.to},
                               {"event", t.event},
                               {"clip", clipName(t.clip)},
                               {"template", t.sequence ? json(template_name(t.sequence)) : json(nullptr)},
                               {"blendIn", t.blendIn},
                               {"blendOut", t.blendOut},
                               {"flags", t.flags}});
    json extras = json::object();
    for (const auto& [role, c] : plan.extras) extras[role] = clipName(c);
    return {{"format", "castlemist-animator"},
            {"version", 1},
            {"extras", extras},
            {"stance", std::string(1, plan.stance)},
            {"units", metres ? "metres" : "gw2"},
            {"clips", clips},
            {"states", states},
            {"transitions", transitions},
            {"missing", plan.missing}};
}

CharacterAnimator plan_character_animator(Gw2Dat& dat, const std::string& race_key, const std::string& stances, bool metres,
                                          const std::vector<std::string>& extra_prefixes) {
    CharacterAnimator out;
    std::optional<composite::Composite> comp = load_composite(dat, &out.error);
    if (!comp) return out;
    const composite::CompositeRace* race = comp->race(race_key);
    if (!race) {
        out.error = "no Composite race " + race_key;
        return out;
    }
    out.skeletonFile = race->skeleton_file;

    // The one anic file: every machine and which model each drives.
    std::vector<uint32_t> hits = db::is_open() ? db::query_base_ids("", "anic", 0, false, false, 4) : std::vector<uint32_t>{};
    if (hits.empty() || hits[0] > dat.mft_data_list.size()) {
        out.error = "no anic (animation machine) file in the index";
        return out;
    }
    auto tpl = tpl::get_or_auto_load();
    if (!tpl) {
        out.error = "no packfile template";
        return out;
    }
    model::AnimMachineSet set;
    try {
        const MftData& e = dat.mft_data_list[hits[0] - 1];
        std::vector<uint8_t> raw = read_entry_bytes(dat.file_info.file_path, e);
        std::vector<uint8_t> bytes = e.compression_flag ? cmp::decompress_entry(raw) : std::move(raw);
        set = model::Extractor(bytes, *tpl).parseAnimMachines();
    } catch (const std::exception& ex) {
        out.error = std::string("anic: ") + ex.what();
        return out;
    }
    for (const model::AnimMachineModelRef& r : set.models)
        if (r.modelFileId == out.skeletonFile && r.machineIndex < set.machines.size()) out.machine = static_cast<int>(r.machineIndex);
    if (out.machine < 0) {
        out.error = "no machine drives skeleton file " + std::to_string(out.skeletonFile);
        return out;
    }

    std::optional<ModelPreview> rig = detail::load_model(dat, out.skeletonFile);
    if (!rig || rig->animClips.empty()) {
        out.error = "the race's clips did not load";
        return out;
    }
    const model::AnimMachine& machine = set.machines[static_cast<size_t>(out.machine)];
    std::vector<std::string> names(rig->animClips.size());
    std::vector<float> durations(rig->animClips.size());
    for (size_t i = 0; i < rig->animClips.size(); ++i) durations[i] = rig->animClips[i].duration;
    std::set<std::string> taken;
    auto exportName = [&](int c) {
        std::string& name = names[static_cast<size_t>(c)];
        if (!name.empty()) return;  // another stance already carries it
        const std::string base = clean_clip_name(rig->animClips[static_cast<size_t>(c)].name);
        name = base;
        for (int n = 2; !taken.insert(name).second; ++n) name = base + "_" + std::to_string(n);
        out.clipSelect.emplace_back(rig->animClipTokens[static_cast<size_t>(c)], name);
    };
    out.json = {{"format", "castlemist-animator"}, {"version", 2}, {"race", race_key}, {"machine", out.machine},
                {"skeletonFile", out.skeletonFile}, {"units", metres ? "metres" : "gw2"}, {"stances", nlohmann::json::array()}};
    for (char stance : stances) {
        if (stance < 'a' || stance > 'z') continue;
        AnimatorPlan plan = plan_animator(machine, rig->animClipTokens, stance, is_character_state);
        // Draw and stow belong to the stance, not the machine: only its own letter counts.
        for (const char* role : {"draw", "stow"}) {
            const uint64_t want = fill_stance(model::tokenizeBoneName(std::string("_gm") + role), stance);
            int c = -1;
            for (size_t i = 0; i < rig->animClipTokens.size() && c < 0; ++i)
                if (sequence_matches(want, rig->animClipTokens[i])) c = static_cast<int>(i);
            plan.extras.emplace_back(role, c);
            if (c >= 0 && !std::binary_search(plan.clips.begin(), plan.clips.end(), c))
                plan.clips.insert(std::upper_bound(plan.clips.begin(), plan.clips.end(), c), c);
        }
        for (int c : plan.clips) exportName(c);
        for (AnimatorClipUse& u : animator_clip_uses(plan, rig->animClipTokens)) out.uses.push_back(std::move(u));
        out.plans.push_back(std::move(plan));
    }
    if (out.plans.empty()) {
        out.error = "no stance letters in \"" + stances + "\"";
        return out;
    }
    for (const AnimatorPlan& plan : out.plans)
        out.json["stances"].push_back(animator_json(plan, names, durations, rig->animClipMoveSpeed, metres));

    // Emotes: the emoc file's emotes timed for this race's skeleton file, each by its clip
    // (the exact token, else the same name in another variant).
    out.json["emotes"] = nlohmann::json::array();
    std::vector<uint32_t> emoc = db::query_base_ids("", "emoc", 0, false, false, 4);
    if (!emoc.empty() && emoc[0] <= dat.mft_data_list.size()) {
        std::vector<model::EmoteAnimation> emotes;
        try {
            const MftData& e = dat.mft_data_list[emoc[0] - 1];
            std::vector<uint8_t> raw = read_entry_bytes(dat.file_info.file_path, e);
            std::vector<uint8_t> bytes = e.compression_flag ? cmp::decompress_entry(raw) : std::move(raw);
            emotes = model::Extractor(bytes, *tpl).parseEmotes();
        } catch (const std::exception&) {
        }
        std::set<std::string> labels;
        for (const model::EmoteAnimation& em : emotes) {
            auto t = std::find_if(em.timings.begin(), em.timings.end(),
                                  [&](const model::EmoteAnimation::Timing& x) { return x.modelFileId == out.skeletonFile; });
            if (t == em.timings.end()) continue;
            // An emote is up to three clips, told apart by the token's variant nibble: 4 the
            // intro, 8 the loop, 12 the outro (each part's length is its clip's length).
            const EmoteParts parts = resolve_emote_parts(em.token, t->intro, t->loop, t->outro, rig->animClipTokens);
            // The ordinary JSON, as before: a fallback plays as the intro.
            const int intro = parts.intro >= 0 ? parts.intro : parts.fallback, loop = parts.loop, outro = parts.outro;
            const int named = intro >= 0 ? intro : loop;
            if (named < 0) continue;
            const std::string label = emote_label(rig->animClips[static_cast<size_t>(named)].name);
            if (label.empty() || !labels.insert(label).second) continue;  // not a player emote, or a second variant
            auto clipOf = [&](int c) {
                if (c < 0) return nlohmann::json(nullptr);
                exportName(c);
                return nlohmann::json(names[static_cast<size_t>(c)]);
            };
            // The research uses: exact parts by their part, a fallback only by what backs it.
            for (AnimatorClipUse& u : emote_clip_uses(parts, label, rig->animClipTokens)) out.uses.push_back(std::move(u));
            out.json["emotes"].push_back({{"label", label},
                                          {"intro", clipOf(intro)},
                                          {"loop", clipOf(loop)},
                                          {"outro", clipOf(outro)},
                                          {"blendIn", t->blendIn},
                                          {"blendOut", t->blendOut}});
        }
    }
    // Extra clips by name prefix (the rider's mounted set): exported as they are, no state plays them.
    if (!extra_prefixes.empty()) {
        out.json["extraClips"] = nlohmann::json::array();
        for (size_t i = 0; i < rig->animClips.size(); ++i) {
            const std::string base = clean_clip_name(rig->animClips[i].name);
            if (std::none_of(extra_prefixes.begin(), extra_prefixes.end(),
                             [&](const std::string& p) { return base.rfind(p, 0) == 0; }))
                continue;
            exportName(static_cast<int>(i));
            out.json["extraClips"].push_back({{"name", names[i]}, {"duration", durations[i]}});
        }
    }
    // R6 BR4: what a research export selects on top, a transition's flag-preferred variant the plan
    // does not play. Named last, from a copy of the names taken, so the ordinary selection and JSON
    // stay as they were.
    out.researchClipSelect = out.clipSelect;
    std::set<std::string> research_taken = taken;
    std::set<int> research_named;
    for (const AnimatorPlan& plan : out.plans)
        for (int c : research_extra_clips(plan, rig->animClipTokens)) {
            if (!names[static_cast<size_t>(c)].empty() || !research_named.insert(c).second) continue;
            const std::string base = clean_clip_name(rig->animClips[static_cast<size_t>(c)].name);
            std::string name = base;
            for (int n = 2; !research_taken.insert(name).second; ++n) name = base + "_" + std::to_string(n);
            out.researchClipSelect.emplace_back(rig->animClipTokens[static_cast<size_t>(c)], name);
        }
    out.ok = true;
    return out;
}

}  // namespace castlemist::ripper
