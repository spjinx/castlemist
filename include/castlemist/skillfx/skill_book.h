#pragma once
/// @file
/// @brief Every skill of the game with what a player sees and hears: its animation, its
///        effects with their moment and place, its sounds, its chain, and where it sits
///        (weapon and profession, or a creature).
///
/// Read once from the content packs into a small table, so the packs (over 300 MB) can go
/// again. The fields and what they mean: docs/research/gw2-skill-effects.md, "When and where
/// a skill's effects play". Headless, no window: the Skill preview and its tests share it.
/// @ingroup skillfx

#include "castlemist/format/cntc_pack.h"
#include "castlemist/skillfx/body_look.h"
#include "castlemist/skillfx/effect_size.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace castlemist::skillfx {

/// The moment an effect starts (one bit in the data).
namespace moment {
/// A boon or the like: it is on (body), its first stack, it is on (main hand's weapon, off hand's).
inline constexpr uint32_t kBuff = 0x1, kBuffFirst = 0x4, kBuffMain = 0x200000, kBuffOff = 0x400000;
inline constexpr uint32_t kCast = 0x80000, kCastWeapon = 0x100000;   ///< the skill starts: body, main hand's weapon
/// The skill goes off (trigger 1 of its animation): body, body until the cast ends, main hand's weapon, the same
/// until the cast ends, off hand's weapon.
inline constexpr uint32_t kFire = 0x8 | 0x10 | 0x20 | 0x40 | 0x80;
/// A hit: on the target, the same for a critical one, on the attacker's weapon.
inline constexpr uint32_t kHitTarget = 0x100, kHitCritical = 0x200, kHitWeapon = 0x400;
inline constexpr uint32_t kProjectile = 0x2000, kProjectileEnd = 0x4000;
/// The streak of a weapon has two places, each started and stopped by triggers of its own; a start is for both hands.
/// Only the first entry of a place plays.
inline constexpr uint32_t kStreakMain = 0x8000, kStreakMain2 = 0x10000, kStreakOff = 0x20000, kStreakOff2 = 0x40000;
inline constexpr uint32_t kStreaks = kStreakMain | kStreakMain2 | kStreakOff | kStreakOff2;
/// When these are is not found out: a character's own code never asks for them.
inline constexpr uint32_t kUnknown = 0x2 | 0x800 | 0x1000 | 0x800000;
/// These stay until the skill ends, then stop. The others run out by themselves.
inline constexpr uint32_t kHeld = 0x180050;
/// Our own bit: the skill names this effect among its values, for the game's server to start.
/// When it does is not in the files.
inline constexpr uint32_t kByServer = 0x80000000;
}  // namespace moment

/// Where an effect plays (one bit in the data).
namespace place {
inline constexpr uint32_t kBody = 0x1;        ///< on its point, turns with it
inline constexpr uint32_t kOtherEdge = 0x2;   ///< put at the other one's edge that faces the owner, half way up
inline constexpr uint32_t kBone = 0x4;        ///< as kBody, but it does not grow with the body
inline constexpr uint32_t kOwnEdge = 0x8;     ///< put at the owner's edge that faces the other one, half way up
// These go along with their point, but keep their way: as the owner looks, along the line to the other one, as the ground
// lies (two of them), any way round.
inline constexpr uint32_t kUpright = 0x10, kFaceOther = 0x40, kSlope = 0x80, kSlopeSame = 0x100, kAnyWay = 0x200;
inline constexpr uint32_t kEdges = kOtherEdge | kOwnEdge;
inline constexpr uint32_t kTurns = kBody | kOtherEdge | kBone;
inline constexpr uint32_t kGrows = ~(kBone | kOwnEdge | kSlopeSame);
}  // namespace place
/// Whose point a part sits on at a moment: a hand's weapon (0 main, 1 off), or -1 the body.
int weapon_of(uint32_t moment);

/// Who sees a part: some effects have a look for friends and another for foes.
inline constexpr uint8_t kFriends = 1, kFoes = 2;

/// A node of a beam's model that is put on a point of the body at the far end (token64 names).
struct BeamTie {
    uint64_t system = 0;   ///< the beam's own system the node belongs to
    uint64_t node = 0;
    uint64_t point = 0;    ///< on the body: the entry's own far point goes before it
};

/// One part of a skill's look or sound: a leaf of its effects (groups are opened up).
struct SkillPart {
    uint32_t moment = 0, place = 0;   ///< the bits above
    uint16_t entry = 0;               ///< its place in the owner's list: the leaves of a group share it
    /// Where the effect's other end sits (a beam's, or an effect that reaches from one to the other): 0 it has none,
    /// 1 on the owner's body, 2 on the other one's; and the token64 of the point there.
    uint8_t to = 0;
    uint64_t to_bone = 0;
    uint8_t side = kFriends | kFoes;  ///< who sees it
    bool border = false;              ///< (0x1) it marks the edge of an area: a ball that is only seen where it cuts the ground
    bool own_only = false;            ///< only the one who does the skill sees it
    uint32_t kind = 0;                ///< the effect's kind (effect_class_of_kind)
    uint32_t pack = 0, offset = 0;    ///< its content object: pack file id and offset
    uint32_t model = 0;               ///< file id of its model, 0 = none
    uint32_t sound = 0;               ///< file id of its sound script, 0 = the body's own script
    uint64_t bone = 0, clip = 0;      ///< token64: where it sits, the model clip it plays
    float scale = 1.f;                ///< with the middle of the random range in it
    float speed = 1.f;                ///< of the model's clip
    uint32_t delay_ms = 0;
    uint32_t last_ms = 0;             ///< how long it stays by its own data, 0 = as long as its model
    uint64_t own_bone = 0;            ///< its own point that is put on the body's bone
    std::array<float, 3> shift{};     ///< moved by this in the effect's own space, inches (the stored signs of the first two turned)
    uint32_t let_go_ms = 0;           ///< from then on it stays where it is; 0 = never
    std::array<float, 2> dice{1, 1};  ///< the least and the most the random range makes of its size
    float smallest = 0, largest = 0;  ///< limits of its size, 0 = none
    bool same_size = false;           ///< it does not grow with a bigger body
    bool by_distance = false;         ///< larger the farther away it is seen from
    bool real_time = false;           ///< Quickness and Slow do not change it
    uint32_t pause_ms = 0;            ///< it does not start again within this time
    bool stays = false;               ///< it is put on its point once and does not go along
    bool no_turn = false;             ///< it does not turn with the body
    bool on_ground = false;           ///< it is put on the ground under its place
    std::array<float, 3> size{};      ///< a picture on the ground (kind 2): width, length, depth. Put down once, then it lies there
    uint32_t picture = 0;             ///< file id of its picture
    uint32_t picture_material = 0;    ///< and of the material that says how it mixes with the ground
    std::vector<BeamTie> ties;        ///< a beam's (kind 4)
    std::shared_ptr<const BodyGlow> glow;     ///< a glow on the body (kind 5) of a way that is drawn
    std::shared_ptr<const CameraShake> shake; ///< of the camera (kinds 8 and 9)
    /// The sounds of the script it starts: name and seconds after the effect's start.
    std::vector<std::pair<uint64_t, float>> cues;
};

/// How large the effect is drawn: on a body it grows with it, unless it says no or is a streak, which is a part of
/// what it sits on. Where an entry of a skill puts it can say no as well: part_size().
EffectSize effect_size(const SkillPart& part);

struct BookSkill {
    uint32_t id = 0;
    uint32_t flags = 0;
    uint32_t pack = 0, offset = 0;             ///< its content object
    bool buff = false;                         ///< a boon, condition or the like: nobody "does" it
    std::array<uint64_t, 2> sequence{};        ///< the animation on land, in water; 0 = none
    std::array<uint64_t, 2> variant{};
    // What the game draws on the ground while you aim.
    uint32_t ring = 0, ring_bad = 0;           ///< file ids of the circle's picture, of the one for a place not allowed; 0 = the usual
    bool aims_with_model = false;              ///< a model shows the area
    uint32_t aim_flags = 0;                    ///< 0x2 a line from the caster, 0x4 no circle
    /// Which of the two is played: the one on land when there is one.
    size_t way() const { return !sequence[0] && sequence[1] ? 1 : 0; }
    float range = 0, min_range = 0, radius = 0;   ///< inches
    uint32_t recharge_ms = 0;
    bool fixed_speed = false;                  ///< Quickness and Slow do not change it
    // What a shot needs. 0 or nothing = the files do not say.
    uint64_t launch_bone = 0;                  ///< the point it leaves from
    uint8_t launch_from = kNoLaunch;           ///< 0 the body, 1 the main hand's weapon, 2 the off hand's
    float shot_speed = 0;                      ///< inches a second, by a named value
    uint8_t shot_path = 0;                     ///< 1 arc, 4 straight, 2, 8, 32 along the ground, 16, 64 a circle
    uint8_t shots = 0;                         ///< how many in one go
    uint32_t shots_gap_ms = 0;                 ///< between two of them
    uint8_t damage = 0;                        ///< its kind: 0 physical, 2 fire, 3 cold, 4 lightning
    static constexpr uint8_t kNoLaunch = 0xFF;
    std::vector<uint32_t> next;                ///< the skill that comes after it in a chain
    std::vector<SkillPart> parts;

    bool ground_aimed() const { return flags & 0x1000; }
    /// The game draws a circle while you aim it.
    bool has_ring() const { return ground_aimed() && radius > 0 && !(aim_flags & 0x4) && !aims_with_model; }
    /// A weapon skin with effects of its own does not change this skill's.
    bool keeps_effects() const { return flags & 0x200; }
};

/// A weapon's skill in a profession's hands.
struct BookSlot {
    uint8_t weapon = 0xFF;      ///< the weapon skin's type number (0 sword, 1 hammer, ...)
    uint8_t profession = 0;     ///< 1 Guardian ... 9 Revenant; 0 = no profession of its own
    uint8_t slot = 0;           ///< 1 to 5, as on the skill bar
    uint8_t element = 0;        ///< an Elementalist's: 1 fire, 2 water, 3 air, 4 earth
    uint32_t skill = 0;
};

/// The skills a creature has in its own data.
struct BookCreature {
    uint32_t id = 0;
    std::vector<uint32_t> skills;
};

/// The effects a weapon skin has instead of the skill's (a legendary's trail and its arrows).
struct BookSkin {
    uint32_t id = 0;
    std::vector<SkillPart> parts;
};

struct SkillBook {
    std::vector<BookSkill> skills;        ///< by id
    std::vector<BookSlot> slots;          ///< by weapon, profession, slot
    std::vector<BookCreature> creatures;  ///< by id
    std::vector<BookSkin> skins;          ///< by id

    const BookSkill* find(uint32_t id) const;
    const BookSkin* skin(uint32_t id) const;
    /// The slot rows of a skill. Chains count: the second hit sits where the first does.
    std::vector<const BookSlot*> slots_of(uint32_t skill) const;
    /// The chain a skill belongs to, from its first hit on; just the skill when there is none.
    /// A chain that comes back to its start ends there.
    std::vector<uint32_t> chain_of(uint32_t skill) const;
    size_t bytes() const;
};

SkillBook read_skill_book(const cntc::PackSet& packs);

/// Every content pack of the archive. @p read gives a pack's bytes by its file id (empty: there
/// is none), @p stop ends the reading early with an empty set. Big: over 300 MB of content.
/// Both are called from several threads at once.
cntc::PackSet read_content_packs(const std::function<std::vector<uint8_t>(uint32_t)>& read,
                                 const std::function<bool()>& stop = {});

/// The parts a skill plays with @p skin in hand: the skin's own take the place of the skill's
/// at the same moment.
std::vector<SkillPart> parts_with_skin(const BookSkill& skill, const BookSkin* skin);

}  // namespace castlemist::skillfx
