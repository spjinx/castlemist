/// @file
/// @brief Footsteps for a creature whose files name none: when, which and how loud. Ours, not the game's.
/// @ingroup extract
///
/// The sounds are the game's own steps of its creatures, in the script most creatures share. When a foot comes
/// down is in the clips (ModelPreview::clipFootDowns). Taking the steps from those marks is an idea from upstream
/// (Ridwan Hidayatullah, MIT), c107b5e. docs/research/gw2-engine-character-effects.md, "Creatures".

#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace castlemist::extract {

/// The step script the game's creatures and characters share (`subfootstep`).
inline constexpr uint32_t kStepScript = 13211;
/// How much quieter than the game's own creatures ours walk, in decibels.
inline constexpr float kStepsQuieter = 3.0f;

/// A cue or a sound with this name is a step: "hcrtfootmd", "hrunheel", "crtslithlg".
bool is_step_word(std::string_view label);

/// The cue of one step at @p speed (extract::sound_speed()): a soft one while it walks, a firmer one from a run on.
const char* step_cue(float speed);

/// How heavy it treads, a value of `sizetype`, by the radius of the ball around the model in inches: "l" light,
/// "m" medium, "h" heavy. Medium for a model without a mesh (1 or less).
const char* step_weight(float radius);

/// The seconds a step is heard at, from the marks of a clip: in order, and feet that come down together once.
std::vector<float> step_times(std::vector<float> marks);

} // namespace castlemist::extract
