/// @file
/// @brief The sounds a model's clips make, played with the clip in the 3D view.
/// @ingroup ui
///
/// A model names a sound script (ModelPreview::soundScript); a playable race's comes from its race and
/// sex (castlemist/extract/character_sound.h). A trigger of that script, or of a script it shares, carries
/// a clip's token; its markers fire cues at times into that clip. The sounds are read from the archive on
/// a worker thread, one clip at a time, only once the user turned them on. Each time the playhead passes a
/// marker its handler runs anew, with the values of that moment (ground, armor, speed), and picks and times
/// the sounds. A looping sound plays once a pass.
///
/// A model's sounds with a volume are an idea from upstream (Ridwan Hidayatullah, MIT), f2aa4fe;
/// playing them at the clip's own times is Castlemist's.

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/character_sound.h"
#include "castlemist/extract/sound_code.h"
#include "castlemist/extract/sound_pick.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/media/loop_mixer.h"
#include "castlemist/ui/shell_audio.h"
#include "castlemist/world/piece_sounds.h"

namespace castlemist::extract { struct WornMore; }
namespace castlemist::ui::shell { class RoundClock; class SkillSounds; }
namespace castlemist::ripper {
class MovePad;
class MoveRunner;
struct MoveClip;
struct MoveLayer;
}

namespace castlemist::ui {

/// A script a model's sounds come from: its own first, then the shared ones.
using SoundScripts = std::vector<std::shared_ptr<const castlemist::extract::SoundScriptView>>;

/// One sound of a clip: sound @p sound of script @p script at @p time seconds.
struct ClipCue {
    float time = 0.0f;
    int script = 0, sound = 0;
    float volumeDb = 0.0f, pitch = 0.0f;   ///< what a handler adds: decibels, semitones
    bool operator==(const ClipCue&) const = default;
};
/// The cues of every clip, by its token, each list in time order. A cue two scripts name alike
/// is there once. The sound comes from the script with the trigger, else the first that has it.
///
/// With @p programs (the same scripts in the same order) a cue does what it does in the game: it
/// runs the handler of its name, which picks and times the sounds, here for a character of your own
/// on dirt, with @p settings on top. Only the triggers of the first @p triggers scripts count (0 = of all).
std::vector<std::vector<ClipCue>> clip_cues(const std::vector<uint64_t>& clipTokens, const SoundScripts& scripts,
                                            const castlemist::extract::SoundRunSet* programs = nullptr, size_t triggers = 0,
                                            const std::vector<castlemist::extract::SoundRunSetting>& settings = {});

/// One marker of a clip: at @p time seconds it fires @p cue at script @p script.
struct ClipMark {
    float time = 0.0f;
    int script = 0;
    uint64_t cue = 0;
    int sound = -1;   ///< the script's sound of that name, or -1
    bool step = false;   ///< a step of ours (extract/creature_steps.h): the cue goes by how fast it is
};
/// The markers of every clip the first @p triggers scripts know (0 = all), by the clip's token, in time order. One two
/// scripts name alike is there once.
std::unordered_map<uint64_t, std::vector<ClipMark>> clip_marks(const SoundScripts& scripts, size_t triggers = 0);

/// The cues the playhead passed going from @p from to @p to on a clip @p duration long that loops:
/// after @p from, up to and with @p to. @p from below 0: the clip just began, so a cue at 0
/// counts. A step longer than @p longest, or back without a loop, is a jump: nothing.
std::vector<int> cues_passed(const std::vector<ClipCue>& cues, float from, float to, float duration, float longest);

/// Who makes the sounds. A playable character has a body; what it wears is by model file, 0 = nothing on.
struct SoundWearer {
    const castlemist::extract::CharacterBody* body = nullptr;   ///< null: a model with a script of its own
    uint32_t chest = 0, legs = 0, boots = 0;
    std::string mainHand, offHand;   ///< extract::weapon_sound_word()
    bool operator==(const SoundWearer&) const = default;
};

/// The weapons in its hands, [0] the main hand's: the skins' own sound scripts, and whether they are put away.
struct SoundGear {
    uint32_t script[2] = {};      ///< cmap::own_sound() of the skin, 0 = none
    bool stowed[2] = {};
    bool operator==(const SoundGear&) const = default;
};
/// The sound script of the weapon skin whose model file @p file is, 0 = none.
uint32_t weapon_sound_of_model(uint32_t file);

/// The bare body of a race as the Composite file writes it, "CharrMale"; no body for another name.
SoundWearer sound_wearer(const std::string& composite_race);
/// The word of the weapon @p skin is, and of the first weapon skin whose model file @p file is; "" = no
/// weapon, or no content map is open.
std::string weapon_word_of_skin(uint32_t skin);
std::string weapon_word_of_model(uint32_t file);

/// Follows one model's playhead and plays what it passes. UI thread; reads on its own worker.
class ModelSounds {
public:
    struct Env {
        std::function<std::unique_ptr<shell::AudioSource>()> open;   ///< on the worker, once
        std::shared_ptr<const nlohmann::json> tpl;                   ///< the struct template
        std::function<void(castlemist::snd::Pcm&&)> play;            ///< beside what already plays
        std::function<void()> stop;                                  ///< everything play() started
        struct Heard {
            std::string sound;
            uint32_t file = 0;
            float gain = 0.0f;   ///< before the user's volume
        };
        std::function<void(const Heard&)> heard;                     ///< each sound as it starts, for the tests; may be empty
        /// How large it stands, for a homestead's or a guild hall's decoration: its script asks. What it keeps
        /// sounding like is then lasting()'s, and the clips' cues only play what is heard once.
        std::optional<float> piece;
        /// The script is a weapon skin's: its clips also send the game's cues of a weapon that is drawn or put away
        /// ("ondrawing"), draw_weapon() works, and a sound that still plays is not started again.
        bool gear = false;
        /// The radius of a creature that may get steps of ours, when its script (0 = none) has none: add_foot_downs().
        std::optional<float> steps;
        /// A character draws (true) or puts away its weapon, just before the usual sound: hand 0, 1, or -1 for both.
        std::function<void(bool draw, int hand)> weapon;
    };
    /// @param script the model's sound script; @p clipTokens ModelPreview::animClipTokens.
    ModelSounds(Env env, uint32_t script, std::vector<uint64_t> clipTokens, SoundWearer who = {}, std::string ground = "drt");
    ~ModelSounds();   ///< joins the worker and stops the sounds

    /// The playhead now. Call on every frame, and when playback stops.
    void follow(int clip, float time, float duration, bool playing, float speed);
    /// The same for a clip by its token, 0 = none.
    void follow_token(uint64_t clip, float time, float duration, bool playing, float speed);
    /// For a clip by its token, when several play in a mix: @p clip is the one that counts most, and
    /// going over to another one cuts nothing off. @p dt: seconds since the last call.
    void follow_mix(uint64_t clip, float time, float duration, float dt);
    /// Fires a cue the game sends by itself, "onjump", with values of its own.
    void cue(const std::string& name, const std::vector<castlemist::extract::SoundRunSetting>& with = {});

    /// A weapon skin's sounds, at once: it is drawn and in the hand, or put away. For Env::gear.
    void draw_weapon(bool draw);
    /// When the feet come down, by clip token, in seconds (ModelPreview::clipFootDowns); for Env::steps.
    void add_foot_downs(const std::unordered_map<uint64_t, std::vector<float>>& downs);

    /// What a decoration keeps sounding like while it plays @p clip (0: at rest), for a LoopPlayer. Of the files only
    /// those of @p needs are read (LoopPlayer::needs): ask again until lasting_ready().
    std::vector<castlemist::snd::LoopVoice> lasting(uint64_t clip, const std::vector<uint32_t>& needs = {});
    bool lasting_ready(const std::vector<uint32_t>& needs) const;   ///< the script and those files were read
    size_t lasting_count(uint64_t clip) const;   ///< how many it has, 0 while the script is read

    void set_volume(float volume) { volume_ = volume; }   ///< 0 .. 1
    /// How fast it goes, 0 to 1 (extract::sound_speed), and the same following slowly.
    void set_speed(float speed, float smooth) { speed_ = speed; smooth_ = smooth; }
    void set_ground(const std::string& word);   ///< one of extract::character_grounds()
    void set_wearer(const SoundWearer& who);    ///< it put something else on; the body stays the same

    enum class State { Reading, NoScript, Ready };
    State state() const;
    /// How many sounds one pass of the clip has, 0 while the script is read; how many markers, until clip_ready().
    size_t cues(int clip) const;
    size_t cues_of(uint64_t token) const;
    bool clip_ready(int clip) const; ///< its sound files were read
    bool clip_ready_of(uint64_t token) const;
    uint64_t played() const { return played_; }
    /// Its script was read, and not one marker is a step.
    bool silent_feet() const;
    /// What the clothes say of the sounds; the default until they were read.
    castlemist::extract::CharacterFeet feet() const;

private:
    using Settings = std::vector<castlemist::extract::SoundRunSetting>;
    struct Clip {
        unsigned asked = 0, read = 0;   ///< for which settings (change_); 0 = not yet
    };
    struct Due {
        double at = 0.0;       ///< on clock_
        castlemist::extract::SoundRunPlay play;
    };
    static constexpr uint64_t kAirCues = 1;   ///< asked_: the jump's and the landing's, no clip
    static constexpr uint64_t kGearCues = 2;  ///< asked_: a weapon's that is drawn and put away
    std::vector<ClipMark> weapon_marks(bool draw) const;   ///< m_ is held
    void place_foot_downs();          ///< downs_ into marks_; m_ is held
    Settings step_settings(const Settings& with) const;
    void work();
    bool read_script();
    castlemist::extract::CharacterFeet read_feet(const SoundWearer& who);
    void read_clip(uint64_t token);
    void read_files(const std::vector<uint32_t>& files);
    void want(uint64_t token);        ///< its files, unless they were asked for; m_ is held
    bool lasts(uint64_t clip, const castlemist::extract::SoundRunPlay& play) const;   ///< it is one of lasting()'s
    Settings settings() const;        ///< m_ is held
    void follow_one(uint64_t id, uint64_t token, float time, float duration, bool playing, float speed);
    void track(uint64_t token, float time, float duration, bool playing, float longest);
    void advance(double seconds);     ///< plays what fell due
    void run(const std::vector<ClipMark>& marks, const Settings& with);
    void fire(const castlemist::extract::SoundRunPlay& play, float after = 0.0f);

    Env env_;
    const uint32_t script_;
    const castlemist::extract::CharacterBody* const body_;
    const std::vector<uint64_t> tokens_;
    float volume_ = 0.5f, speed_ = 0.0f, smooth_ = 0.0f;
    uint64_t clip_ = 0;               ///< who last_ is of; 0 = none
    float last_ = -1.0f;
    double clock_ = 0.0;
    std::vector<Due> due_;
    bool sounding_ = false, paused_ = true;
    uint64_t played_ = 0;
    std::map<std::pair<int, int>, std::chrono::steady_clock::time_point> until_;   ///< Env::gear: when a sound ends
    castlemist::extract::SoundPicker picker_;
    std::unique_ptr<shell::AudioSource> source_;   ///< the worker's

    mutable std::mutex m_;   ///< guards what follows
    std::condition_variable cv_;
    State state_ = State::Reading;
    SoundWearer who_;
    std::string ground_;
    castlemist::extract::CharacterFeet feet_;
    bool wearer_asked_ = false;
    unsigned change_ = 1;             ///< +1 with other values: a clip is read and counted anew
    size_t bytes_ = 0;                ///< of files_
    SoundScripts scripts_;            // these four and piece_ are set once, before Ready
    std::shared_ptr<const castlemist::extract::SoundRunSet> programs_;
    castlemist::world::PieceSounds piece_;   ///< of a decoration (Env::piece)
    std::set<uint32_t> long_files_;   ///< of lasting sounds: read whole; each is asked for once
    Settings base_;                   ///< extract::sound_run_defaults
    std::unordered_map<uint64_t, std::vector<ClipMark>> marks_;
    std::unordered_map<uint64_t, size_t> counts_;   ///< by clip
    std::unordered_map<uint64_t, Clip> clips_;
    std::unordered_map<uint64_t, std::vector<float>> downs_;   ///< add_foot_downs()
    bool own_steps_ = false;
    int step_script_ = -1;            ///< the step script in scripts_, when it gets steps of ours
    std::vector<uint64_t> asked_;
    std::vector<uint32_t> asked_files_;   ///< of a sound that came up and was not read yet
    std::map<uint32_t, std::shared_ptr<const castlemist::snd::Pcm>> files_;   ///< null: did not read
    std::atomic<bool> quit_{false};
    std::thread worker_;
};

/// The sounds of a character in a window of its own (Character Creation, the Character Ripper): on or off, the
/// volume and the ground are the main window's. UI thread.
class CharacterSounds {
public:
    CharacterSounds();
    ~CharacterSounds();
    /// A mix of clips, as the round pad plays them: @p clip counts most (shell::MoveHearing).
    void follow_mix(const SoundWearer& who, const SoundGear& gear, uint64_t clip, float time, float duration, float speed, float smooth, float dt);
    /// The clip on show; call on every frame while it plays, and when it stops. @p speed: how fast it is played,
    /// @p move: the ground speed the clip was made for (inches a second).
    /// A weapon of @p gear that changes between held and put away is heard, too.
    /// @p more: what the character shows with an emote. The sounds its effects start are heard, too, until the emote ends.
    void follow(const SoundWearer& who, const SoundGear& gear, uint64_t clip, float time, float duration, bool playing, float speed,
                float move, const std::shared_ptr<const castlemist::extract::WornMore>& more = nullptr);
    void stop();
    /// Whether a playing clip's window should ask often: there is something to hear.
    bool wanted() const;
    /// "3 sounds in this clip. Paws, light plate armor"; "" while off.
    std::string note() const;
    /// The sounds of the effects of the emote that is on; null when it has none.
    const shell::SkillSounds* emote() const { return emote_.get(); }

private:
    bool ready(const SoundWearer& who, const SoundGear& gear);
    void by_hand(const SoundWearer& who, const SoundGear& gear);   ///< a weapon changed between held and put away, no clip
    /// The emote of that clip is on, its effects' sounds are read; another one's stop. 0: none.
    void begin_emote(uint64_t clip, float duration, const std::shared_ptr<const castlemist::extract::WornMore>& more);
    std::unique_ptr<ModelSounds> sounds_;
    std::unique_ptr<ModelSounds> hands_[2];   ///< the skins' own sounds
    std::optional<SoundGear> gear_;   ///< as last heard
    const castlemist::extract::CharacterBody* body_ = nullptr;
    uint64_t clip_ = 0;
    std::unique_ptr<shell::SkillSounds> emote_;       ///< the sounds of its effects; null: it has none
    std::unique_ptr<shell::RoundClock> emote_clock_;
    std::shared_ptr<const castlemist::extract::WornMore> more_;
    uint64_t emote_clip_ = 0;
    float emote_round_ = 0;                           ///< seconds
    double emote_total_ = 0;
};

namespace shell {

/// The sounds of the model on show, as the animation strip has them.
struct ModelSoundState {
    bool available = false;   ///< the model has clips and a sound script, or is a decoration that sounds
    bool on = false;
    int volume = 50;          ///< 0 .. 100
    std::string note;         ///< "3 sounds in this clip"; "" while off
    std::string ground = "drt";   ///< what it stands on, a word of extract::character_grounds()
    bool weapon = false;      ///< a weapon skin with sounds of its own: draw_shown_weapon()
    bool steps = false;       ///< a creature without steps, whose clips say when a foot comes down
    bool steps_on = false;    ///< it gets steps that are not from the game files
    bool operator==(const ModelSoundState&) const = default;
};
ModelSoundState model_sound_state();
void set_model_sounds(bool on);        ///< off until the user turns them on; stays on for the next model
void set_model_sound_volume(int volume);
void set_model_sound_ground(const std::string& word);
/// Footsteps for creatures whose files name none: off until the user turns them on. Nothing while the sounds are off.
void set_creature_steps(bool on);
/// The own sound of the weapon on show, when it is drawn or put away.
void draw_shown_weapon(bool draw);
/// The on, volume, ground and steps_on above, whether or not the model on show has sounds.
ModelSoundState sound_switches();
/// The names of the grounds, in the order of extract::character_grounds().
std::vector<std::string> sound_ground_labels();
int sound_ground_row(const std::string& word);

/// For the animation viewers, whose own clock sets the pose and the renderer never plays: call after each new
/// time, and when it stops. Their file is an animation's, or a race model without a mesh.
void follow_sought_sounds(bool playing, float speed);

/// One step of the "Move" panel: the steps of the clip that counts most, the jump, the fall and the landing.
/// Does nothing while the sounds are off.
void move_sounds(const castlemist::ripper::MoveRunner& runner, float dt);
/// The same for the round pad, whose places name @p clips.
void move_sounds(const castlemist::ripper::MovePad& pad, const std::vector<castlemist::ripper::MoveClip>& clips, float dt);
/// What of a step is to be heard: the picking, without a sound.
class MoveHearing {
public:
    struct Heard {
        uint64_t clip = 0;            ///< the token of the clip that counts most, 0 = none
        float time = 0.0f, duration = 0.0f;
        float speed = 0.0f, smooth = 0.0f;   ///< 0 to 1
        std::vector<const char*> cues;       ///< "onjump", "onfall", "onland"
        float fall = 0.0f;            ///< seconds, for "onland"
    };
    Heard step(const castlemist::ripper::MoveRunner& runner, float dt);
    Heard step(const castlemist::ripper::MovePad& pad, const std::vector<castlemist::ripper::MoveClip>& clips, float dt);

private:
    void follow(Heard& h, const std::vector<castlemist::ripper::MoveLayer>& layers,
                const std::vector<castlemist::ripper::MoveClip>& clips);
    void at_speed(Heard& h, float speed, float dt);
    int layer_ = -1;                  ///< the clip followed
    bool air_ = false, falling_ = false;
    float fall_ = 0.0f, smooth_ = 0.0f;
};

} // namespace shell
} // namespace castlemist::ui
