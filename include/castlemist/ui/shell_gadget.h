/// @file
/// @brief The model on show as a gadget (a chest, a door, a catapult): its kind, its states by name, and
///        playing one in the 3D view.
/// @ingroup ui

#pragma once

#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/capture_ring.h"
#include "castlemist/extract/gadget_states.h"

#include <memory>
#include <string>
#include <vector>

namespace castlemist::ui::shell {

/// @brief What the Clips tab says of the gadget on show.
struct GadgetOnShow {
    std::string label;                                      ///< "Gadget: container"
    std::vector<castlemist::extract::GadgetState> states;   ///< empty: no gadget, or one without states
    int current = -1;                                       ///< the state the view shows
    bool ring = false;                                      ///< a capture point whose ring's picture is known
    castlemist::extract::CaptureTeam team = castlemist::extract::CaptureTeam::None;   ///< who takes the point
    int taken = 100;                                        ///< how much of the ring is that team's, in hundredths
};

using castlemist::extract::gadget_state_clips;

/// @brief A state's line for the mouse and a screen reader: "Open, plays once, 1.2 s".
std::string gadget_state_tip(const castlemist::extract::GadgetState& state);

/// @brief Knows the archive's gadgets and follows the model on show. UI thread. The gadgets are read on a
///        worker, the first time a model with such clips is on show.
class GadgetFollower {
public:
    GadgetFollower();
    ~GadgetFollower();   ///< stops the worker and waits for it
    GadgetFollower(const GadgetFollower&) = delete;
    GadgetFollower& operator=(const GadgetFollower&) = delete;

    /// Looks at the model on show; true when the gadget or its states are others than before. `current`
    /// follows without a word.
    /// @p file: a model without meshes is on show as an animation file, and plays its clip @p file_clip.
    bool refresh(const castlemist::extract::AnimFileView* file = nullptr, int file_clip = -1);
    const GadgetOnShow& on_show() const { return on_show_; }
    /// The gadgets are being read: whether the model on show is one is not known yet.
    bool asking() const { return !settled_ && reader_; }
    /// Shows state @p state of a model in the 3D views. An animation file plays in its own viewer.
    void play(int state);
    /// Draws the ring with @p taken hundredths of it in the colour of @p team.
    void set_ring(castlemist::extract::CaptureTeam team, int taken);

private:
    struct Reader;
    void draw_ring();
    std::unique_ptr<Reader> reader_;
    GadgetOnShow on_show_;
    const void* model_ = nullptr;
    size_t clips_ = 0;
    std::vector<castlemist::extract::GadgetState> states_;   ///< the model's; shown once it is known as a gadget
    ModelTextureCPU ring_picture_, ring_sweep_;
    uint64_t ring_on_ = 0;                                   ///< render::model_generation() the ring was laid under
    bool settled_ = true;                                    ///< nothing left to find out about this model
};

} // namespace castlemist::ui::shell
