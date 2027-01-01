#pragma once
/// @file
/// @brief A skill from its start to its end, on real seconds: the animation, when it fires and
///        hits, every effect and sound with its place, and what flies to the target.
///
/// Made of two things in the game's files: the skill (skill_book.h) and the sequence its
/// animation has (extract/skill_play.h). What the files do not hold is not made up in
/// silence: it is in `notes`. Headless, no window.
/// @ingroup skillfx

#include "castlemist/extract/anim_docs.h"
#include "castlemist/extract/skill_play.h"
#include "castlemist/skillfx/skill_book.h"

#include <functional>
#include <string>
#include <vector>

namespace castlemist::skillfx {

/// What the game's server keeps going, such as a field on the ground, is on show this long: how long is the server's.
inline constexpr double kServerHolds = 3.0;
inline constexpr float kBodyRadius = 24.f;    ///< of the caster and of the dummy, inches
inline constexpr float kBodyHeight = 72.f;
/// A shot ends this far before the middle of its target: what fight logs show for a body like ours.
inline constexpr float kShotStops = 45.f;

/// How fast a skill's shot flies, inches a second. Some skills name it; for the others only the
/// server knows, and this is the middle of those that do, by where the shot leaves.
double shot_speed(const BookSkill& skill);

struct SkillItem;

struct TimelineOptions {
    double speed = 1;            ///< the attack speed (Quickness 1.5)
    int repeats = 1;             ///< of the repeating part
    float distance = 0;          ///< from the caster to the dummy; 0 = what suits the skill
    bool foe = false;            ///< as an enemy sees it: some effects have other looks for foes
    bool critical = false;       ///< every hit is a critical one
    /// Seconds an effect runs by itself (its model, its sound), below 0 = not known. 0: its model has no such clip.
    std::function<double(const SkillPart&)> length;
    /// Its clip goes round until somebody stops it.
    std::function<bool(const SkillPart&)> loops;
    /// Seconds the last of it needs to go after SkillItem::end.
    std::function<double(const SkillPart&, const SkillItem&)> after;
};

/// What an effect goes along with.
enum class On : uint8_t { Caster, Target, Projectile, Ground };

/// One effect or sound on the time line.
struct SkillItem {
    int part = 0;               ///< in SkillTimeline::parts
    double begin = 0;           ///< seconds from the start of the skill
    double end = 0;             ///< when it is gone
    On on = On::Caster;
    bool stopped = false;       ///< it is told to stop at `end` (a held effect), not run out
    bool fades = false;         ///< stopped, it fades away at once and does not play its end first
    int flight = -1;            ///< On::Projectile: in SkillTimeline::flights
    double rate = 1;            ///< the attack speed it runs at
    std::array<float, 3> from{};   ///< an emote's: moved by this from its point, inches, in the owner's own directions
};

struct SkillFlight {
    double begin = 0, end = 0;  ///< it leaves, it arrives
    uint8_t path = 1;           ///< BookSkill::shot_path; 1, an arc, when the skill names none
};
/// A shot between the point it leaves and the point it is aimed at (level distance on x and y, up
/// = +z here), and the way it points. It stops kShotStops short of the aim.
struct FlightSpot {
    std::array<float, 3> at{}, way{};
};
FlightSpot flight_spot(const SkillFlight& flight, const std::array<float, 3>& from, const std::array<float, 3>& aim, double seconds);

enum class MarkKind : uint8_t { Fire, Hit, Impact, Effect, Sound, CastEnd };
struct SkillMark {
    MarkKind kind = MarkKind::Fire;
    double at = 0;
};

/// What the preview cannot know or show.
enum class SkillNote : uint8_t {
    NoAnimation,        ///< the skill has none: it happens at once
    NoSequence,         ///< it names one the animation file does not have
    ServerMoment,       ///< effects whose moment only the server knows
    ProjectileSpeed,    ///< how fast it flies is ours
    BodyEffects,        ///< another material on the body, a screen color: not shown
    PlainHit,           ///< the skill has no look for its hit: the game's common one stands in
    NothingToSee,       ///< no animation and no effect in the files
    Distance,           ///< the skill moves the caster: how far is the server's
    Spot,               ///< it works on a spot of the ground, with no look for that in its files
    UnknownMoment,      ///< effects at a moment nobody has found out: not shown
    ShotPath,           ///< how the shot flies is ours
    AimModel,           ///< the game shows the area with a model while you aim
    Last = AimModel,
};
/// A short plain line for the window.
const char* skill_note_text(SkillNote note);

/// The circle the game draws on the ground while you aim.
struct SkillAim {
    bool any = false;
    float radius = 0;                   ///< inches
    float nearest = 0, farthest = 0;    ///< how far from the caster its middle may be; 0 = the files do not say
    uint32_t picture = 0;               ///< file id, 0 = the game's usual one
};

struct SkillTimeline {
    uint32_t skill = 0;
    castlemist::extract::SkillPlan plan;
    std::vector<SkillPart> parts;
    std::vector<SkillItem> items;       ///< by begin
    std::vector<SkillFlight> flights;
    std::vector<SkillMark> marks;       ///< by time
    std::vector<SkillNote> notes;
    double total = 0;                   ///< until the last effect is gone
    double cast_end = 0;                ///< the next skill of a chain can start
    float distance = 0;                 ///< caster to dummy, inches
    bool ground_aimed = false;
    float radius = 0;                   ///< of the area, inches; 0 = none
    SkillAim aim;
    bool two_sides = false;             ///< foes see other effects than friends do
    bool critical = false;              ///< the hits are critical ones
    bool two_hits = false;              ///< a critical hit has another look or sound than a normal one
    /// How far the caster has gone towards the dummy, inches: at each time, in order.
    std::vector<std::pair<double, float>> path;

    float travelled(double seconds) const;
};

/// The variant of the sequence a skill plays, null when the file has none.
const castlemist::model::AnimSequenceData* find_sequence(const std::vector<castlemist::model::AnimSequence>& sequences,
                                                         uint64_t sequence, uint64_t variant);

/// @param data the skill's animation, null = none
/// @param clip the clip the body plays for it (length 0 = the body has none)
/// @param skin the weapon skin in hand when it has effects of its own, else null
SkillTimeline make_timeline(const BookSkill& skill, const castlemist::model::AnimSequenceData* data,
                            const castlemist::extract::SkillClip& clip, const BookSkin* skin, const TimelineOptions& options);

/// Where an item is: along the line from the caster's start (0) to the dummy (distance).
struct ItemSpot {
    float along = 0;        ///< inches
    float up = 0;           ///< inches over the ground, for a place without a bone
    bool half_up = false;   ///< at half the height of a body
    bool by_target = false; ///< of the target's body
    float turn = 0;         ///< radians from the caster's facing; pi = back to the caster
    bool on_bone = false;   ///< it sits on its point of that body, `along` is the body's place
    bool turns = false;     ///< with that point; else `turn` is the way it looks
    bool on_ground = false; ///< flat on the ground
};
/// The place that counts: a weapon's moments sit on the weapon whatever the entry says.
uint32_t part_place(const SkillPart& part);
/// Its glow is one of a whole body: on a weapon or a shot by themselves it is not drawn.
bool glows(const SkillPart& part);
/// It is larger on a bigger body.
bool part_grows(const SkillPart& part);
/// How large it is drawn: on a body, when it grows with one, times that body's size too.
EffectSize part_size(const SkillPart& part);
ItemSpot item_spot(const SkillTimeline& line, const SkillItem& item, double seconds);

/// What a creature does between two skills of a fight.
struct SkillStep {
    enum Kind : uint8_t { Stand, Turn, Walk, Run };
    Kind kind = Stand;
    double begin = 0, end = 0;      ///< seconds from the start of the show
    float from = 0, to = 0;         ///< how far it has gone towards the dummy, inches
    float turn_from = 0, turn_to = 0;   ///< radians from the way to the dummy
    float part(double seconds) const { return end > begin ? float((seconds < begin ? 0 : seconds > end ? end - begin : seconds - begin) / (end - begin)) : 1.f; }
};

/// Skills one after the other, as the hits of a chain: each starts when the cast before it ends, from where that
/// left the caster. The effects of one may still run while the next goes on.
/// A fight (creature_fight.h) has steps between them too.
struct SkillShow {
    struct Cast {
        double begin = 0;      ///< seconds from the start of the show
        double end = 0;        ///< when the next one starts; the last one's: when its animation is over
        float from = 0;        ///< how far the caster has gone before it, inches
        int stage = 0;         ///< of a fight: which of its stages
        SkillTimeline line;    ///< on its own seconds
    };
    std::vector<Cast> casts;
    std::vector<SkillStep> steps;    ///< of a fight, by time; they fill the time the casts leave
    std::vector<SkillMark> marks;    ///< of all, by time
    std::vector<SkillNote> notes;    ///< of all, each once
    double total = 0;
    float distance = 0;              ///< from where the caster starts to the dummy

    /// The cast going on at @p seconds, the last one after its end; -1 = there is none, or a fight has not come to its first.
    int cast_at(double seconds) const;
    /// The step going on; null during a cast, and always when it is no fight.
    const SkillStep* step_at(double seconds) const;
    float travelled(double seconds) const;
    /// How far the caster is turned from the way to the dummy, radians.
    float turned(double seconds) const;
};
/// @p make gives the timeline of skill @p n (from 0) for a dummy that far away, 0 = what suits the skill.
/// @p longest: seconds after which a skill gives way to the next, for skills that are no chain; 0 = it plays out.
SkillShow make_show(size_t count, const std::function<SkillTimeline(size_t n, float distance)>& make, double longest = 0);
inline constexpr double kShortestTurn = 0.8;   ///< then a skill without an animation is seen too

/// Whether a part plays at its moment and its place as the game's rules say, for the counts. Elsewhere: it does not
/// belong to this cast (the look of the other kind of hit, a boon's look).
enum class PartShown : uint8_t { Right, Partly, Not, Elsewhere };
struct PartVerdict {
    PartShown how = PartShown::Right;
    SkillNote why = SkillNote::NothingToSee;   ///< of Partly and Not
};
PartVerdict judge_part(const SkillTimeline& line, const SkillPart& part);

/// How much of a skill the preview can show, for the counts.
enum class Shown : uint8_t { Nothing, Partly, Fully };
Shown how_much_shown(const SkillTimeline& line);

}  // namespace castlemist::skillfx
