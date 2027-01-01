/// @file
/// @brief The animation viewer's rows: the clip list, the timeline's markers and
///        event list, and the graph tree (castlemist/ui/shell_anim.h). Pure.

#include "castlemist/ui/shell_anim.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <tuple>

namespace castlemist::ui::shell {
namespace {

namespace cm = castlemist::model;
namespace ex = castlemist::extract;

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool contains(const std::string& text, const std::string& lowered_filter) {
    return lowered_filter.empty() || lower(text).find(lowered_filter) != std::string::npos;
}

std::string fmt(const char* f, double v) {
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

std::string hex64(uint64_t v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%016llx", static_cast<unsigned long long>(v));
    return b;
}

std::string count(size_t n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

void add(std::string& s, const std::string& part) {
    if (part.empty()) return;
    if (!s.empty()) s += "  \xC2\xB7  ";   // a middle dot between facts
    s += part;
}

std::string trimmed_label(uint64_t tok) {
    std::string s = cm::labelName64(tok);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

std::string token_label(uint64_t tok) {
    std::string s = trimmed_label(tok);
    return s.empty() ? hex64(tok) : s;
}

} // namespace

// ------------------------------------------------------------- clip list --

namespace {

constexpr double kMetresPerUnit = 0.0254;  // one game unit is one inch (gw2-world-frame.md 1.3)

std::vector<castlemist::ripper::BlendClip> blend_clips(const ex::AnimFileView& view) {
    std::vector<castlemist::ripper::BlendClip> clips;
    clips.reserve(view.clips.size());
    for (const ex::AnimClipInfo& c : view.clips) clips.push_back({c.token, c.name, c.duration, c.moveSpeed});
    return clips;
}

} // namespace

std::string anim_speed_label(float units_per_second) {
    const double metres = units_per_second * kMetresPerUnit;
    return metres >= 0.05 ? fmt("%.1f m/s", metres) : std::string();  // never "0.0 m/s"
}

std::shared_ptr<const AnimBlend> anim_blend_of(const ex::AnimFileView& view) {
    auto blend = std::make_shared<AnimBlend>();
    blend->clips = blend_clips(view);
    blend->tree = castlemist::ripper::propose_blend_tree(blend->clips);
    return blend;
}

std::vector<AnimClipRow> anim_clip_rows(const ex::AnimFileView& view, const std::string& filter, const AnimBlend* blend,
                                        bool own_first) {
    std::vector<AnimClipRow> out;
    const std::string f = lower(filter);
    if (blend && blend->clips.size() != view.clips.size()) blend = nullptr;  // another file's
    const std::vector<castlemist::ripper::BlendTag> tags = castlemist::ripper::blend_tags(blend_clips(view));
    // Nothing to tell apart when every clip is its own, or only the rest clip is.
    const bool split = own_first && view.ownClips < view.clips.size() && anim_own_animations(view) > 0;
    const auto shared = [&](size_t i) { return split && view.clips[i].ownIndex < 0; };
    std::map<std::tuple<bool, int, std::string>, std::vector<AnimClipRow>> stances;   // the shared ones last
    for (size_t i = 0; i < tags.size(); ++i) stances[{shared(i), tags[i].order, tags[i].stance}];
    const size_t shared_stances = static_cast<size_t>(
        std::count_if(stances.begin(), stances.end(), [](const auto& s) { return std::get<0>(s.first); }));
    for (size_t i = 0; i < view.clips.size(); ++i) {
        const ex::AnimClipInfo& c = view.clips[i];
        AnimClipRow r;
        r.direction = tags[i].direction;
        r.speed = anim_speed_label(c.moveSpeed > 0 || !blend ? c.moveSpeed : blend->clips[i].speed);
        r.clip = static_cast<int>(i);
        r.name = !c.name.empty() ? c.name : "clip " + std::to_string(i + 1);
        if (!contains(r.name, f)) continue;
        r.loaded = c.decoded;
        if (c.decoded) {
            add(r.detail, fmt("%.2f s", c.duration));
            add(r.detail, count(static_cast<size_t>(c.frames), "frame", "frames"));
            add(r.detail, count(static_cast<size_t>(c.tracks), "bone", "bones"));
        } else if (c.duration > 0.0f) {
            add(r.detail, fmt("%.2f s", c.duration));
        }
        if (c.malformed) add(r.flags, "malformed");
        if (c.ownIndex < 0) add(r.flags, "bank " + std::to_string(c.bankFileId));
        else if (c.decoded && c.reduced) add(r.flags, "reduced copy here");
        else if (!c.decoded && c.fullFileId) add(r.flags, "streamed");
        if (c.additive) add(r.flags, "additive");
        if (c.variantCount) add(r.flags, count(c.variantCount, "variant", "variants"));
        if (!c.events.empty()) add(r.flags, count(c.events.size(), "event", "events"));
        r.tip = c.token ? "Token " + hex64(c.token) : std::string("No token: an animation-only file's clip");
        if (c.fullFileId) r.tip += ", full clip in file " + std::to_string(c.fullFileId);
        if (c.ownIndex < 0) r.tip += ", declared by bank " + std::to_string(c.bankFileId);
        if (c.malformed) r.tip += ". " + c.error;
        stances[{shared(i), tags[i].order, tags[i].stance}].push_back(std::move(r));
    }
    for (auto& [stance, rows] : stances) {
        if (rows.empty()) continue;
        const bool is_shared = std::get<0>(stance);
        if (is_shared || stances.size() - shared_stances > 1) {
            AnimClipRow h;
            h.name = std::get<2>(stance);
            if (is_shared) {
                h.name = shared_stances > 1 ? "Shared: " + h.name : "Shared";
                h.tip = "These clips come from a file that many models use. They may look wrong on this model.";
            }
            h.detail = count(rows.size(), "clip", "clips");
            out.push_back(std::move(h));
        }
        out.insert(out.end(), std::make_move_iterator(rows.begin()), std::make_move_iterator(rows.end()));
    }
    return out;
}

std::shared_ptr<const ex::AnimFileView> anim_model_clips(const ModelPreview& model) {
    if (model.meshes.empty()) return nullptr;
    auto view = std::make_shared<ex::AnimFileView>();
    view->isModel = view->hasAnim = view->hasBank = view->hasGeometry = true;
    view->hasSkeleton = !model.joints.empty() && !model.externalSkeletonRef;
    view->externalSkeleton = model.externalSkeletonRef;
    bool moves = false;
    for (size_t i = 0; i < model.animClips.size(); ++i) {
        const castlemist::granny::Anim& a = model.animClips[i];
        ex::AnimClipInfo c;
        c.token = i < model.animClipTokens.size() ? model.animClipTokens[i] : 0;
        if (c.token) c.name = token_label(c.token);
        if (c.name.empty()) c.name = a.name;
        c.grannyName = a.name;
        c.bankFileId = i < model.animClipBank.size() ? model.animClipBank[i] : 0;
        c.ownIndex = c.bankFileId ? -1 : static_cast<int>(i);
        c.duration = a.duration;
        c.moveSpeed = i < model.animClipMoveSpeed.size() ? model.animClipMoveSpeed[i] : 0.0f;
        moves |= c.token != kAnimRestClipToken;
        if (c.bankFileId) {
            if (std::find(view->imports.begin(), view->imports.end(), c.bankFileId) == view->imports.end()) view->imports.push_back(c.bankFileId);
        } else {
            ++view->ownClips;
        }
        view->clips.push_back(std::move(c));
    }
    if (!moves) return nullptr;
    return view;
}

std::string anim_filter_summary(const std::vector<AnimClipRow>& rows, size_t total) {
    size_t n = 0;
    for (const AnimClipRow& r : rows) n += r.clip >= 0;
    return std::to_string(n) + " of " + count(total, "clip", "clips");
}

std::string anim_model_clips_summary(const ex::AnimFileView& view) {
    std::string s = count(view.clips.size(), "clip", "clips");
    const size_t other = view.clips.size() - static_cast<size_t>(view.ownClips);
    if (other) s += ", " + std::to_string(other) + " from other files";
    return s;
}

size_t anim_own_animations(const ex::AnimFileView& view) {
    size_t n = 0;
    for (size_t i = 0; i < view.ownClips && i < view.clips.size(); ++i)
        if (view.clips[i].token != kAnimRestClipToken) ++n;
    return n;
}

std::string anim_file_summary(const ex::AnimFileView& view) {
    if (!view.isModel) return "Not a model file";
    if (!view.hasAnim) return "No animation in this file";
    const size_t own = anim_own_animations(view);
    const bool rest = own < std::min(view.ownClips, view.clips.size());
    std::string s = own   ? count(own, "animation", "animations") + " of its own" + (rest ? " and the rest clip" : "")
                    : rest ? std::string("No animations of its own (the rest clip only)")
                           : std::string("No clips of its own");
    const size_t declared = view.clips.size() - std::min(view.clips.size(), view.ownClips);
    if (declared || !view.imports.empty())
        s += ", " + std::to_string(declared) + " from " + count(view.imports.size(), "imported bank", "imported banks");
    if (!view.compounds.empty()) s += ", " + count(view.compounds.size(), "compound", "compounds");
    return s;
}

bool anim_entry_current(uint32_t session_base, uint32_t applied_base, uint32_t selected_base, bool loose) {
    if (applied_base != session_base) return false;
    return session_base == 0 ? loose : selected_base == session_base;
}

std::string anim_self_host_label(const ex::AnimFileView& view, bool full,
                                 const std::function<std::string(uint32_t fileId)>& model_name) {
    std::string s;
    if (view.hasSkeleton) {
        s = "This file's own rig";
    } else if (view.externalSkeleton) {
        const std::string name = model_name ? model_name(view.externalSkeleton) : std::string();
        s = "Referenced rig: " + (name.empty() ? "file " + std::to_string(view.externalSkeleton) : name);
    } else if (view.hasGeometry) {
        s = "This file's model";
    } else {
        s = "This file";
    }
    return full ? s + ", every clip" : s;
}

// -------------------------------------------------------------- timeline --

const char* anim_event_kind_label(ex::AnimEventKind kind) {
    switch (kind) {
    case ex::AnimEventKind::Trigger: return "Trigger";
    case ex::AnimEventKind::Property: return "Property";
    case ex::AnimEventKind::Visibility: return "Visibility";
    case ex::AnimEventKind::Sound: return "Sound";
    case ex::AnimEventKind::Step: return "Step";
    case ex::AnimEventKind::SequenceTrigger: return "Sequence trigger";
    case ex::AnimEventKind::ChargeStage: return "Charge stage";
    }
    return "Event";
}

AnimTimeline anim_timeline(const std::vector<ex::AnimEvent>& events, float duration, const char* what) {
    AnimTimeline out;
    const float d = duration > 1e-6f ? duration : 0.0f;
    for (const ex::AnimEvent& e : events) {
        AnimMarker m;
        m.kind = static_cast<int>(e.kind);
        m.proven = e.proven;
        m.label = e.name;
        m.outside = e.time < -1e-3f || e.time > d + 1e-3f;
        m.pos = d > 0.0f ? std::clamp(e.time / d, 0.0f, 1.0f) : 0.0f;
        m.span = d > 0.0f && e.length > 0.0f ? std::clamp(e.length / d, 0.0f, 1.0f - m.pos) : 0.0f;
        out.markers.push_back(std::move(m));

        AnimEventRow r;
        r.seconds = e.time;
        r.time = fmt("%.3f s", e.time);
        r.kind = anim_event_kind_label(e.kind);
        r.kind_id = static_cast<int>(e.kind);
        r.name = e.name;
        r.payload = e.payload;
        r.proven = e.proven;
        if (m.outside) r.payload += r.payload.empty() ? std::string("outside the ") + what : std::string("  (outside the ") + what + ")";
        if (!e.proven) r.payload += r.payload.empty() ? "UNPROVEN" : "  UNPROVEN";
        out.rows.push_back(std::move(r));
    }
    return out;
}

std::string anim_time_label(float seconds, float duration) {
    char b[64];
    std::snprintf(b, sizeof b, "%.2f / %.2f s", seconds, duration);
    return b;
}

AnimClock anim_advance(AnimClock clock, float dt, float speed, float duration, bool loop) {
    if (duration <= 1e-6f) return AnimClock{0.0f, false};
    if (!clock.playing || dt <= 0.0f || speed <= 0.0f) {
        clock.time = std::clamp(clock.time, 0.0f, duration);
        return clock;
    }
    float t = clock.time + dt * speed;
    if (t >= duration) {
        if (loop) {
            t = std::fmod(t, duration);
        } else {
            t = duration;
            clock.playing = false;
        }
    }
    clock.time = std::max(0.0f, t);
    return clock;
}

// ----------------------------------------------------------------- graph --

namespace {

enum : uint64_t { kMachine = 1, kState = 2, kSequence = 3 };

uint64_t key(uint64_t kind, uint64_t a, uint64_t b) { return (kind << 56) | ((a & 0xFFFFFF) << 28) | (b & 0xFFFFFFF); }

std::string action_text(const cm::AnimMachineAction& a) {
    switch (a.kind) {
    case cm::AnimMachineAction::PlayAnimation: return "Play  " + anim_sequence_label(a.sequence);
    case cm::AnimMachineAction::PlayBlendTree: {
        char b[48];
        std::snprintf(b, sizeof b, "%02x%02x%02x%02x-%02x%02x-%02x%02x", a.blendTree[3], a.blendTree[2], a.blendTree[1],
                      a.blendTree[0], a.blendTree[5], a.blendTree[4], a.blendTree[7], a.blendTree[6]);
        return std::string("Blend tree  ") + b + "...";
    }
    case cm::AnimMachineAction::PlayBlendTreeAlias: return "Blend tree  " + token_label(a.sequence);
    case cm::AnimMachineAction::SetAnimationOptions: return "Set animation options";
    case cm::AnimMachineAction::SetRotation: return "Set rotation";
    default: return "Action " + std::to_string(a.kind);
    }
}

std::string action_detail(const cm::AnimMachineAction& a) {
    std::string s;
    if (a.kind == cm::AnimMachineAction::SetRotation) {
        char b[96];
        std::snprintf(b, sizeof b, "quaternion %.3g, %.3g, %.3g, %.3g", a.rotation[0], a.rotation[1], a.rotation[2], a.rotation[3]);
        return b;
    }
    if (a.kind != cm::AnimMachineAction::SetRotation) {
        add(s, "blend in " + fmt("%g", a.blendInTime) + " s");
        if (a.kind == cm::AnimMachineAction::PlayAnimation || a.kind == cm::AnimMachineAction::SetAnimationOptions)
            add(s, a.blendOutTime < 0.0f ? std::string("out default") : "out " + fmt("%g", a.blendOutTime) + " s");
    }
    if (a.kind == cm::AnimMachineAction::PlayAnimation && (a.flags & 0x10)) add(s, "once");
    if (a.flags) add(s, "flags " + std::to_string(a.flags));
    return s;
}

struct Builder {
    std::vector<AnimGraphRow>& out;
    int machine = -1;
    int state = -1;

    void actions(const std::vector<cm::AnimMachineAction>& list, int depth) {
        for (const cm::AnimMachineAction& a : list) {
            AnimGraphRow r;
            r.depth = depth;
            r.kind = AnimNodeKind::Action;
            r.text = action_text(a);
            r.detail = action_detail(a);
            r.machine = machine;
            r.state = state;
            if (a.kind == cm::AnimMachineAction::PlayAnimation && a.sequence) {
                r.playable = true;
                r.sequence = a.sequence;
                r.once = (a.flags & 0x10) != 0;
            }
            out.push_back(std::move(r));
        }
    }
    void note(const std::string& text, const std::string& detail, int depth) {
        AnimGraphRow r;
        r.depth = depth;
        r.kind = AnimNodeKind::Note;
        r.text = text;
        r.detail = detail;
        r.machine = machine;
        r.state = state;
        out.push_back(std::move(r));
    }
    void action_variants(const std::vector<cm::AnimMachineActionVariant>& list, int depth) {
        for (const cm::AnimMachineActionVariant& v : list) {
            note("Variant  " + token_label(v.token), count(v.actions.size(), "action", "actions"), depth);
            actions(v.actions, depth + 1);
        }
    }
    void transitions(const cm::AnimMachine& m, const std::vector<cm::AnimMachineTransition>& list, int depth) {
        for (const cm::AnimMachineTransition& t : list) {
            AnimGraphRow r;
            r.depth = depth;
            r.kind = AnimNodeKind::Transition;
            r.text = "\xE2\x86\x92  " + (t.targetStateName.empty() ? std::string("(no target)") : t.targetStateName);
            r.detail = t.name;
            if (!t.actions.empty()) add(r.detail, count(t.actions.size(), "action", "actions"));
            r.machine = machine;
            r.state = state;
            for (size_t i = 0; i < m.states.size(); ++i)
                if (m.states[i].name == t.targetStateName) { r.target_state = static_cast<int>(i); break; }
            out.push_back(std::move(r));
            actions(t.actions, depth + 1);
            action_variants(t.variants, depth + 1);
        }
    }
};

} // namespace

uint64_t anim_machine_key(int machine) { return key(kMachine, static_cast<uint64_t>(machine), 0); }
uint64_t anim_state_key(int machine, int state) {
    return key(kState, static_cast<uint64_t>(machine), static_cast<uint64_t>(state));
}
uint64_t anim_sequence_key(size_t sequence) { return key(kSequence, sequence, 0); }

std::string anim_sequence_label(uint64_t sequence) {
    if (!sequence) return "(none)";
    std::string s = trimmed_label(sequence);
    if (s.empty()) return hex64(sequence);
    for (char& c : s)
        if (c == ' ') c = '?';
    return s;
}

std::vector<uint32_t> anim_machine_models(const ex::AnimGraphView& graph, int machine) {
    std::vector<uint32_t> out;
    for (const cm::AnimMachineModelRef& m : graph.set.models)
        if (static_cast<int>(m.machineIndex) == machine && m.modelFileId) out.push_back(m.modelFileId);
    return out;
}

std::vector<uint32_t> anim_sequence_models(const ex::AnimGraphView& graph, uint64_t sequence) {
    std::vector<uint32_t> out;
    if (!sequence) return out;
    const auto plays = [sequence](const std::vector<cm::AnimMachineAction>& actions) {
        for (const cm::AnimMachineAction& a : actions)
            if (a.kind == cm::AnimMachineAction::PlayAnimation && a.sequence == sequence) return true;
        return false;
    };
    const auto plays_any = [&](const std::vector<cm::AnimMachineActionVariant>& variants) {
        for (const cm::AnimMachineActionVariant& v : variants)
            if (plays(v.actions)) return true;
        return false;
    };
    const auto plays_transitions = [&](const std::vector<cm::AnimMachineTransition>& transitions) {
        for (const cm::AnimMachineTransition& t : transitions)
            if (plays(t.actions) || plays_any(t.variants)) return true;
        return false;
    };
    for (size_t mi = 0; mi < graph.set.machines.size(); ++mi) {
        bool hit = false;
        for (const cm::AnimMachineState& st : graph.set.machines[mi].states) {
            hit = plays(st.actions) || plays_any(st.actionVariants) || plays_transitions(st.transitions);
            for (size_t k = 0; !hit && k < st.variants.size(); ++k) {
                const cm::AnimMachineStateVariant& v = st.variants[k];
                hit = plays(v.actions) || plays_any(v.actionVariants) || plays_transitions(v.transitions);
            }
            if (hit) break;
        }
        if (!hit) continue;
        for (uint32_t m : anim_machine_models(graph, static_cast<int>(mi)))
            if (std::find(out.begin(), out.end(), m) == out.end()) out.push_back(m);
    }
    return out;
}

std::string anim_graph_summary(const ex::AnimGraphView& graph) {
    if (!graph.ok) return "No animation machines in this file";
    return count(graph.set.machines.size(), "machine", "machines") + ", " +
           count(graph.set.models.size(), "model", "models") + ", " +
           count(graph.extras.sequences.size(), "sequence", "sequences");
}

std::string anim_stances(const std::vector<uint64_t>& tokens) {
    bool has[26] = {};
    for (uint64_t t : tokens) {
        const unsigned v = static_cast<unsigned>(t & 0x1F);
        if (v >= 1 && v <= 26) has[v - 1] = true;
    }
    std::string s;
    if (has['u' - 'a']) s += 'u';
    for (int i = 0; i < 26; ++i)
        if (has[i] && i != 'u' - 'a') s += static_cast<char>('a' + i);
    return s;
}

// ------------------------------------------------------ proposed blend tree --

namespace {

namespace rp = castlemist::ripper;

/// A group's key: its names from the top, hashed.
uint64_t group_key(uint64_t parent, const std::string& name) {
    uint64_t h = parent ? parent : 1469598103934665603ull;
    for (unsigned char c : name) h = (h ^ c) * 1099511628211ull;
    h = (h ^ 0x1F) * 1099511628211ull;
    return (uint64_t(4) << 56) | (h & 0x00FFFFFFFFFFFFFFull);
}

struct BlendFacts {
    size_t clips = 0;
    float slowest = 0, fastest = 0;  ///< 0 = no clip has a speed
};
BlendFacts blend_facts(const rp::BlendNode& n, const std::vector<rp::BlendClip>& clips) {
    BlendFacts f;
    if (n.clip >= 0) {
        f.clips = 1;
        f.slowest = f.fastest = clips[static_cast<size_t>(n.clip)].speed;
        return f;
    }
    for (const rp::BlendNode& c : n.children) {
        const BlendFacts g = blend_facts(c, clips);
        f.clips += g.clips;
        if (g.fastest <= 0) continue;
        f.slowest = f.fastest > 0 ? std::min(f.slowest, g.slowest) : g.slowest;
        f.fastest = std::max(f.fastest, g.fastest);
    }
    return f;
}

struct BlendRows {
    const AnimBlend& blend;
    const std::set<uint64_t>& expanded;
    std::string filter;  // lowered
    std::vector<AnimGraphRow> out;

    bool matches(const rp::BlendNode& n) const {
        if (filter.find('?') == std::string::npos) return contains(n.name, filter) || contains(n.part, filter);
        const std::string name = lower(n.name);
        for (size_t i = 0; i < filter.size(); ++i)
            if (filter[i] != '?' && (i >= name.size() || name[i] != filter[i])) return false;
        return true;
    }
    bool any(const rp::BlendNode& n) const {
        if (n.clip >= 0) return matches(n);
        for (const rp::BlendNode& c : n.children)
            if (any(c) || (c.clip < 0 && matches(c))) return true;
        return false;
    }

    /// The clips list() shows or keeps under a closed group.
    size_t clips_in(const rp::BlendNode& parent, bool all) const {
        size_t found = 0;
        for (const rp::BlendNode& n : parent.children) {
            const bool own = all || matches(n);
            if (n.clip >= 0) found += own;
            else if (own || any(n)) found += clips_in(n, all || !any(n));
        }
        return found;
    }

    void list(const rp::BlendNode& parent, uint64_t parent_key, int depth, bool all) {
        for (const rp::BlendNode& n : parent.children) {
            const bool own = all || filter.empty() || matches(n);
            if (n.clip >= 0) {
                if (own) clip(n, parent_key, depth);
                continue;
            }
            const bool inside = !filter.empty() && !all && any(n);
            if (!own && !inside) continue;
            AnimGraphRow r;
            r.key = group_key(parent_key, n.name);
            r.depth = depth;
            r.kind = AnimNodeKind::Group;
            r.text = n.name;
            const BlendFacts f = blend_facts(n, blend.clips);
            add(r.detail, n.part);
            add(r.detail, count(f.clips, "clip", "clips"));
            if (f.fastest > 0)
                add(r.detail, f.slowest == f.fastest ? anim_speed_label(f.fastest)
                                                       : fmt("%.1f", f.slowest * kMetresPerUnit) + "-" + anim_speed_label(f.fastest));
            add(r.detail, n.rule);
            r.expandable = true;
            r.expanded = inside || expanded.count(r.key) != 0;
            const bool open = r.expanded;
            const uint64_t key = r.key;
            out.push_back(std::move(r));
            // A group that matches by its own name shows all it has.
            if (open) list(n, key, depth + 1, own && !inside);
        }
    }

    void clip(const rp::BlendNode& n, uint64_t parent_key, int depth) {
        const rp::BlendClip& c = blend.clips[static_cast<size_t>(n.clip)];
        AnimGraphRow r;
        r.key = group_key(parent_key, "#" + std::to_string(n.clip));
        r.depth = depth;
        r.kind = AnimNodeKind::Clip;
        r.text = n.name;
        add(r.detail, n.part);
        if (c.seconds > 0) add(r.detail, fmt("%.2f s", c.seconds));
        add(r.detail, anim_speed_label(c.speed));
        r.playable = true;
        r.clip = n.clip;
        out.push_back(std::move(r));
    }
};

} // namespace

std::vector<AnimGraphRow> anim_blend_rows(const AnimBlend& blend, const std::string& filter, const std::set<uint64_t>& expanded) {
    BlendRows rows{blend, expanded, lower(filter), {}};
    rows.list(blend.tree, 0, 0, false);
    return std::move(rows.out);
}

std::set<uint64_t> anim_blend_open(const AnimBlend& blend) {
    std::set<uint64_t> open;
    const rp::BlendNode* at = &blend.tree;
    uint64_t key = 0;
    const auto moving = [](const rp::BlendNode& n) -> const rp::BlendNode* {
        for (const rp::BlendNode& c : n.children)
            if (c.clip < 0 && c.name == "Moving") return &c;
        return nullptr;
    };
    if (!moving(*at) && !at->children.empty() && at->children.front().clip < 0) {
        at = &at->children.front();
        open.insert(key = group_key(0, at->name));
    }
    if (const rp::BlendNode* m = moving(*at)) {
        open.insert(key = group_key(key, m->name));
        for (const rp::BlendNode& gait : m->children)
            if (gait.clip < 0) open.insert(group_key(key, gait.name));
    }
    return open;
}

std::string anim_blend_summary(const AnimBlend& blend, const std::string& filter) {
    if (!filter.empty())
        return std::to_string(BlendRows{blend, {}, lower(filter), {}}.clips_in(blend.tree, false)) + " of " +
               count(blend.clips.size(), "clip", "clips");
    size_t other = 0;
    for (const rp::BlendNode& n : blend.tree.children)
        if (n.clip < 0 && n.name == rp::kBlendOther) other += blend_facts(n, blend.clips).clips;
    return count(blend.clips.size(), "clip", "clips") + ", " + std::to_string(blend.clips.size() - other) + " in groups, " +
           std::to_string(other) + " in Other";
}

std::vector<AnimGraphRow> anim_graph_rows(const ex::AnimGraphView& graph, const AnimGraphOptions& o) {
    std::vector<AnimGraphRow> out;
    const std::string f = lower(o.filter);
    if (o.mode == 1) {
        for (size_t i = 0; i < graph.extras.sequences.size(); ++i) {
            const cm::AnimSequence& s = graph.extras.sequences[i];
            AnimGraphRow r;
            r.key = anim_sequence_key(i);
            r.kind = AnimNodeKind::Sequence;
            r.text = anim_sequence_label(s.sequence);
            if (!contains(r.text, f)) continue;
            size_t steps = 0, triggers = 0;
            for (const cm::AnimSequenceData& d : s.animationData) { steps += d.steps.size(); triggers += d.triggers.size(); }
            add(r.detail, count(s.animationData.size(), "variant", "variants"));
            add(r.detail, count(steps, "step", "steps"));
            add(r.detail, count(triggers, "trigger", "triggers"));
            r.expandable = !s.animationData.empty();
            r.expanded = r.expandable && o.expanded.count(r.key) != 0;
            r.playable = s.sequence != 0;
            r.sequence = s.sequence;
            out.push_back(r);
            if (!r.expanded) continue;
            for (size_t k = 0; k < s.animationData.size(); ++k) {
                const cm::AnimSequenceData& d = s.animationData[k];
                AnimGraphRow v;
                v.depth = 1;
                v.kind = AnimNodeKind::SequenceVariant;
                v.text = d.token ? token_label(d.token) : std::string("(default)");
                add(v.detail, fmt("%.2f s", ex::sequence_length(d)));
                add(v.detail, count(d.steps.size(), "step", "steps"));
                add(v.detail, count(d.triggers.size(), "trigger", "triggers"));
                if (!d.chargeStages.empty()) add(v.detail, count(d.chargeStages.size(), "charge stage", "charge stages"));
                add(v.detail, "blend " + fmt("%g", d.blendInTime) + " / " + fmt("%g", d.blendOutTime) + " s");
                if (d.flags) add(v.detail, "flags " + std::to_string(d.flags));
                v.playable = s.sequence != 0;
                v.sequence = s.sequence;
                v.variant = static_cast<int>(k);
                out.push_back(std::move(v));
            }
        }
        return out;
    }

    for (size_t mi = 0; mi < graph.set.machines.size(); ++mi) {
        const cm::AnimMachine& m = graph.set.machines[mi];
        const std::vector<uint32_t> models = anim_machine_models(graph, static_cast<int>(mi));
        AnimGraphRow r;
        r.key = anim_machine_key(static_cast<int>(mi));
        r.kind = AnimNodeKind::Machine;
        r.machine = static_cast<int>(mi);
        r.text = "Machine " + std::to_string(mi);
        add(r.detail, count(m.states.size(), "state", "states"));
        add(r.detail, count(models.size(), "model", "models"));
        if (!models.empty()) {
            std::string name = o.model_name ? o.model_name(models.front()) : std::string();
            add(r.detail, name.empty() ? "file " + std::to_string(models.front()) : name);
        }
        // With a filter: a machine shows when its own line or one of its states matches,
        // and then lists the matching states (all of them when its own line matches).
        const bool own = contains(r.text, f) || contains(r.detail, f);
        std::vector<size_t> states;
        for (size_t si = 0; si < m.states.size(); ++si)
            if (f.empty() || own || contains(m.states[si].name, f)) states.push_back(si);
        if (!f.empty() && !own && states.empty()) continue;
        r.expandable = !m.states.empty();
        const bool by_filter = !f.empty() && !own;
        r.expanded = r.expandable && (by_filter || o.expanded.count(r.key) != 0);
        out.push_back(r);
        if (!r.expanded) continue;
        for (size_t si : states) {
            const cm::AnimMachineState& st = m.states[si];
            AnimGraphRow s;
            s.key = anim_state_key(static_cast<int>(mi), static_cast<int>(si));
            s.depth = 1;
            s.kind = AnimNodeKind::State;
            s.machine = static_cast<int>(mi);
            s.state = static_cast<int>(si);
            s.text = st.name.empty() ? std::string("(unnamed)") : st.name;
            add(s.detail, count(st.actions.size(), "action", "actions"));
            add(s.detail, count(st.transitions.size(), "transition", "transitions"));
            if (!st.variants.empty()) add(s.detail, count(st.variants.size(), "variant", "variants"));
            s.expandable = !st.actions.empty() || !st.transitions.empty() || !st.variants.empty() || !st.actionVariants.empty();
            s.expanded = s.expandable && o.expanded.count(s.key) != 0;
            // The state's own clip plays from its line too: its first PlayAnimation.
            for (const cm::AnimMachineAction& a : st.actions)
                if (a.kind == cm::AnimMachineAction::PlayAnimation && a.sequence) {
                    s.playable = true;
                    s.sequence = a.sequence;
                    s.once = (a.flags & 0x10) != 0;
                    break;
                }
            out.push_back(s);
            if (!s.expanded) continue;
            Builder b{out, static_cast<int>(mi), static_cast<int>(si)};
            b.actions(st.actions, 2);
            b.action_variants(st.actionVariants, 2);
            b.transitions(m, st.transitions, 2);
            for (const cm::AnimMachineStateVariant& v : st.variants) {
                std::string d;
                add(d, count(v.actions.size(), "action", "actions"));
                add(d, count(v.transitions.size(), "transition", "transitions"));
                b.note("Variant  " + token_label(v.token), d, 2);
                b.actions(v.actions, 3);
                b.action_variants(v.actionVariants, 3);
                b.transitions(m, v.transitions, 3);
            }
        }
    }
    return out;
}

} // namespace castlemist::ui::shell
