#include "castlemist/skillfx/skill_set.h"

#include <algorithm>
#include <set>

namespace castlemist::skillfx {

namespace {

constexpr uint32_t kItemBarField = 264;   // bundle item -> its type-65 skill bar
constexpr uint32_t kBarFirstSlot = 192;   // bar slots: +192 + 112*k, k = 0..5
constexpr uint32_t kBarSlotStride = 112;
constexpr int kBarSlots = 6;

std::string prefix_of(const std::string& slug) {
    const size_t dot = slug.find('.');
    return dot == std::string::npos ? std::string() : slug.substr(0, dot + 1);
}

// The prefix most of `slugs` share ("" when none has one).
std::string majority_prefix(const std::vector<std::string>& slugs) {
    std::map<std::string, size_t> n;
    for (const std::string& s : slugs)
        if (std::string p = prefix_of(s); !p.empty()) ++n[p];
    std::string best;
    size_t most = 0;
    for (const auto& [p, c] : n)
        if (c > most) {
            best = p;
            most = c;
        }
    return best;
}

size_t index_of(const cntc::PackSet& s, const cntc::Pack* p) { return static_cast<size_t>(p - s.packs.data()); }

}  // namespace

SkillSet build_skill_set(const cntc::PackSet& s, const std::vector<uint32_t>& seed_skill_ids,
                         const ContainerOf& container) {
    SkillSet out;
    const std::set<uint32_t> seeds(seed_skill_ids.begin(), seed_skill_ids.end());
    std::vector<std::string> seed_slugs;
    for (const cntc::Pack& p : s.packs)
        for (const cntc::Object& o : p.objects)
            if (o.type == kSkillType && seeds.count(o.data_id)) seed_slugs.push_back(codename(o));
    out.skill_namespace = majority_prefix(seed_slugs);
    if (out.skill_namespace.empty()) return out;

    std::map<uint32_t, size_t> by_id;  // dataId -> index in out.skills
    for (size_t pi = 0; pi < s.packs.size(); ++pi)
        for (const cntc::Object& o : s.packs[pi].objects) {
            if (o.type != kSkillType || by_id.count(o.data_id)) continue;
            std::string slug = codename(o);
            if (prefix_of(slug) != out.skill_namespace) continue;
            SkillEntry e;
            e.id = o.data_id;
            e.codename = std::move(slug);
            e.links = find_effects(s, pi, o, container);
            by_id[e.id] = out.skills.size();
            out.skills.push_back(std::move(e));
        }

    // Bundle items (tomes): item +264 -> bar; bar slots name the bundle's skills.
    for (size_t pi = 0; pi < s.packs.size(); ++pi)
        for (const cntc::Object& item : s.packs[pi].objects) {
            if (item.type != kItemType || prefix_of(codename(item)) != out.skill_namespace) continue;
            for (const cntc::Ref& r : item.refs) {
                if (r.field != kItemBarField) continue;
                auto [bp, bar] = s.resolve(pi, r);
                if (!bp || !bar || bar->type != kBarType) continue;
                for (const cntc::Ref& slot : bar->refs) {
                    if (slot.field < kBarFirstSlot || (slot.field - kBarFirstSlot) % kBarSlotStride) continue;
                    const int k = static_cast<int>((slot.field - kBarFirstSlot) / kBarSlotStride);
                    if (k >= kBarSlots) continue;
                    auto [sp, skill] = s.resolve(index_of(s, bp), slot);
                    if (!sp || !skill || skill->type != kSkillType) continue;
                    auto it = by_id.find(skill->data_id);
                    if (it == by_id.end()) continue;
                    out.skills[it->second].bundle_item = item.data_id;
                    out.skills[it->second].bundle_slot = k;
                }
            }
        }
    std::sort(out.skills.begin(), out.skills.end(), [](const SkillEntry& a, const SkillEntry& b) { return a.id < b.id; });

    std::vector<std::string> fx_slugs;
    std::set<Guid> linked;
    for (const SkillEntry& e : out.skills)
        for (const Effect& f : e.links.effects) {
            fx_slugs.push_back(f.codename);
            linked.insert(f.guid);
        }
    out.effect_namespace = majority_prefix(fx_slugs);
    if (out.effect_namespace.empty()) return out;
    for (size_t pi = 0; pi < s.packs.size(); ++pi)
        for (const cntc::Object& o : s.packs[pi].objects) {
            if (o.type != kEffectType || prefix_of(codename(o)) != out.effect_namespace) continue;
            Effect f = read_effect(s, pi, o, container);
            if (!linked.count(f.guid)) out.unlinked.push_back(std::move(f));
        }
    return out;
}

NamespaceLinks namespace_links(const cntc::PackSet& s, const ContainerOf& container) {
    NamespaceLinks out;
    for (size_t pi = 0; pi < s.packs.size(); ++pi)
        for (const cntc::Object& o : s.packs[pi].objects) {
            if (o.type != kSkillType) continue;
            const std::string sn = prefix_of(codename(o));
            if (sn.empty()) continue;
            for (const Effect& e : find_effects(s, pi, o, container).effects)
                if (std::string en = prefix_of(e.codename); !en.empty()) ++out[en][sn];
        }
    return out;
}

std::map<Guid, std::set<uint32_t>> native_owners(const cntc::PackSet& s, const ContainerOf& container) {
    std::map<Guid, std::set<uint32_t>> out;
    for (size_t pi = 0; pi < s.packs.size(); ++pi)
        for (const cntc::Object& o : s.packs[pi].objects) {
            if (o.type != kSkillType) continue;
            for (const Guid& g : find_effects(s, pi, o, container).reached) out[g].insert(o.data_id);
        }
    return out;
}

std::vector<std::string> owned_namespaces(const NamespaceLinks& links, const std::set<std::string>& skill_namespaces,
                                          double share) {
    std::vector<std::string> out;
    for (const auto& [en, by] : links) {
        size_t mine = 0, all = 0;
        for (const auto& [sn, n] : by) {
            all += n;
            if (skill_namespaces.count(sn)) mine += n;
        }
        if (mine > 0 && static_cast<double>(mine) >= share * static_cast<double>(all)) out.push_back(en);
    }
    return out;
}

ProfessionSet build_profession_set(const cntc::PackSet& s, const std::string& name, const std::vector<SpecSeeds>& specs,
                                   const ContainerOf& container, double share) {
    ProfessionSet out;
    out.name = name;
    out.specs = specs;
    std::set<std::string> skill_ns;
    std::set<Guid> linked;
    for (const SpecSeeds& sp : specs) {
        SkillSet set = build_skill_set(s, sp.seeds, container);
        set.unlinked.clear();
        if (!set.skill_namespace.empty()) skill_ns.insert(set.skill_namespace);
        for (const SkillEntry& e : set.skills)
            for (const Effect& f : e.links.effects) {
                linked.insert(f.guid);
                if (!f.group.empty()) linked.insert(f.group_guid);
            }
        out.sets.push_back(std::move(set));
    }
    out.effect_namespaces = owned_namespaces(namespace_links(s, container), skill_ns, share);
    const std::set<std::string> owned(out.effect_namespaces.begin(), out.effect_namespaces.end());
    // Roots: owned effects no compound (of any namespace) contains; each expanded to its leaves.
    std::set<std::pair<const cntc::Pack*, uint32_t>> children;
    for (size_t pi = 0; pi < s.packs.size(); ++pi)
        for (const cntc::Object& o : s.packs[pi].objects) {
            if (o.type != kEffectType || !is_compound_kind(o.data_id)) continue;
            for (const cntc::Ref& r : o.refs) {
                auto [tp, to] = s.resolve(pi, r);
                if (tp && to && to->type == kEffectType && to != &o) children.insert({tp, to->begin});
            }
        }
    for (size_t pi = 0; pi < s.packs.size(); ++pi)
        for (const cntc::Object& o : s.packs[pi].objects) {
            if (o.type != kEffectType || !owned.count(prefix_of(codename(o)))) continue;
            if (children.count({&s.packs[pi], o.begin}) || linked.count(guid_of(s.packs[pi], o))) continue;
            for (Effect& f : expand_effect(s, pi, o, container))
                if (!linked.count(f.guid)) out.unlinked.push_back(std::move(f));
        }
    return out;
}

std::map<Guid, std::pair<size_t, const cntc::Object*>> effect_index(const cntc::PackSet& s) {
    std::map<Guid, std::pair<size_t, const cntc::Object*>> out;
    for (size_t pi = 0; pi < s.packs.size(); ++pi)
        for (const cntc::Object& o : s.packs[pi].objects)
            if (o.type == kEffectType) out.emplace(guid_of(s.packs[pi], o), std::make_pair(pi, &o));
    return out;
}

}  // namespace castlemist::skillfx
