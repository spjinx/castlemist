/// @file
/// @brief Every skill of one codename namespace (e.g. Firebrand's "Bp5rI."), with its effects.
///
/// The public API misses skills (all tome chapters), so the set comes from the dat: every
/// type-64 object whose codename shares the seed skills' prefix. Tomes are bundle items
/// (type 35) whose bar (type 65, ref at +264) lists the chapter skills at +192 + 112*k.

#pragma once

#include "castlemist/skillfx/effects.h"

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::skillfx {

/// @brief One skill of the set.
struct SkillEntry {
    uint32_t id = 0;            ///< dataId (the API id).
    std::string codename;
    std::string label;          ///< Display name; filled by apply_pairings (export.h).
    uint32_t bundle_item = 0;   ///< Bundle slot skills (tome pages): the item's dataId.
    int bundle_slot = -1;       ///< 0..5, or -1.
    SkillLinks links;
};

/// @brief A namespace's skills and the effects none of them link to.
struct SkillSet {
    std::string skill_namespace, effect_namespace;  ///< Prefixes up to and including the '.', e.g. "Bp5rI.".
    std::vector<SkillEntry> skills;                  ///< Ordered by id.
    std::vector<Effect> unlinked;                    ///< Effects in effect_namespace that no skill links to.
};

/// @brief Builds the set for the namespace most of `seed_skill_ids` share.
SkillSet build_skill_set(const cntc::PackSet& s, const std::vector<uint32_t>& seed_skill_ids,
                         const ContainerOf& container);

/// @brief One specialization's seeds (skill ids from the API; core = id 0).
struct SpecSeeds {
    uint32_t id = 0;
    std::string name;
    bool elite = false;
    std::vector<uint32_t> seeds;
};

/// @brief A profession: each spec's skill set (their `unlinked` left empty) and one unlinked bin.
struct ProfessionSet {
    std::string name;
    std::vector<SpecSeeds> specs;                ///< Same order as `sets`.
    std::vector<SkillSet> sets;                  ///< A spec whose seeds were not found has an empty namespace.
    std::vector<std::string> effect_namespaces;  ///< Effect namespaces the profession owns (see below).
    std::vector<Effect> unlinked;                ///< Their effects no skill of any spec links to.
};

/// @brief Every type-64 object's direct and grouped effects, tallied by (effect namespace, skill namespace).
using NamespaceLinks = std::map<std::string, std::map<std::string, size_t>>;
NamespaceLinks namespace_links(const cntc::PackSet& s, const ContainerOf& container);

/// @brief Effect namespaces of which at least `share` of the linking skills are in `skill_namespaces`.
std::vector<std::string> owned_namespaces(const NamespaceLinks& links, const std::set<std::string>& skill_namespaces,
                                          double share = 0.9);

/// @brief Builds every spec's set, then the profession's unlinked bin from `owned_namespaces`.
ProfessionSet build_profession_set(const cntc::PackSet& s, const std::string& name, const std::vector<SpecSeeds>& specs,
                                   const ContainerOf& container, double share = 0.9);

/// @brief Every type-64 object's native effect links: effect GUID -> the dataIds of the skills that reach
/// it (SkillLinks::reached: each root, every nested compound and every leaf of find_effects' walk, the
/// same set a SkillSet's skills carry). Lets validate_pairings tell a link outside the export from an
/// orphan (R1, 2026-12-04); a GUID no skill reaches has no entry (R3).
std::map<Guid, std::set<uint32_t>> native_owners(const cntc::PackSet& s, const ContainerOf& container);

/// @brief Every type-183 object, by GUID.
std::map<Guid, std::pair<size_t, const cntc::Object*>> effect_index(const cntc::PackSet& s);

}  // namespace castlemist::skillfx
