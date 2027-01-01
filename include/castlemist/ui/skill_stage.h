/// @file
/// @brief The Skill preview's 3D view without its window: a character (or a creature), a dummy, and a skill or a
///        chain of them played between the two, with the effects and the shots.
///
/// As the cinematic player (cinematic_player.h): the public calls run on the UI thread and never wait. Each open()
/// starts two threads, one that owns the CineView and draws and one that loads; what they find comes back through
/// Env::post. close() tells them to stop.
///
/// The stage: the caster starts at the origin and looks along -Y, the dummy stands SkillShow::distance away and
/// looks back. Lengths are the game's inches, up = -Z.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/character/manifest.h"
#include "castlemist/render/world_view.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/skillfx/creature_fight.h"
#include "castlemist/skillfx/emote_show.h"
#include "castlemist/skillfx/skill_timeline.h"

struct Gw2Dat;
struct ModelPreview;

namespace castlemist::ui::shell {

/// Who does the skill.
struct StageCaster {
    castlemist::character::CharacterManifest manifest;   ///< without weapons
    castlemist::ripper::AssemblyOptions look;
    /// A creature instead: its body with the clips it has, and the file its bones are from (0 = not known). On the
    /// loading thread.
    std::function<std::shared_ptr<ModelPreview>(Gw2Dat&, uint32_t& rig)> creature;
    float size = 1;                                      ///< it is drawn so many times as large as its model
};

/// What to play.
struct StageOrder {
    std::shared_ptr<const castlemist::skillfx::SkillBook> book;
    std::vector<uint32_t> skills;                         ///< one after the other; of a fight: all it can choose from
    std::vector<castlemist::skillfx::BookSkill> own;      ///< skills that are not in the book, such as the way it hides
    std::optional<castlemist::skillfx::FightOrder> fight; ///< a creature fights with the skills
    bool stands = false;                                  ///< nobody does anything: the one of `own` is empty
    std::vector<uint32_t> worn;                           ///< boons it has all the time: their effects are on its body
    /// An emote or a finisher in place of skills: one body, no dummy. Neither `book` nor `skills` is asked then.
    std::shared_ptr<const castlemist::skillfx::ActOrder> act;
    StageCaster caster;
    std::optional<castlemist::character::ManifestPiece> main, off;   ///< the weapons in the hands (their files, model first)
    bool main_left = false;                               ///< the main weapon is a bow: it is in the left hand
    uint32_t skin = 0;                                    ///< the weapon's, for effects of its own
    std::vector<uint32_t> skins;                          ///< one for each of `skills` instead of `skin`; empty = all the same
    bool cut_waits = false;                               ///< each skill gives way to the next after a few seconds
    char stance = 'u';                                    ///< the letter of the weapon's animations
    double speed = 1;                                     ///< the attack speed
    bool foe = false;                                     ///< the effects as an enemy sees them
    bool critical = false;                                ///< every hit is a critical one
    bool plain_only = false;                              ///< the game's shaders are not read
};

struct StageShot {
    castlemist::render::WorldCamera camera;
    double time = 0;        ///< seconds of the show
    double clock = 0;       ///< of the picture: moves what scrolls and the idle breath
    int width = 0, height = 0;
    bool effects = true;
    bool rings = true;      ///< the circles you aim with
    float sees = 0, home = 0;   ///< rings round a creature's place: how far it sees, how far it goes; 0 = none
    float shake = 0;        ///< the camera shakes with the skill: how far it is from what it looks at; 0 = it stands still
};
struct StagePicture {
    double time = 0;
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;   ///< empty: it could not be drawn
};

struct SkillStageState {
    bool open = false, loading = false, ready = false;
    std::string phase;           ///< what is being loaded
    std::string error;           ///< nothing can be shown
    std::string left_out;        ///< models that did not load, a clip the body does not have
    castlemist::render::WorldShading look = castlemist::render::WorldShading::InGame;
    bool look_ready = false;     ///< Shader and In-game are drawn; until then Materials
    unsigned content = 0;        ///< changes when the picture would look different
    float height = 72;           ///< of the caster, inches
    float dummy_height = 72;
    float reach = 0;             ///< how far the caster's body goes from its middle
    std::string inside;          ///< for the picture tour: what each effect's model is made of
};

/// What a camera round the scene turns about, and how far from it all of it is in view.
struct StageView {
    std::array<float, 3> aim{};
    float away = 300;
};
/// @p yaw 0 looks from the side, the caster on the left; more goes round behind them. @p pitch is up from the level.
/// @p caster_reach: how far its body goes from its middle, 0 = as a person's.
StageView stage_view(float yaw, float pitch, float distance, float caster_height, float dummy_height, float aspect, float caster_reach = 0);
castlemist::render::WorldCamera stage_camera(float yaw, float pitch, const StageView& view, float zoom = 1);
/// @p camera with its eye moved to the side and up by @p by; it still looks at the same point, @p away from it.
castlemist::render::WorldCamera stage_shaken(castlemist::render::WorldCamera camera, const std::array<float, 2>& by, float away);
/// @p view with rings of @p radius round the caster's place in it whole.
StageView stage_view_of_rings(const StageView& view, float radius);
/// The side to begin with: a far target is seen over the caster's shoulder.
float stage_first_yaw(float distance);

/// The names a clip may have for a skill's sequence @p name in stance @p stance: the name itself, then the game's
/// stand-ins, each with its variants (start, middle, end).
std::vector<uint64_t> stage_clip_names(uint64_t name, char stance, const std::vector<castlemist::model::AnimFallback>& fallbacks);
/// The clips of @p have that play for it, one after the other; none when there is no such clip.
std::vector<int> stage_find_clips(const std::vector<uint64_t>& names, const std::vector<uint64_t>& have);

/// The body of StageOrder::act with the clips it plays and no others, as an export needs it: with its pictures. For a
/// thread of its own; the content map stays while it runs. Null, and @p why, when it does not build.
std::shared_ptr<ModelPreview> stage_act_body(const std::string& dat_path, StageOrder order, const std::atomic<bool>* cancel, std::string& why);

class SkillStage {
public:
    struct Env {
        std::string dat_path;
        std::function<void(std::function<void()>)> post;   ///< runs it on the UI thread later
        std::function<std::shared_ptr<void>()> hold_map;   ///< keeps the content map while the body is built; may be empty
        std::function<void()> changed;                     ///< state() is another
        std::function<void(StagePicture)> picture;         ///< the answer to want()
    };
    explicit SkillStage(Env env);
    ~SkillStage();
    SkillStage(const SkillStage&) = delete;
    SkillStage& operator=(const SkillStage&) = delete;

    void open(StageOrder order);
    void close();
    /// Draws that moment; the newest wish counts.
    void want(const StageShot& shot);
    void set_look(castlemist::render::WorldShading look);
    const SkillStageState& state() const { return state_; }
    /// What plays; null until state().ready.
    std::shared_ptr<const castlemist::skillfx::SkillShow> show() const { return show_; }
    /// What the models of its effects do and when, for the sounds of their scripts. Empty for a StageOrder::act: act() has them.
    const std::vector<castlemist::skillfx::EffectClip>& effect_clips() const { return effect_clips_; }
    /// Of StageOrder::act: show() with its clips and rounds.
    std::shared_ptr<const castlemist::skillfx::ActShow> act() const { return act_; }
    /// The part that goes round does so @p rounds times from now on. act() is another when state().content is.
    void set_rounds(int rounds);

    static bool idle();   ///< no thread of any stage runs

private:
    friend std::shared_ptr<ModelPreview> stage_act_body(const std::string& dat_path, StageOrder order, const std::atomic<bool>* cancel, std::string& why);
    struct Scene;
    bool start(std::shared_ptr<Scene> scene, void (Scene::*run)());

    Env env_;
    SkillStageState state_;
    std::shared_ptr<Scene> scene_;
    std::shared_ptr<const castlemist::skillfx::SkillShow> show_;
    std::shared_ptr<const castlemist::skillfx::ActShow> act_;
    std::vector<castlemist::skillfx::EffectClip> effect_clips_;
    std::shared_ptr<bool> alive_;
    StageOrder order_;
    int lost_ = 0;
};

} // namespace castlemist::ui::shell
