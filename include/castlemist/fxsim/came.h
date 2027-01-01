/// @file
/// @brief How an emitter came to where it is (sim.h), by itself: for headers that only name it.
/// @ingroup fxsim

#pragma once

#include <cstdint>

namespace castlemist::fxsim {

/// @brief How the bones came to where they are at a step: what that says about their speed, of which an emitter with
///        `velocityInherit` gives its new particles a share.
enum class Came : uint8_t {
    Moving,   ///< they went there since the last step
    Again,    ///< a clip began anew, or another one took over: the way there is none; they go on as fast as before
    Put       ///< they were put there (another body, a playhead that was dragged, a view that was away): no speed
};

}  // namespace castlemist::fxsim
