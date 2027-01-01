/// @file
/// @brief The visual effects a GW2 skill links to in the cntc content datastore.
///
/// A skill is a type-64 content object; its effects are type-183 objects it points at
/// (an optional MODL effect model and an optional AMSP sound script each). A kind-1
/// effect is a group whose refs are further effects. Measured on Firebrand, see
/// docs/research/gw2-skill-effects.md.

#pragma once

#include "castlemist/format/cntc_pack.h"
#include "castlemist/skillfx/body_look.h"
#include "castlemist/skillfx/effect_size.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace castlemist::skillfx {

/// @brief An object's first 16 bytes: the content GUID arcdps logs and Elite Insights use.
using Guid = std::array<uint8_t, 16>;

constexpr uint32_t kSkillType = 64;
constexpr uint32_t kEffectType = 183;
constexpr uint32_t kItemType = 35;
constexpr uint32_t kBarType = 65;
constexpr uint32_t kBuffType = 77;        ///< Buff / trait-like object (icon, back-ref to a skill at +136).
constexpr uint32_t kFactType = 377;       ///< Skill fact (icon).
/// Animation set: its MODL is the whole character animation library (104256: 369 MB, identified by
/// the user 2026-11-04). Kept as Asset::anim_set for cast animations; never exported as an effect model.
constexpr uint32_t kAnimSetType = 67;
/// @brief Skill dataIds below this are boons and conditions (717 Protection, 737 Burning, ...).
constexpr uint32_t kFirstOwnSkillId = 2000;

/// @brief The client class an effect `kind` builds (EfCliContext's factory 0x141345920,
///        2026-09 build). Each class's vtable sits just before its source file's name in
///        .rdata; kinds 3/5 and 8/9 are two classes each in EfCliEffectMaterial.cpp and
///        EfCliEffectShakeSpring.cpp. docs/research/gw2-skill-effects.md, 2026-10-28.
enum class EffectClass : uint8_t { Unknown, Audio, Compound, Decal, Material, Model, PostProc, ShakeSpring };

/// @brief 0 Audio; 1, 11 Compound; 2 Decal; 3, 5 Material; 4, 6, 10 Model; 7 PostProc;
///        8, 9 ShakeSpring; anything else Unknown (the factory asserts).
EffectClass effect_class_of_kind(uint32_t kind);

/// @brief Lower-case name ("audio", "compound", ..., "unknown").
const char* effect_class_name(EffectClass c);

/// @brief True for the kinds whose refs are child effects (1 and 11).
bool is_compound_kind(uint32_t kind);

/// @brief One effect of a skill.
struct Effect {
    uint32_t field = 0;              ///< Slot in the referring object (0 for unlinked/paired effects).
    uint32_t kind = 0;               ///< The effect's dataId (@+40): the client class it builds (cls).
    EffectClass cls = EffectClass::Unknown;
    std::string codename;            ///< Content slug, e.g. "Bmt2N.a7wVK".
    uint32_t model = 0, sound = 0;   ///< First MODL / AMSP fileId; 0 = none.
    Guid guid{};
    std::string source = "content";  ///< "content" (linked from the skill), "buff" (from a buff the skill
                                     ///< links), "asset" (from an asset object) or "arcdps" (paired from logs).
    uint32_t via = 0;                ///< "buff" / "asset": the dataId of the object it came through.
    std::string group;               ///< Codename of the outermost compound it was expanded from ("" = none).
    Guid group_guid{};               ///< That compound's GUID (zero = none).
    std::string ei_name;             ///< Elite Insights' name for the GUID, if known.
    uint32_t count = 0;              ///< arcdps: number of casts the pairing was seen in.
    bool on_target = false;          ///< arcdps: most of its uses played on another agent (the foe), not the caster.
    /// Pairing origins that saw it (G1-T1, 2026-12-04): "arcdps" (raw logs) or "pairings-file" (a stored
    /// evtc-pairs table). Exported as `provenance`: "native" first unless source is "arcdps", then these.
    std::vector<std::string> provenance;
    /// arcdps ground uses (Pairing::ground, 2026-11-05): scale, duration (ms, 0 = own) and the origin
    /// from the caster (GW2 inches: right, forward, up). ground = 0: none seen.
    uint32_t ground = 0;
    float scale = 1.f;
    uint32_t duration_ms = 0;
    float offset[3] = {0.f, 0.f, 0.f};
    /// Model effects (kind 6, 2026-11-05): two token64 names (the bone-name packing,
    /// tokenizeBoneName) in the object. +96: where it attaches ("root", "aura", "projectile", ...);
    /// +136: the model clip it plays ("castt", "castc", "areas", "impacts", "projectiles"; the
    /// two-digit suffix is folded into the top nibble, so the clip is matched by token, not name).
    uint64_t attach_token = 0, clip_token = 0;
    std::string attach, clip;        ///< Their letters (detokenizeName64; no digit suffix).
    /// How it is drawn, as the Skill preview does: its size, how fast its clip runs, when it starts, and
    /// a decal's width, length and depth in inches.
    EffectSize size;
    float speed = 1.f;
    uint32_t delay_ms = 0;
    std::array<float, 3> decal{};
};

/// @brief fileId -> its container fourcc ("MODL", "AMSP", ...), "" when unknown (the index DB, injected).
using ContainerOf = std::function<std::string(uint32_t)>;

/// @brief The code name from the object's name field ("Bp5rI.EWIp2"); a part of another
///        object has that one's; "" if none.
std::string codename(const cntc::Object& o);

/// @brief The object's first 16 bytes.
Guid guid_of(const cntc::Pack& p, const cntc::Object& o);

/// @brief Reads one type-183 object.
Effect read_effect(const cntc::PackSet& s, size_t pack, const cntc::Object& o, const ContainerOf& container);

/// @brief The effect itself, or for a compound (kind 1 / 11) its leaf effects, recursively, each
///        with `group` / `group_guid` naming this compound. Each object once (cycles end).
std::vector<Effect> expand_effect(const cntc::PackSet& s, size_t pack, const cntc::Object& o, const ContainerOf& container);

/// @brief One type-183 object as the Particle Browser's Effects tab lists it.
struct EffectRow {
    uint32_t uid = 0;          ///< @+20
    uint32_t kind = 0;         ///< @+40 (effect_class_of_kind)
    uint32_t model = 0, sound = 0;
    uint32_t children = 0;     ///< refs to other effects (compound kinds)
    std::string codename;
    EffectSize size;                 ///< of its model
    std::array<float, 3> decal{};    ///< a decal's width, length and depth, inches
    uint32_t plays = 0;              ///< the model to show for it: its own, or the first one of a group
    /// The shakes of the view in it or in its group, each with its seconds from the start of that model.
    std::vector<std::pair<CameraShake, float>> shakes;
};

/// @brief Its size as the list shows it: "1", "0.8 to 1.2", a decal's "200 x 200"; "" when it draws nothing.
std::string size_text(const EffectRow& row);

/// @brief Every type-183 object of every pack, in pack order.
std::vector<EffectRow> effect_rows(const cntc::PackSet& s, const ContainerOf& container);

/// @brief A non-effect object a skill reaches that carries its own model or sound script
///        (e.g. Dragonhunter's type-199 `Lyg/J.GCMsn`, MODL 54111 + AMSP 54107: a trap or projectile).
struct Asset {
    uint32_t field = 0;              ///< Slot in the skill (of the first hop).
    uint32_t type = 0, data_id = 0;
    std::string codename;
    uint32_t model = 0, sound = 0;   ///< First MODL / AMSP fileId; 0 = none.
    uint32_t anim_set = 0;           ///< kAnimSetType: its MODL fileId (model stays 0, not exported).
};

/// @brief What one skill points at.
struct SkillLinks {
    std::vector<Effect> effects;            ///< Field order; compound (kind 1 / 11) groups expanded in place.
    std::vector<Asset> assets;              ///< Asset carriers within two hops (not through skills, buffs, facts, bars).
    std::vector<uint32_t> related_skills;   ///< Other skills (flip skills, charges, ...).
    std::vector<uint32_t> applies;          ///< Boons/conditions (dataId < kFirstOwnSkillId).
    /// Every effect GUID the skill reaches natively (R3, 2026-12-04): each root it links (directly, through a
    /// buff or through an asset carrier), every compound nested under a root, and every leaf. Recorded as the
    /// graph is walked, before `effects` drops repeats, so a compound that is both nested (X = {I}) and linked
    /// directly (I) counts, whatever order the refs come in. Pairings never add to it.
    std::set<Guid> reached;
};

/// @brief The effects, related skills and boons a skill points at directly; plus the effects of
///        the buffs (type 77) it points at, and asset carriers (any other type with a MODL or AMSP)
///        up to two hops away, with the effects those link.
SkillLinks find_effects(const cntc::PackSet& s, size_t pack, const cntc::Object& skill, const ContainerOf& container);

}  // namespace castlemist::skillfx
