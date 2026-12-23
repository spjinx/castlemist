/// @file
/// @brief The sounds a model's clips make, played with the clip in the 3D view.
/// @ingroup ui
///
/// A model names a sound script (ModelPreview::soundScript). A trigger of that script, or of a
/// script it shares, carries a clip's token; its markers name sounds at times into that clip.
/// The sounds are read from the archive on a worker thread, one clip at a time, only once the
/// user turned them on. A marker that names a handler (the script's own code, not decoded)
/// plays nothing. A looping sound plays once a pass.
///
/// A model's sounds with a volume are an idea from upstream (Ridwan Hidayatullah, MIT), f2aa4fe;
/// playing them at the clip's own times is Castlemist's.

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "castlemist/extract/audio_view.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/ui/shell_audio.h"

namespace castlemist::ui {

/// A script a model's sounds come from: its own first, then the shared ones.
using SoundScripts = std::vector<std::shared_ptr<const castlemist::extract::SoundScriptView>>;

/// One sound of a clip: sound @p sound of script @p script at @p time seconds.
struct ClipCue {
    float time = 0.0f;
    int script = 0, sound = 0;
    bool operator==(const ClipCue&) const = default;
};
/// The cues of every clip, by its token, each list in time order. A cue two scripts name alike
/// is there once. The sound comes from the script with the trigger, else the first that has it.
std::vector<std::vector<ClipCue>> clip_cues(const std::vector<uint64_t>& clipTokens, const SoundScripts& scripts);

/// The cues the playhead passed going from @p from to @p to on a clip @p duration long that loops:
/// after @p from, up to and with @p to. @p from below 0: the clip just began, so a cue at 0
/// counts. A step longer than @p longest, or back without a loop, is a jump: nothing.
std::vector<int> cues_passed(const std::vector<ClipCue>& cues, float from, float to, float duration, float longest);

/// Follows one model's playhead and plays what it passes. UI thread; reads on its own worker.
class ModelSounds {
public:
    struct Env {
        std::function<std::unique_ptr<shell::AudioSource>()> open;   ///< on the worker, once
        std::shared_ptr<const nlohmann::json> tpl;                   ///< the struct template
        std::function<void(castlemist::snd::Pcm&&)> play;            ///< beside what already plays
        std::function<void()> stop;                                  ///< everything play() started
    };
    /// @param script the model's sound script; @p clipTokens ModelPreview::animClipTokens.
    ModelSounds(Env env, uint32_t script, std::vector<uint64_t> clipTokens);
    ~ModelSounds();   ///< joins the worker and stops the sounds

    /// The playhead now. Call on every frame, and when playback stops.
    void follow(int clip, float time, float duration, bool playing, float speed);
    void set_volume(float volume) { volume_ = volume; }   ///< 0 .. 1

    enum class State { Reading, NoScript, Ready };
    State state() const;
    size_t cues(int clip) const;     ///< how many the clip has; 0 while reading
    bool clip_ready(int clip) const; ///< its sound files were read
    uint64_t played() const { return played_; }

private:
    struct Clip {
        bool asked = false, ready = false;
    };
    void work();
    void read_script();
    void read_clip(int clip);
    void fire(const ClipCue& cue);

    Env env_;
    const uint32_t script_;
    const std::vector<uint64_t> tokens_;
    float volume_ = 0.5f;
    int clip_ = -1;
    float last_ = -1.0f;
    bool sounding_ = false;
    uint64_t played_ = 0;
    std::minstd_rand random_{12345u};
    std::unique_ptr<shell::AudioSource> source_;   ///< the worker's

    mutable std::mutex m_;   ///< guards what follows
    std::condition_variable cv_;
    State state_ = State::Reading;
    SoundScripts scripts_;
    std::vector<std::vector<ClipCue>> cues_;
    std::vector<Clip> clips_;
    std::vector<int> asked_;
    std::map<uint32_t, std::shared_ptr<const castlemist::snd::Pcm>> files_;   ///< null: did not read
    std::atomic<bool> quit_{false};
    std::thread worker_;
};

namespace shell {

/// The sounds of the model on show, as the animation strip has them.
struct ModelSoundState {
    bool available = false;   ///< the model has clips and a sound script
    bool on = false;
    int volume = 50;          ///< 0 .. 100
    std::string note;         ///< "3 sounds in this clip"; "" while off
    bool operator==(const ModelSoundState&) const = default;
};
ModelSoundState model_sound_state();
void set_model_sounds(bool on);        ///< off until the user turns them on; stays on for the next model
void set_model_sound_volume(int volume);

} // namespace shell
} // namespace castlemist::ui
