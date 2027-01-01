/// @file
/// @brief The states of a gadget (a chest, a door, a catapult), read from the names of its model's
///        clips: "close", "open", "loot".
///
/// The game keeps no list of states. Its server sends the name of a clip, and the client plays the
/// clip of that name; the way it plays (once, or round and round) comes with the message and is not in
/// the files. A name can stand for three clips in a row: "open" is open04 (start), open08 (loop) and
/// open12 (end). docs/research/gw2-engine-model-parts.md, chapters 4 and 6.
#pragma once

#include "castlemist/extract/model_types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::extract {

struct AnimFileView;

/// @brief One state: a name of the model's own bank, and the clips that show it.
struct GadgetState {
    uint64_t token = 0;     ///< the name the game sends
    std::string name;       ///< as the file has it: "close", "launchdamage"
    std::string words;      ///< in plain words, "Closed"; "" when we do not know what it says
    /// @name Places in ModelPreview::animClips; -1 = there is none
    /// @{
    int start = -1;
    int loop = -1;          ///< the only one of a state that is one clip
    int end = -1;           ///< plays when another state follows
    /// @}
    float seconds = 0;      ///< the start and the loop together
    bool still = false;     ///< one still pose
    /// The last clip goes round. Of a state in parts always; of one clip it is our choice: when it ends
    /// as it began and its name is no act (a chest opens once, a wheel goes on turning).
    bool repeat = false;

    bool has(int clip) const { return clip >= 0 && (clip == start || clip == loop || clip == end); }
    const std::string& label() const { return words.empty() ? name : words; }
};

/// @brief A gadget state's name in plain words ("Closed" for "close"); "" for one we do not know.
std::string gadget_state_words(uint64_t token);

/// @brief The states of @p model, from the clips of its own bank: the known names first, in a fixed
///        order, then the others in the file's order. The rest pose is none. Empty when there are fewer
///        than two or no name is a known one: a mount's walking clips are no states.
std::vector<GadgetState> gadget_states(const ModelPreview& model);

/// @brief The same for a model without meshes (a light, a ring of sparks), which opens as an animation file.
///        The numbers are places in AnimFileView::clips; its states loop, as only their length is known.
std::vector<GadgetState> gadget_states(const AnimFileView& file);

/// @brief The clips that go from the one on show to state @p next: the way out of the state on show (when it
///        has one), the way in, and the state's own. Empty for a state that is not there.
std::vector<int> gadget_state_clips(const std::vector<GadgetState>& states, int next, int clip_on_show);

/// @brief The state that looks like the model at rest (its "zeropose" clip as it starts, or the bind pose): what
///        shows, the bones and the materials. -1 when none does, or more than one.
int gadget_state_at_rest(const ModelPreview& model, const std::vector<GadgetState>& states);

/// @brief Whether clip @p clip of @p model holds one pose from start to end.
bool clip_is_still(const ModelPreview& model, size_t clip);

/// @brief Whether clip @p clip of @p model ends as it began: its bones, its materials and what it
///        shows and hides.
bool clip_ends_as_it_began(const ModelPreview& model, size_t clip);

} // namespace castlemist::extract
