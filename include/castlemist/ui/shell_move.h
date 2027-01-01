/// @file
/// @brief The "Move" panel's loading and its reach into the 3D views: a model's animation
///        machine, blend trees and clips read on a worker thread, and the pose a MoveRunner
///        (castlemist/ripper/move_state.h) mixes put on the model on show.
///
/// UI thread, except what the worker does inside.

#pragma once

#include "castlemist/native/granny_pose.hpp"
#include "castlemist/ripper/move_data.h"
#include "castlemist/ui/shell_anim.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace castlemist::ui::shell {

/// What the panel has of a model. Read on the UI thread.
struct MoveState {
    bool busy = false;
    std::shared_ptr<const castlemist::ripper::MoveModel> model;   ///< MoveModel::error when it can't move
};

/// Loads one model at a time; the graph and the blend trees are read once and kept.
class MoveSession {
public:
    explicit MoveSession(AnimSession::Env env);
    ~MoveSession();
    MoveSession(const MoveSession&) = delete;
    MoveSession& operator=(const MoveSession&) = delete;

    const MoveState& state() const;
    /// The model with these file ids: they are one file, and the graph binds it by one of them.
    /// @p graph_base is the anic entry (0 = there is none). @p stance is one of MoveModel::stances,
    /// 0 = the model's first.
    void open(std::vector<uint32_t> files, uint32_t graph_base, char stance = 0);
    void close();

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

// ----------------------------------------------------------------- words --

/// "ugmrun    f" as "ugmrun f".
std::string move_clip_label(const std::string& name);
/// "Ground Idle to Ground Run Forward", with its name and whether it plays now.
std::string move_transition_label(const castlemist::ripper::MoveStatus& status);
/// "Blends in 0.20 s, out 0.25 s".
std::string move_blend_label(const castlemist::ripper::MoveStatus& status);
/// What here is the game's, what is worked out and what is ours.
std::string move_about_label(const castlemist::ripper::MoveModel& model);
/// "200 inches: Land" for a fall. @p machine tells whether it knows a hard landing.
std::string move_fall_label(float inches, const castlemist::model::AnimMachine* machine);
/// The end of the speed slider for a model on foot, inches a second.
float move_top_speed(const castlemist::ripper::GaitLimits& limits);

// The round pad (castlemist/ripper/move_pad.h):
/// "Run, forward left" for a place of the tree, "Standing" for the middle.
std::string pad_place_label(const castlemist::ripper::MovePlace& place);
/// "ugmrun f, turned 45\xC2\xB0 left": what plays there.
std::string pad_clip_label(const castlemist::ripper::MovePlace& place, const std::string& clip);
/// "3.7 m/s, forward left"; "Standing" in the middle.
std::string pad_speed_label(float right, float ahead);
/// What the pad shows, and what in it is ours.
std::string pad_about_label();
/// A weapon stance in words: "Greatsword", "Bow".
std::string stance_choice(char stance);
/// What differs from a plain tree, in plain words; empty when nothing does.
std::vector<std::string> pad_notes(const castlemist::ripper::GroundTree& tree);

// ---------------------------------------------------------------- bridge --

/// What plays, for the 3D views' begin/set_pose_mix.
std::vector<castlemist::granny::MixLayer> mix_layers(const std::vector<castlemist::ripper::MoveLayer>& layers);

/// The classic transport lets go and the clips of @p model pose the model on show from here on.
void move_begin(const castlemist::ripper::MoveModel& model);
/// One step's pose, and how far the ground has passed (inches, forward and to the left).
/// False once another model is on show: the mix is gone.
bool move_pose(const castlemist::ripper::MoveRunner& runner, float ahead, float aside);
bool move_pose(const castlemist::ripper::MovePad& pad, float ahead, float aside);
void move_end();

}  // namespace castlemist::ui::shell
