/// @file
/// @brief The sounds of a skill in the Skill preview: the ones its effects start, at their moment.
/// @ingroup ui
///
/// An effect of a skill names a sound script and the cues it fires in it, or starts the whole script; what the
/// script's code picks is run as in the sound viewer (extract/sound_code.h). Read on a worker, played from the UI
/// thread as the clock passes them.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/extract/sound_code.h"
#include "castlemist/extract/sound_pick.h"
#include "castlemist/extract/worn_live.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/skillfx/emote_show.h"
#include "castlemist/skillfx/skill_timeline.h"
#include "castlemist/ui/model_sounds.h"

namespace castlemist::ui::shell {

/// A sound a skill starts: a cue of a script, or the whole script (cue 0).
struct SkillCue {
    double at = 0;             ///< seconds of the show
    uint32_t script = 0;       ///< file id; 0 = the body's own script
    uint64_t cue = 0;
    bool held = false;         ///< what it started goes on until the show ends: a loop plays again, and the script runs on
    bool operator==(const SkillCue&) const = default;
};
/// Every sound of a show, by time.
std::vector<SkillCue> skill_cues(const castlemist::skillfx::SkillShow& show);

/// A clip of the body, or of an effect's model, as it plays: its script has sounds for its moments.
struct BodyClip {
    double at = 0;             ///< seconds of the show
    uint64_t clip = 0;         ///< token64
    double seconds = 0;        ///< how much of it plays
    uint32_t script = 0;       ///< file id of the sound script; 0 = the body's own
    double speed = 1;          ///< of the clip
    bool elsewhere = false;    ///< somebody else plays its sounds: what an effect starts at the same moment is left out
    bool operator==(const BodyClip&) const = default;
};

/// The clips of the effects' models, as the sounds want them.
std::vector<BodyClip> effect_body_clips(const std::vector<castlemist::skillfx::EffectClip>& clips);

/// @p cues of the show with @p marks of the clips, by time. A mark the show starts itself at about the same moment is left
/// out, and so is one that is there already at just its moment: no sound plays twice.
std::vector<SkillCue> with_clip_marks(std::vector<SkillCue> cues, const std::vector<SkillCue>& marks);

/// Everything that is to be heard: cues at their times, and clips whose scripts have sounds for their moments.
struct ToHear {
    std::vector<SkillCue> cues;   ///< by time
    std::vector<BodyClip> clips;
    double total = 0;             ///< seconds; after that it is over, or starts anew
};
/// What an emote's effects start on a body whose clip takes @p round seconds and goes round, at least @p seconds long. It
/// follows extract::Trail, which shows the effects: one that is held starts once, the others with every round.
/// @p clip: the body's; its own sounds play elsewhere.
ToHear emote_to_hear(const std::vector<castlemist::extract::WornSound>& sounds, uint64_t clip, double round, double seconds = 120);

/// Where a clip that goes round is in a long show made of its rounds.
class RoundClock {
public:
    /// @p time in the clip, @p round its length; at @p total it comes back to @p again.
    double at(double time, double round, double total, double again = 0);
    void reset() { *this = {}; }
    /// The next clip begins, @p length after the last one.
    void next(double length) { begin_ += length, last_ = 0; }

private:
    double begin_ = 0, last_ = 0;   ///< of this round, in the show; in the round
};

/// A sound of a script that is to start.
struct SoundStart {
    double at = 0;             ///< seconds of the show
    int set = 0, script = 0, sound = 0;
    double pause = 0;          ///< it does not start again before so many seconds: its own delay; of a loop also how long it plays
};
/// Which of @p starts, by time, are heard. The game refuses a sound that started a moment ago, so what an effect and its
/// clip both start is heard once, and a loop that a short clip starts at every round goes on instead of adding up.
std::vector<bool> sounds_heard(const std::vector<SoundStart>& starts);

/// The places in @p cues the clock passed going from @p from to @p to: after @p from, up to and with @p to; @p from
/// below 0: from the very start.
std::vector<size_t> skill_cues_passed(const std::vector<SkillCue>& cues, double from, double to);

class SkillSounds {
public:
    using Env = ModelSounds::Env;
    explicit SkillSounds(Env env);
    ~SkillSounds();   ///< joins the worker and stops the sounds

    /// @p body_script: the sound script of the character's body, where cues without a script of their own look. 0 = not
    /// known, and such cues are silent. This is the one place a character's own sounds come in.
    /// @p clips: what the body does, for the steps, the claps and the voice its script has for that; and what the
    /// models of the effects do, for theirs.
    void set_show(std::shared_ptr<const castlemist::skillfx::SkillShow> show, uint32_t body_script = 0, std::vector<BodyClip> clips = {});
    /// The same for what no show has.
    void set(ToHear what, uint32_t body_script = 0);
    /// The clock went from @p from to @p to while it plays.
    void passed(double from, double to);
    /// The same for a clock that somebody else moves: it is at @p at now. While it rests nothing sounds, and when it was
    /// moved by hand nothing on the way does. A loop that should sound by then starts late.
    void follow(double at, bool playing, float speed = 1);
    void stop();
    void set_volume(float volume) { volume_ = volume; }   ///< 0 to 1

    bool ready() const;                  ///< all is read
    size_t cues() const { return cues_.size(); }
    size_t found() const;                ///< sounds that start in the whole show, once ready
    size_t found_until(double seconds) const;   ///< of them those that start before that
    size_t silent() const;               ///< cues that play nothing, once ready
    struct Heard {
        double at = 0;                   ///< seconds of the show
        uint32_t script = 0;             ///< file id of the script the sound is in
        int sound = 0;                   ///< which of its sounds
        double loops = 0;                ///< seconds; 0: no loop
    };
    std::vector<Heard> heard() const;    ///< every sound that starts, by time, once ready
    uint64_t played() const { return played_; }

private:
    struct Sound {
        double at = 0;                   ///< of the show, with the delay the script gives
        int set = 0;                     ///< in Batch::scripts
        uint32_t file = 0;               ///< of its script
        bool held = false;               ///< of its cue
        double loops = 0;                ///< seconds: a loop, which plays so long
        castlemist::extract::SoundRunPlay play;
    };
    struct Batch {
        unsigned generation = 0;
        std::vector<SkillCue> cues;
        std::vector<BodyClip> clips;
        uint32_t body = 0;
        double total = 0;
        std::vector<SoundScripts> scripts;
        std::vector<Sound> sounds;       ///< by time
        size_t silent = 0;
        bool ready = false;
    };
    template <class Wanted> void play_those(const Wanted& wanted);
    void work();
    void read(const std::shared_ptr<Batch>& batch);
    bool stale(const Batch& b) const;

    Env env_;
    float volume_ = 0.5f;
    bool sounding_ = false;
    uint64_t played_ = 0;
    double at_ = -1;                        ///< follow(): where it was
    bool late_ = true;                      ///< loops that began before may have to start
    std::vector<SkillCue> cues_;
    castlemist::extract::SoundPicker picker_{4321u};
    std::unique_ptr<AudioSource> source_;   ///< the worker's

    mutable std::mutex m_;                  ///< guards what follows
    std::condition_variable cv_;
    std::shared_ptr<Batch> now_, todo_;
    std::map<uint32_t, std::shared_ptr<const castlemist::snd::Pcm>> files_;
    unsigned generation_ = 0;
    bool quit_ = false;
    std::thread worker_;                    // last
};

/// The sounds of the archive at @p dat_path, "" = none, on the app's own voices. UI thread.
SkillSounds::Env game_sounds(const std::string& dat_path);

} // namespace castlemist::ui::shell
