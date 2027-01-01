/// @file
/// @brief The ground that passes under a body that walks in place, so that what its effects leave behind stays
///        with the ground: a trail follows the hand and lies along the way.
/// @ingroup extract
///
/// The 3D views play a walk in place. A mix of clips (ripper/move_pad.h) says itself how far it has come. A clip
/// alone holds only a speed; which way it goes, the game says in its name.
#pragma once

#include <array>
#include <string_view>
#include <vector>

#include "castlemist/native/granny_anim.hpp"

namespace castlemist::extract {

/// How the ground passes under the clip named @p name, inches a second along x and y of the model (it looks along
/// -y, with its left at +x). The game's names say what is done from the fourth letter on and the way in the
/// eleventh: "ugmrun    l". 0, 0 for what is no walk, run, sprint, limp or swim.
std::array<float, 2> ground_under(std::string_view name, float speed);

class GroundPass {
public:
    /// Another model: @p speeds are its clips' (ModelPreview::animClipMoveSpeed).
    void set_model(const std::vector<castlemist::granny::Anim>& clips, const std::vector<float>& speeds);
    /// All the way the ground has come, as a mix says it. 0, 0: it is at its start again.
    void come(float x, float y);
    /// Clip @p index of the model plays alone, @p seconds on.
    void play(int index, double seconds);
    /// How far it has come since the last call.
    std::array<float, 2> take();
    /// How far it has come by clips alone.
    std::array<float, 2> by_clips() const { return clips_; }

private:
    std::vector<std::array<float, 2>> ways_;   ///< ground_under(), by clip
    std::array<float, 2> mix_{}, clips_{}, new_{};
};

}  // namespace castlemist::extract
