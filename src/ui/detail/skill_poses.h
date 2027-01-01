/// @file
/// @brief What the Skill preview's stage shows at a moment: the caster's pose and place, where each effect sits, and
///        the shots between caster and dummy. No threads and no Direct3D, so the tests can ask it.
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/render/cine_view.h"
#include "castlemist/render/stage_fx.h"
#include "castlemist/skillfx/emote_show.h"
#include "castlemist/skillfx/skill_timeline.h"

namespace castlemist::ui::shell {

/// Column-major: p' = M p.
using StageMat = std::array<float, 16>;
StageMat stage_mul(const StageMat& a, const StageMat& b);
StageMat stage_move(float x, float y, float z);
/// Of a matrix that moves, turns and scales.
StageMat stage_inverse(const StageMat& m);

/// The names a body's stand between two skills may have, the best first.
std::vector<uint64_t> stage_idle_names(char stance);

/// The names a creature's clips for getting about may have: running, walking, turning to the right, the best first.
enum class StageGait { Run, Walk, Turn };
std::vector<uint64_t> stage_gait_names(StageGait gait);

/// Whether the stage has a model to draw for the part.
bool stage_draws(const castlemist::skillfx::SkillPart& part);

/// Puts what is seen on the body while @p boon is on into @p show, from before its start to its end. @p foe: as an
/// enemy sees it.
void stage_wear(castlemist::skillfx::SkillShow& show, const castlemist::skillfx::BookSkill& boon, bool foe);

struct StageBody {
    std::shared_ptr<ModelPreview> model;
    int gpu = -1;
    float height = 72;   ///< as it is drawn
    float scale = 1;
    float effects = 1;   ///< how much larger the effects on it are (`masterscale` of its rig: norn 1.5, asura 0.75)
};

/// The points of a weapon as the hand holds it.
struct WeaponPoints {
    int hand = -1;                       ///< the body's joint; -1: there is no weapon
    StageMat origin{};                   ///< the weapon's own place in that joint's space
    std::map<uint64_t, StageMat> at;     ///< by token: the point in that joint's space
};
/// @p off: it is the off hand's.
WeaponPoints points_in_hand(const ModelPreview& weapon, bool off, const ModelPreview& body);

/// The clips of an effect's model while it runs, each round by itself, for the sounds its script @p script has for them.
/// @param names, lengths  of its clip, or of a start, a part that goes round and an end
/// @param over            when it is over, in seconds of the clip (render::stage_clip_end)
std::vector<castlemist::skillfx::EffectClip> clips_of_run(const std::vector<uint64_t>& names, const std::vector<double>& lengths, double begin, double speed,
                                                          bool loop, double over, uint32_t script);

/// The character, the dummy and the effects of what plays.
class StagePlay {
public:
    StageBody caster, dummy;
    bool alone = false;                             ///< there is no dummy: it only hides or appears
    std::vector<int> idle;                          ///< the clips of its stand, into caster.model
    std::array<std::vector<int>, 3> gaits;          ///< by StageGait: how a creature gets about in a fight
    std::vector<std::vector<int>> clips;            ///< by cast, one after the other
    std::vector<float> blend;                       ///< by cast: seconds its clip takes to come in
    std::vector<const castlemist::skillfx::BookSkill*> skills;   ///< by cast
    std::array<WeaponPoints, 2> points;             ///< main hand, off hand

    void add_effect(uint32_t file, std::shared_ptr<ModelPreview> model);
    /// The skill's clip on the body, for the timeline.
    castlemist::extract::SkillClip clip_of(size_t cast) const;
    /// Seconds the effect of a part runs by itself, 0 = its model has no such clip, below 0 = not known.
    double length_of(const castlemist::skillfx::SkillPart& part) const;
    /// Its clip has a start and a middle that goes round.
    bool loops(const castlemist::skillfx::SkillPart& part) const;
    /// Seconds from the end of an item until the last of it is gone: the rest of its clip, its fade, its particles.
    double after_of(const castlemist::skillfx::SkillPart& part, const castlemist::skillfx::SkillItem& item) const;
    /// The clips of its model, each round by itself, when it has a sound script (clips_of_run()).
    std::vector<castlemist::skillfx::EffectClip> clips_heard(const castlemist::skillfx::SkillPart& part, const castlemist::skillfx::SkillItem& item) const;
    /// Those of every effect of @p show, on its seconds.
    std::vector<castlemist::skillfx::EffectClip> clips_heard(const castlemist::skillfx::SkillShow& show) const;
    /// The colours of an effect's balls: @p of answers the mean colour of a texture file.
    void colour_balls(uint32_t file, const std::function<std::array<float, 3>(uint32_t texture)>& of);
    /// Where the picture is seen from: some effects are larger from far away.
    void look_from(const std::array<float, 3>& eye) { eye_ = eye; }
    /// The circle of the skill that plays, and the ring its middle may be in.
    std::vector<castlemist::render::StageRing> rings(double seconds) const;
    /// Round the place a creature starts from: how far it sees (red) and how far it goes from home (blue). 0 = none.
    static std::vector<castlemist::render::StageRing> home_rings(float sees, float home);
    std::vector<uint32_t> no_ring;   ///< pictures of the ground that did not read
    std::map<uint32_t, uint64_t> mixes;   ///< how a ground picture's material mixes (its render state), by its file
    bool foe = false;                ///< the one who looks is the enemy: a shake has to reach them
    /// How far the shakes that go on put the eye to the side and up, inches, for a camera @p away from what it looks at.
    std::array<float, 2> shake(double seconds, float away) const;
    void set_show(std::shared_ptr<const castlemist::skillfx::SkillShow> show);
    /// What each effect's model is made of, a line each.
    std::string inside() const;
    /// How much higher the caster's topmost joint is as it stands than as it was modelled, inches: some float.
    /// Alone or in a fight: over all it does.
    float lifted() const;
    void for_bodies(const std::function<void(StageBody&)>& each);

    /// Everything but the camera.
    castlemist::render::CineFrame frame(double seconds, bool effects) const;

    /// @name For the tests
    /// @{
    struct Pose {
        int clip = -1, before = -1;    ///< into the caster's clips
        double at = 0, before_at = 0;
        float weight = 1;
    };
    Pose pose(double seconds) const;
    /// The place of an item of cast @p cast on the stage, @p age seconds after its start.
    StageMat item_at(size_t cast, const castlemist::skillfx::SkillItem& item, double age) const;
    /// @}

private:
    /// A mesh that is a ball: with SkillPart::border it is seen only where it cuts the ground, as a ring.
    struct Ball {
        size_t mesh = 0;
        float radius = 0;
        std::array<float, 3> colour{1, 1, 1};
    };
    struct Effect {
        StageBody body;
        std::vector<Ball> balls;
        castlemist::extract::PartVisibility parts;
        double tail = 0;
        std::map<uint64_t, int> joints;
        std::map<uint64_t, std::vector<int>> clips;   ///< by the clip's name, filled as asked
        std::map<uint64_t, std::shared_ptr<const castlemist::render::StageEffect>> runs;
        std::vector<int> find(uint64_t clip) const;
    };
    /// How an item's clips run: when it is told to stop and when they are over, seconds after its start.
    struct Course {
        std::vector<double> lengths;
        double speed = 1, stop = -1, over = 0;
        double after = 0;   ///< seconds from `over` until the last of it is gone
        bool loop = false;
    };
    Course course_of(const Effect& effect, const castlemist::skillfx::SkillPart& part, const castlemist::skillfx::SkillItem& item) const;
    const Effect* effect_of(const castlemist::skillfx::SkillPart& part) const;
    /// Where the caster stands and how it is turned.
    StageMat caster_at(double seconds) const;
    std::shared_ptr<const std::vector<float>> palette(double seconds) const;
    /// A joint of the posed caster (or the dummy at rest), in its own space.
    StageMat joint(const StageBody& body, int index, const std::vector<float>* palette) const;
    /// The point named @p bone of the caster at @p seconds, in its own space: on the weapon of a hand (0, 1) when it holds
    /// one, else (and for -1) on the body. One it does not have is the `root`. False: there is nothing to sit on.
    bool point(uint64_t bone, double seconds, int weapon, StageMat& out) const;
    bool dummy_point(uint64_t bone, StageMat& out) const;
    /// The far end of an item: the points its beam hangs on, or the one its model reaches for.
    void reach_far(castlemist::render::StageFxDraw& draw, size_t cast, const castlemist::skillfx::SkillItem& item) const;
    bool far_has(bool on_dummy, uint64_t bone) const;
    /// The glow the bodies have now: caster, dummy.
    std::array<castlemist::render::ActorGlow, 2> glows(double seconds) const;
    std::array<float, 3> launch(size_t cast, const castlemist::skillfx::SkillFlight& flight) const;

    std::shared_ptr<const castlemist::skillfx::SkillShow> show_;
    std::map<uint32_t, Effect> effects_;
    std::map<uint64_t, int> caster_joints_, dummy_joints_;
    std::array<float, 3> eye_{0, 0, 1e9f};   ///< nowhere yet
    mutable std::map<long long, std::shared_ptr<const std::vector<float>>> palettes_;   ///< by the moment, the last ones
};

} // namespace castlemist::ui::shell
