/// @file
/// @brief The armor on a character that lives: what moves by itself (a tail, a halo, the legendary gloves), the
///        glow and sparks it shows, and both of them in a fight.
/// @ingroup extract
///
/// A piece whose composite entry names an animation role (`animRoleOverride`) brings bones of its own, and the race
/// names a file with clips for that role. The game starts there every clip the body starts, by name; in a fight the
/// clip `combat`, or its three parts. An armor skin can also name effect models that hang on the body's bones
/// (format/content_map.h, ArmorEffect). docs/research/gw2-engine-riding-and-gear.md, section 10, and
/// gw2-engine-body-and-gear.md, section 5.
///
/// ripper/worn_live.h reads it all; both 3D views play it with the rules here.

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/native/granny_pose.hpp"

struct ModelPreview;

namespace castlemist::extract {

/// A clip in three parts has one name with these bits on top: its start, the part that repeats, its end.
inline constexpr uint64_t kClipStart = 0x4000000000000000ull, kClipLoop = 0x8000000000000000ull, kClipEnd = 0xC000000000000000ull;

/// The clips called @p name among @p tokens, in the order they play: the one, or a start, a loop and an end (or the
/// loop alone). Empty when there is none.
std::vector<int> clip_parts(const std::vector<uint64_t>& tokens, uint64_t name);

/// A piece's own bones and what moves them.
struct WornMotion {
    std::string piece;                              ///< the slot it is worn in
    uint64_t role = 0;                              ///< the role's name
    uint32_t file = 0;                              ///< the race's file for it
    std::vector<std::string> bones;                 ///< the piece's own: the body has none of that name; parents first
    std::vector<castlemist::granny::Anim> clips;    ///< tracks of those bones alone
    std::vector<uint64_t> tokens;                   ///< by clip: its name
    bool fights() const;                            ///< it has clips for a fight
};

/// An effect model on one of the body's bones.
struct WornEffect {
    /// Why it shows. Worn: all the while, by `when`. Emote: with a clip of the body. The others at a step (trail.h).
    enum class By : uint8_t { Worn, Emote, Step, Dust, Splash };
    By by = By::Worn;
    bool off_hand = false;                          ///< the weapon in the off hand shows it
    bool stays = false;                             ///< it does not go along once it is there
    bool fades = false;                             ///< Emote: gone soon after its end, however long its own clip is
    uint8_t ground = 0;                             ///< Dust: on which one, a StepGround
    uint64_t emote = 0;                             ///< Emote: the clip's name
    double length = 0, pause = 0;                   ///< seconds: how long (0: as its clip); not again before that
    std::array<float, 3> offset{};                  ///< from its bone, in the body's directions
    std::string piece;
    uint32_t file = 0;
    uint64_t at = 0, clip = 0;                      ///< names, as the skin has them
    std::string bone;                               ///< the body's bone; empty: its root
    uint8_t when = 0;                               ///< content_map::ArmorEffect::when
    float scale = 1, speed = 1;
    std::shared_ptr<const ModelPreview> model;      ///< shared by all that hang the same file in the same dyes
    uint64_t dyed = 0;                              ///< which dyes the model has, 0: it takes none
    std::vector<int> clips;                         ///< clip_parts() of the model's; empty: it stands as modelled
    std::vector<double> lengths;                    ///< by those: seconds
    double tail = 0;                                ///< effect_tail()
    bool once() const;
};

/// A sound that an effect of an emote starts. No view reads it: it is for who plays the sounds (ui/skill_sounds.h).
struct WornSound {
    uint32_t script = 0;                            ///< file id; 0: the script of the body
    std::vector<std::pair<uint64_t, float>> cues;   ///< what it fires there, and after how many seconds; none: the whole script
    bool held = false;                              ///< its effect goes on as long as the emote; else it starts with every round
    double length = 0, pause = 0, delay = 0;        ///< seconds: how long (0: as its clip); not again before that; after the start
    double speed = 1;                               ///< of its model's clips
    std::vector<uint64_t> clips;                    ///< of its model, as WornEffect::clips: their names
    std::vector<double> lengths;                    ///< by those: seconds
};

/// How bright a piece's own glow is: the game shaders' "glow".
struct WornGlow {
    std::string piece;
    std::array<float, 4> calm{}, fight{};
    std::vector<uint32_t> materials;                ///< of the model it is in: ModelPreview::gameMaterials, by place
};

/// The race's footprint.
struct WornPrints {
    std::shared_ptr<const ModelPreview> picture;    ///< its first material draws it, toes up, of a right foot
    float half = 6;                                 ///< from its middle to its edge
    bool paws = false;                              ///< the foot goes from `ball` to `leftfoot`, not from `ankle` to `ball`
};

struct WornLive;

/// What a character shows only now and then. It is read when it is first asked for, and kept.
struct WornMore {
    /// What the clip of that name shows and starts, an emote's; null for nearly all.
    std::function<std::shared_ptr<const WornLive>(uint64_t clip)> emote;
    /// What its steps leave: dust, splashes, prints.
    std::function<std::shared_ptr<const WornLive>()> steps;
};

struct WornLive {
    std::vector<WornMotion> motions;
    std::vector<WornEffect> effects;
    std::vector<WornGlow> glows;
    std::vector<WornSound> sounds;                  ///< an emote's
    std::shared_ptr<const WornPrints> prints;
    std::shared_ptr<const WornMore> more;
    bool empty() const { return motions.empty() && effects.empty() && glows.empty() && !prints && !more; }
    /// Something of it is another in a fight: the switch has something to do.
    bool fights() const;
};

/// The same effect of the same piece, in whatever dyes.
bool same_effect(const WornEffect& a, const WornEffect& b);

/// @p clip is the clip @p name, or one of its three parts.
bool plays_clip(uint64_t clip, uint64_t name);

/// @brief What shows besides what is worn, one per view: it asks WornMore for it when a clip needs it.
class WornBeside {
public:
    /// True: what with() gives is another.
    /// @param clip   the name of the body's clip, 0: none, or several at once
    /// @param marks  a clip that plays has marks of steps
    bool follow(const std::shared_ptr<const WornMore>& more, uint64_t clip, bool marks);
    /// @p worn and the rest together.
    std::shared_ptr<const WornLive> with(const std::shared_ptr<const WornLive>& worn) const;

private:
    std::shared_ptr<const WornMore> more_;
    std::shared_ptr<const WornLive> emote_, steps_;   ///< the last emote's stays: its effects end by themselves
    uint64_t clip_ = 0;
};

/// Seconds an effect's particles may need to die out after its clip.
double effect_tail(const ModelPreview& model);

/// @brief What plays, one per view. It keeps what goes on when the character is built anew.
class WornPlay {
public:
    struct At {
        int clip = -1;      ///< into WornMotion::clips; -1: none, the bones stand as they were bound
        float time = 0;
    };
    struct Run {
        uint64_t id = 0;    ///< another one each time it starts
        bool on = false;    ///< shown, or still dying out
        double age = 0;     ///< seconds since its start
        double stop = -1;   ///< the age at which it was told to stop
    };
    void set(std::shared_ptr<const WornLive> live);
    const std::shared_ptr<const WornLive>& live() const { return live_; }
    /// @p seconds on.
    /// @param body_seconds  the same for what follows the body's clips: 0 while those stand still (a piece
    ///                      opens for a fight and closes after it all the same)
    /// @param body_clip     the name of the body's clip, 0: none
    void step(double seconds, double body_seconds, uint64_t body_clip, bool in_combat);
    const At& motion(size_t i) const { return motions_[i].at; }
    const Run& effect(size_t i) const { return effects_[i].run; }
    /// The view needs new frames for it.
    bool moving() const;

private:
    enum class Phase : uint8_t { Calm, Fight, Leaving };
    struct Motion {
        Phase phase = Phase::Calm;
        double time = 0;        ///< in the phase
        double body_time = 0;   ///< since the body's clip changed
        At at;
    };
    struct Effect {
        Run run;
        bool wanted = false;
    };
    std::shared_ptr<const WornLive> live_;
    std::vector<Motion> motions_;
    std::vector<Effect> effects_;
    uint64_t body_clip_ = 0, last_id_ = 0;
};

/// @brief Puts the pieces' own bones where their clips have them, on a rig that has them among the body's.
class WornPoser {
public:
    WornPoser() = default;
    WornPoser(const WornLive& live, const std::vector<castlemist::granny::PoseBone>& rig);
    /// @p pose: the body as it stands now, by bone of @p rig; the own bones are placed on their parents in it.
    void apply(const WornPlay& play, const std::vector<castlemist::granny::PoseBone>& rig,
               std::vector<castlemist::granny::PoseXform>& pose) const;
    /// The rig's bone an effect hangs on, -1: none, the model's origin.
    int bone_of(size_t effect) const { return effect < effect_bones_.size() ? effect_bones_[effect] : -1; }
    bool any() const;

private:
    struct Rigged {
        std::vector<int> bones;                 ///< in the rig
        std::vector<std::vector<int>> tracks;   ///< by clip and own bone, -1: none
    };
    std::vector<Rigged> motions_;
    std::vector<int> effect_bones_;
};

/// The bone of @p names a skin's effect hangs on when it asks for @p at. -1: none, as for the "root" of a rig that
/// calls its root something else.
int effect_bone(const std::vector<std::string>& names, uint64_t at);

}  // namespace castlemist::extract
