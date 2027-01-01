#include "castlemist/skillfx/effects.h"

#include "detail/content_reader.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>
#include <utility>

namespace castlemist::skillfx {

namespace {

void add_unique(std::vector<uint32_t>& v, uint32_t id) {
    if (std::find(v.begin(), v.end(), id) == v.end()) v.push_back(id);
}

}  // namespace

Effect read_effect(const cntc::PackSet& s, size_t pack, const cntc::Object& o, const ContainerOf& container);

namespace {

using Seen = std::set<std::pair<const cntc::Pack*, uint32_t>>;

// Leaves of `o` (itself when not a compound); compounds' leaves carry the outermost group. With `reached`,
// every node walked (root, nested compounds, leaves) is recorded before `seen` skips a repeat: a node seen
// before had its whole subtree recorded then.
std::vector<Effect> expand_into(const cntc::PackSet& s, size_t pack, const cntc::Object& o, const ContainerOf& container,
                                Seen& seen, std::set<Guid>* reached = nullptr) {
    std::vector<Effect> out;
    std::string group;
    Guid group_guid{};
    std::function<void(size_t, const cntc::Object&)> walk = [&](size_t pi, const cntc::Object& x) {
        if (reached) reached->insert(guid_of(s.packs[pi], x));
        if (!seen.insert({&s.packs[pi], x.begin}).second) return;
        if (!is_compound_kind(x.data_id)) {
            Effect e = read_effect(s, pi, x, container);
            e.group = group;
            e.group_guid = group_guid;
            out.push_back(std::move(e));
            return;
        }
        if (group.empty()) {
            group = codename(x);
            group_guid = guid_of(s.packs[pi], x);
            if (group.empty()) group = "?";
        }
        for (const cntc::Ref& r : x.refs) {
            auto [tp, to] = s.resolve(pi, r);
            if (tp && to && to->type == kEffectType) walk(static_cast<size_t>(tp - s.packs.data()), *to);
        }
    };
    walk(pack, o);
    return out;
}

}  // namespace

std::vector<Effect> expand_effect(const cntc::PackSet& s, size_t pack, const cntc::Object& o, const ContainerOf& container) {
    Seen seen;
    return expand_into(s, pack, o, container, seen);
}

EffectClass effect_class_of_kind(uint32_t kind) {
    switch (kind) {
        case 0: return EffectClass::Audio;
        case 1: case 11: return EffectClass::Compound;
        case 2: return EffectClass::Decal;
        case 3: case 5: return EffectClass::Material;
        case 4: case 6: case 10: return EffectClass::Model;
        case 7: return EffectClass::PostProc;
        case 8: case 9: return EffectClass::ShakeSpring;
        default: return EffectClass::Unknown;
    }
}

const char* effect_class_name(EffectClass c) {
    switch (c) {
        case EffectClass::Audio: return "audio";
        case EffectClass::Compound: return "compound";
        case EffectClass::Decal: return "decal";
        case EffectClass::Material: return "material";
        case EffectClass::Model: return "model";
        case EffectClass::PostProc: return "postproc";
        case EffectClass::ShakeSpring: return "shakespring";
        case EffectClass::Unknown: break;
    }
    return "unknown";
}

bool is_compound_kind(uint32_t kind) { return effect_class_of_kind(kind) == EffectClass::Compound; }

std::string codename(const cntc::Object& o) { return o.code_name; }

/// The letters of a token64 name (gw2model.hpp's detokenizeName64: 5 bits a letter, LSB first).
static std::string token_letters(uint64_t tok) {
    std::string out;
    for (int i = 0; i < 60; i += 5) {
        const uint64_t v = (tok >> i) & 0x1Full;
        if (v == 0) break;
        if (v <= 26) out.push_back(static_cast<char>('a' + v - 1));
    }
    return out;
}

Guid guid_of(const cntc::Pack& p, const cntc::Object& o) {
    Guid g{};
    if (static_cast<uint64_t>(o.begin) + g.size() <= p.content.size())
        std::memcpy(g.data(), p.content.data() + o.begin, g.size());
    return g;
}

Effect read_effect(const cntc::PackSet& s, size_t pack, const cntc::Object& o, const ContainerOf& container) {
    Effect e;
    e.kind = o.data_id;
    e.cls = effect_class_of_kind(o.data_id);
    e.codename = codename(o);
    e.guid = guid_of(s.packs[pack], o);
    if (o.data_id == 6) {
        e.attach_token = s.packs[pack].u64(o, 96);
        e.clip_token = s.packs[pack].u64(o, 136);
        e.attach = token_letters(e.attach_token);
        e.clip = token_letters(e.clip_token);
    }
    if (!is_compound_kind(o.data_id)) {
        const SkillPart leaf = detail::read_leaf(detail::Reader(s), {pack, o.begin});
        e.size = effect_size(leaf);
        e.speed = leaf.speed;
        e.delay_ms = leaf.delay_ms;
        e.decal = leaf.size;
    }
    const std::vector<uint32_t>& refs = s.shared_file_refs();
    for (const auto& [field, idx] : o.files) {
        const uint32_t fid = idx < refs.size() ? refs[idx] : 0;
        if (!fid) continue;
        const std::string c = container ? container(fid) : std::string();
        if (c == "MODL" && !e.model) e.model = fid;
        if (c == "AMSP" && !e.sound) e.sound = fid;
    }
    return e;
}

namespace {

/// What the list's preview plays of an effect, or of a group as a friend sees it.
void add_show(const detail::Reader& r, detail::At at, EffectRow& row) {
    SkillPart friends;
    friends.side = kFriends;
    const std::vector<SkillPart> leaves = detail::read_effect(r, at, friends);
    row.plays = row.model;
    float start = 0;
    for (const SkillPart& p : leaves)
        if (!row.plays && p.model) row.plays = p.model, start = static_cast<float>(p.delay_ms) / 1000.f;
    for (const SkillPart& p : leaves)
        if (p.shake) row.shakes.emplace_back(*p.shake, static_cast<float>(p.delay_ms) / 1000.f - start);
}

}  // namespace

std::string size_text(const EffectRow& row) {
    if (row.decal[0] > 0 && row.decal[1] > 0) {
        char text[64];
        std::snprintf(text, sizeof text, "%.4g x %.4g", static_cast<double>(row.decal[0]), static_cast<double>(row.decal[1]));
        return text;
    }
    return row.model ? row.size.text() : std::string();
}

std::vector<EffectRow> effect_rows(const cntc::PackSet& s, const ContainerOf& container) {
    std::vector<EffectRow> rows;
    for (size_t pi = 0; pi < s.packs.size(); ++pi) {
        const cntc::Pack& p = s.packs[pi];
        for (const cntc::Object& o : p.objects) {
            if (o.type != kEffectType) continue;
            const Effect e = read_effect(s, pi, o, container);
            EffectRow r;
            r.uid = p.u32(o, 20);
            r.kind = e.kind;
            r.model = e.model;
            r.sound = e.sound;
            r.codename = e.codename;
            r.size = e.size;
            r.decal = e.decal;
            add_show(detail::Reader(s), {pi, o.begin}, r);
            for (const cntc::Ref& ref : o.refs) {
                auto [tp, to] = s.resolve(pi, ref);
                if (tp && to && to->type == kEffectType) ++r.children;
            }
            rows.push_back(std::move(r));
        }
    }
    return rows;
}

SkillLinks find_effects(const cntc::PackSet& s, size_t pack, const cntc::Object& skill, const ContainerOf& container) {
    SkillLinks out;
    std::set<std::pair<const cntc::Pack*, uint32_t>> seen;
    auto pidx = [&](const cntc::Pack* p) { return static_cast<size_t>(p - s.packs.data()); };
    // A compound effect (kind 1 or 11) is a group: its type-183 targets replace it, recursively. Each
    // reference is recorded in `reached` even when its effect rows were already emitted (R3).
    auto add = [&](size_t pi, const cntc::Object& o, uint32_t field, const char* source, uint32_t via) {
        for (Effect& e : expand_into(s, pi, o, container, seen, &out.reached)) {
            e.field = field;
            e.source = source;
            e.via = via;
            out.effects.push_back(std::move(e));
        }
    };
    // Asset carriers: any type but skills, effects, buffs, facts and bars that holds a MODL or
    // AMSP. Their effects come along; their refs are followed one more hop.
    std::set<std::pair<const cntc::Pack*, uint32_t>> visited;
    std::function<void(size_t, const cntc::Object&, uint32_t, int)> visit = [&](size_t pi, const cntc::Object& o,
                                                                               uint32_t field, int hop) {
        if (!visited.insert({&s.packs[pi], o.begin}).second) return;
        Asset a;
        a.field = field;
        a.type = o.type;
        a.data_id = o.data_id;
        a.codename = codename(o);
        const std::vector<uint32_t>& refs = s.shared_file_refs();
        for (const auto& [f, idx] : o.files) {
            const uint32_t fid = idx < refs.size() ? refs[idx] : 0;
            if (!fid) continue;
            const std::string c = container ? container(fid) : std::string();
            if (c == "MODL" && !a.model) a.model = fid;
            if (c == "AMSP" && !a.sound) a.sound = fid;
        }
        if (o.type == kAnimSetType) std::swap(a.anim_set, a.model);
        if (a.model || a.sound || a.anim_set) out.assets.push_back(a);
        for (const cntc::Ref& r : o.refs) {
            auto [tp, to] = s.resolve(pi, r);
            if (!tp || !to) continue;
            if (to->type == kEffectType) add(pidx(tp), *to, field, "asset", o.data_id);
            else if (hop < 2 && to->type != kSkillType && to->type != kBuffType && to->type != kFactType &&
                     to->type != kBarType)
                visit(pidx(tp), *to, field, hop + 1);
        }
    };
    for (const cntc::Ref& r : skill.refs) {
        auto [tp, to] = s.resolve(pack, r);
        if (!tp || !to) continue;
        if (to->type == kEffectType) add(pidx(tp), *to, r.field, "content", 0);
        else if (to->type == kSkillType && to->data_id < kFirstOwnSkillId) add_unique(out.applies, to->data_id);
        else if (to->type == kSkillType) add_unique(out.related_skills, to->data_id);
        else if (to->type == kBuffType) {
            for (const cntc::Ref& br : to->refs) {
                auto [bp, bo] = s.resolve(pidx(tp), br);
                if (bp && bo && bo->type == kEffectType) add(pidx(bp), *bo, r.field, "buff", to->data_id);
            }
        } else if (to->type != kFactType && to->type != kBarType) {
            visit(pidx(tp), *to, r.field, 1);
        }
    }
    return out;
}

}  // namespace castlemist::skillfx
