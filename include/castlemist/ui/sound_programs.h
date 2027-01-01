/// @file
/// @brief What the sound script viewer says of the programs in a script's handlers: the
///        sound one starts, in a line, and the values that change it
///        (castlemist/extract/sound_code.h does the work).
/// @ingroup ui

#pragma once

#include "castlemist/extract/sound_code.h"
#include "castlemist/ui/shell_audio.h"

#include <string>
#include <vector>

namespace castlemist::ui::shell {

/// The scripts of a viewer, ready to run.
struct ScriptPrograms {
    castlemist::extract::SoundRunSet set;   ///< the script, then `uses` in their order
    /// By handler: the sound it starts first when nothing was chosen, -1 none.
    std::vector<int> first;
};
/// @p uses: every script @p own can reach, the shared ones first (AudioState::uses).
ScriptPrograms script_programs(const castlemist::extract::SoundScriptView& own, const std::vector<SharedScript>& uses);

/// The number of the sound a run started, as the viewer numbers them (shared_sound_id).
int played_sound(const castlemist::extract::SoundRunPlay& play);

/// What a handler does with some values.
struct HandlerRun {
    std::string line;        ///< "hfootlg plays lfootlgsnd"
    int sound = -1;          ///< the first it plays, -1 none
    float volume = 1.0f;     ///< on top of the sound's own: a factor
    float pitch = 1.0f;      ///< on top of the sound's own: a rate
};
HandlerRun run_script_handler(const ScriptPrograms& programs, const castlemist::extract::SoundScriptView& own,
                              const std::vector<SharedScript>& uses, int handler,
                              const std::vector<castlemist::extract::SoundRunSetting>& picked);

/// The step a script plays on @p ground: what its own step handler starts there, else the
/// step whose name fits best (script_ground_sound). -1 = none.
int script_ground_step(const castlemist::extract::SoundScriptView& script, const ScriptPrograms* programs, const std::string& ground);

/// Volume in dB as a factor, pitch in semitones as a rate: the game's own formulas.
float db_factor(float db);
float semitone_rate(float semitones);

} // namespace castlemist::ui::shell
